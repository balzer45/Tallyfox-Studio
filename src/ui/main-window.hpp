/*
 * Tallyfox Studio - main switcher window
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
class QLineEdit;
class QPushButton;
class QToolButton;
class QSlider;
class QSpinBox;
class QScrollArea;
class QGridLayout;
class QHBoxLayout;
class QVBoxLayout;
/* right-click menu of every headphone button: the headphone device (one for all inputs and
 * buses) and the headphone level; anchor gets it, so its "pressed" look is cleared */
void attachHeadphoneMenu(class QAbstractButton *button);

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
	/* dB numbers beside the bars (0, -6, -12, -20...) */
	void setScale(bool on)
	{
		m_scale = on;
		updateGeometry();
		update();
	}
	/* the highest peak of the last 2 seconds, dBFS (-100 = silence) */
	float peakReadout() const { return m_readout; }
	/* a peak reached 0 dBFS in the last 3 seconds */
	bool clipped() const { return m_clipTicks > 0; }
	QSize sizeHint() const override { return {m_scale ? 32 : 14, 120}; }

protected:
	void paintEvent(QPaintEvent *) override;

private:
	bool m_scale = false;
	float m_readout = -100.0f;
	int m_readoutTicks = 0;
	int m_clipTicks = 0;
	std::shared_ptr<AudioLevels> m_levels;
	float m_l = -60, m_r = -60, m_holdL = -60, m_holdR = -60;
	int m_holdTicks = 0;
};

/* play / pause / seek bar for one media input (video and music files, playlists,
 * slideshows). Under an input tile it is two rows; under the Output display it is one
 * row headed by the input's name. */
class MediaTransport : public QWidget {
	Q_OBJECT
public:
	MediaTransport(const QString &key, bool wide, QWidget *parent = nullptr);
	QString key() const { return m_key; }
	void setKey(const QString &key);
	void refresh(); /* the input's type, name and loop setting */
	void tick();    /* position and play state */
	QString remaining() const { return m_remaining; }

private:
	QString m_key;
	bool m_wide;
	QLabel *m_title = nullptr;
	QLabel *m_left = nullptr;
	QPushButton *m_play, *m_prev, *m_next, *m_loop, *m_list;
	QPushButton *m_autoFirst, *m_autoNext; /* List inputs: green when on */
	class QHBoxLayout *m_btns = nullptr;
	class QHBoxLayout *m_modeRow = nullptr; /* under a List tile: Loop, Auto First, Auto Next */
	QLabel *m_item = nullptr; /* List inputs: "2/7  clip name" (under a tile) */
	bool m_isList = false;
	QSlider *m_seek;
	QLabel *m_elapsed;
	QString m_remaining;
	bool m_seeking = false;
};

/* one input in the input bar */
class InputTile : public QFrame {
	Q_OBJECT
public:
	InputTile(const QString &key, QWidget *parent = nullptr);
	QString key() const { return m_key; }
	/* still showing this source? (an input whose source was replaced gets a new tile) */
	bool builtFor(obs_source_t *source) const { return obs_weak_source_references_source(m_builtFor, source); }
	void refresh();
	void refreshTally();
	void refreshMedia();
	void setCollapsed(bool collapsed); /* hide the thumbnail; remembered per input */
	void setTileScale(double k);       /* bigger tile and text when the input area has room */

signals:
	void settingsRequested(const QString &key, int page = 0);

protected:
	void mousePressEvent(class QMouseEvent *) override;
	void mouseMoveEvent(class QMouseEvent *) override;

private:
	void contextMenu(const QPoint &pos);
	void startDrag();
	QPoint m_pressPos;
	bool m_dragArmed = false;
	QString m_key;
	OBSWeakSource m_builtFor;
	QLabel *m_title;
	QLabel *m_media;
	OMDisplay *m_display;
	QPushButton *m_ov[kMaxOverlayChannels];
	QPushButton *m_audio;
	MediaTransport *m_transport;
	bool m_nanny = false; /* a nanny cam: m_media shows its state */
	QString m_mediaCss;
	bool m_isMedia = false;

public:
	void refreshAudio(); /* green when the audio is going out */
};

