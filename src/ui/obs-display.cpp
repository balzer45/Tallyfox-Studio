/*
 * OpenMix Studio - native OBS render surface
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
#include <QPlatformSurfaceEvent>
#include <graphics/graphics.h>
#include <graphics/matrix4.h>

#if !defined(_WIN32) && !defined(__APPLE__)
#include <obs-nix-platform.h>
#endif
#ifdef _WIN32
#include <windows.h>
#include <cwchar>
#endif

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
#ifdef ENABLE_WAYLAND
	case OBS_NIX_PLATFORM_WAYLAND:
		gw.display = (void *)w->windowHandle();
		return gw.display != nullptr;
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
			return nullptr; /* OBS / OpenMix itself (e.g. a fullscreen monitor wall) */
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

	void tick()
	{
		const auto &st = OpenMixSettings::get();
		const bool throttle = st.thumbnailFps > 0;
#ifdef _WIN32
		HMONITOR covered = (st.pauseCoveredPreviews || st.pauseAllWhileFullscreen) ? coveredMonitor() : nullptr;
#endif
		for (OMDisplay *d : m_displays) {
			obs_display_t *disp = d->m_display.load();
			if (!disp)
				continue;
			if (d->m_role == OMDisplay::Role::Output) {
				d->m_throttled = false;
				obs_display_set_enabled(disp, true);
				continue;
			}
			bool paused = st.pauseHiddenPreviews && !d->canBeSeen();
#ifdef _WIN32
			if (!paused && covered) {
				if (st.pauseAllWhileFullscreen)
					paused = true;
				else
					paused = MonitorFromWindow((HWND)d->winId(), MONITOR_DEFAULTTONEAREST) == covered;
			}
#endif
			d->m_throttled = throttle && d->m_role == OMDisplay::Role::Thumbnail;
			/* a throttled display draws one frame and switches itself off again */
			obs_display_set_enabled(disp, !paused);
		}
	}

	QSet<OMDisplay *> m_displays;
	QTimer m_timer;
};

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
	if (!src)
		return;

	uint32_t sw = obs_source_get_width(src), sh = obs_source_get_height(src);
	if (!sw || !sh) {
		obs_video_info ovi;
		if (!obs_get_video_info(&ovi))
			return;
		sw = ovi.base_width;
		sh = ovi.base_height;
	}
	double scale = std::min((double)cx / sw, (double)cy / sh);
	int w = (int)(sw * scale), h = (int)(sh * scale);
	int x = ((int)cx - w) / 2, y = ((int)cy - h) / 2;

	gs_viewport_push();
	gs_projection_push();
	gs_ortho(0.0f, (float)sw, 0.0f, (float)sh, -100.0f, 100.0f);
	gs_set_viewport(x, y, w, h);
	obs_source_video_render(src);
	gs_projection_pop();
	gs_viewport_pop();
}

void OMDisplay::createDisplay()
{
	if (m_display.load() || !isVisible() || !windowHandle() || !windowHandle()->isExposed())
		return;
	QSize size = this->size() * devicePixelRatioF();
	gs_init_data info = {};
	info.cx = (uint32_t)size.width();
	info.cy = (uint32_t)size.height();
	info.format = GS_BGRA;
	info.zsformat = GS_ZS_NONE;
	if (!toGsWindow(this, info.window))
		return;
	obs_display_t *display = obs_display_create(&info, m_bg);
	if (!display)
		return;
	m_display = display;
	obs_display_add_draw_callback(display, draw, this);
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
	if (obs_display_t *display = m_display.load()) {
		QSize size = this->size() * devicePixelRatioF();
		obs_display_resize(display, (uint32_t)size.width(), (uint32_t)size.height());
		obs_display_set_enabled(display, true); /* redraw at the new size right away */
	}
}

void OMDisplay::showEvent(QShowEvent *e)
{
	QWidget::showEvent(e);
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
	return QWidget::event(e);
}

void OMDisplay::mousePressEvent(QMouseEvent *e)
{
	if (e->button() == Qt::LeftButton)
		emit clicked();
	else if (e->button() == Qt::RightButton)
		emit rightClicked(e->globalPosition().toPoint());
}

void OMDisplay::mouseDoubleClickEvent(QMouseEvent *e)
{
	if (e->button() == Qt::LeftButton)
		emit doubleClicked();
}
