/*
 * Tallyfox Studio - TSL UMD 3.1 / 5.0 tally output
 *
 * Every input is a display: its address is "first address" + input number - 1.
 * Program (including an overlay on Program) is red, Preview is green, and the
 * display text is the input's title. Sent whenever tally changes and once a
 * second so receivers that start later catch up.
 */
#include "tsl-output.hpp"
#include "engine.hpp"

#include <obs.hpp>
#include <obs-module.h>
#include <QDateTime>
#include <QUuid>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
static void sockClose(intptr_t fd)
{
	closesocket((SOCKET)fd);
}
static void sockNonBlocking(intptr_t fd) /* also: not handed to processes OBS starts (recorders) */
{
	u_long m = 1;
	ioctlsocket((SOCKET)fd, FIONBIO, &m);
	SetHandleInformation((HANDLE)(SOCKET)fd, HANDLE_FLAG_INHERIT, 0);
}
static bool inProgress()
{
	const int e = WSAGetLastError();
	return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
}
#define TSL_SEND_FLAGS 0
#else
#include <sys/socket.h>
#include <sys/select.h>
#include <poll.h>
#include <netinet/in.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
static void sockClose(intptr_t fd)
{
	::close((int)fd);
}
static void sockNonBlocking(intptr_t fd) /* also: not handed to processes OBS starts (recorders) */
{
	fcntl((int)fd, F_SETFL, fcntl((int)fd, F_GETFL, 0) | O_NONBLOCK);
	fcntl((int)fd, F_SETFD, fcntl((int)fd, F_GETFD, 0) | FD_CLOEXEC);
}
static bool inProgress()
{
	return errno == EINPROGRESS || errno == EWOULDBLOCK || errno == EAGAIN;
}
#ifdef MSG_NOSIGNAL
#define TSL_SEND_FLAGS MSG_NOSIGNAL
#else
#define TSL_SEND_FLAGS 0
#endif
#endif

/* connect() finished (or failed)? select() on POSIX can't take a socket numbered 1024 or
   higher, which a busy OBS can hand out, so poll() is used there */
static bool socketWritableNow(intptr_t s)
{
#ifdef _WIN32
	fd_set w;
	FD_ZERO(&w);
	FD_SET((SOCKET)s, &w);
	timeval tv = {0, 0};
	return select(0, nullptr, &w, nullptr, &tv) > 0;
#else
	pollfd p = {};
	p.fd = (int)s;
	p.events = POLLOUT;
	return poll(&p, 1, 0) > 0;
#endif
}

static TslOutput *g_tsl = nullptr;

TslOutput *TslOutput::instance()
{
	if (!g_tsl)
		g_tsl = new TslOutput();
	return g_tsl;
}

void TslOutput::destroyInstance()
{
	delete g_tsl;
	g_tsl = nullptr;
}

TslOutput::TslOutput()
{
#ifdef _WIN32
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
	connect(ENGINE, &OpenMixEngine::tallyChanged, this, &TslOutput::scheduleSend);
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, &TslOutput::scheduleSend);
	connect(&m_keepAlive, &QTimer::timeout, this, &TslOutput::sendAll);
}

TslOutput::~TslOutput()
{
	for (auto &d : m_dests)
		closeSock(d.get());
}

/* ------------------------------------------------------------ packets */

QByteArray TslOutput::packet31(int address, bool program, bool preview, const QString &text)
{
	QByteArray p(18, ' ');
	p[0] = (char)(0x80 + (address & 0x7f));
	p[1] = (char)((program ? 0x01 : 0) | (preview ? 0x02 : 0) | 0x30); /* tally 1, tally 2, full brightness */
	QByteArray t = text.toLatin1();
	for (int i = 0; i < 16 && i < t.size(); i++)
		p[2 + i] = (t[i] >= 0x20 && t[i] < 0x7f) ? t[i] : '?';
	return p;
}

static void put16(QByteArray &b, int v)
{
	b.append((char)(v & 0xff));
	b.append((char)((v >> 8) & 0xff));
}

QByteArray TslOutput::packet50(int screen, const std::vector<std::tuple<int, int, QString>> &displays)
{
	bool unicode = false;
	for (const auto &d : displays)
		for (QChar c : std::get<2>(d))
			if (c.unicode() > 0x7e)
				unicode = true;
	QByteArray body;
	body.append((char)0);                  /* VER */
	body.append((char)(unicode ? 1 : 0));  /* FLAGS: text is UTF-16LE */
	put16(body, screen);
	for (const auto &[index, tally, text] : displays) {
		/* RH, text and LH tally the same colour; full brightness */
		const int t = tally & 3;
		put16(body, index);
		put16(body, t | (t << 2) | (t << 4) | (3 << 6));
		QByteArray txt;
		if (unicode) {
			for (QChar c : text)
				put16(txt, c.unicode());
		} else {
			txt = text.toLatin1();
		}
		put16(body, (int)txt.size());
		body.append(txt);
	}
	QByteArray p;
	put16(p, (int)body.size());
	p.append(body);
	return p;
}

