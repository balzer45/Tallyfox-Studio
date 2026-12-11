/*
 * Tallyfox Studio - data sources
 */
#include "data-sources.hpp"
#include "engine.hpp"
#include "title-source.hpp"
#include "zip-store.hpp"

#include <obs.hpp>
#include <obs-module.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QUrl>
#include <QUuid>
#include <QXmlStreamReader>
#include <algorithm>

static DataSourceManager *g_instance = nullptr;

DataSourceManager *DataSourceManager::instance()
{
	if (!g_instance)
		g_instance = new DataSourceManager();
	return g_instance;
}

void DataSourceManager::destroyInstance()
{
	delete g_instance;
	g_instance = nullptr;
}

DataSourceManager::DataSourceManager()
{
	m_watcher = new QFileSystemWatcher(this);
	connect(m_watcher, &QFileSystemWatcher::fileChanged, this, [this](const QString &path) {
		/* editors often replace the file: wait a moment, then read it (and watch it again) */
		QTimer::singleShot(400, this, [this, path]() {
			for (auto &ds : m_sources)
				if (!isUrl(ds->location) && QFileInfo(ds->location).absoluteFilePath() == path)
					reload(ds.get());
			watch();
		});
	});
}

QString DataSource::value(const QString &column) const
{
	const qsizetype c = columns.indexOf(column);
	if (c < 0 || row < 0 || row >= rows.size())
		return {};
	return rows[row].value(c);
}

DataSource *DataSourceManager::byId(const QString &id)
{
	for (auto &d : m_sources)
		if (d->id == id)
			return d.get();
	return nullptr;
}

DataSource *DataSourceManager::byName(const QString &name)
{
	for (auto &d : m_sources)
		if (d->name.compare(name, Qt::CaseInsensitive) == 0)
			return d.get();
	bool ok = false;
	const int n = name.toInt(&ok); /* 1-based number */
	return ok ? at(n - 1) : nullptr;
}

bool DataSourceManager::isUrl(const QString &location)
{
	return location.startsWith("http://", Qt::CaseInsensitive) || location.startsWith("https://", Qt::CaseInsensitive);
}

QString DataSourceManager::googleSheetCsvUrl(const QString &url)
{
	/* https://docs.google.com/spreadsheets/d/<id>/edit#gid=<gid>  ->  …/export?format=csv&gid=<gid>
	 * (the sheet must be shared as "anyone with the link can view") */
	static const QRegularExpression re(QStringLiteral("docs\\.google\\.com/spreadsheets/d/([A-Za-z0-9_-]+)"));
	const auto m = re.match(url);
	if (!m.hasMatch() || url.contains("/pub?") || url.contains("output=csv") || url.contains("format=csv"))
		return url;
	static const QRegularExpression gidRe(QStringLiteral("[#&?]gid=([0-9]+)"));
	const auto g = gidRe.match(url);
	QString out = QStringLiteral("https://docs.google.com/spreadsheets/d/%1/export?format=csv").arg(m.captured(1));
	if (g.hasMatch())
		out += "&gid=" + g.captured(1);
	return out;
}

/* ------------------------------------------------------------- parsing */

static QVector<QStringList> parseDelimited(const QString &text, QChar delim)
{
	QVector<QStringList> rows;
	QStringList row;
	QString field;
	bool quoted = false, fieldStarted = false;
	const qsizetype n = text.size();
	for (qsizetype i = 0; i < n; i++) {
		const QChar c = text[i];
		if (quoted) {
			if (c == '"') {
				if (i + 1 < n && text[i + 1] == '"') {
					field += '"';
					i++;
				} else {
					quoted = false;
				}
			} else {
				field += c;
			}
			continue;
		}
		if (c == '"' && !fieldStarted) {
			quoted = true;
			fieldStarted = true;
		} else if (c == delim) {
			row << field;
			field.clear();
			fieldStarted = false;
		} else if (c == '\r' || c == '\n') {
			if (c == '\r' && i + 1 < n && text[i + 1] == '\n')
				i++;
			row << field;
			field.clear();
			fieldStarted = false;
			if (!(row.size() == 1 && row[0].isEmpty()))
				rows << row;
			row.clear();
		} else {
			field += c;
			fieldStarted = true;
		}
	}
	if (fieldStarted || !row.isEmpty()) {
		row << field;
		rows << row;
	}
	return rows;
}

