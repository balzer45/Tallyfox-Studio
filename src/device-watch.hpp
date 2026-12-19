#pragma once

#include <QPair>
#include <QString>
#include <QVector>

struct obs_source;
typedef struct obs_source obs_source_t;

/* Cameras and capture cards that are unplugged and plugged back in.
 *
 * OBS's capture plugins only take a device back when it returns with exactly the same ID
 * (macOS and Linux), and on Windows (DirectShow) not at all. When the operating system
 * reports that capture devices came or went, this looks at every camera input:
 *  - a device that came back under the same ID is reopened (Windows; macOS and Linux do
 *    that themselves);
 *  - a device that came back under a new ID (another USB port, a new /dev/videoN, a new
 *    unique ID) is found again by its name and the input switches to it.
 * It costs nothing while no device is plugged in or out: it reacts to the system's own
 * device notifications, no polling. */
namespace DeviceWatch {
void start();           /* once OBS has loaded its sources */
void stop();            /* OBS is closing */
void checkSoon(int ms); /* e.g. after a project was opened */
/* the devices connected now that this input's device setting `key` can pick: (name, id) */
QVector<QPair<QString, QString>> connectedDevices(obs_source_t *src, const char *key);
} // namespace DeviceWatch
