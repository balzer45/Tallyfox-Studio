/*
 * Tallyfox Studio - Title Studio: the title designer
 */
#include "title-studio.hpp"
#include "../data-sources.hpp"
#include "../engine.hpp"
#include "../production-clock.hpp"
#include "../title-source.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTimeEdit>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <cmath>

static QHash<QString, QPointer<TitleStudio>> g_studios;
static QString g_clipboard; /* copied elements (a TitleDoc's JSON) */

static const QColor kAccent(255, 140, 0);
static const QColor kGuide(255, 64, 160);

/* ------------------------------------------------------------------ icons */

/* small line icons, drawn so they look the same everywhere */
static QIcon studioIcon(const QString &n, const QColor &fg = QColor(220, 224, 230))
{
	const int S = 40; /* drawn at 2x for 20 px */
	QPixmap pm(S, S);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	QPen pen(fg, 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);
	auto line = [&](double x1, double y1, double x2, double y2) {
		p.drawLine(QPointF(x1, y1), QPointF(x2, y2));
	};
	auto bar = [&](double x, double y, double w, double h) {
		p.save();
		p.setPen(Qt::NoPen);
		p.setBrush(fg);
		p.drawRoundedRect(QRectF(x, y, w, h), 2, 2);
		p.restore();
	};
	if (n == "text") {
		QFont f("Arial");
		f.setPixelSize(32);
		f.setBold(true);
		p.setFont(f);
		p.drawText(QRectF(0, 0, S, S), Qt::AlignCenter, "T");
	} else if (n == "shape") {
		p.drawRoundedRect(QRectF(7, 10, 26, 20), 5, 5);
	} else if (n == "image") {
		p.drawRoundedRect(QRectF(6, 8, 28, 24), 3, 3);
		QPainterPath m;
		m.moveTo(9, 29);
		m.lineTo(17, 19);
		m.lineTo(23, 25);
		m.lineTo(27, 21);
		m.lineTo(31, 29);
		p.drawPath(m);
		p.drawEllipse(QPointF(26, 14), 2.5, 2.5);
	} else if (n == "clock" || n == "countdown" || n == "prodclock") {
		p.drawEllipse(QPointF(20, 21), 13, 13);
		if (n == "countdown") {
			line(17, 5, 23, 5);
			line(20, 21, 26, 15);
		} else {
			line(20, 21, 20, 13);
			line(20, 21, 26, 24);
		}
		if (n == "prodclock") {
			p.setBrush(kAccent);
			p.setPen(Qt::NoPen);
			p.drawEllipse(QPointF(32, 9), 5, 5);
		}
	} else if (n == "undo" || n == "redo") {
		p.save();
		if (n == "redo") {
			p.translate(S, 0);
			p.scale(-1, 1);
		}
		QPainterPath a;
		a.moveTo(12, 16);
		a.lineTo(26, 16);
		a.cubicTo(36, 16, 36, 31, 26, 31);
		a.lineTo(16, 31);
		p.drawPath(a);
		line(12, 16, 18, 10);
		line(12, 16, 18, 22);
		p.restore();
	} else if (n.startsWith("align")) {
		const QString k = n.mid(5);
		const bool horiz = k == "L" || k == "C" || k == "R";
		if (horiz) {
			const double x = k == "L" ? 8 : k == "C" ? 20 : 32;
			line(x, 5, x, 35);
			if (k == "L") {
				bar(10, 10, 20, 7);
				bar(10, 23, 13, 7);
			} else if (k == "C") {
				bar(9, 10, 22, 7);
				bar(13, 23, 14, 7);
			} else {
				bar(10, 10, 20, 7);
				bar(17, 23, 13, 7);
			}
		} else {
			const double y = k == "T" ? 8 : k == "M" ? 20 : 32;
			line(5, y, 35, y);
			if (k == "T") {
				bar(10, 10, 7, 20);
				bar(23, 10, 7, 13);
			} else if (k == "M") {
				bar(10, 9, 7, 22);
				bar(23, 13, 7, 14);
			} else {
				bar(10, 10, 7, 20);
				bar(23, 17, 7, 13);
			}
		}
	} else if (n == "distH") {
		line(6, 6, 6, 34);
		line(34, 6, 34, 34);
		bar(16, 12, 8, 16);
	} else if (n == "distV") {
		line(6, 6, 34, 6);
		line(6, 34, 34, 34);
		bar(12, 16, 16, 8);
	} else if (n == "front" || n == "back") {
		p.save();
		p.setBrush(QColor(fg.red(), fg.green(), fg.blue(), 60));
		p.drawRoundedRect(QRectF(n == "front" ? 6 : 14, n == "front" ? 6 : 14, 18, 18), 3, 3);
		p.setBrush(fg);
		p.drawRoundedRect(QRectF(n == "front" ? 16 : 6, n == "front" ? 16 : 6, 18, 18), 3, 3);
		p.restore();
	} else if (n == "templates") {
		p.drawRoundedRect(QRectF(6, 6, 12, 12), 2, 2);
		p.drawRoundedRect(QRectF(22, 6, 12, 12), 2, 2);
		p.drawRoundedRect(QRectF(6, 22, 12, 12), 2, 2);
		p.drawRoundedRect(QRectF(22, 22, 12, 12), 2, 2);
	} else if (n == "playIn" || n == "playOut") {
		QPainterPath t;
		if (n == "playIn") {
			t.moveTo(12, 8);
			t.lineTo(32, 20);
			t.lineTo(12, 32);
		} else {
			t.moveTo(28, 8);
			t.lineTo(8, 20);
			t.lineTo(28, 32);
		}
		t.closeSubpath();
		p.setBrush(fg);
		p.drawPath(t);
	} else if (n == "eye" || n == "eyeOff") {
		QPainterPath e;
		e.moveTo(4, 20);
		e.quadTo(20, 4, 36, 20);
		e.quadTo(20, 36, 4, 20);
		p.drawPath(e);
		p.drawEllipse(QPointF(20, 20), 4.5, 4.5);
		if (n == "eyeOff")
			line(7, 33, 33, 7);
	} else if (n == "lock" || n == "unlock") {
		p.drawRoundedRect(QRectF(9, 18, 22, 16), 3, 3);
		QPainterPath sh;
		sh.moveTo(14, 18);
		sh.lineTo(14, 13);
		sh.arcTo(QRectF(14, 6, 12, 14), 180, -180);
		if (n == "lock")
			sh.lineTo(26, 18);
		p.drawPath(sh);
	} else if (n.startsWith("txt")) {
		const QString k = n.mid(3);
		const double widths[4] = {26, 18, 26, 14};
		for (int i = 0; i < 4; i++) {
			const double w = widths[i], y = 9 + i * 7.5;
			const double x = k == "L" ? 7 : k == "C" ? 20 - w / 2 : 33 - w;
			line(x, y, x + w, y);
		}
	} else if (n.startsWith("v")) {
		const QString k = n.mid(1);
		p.drawRoundedRect(QRectF(6, 6, 28, 28), 3, 3);
		const double y = k == "Top" ? 12 : k == "Mid" ? 20 : 28;
		line(12, y, 28, y);
	} else if (n == "more") {
		p.setBrush(fg);
		p.setPen(Qt::NoPen);
		for (int i = 0; i < 3; i++)
			p.drawEllipse(QPointF(10 + i * 10, 20), 3, 3);
	} else if (n == "safe") {
		QPen d = pen;
		d.setStyle(Qt::DashLine);
		d.setWidthF(2.2);
		p.setPen(d);
		p.drawRect(QRectF(9, 11, 22, 18));
		p.setPen(pen);
		p.drawRect(QRectF(4, 6, 32, 28));
	} else if (n == "magnet") {
		QPainterPath m;
		m.moveTo(10, 8);
		m.lineTo(10, 22);
		m.arcTo(QRectF(10, 12, 20, 20), 180, 180);
		m.lineTo(30, 8);
		p.drawPath(m);
		line(6, 8, 14, 8);
		line(26, 8, 34, 8);
	} else if (n == "duplicate") {
		p.drawRoundedRect(QRectF(6, 12, 20, 22), 3, 3);
		p.drawRoundedRect(QRectF(14, 6, 20, 22), 3, 3);
	} else if (n == "delete") {
		line(8, 11, 32, 11);
		line(16, 11, 16, 7);
		line(16, 7, 24, 7);
		line(24, 7, 24, 11);
		p.drawRoundedRect(QRectF(11, 11, 18, 23), 2, 2);
	}
	p.end();
	pm.setDevicePixelRatio(2.0);
	return QIcon(pm);
}

static QString typeIconName(TitleElement::Type t)
{
	switch (t) {
	case TitleElement::Type::Box:
		return "shape";
	case TitleElement::Type::Image:
		return "image";
	case TitleElement::Type::Clock:
		return "clock";
	case TitleElement::Type::Countdown:
		return "countdown";
	case TitleElement::Type::Production:
		return "prodclock";
	default:
		return "text";
	}
}

static QString typeName(TitleElement::Type t)
{
	switch (t) {
	case TitleElement::Type::Box:
		return "Shape";
	case TitleElement::Type::Image:
		return "Image";
	case TitleElement::Type::Clock:
		return "Clock";
	case TitleElement::Type::Countdown:
		return "Countdown";
	case TitleElement::Type::Production:
		return "Production clock";
	default:
		return "Text";
	}
}

/* ------------------------------------------------------------------ colour swatches */

ColorSwatchButton::ColorSwatchButton(bool allowNone, QWidget *parent) : QToolButton(parent), m_allowNone(allowNone)
{
	setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	setPopupMode(QToolButton::InstantPopup);
	setMinimumWidth(118);
	auto *menu = new QMenu(this);
	auto *wa = new QWidgetAction(menu);
	auto *panel = new QWidget(menu);
	auto *g = new QGridLayout(panel);
	g->setContentsMargins(8, 8, 8, 8);
	g->setSpacing(4);
	const QList<QColor> swatches = {QColor(255, 255, 255),      QColor(225, 228, 235),   QColor(150, 158, 170),
					QColor(60, 66, 78),         QColor(15, 18, 26),      QColor(0, 0, 0),
					QColor(255, 140, 0),        QColor(255, 196, 0),     QColor(200, 16, 32),
					QColor(255, 59, 48),        QColor(52, 199, 89),     QColor(0, 160, 120),
					QColor(10, 132, 255),       QColor(30, 60, 140),     QColor(175, 82, 222),
					QColor(255, 45, 140),       QColor(15, 18, 26, 230), QColor(0, 0, 0, 160),
					QColor(255, 255, 255, 200), QColor(255, 140, 0, 200)};
	for (int i = 0; i < swatches.size(); i++) {
		auto *b = new QToolButton(panel);
		b->setFixedSize(24, 24);
		const QColor c = swatches[i];
		b->setToolTip(
			c.alpha() < 255
				? QStringLiteral("%1, %2% opaque").arg(c.name().toUpper()).arg(c.alpha() * 100 / 255)
				: c.name().toUpper());
		b->setStyleSheet(QStringLiteral("QToolButton{background:%1;border:1px solid #555b66;border-radius:4px;}"
						"QToolButton:hover{border:2px solid #ffffff;}")
					 .arg(c.name(QColor::HexArgb)));
		connect(b, &QToolButton::clicked, this, [this, menu, c]() {
			menu->close();
			pick(c);
		});
		g->addWidget(b, i / 4, i % 4);
	}
	wa->setDefaultWidget(panel);
	menu->addAction(wa);
	menu->addSeparator();
	if (m_allowNone)
		menu->addAction("No colour (transparent)", this, [this]() { pick(QColor(0, 0, 0, 0)); });
	menu->addAction("More colours…", this, [this]() {
		const QColor c = QColorDialog::getColor(m_color, window(), "Colour", QColorDialog::ShowAlphaChannel);
		if (c.isValid())
			pick(c);
	});
	setMenu(menu);
	setColor(Qt::white);
}

void ColorSwatchButton::setColor(const QColor &c)
{
	m_color = c;
	QPixmap pm(36, 36);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	/* checks under see-through colours */
	p.setPen(Qt::NoPen);
	for (int y = 0; y < 4; y++)
		for (int x = 0; x < 4; x++) {
			p.setBrush((x + y) % 2 ? QColor(200, 200, 200) : QColor(255, 255, 255));
			p.drawRect(QRectF(2 + x * 8, 2 + y * 8, 8, 8));
		}
	p.setBrush(c);
	p.setPen(QPen(QColor(90, 96, 108), 2));
	p.drawRoundedRect(QRectF(2, 2, 32, 32), 5, 5);
	if (c.alpha() == 0) {
		p.setPen(QPen(QColor(220, 50, 50), 3));
		p.drawLine(6, 30, 30, 6);
	}
	p.end();
	pm.setDevicePixelRatio(2.0);
	setIcon(QIcon(pm));
	setText(c.alpha() == 0
			? QStringLiteral("None")
			: c.name().toUpper() +
				  (c.alpha() < 255 ? QStringLiteral(" %1%").arg(c.alpha() * 100 / 255) : QString()));
}

void ColorSwatchButton::pick(const QColor &c)
{
	setColor(c);
	emit colorPicked(c);
}

/* ------------------------------------------------------------------ layers */

LayerTree::LayerTree(QWidget *parent) : QTreeWidget(parent)
{
	setColumnCount(3);
	setHeaderHidden(true);
	setRootIsDecorated(false);
	setIndentation(0);
	setSelectionMode(QAbstractItemView::ExtendedSelection);
	setDragDropMode(QAbstractItemView::InternalMove);
	setDefaultDropAction(Qt::MoveAction);
	setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
	header()->setStretchLastSection(false);
	header()->setSectionResizeMode(0, QHeaderView::Fixed);
	header()->setSectionResizeMode(1, QHeaderView::Fixed);
	header()->setSectionResizeMode(2, QHeaderView::Stretch);
	setColumnWidth(0, 28);
	setColumnWidth(1, 28);
	setIconSize(QSize(18, 18));
}