static void takeHeader(DataSource &ds, QVector<QStringList> rows)
{
	int width = 0;
	for (const auto &r : rows)
		width = std::max(width, (int)r.size());
	ds.columns.clear();
	if (ds.headerRow && !rows.isEmpty()) {
		ds.columns = rows.takeFirst();
	}
	for (int c = 0; c < width; c++) {
		if (c >= ds.columns.size())
			ds.columns << QString();
		if (ds.columns[c].trimmed().isEmpty())
			ds.columns[c] = QStringLiteral("Column %1").arg(c + 1);
		ds.columns[c] = ds.columns[c].trimmed();
	}
	for (auto &r : rows)
		while (r.size() < width)
			r << QString();
	ds.rows = rows;
}

static int columnIndex(const QString &cellRef)
{
	int col = 0;
	for (QChar ch : cellRef) {
		if (!ch.isLetter())
			break;
		col = col * 26 + (ch.toUpper().unicode() - 'A' + 1);
	}
	return col - 1;
}

static QString xmlAllText(QXmlStreamReader &x)
{
	/* the text of an element, including rich-text runs */
	QString out;
	const QStringView end = x.name();
	const QString endName = end.toString();
	int depth = 1;
	while (!x.atEnd() && depth > 0) {
		x.readNext();
		if (x.isStartElement()) {
			depth++;
		} else if (x.isEndElement()) {
			depth--;
		} else if (x.isCharacters() && depth >= 1) {
			out += x.text();
		}
	}
	Q_UNUSED(endName);
	return out;
}

static bool parseXlsx(DataSource &ds, const QByteArray &data, QString &error)
{
	QTemporaryFile tmp;
	if (!tmp.open()) {
		error = "Could not make a temporary file";
		return false;
	}
	tmp.write(data);
	tmp.flush();
	ZipReader zip;
	if (!zip.open(tmp.fileName())) {
		error = "Not a readable Excel file";
		return false;
	}
	auto readFile = [&](const QString &name) -> QByteArray {
		const ZipReader::Entry *e = zip.find(name);
		return e ? zip.readAny(*e) : QByteArray();
	};

	/* sheets and where they live */
	QStringList names;
	QHash<QString, QString> rid; /* sheet name -> rId */
	{
		QXmlStreamReader x(readFile("xl/workbook.xml"));
		while (!x.atEnd()) {
			x.readNext();
			if (x.isStartElement() && x.name() == u"sheet") {
				const QString n = x.attributes().value("name").toString();
				names << n;
				for (const auto &a : x.attributes())
					if (a.name() == u"id")
						rid[n] = a.value().toString();
			}
		}
	}
	if (names.isEmpty()) {
		error = "The Excel file has no sheets";
		return false;
	}
	ds.tables = names;
	const QString sheet = names.contains(ds.table) ? ds.table : names.first();
	QString target = QStringLiteral("xl/worksheets/sheet%1.xml").arg(names.indexOf(sheet) + 1);
	{
		QXmlStreamReader x(readFile("xl/_rels/workbook.xml.rels"));
		while (!x.atEnd()) {
			x.readNext();
			if (x.isStartElement() && x.name() == u"Relationship" &&
			    x.attributes().value("Id") == rid.value(sheet)) {
				QString t = x.attributes().value("Target").toString();
				if (t.startsWith('/'))
					t = t.mid(1);
				else
					t = "xl/" + t;
				target = t;
			}
		}
	}

	QStringList shared;
	{
		QXmlStreamReader x(readFile("xl/sharedStrings.xml"));
		while (!x.atEnd()) {
			x.readNext();
			if (x.isStartElement() && x.name() == u"si")
				shared << xmlAllText(x);
		}
	}

	const QByteArray sheetXml = readFile(target);
	if (sheetXml.isEmpty()) {
		error = "Could not read the sheet " + sheet;
		return false;
	}
	QVector<QStringList> rows;
	QXmlStreamReader x(sheetXml);
	QStringList row;
	while (!x.atEnd()) {
		x.readNext();
		if (x.isStartElement() && x.name() == u"row") {
			const int r = x.attributes().value("r").toInt();
			while (r > 0 && rows.size() < r - 1) /* empty rows keep their place */
				rows << QStringList();
			row.clear();
		} else if (x.isEndElement() && x.name() == u"row") {
			rows << row;
		} else if (x.isStartElement() && x.name() == u"c") {
			const QString ref = x.attributes().value("r").toString();
			const QString type = x.attributes().value("t").toString();
			const int col = ref.isEmpty() ? (int)row.size() : columnIndex(ref);
			QString val;
			while (!x.atEnd()) {
				x.readNext();
				if (x.isStartElement() && (x.name() == u"v" || x.name() == u"is" || x.name() == u"t")) {
					const QString t = xmlAllText(x);
					val = type == "s" ? shared.value(t.toInt()) : type == "b" ? (t == "1" ? "TRUE" : "FALSE") : t;
				} else if (x.isEndElement() && x.name() == u"c") {
					break;
				}
			}
			while (row.size() < col)
				row << QString();
			if (col >= 0)
				row << val;
		}
	}
	/* drop trailing empty rows */
	while (!rows.isEmpty() && std::all_of(rows.last().begin(), rows.last().end(),
					      [](const QString &s) { return s.isEmpty(); }))
		rows.removeLast();
	takeHeader(ds, rows);
	return true;
}

