#include "zip-store.hpp"
#include "inflate.hpp"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QtEndian>

namespace {

constexpr quint32 kLocalSig = 0x04034b50;
constexpr quint32 kCentralSig = 0x02014b50;
constexpr quint32 kEndSig = 0x06054b50;
constexpr quint32 kEnd64Sig = 0x06064b50;
constexpr quint32 kEnd64LocatorSig = 0x07064b50;
constexpr quint32 k32Max = 0xFFFFFFFFu;
constexpr quint16 kUtf8Flag = 1 << 11;
constexpr qint64 kChunk = 4 * 1024 * 1024;

const quint32 *crcTable()
{
	static quint32 table[256];
	static bool ready = false;
	if (!ready) {
		for (quint32 i = 0; i < 256; i++) {
			quint32 c = i;
			for (int k = 0; k < 8; k++)
				c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			table[i] = c;
		}
		ready = true;
	}
	return table;
}

quint32 crcUpdate(quint32 crc, const char *data, qint64 len)
{
	const quint32 *t = crcTable();
	crc = ~crc;
	const auto *p = reinterpret_cast<const unsigned char *>(data);
	for (qint64 i = 0; i < len; i++)
		crc = t[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
	return ~crc;
}

void put16(QByteArray &b, quint16 v)
{
	char x[2];
	qToLittleEndian(v, x);
	b.append(x, 2);
}
void put32(QByteArray &b, quint32 v)
{
	char x[4];
	qToLittleEndian(v, x);
	b.append(x, 4);
}
void put64(QByteArray &b, quint64 v)
{
	char x[8];
	qToLittleEndian(v, x);
	b.append(x, 8);
}
quint16 get16(const char *p)
{
	return qFromLittleEndian<quint16>(p);
}
quint32 get32(const char *p)
{
	return qFromLittleEndian<quint32>(p);
}
quint64 get64(const char *p)
{
	return qFromLittleEndian<quint64>(p);
}

void dosDateTime(const QDateTime &dt, quint16 &time, quint16 &date)
{
	QDateTime t = dt.isValid() ? dt : QDateTime::currentDateTime();
	QDate d = t.date();
	QTime tm = t.time();
	int year = qBound(1980, d.year(), 2107);
	date = (quint16)(((year - 1980) << 9) | (d.month() << 5) | d.day());
	time = (quint16)((tm.hour() << 11) | (tm.minute() << 5) | (tm.second() / 2));
}

} // namespace

/* ---------------------------------------------------------------- writer */

bool ZipWriter::open(const QString &path)
{
	m_entries.clear();
	m_done = 0;
	m_file.setFileName(path);
	if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		m_error = m_file.errorString();
		return false;
	}
	return true;
}

bool ZipWriter::writeLocalHeader(Entry &e, quint64 size)
{
	const bool zip64 = size >= k32Max;
	e.offset = (quint64)m_file.pos();
	QByteArray h;
	put32(h, kLocalSig);
	put16(h, zip64 ? 45 : 20);
	put16(h, kUtf8Flag);
	put16(h, 0); /* stored */
	put16(h, e.dosTime);
	put16(h, e.dosDate);
	put32(h, 0); /* crc, patched after the data */
	put32(h, zip64 ? k32Max : (quint32)size);
	put32(h, zip64 ? k32Max : (quint32)size);
	put16(h, (quint16)e.name.size());
	put16(h, zip64 ? 20 : 0);
	h.append(e.name);
	if (zip64) {
		put16(h, 0x0001);
		put16(h, 16);
		put64(h, size);
		put64(h, size);
	}
	if (m_file.write(h) != h.size()) {
		m_error = m_file.errorString();
		return false;
	}
	return true;
}

bool ZipWriter::patchLocalHeader(const Entry &e)
{
	const qint64 end = m_file.pos();
	char crc[4];
	qToLittleEndian(e.crc, crc);
	if (!m_file.seek((qint64)e.offset + 14) || m_file.write(crc, 4) != 4 || !m_file.seek(end)) {
		m_error = m_file.errorString();
		return false;
	}
	return true;
}

bool ZipWriter::addData(const QString &name, const QByteArray &data)
{
	Entry e;
	e.name = name.toUtf8();
	e.size = (quint64)data.size();
	dosDateTime(QDateTime::currentDateTime(), e.dosTime, e.dosDate);
	if (!writeLocalHeader(e, e.size))
		return false;
	e.crc = crcUpdate(0, data.constData(), data.size());
	if (m_file.write(data) != data.size()) {
		m_error = m_file.errorString();
		return false;
	}
	if (!patchLocalHeader(e))
		return false;
	m_entries.push_back(e);
	return true;
}

