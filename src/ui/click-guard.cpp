#include "click-guard.hpp"
#include "../activity-log.hpp"
#include <obs-module.h>
#include <QApplication>
#include <QDateTime>
#include <QMouseEvent>
#include <QPointer>
#include <QTimer>
#include <QWindow>

#ifdef __APPLE__
#include <objc/message.h>
#include <objc/runtime.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

namespace {

/* the buttons the system (not Qt) holds down; false = cannot tell here */
bool systemButtons(Qt::MouseButtons &out)
{
#ifdef __APPLE__
	id cls = reinterpret_cast<id>(objc_getClass("NSEvent"));
	if (!cls)
		return false;
	const unsigned long pressed =
		reinterpret_cast<unsigned long (*)(id, SEL)>(objc_msgSend)(cls, sel_registerName("pressedMouseButtons"));
	out = Qt::NoButton;
	if (pressed & 1UL)
		out |= Qt::LeftButton;
	if (pressed & 2UL)
		out |= Qt::RightButton;
	if (pressed & 4UL)
		out |= Qt::MiddleButton;
	return true;
#elif defined(_WIN32)
	out = Qt::NoButton;
	for (Qt::MouseButton b : {Qt::LeftButton, Qt::RightButton, Qt::MiddleButton}) {
		int vk = b == Qt::LeftButton ? VK_LBUTTON : b == Qt::RightButton ? VK_RBUTTON : VK_MBUTTON;
		if (GetSystemMetrics(SM_SWAPBUTTON) && (vk == VK_LBUTTON || vk == VK_RBUTTON))
			vk = vk == VK_LBUTTON ? VK_RBUTTON : VK_LBUTTON;
		if (GetAsyncKeyState(vk) & 0x8000)
			out |= b;
	}
	return true;
#else
	(void)out;
	return false;
#endif
}

#ifdef __APPLE__
/* hand macOS the button-up it lost, so Qt's own record of held buttons is corrected too */
struct TFPoint {
	double x, y;
};
void postNativeButtonUp(QWindow *w, Qt::MouseButton b, const QPointF &local)
{
	id view = reinterpret_cast<id>(w->winId());
	if (!view)
		return;
	id win = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(view, sel_registerName("window"));
	id app = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSApplication")),
								 sel_registerName("sharedApplication"));
	if (!win || !app)
		return;
	const long number = reinterpret_cast<long (*)(id, SEL)>(objc_msgSend)(win, sel_registerName("windowNumber"));
	/* NSEventTypeLeftMouseUp 2, RightMouseUp 4, OtherMouseUp 26; window coordinates start bottom left */
	const unsigned long type = b == Qt::LeftButton ? 2UL : b == Qt::RightButton ? 4UL : 26UL;
	const TFPoint at{local.x(), (double)w->height() - local.y()};
	id ev = reinterpret_cast<id (*)(id, SEL, unsigned long, TFPoint, unsigned long, double, long, id, long, long, float)>(
		objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSEvent")),
			      sel_registerName("mouseEventWithType:location:modifierFlags:timestamp:windowNumber:context:"
					       "eventNumber:clickCount:pressure:"),
			      type, at, 0UL, 0.0, number, nullptr, 0L, 1L, 0.0f);
	if (ev)
		reinterpret_cast<void (*)(id, SEL, id, BOOL)>(objc_msgSend)(app, sel_registerName("postEvent:atStart:"), ev,
									    YES);
}
#endif

const char *buttonName(Qt::MouseButton b)
{
	return b == Qt::LeftButton ? "left" : b == Qt::RightButton ? "right" : "middle";
}

/* is the system (not Qt) holding this mouse button down? -1 = cannot tell here */
int systemButtonDown(Qt::MouseButton b)
{
#ifdef __APPLE__
	id cls = reinterpret_cast<id>(objc_getClass("NSEvent"));
	if (!cls)
		return -1;
	const unsigned long pressed =
		reinterpret_cast<unsigned long (*)(id, SEL)>(objc_msgSend)(cls, sel_registerName("pressedMouseButtons"));
	const unsigned long bit = b == Qt::LeftButton ? 1UL : b == Qt::RightButton ? 2UL : b == Qt::MiddleButton ? 4UL : 0UL;
	return bit ? ((pressed & bit) ? 1 : 0) : -1;
#elif defined(_WIN32)
	int vk = b == Qt::LeftButton ? VK_LBUTTON : b == Qt::RightButton ? VK_RBUTTON : b == Qt::MiddleButton ? VK_MBUTTON : 0;
	if (!vk)
		return -1;
	if (GetSystemMetrics(SM_SWAPBUTTON) && (vk == VK_LBUTTON || vk == VK_RBUTTON))
		vk = vk == VK_LBUTTON ? VK_RBUTTON : VK_LBUTTON;
	return (GetAsyncKeyState(vk) & 0x8000) ? 1 : 0;
#else
	(void)b;
	return -1; /* X11 / Wayland: no lost releases seen there */
#endif
}

