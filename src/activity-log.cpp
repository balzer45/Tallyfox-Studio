#include "activity-log.hpp"
#include "engine.hpp"
#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPointer>
#include <QTextEdit>
#include <QTimer>
#include <QWindow>
#include <atomic>
#include <deque>
#include <mutex>

namespace {

struct Entry {
	qint64 ms;
	QString text;
	int repeats = 0;
	qint64 lastMs = 0;
};

std::mutex g_mutex;
std::atomic<bool> g_on{false};
std::deque<Entry> g_entries;
constexpr size_t kMaxEntries = 30000;
QtMessageHandler g_prevHandler = nullptr;

QString describe(const QObject *o)
{
	if (!o)
		return QStringLiteral("nothing");
	QString s = QString::fromUtf8(o->metaObject()->className());
	if (!o->objectName().isEmpty())
		s += "#" + o->objectName();
	if (auto *b = qobject_cast<const QAbstractButton *>(o)) {
		if (!b->text().isEmpty())
			s += " \"" + b->text().left(40) + "\"";
		if (!b->isEnabled())
			s += " (disabled)";
	}
	if (o->isWidgetType()) {
		auto *w = static_cast<const QWidget *>(o);
		QWidget *top = w->window();
		if (top && top != w)
			s += " in " + QString::fromUtf8(top->metaObject()->className()) + " '" + top->windowTitle().left(50) + "'";
		else if (!w->windowTitle().isEmpty())
			s += " '" + w->windowTitle().left(50) + "'";
	} else if (o->isWindowType()) {
		s += " '" + static_cast<const QWindow *>(o)->title().left(50) + "'";
	}
	return s;
}

QString buttonName(Qt::MouseButton b)
{
	switch (b) {
	case Qt::LeftButton:
		return "left";
	case Qt::RightButton:
		return "right";
	case Qt::MiddleButton:
		return "middle";
	default:
		return QString::number((int)b);
	}
}

bool isTextEntry(const QWidget *w)
{
	return w && (qobject_cast<const QLineEdit *>(w) || qobject_cast<const QTextEdit *>(w) ||
		     qobject_cast<const QPlainTextEdit *>(w) || qobject_cast<const QAbstractSpinBox *>(w) ||
		     (qobject_cast<const QComboBox *>(w) && static_cast<const QComboBox *>(w)->isEditable()));
}

void qtMessages(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
	static const char *names[] = {"debug", "warning", "critical", "fatal", "info"};
	if (type != QtDebugMsg)
		ActivityLog::note(QStringLiteral("Qt %1: %2").arg(names[type <= 4 ? type : 0], msg.left(300)));
	if (g_prevHandler)
		g_prevHandler(type, ctx, msg);
}

class Recorder : public QObject {
public:
	Recorder() : QObject(qApp)
	{
		qApp->installEventFilter(this);
		connect(qApp, &QGuiApplication::focusWindowChanged, this,
			[](QWindow *w) { ActivityLog::note("focus window: " + describe(w)); });
		connect(qApp, &QGuiApplication::applicationStateChanged, this, [](Qt::ApplicationState s) {
			ActivityLog::note(QStringLiteral("application state: %1")
						  .arg(s == Qt::ApplicationActive     ? "active"
						       : s == Qt::ApplicationInactive ? "inactive (another app is in front)"
						       : s == Qt::ApplicationHidden   ? "hidden"
										      : "suspended"));
		});
		connect(ENGINE, &OpenMixEngine::tallyChanged, this, [this]() {
			const QString pv = title(ENGINE->previewKey()), pg = title(ENGINE->programKey());
			if (pv != m_pv || pg != m_pg)
				ActivityLog::note(QStringLiteral("tally: program '%1', preview '%2'").arg(pg, pv));
			m_pv = pv;
			m_pg = pg;
		});
		connect(ENGINE, &OpenMixEngine::overlayChanged, this, [](int ch, const QString &key, bool in) {
			ActivityLog::note(QStringLiteral("overlay %1 %2 '%3'").arg(ch + 1).arg(in ? "in" : "out", title(key)));
		});
		/* state that changes without an event to watch */
		m_timer.setInterval(250);
		connect(&m_timer, &QTimer::timeout, this, &Recorder::poll);
		m_timer.start();
		ActivityLog::note("debug mode on: activity recording started");
	}

protected:
	bool eventFilter(QObject *obj, QEvent *e) override
	{
		switch (e->type()) {
		case QEvent::MouseButtonPress:
		case QEvent::MouseButtonRelease:
		case QEvent::MouseButtonDblClick: {
			auto *me = static_cast<QMouseEvent *>(e);
			const char *what = e->type() == QEvent::MouseButtonPress     ? "press"
					   : e->type() == QEvent::MouseButtonRelease ? "release"
										     : "double-click";
			if (obj->isWindowType()) {
				m_awaitWidget = e->type() != QEvent::MouseButtonDblClick;
				/* one line per real click, with the widget under the pointer */
				const QPoint g = me->globalPosition().toPoint();
				ActivityLog::note(QStringLiteral("mouse %1 %2%3 at %4,%5 on %6, widget under it: %7")
							  .arg(what, buttonName(me->button()),
							       e->spontaneous() ? QString() : QStringLiteral(" (synthetic)"))
							  .arg(g.x())
							  .arg(g.y())
							  .arg(describe(obj), describe(QApplication::widgetAt(g))));
			} else if (obj->isWidgetType() && m_awaitWidget) {
				/* which widget Qt actually gave it to (the first one only) */
				m_awaitWidget = false;
				ActivityLog::note(QStringLiteral("  -> %1 delivered to %2").arg(what, describe(obj)));
			}
			break;
		}
		case QEvent::KeyPress:
			if (obj->isWindowType() && !static_cast<QKeyEvent *>(e)->isAutoRepeat()) {
				auto *ke = static_cast<QKeyEvent *>(e);
				const int k = ke->key();
				if (k == Qt::Key_Control || k == Qt::Key_Shift || k == Qt::Key_Alt || k == Qt::Key_Meta ||
				    k == Qt::Key_AltGr || k == Qt::Key_CapsLock)
					break; /* a modifier on its own */
				QWidget *fw = QApplication::focusWidget();
				const bool plain = !(ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) &&
						   !ke->text().isEmpty() && ke->text().at(0).isPrint();
				if (isTextEntry(fw) && plain)
					break; /* typing: never recorded */
				ActivityLog::note(QStringLiteral("key %1, focus on %2")
							  .arg(QKeySequence(ke->keyCombination()).toString(QKeySequence::PortableText),
							       describe(fw)));
			}
			break;
		case QEvent::Show:
		case QEvent::Hide:
			if (obj->isWidgetType() && static_cast<QWidget *>(obj)->isWindow()) {
				auto *w = static_cast<QWidget *>(obj);
				if (w->windowType() == Qt::ToolTip)
					break;
				ActivityLog::note(QStringLiteral("window %1: %2%3")
							  .arg(e->type() == QEvent::Show ? "shown" : "hidden", describe(w),
							       w->isModal() ? QStringLiteral(" [modal]") : QString()));
			}
			break;
		case QEvent::WindowBlocked:
		case QEvent::WindowUnblocked:
			if (obj->isWidgetType() && static_cast<QWidget *>(obj)->isWindow())
				ActivityLog::note(QStringLiteral("window %1 by a modal dialog: %2")
							  .arg(e->type() == QEvent::WindowBlocked ? "blocked" : "unblocked",
							       describe(obj)));
			break;
		default:
			break;
		}
		return false;
	}

private:
	static QString title(const QString &key)
	{
		Input *in = key.isEmpty() ? nullptr : ENGINE->inputByKey(key);
		return in ? in->title : QStringLiteral("-");
	}

