/*
 * OpenMix Studio - native OBS render surface
 */
#include "obs-display.hpp"

#include <QWindow>
#include <QScreen>
#include <QMouseEvent>
#include <QPlatformSurfaceEvent>
#include <graphics/graphics.h>
#include <graphics/matrix4.h>

#if !defined(_WIN32) && !defined(__APPLE__)
#include <obs-nix-platform.h>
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

OMDisplay::OMDisplay(QWidget *parent) : QWidget(parent)
{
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
	if (m_display || !isVisible() || !windowHandle() || !windowHandle()->isExposed())
		return;
	QSize size = this->size() * devicePixelRatioF();
	gs_init_data info = {};
	info.cx = (uint32_t)size.width();
	info.cy = (uint32_t)size.height();
	info.format = GS_BGRA;
	info.zsformat = GS_ZS_NONE;
	if (!toGsWindow(this, info.window))
		return;
	m_display = obs_display_create(&info, m_bg);
	if (m_display)
		obs_display_add_draw_callback(m_display, draw, this);
}

void OMDisplay::destroyDisplay()
{
	if (m_display) {
		obs_display_remove_draw_callback(m_display, draw, this);
		obs_display_destroy(m_display);
		m_display = nullptr;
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
	if (m_display) {
		QSize size = this->size() * devicePixelRatioF();
		obs_display_resize(m_display, (uint32_t)size.width(), (uint32_t)size.height());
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
