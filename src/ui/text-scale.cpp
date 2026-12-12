/*
 * Tallyfox Studio - text that grows when there's room. See text-scale.hpp.
 */
#include "text-scale.hpp"

#include <QApplication>
#include <QEvent>
#include <QFontInfo>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace TextScale {

namespace {

const char *kScaleProp = "tfScale";

/* the declarations that scale */
const QRegularExpression &sizeDecl()
{
	static const QRegularExpression re(QStringLiteral(
		"(font-size|min-width|min-height|max-width|max-height)(\\s*:\\s*)(\\d+(?:\\.\\d+)?)(px|pt)"));
	return re;
}

QString scaleDecls(const QString &css, double k)
{
	if (std::abs(k - 1.0) < 0.001)
		return css;
	QString out;
	out.reserve(css.size() + 32);
	qsizetype last = 0;
	auto it = sizeDecl().globalMatch(css);
	while (it.hasNext()) {
		const auto m = it.next();
		out += QStringView(css).mid(last, m.capturedStart() - last);
		const double v = m.captured(3).toDouble() * k;
		out += m.captured(1) + m.captured(2) + QString::number(std::lround(v)) + m.captured(4);
		last = m.capturedEnd();
	}
	out += QStringView(css).mid(last);
	return out;
}

/* a widget inside a container: its inline stylesheet and fixed size times k. The
 * originals are kept in properties; if the code changed them since, the new value is
 * the new original. */
void scaleWidget(QWidget *w, double k)
{
	const QString cur = w->styleSheet();
	const QVariant lastCss = w->property("tfCss");
	if (!cur.isEmpty() || lastCss.isValid()) {
		QString base;
		if (lastCss.isValid() && cur == lastCss.toString())
			base = w->property("tfBaseCss").toString();
		else
			base = cur;
		if (base.contains(sizeDecl())) {
			w->setProperty("tfBaseCss", base);
			const QString want = scaleDecls(base, k);
			if (want != cur)
				w->setStyleSheet(want);
			w->setProperty("tfCss", want);
		} else if (lastCss.isValid()) {
			w->setProperty("tfCss", QVariant());
		}
	}
	auto fixedDim = [&](int mn, int mx, const char *baseProp, const char *lastProp, bool width) {
		if (mn != mx || mn <= 3 || mn > 2000)
			return;
		const QVariant lastV = w->property(lastProp);
		const int base = (lastV.isValid() && lastV.toInt() == mn) ? w->property(baseProp).toInt() : mn;
		const int want = std::max(1, (int)std::lround(base * k));
		w->setProperty(baseProp, base);
		w->setProperty(lastProp, want);
		if (want != mn) {
			if (width)
				w->setFixedWidth(want);
			else
				w->setFixedHeight(want);
		}
	};
	fixedDim(w->minimumWidth(), w->maximumWidth(), "tfBaseW", "tfW", true);
	fixedDim(w->minimumHeight(), w->maximumHeight(), "tfBaseH", "tfH", false);
}

void scaleTree(QWidget *parent, double k)
{
	for (QObject *o : parent->children()) {
		if (!o->isWidgetType())
			continue;
		auto *w = static_cast<QWidget *>(o);
		if (w->isWindow() || w->property(kScaleProp).isValid())
			continue; /* its own window or container */
		scaleWidget(w, k);
		scaleTree(w, k);
	}
}

bool isOurs(QWidget *w)
{
	for (QWidget *p = w; p; p = p->parentWidget()) {
		const char *cls = p->metaObject()->className();
		if (!qstrcmp(cls, "OpenMixWindow") || !qstrcmp(cls, "MonitorWindow"))
			return true;
	}
	return false;
}

bool underMainWindow(QWidget *w)
{
	for (QWidget *p = w->parentWidget(); p; p = p->parentWidget())
		if (!qstrcmp(p->metaObject()->className(), "OpenMixWindow"))
			return true;
	return false;
}

/* one of Tallyfox's dialogs or windows: its text grows with how much bigger it is than
 * when it opened */
class WindowScaler : public QObject {
public:
	explicit WindowScaler(QWidget *w) : QObject(w), m_w(w)
	{
		m_baseCss = w->styleSheet();
		/* windows under the main window inherit its (scaled) text size: start from 12px */
		m_basePx = underMainWindow(w) ? 12 : std::max(9, QFontInfo(w->font()).pixelSize());
		m_inherit = underMainWindow(w);
		w->setProperty(kScaleProp, 1.0);
		m_timer.setSingleShot(true);
		m_timer.setInterval(150);
		connect(&m_timer, &QTimer::timeout, this, [this]() { apply(); });
		w->installEventFilter(this);
		/* the size it settles at once shown is "normal" */
		QTimer::singleShot(0, this, [this]() {
			m_ref = m_w->size();
			apply();
		});
	}

protected:
	bool eventFilter(QObject *, QEvent *ev) override
	{
		if (ev->type() == QEvent::Resize && m_ref.isValid() && !m_applying)
			m_timer.start();
		return false;
	}

private:
	void set(double s)
	{
		QString css = scaleCss(m_baseCss, s);
		if (m_inherit || std::abs(s - 1.0) > 0.001)
			css = QStringLiteral("QWidget { font-size: %1px; }\n").arg(std::lround(m_basePx * s)) + css;
		setContainerScale(m_w, s, css);
	}

