#include "midi.hpp"
#include "engine.hpp"
#include "functions.hpp"
#include "settings.hpp"
#include "plugin-support.h"

#include <QDir>
#include <QFile>
#include <QMetaObject>
#include <QRegularExpression>
#include <util/platform.h>
#include <util/threading.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#elif defined(__APPLE__)
#include <CoreMIDI/CoreMIDI.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

/* ------------------------------------------------------------------ */
/* byte stream -> messages (running status, realtime bytes, sysex)    */

namespace {

struct MidiParser {
	unsigned char status = 0;
	unsigned char data[2] = {0, 0};
	int have = 0;
	bool sysex = false;

	template<typename F> void feed(const unsigned char *bytes, size_t n, F &&out)
	{
		for (size_t i = 0; i < n; i++) {
			const unsigned char b = bytes[i];
			if (b >= 0xF8)
				continue; /* clock, active sensing...: no effect on the rest */
			if (b == 0xF0) {
				sysex = true;
				continue;
			}
			if (b & 0x80) {
				sysex = false;
				status = b >= 0xF0 ? 0 : b; /* system common: its data is skipped */
				have = 0;
				continue;
			}
			if (sysex || !status)
				continue;
			data[have++] = b;
			const int need = ((status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0) ? 1 : 2;
			if (have == need) {
				const unsigned char msg[3] = {status, data[0], need == 2 ? data[1] : (unsigned char)0};
				out(msg, need + 1);
				have = 0; /* running status: the next data bytes reuse it */
			}
		}
	}
};

} // namespace

/* ------------------------------------------------------------------ */
/* the system's MIDI devices                                          */

class MidiBackend {
public:
	explicit MidiBackend(MidiManager *m) : m_manager(m) {}
	virtual ~MidiBackend() = default;
	virtual QStringList scan() = 0;
	/* open the input of that name, and the output of the same name if there is one */
	virtual bool open(const QString &name) = 0;
	virtual void start() {}
	virtual void closeAll() = 0;
	virtual void send(const unsigned char *msg, int len) = 0; /* to every open output */
	virtual bool canSend() const = 0;
	static std::unique_ptr<MidiBackend> create(MidiManager *m);

protected:
	MidiManager *m_manager;
};

/* "Name", "Name #2" ... so that two identical controllers can both be picked */
static QStringList uniqueNames(const QStringList &names)
{
	QStringList out;
	QHash<QString, int> seen;
	for (const QString &n : names) {
		const int k = ++seen[n];
		out << (k == 1 ? n : QStringLiteral("%1 #%2").arg(n).arg(k));
	}
	return out;
}

#ifdef _WIN32

class WinMidi : public MidiBackend {
public:
	using MidiBackend::MidiBackend;
	~WinMidi() override { closeAll(); }

	QStringList scan() override
	{
		QStringList ins, outs;
		for (UINT i = 0; i < midiInGetNumDevs(); i++) {
			MIDIINCAPSW caps = {};
			ins << (midiInGetDevCapsW(i, &caps, (UINT)sizeof(caps)) == MMSYSERR_NOERROR
					? QString::fromWCharArray(caps.szPname)
					: QStringLiteral("MIDI in %1").arg(i + 1));
		}
		for (UINT i = 0; i < midiOutGetNumDevs(); i++) {
			MIDIOUTCAPSW caps = {};
			outs << (midiOutGetDevCapsW(i, &caps, (UINT)sizeof(caps)) == MMSYSERR_NOERROR
					 ? QString::fromWCharArray(caps.szPname)
					 : QString());
		}
		m_ins = uniqueNames(ins);
		m_outs = uniqueNames(outs);
		return m_ins;
	}