void LayerTree::dropEvent(QDropEvent *e)
{
	/* reorder the design ourselves; the tree is rebuilt from it */
	QTreeWidgetItem *from = currentItem();
	const int fromRow = from ? indexOfTopLevelItem(from) : -1;
	QModelIndex at = indexAt(e->position().toPoint());
	int toRow = at.isValid() ? at.row() : topLevelItemCount() - 1;
	if (at.isValid() && dropIndicatorPosition() == QAbstractItemView::BelowItem)
		toRow++;
	if (toRow > fromRow)
		toRow--;
	e->setDropAction(Qt::IgnoreAction);
	e->accept();
	if (fromRow >= 0 && toRow >= 0 && fromRow != toRow)
		emit moved(fromRow, toRow);
}

/* ------------------------------------------------------------------ canvas */

/* the element scaled by k: sizes in it (font, padding, outline, radius) too */
static TitleElement scaledElement(const TitleElement &e, double k)
{
	TitleElement s = e;
	s.rect = QRectF(0, 0, std::max(1.0, e.rect.width() * k), std::max(1.0, e.rect.height() * k));
	s.size = std::max(1, (int)std::lround(e.size * k));
	s.padding = (int)std::lround(e.padding * k);
	s.radius = (int)std::lround(e.radius * k);
	s.outlineWidth = e.outlineWidth > 0 ? std::max(1, (int)std::lround(e.outlineWidth * k)) : 0;
	return s;
}

StudioCanvas::StudioCanvas(TitleStudio *studio) : QWidget(studio), m_s(studio)
{
	setMouseTracking(true);
	setFocusPolicy(Qt::StrongFocus);
	setAcceptDrops(true);
	setMinimumSize(480, 280);
}

double StudioCanvas::scale() const
{
	if (m_zoom > 0)
		return m_zoom;
	const TitleDoc &d = m_s->doc();
	const double margin = 32;
	return std::max(0.05, std::min((width() - 2 * margin) / d.width, (height() - 2 * margin) / d.height));
}

QRectF StudioCanvas::docRectW() const
{
	const TitleDoc &d = m_s->doc();
	const double k = scale();
	const QSizeF sz(d.width * k, d.height * k);
	const QPointF c = QPointF(width() / 2.0, height() / 2.0) + (m_zoom > 0 ? m_pan : QPointF());
	return QRectF(c - QPointF(sz.width() / 2, sz.height() / 2), sz);
}

QPointF StudioCanvas::toDoc(const QPointF &w) const
{
	const QRectF r = docRectW();
	const double k = scale();
	return QPointF((w.x() - r.x()) / k, (w.y() - r.y()) / k);
}

QRectF StudioCanvas::toW(const QRectF &d) const
{
	const QRectF r = docRectW();
	const double k = scale();
	return QRectF(r.x() + d.x() * k, r.y() + d.y() * k, d.width() * k, d.height() * k);
}

QPointF StudioCanvas::viewCentreDoc() const
{
	QPointF c = toDoc(QPointF(width() / 2.0, height() / 2.0));
	const TitleDoc &d = m_s->doc();
	return QPointF(std::clamp(c.x(), 0.0, (double)d.width), std::clamp(c.y(), 0.0, (double)d.height));
}

void StudioCanvas::zoomFit()
{
	m_zoom = 0;
	m_pan = QPointF();
	update();
	emit zoomChanged();
	showStatus();
}

void StudioCanvas::setZoom(double z)
{
	m_zoom = std::clamp(z, 0.05, 8.0);
	update();
	emit zoomChanged();
	showStatus();
}

void StudioCanvas::setBackgroundMode(int mode)
{
	m_bgMode = mode;
	update();
}

void StudioCanvas::setSafeAreas(bool on)
{
	m_safe = on;
	update();
}

void StudioCanvas::docChanged()
{
	if (m_inline && (m_inlineIdx < 0 || m_inlineIdx >= (int)m_s->doc().elements.size()))
		finishTextEdit(false);
	update();
	showStatus();
}

const QImage &StudioCanvas::elementImage(int i)
{
	const TitleElement &e = m_s->doc().elements[(size_t)i];
	if ((int)m_cache.size() != (int)m_s->doc().elements.size())
		m_cache.resize(m_s->doc().elements.size());
	const double k = scale() * devicePixelRatioF();
	QColor color;
	const QString text = m_s->liveText(i, &color);
	TitleElement s = scaledElement(e, k);
	if (color != e.color)
		s.color = color;
	s.visible = true;
	s.locked = false;
	s.opacity = 1.0;
	s.name.clear();
	s.animIn = s.animOut = QString();
	s.delayMs = s.animMs = 0;
	TitleDoc one;
	one.elements.push_back(s);
	const QString key = one.toJson() + QChar(1) + text;
	Cached &c = m_cache[(size_t)i];
	if (c.key != key || c.img.isNull()) {
		c.key = key;
		c.img = TitleRender::element(s, text);
		c.img.setDevicePixelRatio(devicePixelRatioF());
	}
	return c.img;
}

static void drawChecks(QPainter &p, const QRectF &r)
{
	static QPixmap tile;
	if (tile.isNull()) {
		tile = QPixmap(24, 24);
		tile.fill(QColor(58, 62, 70));
		QPainter t(&tile);
		t.fillRect(0, 0, 12, 12, QColor(72, 77, 86));
		t.fillRect(12, 12, 12, 12, QColor(72, 77, 86));
	}
	p.fillRect(r, QBrush(tile));
}

void StudioCanvas::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.fillRect(rect(), QColor(24, 27, 33));
	const TitleDoc &d = m_s->doc();
	const QRectF dr = docRectW();
	/* the frame: a soft shadow, then the background */
	p.fillRect(dr.adjusted(-1, -1, 1, 1), QColor(0, 0, 0, 120));
	switch (m_bgMode) {
	case 1:
		p.fillRect(dr, QColor(8, 10, 14));
		break;
	case 2:
		p.fillRect(dr, QColor(236, 238, 242));
		break;
	case 3:
		p.fillRect(dr, QColor(0, 177, 64));
		break;
	default:
		drawChecks(p, dr);
		break;
	}

	p.save();
	p.setClipRect(dr);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	for (int i = 0; i < (int)d.elements.size(); i++) {
		const TitleElement &e = d.elements[(size_t)i];
		if (!e.visible)
			continue;
		const QRectF wr = toW(e.rect);
		if (!wr.intersects(QRectF(rect())))
			continue;
		const QImage &img = elementImage(i);
		p.save();
		p.setOpacity(e.opacity * (i == m_inlineIdx ? 0.25 : 1.0));
		p.setClipRect(wr, Qt::IntersectClip); /* tickers: their start */
		p.drawImage(wr.topLeft(), img);
		p.restore();
	}
	p.restore();

	/* safe areas: action 93 %, title 90 % */
	if (m_safe) {
		p.setPen(QPen(QColor(255, 255, 255, 90), 1, Qt::DashLine));
		for (double f : {0.93, 0.90}) {
			const QRectF s(d.width * (1 - f) / 2, d.height * (1 - f) / 2, d.width * f, d.height * f);
			p.drawRect(toW(s));
		}
		p.drawLine(toW(QRectF(d.width / 2.0 - 20, d.height / 2.0, 40, 0)).topLeft(),
			   toW(QRectF(d.width / 2.0 + 20, d.height / 2.0, 0, 0)).topLeft());
		p.drawLine(toW(QRectF(d.width / 2.0, d.height / 2.0 - 20, 0, 0)).topLeft(),
			   toW(QRectF(d.width / 2.0, d.height / 2.0 + 20, 0, 0)).topLeft());
	}

	/* hover */
	const QList<int> &sel = m_s->selection();
	p.setRenderHint(QPainter::Antialiasing, false);
	if (m_hover >= 0 && m_hover < (int)d.elements.size() && !sel.contains(m_hover) && m_drag == DNone) {
		p.setPen(QPen(QColor(120, 180, 255), 1));
		p.setBrush(Qt::NoBrush);
		p.drawRect(toW(d.elements[(size_t)m_hover].rect));
	}

	/* selection */
	for (int i : sel) {
		if (i < 0 || i >= (int)d.elements.size())
			continue;
		p.setPen(QPen(d.elements[(size_t)i].locked ? QColor(160, 160, 160) : kAccent, sel.size() > 1 ? 1 : 2));
		p.setBrush(Qt::NoBrush);
		p.drawRect(toW(d.elements[(size_t)i].rect));
	}
	if (sel.size() > 1) {
		p.setPen(QPen(kAccent, 1, Qt::DashLine));
		p.drawRect(toW(selectionBounds()));
	}
	if (sel.size() == 1 && !d.elements[(size_t)sel.first()].locked && m_inlineIdx < 0) {
		const QRectF wr = toW(d.elements[(size_t)sel.first()].rect);
		p.setPen(QPen(kAccent, 1.5));
		p.setBrush(Qt::white);
		const double xs[3] = {wr.left(), wr.center().x(), wr.right()};
		const double ys[3] = {wr.top(), wr.center().y(), wr.bottom()};
		for (int yi = 0; yi < 3; yi++)
			for (int xi = 0; xi < 3; xi++) {
				if (xi == 1 && yi == 1)
					continue;
				p.drawRect(QRectF(xs[xi] - 4, ys[yi] - 4, 8, 8));
			}
	}

	/* snapping guides */
	p.setPen(QPen(kGuide, 1));
	for (double x : m_guideX) {
		const double wx = toW(QRectF(x, 0, 0, 0)).x();
		p.drawLine(QPointF(wx, dr.top() - 12), QPointF(wx, dr.bottom() + 12));
	}
	for (double y : m_guideY) {
		const double wy = toW(QRectF(0, y, 0, 0)).y();
		p.drawLine(QPointF(dr.left() - 12, wy), QPointF(dr.right() + 12, wy));
	}

	if (m_drag == DRubber) {
		p.setPen(QPen(QColor(120, 180, 255), 1));
		p.setBrush(QColor(120, 180, 255, 40));
		p.drawRect(m_rubber.normalized());
	}

	if (d.elements.empty()) {
		p.setPen(QColor(200, 205, 215));
		QFont f = font();
		f.setPixelSize(16);
		p.setFont(f);
		p.drawText(
			dr, Qt::AlignCenter | Qt::TextWordWrap,
			"Empty title\nAdd text, shapes, images and clocks from the toolbar,\ndrop an image here, or start "
			"from a template.");
	}
}

int StudioCanvas::hitElement(const QPointF &w) const
{
	const TitleDoc &d = m_s->doc();
	const QPointF pt = toDoc(w);
	for (int i = (int)d.elements.size() - 1; i >= 0; i--) {
		const TitleElement &e = d.elements[(size_t)i];
		if (!e.visible || e.locked)
			continue;
		if (e.rect.contains(pt))
			return i;
	}
	return -1;
}

int StudioCanvas::hitHandle(const QPointF &w) const
{
	const QList<int> &sel = m_s->selection();
	if (sel.size() != 1)
		return HNone;
	const TitleElement &e = m_s->doc().elements[(size_t)sel.first()];
	if (e.locked)
		return HNone;
	const QRectF r = toW(e.rect);
	const double tol = 7;
	int h = HNone;
	const bool inY = w.y() > r.top() - tol && w.y() < r.bottom() + tol;
	const bool inX = w.x() > r.left() - tol && w.x() < r.right() + tol;
	if (inY && std::fabs(w.x() - r.left()) < tol)
		h |= HL;
	else if (inY && std::fabs(w.x() - r.right()) < tol)
		h |= HR;
	if (inX && std::fabs(w.y() - r.top()) < tol)
		h |= HT;
	else if (inX && std::fabs(w.y() - r.bottom()) < tol)
		h |= HB;
	return h;
}

QRectF StudioCanvas::selectionBounds() const
{
	QRectF b;
	for (int i : m_s->selection())
		if (i >= 0 && i < (int)m_s->doc().elements.size())
			b = b.isNull() ? m_s->doc().elements[(size_t)i].rect
				       : b.united(m_s->doc().elements[(size_t)i].rect);
	return b;
}

static double snapTo(double v, const std::vector<double> &targets, double tol, double *best)
{
	double bestD = tol + 1;
	for (double t : targets) {
		const double dd = std::fabs(v - t);
		if (dd < bestD) {
			bestD = dd;
			*best = t;
		}
	}
	return bestD;
}

void StudioCanvas::snapMove(QRectF &r)
{
	m_guideX.clear();
	m_guideY.clear();
	if (!m_snap || (QApplication::keyboardModifiers() & Qt::AltModifier))
		return;
	const TitleDoc &d = m_s->doc();
	std::vector<double> tx = {0, d.width / 2.0, (double)d.width}, ty = {0, d.height / 2.0, (double)d.height};
	if (m_safe) {
		for (double f : {0.05, 0.95, 0.035, 0.965})
			tx.push_back(d.width * f);
		for (double f : {0.05, 0.95, 0.035, 0.965})
			ty.push_back(d.height * f);
	}
	for (int i = 0; i < (int)d.elements.size(); i++) {
		if (m_s->selection().contains(i) || !d.elements[(size_t)i].visible)
			continue;
		const QRectF o = d.elements[(size_t)i].rect;
		tx.insert(tx.end(), {o.left(), o.center().x(), o.right()});
		ty.insert(ty.end(), {o.top(), o.center().y(), o.bottom()});
	}
	const double tol = 6 / scale();
	double bestDX = tol + 1, adjX = 0, gx = 0;
	for (double v : {r.left(), r.center().x(), r.right()}) {
		double t = 0;
		const double dd = snapTo(v, tx, tol, &t);
		if (dd <= tol && dd < bestDX) {
			bestDX = dd;
			adjX = t - v;
			gx = t;
		}
	}
	double bestDY = tol + 1, adjY = 0, gy = 0;
	for (double v : {r.top(), r.center().y(), r.bottom()}) {
		double t = 0;
		const double dd = snapTo(v, ty, tol, &t);
		if (dd <= tol && dd < bestDY) {
			bestDY = dd;
			adjY = t - v;
			gy = t;
		}
	}
	if (bestDX <= tol) {
		r.translate(adjX, 0);
		m_guideX.push_back(gx);
	}
	if (bestDY <= tol) {
		r.translate(0, adjY);
		m_guideY.push_back(gy);
	}
}

