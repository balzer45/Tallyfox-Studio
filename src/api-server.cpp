/*
 * Tallyfox Studio - HTTP/TCP remote control API
 */
#include "api-server.hpp"
#include "engine.hpp"
#include "input-delay.hpp"
#include "title-source.hpp"
#include "audio-monitor.hpp"
#include <QDir>
#include "playlist.hpp"
#include "triggers.hpp"
#include "ptz.hpp"
#include "functions.hpp"
#include "outputs.hpp"
#include "plugin-support.h"
#include "web-controller.hpp"
#include "calls.hpp"
#include "replay.hpp"
#include "motion.hpp"
#include "scoreboard.hpp"
#include "jingles.hpp"
#include "production-clock.hpp"
#include "web-thumbs.hpp"
#include "ui/qr-code.hpp"
#include "projects.hpp"
#include "audio-tools.hpp"
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QMap>

#include <obs-frontend-api.h>
#include <QUrl>
#include <QUrlQuery>
#include <QPointer>
#include <future>
#include <chrono>
#include <cstring>
#include <cctype>
#include <cmath>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
using socklen_t = int;
static void closeSock(intptr_t fd)
{
	closesocket((SOCKET)fd);
}
static void setNonBlocking(intptr_t fd) /* also: not handed to processes OBS starts (recorders) */
{
	u_long m = 1;
	ioctlsocket((SOCKET)fd, FIONBIO, &m);
	SetHandleInformation((HANDLE)(SOCKET)fd, HANDLE_FLAG_INHERIT, 0);
}
#define SEND_FLAGS 0
#else
#include <sys/socket.h>
#include <sys/select.h>
#include <poll.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
static void closeSock(intptr_t fd)
{
	::close((int)fd);
}
static void setNonBlocking(intptr_t fd) /* also: not handed to processes OBS starts (recorders) */
{
	int fl = fcntl((int)fd, F_GETFL, 0);
	fcntl((int)fd, F_SETFL, fl | O_NONBLOCK);
	fcntl((int)fd, F_SETFD, fcntl((int)fd, F_GETFD, 0) | FD_CLOEXEC);
}
#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif
#endif

static ApiServer *g_api = nullptr;

ApiServer *ApiServer::instance()
{
	if (!g_api)
		g_api = new ApiServer();
	return g_api;
}

void ApiServer::destroyInstance()
{
	if (g_api) {
		g_api->stop();
		delete g_api;
		g_api = nullptr;
	}
}

ApiServer::ApiServer()
{
#ifdef _WIN32
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
#elif defined(__APPLE__)
	signal(SIGPIPE, SIG_IGN);
#endif
	connect(ENGINE, &OpenMixEngine::tallyChanged, this, &ApiServer::onTally);
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, &ApiServer::onTally);
	connect(&m_stateTimer, &QTimer::timeout, this, &ApiServer::onTally);
	connect(&m_stateTimer, &QTimer::timeout, this, []() { WebThumbs::resolveSources(); });
	m_stateTimer.start(200);
	m_webTimer.setInterval(50);
	connect(&m_webTimer, &QTimer::timeout, this, &ApiServer::webTick);
}

ApiServer::~ApiServer()
{
	stop();
}

void ApiServer::setSettings(const Settings &s)
{
	bool restart = m_running;
	stop();
	m_settings = s;
	FUNCTIONS.allowRemoteLocalOnly = s.allowLocalOnlyFunctions;
	if (restart || s.httpEnabled || s.tcpEnabled)
		start();
}

intptr_t ApiServer::openListener(int port, bool localhostOnly, QString &err)
{
	intptr_t fd = (intptr_t)socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (fd < 0) {
		err = "socket() failed";
		return -1;
	}
	int yes = 1;
	setsockopt((decltype(socket(0, 0, 0)))fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));
	sockaddr_in addr = {};
	addr.sin_family = AF_INET;
	addr.sin_port = htons((uint16_t)port);
	addr.sin_addr.s_addr = htonl(localhostOnly ? INADDR_LOOPBACK : INADDR_ANY);
	if (bind((decltype(socket(0, 0, 0)))fd, (sockaddr *)&addr, sizeof(addr)) != 0) {
		err = QStringLiteral("Port %1 is already in use").arg(port);
		closeSock(fd);
		return -1;
	}
	if (listen((decltype(socket(0, 0, 0)))fd, 16) != 0) {
		err = QStringLiteral("listen() failed on port %1").arg(port);
		closeSock(fd);
		return -1;
	}
	setNonBlocking(fd);
	return fd;
}

void ApiServer::start()
{
	if (m_running)
		return;
	m_lastError.clear();
	FUNCTIONS.allowRemoteLocalOnly = m_settings.allowLocalOnlyFunctions;
	if (m_settings.httpEnabled) {
		m_httpFd = openListener(m_settings.httpPort, m_settings.localhostOnly, m_lastError);
		if (m_httpFd >= 0)
			obs_log(LOG_INFO, "Web API listening on port %d", m_settings.httpPort);
		else
			obs_log(LOG_WARNING, "Web API: %s", m_lastError.toUtf8().constData());
	}
	if (m_settings.tcpEnabled) {
		QString err;
		m_tcpFd = openListener(m_settings.tcpPort, m_settings.localhostOnly, err);
		if (m_tcpFd >= 0)
			obs_log(LOG_INFO, "TCP API listening on port %d", m_settings.tcpPort);
		else {
			obs_log(LOG_WARNING, "TCP API: %s", err.toUtf8().constData());
			m_lastError = m_lastError.isEmpty() ? err : m_lastError + "; " + err;
		}
	}
	if (m_httpFd < 0 && m_tcpFd < 0) {
		emit statusChanged();
		return;
	}
	m_running = true;
	WebThumbs::start();
	m_thread = std::thread([this]() { loop(); });
	emit statusChanged();
}

void ApiServer::stop()
{
	if (m_running) {
		m_running = false;
		if (m_thread.joinable())
			m_thread.join();
		WebThumbs::stop();
	}
	for (auto &c : m_clients)
		closeSock(c.fd);
	m_clients.clear();
	m_webClients = 0;
	if (m_httpFd >= 0)
		closeSock(m_httpFd);
	if (m_tcpFd >= 0)
		closeSock(m_tcpFd);
	m_httpFd = m_tcpFd = -1;
	emit statusChanged();
}

