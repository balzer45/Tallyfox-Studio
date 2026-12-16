/*
 * Tallyfox Studio - title designs: model, presets, drawing
 */
#include "title-doc.hpp"
#include "production-clock.hpp"

#include <QDateTime>
#include <QFont>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <cmath>

/* ------------------------------------------------------------------ JSON */

static QString typeName(TitleElement::Type t)
{
	switch (t) {
	case TitleElement::Type::Box: return QStringLiteral("box");
	case TitleElement::Type::Image: return QStringLiteral("image");
	case TitleElement::Type::Clock: return QStringLiteral("clock");
	case TitleElement::Type::Countdown: return QStringLiteral("countdown");
	case TitleElement::Type::Production: return QStringLiteral("production");
	default: return QStringLiteral("text");
	}
}

static TitleElement::Type typeFrom(const QString &s)
{
	if (s == "box")
		return TitleElement::Type::Box;
	if (s == "image")
		return TitleElement::Type::Image;
	if (s == "clock")
		return TitleElement::Type::Clock;
	if (s == "countdown")
		return TitleElement::Type::Countdown;
	if (s == "production")
		return TitleElement::Type::Production;
	return TitleElement::Type::Text;
}

static QString col(const QColor &c)
{
	return c.name(QColor::HexArgb);
}