/* one strip in the audio mixer */
class MixerStrip : public QFrame {
	Q_OBJECT
public:
	MixerStrip(const QString &key, QWidget *parent = nullptr);
	QString key() const { return m_key; }
	/* still showing this source? (an input whose source was replaced gets a new tile) */
	bool builtFor(obs_source_t *source) const { return obs_weak_source_references_source(m_builtFor, source); }
	void refresh();
	void tick();

signals:
	void settingsRequested(const QString &key, int page = 0);

private:
	void refreshMute(); /* speaker: green while heard, red and crossed out when muted */
	int m_muteState = -1;
	QString m_key;
	OBSWeakSource m_builtFor;
	QLabel *m_name;
	LevelMeter *m_meter;
	QSlider *m_fader;
	QPushButton *m_mute;
	QPushButton *m_afv;
	QPushButton *m_bus[kAudioBuses];
	QPushButton *m_hp;        /* headphones (pre-fader listen) */
	QPushButton *m_fx;        /* audio tools (lit when any is on) */
	QPushButton *m_more;      /* gain, auto gain, ducking, channels (lit when any is set) */
	QWidget *m_head;          /* name, status line, media buttons */
	QWidget *m_foot;          /* readouts, mute / AFV, buses, FX / 🎧 / ⋯ */
	QLabel *m_status;         /* "Gain +6 · Auto +2.1 · Music" */
	void refreshName();
	void refreshStatus();
	void showOptions(const QPoint &at);
	QLabel *m_peak;           /* peak readout (red when it clips) */
	QLabel *m_faderDb;        /* the fader's level in dB */
	int m_readoutTick = 0;
	bool m_compact = false;
	QWidget *m_mediaRow;      /* media inputs: play/pause, restart, time */
	QPushButton *m_play;
	QLabel *m_time;
	bool m_updating = false;

public:
	void refreshListen();
	void refreshMedia();
	void refreshFx();
	void setStripWidth(int w); /* the mixer fits the strips to its width */
	/* keep room for the media buttons when another strip has them (faders line up) */
	void setMediaRoom(bool room);
	bool isMedia() const { return !m_mediaRow->isHidden(); }
	int headHeight() const { return m_head->sizeHint().height(); }
	int footHeight() const { return m_foot->sizeHint().height(); }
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
	void layoutTiles(); /* tiles grow to fill the input area */
	void alignMixerFaders();

protected:
	bool eventFilter(QObject *obj, QEvent *ev) override;
	void resizeEvent(class QResizeEvent *ev) override;
	void keyPressEvent(class QKeyEvent *ev) override;

public:

public slots:
	void showAddInput();
	void showInputSettings(const QString &key, int page = 0);
	void showStreams();
	void showOutputs();
	void editOverlayPosition(int ch);
	void showTriggers();
	void showShortcuts();
	void showSettings();
	static void showUpdateDialog(QWidget *parent, bool fromMenu);
	/* "restart to install" when a download finishes; "installed ✓" (or what failed) after */
	static void connectUpdatePrompts();
	void showFunctionReference();

	/* files dropped on the window or a path list: inputs of the matching kind */
	void addInputsFromFiles(const QStringList &paths, int insertAt = -1);

protected:
	void closeEvent(QCloseEvent *) override;
	void showEvent(QShowEvent *) override;
	void dragEnterEvent(class QDragEnterEvent *) override;
	void dragMoveEvent(class QDragMoveEvent *) override;
	void dragLeaveEvent(class QDragLeaveEvent *) override;
	void dropEvent(class QDropEvent *) override;

private:
	/* where a drop at `windowPos` goes in the input bar: an index, or -1 when it's
	 * not over the input bar; `marker` gets the insertion line (container coordinates) */
	int dropIndexAt(const QPoint &windowPos, QRect *marker = nullptr) const;
	QWidget *m_dropMarker = nullptr;
	QWidget *buildTransitionPanel();
	QWidget *buildBottomBar();
	void buildMenus();
	void onTBar(int value);
	void tick();

	OMDisplay *m_preview;
	OMDisplay *m_program;
	/* media controls for what is on air, under the Output display */
	QWidget *m_pgMedia = nullptr;
	QVector<MediaTransport *> m_pgTransports;
	void refreshOutputMedia();
	QLabel *m_previewLabel;
	QLabel *m_programLabel;

