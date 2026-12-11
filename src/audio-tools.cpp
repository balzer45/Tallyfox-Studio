/*
 * Tallyfox Studio - per-input audio tools (OBS audio filters)
 */
#include "audio-tools.hpp"

#include <obs.hpp>
#include <algorithm>
#include <vector>

namespace AudioTools {

const char *filterId(Tool t)
{
	switch (t) {
	case NoiseSuppression: {
		/* v2 (RNNoise) where it exists */
		static const bool v2 = obs_source_get_display_name("noise_suppress_filter_v2") != nullptr;
		return v2 ? "noise_suppress_filter_v2" : "noise_suppress_filter";
	}
	case Gate: return "noise_gate_filter";
	case EQ: return "basic_eq_filter";
	case Compressor: return "compressor_filter";
	case Limiter: return "limiter_filter";
	default: return "";
	}
}

QString toolName(Tool t)
{
	static const char *n[] = {"NoiseSuppression", "Gate", "EQ", "Compressor", "Limiter"};
	return t < Count ? QString(n[t]) : QString();
}

QString filterName(Tool t)
{
	static const char *n[] = {"Noise Suppression", "Noise Gate", "EQ", "Compressor", "Limiter"};
	return t < Count ? QStringLiteral("Tallyfox %1").arg(n[t]) : QString();
}

bool toolFromName(const QString &name, Tool &out)
{
	const QString s = name.trimmed().toLower().remove(' ');
	for (int i = 0; i < Count; i++)
		if (s == toolName((Tool)i).toLower()) {
			out = (Tool)i;
			return true;
		}
	if (s == "noisegate") {
		out = Gate;
		return true;
	}
	if (s == "noise" || s == "denoise" || s == "noisereduction") {
		out = NoiseSuppression;
		return true;
	}
	return false;
}

static bool toolOf(obs_source_t *filter, Tool &out)
{
	const QString n = QString::fromUtf8(obs_source_get_name(filter));
	for (int i = 0; i < Count; i++)
		if (n == filterName((Tool)i)) {
			out = (Tool)i;
			return true;
		}
	return false;
}

static obs_source_t *find(obs_source_t *src, Tool t) /* caller releases */
{
	return src ? obs_source_get_filter_by_name(src, filterName(t).toUtf8().constData()) : nullptr;
}

static void defaults(Tool t, obs_data_t *s)
{
	switch (t) {
	case NoiseSuppression:
		obs_data_set_string(s, "method", "rnnoise");
		obs_data_set_int(s, "suppress_level", -30);
		break;
	case Gate:
		obs_data_set_double(s, "close_threshold", -45.0);
		obs_data_set_double(s, "open_threshold", -38.0);
		obs_data_set_int(s, "attack_time", 10);
		obs_data_set_int(s, "hold_time", 200);
		obs_data_set_int(s, "release_time", 150);
		break;
	case EQ:
		obs_data_set_double(s, "low", 0.0);
		obs_data_set_double(s, "mid", 0.0);
		obs_data_set_double(s, "high", 0.0);
		break;
	case Compressor:
		obs_data_set_double(s, "ratio", 4.0);
		obs_data_set_double(s, "threshold", -20.0);
		obs_data_set_int(s, "attack_time", 6);
		obs_data_set_int(s, "release_time", 60);
		obs_data_set_double(s, "output_gain", 0.0);
		break;
	case Limiter:
		obs_data_set_double(s, "threshold", -3.0);
		obs_data_set_int(s, "release_time", 60);
		break;
	default:
		break;
	}
}

/* create the filter (off) and put it in chain order: suppression, gate, EQ, compressor, limiter */
static obs_source_t *ensure(obs_source_t *src, Tool t) /* caller releases */
{
	if (obs_source_t *f = find(src, t))
		return f;
	OBSDataAutoRelease s = obs_data_create();
	defaults(t, s);
	obs_source_t *f = obs_source_create_private(filterId(t), filterName(t).toUtf8().constData(), s);
	if (!f)
		return nullptr;
	obs_source_set_enabled(f, false);
	obs_source_filter_add(src, f); /* lands last in the chain (array index 0) */
	/* OBS runs filters from the highest array index down. Move the new tool above
	 * (= before) any later tool so the chain runs suppression, gate, EQ, compressor, limiter. */
	for (int guard = 0; guard < 64; guard++) {
		std::vector<obs_source_t *> list;
		obs_source_enum_filters(
			src, [](obs_source_t *, obs_source_t *flt, void *p) { static_cast<std::vector<obs_source_t *> *>(p)->push_back(flt); },
			&list);
		std::reverse(list.begin(), list.end()); /* enum gives processing order; we want array order */
		const int i = obs_source_filter_get_index(src, f);
		if (i < 0 || i + 1 >= (int)list.size())
			break;
		Tool above;
		if (!toolOf(list[(size_t)i + 1], above) || above <= t)
			break;
		obs_source_filter_set_order(src, f, OBS_ORDER_MOVE_UP);
		if (obs_source_filter_get_index(src, f) != i + 1)
			break; /* didn't move as expected: stop rather than loop */
	}
	return f;
}

bool isOn(obs_source_t *src, Tool t)
{
	OBSSourceAutoRelease f = find(src, t);
	return f && obs_source_enabled(f);
}

bool anyOn(obs_source_t *src)
{
	for (int i = 0; i < Count; i++)
		if (isOn(src, (Tool)i))
			return true;
	return false;
}

void setOn(obs_source_t *src, Tool t, bool on)
{
	if (!src)
		return;
	if (!on) {
		OBSSourceAutoRelease f = find(src, t);
		if (f)
			obs_source_set_enabled(f, false);
		return;
	}
	OBSSourceAutoRelease f = ensure(src, t);
	if (f)
		obs_source_set_enabled(f, true);
}

obs_data_t *settings(obs_source_t *src, Tool t)
{
	OBSSourceAutoRelease f = find(src, t); /* opening the window adds nothing */
	if (!f) {
		obs_data_t *s = obs_data_create();
		defaults(t, s);
		return s;
	}
	return obs_source_get_settings(f);
}

void update(obs_source_t *src, Tool t, obs_data_t *changes)
{
	OBSSourceAutoRelease f = src ? ensure(src, t) : nullptr;
	if (f)
		obs_source_update(f, changes);
}

void applyVoicePreset(obs_source_t *src)
{
	for (Tool t : {NoiseSuppression, Gate, Compressor, Limiter}) {
		OBSDataAutoRelease s = obs_data_create();
		defaults(t, s);
		update(src, t, s);
		setOn(src, t, true);
	}
}

}
