/*
 * Tallyfox Studio - native OBS render surface
 */
#include "obs-display.hpp"
#include "../settings.hpp"

#include <QPointer>
#include <algorithm>
#include <QSet>
#include <QTimer>
#include <QWindow>
#include <QScreen>
#include <QMouseEvent>
#include <QApplication>
#include <QLayout>
#include <QPlatformSurfaceEvent>
#include <graphics/graphics.h>
#include <graphics/matrix4.h>
#include <graphics/vec4.h>

#if !defined(_WIN32) && !defined(__APPLE__)
#include <obs-nix-platform.h>
#endif
#ifdef _WIN32
#include <windows.h>
#include <cwchar>
#endif
#ifdef __APPLE__
#include <ApplicationServices/ApplicationServices.h>
#include <unistd.h>
#endif
#ifdef OPENMIX_HAVE_XCB
#include <xcb/xcb.h>
#include <unistd.h>
#include <cstring>
#endif
#include <QGuiApplication>
#include <QWindow>
#ifdef OPENMIX_HAVE_WAYLAND
#include <qpa/qplatformnativeinterface.h>
#endif
#include "displays-covered.hpp"

/* Linux under Wayland: child windows are subsurfaces, which the compositor neither clips to
 * their parent nor lets a program place outside it the way X11 does */
static bool onWayland()
{
#if defined(_WIN32) || defined(__APPLE__)
	return false;
#else
	return obs_get_nix_platform() == OBS_NIX_PLATFORM_WAYLAND;
#endif
}

static bool toGsWindow(QWidget *w, gs_window &gw)
{
#ifdef _WIN32
	gw.hwnd = (HWND)w->winId();
	return true;
#elif defined(__APPLE__)
	gw.view = (id)w->winId();
	return true;
#else
	switch (obs_get_nix_platform()) {
	case OBS_NIX_PLATFORM_X11_EGL:
		gw.id = (uint32_t)w->winId();
		gw.display = obs_get_nix_platform_display();
		return true;
#ifdef OPENMIX_HAVE_WAYLAND
	case OBS_NIX_PLATFORM_WAYLAND: {
		/* OBS wants the window's wl_surface (as OBS's own previews do) */
		QPlatformNativeInterface *native = QGuiApplication::platformNativeInterface();
		QWindow *win = w->windowHandle();
		gw.display = native && win ? native->nativeResourceForWindow("surface", win) : nullptr;
		return gw.display != nullptr;
	}
#endif
	default:
		return false;
	}
#endif
}

/* ------------------------------------------------------------------ */
/* DisplayGovernor                                                    */
/*
 * Every OMDisplay is its own swap chain that OBS draws on its render thread every frame, and
 * that Windows has to compose. With an input bar, the preview/program panes and a monitor
 * wall that is dozens of full-rate redraws, which competes with games and makes the whole
 * desktop stutter. The governor keeps outputs untouched and:
 *   - stops drawing displays nobody can see (minimised / hidden windows, or - on Windows -
 *     a screen covered by another program's fullscreen window, like a game);
 *   - draws thumbnails (input bar, monitor wall tiles) at the thumbnail frame rate: the
 *     governor enables a thumbnail, OBS draws it once, and its draw callback disables it
 *     again until the next tick.
 * Nothing here changes what the outputs, streams or recordings get.
 */