	bool open(const QString &name) override
	{
		const int in = (int)m_ins.indexOf(name);
		if (in < 0)
			return false;
		/* kept until the end: Windows may still be calling back while it closes */
		m_ctx.push_back(std::make_unique<Ctx>());
		Ctx *ctx = m_ctx.back().get();
		ctx->self = this;
		ctx->name = name;
		HMIDIIN h = nullptr;
		if (midiInOpen(&h, (UINT)in, (DWORD_PTR)&inProc, (DWORD_PTR)ctx, CALLBACK_FUNCTION) != MMSYSERR_NOERROR)
			return false;
		midiInStart(h);
		m_in.push_back(h);
		const int out = (int)m_outs.indexOf(name);
		HMIDIOUT o = nullptr;
		if (out >= 0 && midiOutOpen(&o, (UINT)out, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR)
			m_out.push_back(o);
		return true;
	}

	void closeAll() override
	{
		for (HMIDIIN h : m_in) {
			midiInStop(h);
			midiInReset(h);
			midiInClose(h);
		}
		m_in.clear();
		for (HMIDIOUT o : m_out) {
			midiOutReset(o);
			midiOutClose(o);
		}
		m_out.clear();
	}

	void send(const unsigned char *msg, int len) override
	{
		const DWORD m = (DWORD)msg[0] | (len > 1 ? (DWORD)msg[1] << 8 : 0u) |
				(len > 2 ? (DWORD)msg[2] << 16 : 0u);
		for (HMIDIOUT o : m_out)
			midiOutShortMsg(o, m);
	}
	bool canSend() const override { return !m_out.empty(); }

private:
	struct Ctx {
		WinMidi *self;
		QString name;
	};
	static void CALLBACK inProc(HMIDIIN, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR)
	{
		if (msg != MIM_DATA)
			return;
		auto *ctx = reinterpret_cast<Ctx *>(inst);
		const unsigned char b[3] = {(unsigned char)(p1 & 0xFF), (unsigned char)((p1 >> 8) & 0xFF),
					    (unsigned char)((p1 >> 16) & 0xFF)};
		if (b[0] < 0x80 || b[0] >= 0xF0)
			return;
		const int len = ((b[0] & 0xF0) == 0xC0 || (b[0] & 0xF0) == 0xD0) ? 2 : 3;
		ctx->self->m_manager->deliver(ctx->name, b, len);
	}
	QStringList m_ins, m_outs;
	std::vector<HMIDIIN> m_in;
	std::vector<HMIDIOUT> m_out;
	std::vector<std::unique_ptr<Ctx>> m_ctx;
};

std::unique_ptr<MidiBackend> MidiBackend::create(MidiManager *m)
{
	return std::make_unique<WinMidi>(m);
}

#elif defined(__APPLE__)

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static QString endpointName(MIDIEndpointRef ep)
{
	CFStringRef s = nullptr;
	if (MIDIObjectGetStringProperty(ep, kMIDIPropertyDisplayName, &s) != noErr || !s)
		return QString();
	const QString name = QString::fromCFString(s);
	CFRelease(s);
	return name;
}

class MacMidi : public MidiBackend {
public:
	explicit MacMidi(MidiManager *m) : MidiBackend(m)
	{
		if (MIDIClientCreate(CFSTR("Tallyfox Studio"), nullptr, nullptr, &m_client) != noErr) {
			m_client = 0;
			return;
		}
		MIDIInputPortCreate(m_client, CFSTR("Tallyfox in"), &readProc, this, &m_inPort);
		MIDIOutputPortCreate(m_client, CFSTR("Tallyfox out"), &m_outPort);
	}
	~MacMidi() override
	{
		closeAll();
		if (m_client)
			MIDIClientDispose(m_client);
	}

	QStringList scan() override
	{
		QStringList ins, outs;
		m_srcs.clear();
		m_dsts.clear();
		for (ItemCount i = 0; i < MIDIGetNumberOfSources(); i++) {
			MIDIEndpointRef ep = MIDIGetSource(i);
			ins << endpointName(ep);
			m_srcs.push_back(ep);
		}
		for (ItemCount i = 0; i < MIDIGetNumberOfDestinations(); i++) {
			MIDIEndpointRef ep = MIDIGetDestination(i);
			outs << endpointName(ep);
			m_dsts.push_back(ep);
		}
		m_ins = uniqueNames(ins);
		m_outs = uniqueNames(outs);
		return m_ins;
	}

	bool open(const QString &name) override
	{
		const int in = (int)m_ins.indexOf(name);
		if (!m_client || in < 0)
			return false;
		/* kept until the end: CoreMIDI's thread may still be reading */
		m_ctx.push_back(std::make_unique<Ctx>());
		Ctx *ctx = m_ctx.back().get();
		ctx->name = name;
		if (MIDIPortConnectSource(m_inPort, m_srcs[(size_t)in], ctx) != noErr)
			return false;
		m_connected.push_back(m_srcs[(size_t)in]);
		const int out = (int)m_outs.indexOf(name);
		if (out >= 0)
			m_out.push_back(m_dsts[(size_t)out]);
		return true;
	}

