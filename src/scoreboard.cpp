/*
 * Tallyfox Studio - scoreboards
 */
#include "scoreboard.hpp"
#include "engine.hpp"
#include "title-source.hpp"

#include <obs.hpp>
#include <QRegularExpression>

#include <algorithm>
#include <functional>

namespace Scoreboard {

static int field(const TitleDoc &d, const char *name)
{
	return d.findField(QString::fromLatin1(name), QString());
}

bool isScoreboard(const Input *in)
{
	if (!in || !in->source || !TitleSource::isTitle(in->source))
		return false;
	const TitleDoc d = TitleSource::doc(in->source);
	return field(d, "Score1") >= 0 && field(d, "Score2") >= 0;
}

Input *first()
{
	for (int i = 0; i < ENGINE->inputCount(); i++)
		if (isScoreboard(ENGINE->inputAt(i)))
			return ENGINE->inputAt(i);
	return nullptr;
}

State state(const Input *in)
{
	State s;
	if (!isScoreboard(in))
		return s;
	const TitleDoc d = TitleSource::doc(in->source);
	auto txt = [&](const char *n) {
		const int i = field(d, n);
		return i >= 0 ? d.elements[(size_t)i].text : QString();
	};
	s.team1 = txt("Team1");
	s.team2 = txt("Team2");
	s.score1 = txt("Score1").toInt();
	s.score2 = txt("Score2").toInt();
	const int p = field(d, "Period");
	s.hasPeriod = p >= 0;
	s.period = txt("Period");
	int c = field(d, "Clock");
	if (c < 0 || d.elements[(size_t)c].type != TitleElement::Type::Countdown) {
		c = -1;
		for (int i = 0; i < (int)d.elements.size() && c < 0; i++)
			if (d.elements[(size_t)i].type == TitleElement::Type::Countdown)
				c = i;
	}
	s.hasClock = c >= 0;
	if (c >= 0) {
		s.clock = TitleSource::textNow(in->source, c);
		s.clockRunning = TitleSource::countdownRunning(in->source, c);
	}
	return s;
}

static bool edit(Input *in, const std::function<bool(TitleDoc &)> &fn)
{
	if (!isScoreboard(in))
		return false;
	TitleDoc d = TitleSource::doc(in->source);
	if (!fn(d))
		return false;
	TitleSource::setDoc(in->source, d);
	emit ENGINE->inputUpdated(in->key);
	return true;
}

bool setScore(Input *in, int team, int score)
{
	if (team != 1 && team != 2)
		return false;
	return edit(in, [&](TitleDoc &d) {
		const int i = field(d, team == 1 ? "Score1" : "Score2");
		d.elements[(size_t)i].text = QString::number(std::clamp(score, 0, 9999));
		return true;
	});
}

bool addScore(Input *in, int team, int delta)
{
	if (team != 1 && team != 2)
		return false;
	const State s = state(in);
	return setScore(in, team, (team == 1 ? s.score1 : s.score2) + delta);
}

bool setTeam(Input *in, int team, const QString &name)
{
	return edit(in, [&](TitleDoc &d) {
		const int i = field(d, team == 1 ? "Team1" : "Team2");
		if (i < 0)
			return false;
		d.elements[(size_t)i].text = name;
		return true;
	});
}

bool setPeriod(Input *in, const QString &text)
{
	return edit(in, [&](TitleDoc &d) {
		const int i = field(d, "Period");
		if (i < 0)
			return false;
		d.elements[(size_t)i].text = text;
		return true;
	});
}

static QString ordinal(int n)
{
	const int t = n % 100;
	const char *suf = (t >= 11 && t <= 13) ? "th"
			  : n % 10 == 1        ? "st"
			  : n % 10 == 2        ? "nd"
			  : n % 10 == 3        ? "rd"
					       : "th";
	return QString::number(n) + QString::fromLatin1(suf);
}

/* the number in a period text, moved by delta: "1st" -> "2nd", "Q1" -> "Q2", "Half 1" -> "Half 2" */
static QString movePeriod(const QString &p, int delta)
{
	static const QRegularExpression re(QStringLiteral("(\\d+)(st|nd|rd|th)?"),
					   QRegularExpression::CaseInsensitiveOption);
	const QRegularExpressionMatch m = re.match(p);
	if (!m.hasMatch())
		return delta > 0 ? ordinal(1 + delta) : ordinal(1);
	const int n = std::max(1, m.captured(1).toInt() + delta);
	const QString num = m.captured(2).isEmpty() ? QString::number(n) : ordinal(n);
	return p.left(m.capturedStart()) + num + p.mid(m.capturedEnd());
}

bool nextPeriod(Input *in, int delta)
{
	const State s = state(in);
	if (!s.hasPeriod)
		return false;
	return setPeriod(in, movePeriod(s.period, delta));
}

bool reset(Input *in)
{
	if (!isScoreboard(in))
		return false;
	edit(in, [](TitleDoc &d) {
		d.elements[(size_t)field(d, "Score1")].text = "0";
		d.elements[(size_t)field(d, "Score2")].text = "0";
		const int p = field(d, "Period");
		if (p >= 0)
			d.elements[(size_t)p].text = movePeriod(d.elements[(size_t)p].text, -1000);
		return true;
	});
	TitleSource::countdown(in->source, -1, TitleSource::Countdown::Stop);
	return true;
}

QString create(const QString &title, const QString &team1, const QString &team2, int clockMinutes,
	       const QString &period)
{
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	TitleDoc d = TitleDoc::preset("Scoreboard", (int)ovi.base_width, (int)ovi.base_height);
	for (TitleElement &e : d.elements) {
		if (e.name == "Team1" && !team1.isEmpty())
			e.text = team1;
		else if (e.name == "Team2" && !team2.isEmpty())
			e.text = team2;
		else if (e.name == "Period" && !period.isEmpty())
			e.text = period;
		else if (e.type == TitleElement::Type::Countdown && clockMinutes > 0)
			e.countdownSec = clockMinutes * 60;
	}
	if (clockMinutes <= 0) /* no clock */
		d.elements.erase(
			std::remove_if(d.elements.begin(), d.elements.end(),
				       [](const TitleElement &e) { return e.type == TitleElement::Type::Countdown; }),
			d.elements.end());
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "doc", d.toJson().toUtf8().constData());
	return ENGINE->createInput(TALLYFOX_TITLE_SOURCE_ID, title, s);
}

} // namespace Scoreboard