class DisplayGovernor : public QObject {
public:
	static DisplayGovernor *instance()
	{
		static DisplayGovernor *g = new DisplayGovernor();
		return g;
	}
	void add(OMDisplay *d) { m_displays.insert(d); }
	void remove(OMDisplay *d) { m_displays.remove(d); }
	QString describe() const
	{
		int every = 0, throttled = 0, paused = 0;
		for (OMDisplay *d : m_displays) {
			obs_display_t *disp = d->m_display.load();
			if (!disp || !obs_display_enabled(disp))
				paused++;
			else if (d->m_throttled)
				throttled++;
			else
				every++;
		}
		return QStringLiteral("%1 previews: %2 drawing every frame, %3 throttled, %4 paused or not shown")
			.arg(QString::number(m_displays.size()), QString::number(every), QString::number(throttled),
			     QString::number(paused));
	}
	/* a scroll or resize moved displays: once it settles, check each one's native view once
	 * more (macOS could leave one that had been scrolled out of sight hidden or misplaced) */
	void scheduleResync()
	{
		if (!m_resync) {
			m_resync = new QTimer(this);
			m_resync->setSingleShot(true);
			m_resync->setInterval(150);
			connect(m_resync, &QTimer::timeout, this, [this]() {
				const QSet<OMDisplay *> all = m_displays;
				for (OMDisplay *d : all)
					if (m_displays.contains(d))
						d->syncNativeGeometry(true);
			});
		}
		m_resync->start();
	}
	void applySettings()
	{
		const auto &st = OpenMixSettings::get();
		int fps = std::clamp(st.thumbnailFps, 0, 120);
		m_timer.setInterval(fps > 0 ? std::max(8, 1000 / fps) : 100);
		tick();
	}

private:
	DisplayGovernor()
	{
		connect(&m_timer, &QTimer::timeout, this, &DisplayGovernor::tick);
		applySettings();
		m_timer.start();
	}

#ifdef _WIN32
	/* the screen another program's fullscreen window (a game, a video) is covering, if any */
	static HMONITOR coveredMonitor()
	{
		HWND fg = GetForegroundWindow();
		if (!fg || IsIconic(fg))
			return nullptr;
		DWORD pid = 0;
		GetWindowThreadProcessId(fg, &pid);
		if (pid == GetCurrentProcessId())
			return nullptr; /* OBS / Tallyfox itself (e.g. a fullscreen monitor wall) */
		wchar_t cls[64] = {};
		GetClassNameW(fg, cls, 63);
		if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd"))
			return nullptr; /* the desktop or the taskbar */
		RECT r;
		if (!GetWindowRect(fg, &r))
			return nullptr;
		HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
		MONITORINFO mi = {};
		mi.cbSize = sizeof(mi);
		if (!mon || !GetMonitorInfoW(mon, &mi))
			return nullptr;
		const RECT &m = mi.rcMonitor;
		if (r.left <= m.left && r.top <= m.top && r.right >= m.right && r.bottom >= m.bottom)
			return mon;
		return nullptr;
	}
#endif

#ifndef _WIN32
	/* the screen another program's fullscreen window covers, if any (macOS, Linux on X11) */
	static QScreen *coveredScreen()
	{
#ifdef __APPLE__
		/* on-screen windows, front to back; layer 0 = normal app windows (menu bar and Dock
		 * are on higher layers) */
		CFArrayRef list = CGWindowListCopyWindowInfo(
			kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
		if (!list)
			return nullptr;
		QScreen *result = nullptr;
		const pid_t self = getpid();
		for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
			auto info = (CFDictionaryRef)CFArrayGetValueAtIndex(list, i);
			int layer = 0, pid = 0;
			auto layerRef = (CFNumberRef)CFDictionaryGetValue(info, kCGWindowLayer);
			auto pidRef = (CFNumberRef)CFDictionaryGetValue(info, kCGWindowOwnerPID);
			if (!layerRef || !pidRef || !CFNumberGetValue(layerRef, kCFNumberIntType, &layer) ||
			    !CFNumberGetValue(pidRef, kCFNumberIntType, &pid) || layer != 0)
				continue;
			/* the frontmost normal window decides, as on Windows */
			if (pid != self) {
				CGRect b;
				auto boundsRef = (CFDictionaryRef)CFDictionaryGetValue(info, kCGWindowBounds);
				if (boundsRef && CGRectMakeWithDictionaryRepresentation(boundsRef, &b)) {
					/* CG and Qt both use points with the origin at the main screen's top left */
					const QRect win((int)b.origin.x, (int)b.origin.y, (int)b.size.width,
							(int)b.size.height);
					for (QScreen *s : QGuiApplication::screens())
						if (win.contains(s->geometry()))
							result = s;
				}
			}
			break;
		}
		CFRelease(list);
		return result;
#elif defined(OPENMIX_HAVE_XCB)
		if (obs_get_nix_platform() != OBS_NIX_PLATFORM_X11_EGL)
			return nullptr; /* Wayland does not let apps see other apps' windows */
		static xcb_connection_t *conn = nullptr;
		static xcb_window_t root = 0;
		static xcb_atom_t activeAtom = 0, pidAtom = 0;
		if (!conn) {
			conn = xcb_connect(nullptr, nullptr);
			if (!conn || xcb_connection_has_error(conn)) {
				if (conn)
					xcb_disconnect(conn);
				conn = nullptr;
				return nullptr;
			}
			root = xcb_setup_roots_iterator(xcb_get_setup(conn)).data->root;
			auto atom = [](const char *name) -> xcb_atom_t {
				xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(
					conn, xcb_intern_atom(conn, 0, (uint16_t)strlen(name), name), nullptr);
				xcb_atom_t a = r ? r->atom : 0;
				free(r);
				return a;
			};
			activeAtom = atom("_NET_ACTIVE_WINDOW");
			pidAtom = atom("_NET_WM_PID");
		}
		if (!activeAtom)
			return nullptr;
		xcb_window_t active = 0;
		if (auto *r = xcb_get_property_reply(
			    conn, xcb_get_property(conn, 0, root, activeAtom, XCB_ATOM_WINDOW, 0, 1), nullptr)) {
			if (xcb_get_property_value_length(r) >= 4)
				active = *(xcb_window_t *)xcb_get_property_value(r);
			free(r);
		}
		if (!active)
			return nullptr;
		if (auto *r = xcb_get_property_reply(
			    conn, xcb_get_property(conn, 0, active, pidAtom, XCB_ATOM_CARDINAL, 0, 1), nullptr)) {
			bool self = xcb_get_property_value_length(r) >= 4 &&
				    *(uint32_t *)xcb_get_property_value(r) == (uint32_t)getpid();
			free(r);
			if (self)
				return nullptr; /* OBS / Tallyfox itself */
		}
		auto *geo = xcb_get_geometry_reply(conn, xcb_get_geometry(conn, active), nullptr);
		if (!geo)
			return nullptr;
		auto *tr = xcb_translate_coordinates_reply(conn, xcb_translate_coordinates(conn, active, root, 0, 0),
							   nullptr);
		QScreen *result = nullptr;
		if (tr) {
			const QRect win(tr->dst_x, tr->dst_y, geo->width, geo->height);
			for (QScreen *s : QGuiApplication::screens()) {
				/* X11 coordinates are device pixels */
				const QRect g = s->geometry();
				const qreal dpr = s->devicePixelRatio();
				const QRect px(qRound(g.x() * dpr), qRound(g.y() * dpr), qRound(g.width() * dpr),
					       qRound(g.height() * dpr));
				if (win.contains(px))
					result = s;
			}
			free(tr);
		}
		free(geo);
		return result;
#else
		return nullptr;
#endif
	}
#endif

