/*
 * Tallyfox Studio - List input editor (see list-editor.hpp)
 */
#include "list-editor.hpp"
#include "../engine.hpp"
#include "../playlist.hpp"
#include "../media-files.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <algorithm>

static QString fmtDur(int64_t ms)
{
	if (ms < 0)
		return QStringLiteral("--:--");
	const int64_t s = (ms + 500) / 1000;
	if (s >= 3600)
		return QStringLiteral("%1:%2:%3")
			.arg(s / 3600)
			.arg((s / 60) % 60, 2, 10, QChar('0'))
			.arg(s % 60, 2, 10, QChar('0'));
	return QStringLiteral("%1:%2").arg(s / 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
}

/* the countdown of the clip playing now: rounded up, so it reaches 00:00 as the clip ends */
static QString fmtLeft(int64_t ms)
{
	return "-" + fmtDur(ms < 0 ? ms : (ms / 1000 + (ms % 1000 ? 1 : 0)) * 1000);
}

/* ---------------------------------------------------------------- view */

ListItemsView::ListItemsView(QWidget *parent) : QTreeWidget(parent)
{
	setRootIsDecorated(false);
	setUniformRowHeights(true);
	setAlternatingRowColors(true);
	setSelectionMode(QAbstractItemView::SingleSelection);
	setDragDropMode(QAbstractItemView::InternalMove);
	setDragEnabled(true);
	setAcceptDrops(true);
	setDropIndicatorShown(true);
	setDefaultDropAction(Qt::MoveAction);
	/* the theme's unticked box is nearly invisible on a dark list */
	setStyleSheet("QTreeView::indicator { width:13px; height:13px; border:1px solid #8a919b; border-radius:3px;"
		      " background:#15181c; }"
		      "QTreeView::indicator:checked { background:#3d8bfd; border-color:#6aa6ff; }"
		      "QTreeView::indicator:hover { border-color:#c9ced6; }");
}

void ListItemsView::dragEnterEvent(QDragEnterEvent *e)
{
	if (e->mimeData()->hasUrls()) {
		e->acceptProposedAction();
		return;
	}
	QTreeWidget::dragEnterEvent(e);
}

void ListItemsView::dragMoveEvent(QDragMoveEvent *e)
{
	if (e->mimeData()->hasUrls()) {
		e->acceptProposedAction();
		return;
	}
	QTreeWidget::dragMoveEvent(e);
}

void ListItemsView::dropEvent(QDropEvent *e)
{
	/* where it lands: before the row under the pointer (after it in its lower half) */
	const QPoint pos = e->position().toPoint();
	QTreeWidgetItem *over = itemAt(pos);
	int at = topLevelItemCount();
	if (over) {
		at = indexOfTopLevelItem(over);
		if (pos.y() > visualItemRect(over).center().y())
			at++;
	}
	if (e->mimeData()->hasUrls()) {
		QStringList paths;
		for (const QUrl &u : e->mimeData()->urls())
			if (u.isLocalFile())
				paths << u.toLocalFile();
		e->acceptProposedAction();
		if (!paths.isEmpty())
			emit filesDropped(paths, at);
		return;
	}
	QTreeWidgetItem *dragged = currentItem();
	if (!dragged) {
		e->ignore();
		return;
	}
	const int from = indexOfTopLevelItem(dragged);
	int to = at > from ? at - 1 : at;
	to = std::clamp(to, 0, topLevelItemCount() - 1);
	/* the list is rebuilt from the playlist: don't let Qt move the row itself */
	e->setDropAction(Qt::IgnoreAction);
	e->accept();
	if (from != to)
		emit moved(from, to);
}

/* ---------------------------------------------------------------- editor */

enum Col { ColCheck, ColName, ColLength, ColState };

ListEditor::ListEditor(const QString &key, QWidget *parent) : QWidget(parent), m_key(key)
{
	auto *root = new QVBoxLayout(this);

	m_now = new QLabel(this);
	m_now->setStyleSheet("font-size:13px;font-weight:600;");
	m_now->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_next = new QLabel(this);
	m_next->setStyleSheet("color:#9aa1ab;");
	root->addWidget(m_now);
	root->addWidget(m_next);

	m_view = new ListItemsView(this);
	m_view->setHeaderLabels({"#", "Clip", "Length", ""});
	m_view->header()->setStretchLastSection(false);
	m_view->header()->setSectionResizeMode(ColCheck, QHeaderView::ResizeToContents);
	m_view->header()->setSectionResizeMode(ColName, QHeaderView::Stretch);
	m_view->header()->setSectionResizeMode(ColLength, QHeaderView::ResizeToContents);
	m_view->header()->setSectionResizeMode(ColState, QHeaderView::ResizeToContents);
	m_view->setToolTip("Tick the clips to play. Drag to reorder, drop files here to add them, "
			   "double-click a clip to play it now.");
	root->addWidget(m_view, 1);

	auto *edit = new QHBoxLayout();
	auto mk = [this, edit](const QString &txt, const QString &tip) {
		auto *b = new QPushButton(txt, this);
		b->setToolTip(tip);
		edit->addWidget(b);
		return b;
	};
	QPushButton *addFiles = mk("Add Files…", "Add video or music files after the selected clip");
	QPushButton *addFolder = mk("Add Folder…", "Add a folder's videos and music, and follow the folder");
	m_remove = mk("Remove", "Remove the selected clip from the list (the file stays on disk)");
	m_up = mk("▲", "Move up");
	m_down = mk("▼", "Move down");
	edit->addStretch(1);
	m_play = mk("▶ Play Selected", "Load the selected clip and play it");
	root->addLayout(edit);

	auto *opts = new QHBoxLayout();
	m_autoNext = new QCheckBox("Auto Next", this);
	m_autoNext->setToolTip("When a clip ends, play the next ticked clip");
	m_autoFirst = new QCheckBox("Auto First", this);
	m_autoFirst->setToolTip("When the list goes to output, start from the first ticked clip");
	m_loop = new QCheckBox("Loop", this);
	m_loop->setToolTip("After the last ticked clip, start again from the first");
	opts->addWidget(m_autoNext);
	opts->addWidget(m_autoFirst);
	opts->addWidget(m_loop);
	opts->addStretch(1);
	root->addLayout(opts);

	auto *fol = new QHBoxLayout();
	m_folder = new QLabel(this);
	m_folder->setStyleSheet("color:#9aa1ab;");
	m_folder->setWordWrap(true);
	m_stopFollow = new QPushButton("Stop Following", this);
	m_stopFollow->setToolTip("Keep the list as it is when files are added to or deleted from the folder");
	fol->addWidget(m_folder, 1);
	fol->addWidget(m_stopFollow);
	root->addLayout(fol);

	connect(m_view, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *it, int col) {
		if (m_building || col != ColCheck)
			return;
		PLAYLISTS->setChecked(m_key, m_view->indexOfTopLevelItem(it), it->checkState(ColCheck) == Qt::Checked);
	});
	connect(m_view, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it, int col) {
		if (col != ColCheck)
			PLAYLISTS->select(m_key, m_view->indexOfTopLevelItem(it), true);
	});
	connect(m_view, &QTreeWidget::itemSelectionChanged, this, [this]() {
		const int r = selectedRow();
		m_remove->setEnabled(r >= 0);
		m_play->setEnabled(r >= 0);
		m_up->setEnabled(r > 0);
		m_down->setEnabled(r >= 0 && r < m_view->topLevelItemCount() - 1);
	});
	connect(m_view, &ListItemsView::moved, this, [this](int from, int to) {
		PLAYLISTS->move(m_key, from, to);
		if (QTreeWidgetItem *it = m_view->topLevelItem(to))
			m_view->setCurrentItem(it);
	});
	connect(m_view, &ListItemsView::filesDropped, this,
		[this](const QStringList &paths, int at) { PLAYLISTS->addFiles(m_key, paths, at); });
	connect(addFiles, &QPushButton::clicked, this, [this]() {
		const QString filter = QStringLiteral("Video and music (%1 %2);;All files (*)")
					       .arg(MediaFiles::videoPatterns(), MediaFiles::audioPatterns());
		const QStringList files = QFileDialog::getOpenFileNames(
			this, "Add to the list",
			QStandardPaths::writableLocation(QStandardPaths::MoviesLocation), filter);
		if (files.isEmpty())
			return;
		const int r = selectedRow();
		PLAYLISTS->addFiles(m_key, files, r >= 0 ? r + 1 : -1);
	});
	connect(addFolder, &QPushButton::clicked, this, [this]() {
		const QString dir = QFileDialog::getExistingDirectory(
			this, "Add a folder", QStandardPaths::writableLocation(QStandardPaths::MoviesLocation));
		if (!dir.isEmpty())
			PLAYLISTS->addFolder(m_key, dir);
	});
	connect(m_remove, &QPushButton::clicked, this, [this]() {
		const int r = selectedRow();
		if (r >= 0)
			PLAYLISTS->removeAt(m_key, r);
	});
	connect(m_up, &QPushButton::clicked, this, [this]() {
		const int r = selectedRow();
		if (r > 0) {
			PLAYLISTS->move(m_key, r, r - 1);
			m_view->setCurrentItem(m_view->topLevelItem(r - 1));
		}
	});
	connect(m_down, &QPushButton::clicked, this, [this]() {
		const int r = selectedRow();
		if (r >= 0 && r < m_view->topLevelItemCount() - 1) {
			PLAYLISTS->move(m_key, r, r + 1);
			m_view->setCurrentItem(m_view->topLevelItem(r + 1));
		}
	});
	connect(m_play, &QPushButton::clicked, this, [this]() {
		const int r = selectedRow();
		if (r >= 0)
			PLAYLISTS->select(m_key, r, true);
	});
	connect(m_autoNext, &QCheckBox::clicked, this, [this](bool on) { PLAYLISTS->setAutoNext(m_key, on); });
	connect(m_autoFirst, &QCheckBox::clicked, this, [this](bool on) { PLAYLISTS->setAutoFirst(m_key, on); });
	connect(m_loop, &QCheckBox::clicked, this, [this](bool on) { ENGINE->mediaSetLoop(m_key, on); });
	connect(m_stopFollow, &QPushButton::clicked, this, [this]() { PLAYLISTS->setFolder(m_key, QString()); });

	/* rebuilt a moment later: the change may come from inside the view's own signal (a box
	 * ticked, a row dropped), and its rows can't be deleted under it */
	m_rebuildTimer.setSingleShot(true);
	m_rebuildTimer.setInterval(0);
	connect(&m_rebuildTimer, &QTimer::timeout, this, &ListEditor::rebuild);
	connect(PLAYLISTS, &Playlists::listChanged, this, [this](const QString &k) {
		if (k == m_key)
			m_rebuildTimer.start();
	});
	connect(ENGINE, &OpenMixEngine::inputUpdated, this, [this](const QString &k) {
		if (k == m_key)
			tick(); /* loop, name */
	});
	m_timer.setInterval(250);
	connect(&m_timer, &QTimer::timeout, this, &ListEditor::tick);
	m_timer.start();
	rebuild();
}

