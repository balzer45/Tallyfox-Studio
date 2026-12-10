/*
 * Tallyfox Studio - copy properties from one input and paste them onto others
 * (layers, filters, input triggers, audio, position, playback, source settings).
 */
#pragma once

#include <QString>
#include <QStringList>

namespace InputProps {

enum Part : unsigned {
	Layers = 1u << 0,
	Filters = 1u << 1,
	Triggers = 1u << 2,
	Audio = 1u << 3,    /* volume, mute, audio follows video, buses, auto gain */
	Position = 1u << 4, /* zoom and pan */
	Playback = 1u << 5, /* loop */
	Source = 1u << 6,   /* the source's own settings (same type only) */
	AllButSource = Layers | Filters | Triggers | Audio | Position | Playback,
};

struct PartInfo {
	Part part;
	const char *name; /* also the API name */
	const char *label;
};
const PartInfo *parts(int &count);

/* takes a snapshot of the input's properties; later changes to it don't matter */
bool copy(const QString &inputKey);
bool hasCopy();
QString copiedTitle();     /* the input copied from */
QString copiedTypeId();    /* its source type (unversioned) */
QString copiedKey();
QString summary(unsigned part); /* "3 in use", filter names... for the paste dialog */
bool hasContent(unsigned part); /* false: the copy has no layers / filters / triggers */

/* apply the selected parts to one input. replace: filters and this input's own
 * triggers are replaced (otherwise the pasted ones are added after them).
 * Returns what was pasted, e.g. "layers, filters", or an empty string. */
QString paste(const QString &inputKey, unsigned parts, bool replace = true);

/* "Layers,Filters" -> bits; empty or "All" -> AllButSource */
unsigned parseParts(const QString &text, QString *unknown = nullptr);

void clear(); /* on shutdown */

} // namespace InputProps
