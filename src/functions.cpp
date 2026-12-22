/*
 * Tallyfox Studio - function registry implementation
 */
#include "functions.hpp"
#include "undo.hpp"
#include <QGuiApplication>
#include <QRegularExpression>
#include <QScreen>
#include "engine.hpp"
#include "input-delay.hpp"
#include "title-source.hpp"
#include "data-sources.hpp"
#include "ptz.hpp"
#include "audio-tools.hpp"
#include "mix-source.hpp"
#include "activity-log.hpp"
#include "playlist.hpp"
#include "media-files.hpp"
#include "input-props.hpp"
#include "outputs.hpp"
#include "triggers.hpp"
#include "calls.hpp"
#include "replay.hpp"
#include "motion.hpp"
#include "scoreboard.hpp"
#include "jingles.hpp"
#include "production-clock.hpp"
#include "audio-monitor.hpp"
#include "ui/monitor-window.hpp"
#include "settings.hpp"
#include "plugin-support.h"
#include "projects.hpp"
#include <QApplication>
#include <QTimer>

#include <obs-frontend-api.h>
#include <QProcess>
#include <QUrl>
#include <QUuid>
#include <QDateTime>
#include <cstring>
#include <functional>
#include <algorithm>
#include <QFile>
#include <QFileInfo>
#include <QColor>
#include <QStandardPaths>

FunctionRegistry &FunctionRegistry::instance()
{
	static FunctionRegistry reg;
	return reg;
}

FunctionRegistry::FunctionRegistry()
{
	registerAll();
}

void FunctionRegistry::add(const QString &name, const QString &cat, const QString &desc, bool usesInput,
			   const QString &valueHint, std::function<FunctionResult(const FunctionCall &)> fn,
			   bool localOnly)
{
	FunctionInfo info;
	info.name = name;
	info.category = cat;
	info.description = desc;
	info.usesInput = usesInput;
	info.valueHint = valueHint;
	info.localOnly = localOnly;
	info.run = std::move(fn);
	m_index.insert(name.toLower(), (int)m_functions.size());
	m_functions.append(std::move(info));
}

const FunctionInfo *FunctionRegistry::find(const QString &name) const
{
	auto it = m_index.find(name.toLower());
	return it == m_index.end() ? nullptr : &m_functions[*it];
}

QStringList FunctionRegistry::names() const
{
	QStringList l;
	for (auto &f : m_functions)
		l << f.name;
	return l;
}

QStringList FunctionRegistry::categories() const
{
	QStringList l;
	for (auto &f : m_functions)
		if (!l.contains(f.category))
			l << f.category;
	return l;
}

QVector<const FunctionInfo *> FunctionRegistry::inCategory(const QString &cat) const
{
	QVector<const FunctionInfo *> v;
	for (auto &f : m_functions)
		if (f.category == cat)
			v << &f;
	return v;
}

QStringList FunctionRegistry::sections()
{
	return {"Switching",      "Overlays",       "Layers",          "Inputs",
		"Audio",          "Media",          "Titles & graphics", "Cameras (PTZ)",
		"Video calls",    "Recording & streaming", "External outputs", "Production clock", "Automation"};
}

FunctionRegistry::Place FunctionRegistry::placeOf(const FunctionInfo &f)
{
	const QString &n = f.name;
	auto is = [&n](std::initializer_list<const char *> names) {
		for (const char *x : names)
			if (n == QLatin1String(x))
				return true;
		return false;
	};
	auto re = [&n](const char *pattern) { return QRegularExpression(pattern).match(n).hasMatch(); };

	/* overlays: one group per channel */
	static const QRegularExpression ovCh("^(?:OverlayInput|SetOverlay[A-Za-z]+?)(\\d)");
	if (f.category == "Overlay") {
		auto m = ovCh.match(n);
		return {"Overlays", m.hasMatch() ? "Overlay channel " + m.captured(1) : "All channels"};
	}
	if (f.category == "Layers")
		return {"Layers", "Layers"};
	if (f.category == "Video Call")
		return {"Video calls", "Video calls"};

	/* switching */
	if (re("^(Transition\\d|SetTransition(Duration|Effect)\\d)"))
		return {"Switching", "Transition buttons 1-4"};
	if (is({"FadeToBlack", "SetFader"}))
		return {"Switching", "Fade to black & T-bar"};
	if (is({"PreviewInput", "PreviewInputNext", "PreviewInputPrevious", "ActiveInput", "TakeOverProgram"}))
		return {"Switching", "Preview & Program"};
	if (f.category == "Transition")
		return {"Switching", "Cut & transition effects"};

	/* inputs */
	if (is({"SetZoom", "SetPanX", "SetPanY"}))
		return {"Inputs", "Zoom & pan"};
	if (is({"SetInputSetting", "FilterOn", "FilterOff", "SetNDISource"}))
		return {"Inputs", "Source settings & filters"};
	if (is({"SetVideoDelay", "SetFrameDelay", "SetInputDelay"}))
		return {"Inputs", "Delay"};
	if (f.category == "Input")
		return {"Inputs", "Add, remove & arrange"};

	/* audio */
	if (n.startsWith("AudioTool"))
		return {"Audio", "Audio tools (EQ, compressor, gate)"};
	if (re("Solo|^Headphones|^SetHeadphones"))
		return {"Audio", "Headphones & solo"};
	if (re("^(SetMasterVolume|MasterAudio)"))
		return {"Audio", "Master"};
	if (n.startsWith("Ducking") || n == "SetDucking")
		return {"Audio", "Ducking"};
	if (is({"SetGain", "SetAudioChannelsIn", "SetAudioChannelsOut"}))
		return {"Audio", "Input gain & channels"};
	if (re("^(SetBus[A-EX]Volume|Bus[A-EX](Audio|SendToMaster))"))
		return {"Audio", "Buses"};
	if (is({"AudioBus", "AudioBusOn", "AudioBusOff", "SetAudioBuses", "SetBusSend"}))
		return {"Audio", "Input routing (buses)"};
	if (f.category == "Audio")
		return {"Audio", "Input audio"};

	/* media */
	if (n.startsWith("Replay"))
		return {"Media", "Instant replay"};
	if (n.contains("Jingle"))
		return {"Media", "Jingles"};
	if (re("^(List|AutoPlay)") || is({"SelectIndex", "NextItem", "PreviousItem"}))
		return {"Media", "Lists"};
	if (f.category == "Media")
		return {"Media", "Playback"};

	/* titles, data, cameras, variables */
	if (n.startsWith("PTZ")) {
		if (n.startsWith("PTZMove"))
			return {"Cameras (PTZ)", "Move"};
		if (re("^PTZ(Zoom|Focus)"))
			return {"Cameras (PTZ)", "Zoom & focus"};
		return {"Cameras (PTZ)", "Presets & home"};
	}
	if (n.contains("Countdown"))
		return {"Titles & graphics", "Countdowns"};
	if (re("Score|TeamName|Period$"))
		return {"Titles & graphics", "Scoreboards"};
	if (n.startsWith("DataSource"))
		return {"Titles & graphics", "Data sources"};
	if (re("^(SetDynamic|IncrementVariable)"))
		return {"Automation", "Variables & dynamic values"};
	if (f.category == "Title / Data")
		return {"Titles & graphics", "Text, images & colours"};

	/* outputs */
	if (n.contains("Streaming"))
		return {"Recording & streaming", "Streaming"};
	if (n.contains("MultiCorder"))
		return {"Recording & streaming", "MultiCorder"};
	if (n.contains("VirtualCam"))
		return {"Recording & streaming", "Virtual camera"};
	if (n.startsWith("Snapshot"))
		return {"Recording & streaming", "Snapshots"};
	if ((n.endsWith("Recording") && !n.contains("Output")) || n == "SetRecordOutput")
		return {"Recording & streaming", "Record button"};
	if (re("^(Fullscreen|OpenMonitor|CloseMonitors)"))
		return {"External outputs", "Fullscreen & monitors"};
	if (re("^(Start|Stop|StartStop)(External|Output)"))
		return {"External outputs", "Start & stop"};
	if (f.category == "Output")
		return {"External outputs", "Settings"};

	/* production clock */
	if (n.startsWith("ShowTimer"))
		return {"Production clock", "Show timer"};
	if (n.contains("SegmentTimer") || n == "SetSegmentName")
		return {"Production clock", "Segment timer"};
	if (n.startsWith("SetTarget") || n == "ClearTarget")
		return {"Production clock", "Target time"};
	if (n.startsWith("ProductionClock"))
		return {"Production clock", "Window & inputs"};

	/* general */
	if (n.startsWith("Trigger") || n == "FireTrigger" || n == "ScriptStart")
		return {"Automation", n == "TriggerObsHotkey" ? "OBS, web & programs" : "Triggers"};
	return {"Automation", "OBS, web & programs"};
}

QVector<const FunctionInfo *> FunctionRegistry::ordered() const
{
	QStringList secs = sections();
	QHash<QString, int> groupOrder; /* "section/group" -> first registration index */
	QVector<Place> places;
	places.reserve(m_functions.size());
	for (int i = 0; i < m_functions.size(); i++) {
		places << placeOf(m_functions[i]);
		QString g = places.last().section + "/" + places.last().group;
		if (!groupOrder.contains(g))
			groupOrder.insert(g, i);
	}
	QVector<int> idx(m_functions.size());
	for (int i = 0; i < idx.size(); i++)
		idx[i] = i;
	std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
		qsizetype sa = secs.indexOf(places[a].section), sb = secs.indexOf(places[b].section);
		if (sa != sb)
			return sa < sb;
		return groupOrder.value(places[a].section + "/" + places[a].group) <
		       groupOrder.value(places[b].section + "/" + places[b].group);
	});
	QVector<const FunctionInfo *> v;
	for (int i : idx)
		v << &m_functions[i];
	return v;
}

FunctionResult FunctionRegistry::execute(const QString &name, const QString &input, const QString &value,
					 const QString &duration)
{
	FunctionCall c;
	c.name = name;
	c.input = input;
	c.value = value;
	c.duration = duration;
	return execute(c, CallOrigin::Local);
}

FunctionResult FunctionRegistry::execute(const FunctionCall &call, CallOrigin origin)
{
	const FunctionInfo *f = find(call.name);
	if (!f)
		return FunctionResult::fail(QStringLiteral("Function not found: %1").arg(call.name));
	if (f->localOnly && origin == CallOrigin::Remote && !allowRemoteLocalOnly)
		return FunctionResult::fail(
			QStringLiteral("%1 is disabled for remote callers (enable it in Settings > Web API).")
				.arg(f->name));
	if (!ENGINE->isInitialized())
		return FunctionResult::fail("Tallyfox is not initialised yet.");
	/* API Mix=N (1 = Mix 2...): transitions and preview/program of an extra mix */
	int mixParam = 0;
	for (auto it = call.extra.begin(); it != call.extra.end(); ++it)
		if (it.key().compare("mix", Qt::CaseInsensitive) == 0)
			mixParam = it.value().toInt();
	FunctionResult res;
	if (mixParam <= 0 || !MIXES->handle(call, mixParam, res))
		res = f->run(call);
	if (ActivityLog::enabled())
		ActivityLog::note(QStringLiteral("function %1%2%3 from %4: %5")
				  .arg(f->name,
				       call.input.isEmpty() ? QString() : QStringLiteral(" Input=%1").arg(call.input.left(60)),
				       call.value.isEmpty() ? QString() : QStringLiteral(" Value=%1").arg(call.value.left(80)),
				       origin == CallOrigin::Remote ? QStringLiteral("the API") : QStringLiteral("Tallyfox"),
				       res.ok ? QStringLiteral("ok") : res.message.left(200)));
	return res;
}

/* ------------------------------------------------------------------ */
/* helpers                                                            */

static Input *inputOrPreview(const FunctionCall &c)
{
	if (c.input.isEmpty())
		return ENGINE->inputByKey(ENGINE->previewKey());
	return ENGINE->resolveInput(c.input);
}

static Input *inputOrProgram(const FunctionCall &c)
{
	if (c.input.isEmpty())
		return ENGINE->inputByKey(ENGINE->programKey());
	return ENGINE->resolveInput(c.input);
}

static int durationOr(const FunctionCall &c, int def)
{
	bool ok = false;
	int d = c.duration.toInt(&ok);
	return ok ? d : def;
}

static FunctionResult noInput(const FunctionCall &c)
{
	/* a saved key (trigger step, shortcut) whose input has since been removed */
	if (!QUuid::fromString(c.input).isNull())
		return FunctionResult::fail(QStringLiteral("The input this refers to was removed (%1). Pick another input "
							   "in the trigger or shortcut.")
						    .arg(c.input.left(8)));
	return FunctionResult::fail(QStringLiteral("Input not found: %1").arg(c.input));
}

/* change one field of a designed title (SelectedName / SelectedIndex, vMix style) */
template<typename F> static FunctionResult titleField(Input *in, const FunctionCall &c, F change)
{
	if (!TitleSource::isTitle(in->source))
		return FunctionResult::fail("Input is not a designed title.");
	TitleDoc d = TitleSource::doc(in->source);
	int idx = d.findField(c.selectedName, c.selectedIndex);
	if (idx < 0)
		return FunctionResult::fail("No such field in the title.");
	change(d.elements[(size_t)idx]);
	TitleSource::setDoc(in->source, d);
	return FunctionResult::success();
}

static FunctionResult setSetting(Input *in, const char *key, const QString &value, bool isInt = false)
{
	OBSDataAutoRelease s = obs_data_create();
	if (isInt)
		obs_data_set_int(s, key, value.toLongLong());
	else
		obs_data_set_string(s, key, value.toUtf8().constData());
	obs_source_update(in->source, s);
	return FunctionResult::success();
}

/* "#RRGGBB" / "#AARRGGBB" / "red" -> OBS ABGR int */
static long long parseColor(const QString &v)
{
	QString s = v.trimmed();
	if (s.startsWith('#'))
		s = s.mid(1);
	bool ok = false;
	quint32 argb = s.toUInt(&ok, 16);
	if (!ok)
		return 0xFFFFFFFF;
	if (s.length() <= 6)
		argb |= 0xFF000000;
	quint32 a = (argb >> 24) & 0xFF, r = (argb >> 16) & 0xFF, g = (argb >> 8) & 0xFF, b = argb & 0xFF;
	return (long long)((a << 24) | (b << 16) | (g << 8) | r);
}

/* ------------------------------------------------------------------ */

