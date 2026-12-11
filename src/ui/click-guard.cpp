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