QByteArray TslOutput::wrapTcp(const QByteArray &packet)
{
	/* DLE/STX, with DLE bytes in the packet doubled */
	QByteArray out;
	out.append((char)0xFE);
	out.append((char)0x02);
	for (char c : packet) {
		out.append(c);
		if ((unsigned char)c == 0xFE)
			out.append((char)0xFE);
	}
	return out;
}

/* ------------------------------------------------------------- sending */

void TslOutput::scheduleSend()
{
	if (m_pending || m_dests.empty())
		return;
	m_pending = true;
	QTimer::singleShot(0, this, [this]() {
		m_pending = false;
		sendAll();
	});
}

void TslOutput::sendAll()
{
	bool any = false;
	for (auto &d : m_dests)
		any |= d->enabled;
	if (!any)
		return;
	struct Disp {
		int number;
		int tally; /* 0 off, 1 red, 2 green */
		QString text;
	};
	std::vector<Disp> disps;
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		const Tally t = ENGINE->tallyOf(in->key);
		disps.push_back({i + 1, t == Tally::Program ? 1 : t == Tally::Preview ? 2 : 0, in->title});
	}
	for (auto &d : m_dests) {
		if (!d->enabled)
			continue;
		std::vector<QByteArray> packets;
		if (d->protocol == "3.1-udp") {
			for (const Disp &x : disps) {
				const int addr = d->firstAddress + x.number - 1;
				if (addr >= 0 && addr <= 126)
					packets.push_back(packet31(addr, x.tally == 1, x.tally == 2, x.text));
			}
		} else {
			/* a few displays per packet, kept well under the 2048-byte limit */
			std::vector<std::tuple<int, int, QString>> chunk;
			int bytes = 6;
			for (const Disp &x : disps) {
				const QString text = x.text.left(60);
				const int sz = 6 + (int)text.size() * 2;
				if (bytes + sz > 1800 && !chunk.empty()) {
					packets.push_back(packet50(d->screen, chunk));
					chunk.clear();
					bytes = 6;
				}
				chunk.emplace_back(d->firstAddress + x.number - 1, x.tally, text);
				bytes += sz;
			}
			if (!chunk.empty())
				packets.push_back(packet50(d->screen, chunk));
			if (d->protocol == "5.0-tcp")
				for (auto &p : packets)
					p = wrapTcp(p);
		}
		send(d.get(), packets);
	}
}

bool TslOutput::resolve(TslDestination *d, bool tcp)
{
	const QString key = QStringLiteral("%1:%2:%3").arg(d->host).arg(d->port).arg(tcp);
	if (d->resolvedFor == key && !d->addr.isEmpty())
		return true;
	d->addr.clear();
	d->resolvedFor = key;
	addrinfo hints = {};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = tcp ? SOCK_STREAM : SOCK_DGRAM;
	addrinfo *res = nullptr;
	if (getaddrinfo(d->host.toUtf8().constData(), QByteArray::number(d->port).constData(), &hints, &res) != 0 ||
	    !res) {
		d->status = "Can't find " + d->host;
		return false;
	}
	d->addr = QByteArray(reinterpret_cast<const char *>(res->ai_addr), (qsizetype)res->ai_addrlen);
	freeaddrinfo(res);
	return true;
}

void TslOutput::closeSock(TslDestination *d)
{
	if (d->sock >= 0)
		sockClose(d->sock);
	d->sock = -1;
	d->connected = d->connecting = false;
}

