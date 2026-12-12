#include "screen-cover.hpp"
#include <QScreen>
#include <QVariant>
#include <QWidget>
#include <QWindow>
#include <QGuiApplication>

#ifdef __APPLE__
#include <objc/message.h>
#include <objc/runtime.h>

namespace {
void setMacLevel(QWidget *w, bool above)
{
	id view = reinterpret_cast<id>(w->winId());
	if (!view)
		return;
	id win = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(view, sel_registerName("window"));
	if (!win)
		return;
	/* NSMainMenuWindowLevel (24) + 1 covers the menu bar and Dock; 0 = NSNormalWindowLevel */
	reinterpret_cast<void (*)(id, SEL, long)>(objc_msgSend)(win, sel_registerName("setLevel:"), above ? 25L : 0L);
	/* CanJoinAllSpaces | Stationary | IgnoresCycle | FullScreenAuxiliary while covering; Default after */
	const unsigned long behavior = above ? ((1UL << 0) | (1UL << 4) | (1UL << 6) | (1UL << 8)) : 0UL;
	reinterpret_cast<void (*)(id, SEL, unsigned long)>(objc_msgSend)(win, sel_registerName("setCollectionBehavior:"),
									    behavior);
	reinterpret_cast<void (*)(id, SEL, BOOL)>(objc_msgSend)(win, sel_registerName("setHidesOnDeactivate:"), NO);
}
} // namespace
#endif

void ScreenCover::cover(QWidget *w, QScreen *screen)
{
	if (!w || !screen)
		return;
#ifdef __APPLE__
	if (w->isFullScreen())
		w->showNormal();
	if (!w->property("tfCover").toBool()) {
		w->setProperty("tfCoverFlags", (int)w->windowFlags());
		w->setProperty("tfCoverGeometry", w->geometry());
	}
	w->setProperty("tfCover", true);
	const bool wasVisible = w->isVisible();
	if (!(w->windowFlags() & Qt::FramelessWindowHint))
		w->setWindowFlags(w->windowFlags() | Qt::FramelessWindowHint); /* hides the window */
	w->setGeometry(screen->geometry());
	if (!w->isVisible() || !wasVisible)
		w->show();
	setMacLevel(w, true);
	w->setGeometry(screen->geometry()); /* again: the level change may have moved it below the menu bar */
	w->raise();
#else
	/* Wayland ignores where a program puts its windows: a full-screen window goes to the
	 * screen its QWindow is on, and only when it is (re)shown */
	w->winId(); /* make sure it has a QWindow */
	QWindow *win = w->windowHandle();
	if (win && win->screen() != screen) {
		const bool moveShown = w->isVisible() && QGuiApplication::platformName().startsWith("wayland");
		if (moveShown)
			w->hide();
		win->setScreen(screen);
	}
	w->setGeometry(screen->geometry());
	w->showFullScreen();
#endif
}

void ScreenCover::uncover(QWidget *w)
{
	if (!w)
		return;
#ifdef __APPLE__
	if (w->property("tfCover").toBool()) {
		w->setProperty("tfCover", false);
		setMacLevel(w, false);
		const auto flags = Qt::WindowFlags(w->property("tfCoverFlags").toInt());
		if (w->windowFlags() != flags)
			w->setWindowFlags(flags);
		const QRect g = w->property("tfCoverGeometry").toRect();
		if (g.isValid())
			w->setGeometry(g);
		w->showNormal();
		return;
	}
#endif
	w->showNormal();
}

bool ScreenCover::covering(const QWidget *w)
{
	return w && (w->isFullScreen() || w->property("tfCover").toBool());
}