void StudioCanvas::snapResize(QRectF &r, int handle)
{
	m_guideX.clear();
	m_guideY.clear();
	if (!m_snap || (QApplication::keyboardModifiers() & Qt::AltModifier))
		return;
	const TitleDoc &d = m_s->doc();
	std::vector<double> tx = {0, d.width / 2.0, (double)d.width}, ty = {0, d.height / 2.0, (double)d.height};
	for (int i = 0; i < (int)d.elements.size(); i++) {
		if (m_s->selection().contains(i) || !d.elements[(size_t)i].visible)
			continue;
		const QRectF o = d.elements[(size_t)i].rect;
		tx.insert(tx.end(), {o.left(), o.center().x(), o.right()});
		ty.insert(ty.end(), {o.top(), o.center().y(), o.bottom()});
	}
	const double tol = 6 / scale();
	double t = 0;
	if (handle & HL && snapTo(r.left(), tx, tol, &t) <= tol) {
		r.setLeft(t);
		m_guideX.push_back(t);
	}
	if (handle & HR && snapTo(r.right(), tx, tol, &t) <= tol) {
		r.setRight(t);
		m_guideX.push_back(t);
	}
	if (handle & HT && snapTo(r.top(), ty, tol, &t) <= tol) {
		r.setTop(t);
		m_guideY.push_back(t);
	}
	if (handle & HB && snapTo(r.bottom(), ty, tol, &t) <= tol) {
		r.setBottom(t);
		m_guideY.push_back(t);
	}
}

void StudioCanvas::showStatus(const QString &extra)
{
	const TitleDoc &d = m_s->doc();
	QString s = QStringLiteral("%1 × %2   ·   %3%").arg(d.width).arg(d.height).arg((int)std::lround(scale() * 100));
	const int p = m_s->primary();
	if (!extra.isEmpty()) {
		s += "   ·   " + extra;
	} else if (m_s->selection().size() > 1) {
		s += QStringLiteral("   ·   %1 selected").arg(m_s->selection().size());
	} else if (p >= 0 && p < (int)d.elements.size()) {
		const QRectF r = d.elements[(size_t)p].rect;
		s += QStringLiteral("   ·   %1   x %2  y %3   %4 × %5")
			     .arg(d.elements[(size_t)p].name)
			     .arg((int)std::lround(r.x()))
			     .arg((int)std::lround(r.y()))
			     .arg((int)std::lround(r.width()))
			     .arg((int)std::lround(r.height()));
	} else {
		s += "   ·   Double-click text to type on it · Shift keeps proportions · Alt turns snapping off · "
		     "Ctrl+wheel zooms";
	}
	emit statusText(s);
}

void StudioCanvas::mousePressEvent(QMouseEvent *ev)
{
	setFocus();
	if (m_inline)
		finishTextEdit(true);
	const QPointF w = ev->position();
	m_pressW = w;
	m_pressDoc = toDoc(w);
	m_moved = false;
	if (ev->button() == Qt::MiddleButton || (ev->button() == Qt::LeftButton && m_space)) {
		if (m_zoom <= 0)
			m_zoom = scale();
		m_drag = DPan;
		m_panStart = m_pan;
		setCursor(Qt::ClosedHandCursor);
		return;
	}
	if (ev->button() != Qt::LeftButton)
		return;
	const TitleDoc &d = m_s->doc();
	const int h = hitHandle(w);
	if (h != HNone) {
		m_drag = DResize;
		m_handle = h;
		m_startRects = {d.elements[(size_t)m_s->selection().first()].rect};
		return;
	}
	const int hit = hitElement(w);
	QList<int> sel = m_s->selection();
	if (hit < 0) {
		m_drag = DRubber;
		m_rubber = QRectF(w, w);
		m_rubberBase = (ev->modifiers() & Qt::ShiftModifier) ? sel : QList<int>();
		if (!(ev->modifiers() & Qt::ShiftModifier))
			m_s->setSelection({});
		return;
	}
	if (ev->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)) {
		if (sel.contains(hit))
			sel.removeAll(hit);
		else
			sel.append(hit);
		m_s->setSelection(sel);
		if (!sel.contains(hit))
			return;
	} else if (!sel.contains(hit)) {
		m_s->setSelection({hit});
	} else {
		/* clicking one of several: it becomes the main one, the others stay */
		sel.removeAll(hit);
		sel.append(hit);
		m_s->setSelection(sel);
	}
	m_drag = DMove;
	m_startRects.clear();
	for (int i : m_s->selection())
		m_startRects.push_back(d.elements[(size_t)i].rect);
}

void StudioCanvas::mouseMoveEvent(QMouseEvent *ev)
{
	const QPointF w = ev->position();
	TitleDoc &d = m_s->doc();
	if (m_drag == DNone) {
		const int h = hitHandle(w);
		if (h == (HL | HT) || h == (HR | HB))
			setCursor(Qt::SizeFDiagCursor);
		else if (h == (HR | HT) || h == (HL | HB))
			setCursor(Qt::SizeBDiagCursor);
		else if (h & (HL | HR))
			setCursor(Qt::SizeHorCursor);
		else if (h & (HT | HB))
			setCursor(Qt::SizeVerCursor);
		else if (m_space)
			setCursor(Qt::OpenHandCursor);
		else
			setCursor(hitElement(w) >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor);
		const int hv = hitElement(w);
		if (hv != m_hover) {
			m_hover = hv;
			update();
		}
		return;
	}
	if (!m_moved && (w - m_pressW).manhattanLength() < 3)
		return;
	m_moved = true;
	const QPointF cur = toDoc(w);
	QPointF delta = cur - m_pressDoc;
	const QList<int> &sel = m_s->selection();
	if (m_drag == DPan) {
		m_pan = m_panStart + (w - m_pressW);
		update();
		return;
	}
	if (m_drag == DRubber) {
		m_rubber = QRectF(m_pressW, w);
		const QRectF dr =
			QRectF(toDoc(m_rubber.normalized().topLeft()), toDoc(m_rubber.normalized().bottomRight()));
		QList<int> ns = m_rubberBase;
		for (int i = 0; i < (int)d.elements.size(); i++) {
			const TitleElement &e = d.elements[(size_t)i];
			if (e.visible && !e.locked && dr.intersects(e.rect) && !ns.contains(i))
				ns.append(i);
		}
		m_s->setSelection(ns);
		update();
		return;
	}
	if (m_drag == DMove) {
		if (ev->modifiers() & Qt::ShiftModifier) { /* one direction only */
			if (std::fabs(delta.x()) > std::fabs(delta.y()))
				delta.setY(0);
			else
				delta.setX(0);
		}
		QRectF bounds;
		for (const QRectF &r : m_startRects)
			bounds = bounds.isNull() ? r : bounds.united(r);
		QRectF moved = bounds.translated(delta);
		snapMove(moved);
		const QPointF adj = moved.topLeft() - bounds.topLeft();
		for (int k = 0; k < sel.size() && k < (int)m_startRects.size(); k++) {
			QRectF r = m_startRects[(size_t)k].translated(adj);
			r.moveTo(std::round(r.x()), std::round(r.y()));
			d.elements[(size_t)sel[k]].rect = r;
		}
		m_s->changed();
		return;
	}
	if (m_drag == DResize && !sel.isEmpty()) {
		const QRectF s = m_startRects.front();
		QRectF r = s;
		if (m_handle & HL)
			r.setLeft(std::min(s.right() - 4, s.left() + delta.x()));
		if (m_handle & HR)
			r.setRight(std::max(s.left() + 4, s.right() + delta.x()));
		if (m_handle & HT)
			r.setTop(std::min(s.bottom() - 4, s.top() + delta.y()));
		if (m_handle & HB)
			r.setBottom(std::max(s.top() + 4, s.bottom() + delta.y()));
		const TitleElement &e = d.elements[(size_t)sel.first()];
		const bool keep = (ev->modifiers() & Qt::ShiftModifier) ||
				  (e.type == TitleElement::Type::Image && !(ev->modifiers() & Qt::ControlModifier));
		if (keep && s.height() > 0) {
			const double ar = s.width() / s.height();
			const bool corner = (m_handle & (HL | HR)) && (m_handle & (HT | HB));
			if (corner || (m_handle & (HL | HR))) {
				const double h = r.width() / ar;
				if (m_handle & HT)
					r.setTop(r.bottom() - h);
				else if (m_handle & HB || !corner)
					r.setHeight(h);
				if (!corner)
					r.moveTop(s.center().y() - h / 2);
			} else {
				const double wv = r.height() * ar;
				r.setWidth(wv);
				r.moveLeft(s.center().x() - wv / 2);
			}
		} else {
			snapResize(r, m_handle);
		}
		r = QRectF(std::round(r.x()), std::round(r.y()), std::max(4.0, std::round(r.width())),
			   std::max(4.0, std::round(r.height())));
		d.elements[(size_t)sel.first()].rect = r;
		m_s->changed();
	}
}

void StudioCanvas::mouseReleaseEvent(QMouseEvent *)
{
	const int was = m_drag;
	m_drag = DNone;
	m_guideX.clear();
	m_guideY.clear();
	if (was == DPan)
		setCursor(m_space ? Qt::OpenHandCursor : Qt::ArrowCursor);
	if ((was == DMove || was == DResize) && m_moved)
		m_s->changed(true);
	update();
	showStatus();
}

void StudioCanvas::mouseDoubleClickEvent(QMouseEvent *ev)
{
	const int hit = hitElement(ev->position());
	if (hit >= 0)
		m_s->editContent(hit);
}

void StudioCanvas::wheelEvent(QWheelEvent *ev)
{
	if (ev->modifiers() & Qt::ControlModifier) {
		const QPointF at = ev->position();
		const QPointF before = toDoc(at);
		const double f = ev->angleDelta().y() > 0 ? 1.15 : 1 / 1.15;
		if (m_zoom <= 0)
			m_zoom = scale();
		m_zoom = std::clamp(m_zoom * f, 0.05, 8.0);
		/* keep the point under the mouse where it is */
		const QPointF after = toW(QRectF(before, QSizeF())).topLeft();
		m_pan += at - after;
		update();
		emit zoomChanged();
		showStatus();
		return;
	}
	if (m_zoom > 0) {
		const QPoint a = ev->angleDelta();
		m_pan += (ev->modifiers() & Qt::ShiftModifier) ? QPointF(a.y() / 2.0, 0)
							       : QPointF(a.x() / 2.0, a.y() / 2.0);
		update();
	}
}

void StudioCanvas::keyPressEvent(QKeyEvent *ev)
{
	TitleDoc &d = m_s->doc();
	const QList<int> &sel = m_s->selection();
	if (ev->key() == Qt::Key_Space && !ev->isAutoRepeat()) {
		m_space = true;
		setCursor(Qt::OpenHandCursor);
		return;
	}
	int dx = 0, dy = 0;
	const int step = (ev->modifiers() & Qt::ShiftModifier) ? 10 : 1;
	switch (ev->key()) {
	case Qt::Key_Left:
		dx = -step;
		break;
	case Qt::Key_Right:
		dx = step;
		break;
	case Qt::Key_Up:
		dy = -step;
		break;
	case Qt::Key_Down:
		dy = step;
		break;
	case Qt::Key_Delete:
	case Qt::Key_Backspace:
		m_s->removeSelected();
		return;
	case Qt::Key_Escape:
		m_s->setSelection({});
		return;
	case Qt::Key_Return:
	case Qt::Key_Enter:
		if (m_s->primary() >= 0)
			m_s->editContent(m_s->primary());
		return;
	default:
		QWidget::keyPressEvent(ev);
		return;
	}
	bool any = false;
	for (int i : sel) {
		if (d.elements[(size_t)i].locked)
			continue;
		d.elements[(size_t)i].rect.translate(dx, dy);
		any = true;
	}
	if (any)
		m_s->changed();
}

void StudioCanvas::keyReleaseEvent(QKeyEvent *ev)
{
	if (ev->key() == Qt::Key_Space && !ev->isAutoRepeat()) {
		m_space = false;
		setCursor(Qt::ArrowCursor);
		return;
	}
	QWidget::keyReleaseEvent(ev);
}

void StudioCanvas::leaveEvent(QEvent *)
{
	if (m_hover >= 0) {
		m_hover = -1;
		update();
	}
}