bool ZipWriter::addFile(const QString &name, const QString &sourcePath, const ZipProgress &progress)
{
	QFile in(sourcePath);
	if (!in.open(QIODevice::ReadOnly)) {
		m_error = QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(sourcePath), in.errorString());
		return false;
	}
	Entry e;
	e.name = name.toUtf8();
	e.size = (quint64)in.size();
	dosDateTime(QFileInfo(sourcePath).lastModified(), e.dosTime, e.dosDate);
	if (!writeLocalHeader(e, e.size))
		return false;
	QByteArray buf;
	quint64 copied = 0;
	quint32 crc = 0;
	while (copied < e.size) {
		buf = in.read(kChunk);
		if (buf.isEmpty()) {
			m_error = QStringLiteral("%1 could not be read to the end (%2)")
					  .arg(QDir::toNativeSeparators(sourcePath), in.errorString());
			return false;
		}
		crc = crcUpdate(crc, buf.constData(), buf.size());
		if (m_file.write(buf) != buf.size()) {
			m_error = m_file.errorString();
			return false;
		}
		copied += (quint64)buf.size();
		m_done += buf.size();
		if (progress && !progress(m_done)) {
			m_error = QStringLiteral("Cancelled");
			return false;
		}
	}
	e.crc = crc;
	if (!patchLocalHeader(e))
		return false;
	m_entries.push_back(e);
	return true;
}

bool ZipWriter::finish()
{
	const quint64 cdStart = (quint64)m_file.pos();
	QByteArray cd;
	for (const Entry &e : m_entries) {
		const bool bigSize = e.size >= k32Max;
		const bool bigOffset = e.offset >= k32Max;
		QByteArray extra;
		if (bigSize || bigOffset) {
			QByteArray body;
			if (bigSize) {
				put64(body, e.size);
				put64(body, e.size);
			}
			if (bigOffset)
				put64(body, e.offset);
			put16(extra, 0x0001);
			put16(extra, (quint16)body.size());
			extra.append(body);
		}
		const bool zip64 = !extra.isEmpty();
		put32(cd, kCentralSig);
		put16(cd, zip64 ? 45 : 20);
		put16(cd, zip64 ? 45 : 20);
		put16(cd, kUtf8Flag);
		put16(cd, 0);
		put16(cd, e.dosTime);
		put16(cd, e.dosDate);
		put32(cd, e.crc);
		put32(cd, bigSize ? k32Max : (quint32)e.size);
		put32(cd, bigSize ? k32Max : (quint32)e.size);
		put16(cd, (quint16)e.name.size());
		put16(cd, (quint16)extra.size());
		put16(cd, 0); /* comment */
		put16(cd, 0); /* disk */
		put16(cd, 0); /* internal attributes */
		put32(cd, 0); /* external attributes */
		put32(cd, bigOffset ? k32Max : (quint32)e.offset);
		cd.append(e.name);
		cd.append(extra);
	}
	const quint64 cdSize = (quint64)cd.size();
	const quint64 count = (quint64)m_entries.size();
	QByteArray end;
	const bool zip64 = count >= 0xFFFF || cdStart >= k32Max || cdSize >= k32Max;
	if (zip64) {
		const quint64 end64At = cdStart + cdSize;
		put32(end, kEnd64Sig);
		put64(end, 44);
		put16(end, 45);
		put16(end, 45);
		put32(end, 0);
		put32(end, 0);
		put64(end, count);
		put64(end, count);
		put64(end, cdSize);
		put64(end, cdStart);
		put32(end, kEnd64LocatorSig);
		put32(end, 0);
		put64(end, end64At);
		put32(end, 1);
	}
	put32(end, kEndSig);
	put16(end, 0);
	put16(end, 0);
	put16(end, zip64 ? 0xFFFF : (quint16)count);
	put16(end, zip64 ? 0xFFFF : (quint16)count);
	put32(end, zip64 ? k32Max : (quint32)cdSize);
	put32(end, zip64 ? k32Max : (quint32)cdStart);
	put16(end, 0);
	if (m_file.write(cd) != cd.size() || m_file.write(end) != end.size() || !m_file.flush()) {
		m_error = m_file.errorString();
		return false;
	}
	m_file.close();
	return true;
}