	void tick()
	{
		const auto &st = OpenMixSettings::get();
		const bool throttle = st.thumbnailFps > 0;
		const bool wantCovered = (st.pauseCoveredPreviews || st.pauseAllWhileFullscreen) && coveredScreenSupported();
#ifdef _WIN32
		HMONITOR covered = wantCovered ? coveredMonitor() : nullptr;
#else
		QScreen *covered = wantCovered ? coveredScreen() : nullptr;
#endif
		for (OMDisplay *d : m_displays) {
			obs_display_t *disp = d->m_display.load();
			if (!disp && onWayland() && d->isVisible()) {
				d->createDisplay(); /* its surface may have arrived without an event */
				disp = d->m_display.load();
			}
			if (!disp)
				continue;
			if (d->m_role == OMDisplay::Role::Output) {
				d->m_throttled = false;
				obs_display_set_enabled(disp, true);
				continue;
			}
			bool paused = st.pauseHiddenPreviews && !d->canBeSeen();
			if (!paused && covered) {
				if (st.pauseAllWhileFullscreen)
					paused = true;
				else
#ifdef _WIN32
					paused = MonitorFromWindow((HWND)d->winId(), MONITOR_DEFAULTTONEAREST) == covered;
#else
					paused = d->screen() == covered;
#endif
			}
			d->m_throttled = throttle && d->m_role == OMDisplay::Role::Thumbnail;
			/* a throttled display draws one frame and switches itself off again */
			obs_display_set_enabled(disp, !paused);
		}
	}