QString TitleDoc::toJson() const
{
	QJsonArray arr;
	for (const auto &e : elements) {
		QJsonObject o;
		o["type"] = typeName(e.type);
		o["name"] = e.name;
		o["x"] = e.rect.x();
		o["y"] = e.rect.y();
		o["w"] = e.rect.width();
		o["h"] = e.rect.height();
		o["visible"] = e.visible;
		o["opacity"] = e.opacity;
		o["text"] = e.text;
		o["font"] = e.font;
		o["size"] = e.size;
		o["bold"] = e.bold;
		o["italic"] = e.italic;
		o["color"] = col(e.color);
		o["align"] = e.align;
		o["valign"] = e.valign;
		o["shrink"] = e.shrink;
		o["outline"] = col(e.outline);
		o["outlineWidth"] = e.outlineWidth;
		o["shadow"] = e.shadow;
		o["scroll"] = e.scrollSpeed;
		o["fill"] = col(e.fill);
		o["radius"] = e.radius;
		o["padding"] = e.padding;
		o["image"] = e.image;
		o["countdown"] = e.countdownSec;
		if (e.type == TitleElement::Type::Production) {
			o["item"] = e.item;
			o["phaseColors"] = e.phaseColors;
		}
		o["in"] = e.animIn;
		o["out"] = e.animOut;
		o["animMs"] = e.animMs;
		o["delayMs"] = e.delayMs;
		arr.append(o);
	}
	QJsonObject root;
	root["width"] = width;
	root["height"] = height;
	root["elements"] = arr;
	return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

TitleDoc TitleDoc::fromJson(const QString &json)
{
	TitleDoc d;
	const QJsonObject root = QJsonDocument::fromJson(json.toUtf8()).object();
	d.width = std::max(16, root["width"].toInt(1920));
	d.height = std::max(16, root["height"].toInt(1080));
	const QJsonArray els = root["elements"].toArray();
	for (const QJsonValue v : els) {
		const QJsonObject o = v.toObject();
		TitleElement e;
		e.type = typeFrom(o["type"].toString());
		e.name = o["name"].toString();
		e.rect = QRectF(o["x"].toDouble(), o["y"].toDouble(), o["w"].toDouble(100), o["h"].toDouble(50));
		e.visible = o["visible"].toBool(true);
		e.opacity = o["opacity"].toDouble(1.0);
		e.text = o["text"].toString();
		e.font = o["font"].toString(QStringLiteral("Arial"));
		e.size = o["size"].toInt(64);
		e.bold = o["bold"].toBool();
		e.italic = o["italic"].toBool();
		e.color = QColor(o["color"].toString(QStringLiteral("#ffffffff")));
		e.align = o["align"].toInt(0);
		e.valign = o["valign"].toInt(1);
		e.shrink = o["shrink"].toBool(true);
		e.outline = QColor(o["outline"].toString(QStringLiteral("#ff000000")));
		e.outlineWidth = o["outlineWidth"].toInt(0);
		e.shadow = o["shadow"].toBool();
		e.scrollSpeed = o["scroll"].toDouble(0);
		e.fill = QColor(o["fill"].toString(QStringLiteral("#00000000")));
		e.radius = o["radius"].toInt(0);
		e.padding = o["padding"].toInt(0);
		e.image = o["image"].toString();
		e.countdownSec = o["countdown"].toInt(60);
		e.item = o["item"].toString(QStringLiteral("time"));
		e.phaseColors = o["phaseColors"].toBool(true);
		e.animIn = o["in"].toString(QStringLiteral("fade"));
		e.animOut = o["out"].toString(QStringLiteral("fade"));
		e.animMs = o["animMs"].toInt(400);
		e.delayMs = o["delayMs"].toInt(0);
		d.elements.push_back(e);
	}
	return d;
}

/* ---------------------------------------------------------------- fields */

QStringList TitleDoc::fieldNames() const
{
	QStringList out;
	for (const auto &e : elements)
		if (e.isField())
			out << e.name + (e.type == TitleElement::Type::Image ? ".Source" : ".Text");
	return out;
}

int TitleDoc::findField(const QString &selectedName, const QString &selectedIndex) const
{
	if (!selectedName.isEmpty()) {
		QString n = selectedName;
		/* "Headline.Text" / "Logo.Source" (vMix) or the bare name */
		for (int pass = 0; pass < 2; pass++) {
			for (int i = 0; i < (int)elements.size(); i++)
				if (elements[i].name.compare(n, Qt::CaseInsensitive) == 0)
					return i;
			const qsizetype dot = n.lastIndexOf('.');
			if (dot <= 0)
				break;
			n = n.left(dot);
		}
		return -1;
	}
	if (!selectedIndex.isEmpty()) {
		bool ok = false;
		const int want = selectedIndex.toInt(&ok);
		if (!ok)
			return -1;
		int idx = 0;
		for (int i = 0; i < (int)elements.size(); i++)
			if (elements[i].isField() && idx++ == want)
				return i;
		return -1;
	}
	/* no name or index: the first text field, like vMix */
	for (int i = 0; i < (int)elements.size(); i++)
		if (elements[i].type == TitleElement::Type::Text)
			return i;
	return -1;
}

/* --------------------------------------------------------------- presets */

QStringList TitleDoc::presetNames()
{
	return {"Lower third", "Lower third (one line)", "Full-screen title", "Scoreboard", "Ticker", "Clock",
		"Countdown", "Production clock", "Production clock (corner)", "Blank"};
}

static TitleElement box(const QString &name, QRectF r, QColor fill, int radius = 0)
{
	TitleElement e;
	e.type = TitleElement::Type::Box;
	e.name = name;
	e.rect = r;
	e.fill = fill;
	e.radius = radius;
	return e;
}

static TitleElement text(const QString &name, QRectF r, const QString &t, int size, bool bold = false,
			 int align = 0)
{
	TitleElement e;
	e.type = TitleElement::Type::Text;
	e.name = name;
	e.rect = r;
	e.text = t;
	e.size = size;
	e.bold = bold;
	e.align = align;
	return e;
}

TitleDoc TitleDoc::preset(const QString &name, int w, int h)
{
	TitleDoc d;
	d.width = w;
	d.height = h;
	const double sx = w / 1920.0, sy = h / 1080.0, s = std::min(sx, sy);
	auto R = [&](double x, double y, double ww, double hh) { return QRectF(x * sx, y * sy, ww * sx, hh * sy); };
	auto S = [&](int px) { return std::max(8, (int)std::lround(px * s)); };

	if (name == "Lower third" || name == "Lower third (one line)") {
		const bool two = name == "Lower third";
		auto bar = box("Bar", R(110, two ? 800 : 850, 900, two ? 160 : 100), QColor(15, 20, 30, 225), S(6));
		bar.animIn = "wipe-right";
		bar.animOut = "wipe-left";
		auto accent = box("Accent", R(110, two ? 800 : 850, 12, two ? 160 : 100), QColor(255, 140, 0));
		accent.animIn = accent.animOut = "fade";
		auto head = text("Headline", R(150, two ? 812 : 858, 840, 84), "Name Surname", S(60), true);
		head.animIn = "slide-left";
		head.delayMs = 150;
		d.elements = {bar, accent, head};
		if (two) {
			auto desc = text("Description", R(150, 892, 840, 56), "Title or description", S(38));
			desc.color = QColor(210, 215, 225);
			desc.animIn = "slide-left";
			desc.delayMs = 250;
			d.elements.push_back(desc);
		}
	} else if (name == "Full-screen title") {
		auto bg = box("Background", R(0, 0, 1920, 1080), QColor(10, 12, 20, 235));
		auto t = text("Title", R(160, 380, 1600, 180), "Big Title", S(130), true, 1);
		t.animIn = "zoom";
		t.delayMs = 150;
		auto sub = text("Subtitle", R(160, 570, 1600, 90), "Subtitle text", S(56), false, 1);
		sub.color = QColor(200, 205, 215);
		sub.animIn = "slide-up";
		sub.delayMs = 300;
		d.elements = {bg, t, sub};
	} else if (name == "Scoreboard") {
		auto bg = box("Board", R(60, 50, 850, 90), QColor(15, 20, 30, 230), S(8));
		auto t1 = text("Team1", R(80, 55, 230, 80), "HOME", S(44), true);
		auto s1 = text("Score1", R(310, 55, 80, 80), "0", S(54), true, 1);
		s1.fill = QColor(255, 140, 0);
		s1.radius = S(6);
		auto s2 = text("Score2", R(400, 55, 80, 80), "0", S(54), true, 1);
		s2.fill = QColor(255, 140, 0);
		s2.radius = S(6);
		auto t2 = text("Team2", R(490, 55, 190, 80), "AWAY", S(44), true, 2);
		TitleElement clk;
		clk.type = TitleElement::Type::Countdown;
		clk.name = "Clock";
		clk.rect = R(690, 55, 120, 80);
		clk.text = "mm:ss";
		clk.size = S(40);
		clk.align = 1;
		clk.countdownSec = 20 * 60;
		auto per = text("Period", R(815, 55, 85, 80), "1st", S(34), true, 1);
		per.color = QColor(255, 200, 120);
		d.elements = {bg, t1, s1, s2, t2, clk, per};
	} else if (name == "Ticker") {
		auto bg = box("Band", R(0, 1000, 1920, 80), QColor(15, 20, 30, 235));
		bg.animIn = "slide-up";
		bg.animOut = "slide-down";
		auto tk = text("Ticker", R(0, 1000, 1920, 80), "Breaking news goes here  •  Another headline  •  ",
			       S(44));
		tk.scrollSpeed = 160 * sx;
		tk.shrink = false;
		tk.animIn = "fade";
		d.elements = {bg, tk};
	} else if (name == "Clock") {
		TitleElement c;
		c.type = TitleElement::Type::Clock;
		c.name = "Clock";
		c.rect = R(1560, 40, 320, 90);
		c.text = "hh:mm:ss";
		c.size = S(56);
		c.bold = true;
		c.align = 1;
		c.fill = QColor(15, 20, 30, 220);
		c.radius = S(8);
		d.elements = {c};
	} else if (name == "Production clock") {
		/* a full-screen clock for a monitor: time of day, then show, target and segment */
		auto prod = [&](const QString &n, const QString &item, QRectF r, int size, bool bold) {
			TitleElement c;
			c.type = TitleElement::Type::Production;
			c.name = n;
			c.item = item;
			c.rect = r;
			c.size = size;
			c.bold = bold;
			c.align = 1;
			c.font = QStringLiteral("Arial");
			return c;
		};
		auto label = [&](const QString &n, QRectF r, const QString &t) {
			auto l = text(n, r, t, S(52), true, 1);
			l.color = QColor(150, 158, 170);
			return l;
		};
		auto bg = box("Background", R(0, 0, 1920, 1080), QColor(8, 10, 16));
		bg.animIn = bg.animOut = "none";
		auto tod = prod("Time", "time", R(60, 90, 1800, 360), S(300), true);
		auto l1 = label("ShowLabel", R(40, 560, 600, 70), "SHOW");
		auto v1 = prod("Show", "show", R(40, 630, 600, 180), S(130), true);
		auto l2 = prod("TargetName", "targetName", R(660, 560, 600, 70), S(52), true);
		l2.color = QColor(150, 158, 170);
		auto v2 = prod("Target", "target", R(660, 630, 600, 180), S(130), true);
		auto l3 = label("SegmentLabel", R(1280, 560, 600, 70), "SEGMENT");
		auto v3 = prod("Segment", "segment", R(1280, 630, 600, 180), S(130), true);
		auto n3 = prod("SegmentName", "segmentName", R(1280, 810, 600, 70), S(48), false);
		n3.color = QColor(200, 205, 215);
		d.elements = {bg, tod, l1, v1, l2, v2, l3, v3, n3};
		for (auto &e : d.elements)
			e.animIn = e.animOut = "none";
	} else if (name == "Production clock (corner)") {
		auto bg = box("Board", R(1440, 40, 440, 150), QColor(15, 20, 30, 230), S(8));
		TitleElement t;
		t.type = TitleElement::Type::Production;
		t.name = "Time";
		t.item = "time";
		t.rect = R(1450, 45, 420, 80);
		t.size = S(60);
		t.bold = true;
		t.align = 1;
		TitleElement sg = t;
		sg.name = "Segment";
		sg.item = "segment";
		sg.rect = R(1450, 120, 420, 60);
		sg.size = S(44);
		d.elements = {bg, t, sg};
	} else if (name == "Countdown") {
		TitleElement c;
		c.type = TitleElement::Type::Countdown;
		c.name = "Countdown";
		c.rect = R(560, 390, 800, 300);
		c.text = "mm:ss";
		c.size = S(220);
		c.bold = true;
		c.align = 1;
		c.countdownSec = 5 * 60;
		c.outlineWidth = S(4);
		d.elements = {c};
	}
	return d;
}

/* ------------------------------------------------------------ animations */

QStringList titleAnimIds()
{
	return {"none", "fade", "slide-left", "slide-right", "slide-up", "slide-down", "wipe-right", "wipe-left", "zoom"};
}

const char *titleAnimName(const QString &id)
{
	if (id == "none")
		return "Cut (no animation)";
	if (id == "fade")
		return "Fade";
	if (id == "slide-left")
		return "Slide from the left";
	if (id == "slide-right")
		return "Slide from the right";
	if (id == "slide-up")
		return "Slide up from below";
	if (id == "slide-down")
		return "Slide down from above";
	if (id == "wipe-right")
		return "Wipe left to right";
	if (id == "wipe-left")
		return "Wipe right to left";
	if (id == "zoom")
		return "Zoom";
	return "Fade";
}

/* --------------------------------------------------------------- drawing */

QString TitleRender::formatCountdown(qint64 ms, const QString &fmt)
{
	if (ms < 0)
		ms = 0;
	const qint64 secs = (ms + 999) / 1000; /* 0.4 s left still shows 0:01 */
	const qint64 h = secs / 3600, m = (secs / 60) % 60, sec = secs % 60;
	auto two = [](qint64 v) { return QString::number(v).rightJustified(2, '0'); };
	if (fmt.contains("hh"))
		return two(h) + ":" + two(m) + ":" + two(sec);
	if (fmt.contains("mm"))
		return two(secs / 60) + ":" + two(sec);
	if (fmt.contains("ss"))
		return QString::number(secs);
	return two(secs / 60) + ":" + two(sec);
}

QString TitleRender::textNow(const TitleElement &e, qint64 countdownRemainMs, QColor *color)
{
	if (color)
		*color = e.color;
	switch (e.type) {
	case TitleElement::Type::Production: {
		ProductionClock::Phase ph = ProductionClock::Phase::Normal;
		const QString t = PRODCLOCK->text(e.item, e.text, &ph);
		if (color && e.phaseColors && ph != ProductionClock::Phase::Normal)
			*color = ph == ProductionClock::Phase::Over ? QColor(255, 59, 48) : QColor(255, 176, 32);
		return t;
	}
	case TitleElement::Type::Clock:
		return QDateTime::currentDateTime().toString(e.text.isEmpty() ? QStringLiteral("hh:mm:ss") : e.text);
	case TitleElement::Type::Countdown:
		return formatCountdown(countdownRemainMs, e.text);
	default:
		return e.text;
	}
}

static int alignFlags(const TitleElement &e)
{
	int f = e.align == 1 ? Qt::AlignHCenter : e.align == 2 ? Qt::AlignRight : Qt::AlignLeft;
	f |= e.valign == 0 ? Qt::AlignTop : e.valign == 2 ? Qt::AlignBottom : Qt::AlignVCenter;
	return f;
}

static void drawStyledText(QPainter &p, const TitleElement &e, const QRectF &r, int flags, const QString &t)
{
	const QFont f = p.font();
	if (e.shadow) {
		const double off = std::max(2.0, f.pixelSize() * 0.06);
		p.setPen(QColor(0, 0, 0, 170));
		p.drawText(r.translated(off, off), flags, t);
	}
	if (e.outlineWidth > 0) {
		p.setPen(e.outline);
		const int steps = 16;
		for (int i = 0; i < steps; i++) {
			const double a = 2 * M_PI * i / steps;
			p.drawText(r.translated(std::cos(a) * e.outlineWidth, std::sin(a) * e.outlineWidth), flags, t);
		}
	}
	p.setPen(e.color);
	p.drawText(r, flags, t);
}

QImage TitleRender::element(const TitleElement &e, const QString &t)
{
	const int w = std::max(1, (int)std::lround(e.rect.width()));
	const int h = std::max(1, (int)std::lround(e.rect.height()));

	if (e.type == TitleElement::Type::Image) {
		QImage img(w, h, QImage::Format_RGBA8888);
		img.fill(Qt::transparent);
		QImage src(e.image);
		if (!src.isNull()) {
			QPainter p(&img);
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			QImage sc = src.scaled(w, h, Qt::KeepAspectRatio, Qt::SmoothTransformation);
			p.drawImage((w - sc.width()) / 2, (h - sc.height()) / 2, sc);
		}
		return img;
	}

	QFont font(e.font);
	font.setPixelSize(std::max(4, e.size));
	font.setBold(e.bold);
	font.setItalic(e.italic);

	const bool textual = e.isTextual();
	const bool scrolling = textual && e.scrollSpeed > 0;
	const double pad = e.padding + e.outlineWidth;
	int imgW = w;
	QString line = t;
	if (scrolling) {
		line.replace('\n', ' ');
		imgW = std::max(1, (int)std::ceil(QFontMetricsF(font).horizontalAdvance(line) + 2 * pad + 4));
	}

	QImage img(imgW, h, QImage::Format_RGBA8888);
	img.fill(Qt::transparent);
	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);

	/* background / box */
	if (e.fill.alpha() > 0 && !scrolling) {
		QPainterPath path;
		path.addRoundedRect(QRectF(0, 0, w, h), e.radius, e.radius);
		p.fillPath(path, e.fill);
		if (e.type == TitleElement::Type::Box && e.outlineWidth > 0) {
			p.setPen(QPen(e.outline, e.outlineWidth));
			p.drawPath(path);
		}
	} else if (e.type == TitleElement::Type::Box && e.outlineWidth > 0) {
		QPainterPath path;
		const double o = e.outlineWidth / 2.0;
		path.addRoundedRect(QRectF(o, o, w - 2 * o, h - 2 * o), e.radius, e.radius);
		p.setPen(QPen(e.outline, e.outlineWidth));
		p.drawPath(path);
	}
	if (!textual || t.isEmpty())
		return img;

	const QRectF area(pad, pad, std::max(1.0, imgW - 2 * pad), std::max(1.0, h - 2 * pad));
	int flags = alignFlags(e);
	if (scrolling) {
		flags = Qt::AlignLeft | (flags & Qt::AlignVertical_Mask);
	} else {
		flags |= Qt::TextWordWrap;
		if (e.shrink) {
			/* smaller until it fits the box */
			int px = font.pixelSize();
			while (px > 6) {
				QFontMetricsF fm(font);
				QRectF need = fm.boundingRect(area, flags, line);
				if (need.width() <= area.width() + 0.5 && need.height() <= area.height() + 0.5)
					break;
				px = std::max(6, (int)(px * 0.93));
				font.setPixelSize(px);
			}
		}
	}
	p.setFont(font);
	drawStyledText(p, e, area, flags, line);
	return img;
}

QImage TitleRender::composite(const TitleDoc &doc, double scale)
{
	QImage img(std::max(1, (int)(doc.width * scale)), std::max(1, (int)(doc.height * scale)),
		   QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::transparent);
	QPainter p(&img);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	for (const auto &e : doc.elements) {
		if (!e.visible)
			continue;
		QColor c;
		const QString t = textNow(e, (qint64)e.countdownSec * 1000, &c);
		QImage el;
		if (c != e.color) {
			TitleElement x = e;
			x.color = c;
			el = element(x, t);
		} else {
			el = element(e, t);
		}
		if (scale != 1.0) /* area-averaged, so small text stays readable */
			el = el.scaled(std::max(1, (int)std::lround(el.width() * scale)),
				       std::max(1, (int)std::lround(el.height() * scale)), Qt::IgnoreAspectRatio,
				       Qt::SmoothTransformation);
		const QRectF r(e.rect.x() * scale, e.rect.y() * scale, e.rect.width() * scale, e.rect.height() * scale);
		p.save();
		p.setOpacity(e.opacity);
		p.setClipRect(r);
		p.drawImage(r.topLeft(), el); /* tickers show their start */
		p.restore();
	}
	return img;
}
