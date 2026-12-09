/*
 * Flow layout (wraps widgets like text), adapted from the Qt examples (BSD licensed).
 */
#pragma once

#include <QLayout>
#include <QStyle>
#include <QWidget>

class FlowLayout : public QLayout {
public:
	FlowLayout(QWidget *parent, int margin, int hSpacing, int vSpacing)
		: QLayout(parent), m_h(hSpacing), m_v(vSpacing)
	{
		setContentsMargins(margin, margin, margin, margin);
	}
	~FlowLayout() override
	{
		while (QLayoutItem *item = takeAt(0))
			delete item;
	}
	void addItem(QLayoutItem *item) override { m_items.append(item); }
	int count() const override { return (int)m_items.size(); }
	QLayoutItem *itemAt(int i) const override { return m_items.value(i); }
	QLayoutItem *takeAt(int i) override { return (i >= 0 && i < m_items.size()) ? m_items.takeAt(i) : nullptr; }
	Qt::Orientations expandingDirections() const override { return {}; }
	bool hasHeightForWidth() const override { return true; }
	int heightForWidth(int w) const override { return doLayout(QRect(0, 0, w, 0), true); }
	void setGeometry(const QRect &r) override
	{
		QLayout::setGeometry(r);
		doLayout(r, false);
	}
	QSize sizeHint() const override { return minimumSize(); }
	QSize minimumSize() const override
	{
		QSize s;
		for (QLayoutItem *item : m_items)
			s = s.expandedTo(item->minimumSize());
		const QMargins m = contentsMargins();
		return s + QSize(m.left() + m.right(), m.top() + m.bottom());
	}

private:
	int doLayout(const QRect &rect, bool testOnly) const
	{
		int l, t, r, b;
		getContentsMargins(&l, &t, &r, &b);
		QRect eff = rect.adjusted(l, t, -r, -b);
		int x = eff.x(), y = eff.y(), lineH = 0;
		for (QLayoutItem *item : m_items) {
			if (item->widget() && !item->widget()->isVisibleTo(parentWidget()))
				continue;
			QSize sz = item->sizeHint();
			int nextX = x + sz.width() + m_h;
			if (nextX - m_h > eff.right() && lineH > 0) {
				x = eff.x();
				y = y + lineH + m_v;
				nextX = x + sz.width() + m_h;
				lineH = 0;
			}
			if (!testOnly)
				item->setGeometry(QRect(QPoint(x, y), sz));
			x = nextX;
			lineH = qMax(lineH, sz.height());
		}
		return y + lineH - rect.y() + b;
	}
	QList<QLayoutItem *> m_items;
	int m_h, m_v;
};