	QSet<OMDisplay *> m_displays;
	QTimer *m_resync = nullptr;
	QTimer m_timer;
};

QString OMDisplay::describeAll()
{
	return DisplayGovernor::instance()->describe();
}

void OMDisplay::applyPerformanceSettings()
{
	DisplayGovernor::instance()->applySettings();
}

bool OMDisplay::canBeSeen() const
{
	if (!isVisible())
		return false;
	const QWidget *top = window();
	if (!top || top->isMinimized() || !top->isVisible())
		return false;
	const QWindow *h = top->windowHandle();
	return h && h->isExposed();
}

void OMDisplay::setRole(Role role)
{
	m_role = role;
	if (obs_display_t *d = m_display.load()) {
		m_throttled = false;
		obs_display_set_enabled(d, true); /* the governor applies the new role on its next tick */
	}
}

/* ------------------------------------------------------------------ */
/* OMDisplay                                                          */

OMDisplay::OMDisplay(QWidget *parent, Role role) : QWidget(parent), m_role(role)
{
	DisplayGovernor::instance()->add(this);
	setAttribute(Qt::WA_PaintOnScreen);
	setAttribute(Qt::WA_StaticContents);
	setAttribute(Qt::WA_NoSystemBackground);
	setAttribute(Qt::WA_OpaquePaintEvent);
	setAttribute(Qt::WA_DontCreateNativeAncestors);
	setAttribute(Qt::WA_NativeWindow);
	setMinimumSize(64, 36);
}

OMDisplay::~OMDisplay()
{
	DisplayGovernor::instance()->remove(this);
	destroyDisplay();
	setSource(nullptr);
}

void OMDisplay::setSource(obs_source_t *source)
{
	OBSSource old;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_source.Get() == source)
			return;
		old = m_source;
		m_source = source;
	}
	/* "showing" lets sources that only decode when visible render here */
	if (m_showing) {
		if (old)
			obs_source_dec_showing(old);
		if (source)
			obs_source_inc_showing(source);
	}
}

/* m_bg is 0xRRGGBB like Qt's colours; OBS reads colours as 0xAABBGGRR */
static uint32_t obsColour(uint32_t rgb)
{
	return ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
}

