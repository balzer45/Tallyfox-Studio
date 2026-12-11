/*
 * Tallyfox Studio - drag-and-drop editor for boxes on the canvas
 */
#include "box-canvas.hpp"

#include <QPainter>
#include <QMouseEvent>
#include <QKeyEvent>
#include <algorithm>
#include <cmath>

static const double kHandlePx = 7.0;

BoxCanvas::BoxCanvas(QWidget *parent) : QWidget(parent)
{
	setMouseTracking(true);
	setFocusPolicy(Qt::StrongFocus);
	setMinimumSize(320, 180);
	QSizePolicy sp(QSizePolicy::Expanding, QSizePolicy::Expanding);
	sp.setHeightForWidth(true);
	setSizePolicy(sp);
}

QColor BoxCanvas::colorFor(int i)
{
	static const QColor c[] = {{59, 130, 246},  {16, 185, 129}, {245, 158, 11}, {239, 68, 68},
				   {168, 85, 247},  {236, 72, 153}, {20, 184, 166}, {234, 179, 8},
				   {99, 102, 241},  {132, 204, 22}};
	return c[std::abs(i) % 10];
}

void BoxCanvas::setAspect(double aspect)
{
	m_aspect = aspect > 0.1 ? aspect : 16.0 / 9.0;
	updateGeometry();
	update();
}

void BoxCanvas::setBackgroundLabel(const QString &text)
{
	m_bgLabel = text;
	update();
}

void BoxCanvas::setBoxes(const std::vector<Box> &boxes)
{
	m_boxes = boxes;
	if (m_sel >= (int)m_boxes.size())
		m_sel = -1;
	update();
}

void BoxCanvas::setBox(int i, const Box &b)
{
	if (i < 0 || i >= (int)m_boxes.size())
		return;
	m_boxes[i] = b;
	update();
}

void BoxCanvas::setRect(int i, const QRectF &r)
{
	if (i < 0 || i >= (int)m_boxes.size())
		return;
	m_boxes[i].rect = r;
	update();
}

void BoxCanvas::setSelected(int i)
{
	if (i == m_sel)
		return;
	m_sel = i;
	update();
	emit selectionChanged(i);
}

QRectF BoxCanvas::canvasRect() const
{
	/* the canvas, letterboxed in the widget with a margin so off-canvas boxes still show */
	const double margin = 14;
	double w = width() - 2 * margin, h = height() - 2 * margin;
	if (w / h > m_aspect)
		w = h * m_aspect;
	else
		h = w / m_aspect;
	return {(width() - w) / 2.0, (height() - h) / 2.0, w, h};
}

QRectF BoxCanvas::toWidget(const QRectF &n) const
{
	QRectF c = canvasRect();
	return {c.x() + n.x() * c.width(), c.y() + n.y() * c.height(), n.width() * c.width(), n.height() * c.height()};
}

QPointF BoxCanvas::toNorm(const QPointF &p) const
{
	QRectF c = canvasRect();
	return {(p.x() - c.x()) / c.width(), (p.y() - c.y()) / c.height()};
}

int BoxCanvas::hitHandle(const QRectF &wr, const QPointF &p) const
{
	QRectF outer = wr.adjusted(-kHandlePx, -kHandlePx, kHandlePx, kHandlePx);
	if (!outer.contains(p))
		return None;
	int h = None;
	if (std::abs(p.x() - wr.left()) <= kHandlePx)
		h |= L;
	else if (std::abs(p.x() - wr.right()) <= kHandlePx)
		h |= R;
	if (std::abs(p.y() - wr.top()) <= kHandlePx)
		h |= T;
	else if (std::abs(p.y() - wr.bottom()) <= kHandlePx)
		h |= B;
	if (h != None)
		return h;
	return wr.contains(p) ? Move : None;
}

