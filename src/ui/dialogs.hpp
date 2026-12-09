/*
 * OpenMix Studio - dialogs
 */
#pragma once

#include <QDialog>
#include <QString>
#include <QVector>
#include "../triggers.hpp"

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

/* ---- Add Input (vMix-style category list) ---- */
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
	QLineEdit *m_color;
	QComboBox *m_otherType;
	QComboBox *m_typeCombo; /* for categories with several platform types */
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
	InputSettingsDialog(const QString &key, QWidget *parent = nullptr);

private:
	void loadLayers();
	void applyLayer(int row);
	QString m_key;
	QLineEdit *m_title;
	QCheckBox *m_alwaysOn;
	QDoubleSpinBox *m_zoom, *m_panX, *m_panY;
	QTableWidget *m_layers;
	bool m_loading = false;
};

/* ---- External outputs ---- */
class OutputsDialog : public QDialog {
	Q_OBJECT
public:
	explicit OutputsDialog(QWidget *parent = nullptr);

private:
	void reload();
	void editOutput(const QString &id);
	QString selectedId() const;
	QTableWidget *m_table;
};

class OutputEditDialog : public QDialog {
	Q_OBJECT
public:
	OutputEditDialog(const QString &id, QWidget *parent = nullptr);
	void accept() override;

private:
	void fillDecklinkModes();
	QString m_id;
	QLineEdit *m_name;
	QComboBox *m_feed;
	QCheckBox *m_autoStart;
	QComboBox *m_device = nullptr;
	QComboBox *m_mode = nullptr;
	QComboBox *m_keyer = nullptr;
	QLineEdit *m_ndiName = nullptr;
	QLineEdit *m_ndiGroups = nullptr;
	QLineEdit *m_target = nullptr;
	QComboBox *m_format = nullptr;
	QSpinBox *m_bitrate = nullptr;
};

/* ---- Triggers ---- */
class TriggersDialog : public QDialog {
	Q_OBJECT
public:
	explicit TriggersDialog(QWidget *parent = nullptr);

private:
	void reloadList();
	void loadEditor(const QString &id);
	Trigger editorToTrigger() const;
	void save();
	void updateHints();
	void addActionRow(const TriggerAction &a);
	void addConditionRow(const TriggerCondition &c);

	QListWidget *m_list;
	QString m_currentId;
	QLineEdit *m_name;
	QCheckBox *m_enabled;
	QComboBox *m_event;
	QComboBox *m_input;
	QLineEdit *m_param;
	QLineEdit *m_param2;
	QLabel *m_paramLabel;
	QLabel *m_param2Label;
	QTableWidget *m_conditions;
	QTableWidget *m_actions;
	QLabel *m_functionHelp;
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
	QCheckBox *m_httpEnabled;
	QSpinBox *m_httpPort;
	QCheckBox *m_tcpEnabled;
	QSpinBox *m_tcpPort;
	QCheckBox *m_localhostOnly;
	QCheckBox *m_allowLocalOnly;
};

/* ---- Function reference ---- */
class FunctionReferenceDialog : public QDialog {
	Q_OBJECT
public:
	explicit FunctionReferenceDialog(QWidget *parent = nullptr);
};

/* helpers shared by dialogs */
QComboBox *makeFunctionCombo(QWidget *parent, const QString &current);
QComboBox *makeInputCombo(QWidget *parent, const QString &currentKey, const QString &noneLabel);