	void poll()
	{
		QWidget *grab = QWidget::mouseGrabber();
		QWidget *modal = QApplication::activeModalWidget();
		QWidget *popup = QApplication::activePopupWidget();
		QWidget *active = QApplication::activeWindow();
		const int buttons = (int)QApplication::mouseButtons();
		if (grab != m_grab)
			ActivityLog::note("mouse held by: " + describe(grab));
		if (modal != m_modal)
			ActivityLog::note("modal dialog: " + describe(modal));
		if (popup != m_popup)
			ActivityLog::note("popup: " + describe(popup));
		if (active != m_active)
			ActivityLog::note("active window: " + describe(active));
		if (buttons != m_buttons)
			ActivityLog::note(QStringLiteral("mouse buttons Qt thinks are down: %1").arg(buttons));
		m_grab = grab;
		m_modal = modal;
		m_popup = popup;
		m_active = active;
		m_buttons = buttons;
	}

	QTimer m_timer;
	QPointer<QWidget> m_grab, m_modal, m_popup, m_active;
	int m_buttons = 0;
	bool m_awaitWidget = false;
	QString m_pv, m_pg;
};

} // namespace

Recorder *g_recorder = nullptr;

void ActivityLog::setEnabled(bool on)
{
	if (on == g_on.load())
		return;
	if (on) {
		g_on = true;
		g_recorder = new Recorder();
		g_prevHandler = qInstallMessageHandler(qtMessages);
	} else {
		ActivityLog::note("debug mode off");
		g_on = false;
		qInstallMessageHandler(g_prevHandler);
		g_prevHandler = nullptr;
		delete g_recorder; /* its destructor removes the event filter */
		g_recorder = nullptr;
		std::lock_guard<std::mutex> l(g_mutex);
		g_entries.clear();
	}
}

bool ActivityLog::enabled()
{
	return g_on.load(std::memory_order_relaxed);
}

void ActivityLog::note(const QString &line)
{
	if (!g_on.load(std::memory_order_relaxed))
		return;
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	std::lock_guard<std::mutex> l(g_mutex);
	/* the same line again (a timer trigger, a retrying output): counted, not copied */
	for (auto it = g_entries.rbegin(); it != g_entries.rend() && it == g_entries.rbegin(); ++it)
		if (it->text == line) {
			it->repeats++;
			it->lastMs = now;
			return;
		}
	g_entries.push_back({now, line, 0, now});
	const qint64 cutoff = now - (qint64)kKeepMinutes * 60 * 1000;
	while (!g_entries.empty() && (g_entries.front().ms < cutoff || g_entries.size() > kMaxEntries))
		g_entries.pop_front();
}

QString ActivityLog::recent()
{
	std::lock_guard<std::mutex> l(g_mutex);
	QString r;
	r.reserve((qsizetype)g_entries.size() * 80);
	for (const Entry &e : g_entries)
		r += QDateTime::fromMSecsSinceEpoch(e.ms).toString("HH:mm:ss.zzz") + "  " + e.text +
		     (e.repeats ? QStringLiteral("   (and %1 more times, last at %2)")
					  .arg(e.repeats)
					  .arg(QDateTime::fromMSecsSinceEpoch(e.lastMs).toString("HH:mm:ss"))
				: QString()) +
		     "\n";
	return r;
}