class Guard : public QObject {
public:
	Guard() : QObject(qApp)
	{
		qApp->installEventFilter(this);
		m_timer.setInterval(100);
		connect(&m_timer, &QTimer::timeout, this, &Guard::check);
	}

protected:
	bool eventFilter(QObject *obj, QEvent *e) override
	{
		/* window-level events only: one per real press/release */
		if (!obj->isWindowType())
			return false;
		if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick) {
			auto *me = static_cast<QMouseEvent *>(e);
			if (fixStaleButtons(static_cast<QWindow *>(obj), me))
				return true; /* replaced by a clean press */
			m_window = static_cast<QWindow *>(obj);
			m_button = me->button();
			m_local = me->position();
			m_global = me->globalPosition();
			m_mods = me->modifiers();
			m_pressedAt = QDateTime::currentMSecsSinceEpoch();
			if (!m_timer.isActive())
				m_timer.start();
		} else if (e->type() == QEvent::MouseButtonRelease) {
			if (static_cast<QMouseEvent *>(e)->button() == m_button)
				clear();
		}
		return false;
	}

private:
	/* Qt still thinks another button is held, but the system says it is up: its release
	 * was lost (seen after right-click menus on macOS). While Qt believes that, every
	 * click's release goes astray and buttons only grey. Release it, then pass a clean
	 * press on instead of this one. */
	bool fixStaleButtons(QWindow *w, QMouseEvent *me)
	{
		Qt::MouseButtons others = me->buttons() & ~Qt::MouseButtons(me->button());
		if (!others)
			return false;
		Qt::MouseButtons sys;
		if (!systemButtons(sys))
			return false;
		const Qt::MouseButtons stale = others & ~sys;
		if (!stale)
			return false;
		QPointer<QWindow> guard = w;
		const QPointF local = me->position(), global = me->globalPosition();
		const Qt::MouseButton pressed = me->button();
		const Qt::KeyboardModifiers mods = me->modifiers();
		const QEvent::Type type = me->type();
		for (Qt::MouseButton b : {Qt::LeftButton, Qt::RightButton, Qt::MiddleButton}) {
			if (!(stale & b))
				continue;
			blog(LOG_WARNING, "[tallyfox-studio] Qt still thought the %s mouse button was held in '%s' "
					  "(the system lost its release); released it",
			     buttonName(b), w->title().toUtf8().constData());
			ActivityLog::note(QStringLiteral("click guard: Qt still thought the %1 mouse button was held "
							 "(the system lost its release); released it")
						  .arg(buttonName(b)));
			QMouseEvent release(QEvent::MouseButtonRelease, local, local, global, b, Qt::NoButton, mods);
			QCoreApplication::sendEvent(w, &release);
			if (!guard)
				return true;
#ifdef __APPLE__
			postNativeButtonUp(w, b, local);
#endif
		}
		QMouseEvent clean(type, local, local, global, pressed, Qt::MouseButtons(pressed), mods);
		QCoreApplication::sendEvent(w, &clean);
		return true;
	}

	void clear()
	{
		m_window = nullptr;
		m_button = Qt::NoButton;
		m_timer.stop();
	}

	void check()
	{
		if (!m_window || m_button == Qt::NoButton) {
			clear();
			return;
		}
		if (QDateTime::currentMSecsSinceEpoch() - m_pressedAt < 150)
			return;
		/* a menu, a drag or a dialog runs its own loop and sees its own release */
		if (QApplication::activePopupWidget() || QApplication::activeModalWidget()) {
			clear(); /* the press opened it; it owns the release */
			return;
		}
		const int down = systemButtonDown(m_button);
		if (down != 0)
			return; /* still held, or this system cannot tell */
		QPointer<QWindow> w = m_window;
		const Qt::MouseButton b = m_button;
		clear();
		blog(LOG_WARNING, "[tallyfox-studio] the system lost a mouse release in '%s'; delivered it",
		     w->title().toUtf8().constData());
		ActivityLog::note("click guard: the system lost a mouse release in '" + w->title() + "'; delivered it");
		QMouseEvent release(QEvent::MouseButtonRelease, m_local, m_local, m_global, b, Qt::NoButton, m_mods);
		QCoreApplication::sendEvent(w, &release);
	}

	QTimer m_timer;
	QPointer<QWindow> m_window;
	Qt::MouseButton m_button = Qt::NoButton;
	QPointF m_local, m_global;
	Qt::KeyboardModifiers m_mods;
	qint64 m_pressedAt = 0;
};

} // namespace

void ClickGuard::install()
{
	static Guard *g = nullptr;
	if (!g)
		g = new Guard();
}
