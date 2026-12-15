#include "settings-gear.hpp"

#include <QAbstractButton>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QToolButton>
#include <algorithm>
#include <cmath>

namespace SettingsGear {
namespace {

constexpr double kPi = 3.14159265358979323846;

/* keeps the gear on the button's left edge, vertically centred */
class Placer : public QObject {
public:
	Placer(QAbstractButton *button, QToolButton *gear, bool pad)
		: QObject(gear),
		  m_button(button),
		  m_gear(gear),
		  m_pad(pad),
		  m_baseStyle(button->styleSheet())
	{
		button->installEventFilter(this);
		place();
	}
	bool eventFilter(QObject *o, QEvent *e) override
	{
		if (o == m_button && (e->type() == QEvent::Resize || e->type() == QEvent::Show))
			place();
		return false;
	}
	void place()
	{
		/* smaller on a narrow button (a mixer strip's headphones), so its own icon still shows */
		const int side = std::max(12, std::min({18, m_button->height() - 4, m_button->width() / 3}));
		m_gear->setFixedSize(side, side);
		m_gear->setIconSize(side < 14 ? QSize(side, side) : QSize(side - 3, side - 3));
		const int x = side < 14 ? 1 : 3;
		m_gear->move(x, (m_button->height() - side) / 2);
		m_gear->raise();
		const int pad = x + side;
		if (m_pad && pad != m_padNow) {
			m_padNow = pad;
			m_button->setStyleSheet(m_baseStyle + QStringLiteral("padding-left:%1px;").arg(pad));
		}
	}

private:
	QAbstractButton *m_button;
	QToolButton *m_gear;
	bool m_pad;
	QString m_baseStyle;
	int m_padNow = -1;
};

} // namespace

QIcon icon(int size)
{
	QIcon ic;
	for (qreal dpr : {1.0, 2.0}) {
		QPixmap pm(QSize(size, size) * dpr);
		pm.setDevicePixelRatio(dpr);
		pm.fill(Qt::transparent);
		QPainter p(&pm);
		p.setRenderHint(QPainter::Antialiasing);
		const double c = size / 2.0, outer = size * 0.48, inner = size * 0.35, hole = size * 0.15;
		const int teeth = 8;
		QPainterPath gear;
		for (int i = 0; i < teeth * 4; i++) {
			/* each tooth: two points out, two points in */
			const double a = (i / (double)(teeth * 4)) * 2.0 * kPi - kPi / (teeth * 4);
			const double r = (i % 4 == 0 || i % 4 == 1) ? outer : inner;
			const QPointF pt(c + r * std::cos(a), c + r * std::sin(a));
			if (i == 0)
				gear.moveTo(pt);
			else
				gear.lineTo(pt);
		}
		gear.closeSubpath();
		gear.addEllipse(QPointF(c, c), hole, hole);
		gear.setFillRule(Qt::OddEvenFill);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0xc9, 0xce, 0xd6));
		p.drawPath(gear);
		p.end();
		ic.addPixmap(pm);
	}
	return ic;
}

QToolButton *attach(QAbstractButton *button, bool padText)
{
	if (!button)
		return nullptr;
	auto *gear = new QToolButton(button);
	gear->setObjectName("settingsGear");
	gear->setIcon(icon(16));
	gear->setAutoRaise(true);
	gear->setCursor(Qt::PointingHandCursor);
	gear->setFocusPolicy(Qt::NoFocus);
	gear->setToolTip(QStringLiteral("Settings (the same as right-clicking the button)"));
	gear->setStyleSheet(QStringLiteral("QToolButton{border:none;background:transparent;padding:0;}"
					   "QToolButton:hover{background:rgba(255,255,255,0.18);border-radius:3px;}"));
	QObject::connect(gear, &QToolButton::clicked, button, [button, gear]() {
		/* exactly what a right-click on the button does, the menu opening under the gear */
		const QPoint local = gear->geometry().bottomLeft();
		QContextMenuEvent ev(QContextMenuEvent::Mouse, local, button->mapToGlobal(local));
		QCoreApplication::sendEvent(button, &ev);
	});
	new Placer(button, gear, padText);
	gear->show();
	return gear;
}

} // namespace SettingsGear
