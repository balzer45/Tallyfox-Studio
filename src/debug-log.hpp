/*
 * Tallyfox Studio - debug report
 *
 * One click copies what is needed to diagnose a problem: Tallyfox's state
 * (outputs, calls, transitions, API) and the current OBS log, with stream
 * keys, tokens and passwords masked.
 */
#pragma once

#include <QString>

class QWidget;

namespace DebugLog {

/* the whole report as plain text */
QString buildReport();
/* copy it to the clipboard and say so; returns the size in characters */
void copyToClipboard(QWidget *parent);
/* ask for a file and save it there */
void saveToFile(QWidget *parent);

} // namespace DebugLog
