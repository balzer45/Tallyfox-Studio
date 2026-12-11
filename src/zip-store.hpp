/*
 * Tallyfox Studio - a minimal ZIP reader/writer for project bundles.
 *
 * Entries are "stored" (not compressed): bundles are mostly video, audio and images that are
 * compressed already, and storing keeps saving and opening at disk speed. ZIP64 is used when an
 * entry or the archive passes 4 GB, so long recordings fit. Any zip tool can open a bundle; a
 * zip re-made with compression is refused with a clear message.
 */
#pragma once

#include <QByteArray>
#include <QFile>
#include <QString>
#include <QVector>
#include <functional>

/* return false to cancel */
using ZipProgress = std::function<bool(qint64 bytesDone)>;

class ZipWriter {
public:
	bool open(const QString &path);
	bool addData(const QString &name, const QByteArray &data);
	bool addFile(const QString &name, const QString &sourcePath, const ZipProgress &progress = {});
	bool finish();
	void abort(); /* closes and deletes the partial file */
	QString error() const { return m_error; }

private:
	struct Entry {
		QByteArray name;
		quint32 crc = 0;
		quint64 size = 0;
		quint64 offset = 0;
		quint16 dosTime = 0, dosDate = 0;
	};
	bool writeLocalHeader(Entry &e, quint64 size);
	bool patchLocalHeader(const Entry &e);
	QFile m_file;
	QVector<Entry> m_entries;
	QString m_error;
	qint64 m_done = 0;
};

class ZipReader {
public:
	struct Entry {
		QString name;
		quint16 method = 0;
		quint16 flags = 0;
		quint32 crc = 0;
		quint64 compressedSize = 0;
		quint64 size = 0;
		quint64 headerOffset = 0;
		bool isDir() const { return name.endsWith('/'); }
	};
	bool open(const QString &path);
	const QVector<Entry> &entries() const { return m_entries; }
	const Entry *find(const QString &name) const;
	QByteArray read(const Entry &e, qint64 maxSize = 64 * 1024 * 1024);
	/* like read(), also for deflated entries (spreadsheets and other ordinary zips) */
	QByteArray readAny(const Entry &e, qint64 maxSize = 64 * 1024 * 1024);
	bool extract(const Entry &e, const QString &destPath, const ZipProgress &progress = {});
	quint64 totalSize() const;
	QString error() const { return m_error; }
	/* a name that is safe to unpack below a folder (no "..", drive letters or absolute paths) */
	static bool safeName(const QString &name);

private:
	bool dataOffset(const Entry &e, quint64 &offset);
	bool checkMethod(const Entry &e);
	QFile m_file;
	QVector<Entry> m_entries;
	QString m_error;
	qint64 m_done = 0;
};
