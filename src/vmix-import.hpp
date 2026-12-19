/*
 * Tallyfox Studio - opening vMix presets (.vmix) and bundles (.vmixZip)
 *
 * A preset is read and the show is rebuilt with Tallyfox's own inputs, in the same order (so
 * input numbers, and the API calls and shortcuts that use them, stay the same): files, pictures,
 * colours, cameras and microphones (found again by their names), NDI, web pages, lists, GT
 * titles (redrawn from the .gtzip when it can be found, otherwise a plain title with the same
 * fields), Mix and Output inputs, layers and their positions, audio levels and buses, overlay
 * channels, Program and Preview, shortcuts, triggers, data sources and stream destinations.
 * What has no Tallyfox counterpart (a vMix script, a virtual set, PowerPoint, Zoom) keeps its
 * place in the list as an empty input and is listed in the report shown at the end.
 *
 * A bundle is unpacked next to itself first; the preset's media paths then point there. Files
 * a preset made on another computer can't find are looked for by name beside the preset.
 */
#pragma once

#include <QJsonObject>
#include <QString>
#include <memory>

class QWidget;

namespace VmixImport {

struct Project; /* a preset that was read */

bool isVmixFile(const QString &path);

/* reads a preset or bundle (a bundle is unpacked first); nullptr after telling why */
std::shared_ptr<Project> load(QWidget *parent, const QString &path);

QString suggestedName(const Project &p);
/* {"tallyfox_project": {"canvas": {...}}} for Projects' format check (empty: unknown) */
QJsonObject canvasDoc(const Project &p);

/* whole: rebuild the show in the (new, empty) current project: inputs, Program and Preview,
 * overlays, buses, shortcuts, data sources, outputs. Otherwise only add its inputs (with their
 * layers and triggers) after the ones there. Shows what came over at the end. */
void build(QWidget *parent, const Project &p, bool whole);

} // namespace VmixImport