void OMDisplay::draw(void *data, uint32_t cx, uint32_t cy)
{
	auto *self = static_cast<OMDisplay *>(data);
	/* thumbnails: this frame, then nothing until the governor's next tick */
	if (self->m_throttled)
		obs_display_set_enabled(self->m_display.load(), false);
	OBSSource src;
	{
		std::lock_guard<std::mutex> lock(self->m_mutex);
		src = self->m_source;
	}
	/* the picture area keeps the project's shape even when nothing is shown: black, framed by m_bg */
	uint32_t sw = src ? obs_source_get_width(src) : 0, sh = src ? obs_source_get_height(src) : 0;
	if (!sw || !sh) {
		obs_video_info ovi;
		if (!obs_get_video_info(&ovi))
			return;
		sw = ovi.base_width;
		sh = ovi.base_height;
	}
	if (self->m_parked.load())
		return; /* out of sight (Wayland): its one pixel stays the background colour */
	/* Wayland, partly scrolled out: the surface is only the part that can be seen, so lay the
	 * picture out for the whole widget and shift it by where that part starts */
	uint32_t fcx = cx, fcy = cy;
	int ox = 0, oy = 0;
	if (const int fw = self->m_fullW.load(); fw > 0) {
		fcx = (uint32_t)fw;
		fcy = (uint32_t)self->m_fullH.load();
		ox = self->m_offX.load();
		oy = self->m_offY.load();
	}
	double scale = std::min((double)fcx / sw, (double)fcy / sh);
	int w = (int)(sw * scale), h = (int)(sh * scale);
	int x = ((int)fcx - w) / 2 - ox, y = ((int)fcy - h) / 2 - oy;

	gs_viewport_push();
	gs_projection_push();
	const bool prevSrgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false);
	/* an output always paints opaque black under its picture: where nothing is (an empty Program,
	 * a camera that lost its signal) the screen shows black, never the window behind */
	const bool paint = self->m_bg != 0 || self->m_role == Role::Output;
	if (paint) {
		/* paint the surround ourselves: on macOS the display's own clear colour can come out
		 * black, which made the whole area look like the picture */
		gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
		vec4 bg;
		/* plain colour values with sRGB conversion off, so the grey is exactly the window's
		 * (converting it like OBS's clear turned it nearly black on Apple Silicon) */
		vec4_from_rgba(&bg, obsColour(self->m_bg));
		bg.w = 1.0f;
		gs_ortho(0.0f, (float)cx, 0.0f, (float)cy, -100.0f, 100.0f);
		gs_set_viewport(0, 0, (int)cx, (int)cy);
		gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), &bg);
		while (gs_effect_loop(solid, "Solid"))
			gs_draw_sprite(nullptr, 0, cx, cy);
	}
	gs_ortho(0.0f, (float)sw, 0.0f, (float)sh, -100.0f, 100.0f);
	gs_set_viewport(x, y, w, h);
	if (paint) {
		gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
		vec4 black;
		vec4_set(&black, 0.0f, 0.0f, 0.0f, 1.0f);
		gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), &black);
		while (gs_effect_loop(solid, "Solid"))
			gs_draw_sprite(nullptr, 0, sw, sh);
	}
	gs_enable_framebuffer_srgb(prevSrgb); /* the picture renders as OBS expects */
	if (src)
		obs_source_video_render(src);
	gs_projection_pop();
	gs_viewport_pop();
}

void OMDisplay::createDisplay()
{
	/* Wayland: a child surface that has never shown a frame gets no frame callbacks, so Qt
	 * calls it "not exposed" and would wait forever: make the display as soon as the surface
	 * exists (as OBS's own previews do) */
	if (m_display.load() || !isVisible() || !windowHandle() || (!windowHandle()->isExposed() && !onWayland()))
		return;
	QSize size = surfaceSize() * devicePixelRatioF();
	gs_init_data info = {};
	info.cx = (uint32_t)size.width();
	info.cy = (uint32_t)size.height();
	info.format = GS_BGRA;
	info.zsformat = GS_ZS_NONE;
	if (!toGsWindow(this, info.window))
		return;
	obs_display_t *display = obs_display_create(&info, obsColour(m_bg));
	if (!display)
		return;
	m_display = display;
	obs_display_add_draw_callback(display, draw, this);
#if !defined(_WIN32) && !defined(__APPLE__)
	/* Linux: a hidden window loses its surface (Wayland) - let go of the display first, as
	 * OBS's own previews do, and make a new one when it shows again */
	if (!m_visibleHooked) {
		m_visibleHooked = true;
		connect(windowHandle(), &QWindow::visibleChanged, this, [this](bool visible) {
			if (!visible)
				destroyDisplay();
			else
				createDisplay();
		});
	}
#endif
}

QSize OMDisplay::surfaceSize() const
{
	return m_partial.isValid() ? m_partial.size() : size();
}

void OMDisplay::destroyDisplay()
{
	if (obs_display_t *display = m_display.load()) {
		/* removing the callback waits for a draw in progress, so draw() never sees a
		 * destroyed display */
		obs_display_remove_draw_callback(display, draw, this);
		m_display = nullptr;
		obs_display_destroy(display);
	}
}

