/*
 * Tallyfox Studio - title designs (Title Studio): the document model and
 * how each element is drawn. Shared by the title source and its editor.
 */
#pragma once

#include <QColor>
#include <QImage>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <vector>

struct TitleElement {
	enum class Type { Text, Box, Image, Clock, Countdown, Production };
	Type type = Type::Text;
	QString name;        /* field name ("Headline"); API uses Name or Name.Text / Name.Source */
	QRectF rect;         /* pixels on the title canvas */
	bool visible = true;
	bool locked = false; /* Title Studio: not picked or moved on the canvas */
	double opacity = 1.0;

	/* text, clock, countdown */
	QString text;        /* text; clock: format (hh:mm:ss, h:mm AP, dddd…) */
	QString font = QStringLiteral("Arial");
	int size = 64;       /* pixels */
	bool bold = false, italic = false;
	QColor color = Qt::white;
	int align = 0;       /* 0 left, 1 centre, 2 right */
	int valign = 1;      /* 0 top, 1 middle, 2 bottom */
	bool shrink = true;  /* make the text smaller until it fits */
	QColor outline = QColor(0, 0, 0);
	int outlineWidth = 0;
	bool shadow = false;
	double scrollSpeed = 0; /* ticker: pixels per second, 0 = still */

	/* box (and the background of text elements) */
	QColor fill = QColor(0, 0, 0, 0);
	int radius = 0;
	int padding = 0;

	/* image */
	QString image;

	/* countdown: length in seconds, and what it shows (mm:ss, hh:mm:ss) */
	int countdownSec = 60;
	bool countUp = false; /* counts up from 0 to its length (a race clock), then stays there */

	/* production clock: what it shows (time, show, target, targetName, segment, segmentName;
	 * see ProductionClock::itemIds) and whether it turns amber / red near and past zero */
	QString item = QStringLiteral("time");
	bool phaseColors = true;

	/* animation */
	QString animIn = QStringLiteral("fade");  /* none fade slide-left slide-right slide-up slide-down wipe-right wipe-left zoom */
	QString animOut = QStringLiteral("fade");
	int animMs = 400;
	int delayMs = 0;

	bool isField() const { return type != Type::Box; } /* text, image, clock, countdown */
	bool isTextual() const
	{
		return type == Type::Text || type == Type::Clock || type == Type::Countdown || type == Type::Production;
	}
	bool isLive() const { return type == Type::Clock || type == Type::Countdown || type == Type::Production; }
};

struct TitleDoc {
	int width = 1920, height = 1080;
	std::vector<TitleElement> elements;

	QString toJson() const;
	static TitleDoc fromJson(const QString &json);

	/* field lookup as vMix names them: "Headline", "Headline.Text", "Logo.Source", or by index */
	int findField(const QString &selectedName, const QString &selectedIndex) const;
	QStringList fieldNames() const; /* "Headline.Text", "Logo.Source", … in index order */

	static TitleDoc preset(const QString &name, int w, int h);
	static QStringList presetNames();
};

namespace TitleRender {
/* draw one element into its own image (element-local coordinates). Text that
 * scrolls is drawn at its natural width, wider than the element. */
QImage element(const TitleElement &e, const QString &text);
/* the text an element shows right now (clock time, countdown remaining, production clock);
 * color (optional) gets the colour to draw it in (amber / red near and past zero) */
QString textNow(const TitleElement &e, qint64 countdownRemainMs, QColor *color = nullptr);
QString formatCountdown(qint64 ms, const QString &fmt);
/* the whole title as it looks when fully in, for the editor */
QImage composite(const TitleDoc &doc, double scale);
}

const char *titleAnimName(const QString &id);
QStringList titleAnimIds();
