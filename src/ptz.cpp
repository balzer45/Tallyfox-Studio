/*
 * Tallyfox Studio - PTZ camera control over VISCA
 *
 * Three ways in: Sony VISCA over IP (UDP 52381, with its 8-byte header and
 * sequence numbers), and plain VISCA bytes over TCP (PTZOptics and most other
 * PTZ cameras, port 5678) or UDP (port 1259).
 */
#include "ptz.hpp"
#include "engine.hpp"

#include <obs.hpp>
#include <obs-module.h>
#include <QDateTime>
#include <algorithm>
#include <cmath>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
static void ptzClose(intptr_t fd)
{
	closesocket((SOCKET)fd);
}
static void ptzNonBlocking(intptr_t fd) /* also: not handed to processes OBS starts (recorders) */
{
	u_long m = 1;
	ioctlsocket((SOCKET)fd, FIONBIO, &m);
	SetHandleInformation((HANDLE)(SOCKET)fd, HANDLE_FLAG_INHERIT, 0);
}
static bool ptzInProgress()
{
	const int e = WSAGetLastError();
	return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
}
#define PTZ_SEND_FLAGS 0
#else
#include <sys/socket.h>
#include <sys/select.h>
#include <poll.h>
#include <netinet/in.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
static void ptzClose(intptr_t fd)
{
	::close((int)fd);
}
static void ptzNonBlocking(intptr_t fd) /* also: not handed to processes OBS starts (recorders) */
{
	fcntl((int)fd, F_SETFL, fcntl((int)fd, F_GETFL, 0) | O_NONBLOCK);
	fcntl((int)fd, F_SETFD, fcntl((int)fd, F_GETFD, 0) | FD_CLOEXEC);
}
static bool ptzInProgress()
{
	return errno == EINPROGRESS || errno == EWOULDBLOCK || errno == EAGAIN;
}
#ifdef MSG_NOSIGNAL
#define PTZ_SEND_FLAGS MSG_NOSIGNAL
#else
#define PTZ_SEND_FLAGS 0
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

using sock_t = decltype(socket(0, 0, 0));

static Ptz *g_ptz = nullptr;

Ptz *Ptz::instance()
{
	if (!g_ptz)
		g_ptz = new Ptz();
	return g_ptz;
}

void Ptz::destroyInstance()
{
	delete g_ptz;
	g_ptz = nullptr;
}

Ptz::Ptz()
{
#ifdef _WIN32
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
	m_pump.setInterval(30);
	connect(&m_pump, &QTimer::timeout, this, [this]() {
		bool waiting = false;
		for (auto it = m_cams.begin(); it != m_cams.end(); ++it) {
			flush(it.key(), it.value());
			waiting |= !it.value().queue.empty();
		}
		if (!waiting)
			m_pump.stop();
	});
	/* a camera input with a preview preset moves there when it is put on Preview */
	connect(ENGINE, &OpenMixEngine::tallyChanged, this, [this]() {
		const QString pv = ENGINE->previewKey();
		if (pv == m_lastPreview)
			return;
		m_lastPreview = pv;
		if (PtzCamera *c = camera(pv); c && c->previewPreset > 0)
			recallPreset(pv, c->previewPreset);
	});
}

Ptz::~Ptz()
{
	for (auto it = m_cams.begin(); it != m_cams.end(); ++it)
		closeSock(it.value());
}

PtzCamera *Ptz::camera(const QString &inputKey)
{
	auto it = m_cams.find(inputKey);
	return it == m_cams.end() || it->host.isEmpty() ? nullptr : &it.value();
}

PtzCamera &Ptz::ensure(const QString &inputKey)
{
	return m_cams[inputKey];
}

void Ptz::removeCamera(const QString &inputKey)
{
	auto it = m_cams.find(inputKey);
	if (it == m_cams.end())
		return;
	closeSock(it.value());
	m_cams.erase(it);
}

