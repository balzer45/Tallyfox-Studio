/*
 * Tallyfox Studio - the Production Clock window: time of day, show timer, time to the target
 * (Off air…) and the segment timer in big digits, with their controls underneath.
 */
#pragma once

#include <QLabel>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTimeEdit;

/* a label that can be clicked (the status bar clock) */
class ClickLabel : public QLabel {
	Q_OBJECT
public:
	using QLabel::QLabel;
signals:
	void clicked();

protected:
	void mouseReleaseEvent(QMouseEvent *e) override;
};

class ProductionClockWindow : public QWidget {
	Q_OBJECT
public:
	static void open(QWidget *parent);
	/* the status bar text: "SHOW 0:12:34   SEG 04:59   23:03:01" (rich text) */
	static QString statusText();

protected:
	void resizeEvent(QResizeEvent *e) override;
	void showEvent(QShowEvent *e) override;
	void hideEvent(QHideEvent *e) override;

private:
	explicit ProductionClockWindow(QWidget *parent);
	void tick();
	void load(); /* controls from the clock's settings */
	void fitFonts();

	QTimer m_timer;
	bool m_loading = false;

	QLabel *m_time = nullptr;
	QLabel *m_showCap = nullptr, *m_show = nullptr;
	QLabel *m_targetCap = nullptr, *m_target = nullptr;
	QLabel *m_segCap = nullptr, *m_seg = nullptr;
	QWidget *m_controls = nullptr;

	QPushButton *m_showStart = nullptr, *m_segStart = nullptr;
	QComboBox *m_auto = nullptr;
	QCheckBox *m_targetOn = nullptr, *m_clock24 = nullptr, *m_onTop = nullptr, *m_showControls = nullptr;
	QTimeEdit *m_targetTime = nullptr, *m_segLength = nullptr;
	QLineEdit *m_targetName = nullptr, *m_segName = nullptr;
	QSpinBox *m_targetWarn = nullptr, *m_segWarn = nullptr;
};