static QString jsonText(const QJsonValue &v)
{
	if (v.isString())
		return v.toString();
	if (v.isDouble()) {
		const double d = v.toDouble();
		return d == (qint64)d ? QString::number((qint64)d) : QString::number(d);
	}
	if (v.isBool())
		return v.toBool() ? "true" : "false";
	if (v.isNull() || v.isUndefined())
		return {};
	return QString::fromUtf8(v.isArray() ? QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact)
					     : QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
}

static QJsonArray findArray(const QJsonValue &v, int depth = 0)
{
	if (v.isArray())
		return v.toArray();
	if (!v.isObject() || depth > 6)
		return {};
	const QJsonObject o = v.toObject();
	for (auto it = o.begin(); it != o.end(); ++it)
		if (it.value().isArray())
			return it.value().toArray();
	for (auto it = o.begin(); it != o.end(); ++it) {
		QJsonArray a = findArray(it.value(), depth + 1);
		if (!a.isEmpty())
			return a;
	}
	return {};
}

static bool parseJson(DataSource &ds, const QByteArray &data, QString &error)
{
	QJsonParseError pe;
	const QJsonDocument doc = QJsonDocument::fromJson(data, &pe);
	if (pe.error != QJsonParseError::NoError) {
		error = "JSON: " + pe.errorString();
		return false;
	}
	QJsonValue root = doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object());
	QJsonArray arr;
	if (!ds.table.isEmpty()) {
		QJsonValue v = root;
		for (const QString &k : ds.table.split('.', Qt::SkipEmptyParts))
			v = v.isObject() ? v.toObject().value(k) : v.isArray() ? v.toArray().at(k.toInt()) : QJsonValue();
		arr = v.isArray() ? v.toArray() : QJsonArray{v};
	} else {
		arr = findArray(root);
		if (arr.isEmpty() && root.isObject())
			arr = QJsonArray{root}; /* a single object: one row */
	}
	QStringList cols;
	for (const QJsonValue v : arr) {
		if (v.isObject()) {
			const QJsonObject o = v.toObject();
			for (auto it = o.begin(); it != o.end(); ++it)
				if (!cols.contains(it.key()))
					cols << it.key();
		} else if (!cols.contains("Value")) {
			cols << "Value";
		}
	}
	ds.columns = cols;
	ds.rows.clear();
	for (const QJsonValue v : arr) {
		QStringList r;
		for (const QString &c : cols)
			r << (v.isObject() ? jsonText(v.toObject().value(c)) : c == "Value" ? jsonText(v) : QString());
		ds.rows << r;
	}
	return true;
}