void TslOutput::send(TslDestination *d, const std::vector<QByteArray> &packets)
{
	const bool tcp = d->protocol == "5.0-tcp";
	const QString before = d->status;
	if (!resolve(d, tcp)) {
		if (before != d->status)
			emit statusChanged();
		return;
	}
	const auto *sa = reinterpret_cast<const sockaddr *>(d->addr.constData());
	const auto salen = (socklen_t)d->addr.size();

	if (!tcp) {
		if (d->sock < 0) {
			d->sock = (intptr_t)socket(sa->sa_family, SOCK_DGRAM, 0);
			if (d->sock < 0) {
				d->status = "No network";
				emit statusChanged();
				return;
			}
			sockNonBlocking(d->sock);
		}
		for (const QByteArray &p : packets)
			sendto((decltype(socket(0, 0, 0)))d->sock, p.constData(), (int)p.size(), TSL_SEND_FLAGS, sa, salen);
		d->status = QStringLiteral("Sending to %1:%2").arg(d->host).arg(d->port);
		if (before != d->status)
			emit statusChanged();
		return;
	}

	/* TCP: connect without blocking, retry every two seconds */
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	if (d->sock < 0) {
		if (now < d->retryAt)
			return;
		d->retryAt = now + 2000;
		d->sock = (intptr_t)socket(sa->sa_family, SOCK_STREAM, 0);
		if (d->sock < 0)
			return;
		sockNonBlocking(d->sock);
#ifdef SO_NOSIGPIPE
		int one = 1;
		setsockopt((int)d->sock, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
		if (::connect((decltype(socket(0, 0, 0)))d->sock, sa, salen) == 0) {
			d->connected = true;
		} else if (inProgress()) {
			d->connecting = true;
		} else {
			closeSock(d);
			d->status = QStringLiteral("Can't connect to %1:%2").arg(d->host).arg(d->port);
			if (before != d->status)
				emit statusChanged();
			return;
		}
	}
	if (d->connecting) {
		if (!socketWritableNow((intptr_t)d->sock)) {
			if (now > d->retryAt + 3000) { /* gave up waiting */
				closeSock(d);
				d->status = QStringLiteral("No answer from %1:%2").arg(d->host).arg(d->port);
				emit statusChanged();
			}
			return;
		}
		int err = 0;
		socklen_t len = sizeof(err);
		getsockopt((decltype(socket(0, 0, 0)))d->sock, SOL_SOCKET, SO_ERROR, (char *)&err, &len);
		if (err != 0) {
			closeSock(d);
			d->status = QStringLiteral("Can't connect to %1:%2").arg(d->host).arg(d->port);
			if (before != d->status)
				emit statusChanged();
			return;
		}
		d->connecting = false;
		d->connected = true;
	}
	for (const QByteArray &p : packets) {
		if (::send((decltype(socket(0, 0, 0)))d->sock, p.constData(), (int)p.size(), TSL_SEND_FLAGS) < 0 &&
		    !inProgress()) {
			closeSock(d);
			d->status = QStringLiteral("Connection to %1:%2 lost").arg(d->host).arg(d->port);
			emit statusChanged();
			return;
		}
	}
	d->status = QStringLiteral("Connected to %1:%2").arg(d->host).arg(d->port);
	if (before != d->status)
		emit statusChanged();
}

/* ------------------------------------------------------------- manage */

TslDestination *TslOutput::add()
{
	auto d = std::make_unique<TslDestination>();
	d->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	TslDestination *p = d.get();
	m_dests.push_back(std::move(d));
	changed(p);
	return p;
}

void TslOutput::remove(const QString &id)
{
	for (size_t i = 0; i < m_dests.size(); i++)
		if (m_dests[i]->id == id) {
			closeSock(m_dests[i].get());
			m_dests.erase(m_dests.begin() + (std::ptrdiff_t)i);
			break;
		}
	changed(nullptr);
}

void TslOutput::changed(TslDestination *d)
{
	if (d) {
		closeSock(d); /* protocol, host or port may have changed */
		d->resolvedFor.clear();
		d->retryAt = 0;
		d->status = d->enabled ? QString() : QStringLiteral("Off");
	}
	bool any = false;
	for (auto &x : m_dests)
		any |= x->enabled;
	if (any && !m_keepAlive.isActive())
		m_keepAlive.start(1000);
	else if (!any)
		m_keepAlive.stop();
	scheduleSend();
	emit statusChanged();
}

void TslOutput::clear()
{
	for (auto &d : m_dests)
		closeSock(d.get());
	m_dests.clear();
	m_keepAlive.stop();
	emit statusChanged();
}

void TslOutput::save(obs_data_t *data) const
{
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (const auto &d : m_dests) {
		OBSDataAutoRelease o = obs_data_create();
		obs_data_set_string(o, "id", d->id.toUtf8().constData());
		obs_data_set_bool(o, "enabled", d->enabled);
		obs_data_set_string(o, "protocol", d->protocol.toUtf8().constData());
		obs_data_set_string(o, "host", d->host.toUtf8().constData());
		obs_data_set_int(o, "port", d->port);
		obs_data_set_int(o, "first_address", d->firstAddress);
		obs_data_set_int(o, "screen", d->screen);
		obs_data_array_push_back(arr, o);
	}
	obs_data_set_array(data, "tsl", arr);
}

void TslOutput::load(obs_data_t *data)
{
	clear();
	if (!data)
		return;
	OBSDataArrayAutoRelease arr = obs_data_get_array(data, "tsl");
	const size_t n = arr ? obs_data_array_count(arr) : 0;
	for (size_t i = 0; i < n; i++) {
		OBSDataAutoRelease o = obs_data_array_item(arr, i);
		auto d = std::make_unique<TslDestination>();
		d->id = QString::fromUtf8(obs_data_get_string(o, "id"));
		if (d->id.isEmpty())
			d->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		d->enabled = obs_data_get_bool(o, "enabled");
		d->protocol = QString::fromUtf8(obs_data_get_string(o, "protocol"));
		if (d->protocol.isEmpty())
			d->protocol = "5.0-udp";
		d->host = QString::fromUtf8(obs_data_get_string(o, "host"));
		d->port = (int)obs_data_get_int(o, "port");
		d->firstAddress = (int)obs_data_get_int(o, "first_address");
		d->screen = (int)obs_data_get_int(o, "screen");
		m_dests.push_back(std::move(d));
	}
	for (auto &d : m_dests)
		changed(d.get());
}
