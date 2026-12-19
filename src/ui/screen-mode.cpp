#include "screen-mode.hpp"

#include <obs.h>

#include <QHash>
#include <QRect>
#include <QScreen>
#include <QStringList>

#include <algorithm>
#include <cmath>

#if defined(__APPLE__)
#include <CoreGraphics/CoreGraphics.h>
#elif defined(_WIN32)
#include <windows.h>
#include <string>
#endif

namespace ScreenMode {

static bool sameHz(double a, double b)
{
	return std::fabs(a - b) < 0.02; /* 59.94 and 60 stay apart */
}

static QString hzText(double hz)
{
	return std::fabs(hz - std::round(hz)) < 0.005 ? QString::number((int)std::lround(hz))
						      : QString::number(hz, 'f', 2);
}

QString Mode::key() const
{
	return QStringLiteral("%1x%2@%3").arg(width).arg(height).arg(hzText(hz));
}

QString Mode::label() const
{
	return QStringLiteral("%1×%2 @ %3 Hz").arg(width).arg(height).arg(hzText(hz));
}

Mode Mode::fromKey(const QString &key)
{
	Mode m;
	const QStringList at = key.split('@');
	const QStringList wh = at.value(0).split('x');
	if (at.size() != 2 || wh.size() != 2)
		return m;
	m.width = wh[0].toInt();
	m.height = wh[1].toInt();
	m.hz = at[1].toDouble();
	return m;
}

Mode project()
{
	Mode m;
	obs_video_info ovi = {};
	if (obs_get_video_info(&ovi) && ovi.fps_den) {
		m.width = (int)ovi.output_width;
		m.height = (int)ovi.output_height;
		m.hz = (double)ovi.fps_num / (double)ovi.fps_den;
	}
	return m;
}

/* ---------------------------------------------------------------- platforms */

#if defined(__APPLE__)

struct Native {
	CGDirectDisplayID id = kCGNullDirectDisplay;
	CGDisplayModeRef original = nullptr; /* to put back */
};

static CGDirectDisplayID displayFor(QScreen *s)
{
	CGDirectDisplayID ids[32];
	uint32_t n = 0;
	if (!s || CGGetActiveDisplayList(32, ids, &n) != kCGErrorSuccess)
		return kCGNullDirectDisplay;
	const QRect g = s->geometry(); /* both: points, from the top left of the main screen */
	for (uint32_t i = 0; i < n; i++) {
		const CGRect b = CGDisplayBounds(ids[i]);
		if ((int)b.origin.x == g.x() && (int)b.origin.y == g.y() && (int)b.size.width == g.width() &&
		    (int)b.size.height == g.height())
			return ids[i];
	}
	return kCGNullDirectDisplay;
}

static Mode toMode(CGDisplayModeRef m)
{
	Mode r;
	r.width = (int)CGDisplayModeGetPixelWidth(m);
	r.height = (int)CGDisplayModeGetPixelHeight(m);
	r.hz = CGDisplayModeGetRefreshRate(m);
	if (r.hz <= 0)
		r.hz = 60; /* built-in panels report 0 */
	return r;
}

static CFArrayRef copyModes(CGDirectDisplayID id)
{
	const void *keys[] = {kCGDisplayShowDuplicateLowResolutionModes};
	const void *values[] = {kCFBooleanTrue};
	CFDictionaryRef opt = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
						 &kCFTypeDictionaryValueCallBacks);
	CFArrayRef list = CGDisplayCopyAllDisplayModes(id, opt);
	CFRelease(opt);
	return list;
}

bool supported()
{
	return true;
}

static QList<Mode> nativeModes(QScreen *s)
{
	QList<Mode> out;
	const CGDirectDisplayID id = displayFor(s);
	if (id == kCGNullDirectDisplay)
		return out;
	CFArrayRef list = copyModes(id);
	if (!list)
		return out;
	for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
		auto m = (CGDisplayModeRef)CFArrayGetValueAtIndex(list, i);
		if (CGDisplayModeIsUsableForDesktopGUI(m))
			out.append(toMode(m));
	}
	CFRelease(list);
	return out;
}

Mode current(QScreen *s)
{
	const CGDirectDisplayID id = displayFor(s);
	if (id == kCGNullDirectDisplay)
		return Mode();
	CGDisplayModeRef m = CGDisplayCopyDisplayMode(id);
	if (!m)
		return Mode();
	const Mode r = toMode(m);
	CGDisplayModeRelease(m);
	return r;
}

static QString setMode(CGDirectDisplayID id, CGDisplayModeRef mode)
{
	CGDisplayConfigRef cfg = nullptr;
	if (CGBeginDisplayConfiguration(&cfg) != kCGErrorSuccess)
		return QStringLiteral("macOS refused to change the screen");
	CGConfigureDisplayWithDisplayMode(cfg, id, mode, nullptr);
	/* for Tallyfox only: macOS puts it back by itself if OBS ends without stopping the output */
	const CGError e = CGCompleteDisplayConfiguration(cfg, kCGConfigureForAppOnly);
	if (e != kCGErrorSuccess) {
		CGCancelDisplayConfiguration(cfg);
		return QStringLiteral("macOS refused the screen format (error %1)").arg((int)e);
	}
	return QString();
}