void Ptz::changed(const QString &inputKey)
{
	auto it = m_cams.find(inputKey);
	if (it == m_cams.end())
		return;
	closeSock(it.value());
	it->resolvedFor.clear();
	it->seqReset = false;
	it->status.clear();
	emit statusChanged(inputKey);
}

/* ---------------------------------------------------------------- VISCA */

static int scaled(double speed, int lo, int hi)
{
	return std::clamp((int)std::lround(lo + std::clamp(speed, 0.0, 1.0) * (hi - lo)), lo, hi);
}

QByteArray Ptz::viscaMove(int address, Dir d, double speed)
{
	const int vv = scaled(speed, 1, 0x18), ww = scaled(speed, 1, 0x14);
	int p = 3, t = 3; /* 1 left/up, 2 right/down, 3 stop */
	switch (d) {
	case Dir::Up: t = 1; break;
	case Dir::Down: t = 2; break;
	case Dir::Left: p = 1; break;
	case Dir::Right: p = 2; break;
	case Dir::UpLeft: p = 1, t = 1; break;
	case Dir::UpRight: p = 2, t = 1; break;
	case Dir::DownLeft: p = 1, t = 2; break;
	case Dir::DownRight: p = 2, t = 2; break;
	case Dir::Stop: break;
	}
	QByteArray b;
	for (int v : {0x80 + std::clamp(address, 1, 7), 0x01, 0x06, 0x01, vv, ww, p, t, 0xFF})
		b.append((char)v);
	return b;
}

QByteArray Ptz::viscaZoom(int address, int dir, double speed)
{
	const int s = scaled(speed, 0, 7);
	const int code = dir > 0 ? 0x20 | s : dir < 0 ? 0x30 | s : 0x00;
	QByteArray b;
	for (int v : {0x80 + std::clamp(address, 1, 7), 0x01, 0x04, 0x07, code, 0xFF})
		b.append((char)v);
	return b;
}

static QByteArray bytes(std::initializer_list<int> v)
{
	QByteArray b;
	for (int x : v)
		b.append((char)x);
	return b;
}

void Ptz::move(const QString &key, Dir d, double speed)
{
	if (PtzCamera *c = camera(key))
		send(key, viscaMove(c->address, d, speed < 0 ? c->speed : speed));
}

void Ptz::zoom(const QString &key, int dir, double speed)
{
	if (PtzCamera *c = camera(key))
		send(key, viscaZoom(c->address, dir, speed < 0 ? c->speed : speed));
}

void Ptz::focus(const QString &key, int dir, double speed)
{
	PtzCamera *c = camera(key);
	if (!c)
		return;
	const int a = 0x80 + std::clamp(c->address, 1, 7);
	const int s = scaled(speed < 0 ? c->speed : speed, 0, 7);
	if (dir != 0)
		send(key, bytes({a, 0x01, 0x04, 0x38, 0x03, 0xFF})); /* manual focus first */
	send(key, bytes({a, 0x01, 0x04, 0x08, dir > 0 ? 0x20 | s : dir < 0 ? 0x30 | s : 0x00, 0xFF}));
}

void Ptz::focusAuto(const QString &key, bool on)
{
	if (PtzCamera *c = camera(key))
		send(key, bytes({0x80 + std::clamp(c->address, 1, 7), 0x01, 0x04, 0x38, on ? 0x02 : 0x03, 0xFF}));
}

void Ptz::home(const QString &key)
{
	if (PtzCamera *c = camera(key))
		send(key, bytes({0x80 + std::clamp(c->address, 1, 7), 0x01, 0x06, 0x04, 0xFF}));
}

void Ptz::recallPreset(const QString &key, int preset)
{
	if (PtzCamera *c = camera(key))
		send(key, bytes({0x80 + std::clamp(c->address, 1, 7), 0x01, 0x04, 0x3F, 0x02, std::clamp(preset, 0, 254), 0xFF}));
}

