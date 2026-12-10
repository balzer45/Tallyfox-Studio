#include "whip-sender.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <plugin-support.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#elif !defined(_WIN32)
#include <link.h>
#endif

/* ------------------------------------------------------------------------------------
 * Runtime binding to the libraries OBS ships.
 * Only the stable C APIs are used. Structs are passed in zero-filled oversized buffers so
 * fields a newer library appends read as "default".
 * ---------------------------------------------------------------------------------- */

namespace {

#ifdef _WIN32
using LibHandle = HMODULE;
static void *sym(LibHandle h, const char *name)
{
	return h ? (void *)GetProcAddress(h, name) : nullptr;
}
#else
using LibHandle = void *;
static void *sym(LibHandle h, const char *name)
{
	return h ? dlsym(h, name) : nullptr;
}
#endif

#if !defined(_WIN32) && !defined(__APPLE__)
struct PhdrSearch {
	const char *needle;
	std::string found;
};
static int phdrCallback(struct dl_phdr_info *info, size_t, void *data)
{
	auto *s = static_cast<PhdrSearch *>(data);
	if (info->dlpi_name && strstr(info->dlpi_name, s->needle)) {
		s->found = info->dlpi_name;
		return 1;
	}
	return 0;
}
#endif

/* a library some other module of this process already loaded (OBS's obs-webrtc) */
static LibHandle findLoaded(const char *needle)
{
#ifdef _WIN32
	(void)needle;
	return nullptr;
#elif defined(__APPLE__)
	for (uint32_t i = 0, n = _dyld_image_count(); i < n; i++) {
		const char *name = _dyld_get_image_name(i);
		if (name && strstr(name, needle))
			return dlopen(name, RTLD_NOW | RTLD_LOCAL);
	}
	return nullptr;
#else
	PhdrSearch s{needle, {}};
	dl_iterate_phdr(phdrCallback, &s);
	return s.found.empty() ? nullptr : dlopen(s.found.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

static LibHandle openLib(const char *needle, std::initializer_list<const char *> names)
{
	if (LibHandle h = findLoaded(needle))
		return h;
	for (const char *n : names) {
#ifdef _WIN32
		HMODULE h = GetModuleHandleA(n);
		if (!h)
			h = LoadLibraryExA(n, nullptr, 0);
#else
		void *h = dlopen(n, RTLD_NOW | RTLD_LOCAL);
#endif
		if (h)
			return h;
	}
	return nullptr;
}

/* --- libdatachannel C API ----------------------------------------------------------- */

enum { RTC_NEW = 0, RTC_CONNECTING, RTC_CONNECTED, RTC_DISCONNECTED, RTC_FAILED, RTC_CLOSED };
enum { RTC_GATHERING_COMPLETE = 2 };
enum { RTC_DIRECTION_SENDONLY = 1 };
enum { RTC_CODEC_H264 = 0, RTC_CODEC_OPUS = 128 };
enum { RTC_NAL_SEPARATOR_START_SEQUENCE = 3 };

struct RtcConfiguration {
	const char **iceServers;
	int iceServersCount;
	const char *proxyServer;
	const char *bindAddress;
	int certificateType;
	int iceTransportPolicy;
	bool enableIceTcp;
	bool enableIceUdpMux;
	bool disableAutoNegotiation;
	bool forceMediaTransport;
	uint16_t portRangeBegin;
	uint16_t portRangeEnd;
	int mtu;
	int maxMessageSize;
};

struct RtcTrackInit {
	int direction;
	int codec;
	int payloadType;
	uint32_t ssrc;
	const char *mid;
	const char *name;
	const char *msid;
	const char *trackId;
	const char *profile;
};

/* libdatachannel 0.20 and newer (rtcSet*Packetizer) */
struct RtcPacketizerInit {
	uint32_t ssrc;
	const char *cname;
	uint8_t payloadType;
	uint32_t clockRate;
	uint16_t sequenceNumber;
	uint32_t timestamp;
	uint16_t maxFragmentSize;
	int nalSeparator;
	int obuPacketization;
};

/* libdatachannel 0.19 and older (rtcSet*PacketizationHandler) */
struct RtcPacketizerInitOld {
	uint32_t ssrc;
	const char *cname;
	uint8_t payloadType;
	uint32_t clockRate;
	uint16_t sequenceNumber;
	uint32_t timestamp;
	int nalSeparator;
	uint16_t maxFragmentSize;
};

template<typename T> struct Padded {
	union {
		T v;
		unsigned char pad[512];
	};
	Padded() { memset(pad, 0, sizeof(pad)); }
};

using StateCb = void (*)(int, int, void *);
using GatherCb = void (*)(int, int, void *);

struct Rtc {
	bool ok = false;
	bool newPacketizer = false;
	void (*setUserPointer)(int, void *) = nullptr;
	int (*createPeerConnection)(const void *) = nullptr;
	int (*deletePeerConnection)(int) = nullptr;
	int (*setStateChangeCallback)(int, StateCb) = nullptr;
	int (*setGatheringStateChangeCallback)(int, GatherCb) = nullptr;
	int (*setLocalDescription)(int, const char *) = nullptr;
	int (*setRemoteDescription)(int, const char *, const char *) = nullptr;
	int (*getLocalDescription)(int, char *, int) = nullptr;
	int (*getSelectedCandidatePair)(int, char *, int, char *, int) = nullptr;
	int (*addTrackEx)(int, const void *) = nullptr;
	int (*setH264Packetizer)(int, const void *) = nullptr;
	int (*setOpusPacketizer)(int, const void *) = nullptr;
	int (*chainRtcpSrReporter)(int) = nullptr;
	int (*chainRtcpNackResponder)(int, unsigned int) = nullptr;
	int (*setTrackRtpTimestamp)(int, uint32_t) = nullptr;
	int (*setNeedsToSendRtcpSr)(int) = nullptr; /* needed before 0.23, a no-op after */
	int (*sendMessage)(int, const char *, int) = nullptr;
	bool (*isOpen)(int) = nullptr;
};

/* --- libcurl C API ------------------------------------------------------------------ */

enum : int {
	CURLOPT_WRITEDATA = 10001,
	CURLOPT_URL = 10002,
	CURLOPT_ERRORBUFFER = 10010,
	CURLOPT_POSTFIELDS = 10015,
	CURLOPT_HTTPHEADER = 10023,
	CURLOPT_HEADERDATA = 10029,
	CURLOPT_CUSTOMREQUEST = 10036,
	CURLOPT_XFERINFODATA = 10057,
	CURLOPT_WRITEFUNCTION = 20011,
	CURLOPT_HEADERFUNCTION = 20079,
	CURLOPT_XFERINFOFUNCTION = 20219,
	CURLOPT_TIMEOUT_MS = 155,
	CURLOPT_CONNECTTIMEOUT_MS = 156,
	CURLOPT_NOPROGRESS = 43,
	CURLOPT_NOSIGNAL = 99,
	CURLOPT_POSTFIELDSIZE = 60,
	CURLINFO_RESPONSE_CODE = 0x200000 + 2,
};

struct curl_slist_ {
	char *data;
	curl_slist_ *next;
};

struct Curl {
	bool ok = false;
	void *(*easy_init)() = nullptr;
	int (*easy_setopt)(void *, int, ...) = nullptr;
	int (*easy_perform)(void *) = nullptr;
	int (*easy_getinfo)(void *, int, ...) = nullptr;
	void (*easy_cleanup)(void *) = nullptr;
	const char *(*easy_strerror)(int) = nullptr;
	curl_slist_ *(*slist_append)(curl_slist_ *, const char *) = nullptr;
	void (*slist_free_all)(curl_slist_ *) = nullptr;
};

Rtc g_rtc;
Curl g_curl;
std::once_flag g_loadOnce;

template<typename F> static bool bind(F &f, LibHandle h, const char *name)
{
	f = reinterpret_cast<F>(sym(h, name));
	return f != nullptr;
}

static void loadLibraries()
{
	LibHandle rtc = openLib("datachannel", {
#ifdef _WIN32
						       "datachannel.dll", "libdatachannel.dll"
#elif defined(__APPLE__)
						       "libdatachannel.dylib", "@executable_path/../Frameworks/libdatachannel.dylib"
#else
						       "libdatachannel.so", "libdatachannel.so.0.24", "libdatachannel.so.0.23",
						       "libdatachannel.so.0.22", "libdatachannel.so.0.21", "libdatachannel.so.0.20",
						       "libdatachannel.so.0.19"
#endif
					       });
	if (rtc) {
		Rtc &r = g_rtc;
		bool ok = bind(r.setUserPointer, rtc, "rtcSetUserPointer") &&
			  bind(r.createPeerConnection, rtc, "rtcCreatePeerConnection") &&
			  bind(r.deletePeerConnection, rtc, "rtcDeletePeerConnection") &&
			  bind(r.setStateChangeCallback, rtc, "rtcSetStateChangeCallback") &&
			  bind(r.setGatheringStateChangeCallback, rtc, "rtcSetGatheringStateChangeCallback") &&
			  bind(r.setLocalDescription, rtc, "rtcSetLocalDescription") &&
			  bind(r.setRemoteDescription, rtc, "rtcSetRemoteDescription") &&
			  bind(r.getLocalDescription, rtc, "rtcGetLocalDescription") &&
			  bind(r.addTrackEx, rtc, "rtcAddTrackEx") &&
			  bind(r.chainRtcpSrReporter, rtc, "rtcChainRtcpSrReporter") &&
			  bind(r.chainRtcpNackResponder, rtc, "rtcChainRtcpNackResponder") &&
			  bind(r.setTrackRtpTimestamp, rtc, "rtcSetTrackRtpTimestamp") &&
			  bind(r.sendMessage, rtc, "rtcSendMessage") && bind(r.isOpen, rtc, "rtcIsOpen");
		r.newPacketizer = bind(r.setH264Packetizer, rtc, "rtcSetH264Packetizer") &&
				  bind(r.setOpusPacketizer, rtc, "rtcSetOpusPacketizer");
		if (!r.newPacketizer)
			ok = ok && bind(r.setH264Packetizer, rtc, "rtcSetH264PacketizationHandler") &&
			     bind(r.setOpusPacketizer, rtc, "rtcSetOpusPacketizationHandler");
		bind(r.setNeedsToSendRtcpSr, rtc, "rtcSetNeedsToSendRtcpSr");
		bind(r.getSelectedCandidatePair, rtc, "rtcGetSelectedCandidatePair");
		r.ok = ok;
	}

	LibHandle curl = openLib("libcurl", {
#ifdef _WIN32
						    "libcurl.dll", "libcurl-x64.dll", "curl.dll"
#elif defined(__APPLE__)
						    "/usr/lib/libcurl.4.dylib", "libcurl.4.dylib"
#else
						    "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so"
#endif
					    });
	if (curl) {
		Curl &c = g_curl;
		c.ok = bind(c.easy_init, curl, "curl_easy_init") && bind(c.easy_setopt, curl, "curl_easy_setopt") &&
		       bind(c.easy_perform, curl, "curl_easy_perform") &&
		       bind(c.easy_getinfo, curl, "curl_easy_getinfo") &&
		       bind(c.easy_cleanup, curl, "curl_easy_cleanup") &&
		       bind(c.easy_strerror, curl, "curl_easy_strerror") &&
		       bind(c.slist_append, curl, "curl_slist_append") &&
		       bind(c.slist_free_all, curl, "curl_slist_free_all");
	}
	obs_log(LOG_INFO, "Own WebRTC sender: libdatachannel %s%s, libcurl %s",
		g_rtc.ok ? "found" : (rtc ? "found but incomplete" : "not found"),
		g_rtc.ok ? (g_rtc.newPacketizer ? "" : " (pre-0.20)") : "", g_curl.ok ? "found" : "not found");
}

static bool librariesReady()
{
	std::call_once(g_loadOnce, loadLibraries);
	return g_rtc.ok && g_curl.ok;
}

/* --- HTTP ---------------------------------------------------------------------------- */

struct HttpResult {
	long code = 0;
	std::string body;
	std::vector<std::string> headers; /* "name: value", names lower-cased */
	std::string error;

	std::vector<std::string> header(const char *name) const
	{
		std::vector<std::string> out;
		const size_t n = strlen(name);
		for (const auto &h : headers)
			if (h.size() > n && h.compare(0, n, name) == 0 && h[n] == ':') {
				size_t p = n + 1;
				while (p < h.size() && (h[p] == ' ' || h[p] == '\t'))
					p++;
				out.push_back(h.substr(p));
			}
		return out;
	}
};

static size_t curlWrite(char *ptr, size_t size, size_t nmemb, void *userdata)
{
	static_cast<std::string *>(userdata)->append(ptr, size * nmemb);
	return size * nmemb;
}

static size_t curlHeader(char *ptr, size_t size, size_t nmemb, void *userdata)
{
	std::string line(ptr, size * nmemb);
	while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
		line.pop_back();
	size_t colon = line.find(':');
	if (colon != std::string::npos) {
		for (size_t i = 0; i < colon; i++)
			line[i] = (char)tolower((unsigned char)line[i]);
		static_cast<std::vector<std::string> *>(userdata)->push_back(line);
	} else if (line.rfind("HTTP/", 0) == 0) {
		/* a new response (after a 100 Continue): forget the previous one's headers */
		static_cast<std::vector<std::string> *>(userdata)->clear();
	}
	return size * nmemb;
}

static int curlProgress(void *clientp, int64_t, int64_t, int64_t, int64_t)
{
	return static_cast<std::atomic<bool> *>(clientp)->load() ? 1 : 0;
}

static HttpResult httpRequest(const char *method, const std::string &url, const std::string &token,
			      const char *contentType, const std::string *body, long timeoutMs,
			      std::atomic<bool> *abortFlag)
{
	HttpResult r;
	const Curl &c = g_curl;
	void *h = c.easy_init();
	if (!h) {
		r.error = "curl_easy_init failed";
		return r;
	}
	curl_slist_ *hdrs = nullptr;
	std::string auth = "Authorization: Bearer " + token;
	if (!token.empty())
		hdrs = c.slist_append(hdrs, auth.c_str());
	std::string ct = std::string("Content-Type: ") + (contentType ? contentType : "");
	if (contentType)
		hdrs = c.slist_append(hdrs, ct.c_str());
	hdrs = c.slist_append(hdrs, "User-Agent: Tallyfox Studio");
	hdrs = c.slist_append(hdrs, "Expect:");

	char errbuf[256] = {};
	c.easy_setopt(h, CURLOPT_URL, url.c_str());
	c.easy_setopt(h, CURLOPT_CUSTOMREQUEST, method);
	c.easy_setopt(h, CURLOPT_HTTPHEADER, hdrs);
	c.easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
	c.easy_setopt(h, CURLOPT_TIMEOUT_MS, timeoutMs);
	c.easy_setopt(h, CURLOPT_CONNECTTIMEOUT_MS, timeoutMs);
	c.easy_setopt(h, CURLOPT_ERRORBUFFER, errbuf);
	c.easy_setopt(h, CURLOPT_WRITEFUNCTION, &curlWrite);
	c.easy_setopt(h, CURLOPT_WRITEDATA, &r.body);
	c.easy_setopt(h, CURLOPT_HEADERFUNCTION, &curlHeader);
	c.easy_setopt(h, CURLOPT_HEADERDATA, &r.headers);
	if (abortFlag) {
		c.easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
		c.easy_setopt(h, CURLOPT_XFERINFOFUNCTION, &curlProgress);
		c.easy_setopt(h, CURLOPT_XFERINFODATA, abortFlag);
	}
	if (body) {
		c.easy_setopt(h, CURLOPT_POSTFIELDS, body->c_str());
		c.easy_setopt(h, CURLOPT_POSTFIELDSIZE, (long)body->size());
	}
	int res = c.easy_perform(h);
	if (res != 0)
		r.error = errbuf[0] ? errbuf : c.easy_strerror(res);
	else
		c.easy_getinfo(h, CURLINFO_RESPONSE_CODE, &r.code);
	c.easy_cleanup(h);
	c.slist_free_all(hdrs);
	return r;
}

/* "/path" or "path" relative to the endpoint URL */
static std::string resolveUrl(const std::string &base, const std::string &loc)
{
	if (loc.empty() || loc.find("://") != std::string::npos)
		return loc;
	size_t schemeEnd = base.find("://");
	size_t hostEnd = schemeEnd == std::string::npos ? std::string::npos : base.find('/', schemeEnd + 3);
	if (loc[0] == '/')
		return (hostEnd == std::string::npos ? base : base.substr(0, hostEnd)) + loc;
	size_t lastSlash = base.rfind('/');
	if (lastSlash == std::string::npos || (hostEnd != std::string::npos && lastSlash < hostEnd) ||
	    hostEnd == std::string::npos)
		return base + "/" + loc;
	return base.substr(0, lastSlash + 1) + loc;
}

static std::string urlEncode(const std::string &s)
{
	static const char hex[] = "0123456789ABCDEF";
	std::string o;
	for (unsigned char ch : s) {
		if (isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
			o += (char)ch;
		} else {
			o += '%';
			o += hex[ch >> 4];
			o += hex[ch & 15];
		}
	}
	return o;
}

static std::string linkParam(const std::string &entry, const char *name)
{
	std::string key = std::string(name) + "=";
	size_t p = 0;
	while ((p = entry.find(key, p)) != std::string::npos) {
		/* must start a parameter: preceded by ';' or space */
		if (p > 0 && entry[p - 1] != ';' && entry[p - 1] != ' ') {
			p += key.size();
			continue;
		}
		p += key.size();
		if (p < entry.size() && entry[p] == '"') {
			size_t e = entry.find('"', p + 1);
			return entry.substr(p + 1, e == std::string::npos ? std::string::npos : e - p - 1);
		}
		size_t e = entry.find(';', p);
		std::string v = entry.substr(p, e == std::string::npos ? std::string::npos : e - p);
		while (!v.empty() && (v.back() == ' ' || v.back() == ','))
			v.pop_back();
		return v;
	}
	return {};
}

/* RFC 9725 ICE servers from Link headers, in libdatachannel's URL form */
static std::vector<std::string> iceServersFromLinks(const std::vector<std::string> &links)
{
	std::vector<std::string> out;
	for (const auto &header : links) {
		size_t p = 0;
		while ((p = header.find('<', p)) != std::string::npos) {
			size_t e = header.find('>', p);
			if (e == std::string::npos)
				break;
			size_t next = header.find('<', e);
			std::string url = header.substr(p + 1, e - p - 1);
			std::string params = header.substr(e + 1, next == std::string::npos ? std::string::npos : next - e - 1);
			p = e + 1;
			if (params.find("ice-server") == std::string::npos)
				continue;
			/* libjuice (OBS's ICE agent) does TURN over UDP only */
			if (url.rfind("turns:", 0) == 0 || url.find("transport=tcp") != std::string::npos)
				continue;
			if (url.rfind("turn:", 0) == 0) {
				std::string user = linkParam(params, "username");
				std::string cred = linkParam(params, "credential");
				if (!user.empty())
					url = "turn:" + urlEncode(user) + ":" + urlEncode(cred) + "@" + url.substr(5);
			} else if (url.rfind("stun:", 0) != 0) {
				continue;
			}
			out.push_back(url);
		}
	}
	return out;
}

static std::string redactIce(const std::string &s)
{
	size_t at = s.find('@');
	return at == std::string::npos ? s : "turn:***@" + s.substr(at + 1);
}

/* ------------------------------------------------------------------------------------
 * The output
 * ---------------------------------------------------------------------------------- */

static constexpr const char *kAudioMid = "0";
static constexpr const char *kVideoMid = "1";
static constexpr int kAudioPt = 111;
static constexpr int kVideoPt = 96;
static constexpr uint16_t kMaxFragment = 1200;
static constexpr int kGatherTimeoutMs = 3000;

class TallyfoxWhip {
public:
	explicit TallyfoxWhip(obs_output_t *o) : output(o) {}
	~TallyfoxWhip()
	{
		destroying = true; /* the output is going away: no more signals to OBS about it */
		abortFlag = true;
		gatherCv.notify_all();
		std::lock_guard<std::mutex> l(lifecycle);
		if (worker.joinable())
			worker.join();
		teardown();
	}

	bool start()
	{
		std::lock_guard<std::mutex> l(lifecycle);
		if (!librariesReady())
			return false;
		if (!obs_output_can_begin_data_capture(output, 0))
			return false;
		if (!obs_output_initialize_encoders(output, 0))
			return false;
		if (worker.joinable())
			worker.join();
		abortFlag = false;
		worker = std::thread(&TallyfoxWhip::startThread, this);
		return true;
	}

	/* from OBS (signal = true) or after a failure (signal = false) */
	void stop(bool signal)
	{
		abortFlag = true;
		gatherCv.notify_all();
		std::lock_guard<std::mutex> l(lifecycle);
		if (worker.joinable()) {
			if (worker.get_id() == std::this_thread::get_id())
				worker.detach();
			else
				worker.join();
		}
		worker = std::thread(&TallyfoxWhip::stopThread, this, signal);
	}

	void data(encoder_packet *packet)
	{
		if (!packet) {
			stop(false);
			obs_output_signal_stop(output, OBS_OUTPUT_ENCODE_ERROR);
			return;
		}
		const bool audio = packet->type == OBS_ENCODER_AUDIO;
		const int tr = audio ? audioTrack.load() : videoTrack.load();
		if (tr < 0)
			return;
		if (!haveBaseDts) {
			baseDts = packet->dts_usec;
			haveBaseDts = true;
		}
		/* RTP timestamps straight from the encoder's clock: no drift, A/V stay aligned */
		const int64_t clock = audio ? 48000 : 90000;
		const int64_t elapsed = packet->dts_usec - baseDts;
		const uint32_t ts = (audio ? audioTsBase : videoTsBase) + (uint32_t)(int64_t)(elapsed * clock / 1000000);
		if (!g_rtc.isOpen(tr))
			return;
		g_rtc.setTrackRtpTimestamp(tr, ts);
		if (g_rtc.setNeedsToSendRtcpSr) {
			uint64_t now = os_gettime_ns();
			uint64_t &last = audio ? lastAudioSr : lastVideoSr;
			if (now - last > 1000000000ULL) {
				g_rtc.setNeedsToSendRtcpSr(tr);
				last = now;
			}
		}
		if (g_rtc.sendMessage(tr, reinterpret_cast<const char *>(packet->data), (int)packet->size) >= 0)
			totalBytes += packet->size;
	}

	uint64_t bytes() const { return totalBytes.load(); }
	int connectMs() const { return connectTimeMs.load(); }

private:
	obs_output_t *output;
	std::mutex lifecycle;
	std::thread worker;
	std::atomic<bool> abortFlag{false};
	std::atomic<bool> running{false};
	std::atomic<bool> closing{false};
	std::atomic<bool> destroying{false};

	std::atomic<int> pc{-1};
	std::atomic<int> audioTrack{-1};
	std::atomic<int> videoTrack{-1};
	std::string resourceUrl;
	std::string token;

	std::mutex gatherMutex;
	std::condition_variable gatherCv;
	bool gathered = false;

	uint32_t audioTsBase = 0, videoTsBase = 0;
	int64_t baseDts = 0;
	bool haveBaseDts = false;
	uint64_t lastAudioSr = 0, lastVideoSr = 0;
	std::atomic<uint64_t> totalBytes{0};
	std::atomic<int> connectTimeMs{0};
	uint64_t connectingSinceNs = 0;
	std::atomic<bool> reportedConnected{false};

	static const char *candType(const char *cand)
	{
		const char *t = strstr(cand, "typ ");
		if (!t)
			return "?";
		t += 4;
		return !strncmp(t, "host", 4)    ? "local network"
		       : !strncmp(t, "srflx", 5) ? "public address"
		       : !strncmp(t, "prflx", 5) ? "address seen by the other side"
		       : !strncmp(t, "relay", 5) ? "TURN relay"
						 : "?";
	}

	static TallyfoxWhip *self(void *ptr) { return static_cast<TallyfoxWhip *>(ptr); }

	static void onGathering(int, int state, void *ptr)
	{
		auto *s = self(ptr);
		if (!s || state != RTC_GATHERING_COMPLETE)
			return;
		{
			std::lock_guard<std::mutex> l(s->gatherMutex);
			s->gathered = true;
		}
		s->gatherCv.notify_all();
	}

	static void onState(int id, int state, void *ptr)
	{
		auto *s = self(ptr);
		if (!s || s->closing || s->destroying)
			return;
		switch (state) {
		case RTC_CONNECTING:
			obs_log(LOG_INFO, "[WebRTC] Connecting to the guest");
			break;
		case RTC_CONNECTED: {
			s->connectTimeMs = (int)((os_gettime_ns() - s->connectingSinceNs) / 1000000);
			char local[256] = {}, remote[256] = {};
			if (g_rtc.getSelectedCandidatePair &&
			    g_rtc.getSelectedCandidatePair(id, local, sizeof(local), remote, sizeof(remote)) >= 0)
				obs_log(LOG_INFO, "[WebRTC] Connected in %d ms%s (here: %s, guest: %s)",
					s->connectTimeMs.load(),
					strstr(local, "typ relay") || strstr(remote, "typ relay") ? " through a TURN relay" : "",
					candType(local), candType(remote));
			else
				obs_log(LOG_INFO, "[WebRTC] Connected in %d ms", s->connectTimeMs.load());
			s->reportedConnected = true;
			break;
		}
		case RTC_DISCONNECTED:
			obs_log(LOG_WARNING, "[WebRTC] Connection to the guest lost");
			s->stop(false);
			obs_output_signal_stop(s->output, OBS_OUTPUT_DISCONNECTED);
			break;
		case RTC_FAILED:
			obs_log(LOG_WARNING, "[WebRTC] Connection failed: the guest left, or no network path worked");
			s->stop(false);
			obs_output_signal_stop(s->output, OBS_OUTPUT_ERROR);
			break;
		default:
			break;
		}
	}

	void startThread()
	{
		const int code = connect();
		if (code == OBS_OUTPUT_SUCCESS) {
			running = true;
			obs_output_begin_data_capture(output, 0);
			return;
		}
		teardown();
		if (destroying)
			return;
		/* stopped by the user while connecting: OBS still wants its stop signal */
		obs_output_signal_stop(output, abortFlag ? OBS_OUTPUT_SUCCESS : code);
	}

	int connect()
	{
		obs_service_t *service = obs_output_get_service(output);
		if (!service) {
			obs_output_set_last_error(output, "No WHIP service");
			return OBS_OUTPUT_ERROR;
		}
		const char *url = obs_service_get_connect_info(service, OBS_SERVICE_CONNECT_INFO_SERVER_URL);
		const char *tok = obs_service_get_connect_info(service, OBS_SERVICE_CONNECT_INFO_BEARER_TOKEN);
		const std::string endpoint = url ? url : "";
		token = tok ? tok : "";
		if (endpoint.empty()) {
			obs_output_set_last_error(output, "No WHIP URL");
			return OBS_OUTPUT_BAD_PATH;
		}

		/* 1. the endpoint's ICE servers (STUN + TURN), so the offer can carry relay
		 *    candidates that work through any NAT */
		HttpResult opt = httpRequest("OPTIONS", endpoint, token, nullptr, nullptr, 4000, &abortFlag);
		if (abortFlag)
			return OBS_OUTPUT_SUCCESS;
		std::vector<std::string> ice = iceServersFromLinks(opt.header("link"));
		if (ice.empty()) {
			obs_log(LOG_INFO, "[WebRTC] The WHIP server lists no ICE servers (%s); using public STUN",
				opt.error.empty() ? ("HTTP " + std::to_string(opt.code)).c_str() : opt.error.c_str());
			ice = {"stun:stun.l.google.com:19302", "stun:stun.cloudflare.com:3478"};
		} else {
			std::string list;
			for (const auto &s : ice)
				list += (list.empty() ? "" : ", ") + redactIce(s);
			obs_log(LOG_INFO, "[WebRTC] ICE servers: %s", list.c_str());
		}

		/* 2. peer connection + tracks */
		std::vector<const char *> iceC;
		for (const auto &s : ice)
			iceC.push_back(s.c_str());
		Padded<RtcConfiguration> cfg;
		cfg.v.iceServers = iceC.data();
		cfg.v.iceServersCount = (int)iceC.size();
		cfg.v.disableAutoNegotiation = true;
		closing = false;
		gathered = false;
		reportedConnected = false;
		connectingSinceNs = os_gettime_ns();
		int id = g_rtc.createPeerConnection(&cfg.v);
		if (id < 0) {
			obs_output_set_last_error(output, "Could not create the WebRTC connection");
			return OBS_OUTPUT_ERROR;
		}
		pc = id;
		g_rtc.setUserPointer(id, this);
		g_rtc.setStateChangeCallback(id, (StateCb)&TallyfoxWhip::onState);
		g_rtc.setGatheringStateChangeCallback(id, (GatherCb)&TallyfoxWhip::onGathering);

		std::mt19937 rng((uint32_t)os_gettime_ns() ^ (uint32_t)(uintptr_t)this);
		const char alphabet[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
		std::string streamId, cname;
		for (int i = 0; i < 16; i++) {
			streamId += alphabet[rng() % (sizeof(alphabet) - 1)];
			cname += alphabet[rng() % (sizeof(alphabet) - 1)];
		}
		const std::string audioTrackId = streamId + "-audio", videoTrackId = streamId + "-video";
		const uint32_t ssrc = (rng() & 0x7fffff00u) | 0x100u;
		audioTsBase = (uint32_t)rng();
		videoTsBase = (uint32_t)rng();
		haveBaseDts = false;

		if (obs_output_get_audio_encoder(output, 0)) {
			Padded<RtcTrackInit> t;
			t.v.direction = RTC_DIRECTION_SENDONLY;
			t.v.codec = RTC_CODEC_OPUS;
			t.v.payloadType = kAudioPt;
			t.v.ssrc = ssrc;
			t.v.mid = kAudioMid;
			t.v.name = cname.c_str();
			t.v.msid = streamId.c_str();
			t.v.trackId = audioTrackId.c_str();
			int tr = g_rtc.addTrackEx(id, &t.v);
			if (tr < 0 || !setPacketizer(tr, false, ssrc, cname, rng)) {
				obs_output_set_last_error(output, "Could not set up the WebRTC audio track");
				return OBS_OUTPUT_ERROR;
			}
			g_rtc.chainRtcpSrReporter(tr);
			audioTrack = tr;
		}
		if (obs_output_get_video_encoder(output)) {
			Padded<RtcTrackInit> t;
			t.v.direction = RTC_DIRECTION_SENDONLY;
			t.v.codec = RTC_CODEC_H264;
			t.v.payloadType = kVideoPt;
			t.v.ssrc = ssrc + 1;
			t.v.mid = kVideoMid;
			t.v.name = cname.c_str();
			t.v.msid = streamId.c_str();
			t.v.trackId = videoTrackId.c_str();
			t.v.profile = "profile-level-id=42e01f;packetization-mode=1;level-asymmetry-allowed=1";
			int tr = g_rtc.addTrackEx(id, &t.v);
			if (tr < 0 || !setPacketizer(tr, true, ssrc + 1, cname, rng)) {
				obs_output_set_last_error(output, "Could not set up the WebRTC video track");
				return OBS_OUTPUT_ERROR;
			}
			g_rtc.chainRtcpSrReporter(tr);
			/* resend lost packets on request: about 1.5 s of video at return-feed rates */
			g_rtc.chainRtcpNackResponder(tr, 1024);
			videoTrack = tr;
		}

		/* 3. gather every candidate before sending the offer: a WHIP receiver that does not
		 *    trickle (VDO.Ninja's guest page) only ever learns the ones inside it */
		if (g_rtc.setLocalDescription(id, "offer") < 0) {
			obs_output_set_last_error(output, "Could not create the WebRTC offer");
			return OBS_OUTPUT_ERROR;
		}
		{
			std::unique_lock<std::mutex> l(gatherMutex);
			gatherCv.wait_for(l, std::chrono::milliseconds(kGatherTimeoutMs),
					  [this] { return gathered || abortFlag.load(); });
		}
		if (abortFlag)
			return OBS_OUTPUT_SUCCESS;
		std::string offer(64 * 1024, '\0');
		int n = g_rtc.getLocalDescription(id, offer.data(), (int)offer.size());
		if (n <= 0) {
			obs_output_set_last_error(output, "Could not read the WebRTC offer");
			return OBS_OUTPUT_ERROR;
		}
		offer.resize(strlen(offer.c_str()));
		int host = 0, srflx = 0, relay = 0;
		for (size_t p = 0; (p = offer.find("a=candidate:", p)) != std::string::npos; p++) {
			size_t e = offer.find('\n', p);
			std::string line = offer.substr(p, e == std::string::npos ? std::string::npos : e - p);
			if (line.find(" typ relay") != std::string::npos)
				relay++;
			else if (line.find(" typ srflx") != std::string::npos)
				srflx++;
			else
				host++;
		}
		obs_log(LOG_INFO, "[WebRTC] Offer has %d local, %d public (STUN) and %d relay (TURN) candidates%s", host,
			srflx, relay, gathered ? "" : " (gathering still running after 3 s; sending what we have)");

		/* 4. offer -> answer */
		HttpResult post = httpRequest("POST", endpoint, token, "application/sdp", &offer, 10000, &abortFlag);
		if (abortFlag)
			return OBS_OUTPUT_SUCCESS;
		if (!post.error.empty()) {
			obs_log(LOG_WARNING, "[WebRTC] WHIP POST failed: %s", post.error.c_str());
			obs_output_set_last_error(output, post.error.c_str());
			return OBS_OUTPUT_CONNECT_FAILED;
		}
		if (post.code == 401 || post.code == 403 || post.code == 404) {
			obs_log(LOG_WARNING, "[WebRTC] WHIP server refused the offer: HTTP %ld", post.code);
			return OBS_OUTPUT_INVALID_STREAM;
		}
		if (post.code != 200 && post.code != 201) {
			obs_log(LOG_WARNING, "[WebRTC] WHIP server answered HTTP %ld: %.200s", post.code,
				post.body.c_str());
			return OBS_OUTPUT_CONNECT_FAILED;
		}
		auto loc = post.header("location");
		resourceUrl = loc.empty() ? std::string() : resolveUrl(endpoint, loc.front());
		int remoteCandidates = 0;
		for (size_t p = 0; (p = post.body.find("a=candidate:", p)) != std::string::npos; p++)
			remoteCandidates++;
		obs_log(LOG_INFO, "[WebRTC] Answer received (%d candidates from the guest)", remoteCandidates);
		if (g_rtc.setRemoteDescription(id, post.body.c_str(), "answer") < 0) {
			obs_log(LOG_WARNING, "[WebRTC] The answer could not be applied: %.300s", post.body.c_str());
			obs_output_set_last_error(output, "The WHIP server's answer could not be used");
			return OBS_OUTPUT_ERROR;
		}
		return OBS_OUTPUT_SUCCESS;
	}

	template<typename Rng>
	bool setPacketizer(int tr, bool video, uint32_t ssrc, const std::string &cname, Rng &rng)
	{
		const uint16_t seq = (uint16_t)rng();
		const uint32_t ts = video ? videoTsBase : audioTsBase;
		if (g_rtc.newPacketizer) {
			Padded<RtcPacketizerInit> p;
			p.v.ssrc = ssrc;
			p.v.cname = cname.c_str();
			p.v.payloadType = (uint8_t)(video ? kVideoPt : kAudioPt);
			p.v.clockRate = video ? 90000 : 48000;
			p.v.sequenceNumber = seq;
			p.v.timestamp = ts;
			if (video) {
				p.v.maxFragmentSize = kMaxFragment;
				p.v.nalSeparator = RTC_NAL_SEPARATOR_START_SEQUENCE;
			}
			return (video ? g_rtc.setH264Packetizer : g_rtc.setOpusPacketizer)(tr, &p.v) >= 0;
		}
		Padded<RtcPacketizerInitOld> p;
		p.v.ssrc = ssrc;
		p.v.cname = cname.c_str();
		p.v.payloadType = (uint8_t)(video ? kVideoPt : kAudioPt);
		p.v.clockRate = video ? 90000 : 48000;
		p.v.sequenceNumber = seq;
		p.v.timestamp = ts;
		if (video) {
			p.v.maxFragmentSize = kMaxFragment;
			p.v.nalSeparator = RTC_NAL_SEPARATOR_START_SEQUENCE;
		}
		return (video ? g_rtc.setH264Packetizer : g_rtc.setOpusPacketizer)(tr, &p.v) >= 0;
	}

	void teardown()
	{
		closing = true;
		audioTrack = -1;
		videoTrack = -1;
		int id = pc.exchange(-1);
		if (id >= 0) {
			g_rtc.setStateChangeCallback(id, nullptr);
			g_rtc.setGatheringStateChangeCallback(id, nullptr);
			g_rtc.deletePeerConnection(id);
		}
	}

	void stopThread(bool signal)
	{
		teardown();
		if (!resourceUrl.empty()) {
			HttpResult del = httpRequest("DELETE", resourceUrl, token, nullptr, nullptr, 3000, nullptr);
			if (!del.error.empty())
				obs_log(LOG_INFO, "[WebRTC] DELETE of the WHIP session failed: %s", del.error.c_str());
			resourceUrl.clear();
		}
		if (running && signal && !destroying)
			obs_output_signal_stop(output, OBS_OUTPUT_SUCCESS);
		running = false;
		totalBytes = 0;
		connectTimeMs = 0;
	}
};

} // namespace

bool tallyfoxWhipAvailable()
{
	return librariesReady();
}

void registerTallyfoxWhipOutput()
{
	struct obs_output_info info = {};
	info.id = TALLYFOX_WHIP_OUTPUT_ID;
	info.flags = OBS_OUTPUT_AV | OBS_OUTPUT_ENCODED | OBS_OUTPUT_SERVICE;
	info.get_name = [](void *) -> const char * { return "Tallyfox WebRTC (WHIP) sender"; };
	info.create = [](obs_data_t *, obs_output_t *output) -> void * { return new TallyfoxWhip(output); };
	info.destroy = [](void *d) { delete static_cast<TallyfoxWhip *>(d); };
	info.start = [](void *d) -> bool { return static_cast<TallyfoxWhip *>(d)->start(); };
	info.stop = [](void *d, uint64_t) { static_cast<TallyfoxWhip *>(d)->stop(true); };
	info.encoded_packet = [](void *d, struct encoder_packet *p) { static_cast<TallyfoxWhip *>(d)->data(p); };
	info.get_total_bytes = [](void *d) -> uint64_t { return static_cast<TallyfoxWhip *>(d)->bytes(); };
	info.get_connect_time_ms = [](void *d) -> int { return static_cast<TallyfoxWhip *>(d)->connectMs(); };
	info.encoded_video_codecs = "h264";
	info.encoded_audio_codecs = "opus";
	info.protocols = "WHIP";
	obs_register_output(&info);
}
