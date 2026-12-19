#include "vmix-export.hpp"
#include "calls.hpp"
#include "data-sources.hpp"
#include "device-watch.hpp"
#include "engine.hpp"
#include "input-delay.hpp"
#include "media-files.hpp"
#include "mix-source.hpp"
#include "playlist.hpp"
#include "plugin-support.h"
#include "program-source.hpp"
#include "projects.hpp"
#include "shortcuts.hpp"
#include "title-doc.hpp"
#include "title-source.hpp"
#include "triggers.hpp"
#include "zip-store.hpp"
#include <obs.hpp>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QKeySequence>
#include <QMessageBox>
#include <QProgressDialog>
#include <QRandomGenerator>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStringConverter>
#include <QTextBrowser>
#include <QUrl>
#include <QTime>
#include <QUuid>
#include <QVBoxLayout>
#include <QXmlStreamWriter>
#include <algorithm>
#include <cmath>

namespace VmixExport {

namespace {

const QString kNoKey = QStringLiteral("00000000-0000-0000-0000-000000000000");
const QString kXmlNs = QStringLiteral(
	"xmlns:xsd=\"http://www.w3.org/2001/XMLSchema\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\"");

QString tf(bool v)
{
	return v ? QStringLiteral("True") : QStringLiteral("False");
}

QString lower(bool v)
{
	return v ? QStringLiteral("true") : QStringLiteral("false");
}

/* numbers as .NET writes them: "1", "0.5", no exponent for the ranges used here */
QString num(double v)
{
	if (std::abs(v) < 1e-9)
		return QStringLiteral("0");
	QString s = QString::number(v, 'f', 6);
	while (s.endsWith('0'))
		s.chop(1);
	if (s.endsWith('.'))
		s.chop(1);
	return s;
}

QString xmlEscape(const QString &s)
{
	QString o = s.toHtmlEscaped();
	o.replace(QLatin1String("&#39;"), QLatin1String("'"));
	return o;
}

/* OBS keeps colours as 0xAABBGGRR, vMix as signed 0xAARRGGBB */
qint64 vmixColour(qint64 obs)
{
	const quint32 c = (quint32)obs;
	const quint32 argb = (c & 0xFF000000u) | ((c & 0xFFu) << 16) | (c & 0xFF00u) | ((c >> 16) & 0xFFu);
	return (qint32)argb;
}

QString hexColour(const QColor &c)
{
	return QStringLiteral("#%1").arg(c.rgba(), 8, 16, QChar('0')).toUpper();
}

/* attributes in the order vMix writes them */
struct Attrs {
	QVector<QPair<QString, QString>> v;
	void set(const QString &k, const QString &val)
	{
		for (auto &p : v)
			if (p.first == k) {
				p.second = val;
				return;
			}
		v.push_back({k, val});
	}
	void insertAfter(const QString &after, const QString &k, const QString &val)
	{
		for (int i = 0; i < v.size(); i++)
			if (v[i].first == after) {
				v.insert(i + 1, {k, val});
				return;
			}
		v.push_back({k, val});
	}
};

/* one vMix MatrixPosition (the CRLF and two-space indents of .NET's XmlSerializer) */
struct Pos {
	double zx = 1, zy = 1, px = 0, py = 0;
	bool hidden = false;
};

QString matrixBody(const Pos &p, const QString &in)
{
	QString s;
	s += in + "<Hidden>" + lower(p.hidden) + "</Hidden>\r\n";
	s += in + "<Border>\r\n" + in + "  <Enabled>false</Enabled>\r\n" + in + "  <Thickness>0</Thickness>\r\n" + in +
	     "  <Radius>0</Radius>\r\n" + in + "  <ColourHTML>White</ColourHTML>\r\n" + in + "</Border>\r\n";
	return s;
}

QString matrixTail(const Pos &p, const QString &in)
{
	QString s;
	s += in + "<Mirror>false</Mirror>\r\n";
	s += in + "<ZoomX>" + num(p.zx) + "</ZoomX>\r\n";
	s += in + "<DesignerLocked>false</DesignerLocked>\r\n";
	s += in + "<ZoomY>" + num(p.zy) + "</ZoomY>\r\n";
	s += in + "<PostZoomX>1</PostZoomX>\r\n" + in + "<PostZoomY>1</PostZoomY>\r\n";
	s += in + "<RotateOrigin>\r\n" + in + "  <X>0</X>\r\n" + in + "  <Y>0</Y>\r\n" + in + "  <Z>0</Z>\r\n" + in +
	     "</RotateOrigin>\r\n";
	s += in + "<Rotate>\r\n" + in + "  <X>0</X>\r\n" + in + "  <Y>0</Y>\r\n" + in + "  <Z>0</Z>\r\n" + in +
	     "</Rotate>\r\n";
	s += in + "<PanX>" + num(p.px) + "</PanX>\r\n" + in + "<PanY>" + num(p.py) + "</PanY>\r\n";
	s += in + "<SourceRotation>R0</SourceRotation>\r\n";
	return s;
}

QString matrixEntry(const Pos &p, bool multiply)
{
	QString s = "  <MatrixPosition>\r\n" + matrixBody(p, "    ");
	if (multiply)
		s += "    <MultiplyPosition>\r\n" + matrixBody(Pos(), "      ") + matrixTail(Pos(), "      ") +
		     "    </MultiplyPosition>\r\n";
	return s + matrixTail(p, "    ") + "  </MatrixPosition>\r\n";
}

const QString kDecl = QStringLiteral("<?xml version=\"1.0\" encoding=\"utf-16\"?>\r\n");

QString positions(const QVector<Pos> &list)
{
	QString s = kDecl + "<ArrayOfMatrixPosition " + kXmlNs + ">\r\n";
	for (int i = 0; i < list.size(); i++)
		s += matrixEntry(list[i], i > 0);
	return s + "</ArrayOfMatrixPosition>";
}

QString singlePosition(const Pos &p)
{
	return kDecl + "<MatrixPosition " + kXmlNs + ">\r\n" + matrixBody(p, "  ") + matrixTail(p, "  ") +
	       "</MatrixPosition>";
}

/* Tallyfox's normalised rect (top-left origin) as vMix pan / zoom (centre, Y up) */
Pos rectPos(double x, double y, double w, double h)
{
	Pos p;
	p.zx = w;
	p.zy = h;
	p.px = (x + w / 2.0 - 0.5) * 2.0;
	p.py = -(y + h / 2.0 - 0.5) * 2.0;
	return p;
}

/* Qt's portable key text -> .NET Keys ("Ctrl+Shift+F1" -> "F1, Shift, Control") */
QString dotnetKeys(const QString &qt)
{
	static const QHash<QString, QString> names = {
		{"Space", "Space"},    {"Return", "Return"},     {"Enter", "Return"},
		{"Esc", "Escape"},     {"Tab", "Tab"},           {"Backspace", "Back"},
		{"Del", "Delete"},     {"Ins", "Insert"},        {"Home", "Home"},
		{"End", "End"},        {"PgUp", "PageUp"},       {"PgDown", "PageDown"},
		{"Up", "Up"},          {"Down", "Down"},         {"Left", "Left"},
		{"Right", "Right"},    {".", "OemPeriod"},       {",", "Oemcomma"},
		{"-", "OemMinus"},     {"=", "Oemplus"},         {"/", "OemQuestion"},
		{";", "OemSemicolon"}, {"[", "OemOpenBrackets"}, {"]", "OemCloseBrackets"},
		{"'", "OemQuotes"},    {"\\", "OemPipe"},        {"`", "Oemtilde"},
		{"Pause", "Pause"},    {"ScrollLock", "Scroll"}, {"Print", "PrintScreen"},
	};
	static const QHash<QString, QString> pad = {{"+", "Add"},
						    {"-", "Subtract"},
						    {"*", "Multiply"},
						    {"/", "Divide"},
						    {".", "Decimal"}};
	const QKeySequence seq = QKeySequence::fromString(qt, QKeySequence::PortableText);
	if (seq.isEmpty() || seq.count() != 1)
		return QString();
	QString text = seq.toString(QKeySequence::PortableText);
	QStringList mods;
	bool keypad = false;
	for (;;) {
		if (text.startsWith(QLatin1String("Ctrl+")) && text.size() > 5)
			mods << "Control";
		else if (text.startsWith(QLatin1String("Alt+")) && text.size() > 4)
			mods << "Alt";
		else if (text.startsWith(QLatin1String("Shift+")) && text.size() > 6)
			mods << "Shift";
		else if (text.startsWith(QLatin1String("Num+")) && text.size() > 4)
			keypad = true;
		else if (text.startsWith(QLatin1String("Meta+")) && text.size() > 5)
			return QString(); /* vMix has no Windows-key shortcuts */
		else
			break;
		text = text.mid(text.indexOf('+') + 1);
	}
	QString key;
	if (keypad && text.size() == 1 && text[0].isDigit())
		key = "NumPad" + text;
	else if (keypad && pad.contains(text))
		key = pad.value(text);
	else if (text.size() == 1 && text[0].isLetter())
		key = text.toUpper();
	else if (text.size() == 1 && text[0].isDigit())
		key = "D" + text;
	else if (text.size() <= 3 && text[0] == 'F' && text.mid(1).toInt() >= 1 && text.mid(1).toInt() <= 24)
		key = text;
	else if (names.contains(text))
		key = names.value(text);
	else
		return QString();
	/* .NET lists the key first, then Shift, Control, Alt */
	QStringList out{key};
	for (const char *m : {"Shift", "Control", "Alt"})
		if (mods.contains(QLatin1String(m)))
			out << QLatin1String(m);
	return out.join(", ");
}

/* a part name inside an OPC package (vMix bundles and GT titles are .NET packages) */
QString partName(const QString &name)
{
	return QString::fromLatin1(QUrl::toPercentEncoding(name, "-._~()"));
}

QByteArray contentTypes(const QStringList &parts)
{
	QSet<QString> exts;
	QStringList overrides;
	for (const QString &p : parts) {
		const QString file = p.section('/', -1);
		const qsizetype dot = file.lastIndexOf('.');
		if (dot > 0 && dot < file.size() - 1)
			exts.insert(file.mid(dot + 1).toLower());
		else
			overrides << p;
	}
	QStringList sorted(exts.begin(), exts.end());
	sorted.sort();
	QString s = QStringLiteral("<?xml version=\"1.0\" encoding=\"utf-8\"?><Types "
				   "xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">");
	for (const QString &e : sorted) {
		const QString type = e == QLatin1String("xml")   ? QStringLiteral("text/xml")
				     : e == QLatin1String("png") ? QStringLiteral("image/png")
				     : e == QLatin1String("jpg") || e == QLatin1String("jpeg")
					     ? QStringLiteral("image/jpeg")
					     : QStringLiteral("application/octet-stream");
		s += QStringLiteral("<Default Extension=\"%1\" ContentType=\"%2\" />").arg(xmlEscape(e), type);
	}
	for (const QString &p : overrides)
		s += QStringLiteral("<Override PartName=\"/%1\" ContentType=\"application/octet-stream\" />")
			     .arg(xmlEscape(p));
	s += "</Types>";
	return s.toUtf8();
}

QByteArray utf16(const QString &s)
{
	QStringEncoder enc(QStringEncoder::Utf16LE, QStringConverter::Flag::WriteBom);
	return enc.encode(s);
}

/* ------------------------------------------------------------------ */
/* GT titles                                                          */

QString gtAnim(const QString &tf, QString &direction)
{
	direction.clear();
	if (tf == QLatin1String("fade"))
		return "Fade";
	if (tf == QLatin1String("zoom"))
		return "Zoom";
	if (tf == QLatin1String("slide-left"))
		return "Fly"; /* from the left: GT's default direction */
	if (tf == QLatin1String("slide-right")) {
		direction = "Right";
		return "Fly";
	}
	if (tf == QLatin1String("slide-up")) {
		direction = "Bottom";
		return "Fly";
	}
	if (tf == QLatin1String("slide-down")) {
		direction = "Top";
		return "Fly";
	}
	if (tf == QLatin1String("wipe-right"))
		return "Reveal"; /* opens from the left */
	if (tf == QLatin1String("wipe-left")) {
		direction = "Right";
		return "Reveal";
	}
	return QString();
}

struct GtResult {
	QByteArray zip; /* the .gtzip */
	QStringList notes;
	QString fieldsXml;    /* the input's XML attribute: current text of each field */
	QString countdownXml; /* the input's CountdownXML: timer settings of each text field */
};

/* a Tallyfox title as a GT title package */
GtResult writeGt(const TitleDoc &doc, const QString &titleName)
{
	GtResult r;
	struct Blob {
		QString guid, logical;
		QByteArray data;
	};
	QVector<Blob> blobs;
	const QString folder = QUuid::createUuid().toString(QUuid::WithoutBraces);
	bool clocks = false, tickers = false, rounded = false;
	QString countdowns;
	int missingImages = 0;

	QString body;
	QXmlStreamWriter w(&body);
	w.setAutoFormatting(true);
	w.setAutoFormattingIndent(2);
	w.writeStartElement("Composition");
	w.writeAttribute("Width", QString::number(doc.width));
	w.writeAttribute("Height", QString::number(doc.height));
	w.writeStartElement("Layer");
	w.writeAttribute("Name", "Layer1");
	w.writeAttribute("Dimensions", QStringLiteral("%1,%2,0").arg(doc.width).arg(doc.height));
	w.writeAttribute("Location", "0,0,0");
	w.writeStartElement("Layer.Composition");
	w.writeStartElement("Composition");
	w.writeAttribute("Width", QString::number(doc.width));
	w.writeAttribute("Height", QString::number(doc.height));

	QSet<QString> used;
	QStringList names; /* per element, the GT name (unique) */
	auto box = [&w](const TitleElement &e) {
		w.writeAttribute("Dimensions",
				 QStringLiteral("%1,%2,0").arg(num(e.rect.width()), num(e.rect.height())));
		w.writeAttribute("Location", QStringLiteral("%1,%2,0").arg(num(e.rect.x()), num(e.rect.y())));
		if (!e.visible)
			w.writeAttribute("Visible", "False");
		if (e.opacity < 0.999)
			w.writeAttribute("Opacity", num(e.opacity));
	};
	auto brush = [&w](const QString &holder, const QColor &c) {
		w.writeStartElement(holder);
		w.writeEmptyElement("Brush");
		w.writeAttribute("Color", hexColour(c));
		w.writeEndElement();
	};
	QString fields;
	for (const TitleElement &e : doc.elements) {
		QString name = e.name.trimmed();
		name.replace(QRegularExpression("[^A-Za-z0-9_]"), "_");
		if (name.isEmpty())
			name = QStringLiteral("Element%1").arg(names.size() + 1);
		QString unique = name;
		for (int n = 2; used.contains(unique.toLower()); n++)
			unique = QStringLiteral("%1%2").arg(name).arg(n);
		used.insert(unique.toLower());
		names << unique;

		if (e.isTextual()) {
			/* vMix's timers: a text field with countdown settings, run by StartCountdown */
			QString cd = QStringLiteral("00:00:00"), fmt = QStringLiteral("HH:mm:ss");
			bool up = false;
			if (e.type == TitleElement::Type::Countdown) {
				const int sec = std::clamp(e.countdownSec, 0, 24 * 3600 - 1);
				cd = QTime(0, 0).addSecs(sec).toString(QStringLiteral("HH:mm:ss"));
				fmt = e.text.isEmpty() ? QStringLiteral("mm:ss") : e.text;
				fmt.replace(QLatin1String("hh"), QLatin1String("HH"));
				up = e.countUp;
			} else if (e.isLive()) {
				clocks = true;
			}
			countdowns += QStringLiteral(
					      "  <CountdownSettings>\r\n    <StartString>00:00:00</StartString>\r\n"
					      "    <DurationString>%1</DurationString>\r\n    <Format>%2</Format>\r\n"
					      "    <Reverse>%3</Reverse>\r\n    <ReverseDisplay>%3</ReverseDisplay>\r\n"
					      "  </CountdownSettings>\r\n")
					      .arg(cd, xmlEscape(fmt), lower(up));
			if (e.scrollSpeed > 0)
				tickers = true;
			if (e.fill.alpha() > 0) {
				/* a text element's own background: a box under it */
				w.writeStartElement("Rectangle");
				w.writeAttribute("Name", unique + "BG");
				box(e);
				w.writeAttribute("Style", "Square");
				brush("Rectangle.Fill", e.fill);
				w.writeEndElement();
				used.insert((unique + "BG").toLower());
			}
			/* what it shows now: a countdown's or clock's text, not its format */
			const QString text = e.isLive() ? TitleRender::textNow(e, (qint64)e.countdownSec * 1000)
							: e.text;
			w.writeStartElement("TextBlock");
			w.writeAttribute("Name", unique);
			box(e);
			QString crlf = text;
			crlf.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace('\n', QLatin1String("\r\n"));
			w.writeAttribute("Text", crlf);
			w.writeAttribute("FontFamily", e.font);
			w.writeAttribute("FontSize", QString::number(e.size));
			w.writeAttribute("FontWeight", e.bold ? "Bold" : "Regular");
			if (e.italic)
				w.writeAttribute("FontStyle", "Italic");
			w.writeAttribute("TextAlign", e.align == 1 ? "Center" : e.align == 2 ? "Right" : "Left");
			w.writeAttribute("VerticalAlign", e.valign == 0 ? "Top" : e.valign == 2 ? "Bottom" : "Center");
			if (e.shrink)
				w.writeAttribute("AutoSize", "Shrink");
			if (e.outlineWidth > 0)
				w.writeAttribute("StrokeThickness", QString::number(e.outlineWidth));
			if (e.shadow) {
				w.writeStartElement("TextBlock.Effects");
				w.writeEmptyElement("Effect");
				w.writeAttribute("Type", "Shadow");
				w.writeAttribute("BlurAmount", "3");
				w.writeAttribute("Color", "#80000000");
				w.writeAttribute("Offset", "5,5");
				w.writeAttribute("Mode", "Shadow");
				w.writeEndElement();
			}
			brush("TextBlock.Fill", e.color);
			if (e.outlineWidth > 0)
				brush("TextBlock.Stroke", e.outline);
			w.writeEndElement();
			fields += QStringLiteral("<item name=\"%1.Text\" version=\"2\"><value>%2</value></item>")
					  .arg(xmlEscape(unique), xmlEscape(text));
		} else if (e.type == TitleElement::Type::Image) {
			QFile f(e.image);
			QByteArray data;
			if (!e.image.isEmpty() && f.open(QIODevice::ReadOnly))
				data = f.readAll();
			w.writeStartElement("Image");
			w.writeAttribute("Name", unique);
			box(e);
			if (!data.isEmpty()) {
				Blob b;
				b.guid = QUuid::createUuid().toString(QUuid::WithoutBraces);
				b.logical = folder + "\\" + QFileInfo(e.image).fileName();
				b.data = data;
				w.writeStartElement("Image.Bitmap");
				w.writeEmptyElement("Bitmap");
				w.writeAttribute("Source", b.logical);
				w.writeEndElement();
				blobs.push_back(b);
			} else if (!e.image.isEmpty()) {
				missingImages++;
			}
			w.writeEndElement();
		} else {
			const double minSide = std::min(e.rect.width(), e.rect.height());
			const bool ellipse = e.radius > 0 && e.radius * 2 >= minSide - 1;
			if (e.radius > 0 && !ellipse)
				rounded = true;
			w.writeStartElement(ellipse ? "Ellipse" : "Rectangle");
			w.writeAttribute("Name", unique);
			box(e);
			if (!ellipse)
				w.writeAttribute("Style", "Square");
			brush(ellipse ? "Ellipse.Fill" : "Rectangle.Fill", e.fill);
			w.writeEndElement();
		}
	}
	w.writeEndElement(); /* Composition */
	w.writeEndElement(); /* Layer.Composition */
	w.writeEndElement(); /* Layer */

	/* how each element comes in and goes out */
	for (const bool out : {false, true}) {
		bool open = false;
		for (size_t i = 0; i < doc.elements.size(); i++) {
			const TitleElement &e = doc.elements[i];
			QString dir;
			const QString kind = gtAnim(out ? e.animOut : e.animIn, dir);
			if (kind.isEmpty())
				continue;
			if (!open) {
				w.writeStartElement("Storyboard");
				if (out)
					w.writeAttribute("Type", "TransitionOut");
				w.writeStartElement("Storyboard.Animations");
				open = true;
			}
			auto one = [&](const QString &object) {
				w.writeEmptyElement(kind);
				w.writeAttribute("Object", object);
				if (!out && e.delayMs > 0)
					w.writeAttribute("Delay", num(e.delayMs / 1000.0));
				if (e.animMs != 1000)
					w.writeAttribute("Duration", num(e.animMs / 1000.0));
				if (!dir.isEmpty())
					w.writeAttribute("Direction", dir);
			};
			if (e.isTextual() && e.fill.alpha() > 0)
				one(names[(int)i] + "BG");
			one(names[(int)i]);
		}
		if (open) {
			w.writeEndElement();
			w.writeEndElement();
		}
	}
	w.writeEndElement(); /* Composition */

	QString res = "<resources>";
	for (const Blob &b : blobs)
		res += QStringLiteral("<resource filename=\"%1\"><source guid=\"%2\">%1</source></resource>")
			       .arg(xmlEscape(b.logical), b.guid);
	res += "</resources>";
	if (blobs.isEmpty())
		res = "<resources />";

	QStringList parts{"document.xml", "resources.xml"};
	for (const Blob &b : blobs)
		parts << b.guid;
	/* ZipWriter writes to a file: build the package in a temporary one */
	const QString tmp =
		QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
			.filePath(
				QStringLiteral("tallyfox-gt-%1.gtzip").arg(QUuid::createUuid().toString(QUuid::Id128)));
	ZipWriter zip;
	bool ok = zip.open(tmp) && zip.addData("[Content_Types].xml", contentTypes(parts)) &&
		  zip.addData("document.xml", utf16(kDecl + body.trimmed())) &&
		  zip.addData("resources.xml", res.toUtf8());
	for (const Blob &b : blobs)
		ok = ok && zip.addData(b.guid, b.data);
	ok = ok && zip.finish();
	if (ok) {
		QFile f(tmp);
		if (f.open(QIODevice::ReadOnly))
			r.zip = f.readAll();
	} else {
		zip.abort();
	}
	QFile::remove(tmp);

	r.fieldsXml = fields.isEmpty() ? QString() : "<items>" + fields + "</items>";
	if (!countdowns.isEmpty())
		r.countdownXml = countdowns;
	if (clocks)
		r.notes << QStringLiteral("Title %1: clocks are plain text in vMix (countdowns stay timers).")
				   .arg(titleName);
	if (tickers)
		r.notes << QStringLiteral("Title %1: scrolling text is still text in vMix.").arg(titleName);
	if (rounded)
		r.notes << QStringLiteral("Title %1: rounded corners are square in vMix.").arg(titleName);
	if (missingImages)
		r.notes << QStringLiteral("Title %1: %2 picture(s) weren't found, so they're empty.")
				   .arg(titleName)
				   .arg(missingImages);
	return r;
}

/* ------------------------------------------------------------------ */
/* the preset                                                         */

struct Media {
	QString path;   /* as written in the preset */
	QString source; /* file on disk to put in a bundle (empty: data) */
	QByteArray data;
	QString inputKey;
};

struct Report {
	int inputs = 0, titles = 0, layers = 0, triggers = 0, scripts = 0, shortcuts = 0, files = 0;
	QStringList look, left;
};

class Writer {
public:
	Writer(const QString &path, bool bundle) : m_path(path), m_bundle(bundle) {}
	QByteArray preset();
	QVector<Media> media;
	Report report;

private:
	void input(QXmlStreamWriter &w, Input *in);
	void inputTriggers(Attrs &a, Input *in);
	void overlays(QXmlStreamWriter &w);
	void shortcuts(QXmlStreamWriter &w);
	void audio(QXmlStreamWriter &w);
	void scripts(QXmlStreamWriter &w);
	QString deviceName(Input *in, const char *key);
	QString mediaPath(const QString &file, Input *in);
	QString vmixRef(const QString &ref, int *number = nullptr) const;
	void title(Input *in, Attrs &a, QString &text);

	QString m_path;
	bool m_bundle;
	QString m_titlesDir;
	QSet<QString> m_triggersDone;
	QSet<QString> m_titleFiles; /* lower-case .gtzip names already used */
	int m_unknownFunctions = 0;
};

QString Writer::mediaPath(const QString &file, Input *in)
{
	if (file.isEmpty())
		return file;
	const QString nativePath = QDir::toNativeSeparators(file);
	if (m_bundle && QFileInfo(file).isFile()) {
		bool have = false;
		for (const Media &m : media)
			have = have || m.path == nativePath;
		if (!have)
			media.push_back({nativePath, file, {}, in ? in->key : QString()});
	}
	return nativePath;
}

QString Writer::deviceName(Input *in, const char *key)
{
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	const QString id = QString::fromUtf8(obs_data_get_string(s, key));
	if (id.isEmpty() || id == QLatin1String("default"))
		return QString();
	for (const auto &d : DeviceWatch::connectedDevices(in->source, key))
		if (d.second == id)
			return d.first;
	/* DirectShow ids start with the device's name */
	const qsizetype colon = id.indexOf(':');
	if (colon > 0 && strcmp(key, "video_device_id") == 0)
		return id.left(colon);
	return QString::fromUtf8(obs_data_get_string(s, "device_name"));
}

/* a Tallyfox input reference (key, number or title) as vMix's key; number = its 1-based place */
QString Writer::vmixRef(const QString &ref, int *number) const
{
	Input *in = ref.isEmpty() ? nullptr : ENGINE->resolveInput(ref);
	if (number)
		*number = in ? ENGINE->indexOf(in->key) + 1 : 0;
	return in ? in->key : QString();
}

void Writer::title(Input *in, Attrs &a, QString &text)
{
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	const TitleDoc doc = TitleDoc::fromJson(QString::fromUtf8(obs_data_get_string(s, "doc")));
	/* two titles can share a name: tell them apart in the report and in their files */
	int sameName = 0;
	for (int i = 0; i < ENGINE->inputCount(); i++)
		if (Input *o = ENGINE->inputAt(i); o && o->title == in->title)
			sameName++;
	const QString label = sameName > 1
				      ? QStringLiteral("%1 (input %2)").arg(in->title).arg(ENGINE->indexOf(in->key) + 1)
				      : in->title;
	GtResult gt = writeGt(doc, label);
	report.look << gt.notes;
	if (gt.zip.isEmpty()) {
		report.left << QStringLiteral("Title %1 couldn't be written.").arg(label);
		return;
	}
	QString file = in->title;
	file.replace(QRegularExpression("[\\\\/:*?\"<>|]"), "_");
	if (file.endsWith(QLatin1String(".gtzip"), Qt::CaseInsensitive))
		file.chop(6);
	if (file.isEmpty())
		file = QStringLiteral("Title");
	for (int n = 2; m_titleFiles.contains(file.toLower() + ".gtzip"); n++)
		file = (n == 2 ? file : file.left(file.lastIndexOf(' '))) + QStringLiteral(" %1").arg(n);
	m_titleFiles.insert(file.toLower() + ".gtzip");
	const QString gtzip = QDir(m_titlesDir).filePath(file + ".gtzip");
	if (m_bundle) {
		media.push_back({QDir::toNativeSeparators(gtzip), QString(), gt.zip, in->key});
	} else {
		QDir().mkpath(m_titlesDir);
		QFile f(gtzip);
		if (!f.open(QIODevice::WriteOnly) || f.write(gt.zip) != gt.zip.size()) {
			report.left << QStringLiteral("Title %1 couldn't be written to %2.")
					       .arg(label, QDir::toNativeSeparators(gtzip));
			return;
		}
	}
	text = QDir::toNativeSeparators(gtzip);
	a.set("OriginalTitle", file + ".gtzip");
	if (!gt.fieldsXml.isEmpty())
		a.set("XML", gt.fieldsXml);
	if (!gt.countdownXml.isEmpty())
		a.set("CountdownXML", kDecl + "<ArrayOfCountdownSettings " + kXmlNs + ">\r\n" + gt.countdownXml +
					      "</ArrayOfCountdownSettings>");
	report.titles++;
}

void Writer::inputTriggers(Attrs &a, Input *in)
{
	/* Tallyfox triggers on events vMix has as input triggers. Only event names seen in vMix's own
	 * files are written: vMix refuses a name it doesn't know */
	const int self = ENGINE->indexOf(in->key) + 1;
	QString items;
	for (int i = 0; i < TRIGGERS->count(); i++) {
		Trigger *t = TRIGGERS->at(i);
		if (!t || t->actions.isEmpty())
			continue;
		QString ev;
		if (t->event == QLatin1String("TransitionIn"))
			ev = "OnTransitionIn";
		else if (t->event == QLatin1String("TransitionOut"))
			ev = "OnTransitionOut";
		else if (t->event == QLatin1String("MediaEnded") ||
			 (t->event == QLatin1String("ListEnded") && Playlists::isList(in)))
			ev = "OnCompletion"; /* a List's completion is the end of the list */
		else if (t->event == QLatin1String("OverlayIn"))
			ev = "OnOverlayIn";
		else if (t->event == QLatin1String("OverlayOut"))
			ev = "OnOverlayOut";
		if (ev.isEmpty())
			continue;
		/* a trigger for any input is on every input in vMix, where triggers belong to one */
		const bool anyInput = t->input.trimmed().isEmpty();
		if (!anyInput) {
			Input *ti = ENGINE->resolveInput(t->input);
			if (!ti || ti != in)
				continue;
		}
		/* vMix triggers have no conditions: written switched off, to be checked there */
		const bool off = !t->enabled || !t->conditions.isEmpty();
		if (!m_triggersDone.contains(t->id)) {
			m_triggersDone.insert(t->id);
			report.triggers++;
			if (!t->conditions.isEmpty() && t->enabled) {
				QStringList conds;
				for (const TriggerCondition &c : t->conditions) {
					QString label = c.type;
					for (const ConditionType &ct : TriggerManager::conditionTypes())
						if (ct.id == c.type)
							label = ct.label.toLower();
					conds << label;
				}
				report.look << QStringLiteral(
						       "Trigger %1 is switched off in vMix, whose triggers can't check "
						       "\"%2\". Turn it on there if it should always run.")
						       .arg(t->name, conds.join("\", \""));
			}
			if (anyInput)
				report.look
					<< QStringLiteral("Trigger %1 is for any input: vMix triggers belong to one "
							  "input, so it's on every input there.")
						   .arg(t->name);
			if ((ev == QLatin1String("OnOverlayIn") || ev == QLatin1String("OnOverlayOut")) &&
			    !t->param.trimmed().isEmpty())
				report.look
					<< QStringLiteral("Trigger %1 runs for overlay channel %2 here; vMix runs it "
							  "for any overlay channel.")
						   .arg(t->name, t->param.trimmed());
		}
		int at = 0;
		for (const TriggerAction &act : t->actions) {
			at += act.delayMs;
			int number = 0;
			QString key;
			if (act.input == QLatin1String("$trigger")) {
				key = in->key;
				number = self;
			} else {
				key = vmixRef(act.input, &number);
			}
			items += "  <InputTrigger>\r\n";
			items += "    <DisplayType>Default</DisplayType>\r\n";
			items += "    <ID>" + QUuid::createUuid().toString(QUuid::WithoutBraces) + "</ID>\r\n";
			items += "    <GetInputByNumber>false</GetInputByNumber>\r\n";
			items += "    <Disabled>" + lower(off) + "</Disabled>\r\n";
			items += "    <ControllerHidden>false</ControllerHidden>\r\n";
			items += "    <TelestratorVisible>false</TelestratorVisible>\r\n";
			items += "    <Mixes>\r\n";
			for (int m = 0; m < 16; m++)
				items += m == 0 ? "      <boolean>true</boolean>\r\n"
						: "      <boolean>false</boolean>\r\n";
			items += "    </Mixes>\r\n";
			items += act.value.isEmpty() ? QStringLiteral("    <Value />\r\n")
						     : "    <Value>" + xmlEscape(act.value) + "</Value>\r\n";
			items += "    <SelectedIndex>-1</SelectedIndex>\r\n";
			items += "    <ExpandedKey>None</ExpandedKey>\r\n";
			items += "    <Key>None</Key>\r\n";
			items += "    <Function>" + xmlEscape(act.function) + "</Function>\r\n";
			items += "    <Duration>" +
				 (act.duration.isEmpty() ? QStringLiteral("0") : xmlEscape(act.duration)) +
				 "</Duration>\r\n";
			items +=
				QStringLiteral(
					"    <Input>\r\n      <Key>%1</Key>\r\n      <Number>%2</Number>\r\n    </Input>\r\n")
					.arg(key.isEmpty() ? kNoKey : key)
					.arg(number);
			items += "    <Mix>0</Mix>\r\n";
			items += "    <ReplayChannel>Current</ReplayChannel>\r\n";
			items += "    <MIDIChannel>0</MIDIChannel>\r\n";
			items += "    <MIDINote>0</MIDINote>\r\n";
			items += "    <MIDIValue>0</MIDIValue>\r\n";
			items += "    <MIDIValueEnabled>false</MIDIValueEnabled>\r\n";
			items += "    <MIDIValueType>Default</MIDIValueType>\r\n";
			items += "    <JSIndex>0</JSIndex>\r\n";
			items += "    <JSButton>0</JSButton>\r\n";
			items += "    <JSPressureEnabled>false</JSPressureEnabled>\r\n";
			items += "    <TriggerTime>0</TriggerTime>\r\n";
			items += "    <Delay>" + QString::number(at) + "</Delay>\r\n";
			items += "    <Trigger>" + ev + "</Trigger>\r\n";
			items += "  </InputTrigger>\r\n";
		}
	}
	if (items.isEmpty())
		a.set("Triggers", kDecl + "<ArrayOfInputTrigger " + kXmlNs + " />");
	else
		a.set("Triggers",
		      kDecl + "<ArrayOfInputTrigger " + kXmlNs + ">\r\n" + items + "</ArrayOfInputTrigger>");
}

void Writer::input(QXmlStreamWriter &w, Input *in)
{
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	const QString id = in->typeId();
	int type = -1;
	QString text;
	QString why;                            /* why it's an empty input in vMix */
	QVector<QPair<QString, QString>> extra; /* type attributes, after ShaderSource */
	QString cameraName, callKey;
	int mixNumber = 2;

	if (id == QLatin1String("ffmpeg_source") && Playlists::isList(in)) {
		type = 14;
		QStringList lines;
		for (const ListItem &it : PLAYLISTS->items(in->key))
			lines << mediaPath(it.path, in);
		extra = {{"Videos", lines.join("\r\n")},
			 {"VideoDelay", "False"},
			 {"AutoPlayNextItem", tf(PLAYLISTS->autoNext(in->key))},
			 {"AutoSelectFirstItem", tf(PLAYLISTS->autoFirst(in->key))}};
	} else if (id == QLatin1String("ffmpeg_source")) {
		if (!obs_data_get_bool(s, "is_local_file")) {
			why = "network streams aren't a vMix file input (add it in vMix as a Stream).";
		} else {
			const QString f = QString::fromUtf8(obs_data_get_string(s, "local_file"));
			type = MediaFiles::kindOf(f) == MediaFiles::Kind::Audio ? 13 : 0;
			text = mediaPath(f, in);
		}
	} else if (id == QLatin1String("image_source")) {
		type = 1;
		text = mediaPath(QString::fromUtf8(obs_data_get_string(s, "file")), in);
	} else if (id.startsWith(QLatin1String("slideshow"))) {
		OBSDataArrayAutoRelease files = obs_data_get_array(s, "files");
		QString dir;
		if (files && obs_data_array_count(files) == 1) {
			OBSDataAutoRelease it = obs_data_array_item(files, 0);
			dir = QString::fromUtf8(obs_data_get_string(it, "value"));
		}
		if (QFileInfo(dir).isDir()) {
			type = 3000;
			text = QDir::toNativeSeparators(dir);
			extra = {{"PictureDuration",
				  QString::number(std::max<long long>(1, obs_data_get_int(s, "slide_time") / 1000))}};
			if (m_bundle)
				report.look
					<< QStringLiteral("%1: vMix photo folders aren't packed in a bundle; copy the "
							  "folder %2 yourself.")
						   .arg(in->title, QDir::toNativeSeparators(dir));
		} else {
			why = "only a slide show of one folder is a vMix Photos input.";
		}
	} else if (id.startsWith(QLatin1String("color_source"))) {
		type = 12;
		extra = {{"Colour", QString::number(vmixColour(obs_data_get_int(s, "color")))},
			 {"ColourBars", "False"}};
	} else if (id == QLatin1String(TALLYFOX_TITLE_SOURCE_ID)) {
		type = 9000;
	} else if (id == QLatin1String("ndi_source")) {
		type = 4000;
		const long long bw = obs_data_get_int(s, "ndi_bw_mode");
		extra = {{"NDISettingsXML", ""},
			 {"NDISourceName", QString::fromUtf8(obs_data_get_string(s, "ndi_source_name"))},
			 {"NDISourceIP", ""},
			 {"NDILowBandwidth", tf(bw == 1)},
			 {"NDIAudioOnly", tf(bw == 2)},
			 {"NDIPSF", "False"},
			 {"NDIIncreaseBuffer", "False"},
			 {"NDISeparateProcess", "False"}};
	} else if (id == QLatin1String("browser_source") && Calls::isPhone(in)) {
		why = QStringLiteral("phone cameras are a Tallyfox feature.");
	} else if (id == QLatin1String("browser_source") && Calls::isCall(in)) {
		/* the fields a real vMix Call input carries; vMix makes its own link for the key */
		type = 6000;
		const QString guest = Calls::info(in).guestName;
		callKey = QString::number(
			QRandomGenerator::global()->bounded(Q_UINT64_C(1000000000), Q_UINT64_C(9999999999)));
		extra = {{"VideoCallReturnVideoName", "Output 1"},
			 {"VideoCallReturnAudioIndex", "0"},
			 {"VideoCallKey", callKey},
			 {"VideoCallBandwidthProfile", "High1080 1080p 4000 Kbps"},
			 {"VideoCallServerMode", "True"},
			 {"VideoCallName", guest.isEmpty() ? in->title : guest},
			 {"VideoCallLL", "False"},
			 {"VideoCallSTUN", "False"},
			 {"VideoCallGuestBandwidth", "0"},
			 {"VideoCallShowBlankFrame", "False"}};
		text.clear();
		report.look << QStringLiteral("%1: a vMix Call in vMix, with its own link: send the guest the new "
					      "link from vMix.")
				       .arg(in->title);
	} else if (id == QLatin1String("browser_source")) {
		type = 5000;
		text = obs_data_get_bool(s, "is_local_file")
			       ? QUrl::fromLocalFile(QString::fromUtf8(obs_data_get_string(s, "local_file"))).toString()
			       : QString::fromUtf8(obs_data_get_string(s, "url"));
		extra = {{"BrowserWidth", QString::number(obs_data_get_int(s, "width"))},
			 {"BrowserHeight", QString::number(obs_data_get_int(s, "height"))},
			 {"BrowserMouseEnabled", "True"},
			 {"BrowserVersion", "V115"},
			 {"BrowserGPUDisabled", "False"},
			 {"BrowserCSS", QString::fromUtf8(obs_data_get_string(s, "css"))}};
	} else if (id == QLatin1String("dshow_input") || id == QLatin1String("v4l2_input") ||
		   id.startsWith(QLatin1String("av_capture_input")) || id == QLatin1String("macos-avcapture")) {
		type = 5;
		const char *key = id == QLatin1String("dshow_input")  ? "video_device_id"
				  : id == QLatin1String("v4l2_input") ? "device_id"
								      : "device";
		const QString name = deviceName(in, key);
		const QString vid = QString::fromUtf8(obs_data_get_string(s, "video_device_id"));
		const qsizetype colon = vid.indexOf(':');
		extra = {{"CapturePath", colon > 0 ? "@device:pnp:" + vid.mid(colon + 1) : QString()},
			 {"CaptureVMR", "False"},
			 {"Width", QString::number(obs_source_get_width(in->source))},
			 {"Height", QString::number(obs_source_get_height(in->source))},
			 {"Input", "0"},
			 {"CaptureAudioInput", "0"},
			 {"FrameRate", QString::number(obs_data_get_int(s, "frame_interval"))},
			 {"FrameRateInterlaced", "False"},
			 {"CaptureAudioEnabled", "False"},
			 {"CaptureInterlaced", "False"},
			 {"VideoFormat", kNoKey},
			 {"AudioPath", ""},
			 {"AudioFormat", ""}};
		text.clear();
		cameraName = name.isEmpty() ? in->title : name;
		report.look
			<< QStringLiteral("%1: vMix looks for the camera \"%2\"; pick it in the input's settings if "
					  "it isn't found.")
				   .arg(in->title, cameraName);
	} else if (id == QLatin1String("wasapi_input_capture") || id == QLatin1String("pulse_input_capture") ||
		   id == QLatin1String("alsa_input_capture") || id == QLatin1String("coreaudio_input_capture")) {
		type = 7;
		const QString name = deviceName(in, "device_id");
		extra = {{"AudioPath", "WASAPI:" + (name.isEmpty() ? in->title : name)},
			 {"AudioStartChannel", "-2"},
			 {"AudioChannelCount", "2"}};
		if (name.isEmpty())
			report.look << QStringLiteral("%1 used the default microphone: pick the device in vMix.")
					       .arg(in->title);
	} else if (id == QLatin1String(TALLYFOX_MIX_SOURCE_ID)) {
		type = 11000;
		extra = {{"MixOutputOnly", "False"}};
		mixNumber = (int)obs_data_get_int(s, "mix");
	} else if (id == QLatin1String(TALLYFOX_PROGRAM_SOURCE_ID)) {
		type = 11200;
	} else {
		why = QStringLiteral("this kind of input (%1) isn't in vMix.")
			      .arg(QString::fromUtf8(obs_source_get_display_name(id.toUtf8().constData())));
	}
	if (type < 0) {
		/* an empty input keeps the numbers of the inputs after it */
		type = 12;
		extra = {{"Colour", "0"}, {"ColourBars", "False"}};
		report.left << QStringLiteral("%1: %2 It's an empty Colour input in vMix, so the input numbers stay "
					      "the same.")
				       .arg(in->title, why);
	}
	const bool audioType = type == 0 || type == 13 || type == 5 || type == 7 || type == 4000 || type == 5000 ||
			       type == 14 || type == 3000 || type == 6000;

	Attrs a;
	auto set = [&a](const char *k, const QString &v) {
		a.set(QLatin1String(k), v);
	};
	set("Type", QString::number(type));
	set("Position", "0");
	set("RangeStart", "0");
	set("RangeStop", "0");
	set("State", "1");
	set("Title", in->title);
	set("OriginalTitle", type == 11000   ? QStringLiteral("Mix %1").arg(std::max(2, mixNumber))
			     : type == 11200 ? QStringLiteral("Output")
			     : type == 5     ? cameraName
			     : type == 6000  ? QStringLiteral("Call ") + callKey
			     : !text.isEmpty() && !text.contains("://") ? QFileInfo(text.section('\\', -1)).fileName()
									: in->title);
	set("ShortcutMappings", "");
	set("Key", in->key);
	set("Loop", tf(in->loop));
	const double vol = ENGINE->volumePercent(in->key) / 100.0;
	set("VolumeF", num(vol * vol * vol));
	set("Muted", tf(ENGINE->isMuted(in->key)));
	set("BalanceF", num(obs_source_get_balance_value(in->source) * 2.0 - 1.0));
	set("AspectRatio", "100");
	set("Category", "0");
	set("MouseClickAction", "0");
	set("Collapsed", "False");
	set("SoloPFLMode", "False");
	set("MetersPF", "False");
	set("Solo", "False");
	const bool sends = ENGINE->hasSendLevels(in->key);
	for (int b = 0; b < kAudioBuses; b++) {
		const double lv = sends ? ENGINE->sendLevel(in->key, b) / 100.0 : 1.0;
		a.set(b == 0 ? QStringLiteral("BusMVolumeF") : QStringLiteral("Bus%1VolumeF").arg(QChar('A' + b - 1)),
		      num(lv * lv * lv));
		if (b == 0)
			set("HeadphonesVolumeF", "1");
	}
	set("BusFVolumeF", "1");
	set("BusGVolumeF", "1");
	if (audioType) {
		set("MixerCollapsed", "False");
		set("MixerVisible", tf(!in->hideInMixer));
		set("AudioBusExtended", "False");
		set("AudioDelay", QString::number(InputDelay::audioMs(in->source)));
		set("AudioChannel", "0");
		set("AudioGain", num(std::pow(10.0, in->trimDb / 20.0)));
		set("AudioPad", "False");
		set("AudioCompressorEnabled", "False");
		set("AudioCompressorRatio", "1");
		set("AudioCompressorThreshold", "0.1258925");
		set("AudioNoiseGateEnabled", "False");
		set("AudioNoiseGateThreshold", "0");
		set("AudioEQEnabled", "False");
		for (int i = 0; i < 10; i++)
			a.set(QStringLiteral("AudioEQGainDB%1").arg(i), "0");
		set("AudioAGCEnabled", tf(in->autoGain));
		set("AudioRackXML", "<plugins />");
	}
	set("BusMaster", tf(in->audioBuses & 1u));
	for (int b = 1; b < kAudioBuses; b++)
		if (in->audioBuses & (1u << b))
			a.set(QStringLiteral("Bus%1").arg(QChar('A' + b - 1)), "True");
	set("FrameDelay", QString::number(InputDelay::msToFrames(InputDelay::videoMs(in->source))));

	/* the input's own position, then one per layer */
	QVector<Pos> pos(kMaxLayers + 1);
	pos[0].zx = pos[0].zy = in->zoom;
	pos[0].px = in->panX;
	pos[0].py = in->panY;
	bool layerCrop = false;
	for (int l = 0; l < kMaxLayers; l++) {
		const InputLayer &L = in->layers[l];
		if (L.inputKey.isEmpty() || !ENGINE->inputByKey(L.inputKey))
			continue;
		pos[l + 1] = rectPos(L.x, L.y, L.w, L.h);
		pos[l + 1].hidden = !L.enabled;
		layerCrop = layerCrop || L.cropL > 0 || L.cropT > 0 || L.cropR > 0 || L.cropB > 0;
	}
	set("Positions", positions(pos.mid(0, 6)));
	set("PositionsExtended", positions(pos));
	set("VirtualPTZPosition", singlePosition(Pos()));
	inputTriggers(a, in);
	set("TallyCOMPort", "None");
	set("TallyNumber", "0");
	set("AutoAudioMixing", tf(!in->audioAlwaysOn));
	set("AutoPause", tf(in->airPause));
	set("AutoRestart", tf(in->airRestart));
	set("AutoPlay", tf(in->airPlay));
	set("Mirror", "False");
	set("SelectedIndex", "0");
	set("Rate", "1");
	set("FlattenLayers", "False");
	for (int l = 0; l < kMaxLayers; l++) {
		const InputLayer &L = in->layers[l];
		if (!L.inputKey.isEmpty() && ENGINE->inputByKey(L.inputKey)) {
			a.set(QStringLiteral("Overlay%1").arg(l), L.inputKey);
			report.layers++;
		}
	}
	if (layerCrop)
		report.look
			<< QStringLiteral("%1: layer crops aren't written; crop the layers in vMix.").arg(in->title);
	set("XML", "");
	set("ShaderSource", kNoKey);
	if (type == 9000)
		title(in, a, text);
	for (const auto &e : extra)
		a.set(e.first, e.second);
	set("PTZProvider", "");
	set("PTZConnection", "");
	set("PTZAutoConnect", "False");
	set("PTZDefaultPanTiltSpeed", "0.5");
	set("PTZDefaultZoomSpeed", "0.5");
	set("PTZDefaultPositionSpeed", "1");
	set("PTZDefaultFocusSpeed", "0.5");
	set("PTZDefaultFocusEnabled", "False");
	set("PTZDefaultTallyEnabled", "False");
	set("PTZAlwaysShowThumbnail", "False");

	/* colour correction stays neutral; crop and colour key from the input's filters */
	double x1 = 0, x2 = 1, y1 = 0, y2 = 1;
	qint64 colourKey = 0;
	/* the size before the input's filters (a crop filter changes the reported size) */
	const uint32_t sw = obs_source_get_base_width(in->source), sh = obs_source_get_base_height(in->source);
	struct Ctx {
		double *x1, *x2, *y1, *y2;
		qint64 *ck;
		uint32_t w, h;
	} ctx{&x1, &x2, &y1, &y2, &colourKey, sw, sh};
	obs_source_enum_filters(
		in->source,
		[](obs_source_t *, obs_source_t *f, void *p) {
			auto *c = static_cast<Ctx *>(p);
			if (!obs_source_enabled(f))
				return;
			const char *fid = obs_source_get_unversioned_id(f);
			OBSDataAutoRelease fs = obs_source_get_settings(f);
			if (strcmp(fid, "crop_filter") == 0 && obs_data_get_bool(fs, "relative") && c->w && c->h) {
				*c->x1 = std::clamp((double)obs_data_get_int(fs, "left") / c->w, 0.0, 1.0);
				*c->x2 = std::clamp(1.0 - (double)obs_data_get_int(fs, "right") / c->w, 0.0, 1.0);
				*c->y1 = std::clamp((double)obs_data_get_int(fs, "top") / c->h, 0.0, 1.0);
				*c->y2 = std::clamp(1.0 - (double)obs_data_get_int(fs, "bottom") / c->h, 0.0, 1.0);
			} else if (strcmp(fid, "chroma_key_filter") == 0) {
				const char *t = obs_data_get_string(fs, "key_color_type");
				const qint64 obsCol = strcmp(t, "blue") == 0      ? 0xFFFF0000LL
						      : strcmp(t, "magenta") == 0 ? 0xFFFF00FFLL
						      : strcmp(t, "custom") == 0
							      ? (0xFF000000LL | obs_data_get_int(fs, "key_color"))
							      : 0xFF00FF00LL;
				*c->ck = vmixColour(obsCol);
			}
		},
		&ctx);
	const QVector<QPair<const char *, QString>> shader = {{"ColorCorrectionSourceEnabled", "0"},
							      {"White", "1"},
							      {"Black", "0"},
							      {"Red", "0"},
							      {"Green", "0"},
							      {"Blue", "0"},
							      {"Alpha", "1"},
							      {"Saturation", "1"},
							      {"CCLiftR", "0"},
							      {"CCLiftG", "0"},
							      {"CCLiftB", "0"},
							      {"CCGammaR", "1"},
							      {"CCGammaG", "1"},
							      {"CCGammaB", "1"},
							      {"CCGainR", "1"},
							      {"CCGainG", "1"},
							      {"CCGainB", "1"},
							      {"Saturation2", "0"},
							      {"Hue", "0"},
							      {"Rec601Fix", "False"},
							      {"ColorKey", QString::number(colourKey)},
							      {"Deinterlace", "False"},
							      {"Sharpen", "False"},
							      {"ToleranceRed", "0"},
							      {"ToleranceGreen", "0"},
							      {"ToleranceBlue", "0"},
							      {"ToleranceGreenGap", "0"},
							      {"GreenFilter", "False"},
							      {"GreenFilterTransparencyThreshold", "1"},
							      {"LumaKeyThreshold", "0"},
							      {"AntiAliasing", "False"},
							      {"AntiAliasingFilter", "0"},
							      {"ClippingX1", num(x1)},
							      {"ClippingX2", num(x2)},
							      {"ClippingY1", num(y1)},
							      {"ClippingY2", num(y2)},
							      {"PremultipliedAlpha", "False"}};
	for (const auto &v : shader)
		a.set(QStringLiteral("VideoShader_") + QLatin1String(v.first), v.second);

	w.writeStartElement("Input");
	for (const auto &p : a.v)
		w.writeAttribute(p.first, p.second);
	if (!text.isEmpty())
		w.writeCharacters(text);
	w.writeEndElement();
	report.inputs++;
}

void Writer::overlays(QXmlStreamWriter &w)
{
	w.writeStartElement("OverlaySettings");
	const int n = std::clamp(ENGINE->overlayChannelCount(), 4, kMaxOverlayChannels);
	for (int ch = 0; ch < n; ch++) {
		const OverlayChannel &o = ENGINE->overlay(ch);
		const bool cut = o.type == QLatin1String("cut_transition");
		const QString c = QString::number(ch);
		w.writeTextElement("Mode" + c, "0");
		w.writeTextElement("Effect" + c, "0");
		w.writeTextElement("Duration" + c, QString::number(cut ? 0 : o.durationMs));
		w.writeTextElement("MatrixPosition" + c, singlePosition(o.pip ? rectPos(o.x, o.y, o.w, o.h) : Pos()));
		w.writeTextElement("CutPoint" + c, "0");
		w.writeTextElement("BorderColor" + c, "-1");
		w.writeTextElement("BorderThickness" + c, "0");
		w.writeTextElement("BorderRadius" + c, "0");
		w.writeTextElement("DisplayDuration" + c, "0");
		w.writeTextElement("Alpha" + c, "1");
		w.writeTextElement("Input" + c, o.inputKey.isEmpty() ? kNoKey : o.inputKey);
		w.writeTextElement("DisplayUnderneath" + c, "0");
	}
	w.writeEndElement();
}

void Writer::shortcuts(QXmlStreamWriter &w)
{
	int skipped = 0;
	w.writeStartElement("Shortcuts");
	w.writeStartElement("ArrayOfShortcut");
	w.writeAttribute("xmlns:xsd", "http://www.w3.org/2001/XMLSchema");
	w.writeAttribute("xmlns:xsi", "http://www.w3.org/2001/XMLSchema-instance");
	for (const Shortcut &sc : SHORTCUTS->list()) {
		const QString keys = dotnetKeys(sc.keys);
		if (keys.isEmpty()) {
			skipped++;
			continue;
		}
		bool isNum = false;
		sc.input.toInt(&isNum);
		int number = 0;
		const QString key = vmixRef(sc.input, &number);
		if (isNum && number == 0)
			number = sc.input.toInt(); /* an input that isn't there yet: keep its number */
		w.writeStartElement("Shortcut");
		w.writeTextElement("DisplayType", "Default");
		w.writeTextElement("DisplayValue", "");
		w.writeTextElement("ID", QUuid::createUuid().toString(QUuid::WithoutBraces));
		w.writeTextElement("GetInputByNumber", lower(isNum));
		w.writeTextElement("Disabled", "false");
		w.writeTextElement("ControllerHidden", "false");
		w.writeTextElement("TelestratorVisible", "false");
		w.writeTextElement("Triggers", "");
		w.writeTextElement("Title", "");
		w.writeTextElement("Value", sc.value);
		w.writeTextElement("Description1", "");
		w.writeTextElement("Description2", "");
		w.writeTextElement("SelectedIndex", "-1");
		w.writeTextElement("ExpandedKey", keys);
		w.writeTextElement("Key", "None");
		w.writeTextElement("Function", sc.function);
		w.writeTextElement("Duration", sc.duration.isEmpty() ? QStringLiteral("0") : sc.duration);
		w.writeStartElement("Input");
		w.writeTextElement("Key", isNum || key.isEmpty() ? kNoKey : key);
		w.writeTextElement("Number", QString::number(number));
		w.writeEndElement();
		w.writeTextElement("Mix", "0");
		w.writeTextElement("ReplayChannel", "Current");
		w.writeTextElement("MIDIChannel", "0");
		w.writeTextElement("MIDINote", "0");
		w.writeTextElement("MIDIValue", "0");
		w.writeTextElement("MIDIValueEnabled", "false");
		w.writeTextElement("MIDIValueType", "Default");
		w.writeTextElement("JSIndex", "0");
		w.writeTextElement("JSButton", "0");
		w.writeTextElement("JSPressureEnabled", "false");
		w.writeTextElement("ExtraData", "");
		w.writeEndElement();
		report.shortcuts++;
	}
	w.writeEndElement();
	w.writeEndElement();
	if (skipped)
		report.left << QStringLiteral("%1 shortcut(s) on keys vMix doesn't have.").arg(skipped);
}

void Writer::audio(QXmlStreamWriter &w)
{
	auto bus = [&w](const QString &tag, int b, bool master) {
		w.writeEmptyElement(tag);
		const QVector<QPair<QString, QString>> std = {{"AudioDelay", "0"},
							      {"AudioChannel", "0"},
							      {"AudioGain", "1"},
							      {"AudioPad", "False"},
							      {"AudioCompressorEnabled", "False"},
							      {"AudioCompressorRatio", "1"},
							      {"AudioCompressorThreshold", "0.1258925"},
							      {"AudioNoiseGateEnabled", "False"},
							      {"AudioNoiseGateThreshold", "0"},
							      {"AudioEQEnabled", "False"}};
		for (const auto &p : std)
			w.writeAttribute(p.first, p.second);
		for (int i = 0; i < 10; i++)
			w.writeAttribute(QStringLiteral("AudioEQGainDB%1").arg(i), "0");
		w.writeAttribute("AudioAGCEnabled", "False");
		w.writeAttribute("AudioRackXML", "<plugins />");
		const double v = ENGINE->busVolume(b) / 100.0;
		w.writeAttribute("Volume", num(v * v * v));
		if (master)
			w.writeAttribute("HeadphonesVolume", "1");
		w.writeAttribute("Muted", tf(ENGINE->busMuted(b)));
		w.writeAttribute("Collapsed", "False");
		if (master)
			w.writeAttribute("CustomTitle", "");
		w.writeAttribute("SendToMaster", "False");
	};
	bus("AudioMaster", 0, true);
	for (int b = 1; b < kAudioBuses; b++) {
		bool used = false;
		for (int i = 0; i < ENGINE->inputCount(); i++)
			used = used || (ENGINE->inputAt(i)->audioBuses & (1u << b));
		if (used || ENGINE->busMuted(b) || std::abs(ENGINE->busVolume(b) - 100.0) > 0.1)
			bus(QStringLiteral("AudioBus%1").arg(QChar('A' + b - 1)), b, false);
	}
}

/* Manual triggers whose steps only call functions are vMix scripts (ScriptStart runs them) */
void Writer::scripts(QXmlStreamWriter &w)
{
	QStringList skipped;
	w.writeStartElement("Scripting");
	w.writeStartElement("ArrayOfScript");
	w.writeAttribute("xmlns:xsd", "http://www.w3.org/2001/XMLSchema");
	w.writeAttribute("xmlns:xsi", "http://www.w3.org/2001/XMLSchema-instance");
	for (int i = 0; i < TRIGGERS->count(); i++) {
		Trigger *t = TRIGGERS->at(i);
		if (!t || m_triggersDone.contains(t->id))
			continue;
		const bool simple = t->event == QLatin1String("Manual") && t->conditions.isEmpty() &&
				    !t->actions.isEmpty();
		if (!simple) {
			if (t->enabled)
				skipped << t->name;
			continue;
		}
		QString code;
		for (const TriggerAction &act : t->actions) {
			if (act.delayMs > 0)
				code += QStringLiteral("Sleep(%1)\r\n").arg(act.delayMs);
			QString call = QStringLiteral("API.Function(\"%1\"").arg(act.function);
			const QString key = act.input == QLatin1String("$trigger") ? QString() : vmixRef(act.input);
			if (!key.isEmpty())
				call += QStringLiteral(", Input:=\"%1\"").arg(key);
			if (!act.value.isEmpty()) {
				QString v = act.value;
				v.replace('"', QLatin1String("\"\""));
				call += QStringLiteral(", Value:=\"%1\"").arg(v);
			}
			if (act.duration.toInt() > 0)
				call += QStringLiteral(", Duration:=%1").arg(act.duration.toInt());
			code += call + ")\r\n";
		}
		w.writeStartElement("Script");
		w.writeTextElement("Code", code);
		w.writeTextElement("Name",
				   t->name.isEmpty() ? QStringLiteral("Script%1").arg(report.scripts + 1) : t->name);
		w.writeEndElement();
		report.scripts++;
	}
	w.writeEndElement();
	w.writeEndElement();
	if (!skipped.isEmpty())
		report.left
			<< QStringLiteral(
				   "Triggers vMix has no event for (timers, Preview, Tallyfox events, manual triggers "
				   "with conditions): %1.")
				   .arg(skipped.join(", "));
}

QByteArray Writer::preset()
{
	const QFileInfo fi(m_path);
	m_titlesDir = fi.absoluteDir().filePath(fi.completeBaseName() + " titles");
	QByteArray out;
	QXmlStreamWriter w(&out);
	w.setAutoFormatting(true);
	w.setAutoFormattingIndent(2);
	w.writeStartElement("XML");
	w.writeTextElement("Version", "9");
	for (int i = 0; i < ENGINE->inputCount(); i++)
		input(w, ENGINE->inputAt(i));
	w.writeEmptyElement("State");
	w.writeAttribute("Main", QString::number(std::max(0, ENGINE->indexOf(ENGINE->programKey()))));
	w.writeAttribute("Preview", QString::number(std::max(0, ENGINE->indexOf(ENGINE->previewKey()))));
	overlays(w);
	shortcuts(w);
	audio(w);
	scripts(w);
	obs_video_info ovi{};
	obs_get_video_info(&ovi);
	w.writeEmptyElement("OutputFormat");
	w.writeAttribute("OutputSize", QStringLiteral("%1x%2").arg(ovi.base_width).arg(ovi.base_height));
	w.writeAttribute("OutputFrameRate",
			 QString::number(ovi.fps_num ? (qint64)std::llround(1e7 * ovi.fps_den / ovi.fps_num) : 400000));
	w.writeAttribute("OutputFrameRateInterlaced", "False");
	w.writeEndElement();
	return out;
}

/* what Tallyfox has that a vMix preset can't hold, said once each */
void tallyfoxOnly(Report &r)
{
	if (ENGINE->overlayChannelCount() > kMaxOverlayChannels)
		r.left << "Overlay channels past 8.";
	if (DATASOURCES->count() > 0)
		r.left << "Data sources: add them again in vMix's Data Sources Manager.";
	r.left << "Outputs, recording and MultiCorder settings, audio tools (EQ, compressor, gate), ducking and the "
		  "jingle pad stay in Tallyfox.";
}

void showReport(QWidget *parent, const QString &path, bool bundle, const Report &r, const QString &titlesDir)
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
	add(r.titles, "title (as a GT title)", "titles (as GT titles)");
	add(r.layers, "layer", "layers");
	add(r.triggers, "trigger", "triggers");
	add(r.scripts, "manual trigger (as a vMix script)", "manual triggers (as vMix scripts)");
	add(r.shortcuts, "keyboard shortcut", "keyboard shortcuts");
	add(r.files, "media file", "media files");
	QString html = QStringLiteral("<p>%1</p>").arg(esc("Written: " + came.join(", ") + "."));
	if (!r.look.isEmpty()) {
		html += "<h4>Worth a look in vMix</h4><ul>";
		for (const QString &s : r.look)
			html += "<li>" + esc(s) + "</li>";
		html += "</ul>";
	}
	if (!r.left.isEmpty()) {
		html += "<h4>Not in the vMix file</h4><ul>";
		for (const QString &s : r.left)
			html += "<li>" + esc(s) + "</li>";
		html += "</ul>";
	}
	if (!bundle)
		html += esc(
			QStringLiteral("The preset points at the media where it is on this computer. To move the show "
				       "to another computer, export a bundle (.vmixZip) instead."));
	if (!bundle && r.titles > 0)
		html += "<p>" +
			esc("The titles are in " + QDir::toNativeSeparators(titlesDir) + ", beside the preset.") +
			"</p>";
	html += "<p>" + esc("Your Tallyfox project is unchanged: keep saving it as your main copy.") + "</p>";

	obs_log(LOG_INFO,
		"vMix export to %s: %d inputs, %d titles, %d layers, %d triggers, %d scripts, %d shortcuts, %d files",
		path.toUtf8().constData(), r.inputs, r.titles, r.layers, r.triggers, r.scripts, r.shortcuts, r.files);
	for (const QString &s : r.look + r.left)
		obs_log(LOG_INFO, "  vMix export: %s", s.toUtf8().constData());

	/* not modal and deleted on close: a stack dialog would be freed twice if Tallyfox quits
	   while it is still open */
	auto *dlg = new QDialog(parent);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	QObject::connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater); /* Escape too */
	dlg->setProperty("tallyfox", true);
	dlg->setWindowTitle(QStringLiteral("Exported %1").arg(QFileInfo(path).fileName()));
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
	dlg->resize(620, r.look.size() + r.left.size() > 4 ? 520 : 360);
	dlg->show();
	dlg->raise();
}

bool writeBundle(QWidget *parent, const QString &path, const QByteArray &preset, QVector<Media> &media, QString &err)
{
	/* each file once, as "{input key}.{file name}" like vMix's own bundles */
	QStringList parts{"preset.xml", "mappings.xml"};
	QSet<QString> used;
	QString maps = "<mappings>";
	QVector<QString> names;
	quint64 total = 0;
	for (const Media &m : media) {
		QString file = m.path.section('\\', -1).section('/', -1);
		QString name = QStringLiteral("{%1}.%2").arg(
			m.inputKey.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : m.inputKey, file);
		for (int n = 2; used.contains(name.toLower()); n++)
			name = QStringLiteral("{%1}.%2").arg(QUuid::createUuid().toString(QUuid::WithoutBraces), file);
		used.insert(name.toLower());
		names << name;
		parts << partName(name);
		/* vMix's mappings name the file with its name part URL-encoded */
		const QString mapped =
			name.left(name.indexOf("}.") + 2) + QString::fromLatin1(QUrl::toPercentEncoding(file));
		maps += QStringLiteral("<mapping originalFilename=\"%1\" newFilename=\"%2\" />")
				.arg(xmlEscape(m.path), xmlEscape(mapped));
		total += m.source.isEmpty() ? (quint64)m.data.size() : (quint64)QFileInfo(m.source).size();
	}
	maps += "</mappings>";

	const QString tmp = path + ".part";
	ZipWriter zip;
	if (!zip.open(tmp)) {
		err = zip.error();
		return false;
	}
	QProgressDialog prog(QStringLiteral("Writing %1…").arg(QFileInfo(path).fileName()), "Cancel", 0, 1000, parent);
	prog.setWindowModality(Qt::WindowModal);
	prog.setMinimumDuration(300);
	quint64 before = 0;
	auto tick = [&](qint64 done) {
		prog.setValue(total ? int((before + (quint64)done) * 1000.0 / total) : 0);
		return !prog.wasCanceled();
	};
	bool ok = zip.addData("[Content_Types].xml", contentTypes(parts)) && zip.addData("preset.xml", preset) &&
		  zip.addData("mappings.xml", maps.toUtf8());
	for (int i = 0; ok && i < media.size(); i++) {
		const QString entry = partName(names[i]);
		if (media[i].source.isEmpty()) {
			ok = zip.addData(entry, media[i].data);
			before += (quint64)media[i].data.size();
		} else {
			ok = zip.addFile(entry, media[i].source, tick);
			before += (quint64)QFileInfo(media[i].source).size();
		}
	}
	ok = ok && zip.finish();
	prog.close();
	if (!ok) {
		err = zip.error();
		zip.abort();
		return false;
	}
	QFile::remove(path);
	if (!QFile::rename(tmp, path)) {
		err = QStringLiteral("It was written to %1 but couldn't be renamed.").arg(QDir::toNativeSeparators(tmp));
		return false;
	}
	return true;
}

} // namespace