	void closeAll() override
	{
		for (MIDIEndpointRef ep : m_connected)
			MIDIPortDisconnectSource(m_inPort, ep);
		m_connected.clear();
		m_out.clear();
	}

	void send(const unsigned char *msg, int len) override
	{
		Byte buf[128];
		auto *list = reinterpret_cast<MIDIPacketList *>(buf);
		MIDIPacket *p = MIDIPacketListInit(list);
		p = MIDIPacketListAdd(list, sizeof(buf), p, 0, (ByteCount)len, msg);
		if (!p)
			return;
		for (MIDIEndpointRef ep : m_out)
			MIDISend(m_outPort, ep, list);
	}
	bool canSend() const override { return !m_out.empty(); }

private:
	struct Ctx {
		QString name;
		MidiParser parser;
	};
	static void readProc(const MIDIPacketList *list, void *self, void *conn)
	{
		auto *me = static_cast<MacMidi *>(self);
		auto *ctx = static_cast<Ctx *>(conn);
		if (!ctx)
			return;
		const MIDIPacket *p = &list->packet[0];
		for (UInt32 i = 0; i < list->numPackets; i++) {
			ctx->parser.feed(p->data, p->length, [&](const unsigned char *m, int n) {
				me->m_manager->deliver(ctx->name, m, n);
			});
			p = MIDIPacketNext(p);
		}
	}
	MIDIClientRef m_client = 0;
	MIDIPortRef m_inPort = 0, m_outPort = 0;
	QStringList m_ins, m_outs;
	std::vector<MIDIEndpointRef> m_srcs, m_dsts, m_connected, m_out;
	std::vector<std::unique_ptr<Ctx>> m_ctx;
};

#pragma clang diagnostic pop

std::unique_ptr<MidiBackend> MidiBackend::create(MidiManager *m)
{
	return std::make_unique<MacMidi>(m);
}

#else /* Linux: ALSA raw MIDI device files */

class AlsaRawMidi : public MidiBackend {
public:
	using MidiBackend::MidiBackend;
	~AlsaRawMidi() override { closeAll(); }

	QStringList scan() override
	{
		/* TALLYFOX_MIDI_DEV_DIR: a folder of stand-in devices, for testing without hardware */
		const QByteArray testDir = qgetenv("TALLYFOX_MIDI_DEV_DIR");
		const QString dir = testDir.isEmpty() ? QStringLiteral("/dev/snd") : QString::fromLocal8Bit(testDir);
		static const QRegularExpression re(QStringLiteral("^midiC(\\d+)D(\\d+)$"));
		QStringList names;
		m_paths.clear();
		QStringList files =
			QDir(dir).entryList({QStringLiteral("midi*")}, QDir::System | QDir::Files, QDir::Name);
		for (const QString &f : files) {
			const auto m = re.match(f);
			if (!m.hasMatch())
				continue;
			QString name = testDir.isEmpty() ? cardName(m.captured(1).toInt()) : f;
			if (name.isEmpty())
				name = f;
			if (m.captured(2).toInt() > 0)
				name += QStringLiteral(" (port %1)").arg(m.captured(2).toInt() + 1);
			names << name;
			m_paths << dir + "/" + f;
		}
		m_names = uniqueNames(names);
		return m_names;
	}