	void apply()
	{
		if (!m_w || !m_ref.isValid() || m_ref.width() <= 0 || m_ref.height() <= 0)
			return;
		const QSize sz = m_w->size();
		double s = std::min((double)sz.width() / m_ref.width(), (double)sz.height() / m_ref.height());
		s = std::floor(std::clamp(s, 1.0, 1.6) * 10.0 + 0.001) / 10.0;
		if (std::abs(s - m_scale) < 0.001 && m_done)
			return;
		m_applying = true;
		/* never let bigger text make the window grow: step back until it fits */
		for (;;) {
			set(s);
			if (s <= 1.0)
				break;
			const QSize m = m_w->minimumSizeHint();
			if (m.width() <= sz.width() && m.height() <= sz.height())
				break;
			s = std::round((s - 0.1) * 10.0) / 10.0;
		}
		m_scale = s;
		m_done = true;
		if (m_w->size() != sz && !(m_w->windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen)))
			m_w->resize(sz);
		m_applying = false;
	}

	QPointer<QWidget> m_w;
	QString m_baseCss;
	int m_basePx = 12;
	bool m_inherit = false;
	QSize m_ref;
	double m_scale = 1.0;
	bool m_done = false;
	bool m_applying = false;
	QTimer m_timer;
};

class Watcher : public QObject {
protected:
	bool eventFilter(QObject *o, QEvent *ev) override
	{
		if (ev->type() != QEvent::Show || !o->isWidgetType())
			return false;
		auto *w = static_cast<QWidget *>(o);
		if (w->property(kScaleProp).isValid())
			return false; /* a container: its owner scales it */
		if (w->isWindow()) {
			const Qt::WindowType t = w->windowType();
			if ((t == Qt::Window || t == Qt::Dialog) &&
			    qstrcmp(w->metaObject()->className(), "OpenMixWindow") &&
			    qstrcmp(w->metaObject()->className(), "ProjectorWindow") && isOurs(w))
				new WindowScaler(w);
			return false;
		}
		const double k = scaleOf(w);
		if (std::abs(k - 1.0) > 0.001 || w->property("tfCss").isValid() || w->property("tfW").isValid() ||
		    w->property("tfH").isValid())
			scaleWidget(w, k);
		return false;
	}
};

Watcher *g_watcher = nullptr;

} // namespace

QString scaleCss(const QString &css, double k)
{
	return scaleDecls(css, k);
}

QString extractScaled(const QString &css, double k)
{
	static const QRegularExpression comments(QStringLiteral("/\\*.*?\\*/"),
						 QRegularExpression::DotMatchesEverythingOption);
	static const QRegularExpression rule(QStringLiteral("([^{}]+)\\{([^}]*)\\}"));
	QString src = css;
	src.remove(comments);
	QString out;
	auto it = rule.globalMatch(src);
	while (it.hasNext()) {
		const auto m = it.next();
		QStringList keep;
		auto d = sizeDecl().globalMatch(m.captured(2));
		while (d.hasNext())
			keep << scaleDecls(d.next().captured(0), k);
		if (!keep.isEmpty())
			out += m.captured(1).trimmed() + QStringLiteral(" { ") + keep.join(QStringLiteral("; ")) +
			       QStringLiteral("; }\n");
	}
	return out;
}

void setContainerScale(QWidget *c, double k, const QString &css)
{
	const QVariant prev = c->property(kScaleProp);
	c->setProperty(kScaleProp, k);
	if (c->styleSheet() != css)
		c->setStyleSheet(css);
	if (!prev.isValid() || std::abs(prev.toDouble() - k) > 0.001)
		scaleTree(c, k);
}

double scaleOf(const QWidget *w)
{
	for (const QWidget *p = w; p; p = p->parentWidget()) {
		const QVariant v = p->property(kScaleProp);
		if (v.isValid())
			return v.toDouble();
		if (p->isWindow())
			break;
	}
	return 1.0;
}

QString faderCss(int handleW)
{
	const int groove = std::clamp(handleW / 6, 4, 8);
	const int handleH = std::clamp((int)std::lround(handleW * 0.55), 12, 30);
	const int margin = (handleW - groove) / 2;
	return QStringLiteral(
		       "QSlider#fader { min-width: %1px; }\n"
		       "QSlider#fader::groove:vertical { background: #15171a; width: %2px; border-radius: %3px; }\n"
		       "QSlider#fader::add-page:vertical { background: #3b82f6; width: %2px; border-radius: %3px; }\n"
		       "QSlider#fader::sub-page:vertical { background: #15171a; width: %2px; border-radius: %3px; }\n"
		       "QSlider#fader::handle:vertical { height: %4px; margin: 0 -%5px; border-radius: 3px; "
		       "border: 1px solid #5b616b; background: qlineargradient(x1:0, y1:0, x2:0, y2:1, "
		       "stop:0 #e4e7eb, stop:0.44 #c2c7ce, stop:0.45 #1e2024, stop:0.55 #1e2024, "
		       "stop:0.56 #c2c7ce, stop:1 #a4aab3); }\n")
		.arg(handleW + 2)
		.arg(groove)
		.arg(groove / 2)
		.arg(handleH)
		.arg(margin);
}

void install()
{
	if (g_watcher)
		return;
	g_watcher = new Watcher();
	qApp->installEventFilter(g_watcher);
}

void uninstall()
{
	if (!g_watcher)
		return;
	qApp->removeEventFilter(g_watcher);
	delete g_watcher;
	g_watcher = nullptr;
}

} // namespace TextScale