static QString applyNative(QScreen *s, const Mode &want, Native &held)
{
	held.id = displayFor(s);
	if (held.id == kCGNullDirectDisplay)
		return QStringLiteral("Can't find this screen");
	CFArrayRef list = copyModes(held.id);
	CGDisplayModeRef best = nullptr;
	for (CFIndex i = 0; list && i < CFArrayGetCount(list); i++) {
		auto m = (CGDisplayModeRef)CFArrayGetValueAtIndex(list, i);
		const Mode r = toMode(m);
		if (!CGDisplayModeIsUsableForDesktopGUI(m) || r.width != want.width || r.height != want.height ||
		    !sameHz(r.hz, want.hz))
			continue;
		/* a 1:1 mode before a HiDPI one of the same signal: nothing drawn at twice the size */
		if (!best || CGDisplayModeGetWidth(m) == CGDisplayModeGetPixelWidth(m))
			best = m;
	}
	QString err = best ? QString() : QStringLiteral("The screen has no %1 format").arg(want.label());
	if (best) {
		held.original = CGDisplayCopyDisplayMode(held.id);
		err = setMode(held.id, best);
		if (!err.isEmpty() && held.original) {
			CGDisplayModeRelease(held.original);
			held.original = nullptr;
		}
	}
	if (list)
		CFRelease(list);
	return err;
}

static void restoreNative(Native &held)
{
	if (held.original) {
		setMode(held.id, held.original);
		CGDisplayModeRelease(held.original);
		held.original = nullptr;
	}
}

#elif defined(_WIN32)

struct Native {
	std::wstring device;
	bool changed = false;
};

struct FindMonitor {
	QPoint origin;
	std::wstring device;
};

static BOOL CALLBACK findMonitor(HMONITOR mon, HDC, LPRECT, LPARAM param)
{
	auto *f = reinterpret_cast<FindMonitor *>(param);
	MONITORINFOEXW mi = {};
	mi.cbSize = sizeof(mi);
	if (GetMonitorInfoW(mon, &mi) && mi.rcMonitor.left == f->origin.x() && mi.rcMonitor.top == f->origin.y()) {
		f->device = mi.szDevice;
		return FALSE;
	}
	return TRUE;
}

/* "\\.\DISPLAY2": Qt keeps each screen's top left corner in the system's own pixels */
static std::wstring deviceFor(QScreen *s)
{
	if (!s)
		return std::wstring();
	FindMonitor f{s->geometry().topLeft(), std::wstring()};
	EnumDisplayMonitors(nullptr, nullptr, findMonitor, reinterpret_cast<LPARAM>(&f));
	return f.device;
}

/* Windows counts 59.94 Hz as "59" */
static double realHz(DWORD f)
{
	return (f == 23 || f == 29 || f == 59 || f == 119) ? (double)(f + 1) * 1000.0 / 1001.0 : (double)f;
}

bool supported()
{
	return true;
}

static QList<Mode> nativeModes(QScreen *s)
{
	QList<Mode> out;
	const std::wstring dev = deviceFor(s);
	if (dev.empty())
		return out;
	DEVMODEW dm = {};
	dm.dmSize = sizeof(dm);
	for (DWORD i = 0; EnumDisplaySettingsExW(dev.c_str(), i, &dm, 0); i++) {
		if (dm.dmBitsPerPel != 32)
			continue;
		Mode m;
		m.width = (int)dm.dmPelsWidth;
		m.height = (int)dm.dmPelsHeight;
		m.hz = realHz(dm.dmDisplayFrequency);
		out.append(m);
	}
	return out;
}

Mode current(QScreen *s)
{
	Mode m;
	const std::wstring dev = deviceFor(s);
	DEVMODEW dm = {};
	dm.dmSize = sizeof(dm);
	if (!dev.empty() && EnumDisplaySettingsExW(dev.c_str(), ENUM_CURRENT_SETTINGS, &dm, 0)) {
		m.width = (int)dm.dmPelsWidth;
		m.height = (int)dm.dmPelsHeight;
		m.hz = realHz(dm.dmDisplayFrequency);
	}
	return m;
}

static QString applyNative(QScreen *s, const Mode &want, Native &held)
{
	held.device = deviceFor(s);
	if (held.device.empty())
		return QStringLiteral("Can't find this screen");
	DEVMODEW dm = {};
	dm.dmSize = sizeof(dm);
	for (DWORD i = 0; EnumDisplaySettingsExW(held.device.c_str(), i, &dm, 0); i++) {
		if (dm.dmBitsPerPel != 32 || (int)dm.dmPelsWidth != want.width || (int)dm.dmPelsHeight != want.height ||
		    !sameHz(realHz(dm.dmDisplayFrequency), want.hz))
			continue;
		dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | DM_BITSPERPEL;
		/* temporary: Windows puts the screen back by itself if OBS ends */
		const LONG r = ChangeDisplaySettingsExW(held.device.c_str(), &dm, nullptr, CDS_FULLSCREEN, nullptr);
		if (r != DISP_CHANGE_SUCCESSFUL)
			return QStringLiteral("Windows refused the screen format (%1)").arg((int)r);
		held.changed = true;
		return QString();
	}
	return QStringLiteral("The screen has no %1 format").arg(want.label());
}