void StudioCanvas::contextMenuEvent(QContextMenuEvent *ev)
{
	const int hit = hitElement(ev->pos());
	if (hit >= 0 && !m_s->selection().contains(hit))
		m_s->setSelection({hit});
	const bool has = !m_s->selection().isEmpty();
	QMenu m(this);
	if (has) {
		const TitleElement &e = m_s->doc().elements[(size_t)m_s->primary()];
		if (e.type == TitleElement::Type::Text)
			m.addAction("Edit text", [this]() { m_s->editContent(m_s->primary()); });
		else if (e.type == TitleElement::Type::Image)
			m.addAction("Choose image…", [this]() { m_s->editContent(m_s->primary()); });
		m.addSeparator();
		m.addAction("Cut", [this]() {
			m_s->copy();
			m_s->removeSelected();
		});
		m.addAction("Copy", [this]() { m_s->copy(); });
	}
	QAction *paste = m.addAction("Paste", [this]() { m_s->paste(); });
	paste->setEnabled(!g_clipboard.isEmpty());
	if (has) {
		m.addAction(studioIcon("duplicate"), "Duplicate", [this]() { m_s->duplicate(); });
		m.addAction(studioIcon("delete"), "Delete", [this]() { m_s->removeSelected(); });
		m.addSeparator();
		m.addAction(studioIcon("front"), "Bring to front", [this]() { m_s->reorder(0); });
		m.addAction("Bring forward", [this]() { m_s->reorder(1); });
		m.addAction("Send backward", [this]() { m_s->reorder(2); });
		m.addAction(studioIcon("back"), "Send to back", [this]() { m_s->reorder(3); });
		m.addSeparator();
		m.addMenu(m_s->alignMenu(&m));
		m.addSeparator();
		m.addAction(studioIcon("lock"), "Lock / unlock", [this]() { m_s->toggleLock(); });
		m.addAction(studioIcon("eyeOff"), "Hide / show", [this]() { m_s->toggleVisible(); });
	} else {
		m.addSeparator();
		QMenu *ins = m.addMenu("Insert");
		const QPointF at = toDoc(ev->pos());
		ins->addAction(studioIcon("text"), "Text", [this, at]() { m_s->insert(TitleElement::Type::Text, at); });
		ins->addAction(studioIcon("shape"), "Shape",
			       [this, at]() { m_s->insert(TitleElement::Type::Box, at); });
		ins->addAction(studioIcon("image"), "Image…",
			       [this, at]() { m_s->insert(TitleElement::Type::Image, at); });
		ins->addAction(studioIcon("clock"), "Clock",
			       [this, at]() { m_s->insert(TitleElement::Type::Clock, at); });
		ins->addAction(studioIcon("countdown"), "Countdown",
			       [this, at]() { m_s->insert(TitleElement::Type::Countdown, at); });
		ins->addAction(studioIcon("prodclock"), "Production clock",
			       [this, at]() { m_s->insert(TitleElement::Type::Production, at); });
		m.addAction("Select all", [this]() {
			QList<int> all;
			for (int i = 0; i < (int)m_s->doc().elements.size(); i++)
				if (!m_s->doc().elements[(size_t)i].locked)
					all << i;
			m_s->setSelection(all);
		});
	}
	m.exec(ev->globalPos());
}

static QStringList imageFiles(const QMimeData *m)
{
	QStringList out;
	if (!m || !m->hasUrls())
		return out;
	for (const QUrl &u : m->urls()) {
		const QString f = u.toLocalFile();
		if (!f.isEmpty() && !QImageReader::imageFormat(f).isEmpty())
			out << f;
	}
	return out;
}

void StudioCanvas::dragEnterEvent(QDragEnterEvent *ev)
{
	if (!imageFiles(ev->mimeData()).isEmpty())
		ev->acceptProposedAction();
}

void StudioCanvas::dropEvent(QDropEvent *ev)
{
	QPointF at = toDoc(ev->position());
	for (const QString &f : imageFiles(ev->mimeData())) {
		m_s->insertImage(f, at);
		at += QPointF(30, 30);
	}
	ev->acceptProposedAction();
}

void StudioCanvas::editText(int index)
{
	finishTextEdit(true);
	TitleDoc &d = m_s->doc();
	if (index < 0 || index >= (int)d.elements.size() || d.elements[(size_t)index].type != TitleElement::Type::Text)
		return;
	const TitleElement &e = d.elements[(size_t)index];
	m_inlineIdx = index;
	m_inline = new QPlainTextEdit(this);
	m_inline->setPlainText(e.text);
	m_inline->setGeometry(toW(e.rect).toAlignedRect().adjusted(-2, -2, 2, 2));
	/* the app's style sheet wins over setFont, so the font goes in the style sheet */
	m_inline->setStyleSheet(QStringLiteral("QPlainTextEdit{background:rgba(10,12,18,170);color:%1;"
					       "border:2px solid #ff8c00;border-radius:3px;font-family:'%2';"
					       "font-size:%3px;font-weight:%4;font-style:%5;}")
					.arg(e.color.name(), QString(e.font).remove('\''))
					.arg(std::max(8, (int)std::lround(e.size * scale())))
					.arg(e.bold ? 700 : 400)
					.arg(QString(e.italic ? "italic" : "normal")));
	m_inline->setToolTip("Enter for a new line · Ctrl+Enter or click outside to finish · Esc to cancel");
	m_inline->installEventFilter(this);
	m_inline->show();
	m_inline->setFocus();
	m_inline->selectAll();
	showStatus("Typing: Ctrl+Enter or click outside to finish, Esc to cancel");
	update();
}

void StudioCanvas::finishTextEdit(bool keep)
{
	if (!m_inline)
		return;
	QPlainTextEdit *ed = m_inline;
	const int idx = m_inlineIdx;
	m_inline = nullptr;
	m_inlineIdx = -1;
	ed->removeEventFilter(this);
	if (keep && idx >= 0 && idx < (int)m_s->doc().elements.size() &&
	    m_s->doc().elements[(size_t)idx].text != ed->toPlainText()) {
		m_s->doc().elements[(size_t)idx].text = ed->toPlainText();
		m_s->changed(true);
	}
	ed->hide();
	ed->deleteLater();
	update();
	showStatus();
}

bool StudioCanvas::eventFilter(QObject *o, QEvent *e)
{
	if (o == m_inline) {
		if (e->type() == QEvent::KeyPress) {
			auto *k = static_cast<QKeyEvent *>(e);
			if (k->key() == Qt::Key_Escape) {
				finishTextEdit(false);
				setFocus();
				return true;
			}
			if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) &&
			    (k->modifiers() & Qt::ControlModifier)) {
				finishTextEdit(true);
				setFocus();
				return true;
			}
		} else if (e->type() == QEvent::FocusOut) {
			QTimer::singleShot(0, this, [this]() { finishTextEdit(true); });
		}
	}
	return QWidget::eventFilter(o, e);
}

/* ------------------------------------------------------------------ the window */

void TitleStudio::open(const QString &inputKey, QWidget *parent)
{
	if (auto ed = g_studios.value(inputKey)) {
		ed->show();
		ed->raise();
		ed->activateWindow();
		return;
	}
	auto *ed = new TitleStudio(inputKey, parent);
	g_studios.insert(inputKey, ed);
	ed->show();
}

TitleStudio::TitleStudio(const QString &inputKey, QWidget *parent) : QDialog(parent), m_key(inputKey)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowFlag(Qt::WindowMaximizeButtonHint);
	setWindowFlag(Qt::WindowContextHelpButtonHint, false);
	Input *in = ENGINE->inputByKey(inputKey);
	setWindowTitle(QStringLiteral("Title Studio - %1").arg(in ? in->title : inputKey));
	m_doc = TitleSource::doc(source());
	m_lastApplied = m_lastCommitted = m_doc.toJson();

	m_applyTimer.setSingleShot(true);
	m_applyTimer.setInterval(40);
	connect(&m_applyTimer, &QTimer::timeout, this, &TitleStudio::apply);
	m_commitTimer.setSingleShot(true);
	m_commitTimer.setInterval(600);
	connect(&m_commitTimer, &QTimer::timeout, this, &TitleStudio::commit);
	m_clockTimer.setInterval(500);
	connect(&m_clockTimer, &QTimer::timeout, this, &TitleStudio::pollLive);

	build();
	rebuildLayers();
	loadInspector();
	refreshLiveBadge();
	connect(ENGINE, &OpenMixEngine::tallyChanged, this, &TitleStudio::refreshLiveBadge);
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, &TitleStudio::pollLive);
	m_clockTimer.start();
	resize(1500, 860);
}

TitleStudio::~TitleStudio()
{
	g_studios.remove(m_key);
}

obs_source *TitleStudio::source() const
{
	Input *in = ENGINE->inputByKey(m_key);
	return in ? in->source : nullptr;
}

bool TitleStudio::isLive() const
{
	return ENGINE->tallyOf(m_key) == Tally::Program || ENGINE->isOnOverlay(m_key);
}

void TitleStudio::refreshLiveBadge()
{
	if (!m_live)
		return;
	m_live->setVisible(isLive());
}

QString TitleStudio::liveText(int index, QColor *color) const
{
	const TitleElement &e = m_doc.elements[(size_t)index];
	if (e.type == TitleElement::Type::Countdown) {
		if (color)
			*color = e.color;
		/* the running countdown, as on air */
		const QString t = TitleSource::textNow(source(), index);
		return t.isEmpty() ? TitleRender::textNow(e, (qint64)e.countdownSec * 1000) : t;
	}
	return TitleRender::textNow(e, (qint64)e.countdownSec * 1000, color);
}

void TitleStudio::setSelection(const QList<int> &sel)
{
	QList<int> clean;
	for (int i : sel)
		if (i >= 0 && i < (int)m_doc.elements.size() && !clean.contains(i))
			clean << i;
	if (clean == m_sel)
		return;
	m_sel = clean;
	/* the layers list follows */
	m_loading = true;
	m_layers->clearSelection();
	const int n = (int)m_doc.elements.size();
	for (int i : m_sel)
		if (QTreeWidgetItem *it = m_layers->topLevelItem(n - 1 - i))
			it->setSelected(true);
	if (primary() >= 0)
		m_layers->setCurrentItem(m_layers->topLevelItem(n - 1 - primary()), 2, QItemSelectionModel::NoUpdate);
	m_loading = false;
	for (QAction *a : m_needSel)
		a->setEnabled(!m_sel.isEmpty());
	for (QAction *a : m_needMulti)
		a->setEnabled(!m_sel.isEmpty());
	for (QAction *a : m_needThree)
		a->setEnabled(m_sel.size() >= 3);
	loadInspector();
	m_canvas->docChanged();
}

void TitleStudio::changed(bool commitNow)
{
	m_canvas->docChanged();
	m_applyTimer.start();
	if (commitNow) {
		commit();
		loadInspector(); /* a finished change (typing on the canvas, align, ...) */
	} else {
		m_commitTimer.start();
	}
	/* the inspector shows the new position / size while dragging */
	if (primary() >= 0 && !m_loading) {
		m_loading = true;
		const QRectF r = m_doc.elements[(size_t)primary()].rect;
		m_x->setValue((int)std::lround(r.x()));
		m_y->setValue((int)std::lround(r.y()));
		m_w->setValue((int)std::lround(r.width()));
		m_h->setValue((int)std::lround(r.height()));
		m_loading = false;
	}
}

void TitleStudio::commit()
{
	m_commitTimer.stop();
	const QString now = m_doc.toJson();
	if (now == m_lastCommitted)
		return;
	m_undo.push_back(m_lastCommitted);
	if (m_undo.size() > 200)
		m_undo.erase(m_undo.begin());
	m_redo.clear();
	m_lastCommitted = now;
	m_undoAct->setEnabled(true);
	m_redoAct->setEnabled(false);
}

void TitleStudio::undo()
{
	commit();
	if (m_undo.empty())
		return;
	m_redo.push_back(m_lastCommitted);
	m_lastCommitted = m_undo.back();
	m_undo.pop_back();
	m_doc = TitleDoc::fromJson(m_lastCommitted);
	m_undoAct->setEnabled(!m_undo.empty());
	m_redoAct->setEnabled(true);
	const QList<int> keep = m_sel;
	m_sel.clear();
	rebuildLayers();
	setSelection(keep);
	loadInspector();
	m_canvas->docChanged();
	m_applyTimer.start();
}

void TitleStudio::redo()
{
	commit();
	if (m_redo.empty())
		return;
	m_undo.push_back(m_lastCommitted);
	m_lastCommitted = m_redo.back();
	m_redo.pop_back();
	m_doc = TitleDoc::fromJson(m_lastCommitted);
	m_undoAct->setEnabled(true);
	m_redoAct->setEnabled(!m_redo.empty());
	const QList<int> keep = m_sel;
	m_sel.clear();
	rebuildLayers();
	setSelection(keep);
	loadInspector();
	m_canvas->docChanged();
	m_applyTimer.start();
}

void TitleStudio::apply()
{
	TitleSource::setDoc(source(), m_doc);
	m_lastApplied = TitleSource::doc(source()).toJson();
}

void TitleStudio::pollLive()
{
	/* the input was removed, or replaced by something that is not a title */
	obs_source_t *src = source();
	if (!src || !TitleSource::isTitle(src)) {
		m_clockTimer.stop();
		close();
		return;
	}
	/* changed from outside (API, Companion, data sources): show it */
	if (!m_applyTimer.isActive() && !m_commitTimer.isActive() && !QApplication::mouseButtons()) {
		const QString live = TitleSource::doc(source()).toJson();
		if (live != m_lastApplied) {
			m_lastApplied = live;
			m_doc = TitleDoc::fromJson(live);
			m_lastCommitted = live;
			const QList<int> keep = m_sel;
			m_sel.clear();
			rebuildLayers();
			setSelection(keep);
			loadInspector();
			m_canvas->docChanged();
			return;
		}
	}
	for (const auto &e : m_doc.elements)
		if (e.isLive() && e.visible) {
			m_canvas->update();
			break;
		}
}

/* ------------------------------------------------------------------ editing */

void TitleStudio::edit(const std::function<void(TitleElement &)> &fn, bool allSelected)
{
	if (m_loading || m_sel.isEmpty())
		return;
	if (allSelected) {
		for (int i : m_sel)
			fn(m_doc.elements[(size_t)i]);
	} else {
		fn(m_doc.elements[(size_t)primary()]);
	}
	changed();
}

