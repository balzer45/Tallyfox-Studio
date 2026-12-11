/*
 * Tallyfox Studio - Data Sources window
 */
#pragma once

#include <QDialog>

class QListWidget;
class QLineEdit;
class QComboBox;
class QSpinBox;
class QCheckBox;
class QTableWidget;
class QLabel;
class QPushButton;
struct DataSource;

class DataSourcesDialog : public QDialog {
	Q_OBJECT
public:
	static void open(QWidget *parent);

private:
	explicit DataSourcesDialog(QWidget *parent);
	DataSource *current();
	void refreshList();
	void loadSource();
	void storeSource(bool reload);
	void refreshData();
	void refreshRow();
	void refreshBindings();
	void storeBindings();

	QString m_id;
	bool m_loading = false;
	QListWidget *m_list = nullptr;
	QLineEdit *m_name = nullptr, *m_location = nullptr, *m_table = nullptr;
	QComboBox *m_kind = nullptr, *m_sheet = nullptr;
	QCheckBox *m_header = nullptr, *m_auto = nullptr;
	QSpinBox *m_refresh = nullptr, *m_autoSec = nullptr;
	QLabel *m_status = nullptr;
	QTableWidget *m_rows = nullptr, *m_binds = nullptr;
	QWidget *m_detail = nullptr;
};
