/*
 * OpenMix Studio - main switcher window (vMix-style layout)
 */
#pragma once

#include <QMainWindow>
#include <QWidget>
#include "../engine.hpp"
#include <QFrame>
#include <QTimer>
#include <QPointer>
#include <QVector>
#include <QHash>
#include <memory>

class QLabel;
class QPushButton;
class QToolButton;
class QSlider;
class QSpinBox;
class QScrollArea;
class QGridLayout;
class QHBoxLayout;
class QVBoxLayout;
class OMDisplay;
struct AudioLevels;

/* simple stereo peak meter */
class LevelMeter : public QWidget {
	Q_OBJECT
public:
	explicit LevelMeter(QWidget *parent = nullptr);
	void setLevels(std::shared_ptr<AudioLevels> levels)
	{
		if (levels == m_levels)
			return;
		m_levels = std::move(levels);
		update();
	}
	void tick();
	QSize sizeHint() const override { return {14, 120}; }

protected:
	void paintEvent(QPaintEvent *) override;

private:
	std::shared_ptr<AudioLevels> m_levels;
	float m_l = -60, m_r = -60, m_holdL = -60, m_holdR = -60;
	int m_holdTicks = 0;
};

/* one input in the input bar */
class InputTile : public QFrame {
	Q_OBJECT
public:
	InputTile(const QString &key, QWidget *parent = nullptr);
	QString key() const { return m_key; }
	void refresh();
	void refreshTally();
	void refreshMedia();

signals:
	void settingsRequested(const QString &key);

private:
	void contextMenu(const QPoint &pos);
	QString m_key;
	QLabel *m_title;
	QLabel *m_media;
	OMDisplay *m_display;
	QPushButton *m_ov[4];
	QPushButton *m_audio;
	QPushButton *m_loop;
};

/* one strip in the audio mixer */
class MixerStrip : public QFrame {
	Q_OBJECT
public:
	MixerStrip(const QString &key, QWidget *parent = nullptr);
	QString key() const { return m_key; }
	void refresh();
	void tick();

private:
	QString m_key;
	QLabel *m_name;
	LevelMeter *m_meter;
	QSlider *m_fader;
	QPushButton *m_mute;
	QPushButton *m_afv;
	QPushButton *m_bus[kAudioBuses];
	bool m_updating = false;
};

/* fullscreen / windowed output of any feed (multiview, program...) */
class ProjectorWindow : public QWidget {
	Q_OBJECT
public:
	ProjectorWindow(const QString &feed, int screen, QWidget *parent = nullptr);
	void refreshSource();

protected:
	void keyPressEvent(class QKeyEvent *) override;
	void mouseDoubleClickEvent(class QMouseEvent *) override;

private:
	QString m_feed;
	OMDisplay *m_display;
};

class OpenMixWindow : public QMainWindow {
	Q_OBJECT
public:
	explicit OpenMixWindow(QWidget *parent = nullptr);
	~OpenMixWindow() override;

	void rebuildInputs();
	void refreshTally();
	void refreshTransitions();
	void refreshStatus();
	void openProjector(const QString &feed, int screen);

public slots:
	void showAddInput();
	void showInputSettings(const QString &key);
	void showOutputs();
	void showTriggers();
	void showShortcuts();
	void showSettings();
	void showFunctionReference();

protected:
	void closeEvent(QCloseEvent *) override;

private:
	QWidget *buildTransitionPanel();
	QWidget *buildBottomBar();
	void buildMenus();
	void onTBar(int value);
	void tick();

	OMDisplay *m_preview;
	OMDisplay *m_program;
	QLabel *m_previewLabel;
	QLabel *m_programLabel;

	QPushButton *m_transBtn[4];
	QToolButton *m_transMenuBtn[4];
	QSpinBox *m_transDur[4];
	QPushButton *m_ovBtn[8];
	QHBoxLayout *m_ovLayout;
	QPushButton *m_ftb;
	QSlider *m_tbar;
	bool m_tbarInverted = false;
	bool m_tbarUpdating = false;

	QWidget *m_inputContainer;
	QGridLayout *m_inputGrid;
	QScrollArea *m_inputScroll;
	QVector<InputTile *> m_tiles;

	QWidget *m_mixerContainer;
	QHBoxLayout *m_mixerLayout;
	QVector<MixerStrip *> m_strips;
	LevelMeter *m_masterMeter;
	LevelMeter *m_busMeters[kAudioBuses] = {};
	QPushButton *m_multiBtn = nullptr;

	QPushButton *m_recBtn, *m_streamBtn, *m_extBtn, *m_vcamBtn;
	QLabel *m_stats;
	QLabel *m_clock;
	QTimer m_timer;
	QVector<QPointer<ProjectorWindow>> m_projectors;
	int m_tickCount = 0;
};
