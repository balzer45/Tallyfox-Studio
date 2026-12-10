/*
 * Tallyfox Studio - vMix-style projects: File > New / Open / Save / Save As / Save Bundle /
 * Import Inputs.
 *
 * A Tallyfox project is the OBS scene collection it lives in (Tallyfox's inputs, overlays,
 * outputs, triggers and shortcuts are saved inside it), so:
 *   - a project file (.tallyfox) is that scene collection's JSON plus a "tallyfox_project"
 *     header (version, canvas size, frame rate). Media is referenced where it is on disk.
 *   - a bundle (.zip) is the project plus copies of every media file it uses (videos, images,
 *     audio, slideshow folders, LUTs, ...), with paths made relative, so the show can be moved
 *     to another computer. Opening one unpacks it into a folder of your choice.
 *   - opening a project adds it as a new OBS scene collection and switches to it; the
 *     collection you were on stays in OBS's Scene Collection menu, untouched.
 *   - Import Inputs copies chosen inputs (with their layers) from a project, bundle or OBS
 *     scene collection into the current one.
 */
#pragma once

#include <QString>

class QMenu;
class QWidget;

namespace Projects {

/* fills a File menu (Open Recent is rebuilt each time the menu opens) */
void buildFileMenu(QMenu *file, QWidget *parent);

void newProject(QWidget *parent);
void openProject(QWidget *parent, const QString &path = QString());
void save(QWidget *parent);
void saveAs(QWidget *parent);
void saveBundle(QWidget *parent);
void importInputs(QWidget *parent);

/* the current scene collection's name, and the project file it is linked to (may be empty) */
QString currentName();
/* the JSON file OBS keeps the current scene collection in (may be empty) */
QString currentCollectionFile();
QString currentFile();

} // namespace Projects
