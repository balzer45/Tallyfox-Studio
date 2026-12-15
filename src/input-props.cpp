/*
 * Tallyfox Studio - copy / paste input properties
 */
#include "input-props.hpp"
#include "engine.hpp"
#include "triggers.hpp"

#include <obs.hpp>
#include <QRegularExpression>
#include <vector>

namespace InputProps {

namespace {

struct FilterCopy {
	QString id;
	QString name;
	bool enabled = true;
	OBSData settings;
};

struct Clip {
	bool valid = false;
	QString key, title, typeId;
	InputLayer layers[kMaxLayers];
	std::vector<FilterCopy> filters; /* in OBS order, top of the list (applied first) first */
	std::vector<Trigger> triggers;
	double volume = 100;
	bool muted = false, audioAlwaysOn = false, autoGain = false;
	DuckRole duckRole = DuckRole::Off;
	float trimDb = 0.0f;
	int chIn = 3, chOut = 3;
	uint32_t buses = 1u;
	double zoom = 1, panX = 0, panY = 0;
	bool loop = false;
	OBSData sourceSettings;
};

Clip g_clip;

const PartInfo kParts[] = {
	{Layers, "Layers", "Layers (all 10 slots: inputs, positions, crops)"},
	{Filters, "Filters", "Filters (colour, chroma key, LUT, audio filters…)"},
	{Triggers, "Triggers", "Triggers for this input"},
	{Audio, "Audio", "Audio (volume, mute, follows video, buses, auto gain)"},
	{Position, "Position", "Position (zoom and pan)"},
	{Playback, "Playback", "Playback (loop)"},
	{Source, "Source", "Source settings (same input type only: file, text, colour…)"},
};

OBSData copyData(obs_data_t *from)
{
	OBSDataAutoRelease d = obs_data_create();
	obs_data_apply(d, from);
	return OBSData(d.Get());
}

/* our own auto gain filter goes with Audio, not Filters */
bool isAutoGainFilter(obs_source_t *f)
{
	const char *n = obs_source_get_name(f);
	return (n && QString::fromUtf8(n) == QString::fromUtf8(AutoGain::kFilterName)) || Ducking::isDuckingFilter(f) ||
	       InputTrim::isTrimFilter(f);
}

QString uniqueFilterName(obs_source_t *parent, const QString &want)
{
	QString name = want;
	for (int i = 2;; i++) {
		OBSSourceAutoRelease f = obs_source_get_filter_by_name(parent, name.toUtf8().constData());
		if (!f)
			return name;
		name = QStringLiteral("%1 %2").arg(want).arg(i);
	}
}

} // namespace

const PartInfo *parts(int &count)
{
	count = (int)(sizeof(kParts) / sizeof(kParts[0]));
	return kParts;
}

bool copy(const QString &key)
{
	Input *in = ENGINE->inputByKey(key);
	if (!in)
		return false;
	Clip c;
	c.valid = true;
	c.key = in->key;
	c.title = in->title;
	c.typeId = in->typeId();
	for (int l = 0; l < kMaxLayers; l++) {
		c.layers[l] = in->layers[l];
		c.layers[l].item = nullptr;
	}
	/* filters.array[num-1] is the top of OBS's list; enum walks it top first */
	obs_source_enum_filters(
		in->source,
		[](obs_source_t *, obs_source_t *f, void *param) {
			if (isAutoGainFilter(f))
				return;
			FilterCopy fc;
			fc.id = QString::fromUtf8(obs_source_get_id(f));
			fc.name = QString::fromUtf8(obs_source_get_name(f));
			fc.enabled = obs_source_enabled(f);
			OBSDataAutoRelease s = obs_source_get_settings(f);
			fc.settings = copyData(s);
			static_cast<Clip *>(param)->filters.push_back(fc);
		},
		&c);
	for (int i = 0; i < TRIGGERS->count(); i++) {
		const Trigger *t = TRIGGERS->at(i);
		if (t && t->input == key)
			c.triggers.push_back(*t);
	}
	c.volume = ENGINE->volumePercent(key);
	c.muted = ENGINE->isMuted(key);
	c.audioAlwaysOn = in->audioAlwaysOn;
	c.buses = in->audioBuses;
	c.autoGain = in->autoGain;
	c.duckRole = in->duckRole;
	c.trimDb = in->trimDb;
	c.chIn = in->chIn;
	c.chOut = in->chOut;
	c.zoom = in->zoom;
	c.panX = in->panX;
	c.panY = in->panY;
	c.loop = in->loop;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	c.sourceSettings = copyData(s);
	g_clip = std::move(c);
	blog(LOG_INFO, "[Tallyfox Studio] Copied the properties of input '%s'", in->title.toUtf8().constData());
	return true;
}

bool hasCopy()
{
	return g_clip.valid;
}
QString copiedTitle()
{
	return g_clip.title;
}
QString copiedTypeId()
{
	return g_clip.typeId;
}
QString copiedKey()
{
	return g_clip.key;
}

QString summary(unsigned part)
{
	if (!g_clip.valid)
		return QString();
	switch (part) {
	case Layers: {
		int n = 0;
		for (const auto &l : g_clip.layers)
			if (!l.inputKey.isEmpty())
				n++;
		return n ? QStringLiteral("%1 in use").arg(n) : QStringLiteral("none in use: pasting clears them");
	}
	case Filters: {
		QStringList names;
		for (const auto &f : g_clip.filters)
			names << f.name;
		return names.isEmpty() ? QStringLiteral("none") : names.join(", ");
	}
	case Triggers: {
		QStringList names;
		for (const auto &t : g_clip.triggers)
			names << t.name;
		return names.isEmpty() ? QStringLiteral("none") : names.join(", ");
	}
	case Audio:
		return QStringLiteral("%1%%2, %3%4")
			.arg(qRound(g_clip.volume))
			.arg(g_clip.muted ? ", muted" : "")
			.arg(g_clip.audioAlwaysOn ? "always on" : "follows video")
			.arg(g_clip.autoGain ? ", auto gain" : "");
	case Position:
		return QStringLiteral("zoom %1, pan %2 / %3").arg(g_clip.zoom).arg(g_clip.panX).arg(g_clip.panY);
	case Playback:
		return g_clip.loop ? QStringLiteral("loop on") : QStringLiteral("loop off");
	case Source:
		return g_clip.typeId;
	default:
		return QString();
	}
}

bool hasContent(unsigned part)
{
	if (!g_clip.valid)
		return false;
	switch (part) {
	case Layers:
		for (const auto &l : g_clip.layers)
			if (!l.inputKey.isEmpty())
				return true;
		return false;
	case Filters:
		return !g_clip.filters.empty();
	case Triggers:
		return !g_clip.triggers.empty();
	default:
		return true;
	}
}

QString paste(const QString &key, unsigned want, bool replace)
{
	Input *in = ENGINE->inputByKey(key);
	if (!g_clip.valid || !in)
		return QString();
	const bool self = key == g_clip.key;
	QStringList done;

	if (want & Layers) {
		for (int l = 0; l < kMaxLayers; l++) {
			const InputLayer &src = g_clip.layers[l];
			/* an input can't be its own layer */
			const QString layerKey = src.inputKey == key ? QString() : src.inputKey;
			ENGINE->setLayer(key, l, layerKey);
			ENGINE->setLayerRect(key, l, src.x, src.y, src.w, src.h);
			ENGINE->setLayerCrop(key, l, src.cropL, src.cropT, src.cropR, src.cropB);
			ENGINE->setLayerEnabled(key, l, src.enabled);
		}
		done << "layers";
	}

	if ((want & Filters) && !self) {
		if (replace) {
			std::vector<OBSSource> old;
			obs_source_enum_filters(
				in->source,
				[](obs_source_t *, obs_source_t *f, void *p) {
					if (!isAutoGainFilter(f))
						static_cast<std::vector<OBSSource> *>(p)->push_back(f);
				},
				&old);
			for (auto &f : old)
				obs_source_filter_remove(in->source, f);
		}
		/* obs_source_filter_add puts a filter at the bottom of the list, so add the
		 * copied list top first: the order comes out the same, below any filters kept */
		for (const auto &fc : g_clip.filters) {
			OBSDataAutoRelease s = obs_data_create();
			obs_data_apply(s, fc.settings);
			const QString name = uniqueFilterName(in->source, fc.name);
			OBSSourceAutoRelease f = obs_source_create_private(fc.id.toUtf8().constData(),
									  name.toUtf8().constData(), s);
			if (!f) {
				blog(LOG_WARNING, "[Tallyfox Studio] Paste: filter type '%s' is not available",
				     fc.id.toUtf8().constData());
				continue;
			}
			obs_source_set_enabled(f, fc.enabled);
			obs_source_filter_add(in->source, f);
		}
		done << "filters";
	}

	if ((want & Triggers) && !self) {
		if (replace) {
			QStringList ids;
			for (int i = 0; i < TRIGGERS->count(); i++)
				if (TRIGGERS->at(i)->input == key)
					ids << TRIGGERS->at(i)->id;
			for (const QString &id : ids)
				TRIGGERS->remove(id);
		}
		for (const Trigger &src : g_clip.triggers) {
			Trigger t;
			t.name = src.name.contains(g_clip.title) ? QString(src.name).replace(g_clip.title, in->title)
								  : src.name + " (" + in->title + ")";
			t.enabled = src.enabled;
			t.event = src.event;
			t.input = key;
			t.param = src.param;
			t.param2 = src.param2;
			t.conditions = src.conditions;
			for (auto &c : t.conditions) {
				if (c.arg1 == g_clip.key)
					c.arg1 = key;
			}
			t.actions = src.actions;
			/* steps aimed at the copied input now aim at this one */
			for (auto &a : t.actions)
				if (a.input == g_clip.key)
					a.input = key;
			/* hotkey bindings stay with the original trigger */
			TRIGGERS->add(t);
		}
		done << "triggers";
	}

	if (want & Audio) {
		ENGINE->setVolume(key, g_clip.volume);
		ENGINE->setMuted(key, g_clip.muted);
		ENGINE->setAudioAlwaysOn(key, g_clip.audioAlwaysOn);
		ENGINE->setAudioBuses(key, g_clip.buses);
		ENGINE->setAutoGain(key, g_clip.autoGain);
		ENGINE->setDuckRole(key, g_clip.duckRole);
		ENGINE->setInputTrim(key, g_clip.trimDb);
		ENGINE->setInputChannels(key, g_clip.chIn, g_clip.chOut);
		done << "audio";
	}

	if (want & Position) {
		ENGINE->setInputZoomPan(key, g_clip.zoom, g_clip.panX, g_clip.panY);
		done << "position";
	}

	if (want & Playback) {
		ENGINE->mediaSetLoop(key, g_clip.loop);
		done << "playback";
	}

	if ((want & Source) && !self) {
		if (in->typeId() == g_clip.typeId) {
			OBSDataAutoRelease s = obs_data_create();
			obs_data_apply(s, g_clip.sourceSettings);
			obs_source_update(in->source, s);
			done << "source settings";
		} else {
			blog(LOG_INFO, "[Tallyfox Studio] Paste: source settings skipped for '%s' (%s is not %s)",
			     in->title.toUtf8().constData(), in->typeId().toUtf8().constData(),
			     g_clip.typeId.toUtf8().constData());
		}
	}

	if (!done.isEmpty()) {
		blog(LOG_INFO, "[Tallyfox Studio] Pasted %s from '%s' onto '%s'", done.join(", ").toUtf8().constData(),
		     g_clip.title.toUtf8().constData(), in->title.toUtf8().constData());
		emit ENGINE->inputUpdated(key);
	}
	return done.join(", ");
}

unsigned parseParts(const QString &text, QString *unknown)
{
	const QString t = text.trimmed();
	if (t.isEmpty() || t.compare("All", Qt::CaseInsensitive) == 0)
		return AllButSource;
	unsigned bits = 0;
	QStringList bad;
	for (QString w : t.split(QRegularExpression("[,;| ]+"), Qt::SkipEmptyParts)) {
		bool found = false;
		if (w.compare("Everything", Qt::CaseInsensitive) == 0) {
			bits |= AllButSource | Source;
			continue;
		}
		for (const auto &p : kParts) {
			if (w.compare(QString::fromLatin1(p.name), Qt::CaseInsensitive) == 0 ||
			    (w.compare("Filter", Qt::CaseInsensitive) == 0 && p.part == Filters) ||
			    (w.compare("Layer", Qt::CaseInsensitive) == 0 && p.part == Layers) ||
			    (w.compare("Trigger", Qt::CaseInsensitive) == 0 && p.part == Triggers)) {
				bits |= p.part;
				found = true;
			}
		}
		if (!found)
			bad << w;
	}
	if (unknown)
		*unknown = bad.join(", ");
	return bits;
}

void clear()
{
	g_clip = Clip();
}

} // namespace InputProps
