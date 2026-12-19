/*
 * Tallyfox Studio - Title Studio: the title designer
 *
 * A canvas that shows the title as it will look (drag, resize with snapping guides, double-click
 * text to type on it), a layers panel (front at the top; eye and lock), an inspector grouped by
 * what it changes, a toolbar (insert, undo / redo, align, order, templates) and a template
 * gallery. Every change shows on the title input straight away (live, if it is on air).
 */
#pragma once

#include <QDialog>
#include <QList>
#include <QPointer>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <functional>
#include <vector>

#include "../title-doc.hpp"

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimeEdit;
class QVBoxLayout;
class TitleStudio;

/* a colour swatch button: a popup of swatches, transparent (optional) and a full picker */
class ColorSwatchButton : public QToolButton {
	Q_OBJECT
public:
	ColorSwatchButton(bool allowNone, QWidget *parent);
	void setColor(const QColor &c);
	QColor color() const { return m_color; }
signals:
	void colorPicked(const QColor &c);

private:
	void pick(const QColor &c);
	QColor m_color;
	bool m_allowNone;
};

/* the layers list: front at the top, eye and lock columns, drag to reorder */
class LayerTree : public QTreeWidget {
	Q_OBJECT
public:
	explicit LayerTree(QWidget *parent);
signals:
	void moved(int fromRow, int toRow);

protected:
	void dropEvent(QDropEvent *e) override;
};

class StudioCanvas : public QWidget {
	Q_OBJECT
public:
	explicit StudioCanvas(TitleStudio *studio);
	void docChanged();                /* repaint (element pictures are re-drawn when they change) */
	void setBackgroundMode(int mode); /* 0 checks, 1 dark, 2 light, 3 green */
	void setSafeAreas(bool on);
	void setSnapping(bool on) { m_snap = on; }
	void zoomFit();
	void setZoom(double z); /* 1 = 100 % */
	double scale() const;
	void editText(int index); /* type on the canvas */
	void finishTextEdit(bool keep);
	QPointF viewCentreDoc() const;

signals:
	void zoomChanged();
	void statusText(const QString &text);

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *) override;
	void mouseMoveEvent(QMouseEvent *) override;
	void mouseReleaseEvent(QMouseEvent *) override;
	void mouseDoubleClickEvent(QMouseEvent *) override;
	void wheelEvent(QWheelEvent *) override;
	void keyPressEvent(QKeyEvent *) override;
	void keyReleaseEvent(QKeyEvent *) override;
	void contextMenuEvent(QContextMenuEvent *) override;
	void dragEnterEvent(QDragEnterEvent *) override;
	void dropEvent(QDropEvent *) override;
	void leaveEvent(QEvent *) override;
	bool eventFilter(QObject *o, QEvent *e) override;

private:
	enum Handle { HNone = 0, HL = 1, HR = 2, HT = 4, HB = 8 };
	enum Drag { DNone, DMove, DResize, DRubber, DPan };
	QRectF docRectW() const;
	QPointF toDoc(const QPointF &w) const;
	QRectF toW(const QRectF &d) const;
	int hitElement(const QPointF &w) const;
	int hitHandle(const QPointF &w) const;
	QRectF selectionBounds() const;
	const QImage &elementImage(int i);
	void snapMove(QRectF &r);
	void snapResize(QRectF &r, int handle);
	void showStatus(const QString &extra = QString());

	TitleStudio *m_s;
	double m_zoom = 0; /* 0 = fit */
	QPointF m_pan;
	int m_bgMode = 0;
	bool m_safe = false, m_snap = true, m_space = false;

	struct Cached {
		QString key;
		QImage img;
	};
	std::vector<Cached> m_cache;

	int m_drag = DNone, m_handle = HNone, m_hover = -1;
	QPointF m_pressW, m_pressDoc, m_panStart;
	std::vector<QRectF> m_startRects;
	QRectF m_rubber;
	QList<int> m_rubberBase;
	std::vector<double> m_guideX, m_guideY;
	bool m_moved = false;

	QPlainTextEdit *m_inline = nullptr;
	int m_inlineIdx = -1;
};