void TitleStudio::copy()
{
	if (m_sel.isEmpty())
		return;
	TitleDoc d;
	d.width = m_doc.width;
	d.height = m_doc.height;
	QList<int> order = m_sel;
	std::sort(order.begin(), order.end());
	for (int i : order)
		d.elements.push_back(m_doc.elements[(size_t)i]);
	g_clipboard = d.toJson();
}

static QString freeName(const TitleDoc &d, const QString &base)
{
	auto taken = [&](const QString &n) {
		for (const auto &e : d.elements)
			if (e.name.compare(n, Qt::CaseInsensitive) == 0)
				return true;
		return false;
	};
	if (!base.isEmpty() && !taken(base))
		return base;
	QString stem = base;
	while (!stem.isEmpty() && stem.back().isDigit())
		stem.chop(1);
	if (stem.isEmpty())
		stem = "Element";
	for (int n = 2;; n++)
		if (!taken(stem + QString::number(n)))
			return stem + QString::number(n);
}

void TitleStudio::paste()
{
	if (g_clipboard.isEmpty())
		return;
	TitleDoc d = TitleDoc::fromJson(g_clipboard);
	QList<int> added;
	for (TitleElement e : d.elements) {
		e.name = freeName(m_doc, e.name);
		e.rect.translate(20, 20);
		e.locked = false;
		m_doc.elements.push_back(e);
		added << (int)m_doc.elements.size() - 1;
	}
	g_clipboard = d.toJson(); /* the next paste lands further on */
	{
		TitleDoc next = d;
		for (auto &e : next.elements)
			e.rect.translate(20, 20);
		g_clipboard = next.toJson();
	}
	rebuildLayers();
	m_sel.clear();
	setSelection(added);
	changed(true);
}

void TitleStudio::duplicate()
{
	const QString keep = g_clipboard;
	copy();
	paste();
	g_clipboard = keep;
}

void TitleStudio::removeSelected()
{
	if (m_sel.isEmpty())
		return;
	QList<int> order = m_sel;
	std::sort(order.begin(), order.end(), std::greater<int>());
	for (int i : order)
		m_doc.elements.erase(m_doc.elements.begin() + i);
	m_sel.clear();
	rebuildLayers();
	setSelection({});
	changed(true);
}

void TitleStudio::reorder(int mode)
{
	if (m_sel.isEmpty())
		return;
	std::vector<TitleElement> &els = m_doc.elements;
	const int n = (int)els.size();
	std::vector<bool> picked((size_t)n, false);
	for (int i : m_sel)
		picked[(size_t)i] = true;
	std::vector<int> order((size_t)n);
	for (int i = 0; i < n; i++)
		order[(size_t)i] = i;
	if (mode == 0 || mode == 3) {
		std::stable_partition(order.begin(), order.end(),
				      [&](int i) { return mode == 0 ? !picked[(size_t)i] : picked[(size_t)i]; });
	} else if (mode == 1) {
		for (int i = n - 2; i >= 0; i--)
			if (picked[(size_t)order[(size_t)i]] && !picked[(size_t)order[(size_t)i + 1]])
				std::swap(order[(size_t)i], order[(size_t)i + 1]);
	} else {
		for (int i = 1; i < n; i++)
			if (picked[(size_t)order[(size_t)i]] && !picked[(size_t)order[(size_t)i - 1]])
				std::swap(order[(size_t)i], order[(size_t)i - 1]);
	}
	std::vector<TitleElement> next;
	QList<int> sel;
	const int prim = primary();
	int newPrim = -1;
	for (int k = 0; k < n; k++) {
		next.push_back(els[(size_t)order[(size_t)k]]);
		if (picked[(size_t)order[(size_t)k]]) {
			if (order[(size_t)k] == prim)
				newPrim = k;
			else
				sel << k;
		}
	}
	if (newPrim >= 0)
		sel << newPrim;
	els = std::move(next);
	m_sel.clear();
	rebuildLayers();
	setSelection(sel);
	changed(true);
}

void TitleStudio::align(int mode)
{
	if (m_sel.isEmpty())
		return;
	/* one element: to the title; several: to each other */
	QRectF ref = QRectF(0, 0, m_doc.width, m_doc.height);
	if (m_sel.size() > 1) {
		ref = QRectF();
		for (int i : m_sel)
			ref = ref.isNull() ? m_doc.elements[(size_t)i].rect
					   : ref.united(m_doc.elements[(size_t)i].rect);
	}
	for (int i : m_sel) {
		TitleElement &e = m_doc.elements[(size_t)i];
		if (e.locked)
			continue;
		QRectF &r = e.rect;
		switch (mode) {
		case 0:
			r.moveLeft(ref.left());
			break;
		case 1:
			r.moveLeft(std::round(ref.center().x() - r.width() / 2));
			break;
		case 2:
			r.moveRight(ref.right());
			break;
		case 3:
			r.moveTop(ref.top());
			break;
		case 4:
			r.moveTop(std::round(ref.center().y() - r.height() / 2));
			break;
		default:
			r.moveBottom(ref.bottom());
			break;
		}
	}
	changed(true);
}

void TitleStudio::distribute(bool horizontal)
{
	if (m_sel.size() < 3)
		return;
	QList<int> order = m_sel;
	std::sort(order.begin(), order.end(), [&](int a, int b) {
		const QRectF ra = m_doc.elements[(size_t)a].rect, rb = m_doc.elements[(size_t)b].rect;
		return horizontal ? ra.center().x() < rb.center().x() : ra.center().y() < rb.center().y();
	});
	/* equal gaps between them */
	double total = 0;
	for (int i : order)
		total += horizontal ? m_doc.elements[(size_t)i].rect.width() : m_doc.elements[(size_t)i].rect.height();
	const QRectF first = m_doc.elements[(size_t)order.first()].rect,
		     last = m_doc.elements[(size_t)order.last()].rect;
	const double span = horizontal ? last.right() - first.left() : last.bottom() - first.top();
	const double gap = (span - total) / (double)(order.size() - 1);
	double pos = horizontal ? first.left() : first.top();
	for (int i : order) {
		QRectF &r = m_doc.elements[(size_t)i].rect;
		if (horizontal) {
			r.moveLeft(std::round(pos));
			pos += r.width() + gap;
		} else {
			r.moveTop(std::round(pos));
			pos += r.height() + gap;
		}
	}
	changed(true);
}

QMenu *TitleStudio::alignMenu(QWidget *parent)
{
	auto *m = new QMenu(m_sel.size() > 1 ? "Align to each other" : "Align to the title", parent);
	const char *names[6] = {"Left", "Centre", "Right", "Top", "Middle", "Bottom"};
	const char *icons[6] = {"alignL", "alignC", "alignR", "alignT", "alignM", "alignB"};
	for (int i = 0; i < 6; i++) {
		m->addAction(studioIcon(icons[i]), names[i], this, [this, i]() { align(i); });
		if (i == 2)
			m->addSeparator();
	}
	m->addSeparator();
	QAction *h = m->addAction(studioIcon("distH"), "Space evenly across", this, [this]() { distribute(true); });
	QAction *v = m->addAction(studioIcon("distV"), "Space evenly down", this, [this]() { distribute(false); });
	h->setEnabled(m_sel.size() >= 3);
	v->setEnabled(m_sel.size() >= 3);
	return m;
}

void TitleStudio::insert(TitleElement::Type type, const QPointF &atIn)
{
	if (type == TitleElement::Type::Image) {
		const QString f = QFileDialog::getOpenFileName(this, "Insert image", {},
							       "Images (*.png *.jpg *.jpeg *.gif *.bmp *.webp *.svg)");
		if (!f.isEmpty())
			insertImage(f, atIn.x() < 0 ? m_canvas->viewCentreDoc() : atIn);
		return;
	}
	const QPointF at = atIn.x() < 0 ? m_canvas->viewCentreDoc() : atIn;
	const double k = m_doc.width / 1920.0;
	TitleElement e;
	e.type = type;
	e.name = freeName(m_doc, typeName(type).remove(' ') + "1");
	QSizeF sz(700 * k, 110 * k);
	e.size = (int)std::lround(72 * k);
	switch (type) {
	case TitleElement::Type::Text:
		e.text = "Your text";
		e.bold = true;
		break;
	case TitleElement::Type::Box:
		sz = QSizeF(600 * k, 140 * k);
		e.fill = QColor(15, 18, 26, 225);
		e.radius = (int)std::lround(10 * k);
		break;
	case TitleElement::Type::Clock:
		sz = QSizeF(360 * k, 110 * k);
		e.text = "HH:mm:ss";
		e.bold = true;
		e.align = 1;
		break;
	case TitleElement::Type::Countdown:
		sz = QSizeF(360 * k, 140 * k);
		e.text = "mm:ss";
		e.bold = true;
		e.align = 1;
		e.countdownSec = 300;
		e.size = (int)std::lround(100 * k);
		break;
	case TitleElement::Type::Production:
		sz = QSizeF(420 * k, 130 * k);
		e.item = "segment";
		e.bold = true;
		e.align = 1;
		e.size = (int)std::lround(96 * k);
		break;
	default:
		break;
	}
	e.rect = QRectF(std::round(at.x() - sz.width() / 2), std::round(at.y() - sz.height() / 2),
			std::round(sz.width()), std::round(sz.height()));
	m_doc.elements.push_back(e);
	rebuildLayers();
	m_sel.clear();
	setSelection({(int)m_doc.elements.size() - 1});
	changed(true);
	if (type == TitleElement::Type::Text)
		m_canvas->editText((int)m_doc.elements.size() - 1);
}

void TitleStudio::insertImage(const QString &file, const QPointF &at)
{
	QImageReader r(file);
	QSize s = r.size();
	if (!s.isValid() || s.isEmpty())
		s = QSize(400, 300);
	/* as big as it is, but at most 40 % of the title's width */
	double w = s.width(), h = s.height();
	const double maxW = m_doc.width * 0.4;
	if (w > maxW) {
		h *= maxW / w;
		w = maxW;
	}
	TitleElement e;
	e.type = TitleElement::Type::Image;
	e.name = freeName(m_doc, QFileInfo(file).completeBaseName().remove(' ').left(24));
	e.image = file;
	e.rect = QRectF(std::round(at.x() - w / 2), std::round(at.y() - h / 2), std::round(w), std::round(h));
	m_doc.elements.push_back(e);
	rebuildLayers();
	m_sel.clear();
	setSelection({(int)m_doc.elements.size() - 1});
	changed(true);
}

void TitleStudio::toggleLock()
{
	if (m_sel.isEmpty())
		return;
	const bool lock = !m_doc.elements[(size_t)primary()].locked;
	for (int i : m_sel)
		m_doc.elements[(size_t)i].locked = lock;
	rebuildLayers();
	changed(true);
}

void TitleStudio::toggleVisible()
{
	if (m_sel.isEmpty())
		return;
	const bool vis = !m_doc.elements[(size_t)primary()].visible;
	for (int i : m_sel)
		m_doc.elements[(size_t)i].visible = vis;
	rebuildLayers();
	changed(true);
}

void TitleStudio::editContent(int index)
{
	if (index < 0 || index >= (int)m_doc.elements.size())
		return;
	if (!m_sel.contains(index) || m_sel.size() > 1)
		setSelection({index});
	TitleElement &e = m_doc.elements[(size_t)index];
	switch (e.type) {
	case TitleElement::Type::Text:
		m_canvas->editText(index);
		break;
	case TitleElement::Type::Image: {
		const QString f = QFileDialog::getOpenFileName(this, "Choose image", QFileInfo(e.image).absolutePath(),
							       "Images (*.png *.jpg *.jpeg *.gif *.bmp *.webp *.svg)");
		if (!f.isEmpty()) {
			e.image = f;
			loadInspector();
			changed(true);
		}
		break;
	}
	case TitleElement::Type::Box:
		m_fill->showMenu();
		break;
	default:
		if (m_format)
			m_format->setFocus();
		break;
	}
}

void TitleStudio::playAnimation(bool in)
{
	if (isLive() && QMessageBox::question(this, "Title Studio",
					      QStringLiteral("This title is on air. Play its %1 animation on air?")
						      .arg(in ? "in" : "out")) != QMessageBox::Yes)
		return;
	apply();
	TitleSource::beginAnimation(source(), in);
}

/* ------------------------------------------------------------------ building */

static QWidget *section(const QString &title, QWidget *body, QWidget *parent)
{
	auto *w = new QWidget(parent);
	auto *v = new QVBoxLayout(w);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(0);
	auto *head = new QToolButton(w);
	head->setText(QString(title).replace("&", "&&"));
	head->setCheckable(true);
	head->setChecked(true);
	head->setArrowType(Qt::DownArrow);
	head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	head->setObjectName("secHead");
	head->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	QObject::connect(head, &QToolButton::toggled, body, [head, body](bool on) {
		body->setVisible(on);
		head->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
	});
	body->setObjectName("secBody");
	v->addWidget(head);
	v->addWidget(body);
	return w;
}

static QToolButton *toolBtn(const QString &icon, const QString &tip, QWidget *parent, bool checkable = false)
{
	auto *b = new QToolButton(parent);
	b->setIcon(studioIcon(icon));
	b->setIconSize(QSize(18, 18));
	b->setToolTip(tip);
	b->setCheckable(checkable);
	b->setAutoRaise(true);
	return b;
}