void OMDisplay::paintEvent(QPaintEvent *)
{
	createDisplay();
}

void OMDisplay::resizeEvent(QResizeEvent *e)
{
	QWidget::resizeEvent(e);
	createDisplay();
	/* resizing the GPU surface is slow (on Windows a new swap chain each time): while a window
	 * or splitter is dragged, do it at most every 50 ms, and once more at the final size */
	if (!m_resizeTimer) {
		m_resizeTimer = new QTimer(this);
		m_resizeTimer->setSingleShot(true);
		m_resizeTimer->setInterval(50);
		connect(m_resizeTimer, &QTimer::timeout, this, [this]() {
			if (m_resizePending) {
				m_resizePending = false;
				applySize();
				m_resizeTimer->start();
			}
		});
	}
	if (m_resizeTimer->isActive()) {
		m_resizePending = true;
		return;
	}
	applySize();
	m_resizeTimer->start();
}

void OMDisplay::applySize()
{
	if (obs_display_t *display = m_display.load()) {
		QSize size = surfaceSize() * devicePixelRatioF();
		obs_display_resize(display, (uint32_t)size.width(), (uint32_t)size.height());
		obs_display_set_enabled(display, true); /* redraw at the new size right away */
	}
}

void OMDisplay::showEvent(QShowEvent *e)
{
	QWidget::showEvent(e);
	watchAncestors();
	if (!m_showing) {
		m_showing = true;
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_source)
			obs_source_inc_showing(m_source);
	}
	createDisplay();
}

void OMDisplay::hideEvent(QHideEvent *e)
{
	QWidget::hideEvent(e);
	if (m_showing) {
		m_showing = false;
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_source)
			obs_source_dec_showing(m_source);
	}
}

