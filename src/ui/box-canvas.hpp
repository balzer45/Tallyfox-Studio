/*
 * Tallyfox Studio - drag-and-drop editor for boxes on the canvas
 * (layer positions, overlay picture-in-picture boxes)
 */
#pragma once

#include <QWidget>
#include <QRectF>
#include <QColor>
#include <QImage>
#include <QString>
#include <vector>

class BoxCanvas : public QWidget {
	Q_OBJECT
public:
	struct Box {
		QString label;
		QRectF rect; /* normalized canvas units, top-left origin */
		QColor color;
		bool enabled = true;
		bool used = true; /* unused boxes are not drawn */
	};

	explicit BoxCanvas(QWidget *parent = nullptr);

	void setAspect(double aspect);
	void setBackgroundLabel(const QString &text);
	void setBackgroundImage(const QImage &img); /* drawn under the boxes; boxes become outlines */
	void setBoxes(const std::vector<Box> &boxes);
	const std::vector<Box> &boxes() const { return m_boxes; }
	void setBox(int i, const Box &b);
	void setRect(int i, const QRectF &r);
	int selected() const { return m_sel; }
	void setSelected(int i);
	void setSnap(bool on) { m_snap = on; }

	QSize sizeHint() const override { return {640, 360}; }
	bool hasHeightForWidth() const override { return true; }
	int heightForWidth(int w) const override { return (int)(w / m_aspect); }

	static QColor colorFor(int i);

signals:
	void selectionChanged(int index);
	void rectChanging(int index, const QRectF &rect); /* while dragging */
	void rectChanged(int index, const QRectF &rect);  /* drag finished */

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *) override;
	void mouseMoveEvent(QMouseEvent *) override;
	void mouseReleaseEvent(QMouseEvent *) override;
	void keyPressEvent(QKeyEvent *) override;

private:
	enum Handle { None = 0, Move = 1, L = 2, R = 4, T = 8, B = 16 };
	QRectF canvasRect() const;
	QRectF toWidget(const QRectF &n) const;
	QPointF toNorm(const QPointF &p) const;
	int hitHandle(const QRectF &wr, const QPointF &p) const;
	double snap(double v, const std::vector<double> &targets, double tol, bool &hit) const;
	void updateCursor(const QPointF &p);

	std::vector<Box> m_boxes;
	int m_sel = -1;
	double m_aspect = 16.0 / 9.0;
	QString m_bgLabel;
	QImage m_bgImage;
	bool m_snap = true;

	int m_drag = None;
	QPointF m_pressNorm;
	QRectF m_pressRect;
	std::vector<double> m_guidesX, m_guidesY; /* drawn while snapping */
};