void FunctionRegistry::registerAll()
{
	const QString T = "Transition", O = "Overlay", A = "Audio", M = "Media", I = "Input", L = "Layers",
		      X = "Output", S = "Title / Data", G = "General";

	/* ---- transitions ---- */
	add("Cut", T, "Cut preview (or Input) to program", true, "", [](const FunctionCall &c) {
		if (!c.input.isEmpty()) {
			Input *in = ENGINE->resolveInput(c.input);
			if (!in)
				return noInput(c);
			ENGINE->setPreview(in->key);
		}
		ENGINE->cut();
		return FunctionResult::success();
	});
	add("CutDirect", T, "Cut Input straight to program without touching preview", true, "",
	    [](const FunctionCall &c) {
		    Input *in = ENGINE->resolveInput(c.input);
		    if (!in)
			    return noInput(c);
		    ENGINE->cutDirect(in->key);
		    return FunctionResult::success();
	    });
	auto effectFn = [](const QString &type) {
		return [type](const FunctionCall &c) {
			if (!c.input.isEmpty()) {
				Input *in = ENGINE->resolveInput(c.input);
				if (!in)
					return noInput(c);
				ENGINE->setPreview(in->key);
			}
			ENGINE->transitionWith(type, durationOr(c, ENGINE->transitionSlot(0).durationMs));
			return FunctionResult::success();
		};
	};
	add("Fade", T, "Fade preview (or Input) to program. Duration in ms", true, "", effectFn("fade_transition"));
	add("Merge", T, "Swipe-merge preview (or Input) to program", true, "", effectFn("swipe_transition"));
	add("Wipe", T, "Luma wipe preview (or Input) to program", true, "", effectFn("wipe_transition"));
	add("Slide", T, "Slide preview (or Input) to program", true, "", effectFn("slide_transition"));
	add("FadeToColour", T, "Dip through colour to program", true, "", effectFn("fade_to_color_transition"));
	add("Stinger1", T, "Stinger transition to program", true, "", effectFn("obs_stinger_transition"));

	/* the rest of vMix's effect names, on OBS's slide / swipe / luma-wipe transitions */
	struct Variant {
		const char *name, *type, *key, *value;
		bool invert;
		const char *desc;
	};
	static const Variant variants[] = {
		{"WipeReverse", "wipe_transition", "luma_image", "linear-h.png", true, "Wipe right to left"},
		{"VerticalWipe", "wipe_transition", "luma_image", "linear-v.png", false, "Wipe top to bottom"},
		{"VerticalWipeReverse", "wipe_transition", "luma_image", "linear-v.png", true, "Wipe bottom to top"},
		{"BarnDoor", "wipe_transition", "luma_image", "barndoor-h.png", false, "Barn-door wipe"},
		{"RollerDoor", "wipe_transition", "luma_image", "barndoor-v.png", false, "Roller-door (vertical barn-door) wipe"},
		{"SlideReverse", "slide_transition", "direction", "right", false, "Slide to the right"},
		{"VerticalSlide", "slide_transition", "direction", "up", false, "Slide up"},
		{"VerticalSlideReverse", "slide_transition", "direction", "down", false, "Slide down"},
	};
	for (const Variant &v : variants) {
		add(v.name, T, QStringLiteral("%1 preview (or Input) to program").arg(v.desc), true, "",
		    [v](const FunctionCall &c) {
			    if (!c.input.isEmpty()) {
				    Input *in = ENGINE->resolveInput(c.input);
				    if (!in)
					    return noInput(c);
				    ENGINE->setPreview(in->key);
			    }
			    OBSDataAutoRelease s = obs_data_create();
			    obs_data_set_string(s, v.key, v.value);
			    if (strcmp(v.type, "wipe_transition") == 0)
				    obs_data_set_bool(s, "luma_invert", v.invert);
			    ENGINE->transitionWith(v.type, durationOr(c, ENGINE->transitionSlot(0).durationMs), s);
			    return FunctionResult::success();
		    });
	}
	/* 3D / zoom effects OBS has no transition for: a fade, so buttons still switch */
	for (const char *n : {"Zoom", "CrossZoom", "Fly", "FlyRotate", "Cube", "CubeZoom", "AlphaFade"})
		add(n, T, QStringLiteral("vMix %1 effect (OBS has no such transition: fades)").arg(n), true, "",
		    effectFn("fade_transition"));
	for (int i = 0; i < kTransitionButtons; i++) {
		add(QStringLiteral("Transition%1").arg(i + 1), T,
		    QStringLiteral("Run transition button %1 (effect & duration from the UI)").arg(i + 1), true, "",
		    [i](const FunctionCall &c) {
			    if (!c.input.isEmpty()) {
				    Input *in = ENGINE->resolveInput(c.input);
				    if (!in)
					    return noInput(c);
				    ENGINE->setPreview(in->key);
			    }
			    ENGINE->transition(i);
			    return FunctionResult::success();
		    });
		add(QStringLiteral("SetTransitionDuration%1").arg(i + 1), T,
		    QStringLiteral("Set duration (ms) of transition button %1").arg(i + 1), false, "milliseconds",
		    [i](const FunctionCall &c) {
			    ENGINE->setTransitionDuration(i, c.value.toInt());
			    return FunctionResult::success();
		    });
		add(QStringLiteral("SetTransitionEffect%1").arg(i + 1), T,
		    QStringLiteral("Set effect of transition button %1 (Fade, Merge, Wipe, Slide, Cut, Stinger, "
				   "FadeToColour or an OBS transition id)")
			    .arg(i + 1),
		    false, "effect", [i](const FunctionCall &c) {
			    static const QHash<QString, QString> map = {{"fade", "fade_transition"},
								       {"merge", "swipe_transition"},
								       {"swipe", "swipe_transition"},
								       {"wipe", "wipe_transition"},
								       {"slide", "slide_transition"},
								       {"cut", "cut_transition"},
								       {"stinger", "obs_stinger_transition"},
								       {"fadetocolour", "fade_to_color_transition"},
								       {"fadetocolor", "fade_to_color_transition"}};
			    QString type = map.value(c.value.toLower(), c.value);
			    ENGINE->setTransitionEffect(i, type);
			    return FunctionResult::success();
		    });
	}
	add("QuickPlay", T, "Put Input in preview and run transition 1", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->quickPlay(in->key);
		return FunctionResult::success();
	});
	add("FadeToBlack", T, "Toggle fade to black", false, "", [](const FunctionCall &c) {
		ENGINE->fadeToBlack(durationOr(c, -1));
		return FunctionResult::success();
	});
	add("SetFader", T, "Move the T-bar (0-255, 255 completes)", false, "0-255", [](const FunctionCall &c) {
		ENGINE->setTBar(c.value.toDouble() / 255.0);
		return FunctionResult::success();
	});

	/* ---- inputs / preview ---- */
	add("PreviewInput", I, "Send Input to preview", true, "", [](const FunctionCall &c) {
		Input *in = ENGINE->resolveInput(c.input);
		if (!in)
			return noInput(c);
		ENGINE->setPreview(in->key);
		return FunctionResult::success();
	});
	add("ActiveInput", I, "Send Input to program (alias of CutDirect)", true, "", [](const FunctionCall &c) {
		Input *in = ENGINE->resolveInput(c.input);
		if (!in)
			return noInput(c);
		ENGINE->cutDirect(in->key);
		return FunctionResult::success();
	});
	add("PreviewInputNext", I, "Move preview to the next input", false, "", [](const FunctionCall &) {
		int n = ENGINE->inputCount();
		if (!n)
			return FunctionResult::fail("No inputs");
		int i = ENGINE->indexOf(ENGINE->previewKey());
		ENGINE->setPreview(ENGINE->inputAt((i + 1) % n)->key);
		return FunctionResult::success();
	});
	add("PreviewInputPrevious", I, "Move preview to the previous input", false, "", [](const FunctionCall &) {
		int n = ENGINE->inputCount();
		if (!n)
			return FunctionResult::fail("No inputs");
		int i = ENGINE->indexOf(ENGINE->previewKey());
		ENGINE->setPreview(ENGINE->inputAt((i - 1 + n) % n)->key);
		return FunctionResult::success();
	});
	add("SetInputName", I, "Rename Input", true, "new name", [](const FunctionCall &c) {
		Input *in = ENGINE->resolveInput(c.input);
		if (!in)
			return noInput(c);
		ENGINE->renameInput(in->key, c.value);
		return FunctionResult::success();
	});
	add("RemoveInput", I, "Remove Input", true, "", [](const FunctionCall &c) {
		Input *in = ENGINE->resolveInput(c.input);
		if (!in)
			return noInput(c);
		ENGINE->removeInput(in->key);
		return FunctionResult::success();
	});
	add("DuplicateInput", I, "Duplicate Input", true, "", [](const FunctionCall &c) {
		Input *in = ENGINE->resolveInput(c.input);
		if (!in)
			return noInput(c);
		ENGINE->duplicateInput(in->key);
		return FunctionResult::success();
	});
	add("CopyInputProperties", I,
	    "Copy Input's properties (layers, filters, triggers, audio, position, playback, source settings) "
	    "for PasteInputProperties",
	    true, "", [](const FunctionCall &c) {
		    Input *in = ENGINE->resolveInput(c.input);
		    if (!in)
			    return noInput(c);
		    InputProps::copy(in->key);
		    return FunctionResult::success();
	    });
	add("PasteInputProperties", I,
	    "Paste the copied properties onto Input. Value = which, comma separated: Layers, Filters, Triggers, "
	    "Audio, Position, Playback, Source (empty = all but Source; Everything = all). Replaces the "
	    "input's own filters and triggers",
	    true, "Layers,Filters,...", [](const FunctionCall &c) {
		    Input *in = ENGINE->resolveInput(c.input);
		    if (!in)
			    return noInput(c);
		    if (!InputProps::hasCopy())
			    return FunctionResult::fail("Nothing copied yet: use CopyInputProperties first");
		    QString unknown;
		    const unsigned parts = InputProps::parseParts(c.value, &unknown);
		    if (!unknown.isEmpty())
			    return FunctionResult::fail("Unknown properties: " + unknown +
							" (use Layers, Filters, Triggers, Audio, Position, Playback, Source)");
		    const QString done = InputProps::paste(in->key, parts);
		    if (done.isEmpty())
			    return FunctionResult::fail("Nothing pasted (an input can't paste its own filters, triggers "
							"or source settings onto itself; Source needs the same input type)");
		    return FunctionResult::success("Pasted " + done);
	    });
	add("MoveInput", I, "Move Input to position Value (1-based)", true, "position", [](const FunctionCall &c) {
		Input *in = ENGINE->resolveInput(c.input);
		if (!in)
			return noInput(c);
		ENGINE->moveInput(in->key, c.value.toInt() - 1);
		return FunctionResult::success();
	});
	add("AddInput", I,
	    "Add input. Value = '<obs source type>|<title>' e.g. ndi_source|Camera 1, or vMix style "
	    "'Video|<file>', 'Image|<file>', 'Audio|<file>', 'Photos|<folder>', 'List|<folder, file or title>', 'Title|<template>|<title>', 'Phone|<name>', 'Call|<guest>', 'Replay|<Program, Clean or input>|<title>', 'Scoreboard|<home>|<away>|<clock minutes>|<title>', 'Jingles|<folder or files>', 'Colour|<#RRGGBB or name>|<title>' "
	    "or 'File|<file or folder>' (the kind is recognised from the file)",
	    false, "type|title", [](const FunctionCall &c) {
		    QStringList p = c.value.split('|');
		    static const QStringList fileKinds = {"file", "video", "image", "audio", "photos", "folder",
							  "playlist", "browser", "text"};
		    const QString kind = p.value(0).trimmed().toLower();
		    if (p.size() >= 1 && (kind == "list" || kind == "videolist")) {
			    /* List|<folder, file or title> */
			    const QString arg = p.mid(1).join('|').trimmed();
			    const QFileInfo fi(arg);
			    QString key;
			    if (!arg.isEmpty() && fi.isDir())
				    key = PLAYLISTS->createList(fi.fileName(), {}, fi.absoluteFilePath());
			    else if (!arg.isEmpty() && fi.isFile())
				    key = PLAYLISTS->createList(fi.completeBaseName(), {fi.absoluteFilePath()});
			    else
				    key = PLAYLISTS->createList(arg.isEmpty() ? QStringLiteral("List") : arg, {});
			    return key.isEmpty() ? FunctionResult::fail("Could not create the list")
						 : FunctionResult::success(key);
		    }
		    if (kind == "call") {
			    /* Call|<guest name>: a remote guest with a return feed (Program, mix-minus) */
			    Calls::Info ci;
			    ci.id = Calls::newToken(10);
			    ci.returnToken = Calls::newToken(16);
			    ci.password = Calls::newToken(8);
			    ci.guestName = p.mid(1).join('|').trimmed();
			    OBSDataAutoRelease st = obs_data_create();
			    Calls::applySourceSettings(st, ci);
			    const QString key = ENGINE->createInput(
				    "browser_source", ci.guestName.isEmpty() ? QStringLiteral("Call") : "Call - " + ci.guestName, st);
			    if (key.isEmpty())
				    return FunctionResult::fail("Could not create the call");
			    ENGINE->setAudioAlwaysOn(key, true);
			    Calls::createReturnFeed(key, "program", 1, true, true);
			    return FunctionResult::success(key);
		    }
		    if (kind == "phone" || kind == "phonecamera") {
			    /* Phone|<name>: a phone as a wireless camera (scan its QR code in the web controller
			     * or the input's right-click menu) */
			    Calls::Info ci;
			    ci.id = Calls::newToken(10);
			    ci.kind = "phone";
			    ci.password = Calls::newToken(8);
			    ci.guestName = p.mid(1).join('|').trimmed();
			    OBSDataAutoRelease st = obs_data_create();
			    Calls::applySourceSettings(st, ci);
			    const QString key = ENGINE->createInput(
				    "browser_source", ci.guestName.isEmpty() ? QStringLiteral("Phone camera") : ci.guestName, st);
			    return key.isEmpty() ? FunctionResult::fail("Could not create the phone camera")
						 : FunctionResult::success(key);
		    }
		    if (kind == "jingles" || kind == "jingle" || kind == "jinglepad") {
			    /* Jingles|<folder or file>|<file>...: a jingle pad filled from these */
			    QStringList paths;
			    for (int k = 1; k < p.size(); k++)
				    if (!p[k].trimmed().isEmpty())
					    paths << p[k].trimmed();
			    const QString key = Jingles::create(QStringLiteral("Jingles"), paths);
			    return key.isEmpty() ? FunctionResult::fail("Could not create the jingle pad")
						 : FunctionResult::success(key);
		    }
		    if (kind == "scoreboard" || kind == "score") {
			    /* Scoreboard|<home>|<away>|<clock minutes, 0 = none>|<title> */
			    bool okMin = false;
			    const int mins = p.value(3).trimmed().toInt(&okMin);
			    const QString t = p.value(4).trimmed();
			    const QString key = Scoreboard::create(t.isEmpty() ? QStringLiteral("Scoreboard") : t,
								   p.value(1).trimmed(), p.value(2).trimmed(),
								   okMin ? mins : 20, QString());
			    return key.isEmpty() ? FunctionResult::fail("Could not create the scoreboard")
						 : FunctionResult::success(key);
		    }
		    if (kind == "replay" || kind == "instantreplay") {
			    /* Replay|<what to keep: Program, Clean or an input>|<title> */
			    Replay::Options ro;
			    const QString f = p.value(1).trimmed();
			    if (f.compare("clean", Qt::CaseInsensitive) == 0)
				    ro.feed = "clean";
			    else if (!f.isEmpty() && f.compare("program", Qt::CaseInsensitive) != 0) {
				    Input *src = ENGINE->resolveInput(f);
				    if (!src)
					    return FunctionResult::fail("No input " + f);
				    ro.feed = "input:" + src->key;
			    }
			    const QString t = p.value(2).trimmed();
			    const QString key = Replay::create(t.isEmpty() ? QStringLiteral("Replay") : t, ro);
			    return key.isEmpty() ? FunctionResult::fail("Could not create the replay")
						 : FunctionResult::success(key);
		    }
		    if (kind == "title" || kind == "gt") {
			    /* Title|<template>|<input title>: a designed title from a template */
			    obs_video_info ovi = {};
			    obs_get_video_info(&ovi);
			    const QString tpl = p.value(1, QStringLiteral("Lower third")).trimmed();
			    const TitleDoc d = TitleDoc::preset(TitleDoc::presetNames().contains(tpl) ? tpl : "Lower third",
								(int)ovi.base_width, (int)ovi.base_height);
			    OBSDataAutoRelease st = obs_data_create();
			    obs_data_set_string(st, "doc", d.toJson().toUtf8().constData());
			    const QString key = ENGINE->createInput(TALLYFOX_TITLE_SOURCE_ID, p.value(2, tpl), st);
			    return key.isEmpty() ? FunctionResult::fail("Could not create the title")
						 : FunctionResult::success(key);
		    }
		    if (p.size() >= 2 && fileKinds.contains(p[0].trimmed().toLower())) {
			    const QString path = p.mid(1).join('|').trimmed();
			    MediaFiles::Result r = MediaFiles::addPaths({path});
			    if (r.keys.isEmpty())
				    return FunctionResult::fail(r.skipped.isEmpty() ? QStringLiteral("Could not create input")
										    : r.skipped.first());
			    return FunctionResult::success(r.keys.first());
		    }
		    if (kind == "colour" || kind == "color") {
			    /* vMix style Colour|<#RRGGBB or name>|<title> */
			    const QString name = p.value(1).trimmed();
			    const QColor col(name.isEmpty() ? QStringLiteral("black") : name);
			    if (!col.isValid())
				    return FunctionResult::fail("Unknown colour '" + name + "'");
			    OBSDataAutoRelease st = obs_data_create();
			    /* OBS keeps colours as 0xAABBGGRR */
			    obs_data_set_int(st, "color",
					     (long long)(0xFF000000u | (uint32_t(col.blue()) << 16) |
							 (uint32_t(col.green()) << 8) | uint32_t(col.red())));
			    const QString title = p.mid(2).join('|').trimmed();
			    const QString key = ENGINE->createInput(
				    "color_source_v3", title.isEmpty() ? "Colour " + col.name().toUpper() : title, st);
			    return key.isEmpty() ? FunctionResult::fail("Could not create the colour")
						 : FunctionResult::success(key);
		    }
		    const QByteArray type = p.value(0).trimmed().toUtf8();
		    if (type.isEmpty() || !obs_source_get_display_name(type.constData()))
			    return FunctionResult::fail("Unknown input type '" + p.value(0).trimmed() +
							"': use an OBS source type or one of the kinds listed in the help");
		    QString key = ENGINE->createInput(p.value(0).trimmed(), p.value(1, p.value(0)).trimmed());
		    return key.isEmpty() ? FunctionResult::fail("Could not create input")
					 : FunctionResult::success(key);
	    });
	add("SetZoom", I, "Zoom Input (1 = 100%)", true, "0-5", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->setInputZoomPan(in->key, c.value.toDouble(), in->panX, in->panY);
		return FunctionResult::success();
	});
	add("SetPanX", I, "Pan Input horizontally (-2..2)", true, "-2..2", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->setInputZoomPan(in->key, in->zoom, c.value.toDouble(), in->panY);
		return FunctionResult::success();
	});
	add("SetPanY", I, "Pan Input vertically (-2..2)", true, "-2..2", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->setInputZoomPan(in->key, in->zoom, in->panX, c.value.toDouble());
		return FunctionResult::success();
	});
	add("SetInputSetting", I, "Set any OBS source setting. Value = 'key=value' (numbers & true/false detected)",
	    true, "key=value", [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    qsizetype eq = c.value.indexOf('=');
		    if (eq <= 0)
			    return FunctionResult::fail("Value must be key=value");
		    QByteArray k = c.value.left(eq).toUtf8();
		    QString v = c.value.mid(eq + 1);
		    OBSDataAutoRelease s = obs_data_create();
		    bool isInt = false, isDouble = false;
		    long long iv = v.toLongLong(&isInt);
		    double dv = v.toDouble(&isDouble);
		    if (v == "true" || v == "false")
			    obs_data_set_bool(s, k.constData(), v == "true");
		    else if (isInt)
			    obs_data_set_int(s, k.constData(), iv);
		    else if (isDouble)
			    obs_data_set_double(s, k.constData(), dv);
		    else
			    obs_data_set_string(s, k.constData(), v.toUtf8().constData());
		    obs_source_update(in->source, s);
		    return FunctionResult::success();
	    });
	add("FilterOn", I, "Enable the OBS filter named Value on Input", true, "filter name",
	    [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    OBSSourceAutoRelease f = obs_source_get_filter_by_name(in->source, c.value.toUtf8().constData());
		    if (!f)
			    return FunctionResult::fail("Filter not found");
		    obs_source_set_enabled(f, true);
		    return FunctionResult::success();
	    });
	add("FilterOff", I, "Disable the OBS filter named Value on Input", true, "filter name",
	    [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    OBSSourceAutoRelease f = obs_source_get_filter_by_name(in->source, c.value.toUtf8().constData());
		    if (!f)
			    return FunctionResult::fail("Filter not found");
		    obs_source_set_enabled(f, false);
		    return FunctionResult::success();
	    });

	/* ---- overlays ---- */
	for (int ch = 0; ch < kMaxOverlayChannels; ch++) {
		const QString n = QString::number(ch + 1);
		add("OverlayInput" + n, O,
		    "Toggle overlay channel " + n + ". With an Input: toggle that input on it. Without: the input "
		    "last used on the channel (preview the first time)",
		    true, "", [ch](const FunctionCall &c) {
			    if (c.input.isEmpty()) {
				    ENGINE->overlayToggle(ch, QString());
				    return FunctionResult::success();
			    }
			    Input *in = ENGINE->resolveInput(c.input);
			    if (!in)
				    return noInput(c);
			    ENGINE->overlayToggle(ch, in->key);
			    return FunctionResult::success();
		    });
		add("OverlayInput" + n + "In", O,
		    "Bring overlay channel " + n + " in: the Input given, else the input last used on the channel "
		    "(preview the first time)",
		    true, "", [ch](const FunctionCall &c) {
			    QString key;
			    if (!c.input.isEmpty()) {
				    Input *in = ENGINE->resolveInput(c.input);
				    if (!in)
					    return noInput(c);
				    key = in->key;
			    } else if (ENGINE->inputByKey(ENGINE->overlay(ch).lastInputKey)) {
				    key = ENGINE->overlay(ch).lastInputKey;
			    } else {
				    key = ENGINE->previewKey();
			    }
			    if (key.isEmpty())
				    return FunctionResult::fail("No input for overlay channel " + QString::number(ch + 1));
			    ENGINE->overlayIn(ch, key);
			    return FunctionResult::success();
		    });
		add("OverlayInput" + n + "Out", O, "Take overlay channel " + n + " out", false, "",
		    [ch](const FunctionCall &) {
			    ENGINE->overlayOut(ch);
			    return FunctionResult::success();
		    });
		add("OverlayInput" + n + "Off", O, "Take overlay channel " + n + " off (alias of Out)", false, "",
		    [ch](const FunctionCall &) {
			    ENGINE->overlayOut(ch);
			    return FunctionResult::success();
		    });
		add("SetOverlayEffect" + n, O,
		    "Set overlay channel " + n + " effect. Value = effect, Duration = ms", false, "effect",
		    [ch](const FunctionCall &c) {
			    QString t = c.value.toLower() == "cut" ? "cut_transition"
				    : c.value.toLower() == "fade" ? "fade_transition"
				    : c.value.isEmpty()           ? ENGINE->overlay(ch).type
								  : c.value;
			    ENGINE->setOverlayEffect(ch, t, durationOr(c, ENGINE->overlay(ch).durationMs));
			    return FunctionResult::success();
		    });
		add("OverlayInput" + n + "Last", O, "Toggle the last input used on overlay channel " + n, false, "",
		    [ch](const FunctionCall &) {
			    OverlayChannel &o = ENGINE->overlay(ch);
			    if (!o.inputKey.isEmpty())
				    ENGINE->overlayOut(ch);
			    else if (ENGINE->inputByKey(o.lastInputKey))
				    ENGINE->overlayIn(ch, o.lastInputKey);
			    else
				    return FunctionResult::fail("Overlay channel " + QString::number(ch + 1) + " has no last input");
			    return FunctionResult::success();
		    });
		add("OverlayInput" + n + "Zoom", O, "Switch overlay channel " + n + " between PIP and fullscreen", false, "",
		    [ch](const FunctionCall &) {
			    OverlayChannel &o = ENGINE->overlay(ch);
			    ENGINE->setOverlayPosition(ch, !o.pip, o.x, o.y, o.w, o.h);
			    return FunctionResult::success();
		    });
		add("SetOverlayPosition" + n, O,
		    "Place overlay channel " + n +
			    ". Value = Fullscreen, PIP, a preset (TopRight, TopLeft, BottomRight, BottomLeft, Center, "
			    "LeftHalf, RightHalf, LowerThird, SmallTopRight, LargeRight) or x,y,w,h in percent",
		    false, "position", [ch](const FunctionCall &c) {
			    if (!ENGINE->setOverlayPositionByName(ch, c.value))
				    return FunctionResult::fail("Unknown position: " + c.value);
			    return FunctionResult::success();
		    });
		add("OverlayInput" + n + "Fullscreen", O, "Show overlay channel " + n + " fullscreen", false, "",
		    [ch](const FunctionCall &) {
			    ENGINE->setOverlayFullscreen(ch);
			    return FunctionResult::success();
		    });
		add("OverlayInput" + n + "PIP", O, "Show overlay channel " + n + " as picture-in-picture (last box used)",
		    false, "", [ch](const FunctionCall &) {
			    ENGINE->setOverlayPositionByName(ch, "PIP");
			    return FunctionResult::success();
		    });
	}
	add("OverlayInputAllOff", O, "Take every overlay channel out", false, "", [](const FunctionCall &) {
		ENGINE->overlayAllOff();
		return FunctionResult::success();
	});

	/* ---- bus faders and mutes (bus-sends.hpp); bus 0 = Master ---- */
	auto busOf = [](const QString &v) -> int {
		const QString t = v.trimmed().toUpper();
		if (t == "M" || t == "MASTER")
			return 0;
		if (t.size() == 1 && t[0] >= 'A' && t[0] <= 'E')
			return t[0].unicode() - 'A' + 1;
		return -1;
	};
	auto badBus = [](const QString &v) {
		return FunctionResult::fail(QStringLiteral("Bus '%1' doesn't exist: use M (Master) or A-E.").arg(v));
	};
	auto busVolume = [](int bus) {
		return [bus](const FunctionCall &c) {
			ENGINE->setBusVolume(bus, c.value.toDouble());
			return FunctionResult::success();
		};
	};
	auto busFade = [](int bus) {
		return [bus](const FunctionCall &c) {
			const QStringList p = c.value.split(',');
			ENGINE->fadeBusVolume(bus, p.value(0).toDouble(), p.value(1, "1000").toInt());
			return FunctionResult::success();
		};
	};
	auto busAudio = [](int bus, int mode) { /* mode: -1 toggle, 1 on (heard), 0 off (muted) */
		return [bus, mode](const FunctionCall &) {
			ENGINE->setBusMuted(bus, mode < 0 ? !ENGINE->busMuted(bus) : mode == 0);
			return FunctionResult::success();
		};
	};
	add("SetMasterVolume", A, "Set the Master fader 0-100", false, "0-100", busVolume(0));
	add("SetMasterVolumeFade", A, "Fade the Master fader. Value = 'level,ms'", false, "level,ms", busFade(0));
	add("MasterAudio", A, "Toggle Master mute", false, "", busAudio(0, -1));
	add("MasterAudioOn", A, "Unmute Master", false, "", busAudio(0, 1));
	add("MasterAudioOff", A, "Mute Master", false, "", busAudio(0, 0));
	for (int b = 1; b < kAudioBuses; b++) {
		const QString n = OpenMixEngine::busName(b);
		add("SetBus" + n + "Volume", A, "Set the bus " + n + " fader 0-100", false, "0-100", busVolume(b));
		add("SetBus" + n + "VolumeFade", A, "Fade the bus " + n + " fader. Value = 'level,ms'", false,
		    "level,ms", busFade(b));
		add("Bus" + n + "Audio", A, "Toggle bus " + n + " mute", false, "", busAudio(b, -1));
		add("Bus" + n + "AudioOn", A, "Unmute bus " + n, false, "", busAudio(b, 1));
		add("Bus" + n + "AudioOff", A, "Mute bus " + n, false, "", busAudio(b, 0));
	}
	for (int mode : {-1, 1, 0}) {
		const QString n = mode < 0 ? "BusXAudio" : mode == 1 ? "BusXAudioOn" : "BusXAudioOff";
		add(n, A, mode < 0 ? "Toggle the mute of bus Value (M, A-E)" : mode == 1 ? "Unmute bus Value (M, A-E)"
										   : "Mute bus Value (M, A-E)",
		    false, "M|A-E", [=](const FunctionCall &c) {
			    const int bus = busOf(c.value);
			    if (bus < 0)
				    return badBus(c.value);
			    return busAudio(bus, mode)(c);
		    });
	}
	add("SetBusXVolume", A, "Set the fader of a bus. Value = 'bus,level' (bus M or A-E, level 0-100)", false,
	    "bus,level", [=](const FunctionCall &c) {
		    const QStringList p = c.value.split(',');
		    const int bus = busOf(p.value(0));
		    if (bus < 0)
			    return badBus(p.value(0));
		    ENGINE->setBusVolume(bus, p.value(1).toDouble());
		    return FunctionResult::success();
	    });
	add("SetBusSend", A,
	    "Set Input's level to one bus. Value = 'bus,level' (bus M or A-E, level 0-100 on the fader's scale; "
	    "100 = the same as the input fader)",
	    true, "bus,level", [=](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    const QStringList p = c.value.split(',');
		    const int bus = busOf(p.value(0));
		    if (bus < 0)
			    return badBus(p.value(0));
		    if (!ENGINE->hasSendLevels(in->key))
			    return FunctionResult::fail(QStringLiteral("'%1' can't have its own level per bus (scenes, "
								       "Program and Mix inputs use the input fader only).")
							    .arg(in->title));
		    ENGINE->setSendLevel(in->key, bus, p.value(1).toDouble());
		    return FunctionResult::success();
	    });
	for (QString n : {"BusXSendToMaster", "BusXSendToMasterOn", "BusXSendToMasterOff"})
		add(n, A, "Not available: buses can't be sent into Master (send the inputs to M as well)", false, "",
		    [n](const FunctionCall &) {
			    return FunctionResult::fail(n + " is not available: a bus can't be sent into Master. "
							    "Send the inputs to M as well (each with its own level).");
		    });
	add("SoloPFL", A, "Toggle Input on the headphones (alias of Solo)", true, "",
	    [](const FunctionCall &c) { return FUNCTIONS.execute(FunctionCall{"Solo", c.input, c.value, {}, {}, {}, {}}); });
	add("SoloPFLOn", A, "Put Input on the headphones (alias of SoloOn)", true, "",
	    [](const FunctionCall &c) { return FUNCTIONS.execute(FunctionCall{"SoloOn", c.input, c.value, {}, {}, {}, {}}); });
	add("SoloPFLOff", A, "Take Input off the headphones (alias of SoloOff)", true, "",
	    [](const FunctionCall &c) { return FUNCTIONS.execute(FunctionCall{"SoloOff", c.input, c.value, {}, {}, {}, {}}); });
	add("LayerOnOff", L, "Toggle layer Value (1-10) of Input (alias of Layer)", true, "layer",
	    [](const FunctionCall &c) { return FUNCTIONS.execute(FunctionCall{"Layer", c.input, c.value, {}, {}, {}, {}}); });

	/* ---- calls (remote guests) ---- */
	const QString C = "Video Call";
	auto callInput = [](const FunctionCall &c) -> Input * {
		Input *in = inputOrPreview(c);
		return Calls::isCall(in) ? in : nullptr;
	};
	add("VideoCallAudioSource", C, "Return audio for the call Input. Value = Master, BusA..BusE (or A..E)", true,
	    "bus", [callInput](const FunctionCall &c) {
		    Input *in = callInput(c);
		    if (!in)
			    return FunctionResult::fail("Input is not a call");
		    QString v = c.value.trimmed().toUpper().remove("BUS");
		    int bus = v == "MASTER" || v.isEmpty() ? 0 : (v.size() == 1 && v[0] >= 'A' && v[0] <= 'E') ? v[0].unicode() - 'A' + 1 : -1;
		    if (bus < 0)
			    return FunctionResult::fail("Unknown bus: " + c.value);
		    Calls::Info ci = Calls::info(in);
		    ExternalOutput *o = ci.returnOutput.isEmpty() ? nullptr : OUTPUTS->byId(ci.returnOutput);
		    if (!o) {
			    Calls::createReturnFeed(in->key, "program", bus, false);
			    return FunctionResult::success();
		    }
		    obs_data_set_int(o->settings, "audio_bus", bus);
		    OUTPUTS->applySettings(o->id);
		    return FunctionResult::success();
	    });
	add("VideoCallVideoSource", C,
	    "Return video for the call Input. Value = Program (Output1), Clean (Output2), Preview (Output3), Multiview (Output4), an input, or None (stop)", true,
	    "feed", [callInput](const FunctionCall &c) {
		    Input *in = callInput(c);
		    if (!in)
			    return FunctionResult::fail("Input is not a call");
		    QString v = c.value.trimmed().toLower();
		    if (v == "none") {
			    Calls::setReturnArmed(in->key, false);
			    return FunctionResult::success();
		    }
		    /* Output1-4 = the vMix names Companion's call feedbacks use */
		    QString feed = v.isEmpty() || v == "output1" || v == "program" ? "program"
				   : v == "clean" || v == "output2"                 ? "clean"
				   : v == "preview" || v == "output3"               ? "preview"
				   : v == "multiview" || v == "output4"             ? "multiview"
										    : QString();
		    if (feed.isEmpty()) {
			    Input *src = ENGINE->resolveInput(c.value);
			    if (!src)
				    return FunctionResult::fail("Unknown feed: " + c.value);
			    feed = "input:" + src->key;
		    }
		    Calls::Info ci = Calls::info(in);
		    if (ci.returnOutput.isEmpty() || !OUTPUTS->byId(ci.returnOutput))
			    Calls::createReturnFeed(in->key, feed, 0, false);
		    else
			    OUTPUTS->setFeed(ci.returnOutput, feed);
		    return FunctionResult::success();
	    });
	add("VideoCallConnect", C, "(Re)connect the guest on the call Input and start its return feed", true, "",
	    [callInput](const FunctionCall &c) {
		    Input *in = callInput(c);
		    if (!in)
			    return FunctionResult::fail("Input is not a call");
		    Calls::reconnect(in->key);
		    Calls::setReturnArmed(in->key, true);
		    return FunctionResult::success();
	    });
	add("VideoCallReconnect", C, "Reconnect the guest on the call Input (alias of VideoCallConnect)", true, "",
	    [](const FunctionCall &c) {
		    return FUNCTIONS.execute(FunctionCall{"VideoCallConnect", c.input, c.value, {}, {}, {}, {}});
	    });
	add("VideoCallDisconnect", C, "Hang up the call Input (stop its return feed)", true, "",
	    [callInput](const FunctionCall &c) {
		    Input *in = callInput(c);
		    if (!in)
			    return FunctionResult::fail("Input is not a call");
		    Calls::hangUp(in->key);
		    return FunctionResult::success();
	    });

	add("ReplaceInput", I,
	    "Replace the source of Input, keeping its number, name, layers, triggers and audio. Value = another "
	    "input (its source moves over and that input is removed) or 'type:<obs source type>' for a new source",
	    true, "input or type:<id>", [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    if (Playlists::isList(in))
			    return FunctionResult::fail("A List input can't be replaced");
		    const QString key = in->key;
		    const QString v = c.value.trimmed();
		    if (v.startsWith("type:", Qt::CaseInsensitive)) {
			    QByteArray type = v.mid(5).trimmed().toUtf8();
			    OBSSourceAutoRelease src =
				    obs_source_create_private(type.constData(), in->title.toUtf8().constData(), nullptr);
			    if (!src)
				    return FunctionResult::fail("Unknown source type: " + v.mid(5));
			    return ENGINE->replaceInputSource(key, src, true) ? FunctionResult::success()
									      : FunctionResult::fail("Could not replace");
		    }
		    Input *from = ENGINE->resolveInput(v);
		    if (!from || from->key == key || Playlists::isList(from))
			    return FunctionResult::fail("Unknown input: " + v);
		    OBSSource src = from->source;
		    ENGINE->removeInput(from->key, true);
		    return ENGINE->replaceInputSource(key, src, false) ? FunctionResult::success()
								       : FunctionResult::fail("Could not replace");
	    });

	/* ---- layers ---- */
	add("SetLayer", L, "Value = 'layer,input' e.g. 1,5 puts input 5 on layer 1 of Input", true, "layer,input",
	    [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    QStringList p = c.value.split(',');
		    int layer = p.value(0).toInt() - 1;
		    Input *li = ENGINE->resolveInput(p.value(1));
		    ENGINE->setLayer(in->key, layer, li ? li->key : QString());
		    return FunctionResult::success();
	    });
	add("LayerOn", L, "Show layer Value (1-10) of Input", true, "layer", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->setLayerEnabled(in->key, c.value.toInt() - 1, true);
		return FunctionResult::success();
	});
	add("LayerOff", L, "Hide layer Value (1-10) of Input", true, "layer", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->setLayerEnabled(in->key, c.value.toInt() - 1, false);
		return FunctionResult::success();
	});
	add("Layer", L, "Toggle layer Value (1-10) of Input", true, "layer", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		int l = c.value.toInt() - 1;
		if (l < 0 || l >= kMaxLayers)
			return FunctionResult::fail("Bad layer");
		ENGINE->setLayerEnabled(in->key, l, !in->layers[l].enabled);
		return FunctionResult::success();
	});
	add("SetLayerRect", L, "Value = 'layer,x,y,w,h' in 0..1 canvas units", true, "layer,x,y,w,h",
	    [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    QStringList p = c.value.split(',');
		    if (p.size() < 5)
			    return FunctionResult::fail("Value must be layer,x,y,w,h");
		    ENGINE->setLayerRect(in->key, p[0].toInt() - 1, p[1].toDouble(), p[2].toDouble(),
					 p[3].toDouble(), p[4].toDouble());
		    return FunctionResult::success();
	    });

	/* ---- audio ---- */
	add("SetVolume", A, "Set Input volume 0-100", true, "0-100", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		ENGINE->setVolume(in->key, c.value.toDouble());
		return FunctionResult::success();
	});
	add("SetVolumeFade", A, "Fade Input volume. Value = 'level,ms'", true, "level,ms", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		QStringList p = c.value.split(',');
		ENGINE->fadeVolume(in->key, p.value(0).toDouble(), p.value(1, "1000").toInt());
		return FunctionResult::success();
	});
	add("AudioOn", A, "Unmute Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		ENGINE->setMuted(in->key, false);
		return FunctionResult::success();
	});
	add("AudioOff", A, "Mute Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		ENGINE->setMuted(in->key, true);
		return FunctionResult::success();
	});
	add("Audio", A, "Toggle mute of Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		ENGINE->setMuted(in->key, !ENGINE->isMuted(in->key));
		return FunctionResult::success();
	});
	add("AudioAuto", A, "Toggle audio follows video for Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		ENGINE->setAudioAlwaysOn(in->key, !in->audioAlwaysOn);
		return FunctionResult::success();
	});
	add("AudioAutoOn", A, "Audio follows video for Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		ENGINE->setAudioAlwaysOn(in->key, false);
		return FunctionResult::success();
	});
	add("AudioAutoOff", A, "Input audio always on (not following video)", true, "", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		ENGINE->setAudioAlwaysOn(in->key, true);
		return FunctionResult::success();
	});
	add("AutoGainOn", A, "Automatic gain on for Input (level target in Settings -> Audio)", true, "",
	    [](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    ENGINE->setAutoGain(in->key, true);
		    return FunctionResult::success();
	    });
	add("AutoGainOff", A, "Automatic gain off for Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		ENGINE->setAutoGain(in->key, false);
		return FunctionResult::success();
	});
	add("AutoGainToggle", A, "Toggle automatic gain for Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		ENGINE->setAutoGain(in->key, !in->autoGain);
		return FunctionResult::success();
	});
	add("NannyCamOn", I, "Input records a clip whenever it sees motion (nanny cam)", true, "",
	    [](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    Motion::setOn(in->key, true);
		    return FunctionResult::success();
	    });
	add("NannyCamOff", I, "Input stops recording on motion (a clip being recorded is saved)", true, "",
	    [](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    Motion::setOn(in->key, false);
		    return FunctionResult::success();
	    });
	add("NannyCamToggle", I, "Toggle recording on motion for Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		Motion::setOn(in->key, !in->motionRec);
		return FunctionResult::success();
	});
	add("SetGain", A, "Set Input's extra gain (before its filters). Value = 0 to 20 dB", true, "0-20",
	    [](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    bool ok = false;
		    const double db = c.value.trimmed().remove("dB", Qt::CaseInsensitive).toDouble(&ok);
		    if (!ok || db < 0 || db > InputTrim::kMaxDb)
			    return FunctionResult::fail("Value must be a gain from 0 to 20 dB");
		    if (!(obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO))
			    return FunctionResult::fail("This input has no audio");
		    ENGINE->setInputTrim(in->key, db);
		    return FunctionResult::success();
	    });
	auto setChannels = [](bool out) {
		return [out](const FunctionCall &c) {
			Input *in = inputOrProgram(c);
			if (!in)
				return noInput(c);
			const int mask = InputTrim::parseMask(c.value.toUtf8().constData());
			if (mask < 0)
				return FunctionResult::fail("Value must be L, R, LR (both) or None");
			if (!(obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO))
				return FunctionResult::fail("This input has no audio");
			ENGINE->setInputChannels(in->key, out ? in->chIn : mask, out ? mask : in->chOut);
			return FunctionResult::success();
		};
	};
	add("SetAudioChannelsIn", A,
	    "Which of Input's channels are used. Value = L (left only), R (right only), LR (both) or None", true,
	    "L/R/LR", setChannels(false));
	add("SetAudioChannelsOut", A,
	    "Which side of the stereo output Input goes to. Value = L, R, LR (both) or None", true, "L/R/LR",
	    setChannels(true));
	add("SetDucking", A,
	    "Set Input's ducking role. Value = Music (turned down while a Voice input talks), Voice "
	    "(turns the Music inputs down when it talks) or Off",
	    true, "Music/Voice/Off", [](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    const int role = Ducking::parseRole(c.value);
		    if (role < 0)
			    return FunctionResult::fail("Value must be Music, Voice or Off");
		    if (role != 0 && !(obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO))
			    return FunctionResult::fail("This input has no audio");
		    ENGINE->setDuckRole(in->key, (DuckRole)role);
		    return FunctionResult::success();
	    });
	add("DuckingOn", A, "Turn ducking on (Music inputs go down while a Voice input talks)", false, "",
	    [](const FunctionCall &) {
		    ENGINE->setDuckingEnabled(true);
		    return FunctionResult::success();
	    });
	add("DuckingOff", A, "Turn ducking off for every input (the roles are kept)", false, "", [](const FunctionCall &) {
		ENGINE->setDuckingEnabled(false);
		return FunctionResult::success();
	});
	add("DuckingToggle", A, "Toggle ducking on / off", false, "", [](const FunctionCall &) {
		ENGINE->setDuckingEnabled(!ENGINE->duckingEnabled());
		return FunctionResult::success();
	});
	add("SetDuckingAmount", A, "How far Music inputs go down while a Voice input talks. Value = dB (1-40)", false,
	    "dB", [](const FunctionCall &c) {
		    bool ok = false;
		    const double v = std::fabs(c.value.toDouble(&ok));
		    if (!ok || v < 1 || v > 40)
			    return FunctionResult::fail("Value must be a number of dB from 1 to 40");
		    OpenMixSettings &st = OpenMixSettings::get();
		    st.duckAmount = (int)std::lround(v);
		    st.save();
		    return FunctionResult::success();
	    });
	auto parseBus = [](const QString &v, int &bus) -> bool {
		bus = OpenMixEngine::busIndex(v.isEmpty() ? QStringLiteral("M") : v);
		return bus >= 0;
	};
	static const QString busErr =
		QStringLiteral("Bus must be M or A-E (Tallyfox has Master + 5 buses: OBS has 6 audio tracks)");
	add("AudioBusOn", A, "Route Input to an audio bus. Value = M, A, B, C, D or E", true, "M/A-E",
	    [parseBus](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    int bus;
		    if (!parseBus(c.value, bus))
			    return FunctionResult::fail(busErr);
		    ENGINE->setAudioBus(in->key, bus, true);
		    return FunctionResult::success();
	    });
	add("AudioBusOff", A, "Remove Input from an audio bus. Value = M, A, B, C, D or E", true, "M/A-E",
	    [parseBus](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    int bus;
		    if (!parseBus(c.value, bus))
			    return FunctionResult::fail(busErr);
		    ENGINE->setAudioBus(in->key, bus, false);
		    return FunctionResult::success();
	    });
	add("AudioBus", A, "Toggle Input on an audio bus. Value = M, A, B, C, D or E", true, "M/A-E",
	    [parseBus](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    int bus;
		    if (!parseBus(c.value, bus))
			    return FunctionResult::fail(busErr);
		    ENGINE->setAudioBus(in->key, bus, !(in->audioBuses & (1u << bus)));
		    return FunctionResult::success();
	    });
	add("SetAudioBuses", A, "Set every bus of Input at once. Value = e.g. M,A or A+C or none", true, "M,A,...",
	    [](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    uint32_t mask = 0;
		    if (c.value.trimmed().toLower() != "none") {
			    for (const QString &b : c.value.split(QRegularExpression("[,+ ;|]"), Qt::SkipEmptyParts)) {
				    int bus = OpenMixEngine::busIndex(b);
				    if (bus < 0)
					    return FunctionResult::fail(busErr);
				    mask |= 1u << bus;
			    }
		    }
		    ENGINE->setAudioBuses(in->key, mask);
		    return FunctionResult::success();
	    });
	add("SetBalance", A, "Set Input balance -1..1", true, "-1..1", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		obs_source_set_balance_value(in->source, (float)((c.value.toDouble() + 1.0) / 2.0));
		return FunctionResult::success();
	});
	add("SetAudioDelay", A, "Set Input audio sync offset (ms)", true, "ms", [](const FunctionCall &c) {
		Input *in = inputOrProgram(c);
		if (!in)
			return noInput(c);
		InputDelay::setAudioMs(in->source, c.value.toInt());
		return FunctionResult::success();
	});
	add("OverlayAudio", A, "Input's audio on overlay channels. Value = on, off or toggle (empty = toggle)", true,
	    "on|off|toggle", [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    const QString v = c.value.trimmed().toLower();
		    const bool on = v == "on" || v == "1" || v == "true" ? true
				    : v == "off" || v == "0" || v == "false" ? false
									      : !in->overlayAudio;
		    ENGINE->setOverlayAudio(in->key, on);
		    return FunctionResult::success();
	    });
	add("SetVideoDelay", A, "Delay Input's picture by Value ms (0 = off, up to 10000)", true, "ms",
	    [](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    InputDelay::setVideoMs(in->source, c.value.toInt());
		    return FunctionResult::success();
	    });
	add("SetFrameDelay", A, "Delay Input's picture by Value frames (vMix name; 0 = off)", true, "frames",
	    [](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    InputDelay::setVideoMs(in->source, InputDelay::framesToMs(c.value.toInt()));
		    return FunctionResult::success();
	    });
	add("SetInputDelay", A, "Delay Input's picture and sound together by Value ms (0 = off)", true, "ms",
	    [](const FunctionCall &c) {
		    Input *in = inputOrProgram(c);
		    if (!in)
			    return noInput(c);
		    InputDelay::setVideoMs(in->source, c.value.toInt());
		    InputDelay::setAudioMs(in->source, c.value.toInt());
		    return FunctionResult::success();
	    });

	/* ---- headphones / monitoring ---- */
	auto headphoneTarget = [](const FunctionCall &c, QString &target) -> bool {
		if (!c.input.isEmpty()) {
			Input *in = ENGINE->resolveInput(c.input);
			if (!in)
				return false;
			target = "input:" + in->key;
			return true;
		}
		QString v = c.value.trimmed();
		if (v.isEmpty() || v.compare("off", Qt::CaseInsensitive) == 0) {
			target.clear();
			return true;
		}
		int bus = OpenMixEngine::busIndex(v);
		if (bus < 0)
			return false;
		target = QStringLiteral("bus:%1").arg(bus);
		return true;
	};
	add("HeadphonesListen", A,
	    "Listen on the headphones (OBS monitoring device). Value = M or A-E for a bus, or give Input to "
	    "solo it pre-fader (heard even when off air). Value off stops.",
	    false, "M|A-E|off", [headphoneTarget](const FunctionCall &c) {
		    QString t;
		    if (!headphoneTarget(c, t))
			    return FunctionResult::fail("Give Input, or Value M, A-E or off");
		    AUDIOMON->listen(t);
		    return FunctionResult::success("Headphones: " + AUDIOMON->describe());
	    });
	add("HeadphonesToggle", A, "Like HeadphonesListen, but switches off if already listening to it", false,
	    "M|A-E", [headphoneTarget](const FunctionCall &c) {
		    QString t;
		    if (!headphoneTarget(c, t))
			    return FunctionResult::fail("Give Input, or Value M or A-E");
		    AUDIOMON->toggle(t);
		    return FunctionResult::success("Headphones: " + AUDIOMON->describe());
	    });
	/* vMix names: Solo puts an input on the headphones (here: pre-fader), several can be on */
	add("Solo", A, "Toggle Input on the headphones (pre-fader; several inputs can be on)", true, "",
	    [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    AUDIOMON->toggle("input:" + in->key);
		    return FunctionResult::success("Headphones: " + AUDIOMON->describe());
	    });
	add("SoloOn", A, "Put Input on the headphones (pre-fader)", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		AUDIOMON->setListening("input:" + in->key, true);
		return FunctionResult::success("Headphones: " + AUDIOMON->describe());
	});
	add("SoloOff", A, "Take Input off the headphones", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		AUDIOMON->setListening("input:" + in->key, false);
		return FunctionResult::success("Headphones: " + AUDIOMON->describe());
	});
	add("SoloAllOff", A, "Take everything off the headphones", false, "", [](const FunctionCall &) {
		AUDIOMON->off();
		return FunctionResult::success();
	});
	auto busSolo = [](int mode) {
		return [mode](const FunctionCall &c) {
			int bus = OpenMixEngine::busIndex(c.value);
			if (bus < 0)
				return FunctionResult::fail("Value must be M or A-E");
			QString t = QStringLiteral("bus:%1").arg(bus);
			if (mode == 0)
				AUDIOMON->toggle(t);
			else
				AUDIOMON->setListening(t, mode > 0);
			return FunctionResult::success("Headphones: " + AUDIOMON->describe());
		};
	};
	add("BusXSolo", A, "Toggle bus Value (M, A-E) on the headphones", false, "M|A-E", busSolo(0));
	add("BusXSoloOn", A, "Put bus Value (M, A-E) on the headphones", false, "M|A-E", busSolo(1));
	add("BusXSoloOff", A, "Take bus Value (M, A-E) off the headphones", false, "M|A-E", busSolo(-1));
	add("HeadphonesOff", A, "Stop listening on the headphones", false, "", [](const FunctionCall &) {
		AUDIOMON->off();
		return FunctionResult::success();
	});
	add("SetHeadphonesDevice", A,
	    "Headphone device (OBS's audio monitoring device, for every input and bus). Value = the device's "
	    "name (or part of it) or its id",
	    false, "device name", [](const FunctionCall &c) {
		    const QString want = c.value.trimmed();
		    const auto devs = AudioMonitor::devices();
		    for (int pass = 0; pass < 3; pass++)
			    for (const auto &d : devs) {
				    const bool hit = pass == 0   ? d.second == want
						     : pass == 1 ? d.first.compare(want, Qt::CaseInsensitive) == 0
								 : d.first.contains(want, Qt::CaseInsensitive);
				    if (hit && !want.isEmpty()) {
					    AUDIOMON->setDevice(d.first, d.second);
					    return FunctionResult::success();
				    }
			    }
		    return FunctionResult::fail("No headphone device matches \"" + want + "\"");
	    });
	add("SetHeadphonesVolume", A, "Headphone level 0-100", false, "0-100", [](const FunctionCall &c) {
		AUDIOMON->setVolume((float)std::clamp(c.value.toDouble(), 0.0, 100.0) / 100.0f);
		return FunctionResult::success();
	});

	/* ---- media ---- */
	add("Play", M, "Play Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaPlay(in->key);
		return FunctionResult::success();
	});
	add("Pause", M, "Pause Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaPause(in->key);
		return FunctionResult::success();
	});
	add("PlayPause", M, "Toggle play/pause on Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaPlayPause(in->key);
		return FunctionResult::success();
	});
	add("Restart", M, "Restart Input from the beginning", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaRestart(in->key);
		return FunctionResult::success();
	});
	add("Stop", M, "Stop Input playback", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaStop(in->key);
		return FunctionResult::success();
	});
	add("Loop", M, "Toggle looping of Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaSetLoop(in->key, !in->loop);
		return FunctionResult::success();
	});
	add("LoopOn", M, "Loop Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaSetLoop(in->key, true);
		return FunctionResult::success();
	});
	add("LoopOff", M, "Stop looping Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaSetLoop(in->key, false);
		return FunctionResult::success();
	});
	add("SetPosition", M, "Seek Input to Value milliseconds", true, "ms", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaSeek(in->key, c.value.toLongLong());
		return FunctionResult::success();
	});
	add("NextItem", M, "Next playlist item of Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaNext(in->key);
		return FunctionResult::success();
	});
	add("PreviousItem", M, "Previous playlist item of Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		ENGINE->mediaPrevious(in->key);
		return FunctionResult::success();
	});

	/* ---- jingle pad (Input empty = the first pad) ---- */
	auto padOf = [](const FunctionCall &c) -> Input * {
		Input *in = c.input.isEmpty() ? Jingles::first() : ENGINE->resolveInput(c.input);
		return Jingles::isPad(in) ? in : nullptr;
	};
	auto noPad = [](const FunctionCall &c) {
		return FunctionResult::fail(c.input.isEmpty() ? QStringLiteral("There is no jingle pad")
							      : QStringLiteral("Input %1 is not a jingle pad").arg(c.input));
	};
	add("PlayJingle", M, "Jingle pad: play pad Value (number from 1, or its name); again stops it", true, "1",
	    [=](const FunctionCall &c) {
		    Input *in = padOf(c);
		    if (!in)
			    return noPad(c);
		    const int slot = Jingles::findSlot(in, c.value);
		    if (slot < 0)
			    return FunctionResult::fail("No jingle " + c.value);
		    QString err;
		    return Jingles::play(in->key, slot, &err) ? FunctionResult::success() : FunctionResult::fail(err);
	    });
	add("StopJingles", M, "Jingle pad: stop the jingle playing", true, "", [=](const FunctionCall &c) {
		Input *in = padOf(c);
		if (!in)
			return noPad(c);
		Jingles::stop(in->key);
		return FunctionResult::success();
	});
	add("SetJingle", M, "Jingle pad: put a file on a pad: Value=number,file (empty file clears the pad)", true,
	    "1,/path/to/sting.wav", [=](const FunctionCall &c) {
		    Input *in = padOf(c);
		    if (!in)
			    return noPad(c);
		    const qsizetype comma = c.value.indexOf(',');
		    bool ok = false;
		    const int n = c.value.left(comma).trimmed().toInt(&ok);
		    if (comma < 0 || !ok || n < 1 || n > Jingles::kSlots)
			    return FunctionResult::fail(QStringLiteral("Value needs number,file (pads 1 to %1)").arg(Jingles::kSlots));
		    const QString file = c.value.mid(comma + 1).trimmed();
		    if (!file.isEmpty() && !QFileInfo(file).isFile())
			    return FunctionResult::fail("File not found: " + file);
		    Jingles::setSlot(in->key, n - 1, {file, QString()});
		    return FunctionResult::success();
	    });

	/* ---- Instant replay ---- */
	auto replayOf = [](const FunctionCall &c) -> Input * {
		if (!c.input.isEmpty()) {
			Input *in = ENGINE->resolveInput(c.input);
			return Replay::isReplay(in) ? in : nullptr;
		}
		for (int i = 0; i < ENGINE->inputCount(); i++)
			if (Replay::isReplay(ENGINE->inputAt(i)))
				return ENGINE->inputAt(i);
		return nullptr;
	};
	auto noReplay = [](const FunctionCall &c) {
		return FunctionResult::fail(c.input.isEmpty() ? QStringLiteral("There is no Instant replay input")
							      : QStringLiteral("Input %1 is not an Instant replay").arg(c.input));
	};
	add("Replay", M,
	    "Instant replay: show the last seconds again (Value = seconds, empty = the input's own setting; "
	    "Input empty = the first replay)",
	    true, "seconds", [=](const FunctionCall &c) {
		    Input *in = replayOf(c);
		    if (!in)
			    return noReplay(c);
		    QString err;
		    const int secs = c.value.trimmed().isEmpty() ? -1 : c.value.toInt();
		    return Replay::replay(in->key, secs, -1, &err) ? FunctionResult::success() : FunctionResult::fail(err);
	    });
	add("ReplayAgain", M, "Instant replay: play the last replay again", true, "", [=](const FunctionCall &c) {
		Input *in = replayOf(c);
		if (!in)
			return noReplay(c);
		return Replay::again(in->key) ? FunctionResult::success() : FunctionResult::fail("No replay yet");
	});
	add("ReplaySpeed", M, "Instant replay: speed in percent (100 = real time, 50 = half speed)", true, "percent",
	    [=](const FunctionCall &c) {
		    Input *in = replayOf(c);
		    if (!in)
			    return noReplay(c);
		    Replay::Options o = Replay::options(in);
		    o.speed = std::clamp(c.value.toInt(), 10, 200);
		    Replay::setOptions(in->key, o);
		    return FunctionResult::success();
	    });
	add("ReplayLength", M, "Instant replay: how many seconds a replay shows", true, "seconds",
	    [=](const FunctionCall &c) {
		    Input *in = replayOf(c);
		    if (!in)
			    return noReplay(c);
		    Replay::Options o = Replay::options(in);
		    o.lengthSec = std::clamp(c.value.toInt(), 1, 600);
		    Replay::setOptions(in->key, o);
		    return FunctionResult::success();
	    });

	/* ---- List inputs ---- */
	auto listOf = [](const FunctionCall &c, Input *&in) -> bool {
		in = inputOrPreview(c);
		return in && Playlists::isList(in);
	};
	auto notList = [](const FunctionCall &c, Input *in) {
		return in ? FunctionResult::fail(QStringLiteral("Input %1 is not a List").arg(in->title)) : noInput(c);
	};
	auto itemIndex = [](const FunctionCall &c, Input *in, int &i) -> bool {
		bool ok = false;
		i = c.value.toInt(&ok) - 1;
		return ok && i >= 0 && i < PLAYLISTS->count(in->key);
	};
	add("ListAdd", M, "Add the file (or a folder's files) Value to the end of List Input", true, "path",
	    [=](const FunctionCall &c) {
		    Input *in = nullptr;
		    if (!listOf(c, in))
			    return notList(c, in);
		    const int before = PLAYLISTS->count(in->key);
		    PLAYLISTS->addFiles(in->key, {c.value.trimmed()});
		    return PLAYLISTS->count(in->key) > before
				   ? FunctionResult::success()
				   : FunctionResult::fail("No video or music file at " + c.value.trimmed());
	    });
	add("ListRemove", M, "Remove item Value (1-based) from List Input", true, "index", [=](const FunctionCall &c) {
		Input *in = nullptr;
		int i = -1;
		if (!listOf(c, in))
			return notList(c, in);
		if (!itemIndex(c, in, i))
			return FunctionResult::fail("No item " + c.value);
		PLAYLISTS->removeAt(in->key, i);
		return FunctionResult::success();
	});
	add("ListRemoveAll", M, "Remove every item from List Input", true, "", [=](const FunctionCall &c) {
		Input *in = nullptr;
		if (!listOf(c, in))
			return notList(c, in);
		PLAYLISTS->clear(in->key);
		return FunctionResult::success();
	});
	add("SelectIndex", M, "Play item Value (1-based) of List Input", true, "index", [=](const FunctionCall &c) {
		Input *in = nullptr;
		int i = -1;
		if (!listOf(c, in))
			return notList(c, in);
		if (!itemIndex(c, in, i))
			return FunctionResult::fail("No item " + c.value);
		PLAYLISTS->select(in->key, i, true);
		return FunctionResult::success();
	});
	struct CheckFn {
		const char *name;
		const char *desc;
		int mode; /* 1 on, 0 off, -1 toggle */
	};
	static const CheckFn checks[] = {
		{"ListItemOn", "Check item Value (1-based) of List Input, so it plays", 1},
		{"ListItemOff", "Uncheck item Value (1-based) of List Input, so it is skipped", 0},
		{"ListItemToggle", "Check / uncheck item Value (1-based) of List Input", -1},
	};
	for (const CheckFn &f : checks) {
		const int mode = f.mode;
		add(f.name, M, f.desc, true, "index", [=](const FunctionCall &c) {
			Input *in = nullptr;
			int i = -1;
			if (!listOf(c, in))
				return notList(c, in);
			if (!itemIndex(c, in, i))
				return FunctionResult::fail("No item " + c.value);
			const bool on = mode < 0 ? !PLAYLISTS->items(in->key)[i].on : mode == 1;
			PLAYLISTS->setChecked(in->key, i, on);
			return FunctionResult::success();
		});
	}
	struct AutoFn {
		const char *name;
		const char *desc;
		bool first;
		int mode;
	};
	static const AutoFn autos[] = {
		{"AutoPlayNext", "Toggle Auto Next of List Input (play the next checked item when a clip ends)", false, -1},
		{"AutoPlayNextOn", "Turn Auto Next of List Input on", false, 1},
		{"AutoPlayNextOff", "Turn Auto Next of List Input off", false, 0},
		{"AutoPlayFirst", "Toggle Auto First of List Input (start from the first checked item when it goes to output)",
		 true, -1},
		{"AutoPlayFirstOn", "Turn Auto First of List Input on", true, 1},
		{"AutoPlayFirstOff", "Turn Auto First of List Input off", true, 0},
	};
	for (const AutoFn &f : autos) {
		const bool first = f.first;
		const int mode = f.mode;
		add(f.name, M, f.desc, true, "", [=](const FunctionCall &c) {
			Input *in = nullptr;
			if (!listOf(c, in))
				return notList(c, in);
			const bool cur = first ? PLAYLISTS->autoFirst(in->key) : PLAYLISTS->autoNext(in->key);
			const bool on = mode < 0 ? !cur : mode == 1;
			if (first)
				PLAYLISTS->setAutoFirst(in->key, on);
			else
				PLAYLISTS->setAutoNext(in->key, on);
			return FunctionResult::success();
		});
	}

	/* ---- titles / data ---- */
	add("SetText", S, "Set the text of a text Input (titles: SelectedName=Headline.Text or SelectedIndex)", true,
	    "text", [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    if (TitleSource::isTitle(in->source))
			    return titleField(in, c, [&](TitleElement &e) { e.text = c.value; });
		    return setSetting(in, "text", c.value);
	    });
	auto visibility = [this, S](const char *name, const char *desc, int mode) {
		add(name, S, desc, true, "", [mode](const FunctionCall &c) {
			Input *in = inputOrPreview(c);
			if (!in)
				return noInput(c);
			return titleField(in, c, [mode](TitleElement &e) { e.visible = mode < 0 ? !e.visible : mode > 0; });
		});
	};
	visibility("SetTextVisibleOn", "Show a title field (SelectedName / SelectedIndex)", 1);
	visibility("SetTextVisibleOff", "Hide a title field (SelectedName / SelectedIndex)", 0);
	visibility("SetTextVisible", "Show or hide a title field (toggle)", -1);
	visibility("SetImageVisibleOn", "Show a title image (SelectedName / SelectedIndex)", 1);
	visibility("SetImageVisibleOff", "Hide a title image (SelectedName / SelectedIndex)", 0);
	visibility("SetImageVisible", "Show or hide a title image (toggle)", -1);
	add("TitleBeginAnimation", S, "Play a title's animation: Value=TransitionIn or TransitionOut", true,
	    "TransitionIn", [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    if (!TitleSource::isTitle(in->source))
			    return FunctionResult::fail("Input is not a designed title.");
		    TitleSource::beginAnimation(in->source, !c.value.contains("out", Qt::CaseInsensitive));
		    return FunctionResult::success();
	    });
	auto countdownFn = [this, S](const char *name, const char *desc, TitleSource::Countdown cmd, const char *hint) {
		add(name, S, desc, true, hint, [cmd](const FunctionCall &c) {
			Input *in = inputOrPreview(c);
			if (!in)
				return noInput(c);
			if (!TitleSource::isTitle(in->source))
				return FunctionResult::fail("Input is not a designed title.");
			int el = -1;
			if (!c.selectedName.isEmpty() || !c.selectedIndex.isEmpty()) {
				const TitleDoc d = TitleSource::doc(in->source);
				el = d.findField(c.selectedName, QString());
				if (el < 0 && !c.selectedIndex.isEmpty()) {
					/* index among countdowns */
					int want = c.selectedIndex.toInt(), n = 0;
					for (int i = 0; i < (int)d.elements.size(); i++)
						if (d.elements[i].type == TitleElement::Type::Countdown && n++ == want)
							el = i;
				}
				if (el < 0)
					return FunctionResult::fail("No such countdown in the title.");
			}
			qint64 ms = 0;
			if (cmd == TitleSource::Countdown::Set) {
				/* hh:mm:ss, mm:ss or seconds */
				const QStringList parts = c.value.trimmed().split(':');
				qint64 secs = 0;
				for (const QString &p : parts)
					secs = secs * 60 + p.toLongLong();
				ms = secs * 1000;
			} else if (cmd == TitleSource::Countdown::Adjust) {
				ms = (qint64)(c.value.toDouble() * 1000);
			}
			if (!TitleSource::countdown(in->source, el, cmd, ms))
				return FunctionResult::fail("The title has no countdown.");
			return FunctionResult::success();
		});
	};
	/* ---- scoreboards (Input empty = the first scoreboard) ---- */
	auto board = [](const FunctionCall &c) -> Input * {
		Input *in = c.input.isEmpty() ? Scoreboard::first() : ENGINE->resolveInput(c.input);
		return Scoreboard::isScoreboard(in) ? in : nullptr;
	};
	auto noBoard = [](const FunctionCall &c) {
		return FunctionResult::fail(c.input.isEmpty() ? QStringLiteral("There is no scoreboard")
							      : QStringLiteral("Input %1 is not a scoreboard").arg(c.input));
	};
	auto teamOf = [](const QString &v) {
		const QString t = v.trimmed().toLower();
		return t == "2" || t == "away" || t == "b" ? 2 : t == "1" || t == "home" || t == "a" ? 1 : 0;
	};
	add("ScoreAdd", S, "Scoreboard: add points: Value=team,points (team 1/Home or 2/Away; points default 1, negative to take away)",
	    true, "1,1", [=](const FunctionCall &c) {
		    Input *in = board(c);
		    if (!in)
			    return noBoard(c);
		    const QStringList p = c.value.split(',');
		    const int team = teamOf(p.value(0));
		    const int pts = p.size() > 1 ? p.value(1).trimmed().toInt() : 1;
		    if (!team)
			    return FunctionResult::fail("Value needs the team: 1 or 2 (Home or Away)");
		    Scoreboard::addScore(in, team, pts);
		    return FunctionResult::success();
	    });
	add("SetScore", S, "Scoreboard: set a score: Value=team,score", true, "1,0", [=](const FunctionCall &c) {
		Input *in = board(c);
		if (!in)
			return noBoard(c);
		const QStringList p = c.value.split(',');
		const int team = teamOf(p.value(0));
		if (!team || p.size() < 2)
			return FunctionResult::fail("Value needs team,score (e.g. 1,3)");
		Scoreboard::setScore(in, team, p.value(1).trimmed().toInt());
		return FunctionResult::success();
	});
	add("SetTeamName", S, "Scoreboard: name a team: Value=team,name", true, "1,HOME", [=](const FunctionCall &c) {
		Input *in = board(c);
		if (!in)
			return noBoard(c);
		const qsizetype comma = c.value.indexOf(',');
		const int team = teamOf(c.value.left(comma));
		if (!team || comma < 0)
			return FunctionResult::fail("Value needs team,name (e.g. 2,Tigers)");
		return Scoreboard::setTeam(in, team, c.value.mid(comma + 1).trimmed())
			       ? FunctionResult::success()
			       : FunctionResult::fail("The scoreboard has no team name field");
	});
	add("NextPeriod", S, "Scoreboard: next period (1st -> 2nd, Q1 -> Q2); Value=-1 goes back", true, "1",
	    [=](const FunctionCall &c) {
		    Input *in = board(c);
		    if (!in)
			    return noBoard(c);
		    const int d = c.value.trimmed().isEmpty() ? 1 : c.value.toInt();
		    return Scoreboard::nextPeriod(in, d == 0 ? 1 : d) ? FunctionResult::success()
								      : FunctionResult::fail("The scoreboard has no Period field");
	    });
	add("SetPeriod", S, "Scoreboard: set the period text (Value=2nd, OT, Half time…)", true, "1st",
	    [=](const FunctionCall &c) {
		    Input *in = board(c);
		    if (!in)
			    return noBoard(c);
		    return Scoreboard::setPeriod(in, c.value.trimmed()) ? FunctionResult::success()
									: FunctionResult::fail("The scoreboard has no Period field");
	    });
	add("ResetScoreboard", S, "Scoreboard: scores to 0, first period, clock back to its start", true, "",
	    [=](const FunctionCall &c) {
		    Input *in = board(c);
		    if (!in)
			    return noBoard(c);
		    Scoreboard::reset(in);
		    return FunctionResult::success();
	    });

	/* data sources, vMix style: Value=Name[,Table][,Row] (row from 0) */
	auto dsFn = [this, S](const char *name, const char *desc, int mode) {
		add(name, S, desc, false, "Name,Table,Row", [mode](const FunctionCall &c) {
			const QStringList p = c.value.split(',');
			DataSource *ds = DATASOURCES->byName(p.value(0).trimmed());
			if (!ds)
				return FunctionResult::fail("No data source named " + p.value(0).trimmed());
			switch (mode) {
			case 0: {
				bool ok = false;
				const int row = p.value(p.size() >= 3 ? 2 : 1).trimmed().toInt(&ok);
				if (!ok)
					return FunctionResult::fail("Value needs a row number: Name,Table,Row");
				DATASOURCES->selectRow(ds, row);
				break;
			}
			case 1: DATASOURCES->nextRow(ds, 1); break;
			case 2: DATASOURCES->nextRow(ds, -1); break;
			case 3: DATASOURCES->setAutoNext(ds, true); break;
			case 4: DATASOURCES->setAutoNext(ds, false); break;
			case 5: DATASOURCES->setAutoNext(ds, !ds->autoNext); break;
			case 6:
				ds->lastData.clear();
				DATASOURCES->reload(ds);
				break;
			}
			return FunctionResult::success();
		});
	};
	/* audio tools: Value = NoiseSuppression, Gate, EQ, Compressor or Limiter */
	auto audioToolFn = [this, S](const char *name, const char *desc, int mode) {
		add(name, S, desc, true, "Compressor", [mode](const FunctionCall &c) {
			Input *in = inputOrPreview(c);
			if (!in)
				return noInput(c);
			AudioTools::Tool t;
			if (!AudioTools::toolFromName(c.value, t))
				return FunctionResult::fail("Value must be NoiseSuppression, Gate, EQ, Compressor or Limiter.");
			AudioTools::setOn(in->source, t, mode < 0 ? !AudioTools::isOn(in->source, t) : mode == 1);
			ENGINE->notifyAudioToolsChanged();
			return FunctionResult::success();
		});
	};
	audioToolFn("AudioToolOn", "Turn on an input's audio tool (Value = NoiseSuppression, Gate, EQ, Compressor, Limiter)", 1);
	audioToolFn("AudioToolOff", "Turn off an input's audio tool (Value = NoiseSuppression, Gate, EQ, Compressor, Limiter)", 0);
	audioToolFn("AudioToolOnOff", "Toggle an input's audio tool (Value = NoiseSuppression, Gate, EQ, Compressor, Limiter)", -1);
	/* PTZ cameras (VISCA): Value = speed 0-1, or the preset number */
	auto ptzFn = [this, S](const char *name, const char *desc, std::function<void(const QString &, const QString &)> fn) {
		add(name, S, desc, true, "", [fn](const FunctionCall &c) {
			Input *in = inputOrPreview(c);
			if (!in)
				return noInput(c);
			if (!PTZ->camera(in->key))
				return FunctionResult::fail("Input has no PTZ camera set up (tile menu → PTZ Camera…).");
			fn(in->key, c.value.trimmed());
			return FunctionResult::success();
		});
	};
	auto spd = [](const QString &v) {
		bool ok = false;
		const double d = v.toDouble(&ok);
		return ok ? std::clamp(d, 0.0, 1.0) : -1.0;
	};
	using PD = Ptz::Dir;
	const struct {
		const char *n;
		PD d;
	} ptzDirs[] = {{"PTZMoveUp", PD::Up},           {"PTZMoveDown", PD::Down},       {"PTZMoveLeft", PD::Left},
		       {"PTZMoveRight", PD::Right},     {"PTZMoveUpLeft", PD::UpLeft},   {"PTZMoveUpRight", PD::UpRight},
		       {"PTZMoveDownLeft", PD::DownLeft}, {"PTZMoveDownRight", PD::DownRight}};
	for (const auto &d : ptzDirs) {
		const PD dir = d.d;
		ptzFn(d.n, "Move a PTZ camera until PTZMoveStop (Value = speed 0-1)",
		      [dir, spd](const QString &k, const QString &v) { PTZ->move(k, dir, spd(v)); });
	}
	ptzFn("PTZMoveStop", "Stop a PTZ camera moving", [](const QString &k, const QString &) { PTZ->move(k, PD::Stop); });
	ptzFn("PTZZoomIn", "Zoom a PTZ camera in until PTZZoomStop (Value = speed 0-1)",
	      [spd](const QString &k, const QString &v) { PTZ->zoom(k, 1, spd(v)); });
	ptzFn("PTZZoomOut", "Zoom a PTZ camera out until PTZZoomStop (Value = speed 0-1)",
	      [spd](const QString &k, const QString &v) { PTZ->zoom(k, -1, spd(v)); });
	ptzFn("PTZZoomStop", "Stop a PTZ camera zooming", [](const QString &k, const QString &) { PTZ->zoom(k, 0); });
	ptzFn("PTZFocusAuto", "Turn on a PTZ camera's auto focus", [](const QString &k, const QString &) { PTZ->focusAuto(k, true); });
	ptzFn("PTZFocusManual", "Turn off a PTZ camera's auto focus", [](const QString &k, const QString &) { PTZ->focusAuto(k, false); });
	ptzFn("PTZFocusNear", "Focus a PTZ camera nearer until PTZFocusStop (Value = speed 0-1)",
	      [spd](const QString &k, const QString &v) { PTZ->focus(k, -1, spd(v)); });
	ptzFn("PTZFocusFar", "Focus a PTZ camera further until PTZFocusStop (Value = speed 0-1)",
	      [spd](const QString &k, const QString &v) { PTZ->focus(k, 1, spd(v)); });
	ptzFn("PTZFocusStop", "Stop a PTZ camera focusing", [](const QString &k, const QString &) { PTZ->focus(k, 0); });
	ptzFn("PTZHome", "Send a PTZ camera to its home position", [](const QString &k, const QString &) { PTZ->home(k); });
	ptzFn("PTZRecallPreset", "Move a PTZ camera to a preset (Value = preset number)",
	      [](const QString &k, const QString &v) { PTZ->recallPreset(k, v.toInt()); });
	ptzFn("PTZStorePreset", "Save a PTZ camera's position as a preset (Value = preset number)",
	      [](const QString &k, const QString &v) { PTZ->storePreset(k, v.toInt()); });
	dsFn("DataSourceSelectRow", "Select a data source row: Value=Name,Table,Row (row from 0)", 0);
	dsFn("DataSourceNextRow", "Next row of a data source: Value=Name,Table", 1);
	dsFn("DataSourcePreviousRow", "Previous row of a data source: Value=Name,Table", 2);
	dsFn("DataSourceAutoNextOn", "Step through the rows automatically: Value=Name,Table", 3);
	dsFn("DataSourceAutoNextOff", "Stop stepping through the rows: Value=Name,Table", 4);
	dsFn("DataSourceAutoNextOnOff", "Toggle stepping through the rows: Value=Name,Table", 5);
	dsFn("DataSourcePlay", "Step through the rows automatically: Value=Name,Table", 3);
	dsFn("DataSourcePause", "Stop stepping through the rows: Value=Name,Table", 4);
	dsFn("DataSourcePlayPause", "Toggle stepping through the rows: Value=Name,Table", 5);
	dsFn("DataSourceReload", "Read a data source again now: Value=Name", 6);
	countdownFn("StartCountdown", "Start a title's countdown", TitleSource::Countdown::Start, "");
	countdownFn("StopCountdown", "Stop a title's countdown and reset it", TitleSource::Countdown::Stop, "");
	countdownFn("PauseCountdown", "Pause or resume a title's countdown", TitleSource::Countdown::Pause, "");
	countdownFn("SetCountdown", "Set a title's countdown time (Value=hh:mm:ss)", TitleSource::Countdown::Set,
		    "00:05:00");
	countdownFn("ChangeCountdown", "Change a title's countdown time (Value=hh:mm:ss)",
		    TitleSource::Countdown::Set, "00:05:00");
	countdownFn("AdjustCountdown", "Add seconds to a title's countdown (Value=seconds, negative to take away)",
		    TitleSource::Countdown::Adjust, "30");
	add("SetImage", S, "Set file of an image/media Input", true, "path or URL", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		if (TitleSource::isTitle(in->source))
			return titleField(in, c, [&](TitleElement &e) { e.image = c.value; });
		QString t = in->typeId();
		if (t == "ffmpeg_source")
			return setSetting(in, "local_file", c.value);
		if (t == "browser_source")
			return setSetting(in, "url", c.value);
		return setSetting(in, "file", c.value);
	});
	add("SetUrl", S, "Set URL of a browser Input", true, "URL", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		return setSetting(in, "url", c.value);
	});
	add("SetColor", S, "Set colour of a colour Input (#RRGGBB or #AARRGGBB)", true, "#RRGGBB",
	    [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    OBSDataAutoRelease s = obs_data_create();
		    obs_data_set_int(s, "color", parseColor(c.value));
		    obs_source_update(in->source, s);
		    return FunctionResult::success();
	    });
	add("SetTextColour", S, "Set text colour (#RRGGBB)", true, "#RRGGBB", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		if (TitleSource::isTitle(in->source)) {
			QColor qc(c.value.trimmed());
			if (!qc.isValid())
				return FunctionResult::fail("Value is not a colour.");
			return titleField(in, c, [&](TitleElement &e) {
				if (e.type == TitleElement::Type::Box)
					e.fill = qc;
				else
					e.color = qc;
			});
		}
		OBSDataAutoRelease s = obs_data_create();
		long long col = parseColor(c.value);
		obs_data_set_int(s, "color", col);
		obs_data_set_int(s, "color1", col);
		obs_data_set_int(s, "color2", col);
		obs_source_update(in->source, s);
		return FunctionResult::success();
	});
	add("SetNDISource", S, "Switch an NDI Input to the NDI source named Value", true, "MACHINE (Source)",
	    [](const FunctionCall &c) {
		    Input *in = inputOrPreview(c);
		    if (!in)
			    return noInput(c);
		    return setSetting(in, "ndi_source_name", c.value);
	    });
	add("SetDynamicValue", S, "Set variable. Value = 'name=value'", false, "name=value",
	    [](const FunctionCall &c) {
		    qsizetype eq = c.value.indexOf('=');
		    if (eq <= 0)
			    return FunctionResult::fail("Value must be name=value");
		    ENGINE->setVariable(c.value.left(eq), c.value.mid(eq + 1));
		    return FunctionResult::success();
	    });
	for (int i = 1; i <= 4; i++) {
		add(QStringLiteral("SetDynamicValue%1").arg(i), S, QStringLiteral("Set DynamicValue%1").arg(i), false,
		    "value", [i](const FunctionCall &c) {
			    ENGINE->setVariable(QStringLiteral("DynamicValue%1").arg(i), c.value);
			    return FunctionResult::success();
		    });
	}
	for (int i = 1; i <= 4; i++) {
		add(QStringLiteral("SetDynamicInput%1").arg(i), S, QStringLiteral("Set DynamicInput%1 (Value or Input = number, name or key)").arg(i),
		    false, "input", [i](const FunctionCall &c) {
			    const QString ref = c.input.isEmpty() ? c.value : c.input; /* vMix sends it as Value */
			    Input *in = ref.isEmpty() ? nullptr : ENGINE->resolveInput(ref);
			    ENGINE->setVariable(QStringLiteral("DynamicInput%1").arg(i), in ? in->key : ref);
			    return FunctionResult::success();
		    });
	}
	add("IncrementVariable", S, "Add Value (default 1) to the numeric variable named in Input", false, "amount",
	    [](const FunctionCall &c) {
		    QString name = c.input.isEmpty() ? c.selectedName : c.input;
		    double v = ENGINE->variable(name).toDouble();
		    double inc = c.value.isEmpty() ? 1.0 : c.value.toDouble();
		    ENGINE->setVariable(name, QString::number(v + inc));
		    return FunctionResult::success();
	    });

	/* ---- production clock ---- */
	{
		const QString P = G;
		auto ok = []() { return FunctionResult::success(); };
		add("ShowTimerStart", P, "Start the production clock's show timer", false, "", [ok](const FunctionCall &) {
			PRODCLOCK->showStart();
			return ok();
		});
		add("ShowTimerStop", P, "Stop the show timer (it keeps its time)", false, "", [ok](const FunctionCall &) {
			PRODCLOCK->showStop();
			return ok();
		});
		add("ShowTimerStartStop", P, "Start or stop the show timer", false, "", [ok](const FunctionCall &) {
			PRODCLOCK->snapshot().showRunning ? PRODCLOCK->showStop() : PRODCLOCK->showStart();
			return ok();
		});
		add("ShowTimerReset", P, "Set the show timer back to 0:00 (a running timer carries on from 0)", false, "",
		    [ok](const FunctionCall &) {
			    PRODCLOCK->showReset();
			    return ok();
		    });
		add("ShowTimerAuto", P,
		    "When the show timer starts by itself. Value = Manual, Stream, Record or StreamOrRecord", false,
		    "Manual/Stream/Record/StreamOrRecord", [ok](const FunctionCall &c) {
			    const QString v = c.value.trimmed().toLower();
			    ProductionClock::AutoStart a;
			    if (v == "manual" || v == "off" || v.isEmpty())
				    a = ProductionClock::AutoStart::Manual;
			    else if (v == "stream" || v == "streaming")
				    a = ProductionClock::AutoStart::Stream;
			    else if (v == "record" || v == "recording")
				    a = ProductionClock::AutoStart::Record;
			    else if (v == "streamorrecord" || v == "both" || v == "any")
				    a = ProductionClock::AutoStart::StreamOrRecord;
			    else
				    return FunctionResult::fail("Value must be Manual, Stream, Record or StreamOrRecord");
			    PRODCLOCK->setAutoStart(a);
			    return ok();
		    });
		add("SetTargetTime", P,
		    "Count down to a time of day (Off air at…). Value = 20:00, 19:30:00 or 8:00 PM; empty clears it", false,
		    "HH:mm", [ok](const FunctionCall &c) {
			    if (c.value.trimmed().isEmpty()) {
				    PRODCLOCK->setTarget(QTime());
				    return ok();
			    }
			    QTime t;
			    if (!ProductionClock::parseTimeOfDay(c.value, &t))
				    return FunctionResult::fail("Value must be a time of day such as 20:00 or 8:00 PM");
			    PRODCLOCK->setTarget(t);
			    return ok();
		    });
		add("ClearTarget", P, "Stop counting down to the target time", false, "", [ok](const FunctionCall &) {
			PRODCLOCK->setTarget(QTime());
			return ok();
		});
		add("SetTargetName", P, "Name the target time (Off air, On air, News…). Value = the name", false, "name",
		    [ok](const FunctionCall &c) {
			    PRODCLOCK->setTargetName(c.value);
			    return ok();
		    });
		add("SegmentTimerStart", P, "Start the segment timer", false, "", [ok](const FunctionCall &) {
			PRODCLOCK->segStart();
			return ok();
		});
		add("SegmentTimerPause", P, "Pause the segment timer", false, "", [ok](const FunctionCall &) {
			PRODCLOCK->segPause();
			return ok();
		});
		add("SegmentTimerStartPause", P, "Start or pause the segment timer", false, "", [ok](const FunctionCall &) {
			PRODCLOCK->snapshot().segRunning ? PRODCLOCK->segPause() : PRODCLOCK->segStart();
			return ok();
		});
		add("SegmentTimerReset", P, "Put the segment timer back to its length, stopped", false, "",
		    [ok](const FunctionCall &) {
			    PRODCLOCK->segReset();
			    return ok();
		    });
		add("SetSegmentTimer", P,
		    "Set the segment's length (and reset it). Value = 5:00, 90, 1:30:00, 5m or 0 for a stopwatch. "
		    "SelectedName (optional) names the segment",
		    false, "mm:ss", [ok](const FunctionCall &c) {
			    const qint64 ms = ProductionClock::parseDuration(c.value);
			    if (ms < 0)
				    return FunctionResult::fail("Value must be a length such as 5:00, 90 or 1:30:00");
			    if (ms > 24LL * 3600 * 1000)
				    return FunctionResult::fail("The longest segment is 24 hours");
			    PRODCLOCK->setSegLength(ms);
			    if (!c.selectedName.isEmpty())
				    PRODCLOCK->setSegName(c.selectedName);
			    return ok();
		    });
		add("AdjustSegmentTimer", P, "Give the segment more or less time. Value = seconds (+60, -30) or +1:00", false,
		    "+/-seconds", [ok](const FunctionCall &c) {
			    QString v = c.value.trimmed();
			    int sign = 1;
			    if (v.startsWith('-') || v.startsWith(QChar(0x2212))) {
				    sign = -1;
				    v = v.mid(1);
			    } else if (v.startsWith('+')) {
				    v = v.mid(1);
			    }
			    const qint64 ms = ProductionClock::parseDuration(v);
			    if (ms < 0)
				    return FunctionResult::fail("Value must be seconds such as +60 or -30, or +1:00");
			    PRODCLOCK->segAdjust(sign * ms);
			    return ok();
		    });
		add("SetSegmentName", P, "Name the current segment. Value = the name", false, "name",
		    [ok](const FunctionCall &c) {
			    PRODCLOCK->setSegName(c.value);
			    return ok();
		    });
		add("ProductionClockInput", P,
		    "Add a Production Clock input. Value = Full (time, show, target, segment) or Corner", false,
		    "Full/Corner", [](const FunctionCall &c) {
			    const QString v = c.value.trimmed();
			    const bool corner = v.compare("corner", Qt::CaseInsensitive) == 0;
			    if (!v.isEmpty() && !corner && v.compare("full", Qt::CaseInsensitive) != 0)
				    return FunctionResult::fail("Value must be Full or Corner");
			    const QString key = ProductionClock::createInput(corner ? "Production clock (corner)"
										   : "Production clock");
			    return key.isEmpty() ? FunctionResult::fail("Could not add the input") : FunctionResult::success();
		    });
	}

	/* ---- outputs ---- */
	/* one start at a time: OBS takes a few seconds to connect, and each start that fails opens
	 * its own "Failed to start streaming" box, so a Stream button pressed again meanwhile (or a
	 * trigger firing repeatedly) stacked them up */
	static qint64 s_streamStartAt = 0;
	/* Value: empty = the Stream button (every stream output ticked for it, and OBS's own stream
	 * when ticked); "obs" = OBS's own stream only; a number / name = that stream output */
	static auto startStream = [](const QString &value) -> FunctionResult {
		const qint64 now = QDateTime::currentMSecsSinceEpoch();
		const QString v = value.trimmed();
		const bool obsToo = v.isEmpty() ? OUTPUTS->streamUsesObs() : v.compare("obs", Qt::CaseInsensitive) == 0;
		if (!v.isEmpty() && !obsToo) {
			ExternalOutput *o = OUTPUTS->resolve(v);
			if (!o || !ExternalOutputManager::isStreamKind(o->kind))
				return FunctionResult::fail("No stream output called \"" + v + "\"");
			return OUTPUTS->start(o->id) ? FunctionResult::success() : FunctionResult::fail(o->lastError);
		}
		if (obsToo && !obs_frontend_streaming_active()) {
			if (now - s_streamStartAt < 5000)
				return FunctionResult::fail("The stream is already starting");
			s_streamStartAt = now;
		}
		if (!v.isEmpty()) { /* obs */
			if (!obs_frontend_streaming_active())
				obs_frontend_streaming_start();
			return FunctionResult::success();
		}
		QString err;
		return OUTPUTS->startStreamButton(&err) ? FunctionResult::success() : FunctionResult::fail(err);
	};
	static auto stopStream = [](const QString &value) -> FunctionResult {
		const QString v = value.trimmed();
		if (v.isEmpty()) {
			OUTPUTS->stopStreamButton();
			return FunctionResult::success();
		}
		if (v.compare("obs", Qt::CaseInsensitive) == 0) {
			obs_frontend_streaming_stop();
			return FunctionResult::success();
		}
		ExternalOutput *o = OUTPUTS->resolve(v);
		if (!o || !ExternalOutputManager::isStreamKind(o->kind))
			return FunctionResult::fail("No stream output called \"" + v + "\"");
		OUTPUTS->stop(o->id);
		return FunctionResult::success();
	};
	add("StartStreaming", X,
	    "Start streaming: the Stream button's streams. Value (optional) = a stream output's number or name, "
	    "or OBS for OBS's own stream only",
	    false, "stream #/name/OBS", [](const FunctionCall &c) { return startStream(c.value); });
	add("StopStreaming", X, "Stop streaming (every stream), or only the one named in Value (or OBS)", false,
	    "stream #/name/OBS", [](const FunctionCall &c) { return stopStream(c.value); });
	add("SetStreamIncludesObs", X,
	    "Whether the Stream button also starts OBS's own stream (OBS Settings → Stream). Value = On or Off", false,
	    "On/Off", [](const FunctionCall &c) {
		    const QString v = c.value.trimmed().toLower();
		    if (v == "on" || v == "true" || v == "1" || v == "yes")
			    OUTPUTS->setStreamUsesObs(true);
		    else if (v == "off" || v == "false" || v == "0" || v == "no")
			    OUTPUTS->setStreamUsesObs(false);
		    else
			    return FunctionResult::fail("Value must be On or Off");
		    return FunctionResult::success();
	    });
	add("StartStopStreaming", X, "Toggle streaming (the Stream button), or the one named in Value", false,
	    "stream #/name/OBS", [](const FunctionCall &c) {
		    const QString v = c.value.trimmed();
		    bool on;
		    if (v.isEmpty())
			    on = OUTPUTS->streamButtonActive();
		    else if (v.compare("obs", Qt::CaseInsensitive) == 0)
			    on = obs_frontend_streaming_active();
		    else {
			    ExternalOutput *o = OUTPUTS->resolve(v);
			    on = o && OUTPUTS->isActive(o->id);
		    }
		    return on ? stopStream(v) : startStream(v);
	    });
	add("StartRecording", X, "Start the Record button's recording (the output chosen in its settings)", false, "",
	    [](const FunctionCall &) {
		    QString err;
		    return OUTPUTS->startRecordButton(&err) ? FunctionResult::success() : FunctionResult::fail(err);
	    });
	add("StartOBSRecording", X, "Start OBS's own recording", false, "", [](const FunctionCall &) {
		obs_frontend_recording_start();
		return FunctionResult::success();
	});
	add("SetRecordingName", X,
	    "Rename the file the Record button is recording now. The new name is given the moment the "
	    "recording stops (same folder and format; \" (2)\" if it is taken). Value = the name, or empty "
	    "to keep the original",
	    false, "file name", [](const FunctionCall &c) {
		    return OUTPUTS->setRecordButtonName(c.value) ? FunctionResult::success()
								  : FunctionResult::fail("Not recording");
	    });
	add("StopRecording", X, "Stop the Record button's recording", false, "", [](const FunctionCall &) {
		OUTPUTS->stopRecordButton();
		return FunctionResult::success();
	});
	add("StopOBSRecording", X, "Stop OBS's own recording", false, "", [](const FunctionCall &) {
		obs_frontend_recording_stop();
		return FunctionResult::success();
	});
	add("StartStopRecording", X, "Toggle the Record button's recording (the output chosen in its settings)", false,
	    "", [](const FunctionCall &) {
		    if (OUTPUTS->recordButtonActive()) {
			    OUTPUTS->stopRecordButton();
			    return FunctionResult::success();
		    }
		    QString err;
		    return OUTPUTS->startRecordButton(&err) ? FunctionResult::success() : FunctionResult::fail(err);
	    });
	add("SetRecordOutput", X,
	    "Choose what the Record button records: Value = Program, Clean, Preview, Multiview, Overlays, "
	    "an input (number or name, or Input), or OBS for OBS's own recording",
	    true, "what to record", [](const FunctionCall &c) {
		    const QString v = c.value.trimmed();
		    if (v.compare("obs", Qt::CaseInsensitive) == 0) {
			    OUTPUTS->setRecordTarget(ExternalOutputManager::kRecordObs);
			    return FunctionResult::success();
		    }
		    QString feed;
		    for (const char *f : {"program", "clean", "preview", "multiview", "overlays"})
			    if (v.compare(QLatin1String(f), Qt::CaseInsensitive) == 0)
				    feed = QLatin1String(f);
		    if (feed.isEmpty()) {
			    Input *in = ENGINE->resolveInput(c.input.isEmpty() ? v : c.input);
			    if (in) {
				    feed = "input:" + in->key;
			    } else if (ExternalOutput *o = OUTPUTS->resolve(v);
				       o && o->kind != "record" && o->kind != "replay") {
				    /* an external output's own recording */
				    OUTPUTS->setRecordTarget(o->id);
				    return FunctionResult::success();
			    } else {
				    return FunctionResult::fail("Nothing called \"" + v + "\" to record");
			    }
		    }
		    const QString id = OUTPUTS->recordButtonRecorder(true);
		    if (OUTPUTS->isRecording(id) && OUTPUTS->byId(id) && OUTPUTS->byId(id)->feed != feed)
			    return FunctionResult::fail("Stop the recording first");
		    OUTPUTS->setFeed(id, feed);
		    OUTPUTS->setRecordTarget(QString());
		    return FunctionResult::success();
	    });
	add("PauseRecording", X, "Pause/resume recording", false, "", [](const FunctionCall &) {
		obs_frontend_recording_pause(!obs_frontend_recording_paused());
		return FunctionResult::success();
	});
	add("StartExternal", X, "Start all external (SDI / HDMI / NDI) outputs, or the one named in Value", false,
	    "output #/name", [](const FunctionCall &c) {
		    if (c.value.isEmpty()) {
			    OUTPUTS->startAll();
			    return FunctionResult::success();
		    }
		    ExternalOutput *o = OUTPUTS->resolve(c.value);
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    return OUTPUTS->start(o->id) ? FunctionResult::success() : FunctionResult::fail(o->lastError);
	    });
	add("StopExternal", X, "Stop all external outputs, or the one named in Value", false, "output #/name",
	    [](const FunctionCall &c) {
		    if (c.value.isEmpty()) {
			    OUTPUTS->stopAll();
			    return FunctionResult::success();
		    }
		    ExternalOutput *o = OUTPUTS->resolve(c.value);
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    OUTPUTS->stop(o->id);
		    return FunctionResult::success();
	    });
	add("StartStopExternal", X, "Toggle all external outputs, or the one named in Value", false, "output #/name",
	    [](const FunctionCall &c) {
		    if (c.value.isEmpty()) {
			    OUTPUTS->anyActive() ? OUTPUTS->stopAll() : OUTPUTS->startAll();
			    return FunctionResult::success();
		    }
		    ExternalOutput *o = OUTPUTS->resolve(c.value);
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    if (OUTPUTS->isActive(o->id)) {
			    OUTPUTS->stop(o->id);
			    return FunctionResult::success();
		    }
		    return OUTPUTS->start(o->id) ? FunctionResult::success() : FunctionResult::fail(o->lastError);
	    });
	/* vMix "Fullscreen" = the fullscreen output: here every HDMI / display output */
	auto displays = [](int mode) {
		return [mode](const FunctionCall &) {
			bool any = false;
			for (int i = 0; i < OUTPUTS->count(); i++)
				if (OUTPUTS->at(i)->kind == "display" && OUTPUTS->isActive(OUTPUTS->at(i)->id))
					any = true;
			const bool on = mode == 1 || (mode == 2 && !any);
			for (int i = 0; i < OUTPUTS->count(); i++) {
				ExternalOutput *o = OUTPUTS->at(i);
				if (o->kind != "display")
					continue;
				if (on && !OUTPUTS->isActive(o->id))
					OUTPUTS->start(o->id);
				else if (!on && OUTPUTS->isActive(o->id))
					OUTPUTS->stop(o->id);
			}
			return FunctionResult::success();
		};
	};
	add("FullscreenOn", X, "Start every HDMI / display output", false, "", displays(1));
	add("FullscreenOff", X, "Stop every HDMI / display output", false, "", displays(0));
	add("Fullscreen", X, "Toggle every HDMI / display output", false, "", displays(2));
	add("SetOutputSource", X,
	    "Route an external output. Value = 'output,feed' where feed is Program, Clean, Preview, "
	    "Multiview, Overlays, an input number/name, or an OBS scene/source name prefixed with obs: "
	    "(e.g. 2,obs:Interview Scene)",
	    false, "output,feed", [](const FunctionCall &c) {
		    qsizetype comma = c.value.indexOf(',');
		    if (comma <= 0)
			    return FunctionResult::fail("Value must be output,feed");
		    ExternalOutput *o = OUTPUTS->resolve(c.value.left(comma));
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    QString f = c.value.mid(comma + 1).trimmed();
		    QString lf = f.toLower();
		    QString feed;
		    if (lf == "program" || lf == "output")
			    feed = "program";
		    else if (lf == "clean" || lf == "cleanfeed")
			    feed = "clean";
		    else if (lf == "preview")
			    feed = "preview";
		    else if (lf == "multiview" || lf == "multiview1")
			    feed = "multiview";
		    else if (lf == "overlays" || lf == "key")
			    feed = "overlays";
		    else if (lf.startsWith("obs:")) {
			    OBSSourceAutoRelease src = obs_get_source_by_name(f.mid(4).trimmed().toUtf8().constData());
			    if (!src)
				    src = obs_get_source_by_uuid(f.mid(4).trimmed().toUtf8().constData());
			    if (!src)
				    return FunctionResult::fail("OBS scene/source not found");
			    feed = "obs:" + QString::fromUtf8(obs_source_get_uuid(src));
		    } else if (Input *in = ENGINE->resolveInput(f))
			    feed = "input:" + in->key;
		    else
			    return FunctionResult::fail("Unknown feed");
		    OUTPUTS->setFeed(o->id, feed);
		    return FunctionResult::success();
	    });
	add("SetOutputOverlays", X,
	    "Choose which overlay channels an external output carries. Value = 'output,channels' where "
	    "channels is e.g. 1+3, all, none or default",
	    false, "output,channels", [](const FunctionCall &c) {
		    qsizetype comma = c.value.indexOf(',');
		    if (comma <= 0)
			    return FunctionResult::fail("Value must be output,channels");
		    ExternalOutput *o = OUTPUTS->resolve(c.value.left(comma));
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    QString ch = c.value.mid(comma + 1).trimmed().toLower();
		    int mask = 0;
		    if (ch == "default" || ch == "auto")
			    mask = -1;
		    else if (ch == "all")
			    mask = (int)ENGINE->allOverlaysMask();
		    else if (ch != "none" && !ch.isEmpty()) {
			    for (const QString &n : ch.split(QRegularExpression("[+ ;/|]"), Qt::SkipEmptyParts)) {
				    bool ok = false;
				    int v = n.toInt(&ok);
				    if (!ok || v < 1 || v > kMaxOverlayChannels)
					    return FunctionResult::fail("Overlay channels are 1-" +
									QString::number(kMaxOverlayChannels));
				    mask |= 1 << (v - 1);
			    }
		    }
		    OUTPUTS->setOverlayMask(o->id, mask);
		    return FunctionResult::success();
	    });
	add("SetOutputOverlay", X,
	    "Turn one overlay channel on or off for an external output. Value = 'output,channel,on|off'", false,
	    "output,channel,on|off", [](const FunctionCall &c) {
		    QStringList p = c.value.split(',');
		    if (p.size() < 3)
			    return FunctionResult::fail("Value must be output,channel,on|off");
		    ExternalOutput *o = OUTPUTS->resolve(p[0]);
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    int ch = p[1].trimmed().toInt();
		    if (ch < 1 || ch > kMaxOverlayChannels)
			    return FunctionResult::fail("Bad channel");
		    uint32_t mask = OUTPUTS->effectiveOverlayMask(o);
		    QString st = p[2].trimmed().toLower();
		    bool on = st == "on" || st == "1" || st == "true" ||
			      (st == "toggle" && !(mask & (1u << (ch - 1))));
		    mask = on ? (mask | (1u << (ch - 1))) : (mask & ~(1u << (ch - 1)));
		    OUTPUTS->setOverlayMask(o->id, (int)mask);
		    return FunctionResult::success();
	    });
	add("AddOutput", X,
	    "Create an external output. Value = 'kind|name|feed|target|key'. kind = sdi (or blackmagic), "
	    "display (or hdmi), ndi, stream, record. target = file for record, server URL for stream "
	    "(rtmp://, rtmps://, srt://, rist://), screen number for display; key = RTMP stream key",
	    false, "kind|name|feed|target|key", [](const FunctionCall &c) {
		    QStringList p = c.value.split('|');
		    QString kind = p.value(0).trimmed().toLower();
		    if (kind == "sdi" || kind == "blackmagic" || kind == "decklink")
			    kind = "decklink";
		    else if (kind == "hdmi" || kind == "display" || kind == "screen")
			    kind = "display";
		    else if (kind == "rtmp" || kind == "srt" || kind == "rist")
			    kind = "stream";
		    else if (kind != "ndi" && kind != "stream" && kind != "record" && kind != "ffmpeg")
			    return FunctionResult::fail("Unknown output kind");
		    QString name = p.value(1, "Output").trimmed();
		    if (name.isEmpty())
			    name = "Output";
		    QString id = OUTPUTS->add(kind, name);
		    ExternalOutput *o = OUTPUTS->byId(id);
		    QString target = p.value(3).trimmed();
		    if (!target.isEmpty()) {
			    if (kind == "stream") {
				    QString proto = target.section("://", 0, 0).toLower();
				    if (target.contains("://"))
					    obs_data_set_string(o->settings, "protocol", proto.toUtf8().constData());
				    obs_data_set_string(o->settings, "server", target.toUtf8().constData());
				    obs_data_set_string(o->settings, "key", p.value(4).trimmed().toUtf8().constData());
			    } else if (kind == "display") {
				    QList<QScreen *> screens = QGuiApplication::screens();
				    bool ok = false;
				    int n = target.toInt(&ok);
				    for (int i = 0; i < screens.size(); i++) {
					    if ((ok && i == n - 1) || (!ok && screens[i]->name() == target)) {
						    obs_data_set_string(o->settings, "screen_name",
									screens[i]->name().toUtf8().constData());
						    obs_data_set_int(o->settings, "screen_index", i);
					    }
				    }
			    } else {
				    obs_data_set_string(o->settings, "target", target.toUtf8().constData());
			    }
		    }
		    if (p.size() > 2 && !p[2].trimmed().isEmpty()) {
			    FunctionResult r = FUNCTIONS.execute({"SetOutputSource", "", id + "," + p[2], "", "", "", {}});
			    if (!r.ok)
				    return r;
		    }
		    return FunctionResult::success(id);
	    });
	add("SetOutputAudioBus", X,
	    "Choose the audio an external output carries. Value = 'output,bus' with bus M or A-E. Recorder "
	    "outputs take several buses as separate tracks, e.g. 2,M+A+B",
	    false, "output,bus", [](const FunctionCall &c) {
		    qsizetype comma = c.value.indexOf(',');
		    ExternalOutput *o = comma > 0 ? OUTPUTS->resolve(c.value.left(comma)) : nullptr;
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    uint32_t mask = 0;
		    for (const QString &b : c.value.mid(comma + 1).split(QRegularExpression("[,+ ;|]"), Qt::SkipEmptyParts)) {
			    int bus = OpenMixEngine::busIndex(b);
			    if (bus < 0)
				    return FunctionResult::fail(busErr);
			    mask |= 1u << bus;
		    }
		    if (!mask)
			    return FunctionResult::fail(busErr);
		    int first = 0;
		    while (!(mask & (1u << first)))
			    first++;
		    obs_data_set_int(o->settings, "audio_bus", first);
		    obs_data_set_int(o->settings, "audio_buses", mask);
		    obs_data_set_string(o->settings, "audio_input", ""); /* a bus again, not one input */
		    OUTPUTS->applySettings(o->id); /* restarts it if running */
		    return FunctionResult::success();
	    });
	add("SetOutputAudioInput", X,
	    "Make an external output carry only one input's audio. Value = 'output,input' (input number or "
	    "name). Add ',follow' to apply the input's fader, mute and audio-follows-video. Not for recorders.",
	    false, "output,input[,follow]", [](const FunctionCall &c) {
		    QStringList p = c.value.split(',');
		    ExternalOutput *o = p.size() >= 2 ? OUTPUTS->resolve(p[0].trimmed()) : nullptr;
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    if (!ExternalOutputManager::supportsAudio(o->kind) || o->kind == "record")
			    return FunctionResult::fail("This output cannot take one input's audio");
		    Input *in = ENGINE->resolveInput(p[1].trimmed());
		    if (!in)
			    return FunctionResult::fail("Input not found");
		    if (!(obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO))
			    return FunctionResult::fail("That input has no audio");
		    obs_data_set_string(o->settings, "audio_input", in->key.toUtf8().constData());
		    obs_data_set_bool(o->settings, "audio_input_follow",
				      p.size() >= 3 && p[2].trimmed().compare("follow", Qt::CaseInsensitive) == 0);
		    OUTPUTS->applySettings(o->id); /* restarts it if running */
		    return FunctionResult::success();
	    });
	add("SetOutputRecordingAudioBus", X,
	    "Choose the audio buses recorded with an output (one track each). Value = 'output,buses' e.g. 1,M+A",
	    false, "output,buses", [](const FunctionCall &c) {
		    qsizetype comma = c.value.indexOf(',');
		    ExternalOutput *o = comma > 0 ? OUTPUTS->resolve(c.value.left(comma)) : nullptr;
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    uint32_t mask = 0;
		    for (const QString &b : c.value.mid(comma + 1).split(QRegularExpression("[,+ ;|]"), Qt::SkipEmptyParts)) {
			    int bus = OpenMixEngine::busIndex(b);
			    if (bus < 0)
				    return FunctionResult::fail(busErr);
			    mask |= 1u << bus;
		    }
		    ExternalOutputManager::ensureRecDefaults(o);
		    obs_data_set_int(o->rec(), "audio_buses", mask ? mask : 1);
		    emit OUTPUTS->outputsChanged();
		    return FunctionResult::success();
	    });
	add("StartOutputRecording", X,
	    "Record an external output (its own feed, overlays and audio buses) to its own file. Value = output",
	    false, "output #/name", [](const FunctionCall &c) {
		    ExternalOutput *o = OUTPUTS->resolve(c.value);
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    return OUTPUTS->startRecording(o->id) ? FunctionResult::success() : FunctionResult::fail(o->recError);
	    });
	add("StopOutputRecording", X, "Stop recording an external output. Value = output", false, "output #/name",
	    [](const FunctionCall &c) {
		    ExternalOutput *o = OUTPUTS->resolve(c.value);
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    OUTPUTS->stopRecording(o->id);
		    return FunctionResult::success();
	    });
	add("StartStopOutputRecording", X, "Toggle recording of an external output. Value = output", false,
	    "output #/name", [](const FunctionCall &c) {
		    ExternalOutput *o = OUTPUTS->resolve(c.value);
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    if (OUTPUTS->isRecording(o->id)) {
			    OUTPUTS->stopRecording(o->id);
			    return FunctionResult::success();
		    }
		    return OUTPUTS->startRecording(o->id) ? FunctionResult::success() : FunctionResult::fail(o->recError);
	    });
	add("StartMultiCorder", X,
	    "Start the MultiCorder: every output ticked in it, every input ticked (its own picture and "
	    "isolated audio) and the extra recordings ticked",
	    false, "",
	    [](const FunctionCall &) {
		    OUTPUTS->startMultiCorder();
		    return FunctionResult::success();
	    });
	add("StopMultiCorder", X, "Stop all output recordings started by the MultiCorder", false, "",
	    [](const FunctionCall &) {
		    OUTPUTS->stopMultiCorder();
		    return FunctionResult::success();
	    });
	add("StartStopMultiCorder", X, "Toggle the MultiCorder", false, "", [](const FunctionCall &) {
		OUTPUTS->multiCorderActive() ? OUTPUTS->stopMultiCorder() : OUTPUTS->startMultiCorder();
		return FunctionResult::success();
	});
	/* on / off / toggle (empty = toggle) */
	auto onOffToggle = [](const QString &v, bool cur, bool &out) {
		const QString t = v.trimmed().toLower();
		if (t.isEmpty() || t == "toggle")
			out = !cur;
		else if (t == "on" || t == "1" || t == "true")
			out = true;
		else if (t == "off" || t == "0" || t == "false")
			out = false;
		else
			return false;
		return true;
	};
	add("SetMultiCorderInput", X,
	    "Record an input in the MultiCorder (its own picture and isolated audio). Value = on, off or toggle",
	    true, "on/off/toggle", [onOffToggle](const FunctionCall &c) {
		    Input *in = ENGINE->resolveInput(c.input);
		    if (!in)
			    return noInput(c);
		    bool on = false;
		    if (!onOffToggle(c.value, OUTPUTS->isoRecorderFor(in->key) != nullptr, on))
			    return FunctionResult::fail("Value = on, off or toggle");
		    OUTPUTS->setInputIso(in->key, on);
		    return FunctionResult::success();
	    });
	add("SetMultiCorderOutput", X,
	    "Record an output (exactly what it sends) in the MultiCorder. Value = output #/name,on|off|toggle", false,
	    "output,on/off", [onOffToggle](const FunctionCall &c) {
		    const qsizetype comma = c.value.lastIndexOf(',');
		    const QString name = comma < 0 ? c.value : c.value.left(comma);
		    ExternalOutput *o = OUTPUTS->resolve(name);
		    if (!o || o->kind == "replay" ||
			(o->kind == "record" && ExternalOutputManager::recorderRole(o) != "extra"))
			    return FunctionResult::fail("Output not found");
		    bool on = false;
		    if (!onOffToggle(comma < 0 ? QString() : c.value.mid(comma + 1), OUTPUTS->inMultiCorder(o), on))
			    return FunctionResult::fail("Value = output,on / off / toggle");
		    OUTPUTS->setInMultiCorder(o->id, on);
		    return FunctionResult::success();
	    });
	add("RemoveOutput", X, "Delete an external output (stopping it first). Value = output #/name", false,
	    "output #/name", [](const FunctionCall &c) {
		    ExternalOutput *o = OUTPUTS->resolve(c.value);
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    OUTPUTS->remove(o->id);
		    return FunctionResult::success();
	    });
	add("SetOutputSetting", X,
	    "Change any setting of an external output. Value = 'output,key,value' (e.g. 3,srt_latency_ms,500 or "
	    "2,scale_cx,1280; rec.<key> for the output's own recorder, e.g. 2,rec.target,~/Movies/{name}.mkv). "
	    "Takes effect the next time the output starts.",
	    false, "output,key,value", [](const FunctionCall &c) {
		    QStringList p = c.value.split(',');
		    if (p.size() < 3)
			    return FunctionResult::fail("Value must be output,key,value");
		    ExternalOutput *o = OUTPUTS->resolve(p[0]);
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    QString k = p[1].trimmed();
		    obs_data_t *target = o->settings;
		    if (k.startsWith("rec.")) { /* the output's own recorder, e.g. rec.target, rec.bitrate */
			    ExternalOutputManager::ensureRecDefaults(o);
			    target = o->rec();
			    k = k.mid(4);
		    }
		    QByteArray key = k.toUtf8();
		    QString v = p.mid(2).join(',');
		    bool isInt = false;
		    long long n = v.trimmed().toLongLong(&isInt);
		    QString lv = v.trimmed().toLower();
		    if (isInt)
			    obs_data_set_int(target, key.constData(), n);
		    else if (lv == "true" || lv == "false")
			    obs_data_set_bool(target, key.constData(), lv == "true");
		    else
			    obs_data_set_string(target, key.constData(), v.toUtf8().constData());
		    emit OUTPUTS->outputsChanged();
		    return FunctionResult::success();
	    });
	add("SetOutputBitrate", X, "Set the video bitrate (kbps) of a stream / recorder output. Value = 'output,kbps'",
	    false, "output,kbps", [](const FunctionCall &c) {
		    qsizetype comma = c.value.indexOf(',');
		    ExternalOutput *o = comma > 0 ? OUTPUTS->resolve(c.value.left(comma)) : nullptr;
		    if (!o)
			    return FunctionResult::fail("Output not found");
		    int kbps = c.value.mid(comma + 1).trimmed().toInt();
		    if (kbps < 100)
			    return FunctionResult::fail("Bad bitrate");
		    obs_data_set_int(o->settings, "bitrate", kbps);
		    if (o->videoEncoder) {
			    /* CBR/VBR bitrate can change live on most encoders */
			    OBSDataAutoRelease es = obs_encoder_get_settings(o->videoEncoder);
			    obs_data_set_int(es, "bitrate", kbps);
			    obs_encoder_update(o->videoEncoder, es);
		    }
		    emit OUTPUTS->outputsChanged();
		    return FunctionResult::success();
	    });
	add("StartVirtualCam", X, "Start the OBS virtual camera", false, "", [](const FunctionCall &) {
		obs_frontend_start_virtualcam();
		return FunctionResult::success();
	});
	add("StopVirtualCam", X, "Stop the OBS virtual camera", false, "", [](const FunctionCall &) {
		obs_frontend_stop_virtualcam();
		return FunctionResult::success();
	});
	add("ReplayStartRecording", X, "Start the replay buffer", false, "", [](const FunctionCall &) {
		obs_frontend_replay_buffer_start();
		return FunctionResult::success();
	});
	add("ReplayStopRecording", X, "Stop the replay buffer", false, "", [](const FunctionCall &) {
		obs_frontend_replay_buffer_stop();
		return FunctionResult::success();
	});
	add("ReplaySave", X, "Save the replay buffer", false, "", [](const FunctionCall &) {
		obs_frontend_replay_buffer_save();
		return FunctionResult::success();
	});
	add("Undo", X,
	    "Undo the last edit (inputs, layers, the mixer, triggers...). Cuts, transitions and overlays are "
	    "not undone.",
	    false, "", [](const FunctionCall &) {
		    return Undo::undo() ? FunctionResult::success() : FunctionResult::fail("Nothing to undo");
	    });
	add("Redo", X, "Redo the last edit that was undone", false, "", [](const FunctionCall &) {
		return Undo::redo() ? FunctionResult::success() : FunctionResult::fail("Nothing to redo");
	});
	add("OpenMonitor", X,
	    "Open a monitor wall (every mix, overlay channel, output and input). Value = screen number for "
	    "fullscreen, empty for a window. Brings an open wall to the front if there is one and no Value.",
	    false, "screen", [](const FunctionCall &c) {
		    bool ok = false;
		    int screen = c.value.trimmed().toInt(&ok);
		    if (ok && screen >= 1)
			    MONITORS->open(screen - 1);
		    else if (!MONITORS->raiseAny())
			    MONITORS->open(-1);
		    return FunctionResult::success();
	    });
	add("CloseMonitors", X, "Close every monitor wall", false, "", [](const FunctionCall &) {
		MONITORS->closeWindows();
		return FunctionResult::success();
	});
	add("Snapshot", X, "Save a snapshot of program", false, "", [](const FunctionCall &) {
		obs_frontend_take_source_screenshot(ENGINE->masterSource());
		return FunctionResult::success();
	});
	add("SnapshotInput", X, "Save a snapshot of Input", true, "", [](const FunctionCall &c) {
		Input *in = inputOrPreview(c);
		if (!in)
			return noInput(c);
		obs_frontend_take_source_screenshot(in->sceneSource());
		return FunctionResult::success();
	});

	/* ---- general / scripting ---- */
	add("FireTrigger", G,
	    "Run a trigger. Value = its name or number in the Triggers list (Input, if given, is passed on as "
	    "$trigger; an input's own trigger uses its input)",
	    true, "trigger name or number",
	    [](const FunctionCall &c) {
		    Input *in = c.input.isEmpty() ? nullptr : ENGINE->resolveInput(c.input);
		    return TRIGGERS->fire(c.value, in ? in->key : QString())
				   ? FunctionResult::success()
				   : FunctionResult::fail("Trigger not found or disabled");
	    });
	add("ScriptStart", G,
	    "Run a trigger by name (vMix's ScriptStart: a vMix script that only calls functions and waits "
	    "becomes a trigger of the same name when its preset is opened). Value = the trigger's name",
	    false, "trigger name", [](const FunctionCall &c) {
		    return TRIGGERS->fire(c.value)
				   ? FunctionResult::success()
				   : FunctionResult::fail("No trigger called '" + c.value + "' (or it is turned off)");
	    });
	auto trigEnable = [](int mode) {
		return [mode](const FunctionCall &c) {
			Trigger *t = TRIGGERS->resolve(c.value);
			if (!t)
				return FunctionResult::fail("Trigger not found");
			TRIGGERS->setEnabled(t->id, mode == 0 ? !t->enabled : mode > 0);
			return FunctionResult::success(t->name + (t->enabled ? " enabled" : " disabled"));
		};
	};
	add("TriggerOn", G, "Enable the trigger named / numbered Value", false, "trigger name or number", trigEnable(1));
	add("TriggerOff", G, "Disable the trigger named / numbered Value", false, "trigger name or number", trigEnable(-1));
	add("TriggerToggle", G, "Enable or disable the trigger named / numbered Value", false, "trigger name or number",
	    trigEnable(0));
	add("WebRequest", G, "HTTP request. Value = URL (GET) or 'POST|URL|body'", false, "URL", [](const FunctionCall &c) {
		QStringList p = c.value.split('|');
		QStringList args = {"-s", "-m", "10", "-o",
#ifdef _WIN32
				    "NUL"
#else
				    "/dev/null"
#endif
		};
		if (p.size() >= 2) {
			args << "-X" << p[0].toUpper() << p[1];
			if (p.size() >= 3)
				args << "--data" << p.mid(2).join('|');
		} else {
			QUrl url(c.value);
			if (!url.isValid() || (url.scheme() != "http" && url.scheme() != "https"))
				return FunctionResult::fail("Invalid URL");
			args << c.value;
		}
		bool ok = QProcess::startDetached("curl", args);
		return ok ? FunctionResult::success() : FunctionResult::fail("curl not available");
	});
	add(
		"RunCommand", G,
		"Run a program. Value = program and arguments (disabled for remote callers by default)", false,
		"command", [](const FunctionCall &c) {
			QStringList parts = QProcess::splitCommand(c.value);
			if (parts.isEmpty())
				return FunctionResult::fail("Empty command");
			QString prog = parts.takeFirst();
			return QProcess::startDetached(prog, parts) ? FunctionResult::success()
								    : FunctionResult::fail("Could not start " + prog);
		},
		true);
	add(
		"OpenPreset", G,
		"Open a project: a Tallyfox project or bundle, or a vMix preset (.vmix) or bundle (.vmixZip), as a new "
		"project. Value = the file (disabled for remote callers by default)",
		false, "file", [](const FunctionCall &c) {
			const QString path = c.value.trimmed();
			if (path.isEmpty() || !QFileInfo::exists(path))
				return FunctionResult::fail("No file " + path);
			/* after this call returns: opening asks questions and switches the project */
			QTimer::singleShot(0, qApp, [path]() {
				QWidget *w = QApplication::activeWindow();
				if (!w)
					w = static_cast<QWidget *>(obs_frontend_get_main_window());
				Projects::openProject(w, path);
			});
			return FunctionResult::success();
		},
		true);
	add("TriggerObsHotkey", G, "Press an OBS hotkey by its internal name (e.g. OBSBasic.StartStreaming)", false,
	    "hotkey name", [](const FunctionCall &c) {
		    struct Ctx {
			    QByteArray name;
			    bool found = false;
		    } ctx{c.value.toUtf8()};
		    obs_enum_hotkeys(
			    [](void *data, obs_hotkey_id id, obs_hotkey_t *key) {
				    auto *x = static_cast<Ctx *>(data);
				    if (strcmp(obs_hotkey_get_name(key), x->name.constData()) == 0) {
					    obs_hotkey_trigger_routed_callback(id, true);
					    obs_hotkey_trigger_routed_callback(id, false);
					    x->found = true;
					    return false;
				    }
				    return true;
			    },
			    &ctx);
		    return ctx.found ? FunctionResult::success() : FunctionResult::fail("Hotkey not found");
	    });
	add("SetObsScene", G, "Switch OBS program to a regular OBS scene (leaves Tallyfox control)", false,
	    "scene name", [](const FunctionCall &c) {
		    OBSSourceAutoRelease s = obs_get_source_by_name(c.value.toUtf8().constData());
		    if (!s || !obs_scene_from_source(s))
			    return FunctionResult::fail("Scene not found");
		    obs_frontend_set_current_scene(s);
		    return FunctionResult::success();
	    });
	add("TakeOverProgram", G, "Make OBS program show the Tallyfox output again", false, "", [](const FunctionCall &) {
		ENGINE->takeOverProgram();
		return FunctionResult::success();
	});
	add("Log", G, "Write Value to the OBS log", false, "text", [](const FunctionCall &c) {
		obs_log(LOG_INFO, "[trigger] %s", c.value.toUtf8().constData());
		return FunctionResult::success();
	});
}
