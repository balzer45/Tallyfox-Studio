/*
 * Tallyfox Studio - dialogs
 */
#pragma once

#include "../outputs.hpp"
#include <QPointer>

#include <QDialog>
#include <QString>
#include <QVector>
#include "../triggers.hpp"
#include <obs.hpp>
#include <functional>
#include <vector>

struct ExternalOutput;
/* NDI source names seen on the network (via DistroAV); safe to call repeatedly */
QStringList ndiSourceNames();
/* call once at plugin unload */
void releaseNdiBrowser();

class QListWidget;
class QStackedWidget;
class QLineEdit;
class QComboBox;
class QTableWidget;
class QCheckBox;
class QSpinBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QTreeWidget;
class BoxCanvas;

/* ---- Add Input (category list) ---- */
class AddInputDialog : public QDialog {
	Q_OBJECT
public:
	explicit AddInputDialog(QWidget *parent = nullptr);

private:
	void onCategory(int row);
	void refreshNdi();
	void accept() override;

	QListWidget *m_categories;
	QStackedWidget *m_pages;
	QLineEdit *m_title;
	/* per-category widgets */
	QComboBox *m_ndiSource;
	QLineEdit *m_file;
	QLineEdit *m_url;
	QLineEdit *m_streamUrl;
	QPlainTextEdit *m_text;
	QComboBox *m_gtTemplate = nullptr;
	int m_gtPage = -1;
	QLineEdit *m_color;
	QComboBox *m_otherType;
	QComboBox *m_typeCombo; /* for categories with several platform types */
	/* call (remote guest) page */
	QLineEdit *m_callGuest = nullptr;
	QCheckBox *m_callPassword = nullptr;
	QCheckBox *m_callReturn = nullptr;
	QComboBox *m_callReturnFeed = nullptr;
	QComboBox *m_callBus = nullptr;
	QCheckBox *m_callMixMinus = nullptr;
	/* phone camera */
	QLineEdit *m_phoneName = nullptr;
	QCheckBox *m_phonePassword = nullptr;
	QCheckBox *m_phoneFront = nullptr;
	QComboBox *m_phoneQuality = nullptr;
	int m_replayPage = -1;
	QComboBox *m_replayFeed = nullptr;
	QSpinBox *m_replayBuffer = nullptr;
	QSpinBox *m_replayLength = nullptr;
	QComboBox *m_replaySpeed = nullptr;
	QCheckBox *m_replayAir = nullptr;
	QCheckBox *m_replayBack = nullptr;
	int m_scorePage = -1;
	QLineEdit *m_sbHome = nullptr;
	QLineEdit *m_sbAway = nullptr;
	QSpinBox *m_sbClock = nullptr;
	QLineEdit *m_sbPeriod = nullptr;
	int m_clockPage = -1;
	QComboBox *m_clockLayout = nullptr;
	int m_jinglePage = -1;
	QLineEdit *m_jingleFolder = nullptr;
	/* list page */
	QListWidget *m_listFiles = nullptr;
	QString m_listFolder;
	QCheckBox *m_listFollow = nullptr;
	QCheckBox *m_listAutoNext = nullptr;
	QCheckBox *m_listAutoFirst = nullptr;
	int m_listPage = -1;
	QLabel *m_hint;
	struct Category {
		QString name;
		QStringList types; /* candidate obs source ids, first available wins */
		int page;
	};
	QVector<Category> m_cats;
};

/* ---- Input settings: general + 10 layers ---- */
class InputSettingsDialog : public QDialog {
	Q_OBJECT
public:
	/* List: List inputs only. NannyCam: inputs with a moving picture (cameras, NDI, videos...) */
	enum Page { General = 0, Layers = 1, Triggers = 2, List = 3, NannyCam = 4 };
	InputSettingsDialog(const QString &key, QWidget *parent = nullptr, int page = General);

private:
	QWidget *buildLayersPage(QWidget *parent);
	QWidget *buildNannyCamPage(QWidget *parent);
	void refreshLayerList();
	void refreshCanvas();
	void selectLayer(int layer);
	void loadLayerEditor();
	void applyLayerRect();
	void applyLayerCrop();
	void swapLayers(int a, int b);
	QString m_key;
	QLineEdit *m_title;
	QCheckBox *m_alwaysOn;
	QCheckBox *m_overlayAudio;
	QDoubleSpinBox *m_zoom, *m_panX, *m_panY;
	/* layers page */
	QListWidget *m_layerList = nullptr;
	BoxCanvas *m_canvas = nullptr;
	QWidget *m_layerEditor = nullptr;
	QComboBox *m_layerInput = nullptr;
	QCheckBox *m_layerOn = nullptr;
	QDoubleSpinBox *m_rect[4] = {};
	QSpinBox *m_crop[4] = {};
	int m_layer = 0;
	bool m_loading = false;
};