class TitleStudio : public QDialog {
	Q_OBJECT
public:
	static void open(const QString &inputKey, QWidget *parent);
	~TitleStudio() override;

	/* for the canvas */
	TitleDoc &doc() { return m_doc; }
	const QList<int> &selection() const { return m_sel; }
	void setSelection(const QList<int> &sel);
	int primary() const { return m_sel.isEmpty() ? -1 : m_sel.last(); }
	QString liveText(int index, QColor *color) const;
	void changed(bool commitNow = false); /* the doc changed: show it, apply it, undo point */
	void commit();
	void undo();
	void redo();
	void copy();
	void paste();
	void duplicate();
	void removeSelected();
	void reorder(int mode); /* 0 front, 1 forward, 2 backward, 3 back */
	void align(int mode);   /* 0 left 1 centre 2 right 3 top 4 middle 5 bottom */
	void distribute(bool horizontal);
	void insert(TitleElement::Type type, const QPointF &at = QPointF(-1, -1));
	void insertImage(const QString &file, const QPointF &at);
	void toggleLock();
	void toggleVisible();
	void editContent(int index); /* double-click: type, browse, ... */
	QMenu *alignMenu(QWidget *parent);
	bool isLive() const;

private:
	TitleStudio(const QString &inputKey, QWidget *parent);
	void build();
	QWidget *buildToolbar();
	QWidget *buildInspector();
	void rebuildLayers();
	void loadInspector();
	void edit(const std::function<void(TitleElement &)> &fn, bool allSelected = true);
	void apply();
	void pollLive();
	void refreshLiveBadge();
	void showTemplates();
	void playAnimation(bool in);
	struct obs_source *source() const;

	QString m_key;
	TitleDoc m_doc;
	QList<int> m_sel;
	bool m_loading = false;
	QTimer m_applyTimer, m_commitTimer, m_clockTimer;
	QString m_lastApplied, m_lastCommitted;
	std::vector<QString> m_undo, m_redo;

	StudioCanvas *m_canvas = nullptr;
	LayerTree *m_layers = nullptr;
	QLabel *m_live = nullptr, *m_status = nullptr, *m_inspTitle = nullptr;
	QComboBox *m_zoom = nullptr;
	QList<QAction *> m_needSel, m_needMulti, m_needThree;
	QAction *m_undoAct = nullptr, *m_redoAct = nullptr;

	/* inspector */
	QWidget *m_empty = nullptr;
	QWidget *m_secContent = nullptr, *m_secText = nullptr, *m_secFill = nullptr, *m_secLayout = nullptr,
		*m_secAnim = nullptr;
	QLineEdit *m_name = nullptr;
	QPlainTextEdit *m_text = nullptr;
	QLabel *m_bound = nullptr; /* "filled by data source …" */
	QWidget *m_textRow = nullptr, *m_formatRow = nullptr, *m_cdRow = nullptr, *m_prodRow = nullptr,
		*m_imageRow = nullptr, *m_tickerRow = nullptr;
	QComboBox *m_format = nullptr, *m_prodItem = nullptr;
	QCheckBox *m_phaseColors = nullptr;
	QTimeEdit *m_cdLength = nullptr;
	QCheckBox *m_cdUp = nullptr;
	QLineEdit *m_image = nullptr;
	QFontComboBox *m_font = nullptr;
	QSpinBox *m_size = nullptr;
	QToolButton *m_bold = nullptr, *m_italic = nullptr, *m_align[3] = {}, *m_valign[3] = {};
	QCheckBox *m_shrink = nullptr, *m_shadow = nullptr;
	QSpinBox *m_scroll = nullptr;
	ColorSwatchButton *m_color = nullptr, *m_fill = nullptr, *m_outline = nullptr;
	QSpinBox *m_outlineW = nullptr, *m_radius = nullptr, *m_padding = nullptr;
	QSlider *m_opacity = nullptr;
	QLabel *m_opacityLabel = nullptr;
	QSpinBox *m_x = nullptr, *m_y = nullptr, *m_w = nullptr, *m_h = nullptr;
	QComboBox *m_animIn = nullptr, *m_animOut = nullptr;
	QSpinBox *m_animMs = nullptr, *m_delay = nullptr;
};
