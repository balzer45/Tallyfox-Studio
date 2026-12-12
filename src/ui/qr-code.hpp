/*
 * Tallyfox Studio - QR codes (for links a phone should open)
 */
#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>

namespace QrCode {

/* black on white with a 4-module quiet zone; scale = pixels per module. Null image if the text
 * is too long for a QR code. */
QImage image(const QString &text, int scale = 8);
/* the same as an SVG document (sharp at any size, small: for the web controller) */
QByteArray svg(const QString &text);

} // namespace QrCode