static bool parseXml(DataSource &ds, const QByteArray &data, QString &error)
{
	QString rowName = ds.table;
	if (rowName.isEmpty()) {
		/* RSS items / Atom entries, otherwise the most common child of the root */
		QXmlStreamReader x(data);
		QHash<QString, int> counts;
		int depth = 0;
		bool rss = false;
		while (!x.atEnd()) {
			x.readNext();
			if (x.isStartElement()) {
				depth++;
				const QString n = x.name().toString();
				if (depth == 1 && (n == "rss" || n == "feed" || n == "RDF"))
					rss = true;
				if (rss && (n == "item" || n == "entry")) {
					rowName = n;
					break;
				}
				if (depth == 2)
					counts[n]++;
			} else if (x.isEndElement()) {
				depth--;
			}
		}
		if (x.hasError() && rowName.isEmpty()) {
			error = "XML: " + x.errorString();
			return false;
		}
		int best = 0;
		for (auto it = counts.begin(); it != counts.end(); ++it)
			if (rowName.isEmpty() && it.value() > best) {
				best = it.value();
				rowName = it.key();
			}
		if (rowName.isEmpty()) {
			error = "XML: no repeating elements";
			return false;
		}
	}
	QStringList cols;
	QVector<QHash<QString, QString>> recs;
	QXmlStreamReader x(data);
	while (!x.atEnd()) {
		x.readNext();
		if (!x.isStartElement() || x.name() != rowName)
			continue;
		QHash<QString, QString> rec;
		for (const auto &a : x.attributes()) {
			rec[a.name().toString()] = a.value().toString();
			if (!cols.contains(a.name().toString()))
				cols << a.name().toString();
		}
		int depth = 1;
		QString ownText;
		while (!x.atEnd() && depth > 0) {
			x.readNext();
			if (x.isStartElement()) {
				if (depth == 1) {
					const QString n = x.name().toString();
					const QString href = x.attributes().value("href").toString();
					QString t = xmlAllText(x).trimmed();
					if (t.isEmpty() && !href.isEmpty())
						t = href; /* Atom <link href=…/> */
					if (!rec.contains(n))
						rec[n] = t;
					if (!cols.contains(n))
						cols << n;
					continue; /* xmlAllText consumed the end element */
				}
				depth++;
			} else if (x.isEndElement()) {
				depth--;
			} else if (x.isCharacters() && depth == 1) {
				ownText += x.text();
			}
		}
		if (rec.isEmpty() && !ownText.trimmed().isEmpty()) {
			rec[rowName] = ownText.trimmed();
			if (!cols.contains(rowName))
				cols << rowName;
		}
		recs << rec;
	}
	if (x.hasError()) {
		error = "XML: " + x.errorString();
		return false;
	}
	ds.columns = cols;
	ds.rows.clear();
	for (const auto &rec : recs) {
		QStringList r;
		for (const QString &c : cols)
			r << rec.value(c);
		ds.rows << r;
	}
	return true;
}

bool DataSourceManager::parse(DataSource &ds, const QByteArray &data, const QString &kindHint, QString &error)
{
	QString kind = kindHint;
	if (kind.isEmpty() || kind == "auto") {
		const QString loc = ds.location.toLower();
		const QString path = isUrl(loc) ? QUrl(loc).path() : loc;
		if (data.startsWith("PK\x03\x04"))
			kind = "xlsx";
		else if (path.endsWith(".tsv") || path.endsWith(".tab"))
			kind = "tsv";
		else if (path.endsWith(".csv") || loc.contains("format=csv") || loc.contains("output=csv"))
			kind = "csv";
		else if (path.endsWith(".json"))
			kind = "json";
		else if (path.endsWith(".xml") || path.endsWith(".rss") || path.endsWith(".atom"))
			kind = "xml";
		else if (path.endsWith(".txt"))
			kind = "text";
		else {
			const QByteArray head = data.trimmed().left(1);
			kind = head == "{" || head == "[" ? "json" : head == "<" ? "xml" : "csv";
		}
	}
	ds.tables.clear();
	if (kind == "xlsx")
		return parseXlsx(ds, data, error);
	if (kind == "json")
		return parseJson(ds, data, error);
	if (kind == "xml")
		return parseXml(ds, data, error);

	QString text = QString::fromUtf8(data);
	if (text.startsWith(QChar(0xFEFF)))
		text.remove(0, 1);
	if (kind == "text") {
		ds.columns = {"Text"};
		ds.rows.clear();
		for (const QString &line : text.split(QRegularExpression("\r?\n")))
			if (!line.trimmed().isEmpty())
				ds.rows << QStringList{line};
		return true;
	}
	QChar delim = ',';
	if (kind == "tsv") {
		delim = '\t';
	} else {
		const QString first = text.section('\n', 0, 0);
		if (first.count('\t') > first.count(','))
			delim = '\t';
		else if (first.count(';') > first.count(','))
			delim = ';';
	}
	takeHeader(ds, parseDelimited(text, delim));
	return true;
}

