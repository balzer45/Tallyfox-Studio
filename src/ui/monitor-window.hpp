/*
 * Tallyfox Studio - monitor wall
 *
 * A window, which can be made fullscreen on any screen, that shows any number of sources and mixes
 * at once:
 *   - mixes: Program, Preview, Clean, Overlays only, Multiview
 *   - each overlay channel on its own
 *   - every external output (exactly what it carries: its feed and overlay channels)
 *   - every input, and any OBS scene or source
 * Each tile has tally, a status line and an audio meter, and a headphone button (solo / PFL).
 * The bottom strip has meters for every audio bus with a listen button each, and the headphone
 * controls (device, level, what you are hearing).
 *
 * Several monitor walls can be open at once; they are remembered between sessions.
 */
#pragma once

#include <obs.hpp>
#include <QFrame>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QWidget>
#include <memory>

class OMDisplay;
class LevelMeter;
class QLabel;
class QToolButton;
class QComboBox;
class QSlider;
class QGridLayout;
class QPushButton;
struct AudioLevels;

/* What can be shown in "everything" (Auto) mode */
enum MonitorCategory : int {
	MonMixes = 1,
	MonOverlays = 2,
	MonOutputs = 4,
	MonInputs = 8,
	MonObsScenes = 16,
	MonObsSources = 32,
	MonDefaultCategories = MonMixes | MonOverlays | MonOutputs | MonInputs,
};

class MonitorTile : public QFrame {
	Q_OBJECT
public:
	MonitorTile(const QString &mixId, QWidget *parent = nullptr);
	~MonitorTile() override;

	void setFeed(const QString &feed); /* "" = empty tile */
	QString feed() const { return m_feed; }
	void refresh();      /* re-resolve the picture and the labels */
	void refreshListen();
	void tick();         /* meters */
	/* large / enlarged tiles draw every frame, the rest at the thumbnail frame rate */
	void setLarge(bool large);

	/* what the headphone button listens to for this feed ("" if nothing) */
	static QString listenTargetFor(const QString &feed);

signals:
	void pickRequested(const QPoint &globalPos);
	void zoomRequested();

private:
	void setMeterSource(obs_source_t *src);

	QString m_mixId;
	QString m_feed;
	QLabel *m_name;
	QLabel *m_status;
	QToolButton *m_listen;
	OMDisplay *m_display;
	LevelMeter *m_meter;
	/* own meter for OBS sources (inputs and buses have theirs already) */
	obs_volmeter_t *m_volmeter = nullptr;
	OBSWeakSource m_meterSource;
	std::shared_ptr<AudioLevels> m_ownLevels;
};

class MonitorWindow : public QWidget {
	Q_OBJECT
public:
	explicit MonitorWindow(int id, QWidget *parent = nullptr);
	~MonitorWindow() override;

	int id() const { return m_id; }
	void save(obs_data_t *data) const;
	void load(obs_data_t *data);
	void showOnScreen(int screen); /* -1: windowed */

	void rebuild();    /* the list of tiles may have changed */
	void refreshAll(); /* sources may have changed */
	void releaseAll(); /* drop every private mix (scene collection is going away) */

	/* layouts: "auto", "<cols>x<rows>", "1+5", "2+8", "1+12" */
	static QStringList layoutIds();
	static QString layoutLabel(const QString &id);
	static QStringList allFeeds(int categories); /* everything that can be monitored */

signals:
	void stateChanged();

protected:
	void keyPressEvent(class QKeyEvent *) override;
	void closeEvent(class QCloseEvent *) override;

private:
	struct Cell {
		int row, col, rowSpan, colSpan;
	};
	QList<Cell> cellsFor(const QString &layout, int count, int *rows, int *cols) const;
	QStringList currentFeeds() const;
	void pick(int index, const QPoint &globalPos);
	void setLayoutId(const QString &id);
	void toggleZoom(int index);
	void tick();
	void refreshHeadphones();
	void buildAudioStrip(class QHBoxLayout *h);

	int m_id;
	QString m_layout = "auto";
	int m_categories = MonDefaultCategories;
	QStringList m_feeds; /* manual layouts */
	int m_zoomed = -1;
	int m_screen = -1;

	QWidget *m_gridHost;
	QGridLayout *m_grid;
	QList<MonitorTile *> m_tiles;
	QStringList m_shown; /* feeds the tiles were built for */
	QComboBox *m_layoutCombo;
	QPushButton *m_catBtn;
	QWidget *m_toolbar;
	QWidget *m_audio;
	QTimer m_meterTimer;
	QTimer m_refreshTimer;

	/* audio strip */
	QList<LevelMeter *> m_busMeters;
	QList<QToolButton *> m_busListen;
	QLabel *m_hearing;
	QComboBox *m_device;
	QSlider *m_volume;
	LevelMeter *m_hpMeter;
	bool m_updatingUi = false;
};

/* Keeps track of the open monitor walls, saves them in the plugin config folder and reopens
 * them at startup. */
class MonitorManager : public QObject {
	Q_OBJECT
public:
	static MonitorManager *instance();
	static void destroyInstance();

	MonitorWindow *open(int screen = -1); /* new wall */
	bool raiseAny();        /* bring an open wall to the front; false if none is open */
	void closeWindows();    /* close every wall (the user's choice: remembered as closed) */
	void restore();         /* reopen the walls that were open last time, and the headphones */
	void refreshAll();
	void collectionCleanup(); /* the engine is about to shut down */
	void closeAll();        /* OBS is exiting: save, then close */
	void save();
	int count() const { return (int)m_windows.size(); }
	/* between a collection cleanup and the next restore: windows keep what they show and
	 * rebuild nothing (no displays torn down and made again while OBS is closing) */
	bool suspended() const { return m_suspended; }

private:
	MonitorManager() = default;
	void adopt(MonitorWindow *w);
	QList<QPointer<MonitorWindow>> m_windows;
	int m_nextId = 1;
	bool m_closing = false;
	bool m_restored = false;
	bool m_suspended = false;
	QTimer *m_saveTimer = nullptr;
	void scheduleSave();
};

#define MONITORS MonitorManager::instance()