void BoxCanvas::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, true);
	p.fillRect(rect(), QColor(24, 24, 27));
	QRectF c = canvasRect();
	p.fillRect(c, QColor(40, 40, 46));
	if (!m_bgImage.isNull()) {
		/* checkerboard so transparent parts read as transparent */
		const int cs = 10;
		p.save();
		p.setClipRect(c);
		for (int y = 0; y * cs < c.height(); y++)
			for (int x = 0; x * cs < c.width(); x++)
				if ((x + y) % 2)
					p.fillRect(QRectF(c.x() + x * cs, c.y() + y * cs, cs, cs), QColor(52, 52, 58));
		p.restore();
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);
		p.drawImage(c, m_bgImage);
	}

	/* thirds + centre lines */
	p.setPen(QPen(QColor(70, 70, 80), 1, Qt::DotLine));
	for (int i = 1; i < 3; i++) {
		p.drawLine(QPointF(c.x() + c.width() * i / 3, c.top()), QPointF(c.x() + c.width() * i / 3, c.bottom()));
		p.drawLine(QPointF(c.left(), c.y() + c.height() * i / 3), QPointF(c.right(), c.y() + c.height() * i / 3));
	}
	p.setPen(QPen(QColor(90, 90, 100), 1, Qt::DashLine));
	p.drawLine(QPointF(c.center().x(), c.top()), QPointF(c.center().x(), c.bottom()));
	p.drawLine(QPointF(c.left(), c.center().y()), QPointF(c.right(), c.center().y()));
	p.setPen(QColor(120, 120, 130));
	p.drawRect(c);
	if (!m_bgLabel.isEmpty()) {
		QFont f = font();
		f.setPointSizeF(f.pointSizeF() * 1.4);
		p.setFont(f);
		p.setPen(QColor(110, 110, 120));
		p.drawText(c, Qt::AlignCenter, m_bgLabel);
		p.setFont(font());
	}

	/* boxes, first one at the bottom like the layers they stand for */
	for (int i = 0; i < (int)m_boxes.size(); i++) {
		const Box &b = m_boxes[i];
		if (!b.used)
			continue;
		QRectF wr = toWidget(b.rect);
		QColor col = b.color.isValid() ? b.color : colorFor(i);
		QColor fill = col;
		fill.setAlpha(!m_bgImage.isNull() ? (i == m_sel ? 30 : 0) : b.enabled ? 70 : 25);
		p.setBrush(fill);
		p.setPen(QPen(col, i == m_sel ? 2.5 : 1.2, b.enabled ? Qt::SolidLine : Qt::DashLine));
		p.drawRect(wr);
		p.setPen(Qt::white);
		if (m_bgImage.isNull() || i == m_sel)
			p.drawText(wr.adjusted(5, 3, -5, -3), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
			   b.enabled ? b.label : b.label + "  (off)");
		if (i == m_sel) {
			p.setBrush(Qt::white);
			p.setPen(QPen(col, 1.5));
			const double s = 4;
			for (QPointF pt : {wr.topLeft(), wr.topRight(), wr.bottomLeft(), wr.bottomRight(),
					   QPointF(wr.center().x(), wr.top()), QPointF(wr.center().x(), wr.bottom()),
					   QPointF(wr.left(), wr.center().y()), QPointF(wr.right(), wr.center().y())})
				p.drawRect(QRectF(pt.x() - s, pt.y() - s, 2 * s, 2 * s));
			p.setPen(QColor(230, 230, 230));
			QString info = QStringLiteral("%1, %2   %3 x %4 %")
					       .arg(b.rect.x() * 100, 0, 'f', 1)
					       .arg(b.rect.y() * 100, 0, 'f', 1)
					       .arg(b.rect.width() * 100, 0, 'f', 1)
					       .arg(b.rect.height() * 100, 0, 'f', 1);
			p.drawText(QRectF(c.left(), c.bottom() + 1, c.width(), 13), Qt::AlignRight | Qt::AlignVCenter, info);
		}
	}

	/* snap guides */
	p.setPen(QPen(QColor(250, 204, 21), 1));
	for (double x : m_guidesX)
		p.drawLine(QPointF(c.x() + x * c.width(), c.top() - 8), QPointF(c.x() + x * c.width(), c.bottom() + 8));
	for (double y : m_guidesY)
		p.drawLine(QPointF(c.left() - 8, c.y() + y * c.height()), QPointF(c.right() + 8, c.y() + y * c.height()));
}