/* -------------------------------------------------------------- manage */

DataSource *DataSourceManager::add(const QString &name, const QString &location)
{
	auto ds = std::make_unique<DataSource>();
	ds->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	ds->name = name;
	ds->location = location;
	DataSource *p = ds.get();
	m_sources.push_back(std::move(ds));
	setup(p);
	reload(p);
	watch();
	emit sourcesChanged();
	return p;
}

void DataSourceManager::remove(const QString &id)
{
	for (size_t i = 0; i < m_sources.size(); i++)
		if (m_sources[i]->id == id) {
			if (m_sources[i]->fetch) {
				m_sources[i]->fetch->disconnect();
				m_sources[i]->fetch->kill();
				m_sources[i]->fetch->deleteLater();
			}
			m_sources.erase(m_sources.begin() + (std::ptrdiff_t)i);
			break;
		}
	watch();
	emit sourcesChanged();
}

void DataSourceManager::clear()
{
	for (auto &d : m_sources)
		if (d->fetch) {
			d->fetch->disconnect();
			d->fetch->kill();
			d->fetch->deleteLater();
		}
	m_sources.clear();
	watch();
	emit sourcesChanged();
}

void DataSourceManager::setup(DataSource *ds)
{
	ds->refreshTimer.disconnect();
	ds->autoTimer.disconnect();
	const QString id = ds->id;
	connect(&ds->refreshTimer, &QTimer::timeout, this, [this, id]() {
		if (DataSource *d = byId(id))
			reload(d);
	});
	connect(&ds->autoTimer, &QTimer::timeout, this, [this, id]() {
		if (DataSource *d = byId(id))
			nextRow(d, 1);
	});
	if (ds->refreshSec > 0)
		ds->refreshTimer.start(ds->refreshSec * 1000);
	else
		ds->refreshTimer.stop();
	if (ds->autoNext && ds->autoNextSec > 0)
		ds->autoTimer.start(ds->autoNextSec * 1000);
	else
		ds->autoTimer.stop();
}

void DataSourceManager::changed(DataSource *ds, bool doReload)
{
	setup(ds);
	watch();
	if (doReload)
		reload(ds);
	else
		apply(ds);
	emit sourcesChanged();
}

void DataSourceManager::watch()
{
	const QStringList old = m_watcher->files();
	if (!old.isEmpty())
		m_watcher->removePaths(old);
	QStringList paths;
	for (auto &d : m_sources)
		if (!d->location.isEmpty() && !isUrl(d->location) && QFileInfo::exists(d->location))
			paths << QFileInfo(d->location).absoluteFilePath();
	paths.removeDuplicates();
	if (!paths.isEmpty())
		m_watcher->addPaths(paths);
}

void DataSourceManager::reload(DataSource *ds)
{
	if (ds->location.isEmpty()) {
		loaded(ds, {}, "No file or address");
		return;
	}
	if (!isUrl(ds->location)) {
		QFile f(ds->location);
		if (!f.open(QIODevice::ReadOnly)) {
			loaded(ds, {}, "Can't open " + QDir::toNativeSeparators(ds->location));
			return;
		}
		loaded(ds, f.readAll(), {});
		return;
	}
	if (ds->fetch)
		return; /* still fetching */
	ds->status = "Loading…";
	emit dataChanged(ds->id);
	auto *p = new QProcess(this);
	ds->fetch = p;
	const QString id = ds->id;
#ifdef _WIN32
	const QString curl = QDir(qEnvironmentVariable("SystemRoot", "C:\\Windows")).filePath("System32/curl.exe");
#elif defined(__APPLE__)
	const QString curl = "/usr/bin/curl";
#else
	QString curl = "curl";
	for (const char *c : {"/usr/bin/curl", "/bin/curl", "/usr/local/bin/curl"})
		if (QFileInfo::exists(c)) {
			curl = c;
			break;
		}
#endif
	connect(p, &QProcess::finished, this, [this, id, p](int code, QProcess::ExitStatus st) {
		p->deleteLater();
		DataSource *d = byId(id);
		if (!d)
			return;
		d->fetch = nullptr;
		if (st != QProcess::NormalExit || code != 0) {
			QString err = QString::fromUtf8(p->readAllStandardError()).trimmed();
			loaded(d, {}, err.isEmpty() ? QStringLiteral("Download failed (%1)").arg(code) : err);
			return;
		}
		loaded(d, p->readAllStandardOutput(), {});
	});
	connect(p, &QProcess::errorOccurred, this, [this, id, p](QProcess::ProcessError e) {
		if (e != QProcess::FailedToStart)
			return;
		p->deleteLater();
		if (DataSource *d = byId(id)) {
			d->fetch = nullptr;
			loaded(d, {}, "curl could not be started");
		}
	});
	p->start(curl, {"-sSL", "--fail", "--max-time", "20", googleSheetCsvUrl(ds->location)});
}

