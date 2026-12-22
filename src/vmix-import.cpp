#include "vmix-import.hpp"
#include "calls.hpp"
#include "data-sources.hpp"
#include "device-watch.hpp"
#include "engine.hpp"
#include "functions.hpp"
#include "input-delay.hpp"
#include "media-files.hpp"
#include "mix-source.hpp"
#include "outputs.hpp"
#include "playlist.hpp"
#include "plugin-support.h"
#include "program-source.hpp"
#include "replay.hpp"
#include "shortcuts.hpp"
#include "title-doc.hpp"
#include "title-source.hpp"
#include "triggers.hpp"
#include "zip-store.hpp"
#include <obs.hpp>
#include <functional>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QKeySequence>
#include <QLabel>
#include <QMap>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>
#include <vector>

namespace VmixImport {

/* ---------------------------------------------------------------- a small XML tree */

namespace {

struct Node {
	QString name;
	QHash<QString, QString> attrs;
	QString text;
	std::vector<Node> kids;

	QString attr(const QString &k) const { return attrs.value(k); }
	const Node *child(const QString &n) const
	{
		for (const Node &c : kids)
			if (c.name.compare(n, Qt::CaseInsensitive) == 0)
				return &c;
		return nullptr;
	}
	QString childText(const QString &n) const
	{
		const Node *c = child(n);
		return c ? c->text.trimmed() : QString();
	}
	/* depth first: the first node below this one called n */
	const Node *find(const QString &n) const
	{
		for (const Node &c : kids) {
			if (c.name.compare(n, Qt::CaseInsensitive) == 0)
				return &c;
			if (const Node *d = c.find(n))
				return d;
		}
		return nullptr;
	}
};

bool parseReader(QXmlStreamReader &x, Node &root, QString *err)
{
	std::vector<Node *> stack;
	bool haveRoot = false;
	while (!x.atEnd()) {
		const QXmlStreamReader::TokenType t = x.readNext();
		if (t == QXmlStreamReader::StartElement) {
			Node n;
			n.name = x.name().toString();
			for (const QXmlStreamAttribute &a : x.attributes())
				n.attrs.insert(a.qualifiedName().toString(), a.value().toString());
			if (stack.empty()) {
				if (haveRoot)
					break;
				root = std::move(n);
				haveRoot = true;
				stack.push_back(&root);
			} else {
				/* only ancestors are on the stack, and an open element's parent doesn't move */
				stack.back()->kids.push_back(std::move(n));
				stack.push_back(&stack.back()->kids.back());
			}
		} else if (t == QXmlStreamReader::Characters) {
			if (!stack.empty())
				stack.back()->text += x.text();
		} else if (t == QXmlStreamReader::EndElement) {
			if (!stack.empty())
				stack.pop_back();
		}
	}
	if (x.hasError() || !haveRoot) {
		if (err)
			*err = x.hasError() ? x.errorString() : QStringLiteral("empty");
		return false;
	}
	return true;
}

bool parseBytes(const QByteArray &data, Node &root, QString *err = nullptr)
{
	/* vMix and GT Designer write UTF-8 files whose declaration says "utf-16"; a reader that
	 * believes the declaration fails on them. One-byte text that claims utf-16 is UTF-8 */
	const QByteArray head = data.left(120).toLower();
	const qsizetype skip = data.startsWith("\xEF\xBB\xBF") ? 3 : 0;
	if (data.mid(skip).startsWith("<?xml") && head.contains("utf-16")) {
		QString text = QString::fromUtf8(data.mid(skip));
		const qsizetype end = text.indexOf(QLatin1String("?>"));
		if (end > 0)
			text = text.mid(end + 2);
		QXmlStreamReader x(text);
		return parseReader(x, root, err);
	}
	QXmlStreamReader x(data);
	return parseReader(x, root, err);
}

/* XML kept inside an attribute or element as text (vMix writes "utf-16" in its declaration,
 * which no longer applies once it is text) */
bool parseText(QString xml, Node &root)
{
	xml = xml.trimmed();
	if (xml.startsWith(QLatin1String("<?xml"))) {
		const qsizetype end = xml.indexOf(QLatin1String("?>"));
		if (end < 0)
			return false;
		xml = xml.mid(end + 2);
	}
	if (xml.isEmpty())
		return false;
	QXmlStreamReader x(xml);
	return parseReader(x, root, nullptr);
}

bool truthy(const QString &s, bool def = false)
{
	if (s.isEmpty())
		return def;
	return s.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 || s == QLatin1String("1");
}

double num(const QString &s, double def)
{
	bool ok = false;
	const double v = s.trimmed().toDouble(&ok);
	return ok && std::isfinite(v) ? v : def;
}

const QString kNoKey = QStringLiteral("00000000-0000-0000-0000-000000000000");

} // namespace

/* ---------------------------------------------------------------- what a preset holds */

namespace {

struct Pos {
	bool hidden = false;
	double zx = 1, zy = 1, px = 0, py = 0;
	bool isDefault() const
	{
		return std::abs(zx - 1) < 1e-4 && std::abs(zy - 1) < 1e-4 && std::abs(px) < 1e-4 && std::abs(py) < 1e-4;
	}
	/* vMix: the picture's centre at ((1 + PanX) / 2, (1 - PanY) / 2) of the frame, ZoomX / ZoomY of
	 * its size */
	double x() const { return (1.0 + px) / 2.0 - zx / 2.0; }
	double y() const { return (1.0 - py) / 2.0 - zy / 2.0; }
};

Pos readPos(const Node &mp)
{
	Pos p;
	p.hidden = truthy(mp.childText("Hidden"));
	p.zx = num(mp.childText("ZoomX"), 1);
	p.zy = num(mp.childText("ZoomY"), 1);
	p.px = num(mp.childText("PanX"), 0);
	p.py = num(mp.childText("PanY"), 0);
	return p;
}

struct Action {
	QString function;
	QString value;
	QString duration;
	QString inputKey;    /* vMix input key */
	int inputNumber = 0; /* 1-based, 0 = none */
	QString inputRef;    /* a name or number as a script wrote it */
	int delayMs = 0;
};

Action readAction(const Node &n)
{
	Action a;
	a.function = n.childText("Function");
	a.value = n.childText("Value");
	a.duration = n.childText("Duration");
	if (a.duration == "0")
		a.duration.clear();
	if (const Node *in = n.child("Input")) {
		if (in->kids.empty()) {
			a.inputRef = in->text.trimmed();
		} else {
			const QString k = in->childText("Key");
			if (!k.isEmpty() && k != kNoKey)
				a.inputKey = k;
			a.inputNumber = in->childText("Number").toInt();
			/* "by number": the input in that place, whatever its key */
			if (n.childText("GetInputByNumber").compare("true", Qt::CaseInsensitive) == 0 &&
			    a.inputNumber > 0)
				a.inputKey.clear();
		}
	}
	a.delayMs = (int)num(n.childText("Delay"), 0);
	return a;
}

struct VTrigger {
	QString event; /* vMix: OnTransitionIn, OnOverlayIn ... */
	Action act;
	bool disabled = false;
};

struct Field {
	QString name; /* "Headline.Text", "Logo.Source" */
	QString value;
	bool hidden = false;
};

/* a GT text field's timer settings (CountdownXML, one per text field in order) */
struct VCountdown {
	QString start, duration, format;
	bool reverse = false; /* counts up */
};

struct VInput {
	int type = -1;
	QString key, title, text;
	QHash<QString, QString> a;
	QVector<Pos> pos; /* [0] the input itself, [1..10] its layers */
	QString layers[kMaxLayers];
	QVector<VTrigger> triggers;
	QVector<Field> fields;
	QVector<VCountdown> countdowns;
	QVector<QPair<QString, QString>> bindings; /* field -> "table|column" */
	QStringList listFiles;

