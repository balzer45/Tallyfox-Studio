/*
 * Tallyfox Studio - List inputs (playlists of video and music files)
 *
 * A List is an ordinary OBS Media Source (ffmpeg_source) that Tallyfox moves from file to
 * file. Meters, headphones, auto gain, filters and the timeline therefore work as for any
 * media input, and the time shown is the clip's own. The list itself lives in the
 * source's private settings, which OBS saves with the source and the Media Source never
 * reads, so editing the list never interrupts the clip that is playing.
 *
 *   - every item can be checked or unchecked at any time; unchecked items are skipped
 *   - Auto Next: when a clip ends, the next checked item plays
 *   - Auto First: when the list goes to output, it starts from the first checked item
 *   - Loop: after the last checked item, start again at the first
 *   - a list made from a folder follows the folder: new files are added, deleted ones go
 */
#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <obs.hpp>

struct Input;
class QFileSystemWatcher;

struct ListItem {
	QString path;
	bool on = true;      /* checked: played by Auto Next, Next, Auto First */
	int64_t durMs = -1;  /* length, -1 = not known yet */
	bool exists = true;  /* the file is there (runtime) */
	QString name() const;
};

class Playlists : public QObject {
	Q_OBJECT
public:
	static Playlists *instance();
	static void destroyInstance();

	static bool isList(const Input *in);
	static bool isList(const QString &key);
	/* make a List input from files (in this order); folder = a folder it follows */
	QString createList(const QString &title, const QStringList &files, const QString &folder = QString());
	/* turn a media input into a List (its file becomes the first item) */
	bool makeList(const QString &key);

	QVector<ListItem> items(const QString &key) const;
	int count(const QString &key) const;
	int current(const QString &key) const; /* the item loaded now, -1 = none */
	/* the item that plays when the current one ends (Auto Next or Next), -1 = none */
	int nextIndex(const QString &key) const;
	int previousIndex(const QString &key) const;
	int firstIndex(const QString &key) const; /* the first checked item, -1 = none */
	/* what is left of the clip playing now plus every checked item after it, -1 = unknown */
	int64_t listRemaining(const QString &key) const;
	QString folder(const QString &key) const;

	bool autoNext(const QString &key) const;
	bool autoFirst(const QString &key) const;
	void setAutoNext(const QString &key, bool on);
	void setAutoFirst(const QString &key, bool on);

	/* editing; the clip that is playing keeps playing */
	void addFiles(const QString &key, const QStringList &files, int at = -1);
	void addFolder(const QString &key, const QString &dir); /* its files, and follow it */
	void removeAt(const QString &key, int index);
	void clear(const QString &key);
	void move(const QString &key, int from, int to);
	void setChecked(const QString &key, int index, bool on);
	void setFolder(const QString &key, const QString &dir); /* empty = stop following */

	/* playing */
	void select(const QString &key, int index, bool play = true); /* load item index */
	bool next(const QString &key);
	bool previous(const QString &key);

	/* engine hooks */
	void sync();                              /* inputs were added, removed or changed */
	void mediaEnded(const QString &key);      /* a clip ended */
	void activated(const QString &key, bool on, bool fromEngine = false); /* went to output / off air */

signals:
	void listChanged(const QString &key); /* items, options or the current item */
	void listEnded(const QString &key);   /* the last ticked item finished (never while looping) */

private:
	Playlists();
	~Playlists() override;

	struct Runtime;
	OBSDataAutoRelease priv(const QString &key) const;
	void store(const QString &key, const QVector<ListItem> &items);
	void setCurrent(const QString &key, int index);
	void load(const QString &key, int index, bool play);
	void syncFolder(const QString &key);
	void watch(const QString &key);
	void queueProbes(const QVector<ListItem> &items);
	void probeNext();
	void probeTick();
	void recordDuration(const QString &path, int64_t ms);

	QHash<QString, Runtime *> m_rt;
	QFileSystemWatcher *m_watcher = nullptr;
	QHash<QString, QString> m_folderOf; /* watched folder -> list key(s), comma-joined */
	QTimer m_folderTimer;
	QSet<QString> m_dirtyFolders;

	/* finding lengths: one hidden Media Source at a time */
	QStringList m_probeQueue;
	QSet<QString> m_probeDone;
	OBSSource m_probe;
	QString m_probePath;
	int m_probeTicks = 0;
	QTimer m_probeTimer;
};

#define PLAYLISTS (Playlists::instance())