void DataSourceManager::loaded(DataSource *ds, const QByteArray &data, const QString &error)
{
	if (!error.isEmpty()) {
		ds->status = error;
		blog(LOG_INFO, "[tallyfox] Data source '%s': %s", ds->name.toUtf8().constData(), error.toUtf8().constData());
		emit dataChanged(ds->id);
		return;
	}
	if (data == ds->lastData && !ds->rows.isEmpty()) {
		ds->status = ds->rows.size() == 1 ? QStringLiteral("1 row") : QStringLiteral("%1 rows").arg(ds->rows.size());
		return; /* nothing new */
	}
	QString err;
	DataSource parsed;
	parsed.location = ds->location;
	parsed.table = ds->table;
	parsed.headerRow = ds->headerRow;
	if (!parse(parsed, data, ds->kind, err)) {
		ds->status = err;
		emit dataChanged(ds->id);
		return;
	}
	ds->lastData = data;
	ds->columns = parsed.columns;
	ds->rows = parsed.rows;
	ds->tables = parsed.tables;
	ds->row = std::clamp(ds->row, 0, std::max(0, (int)ds->rows.size() - 1));
	ds->status = ds->rows.size() == 1 ? QStringLiteral("1 row") : QStringLiteral("%1 rows").arg(ds->rows.size());
	emit dataChanged(ds->id);
	apply(ds);
}

void DataSourceManager::selectRow(DataSource *ds, int row)
{
	if (!ds || ds->rows.isEmpty())
		return;
	ds->row = std::clamp(row, 0, (int)ds->rows.size() - 1);
	if (ds->autoNext && ds->autoNextSec > 0)
		ds->autoTimer.start(ds->autoNextSec * 1000); /* a full interval on the chosen row */
	apply(ds);
	emit rowChanged(ds->id);
}

void DataSourceManager::nextRow(DataSource *ds, int delta)
{
	if (!ds || ds->rows.isEmpty())
		return;
	const int n = (int)ds->rows.size();
	selectRow(ds, ((ds->row + delta) % n + n) % n);
}

void DataSourceManager::setAutoNext(DataSource *ds, bool on)
{
	if (!ds)
		return;
	ds->autoNext = on;
	if (on && ds->autoNextSec <= 0)
		ds->autoNextSec = 5;
	setup(ds);
	emit rowChanged(ds->id);
}

void DataSourceManager::apply(DataSource *ds)
{
	if (!ds || ds->rows.isEmpty())
		return;
	/* one update per input, all of its fields at once */
	QHash<QString, std::vector<const DataBinding *>> byInput;
	for (const auto &b : ds->bindings)
		if (!b.inputKey.isEmpty() && !b.column.isEmpty() && ds->columns.contains(b.column)) /* a missing column leaves the field alone */
			byInput[b.inputKey].push_back(&b);
	for (auto it = byInput.begin(); it != byInput.end(); ++it) {
		Input *in = ENGINE->inputByKey(it.key());
		if (!in || !in->source)
			continue;
		if (TitleSource::isTitle(in->source)) {
			TitleDoc d = TitleSource::doc(in->source);
			bool changedAny = false;
			for (const DataBinding *b : it.value()) {
				const int idx = d.findField(b->field, QString());
				if (idx < 0)
					continue;
				TitleElement &e = d.elements[(size_t)idx];
				const QString v = ds->value(b->column);
				QString &target = e.type == TitleElement::Type::Image ? e.image : e.text;
				if (target != v) {
					target = v;
					changedAny = true;
				}
			}
			if (changedAny)
				TitleSource::setDoc(in->source, d);
			continue;
		}
		/* OBS text / image / browser inputs: the bound column is the text, file or address */
		const QString t = in->typeId();
		const char *key = t.startsWith("text_") ? "text" : t == "image_source" ? "file"
							       : t == "browser_source"    ? "url"
											  : nullptr;
		if (!key)
			continue;
		const QString v = ds->value(it.value().front()->column);
		OBSDataAutoRelease cur = obs_source_get_settings(in->source);
		if (QString::fromUtf8(obs_data_get_string(cur, key)) == v)
			continue;
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_string(s, key, v.toUtf8().constData());
		obs_source_update(in->source, s);
	}
}

