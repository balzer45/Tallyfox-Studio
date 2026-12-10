/*
 * Tallyfox Studio - editor for a List input: check / uncheck items, reorder, add and
 * remove files, Auto Next / Auto First / Loop, and what is playing and how long is left
 */
#pragma once

#include <QString>
#include <QTimer>
#include <QTreeWidget>
#include <QWidget>

class QCheckBox;
class QLabel;
class QPushButton;

/* the item list: drag to reorder, drop files from the desktop to add them */
class ListItemsView : public QTreeWidget {
	Q_OBJECT
public:
	explicit ListItemsView(QWidget *parent = nullptr);

signals:
	void moved(int from, int to);
	void filesDropped(const QStringList &paths, int at);

protected:
	void dragEnterEvent(QDragEnterEvent *e) override;
	void dragMoveEvent(QDragMoveEvent *e) override;
	void dropEvent(QDropEvent *e) override;
};

class ListEditor : public QWidget {
	Q_OBJECT
public:
	explicit ListEditor(const QString &key, QWidget *parent = nullptr);
	/* a window of its own (one per input) */
	static void openWindow(const QString &key, QWidget *parent = nullptr);

private:
	void rebuild();
	void tick();
	int selectedRow() const;

	QString m_key;
	bool m_building = false;
	ListItemsView *m_view;
	QLabel *m_now;
	QLabel *m_next;
	QLabel *m_folder;
	QPushButton *m_stopFollow;
	QCheckBox *m_autoNext, *m_autoFirst, *m_loop;
	QPushButton *m_remove, *m_up, *m_down, *m_play;
	QTimer m_timer;
	QTimer m_rebuildTimer;
};
