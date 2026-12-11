/*
 * Tallyfox Studio - data sources (vMix Data Sources): rows from a spreadsheet,
 * CSV, Google Sheet, JSON, XML/RSS or text file, bound to title fields.
 */
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <memory>
#include <vector>
#include <obs.h>

class QFileSystemWatcher;
class QProcess;

struct DataBinding {
	QString column;   /* column name */
	QString inputKey;
	QString field;    /* title field (Headline.Text) or empty for a plain text/image input */
};

struct DataSource {
	QString id;
	QString name;
	QString location;      /* file path or URL */
	QString kind = "auto"; /* auto csv tsv xlsx json xml text */
	QString table;         /* xlsx sheet; xml row element; json array key (dotted path) */
	bool headerRow = true; /* csv/xlsx: first row names the columns */
	int refreshSec = 0;    /* reload every … (URLs); local files reload when they change */
	int autoNextSec = 0;   /* step to the next row every … */
	bool autoNext = false;
	std::vector<DataBinding> bindings;

	/* runtime */
	QStringList columns;
	QVector<QStringList> rows;
	QStringList tables;    /* sheet names (xlsx) */
	int row = 0;
	QString status;        /* "12 rows", or what went wrong */
	QTimer refreshTimer, autoTimer;
	QProcess *fetch = nullptr;
	QByteArray lastData;

	QString value(const QString &column) const;
};

class DataSourceManager : public QObject {
	Q_OBJECT
public:
	static DataSourceManager *instance();
	static void destroyInstance();

	int count() const { return (int)m_sources.size(); }
	DataSource *at(int i) { return i >= 0 && i < count() ? m_sources[(size_t)i].get() : nullptr; }
	DataSource *byId(const QString &id);
	DataSource *byName(const QString &name);

	DataSource *add(const QString &name, const QString &location);
	void remove(const QString &id);
	void changed(DataSource *ds, bool reload); /* settings edited */
	void reload(DataSource *ds);

	void selectRow(DataSource *ds, int row);
	void nextRow(DataSource *ds, int delta = 1);
	void setAutoNext(DataSource *ds, bool on);

	/* push the current row into the bound inputs */
	void apply(DataSource *ds);

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);
	void clear();

	/* parse data (exposed for tests) */
	static bool parse(DataSource &ds, const QByteArray &data, const QString &kindHint, QString &error);
	static QString googleSheetCsvUrl(const QString &url);
	static bool isUrl(const QString &location);

signals:
	void sourcesChanged();
	void dataChanged(const QString &id);
	void rowChanged(const QString &id);

private:
	DataSourceManager();
	void setup(DataSource *ds);
	void loaded(DataSource *ds, const QByteArray &data, const QString &error);
	void watch();

	std::vector<std::unique_ptr<DataSource>> m_sources;
	QFileSystemWatcher *m_watcher = nullptr;
};

#define DATASOURCES DataSourceManager::instance()