QWidget *TitleStudio::buildToolbar()
{
	auto *tb = new QToolBar(this);
	tb->setIconSize(QSize(20, 20));
	tb->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
	tb->setObjectName("studioBar");
	auto add = [&](const QString &icon, const QString &text, const QString &tip, std::function<void()> fn) {
		QAction *a = tb->addAction(studioIcon(icon), text);
		a->setToolTip(tip);
		connect(a, &QAction::triggered, this, fn);
		return a;
	};
	add("text", "Text", "Add text (then type on it)", [this]() { insert(TitleElement::Type::Text); });
	add("shape", "Shape", "Add a shape: a box, bar or pill (round its corners in Fill & border)",
	    [this]() { insert(TitleElement::Type::Box); });
	add("image", "Image", "Add a picture or logo (or drop image files on the title)",
	    [this]() { insert(TitleElement::Type::Image); });
	add("clock", "Clock", "Add the time of day", [this]() { insert(TitleElement::Type::Clock); });
	add("countdown", "Countdown", "Add a countdown (start it from here, the input's menu or the API)",
	    [this]() { insert(TitleElement::Type::Countdown); });
	add("prodclock", "Show clock", "Add a part of the production clock: show timer, segment, time to the target…",
	    [this]() { insert(TitleElement::Type::Production); });
	tb->addSeparator();
	m_undoAct = add("undo", "Undo", "Undo (Ctrl+Z)", [this]() { undo(); });
	m_redoAct = add("redo", "Redo", "Redo (Ctrl+Shift+Z)", [this]() { redo(); });
	m_undoAct->setEnabled(false);
	m_redoAct->setEnabled(false);
	tb->addSeparator();
	const char *names[6] = {"Align left", "Align centres", "Align right",
				"Align tops", "Align middles", "Align bottoms"};
	const char *icons[6] = {"alignL", "alignC", "alignR", "alignT", "alignM", "alignB"};
	for (int i = 0; i < 6; i++) {
		QAction *a = add(icons[i], QString(),
				 QStringLiteral("%1 (one element: to the title; several: to each other)").arg(names[i]),
				 [this, i]() { align(i); });
		m_needSel << a;
	}
	m_needThree << add("distH", QString(), "Space evenly across (3 or more)", [this]() { distribute(true); });
	m_needThree << add("distV", QString(), "Space evenly down (3 or more)", [this]() { distribute(false); });
	tb->addSeparator();
	m_needSel << add("front", "Front", "Bring to front", [this]() { reorder(0); });
	m_needSel << add("back", "Back", "Send to back", [this]() { reorder(3); });
	m_needSel << add("duplicate", "Duplicate", "Duplicate (Ctrl+D)", [this]() { duplicate(); });
	m_needSel << add("delete", "Delete", "Delete (Del)", [this]() { removeSelected(); });
	tb->addSeparator();
	add("templates", "Templates", "Start from a template, or add one to this title", [this]() { showTemplates(); });
	add("playIn", "Play in", "Play the in animations on the input", [this]() { playAnimation(true); });
	add("playOut", "Play out", "Play the out animations on the input", [this]() { playAnimation(false); });

	auto *spacer = new QWidget(tb);
	spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	tb->addWidget(spacer);

	auto *more = new QToolButton(tb);
	more->setIcon(studioIcon("more"));
	more->setText("File");
	more->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
	more->setPopupMode(QToolButton::InstantPopup);
	auto *mm = new QMenu(more);
	mm->addAction("Open a design…", this, [this]() {
		const QString f = QFileDialog::getOpenFileName(this, "Open title design", {},
							       "Tallyfox title (*.tftitle *.json)");
		if (f.isEmpty())
			return;
		QFile file(f);
		if (!file.open(QIODevice::ReadOnly))
			return;
		TitleDoc d = TitleDoc::fromJson(QString::fromUtf8(file.readAll()));
		/* keep this input's size: the design is scaled to it */
		const double sx = (double)m_doc.width / d.width, sy = (double)m_doc.height / d.height;
		for (auto &e : d.elements) {
			e.rect = QRectF(e.rect.x() * sx, e.rect.y() * sy, e.rect.width() * sx, e.rect.height() * sy);
			e.size = std::max(4, (int)(e.size * std::min(sx, sy)));
		}
		d.width = m_doc.width;
		d.height = m_doc.height;
		m_doc = d;
		m_sel.clear();
		rebuildLayers();
		setSelection({});
		changed(true);
	});
	mm->addAction("Save the design as…", this, [this]() {
		QString f = QFileDialog::getSaveFileName(this, "Save title design", "title.tftitle",
							 "Tallyfox title (*.tftitle)");
		if (f.isEmpty())
			return;
		if (!f.endsWith(".tftitle"))
			f += ".tftitle";
		QFile file(f);
		if (file.open(QIODevice::WriteOnly))
			file.write(m_doc.toJson().toUtf8());
	});
	more->setMenu(mm);
	tb->addWidget(more);
	return tb;
}

QWidget *TitleStudio::buildInspector()
{
	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto *panel = new QWidget(scroll);
	panel->setObjectName("inspector");
	scroll->setWidget(panel);
	auto *v = new QVBoxLayout(panel);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(2);

	m_inspTitle = new QLabel(panel);
	m_inspTitle->setObjectName("inspTitle");
	v->addWidget(m_inspTitle);

	/* nothing selected */
	m_empty = new QWidget(panel);
	{
		auto *l = new QVBoxLayout(m_empty);
		l->setContentsMargins(14, 8, 14, 8);
		auto *t = new QLabel(
			"<b>Getting started</b><br><br>"
			"• <b>Add</b> text, shapes, images and clocks from the toolbar, or drop image files on "
			"the title.<br>"
			"• <b>Click</b> to select, <b>drag</b> to move, pull the <b>handles</b> to resize. "
			"Pink guides show when edges and centres line up.<br>"
			"• <b>Double-click</b> text to type on it.<br>"
			"• <b>Shift</b>-click or drag a box around several to pick them together; then align them "
			"from the toolbar.<br>"
			"• <b>Arrow keys</b> nudge (Shift: 10 px). <b>Ctrl+Z</b> undoes.<br><br>"
			"Names matter: the API, Companion and data sources change a title by its element names "
			"(SetText SelectedName=Headline).",
			m_empty);
		t->setWordWrap(true);
		t->setTextFormat(Qt::RichText);
		l->addWidget(t);
		auto *tpl = new QPushButton("Browse templates…", m_empty);
		connect(tpl, &QPushButton::clicked, this, [this]() { showTemplates(); });
		l->addWidget(tpl);
		l->addStretch(1);
	}
	v->addWidget(m_empty);

	auto form = [](QWidget *body) {
		auto *f = new QFormLayout(body);
		f->setContentsMargins(14, 8, 14, 12);
		f->setHorizontalSpacing(10);
		f->setVerticalSpacing(8);
		f->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
		return f;
	};
	auto rowW = [](QWidget *parent) {
		auto *w = new QWidget(parent);
		auto *h = new QHBoxLayout(w);
		h->setContentsMargins(0, 0, 0, 0);
		h->setSpacing(6);
		return std::make_pair(w, h);
	};
	auto spin = [](QWidget *p, int lo, int hi, const QString &suffix) {
		auto *s = new QSpinBox(p);
		s->setRange(lo, hi);
		s->setSuffix(suffix);
		s->setKeyboardTracking(false);
		return s;
	};

	/* ---- content */
	auto *cBody = new QWidget(panel);
	auto *cf = form(cBody);
	m_name = new QLineEdit(cBody);
	m_name->setToolTip("The name the API, Companion and data sources use: SetText SelectedName=Name");
	cf->addRow("Name", m_name);
	connect(m_name, &QLineEdit::editingFinished, this, [this]() {
		if (m_loading || primary() < 0)
			return;
		const QString n = m_name->text().trimmed();
		if (n.isEmpty() || n == m_doc.elements[(size_t)primary()].name)
			return;
		m_doc.elements[(size_t)primary()].name = n;
		rebuildLayers();
		changed(true);
	});
	m_text = new QPlainTextEdit(cBody);
	m_text->setMaximumHeight(84);
	m_text->setPlaceholderText("The text shown");
	m_textRow = m_text;
	cf->addRow("Text", m_text);
	connect(m_text, &QPlainTextEdit::textChanged, this, [this]() {
		const QString t = m_text->toPlainText();
		edit([t](TitleElement &e) { e.text = t; }, false);
	});
	m_format = new QComboBox(cBody);
	m_format->setEditable(true);
	m_format->setInsertPolicy(QComboBox::NoInsert);
	m_format->setToolTip("How it is written: HH hours (24 h), h hours (12 h), mm minutes, ss seconds, AP am/pm, "
			     "dddd day, d MMMM date…");
	m_formatRow = m_format;
	cf->addRow("Format", m_format);
	connect(m_format, &QComboBox::currentTextChanged, this, [this](const QString &t) {
		if (m_loading)
			return;
		/* the list shows "HH:mm:ss  (14:05:09)": keep the format part */
		const QString f = t.section("  (", 0, 0).trimmed();
		edit([f](TitleElement &e) {
			if (e.isLive())
				e.text = f;
		});
	});
	{
		auto [w, h] = rowW(cBody);
		m_cdLength = new QTimeEdit(w);
		m_cdLength->setDisplayFormat("HH:mm:ss");
		m_cdLength->setToolTip("Counting down, it starts here. Counting up, it stops here.");
		auto *st = new QPushButton("Start", w);
		auto *pa = new QPushButton("Pause", w);
		auto *re = new QPushButton("Reset", w);
		h->addWidget(m_cdLength);
		h->addWidget(st);
		h->addWidget(pa);
		h->addWidget(re);
		m_cdUp = new QCheckBox("Count up", w);
		m_cdUp->setToolTip("Count up from 0:00 to the length, like a race clock, instead of down to zero");
		h->addWidget(m_cdUp);
		connect(m_cdUp, &QCheckBox::toggled, this, [this](bool on) {
			edit([on](TitleElement &e) {
				if (e.type == TitleElement::Type::Countdown)
					e.countUp = on;
			});
		});
		connect(m_cdLength, &QTimeEdit::timeChanged, this, [this](const QTime &t) {
			const int s = QTime(0, 0).secsTo(t);
			edit([s](TitleElement &e) {
				if (e.type == TitleElement::Type::Countdown)
					e.countdownSec = s;
			});
		});
		connect(st, &QPushButton::clicked, this,
			[this]() { TitleSource::countdown(source(), primary(), TitleSource::Countdown::Start); });
		connect(pa, &QPushButton::clicked, this,
			[this]() { TitleSource::countdown(source(), primary(), TitleSource::Countdown::Pause); });
		connect(re, &QPushButton::clicked, this,
			[this]() { TitleSource::countdown(source(), primary(), TitleSource::Countdown::Stop); });
		m_cdRow = w;
		cf->addRow("Length", w);
	}
	{
		auto [w, h] = rowW(cBody);
		m_prodItem = new QComboBox(w);
		for (const QString &id : ProductionClock::itemIds())
			m_prodItem->addItem(studioIcon("prodclock"), ProductionClock::itemName(id), id);
		m_phaseColors = new QCheckBox("Amber / red near and past zero", w);
		auto *v2 = new QVBoxLayout();
		v2->setSpacing(4);
		v2->addWidget(m_prodItem);
		v2->addWidget(m_phaseColors);
		h->addLayout(v2);
		connect(m_prodItem, &QComboBox::currentIndexChanged, this, [this]() {
			const QString id = m_prodItem->currentData().toString();
			edit([id](TitleElement &e) {
				if (e.type == TitleElement::Type::Production)
					e.item = id;
			});
		});
		connect(m_phaseColors, &QCheckBox::toggled, this,
			[this](bool on) { edit([on](TitleElement &e) { e.phaseColors = on; }); });
		m_prodRow = w;
		cf->addRow("Shows", w);
	}
	{
		auto [w, h] = rowW(cBody);
		m_image = new QLineEdit(w);
		m_image->setPlaceholderText("Picture file");
		auto *br = new QPushButton("Choose…", w);
		h->addWidget(m_image, 1);
		h->addWidget(br);
		connect(m_image, &QLineEdit::editingFinished, this, [this]() {
			const QString f = m_image->text().trimmed();
			edit([f](TitleElement &e) { e.image = f; }, false);
		});
		connect(br, &QPushButton::clicked, this, [this]() { editContent(primary()); });
		m_imageRow = w;
		cf->addRow("Image", w);
	}
	m_bound = new QLabel(cBody);
	m_bound->setWordWrap(true);
	m_bound->setStyleSheet("color:#ffb020;");
	cf->addRow(m_bound);
	m_secContent = section("Content", cBody, panel);
	v->addWidget(m_secContent);

	/* ---- text style */
	auto *tBody = new QWidget(panel);
	auto *tf = form(tBody);
	m_font = new QFontComboBox(tBody);
	tf->addRow("Font", m_font);
	connect(m_font, &QFontComboBox::currentFontChanged, this, [this](const QFont &f) {
		const QString fam = f.family();
		edit([fam](TitleElement &e) { e.font = fam; });
	});
	{
		auto [w, h] = rowW(tBody);
		m_size = spin(w, 4, 1000, " px");
		m_bold = toolBtn("text", "Bold", w, true);
		m_bold->setIcon(QIcon());
		m_bold->setText("B");
		m_bold->setStyleSheet("font-weight:800;min-width:26px;");
		m_italic = toolBtn("text", "Italic", w, true);
		m_italic->setIcon(QIcon());
		m_italic->setText("I");
		m_italic->setStyleSheet("font-style:italic;font-family:serif;min-width:26px;");
		h->addWidget(m_size);
		h->addWidget(m_bold);
		h->addWidget(m_italic);
		h->addStretch(1);
		tf->addRow("Size", w);
		connect(m_size, &QSpinBox::valueChanged, this,
			[this](int v2) { edit([v2](TitleElement &e) { e.size = v2; }); });
		connect(m_bold, &QToolButton::toggled, this,
			[this](bool on) { edit([on](TitleElement &e) { e.bold = on; }); });
		connect(m_italic, &QToolButton::toggled, this,
			[this](bool on) { edit([on](TitleElement &e) { e.italic = on; }); });
	}
	m_color = new ColorSwatchButton(false, tBody);
	tf->addRow("Colour", m_color);
	connect(m_color, &ColorSwatchButton::colorPicked, this,
		[this](const QColor &c) { edit([c](TitleElement &e) { e.color = c; }); });
	{
		auto [w, h] = rowW(tBody);
		const char *hi[3] = {"txtL", "txtC", "txtR"}, *ht[3] = {"Left", "Centre", "Right"};
		const char *vi[3] = {"vTop", "vMid", "vBottom"}, *vt[3] = {"Top", "Middle", "Bottom"};
		for (int i = 0; i < 3; i++) {
			m_align[i] = toolBtn(hi[i], QStringLiteral("Align %1").arg(ht[i]).toLower(), w, true);
			h->addWidget(m_align[i]);
			connect(m_align[i], &QToolButton::clicked, this, [this, i]() {
				for (int k = 0; k < 3; k++)
					m_align[k]->setChecked(k == i);
				edit([i](TitleElement &e) { e.align = i; });
			});
		}
		h->addSpacing(10);
		for (int i = 0; i < 3; i++) {
			m_valign[i] = toolBtn(vi[i], QStringLiteral("%1 of the box").arg(vt[i]), w, true);
			h->addWidget(m_valign[i]);
			connect(m_valign[i], &QToolButton::clicked, this, [this, i]() {
				for (int k = 0; k < 3; k++)
					m_valign[k]->setChecked(k == i);
				edit([i](TitleElement &e) { e.valign = i; });
			});
		}
		h->addStretch(1);
		tf->addRow("Align", w);
	}
	m_shrink = new QCheckBox("Shrink long text to fit its box", tBody);
	tf->addRow("", m_shrink);
	connect(m_shrink, &QCheckBox::toggled, this,
		[this](bool on) { edit([on](TitleElement &e) { e.shrink = on; }); });
	m_scroll = spin(tBody, 0, 3000, " px/s");
	m_scroll->setSpecialValueText("Still");
	m_scroll->setSingleStep(20);
	m_scroll->setToolTip("A ticker: the text scrolls from right to left at this speed");
	m_tickerRow = m_scroll;
	tf->addRow("Ticker", m_scroll);
	connect(m_scroll, &QSpinBox::valueChanged, this,
		[this](int v2) { edit([v2](TitleElement &e) { e.scrollSpeed = v2; }); });
	m_secText = section("Text", tBody, panel);
	v->addWidget(m_secText);

	/* ---- fill & border */
	auto *fBody = new QWidget(panel);
	auto *ff = form(fBody);
	m_fill = new ColorSwatchButton(true, fBody);
	ff->addRow("Fill", m_fill);
	connect(m_fill, &ColorSwatchButton::colorPicked, this,
		[this](const QColor &c) { edit([c](TitleElement &e) { e.fill = c; }); });
	m_radius = spin(fBody, 0, 1000, " px");
	ff->addRow("Round corners", m_radius);
	connect(m_radius, &QSpinBox::valueChanged, this,
		[this](int v2) { edit([v2](TitleElement &e) { e.radius = v2; }); });
	m_padding = spin(fBody, 0, 500, " px");
	m_padding->setToolTip("Space between the box's edge and its text");
	ff->addRow("Padding", m_padding);
	connect(m_padding, &QSpinBox::valueChanged, this,
		[this](int v2) { edit([v2](TitleElement &e) { e.padding = v2; }); });
	{
		auto [w, h] = rowW(fBody);
		m_outline = new ColorSwatchButton(false, w);
		m_outlineW = spin(w, 0, 60, " px");
		m_outlineW->setSpecialValueText("None");
		h->addWidget(m_outline);
		h->addWidget(m_outlineW);
		ff->addRow("Outline", w);
		connect(m_outline, &ColorSwatchButton::colorPicked, this, [this](const QColor &c) {
			edit([c](TitleElement &e) {
				e.outline = c;
				if (e.outlineWidth == 0)
					e.outlineWidth = 3;
			});
			loadInspector();
		});
		connect(m_outlineW, &QSpinBox::valueChanged, this,
			[this](int v2) { edit([v2](TitleElement &e) { e.outlineWidth = v2; }); });
	}
	m_shadow = new QCheckBox("Drop shadow behind the text", fBody);
	ff->addRow("", m_shadow);
	connect(m_shadow, &QCheckBox::toggled, this,
		[this](bool on) { edit([on](TitleElement &e) { e.shadow = on; }); });
	{
		auto [w, h] = rowW(fBody);
		m_opacity = new QSlider(Qt::Horizontal, w);
		m_opacity->setRange(0, 100);
		m_opacityLabel = new QLabel(w);
		m_opacityLabel->setMinimumWidth(40);
		h->addWidget(m_opacity, 1);
		h->addWidget(m_opacityLabel);
		ff->addRow("Opacity", w);
		connect(m_opacity, &QSlider::valueChanged, this, [this](int v2) {
			m_opacityLabel->setText(QStringLiteral("%1%").arg(v2));
			edit([v2](TitleElement &e) { e.opacity = v2 / 100.0; });
		});
	}
	m_secFill = section("Fill, border & effects", fBody, panel);
	v->addWidget(m_secFill);

	/* ---- position & size */
	auto *lBody = new QWidget(panel);
	auto *lg = new QGridLayout(lBody);
	lg->setContentsMargins(14, 8, 14, 12);
	lg->setHorizontalSpacing(8);
	lg->setVerticalSpacing(8);
	auto lab = [&](const QString &t) {
		auto *l = new QLabel(t, lBody);
		l->setStyleSheet("color:#8a93a0;");
		return l;
	};
	m_x = spin(lBody, -10000, 10000, "");
	m_y = spin(lBody, -10000, 10000, "");
	m_w = spin(lBody, 1, 10000, "");
	m_h = spin(lBody, 1, 10000, "");
	lg->addWidget(lab("X"), 0, 0);
	lg->addWidget(m_x, 0, 1);
	lg->addWidget(lab("Y"), 0, 2);
	lg->addWidget(m_y, 0, 3);
	lg->addWidget(lab("W"), 1, 0);
	lg->addWidget(m_w, 1, 1);
	lg->addWidget(lab("H"), 1, 2);
	lg->addWidget(m_h, 1, 3);
	auto geo = [this]() {
		const QRectF r(m_x->value(), m_y->value(), m_w->value(), m_h->value());
		edit([r](TitleElement &e) { e.rect = r; }, false);
	};
	for (QSpinBox *s : {m_x, m_y, m_w, m_h})
		connect(s, &QSpinBox::valueChanged, this, geo);
	m_secLayout = section("Position & size (pixels)", lBody, panel);
	v->addWidget(m_secLayout);

	/* ---- animation */
	auto *aBody = new QWidget(panel);
	auto *af = form(aBody);
	m_animIn = new QComboBox(aBody);
	m_animOut = new QComboBox(aBody);
	for (const QString &id : titleAnimIds()) {
		m_animIn->addItem(titleAnimName(id), id);
		m_animOut->addItem(titleAnimName(id), id);
	}
	af->addRow("Comes in", m_animIn);
	af->addRow("Goes out", m_animOut);
	connect(m_animIn, &QComboBox::currentIndexChanged, this, [this]() {
		const QString id = m_animIn->currentData().toString();
		edit([id](TitleElement &e) { e.animIn = id; });
	});
	connect(m_animOut, &QComboBox::currentIndexChanged, this, [this]() {
		const QString id = m_animOut->currentData().toString();
		edit([id](TitleElement &e) { e.animOut = id; });
	});
	m_animMs = spin(aBody, 0, 10000, " ms");
	m_animMs->setSingleStep(50);
	af->addRow("Takes", m_animMs);
	connect(m_animMs, &QSpinBox::valueChanged, this,
		[this](int v2) { edit([v2](TitleElement &e) { e.animMs = v2; }); });
	m_delay = spin(aBody, 0, 10000, " ms");
	m_delay->setSingleStep(50);
	m_delay->setToolTip("Wait this long before it starts: elements following each other in look smooth");
	af->addRow("Starts after", m_delay);
	connect(m_delay, &QSpinBox::valueChanged, this,
		[this](int v2) { edit([v2](TitleElement &e) { e.delayMs = v2; }); });
	auto *hint = new QLabel("Titles come in when they go on air (Program or an overlay channel) and go out when "
				"an overlay channel takes them off.",
				aBody);
	hint->setWordWrap(true);
	hint->setStyleSheet("color:#8a93a0;");
	af->addRow(hint);
	m_secAnim = section("Animation", aBody, panel);
	v->addWidget(m_secAnim);
	v->addStretch(1);
	scroll->setMinimumWidth(360);
	return scroll;
}