static void restoreNative(Native &held)
{
	if (held.changed)
		ChangeDisplaySettingsExW(held.device.c_str(), nullptr, nullptr, 0, nullptr);
	held.changed = false;
}

#else

struct Native {};

bool supported()
{
	return false;
}

static QList<Mode> nativeModes(QScreen *)
{
	return QList<Mode>();
}

Mode current(QScreen *s)
{
	Mode m;
	if (s) {
		m.width = (int)std::lround(s->size().width() * s->devicePixelRatio());
		m.height = (int)std::lround(s->size().height() * s->devicePixelRatio());
		m.hz = s->refreshRate();
	}
	return m;
}

static QString applyNative(QScreen *, const Mode &, Native &)
{
	return QStringLiteral("Set the screen's format in the system's display settings");
}

static void restoreNative(Native &) {}

#endif

/* ---------------------------------------------------------------- shared */

QList<Mode> modes(QScreen *screen)
{
	QList<Mode> out;
	for (const Mode &m : nativeModes(screen)) {
		bool dup = false;
		for (const Mode &o : out)
			dup = dup || (o.width == m.width && o.height == m.height && sameHz(o.hz, m.hz));
		if (!dup)
			out.append(m);
	}
	std::sort(out.begin(), out.end(), [](const Mode &a, const Mode &b) {
		if (a.width != b.width)
			return a.width > b.width;
		if (a.height != b.height)
			return a.height > b.height;
		return a.hz > b.hz;
	});
	return out;
}

bool resolve(QScreen *screen, const QString &setting, Mode &out, QString &why)
{
	why.clear();
	if (setting.isEmpty() || !supported())
		return false;
	const bool matchProject = setting == "project";
	const Mode want = matchProject ? project() : Mode::fromKey(setting);
	if (!want.valid()) {
		why = "Unknown screen format";
		return false;
	}
	QList<Mode> same;
	for (const Mode &m : modes(screen))
		if (m.width == want.width && m.height == want.height)
			same.append(m);
	if (same.isEmpty()) {
		why = QStringLiteral("The screen has no %1×%2 format").arg(want.width).arg(want.height);
		return false;
	}
	/* the frame rate itself, else twice it (30 fps on a 60 Hz signal): every frame shown evenly */
	const double rates[] = {want.hz, want.hz * 2.0};
	for (double r : rates)
		for (const Mode &m : same)
			if (sameHz(m.hz, r)) {
				out = m;
				return true;
			}
	if (!matchProject) {
		why = QStringLiteral("The screen has no %1 format").arg(want.label());
		return false;
	}
	/* nothing that fits evenly: the nearest, and say so */
	const double target = want.hz <= 30.5 ? want.hz * 2.0 : want.hz;
	out = *std::min_element(same.begin(), same.end(), [target](const Mode &a, const Mode &b) {
		return std::fabs(a.hz - target) < std::fabs(b.hz - target);
	});
	why = QStringLiteral("No %1 Hz format on this screen: using %2 (motion may stutter)")
		      .arg(hzText(want.hz), out.label());
	return true;
}

struct Held {
	int count = 0;
	bool switched = false;
	Mode mode;
	Native native;
};
static QHash<QString, Held> g_held; /* by screen name */

QString acquire(QScreen *screen, const Mode &mode)
{
	if (!screen || !mode.valid())
		return QStringLiteral("No screen");
	const QString name = screen->name();
	auto it = g_held.find(name);
	if (it != g_held.end()) {
		if (it->mode.width == mode.width && it->mode.height == mode.height && sameHz(it->mode.hz, mode.hz)) {
			it->count++;
			return QString();
		}
		return QStringLiteral("Another output already set this screen to %1").arg(it->mode.label());
	}
	Held h;
	h.count = 1;
	h.mode = mode;
	const Mode now = current(screen);
	if (!(now.width == mode.width && now.height == mode.height && sameHz(now.hz, mode.hz))) {
		const QString err = applyNative(screen, mode, h.native);
		if (!err.isEmpty())
			return err;
		h.switched = true;
		blog(LOG_INFO, "[tallyfox-studio] Screen %s switched from %s to %s while the output runs",
		     name.toUtf8().constData(), now.label().toUtf8().constData(), mode.label().toUtf8().constData());
	}
	g_held.insert(name, h);
	return QString();
}

void release(const QString &screenName)
{
	auto it = g_held.find(screenName);
	if (it == g_held.end() || --it->count > 0)
		return;
	restoreNative(it->native);
	if (it->switched)
		blog(LOG_INFO, "[tallyfox-studio] Screen %s back to its own format", screenName.toUtf8().constData());
	g_held.erase(it);
}

void nudgeAwake()
{
#if defined(_WIN32)
	SetThreadExecutionState(ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED); /* resets the idle timers */
#endif
}

} // namespace ScreenMode