void exportProject(QWidget *parent)
{
	if (!ENGINE->isInitialized() || ENGINE->inputCount() == 0) {
		QMessageBox::information(parent, "Tallyfox Studio", "There are no inputs to export yet.");
		return;
	}
	const QString preset = QStringLiteral("vMix preset (*.vmix)"),
		      bundleFilter = QStringLiteral("vMix bundle with all media (*.vmixZip)");
	QString filter = preset;
	const QString start = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
				      .filePath(Projects::currentName() + ".vmix");
	QString path =
		QFileDialog::getSaveFileName(parent, "Export to vMix", start, preset + ";;" + bundleFilter, &filter);
	if (path.isEmpty())
		return;
	bool bundle = path.endsWith(".vmixZip", Qt::CaseInsensitive) ||
		      (filter == bundleFilter && !path.endsWith(".vmix", Qt::CaseInsensitive));
	if (bundle && !path.endsWith(".vmixZip", Qt::CaseInsensitive))
		path += ".vmixZip";
	else if (!bundle && !path.endsWith(".vmix", Qt::CaseInsensitive))
		path += ".vmix";

	QApplication::setOverrideCursor(Qt::WaitCursor);
	Writer w(path, bundle);
	const QByteArray xml = w.preset();
	tallyfoxOnly(w.report);
	QApplication::restoreOverrideCursor();

	QString err;
	bool ok;
	if (bundle) {
		ok = writeBundle(parent, path, xml, w.media, err);
		w.report.files = ok ? (int)w.media.size() : 0;
	} else {
		QFile f(path + ".part");
		ok = f.open(QIODevice::WriteOnly) && f.write(xml) == xml.size() && f.flush();
		f.close();
		if (ok) {
			QFile::remove(path);
			ok = QFile::rename(path + ".part", path);
		}
		if (!ok) {
			err = f.errorString();
			QFile::remove(path + ".part");
		}
	}
	if (!ok) {
		if (err != QLatin1String("Cancelled"))
			QMessageBox::warning(parent, "Tallyfox Studio",
					     QStringLiteral("The vMix file wasn't written.\n\n%1").arg(err));
		return;
	}
	const QFileInfo fi(path);
	showReport(parent, path, bundle, w.report, fi.absoluteDir().filePath(fi.completeBaseName() + " titles"));
}

} // namespace VmixExport