static bool sendAll(intptr_t fd, const std::string &data)
{
	size_t sent = 0;
	int spins = 0;
	while (sent < data.size()) {
		auto n = send((decltype(socket(0, 0, 0)))fd, data.data() + sent, (int)(data.size() - sent), SEND_FLAGS);
		if (n > 0) {
			sent += (size_t)n;
			continue;
		}
		/* non-blocking socket with a full buffer: brief back-off */
		if (++spins > 200)
			return false;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return true;
}

std::string ApiServer::runOnMain(const std::function<std::string()> &fn)
{
	auto promise = std::make_shared<std::promise<std::string>>();
	std::future<std::string> fut = promise->get_future();
	QMetaObject::invokeMethod(
		this, [promise, fn]() { promise->set_value(fn()); }, Qt::QueuedConnection);
	if (fut.wait_for(std::chrono::seconds(3)) != std::future_status::ready)
		return std::string();
	return fut.get();
}

static std::string httpResponse(int code, const char *status, const std::string &type, const std::string &body);

void ApiServer::loop()
{
	while (m_running) {
		/* poll(), not select(): select() can't take a socket numbered 1024 or higher (a busy
		 * OBS can hand those out) and on Windows watches at most 64 */
		std::vector<pollfd> pfds;
		pfds.reserve(m_clients.size() + 2);
		auto addFd = [&](intptr_t fd) {
			if (fd < 0)
				return;
			pollfd p = {};
			p.fd = (decltype(p.fd))fd;
			p.events = POLLIN;
			pfds.push_back(p);
		};
		addFd(m_httpFd);
		addFd(m_tcpFd);
		for (auto &c : m_clients)
			addFd(c.fd);
		auto readable = [&](intptr_t fd) {
			for (const pollfd &p : pfds)
				if ((intptr_t)p.fd == fd)
					return (p.revents & (POLLIN | POLLERR | POLLHUP)) != 0;
			return false;
		};

#ifdef _WIN32
		int r = WSAPoll(pfds.data(), (ULONG)pfds.size(), m_webClients.load() > 0 ? 20 : 50);
#else
		int r = poll(pfds.data(), (nfds_t)pfds.size(), m_webClients.load() > 0 ? 20 : 50);
#endif

		/* broadcast queued pushes (tally / activators) */
		{
			std::vector<Push> pushes;
			{
				std::lock_guard<std::mutex> lock(m_pushMutex);
				pushes.swap(m_pushes);
			}
			for (auto &p : pushes)
				for (auto &c : m_clients) {
					if (p.to == 2 || p.to == 3) {
						if (c.web && (p.to == 2 || !c.lite))
							c.out += p.text;
					} else if (c.kind == Kind::Tcp && ((p.to == 1 && c.tally) || (p.to == 0 && c.acts))) {
						sendAll(c.fd, p.text);
					}
				}
		}
		/* web streams: send what the socket takes now, never wait on a slow page; one that
		 * falls far behind is dropped (it reconnects and gets the whole state again) */
		for (size_t i = 0; i < m_clients.size();) {
			Client &c = m_clients[i];
			bool drop = false;
			if (c.web && !c.out.empty()) {
				auto n = send((decltype(socket(0, 0, 0)))c.fd, c.out.data(), (int)std::min<size_t>(c.out.size(), 1 << 20),
					      SEND_FLAGS);
				if (n > 0)
					c.out.erase(0, (size_t)n);
				drop = c.out.size() > (2u << 20);
			}
			if (drop) {
				closeSock(c.fd);
				m_webClients--;
				if (!c.lite)
					m_fastClients--;
				m_clients.erase(m_clients.begin() + i);
			} else {
				i++;
			}
		}
		if (r <= 0)
			continue;

		auto acceptOn = [&](intptr_t lfd, Kind kind) {
			if (lfd < 0 || !readable(lfd))
				return;
			sockaddr_in addr;
			socklen_t len = sizeof(addr);
			intptr_t cfd = (intptr_t)accept((decltype(socket(0, 0, 0)))lfd, (sockaddr *)&addr, &len);
			if (cfd < 0)
				return;
			setNonBlocking(cfd);
#ifdef SO_NOSIGPIPE
			int one = 1;
			setsockopt((int)cfd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
			int nd = 1;
			setsockopt((decltype(socket(0, 0, 0)))cfd, IPPROTO_TCP, TCP_NODELAY, (const char *)&nd, sizeof(nd));
			if (m_clients.size() > 64) {
				closeSock(cfd);
				return;
			}
			m_clients.push_back({cfd, kind, std::string()});
		};
		acceptOn(m_httpFd, Kind::Http);
		acceptOn(m_tcpFd, Kind::Tcp);

		for (size_t i = 0; i < m_clients.size();) {
			Client &c = m_clients[i];
			bool drop = false;
			if (readable(c.fd)) {
				char buf[4096];
				auto n = recv((decltype(socket(0, 0, 0)))c.fd, buf, sizeof(buf), 0);
				if (n <= 0) {
					drop = true;
				} else {
					c.buffer.append(buf, (size_t)n);
					if (c.buffer.size() > 1024 * 1024)
						drop = true;
				}
			}
			if (!drop && c.kind == Kind::Http) {
				size_t hdrEnd = c.buffer.find("\r\n\r\n");
				if (hdrEnd != std::string::npos) {
					/* wait for a POST body if one is announced */
					size_t bodyLen = 0;
					std::string lower = c.buffer.substr(0, hdrEnd);
					for (auto &ch : lower)
						ch = (char)tolower((unsigned char)ch);
					size_t cl = lower.find("content-length:");
					bool badLength = false;
					if (cl != std::string::npos) {
						/* digits only, and no more than the 1 MB a request may hold (a
						 * negative or huge length would wrap the sum below) */
						const char *p = lower.c_str() + cl + 15;
						while (*p == ' ' || *p == '\t')
							p++;
						char *end = nullptr;
						const unsigned long long n = isdigit((unsigned char)*p) ? strtoull(p, &end, 10) : 0;
						badLength = !end || n > (1u << 20);
						bodyLen = badLength ? 0 : (size_t)n;
					}
					if (badLength && !c.web) {
						sendAll(c.fd, httpResponse(400, "Bad Request", "text/plain", "Bad Content-Length"));
						drop = true;
					} else if (c.buffer.size() >= hdrEnd + 4 + bodyLen && !c.web) {
						if (c.buffer.compare(0, 12, "GET /events ") == 0 ||
						    c.buffer.compare(0, 12, "GET /events?") == 0) {
							/* Server-Sent Events: stays open, gets the state now */
							std::string st = runOnMain([this]() {
								if (m_webClients.load() > 0 && !m_webTimer.isActive())
									m_webTimer.start();
								return ApiServer::stateJson().toStdString();
							});
							c.web = true;
							/* Companion and the like: the state when it changes, nothing more */
							c.lite = c.buffer.compare(0, 12, "GET /events?") == 0 &&
								 c.buffer.find("lite=1", 12) < c.buffer.find(" HTTP/");
							c.buffer.clear();
							m_webClients++;
							if (!c.lite)
								m_fastClients++;
							c.out = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
								"Cache-Control: no-cache\r\nConnection: keep-alive\r\n"
								"Access-Control-Allow-Origin: *\r\nX-Accel-Buffering: no\r\n\r\n"
								"retry: 1000\n\nevent: state\ndata: " +
								st + "\n\n";
							QMetaObject::invokeMethod(this, [this]() {
								if (!m_webTimer.isActive())
									m_webTimer.start();
							}, Qt::QueuedConnection);
						} else {
							std::string resp = handleHttp(c.buffer);
							sendAll(c.fd, resp);
							drop = true;
						}
					} else if (c.web) {
						c.buffer.clear(); /* a stream sends nothing more */
					}
				}
			} else if (!drop && c.kind == Kind::Tcp) {
				size_t nl;
				while (!drop && (nl = c.buffer.find('\n')) != std::string::npos) {
					std::string line = c.buffer.substr(0, nl);
					c.buffer.erase(0, nl + 1);
					if (!line.empty() && line.back() == '\r')
						line.pop_back();
					if (line.empty())
						continue;
					bool quit = false;
					std::string resp = handleTcpLine(c, line, quit);
					if (!resp.empty())
						sendAll(c.fd, resp);
					if (quit)
						drop = true;
				}
			}
			if (drop) {
				closeSock(c.fd);
				if (c.web) {
					m_webClients--;
					if (!c.lite)
						m_fastClients--;
				}
				m_clients.erase(m_clients.begin() + i);
			} else {
				i++;
			}
		}
	}
}

/* ------------------------------------------------------------------ */
/* state                                                              */

static QString esc(const QString &s)
{
	return s.toHtmlEscaped();
}

static QString inputTypeName(Input *in)
{
	QString t = in->typeId();
	if (t == "ndi_source")
		return "NDI";
	if (Playlists::isList(in))
		return "VideoList";
	if (t == "ffmpeg_source" || t == "vlc_source")
		return "Video";
	if (t == "image_source" || t.startsWith("slideshow"))
		return "Image";
	if (t == "browser_source")
		return "Browser";
	if (t.startsWith("color_source"))
		return "Colour";
	if (t.startsWith("text_") || t == TALLYFOX_TITLE_SOURCE_ID)
		return "GT";
	if (t.startsWith("decklink"))
		return "Capture";
	if (t.contains("capture") || t.contains("v4l2") || t.contains("dshow"))
		return "Capture";
	if (t.contains("audio") || t.contains("wasapi") || t.contains("pulse") || t.contains("coreaudio"))
		return "Audio";
	return t;
}

static QString mediaStateName(obs_media_state s)
{
	switch (s) {
	case OBS_MEDIA_STATE_PLAYING:
		return "Running";
	case OBS_MEDIA_STATE_PAUSED:
		return "Paused";
	case OBS_MEDIA_STATE_BUFFERING:
	case OBS_MEDIA_STATE_OPENING:
		return "Opening";
	case OBS_MEDIA_STATE_ENDED:
	case OBS_MEDIA_STATE_STOPPED:
		return "Completed";
	default:
		return "Running";
	}
}

static QString boolStr(bool b)
{
	return b ? "True" : "False";
}

/* vMix effect names, so the Companion module's transition feedbacks match */
static QString vmixEffectName(const QString &type)
{
	if (type == "cut_transition")
		return "Cut";
	if (type == "fade_transition")
		return "Fade";
	if (type == "swipe_transition")
		return "Merge";
	if (type == "slide_transition")
		return "Slide";
	if (type == "wipe_transition")
		return "Wipe";
	if (type == "obs_stinger_transition")
		return "Stinger1";
	if (type == "fade_to_color_transition")
		return "FadeToColour";
	return OpenMixEngine::transitionDisplayName(type);
}

/* main thread only: when the OBS recording started (0 = not recording) */
static qint64 s_recStartMs = 0;

static void updateRecordingClock()
{
	bool rec = OUTPUTS->recordButtonActive();
	if (rec && !s_recStartMs)
		s_recStartMs = QDateTime::currentMSecsSinceEpoch();
	else if (!rec)
		s_recStartMs = 0;
}

static QString outputState(ExternalOutput *o)
{
	if (OUTPUTS->isReconnecting(o->id))
		return "RECONNECTING";
	if (OUTPUTS->isActive(o->id))
		return "LIVE";
	if (!o->lastError.isEmpty())
		return "ERROR";
	return "OFF";
}

/* vMix numbers fullscreen and external outputs separately */
static QString vmixOutputType(const ExternalOutput *o)
{
	return o->kind == "display" ? QStringLiteral("fullscreen") : QStringLiteral("output");
}

static int vmixOutputNumber(int index)
{
	ExternalOutput *o = OUTPUTS->at(index);
	int n = 0;
	for (int i = 0; i <= index; i++)
		if (vmixOutputType(OUTPUTS->at(i)) == vmixOutputType(o))
			n++;
	return n;
}

/* return feed's picture as a vMix call video source */
static QString callVideoSourceName(const QString &feed)
{
	if (feed == "program")
		return "Output1";
	if (feed == "clean")
		return "Output2";
	if (feed == "preview")
		return "Output3";
	if (feed == "multiview")
		return "Output4";
	return "None";
}

static QString busAudioName(int bus)
{
	return bus == 0 ? QStringLiteral("Master") : QStringLiteral("Bus") + OpenMixEngine::busName(bus);
}

/* Status text fields of the "OMStatus" pseudo-input: readable in Companion as
 * $(vmix:input_omstatus_layer_<field>_titletext) with "Input Title Variables by name" ticked. */
static QList<QPair<QString, QString>> statusFields()
{
	auto *e = ENGINE;
	QList<QPair<QString, QString>> f;
	auto title = [e](const QString &key) {
		Input *in = key.isEmpty() ? nullptr : e->inputByKey(key);
		return in ? in->title : QString();
	};
	f << qMakePair(QStringLiteral("program"), title(e->programKey()));
	f << qMakePair(QStringLiteral("preview"), title(e->previewKey()));
	f << qMakePair(QStringLiteral("ftb"), QString(e->isFadedToBlack() ? "ON" : "OFF"));
	f << qMakePair(QStringLiteral("transitioning"), QString(e->isTransitioning() ? "ON" : "OFF"));
	f << qMakePair(QStringLiteral("rec"), QString(OUTPUTS->recordButtonActive() ? "ON" : "OFF"));
	f << qMakePair(QStringLiteral("rectime"), QString::number(s_recStartMs ? (QDateTime::currentMSecsSinceEpoch() - s_recStartMs) / 1000 : 0));
	f << qMakePair(QStringLiteral("stream"), QString(OUTPUTS->streamButtonActive() ? "ON" : "OFF"));
	f << qMakePair(QStringLiteral("vcam"), QString(obs_frontend_virtualcam_active() ? "ON" : "OFF"));
	f << qMakePair(QStringLiteral("multicorder"), QString(OUTPUTS->multiCorderActive() ? "ON" : "OFF"));
	f << qMakePair(QStringLiteral("external"), QString(OUTPUTS->anyActive() ? "ON" : "OFF"));
	for (int i = 0; i < OUTPUTS->count(); i++) {
		ExternalOutput *o = OUTPUTS->at(i);
		QString n = QString::number(i + 1);
		f << qMakePair("out" + n, outputState(o));
		f << qMakePair("out" + n + "name", o->name);
		f << qMakePair("out" + n + "feed", ExternalOutputManager::feedLabel(o->feed));
		f << qMakePair("out" + n + "rec", QString(OUTPUTS->isRecording(o->id) ? "ON" : "OFF"));
		f << qMakePair("out" + n + "status", OUTPUTS->statusText(o->id));
	}
	for (int ch = 0; ch < kMaxOverlayChannels; ch++) {
		QString n = QString::number(ch + 1);
		const OverlayChannel &oc = e->overlay(ch);
		bool used = ch < e->overlayChannelCount();
		QString t = used ? title(oc.inputKey) : QString();
		f << qMakePair("ov" + n, t.isEmpty() ? QStringLiteral("OFF") : t);
		f << qMakePair("ov" + n + "on", QString(t.isEmpty() ? "OFF" : "ON"));
		f << qMakePair("ov" + n + "pos", QString(oc.pip ? "PIP" : "FULLSCREEN"));
		f << qMakePair("ov" + n + "last", title(oc.lastInputKey));
	}
	for (int i = 0; i < kTransitionButtons; i++) {
		TransitionSlot &t = e->transitionSlot(i);
		QString n = QString::number(i + 1);
		f << qMakePair("t" + n + "effect", vmixEffectName(t.type));
		f << qMakePair("t" + n + "dur", QString::number(t.durationMs));
	}
	int callNo = 0;
	for (int i = 0; i < e->inputCount(); i++) {
		Input *in = e->inputAt(i);
		if (!Calls::isCall(in))
			continue;
		QString n = QString::number(++callNo);
		f << qMakePair("call" + n, in->title);
		f << qMakePair("call" + n + "return", Calls::returnStatus(in->key));
	}
	return f;
}

QString ApiServer::stateXml()
{
	updateRecordingClock();
	auto *e = ENGINE;
	QString x;
	x.reserve(4096);
	double canvasW = 1920, canvasH = 1080;
	{
		obs_video_info ovi;
		if (obs_get_video_info(&ovi)) {
			canvasW = ovi.base_width;
			canvasH = ovi.base_height;
		}
	}
	/* Root element / version follow the vMix API schema so existing
	 * control surfaces parse it. */
	x += "<vmix><version>27.0.0.0</version><edition>Tallyfox Studio</edition><preset></preset><inputs>";
	for (int i = 0; i < e->inputCount(); i++) {
		Input *in = e->inputAt(i);
		obs_media_state ms = obs_source_media_get_state(in->source);
		int64_t pos = obs_source_media_get_time(in->source);
		int64_t dur = obs_source_media_get_duration(in->source);
		x += QStringLiteral("<input key=\"%1\" number=\"%2\" type=\"%3\" title=\"%4\" shortTitle=\"%4\" "
				    "state=\"%5\" position=\"%6\" duration=\"%7\" loop=\"%8\" muted=\"%9\" "
				    "volume=\"%10\" balance=\"%17\" solo=\"%14\" audiobusses=\"%13\" "
				    "meterF1=\"%11\" meterF2=\"%12\" gainDb=\"%15\" autoGain=\"%16\" frameDelay=\"%18\" "
				    "videoDelay=\"%19\" audioDelay=\"%20\" overlayAudio=\"%21\" duck=\"%22\" duckDb=\"%23\" trimDb=\"%24\" channelsIn=\"%25\" channelsOut=\"%26\">")
			     .arg(in->key)
			     .arg(i + 1)
			     .arg(Calls::isCall(in) ? QStringLiteral("VideoCall") : inputTypeName(in))
			     .arg(esc(in->title))
			     .arg(mediaStateName(ms))
			     .arg(pos)
			     .arg(dur)
			     .arg(boolStr(in->loop))
			     .arg(boolStr(e->isMuted(in->key)))
			     .arg(e->volumePercent(in->key), 0, 'f', 2)
			     .arg(std::pow(10.0, in->levels->peakL.load() / 20.0), 0, 'f', 4)
			     .arg(std::pow(10.0, in->levels->peakR.load() / 20.0), 0, 'f', 4)
			     .arg(OpenMixEngine::busMaskString(in->audioBuses))
			     .arg(boolStr(AUDIOMON->isListening("input:" + in->key)))
			     .arg(in->autoGain ? in->autoGainDb : 0.0f, 0, 'f', 1)
			     .arg(boolStr(in->autoGain))
			     .arg(obs_source_get_balance_value(in->source) * 2.0f - 1.0f, 0, 'f', 2)
			     .arg(InputDelay::msToFrames(InputDelay::videoMs(in->source)))
			     .arg(InputDelay::videoMs(in->source))
			     .arg(InputDelay::audioMs(in->source))
			     .arg(boolStr(in->overlayAudio))
			     .arg(Ducking::roleName(in->duckRole))
			     .arg(e->duckDb(in->key), 0, 'f', 1)
			     .arg(in->trimDb, 0, 'f', 1)
			     .arg(QString::fromLatin1(InputTrim::maskName(in->chIn)))
			     .arg(QString::fromLatin1(InputTrim::maskName(in->chOut)));
		if (Calls::isCall(in)) {
			/* vMix call attributes go before the closing '>' */
			Calls::Info ci = Calls::info(in);
			ExternalOutput *ro = ci.returnOutput.isEmpty() ? nullptr : OUTPUTS->byId(ci.returnOutput);
			QString call = QStringLiteral(" callPassword=\"%1\" callConnected=\"%2\" callVideoSource=\"%3\" callAudioSource=\"%4\">")
					       .arg(esc(ci.password), boolStr(ro && OUTPUTS->isActive(ro->id)),
						    ro ? callVideoSourceName(ro->feed) : QStringLiteral("None"),
						    ro ? busAudioName((int)obs_data_get_int(ro->settings, "audio_bus"))
						       : QStringLiteral("Master"));
			x.chop(1);
			x += call;
		}
		if (in->motionRec) {
			/* a nanny cam: recording now, and its clips since Tallyfox started */
			const Motion::State ms = Motion::state(in->key);
			x.chop(1);
			x += QStringLiteral(" nannyCam=\"True\" motionRecording=\"%1\" motionClips=\"%2\">")
				     .arg(boolStr(ms.recording))
				     .arg(ms.clips);
		}
		const bool isList = Playlists::isList(in);
		if (isList) {
			/* vMix's selectedIndex, plus Tallyfox's Auto Next / Auto First */
			x.chop(1);
			x += QStringLiteral(" selectedIndex=\"%1\" autoNext=\"%2\" autoFirst=\"%3\">")
				     .arg(PLAYLISTS->current(in->key) + 1)
				     .arg(boolStr(PLAYLISTS->autoNext(in->key)), boolStr(PLAYLISTS->autoFirst(in->key)));
		}
		x += esc(in->title);
		if (isList) {
			/* vMix's list, plus each item's check box and length */
			const QVector<ListItem> items = PLAYLISTS->items(in->key);
			const int cur = PLAYLISTS->current(in->key);
			x += "<list>";
			for (int k = 0; k < items.size(); k++)
				x += QStringLiteral("<item%1 enabled=\"%2\" duration=\"%3\">%4</item>")
					     .arg(k == cur ? QStringLiteral(" selected=\"true\"") : QString())
					     .arg(boolStr(items[k].on))
					     .arg(std::max<int64_t>(items[k].durMs, 0))
					     .arg(esc(QDir::toNativeSeparators(items[k].path)));
			x += "</list>";
		}
		for (int l = 0; l < kMaxLayers; l++) {
			const InputLayer &L = in->layers[l];
			Input *li = e->inputByKey(L.inputKey);
			if (!li)
				continue;
			/* vMix layer geometry: pan/zoom (pan 1 = half the canvas, Y up), pixel rect, crop 0..1 */
			const double sw = std::max<uint32_t>(obs_source_get_width(li->source), 1);
			const double sh = std::max<uint32_t>(obs_source_get_height(li->source), 1);
			x += QStringLiteral("<overlay index=\"%1\" key=\"%2\"><position panX=\"%3\" panY=\"%4\" zoomX=\"%5\" "
					    "zoomY=\"%6\" x=\"%7\" y=\"%8\" width=\"%9\" height=\"%10\"/>"
					    "<crop X1=\"%11\" X2=\"%12\" Y1=\"%13\" Y2=\"%14\"/></overlay>")
				     .arg(l)
				     .arg(li->key)
				     .arg((L.x + L.w / 2 - 0.5) * 2, 0, 'f', 3)
				     .arg(-(L.y + L.h / 2 - 0.5) * 2, 0, 'f', 3)
				     .arg(L.w, 0, 'f', 3)
				     .arg(L.h, 0, 'f', 3)
				     .arg(qRound(L.x * canvasW))
				     .arg(qRound(L.y * canvasH))
				     .arg(qRound(L.w * canvasW))
				     .arg(qRound(L.h * canvasH))
				     .arg(L.cropL / sw, 0, 'f', 3)
				     .arg(1.0 - L.cropR / sw, 0, 'f', 3)
				     .arg(L.cropT / sh, 0, 'f', 3)
				     .arg(1.0 - L.cropB / sh, 0, 'f', 3);
		}
		/* vMix 27 input position (Tallyfox has zoom and pan; crop and colour correction stay neutral) */
		x += QStringLiteral("<position panX=\"%1\" panY=\"%2\" zoomX=\"%3\" zoomY=\"%3\"/>")
			     .arg(in->panX, 0, 'f', 3)
			     .arg(in->panY, 0, 'f', 3)
			     .arg(in->zoom, 0, 'f', 3);
		OBSDataAutoRelease s = obs_source_get_settings(in->source);
		if (TitleSource::isTitle(in->source)) {
			/* designed title: every field, as vMix GT titles list them */
			const TitleDoc d = TitleSource::doc(in->source);
			int idx = 0;
			for (int i = 0; i < (int)d.elements.size(); i++) {
				const TitleElement &el = d.elements[(size_t)i];
				if (!el.isField())
					continue;
				if (el.type == TitleElement::Type::Image)
					x += QStringLiteral("<image index=\"%1\" name=\"%2.Source\">%3</image>")
						     .arg(idx++)
						     .arg(esc(el.name), esc(el.image));
				else
					x += QStringLiteral("<text index=\"%1\" name=\"%2.Text\">%3</text>")
						     .arg(idx++)
						     .arg(esc(el.name), esc(TitleSource::textNow(in->source, i)));
			}
		} else if (obs_data_has_user_value(s, "text"))
			x += QStringLiteral("<text index=\"0\" name=\"Text\">%1</text>")
				     .arg(esc(QString::fromUtf8(obs_data_get_string(s, "text"))));
		x += "</input>";
	}
	{
		/* Tallyfox status, as the text fields of a title input (never on air, not in TALLY) */
		const int n = e->inputCount() + 1;
		x += QStringLiteral("<input key=\"openmix-status\" number=\"%1\" type=\"GT\" title=\"OMStatus\" "
				    "shortTitle=\"OMStatus\" state=\"Paused\" position=\"0\" duration=\"0\" loop=\"False\">OMStatus")
			     .arg(n);
		int idx = 0;
		for (auto &fv : statusFields())
			x += QStringLiteral("<text index=\"%1\" name=\"%2\">%3</text>").arg(idx++).arg(fv.first, esc(fv.second));
		x += "</input>";
	}
	x += "</inputs><overlays>";
	for (int ch = 0; ch < kMaxOverlayChannels; ch++) {
		int n = ch < e->overlayChannelCount() ? e->indexOf(e->overlay(ch).inputKey) + 1 : 0;
		const OverlayChannel &oc = ENGINE->overlay(ch);
		const QString pos = oc.pip ? QStringLiteral(" position=\"PIP\" x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\"")
						     .arg(oc.x * 100, 0, 'f', 1)
						     .arg(oc.y * 100, 0, 'f', 1)
						     .arg(oc.w * 100, 0, 'f', 1)
						     .arg(oc.h * 100, 0, 'f', 1)
					   : QStringLiteral(" position=\"Fullscreen\"");
		x += n > 0 ? QStringLiteral("<overlay number=\"%1\"%3>%2</overlay>").arg(ch + 1).arg(n).arg(pos)
			   : QStringLiteral("<overlay number=\"%1\"%2 />").arg(ch + 1).arg(pos);
	}
	x += "</overlays>";
	x += QStringLiteral("<preview>%1</preview><active>%2</active>")
		     .arg(e->indexOf(e->previewKey()) + 1)
		     .arg(e->indexOf(e->programKey()) + 1);
	x += QStringLiteral("<fadeToBlack>%1</fadeToBlack>").arg(boolStr(e->isFadedToBlack()));
	x += QStringLiteral("<ducking talking=\"%2\">%1</ducking>")
		     .arg(boolStr(e->duckingEnabled()), boolStr(e->voiceTalking()));
	{
		/* the production clock: what each part shows now; phase = Normal, Warning or Over */
		const ProductionClock::Snapshot pc = PRODCLOCK->snapshot();
		auto phase = [](ProductionClock::Phase p) {
			return p == ProductionClock::Phase::Over ? "Over" : p == ProductionClock::Phase::Warning ? "Warning" : "Normal";
		};
		x += QStringLiteral("<productionClock time=\"%1\" show=\"%2\" showRunning=\"%3\" target=\"%4\" "
				    "targetTime=\"%5\" targetName=\"%6\" targetPhase=\"%7\" segment=\"%8\" "
				    "segmentRunning=\"%9\" segmentName=\"%10\" segmentPhase=\"%11\" />")
			     .arg(esc(PRODCLOCK->text("time", QString())), PRODCLOCK->text("show", QString()),
				  boolStr(pc.showRunning), pc.hasTarget ? PRODCLOCK->text("target", QString()) : QString(),
				  pc.hasTarget ? pc.target.toString("HH:mm:ss") : QString(), esc(pc.targetName),
				  QString(phase(pc.targetPhase())), PRODCLOCK->text("segment", QString()), boolStr(pc.segRunning))
			     .arg(esc(pc.segName), QString(phase(pc.segPhase())));
	}
	x += "<transitions>";
	for (int i = 0; i < kTransitionButtons; i++) {
		TransitionSlot &t = e->transitionSlot(i);
		x += QStringLiteral("<transition number=\"%1\" effect=\"%2\" duration=\"%3\"/>")
			     .arg(i + 1)
			     .arg(esc(vmixEffectName(t.type)))
			     .arg(t.durationMs);
	}
	x += "</transitions>";
	{
		QStringList ch;
		bool anyStream = obs_frontend_streaming_active();
		ch << QStringLiteral(" channel1=\"%1\"").arg(boolStr(anyStream));
		int c = 2;
		for (int i = 0; i < OUTPUTS->count() && c <= 5; i++) {
			ExternalOutput *o = OUTPUTS->at(i);
			if (o->kind != "stream")
				continue;
			bool on = OUTPUTS->isActive(o->id);
			anyStream = anyStream || on;
			ch << QStringLiteral(" channel%1=\"%2\"").arg(c++).arg(boolStr(on));
		}
		QString recFile;
		if (const QString f = OUTPUTS->recordButtonFile(); !f.isEmpty())
			recFile = QDir::toNativeSeparators(f);
		x += QStringLiteral("<recording duration=\"%1\"%6>%2</recording><external>%3</external><streaming%4>%5</streaming>")
			     .arg(s_recStartMs ? (QDateTime::currentMSecsSinceEpoch() - s_recStartMs) / 1000 : 0)
			     .arg(boolStr(OUTPUTS->recordButtonActive()))
			     .arg(boolStr(OUTPUTS->anyActive()))
			     .arg(ch.join(QString()))
			     .arg(boolStr(anyStream))
			     .arg(recFile.isEmpty() ? QString() : QStringLiteral(" filename1=\"%1\"").arg(esc(recFile)));
	}
	x += "<outputs>";
	bool fullscreenOn = false;
	for (int i = 0; i < OUTPUTS->count(); i++) {
		ExternalOutput *o = OUTPUTS->at(i);
		QStringList ov;
		uint32_t mask = OUTPUTS->effectiveOverlayMask(o);
		for (int ch = 0; ch < e->overlayChannelCount(); ch++)
			if (mask & (1u << ch))
				ov << QString::number(ch + 1);
		const bool active = OUTPUTS->isActive(o->id);
		if (o->kind == "display" && active)
			fullscreenOn = true;
		/* vMix fields (type/number/source/inputNumber/ndi/srt) first, Tallyfox extras after */
		QString source = "Output", inputNumber;
		if (o->feed == "preview")
			source = "Preview";
		else if (o->feed == "multiview")
			source = "MultiView";
		else if (o->feed.startsWith("input:")) {
			source = "Input";
			inputNumber = QString::number(e->indexOf(o->feed.mid(6)) + 1);
		}
		const bool srt = o->kind == "stream" &&
				 QString::fromUtf8(obs_data_get_string(o->settings, "protocol")).compare("srt", Qt::CaseInsensitive) == 0;
		x += QStringLiteral("<output type=\"%1\" number=\"%2\" source=\"%3\"%4 ndi=\"%5\" srt=\"%6\" index=\"%7\" ")
			     .arg(vmixOutputType(o))
			     .arg(vmixOutputNumber(i))
			     .arg(source, inputNumber.isEmpty() ? QString() : QStringLiteral(" inputNumber=\"%1\"").arg(inputNumber),
				  boolStr(o->kind == "ndi"), boolStr(srt))
			     .arg(i + 1);
		x += QStringLiteral("name=\"%1\" kind=\"%2\" feed=\"%3\" overlays=\"%4\" "
				    "active=\"%5\" state=\"%12\" kbps=\"%6\" status=\"%7\" audio=\"%8\" recording=\"%9\" recordingStatus=\"%10\" id=\"%11\"/>")
			     .arg(esc(o->name), esc(o->kind), esc(ExternalOutputManager::feedLabel(o->feed)),
				  ov.join('+'), boolStr(active))
			     .arg(qRound(o->kbps))
			     .arg(esc(OUTPUTS->statusText(o->id)))
			     .arg(!ExternalOutputManager::carriesAudio(o) ? QString()
				  : !ExternalOutputManager::audioInputKey(o).isEmpty()
					  ? esc(QStringLiteral("Input %1")
							.arg(ENGINE->indexOf(ExternalOutputManager::audioInputKey(o)) + 1))
					  : OpenMixEngine::busMaskString(
						    o->kind == "record"
							    ? (uint32_t)obs_data_get_int(o->settings, "audio_buses")
							    : 1u << obs_data_get_int(o->settings, "audio_bus")))
			     .arg(boolStr(OUTPUTS->isRecording(o->id)))
			     .arg(esc(OUTPUTS->recordingStatusText(o->id)), esc(o->id), outputState(o));
	}
	x += "</outputs>";
	x += QStringLiteral("<playList>False</playList><multiCorder>%1</multiCorder><fullscreen>%2</fullscreen>")
		     .arg(boolStr(OUTPUTS->multiCorderActive()), boolStr(fullscreenOn));
	x += "<audio>";
	for (int b = 0; b < kAudioBuses; b++) {
		auto lv = ENGINE->busLevels(b);
		x += QStringLiteral("<%1 volume=\"%5\" muted=\"%6\" meterF1=\"%2\" meterF2=\"%3\"%4/>")
			     .arg(b == 0 ? QStringLiteral("master") : QStringLiteral("bus") + OpenMixEngine::busName(b))
			     .arg(std::pow(10.0, lv->peakL.load() / 20.0), 0, 'f', 4)
			     .arg(std::pow(10.0, lv->peakR.load() / 20.0), 0, 'f', 4)
			     .arg((b == 0 ? QStringLiteral(" headphonesVolume=\"%1\"").arg(std::lround(AUDIOMON->volume() * 100))
					      : QString()) +
				  QStringLiteral(" solo=\"%1\"").arg(boolStr(AUDIOMON->isListening(QStringLiteral("bus:%1").arg(b)))))
			     .arg(QString::number(ENGINE->busVolume(b), 'f', 2), boolStr(ENGINE->busMuted(b)));
	}
	x += "</audio>";
	/* Tallyfox extra (vMix clients ignore it): every trigger, for buttons and the web controller */
	x += "<triggers>";
	for (int i = 0; i < TRIGGERS->count(); i++) {
		Trigger *t = TRIGGERS->at(i);
		Input *tin = t->input.isEmpty() ? nullptr : ENGINE->inputByKey(t->input);
		x += QStringLiteral("<trigger number=\"%1\" id=\"%2\" enabled=\"%3\" event=\"%4\" input=\"%5\">%6</trigger>")
			     .arg(i + 1)
			     .arg(esc(t->id), boolStr(t->enabled), esc(t->event),
				  tin ? QString::number(ENGINE->indexOf(t->input) + 1) : QString(), esc(t->name));
	}
	x += "</triggers>";
	x += "<dynamic>";
	for (int i = 1; i <= 4; i++)
		x += QStringLiteral("<input%1>%2</input%1>").arg(i).arg(esc(e->variable(QStringLiteral("DynamicInput%1").arg(i))));
	for (int i = 1; i <= 4; i++)
		x += QStringLiteral("<value%1>%2</value%1>").arg(i).arg(esc(e->variable(QStringLiteral("DynamicValue%1").arg(i))));
	x += "</dynamic>";
	x += "<variables>";
	for (auto it = e->variables().begin(); it != e->variables().end(); ++it)
		x += QStringLiteral("<variable name=\"%1\">%2</variable>").arg(esc(it.key()), esc(it.value()));
	x += "</variables>";
	x += "</vmix>";
	return x;
}

QString ApiServer::tallyString()
{
	QString t;
	for (int i = 0; i < ENGINE->inputCount(); i++)
		t += QString::number((int)ENGINE->tallyOf(ENGINE->inputAt(i)->key));
	return t;
}

/* ------------------------------------------------------------------ */
/* web controller state (JSON)                                        */

static QJsonArray headphoneDevices()
{
	/* asking the system for its devices isn't free: every few seconds at most */
	static QJsonArray cached;
	static qint64 when = 0;
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	if (cached.isEmpty() || now - when > 5000) {
		QJsonArray a;
		for (const auto &d : AudioMonitor::devices())
			a.append(QJsonObject{{"name", d.first}, {"id", d.second}});
		cached = a;
		when = now;
	}
	return cached;
}

QByteArray ApiServer::stateJson()
{
	auto *e = ENGINE;
	QJsonObject root;
	root["version"] = QString::fromUtf8(PLUGIN_VERSION);
	root["project"] = Projects::currentName();
	root["preview"] = e->indexOf(e->previewKey()) + 1;
	root["program"] = e->indexOf(e->programKey()) + 1;
	root["ftb"] = e->isFadedToBlack();
	root["ducking"] = e->duckingEnabled();
	root["voiceTalking"] = e->voiceTalking();
	{
		const ProductionClock::Snapshot pc = PRODCLOCK->snapshot();
		auto phase = [](ProductionClock::Phase p) {
			return p == ProductionClock::Phase::Over ? "over" : p == ProductionClock::Phase::Warning ? "warning" : "normal";
		};
		QJsonObject c;
		c["time"] = PRODCLOCK->text("time", QString());
		c["show"] = PRODCLOCK->text("show", QString());
		c["showMs"] = (double)pc.showMs;
		c["showRunning"] = pc.showRunning;
		c["target"] = pc.hasTarget ? PRODCLOCK->text("target", QString()) : QString();
		c["targetTime"] = pc.hasTarget ? pc.target.toString("HH:mm:ss") : QString();
		c["targetName"] = pc.targetName;
		c["targetMs"] = (double)pc.toTargetMs;
		c["targetPhase"] = phase(pc.targetPhase());
		c["segment"] = PRODCLOCK->text("segment", QString());
		c["segmentMs"] = (double)(pc.segLengthMs > 0 ? pc.segRemainMs : pc.segElapsedMs);
		c["segmentRunning"] = pc.segRunning;
		c["segmentName"] = pc.segName;
		c["segmentPhase"] = phase(pc.segPhase());
		root["productionClock"] = c;
	}
	root["tbar"] = (int)std::lround(e->tBar() * 255.0);

	QJsonArray inputs;
	for (int i = 0; i < e->inputCount(); i++) {
		Input *in = e->inputAt(i);
		QJsonObject o;
		o["n"] = i + 1;
		o["key"] = in->key;
		o["title"] = in->title;
		o["type"] = Calls::isCall(in) ? QStringLiteral("Call") : inputTypeName(in);
		o["tally"] = (int)e->tallyOf(in->key);
		/* how it's on air: 1 the Program input, 2 on an overlay channel, 4 a layer on air */
		o["air"] = TRIGGERS->airState(in->key);
		if (PTZ->has(in->key))
			o["ptz"] = true;
		const uint32_t flags = obs_source_get_output_flags(in->source);
		if (flags & OBS_SOURCE_AUDIO) {
			QJsonObject a;
			a["vol"] = std::round(e->volumePercent(in->key) * 10.0) / 10.0;
			a["muted"] = e->isMuted(in->key);
			a["afv"] = !in->audioAlwaysOn;
			a["buses"] = (int)in->audioBuses;
			a["solo"] = AUDIOMON->isListening("input:" + in->key);
			a["autoGain"] = in->autoGain;
			a["duck"] = Ducking::roleName(in->duckRole);
			a["gain"] = std::round(in->trimDb * 10.0) / 10.0;
			a["chIn"] = in->chIn;
			a["chOut"] = in->chOut;
			if (in->duckRole == DuckRole::Music)
				a["duckDb"] = std::round(e->duckDb(in->key) * 10.0) / 10.0;
			a["fx"] = AudioTools::anyOn(in->source);
			a["audible"] = e->isAudible(in->key);
			if (e->hasSendLevels(in->key)) {
				QJsonArray s;
				for (int b = 0; b < kAudioBuses; b++)
					s.append(std::round(e->sendLevel(in->key, b) * 10.0) / 10.0);
				a["sends"] = s;
			}
			o["audio"] = a;
		}
		if (flags & OBS_SOURCE_CONTROLLABLE_MEDIA) {
			o["media"] = true;
			o["loop"] = in->loop;
		}
		if (Playlists::isList(in)) {
			QJsonObject l;
			QJsonArray items;
			for (const ListItem &it : PLAYLISTS->items(in->key))
				items.append(QJsonObject{{"name", QFileInfo(it.path).completeBaseName()},
							 {"on", it.on},
							 {"dur", (double)std::max<int64_t>(it.durMs, 0)}});
			l["items"] = items;
			l["current"] = PLAYLISTS->current(in->key);
			l["autoNext"] = PLAYLISTS->autoNext(in->key);
			l["autoFirst"] = PLAYLISTS->autoFirst(in->key);
			o["list"] = l;
		}
		if (TitleSource::isTitle(in->source)) {
			const TitleDoc d = TitleSource::doc(in->source);
			QJsonArray fields;
			for (int k = 0; k < (int)d.elements.size(); k++) {
				const TitleElement &el = d.elements[(size_t)k];
				if (!el.isField())
					continue;
				QJsonObject f{{"name", el.name}};
				switch (el.type) {
				case TitleElement::Type::Image:
					f["kind"] = "image";
					f["value"] = el.image;
					break;
				case TitleElement::Type::Clock:
					f["kind"] = "clock";
					break;
				case TitleElement::Type::Countdown:
					f["kind"] = "countdown";
					break;
				default:
					f["kind"] = "text";
					f["value"] = TitleSource::textNow(in->source, k);
				}
				fields.append(f);
			}
			o["fields"] = fields;
			o["designed"] = true;
		} else {
			OBSDataAutoRelease s = obs_source_get_settings(in->source);
			if (obs_data_has_user_value(s, "text"))
				o["fields"] = QJsonArray{QJsonObject{
					{"name", "Text"}, {"kind", "text"}, {"value", QString::fromUtf8(obs_data_get_string(s, "text"))}}};
		}
		if (Jingles::isPad(in)) {
			QJsonArray pads;
			for (const Jingles::Slot &sl : Jingles::pads(in))
				pads.append(sl.file.isEmpty() ? QString() : sl.label());
			o["jingles"] = QJsonObject{{"pads", pads}, {"playing", Jingles::playing(in->key)}};
		}
		if (Scoreboard::isScoreboard(in)) {
			const Scoreboard::State sb = Scoreboard::state(in);
			QJsonObject so{{"team1", sb.team1}, {"team2", sb.team2}, {"score1", sb.score1}, {"score2", sb.score2}};
			if (sb.hasPeriod)
				so["period"] = sb.period;
			if (sb.hasClock) {
				so["clock"] = sb.clock;
				so["running"] = sb.clockRunning;
			}
			o["score"] = so;
		}
		if (Replay::isReplay(in)) {
			const Replay::Options ro = Replay::options(in);
			o["replay"] = QJsonObject{{"len", ro.lengthSec},
						  {"speed", ro.speed},
						  {"air", ro.toAir},
						  {"back", ro.back},
						  {"buffer", ro.bufferSec},
						  {"on", OUTPUTS->isActive(Replay::bufferOutput(in))},
						  {"status", Replay::status(in->key)}};
		}
		if (Calls::isCall(in)) {
			const Calls::Info ci = Calls::info(in);
			ExternalOutput *ro = ci.returnOutput.isEmpty() ? nullptr : OUTPUTS->byId(ci.returnOutput);
			o["call"] = QJsonObject{{"guest", ci.guestName},
						{"phone", ci.kind == "phone"},
						{"link", Calls::guestInviteUrl(ci)},
						{"status", Calls::returnStatus(in->key)},
						{"armed", Calls::isReturnArmed(in->key)},
						{"video", ro ? callVideoSourceName(ro->feed) : QStringLiteral("None")},
						{"audio", ro ? (int)obs_data_get_int(ro->settings, "audio_bus") : 0}};
		}
		QJsonArray layers;
		for (int l = 0; l < kMaxLayers; l++)
			if (in->layers[l].enabled && e->inputByKey(in->layers[l].inputKey))
				layers.append(e->indexOf(in->layers[l].inputKey) + 1);
		if (!layers.isEmpty())
			o["layers"] = layers;
		inputs.append(o);
	}
	root["inputs"] = inputs;

	QJsonArray overlays;
	for (int ch = 0; ch < e->overlayChannelCount(); ch++)
		overlays.append(e->indexOf(e->overlay(ch).inputKey) + 1);
	root["overlays"] = overlays;
	/* what the switcher's overlay buttons show and their settings: the input a click brings
	 * back, the effect, its duration and where the channel is placed */
	QJsonArray overlayInfo;
	for (int ch = 0; ch < e->overlayChannelCount(); ch++) {
		const OverlayChannel &o = e->overlay(ch);
		QString pos = o.pip ? QStringLiteral("Custom") : QStringLiteral("Fullscreen");
		for (int i = 0; o.pip && i < kOverlayPresetCount; i++) {
			const OverlayPreset &p = kOverlayPresets[i];
			if (qFuzzyCompare(o.x + 1, p.x + 1) && qFuzzyCompare(o.y + 1, p.y + 1) &&
			    qFuzzyCompare(o.w + 1, p.w + 1) && qFuzzyCompare(o.h + 1, p.h + 1)) {
				pos = QLatin1String(p.id);
				break;
			}
		}
		overlayInfo.append(QJsonObject{{"last", e->indexOf(o.lastInputKey) + 1},
					       {"effect", o.type},
					       {"duration", o.durationMs},
					       {"pos", pos}});
	}
	root["overlayInfo"] = overlayInfo;
	/* the effects and PIP boxes to choose from (made once: they don't change while OBS runs) */
	static const QJsonArray effects = []() {
		QJsonArray a;
		for (auto &t : OpenMixEngine::availableTransitions())
			a.append(QJsonArray{t.first, t.second});
		return a;
	}();
	root["effects"] = effects;
	static const QJsonArray pipBoxes = []() {
		QJsonArray a;
		for (int i = 0; i < kOverlayPresetCount; i++)
			a.append(QJsonArray{QLatin1String(kOverlayPresets[i].id), QString::fromUtf8(kOverlayPresets[i].name)});
		return a;
	}();
	root["pipBoxes"] = pipBoxes;

	QJsonArray trans;
	for (int i = 0; i < kTransitionButtons; i++) {
		TransitionSlot &t = e->transitionSlot(i);
		trans.append(QJsonObject{{"effect", vmixEffectName(t.type)}, {"duration", t.durationMs}});
	}
	root["transitions"] = trans;

	uint32_t busesUsed = OUTPUTS->busesInUse();
	for (int i = 0; i < e->inputCount(); i++)
		busesUsed |= e->inputAt(i)->audioBuses;
	QJsonArray buses;
	for (int b = 0; b < kAudioBuses; b++)
		buses.append(QJsonObject{{"name", b == 0 ? QStringLiteral("Master") : OpenMixEngine::busName(b)},
					 {"vol", std::round(e->busVolume(b) * 10.0) / 10.0},
					 {"muted", e->busMuted(b)},
					 {"solo", AUDIOMON->isListening(QStringLiteral("bus:%1").arg(b))},
					 {"used", b == 0 || (busesUsed & (1u << b)) != 0 || e->busMuted(b) ||
							  std::lround(e->busVolume(b)) != 100}});
	root["buses"] = buses;
	root["headphones"] = QJsonObject{{"volume", (int)std::lround(AUDIOMON->volume() * 100.0f)},
					 {"device", AUDIOMON->deviceId()},
					 {"deviceName", AUDIOMON->deviceName()},
					 {"devices", headphoneDevices()},
					 {"hearing", AUDIOMON->describe()},
					 {"any", AUDIOMON->any()}};

	bool streaming = obs_frontend_streaming_active();
	QJsonArray outs;
	for (int i = 0; i < OUTPUTS->count(); i++) {
		ExternalOutput *o = OUTPUTS->at(i);
		const bool on = OUTPUTS->isActive(o->id);
		streaming = streaming || (o->kind == "stream" && on);
		outs.append(QJsonObject{{"n", i + 1},
					{"name", o->name},
					{"kind", o->kind},
					{"feed", ExternalOutputManager::feedLabel(o->feed)},
					{"active", on},
					{"recording", OUTPUTS->isRecording(o->id)},
					/* what it records to and any trouble: changes only when that does */
					{"file", OUTPUTS->isRecording(o->id) ? QFileInfo(o->recPath).fileName() : QString()},
					{"note", !o->diskWarning().isEmpty() ? "Disk: " + o->diskWarning()
						 : !o->recError.isEmpty()    ? o->recError
									     : o->lastError}});
	}
	root["outputs"] = outs;
	root["recording"] = OUTPUTS->recordButtonActive();
	root["recordOutput"] = OUTPUTS->recordTargetLabel();
	root["recordFeed"] = OUTPUTS->recordTargetFeed();
	{
		/* the inputs MultiCorder records on their own */
		QJsonArray iso;
		for (ExternalOutput *o : OUTPUTS->recorders("iso")) {
			const int n = e->indexOf(QString::fromUtf8(obs_data_get_string(o->settings, "iso_input"))) + 1;
			if (n > 0)
				iso.append(n);
		}
		root["multiCorderInputs"] = iso;
	}
	root["streaming"] = streaming;
	root["obsStreaming"] = obs_frontend_streaming_active();
	root["external"] = OUTPUTS->anyActive();
	root["multiCorder"] = OUTPUTS->multiCorderActive();
	root["virtualCam"] = obs_frontend_virtualcam_active();

	QJsonArray trig;
	for (int i = 0; i < TRIGGERS->count(); i++) {
		Trigger *t = TRIGGERS->at(i);
		trig.append(QJsonObject{{"n", i + 1},
					{"name", t->name},
					{"enabled", t->enabled},
					{"event", t->event},
					{"input", t->input.isEmpty() ? 0 : e->indexOf(t->input) + 1}});
	}
	root["triggers"] = trig;
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

/* meters (dB x2, rounded), media clocks and the recording time: small, 20 times a second */
QByteArray ApiServer::fastJson()
{
	updateRecordingClock();
	auto db2 = [](const std::shared_ptr<AudioLevels> &lv, QJsonArray &into) {
		into.append((int)std::lround(std::max(-60.0f, lv->peakL.load()) * 2.0f));
		into.append((int)std::lround(std::max(-60.0f, lv->peakR.load()) * 2.0f));
	};
	QJsonObject root;
	QJsonArray buses;
	for (int b = 0; b < kAudioBuses; b++) {
		QJsonArray m;
		db2(ENGINE->busLevels(b), m);
		buses.append(m);
	}
	root["b"] = buses;
	QJsonArray ins, media;
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		const uint32_t flags = obs_source_get_output_flags(in->source);
		if (flags & OBS_SOURCE_AUDIO) {
			QJsonArray m{i + 1};
			db2(in->levels, m);
			ins.append(m);
		}
		if (flags & OBS_SOURCE_CONTROLLABLE_MEDIA) {
			const obs_media_state st = obs_source_media_get_state(in->source);
			media.append(QJsonArray{i + 1, (double)(obs_source_media_get_time(in->source) / 100 * 100),
						(double)obs_source_media_get_duration(in->source),
						st == OBS_MEDIA_STATE_PLAYING ? 1 : 0});
		}
	}
	root["i"] = ins;
	root["m"] = media;
	root["rec"] = s_recStartMs ? (double)((QDateTime::currentMSecsSinceEpoch() - s_recStartMs) / 1000) : -1.0;
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

void ApiServer::onTally()
{
	if (!m_running)
		return;
	QString tally = tallyString();
	if (tally != m_lastTally) {
		m_lastTally = tally;
		pushTally();
	}
	QString pg = QString::number(ENGINE->indexOf(ENGINE->programKey()) + 1);
	QString pv = QString::number(ENGINE->indexOf(ENGINE->previewKey()) + 1);
	if (pg != m_lastProgram) {
		if (!m_lastProgram.isEmpty() && m_lastProgram != "0")
			pushAct("Input " + m_lastProgram + " 0");
		if (pg != "0")
			pushAct("Input " + pg + " 1");
		m_lastProgram = pg;
	}
	if (pv != m_lastPreview) {
		if (!m_lastPreview.isEmpty() && m_lastPreview != "0")
			pushAct("InputPreview " + m_lastPreview + " 0");
		if (pv != "0")
			pushAct("InputPreview " + pv + " 1");
		m_lastPreview = pv;
	}
	QStringList ovs;
	for (int ch = 0; ch < kMaxOverlayChannels; ch++)
		ovs << QString::number(ENGINE->indexOf(ENGINE->overlay(ch).inputKey) + 1);
	for (int ch = 0; ch < ovs.size(); ch++) {
		QString old = m_lastOverlays.value(ch, "0");
		if (ovs[ch] != old) {
			if (old != "0")
				pushAct(QStringLiteral("Overlay%1 %2 0").arg(ch + 1).arg(old));
			if (ovs[ch] != "0")
				pushAct(QStringLiteral("Overlay%1 %2 1").arg(ch + 1).arg(ovs[ch]));
		}
	}
	m_lastOverlays = ovs;

	/* everything else the vMix ACTS feed carries: send what changed */
	QMap<QString, QString> acts = actsSnapshot();
	for (auto it = acts.constBegin(); it != acts.constEnd(); ++it) {
		auto old = m_lastActs.constFind(it.key());
		if (old == m_lastActs.constEnd() || old.value() != it.value())
			pushAct(it.key() + " " + it.value());
	}
	m_lastActs = acts;
}

QMap<QString, QString> ApiServer::actsSnapshot()
{
	updateRecordingClock();
	auto *e = ENGINE;
	QMap<QString, QString> a;
	auto b = [](bool v) { return v ? QStringLiteral("1") : QStringLiteral("0"); };
	for (int i = 0; i < e->inputCount(); i++) {
		Input *in = e->inputAt(i);
		const QString n = QString::number(i + 1);
		a["InputPlaying " + n] = b(obs_source_media_get_state(in->source) == OBS_MEDIA_STATE_PLAYING);
		a["InputVolume " + n] = QString::number(e->volumePercent(in->key) / 100.0, 'f', 2);
		a["InputAudio " + n] = b(!e->isMuted(in->key));
		a["InputAudioAuto " + n] = b(!in->audioAlwaysOn);
		a["InputSolo " + n] = b(AUDIOMON->isListening("input:" + in->key));
		for (int bus = 0; bus < kAudioBuses; bus++)
			a[(bus == 0 ? QStringLiteral("InputMasterAudio ")
				    : QStringLiteral("InputBus%1Audio ").arg(OpenMixEngine::busName(bus))) +
			  n] = b(in->audioBuses & (1u << bus));
		if (Calls::isCall(in)) {
			Calls::Info ci = Calls::info(in);
			ExternalOutput *ro = ci.returnOutput.isEmpty() ? nullptr : OUTPUTS->byId(ci.returnOutput);
			if (ro) {
				a["VideoCallAudioSource" + busAudioName((int)obs_data_get_int(ro->settings, "audio_bus")) + " " + n] = "1";
				QString v = callVideoSourceName(ro->feed);
				if (v != "None")
					a["VideoCallSource" + v + " " + n] = "1";
			}
		}
	}
	a["MasterVolume"] = "1";
	a["MasterAudio"] = "1";
	a["MasterHeadphones"] = QString::number(AUDIOMON->volume(), 'f', 2);
	for (int bus = 1; bus < kAudioBuses; bus++) {
		const QString name = "Bus" + OpenMixEngine::busName(bus);
		a[name + "Volume"] = "1";
		a[name + "Audio"] = "1";
		a[name + "Solo"] = b(AUDIOMON->isListening(QStringLiteral("bus:%1").arg(bus)));
	}
	bool fullscreen = false;
	bool streaming = obs_frontend_streaming_active();
	for (int i = 0; i < OUTPUTS->count(); i++) {
		ExternalOutput *o = OUTPUTS->at(i);
		bool on = OUTPUTS->isActive(o->id);
		fullscreen = fullscreen || (o->kind == "display" && on);
		streaming = streaming || (o->kind == "stream" && on);
	}
	a["FadeToBlack"] = b(e->isFadedToBlack());
	a["Recording"] = b(OUTPUTS->recordButtonActive());
	a["Streaming"] = b(streaming);
	a["External"] = b(OUTPUTS->anyActive());
	a["MultiCorder"] = b(OUTPUTS->multiCorderActive());
	a["Fullscreen"] = b(fullscreen);
	return a;
}

void ApiServer::pushTally()
{
	std::lock_guard<std::mutex> lock(m_pushMutex);
	m_pushes.push_back({("TALLY OK " + m_lastTally + "\r\n").toStdString(), 1});
}

void ApiServer::pushAct(const QString &act)
{
	std::lock_guard<std::mutex> lock(m_pushMutex);
	m_pushes.push_back({("ACTS OK " + act + "\r\n").toStdString(), 0});
}

void ApiServer::pushFast(const std::string &event)
{
	std::lock_guard<std::mutex> lock(m_pushMutex);
	m_pushes.push_back({event, 3});
	m_lastWebSend = QDateTime::currentMSecsSinceEpoch();
}

void ApiServer::pushWeb(const std::string &event)
{
	std::lock_guard<std::mutex> lock(m_pushMutex);
	m_pushes.push_back({event, 2});
	m_lastWebSend = QDateTime::currentMSecsSinceEpoch();
}

/* the web controller's streams: meters and clocks 20 times a second, the state when it
 * changes, a keep-alive comment now and then. Runs only while a stream is open. */
void ApiServer::webTick()
{
	if (m_webClients.load() <= 0) {
		m_webTimer.stop();
		m_lastWebState.clear();
		m_lastWebFast.clear();
		return;
	}
	/* meters and clocks only while a full stream (a browser) is open */
	const bool fast = m_fastClients.load() > 0;
	if (fast) {
		const QByteArray f = fastJson();
		if (f != m_lastWebFast) {
			m_lastWebFast = f;
			pushFast("event: fast\ndata: " + f.toStdString() + "\n\n");
		}
	} else {
		m_lastWebFast.clear();
	}
	/* the state: every 100 ms for a browser, every 200 ms when only lite streams listen */
	if (++m_webTicks % (fast ? 2 : 4) == 0) {
		const QByteArray st = stateJson();
		if (st != m_lastWebState) {
			m_lastWebState = st;
			pushWeb("event: state\ndata: " + st.toStdString() + "\n\n");
		}
	}
	if (QDateTime::currentMSecsSinceEpoch() - m_lastWebSend > 15000)
		pushWeb(": keep-alive\n\n");
}

/* ------------------------------------------------------------------ */
/* protocol handlers (network thread; state access via runOnMain)    */

static FunctionCall callFromQuery(const QUrlQuery &q)
{
	FunctionCall c;
	for (auto &item : q.queryItems(QUrl::FullyDecoded)) {
		QString k = item.first.toLower();
		if (k == "function")
			c.name = item.second;
		else if (k == "input")
			c.input = item.second;
		else if (k == "value")
			c.value = item.second;
		else if (k == "duration")
			c.duration = item.second;
		else if (k == "selectedname")
			c.selectedName = item.second;
		else if (k == "selectedindex")
			c.selectedIndex = item.second;
		else
			c.extra.insert(item.first, item.second);
	}
	return c;
}

static std::string httpResponse(int code, const char *status, const std::string &type, const std::string &body)
{
	std::string r = "HTTP/1.1 " + std::to_string(code) + " " + status + "\r\n";
	r += "Content-Type: " + type + "\r\n";
	r += "Content-Length: " + std::to_string(body.size()) + "\r\n";
	r += "Access-Control-Allow-Origin: *\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
	return r + body;
}

std::string ApiServer::handleHttp(const std::string &request)
{
	size_t lineEnd = request.find("\r\n");
	std::string first = request.substr(0, lineEnd);
	size_t sp1 = first.find(' '), sp2 = first.rfind(' ');
	if (sp1 == std::string::npos || sp2 <= sp1)
		return httpResponse(400, "Bad Request", "text/plain", "Bad request");
	std::string method = first.substr(0, sp1);
	std::string target = first.substr(sp1 + 1, sp2 - sp1 - 1);

	/* form encoding: '+' means space (a literal plus arrives as %2B) */
	for (auto &ch : target)
		if (ch == '+')
			ch = ' ';
	QUrl url(QStringLiteral("http://localhost") + QString::fromStdString(target));
	QString path = url.path().toLower();
	QUrlQuery query(url);
	if (method == "POST") {
		size_t hdrEnd = request.find("\r\n\r\n");
		std::string body = request.substr(hdrEnd + 4);
		for (auto &ch : body)
			if (ch == '+')
				ch = ' ';
		QUrlQuery bodyQuery(QString::fromStdString(body));
		for (auto &item : bodyQuery.queryItems(QUrl::FullyDecoded))
			query.addQueryItem(item.first, item.second);
	}

	if (path == "/" || path == "/index.html" || path == "/controller") {
		return httpResponse(200, "OK", "text/html; charset=utf-8", webControllerHtml());
	}
	if (path == "/tally.html" || path == "/tally") {
		if (path == "/tally.html" || query.hasQueryItem("input"))
			return httpResponse(200, "OK", "text/html; charset=utf-8", webTallyHtml());
	}
	if (path == "/api/state" || path == "/api/state.json") {
		std::string out = runOnMain([]() { return ApiServer::stateJson().toStdString(); });
		if (out.empty())
			return httpResponse(503, "Service Unavailable", "text/plain", "Busy");
		return httpResponse(200, "OK", "application/json; charset=utf-8", out);
	}
	if (path == "/qr") { /* a QR code of ?text= as SVG (phone camera links in the web controller) */
		const QString text = query.queryItemValue("text", QUrl::FullyDecoded);
		const QByteArray svg = text.size() <= 2000 ? QrCode::svg(text) : QByteArray();
		if (svg.isEmpty())
			return httpResponse(400, "Bad Request", "text/plain", "Text missing or too long");
		return httpResponse(200, "OK", "image/svg+xml", svg.toStdString());
	}
	if (path == "/thumb") {
		QString feed = query.queryItemValue("feed");
		if (feed != "program" && feed != "preview")
			feed = "input:" + feed;
		const int w = query.hasQueryItem("w") ? query.queryItemValue("w").toInt() : 384;
		QByteArray type;
		const QByteArray img = WebThumbs::picture(feed, w, &type);
		if (img.isEmpty())
			return httpResponse(503, "Service Unavailable", "text/plain", "Not ready yet");
		return httpResponse(200, "OK", type.toStdString(), img.toStdString());
	}
	if (path == "/api" || path == "/api/") {
		FunctionCall call = callFromQuery(query);
		std::string out = runOnMain([call]() -> std::string {
			if (call.name.isEmpty())
				return "X" + ApiServer::stateXml().toStdString();
			FunctionResult r = FUNCTIONS.execute(call, CallOrigin::Remote);
			return (r.ok ? "O" : "E") + r.message.toStdString();
		});
		if (out.empty())
			return httpResponse(503, "Service Unavailable", "text/plain", "Busy");
		char kind = out[0];
		out.erase(0, 1);
		if (kind == 'X')
			return httpResponse(200, "OK", "text/xml; charset=utf-8",
					    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n" + out);
		if (kind == 'E')
			return httpResponse(500, "Internal Server Error", "text/plain", out);
		return httpResponse(200, "OK", "text/plain", out);
	}
	if (path == "/tallyupdate" || path == "/tallyupdate/") {
		QString key = query.queryItemValue("key");
		std::string out = runOnMain([key]() -> std::string {
			Input *in = ENGINE->resolveInput(key);
			Tally t = in ? ENGINE->tallyOf(in->key) : Tally::Off;
			const char *col = t == Tally::Program ? "#ff0000" : t == Tally::Preview ? "#00ff00" : "#000000";
			return std::string("tallyChange(\"") + col + "\");";
		});
		if (out.empty()) /* OBS busy for 3 s: say so rather than send nothing */
			return httpResponse(503, "Service Unavailable", "text/plain", "Busy");
		return httpResponse(200, "OK", "text/javascript", out);
	}
	if (path == "/tally" || path == "/tally/") {
		std::string out = runOnMain([]() { return "T" + ApiServer::tallyString().toStdString(); });
		if (out.empty())
			return httpResponse(503, "Service Unavailable", "text/plain", "Busy");
		return httpResponse(200, "OK", "text/plain", out.substr(1));
	}
	if (path == "/functions" || path == "/functions/") {
		std::string out = runOnMain([]() {
			QString s;
			QString sec, grp;
			for (const FunctionInfo *f : FUNCTIONS.ordered()) {
				auto place = FunctionRegistry::placeOf(*f);
				if (place.section != sec) {
					s += (sec.isEmpty() ? "" : "\n") + QString("## ") + place.section + "\n";
					sec = place.section;
					grp.clear();
				}
				if (place.group != grp && place.group != place.section) {
					s += "\n### " + place.group + "\n";
					grp = place.group;
				}
				s += f->name + (f->usesInput ? " [Input]" : "") +
				     (f->valueHint.isEmpty() ? "" : " [Value: " + f->valueHint + "]") + " - " +
				     f->description + "\n";
			}
			return s.toStdString();
		});
		if (out.empty())
			return httpResponse(503, "Service Unavailable", "text/plain", "Busy");
		return httpResponse(200, "OK", "text/plain; charset=utf-8", out);
	}
	return httpResponse(404, "Not Found", "text/plain", "Not found");
}

std::string ApiServer::handleTcpLine(Client &client, const std::string &lineIn, bool &quit)
{
	QString line = QString::fromStdString(lineIn).trimmed();
	QString cmd = line.section(' ', 0, 0).toUpper();
	QString rest = line.section(' ', 1);

	if (cmd == "QUIT") {
		quit = true;
		return "QUIT OK Bye\r\n";
	}
	if (cmd == "VERSION")
		return "VERSION OK 27.0.0.0\r\n";
	if (cmd == "XML") {
		std::string xml = runOnMain([]() { return ApiServer::stateXml().toStdString(); });
		if (xml.empty())
			return "XML ER Busy\r\n";
		return "XML " + std::to_string(xml.size()) + "\r\n" + xml;
	}
	if (cmd == "TALLY") {
		/* "T" marks an answer, so no inputs ("T") differs from OBS being busy ("") */
		std::string t = runOnMain([]() { return "T" + ApiServer::tallyString().toStdString(); });
		if (t.empty())
			return "TALLY ER Busy\r\n";
		return "TALLY OK " + t.substr(1) + "\r\n";
	}
	if (cmd == "SUBSCRIBE" || cmd == "UNSUBSCRIBE") {
		bool on = cmd == "SUBSCRIBE";
		QString what = rest.trimmed().toUpper();
		if (what == "TALLY") {
			client.tally = on;
			std::string resp = cmd.toStdString() + " OK TALLY\r\n";
			if (on) {
				std::string t = runOnMain([]() { return ApiServer::tallyString().toStdString(); });
				resp += "TALLY OK " + t + "\r\n";
			}
			return resp;
		}
		if (what == "ACTS") {
			client.acts = on;
			return cmd.toStdString() + " OK ACTS\r\n";
		}
		return cmd.toStdString() + " ER Unknown subscription\r\n";
	}
	if (cmd == "ACTS") {
		/* "ACTS BusASolo" or "ACTS InputVolume 3": the current value(s), as vMix answers */
		QString name = rest.section(' ', 0, 0);
		QString input = rest.section(' ', 1, 1);
		std::string out = runOnMain([name, input]() {
			std::string r;
			QMap<QString, QString> a = ApiServer::actsSnapshot();
			for (auto it = a.constBegin(); it != a.constEnd(); ++it) {
				if (it.key().section(' ', 0, 0).compare(name, Qt::CaseInsensitive) != 0)
					continue;
				if (!input.isEmpty() && it.key().section(' ', 1, 1) != input)
					continue;
				r += ("ACTS OK " + it.key() + " " + it.value() + "\r\n").toStdString();
			}
			return r;
		});
		if (out.empty())
			return "ACTS ER Unknown or unsupported activator\r\n";
		return out;
	}
	if (cmd == "FUNCTION") {
		QString name = rest.section(' ', 0, 0);
		QString q = rest.section(' ', 1);
		q.replace('+', ' ');
		QUrlQuery query(q);
		FunctionCall call = callFromQuery(query);
		call.name = name;
		std::string out = runOnMain([call]() -> std::string {
			FunctionResult r = FUNCTIONS.execute(call, CallOrigin::Remote);
			return (r.ok ? "O" : "E") + r.message.toStdString();
		});
		if (out.empty())
			return "FUNCTION ER Timeout\r\n";
		if (out[0] == 'O')
			return "FUNCTION OK Completed\r\n";
		return "FUNCTION ER " + out.substr(1) + "\r\n";
	}
	return cmd.toStdString() + " ER Unknown command\r\n";
}

/* ------------------------------------------------------------------ */

void ApiServer::save(obs_data_t *data) const
{
	OBSDataAutoRelease d = obs_data_create();
	obs_data_set_bool(d, "http_enabled", m_settings.httpEnabled);
	obs_data_set_int(d, "http_port", m_settings.httpPort);
	obs_data_set_bool(d, "tcp_enabled", m_settings.tcpEnabled);
	obs_data_set_int(d, "tcp_port", m_settings.tcpPort);
	obs_data_set_bool(d, "localhost_only", m_settings.localhostOnly);
	obs_data_set_bool(d, "allow_local_only", m_settings.allowLocalOnlyFunctions);
	obs_data_set_obj(data, "api", d);
}

void ApiServer::load(obs_data_t *data)
{
	OBSDataAutoRelease d = obs_data_get_obj(data, "api");
	Settings s;
	if (d) {
		s.httpEnabled = obs_data_get_bool(d, "http_enabled");
		s.httpPort = (int)obs_data_get_int(d, "http_port");
		s.tcpEnabled = obs_data_get_bool(d, "tcp_enabled");
		s.tcpPort = (int)obs_data_get_int(d, "tcp_port");
		s.localhostOnly = obs_data_get_bool(d, "localhost_only");
		s.allowLocalOnlyFunctions = obs_data_get_bool(d, "allow_local_only");
		if (s.httpPort <= 0)
			s.httpPort = 8088;
		if (s.tcpPort <= 0)
			s.tcpPort = 8099;
	}
	bool same = s.httpEnabled == m_settings.httpEnabled && s.httpPort == m_settings.httpPort &&
		    s.tcpEnabled == m_settings.tcpEnabled && s.tcpPort == m_settings.tcpPort &&
		    s.localhostOnly == m_settings.localhostOnly;
	m_settings = s;
	FUNCTIONS.allowRemoteLocalOnly = s.allowLocalOnlyFunctions;
	if (!same || !m_running) {
		stop();
		start();
	}
}