void TitleStudio::build()
{
	setStyleSheet(
		"TitleStudio{background:#14171d;}"
		"QToolBar#studioBar{background:#1b1f27;border:none;border-bottom:1px solid #2a303b;spacing:2px;padding:4px;}"
		"QToolBar#studioBar QToolButton{color:#d6dae1;padding:4px 6px;border-radius:5px;}"
		"QToolBar#studioBar QToolButton:hover{background:#2a303b;}"
		"QToolBar#studioBar QToolButton:disabled{color:#5a616d;}"
		"QWidget#inspector{background:#1b1f27;}"
		"QLabel#inspTitle{color:#ffffff;font-size:15px;font-weight:700;padding:12px 14px 6px 14px;}"
		"QToolButton#secHead{color:#c5cad3;font-weight:700;text-align:left;padding:7px 10px;border:none;"
		"border-top:1px solid #2a303b;background:#1f242d;}"
		"QToolButton#secHead:hover{background:#262c36;}"
		"QTreeWidget#layers{background:#1b1f27;border:none;}"
		"QTreeWidget#layers::item{padding:4px 2px;}"
		"QTreeWidget#layers::item:selected{background:#3a2a14;color:#ffffff;}"
		"QLabel#panelHead{color:#8a93a0;font-weight:700;letter-spacing:1px;padding:10px 12px 6px 12px;"
		"background:#1b1f27;}"
		"QLabel#studioStatus{color:#9aa1ab;padding:4px 10px;background:#1b1f27;border-top:1px solid #2a303b;}");

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);
	root->addWidget(buildToolbar());

	auto *split = new QSplitter(Qt::Horizontal, this);
	split->setHandleWidth(1);
	root->addWidget(split, 1);

	/* layers */
	auto *left = new QWidget(split);
	auto *lv = new QVBoxLayout(left);
	lv->setContentsMargins(0, 0, 0, 0);
	lv->setSpacing(0);
	auto *lh = new QLabel("LAYERS", left);
	lh->setObjectName("panelHead");
	lh->setToolTip(
		"Front at the top. Drag to change the order; the eye hides, the lock stops it being picked on the "
		"canvas. Double-click a name to rename it.");
	lv->addWidget(lh);
	m_layers = new LayerTree(left);
	m_layers->setObjectName("layers");
	lv->addWidget(m_layers, 1);
	connect(m_layers, &QTreeWidget::itemSelectionChanged, this, [this]() {
		if (m_loading)
			return;
		const int n = (int)m_doc.elements.size();
		QList<int> sel;
		for (QTreeWidgetItem *it : m_layers->selectedItems())
			sel << n - 1 - m_layers->indexOfTopLevelItem(it);
		/* the clicked one is the main one */
		if (QTreeWidgetItem *cur = m_layers->currentItem()) {
			const int c = n - 1 - m_layers->indexOfTopLevelItem(cur);
			if (sel.contains(c)) {
				sel.removeAll(c);
				sel.append(c);
			}
		}
		setSelection(sel);
	});
	connect(m_layers, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *it, int col) {
		const int i = (int)m_doc.elements.size() - 1 - m_layers->indexOfTopLevelItem(it);
		if (i < 0 || i >= (int)m_doc.elements.size() || col > 1)
			return;
		TitleElement &e = m_doc.elements[(size_t)i];
		if (col == 0)
			e.visible = !e.visible;
		else
			e.locked = !e.locked;
		rebuildLayers();
		changed(true);
	});
	connect(m_layers, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *it, int col) {
		if (m_loading || col != 2)
			return;
		const int i = (int)m_doc.elements.size() - 1 - m_layers->indexOfTopLevelItem(it);
		const QString n = it->text(2).trimmed();
		if (i < 0 || n.isEmpty() || m_doc.elements[(size_t)i].name == n)
			return;
		m_doc.elements[(size_t)i].name = n;
		loadInspector();
		changed(true);
	});
	connect(m_layers, &LayerTree::moved, this, [this](int fromRow, int toRow) {
		const int n = (int)m_doc.elements.size();
		const int from = n - 1 - fromRow, to = n - 1 - toRow;
		TitleElement e = m_doc.elements[(size_t)from];
		m_doc.elements.erase(m_doc.elements.begin() + from);
		m_doc.elements.insert(m_doc.elements.begin() + to, e);
		m_sel.clear();
		rebuildLayers();
		setSelection({to});
		changed(true);
	});

	/* canvas */
	auto *mid = new QWidget(split);
	auto *mv = new QVBoxLayout(mid);
	mv->setContentsMargins(0, 0, 0, 0);
	mv->setSpacing(0);
	m_live = new QLabel("●  ON AIR  -  this title is on Program or an overlay: every change is seen live", mid);
	m_live->setStyleSheet("color:#fff;background:#b01020;padding:5px 12px;font-weight:700;");
	m_live->setVisible(false);
	mv->addWidget(m_live);
	m_canvas = new StudioCanvas(this);
	m_canvas->setParent(mid);
	mv->addWidget(m_canvas, 1);
	auto *bottom = new QWidget(mid);
	bottom->setStyleSheet("background:#1b1f27;border-top:1px solid #2a303b;");
	auto *bh = new QHBoxLayout(bottom);
	bh->setContentsMargins(6, 2, 6, 2);
	m_status = new QLabel(bottom);
	m_status->setStyleSheet("color:#9aa1ab;border:none;");
	bh->addWidget(m_status, 1);
	auto *bg = new QComboBox(bottom);
	bg->addItems({"Transparent (checks)", "Dark", "Light", "Green"});
	bg->setToolTip("What the title is shown over here (the title itself stays see-through)");
	connect(bg, &QComboBox::currentIndexChanged, m_canvas, &StudioCanvas::setBackgroundMode);
	auto *safe = toolBtn("safe", "Safe areas: keep text inside the inner box so no screen crops it", bottom, true);
	connect(safe, &QToolButton::toggled, m_canvas, &StudioCanvas::setSafeAreas);
	auto *snap = toolBtn("magnet",
			     "Snap to edges, centres and other elements (hold Alt to turn it off for a moment)", bottom,
			     true);
	snap->setChecked(true);
	connect(snap, &QToolButton::toggled, m_canvas, &StudioCanvas::setSnapping);
	m_zoom = new QComboBox(bottom);
	m_zoom->addItems({"Fit", "50%", "100%", "200%"});
	m_zoom->setToolTip("Zoom (Ctrl+wheel; drag with the middle button or Space to move around)");
	connect(m_zoom, &QComboBox::activated, this, [this](int i) {
		if (i == 0)
			m_canvas->zoomFit();
		else
			m_canvas->setZoom(i == 1 ? 0.5 : i == 2 ? 1.0 : 2.0);
	});
	bh->addWidget(bg);
	bh->addWidget(safe);
	bh->addWidget(snap);
	bh->addWidget(m_zoom);
	mv->addWidget(bottom);
	connect(m_canvas, &StudioCanvas::statusText, m_status, &QLabel::setText);

	split->addWidget(left);
	split->addWidget(mid);
	split->addWidget(buildInspector());
	split->setStretchFactor(0, 0);
	split->setStretchFactor(1, 1);
	split->setStretchFactor(2, 0);
	split->setSizes({230, 860, 380});

	/* keyboard: on the canvas and the layers list only, so text boxes keep their own */
	auto shortcut = [this](const QKeySequence &ks, std::function<void()> fn) {
		for (QWidget *w : {static_cast<QWidget *>(m_canvas), static_cast<QWidget *>(m_layers)}) {
			auto *a = new QAction(w);
			a->setShortcut(ks);
			a->setShortcutContext(Qt::WidgetShortcut);
			connect(a, &QAction::triggered, this, fn);
			w->addAction(a);
		}
	};
	shortcut(QKeySequence::Undo, [this]() { undo(); });
	shortcut(QKeySequence::Redo, [this]() { redo(); });
	shortcut(QKeySequence("Ctrl+Shift+Z"), [this]() { redo(); });
	shortcut(QKeySequence::Copy, [this]() { copy(); });
	shortcut(QKeySequence::Paste, [this]() { paste(); });
	shortcut(QKeySequence::Cut, [this]() {
		copy();
		removeSelected();
	});
	shortcut(QKeySequence("Ctrl+D"), [this]() { duplicate(); });
	shortcut(QKeySequence::SelectAll, [this]() {
		QList<int> all;
		for (int i = 0; i < (int)m_doc.elements.size(); i++)
			if (!m_doc.elements[(size_t)i].locked)
				all << i;
		setSelection(all);
	});
	shortcut(QKeySequence(Qt::Key_Delete), [this]() { removeSelected(); });
	shortcut(QKeySequence("Ctrl+]"), [this]() { reorder(1); });
	shortcut(QKeySequence("Ctrl+["), [this]() { reorder(2); });
	shortcut(QKeySequence("Ctrl+0"), [this]() {
		m_canvas->zoomFit();
		m_zoom->setCurrentIndex(0);
	});
	for (QAction *a : m_needSel + m_needThree)
		a->setEnabled(false);
}