	bool open(const QString &name) override
	{
		const int i = (int)m_names.indexOf(name);
		if (i < 0)
			return false;
		const QByteArray path = QFile::encodeName(m_paths[i]);
		bool writable = true;
		int fd = ::open(path.constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0) {
			writable = false;
			fd = ::open(path.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		}
		if (fd < 0) {
			obs_log(LOG_WARNING, "MIDI: can't open %s (%s): %s", name.toUtf8().constData(),
				path.constData(), strerror(errno));
			return false;
		}
		auto d = std::make_unique<Dev>();
		d->name = name;
		d->fd = fd;
		d->writable = writable;
		m_devs.push_back(std::move(d));
		return true;
	}

	void start() override
	{
		if (m_devs.empty() || m_thread.joinable())
			return;
		if (pipe2(m_wake, O_CLOEXEC | O_NONBLOCK) != 0) {
			m_wake[0] = m_wake[1] = -1;
			return;
		}
		m_stop = false;
		m_thread = std::thread([this]() { run(); });
	}

	void closeAll() override
	{
		if (m_thread.joinable()) {
			m_stop = true;
			const char c = 1;
			if (write(m_wake[1], &c, 1) < 0) {
				/* the thread also wakes every 500 ms */
			}
			m_thread.join();
		}
		for (int &w : m_wake)
			if (w >= 0) {
				::close(w);
				w = -1;
			}
		for (auto &d : m_devs)
			::close(d->fd);
		m_devs.clear();
	}

	void send(const unsigned char *msg, int len) override
	{
		for (auto &d : m_devs)
			if (d->writable && !d->dead.load()) {
				if (write(d->fd, msg, (size_t)len) < 0) {
					/* full or gone: feedback is best effort */
				}
			}
	}
	bool canSend() const override
	{
		for (auto &d : m_devs)
			if (d->writable)
				return true;
		return false;
	}

private:
	struct Dev {
		QString name;
		int fd = -1;
		bool writable = false;
		std::atomic<bool> dead{false};
		MidiParser parser;
	};

	/* "nanoKONTROL2" from /proc/asound/cards: " 1 [nanoKONTROL2   ]: USB-Audio - nanoKONTROL2" */
	static QString cardName(int card)
	{
		QFile f(QStringLiteral("/proc/asound/cards"));
		if (f.open(QIODevice::ReadOnly)) {
			static const QRegularExpression line(
				QStringLiteral("^\\s*(\\d+)\\s+\\[[^\\]]*\\]:\\s*.*? - (.+)$"));
			for (const QByteArray &l : f.readAll().split('\n')) {
				const auto m = line.match(QString::fromUtf8(l));
				if (m.hasMatch() && m.captured(1).toInt() == card)
					return m.captured(2).trimmed();
			}
		}
		QFile id(QStringLiteral("/proc/asound/card%1/id").arg(card));
		if (id.open(QIODevice::ReadOnly))
			return QString::fromUtf8(id.readAll()).trimmed();
		return QString();
	}

	void run()
	{
		os_set_thread_name("tallyfox-midi");
		std::vector<pollfd> fds;
		unsigned char buf[512];
		while (!m_stop) {
			fds.clear();
			fds.push_back({m_wake[0], POLLIN, 0});
			std::vector<Dev *> polled;
			for (auto &d : m_devs)
				if (!d->dead) {
					fds.push_back({d->fd, POLLIN, 0});
					polled.push_back(d.get());
				}
			if (poll(fds.data(), (nfds_t)fds.size(), 500) <= 0)
				continue;
			if (fds[0].revents) {
				while (read(m_wake[0], buf, sizeof(buf)) > 0) {
				}
			}
			for (size_t i = 1; i < fds.size(); i++) {
				if (!fds[i].revents)
					continue;
				Dev *d = polled[i - 1];
				const ssize_t n = read(d->fd, buf, sizeof(buf));
				if (n > 0) {
					d->parser.feed(buf, (size_t)n, [&](const unsigned char *m, int len) {
						m_manager->deliver(d->name, m, len);
					});
				} else if (n == 0 || (errno != EAGAIN && errno != EINTR) ||
					   (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL))) {
					/* unplugged: the rescan opens it again when it comes back */
					d->dead = true;
					obs_log(LOG_INFO, "MIDI: %s went away", d->name.toUtf8().constData());
				}
			}
		}
	}