/* A remote guest: invite link, return feed, reconnect / hang up */
class CallDialog : public QDialog {
	Q_OBJECT
public:
	CallDialog(const QString &inputKey, QWidget *parent = nullptr);

private:
	void refresh();
	QString m_key;
	QLineEdit *m_invite;
	QLineEdit *m_returnLink;
	QLabel *m_returnStatus;
	QPushButton *m_returnBtn;
	QComboBox *m_feed;
	QComboBox *m_bus;
	QCheckBox *m_mixMinus = nullptr;
};

/* A phone used as a camera: a QR code to scan, and the link */
class PhoneCameraDialog : public QDialog {
	Q_OBJECT
public:
	PhoneCameraDialog(const QString &inputKey, QWidget *parent = nullptr);

private:
	void rebuild();
	QString m_key;
	QLabel *m_qr;
	QLineEdit *m_link;
};

/* Custom picture-in-picture box for an overlay channel */
class OverlayPositionDialog : public QDialog {
	Q_OBJECT
public:
	OverlayPositionDialog(int channel, QWidget *parent = nullptr);

private:
	void apply();
	int m_ch;
	BoxCanvas *m_canvas;
	QDoubleSpinBox *m_rect[4];
	bool m_loading = false;
};

/* ---- External outputs ---- */
class OutputsDialog : public QDialog {
	Q_OBJECT
public:
	/* External: SDI / HDMI / screens / NDI (the External button); Stream: the internet
	 * streams (the Stream button) */
	explicit OutputsDialog(ExternalOutputManager::Group group, QWidget *parent = nullptr);

private:
	void reload();
	void editOutput(const QString &id);
	QString selectedId() const;
	ExternalOutputManager::Group m_group;
	QTableWidget *m_table;
	QLabel *m_obsStatus = nullptr;
	bool m_reloading = false;
};

/* Where a recording goes and what its file is called, the same everywhere a recording is set
 * up: a folder, a name, what is added to the name (the date and time, a take number that counts
 * up, or nothing) and the format, with the next file shown. Kept as the recorder's "target"
 * template and "number" flag. fixedName: every file is named after what it records (Program,
 * Camera 1, an output's name) - MultiCorder. */
class RecordFileWidget : public QWidget {
public:
	RecordFileWidget(obs_data_t *s, bool fixedName, std::function<QString()> previewName,
			 QWidget *parent = nullptr);
	void load(obs_data_t *s);
	void save(obs_data_t *s) const;
	void refreshPreview();

private:
	QString composeTarget() const;
	bool m_fixedName = false;
	std::function<QString()> m_previewName;
	QLineEdit *m_folder = nullptr;
	QLineEdit *m_fileName = nullptr;
	QComboBox *m_addTo = nullptr;
	QSpinBox *m_take = nullptr;
	QWidget *m_takeRow = nullptr;
	QComboBox *m_format = nullptr;
	QLabel *m_next = nullptr;
};

/* video + audio encoder settings (used for streams, recorders and each output's own recording) */
class EncodingPanel : public QWidget {
	Q_OBJECT
public:
	EncodingPanel(obs_data_t *settings, QWidget *parent = nullptr);
	void save(obs_data_t *settings) const;

private:
	void refreshEncoderOptions();
	void refreshRateControl();
	QComboBox *m_venc = nullptr;
	QComboBox *m_rc = nullptr;
	QSpinBox *m_vbitrate = nullptr;
	QSpinBox *m_vmax = nullptr;
	QSpinBox *m_vbuf = nullptr;
	QSpinBox *m_cq = nullptr;
	QSpinBox *m_keyint = nullptr;
	QComboBox *m_profile = nullptr;
	QComboBox *m_preset = nullptr;
	QComboBox *m_tune = nullptr;
	QSpinBox *m_bframes = nullptr;
	QComboBox *m_scale = nullptr;
	QLineEdit *m_vopts = nullptr;
	QComboBox *m_aenc = nullptr;
	QComboBox *m_abitrate = nullptr;
	QString m_savedProfile, m_savedPreset, m_savedTune;
};

class OutputEditDialog : public QDialog {
	Q_OBJECT
public:
	OutputEditDialog(const QString &id, QWidget *parent = nullptr);
	void accept() override;
	void showRecordingTab(); /* open on the File (recorder) or Recording tab */
	void hideButtons();      /* embedded where the host window saves it (calls accept()) */

private:
	void fillDecklinkModes();
	void buildStreamTab(class QTabWidget *tabs, obs_data_t *s);
	void buildRecordTab(class QTabWidget *tabs, obs_data_t *s);
	void buildEncodingTab(class QTabWidget *tabs, obs_data_t *s);
	void writeStreamSettings(obs_data_t *s) const;