/* ---------------------------------------------------------- save/load */

void DataSourceManager::save(obs_data_t *data) const
{
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (const auto &d : m_sources) {
		OBSDataAutoRelease o = obs_data_create();
		obs_data_set_string(o, "id", d->id.toUtf8().constData());
		obs_data_set_string(o, "name", d->name.toUtf8().constData());
		obs_data_set_string(o, "location", d->location.toUtf8().constData());
		obs_data_set_string(o, "kind", d->kind.toUtf8().constData());
		obs_data_set_string(o, "table", d->table.toUtf8().constData());
		obs_data_set_bool(o, "header", d->headerRow);
		obs_data_set_int(o, "refresh", d->refreshSec);
		obs_data_set_int(o, "auto_next_sec", d->autoNextSec);
		obs_data_set_bool(o, "auto_next", d->autoNext);
		obs_data_set_int(o, "row", d->row);
		OBSDataArrayAutoRelease binds = obs_data_array_create();
		for (const auto &b : d->bindings) {
			OBSDataAutoRelease bo = obs_data_create();
			obs_data_set_string(bo, "column", b.column.toUtf8().constData());
			obs_data_set_string(bo, "input", b.inputKey.toUtf8().constData());
			obs_data_set_string(bo, "field", b.field.toUtf8().constData());
			obs_data_array_push_back(binds, bo);
		}
		obs_data_set_array(o, "bindings", binds);
		obs_data_array_push_back(arr, o);
	}
	obs_data_set_array(data, "data_sources", arr);
}

void DataSourceManager::load(obs_data_t *data)
{
	clear();
	if (!data)
		return;
	OBSDataArrayAutoRelease arr = obs_data_get_array(data, "data_sources");
	const size_t n = arr ? obs_data_array_count(arr) : 0;
	for (size_t i = 0; i < n; i++) {
		OBSDataAutoRelease o = obs_data_array_item(arr, i);
		auto ds = std::make_unique<DataSource>();
		ds->id = QString::fromUtf8(obs_data_get_string(o, "id"));
		if (ds->id.isEmpty())
			ds->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		ds->name = QString::fromUtf8(obs_data_get_string(o, "name"));
		ds->location = QString::fromUtf8(obs_data_get_string(o, "location"));
		ds->kind = QString::fromUtf8(obs_data_get_string(o, "kind"));
		if (ds->kind.isEmpty())
			ds->kind = "auto";
		ds->table = QString::fromUtf8(obs_data_get_string(o, "table"));
		ds->headerRow = !obs_data_has_user_value(o, "header") || obs_data_get_bool(o, "header");
		ds->refreshSec = (int)obs_data_get_int(o, "refresh");
		ds->autoNextSec = (int)obs_data_get_int(o, "auto_next_sec");
		ds->autoNext = obs_data_get_bool(o, "auto_next");
		ds->row = (int)obs_data_get_int(o, "row");
		OBSDataArrayAutoRelease binds = obs_data_get_array(o, "bindings");
		const size_t bn = binds ? obs_data_array_count(binds) : 0;
		for (size_t j = 0; j < bn; j++) {
			OBSDataAutoRelease bo = obs_data_array_item(binds, j);
			ds->bindings.push_back({QString::fromUtf8(obs_data_get_string(bo, "column")),
						QString::fromUtf8(obs_data_get_string(bo, "input")),
						QString::fromUtf8(obs_data_get_string(bo, "field"))});
		}
		DataSource *p = ds.get();
		m_sources.push_back(std::move(ds));
		setup(p);
		reload(p);
	}
	watch();
	emit sourcesChanged();
}