	QStringList m_names, m_paths;
	std::vector<std::unique_ptr<Dev>> m_devs;
	std::thread m_thread;
	std::atomic<bool> m_stop{false};
	int m_wake[2] = {-1, -1};
};

std::unique_ptr<MidiBackend> MidiBackend::create(MidiManager *m)
{
	return std::make_unique<AlsaRawMidi>(m);
}

#endif

/* ------------------------------------------------------------------ */
/* MidiControl                                                        */

QString MidiControl::text() const
{
	if (!valid)
		return QStringLiteral("(not learnt)");
	switch (kind) {
	case MidiKind::Note:
		return QStringLiteral("Note %1 · ch %2").arg(number).arg(channel + 1);
	case MidiKind::PitchBend:
		return QStringLiteral("Pitch bend · ch %1").arg(channel + 1);
	default:
		return QStringLiteral("CC %1 · ch %2").arg(number).arg(channel + 1);
	}
}

/* ------------------------------------------------------------------ */
/* MidiManager                                                        */

static MidiManager *s_instance = nullptr;

MidiManager *MidiManager::instance()
{
	if (!s_instance)
		s_instance = new MidiManager();
	return s_instance;
}

void MidiManager::destroyInstance()
{
	delete s_instance;
	s_instance = nullptr;
}

MidiManager::MidiManager()
{
	m_rescan.setInterval(3000);
	connect(&m_rescan, &QTimer::timeout, this, &MidiManager::rescan);
	m_feedback.setInterval(50);
	connect(&m_feedback, &QTimer::timeout, this, &MidiManager::sendFeedback);
}

MidiManager::~MidiManager()
{
	shutdown();
}

void MidiManager::shutdown()
{
	m_rescan.stop();
	m_feedback.stop();
	if (m_backend)
		m_backend->closeAll();
	m_backend.reset();
	m_open.clear();
}

QStringList MidiManager::devices()
{
	if (!m_backend)
		m_backend = MidiBackend::create(this);
	m_known = m_backend->scan();
	return m_known;
}

void MidiManager::applyDeviceSettings()
{
	const QStringList wanted = OpenMixSettings::get().midiDevices;
	if (wanted.isEmpty() && !m_backend)
		return; /* MIDI isn't used: nothing is opened, nothing runs */
	if (!m_backend)
		m_backend = MidiBackend::create(this);
	m_backend->closeAll();
	m_known = m_backend->scan();
	QStringList open;
	for (const QString &name : wanted)
		if (m_known.contains(name) && m_backend->open(name))
			open << name;
	m_backend->start();
	if (open != m_open)
		obs_log(LOG_INFO, "MIDI: %s",
			open.isEmpty() ? "no controller open"
				       : ("listening to " + open.join(", ")).toUtf8().constData());
	m_open = open;
	if (wanted.isEmpty())
		m_rescan.stop();
	else if (!m_rescan.isActive())
		m_rescan.start();
	for (MidiMapping &m : m_mappings) {
		m.engaged = false;
		m.lastSent = -1;
	}
	const bool faders = std::any_of(m_mappings.begin(), m_mappings.end(), [](const MidiMapping &m) {
		return m.target == MidiTarget::InputFader || m.target == MidiTarget::BusFader;
	});
	if (OpenMixSettings::get().midiFeedback && faders && m_backend->canSend())
		m_feedback.start();
	else
		m_feedback.stop();
	emit devicesChanged();
}

void MidiManager::rescan()
{
	if (!m_backend)
		return;
	const QStringList now = m_backend->scan();
	if (now != m_known) {
		m_known = now;
		applyDeviceSettings(); /* plugged in or out: open again */
	}
}

void MidiManager::setMappings(const QVector<MidiMapping> &maps)
{
	m_mappings = maps;
	for (MidiMapping &m : m_mappings) {
		m.engaged = false;
		m.lastSent = -1;
		m.down = false;
	}
	if (m_backend || !OpenMixSettings::get().midiDevices.isEmpty())
		applyDeviceSettings(); /* feedback on or off */
}

void MidiManager::learn(std::function<void(const MidiControl &)> done)
{
	m_learn = std::move(done);
}

void MidiManager::deliver(const QString &device, const unsigned char *msg, int len)
{
	if (len < 2)
		return;
	const unsigned char st = msg[0] & 0xF0;
	if (st != 0x80 && st != 0x90 && st != 0xB0 && st != 0xE0)
		return;
	QMutexLocker lock(&m_mutex);
	/* a fader sends a stream of values: only the newest one of a run counts */
	if (!m_queue.empty() && (st == 0xB0 || st == 0xE0)) {
		Pending &last = m_queue.back();
		if (last.device == device && last.msg[0] == msg[0] && (st == 0xE0 || last.msg[1] == msg[1])) {
			last.msg[1] = msg[1];
			last.msg[2] = len > 2 ? msg[2] : 0;
			return;
		}
	}
	if (m_queue.size() >= 2000)
		return; /* the main thread is stuck: drop rather than grow */
	Pending p{device, {msg[0], msg[1], (unsigned char)(len > 2 ? msg[2] : 0)}, len};
	m_queue.push_back(p);
	if (!m_drainQueued) {
		m_drainQueued = true;
		QMetaObject::invokeMethod(this, &MidiManager::drain, Qt::QueuedConnection);
	}
}

void MidiManager::drain()
{
	std::vector<Pending> q;
	{
		QMutexLocker lock(&m_mutex);
		q.swap(m_queue);
		m_drainQueued = false;
	}
	for (const Pending &p : q) {
		const unsigned char st = p.msg[0] & 0xF0;
		MidiControl c;
		c.valid = true;
		c.channel = p.msg[0] & 0x0F;
		double v = 0.0;
		bool press = false, release = false;
		switch (st) {
		case 0x90:
			c.kind = MidiKind::Note;
			c.number = p.msg[1];
			v = p.msg[2] / 127.0;
			press = p.msg[2] > 0;
			release = !press;
			break;
		case 0x80:
			c.kind = MidiKind::Note;
			c.number = p.msg[1];
			release = true;
			break;
		case 0xB0:
			c.kind = MidiKind::CC;
			c.number = p.msg[1];
			v = p.msg[2] / 127.0;
			break;
		case 0xE0:
			c.kind = MidiKind::PitchBend;
			v = ((p.msg[2] << 7) | p.msg[1]) / 16383.0;
			break;
		default:
			continue;
		}
		handle(p.device, c, v, press, release);
	}
}

double MidiManager::targetValue(const MidiMapping &m) const
{
	switch (m.target) {
	case MidiTarget::InputFader:
		return ENGINE->inputByKey(m.input) ? ENGINE->volumePercent(m.input) / 100.0 : -1.0;
	case MidiTarget::BusFader:
		return ENGINE->busVolume(m.bus) / 100.0;
	default:
		return -1.0;
	}
}

void MidiManager::applyFader(MidiMapping &m, double v)
{
	const double cur = targetValue(m);
	if (cur < 0)
		return;
	/* moved elsewhere (mouse, API, a fade) since this control last set it: pick up again */
	if (m.engaged && m.lastSet >= 0 && std::fabs(cur - m.lastSet) > 0.02)
		m.engaged = false;
	if (!m.engaged) {
		/* pickup: a fader that isn't where Tallyfox's is takes over once it gets there,
		 * so touching it doesn't make the level jump */
		const bool atLevel = std::fabs(v - cur) <= 0.03;
		const bool crossed = m.lastIn >= 0 && (m.lastIn - cur) * (v - cur) <= 0;
		if (!OpenMixSettings::get().midiPickup || atLevel || crossed)
			m.engaged = true;
	}
	m.lastIn = v;
	if (!m.engaged)
		return;
	if (m.target == MidiTarget::InputFader)
		ENGINE->setVolume(m.input, v * 100.0);
	else
		ENGINE->setBusVolume(m.bus, v * 100.0);
	m.lastSet = targetValue(m);
}

void MidiManager::handle(const QString &device, const MidiControl &c, double v, bool press, bool release)
{
	emit received(c, v, device);
	if (m_learn) {
		if (release)
			return; /* a pad's note off: wait for a press or a move */
		auto done = std::move(m_learn);
		m_learn = nullptr;
		done(c);
		return;
	}
	const uint64_t now = os_gettime_ns();
	for (MidiMapping &m : m_mappings) {
		if (!(m.control == c))
			continue;
		m.lastRxNs = now;
		switch (m.target) {
		case MidiTarget::InputFader:
		case MidiTarget::BusFader:
			if (c.kind != MidiKind::Note)
				applyFader(m, v);
			break;
		case MidiTarget::TBar: {
			if (c.kind == MidiKind::Note)
				break;
			/* a T-bar stays where it was pushed: the next take runs the other way */
			if (!m.engaged) {
				if (v <= 0.05)
					m_tbarFlip = false;
				else if (v >= 0.95)
					m_tbarFlip = true;
				else
					break; /* waits for an end */
				m.engaged = true;
			}
			const double pos = m_tbarFlip ? 1.0 - v : v;
			if (pos >= 0.995) {
				ENGINE->setTBar(1.0);
				m_tbarFlip = !m_tbarFlip;
			} else {
				ENGINE->setTBar(pos);
			}
			break;
		}
		case MidiTarget::Function: {
			bool fire = false;
			if (c.kind == MidiKind::Note) {
				fire = press;
			} else if (c.kind == MidiKind::CC) {
				/* a button sending 127 / 0, or a knob turned past the middle */
				if (!m.down && v >= 0.5) {
					m.down = true;
					fire = true;
				} else if (m.down && v < 0.25) {
					m.down = false;
				}
			}
			if (!fire || m.function.isEmpty())
				break;
			FunctionCall call;
			call.name = m.function;
			call.input = m.input;
			call.value = m.value;
			const FunctionResult r = FUNCTIONS.execute(call);
			if (!r.ok)
				obs_log(LOG_WARNING, "MIDI %s → %s: %s", c.text().toUtf8().constData(),
					m.function.toUtf8().constData(), r.message.toUtf8().constData());
			break;
		}
		}
	}
}

void MidiManager::sendFeedback()
{
	if (!m_backend || !m_backend->canSend())
		return;
	const uint64_t now = os_gettime_ns();
	for (MidiMapping &m : m_mappings) {
		if ((m.target != MidiTarget::InputFader && m.target != MidiTarget::BusFader) || !m.control.valid ||
		    m.control.kind == MidiKind::Note)
			continue;
		/* while a hand is on it, the motor leaves it alone */
		if (m.lastRxNs && now - m.lastRxNs < 400000000ULL)
			continue;
		const double v = targetValue(m);
		if (v < 0)
			continue;
		const bool pb = m.control.kind == MidiKind::PitchBend;
		const int out = (int)std::lround(std::clamp(v, 0.0, 1.0) * (pb ? 16383 : 127));
		if (out == m.lastSent)
			continue;
		m.lastSent = out;
		unsigned char msg[3];
		if (pb) {
			msg[0] = (unsigned char)(0xE0 | m.control.channel);
			msg[1] = (unsigned char)(out & 0x7F);
			msg[2] = (unsigned char)(out >> 7);
		} else {
			msg[0] = (unsigned char)(0xB0 | m.control.channel);
			msg[1] = (unsigned char)m.control.number;
			msg[2] = (unsigned char)out;
		}
		m_backend->send(msg, 3);
		/* the controller now shows it: the fader is where Tallyfox is */
		m.engaged = true;
		m.lastIn = v;
		m.lastSet = v;
	}
}

QString MidiManager::targetText(const MidiMapping &m)
{
	switch (m.target) {
	case MidiTarget::InputFader: {
		Input *in = ENGINE->inputByKey(m.input);
		return QStringLiteral("Input fader: %1").arg(in ? in->title : QStringLiteral("(missing input)"));
	}
	case MidiTarget::BusFader:
		return OpenMixEngine::busLongName(m.bus) + QStringLiteral(" fader");
	case MidiTarget::TBar:
		return QStringLiteral("T-bar");
	default:
		return m.function;
	}
}

void MidiManager::save(obs_data_t *data) const
{
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (const MidiMapping &m : m_mappings) {
		OBSDataAutoRelease o = obs_data_create();
		obs_data_set_bool(o, "valid", m.control.valid);
		obs_data_set_int(o, "kind", (int)m.control.kind);
		obs_data_set_int(o, "channel", m.control.channel);
		obs_data_set_int(o, "number", m.control.number);
		obs_data_set_int(o, "target", (int)m.target);
		obs_data_set_string(o, "input", m.input.toUtf8().constData());
		obs_data_set_int(o, "bus", m.bus);
		obs_data_set_string(o, "function", m.function.toUtf8().constData());
		obs_data_set_string(o, "value", m.value.toUtf8().constData());
		obs_data_array_push_back(arr, o);
	}
	obs_data_set_array(data, "midi_mappings", arr);
}

void MidiManager::load(obs_data_t *data)
{
	QVector<MidiMapping> maps;
	OBSDataArrayAutoRelease arr = data ? obs_data_get_array(data, "midi_mappings") : nullptr;
	for (size_t i = 0; arr && i < obs_data_array_count(arr); i++) {
		OBSDataAutoRelease o = obs_data_array_item(arr, i);
		MidiMapping m;
		m.control.valid = obs_data_get_bool(o, "valid");
		m.control.kind = (MidiKind)std::clamp((int)obs_data_get_int(o, "kind"), 0, 2);
		m.control.channel = std::clamp((int)obs_data_get_int(o, "channel"), 0, 15);
		m.control.number = std::clamp((int)obs_data_get_int(o, "number"), 0, 127);
		m.target = (MidiTarget)std::clamp((int)obs_data_get_int(o, "target"), 0, 3);
		m.input = QString::fromUtf8(obs_data_get_string(o, "input"));
		m.bus = std::clamp((int)obs_data_get_int(o, "bus"), 0, kAudioBuses - 1);
		m.function = QString::fromUtf8(obs_data_get_string(o, "function"));
		m.value = QString::fromUtf8(obs_data_get_string(o, "value"));
		maps.push_back(m);
	}
	setMappings(maps);
}