int ListEditor::selectedRow() const
{
	QTreeWidgetItem *it = m_view->currentItem();
	return it && it->isSelected() ? m_view->indexOfTopLevelItem(it) : -1;
}

void ListEditor::rebuild()
{
	const QVector<ListItem> items = PLAYLISTS->items(m_key);
	const int sel = selectedRow();
	m_building = true;
	m_view->clear();
	for (int i = 0; i < items.size(); i++) {
		const ListItem &li = items[i];
		auto *it = new QTreeWidgetItem();
		it->setFlags((it->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
		it->setCheckState(ColCheck, li.on ? Qt::Checked : Qt::Unchecked);
		it->setText(ColCheck, QString::number(i + 1));
		it->setText(ColName, li.name());
		it->setToolTip(ColName, QDir::toNativeSeparators(li.path));
		it->setText(ColLength, fmtDur(li.durMs));
		it->setTextAlignment(ColLength, Qt::AlignRight | Qt::AlignVCenter);
		if (!li.exists) {
			it->setForeground(ColName, QColor(230, 90, 90));
			it->setText(ColState, "missing");
		} else if (!li.on) {
			for (int c = ColName; c <= ColState; c++)
				it->setForeground(c, QColor(120, 125, 133));
		}
		m_view->addTopLevelItem(it);
	}
	if (sel >= 0 && sel < m_view->topLevelItemCount())
		m_view->setCurrentItem(m_view->topLevelItem(sel));
	m_building = false;

	m_autoNext->setChecked(PLAYLISTS->autoNext(m_key));
	m_autoFirst->setChecked(PLAYLISTS->autoFirst(m_key));
	const QString dir = PLAYLISTS->folder(m_key);
	m_folder->setVisible(!dir.isEmpty());
	m_stopFollow->setVisible(!dir.isEmpty());
	m_folder->setText(QStringLiteral("Following %1: files added to it join the list, deleted ones leave it.")
				  .arg(QDir::toNativeSeparators(dir)));
	emit m_view->itemSelectionChanged();
	tick();
}

void ListEditor::tick()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in || !isVisible())
		return;
	m_loop->setChecked(in->loop);
	const QVector<ListItem> items = PLAYLISTS->items(m_key);
	const int cur = PLAYLISTS->current(m_key);
	const int nxt = PLAYLISTS->autoNext(m_key) ? PLAYLISTS->nextIndex(m_key) : -1;
	const obs_media_state st = obs_source_media_get_state(in->source);
	const int64_t dur = obs_source_media_get_duration(in->source);
	const int64_t pos = obs_source_media_get_time(in->source);
	const int64_t left = dur > 0 ? std::max<int64_t>(0, dur - pos) : -1;
	const bool ended = st == OBS_MEDIA_STATE_ENDED || st == OBS_MEDIA_STATE_STOPPED;

	if (cur < 0 || items.isEmpty()) {
		m_now->setText("The list is empty: add files or a folder, or drop them here.");
		m_next->clear();
	} else {
		const int64_t total = PLAYLISTS->listRemaining(m_key);
		QString state = st == OBS_MEDIA_STATE_PLAYING ? QStringLiteral("▶")
				: st == OBS_MEDIA_STATE_PAUSED ? QStringLiteral("❚❚")
							       : QStringLiteral("■");
		QString now = QStringLiteral("%1  %2/%3  %4").arg(state).arg(cur + 1).arg(items.size()).arg(items[cur].name());
		if (left >= 0 && !ended)
			now += QStringLiteral("   ·   %1 left in clip").arg(fmtLeft(left));
		if (total >= 0 && !ended)
			now += QStringLiteral("   ·   %1 left in list").arg(fmtLeft(total));
		m_now->setText(now);
		QString next;
		if (!PLAYLISTS->autoNext(m_key))
			next = QStringLiteral("Auto Next is off: the list stops after this clip.");
		else if (nxt < 0)
			next = QStringLiteral("Next: nothing, the list ends after this clip.");
		else
			next = QStringLiteral("Next: %1  %2%3")
				       .arg(nxt + 1)
				       .arg(items[nxt].name(), nxt <= cur ? QStringLiteral(" (loop)") : QString());
		if (PLAYLISTS->autoFirst(m_key)) {
			const int f = PLAYLISTS->firstIndex(m_key);
			if (f >= 0)
				next += QStringLiteral("   ·   Auto First: starts at %1  %2 when it goes to output")
						.arg(f + 1)
						.arg(items[f].name());
		}
		m_next->setText(next);
	}

	m_building = true;
	for (int i = 0; i < m_view->topLevelItemCount() && i < items.size(); i++) {
		QTreeWidgetItem *it = m_view->topLevelItem(i);
		QString s;
		if (!items[i].exists)
			s = QStringLiteral("missing");
		else if (i == cur)
			s = ended ? QStringLiteral("■ done") : (left >= 0 ? "▶ " + fmtLeft(left) : QStringLiteral("▶"));
		else if (i == nxt)
			s = QStringLiteral("next");
		if (it->text(ColState) != s)
			it->setText(ColState, s);
		QFont f = it->font(ColName);
		if (f.bold() != (i == cur)) {
			f.setBold(i == cur);
			for (int c = ColCheck; c <= ColState; c++)
				it->setFont(c, f);
		}
		const QColor stateCol = i == cur ? QColor(90, 200, 120) : QColor(150, 155, 163);
		if (items[i].exists && it->foreground(ColState).color() != stateCol)
			it->setForeground(ColState, stateCol);
	}
	m_building = false;
}

void ListEditor::openWindow(const QString &key, QWidget *parent)
{
	static QHash<QString, QPointer<QDialog>> open;
	if (QDialog *d = open.value(key)) {
		d->show();
		d->raise();
		d->activateWindow();
		return;
	}
	Input *in = ENGINE->inputByKey(key);
	if (!in)
		return;
	auto *d = new QDialog(parent);
	d->setAttribute(Qt::WA_DeleteOnClose);
	d->setWindowTitle(QStringLiteral("List - %1").arg(in->title));
	auto *l = new QVBoxLayout(d);
	l->addWidget(new ListEditor(key, d));
	d->resize(640, 520);
	/* close it when the input goes away */
	QObject::connect(ENGINE, &OpenMixEngine::inputsChanged, d, [d, key]() {
		if (!Playlists::isList(key))
			d->close();
	});
	open.insert(key, d);
	d->show();
}