void ZipWriter::abort()
{
	if (m_file.isOpen())
		m_file.close();
	m_file.remove();
}

/* ---------------------------------------------------------------- reader */

bool ZipReader::open(const QString &path)
{
	m_entries.clear();
	m_done = 0;
	m_file.setFileName(path);
	if (!m_file.open(QIODevice::ReadOnly)) {
		m_error = m_file.errorString();
		return false;
	}
	const qint64 size = m_file.size();
	const qint64 tailLen = qMin<qint64>(size, 22 + 65535);
	m_file.seek(size - tailLen);
	const QByteArray tail = m_file.read(tailLen);
	qint64 endAt = -1;
	for (qint64 i = tail.size() - 22; i >= 0; i--)
		if (get32(tail.constData() + i) == kEndSig) {
			endAt = i;
			break;
		}
	if (endAt < 0) {
		m_error = QStringLiteral("This file is not a zip bundle.");
		return false;
	}
	const char *e = tail.constData() + endAt;
	quint64 count = get16(e + 10);
	quint64 cdSize = get32(e + 12);
	quint64 cdStart = get32(e + 16);
	if (count == 0xFFFF || cdSize == k32Max || cdStart == k32Max) {
		/* ZIP64: the locator sits right before the end record */
		const qint64 locAt = size - tailLen + endAt - 20;
		if (locAt < 0 || !m_file.seek(locAt)) {
			m_error = QStringLiteral("The bundle's ZIP64 directory is missing.");
			return false;
		}
		const QByteArray loc = m_file.read(20);
		if (loc.size() != 20 || get32(loc.constData()) != kEnd64LocatorSig) {
			m_error = QStringLiteral("The bundle's ZIP64 directory is missing.");
			return false;
		}
		m_file.seek((qint64)get64(loc.constData() + 8));
		const QByteArray e64 = m_file.read(56);
		if (e64.size() != 56 || get32(e64.constData()) != kEnd64Sig) {
			m_error = QStringLiteral("The bundle's ZIP64 directory is damaged.");
			return false;
		}
		count = get64(e64.constData() + 32);
		cdSize = get64(e64.constData() + 40);
		cdStart = get64(e64.constData() + 48);
	}
	if (cdStart + cdSize > (quint64)size || cdSize > 256ull * 1024 * 1024) {
		m_error = QStringLiteral("The bundle's file list is damaged.");
		return false;
	}
	m_file.seek((qint64)cdStart);
	const QByteArray cd = m_file.read((qint64)cdSize);
	qint64 p = 0;
	for (quint64 n = 0; n < count; n++) {
		if (p + 46 > cd.size() || get32(cd.constData() + p) != kCentralSig) {
			m_error = QStringLiteral("The bundle's file list is damaged.");
			return false;
		}
		const char *c = cd.constData() + p;
		Entry en;
		en.flags = get16(c + 8);
		en.method = get16(c + 10);
		en.crc = get32(c + 16);
		en.compressedSize = get32(c + 20);
		en.size = get32(c + 24);
		const quint16 nlen = get16(c + 28), xlen = get16(c + 30), clen = get16(c + 32);
		en.headerOffset = get32(c + 42);
		if (p + 46 + nlen + xlen + clen > cd.size()) {
			m_error = QStringLiteral("The bundle's file list is damaged.");
			return false;
		}
		const QByteArray rawName(c + 46, nlen);
		en.name = (en.flags & kUtf8Flag) ? QString::fromUtf8(rawName) : QString::fromLatin1(rawName);
		en.name.replace('\\', '/');
		/* ZIP64 extra field: only the values that overflowed are present, in this order */
		const char *x = c + 46 + nlen;
		for (int xp = 0; xp + 4 <= xlen;) {
			const quint16 id = get16(x + xp), len = get16(x + xp + 2);
			if (id == 0x0001) {
				int q = xp + 4;
				if (en.size == k32Max && q + 8 <= xp + 4 + len) {
					en.size = get64(x + q);
					q += 8;
				}
				if (en.compressedSize == k32Max && q + 8 <= xp + 4 + len) {
					en.compressedSize = get64(x + q);
					q += 8;
				}
				if (en.headerOffset == k32Max && q + 8 <= xp + 4 + len)
					en.headerOffset = get64(x + q);
			}
			xp += 4 + len;
		}
		m_entries.push_back(en);
		p += 46 + nlen + xlen + clen;
	}
	return true;
}