void BoxCanvas::mousePressEvent(QMouseEvent *e)
{
	if (e->button() != Qt::LeftButton)
		return;
	setFocus();
	QPointF pos = e->position();
	/* the selected box gets first go (its handles stick out), then top-most first */
	int hit = -1, handle = None;
	if (m_sel >= 0 && m_sel < (int)m_boxes.size() && m_boxes[m_sel].used) {
		handle = hitHandle(toWidget(m_boxes[m_sel].rect), pos);
		if (handle != None)
			hit = m_sel;
	}
	for (int i = (int)m_boxes.size() - 1; hit < 0 && i >= 0; i--) {
		if (!m_boxes[i].used)
			continue;
		int h = hitHandle(toWidget(m_boxes[i].rect), pos);
		if (h != None) {
			hit = i;
			handle = h;
		}
	}
	setSelected(hit);
	if (hit < 0)
		return;
	m_drag = handle;
	m_pressNorm = toNorm(pos);
	m_pressRect = m_boxes[hit].rect;
}

double BoxCanvas::snap(double v, const std::vector<double> &targets, double tol, bool &hit) const
{
	hit = false;
	if (!m_snap)
		return v;
	double best = v, dist = tol;
	for (double t : targets)
		if (std::abs(v - t) < dist) {
			dist = std::abs(v - t);
			best = t;
			hit = true;
		}
	return best;
}

void BoxCanvas::mouseMoveEvent(QMouseEvent *e)
{
	QPointF pos = e->position();
	if (m_drag == None || m_sel < 0) {
		updateCursor(pos);
		return;
	}
	const bool free = e->modifiers() & Qt::AltModifier;          /* no snapping */
	const bool keepAspect = e->modifiers() & Qt::ShiftModifier; /* when resizing */
	QPointF n = toNorm(pos);
	double dx = n.x() - m_pressNorm.x(), dy = n.y() - m_pressNorm.y();
	QRectF r = m_pressRect;

	std::vector<double> tx = {0.0, 0.5, 1.0, 1.0 / 3, 2.0 / 3}, ty = tx;
	for (int i = 0; i < (int)m_boxes.size(); i++) {
		if (i == m_sel || !m_boxes[i].used)
			continue;
		const QRectF &o = m_boxes[i].rect;
		tx.insert(tx.end(), {o.left(), o.right(), o.center().x()});
		ty.insert(ty.end(), {o.top(), o.bottom(), o.center().y()});
	}
	const double tolX = 8.0 / canvasRect().width(), tolY = 8.0 / canvasRect().height();
	m_guidesX.clear();
	m_guidesY.clear();
	bool hit;
	const bool snapOn = m_snap && !free;

	if (m_drag == Move) {
		r.moveTo(m_pressRect.x() + dx, m_pressRect.y() + dy);
		if (snapOn) {
			/* snap whichever of the left edge / centre / right edge is closest */
			double bestX = 1e9, offX = 0, gX = 0, bestY = 1e9, offY = 0, gY = 0;
			for (double edge : {r.left(), r.center().x(), r.right()}) {
				double s = snap(edge, tx, tolX, hit);
				if (hit && std::abs(s - edge) < bestX) {
					bestX = std::abs(s - edge);
					offX = s - edge;
					gX = s;
				}
			}
			for (double edge : {r.top(), r.center().y(), r.bottom()}) {
				double s = snap(edge, ty, tolY, hit);
				if (hit && std::abs(s - edge) < bestY) {
					bestY = std::abs(s - edge);
					offY = s - edge;
					gY = s;
				}
			}
			if (bestX < 1e9) {
				r.translate(offX, 0);
				m_guidesX.push_back(gX);
			}
			if (bestY < 1e9) {
				r.translate(0, offY);
				m_guidesY.push_back(gY);
			}
		}
	} else {
		double l = r.left(), t = r.top(), rr = r.right(), b = r.bottom();
		if (m_drag & L)
			l += dx;
		if (m_drag & R)
			rr += dx;
		if (m_drag & T)
			t += dy;
		if (m_drag & B)
			b += dy;
		if (snapOn) {
			auto snapEdge = [&](double &v, const std::vector<double> &tg, double tol, std::vector<double> &guides) {
				double s = snap(v, tg, tol, hit);
				if (hit) {
					v = s;
					guides.push_back(s);
				}
			};
			if (m_drag & L)
				snapEdge(l, tx, tolX, m_guidesX);
			if (m_drag & R)
				snapEdge(rr, tx, tolX, m_guidesX);
			if (m_drag & T)
				snapEdge(t, ty, tolY, m_guidesY);
			if (m_drag & B)
				snapEdge(b, ty, tolY, m_guidesY);
		}
		const double minSize = 0.02;
		if (rr - l < minSize) {
			if (m_drag & L)
				l = rr - minSize;
			else
				rr = l + minSize;
		}
		if (b - t < minSize) {
			if (m_drag & T)
				t = b - minSize;
			else
				b = t + minSize;
		}
		if (keepAspect && m_pressRect.height() > 0) {
			double ratio = m_pressRect.width() / m_pressRect.height();
			if ((m_drag & (L | R)) && !(m_drag & (T | B))) {
				double h = (rr - l) / ratio;
				t = m_pressRect.center().y() - h / 2;
				b = t + h;
			} else if ((m_drag & (T | B)) && !(m_drag & (L | R))) {
				double w = (b - t) * ratio;
				l = m_pressRect.center().x() - w / 2;
				rr = l + w;
			} else {
				double h = (rr - l) / ratio;
				if (m_drag & T)
					t = b - h;
				else
					b = t + h;
			}
		}
		r = QRectF(QPointF(l, t), QPointF(rr, b));
	}
	m_boxes[m_sel].rect = r;
	update();
	emit rectChanging(m_sel, r);
}