bool OMDisplay::event(QEvent *e)
{
	if (e->type() == QEvent::PlatformSurface) {
		auto *pe = static_cast<QPlatformSurfaceEvent *>(e);
		if (pe->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
			destroyDisplay();
	}
	if (e->type() == QEvent::Expose || e->type() == QEvent::UpdateRequest)
		createDisplay();
	const bool r = QWidget::event(e);
	switch (e->type()) {
	case QEvent::ParentChange:
		watchAncestors();
		break;
	case QEvent::Move:
	case QEvent::Resize:
	case QEvent::WinIdChange:
		syncNativeGeometry(); /* after Qt placed it, so the clipping below wins */
		break;
	default:
		break;
	}
	return r;
}

void OMDisplay::watchAncestors()
{
	for (auto &w : m_watched)
		if (w)
			w->removeEventFilter(this);
	m_watched.clear();
	for (QWidget *p = parentWidget(); p; p = p->parentWidget()) {
		p->installEventFilter(this);
		m_watched.append(p);
		if (p->isWindow())
			break;
	}
	syncNativeGeometry();
}

bool OMDisplay::eventFilter(QObject *watched, QEvent *e)
{
	switch (e->type()) {
	case QEvent::Move:
	case QEvent::Resize:
	case QEvent::Show:
		syncNativeGeometry();
		DisplayGovernor::instance()->scheduleResync();
		break;
	case QEvent::ParentChange:
		/* rebuild the list once the reparenting is done */
		QMetaObject::invokeMethod(this, &OMDisplay::watchAncestors, Qt::QueuedConnection);
		break;
	default:
		break;
	}
	return QWidget::eventFilter(watched, e);
}

void OMDisplay::syncNativeGeometry(bool force)
{
	QWindow *win = windowHandle();
	QWidget *np = nativeParentWidget();
	if (!win || !np || isWindow() || !testAttribute(Qt::WA_WState_Created))
		return;
	/* the part of it every ancestor up to the native parent shows (a scroll area's viewport) */
	QRect vis = rect();
	for (QWidget *p = parentWidget(); p; p = p->parentWidget()) {
		vis &= QRect(mapFrom(p, QPoint(0, 0)), p->size());
		if (p == np)
			break;
	}
	QRect want(mapTo(np, QPoint(0, 0)), size());
	if (onWayland()) {
		/* subsurfaces aren't clipped by their parent (and showing or hiding this window would
		 * show or hide the widget): cut one that is partly scrolled out down to the part that
		 * can be seen, and shrink one that is out of sight to a single background pixel in the
		 * window's corner */
		const bool parked = vis.isEmpty();
		m_parked = parked;
		const QRect part = parked ? QRect(0, 0, 1, 1) : vis == rect() ? QRect() : vis;
		if (part != m_partial) {
			m_partial = part;
			const qreal dpr = devicePixelRatioF();
			m_offX = part.isValid() ? (int)(part.x() * dpr) : 0;
			m_offY = part.isValid() ? (int)(part.y() * dpr) : 0;
			m_fullH = part.isValid() ? (int)(height() * dpr) : 0;
			m_fullW = part.isValid() ? (int)(width() * dpr) : 0; /* last: draw() reads it first */
			applySize();
		}
		if (parked)
			want = QRect(0, 0, 1, 1);
		else if (part.isValid())
			want = QRect(mapTo(np, part.topLeft()), part.size());
		if (win->geometry() != want)
			win->setGeometry(want);
		return;
	}
	const bool parked = vis.isEmpty();
#ifdef __APPLE__
	/* macOS reports a native view's move back to Qt, which then moves the widget itself: a view
	 * parked off-screen took its widget along, so it never came back into sight (no picture,
	 * clicks falling through to the tile). Here it stays in place and a mask hides it. */
	m_parked = parked;
	m_clip = vis;
	if (win->geometry() != want)
		win->setGeometry(want);
	const QRegion shown = parked ? QRegion(-1, -1, 1, 1) /* nothing */ : vis == rect() ? QRegion() : QRegion(vis);
	if (mask() != shown) {
		if (shown.isEmpty())
			clearMask();
		else
			setMask(shown);
	}
#else
	if (parked) /* scrolled out of sight: park it outside its native parent */
		want.moveTo(-want.width() - 1000, -want.height() - 1000);
	if (win->geometry() != want)
		win->setGeometry(want);
#ifndef _WIN32
	/* partly scrolled out: cut it to what can be seen (on Windows a mask fights the swap chain) */
	if (vis.isEmpty() || vis == rect())
		vis = QRect();
	/* the forced pass compares with the mask the widget really has */
	const bool stale = force && (vis.isNull() ? !mask().isEmpty() : mask() != QRegion(vis));
	if (vis != m_clip || stale) {
		m_clip = vis;
		if (vis.isNull())
			clearMask();
		else
			setMask(QRegion(vis));
	}
#endif
#endif
	/* a window system that moved the widget along with its parked view (seen on macOS): put
	 * it back where its layout wants it, then place the view again */
	if (force && (geometry().right() < 0 || geometry().bottom() < 0) && parentWidget() &&
	    parentWidget()->layout()) {
		parentWidget()->layout()->invalidate();
		parentWidget()->layout()->activate();
		return; /* the move that brings it back syncs it */
	}
	if (force && !parked && isVisible() && !m_display.load())
		createDisplay();
}

void OMDisplay::mousePressEvent(QMouseEvent *e)
{
	if (e->button() == Qt::LeftButton) {
		m_pressPos = e->position().toPoint();
		m_dragArmed = true;
		emit clicked();
	} else if (e->button() == Qt::RightButton)
		emit rightClicked(e->globalPosition().toPoint());
}

void OMDisplay::mouseMoveEvent(QMouseEvent *e)
{
	if (!m_dragArmed || !(e->buttons() & Qt::LeftButton))
		return;
	if ((e->position().toPoint() - m_pressPos).manhattanLength() < QApplication::startDragDistance())
		return;
	m_dragArmed = false;
	emit dragRequested();
}

void OMDisplay::mouseDoubleClickEvent(QMouseEvent *e)
{
	if (e->button() == Qt::LeftButton)
		emit doubleClicked();
}