const ZipReader::Entry *ZipReader::find(const QString &name) const
{
	for (const Entry &e : m_entries)
		if (e.name.compare(name, Qt::CaseInsensitive) == 0)
			return &e;
	return nullptr;
}

quint64 ZipReader::totalSize() const
{
	quint64 t = 0;
	for (const Entry &e : m_entries)
		t += e.size;
	return t;
}

bool ZipReader::safeName(const QString &name)
{
	if (name.isEmpty() || name.startsWith('/') || name.contains(':'))
		return false;
	for (const QString &part : name.split('/'))
		if (part == "..")
			return false;
	return true;
}

bool ZipReader::checkMethod(const Entry &e)
{
	if (e.flags & 1) {
		m_error = QStringLiteral("%1 is encrypted.").arg(e.name);
		return false;
	}
	if (e.method != 0 || e.compressedSize != e.size) {
		m_error = QStringLiteral("This zip was re-packed with compression, which Tallyfox can't unpack. "
					 "Unzip it with your system's zip tool and open the .tallyfox file inside.");
		return false;
	}
	return true;
}

bool ZipReader::dataOffset(const Entry &e, quint64 &offset)
{
	if (!m_file.seek((qint64)e.headerOffset)) {
		m_error = m_file.errorString();
		return false;
	}
	const QByteArray h = m_file.read(30);
	if (h.size() != 30 || get32(h.constData()) != kLocalSig) {
		m_error = QStringLiteral("%1 is damaged in the bundle.").arg(e.name);
		return false;
	}
	offset = e.headerOffset + 30 + get16(h.constData() + 26) + get16(h.constData() + 28);
	return true;
}

QByteArray ZipReader::read(const Entry &e, qint64 maxSize)
{
	quint64 off = 0;
	if (!checkMethod(e) || (qint64)e.size > maxSize || !dataOffset(e, off) || !m_file.seek((qint64)off))
		return {};
	QByteArray data = m_file.read((qint64)e.size);
	if ((quint64)data.size() != e.size || crcUpdate(0, data.constData(), data.size()) != e.crc) {
		m_error = QStringLiteral("%1 is damaged in the bundle.").arg(e.name);
		return {};
	}
	return data;
}

QByteArray ZipReader::readAny(const Entry &e, qint64 maxSize)
{
	if (e.method == 0)
		return read(e, maxSize);
	quint64 off = 0;
	if ((e.flags & 1) || e.method != 8 || (qint64)e.size > maxSize || (qint64)e.compressedSize > maxSize ||
	    !dataOffset(e, off) || !m_file.seek((qint64)off))
		return {};
	const QByteArray packed = m_file.read((qint64)e.compressedSize);
	if ((quint64)packed.size() != e.compressedSize)
		return {};
	QByteArray data = Inflate::raw(packed, (qint64)e.size, maxSize);
	if ((quint64)data.size() != e.size || crcUpdate(0, data.constData(), data.size()) != e.crc) {
		m_error = QStringLiteral("%1 could not be unpacked.").arg(e.name);
		return {};
	}
	return data;
}

bool ZipReader::extract(const Entry &e, const QString &destPath, const ZipProgress &progress)
{
	quint64 off = 0;
	if (!checkMethod(e) || !dataOffset(e, off) || !m_file.seek((qint64)off))
		return false;
	QDir().mkpath(QFileInfo(destPath).absolutePath());
	QFile out(destPath);
	if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		m_error = QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(destPath), out.errorString());
		return false;
	}
	quint64 left = e.size;
	quint32 crc = 0;
	while (left > 0) {
		const QByteArray buf = m_file.read(qMin<qint64>(kChunk, (qint64)left));
		if (buf.isEmpty()) {
			m_error = QStringLiteral("The bundle ends early (it may not have finished copying).");
			out.remove();
			return false;
		}
		crc = crcUpdate(crc, buf.constData(), buf.size());
		if (out.write(buf) != buf.size()) {
			m_error = QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(destPath), out.errorString());
			out.remove();
			return false;
		}
		left -= (quint64)buf.size();
		m_done += buf.size();
		if (progress && !progress(m_done)) {
			m_error = QStringLiteral("Cancelled");
			out.remove();
			return false;
		}
	}
	out.close();
	if (crc != e.crc) {
		m_error = QStringLiteral("%1 is damaged in the bundle.").arg(e.name);
		out.remove();
		return false;
	}
	return true;
}