	QPushButton *m_transBtn[4];
	QToolButton *m_transMenuBtn[4];
	QSpinBox *m_transDur[4];
	QPushButton *m_ovBtn[8];
	QPushButton *m_ftb;
	/* the buttons between Preview and Output, by id (quick, cut, t1-t4, ftb, ovl, ov1-ov8,
	 * tbar): each can be hidden (Settings: switcherHidden) */
	QHash<QString, QWidget *> m_switchItem;
	QScrollArea *m_switchScroll = nullptr;
	bool switcherShows(const QString &id) const;
	void applySwitcherButtons();
	void showSwitcherButtonsMenu(const QPoint &globalPos);
	void showOverlayMenu(int ch, const QPoint &globalPos);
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
	QLabel *m_busPeak[kAudioBuses] = {}; /* peak readouts over Master and the bus meters */
	QPushButton *m_busHp[kAudioBuses] = {}; /* headphones: listen to Master / bus */
	QSlider *m_busFader[kAudioBuses] = {};  /* Master / bus faders */
	QPushButton *m_busMute[kAudioBuses] = {};
	int m_busMuteState[kAudioBuses] = {-1, -1, -1, -1, -1, -1};
	void refreshBusLevels();
	/* the mixer: a header (hidden inputs, pop out), Master and the buses fixed on the left,
	 * the input strips scrolling beside them; it can be popped out into its own window */
	QWidget *m_mixerPane = nullptr;
	class QSplitter *m_mixerSplit = nullptr;
	QWidget *m_mixerWindow = nullptr;
	QToolButton *m_mixerPopBtn = nullptr;
	QPushButton *m_hiddenBtn = nullptr;
	bool m_showHiddenStrips = false;
	void setMixerPoppedOut(bool out);
	void refreshHiddenChip();
	/* bus columns show only for buses in use; strips share the mixer's width */
	void refreshBusColumns();
	void layoutMixerStrips();
	/* text grows with the window; tiles grow to fill the input area */
	void applyWindowScale();
	void setWindowScale(double s);
	double m_scale = 0.0;
	class QTimer *m_scaleTimer = nullptr;
	QScrollArea *m_mixerScroll = nullptr;
	QFrame *m_busFrame = nullptr;
	QWidget *m_busCol[kAudioBuses] = {};
	QWidget *m_busFoot[kAudioBuses] = {}; /* Master's and each bus's peak, mute and 🎧 */
	QLabel *m_masterHead = nullptr, *m_busHead = nullptr;
	bool m_alignQueued = false;
	uint32_t m_shownBuses = 0xffffffffu;
	bool m_layoutQueued = false;
	void refreshListen();
	QPushButton *m_multiBtn = nullptr;

	QPushButton *m_recBtn, *m_streamBtn, *m_extBtn, *m_vcamBtn;
	QPushButton *m_undoBtn = nullptr, *m_redoBtn = nullptr;
	bool undoKey(class QKeyEvent *ev); /* Ctrl/Cmd+Z, Ctrl/Cmd+Shift+Z, Ctrl+Y */
	void runUndo(bool redo);
	void refreshUndo();
	/* after the Record button's recording ends: a small file icon in the button that opens
	 * the folder the file went to */
	QToolButton *m_recFileBtn = nullptr;
	QString m_recLastFile;
	bool m_recWasActive = false;
	void showRecordedFile();
	void placeRecFileBtn();
	/* while the Record button records: its file name, which can be typed over (applied when it stops) */
	QFrame *m_recNameBox = nullptr;
	QLineEdit *m_recName = nullptr;
	QLabel *m_recNameExt = nullptr;
	QLabel *m_recNameHint = nullptr;
	QString m_recNameFile;      /* the file it shows */
	QString m_recNameDismissed; /* closed with × for this file */
	void buildRecNameBox();
	void updateRecNameBox();
	void placeRecNameBox();
	void revertRecName();
	QLabel *m_stats;
	QPushButton *m_lateSound = nullptr; /* OBS's audio buffering grew: sound runs behind */
	void explainLateSound();
	class ClickLabel *m_clock;
	QTimer m_timer;
	QVector<QPointer<ProjectorWindow>> m_projectors;
	int m_tickCount = 0;
};