	QString m_id;
	QString m_kind;
	class QDialogButtonBox *m_buttons = nullptr;
	QLineEdit *m_name;
	QComboBox *m_feed;
	QCheckBox *m_autoStart;
	QCheckBox *m_ownMix;
	std::vector<QCheckBox *> m_ovChecks;
	QWidget *m_ovWidget = nullptr;
	QLabel *m_ovRowLabel = nullptr;
	/* decklink */
	QComboBox *m_device = nullptr;
	QComboBox *m_mode = nullptr;
	QComboBox *m_keyer = nullptr;
	/* display */
	QComboBox *m_screen = nullptr;
	QComboBox *m_screenMode = nullptr;  /* "" = the system's, "project", or a mode key */
	QComboBox *m_soundDevice = nullptr; /* "" = no sound */
	QLabel *m_modeHint = nullptr;
	void fillScreenModes();
	/* ndi */
	QLineEdit *m_ndiName = nullptr;
	QLineEdit *m_ndiGroups = nullptr;
	/* legacy ffmpeg / record */
	QLineEdit *m_target = nullptr;
	QComboBox *m_format = nullptr;
	QSpinBox *m_ffBitrate = nullptr;
	RecordFileWidget *m_file = nullptr; /* a recorder's file */
	QLineEdit *m_muxer = nullptr;
	/* stream destination */
	QComboBox *m_protocol = nullptr;
	QLineEdit *m_server = nullptr;
	QLineEdit *m_key = nullptr;
	QLabel *m_keyLabel = nullptr;
	QCheckBox *m_keyShow = nullptr;
	class QGroupBox *m_srtBox = nullptr;
	QComboBox *m_srtMode = nullptr;
	QSpinBox *m_srtLatency = nullptr;
	QLineEdit *m_srtPass = nullptr;
	QComboBox *m_srtKeyLen = nullptr;
	QLineEdit *m_srtStreamId = nullptr;
	QCheckBox *m_reconnect = nullptr;
	QSpinBox *m_retryDelay = nullptr;
	QSpinBox *m_maxRetries = nullptr;
	QLabel *m_urlPreview = nullptr;
	/* encoding */
	EncodingPanel *m_enc = nullptr;
	/* audio buses */
	QComboBox *m_audioBus = nullptr;      /* single-bus outputs */
	QCheckBox *m_audioFollow = nullptr;   /* "audio_input": apply the input's fader and mute */
	std::vector<QCheckBox *> m_busChecks; /* recorder outputs: one track per bus */
	/* this output's own recording */
	void buildRecordingTab(class QTabWidget *tabs, ExternalOutput *o);
	QCheckBox *m_recAuto = nullptr;
	QCheckBox *m_recShared = nullptr;
	RecordFileWidget *m_recFile = nullptr;
	QLineEdit *m_recMuxer = nullptr;
	std::vector<QCheckBox *> m_recBusChecks;
	EncodingPanel *m_recEnc = nullptr;
};

/* ---- the Record button's settings (right-click it): which output it records, and that
 * output's recording settings ---- */
class RecordSettingsDialog : public QDialog {
	Q_OBJECT
public:
	explicit RecordSettingsDialog(QWidget *parent = nullptr);

private:
	void fillTargets();
	void showTarget(const QString &target);
	QComboBox *m_target = nullptr;
	QLabel *m_note = nullptr;
	QWidget *m_holder = nullptr;
	QPointer<OutputEditDialog> m_editor;
	class QDialogButtonBox *m_obsButtons = nullptr;
};

/* MultiCorder (the gear on the MultiCorder button): what it records (pictures, outputs, inputs)
 * and its one folder, naming and quality for all of them */
class MultiCorderDialog : public QDialog {
	Q_OBJECT
public:
	explicit MultiCorderDialog(QWidget *parent = nullptr);
	void reject() override;

private:
	void reload();
	void refreshStatus();
	void saveFiles();
	void itemToggled(class QTreeWidgetItem *it);
	void setAllInputs(bool on);
	QTreeWidget *m_tree = nullptr;
	QStringList m_rowKeys; /* the rows shown, to update them in place */
	QLabel *m_status = nullptr;
	class QPushButton *m_startBtn = nullptr;
	RecordFileWidget *m_files = nullptr;
	EncodingPanel *m_enc = nullptr;
	bool m_filling = false;
};