void BoxCanvas::mouseReleaseEvent(QMouseEvent *e)
{
	if (e->button() != Qt::LeftButton || m_drag == None)
		return;
	m_drag = None;
	m_guidesX.clear();
	m_guidesY.clear();
	update();
	if (m_sel >= 0)
		emit rectChanged(m_sel, m_boxes[m_sel].rect);
}

void BoxCanvas::keyPressEvent(QKeyEvent *e)
{
	if (m_sel < 0) {
		QWidget::keyPressEvent(e);
		return;
	}
	/* arrow keys nudge (Shift = 1%, otherwise 0.25%) */
	double step = (e->modifiers() & Qt::ShiftModifier) ? 0.01 : 0.0025;
	QRectF r = m_boxes[m_sel].rect;
	switch (e->key()) {
	case Qt::Key_Left:
		r.translate(-step, 0);
		break;
	case Qt::Key_Right:
		r.translate(step, 0);
		break;
	case Qt::Key_Up:
		r.translate(0, -step);
		break;
	case Qt::Key_Down:
		r.translate(0, step);
		break;
	default:
		QWidget::keyPressEvent(e);
		return;
	}
	m_boxes[m_sel].rect = r;
	update();
	emit rectChanged(m_sel, r);
}

void BoxCanvas::updateCursor(const QPointF &p)
{
	int h = None;
	if (m_sel >= 0 && m_sel < (int)m_boxes.size() && m_boxes[m_sel].used)
		h = hitHandle(toWidget(m_boxes[m_sel].rect), p);
	for (int i = (int)m_boxes.size() - 1; h == None && i >= 0; i--)
		if (m_boxes[i].used)
			h = hitHandle(toWidget(m_boxes[i].rect), p);
	Qt::CursorShape c = Qt::ArrowCursor;
	if (h == Move)
		c = Qt::SizeAllCursor;
	else if (h == (L | T) || h == (R | B))
		c = Qt::SizeFDiagCursor;
	else if (h == (R | T) || h == (L | B))
		c = Qt::SizeBDiagCursor;
	else if (h & (L | R))
		c = Qt::SizeHorCursor;
	else if (h & (T | B))
		c = Qt::SizeVerCursor;
	setCursor(c);
}

void BoxCanvas::setBackgroundImage(const QImage &img)
{
	m_bgImage = img;
	update();
}