void Ptz::storePreset(const QString &key, int preset)
{
	if (PtzCamera *c = camera(key))
		send(key, bytes({0x80 + std::clamp(c->address, 1, 7), 0x01, 0x04, 0x3F, 0x01, std::clamp(preset, 0, 254), 0xFF}));
}

/* ------------------------------------------------------------ network */

void Ptz::closeSock(PtzCamera &c)
{
	if (c.sock >= 0)
		ptzClose(c.sock);
	c.sock = -1;
	c.connected = c.connecting = false;
}

bool Ptz::openSock(PtzCamera &c)
{
	const bool tcp = c.protocol == "visca-tcp";
	const QString key = QStringLiteral("%1:%2:%3").arg(c.host).arg(c.port).arg(tcp);
	if (c.resolvedFor != key || c.addr.isEmpty()) {
		c.addr.clear();
		c.resolvedFor = key;
		addrinfo hints = {};
		hints.ai_family = AF_UNSPEC;
		hints.ai_socktype = tcp ? SOCK_STREAM : SOCK_DGRAM;
		addrinfo *res = nullptr;
		if (getaddrinfo(c.host.toUtf8().constData(), QByteArray::number(c.port).constData(), &hints, &res) != 0 ||
		    !res) {
			c.status = "Can't find " + c.host;
			return false;
		}
		c.addr = QByteArray(reinterpret_cast<const char *>(res->ai_addr), (qsizetype)res->ai_addrlen);
		freeaddrinfo(res);
	}
	if (c.sock >= 0)
		return true;
	const auto *sa = reinterpret_cast<const sockaddr *>(c.addr.constData());
	c.sock = (intptr_t)socket(sa->sa_family, tcp ? SOCK_STREAM : SOCK_DGRAM, 0);
	if (c.sock < 0) {
		c.status = "No network";
		return false;
	}
	ptzNonBlocking(c.sock);
	if (!tcp)
		return true;
#ifdef SO_NOSIGPIPE
	int one = 1;
	setsockopt((int)c.sock, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
	c.connectStarted = QDateTime::currentMSecsSinceEpoch();
	if (::connect((sock_t)c.sock, sa, (socklen_t)c.addr.size()) == 0) {
		c.connected = true;
	} else if (ptzInProgress()) {
		c.connecting = true;
	} else {
		closeSock(c);
		c.status = QStringLiteral("Can't connect to %1:%2").arg(c.host).arg(c.port);
		return false;
	}
	return true;
}

void Ptz::send(const QString &key, const QByteArray &visca)
{
	auto it = m_cams.find(key);
	if (it == m_cams.end())
		return;
	PtzCamera &c = it.value();
	if (c.protocol == "visca-ip") {
		/* Sony VISCA over IP: reset the sequence once, then a header on every command */
		auto header = [&c](int type, const QByteArray &payload) {
			QByteArray h;
			h.append((char)((type >> 8) & 0xff));
			h.append((char)(type & 0xff));
			h.append((char)((payload.size() >> 8) & 0xff));
			h.append((char)(payload.size() & 0xff));
			const quint32 s = c.seq++;
			for (int sh : {24, 16, 8, 0})
				h.append((char)((s >> sh) & 0xff));
			return h + payload;
		};
		if (!c.seqReset) {
			c.seq = 0;
			c.queue.push_back(header(0x0200, QByteArray(1, '\x01')));
			c.seqReset = true;
		}
		c.queue.push_back(header(0x0100, visca));
	} else {
		c.queue.push_back(visca);
	}
	if (c.queue.size() > 64) /* a camera that never answers: keep only the latest */
		c.queue.erase(c.queue.begin(), c.queue.end() - 16);
	flush(key, c);
	if (!c.queue.empty() && !m_pump.isActive())
		m_pump.start();
}

void Ptz::flush(const QString &key, PtzCamera &c)
{
	if (c.queue.empty())
		return;
	const QString before = c.status;
	if (!openSock(c)) {
		c.queue.clear();
		if (before != c.status)
			emit statusChanged(key);
		return;
	}
	const auto *sa = reinterpret_cast<const sockaddr *>(c.addr.constData());
	if (c.protocol != "visca-tcp") {
		for (const QByteArray &p : c.queue)
			sendto((sock_t)c.sock, p.constData(), (int)p.size(), PTZ_SEND_FLAGS, sa, (socklen_t)c.addr.size());
		c.queue.clear();
		c.status = QStringLiteral("Sent to %1:%2").arg(c.host).arg(c.port);
	} else {
		if (c.connecting) {
			if (!socketWritableNow((intptr_t)c.sock)) {
				if (QDateTime::currentMSecsSinceEpoch() - c.connectStarted > 3000) {
					closeSock(c);
					c.queue.clear();
					c.status = QStringLiteral("No answer from %1:%2").arg(c.host).arg(c.port);
					emit statusChanged(key);
				}
				return;
			}
			int err = 0;
			socklen_t len = sizeof(err);
			getsockopt((sock_t)c.sock, SOL_SOCKET, SO_ERROR, (char *)&err, &len);
			if (err) {
				closeSock(c);
				c.queue.clear();
				c.status = QStringLiteral("Can't connect to %1:%2").arg(c.host).arg(c.port);
				emit statusChanged(key);
				return;
			}
			c.connecting = false;
			c.connected = true;
		}
		for (const QByteArray &p : c.queue)
			if (::send((sock_t)c.sock, p.constData(), (int)p.size(), PTZ_SEND_FLAGS) < 0 && !ptzInProgress()) {
				closeSock(c); /* reconnects with the next command */
				c.status = QStringLiteral("Connection to %1:%2 lost").arg(c.host).arg(c.port);
				break;
			}
		c.queue.clear();
		if (c.connected)
			c.status = QStringLiteral("Connected to %1:%2").arg(c.host).arg(c.port);
	}
	if (before != c.status)
		emit statusChanged(key);
}

/* ---------------------------------------------------------- save/load */

void Ptz::save(obs_data_t *data) const
{
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (auto it = m_cams.begin(); it != m_cams.end(); ++it) {
		if (it->host.isEmpty() || !ENGINE->inputByKey(it.key()))
			continue;
		OBSDataAutoRelease o = obs_data_create();
		obs_data_set_string(o, "input", it.key().toUtf8().constData());
		obs_data_set_string(o, "protocol", it->protocol.toUtf8().constData());
		obs_data_set_string(o, "host", it->host.toUtf8().constData());
		obs_data_set_int(o, "port", it->port);
		obs_data_set_int(o, "address", it->address);
		obs_data_set_double(o, "speed", it->speed);
		obs_data_set_int(o, "preview_preset", it->previewPreset);
		obs_data_array_push_back(arr, o);
	}
	obs_data_set_array(data, "ptz", arr);
}

void Ptz::load(obs_data_t *data)
{
	clear();
	if (!data)
		return;
	OBSDataArrayAutoRelease arr = obs_data_get_array(data, "ptz");
	const size_t n = arr ? obs_data_array_count(arr) : 0;
	for (size_t i = 0; i < n; i++) {
		OBSDataAutoRelease o = obs_data_array_item(arr, i);
		PtzCamera &c = m_cams[QString::fromUtf8(obs_data_get_string(o, "input"))];
		c.protocol = QString::fromUtf8(obs_data_get_string(o, "protocol"));
		c.host = QString::fromUtf8(obs_data_get_string(o, "host"));
		c.port = (int)obs_data_get_int(o, "port");
		c.address = std::max(1, (int)obs_data_get_int(o, "address"));
		c.speed = obs_data_get_double(o, "speed");
		c.previewPreset = (int)obs_data_get_int(o, "preview_preset");
	}
	m_lastPreview = ENGINE->previewKey();
}

void Ptz::clear()
{
	for (auto it = m_cams.begin(); it != m_cams.end(); ++it)
		closeSock(it.value());
	m_cams.clear();
	m_pump.stop();
}