	QString at(const char *k) const { return a.value(QLatin1String(k)); }
	bool flag(const char *k, bool def = false) const { return truthy(at(k), def); }
	double real(const char *k, double def) const { return num(at(k), def); }
};

struct VOverlay {
	bool set = false;
	QString effect;
	int duration = 500;
	Pos pos;
	bool pip = false;
	QString input;
	/* what Tallyfox's overlay channels don't have: reported */
	bool stinger = false, border = false, rotated = false;
	double alpha = 1.0;
	int autoHideMs = 0;
};

struct VShortcut {
	QString title, keys, dotnetKeys, function, value, duration;
	QString inputKey;
	int inputNumber = 0;
	bool byNumber = false;
	bool disabled = false;
	bool controllerOnly = false; /* MIDI, X-keys, Stream Deck: no keyboard key */
};

struct VDataSource {
	QString friendly, title, location, table, xpath;
	bool header = true;
	bool autoNext = false;
	int interval = 5;
};

struct VStream {
	QString name, url, key;
	int kbps = 0;
};

struct VScript {
	QString name, code;
};

} // namespace

struct Project {
	QString path;     /* the file opened */
	QString dir;      /* its folder */
	QString mediaDir; /* a bundle's unpacked media ("" for a plain preset) */
	QString name;
	QHash<QString, QString> mapping; /* bundle: normalized original path -> unpacked file */
	QHash<QString, QString> byName;  /* bundle: lower-case file name -> unpacked file */
	QVector<VInput> inputs;
	int main = -1, preview = -1; /* 0-based */
	int width = 0, height = 0;
	uint32_t fpsNum = 0, fpsDen = 1;
	VOverlay overlays[16];
	QVector<VShortcut> shortcuts;
	double busVolume[8] = {1, 1, 1, 1, 1, 1, 1, 1};
	bool busMuted[8] = {};
	bool busSeen[8] = {};
	QVector<VDataSource> dataSources;
	QVector<VStream> streams;
	QVector<VScript> scripts;
	QStringList notes; /* in the preset but not brought over */
};

/* ---------------------------------------------------------------- reading */

namespace {

QString norm(QString s)
{
	s.replace('\\', '/');
	return s.toLower();
}

QString lastSegment(QString s)
{
	s.replace('\\', '/');
	return s.mid(s.lastIndexOf('/') + 1);
}

/* 100 ns per frame -> a frame rate, snapped to the usual ones */
void frameRate(qint64 ticks, uint32_t &numOut, uint32_t &denOut)
{
	if (ticks <= 0)
		return;
	const double fps = 1e7 / (double)ticks;
	static const struct {
		uint32_t n, d;
	} rates[] = {{24000, 1001}, {24, 1},       {25, 1}, {30000, 1001}, {30, 1},        {48, 1},
		     {50, 1},       {60000, 1001}, {60, 1}, {100, 1},      {120000, 1001}, {120, 1}};
	/* the closest standard rate (29.97 and 30 are only 0.1% apart) */
	double best = 0.002;
	bool found = false;
	for (const auto &r : rates) {
		const double f = (double)r.n / r.d;
		if (std::abs(f - fps) / f < best) {
			best = std::abs(f - fps) / f;
			numOut = r.n;
			denOut = r.d;
			found = true;
		}
	}
	if (found)
		return;
	numOut = (uint32_t)std::lround(fps * 1000);
	denOut = 1000;
}

void readSize(const QString &s, int &w, int &h)
{
	const QStringList p = s.split('x');
	if (p.size() == 2 && p[0].toInt() >= 16 && p[1].toInt() >= 16) {
		w = p[0].toInt();
		h = p[1].toInt();
	}
}

/* "Videos": vMix's list items (one path per line; some versions add a "|" and a flag) */
QStringList listItems(const QString &v)
{
	QStringList out;
	for (QString line : v.split(QRegularExpression("[\r\n]+"), Qt::SkipEmptyParts)) {
		line = line.trimmed();
		const qsizetype bar = line.indexOf('|');
		if (bar > 0)
			line = line.left(bar).trimmed();
		if (!line.isEmpty())
			out << line;
	}
	return out;
}

void readInput(const Node &n, VInput &in)
{
	in.a = n.attrs;
	in.type = n.attr("Type").toInt();
	if (n.attr("Type").isEmpty())
		in.type = -1;
	in.key = n.attr("Key");
	in.title = n.attr("Title").trimmed();
	if (in.title.isEmpty())
		in.title = n.attr("OriginalTitle").trimmed();
	in.text = n.text.trimmed();

	Node pos;
	const QString posXml = n.attr("PositionsExtended").isEmpty() ? n.attr("Positions")
								     : n.attr("PositionsExtended");
	if (parseText(posXml, pos))
		for (const Node &mp : pos.kids)
			in.pos.push_back(readPos(mp));
	for (int l = 0; l < kMaxLayers; l++) {
		const QString k = n.attr(QStringLiteral("Overlay%1").arg(l));
		if (!k.isEmpty() && k != kNoKey)
			in.layers[l] = k;
	}

	Node trig;
	if (parseText(n.attr("Triggers"), trig)) {
		for (const Node &t : trig.kids) {
			VTrigger vt;
			vt.event = t.childText("Trigger");
			if (vt.event.isEmpty())
				vt.event = t.childText("Event");
			if (vt.event.isEmpty())
				vt.event = t.attr("Trigger");
			vt.act = readAction(t);
			vt.disabled = t.childText("Disabled").compare("true", Qt::CaseInsensitive) == 0;
			if (!vt.event.isEmpty() && !vt.act.function.isEmpty())
				in.triggers.push_back(vt);
		}
	}

	Node items;
	if (parseText(n.attr("XML"), items) && items.name == QLatin1String("items")) {
		for (const Node &it : items.kids) {
			Field f;
			f.name = it.attr("name");
			f.value = it.childText("value");
			if (const Node *o = it.child("Object"))
				f.hidden = o->attr("Visible").compare("False", Qt::CaseInsensitive) == 0;
			if (!f.name.isEmpty())
				in.fields.push_back(f);
		}
	}
	Node cds;
	if (parseText(n.attr("CountdownXML"), cds)) {
		for (const Node &c : cds.kids) {
			VCountdown cd;
			cd.start = c.childText("StartString");
			cd.duration = c.childText("DurationString");
			cd.format = c.childText("Format");
			cd.reverse = truthy(c.childText("Reverse"));
			in.countdowns.push_back(cd);
		}
	}
	Node ds;
	if (parseText(n.attr("DataSourcesXML"), ds)) {
		for (const Node &d : ds.kids) {
			const Node *m = d.child("mapper");
			if (!m)
				continue;
			const QString table = m->attr("table"), column = m->attr("column");
			if (column.isEmpty() || column == QLatin1String("Auto") || table == QLatin1String("Default"))
				continue;
			in.bindings.push_back({d.attr("name"), table + "|" + column});
		}
	}
	if (in.type == 14)
		in.listFiles = listItems(n.attr("Videos"));
}

void readOverlays(const Node &o, Project &p)
{
	static const QRegularExpression re("^([A-Za-z]+)(\\d+)$");
	for (const Node &c : o.kids) {
		const QRegularExpressionMatch m = re.match(c.name);
		if (!m.hasMatch())
			continue;
		const int ch = m.captured(2).toInt();
		if (ch < 0 || ch >= 16)
			continue;
		VOverlay &v = p.overlays[ch];
		const QString what = m.captured(1), t = c.text.trimmed();
		v.set = true;
		if (what == QLatin1String("Effect"))
			v.effect = t;
		else if (what == QLatin1String("Duration"))
			v.duration = t.toInt();
		else if (what == QLatin1String("Input") && t != kNoKey)
			v.input = t;
		else if (what == QLatin1String("Mode"))
			v.stinger = t.toInt() == 1;
		else if (what == QLatin1String("Alpha"))
			v.alpha = num(t, 1.0);
		else if (what == QLatin1String("DisplayDuration"))
			v.autoHideMs = t.toInt();
		else if (what == QLatin1String("BorderThickness"))
			v.border = v.border || num(t, 0) > 0;
		else if (what == QLatin1String("MatrixPosition")) {
			Node mp;
			if (parseText(t, mp)) {
				v.pos = readPos(mp);
				v.pip = !v.pos.isDefault();
				const Node *b = mp.child("Border");
				v.border = v.border || (b && truthy(b->childText("Enabled")) && num(b->childText("Thickness"), 0) > 0);
				if (const Node *r = mp.child("Rotate"))
					v.rotated = num(r->childText("X"), 0) != 0 || num(r->childText("Y"), 0) != 0 ||
						    num(r->childText("Z"), 0) != 0;
			}
		}
	}
}

/* .NET's Keys names ("R", "NumPad7", "D1", "R, Shift, Control") -> Qt's portable text */
QString qtKeys(const QString &dotnet)
{
	static const QHash<QString, QString> names = {
		{"Space", "Space"},
		{"Return", "Return"},
		{"Enter", "Return"},
		{"Escape", "Esc"},
		{"Tab", "Tab"},
		{"Back", "Backspace"},
		{"Delete", "Del"},
		{"Insert", "Ins"},
		{"Home", "Home"},
		{"End", "End"},
		{"PageUp", "PgUp"},
		{"Prior", "PgUp"},
		{"PageDown", "PgDown"},
		{"Next", "PgDown"},
		{"Up", "Up"},
		{"Down", "Down"},
		{"Left", "Left"},
		{"Right", "Right"},
		{"Add", "Num++"},
		{"Subtract", "Num+-"},
		{"Multiply", "Num+*"},
		{"Divide", "Num+/"},
		{"Decimal", "Num+."},
		{"OemPeriod", "."},
		{"Oemcomma", ","},
		{"OemMinus", "-"},
		{"Oemplus", "="},
		{"OemQuestion", "/"},
		{"Oem2", "/"},
		{"OemSemicolon", ";"},
		{"Oem1", ";"},
		{"OemOpenBrackets", "["},
		{"Oem4", "["},
		{"OemCloseBrackets", "]"},
		{"Oem6", "]"},
		{"OemQuotes", "'"},
		{"Oem7", "'"},
		{"OemPipe", "\\"},
		{"Oem5", "\\"},
		{"Oemtilde", "`"},
		{"Oem3", "`"},
		{"Pause", "Pause"},
		{"Scroll", "ScrollLock"},
		{"PrintScreen", "Print"},
	};
	QStringList mods;
	QString key;
	for (QString part : dotnet.split(',', Qt::SkipEmptyParts)) {
		part = part.trimmed();
		if (part == QLatin1String("Control") || part == QLatin1String("ControlKey"))
			mods << "Ctrl";
		else if (part == QLatin1String("Shift") || part == QLatin1String("ShiftKey"))
			mods << "Shift";
		else if (part == QLatin1String("Alt") || part == QLatin1String("Menu"))
			mods << "Alt";
		else if (part == QLatin1String("None"))
			continue;
		else if (part.size() == 1 && part[0].isLetter())
			key = part.toUpper();
		else if (part.size() == 2 && part[0] == 'D' && part[1].isDigit())
			key = part.mid(1);
		else if (part.startsWith(QLatin1String("NumPad")) && part.size() == 7 && part[6].isDigit())
			key = "Num+" + part.mid(6);
		else if (part.size() <= 3 && part[0] == 'F' && part.mid(1).toInt() >= 1 && part.mid(1).toInt() <= 24)
			key = part;
		else if (names.contains(part))
			key = names.value(part);
		else
			return QString();
	}
	if (key.isEmpty())
		return QString();
	/* Qt orders modifiers Ctrl, Alt, Shift */
	QStringList ordered;
	for (const char *m : {"Ctrl", "Alt", "Shift"})
		if (mods.contains(QLatin1String(m)))
			ordered << QLatin1String(m);
	ordered << key;
	const QString text = ordered.join('+');
	return QKeySequence::fromString(text, QKeySequence::PortableText).isEmpty() ? QString() : text;
}

void readShortcuts(const Node &s, Project &p)
{
	const Node *arr = s.find("ArrayOfShortcut");
	Node parsed;
	if (!arr && parseText(s.text, parsed))
		arr = &parsed;
	if (!arr)
		return;
	for (const Node &n : arr->kids) {
		if (n.name != QLatin1String("Shortcut"))
			continue;
		VShortcut v;
		v.title = n.childText("Title");
		v.function = n.childText("Function");
		v.value = n.childText("Value");
		v.duration = n.childText("Duration");
		v.disabled = truthy(n.childText("Disabled"));
		v.byNumber = truthy(n.childText("GetInputByNumber"));
		if (const Node *in = n.child("Input")) {
			const QString k = in->childText("Key");
			if (!k.isEmpty() && k != kNoKey)
				v.inputKey = k;
			v.inputNumber = in->childText("Number").toInt();
		}
		v.dotnetKeys = n.childText("ExpandedKey");
		if (v.dotnetKeys.isEmpty() || v.dotnetKeys == QLatin1String("None"))
			v.dotnetKeys = n.childText("Key");
		if (v.dotnetKeys == QLatin1String("None"))
			v.dotnetKeys.clear();
		v.keys = qtKeys(v.dotnetKeys);
		v.controllerOnly = v.dotnetKeys.isEmpty();
		if (!v.function.isEmpty())
			p.shortcuts.push_back(v);
	}
}

void readDataSources(const Node &d, Project &p)
{
	const Node *list = d.find("datasources");
	if (!list)
		return;
	for (const Node &ds : list->kids) {
		for (const Node &inst : ds.kids) {
			if (inst.name != QLatin1String("instance"))
				continue;
			VDataSource v;
			v.friendly = ds.attr("friendlyName");
			v.title = inst.attr("title");
			if (const Node *t = inst.find("table")) {
				v.table = t->attr("name");
				if (const Node *an = t->child("autoNext")) {
					v.autoNext = truthy(an->attr("enabled"));
					v.interval = std::max(1, an->attr("interval").toInt());
				}
			}
			if (const Node *x = inst.find("xml")) {
				v.location = x->childText("url");
				if (v.location.isEmpty())
					v.location = x->childText("Url");
				if (v.location.isEmpty())
					v.location = x->childText("FileName");
				v.xpath = x->childText("XPath");
				const QString h = x->childText("FirstRowColumnNames");
				if (!h.isEmpty())
					v.header = truthy(h);
			}
			p.dataSources.push_back(v);
		}
	}
}

void readStreams(const Node &s, Project &p)
{
	std::vector<const Node *> profiles;
	for (const Node &c : s.kids)
		if (c.name == QLatin1String("StreamingSetting"))
			profiles.push_back(&c);
	if (profiles.empty())
		return;
	const int sel = std::clamp(s.attr("SelectedIndex").toInt(), 0, (int)profiles.size() - 1);
	const Node &pr = *profiles[(size_t)sel];
	for (int i = 0; i < 5; i++) {
		Node d;
		if (!parseText("<d>" + pr.childText(QStringLiteral("Destination%1").arg(i)) + "</d>", d))
			continue;
		VStream v;
		v.url = d.childText("URL");
		v.key = d.childText("Stream");
		if (v.url.isEmpty())
			continue;
		const QString en = pr.childText(i == 0 ? QStringLiteral("VideoEnabled")
						       : QStringLiteral("VideoEnabled%1").arg(i + 1));
		if (en == QLatin1String("0"))
			continue;
		const QString rate = pr.childText(i == 0 ? QStringLiteral("VideoDataRate")
							 : QStringLiteral("VideoDataRate%1").arg(i + 1));
		v.kbps = (rate.isEmpty() ? pr.childText("VideoDataRate") : rate).toInt();
		v.name = QUrl(v.url).host();
		if (v.name.isEmpty())
			v.name = QStringLiteral("Stream %1").arg(i + 1);
		p.streams.push_back(v);
	}
}

/* everything but the inputs */
void readRest(const Node &root, Project &p)
{
	int recW = 0, recH = 0;
	qint64 recTicks = 0;
	for (const Node &c : root.kids) {
		const QString &n = c.name;
		if (n == QLatin1String("State")) {
			bool ok = false;
			const int m = c.attr("Main").toInt(&ok);
			p.main = ok ? m : -1;
			const int pv = c.attr("Preview").toInt(&ok);
			p.preview = ok ? pv : -1;
			Node lists;
			bool listed = false;
			std::function<void(const Node &)> scan = [&](const Node &x) {
				if ((x.name == QLatin1String("PlayList") || x.name == QLatin1String("PlayLists")) &&
				    !x.kids.empty())
					listed = true;
				for (const Node &k : x.kids)
					if (!listed && x.name != QLatin1String("PlayLists"))
						scan(k);
			};
			if (parseText(c.attr("PlayLists"), lists))
				scan(lists);
			if (listed)
				p.notes << QStringLiteral(
					"vMix's Playlist (the running order of inputs) isn't brought over. "
					"Triggers or a List input can do the same here.");
		} else if (n == QLatin1String("OutputFormat")) {
			readSize(c.attr("OutputSize"), p.width, p.height);
			frameRate(c.attr("OutputFrameRate").toLongLong(), p.fpsNum, p.fpsDen);
			int ndi = 0;
			for (const char *k :
			     {"NDIOutputExternal", "NDIOutputExternal2", "NDIOutputExternal3", "NDIOutputExternal4"})
				ndi += truthy(c.attr(QLatin1String(k))) ? 1 : 0;
			if (ndi)
				p.notes << QStringLiteral(
						   "vMix sent NDI on %1 of its outputs. Add NDI outputs under External "
						   "Outputs if you need them.")
						   .arg(ndi);
		} else if (n == QLatin1String("RecordingSettings")) {
			readSize(c.childText("Size"), recW, recH);
			recTicks = c.childText("FrameRate").toLongLong();
			const QString file = c.childText("Filename");
			if (!file.isEmpty())
				p.notes << QStringLiteral(
						   "vMix recorded to %1. Tallyfox records where Settings > Recording "
						   "says.")
						   .arg(file);
		} else if (n == QLatin1String("OverlaySettings")) {
			readOverlays(c, p);
		} else if (n == QLatin1String("Shortcuts")) {
			readShortcuts(c, p);
		} else if (n.startsWith(QLatin1String("AudioMaster")) || n.startsWith(QLatin1String("AudioBus"))) {
			int bus = -1;
			if (n == QLatin1String("AudioMaster"))
				bus = 0;
			else if (n.size() == 9)
				bus = n[8].unicode() - 'A' + 1;
			if (bus >= 0 && bus < 8) {
				p.busSeen[bus] = true;
				p.busVolume[bus] = num(c.attr("Volume"), 1);
				p.busMuted[bus] = truthy(c.attr("Muted"));
			}
		} else if (n == QLatin1String("DataSources")) {
			readDataSources(c, p);
		} else if (n == QLatin1String("StreamingSettings")) {
			readStreams(c, p);
		} else if (n == QLatin1String("Scripting")) {
			for (const Node &s :
			     c.find("ArrayOfScript") ? c.find("ArrayOfScript")->kids : std::vector<Node>()) {
				VScript v;
				v.name = s.childText("Name");
				if (v.name.isEmpty())
					v.name = s.attr("Name");
				v.code = s.child("Code") ? s.child("Code")->text : s.text;
				if (!v.name.isEmpty())
					p.scripts.push_back(v);
			}
		} else if (n == QLatin1String("MultiCorderSettings")) {
			int on = 0;
			for (const Node &k : c.kids)
				if (k.name.startsWith(QLatin1String("MultiCorderEnabled")) && truthy(k.text.trimmed()))
					on++;
			if (on)
				p.notes << QStringLiteral(
						   "%1 input%2 recorded in vMix's MultiCorder. Tick them in Tallyfox's "
						   "MultiCorder to record them again.")
						   .arg(on)
						   .arg(on == 1 ? "" : "s");
		} else if (n == QLatin1String("Activators")) {
			if (c.find("activator") || c.find("Activator"))
				p.notes << QStringLiteral("vMix Activators (controller lights) aren't brought over.");
		}
	}
	if (!p.width && recW) {
		p.width = recW;
		p.height = recH;
	}
	if (!p.fpsNum && recTicks)
		frameRate(recTicks, p.fpsNum, p.fpsDen);
}

QString writableFolderNear(const QString &where, const QString &base)
{
	QString dir = where;
	QFile probe(QDir(dir).filePath(".tallyfox-write-test"));
	if (probe.open(QIODevice::WriteOnly)) {
		probe.close();
		probe.remove();
	} else {
		dir = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
			      .filePath("Tallyfox Projects");
		QDir().mkpath(dir);
	}
	QString folder = QDir(dir).filePath(base);
	for (int i = 2; QFileInfo::exists(folder) && !QDir(folder).isEmpty(); i++)
		folder = QDir(dir).filePath(QStringLiteral("%1 (%2)").arg(base).arg(i));
	return folder;
}

/* bundle entries are named like parts of an Office file: "%20" for a space */
QString partName(const QString &name)
{
	QString n = QUrl::fromPercentEncoding(name.toUtf8());
	if (n.startsWith('/'))
		n = n.mid(1);
	return n;
}

bool unpackBundle(QWidget *parent, const QString &path, Project &p, QByteArray &preset)
{
	ZipReader zip;
	if (!zip.open(path)) {
		QMessageBox::warning(parent, "Tallyfox Studio", zip.error());
		return false;
	}
	const ZipReader::Entry *presetEntry = nullptr, *mappings = nullptr;
	for (const auto &e : zip.entries()) {
		const QString n = partName(e.name).toLower();
		if (n == QLatin1String("preset.xml"))
			presetEntry = &e;
		else if (n == QLatin1String("mappings.xml"))
			mappings = &e;
		else if (!presetEntry && n.endsWith(QLatin1String(".vmix")) && !n.contains('/'))
			presetEntry = &e;
	}
	if (!presetEntry) {
		QMessageBox::warning(
			parent, "Tallyfox Studio",
			QStringLiteral("%1 doesn't contain a vMix preset.").arg(QFileInfo(path).fileName()));
		return false;
	}
	preset = zip.readAny(*presetEntry);
	if (preset.isEmpty()) {
		QMessageBox::warning(parent, "Tallyfox Studio",
				     QStringLiteral("The preset in %1 couldn't be read.\n\n%2")
					     .arg(QFileInfo(path).fileName(), zip.error()));
		return false;
	}
	QVector<QPair<QString, QString>> maps; /* original path, name in the bundle */
	if (mappings) {
		Node m;
		if (parseBytes(zip.readAny(*mappings), m))
			for (const Node &c : m.kids)
				maps.push_back({c.attr("originalFilename"), partName(c.attr("newFilename"))});
	}

	const QString folder = writableFolderNear(QFileInfo(path).absolutePath(), QFileInfo(path).completeBaseName());
	if (!QDir().mkpath(folder)) {
		QMessageBox::warning(parent, "Tallyfox Studio",
				     QStringLiteral("Couldn't create %1.").arg(QDir::toNativeSeparators(folder)));
		return false;
	}
	obs_log(LOG_INFO, "Unpacking vMix bundle %s into %s", path.toUtf8().constData(), folder.toUtf8().constData());

	QVector<const ZipReader::Entry *> media;
	quint64 total = 0;
	for (const auto &e : zip.entries()) {
		const QString n = partName(e.name);
		if (&e == presetEntry || &e == mappings || e.isDir() || n.startsWith('[') ||
		    n.endsWith(QLatin1String(".raw"), Qt::CaseInsensitive) || n.startsWith(QLatin1String("_rels/")))
			continue;
		if (!ZipReader::safeName(n)) {
			obs_log(LOG_WARNING, "vMix bundle entry with an unsafe name skipped: %s",
				n.toUtf8().constData());
			continue;
		}
		media << &e;
		total += e.size;
	}
	QProgressDialog prog(QStringLiteral("Unpacking %1…").arg(QFileInfo(path).fileName()), "Cancel", 0, 1000,
			     parent);
	prog.setWindowModality(Qt::WindowModal);
	prog.setMinimumDuration(300);
	quint64 before = 0;
	auto tick = [&](qint64 done) {
		prog.setValue(total ? int((before + (quint64)done) * 1000.0 / total) : 0);
		return !prog.wasCanceled();
	};
	QStringList failed;
	for (const ZipReader::Entry *e : media) {
		const QString n = partName(e->name);
		const QString dest = QDir(folder).filePath(n);
		prog.setLabelText(QStringLiteral("Unpacking %1…").arg(QFileInfo(n).fileName()));
		QDir().mkpath(QFileInfo(dest).absolutePath());
		bool ok = false;
		if (e->method == 0) {
			ok = zip.extract(*e, dest, tick);
			if (!ok && zip.error() == QLatin1String("Cancelled"))
				return false;
		} else {
			/* vMix packs with compression: unpacked in memory (big videos are usually stored) */
			const QByteArray data = zip.readAny(*e, 1536LL * 1024 * 1024);
			QFile f(dest);
			ok = (!data.isEmpty() || e->size == 0) && f.open(QIODevice::WriteOnly) &&
			     f.write(data) == data.size();
			f.close();
			if (prog.wasCanceled())
				return false;
		}
		before += e->size;
		tick(0);
		if (!ok) {
			failed << n;
			continue;
		}
		/* "<input key>.<file name>": known by its file name too */
		QString plain = QFileInfo(n).fileName();
		static const QRegularExpression keyPrefix("^[0-9a-fA-F-]{36}\\.");
		plain.remove(keyPrefix);
		if (!p.byName.contains(plain.toLower()))
			p.byName.insert(plain.toLower(), dest);
	}
	prog.setValue(1000);
	for (const auto &m : maps) {
		const QString local = QDir(folder).filePath(m.second);
		if (!QFileInfo::exists(local))
			continue;
		p.mapping.insert(norm(m.first), local);
		const QString name = lastSegment(m.first).toLower();
		if (!name.isEmpty())
			p.byName.insert(name, local);
	}
	p.mediaDir = folder;
	if (!failed.isEmpty())
		p.notes << QStringLiteral("%1 file(s) in the bundle couldn't be unpacked: %2")
				   .arg(failed.size())
				   .arg(failed.mid(0, 6).join(", "));
	obs_log(LOG_INFO, "Unpacked vMix bundle: %d files", (int)media.size());
	return true;
}

} // namespace

bool isVmixFile(const QString &path)
{
	return path.endsWith(QLatin1String(".vmix"), Qt::CaseInsensitive) ||
	       path.endsWith(QLatin1String(".vmixzip"), Qt::CaseInsensitive);
}

std::shared_ptr<Project> load(QWidget *parent, const QString &path)
{
	auto p = std::make_shared<Project>();
	p->path = path;
	p->dir = QFileInfo(path).absolutePath();
	p->name = QFileInfo(path).completeBaseName();
	QByteArray xml;
	if (path.endsWith(QLatin1String(".vmixzip"), Qt::CaseInsensitive)) {
		if (!unpackBundle(parent, path, *p, xml))
			return nullptr;
	} else {
		QFile f(path);
		if (!f.open(QIODevice::ReadOnly)) {
			QMessageBox::warning(
				parent, "Tallyfox Studio",
				QStringLiteral("%1 couldn't be opened.").arg(QDir::toNativeSeparators(path)));
			return nullptr;
		}
		xml = f.readAll();
	}
	Node root;
	QString err;
	if (!parseBytes(xml, root, &err) || root.name != QLatin1String("XML")) {
		QString why =
			root.name == QLatin1String("vmix")
				? QStringLiteral("It is vMix's live status (what its web API sends), not a saved "
						 "preset. In vMix, use File > Save Preset.")
				: QStringLiteral("It isn't a vMix preset%1.").arg(err.isEmpty() ? "" : " (" + err + ")");
		QMessageBox::warning(parent, "Tallyfox Studio",
				     QStringLiteral("%1 can't be opened.\n\n%2").arg(QFileInfo(path).fileName(), why));
		return nullptr;
	}
	for (const Node &c : root.kids) {
		if (c.name != QLatin1String("Input"))
			continue;
		VInput in;
		readInput(c, in);
		p->inputs.push_back(in);
	}
	readRest(root, *p);
	obs_log(LOG_INFO, "Read vMix preset %s: %d inputs, %d shortcuts, %d data sources, %d scripts",
		path.toUtf8().constData(), (int)p->inputs.size(), (int)p->shortcuts.size(), (int)p->dataSources.size(),
		(int)p->scripts.size());
	return p;
}

QString suggestedName(const Project &p)
{
	return p.name.isEmpty() ? QStringLiteral("vMix project") : p.name;
}

QJsonObject canvasDoc(const Project &p)
{
	QJsonObject doc;
	if (p.width < 16 || p.height < 16 || !p.fpsNum)
		return doc;
	QJsonObject canvas;
	canvas["width"] = p.width;
	canvas["height"] = p.height;
	canvas["fps_num"] = (int)p.fpsNum;
	canvas["fps_den"] = (int)p.fpsDen;
	QJsonObject head;
	head["canvas"] = canvas;
	doc["tallyfox_project"] = head;
	return doc;
}

/* ---------------------------------------------------------------- building */

namespace {

struct Report {
	QStringList look; /* needs a look */
	QStringList left; /* not brought over */
	int inputs = 0, placeholders = 0, layers = 0, triggers = 0, shortcuts = 0, dataSources = 0, streams = 0,
	    scripts = 0, titles = 0;
};

/* finds the files a preset names, wherever they are now */
class Resolver {
public:
	explicit Resolver(const Project &p) : m_p(p) {}

