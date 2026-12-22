/*
 * Tallyfox Studio - undo / redo. See undo.hpp.
 */
#include "undo.hpp"

#include <obs-module.h>
#include "plugin-support.h"

#include <QDateTime>

#include <deque>
#include <vector>

namespace Undo {

namespace {

struct Step {
	QString text;
	std::function<void()> undo, redo;
	QString mergeKey;
	qint64 ms = 0;
};

constexpr size_t kMaxSteps = 200;
constexpr qint64 kMergeMs = 1500;

std::deque<Step> g_done;   /* oldest first */
std::deque<Step> g_undone; /* most recently undone last */
int g_pause = 0;
int g_group = 0;
QString g_groupText;
std::vector<Step> g_grouped;
bool g_applying = false;
Notifier *g_notifier = nullptr;

void changed()
{
	emit notifier() -> changed();
}

} // namespace

Notifier *notifier()
{
	if (!g_notifier)
		g_notifier = new Notifier();
	return g_notifier;
}

bool recording()
{
	return !g_applying && g_pause == 0;
}

void push(const QString &text, std::function<void()> undo, std::function<void()> redo, const QString &mergeKey)
{
	if (!recording())
		return;
	if (g_group > 0) {
		g_grouped.push_back(Step{text, std::move(undo), std::move(redo), QString(), 0});
		return;
	}
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	g_undone.clear();
	if (!mergeKey.isEmpty() && !g_done.empty() && g_done.back().mergeKey == mergeKey &&
	    now - g_done.back().ms < kMergeMs) {
		/* the same control moving on: one step from where it started to where it is now */
		g_done.back().redo = std::move(redo);
		g_done.back().ms = now;
		changed();
		return;
	}
	g_done.push_back(Step{text, std::move(undo), std::move(redo), mergeKey, now});
	while (g_done.size() > kMaxSteps)
		g_done.pop_front();
	changed();
}

bool canUndo()
{
	return !g_done.empty();
}

bool canRedo()
{
	return !g_undone.empty();
}

QString undoText()
{
	return g_done.empty() ? QString() : g_done.back().text;
}

QString redoText()
{
	return g_undone.empty() ? QString() : g_undone.back().text;
}

bool undo()
{
	if (g_done.empty() || g_applying)
		return false;
	Step s = std::move(g_done.back());
	g_done.pop_back();
	obs_log(LOG_INFO, "Undo: %s", s.text.toUtf8().constData());
	g_applying = true;
	s.undo();
	g_applying = false;
	s.mergeKey.clear(); /* redoing it, then moving the control again, is a new step */
	g_undone.push_back(std::move(s));
	changed();
	return true;
}

bool redo()
{
	if (g_undone.empty() || g_applying)
		return false;
	Step s = std::move(g_undone.back());
	g_undone.pop_back();
	obs_log(LOG_INFO, "Redo: %s", s.text.toUtf8().constData());
	g_applying = true;
	s.redo();
	g_applying = false;
	s.ms = 0;
	g_done.push_back(std::move(s));
	changed();
	return true;
}

void clear()
{
	if (g_done.empty() && g_undone.empty())
		return;
	g_done.clear();
	g_undone.clear();
	changed();
}

void shutdown()
{
	g_done.clear();
	g_undone.clear();
	g_grouped.clear();
	delete g_notifier;
	g_notifier = nullptr;
}

Group::Group(const QString &text)
{
	if (g_group++ == 0) {
		g_groupText = text;
		g_grouped.clear();
	}
}

Group::~Group()
{
	if (--g_group > 0 || g_grouped.empty())
		return;
	auto steps = std::make_shared<std::vector<Step>>(std::move(g_grouped));
	g_grouped.clear();
	const QString text = g_groupText.isEmpty() ? steps->front().text : g_groupText;
	if (steps->size() == 1) {
		Step &s = steps->front();
		push(text, std::move(s.undo), std::move(s.redo));
		return;
	}
	push(
		text,
		[steps]() {
			for (auto it = steps->rbegin(); it != steps->rend(); ++it)
				it->undo();
		},
		[steps]() {
			for (auto &s : *steps)
				s.redo();
		});
}

Pause::Pause()
{
	g_pause++;
}

Pause::~Pause()
{
	g_pause--;
}

} // namespace Undo