void TitleStudio::rebuildLayers()
{
	m_loading = true;
	m_layers->clear();
	const int n = (int)m_doc.elements.size();
	for (int r = 0; r < n; r++) {
		const TitleElement &e = m_doc.elements[(size_t)(n - 1 - r)];
		auto *it = new QTreeWidgetItem(m_layers);
		it->setIcon(0, studioIcon(e.visible ? "eye" : "eyeOff",
					  e.visible ? QColor(200, 205, 215) : QColor(110, 116, 126)));
		it->setToolTip(0, e.visible ? "Shown: click to hide" : "Hidden: click to show");
		it->setIcon(1, studioIcon(e.locked ? "lock" : "unlock", e.locked ? kAccent : QColor(90, 96, 106)));
		it->setToolTip(1, e.locked ? "Locked: click to unlock"
					   : "Click to lock (it can't be picked on the canvas)");
		it->setIcon(2, studioIcon(typeIconName(e.type)));
		QString label = e.name.isEmpty() ? typeName(e.type) : e.name;
		it->setText(2, label);
		it->setToolTip(2, QStringLiteral("%1 · %2").arg(typeName(e.type), e.type == TitleElement::Type::Text
											  ? e.text.left(60)
											  : QString()));
		it->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable | Qt::ItemIsDragEnabled);
		if (!e.visible)
			it->setForeground(2, QColor(110, 116, 126));
	}
	for (int i : m_sel)
		if (QTreeWidgetItem *it = m_layers->topLevelItem(n - 1 - i))
			it->setSelected(true);
	m_loading = false;
}

void TitleStudio::loadInspector()
{
	m_loading = true;
	const int p = primary();
	const bool has = p >= 0;
	m_empty->setVisible(!has);
	for (QWidget *w : {m_secContent, m_secText, m_secFill, m_secLayout, m_secAnim})
		w->setVisible(has);
	if (!has) {
		m_inspTitle->setText(QStringLiteral("Title  ·  %1 × %2").arg(m_doc.width).arg(m_doc.height));
		m_loading = false;
		return;
	}
	const TitleElement &e = m_doc.elements[(size_t)p];
	const bool textual = e.isTextual();
	m_inspTitle->setText(m_sel.size() > 1 ? QStringLiteral("%1 elements  ·  changes apply to all").arg(m_sel.size())
					      : typeName(e.type) + "  ·  " + e.name);
	m_secText->setVisible(textual);
	auto rowVis = [](QWidget *field, bool on) {
		if (auto *f = qobject_cast<QFormLayout *>(field->parentWidget()->layout()))
			f->setRowVisible(field, on);
	};
	rowVis(m_textRow, e.type == TitleElement::Type::Text);
	rowVis(m_formatRow, e.isLive() && !(e.type == TitleElement::Type::Production && e.item.endsWith("Name")));
	rowVis(m_cdRow, e.type == TitleElement::Type::Countdown);
	rowVis(m_prodRow, e.type == TitleElement::Type::Production);
	rowVis(m_imageRow, e.type == TitleElement::Type::Image);
	rowVis(m_tickerRow, e.type == TitleElement::Type::Text);
	rowVis(m_shadow, textual);
	rowVis(m_padding, textual);

	/* a data source fills it: say so, or edits seem to come undone when the row changes or on load */
	QStringList feeds;
	for (int i = 0; i < DATASOURCES->count(); i++) {
		const DataSource *ds = DATASOURCES->at(i);
		for (const DataBinding &b : ds->bindings)
			if (b.inputKey == m_key && !e.name.isEmpty() &&
			    b.field.section('.', 0, 0).compare(e.name, Qt::CaseInsensitive) == 0)
				feeds << QStringLiteral("%1 · %2").arg(ds->name, b.column);
	}
	m_bound->setText(feeds.isEmpty() ? QString()
					 : QStringLiteral("Filled by data source %1: it is written over when the row "
							  "changes and when the project opens.")
						   .arg(feeds.join(", ")));
	m_bound->setVisible(!feeds.isEmpty());
	m_name->setText(e.name);
	if (m_text->toPlainText() != e.text)
		m_text->setPlainText(e.text);
	m_format->clear();
	QStringList fmts;
	if (e.type == TitleElement::Type::Clock || (e.type == TitleElement::Type::Production && e.item == "time"))
		fmts = {"HH:mm:ss", "HH:mm", "h:mm:ss AP", "h:mm AP", "dddd d MMMM", "d MMM yyyy", "dddd"};
	else
		fmts = {"mm:ss", "hh:mm:ss", "ss"};
	if (e.type == TitleElement::Type::Production && e.item != "time")
		fmts.prepend(""); /* hours only when needed */
	const QDateTime now = QDateTime::currentDateTime();
	for (const QString &f : fmts) {
		QString example;
		if (e.type == TitleElement::Type::Clock || e.item == "time")
			example = f.isEmpty() ? QString() : now.toString(f);
		else
			example = f.isEmpty() ? QStringLiteral("hours when needed")
					      : TitleRender::formatCountdown(754000, f);
		m_format->addItem(f.isEmpty() ? QStringLiteral("Automatic  (hours when needed)")
					      : f + "  (" + example + ")");
	}
	m_format->setEditText(e.text);
	m_cdLength->setTime(QTime(0, 0).addSecs(e.countdownSec));
	m_cdUp->setChecked(e.countUp);
	m_prodItem->setCurrentIndex(std::max(0, m_prodItem->findData(e.item)));
	m_phaseColors->setChecked(e.phaseColors);
	m_image->setText(e.image);
	m_font->setCurrentFont(QFont(e.font));
	m_size->setValue(e.size);
	m_bold->setChecked(e.bold);
	m_italic->setChecked(e.italic);
	m_color->setColor(e.color);
	for (int k = 0; k < 3; k++) {
		m_align[k]->setChecked(e.align == k);
		m_valign[k]->setChecked(e.valign == k);
	}
	m_shrink->setChecked(e.shrink);
	m_scroll->setValue((int)e.scrollSpeed);
	m_fill->setColor(e.fill);
	m_radius->setValue(e.radius);
	m_padding->setValue(e.padding);
	m_outline->setColor(e.outline);
	m_outlineW->setValue(e.outlineWidth);
	m_shadow->setChecked(e.shadow);
	m_opacity->setValue((int)std::lround(e.opacity * 100));
	m_opacityLabel->setText(QStringLiteral("%1%").arg(m_opacity->value()));
	m_x->setValue((int)std::lround(e.rect.x()));
	m_y->setValue((int)std::lround(e.rect.y()));
	m_w->setValue((int)std::lround(e.rect.width()));
	m_h->setValue((int)std::lround(e.rect.height()));
	m_animIn->setCurrentIndex(std::max(0, m_animIn->findData(e.animIn)));
	m_animOut->setCurrentIndex(std::max(0, m_animOut->findData(e.animOut)));
	m_animMs->setValue(e.animMs);
	m_delay->setValue(e.delayMs);
	m_loading = false;
}

/* ------------------------------------------------------------------ templates */

void TitleStudio::showTemplates()
{
	QDialog dlg(this);
	dlg.setWindowTitle("Templates");
	dlg.resize(1000, 680);
	auto *v = new QVBoxLayout(&dlg);
	auto *help = new QLabel("Pick a starting point. Every part can be changed afterwards.", &dlg);
	v->addWidget(help);
	auto *list = new QListWidget(&dlg);
	list->setViewMode(QListView::IconMode);
	list->setIconSize(QSize(288, 162));
	list->setGridSize(QSize(310, 200));
	list->setResizeMode(QListView::Adjust);
	list->setMovement(QListView::Static);
	list->setSpacing(6);
	list->setWordWrap(true);
	for (const QString &name : TitleDoc::presetNames()) {
		const TitleDoc d = TitleDoc::preset(name, m_doc.width, m_doc.height);
		QImage thumb(576, 324, QImage::Format_ARGB32_Premultiplied);
		thumb.fill(QColor(44, 50, 60));
		{
			QPainter p(&thumb);
			/* a soft picture behind, as on air */
			QLinearGradient g(0, 0, 576, 324);
			g.setColorAt(0, QColor(70, 90, 110));
			g.setColorAt(1, QColor(40, 46, 60));
			p.fillRect(thumb.rect(), g);
			p.drawImage(QRectF(0, 0, 576, 324), TitleRender::composite(d, 576.0 / d.width));
		}
		thumb.setDevicePixelRatio(2.0);
		auto *it = new QListWidgetItem(QIcon(QPixmap::fromImage(thumb)), name, list);
		it->setSizeHint(QSize(300, 196));
	}
	v->addWidget(list, 1);
	auto *addTo = new QCheckBox("Add it to this title instead of replacing what is there", &dlg);
	v->addWidget(addTo);
	auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
	bb->button(QDialogButtonBox::Ok)->setText("Use template");
	connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
	connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	connect(list, &QListWidget::itemDoubleClicked, &dlg, &QDialog::accept);
	v->addWidget(bb);
	if (dlg.exec() != QDialog::Accepted || !list->currentItem())
		return;
	const TitleDoc d = TitleDoc::preset(list->currentItem()->text(), m_doc.width, m_doc.height);
	if (addTo->isChecked()) {
		QList<int> added;
		for (TitleElement e : d.elements) {
			e.name = freeName(m_doc, e.name);
			m_doc.elements.push_back(e);
			added << (int)m_doc.elements.size() - 1;
		}
		m_sel.clear();
		rebuildLayers();
		setSelection(added);
	} else {
		if (!m_doc.elements.empty() &&
		    QMessageBox::question(this, "Templates",
					  "Replace this title's design with the template? (Undo brings it back.)") !=
			    QMessageBox::Yes)
			return;
		m_doc = d;
		m_sel.clear();
		rebuildLayers();
		setSelection({});
	}
	changed(true);
}
