/*
 * Tallyfox Studio - raw DEFLATE decoder (for reading .xlsx files), after
 * Mark Adler's public-domain "puff".
 */
#pragma once

#include <QByteArray>

namespace Inflate {
/* decompress raw deflate data; empty on error. expectedSize is a hint. */
QByteArray raw(const QByteArray &in, qint64 expectedSize = 0, qint64 maxSize = 256 * 1024 * 1024);
}