/* ---- Triggers ---- */
class TriggersDialog : public QDialog {
	Q_OBJECT
public:
	/* inputKey: show and create only that input's own triggers. embedded: used as a page
	 * inside another dialog (no Close button) */
	explicit TriggersDialog(QWidget *parent = nullptr, const QString &inputKey = QString(), bool embedded = false);
	void save();

private:
	void reloadList();
	void loadEditor(const QString &id);
	Trigger editorToTrigger() const;
	void updateHints();
	void addActionRow(const TriggerAction &a);
	void addConditionRow(const TriggerCondition &c);

	QListWidget *m_list;
	QString m_currentId;
	QLineEdit *m_name;
	QCheckBox *m_enabled;
	QCheckBox *m_yield;
	QComboBox *m_event;
	QComboBox *m_input;
	QLineEdit *m_param;
	QLineEdit *m_param2;
	QLabel *m_paramLabel;
	QLabel *m_param2Label;
	QTableWidget *m_conditions;
	QTableWidget *m_actions;
	QLabel *m_functionHelp;
	QString m_inputFilter;
};

/* ---- every trigger as a Companion / Stream Deck button ---- */
class CompanionDialog : public QDialog {
	Q_OBJECT
public:
	explicit CompanionDialog(QWidget *parent = nullptr);
};

/* ---- Shortcuts ---- */
class ShortcutsDialog : public QDialog {
	Q_OBJECT
public:
	explicit ShortcutsDialog(QWidget *parent = nullptr);
	void accept() override;

private:
	void addRow(const struct Shortcut &s);
	QTableWidget *m_table;
};

/* ---- MIDI controllers ---- */
class MidiDialog : public QDialog {
	Q_OBJECT
public:
	explicit MidiDialog(QWidget *parent = nullptr);
	~MidiDialog() override;
	void accept() override;

private:
	void fillDevices();
	void addRow(const struct MidiMapping &m);
	void startLearn(class QPushButton *btn);
	void updateRow(int row);
	QListWidget *m_devices;
	QCheckBox *m_feedback, *m_pickup;
	QLabel *m_last;
	QTableWidget *m_table;
	QPushButton *m_learning = nullptr;
};

/* ---- Settings ---- */
class SettingsDialog : public QDialog {
	Q_OBJECT
public:
	explicit SettingsDialog(QWidget *parent = nullptr);
	void accept() override;

private:
	QSpinBox *m_overlayCount;
	QSpinBox *m_ftbDuration;
	QCheckBox *m_openOnStartup;
	QCheckBox *m_takeOver;
	QCheckBox *m_hideObs;
	/* Video tab: OBS's video settings */
	QComboBox *m_vidBase = nullptr;
	QComboBox *m_vidOut = nullptr;
	QComboBox *m_vidScale = nullptr;
	QComboBox *m_vidFps = nullptr;
	QLabel *m_vidBusy = nullptr;
	QWidget *buildVideoPage(QWidget *parent);
	void refreshVideoBusy();
	bool applyVideo(); /* false: stay open (the change was refused) */
	QComboBox *m_thumbFps;
	QCheckBox *m_pauseHidden;
	QCheckBox *m_pauseCovered;
	QCheckBox *m_pauseAllFullscreen;
	QSpinBox *m_agcTarget = nullptr;
	class QCheckBox *m_lowLatencyAudio = nullptr;
	QSpinBox *m_agcBoost = nullptr;
	QSpinBox *m_agcCut = nullptr;
	QSpinBox *m_duckAmount = nullptr, *m_duckThreshold = nullptr, *m_duckAttack = nullptr, *m_duckHold = nullptr,
		 *m_duckRelease = nullptr;
	QComboBox *m_obsGlobalAudio;
	QCheckBox *m_httpEnabled;
	QSpinBox *m_httpPort;
	QCheckBox *m_tcpEnabled;
	QSpinBox *m_tcpPort;
	QCheckBox *m_localhostOnly;
	QCheckBox *m_allowLocalOnly;
	QCheckBox *m_updateCheck;
	QCheckBox *m_updateAuto;
};

/* ---- Function reference ---- */
class FunctionReferenceDialog : public QDialog {
	Q_OBJECT
public:
	explicit FunctionReferenceDialog(QWidget *parent = nullptr);
};

/* ---- Paste input properties: pick what to paste and onto which inputs ---- */
class QCheckBox;
class QListWidget;
class PastePropertiesDialog : public QDialog {
	Q_OBJECT
public:
	PastePropertiesDialog(const QString &targetKey, QWidget *parent = nullptr);
	void accept() override;

private:
	std::vector<std::pair<unsigned, QCheckBox *>> m_parts;
	QCheckBox *m_replace;
	QListWidget *m_targets;
};

/* helpers shared by dialogs */
QComboBox *makeFunctionCombo(QWidget *parent, const QString &current);
QComboBox *makeInputCombo(QWidget *parent, const QString &currentKey, const QString &noneLabel);