	QString file(const QString &raw, bool &found)
	{
		found = false;
		if (raw.trimmed().isEmpty())
			return QString();
		const QString mapped = m_p.mapping.value(norm(raw));
		if (!mapped.isEmpty()) {
			found = true;
			return mapped;
		}
		QString slash = raw.trimmed();
		slash.replace('\\', '/');
		const bool absolute = slash.startsWith('/') || (slash.size() > 1 && slash[1] == ':');
		if (absolute && QFileInfo::exists(raw)) {
			found = true;
			return raw;
		}
		auto tryPath = [&](const QString &dir, const QString &rel) {
			if (dir.isEmpty())
				return QString();
			const QString f = QDir(dir).filePath(rel);
			return QFileInfo::exists(f) ? f : QString();
		};
		QString hit;
		if (!absolute) {
			hit = tryPath(m_p.dir, slash);
			if (hit.isEmpty())
				hit = tryPath(m_p.mediaDir, slash);
		}
		const QString name = lastSegment(raw);
		if (hit.isEmpty() && !name.isEmpty()) {
			hit = m_p.byName.value(name.toLower());
			if (hit.isEmpty())
				hit = tryPath(m_p.dir, name);
			if (hit.isEmpty())
				hit = tryPath(m_p.mediaDir, name);
			if (hit.isEmpty())
				hit = index().value(name.toLower());
		}
		if (!hit.isEmpty()) {
			found = true;
			return QDir::cleanPath(hit);
		}
		return raw.trimmed();
	}

private:
	/* files below the preset's folder (a little way down, and not too many) */
	const QHash<QString, QString> &index()
	{
		if (m_indexed)
			return m_index;
		m_indexed = true;
		const QString root = QDir::cleanPath(m_p.dir);
		const int rootDepth = (int)root.count('/');
		QDirIterator it(root, QDir::Files | QDir::Readable | QDir::NoDotAndDotDot,
				QDirIterator::Subdirectories);
		int n = 0;
		while (it.hasNext() && n < 4000) {
			const QString f = it.next();
			if ((int)QDir::cleanPath(f).count('/') - rootDepth > 3)
				continue;
			n++;
			const QString key = QFileInfo(f).fileName().toLower();
			if (!m_index.contains(key))
				m_index.insert(key, f);
		}
		return m_index;
	}
	const Project &m_p;
	QHash<QString, QString> m_index;
	bool m_indexed = false;
};

QString firstType(std::initializer_list<const char *> ids)
{
	for (const char *id : ids)
		if (obs_source_get_display_name(id))
			return QString::fromUtf8(id);
	return QString();
}

void canvasSize(int &w, int &h)
{
	obs_video_info ovi = {};
	w = 1920;
	h = 1080;
	if (obs_get_video_info(&ovi)) {
		w = (int)ovi.base_width;
		h = (int)ovi.base_height;
	}
}

/* vMix colours are signed ARGB numbers; OBS keeps 0xAABBGGRR */
long long obsColour(qint64 argb)
{
	const auto v = (uint32_t)argb;
	const uint32_t a = v >> 24, r = (v >> 16) & 0xff, g = (v >> 8) & 0xff, b = v & 0xff;
	return (long long)((a << 24) | (b << 16) | (g << 8) | r);
}

/* vMix effect (a name, or an overlay channel's number) -> an OBS transition */
QString obsEffect(const QString &effect, int durationMs)
{
	const QString e = effect.trimmed().toLower();
	bool isNum = false;
	const int code = e.toInt(&isNum);
	if (e.isEmpty() || isNum)
		return (isNum && code == 0 && durationMs <= 1) ? QStringLiteral("cut_transition")
							       : QStringLiteral("fade_transition");
	if (e == QLatin1String("cut"))
		return "cut_transition";
	if (e.startsWith(QLatin1String("merge")))
		return "swipe_transition";
	if (e.startsWith(QLatin1String("wipe")) || e.contains(QLatin1String("circle")))
		return "wipe_transition";
	if (e.startsWith(QLatin1String("slide")) || e.startsWith(QLatin1String("fly")) ||
	    e.startsWith(QLatin1String("cube")) || e.startsWith(QLatin1String("vert")))
		return "slide_transition";
	return "fade_transition";
}

/* makes the source and the input, keeping vMix's key when it's free */
QString addSource(const QString &type, const QString &title, obs_data_t *settings, const QString &vkey)
{
	const QByteArray id = type.toUtf8();
	if (type.isEmpty() || !obs_source_get_display_name(id.constData()))
		return QString();
	OBSSourceAutoRelease src = obs_source_create_private(id.constData(), title.toUtf8().constData(), settings);
	if (!src)
		return QString();
	const QString key = (!vkey.isEmpty() && !ENGINE->inputByKey(vkey)) ? vkey : QString();
	return ENGINE->addInput(src, title, key);
}

/* the device of this name among the connected ones; prefers one no other input took */
QString matchDevice(const QVector<QPair<QString, QString>> &devices, const QString &wanted, QSet<QString> &used)
{
	const QString w = wanted.trimmed().toLower();
	if (w.isEmpty())
		return QString();
	for (int pass = 0; pass < 2; pass++) {
		for (const auto &d : devices) {
			if (used.contains(d.second))
				continue;
			const QString n = d.first.trimmed().toLower();
			if (pass == 0 ? n == w : (!n.isEmpty() && (n.contains(w) || w.contains(n)))) {
				used.insert(d.second);
				return d.second;
			}
		}
	}
	return QString();
}

/* ---- GT titles (.gtzip: a zip with document.xml, resources.xml and the pictures) */

void triple(const QString &s, double &a, double &b)
{
	const QStringList p = s.split(',');
	if (p.size() >= 2) {
		a = num(p[0], a);
		b = num(p[1], b);
	}
}

/* a <Brush>: its colour (a gradient's first stop) and, for a picture fill, the picture */
struct Brush {
	QColor colour;
	QString bitmap;
};

Brush readBrush(const Node &el, const QString &prop)
{
	Brush b;
	const QString direct = el.attr(prop);
	if (direct.startsWith('#')) {
		b.colour = QColor(direct);
		return b;
	}
	const Node *holder = el.child(el.name + "." + prop);
	const Node *brush = holder ? holder->child("Brush") : nullptr;
	if (!brush)
		return b;
	const QString type = brush->attr("Type");
	if (type.contains("Gradient", Qt::CaseInsensitive)) {
		if (const Node *stops = brush->child("Brush.Stops"))
			if (const Node *first = stops->child("GradientStop"))
				b.colour = QColor(first->attr("Color"));
	}
	if (!b.colour.isValid() && brush->attr("Color").startsWith('#'))
		b.colour = QColor(brush->attr("Color"));
	if (type.compare("Bitmap", Qt::CaseInsensitive) == 0)
		if (const Node *bm = brush->find("Bitmap"))
			b.bitmap = bm->attr("Source");
	return b;
}

struct GtShadow {
	bool on = false;
	QPointF offset{5, 5};
	double blur = 3;
	QColor colour{0, 0, 0, 128};
};

/* GT's crop of an element: the part of its box that shows (fractions of the box), with a soft
 * edge in pixels of the box outside each cut. Absent: nothing cut, 8 px edges */
struct GtCrop {
	QRectF range{0, 0, 1, 1}; /* left, top, right, bottom as a rect */
	QMarginsF feather{8, 8, 8, 8};
	bool cuts() const
	{
		return range.left() > 1e-4 || range.top() > 1e-4 || range.right() < 1 - 1e-4 ||
		       range.bottom() < 1 - 1e-4;
	}
};

/* how a picture element was cropped and shadowed, to do the same to a picture put in its place */
struct GtBake {
	GtCrop crop;
	GtShadow shadow;
	bool stretch = false;
	QRectF rect; /* the element's box before the shadow's margin */
};

struct GtContext {
	ZipReader *zip = nullptr;
	QHash<QString, QString> resources; /* lower-case logical path -> entry in the zip */
	QString imagesDir;
	TitleDoc *doc = nullptr;
	std::vector<QStringList> groups; /* per element: the layers it is in (for animations) */
	int lostShadows = 0;             /* drop shadows behind plain boxes (Tallyfox boxes have none) */
	QHash<QString, GtBake> *bakes = nullptr;
};

/* GT's drop shadow on an element: <Image.Effects><Effect Type="Shadow" Offset="5,5" .../> */
GtShadow gtShadow(const Node &c)
{
	GtShadow sh;
	for (const Node &k : c.kids) {
		if (!k.name.endsWith(QLatin1String(".Effects"), Qt::CaseInsensitive))
			continue;
		for (const Node &ef : k.kids) {
			if (ef.attr("Type").compare("Shadow", Qt::CaseInsensitive) != 0 &&
			    ef.attr("Type").compare("DropShadow", Qt::CaseInsensitive) != 0)
				continue;
			sh.on = true;
			const QStringList o = ef.attr("Offset").split(',');
			if (o.size() >= 2)
				sh.offset = QPointF(num(o[0], 5), num(o[1], 5));
			sh.blur = std::clamp(num(ef.attr("BlurAmount"), 3), 0.0, 50.0);
			const QColor col(ef.attr("Color"));
			if (col.isValid())
				sh.colour = col;
		}
	}
	return sh;
}

GtCrop gtCrop(const Node &c)
{
	GtCrop cr;
	const Node *n = nullptr;
	for (const Node &k : c.kids)
		if (k.name.endsWith(QLatin1String(".Crop"), Qt::CaseInsensitive))
			n = k.child("Crop");
	if (!n)
		return cr;
	const QStringList r = n->attr("Range").split(',');
	if (r.size() == 4) {
		const double x0 = std::clamp(num(r[0], 0), 0.0, 1.0), y0 = std::clamp(num(r[1], 0), 0.0, 1.0);
		const double x1 = std::clamp(num(r[2], 1), 0.0, 1.0), y1 = std::clamp(num(r[3], 1), 0.0, 1.0);
		if (x1 > x0 && y1 > y0)
			cr.range = QRectF(QPointF(x0, y0), QPointF(x1, y1));
	}
	const QStringList f = n->attr("Feather").split(',');
	if (f.size() == 4)
		cr.feather = QMarginsF(std::clamp(num(f[0], 8), 0.0, 100.0), std::clamp(num(f[1], 8), 0.0, 100.0),
				       std::clamp(num(f[2], 8), 0.0, 100.0), std::clamp(num(f[3], 8), 0.0, 100.0));
	return cr;
}

/* how much of a pixel shows along one axis: solid inside the cut, a linear ramp of `fa` (and
 * `fb`) beyond the near (and far) cut, as GT draws it */
double gtRamp(double u, double cutA, double cutB, double fa, double fb)
{
	double v = 1;
	if (cutA > 1e-4) {
		if (u < cutA - fa)
			return 0;
		if (u < cutA && fa > 0)
			v *= (u - (cutA - fa)) / fa;
		else if (u < cutA)
			return 0;
	}
	if (cutB < 1 - 1e-4) {
		if (u > cutB + fb)
			return 0;
		if (u > cutB && fb > 0)
			v *= 1 - (u - cutB) / fb;
		else if (u > cutB)
			return 0;
	}
	return v;
}

/* GT crops and shadows pictures itself; Tallyfox titles show a picture as it is. So the picture is
 * drawn once, here, the way GT shows it in its box (fitted and centred), with the crop and the
 * shadow, and the element's box grows by the shadow's margin so everything keeps its place */
QString bakePicture(const QString &path, const GtCrop &crop, const GtShadow &sh, bool stretch, QRectF &rect)
{
	if (rect.width() < 1 || rect.height() < 1)
		return path;
	if (path.isEmpty())
		return path;
	QImage src(path);
	if (src.isNull())
		return path;
	const double W = rect.width(), H = rect.height();
	const double fit = std::min(W / src.width(), H / src.height());
	/* a stretched picture that already has its box's shape looks the same fitted */
	if (stretch && std::abs(W / H - (double)src.width() / src.height()) < 0.01 * W / H)
		stretch = false;
	if (!crop.cuts() && !sh.on && !stretch)
		return path;
	/* work at the picture's own resolution, so nothing gets softer */
	const double k = std::clamp(1.0 / fit, 1.0, 4.0);
	const int cw = std::max(1, (int)std::lround(W * k)), ch = std::max(1, (int)std::lround(H * k));
	QImage img(cw, ch, QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::transparent);
	{
		QPainter p(&img);
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		if (stretch) {
			p.drawImage(QRectF(0, 0, cw, ch), src);
		} else {
			const QSizeF sz(src.width() * fit * k, src.height() * fit * k);
			p.drawImage(QRectF(QPointF((cw - sz.width()) / 2, (ch - sz.height()) / 2), sz), src);
		}
	}
	if (crop.cuts()) {
		const QRectF &r = crop.range;
		const double fl = crop.feather.left() / W, fr = std::min(crop.feather.right() / W, r.right());
		const double ft = crop.feather.top() / H, fb = std::min(crop.feather.bottom() / H, r.bottom());
		std::vector<double> vx((size_t)cw), vy((size_t)ch);
		for (int x = 0; x < cw; x++)
			vx[(size_t)x] = gtRamp((x + 0.5) / cw, r.left(), r.right(), fl, fr);
		for (int y = 0; y < ch; y++)
			vy[(size_t)y] = gtRamp((y + 0.5) / ch, r.top(), r.bottom(), ft, fb);
		for (int y = 0; y < ch; y++) {
			auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
			for (int x = 0; x < cw; x++) {
				const double v = vx[(size_t)x] * vy[(size_t)y];
				if (v >= 1)
					continue;
				const QRgb px = line[x];
				line[x] = qRgba((int)(qRed(px) * v), (int)(qGreen(px) * v), (int)(qBlue(px) * v),
						(int)(qAlpha(px) * v));
			}
		}
	}
	if (sh.on) {
		const double ox = sh.offset.x() * k, oy = sh.offset.y() * k, blur = sh.blur * k;
		const int m = (int)std::ceil(std::max(std::abs(ox), std::abs(oy)) + blur * 2 + 1);
		QImage out(cw + 2 * m, ch + 2 * m, QImage::Format_ARGB32_Premultiplied);
		out.fill(Qt::transparent);
		QImage shadow(out.size(), QImage::Format_ARGB32_Premultiplied);
		shadow.fill(Qt::transparent);
		{
			QPainter p(&shadow);
			p.drawImage(QPointF(m + ox, m + oy), img);
			p.setCompositionMode(QPainter::CompositionMode_SourceIn);
			p.fillRect(shadow.rect(), sh.colour);
		}
		if (blur >= 0.5) {
			/* a soft edge: down and up again, smoothly */
			const double d = std::max(1.0, blur);
			const QSize small(std::max(1, (int)(shadow.width() / d)),
					  std::max(1, (int)(shadow.height() / d)));
			shadow = shadow.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
					 .scaled(out.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		}
		{
			QPainter p(&out);
			p.drawImage(0, 0, shadow);
			p.drawImage(m, m, img);
		}
		img = out;
		rect.adjust(-m / k, -m / k, m / k, m / k);
	}
	const QFileInfo fi(path);
	/* what the picture was made from: the same picture cut or shadowed another way gets its own file */
	const QString key =
		(QStringLiteral("%1,%2,%3,%4|%5,%6,%7,%8|%9") + (stretch ? QStringLiteral("|s") : QString()))
			.arg(crop.range.left())
			.arg(crop.range.top())
			.arg(crop.range.right())
			.arg(crop.range.bottom())
			.arg(crop.feather.left())
			.arg(crop.feather.top())
			.arg(crop.feather.right())
			.arg(crop.feather.bottom())
			.arg(QStringLiteral("%1,%2,%3,%4,%5x%6")
				     .arg(sh.on)
				     .arg(sh.offset.x())
				     .arg(sh.blur)
				     .arg(sh.colour.name(QColor::HexArgb))
				     .arg(W)
				     .arg(H));
	const QString dest = fi.dir().filePath(
		QStringLiteral("%1 (%2).png")
			.arg(fi.completeBaseName(),
			     QString::fromLatin1(
				     QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Md5).toHex().left(8))));
	return img.save(dest, "PNG") ? dest : path;
}

/* a picture inside the title: unpacked once, beside the project */
QString gtImage(GtContext &g, const QString &source)
{
	if (source.isEmpty())
		return QString();
	QString entry = g.resources.value(norm(source));
	if (entry.isEmpty())
		entry = source; /* older titles keep the file under its own name */
	const ZipReader::Entry *hit = nullptr;
	for (const auto &e : g.zip->entries()) {
		const QString n = partName(e.name);
		if (n.compare(entry, Qt::CaseInsensitive) == 0 || norm(n) == norm(entry) ||
		    lastSegment(n).compare(lastSegment(entry), Qt::CaseInsensitive) == 0) {
			hit = &e;
			break;
		}
	}
	if (!hit)
		return QString();
	QString name = lastSegment(source);
	if (name.isEmpty() || !ZipReader::safeName(name))
		name = lastSegment(partName(hit->name)) + ".png";
	const QString dest = QDir(g.imagesDir).filePath(name);
	if (QFileInfo::exists(dest))
		return dest;
	QDir().mkpath(g.imagesDir);
	const QByteArray data = g.zip->readAny(*hit);
	QFile f(dest);
	if (!data.isEmpty() && f.open(QIODevice::WriteOnly) && f.write(data) == data.size())
		return dest;
	return QString();
}

/* where a layer's inner composition lands on the canvas */
struct Place {
	double ox = 0, oy = 0, sx = 1, sy = 1;
	QStringList groups;
};

void gtWalk(GtContext &g, const Node &comp, const Place &at)
{
	for (const Node &c : comp.kids) {
		const QString t = c.name.toLower();
		if (t.contains('.') || t == QLatin1String("storyboard"))
			continue;
		double x = 0, y = 0, w = 0, h = 0;
		triple(c.attr("Location"), x, y);
		triple(c.attr("Dimensions"), w, h);
		if (t == QLatin1String("layer")) {
			const Node *holder = c.child("Layer.Composition");
			const Node *inner = holder ? holder->child("Composition") : nullptr;
			if (!inner)
				continue;
			Place sub = at;
			const double iw = num(inner->attr("Width"), 0), ih = num(inner->attr("Height"), 0);
			sub.ox = at.ox + x * at.sx;
			sub.oy = at.oy + y * at.sy;
			if (iw > 0 && ih > 0 && w > 0 && h > 0) {
				sub.sx = at.sx * w / iw;
				sub.sy = at.sy * h / ih;
			}
			sub.groups << c.attr("Name");
			gtWalk(g, *inner, sub);
			continue;
		}
		if (w <= 0 || h <= 0)
			continue;
		/* Location is the anchor point, the top-left corner unless Anchor says otherwise */
		const QString anchor = c.attr("Anchor");
		if (anchor.endsWith("Center", Qt::CaseInsensitive))
			x -= w / 2;
		else if (anchor.endsWith("Right", Qt::CaseInsensitive))
			x -= w;
		if (anchor.startsWith("Middle", Qt::CaseInsensitive))
			y -= h / 2;
		else if (anchor.startsWith("Bottom", Qt::CaseInsensitive))
			y -= h;

		TitleElement e;
		const Brush fill = readBrush(c, "Fill");
		QString image;
		if (t == QLatin1String("textblock") || t == QLatin1String("ticker")) {
			e.type = TitleElement::Type::Text;
		} else if (t == QLatin1String("image")) {
			e.type = TitleElement::Type::Image;
			const Node *bm = c.find("Bitmap");
			image = bm ? bm->attr("Source") : c.attr("Source");
		} else if (t == QLatin1String("rectangle") || t == QLatin1String("ellipse")) {
			e.type = fill.bitmap.isEmpty() ? TitleElement::Type::Box : TitleElement::Type::Image;
			image = fill.bitmap;
		} else {
			continue;
		}
		e.name = c.attr("Name");
		e.rect = QRectF(at.ox + x * at.sx, at.oy + y * at.sy, w * at.sx, h * at.sy);
		e.opacity = std::clamp(num(c.attr("Opacity"), 1.0), 0.0, 1.0);
		e.visible = c.attr("Visible").compare("False", Qt::CaseInsensitive) != 0;
		e.animIn = e.animOut = QStringLiteral("none");
		if (e.type == TitleElement::Type::Text) {
			e.text = c.attr("Text");
			e.text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
			if (!c.attr("FontFamily").isEmpty())
				e.font = c.attr("FontFamily").split(',').first().trimmed();
			e.size = std::max(4, (int)std::lround(num(c.attr("FontSize"), 48) * std::min(at.sx, at.sy)));
			static const QStringList heavy = {"DemiBold", "SemiBold",   "Bold", "ExtraBold",
							  "Black",    "ExtraBlack", "Heavy"};
			e.bold = heavy.contains(c.attr("FontWeight"), Qt::CaseInsensitive);
			e.italic = c.attr("FontStyle").contains("Italic", Qt::CaseInsensitive);
			const QString al = c.attr("TextAlign");
			e.align = al.startsWith("Center", Qt::CaseInsensitive)  ? 1
				  : al.startsWith("Right", Qt::CaseInsensitive) ? 2
										: 0;
			const QString va = c.attr("VerticalAlign");
			e.valign = va.startsWith("Top", Qt::CaseInsensitive)      ? 0
				   : va.startsWith("Bottom", Qt::CaseInsensitive) ? 2
										  : 1;
			e.shrink = c.attr("AutoSize").compare("Shrink", Qt::CaseInsensitive) == 0;
			e.color = fill.colour.isValid() ? fill.colour : QColor(Qt::white);
			/* GT gives every text a stroke brush; it's drawn only with a thickness */
			const Brush stroke = readBrush(c, "Stroke");
			const double thick = num(c.attr("StrokeThickness"), 0);
			if (stroke.colour.isValid() && stroke.colour.alpha() > 0 && thick > 0) {
				e.outline = stroke.colour;
				e.outlineWidth = std::clamp((int)std::lround(thick), 1, 20);
			}
			if (t == QLatin1String("ticker"))
				e.scrollSpeed = 120;
			e.shadow = gtShadow(c).on;
		} else if (e.type == TitleElement::Type::Image) {
			e.image = gtImage(g, image);
			const GtCrop crop = gtCrop(c);
			const GtShadow sh = gtShadow(c);
			/* GT fits a picture in its box unless told otherwise; a box filled with a picture
			 * is stretched */
			const QString mode = c.attr("SizeMode");
			const bool stretch = t != QLatin1String("image") ||
					     (!mode.isEmpty() && mode.compare("Centered", Qt::CaseInsensitive) != 0 &&
					      mode.compare("Normal", Qt::CaseInsensitive) != 0 &&
					      mode.compare("TopRight", Qt::CaseInsensitive) != 0);
			if (g.bakes && !c.attr("Name").isEmpty())
				g.bakes->insert(c.attr("Name").toLower(), GtBake{crop, sh, stretch, e.rect});
			if (!e.image.isEmpty())
				e.image = bakePicture(e.image, crop, sh, stretch, e.rect);
		} else {
			e.fill = fill.colour.isValid() ? fill.colour : QColor(0, 0, 0, 0);
			if (t == QLatin1String("ellipse"))
				e.radius = (int)std::lround(std::min(e.rect.width(), e.rect.height()) / 2);
			if (e.visible && gtShadow(c).on)
				g.lostShadows++;
		}
		if (e.name.isEmpty())
			e.name = QStringLiteral("%1%2").arg(c.name).arg(g.doc->elements.size() + 1);
		g.doc->elements.push_back(e);
		g.groups.push_back(at.groups);
	}
}

/* GT's storyboards: what each element does when the title comes in and goes out */
void gtAnimations(const Node &root, GtContext &g)
{
	TitleDoc &doc = *g.doc;
	QVector<bool> touchedIn(doc.elements.size(), false), touchedOut(doc.elements.size(), false);
	for (const Node &sb : root.kids) {
		if (sb.name != QLatin1String("Storyboard"))
			continue;
		const QString type = sb.attr("Type");
		const bool out = type.compare("TransitionOut", Qt::CaseInsensitive) == 0;
		if (!type.isEmpty() && !out && type.compare("TransitionIn", Qt::CaseInsensitive) != 0)
			continue; /* pages, data changes, continuous */
		const Node *anims = sb.child("Storyboard.Animations");
		if (!anims)
			continue;
		for (const Node &a : anims->kids) {
			if (truthy(a.attr("Reverse")))
				continue; /* the end of a title that times itself out */
			const QString kind = a.name.toLower(), dir = a.attr("Direction").toLower();
			QString anim;
			if (kind == QLatin1String("fly") || kind == QLatin1String("bounce"))
				anim = dir.startsWith(QLatin1String("top"))
					       ? (dir == QLatin1String("top")            ? "slide-down"
						  : dir.endsWith(QLatin1String("right")) ? "slide-right"
											 : "slide-left")
				       : dir.startsWith(QLatin1String("bottom"))
					       ? (dir == QLatin1String("bottom")         ? "slide-up"
						  : dir.endsWith(QLatin1String("right")) ? "slide-right"
											 : "slide-left")
				       : dir == QLatin1String("right")                                  ? "slide-right"
				       : dir == QLatin1String("center") || dir == QLatin1String("none") ? "fade"
													: "slide-left";
			else if (kind == QLatin1String("fade"))
				anim = "fade";
			else if (kind == QLatin1String("zoom") || kind == QLatin1String("zoomfade") ||
				 kind == QLatin1String("expand"))
				anim = "zoom";
			else if (kind == QLatin1String("reveal"))
				anim = dir.endsWith(QLatin1String("right"))      ? "wipe-left"
				       : dir.startsWith(QLatin1String("center")) ? "zoom"
										 : "wipe-right";
			else
				continue;
			const QString obj = a.attr("Object");
			const int delay = (int)std::lround(num(a.attr("Delay"), 0) * 1000);
			const int ms = (int)std::lround(num(a.attr("Duration"), 1) * 1000);
			for (size_t i = 0; i < doc.elements.size(); i++) {
				TitleElement &e = doc.elements[i];
				if (e.name.compare(obj, Qt::CaseInsensitive) != 0 &&
				    !g.groups[i].contains(obj, Qt::CaseInsensitive))
					continue;
				if (out) {
					/* only the first animation of an element counts */
					if (touchedOut[(int)i])
						continue;
					touchedOut[(int)i] = true;
					e.animOut = anim;
				} else {
					if (touchedIn[(int)i])
						continue;
					touchedIn[(int)i] = true;
					e.animIn = anim;
					e.delayMs = std::clamp(delay, 0, 10000);
					e.animMs = std::clamp(ms, 50, 5000);
				}
			}
		}
	}
	/* no out animation of its own: go the way it came in */
	for (size_t i = 0; i < doc.elements.size(); i++)
		if (!touchedOut[(int)i] && touchedIn[(int)i])
			doc.elements[i].animOut = doc.elements[i].animIn;
}

bool readGt(const QString &path, const QString &imagesDir, TitleDoc &doc, int *lostShadows = nullptr,
	    QHash<QString, GtBake> *bakes = nullptr)
{
	ZipReader zip;
	if (!zip.open(path))
		return false;
	const ZipReader::Entry *d = nullptr, *res = nullptr;
	for (const auto &e : zip.entries()) {
		const QString n = partName(e.name);
		if (n.compare(QLatin1String("document.xml"), Qt::CaseInsensitive) == 0)
			d = &e;
		else if (n.compare(QLatin1String("resources.xml"), Qt::CaseInsensitive) == 0)
			res = &e;
	}
	Node root;
	if (!d || !parseBytes(zip.readAny(*d), root) || root.name != QLatin1String("Composition"))
		return false;
	const double w = num(root.attr("Width"), 0), h = num(root.attr("Height"), 0);
	if (w >= 16 && h >= 16) {
		doc.width = (int)w;
		doc.height = (int)h;
	}
	GtContext g;
	g.zip = &zip;
	g.imagesDir = imagesDir;
	g.doc = &doc;
	g.bakes = bakes;
	Node r;
	if (res && parseBytes(zip.readAny(*res), r))
		for (const Node &rs : r.kids)
			if (const Node *src = rs.child("source"))
				g.resources.insert(norm(rs.attr("filename")), src->attr("guid"));
	gtWalk(g, root, Place());
	gtAnimations(root, g);
	if (lostShadows)
		*lostShadows = g.lostShadows;
	return !doc.elements.empty();
}

/* the title couldn't be redrawn: one plain element per field, in a grid, so text set from the
 * API, data sources and shortcuts still lands somewhere */
void fallbackTitle(const VInput &in, TitleDoc &doc)
{
	const int rows = std::max(1, (doc.height - 120) / 90);
	int i = 0;
	for (const Field &f : in.fields) {
		const qsizetype dot = f.name.lastIndexOf('.');
		TitleElement e;
		e.name = dot > 0 ? f.name.left(dot) : f.name;
		const QString prop = dot > 0 ? f.name.mid(dot + 1) : QStringLiteral("Text");
		e.type = prop.compare("Source", Qt::CaseInsensitive) == 0 ? TitleElement::Type::Image
									  : TitleElement::Type::Text;
		const int col = i / rows, row = i % rows;
		e.rect = QRectF(60 + col * 620, 60 + row * 90, 600, 80);
		e.size = 44;
		e.outlineWidth = 3;
		e.align = 0;
		e.animIn = e.animOut = QStringLiteral("fade");
		doc.elements.push_back(e);
		i++;
	}
}

QString scriptInputRef(const QString &ref, const QHash<QString, QString> &byTitle, const QVector<QString> &keyOf)
{
	bool isNum = false;
	const int n = ref.toInt(&isNum);
	if (isNum && n >= 1 && n <= keyOf.size() && !keyOf[n - 1].isEmpty())
		return keyOf[n - 1];
	const QString k = byTitle.value(ref.toLower());
	return k.isEmpty() ? ref : k;
}

/* a script that only calls functions and waits becomes a trigger with steps; anything else
 * (variables, If, loops) can't run here */
bool scriptSteps(const QString &code, QVector<TriggerAction> &steps, const QHash<QString, QString> &byTitle,
		 const QVector<QString> &keyOf)
{
	static const QRegularExpression call("^API\\.Function\\s*\\(\\s*\"([^\"]+)\"\\s*(.*)\\)$",
					     QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression arg("(\\w+)\\s*:=\\s*(\"([^\"]*)\"|[-\\w.]+)");
	static const QRegularExpression sleep("^Sleep\\s*\\(\\s*(\\d+)\\s*\\)$",
					      QRegularExpression::CaseInsensitiveOption);
	int wait = 0;
	for (QString line : code.split(QRegularExpression("[\r\n]+"))) {
		line = line.trimmed();
		if (line.isEmpty() || line.startsWith('\'') ||
		    line.startsWith(QLatin1String("REM "), Qt::CaseInsensitive))
			continue;
		QRegularExpressionMatch m = sleep.match(line);
		if (m.hasMatch()) {
			wait += m.captured(1).toInt();
			continue;
		}
		m = call.match(line);
		if (!m.hasMatch())
			return false;
		TriggerAction a;
		a.function = m.captured(1);
		a.delayMs = wait;
		wait = 0;
		auto it = arg.globalMatch(m.captured(2));
		while (it.hasNext()) {
			const QRegularExpressionMatch am = it.next();
			const QString name = am.captured(1).toLower();
			const QString value = am.captured(3).isNull() ? am.captured(2) : am.captured(3);
			if (name == QLatin1String("input"))
				a.input = scriptInputRef(value, byTitle, keyOf);
			else if (name == QLatin1String("value"))
				a.value = value;
			else if (name == QLatin1String("duration"))
				a.duration = value;
			else
				return false; /* SelectedName, Mix...: not something a trigger step holds */
		}
		steps.push_back(a);
	}
	return !steps.isEmpty();
}

/* vMix trigger names -> Tallyfox events */
bool triggerEvent(const QString &vmix, QString &event, QString &param)
{
	static const QRegularExpression ov("^OnOverlay(\\d)?(In|Out)(\\d)?$",
					   QRegularExpression::CaseInsensitiveOption);
	param.clear();
	if (vmix.compare("OnTransitionIn", Qt::CaseInsensitive) == 0)
		event = "TransitionIn";
	else if (vmix.compare("OnTransitionOut", Qt::CaseInsensitive) == 0)
		event = "TransitionOut";
	else if (vmix.compare("OnCompletion", Qt::CaseInsensitive) == 0)
		event = "MediaEnded";
	else if (vmix.compare("OnPreviewIn", Qt::CaseInsensitive) == 0)
		event = "PreviewIn";
	else {
		const QRegularExpressionMatch m = ov.match(vmix);
		if (!m.hasMatch())
			return false;
		event = m.captured(2).compare("In", Qt::CaseInsensitive) == 0 ? "OverlayIn" : "OverlayOut";
		param = m.captured(1).isEmpty() ? m.captured(3) : m.captured(1);
	}
	return true;
}

QString niceEvent(const QString &vmix)
{
	QString s = vmix;
	if (s.startsWith(QLatin1String("On")))
		s = s.mid(2);
	static const QRegularExpression camel("([a-z])([A-Z0-9])");
	return s.replace(camel, "\\1 \\2");
}

/* crops a picture once it has a size (a camera or video has none until it delivers one) */
void cropLater(const QString &key, double x1, double x2, double y1, double y2, int tries)
{
	Input *in = ENGINE->inputByKey(key);
	if (!in)
		return;
	const uint32_t w = obs_source_get_width(in->source), h = obs_source_get_height(in->source);
	if (!w || !h) {
		if (tries > 0)
			QTimer::singleShot(500, qApp, [key, x1, x2, y1, y2, tries]() {
				cropLater(key, x1, x2, y1, y2, tries - 1);
			});
		return;
	}
	OBSSourceAutoRelease f = obs_source_create_private("crop_filter", "Crop", nullptr);
	if (!f)
		return;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_bool(s, "relative", true);
	obs_data_set_int(s, "left", std::lround(x1 * w));
	obs_data_set_int(s, "right", std::lround((1.0 - x2) * w));
	obs_data_set_int(s, "top", std::lround(y1 * h));
	obs_data_set_int(s, "bottom", std::lround((1.0 - y2) * h));
	obs_source_update(f, s);
	obs_source_filter_add(in->source, f);
}

class Builder {
public:
	Builder(const Project &p, bool whole) : m_p(p), m_whole(whole), m_files(p)
	{
		canvasSize(m_w, m_h);
		m_base = ENGINE->inputCount();
	}

	void run();
	Report report;

private:
	QString label(int i) const { return QStringLiteral("%1. %2").arg(m_base + i + 1).arg(m_p.inputs[i].title); }
	void look(int i, const QString &what) { report.look << label(i) + " — " + what; }
	QString path(int i, const QString &raw, bool required = true)
	{
		bool found = false;
		const QString f = m_files.file(raw, found);
		if (!found && required && !raw.isEmpty())
			look(i, QStringLiteral("%1 wasn't found. Right-click the input > Properties to pick it.")
					.arg(lastSegment(raw)));
		return f;
	}
	QString makeInput(int i);
	QString placeholder(int i, const QString &why);
	QString camera(int i);
	QString audioInput(int i);
	QString title(int i);
	void timers(int i, TitleDoc &doc);
	void applyCommon(int i, const QString &key);
	QString mapKey(const QString &vkey, int number) const
	{
		if (!vkey.isEmpty() && m_keyMap.contains(vkey))
			return m_keyMap.value(vkey);
		if (number >= 1 && number <= m_keyOf.size())
			return m_keyOf[number - 1];
		return QString();
	}
	void layers();
	void triggers();
	void overlays();
	void audioBuses();
	void shortcuts();
	void dataSources();
	void streams();
	void scripts();
	void state();

	const Project &m_p;
	bool m_whole;
	Resolver m_files;
	int m_w = 1920, m_h = 1080;
	int m_base = 0;
	QVector<QString> m_keyOf;          /* Tallyfox key of each vMix input (by position) */
	QHash<QString, QString> m_keyMap;  /* vMix key -> Tallyfox key */
	QHash<QString, QString> m_byTitle; /* lower-case title -> Tallyfox key */
	QSet<QString> m_usedDevices;
	QHash<QString, QString> m_dsIds; /* vMix data source title / table -> Tallyfox id */
};

QString Builder::placeholder(int i, const QString &why)
{
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_int(s, "color", 0);
	obs_data_set_int(s, "width", m_w);
	obs_data_set_int(s, "height", m_h);
	const QString key = addSource(firstType({"color_source_v3", "color_source_v2", "color_source"}),
				      m_p.inputs[i].title, s, m_p.inputs[i].key);
	report.placeholders++;
	look(i, why + " It is an empty input here, so the numbers of the inputs after it stay the same.");
	return key;
}

QString Builder::camera(int i)
{
	const VInput &in = m_p.inputs[i];
	const QString type =
		firstType({"macos-avcapture", "av_capture_input_v2", "av_capture_input", "dshow_input", "v4l2_input"});
	if (type.isEmpty())
		return placeholder(i, "No camera input type in this OBS.");
	const char *prop = type == QLatin1String("dshow_input")  ? "video_device_id"
			   : type == QLatin1String("v4l2_input") ? "device_id"
								 : "device";
	OBSDataAutoRelease s = obs_data_create();
	const QString key = addSource(type, in.title, s, in.key);
	Input *made = ENGINE->inputByKey(key);
	if (!made)
		return key;
	const QString deviceName = in.at("OriginalTitle");
	const QString id = matchDevice(DeviceWatch::connectedDevices(made->source, prop), deviceName, m_usedDevices);
	if (id.isEmpty()) {
		look(i, QStringLiteral("the camera \"%1\" isn't connected. Plug it in, or pick a camera in the input's "
				       "Properties.")
				.arg(deviceName));
		return key;
	}
	OBSDataAutoRelease u = obs_data_create();
	obs_data_set_string(u, prop, id.toUtf8().constData());
	if (strcmp(prop, "device") == 0)
		obs_data_set_string(u, "device_name", deviceName.toUtf8().constData());
	if (type == QLatin1String("dshow_input") && in.at("Width").toInt() > 0 && in.at("Height").toInt() > 0) {
		/* DirectShow counts frame time in 100 ns too */
		obs_data_set_int(u, "res_type", 1);
		obs_data_set_string(u, "resolution",
				    QStringLiteral("%1x%2").arg(in.at("Width"), in.at("Height")).toUtf8().constData());
		if (in.at("FrameRate").toLongLong() > 0)
			obs_data_set_int(u, "frame_interval", in.at("FrameRate").toLongLong());
	}
	obs_source_update(made->source, u);
	return key;
}

QString Builder::audioInput(int i)
{
	const VInput &in = m_p.inputs[i];
	const QString type = firstType(
		{"coreaudio_input_capture", "wasapi_input_capture", "pulse_input_capture", "alsa_input_capture"});
	if (type.isEmpty())
		return placeholder(i, "No audio input type in this OBS.");
	/* "WASAPI:Microphone Array (Realtek(R) Audio)", "ASIO:...": the name after the driver */
	QString name = in.at("AudioPath");
	const qsizetype colon = name.indexOf(':');
	if (colon > 0 && colon < 10)
		name = name.mid(colon + 1);
	if (name.isEmpty() || name.startsWith('@')) {
		name = in.at("OriginalTitle");
		if (name.startsWith(QLatin1String("Audio ")))
			name = name.mid(6);
	}
	OBSDataAutoRelease s = obs_data_create();
	const QString key = addSource(type, in.title, s, in.key);
	Input *made = ENGINE->inputByKey(key);
	if (!made)
		return key;
	const QString id = matchDevice(DeviceWatch::connectedDevices(made->source, "device_id"), name, m_usedDevices);
	if (id.isEmpty()) {
		look(i, QStringLiteral("\"%1\" isn't connected, so it uses the default microphone. Pick the device "
				       "in the input's Properties.")
				.arg(name));
		OBSDataAutoRelease u = obs_data_create();
		obs_data_set_string(u, "device_id", "default");
		obs_source_update(made->source, u);
		return key;
	}
	OBSDataAutoRelease u = obs_data_create();
	obs_data_set_string(u, "device_id", id.toUtf8().constData());
	obs_source_update(made->source, u);
	return key;
}

/* "01:30:00", "1.02:00:00" (days first), "90" -> seconds; -1 if it isn't a time */
int timeSecs(const QString &s)
{
	QString t = s.trimmed();
	if (t.isEmpty())
		return -1;
	int days = 0;
	const qsizetype dot = t.indexOf('.');
	if (dot > 0 && t.indexOf(':') > dot) {
		days = t.left(dot).toInt();
		t = t.mid(dot + 1);
	}
	int secs = 0;
	for (const QString &part : t.split(':')) {
		bool ok = false;
		const double v = part.toDouble(&ok);
		if (!ok)
			return -1;
		secs = secs * 60 + (int)v;
	}
	return days * 86400 + secs;
}

/* vMix makes a GT text field a timer with its countdown settings (StartCountdown runs it):
 * such a field becomes a Title Studio countdown, counting up when vMix's does */
void Builder::timers(int i, TitleDoc &doc)
{
	const VInput &in = m_p.inputs[i];
	if (in.countdowns.isEmpty())
		return;
	/* the settings follow the title's text fields in order */
	QStringList textFields;
	for (const Field &f : in.fields)
		if (f.name.endsWith(QLatin1String(".Text"), Qt::CaseInsensitive))
			textFields << f.name.left(f.name.size() - 5);
	if (textFields.isEmpty())
		for (const TitleElement &e : doc.elements)
			if (e.type == TitleElement::Type::Text)
				textFields << e.name;
	static const QRegularExpression timeLike("^[\\s\\d:.\\-]*$");
	for (int k = 0; k < in.countdowns.size() && k < textFields.size(); k++) {
		const VCountdown &cd = in.countdowns[k];
		const int len = timeSecs(cd.duration);
		if (len <= 0 && !cd.reverse)
			continue; /* never set up as a timer */
		for (TitleElement &e : doc.elements) {
			if (e.type != TitleElement::Type::Text ||
			    e.name.compare(textFields[k], Qt::CaseInsensitive) != 0)
				continue;
			if (!timeLike.match(e.text).hasMatch())
				continue; /* it shows words: a timer setting it never uses */
			e.type = TitleElement::Type::Countdown;
			e.countdownSec = std::clamp(len, 0, 24 * 3600 - 1);
			e.countUp = cd.reverse;
			e.text = cd.format.isEmpty() ? QStringLiteral("mm:ss") : cd.format;
			const int start = timeSecs(cd.start);
			if (start > 0)
				look(i, QStringLiteral("its timer %1 starts at %2 in vMix; here it starts at 0.")
						.arg(e.name, cd.start));
		}
	}
}

QString Builder::title(int i)
{
	const VInput &in = m_p.inputs[i];
	TitleDoc doc;
	doc.width = m_w;
	doc.height = m_h;
	bool found = false;
	const QString file = in.text.isEmpty() ? QString() : m_files.file(in.text, found);
	bool drawn = false;
	QHash<QString, GtBake> bakes;
	if (found && file.endsWith(QLatin1String(".gtzip"), Qt::CaseInsensitive)) {
		const QString images = writableFolderNear(m_p.mediaDir.isEmpty() ? m_p.dir : m_p.mediaDir,
							  QFileInfo(file).completeBaseName() + " images");
		int lostShadows = 0;
		drawn = readGt(file, images, doc, &lostShadows, &bakes);
		if (drawn && lostShadows)
			look(i, QStringLiteral(
					"the shadow behind %1 plain box%2 isn't drawn (Title Studio boxes have none).")
					.arg(lostShadows)
					.arg(lostShadows == 1 ? QString() : QStringLiteral("es")));
	}
	if (!drawn) {
		doc = TitleDoc();
		doc.width = m_w;
		doc.height = m_h;
		fallbackTitle(in, doc);
		const QString tpl = in.text.isEmpty() ? QStringLiteral("its template") : lastSegment(in.text);
		look(i,
		     found ? QStringLiteral("%1 couldn't be read, so this is a plain title with the same fields. "
					    "Restyle it in Title Studio.")
				     .arg(tpl)
			   : QStringLiteral("%1 wasn't found, so this is a plain title with the same fields. Put the "
					    "file next to the preset and open it again for its design, or restyle "
					    "it in Title Studio.")
				     .arg(tpl));
	}
	/* the values the preset had */
	QStringList missing;
	for (const Field &f : in.fields) {
		const qsizetype dot = f.name.lastIndexOf('.');
		const QString el = dot > 0 ? f.name.left(dot) : f.name;
		for (TitleElement &e : doc.elements) {
			if (e.name.compare(el, Qt::CaseInsensitive) != 0)
				continue;
			if (e.type == TitleElement::Type::Image) {
				/* a picture of its own replaces the title's; a value naming the title's own
				 * picture ("<folder id>\\logo.png") or a file that isn't here keeps it */
				bool ok = false;
				const QString img = f.value.isEmpty() ? QString() : m_files.file(f.value, ok);
				if (ok) {
					const auto b = bakes.constFind(e.name.toLower());
					if (b != bakes.constEnd()) {
						QRectF r = b->rect;
						e.image = bakePicture(img, b->crop, b->shadow, b->stretch, r);
						e.rect = r;
					} else {
						e.image = img;
					}
				} else if (!f.value.isEmpty() && e.image.isEmpty() &&
					   !missing.contains(lastSegment(f.value))) {
					missing << lastSegment(f.value);
				}
			} else if (e.isTextual()) {
				e.text = f.value;
			}
			if (f.hidden)
				e.visible = false;
		}
	}
	if (!missing.isEmpty())
		look(i,
		     QStringLiteral("picture%1 not found: %2.").arg(missing.size() == 1 ? "" : "s", missing.join(", ")));
	timers(i, doc);
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "doc", doc.toJson().toUtf8().constData());
	report.titles++;
	return addSource(TALLYFOX_TITLE_SOURCE_ID, in.title, s, in.key);
}

QString Builder::makeInput(int i)
{
	const VInput &in = m_p.inputs[i];
	OBSDataAutoRelease s = obs_data_create();
	switch (in.type) {
	case 0:  /* video */
	case 13: /* audio file */
	{
		const QString f = path(i, in.text);
		const bool video = in.type == 0 && MediaFiles::kindOf(f) != MediaFiles::Kind::Audio;
		if (in.type == 0 && MediaFiles::kindOf(f) == MediaFiles::Kind::Image) {
			obs_data_set_string(s, "file", QDir::toNativeSeparators(f).toUtf8().constData());
			return addSource("image_source", in.title, s, in.key);
		}
		MediaFiles::applyMediaFileSettings(s, f, video);
		/* set before the source starts, or its first play ends (and fires end-of-media triggers)
		 * before looping is turned on */
		if (in.flag("Loop"))
			obs_data_set_bool(s, "looping", true);
		return addSource("ffmpeg_source", in.title, s, in.key);
	}
	case 1: /* image */
		obs_data_set_string(s, "file", QDir::toNativeSeparators(path(i, in.text)).toUtf8().constData());
		return addSource("image_source", in.title, s, in.key);
	case 3000: { /* photos */
		const QString type = firstType({"slideshow_v2", "slideshow"});
		if (type.isEmpty())
			return placeholder(i, "the Image Slide Show source isn't installed in this OBS.");
		const QString dir = path(i, in.text);
		OBSDataArrayAutoRelease arr = obs_data_array_create();
		OBSDataAutoRelease it = obs_data_create();
		obs_data_set_string(it, "value", QDir::toNativeSeparators(dir).toUtf8().constData());
		obs_data_array_push_back(arr, it);
		obs_data_set_array(s, "files", arr);
		const int secs = in.at("PictureDuration").toInt();
		obs_data_set_int(s, "slide_time", secs > 0 ? secs * 1000 : 8000);
		obs_data_set_string(s, "transition", "fade");
		obs_data_set_bool(s, "loop", true);
		obs_data_set_int(s, "width", m_w);
		obs_data_set_int(s, "height", m_h);
		return addSource(type, in.title, s, in.key);
	}
	case 14: { /* list */
		QStringList files;
		for (const QString &f : in.listFiles)
			files << path(i, f);
		const QString key = PLAYLISTS->createList(in.title, files);
		if (!key.isEmpty()) {
			PLAYLISTS->setAutoNext(key, in.flag("AutoPlayNextItem"));
			PLAYLISTS->setAutoFirst(key, in.flag("AutoSelectFirstItem"));
			if (in.listFiles.isEmpty())
				look(i, "the list's files weren't in the preset. Add them in the list editor.");
		}
		return key;
	}
	case 12: { /* colour */
		obs_data_set_int(s, "color", obsColour(in.at("Colour").toLongLong()));
		obs_data_set_int(s, "width", m_w);
		obs_data_set_int(s, "height", m_h);
		if (in.flag("ColourBars"))
			look(i, "colour bars are a plain colour here.");
		return addSource(firstType({"color_source_v3", "color_source_v2", "color_source"}), in.title, s,
				 in.key);
	}
	case 100: /* blank: see-through, used to hold layers */
		obs_data_set_int(s, "color", 0);
		obs_data_set_int(s, "width", m_w);
		obs_data_set_int(s, "height", m_h);
		return addSource(firstType({"color_source_v3", "color_source_v2", "color_source"}), in.title, s,
				 in.key);
	case 4000: { /* NDI */
		if (!obs_source_get_display_name("ndi_source"))
			return placeholder(i,
					   QStringLiteral("NDI (the DistroAV plugin) isn't installed, so \"%1\" can't "
							  "be received.")
						   .arg(in.at("NDISourceName")));
		obs_data_set_string(s, "ndi_source_name", in.at("NDISourceName").toUtf8().constData());
		obs_data_set_int(s, "ndi_bw_mode", in.flag("NDIAudioOnly") ? 2 : in.flag("NDILowBandwidth") ? 1 : 0);
		return addSource("ndi_source", in.title, s, in.key);
	}
	case 5000: { /* browser */
		if (!obs_source_get_display_name("browser_source"))
			return placeholder(i, "the Browser source isn't installed in this OBS.");
		obs_data_set_string(s, "url", in.text.toUtf8().constData());
		obs_data_set_int(s, "width", in.at("BrowserWidth").toInt() > 0 ? in.at("BrowserWidth").toInt() : m_w);
		obs_data_set_int(s, "height",
				 in.at("BrowserHeight").toInt() > 0 ? in.at("BrowserHeight").toInt() : m_h);
		if (!in.at("BrowserCSS").isEmpty())
			obs_data_set_string(s, "css", in.at("BrowserCSS").toUtf8().constData());
		obs_data_set_bool(s, "reroute_audio", true);
		return addSource("browser_source", in.title, s, in.key);
	}
	case 5:
		return camera(i);
	case 7:
		return audioInput(i);
	case 6: { /* desktop capture */
		const QString type = firstType({"screen_capture", "display_capture", "monitor_capture", "xshm_input_v2",
						"xshm_input", "pipewire-screen-capture-source"});
		if (type.isEmpty())
			return placeholder(i, "No desktop capture type in this OBS.");
		look(i, "check which screen or window it shows (input Properties).");
		return addSource(type, in.title, s, in.key);
	}
	case 11000: { /* mix */
		static const QRegularExpression digits("(\\d+)$");
		int n = digits.match(in.at("OriginalTitle")).captured(1).toInt();
		if (n < 2 || MIXES->byNumber(n))
			n = MIXES->nextFreeNumber();
		obs_data_set_int(s, "mix", n);
		return addSource(TALLYFOX_MIX_SOURCE_ID, in.title, s, in.key);
	}
	case 11200: /* output (Program as an input) */
		return addSource(TALLYFOX_PROGRAM_SOURCE_ID, in.title, s, in.key);
	case 6000: { /* vMix Call */
		if (!obs_source_get_display_name("browser_source"))
			return placeholder(i, "calls need the Browser source, which isn't installed in this OBS.");
		Calls::Info ci;
		ci.id = Calls::newToken(10);
		ci.returnToken = Calls::newToken(16);
		ci.password = Calls::newToken(8);
		ci.guestName = in.at("VideoCallName");
		Calls::applySourceSettings(s, ci);
		const QString key = addSource("browser_source", in.title, s, in.key);
		if (!key.isEmpty()) {
			ENGINE->setAudioAlwaysOn(key, true);
			Calls::createReturnFeed(key, "program", 1, false, true);
			look(i,
			     "a vMix Call is a Tallyfox call here: send the guest its new link (right-click > Call).");
		}
		return key;
	}
	case 3001: { /* replay */
		const QString key = Replay::create(in.title, Replay::Options());
		if (!key.isEmpty())
			look(i, "the instant replay keeps Program; change what it records in its settings.");
		return key;
	}
	case 9000:
		return title(i);
	case 3:
		return placeholder(i, "PowerPoint can't be shown here: export the slides as pictures and add them as "
				      "a Photos input or a list.");
	case 15:
		return placeholder(i, "vMix virtual sets aren't available: build the set with layers.");
	case 12000:
		return placeholder(i, "Zoom meetings aren't available: use a call instead.");
	case 11220:
		return placeholder(i, "Preview as an input isn't available.");
	default:
		break;
	}
	/* older title formats (.xaml), or a type this importer doesn't know */
	if (in.text.endsWith(QLatin1String(".xaml"), Qt::CaseInsensitive) ||
	    in.text.endsWith(QLatin1String(".gtzip"), Qt::CaseInsensitive) || !in.fields.isEmpty())
		return title(i);
	return placeholder(i, QStringLiteral("this kind of vMix input (type %1) isn't available.").arg(in.type));
}

void Builder::applyCommon(int i, const QString &key)
{
	const VInput &in = m_p.inputs[i];
	Input *made = ENGINE->inputByKey(key);
	if (!made)
		return;
	const bool audioType = in.type == 0 || in.type == 13 || in.type == 5 || in.type == 7 || in.type == 4000 ||
			       in.type == 5000 || in.type == 6000 || in.type == 14 || in.type == 3001;
	if (audioType) {
		/* VolumeF is a gain; Tallyfox's fader is cubic like vMix's */
		double gain = std::max(0.0, in.real("VolumeF", 1.0));
		const double audioGain = in.real("AudioGain", 1.0);
		if (audioGain > 0 && audioGain < 1)
			gain *= audioGain;
		ENGINE->setVolume(key, std::clamp(std::cbrt(gain) * 100.0, 0.0, 100.0));
		if (audioGain > 1.0001)
			ENGINE->setInputTrim(key, std::clamp(20.0 * std::log10(audioGain), 0.0, 20.0));
		ENGINE->setMuted(key, in.flag("Muted"));
		uint32_t mask = in.a.contains("BusMaster") ? (in.flag("BusMaster") ? 1u : 0u) : 1u;
		for (int b = 1; b < kAudioBuses; b++)
			if (in.flag(QStringLiteral("Bus%1").arg(QChar('A' + b - 1)).toLatin1().constData()))
				mask |= 1u << b;
		ENGINE->setAudioBuses(key, mask);
		if (in.flag("BusF") || in.flag("BusG"))
			look(i, "it went to vMix bus F or G; Tallyfox has buses A to E.");
		/* vMix's Auto Mixing is AFV: on, heard while live; off, always heard. The project says which;
		 * without it, vMix's own default: on, except audio devices and calls (always heard) */
		const bool autoMix = in.flag("AutoAudioMixing", in.type != 7 && in.type != 6000);
		ENGINE->setAudioAlwaysOn(key, !autoMix);
		if (ENGINE->hasSendLevels(key))
			for (int b = 0; b < kAudioBuses; b++) {
				const QString attr = b == 0 ? QStringLiteral("BusMVolumeF")
							    : QStringLiteral("Bus%1VolumeF").arg(QChar('A' + b - 1));
				const double v = num(in.a.value(attr), 1.0);
				if (std::abs(v - 1.0) > 1e-3 && (mask & (1u << b)))
					ENGINE->setSendLevel(
						key, b, std::clamp(std::cbrt(std::max(0.0, v)) * 100.0, 0.0, 100.0));
			}
		const double bal = in.real("BalanceF", 0);
		if (std::abs(bal) > 1e-3)
			obs_source_set_balance_value(made->source, (float)std::clamp((bal + 1.0) / 2.0, 0.0, 1.0));
		const int audioDelay = in.at("AudioDelay").toInt();
		if (audioDelay > 0)
			InputDelay::setAudioMs(made->source, std::min(audioDelay, InputDelay::kMaxAudioDelayMs));
	} else {
		ENGINE->setMuted(key, in.flag("Muted"));
	}
	const int frames = in.at("FrameDelay").toInt();
	if (frames > 0)
		InputDelay::setVideoMs(made->source,
				       std::min(InputDelay::framesToMs(frames), InputDelay::kMaxVideoDelayMs));
	if ((in.type == 0 || in.type == 13 || in.type == 14) && in.flag("Loop"))
		ENGINE->mediaSetLoop(key, true);
	/* vMix plays a clip when it goes live, pauses it when it leaves and carries on from there
	 * next time, unless the input says otherwise */
	if (in.type == 0 || in.type == 13 || in.type == 14)
		ENGINE->setAirPlayback(key, in.flag("AutoPlay", true), in.flag("AutoPause", true),
				       in.flag("AutoRestart", false));
	if (!in.pos.isEmpty() && !in.pos[0].isDefault())
		ENGINE->setInputZoomPan(key, std::clamp(in.pos[0].zx, 0.0, 5.0), std::clamp(in.pos[0].px, -2.0, 2.0),
					std::clamp(in.pos[0].py, -2.0, 2.0));
	const double x1 = in.real("VideoShader_ClippingX1", 0), x2 = in.real("VideoShader_ClippingX2", 1);
	const double y1 = in.real("VideoShader_ClippingY1", 0), y2 = in.real("VideoShader_ClippingY2", 1);
	if ((x1 > 0.001 || x2 < 0.999 || y1 > 0.001 || y2 < 0.999) && x2 > x1 && y2 > y1)
		cropLater(key, x1, x2, y1, y2, 20);
	const qint64 ck = in.at("VideoShader_ColorKey").toLongLong();
	if (ck != 0) {
		OBSSourceAutoRelease f = obs_source_create_private("chroma_key_filter_v2", "Chroma Key", nullptr);
		if (f) {
			OBSDataAutoRelease s = obs_data_create();
			obs_data_set_string(s, "key_color_type", "custom");
			obs_data_set_int(s, "key_color", obsColour(ck) & 0xFFFFFF);
			obs_source_update(f, s);
			obs_source_filter_add(made->source, f);
		}
		look(i, "its colour key is a Chroma Key filter here: check its settings.");
	}
}

void Builder::layers()
{
	for (int i = 0; i < m_p.inputs.size(); i++) {
		const VInput &in = m_p.inputs[i];
		const QString key = m_keyOf[i];
		if (key.isEmpty())
			continue;
		for (int l = 0; l < kMaxLayers; l++) {
			if (in.layers[l].isEmpty())
				continue;
			const QString lk = m_keyMap.value(in.layers[l]);
			if (lk.isEmpty() || lk == key)
				continue;
			ENGINE->setLayer(key, l, lk);
			/* the layer input's own zoom and position show inside the box, as in vMix */
			if (l + 1 < in.pos.size()) {
				const Pos &box = in.pos[l + 1];
				if (!box.isDefault())
					ENGINE->setLayerRect(key, l, box.x(), box.y(), box.zx, box.zy);
				if (box.hidden)
					ENGINE->setLayerEnabled(key, l, false);
			}
			report.layers++;
		}
	}
}

void Builder::triggers()
{
	for (int i = 0; i < m_p.inputs.size(); i++) {
		const VInput &in = m_p.inputs[i];
		if (in.triggers.isEmpty() || m_keyOf[i].isEmpty())
			continue;
		/* one Tallyfox trigger per vMix event (and switched on or off), its actions as steps in
		 * time order */
		QMap<QPair<QString, bool>, QVector<VTrigger>> byEvent;
		for (const VTrigger &t : in.triggers)
			byEvent[{t.event, t.disabled}].push_back(t);
		for (auto it = byEvent.begin(); it != byEvent.end(); ++it) {
			Trigger t;
			const QString vev = it.key().first;
			if (!triggerEvent(vev, t.event, t.param)) {
				look(i, QStringLiteral("its \"%1\" trigger has no Tallyfox counterpart.")
						.arg(niceEvent(vev)));
				continue;
			}
			/* a List's "completion" is the end of the list, not of each clip */
			if (in.type == 14 && t.event == QLatin1String("MediaEnded"))
				t.event = QStringLiteral("ListEnded");
			t.input = m_keyOf[i];
			t.enabled = !it.key().second;
			t.name = QStringLiteral("%1: %2%3")
					 .arg(in.title, niceEvent(vev),
					      t.enabled ? QString() : QStringLiteral(" (off)"));
			QVector<VTrigger> list = it.value();
			std::stable_sort(list.begin(), list.end(), [](const VTrigger &a, const VTrigger &b) {
				return a.act.delayMs < b.act.delayMs;
			});
			int at = 0;
			for (const VTrigger &v : list) {
				if (!FUNCTIONS.find(v.act.function))
					look(i, QStringLiteral("its trigger calls %1, which Tallyfox doesn't have.")
							.arg(v.act.function));
				TriggerAction a;
				a.function = v.act.function;
				a.value = v.act.value;
				a.duration = v.act.duration;
				a.input = mapKey(v.act.inputKey, v.act.inputNumber);
				a.delayMs = std::max(0, v.act.delayMs - at);
				at = std::max(at, v.act.delayMs);
				t.actions.push_back(a);
			}
			TRIGGERS->add(t);
			report.triggers++;
		}
	}
}

void Builder::overlays()
{
	int used = 0;
	for (int ch = 0; ch < 16; ch++)
		if (m_p.overlays[ch].set)
			used = ch + 1;
	if (used > kMaxOverlayChannels) {
		bool extraInUse = false;
		for (int ch = kMaxOverlayChannels; ch < 16; ch++)
			extraInUse = extraInUse || !m_p.overlays[ch].input.isEmpty();
		if (extraInUse)
			report.look << QStringLiteral("Overlay channels above %1 aren't available.")
					       .arg(kMaxOverlayChannels);
	}
	for (int ch = 0; ch < std::min(used, kMaxOverlayChannels); ch++) {
		const VOverlay &o = m_p.overlays[ch];
		if (ch >= ENGINE->overlayChannelCount())
			ENGINE->setOverlayChannelCount(ch + 1);
		const int ms = std::clamp(o.duration, 0, 10000);
		ENGINE->setOverlayEffect(ch, obsEffect(o.effect, ms), std::max(ms, 1));
		/* fullscreen or a box where vMix had it (a channel that was a box here before goes
		 * fullscreen when vMix's is) */
		if (o.pip)
			ENGINE->setOverlayPosition(ch, true, std::clamp(o.pos.x(), -0.5, 1.0),
						   std::clamp(o.pos.y(), -0.5, 1.0), std::clamp(o.pos.zx, 0.02, 1.0),
						   std::clamp(o.pos.zy, 0.02, 1.0));
		else
			ENGINE->setOverlayFullscreen(ch);
		QStringList missing;
		if (o.stinger)
			missing << "a stinger";
		if (o.alpha < 0.999)
			missing << QStringLiteral("%1% opacity").arg(qRound(o.alpha * 100));
		if (o.border)
			missing << "a border";
		if (o.rotated)
			missing << "a 3D rotation";
		if (o.autoHideMs > 0)
			missing << QStringLiteral("going out by itself after %1 s").arg(o.autoHideMs / 1000.0, 0, 'g', 3);
		if (o.pip && std::abs(o.pos.zx - o.pos.zy) > 0.01)
			missing << "a box stretched out of shape (it keeps the picture's shape here)";
		if (!missing.isEmpty())
			report.look << QStringLiteral("Overlay %1 had %2 in vMix; Tallyfox's overlay channels don't, so it "
						      "is a plain %3 here.")
					       .arg(ch + 1)
					       .arg(missing.join(", "))
					       .arg(o.pip ? "box" : "fullscreen overlay");
		const QString k = m_keyMap.value(o.input);
		if (!k.isEmpty()) {
			ENGINE->overlayIn(ch, k);
			if (Input *in = ENGINE->inputByKey(k))
				report.look
					<< QStringLiteral("Overlay %1 shows %2 (as it did when the preset was saved).")
						   .arg(ch + 1)
						   .arg(in->title);
		}
	}
}

void Builder::audioBuses()
{
	for (int b = 0; b < 8; b++) {
		if (!m_p.busSeen[b])
			continue;
		if (b >= kAudioBuses) {
			if (std::abs(m_p.busVolume[b] - 1.0) > 1e-3 || m_p.busMuted[b])
				report.left << QStringLiteral("vMix bus %1's level (Tallyfox has buses A to E).")
						       .arg(QChar('A' + b - 1));
			continue;
		}
		ENGINE->setBusVolume(b, std::clamp(std::cbrt(std::max(0.0, m_p.busVolume[b])) * 100.0, 0.0, 100.0));
		ENGINE->setBusMuted(b, m_p.busMuted[b]);
	}
}

void Builder::shortcuts()
{
	QVector<Shortcut> list = SHORTCUTS->list();
	int controller = 0, noKey = 0;
	for (const VShortcut &v : m_p.shortcuts) {
		if (v.disabled)
			continue;
		if (v.controllerOnly) {
			controller++;
			continue;
		}
		if (v.keys.isEmpty()) {
			noKey++;
			continue;
		}
		if (!FUNCTIONS.find(v.function))
			report.look << QStringLiteral("The shortcut %1 calls %2, which Tallyfox doesn't have.")
					       .arg(QKeySequence::fromString(v.keys, QKeySequence::PortableText)
							    .toString(QKeySequence::NativeText),
						    v.function);
		Shortcut s;
		s.keys = v.keys;
		s.function = v.function;
		s.value = v.value;
		s.duration = v.duration == QLatin1String("0") ? QString() : v.duration;
		if (v.byNumber && v.inputNumber > 0)
			s.input = QString::number(m_base + v.inputNumber);
		else
			s.input = mapKey(v.inputKey, v.inputNumber);
		/* the preset's key replaces a default on the same key */
		list.erase(std::remove_if(list.begin(), list.end(),
					  [&](const Shortcut &o) { return o.keys == s.keys; }),
			   list.end());
		list.push_back(s);
		report.shortcuts++;
	}
	SHORTCUTS->setList(list);
	if (controller)
		report.left
			<< QStringLiteral("%1 shortcut%2 for MIDI, X-keys or Stream Deck buttons (set them up again in "
					  "Settings > MIDI or the Companion module).")
				   .arg(controller)
				   .arg(controller == 1 ? "" : "s");
	if (noKey)
		report.left << QStringLiteral("%1 shortcut%2 on keys Tallyfox doesn't recognise.")
				       .arg(noKey)
				       .arg(noKey == 1 ? "" : "s");
}

void Builder::dataSources()
{
	for (const VDataSource &v : m_p.dataSources) {
		if (v.location.trimmed().isEmpty()) {
			report.left << QStringLiteral("The %1 data source%2 (it had no file or address in the preset).")
					       .arg(v.friendly, v.title.isEmpty() ? QString() : " \"" + v.title + "\"");
			continue;
		}
		QString location = v.location;
		const QUrl url(location);
		if (url.isLocalFile())
			location = url.toLocalFile();
		if (!DataSourceManager::isUrl(location)) {
			bool found = false;
			location = m_files.file(location, found);
			if (!found)
				report.look << QStringLiteral("Data source %1: %2 wasn't found.")
						       .arg(v.title.isEmpty() ? v.friendly : v.title,
							    lastSegment(v.location));
		}
		const QString name = !v.title.isEmpty() ? v.title : QFileInfo(location).completeBaseName();
		DataSource *ds = DATASOURCES->add(name.isEmpty() ? v.friendly : name, location);
		if (!ds)
			continue;
		const QString f = v.friendly.toLower();
		if (f.contains(QLatin1String("xml")) || f.contains(QLatin1String("rss"))) {
			ds->kind = "xml";
			ds->table = v.xpath.isEmpty()
					    ? (f.contains(QLatin1String("rss")) ? QStringLiteral("item") : QString())
					    : lastSegment(v.xpath);
		} else if (f.contains(QLatin1String("json"))) {
			ds->kind = "json";
		} else if (f.contains(QLatin1String("text"))) {
			ds->kind = "text";
		} else if (location.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive)) {
			ds->table = v.table;
		}
		ds->headerRow = v.header;
		ds->autoNext = v.autoNext;
		ds->autoNextSec = v.interval;
		DATASOURCES->changed(ds, true);
		m_dsIds.insert(v.title.toLower(), ds->id);
		if (!v.table.isEmpty())
			m_dsIds.insert(v.table.toLower(), ds->id);
		report.dataSources++;
	}
	/* title fields fed from them */
	for (int i = 0; i < m_p.inputs.size(); i++) {
		for (const auto &b : m_p.inputs[i].bindings) {
			const QString table = b.second.section('|', 0, 0), column = b.second.section('|', 1);
			QString id;
			for (auto it = m_dsIds.begin(); it != m_dsIds.end() && id.isEmpty(); ++it)
				if (!it.key().isEmpty() && table.toLower().contains(it.key()))
					id = it.value();
			if (id.isEmpty() && DATASOURCES->count() == 1)
				id = DATASOURCES->at(0)->id;
			DataSource *ds = DATASOURCES->byId(id);
			if (!ds || m_keyOf[i].isEmpty()) {
				look(i,
				     QStringLiteral("its field %1 was fed by a data source that couldn't be matched.")
					     .arg(b.first));
				continue;
			}
			DataBinding db;
			db.column = column;
			db.inputKey = m_keyOf[i];
			db.field = b.first;
			ds->bindings.push_back(db);
			DATASOURCES->changed(ds, false);
		}
	}
}

void Builder::streams()
{
	for (const VStream &v : m_p.streams) {
		const QString id = OUTPUTS->add("stream", v.name);
		ExternalOutput *o = OUTPUTS->byId(id);
		if (!o)
			continue;
		obs_data_set_string(o->settings, "server", v.url.toUtf8().constData());
		obs_data_set_string(o->settings, "key", v.key.toUtf8().constData());
		if (v.kbps >= 300)
			obs_data_set_int(o->settings, "bitrate", v.kbps);
		OUTPUTS->applySettings(id);
		report.streams++;
	}
}

void Builder::scripts()
{
	QStringList skipped;
	for (const VScript &s : m_p.scripts) {
		Trigger t;
		t.event = "Manual";
		t.name = s.name;
		t.yieldToOperator = false;
		QVector<TriggerAction> steps;
		if (!scriptSteps(s.code, steps, m_byTitle, m_keyOf)) {
			skipped << s.name;
			continue;
		}
		t.actions = steps;
		TRIGGERS->add(t);
		report.scripts++;
	}
	if (!skipped.isEmpty())
		report.left << QStringLiteral("vMix script%1 %2: VB.NET can't run here. Simple scripts (only "
					      "API.Function and Sleep lines) become triggers; these do more than that.")
				       .arg(skipped.size() == 1 ? "" : "s", skipped.join(", "));
}

void Builder::state()
{
	auto keyAt = [this](int idx) {
		return idx >= 0 && idx < m_keyOf.size() ? m_keyOf[idx] : QString();
	};
	if (!keyAt(m_p.main).isEmpty())
		ENGINE->cutDirect(keyAt(m_p.main));
	if (!keyAt(m_p.preview).isEmpty())
		ENGINE->setPreview(keyAt(m_p.preview));
}

void Builder::run()
{
	m_keyOf.resize(m_p.inputs.size());
	for (int i = 0; i < m_p.inputs.size(); i++) {
		const VInput &in = m_p.inputs[i];
		QString key;
		if (in.type == 22) {
			/* a virtual input: a copy of an input above it */
			const QString src = m_keyMap.value(in.at("VirtualInputKey"));
			if (!src.isEmpty()) {
				key = ENGINE->duplicateInput(src);
				if (!key.isEmpty()) {
					ENGINE->moveInput(key, ENGINE->inputCount() - 1);
					ENGINE->renameInput(key, in.title);
				}
			}
			if (key.isEmpty())
				key = placeholder(i, "the input this virtual input copies isn't above it.");
		} else {
			key = makeInput(i);
			if (key.isEmpty())
				key = placeholder(i, "it couldn't be made.");
		}
		if (key.isEmpty())
			continue;
		/* modules put their inputs at the end: keep vMix's order anyway */
		if (ENGINE->indexOf(key) != m_base + i)
			ENGINE->moveInput(key, m_base + i);
		m_keyOf[i] = key;
		if (!in.key.isEmpty())
			m_keyMap.insert(in.key, key);
		if (!m_byTitle.contains(in.title.toLower()))
			m_byTitle.insert(in.title.toLower(), key);
		applyCommon(i, key);
		report.inputs++;
	}
	/* Mix inputs show what their own Preview and Program had */
	for (int i = 0; i < m_p.inputs.size(); i++) {
		if (m_p.inputs[i].type != 11000 || m_keyOf[i].isEmpty())
			continue;
		Node x;
		Input *mix = ENGINE->inputByKey(m_keyOf[i]);
		if (!mix || !parseText(m_p.inputs[i].at("XML"), x))
			continue;
		const int pv = x.childText("preview").toInt(), pg = x.childText("output").toInt();
		if (pv >= 0 && pv < m_keyOf.size() && pv != i && !m_keyOf[pv].isEmpty())
			MIXES->setPreview(mix->source, m_keyOf[pv]);
		if (pg >= 0 && pg < m_keyOf.size() && pg != i && !m_keyOf[pg].isEmpty())
			MIXES->cutDirect(mix->source, m_keyOf[pg]);
	}
	layers();
	triggers();
	scripts();
	if (m_whole) {
		overlays();
		audioBuses();
		shortcuts();
		dataSources();
		streams();
		state();
		report.left << m_p.notes;
	}
}

void showReport(QWidget *parent, const Project &p, const Report &r, bool whole)
{
	auto esc = [](const QString &s) {
		return s.toHtmlEscaped();
	};
	QStringList came;
	auto add = [&came](int n, const char *one, const char *many) {
		if (n > 0)
			came << QStringLiteral("%1 %2").arg(n).arg(QLatin1String(n == 1 ? one : many));
	};
	add(r.inputs, "input", "inputs");
	add(r.titles, "title", "titles");
	add(r.layers, "layer", "layers");
	add(r.triggers, "trigger", "triggers");
	add(r.scripts, "script (as a trigger: ScriptStart runs it)", "scripts (as triggers: ScriptStart runs them)");
	add(r.shortcuts, "keyboard shortcut", "keyboard shortcuts");
	add(r.dataSources, "data source", "data sources");
	add(r.streams, "stream destination (not started)", "stream destinations (not started)");

	QString html = QStringLiteral("<p><b>vMix import is experimental.</b> Some inputs, triggers and "
				      "settings may not behave exactly as they did in vMix: run through the show "
				      "before going live.</p><p>%1</p>")
			       .arg(esc(came.isEmpty() ? QStringLiteral("Nothing came over.")
						       : "Brought over: " + came.join(", ") + "."));
	if (!r.look.isEmpty()) {
		html += QStringLiteral("<h4>Worth a look</h4><ul>");
		for (const QString &s : r.look)
			html += "<li>" + esc(s) + "</li>";
		html += "</ul>";
	}
	if (!r.left.isEmpty()) {
		html += QStringLiteral("<h4>Not brought over</h4><ul>");
		for (const QString &s : r.left)
			html += "<li>" + esc(s) + "</li>";
		html += "</ul>";
	}
	if (!p.mediaDir.isEmpty())
		html += QStringLiteral("<p>The bundle's files were unpacked into %1.</p>")
				.arg(esc(QDir::toNativeSeparators(p.mediaDir)));
	if (whole)
		html += QStringLiteral("<p>File &gt; Save Project keeps this as a Tallyfox project. The vMix file is "
				       "left as it was.</p>");

	obs_log(LOG_INFO, "vMix import of %s: %d inputs (%d empty), %d layers, %d triggers, %d shortcuts, %d notes",
		p.path.toUtf8().constData(), r.inputs, r.placeholders, r.layers, r.triggers, r.shortcuts,
		(int)(r.look.size() + r.left.size()));
	for (const QString &s : r.look + r.left)
		obs_log(LOG_INFO, "  vMix import: %s", s.toUtf8().constData());

	/* not modal and deleted on close: a stack dialog would be freed twice if Tallyfox quits
	   while it is still open */
	auto *dlg = new QDialog(parent);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	QObject::connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater); /* Escape too */
	dlg->setProperty("tallyfox", true);
	dlg->setWindowTitle(whole ? QStringLiteral("Opened %1").arg(QFileInfo(p.path).fileName())
				  : QStringLiteral("Added inputs from %1").arg(QFileInfo(p.path).fileName()));
	auto *lay = new QVBoxLayout(dlg);
	auto *view = new QTextBrowser(dlg);
	view->setOpenLinks(false);
	view->setHtml(html);
	lay->addWidget(view);
	auto *bb = new QDialogButtonBox(QDialogButtonBox::Close, dlg);
	QPushButton *copy = bb->addButton("Copy", QDialogButtonBox::ActionRole);
	QObject::connect(copy, &QPushButton::clicked, dlg,
			 [view]() { QApplication::clipboard()->setText(view->toPlainText()); });
	QObject::connect(bb, &QDialogButtonBox::rejected, dlg, &QDialog::close);
	lay->addWidget(bb);
	dlg->resize(620, r.look.size() + r.left.size() > 4 ? 520 : 320);
	dlg->show();
	dlg->raise();
}

} // namespace

void build(QWidget *parent, const Project &p, bool whole)
{
	if (!ENGINE->isInitialized())
		return;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	Builder b(p, whole);
	b.run();
	QApplication::restoreOverrideCursor();
	showReport(parent, p, b.report, whole);
}

} // namespace VmixImport
