/*
 * Tallyfox Studio - small live pictures for the web controller.
 *
 * GET /thumb?feed=program|preview|<input number>&w=<width> answers with a JPEG (or PNG where
 * Qt has no JPEG writer) of that feed, a few times a second at most.
 *
 * Nothing is drawn unless a web page asked for that feed in the last few seconds. While one
 * does, OBS's render thread draws the feed small into a texture and copies it back one round
 * later (so the GPU is never waited on); the web server's thread encodes the picture only when
 * a page asks for it.
 */
#pragma once

#include <QByteArray>
#include <QString>

namespace WebThumbs {

void start(); /* main thread: OBS is running */
void stop();  /* main thread: before OBS shuts down */

/* web server thread: the latest picture of feed ("program", "preview", "input:<key>"),
 * width w; empty until the first one is ready. Asking keeps the feed being drawn. */
QByteArray picture(const QString &feed, int w, QByteArray *contentType);

/* main thread, a few times a second: find the sources of the feeds being asked for */
void resolveSources();

} // namespace WebThumbs
