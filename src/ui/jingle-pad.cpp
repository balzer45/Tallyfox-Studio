/*
 * Tallyfox Studio - the jingle pad window
 */
#include "jingle-pad.hpp"
#include "../engine.hpp"
#include "../jingles.hpp"
#include "../media-files.hpp"

#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHash>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include "settings-gear.hpp"
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

void JinglePad::openWindow(const QString &key, QWidget *parent)
{
	static QHash<QString, QPointer<JinglePad>> open;
	if (JinglePad *d = open.value(key)) {
		d->show();
		d->raise();
		d->activateWindow();
		return;
	}
	if (!Jingles::isPad(ENGINE->inputByKey(key)))
		return;
	auto *d = new JinglePad(key, parent);
	open.insert(key, d);
	d->show();
}

JinglePad::JinglePad(const QString &key, QWidget *parent) : QDialog(parent), m_key(key)
{
	setAttribute(Qt::WA_DeleteOnClose);
	Input *in = ENGINE->inputByKey(key);
	setWindowTitle(QStringLiteral("Jingle pad - %1").arg(in ? in->title : key));
	auto *l = new QVBoxLayout(this);
	auto *grid = new QGridLayout();
	grid->setSpacing(6);
	for (int i = 0; i < Jingles::kSlots; i++) {
		auto *b = new QPushButton(this);
		b->setMinimumSize(130, 70);
		b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
		b->setAcceptDrops(true);
		b->installEventFilter(this);
		b->setProperty("slot", i);
		connect(b, &QPushButton::clicked, this, [this, i]() {
			if (Jingles::pads(ENGINE->inputByKey(m_key))[i].file.isEmpty()) {
				chooseFile(i);
				return;
			}
			QString err;
			if (!Jingles::play(m_key, i, &err))
				QMessageBox::information(this, "Jingle pad", err);
			tick();
		});
		grid->addWidget(b, i / 4, i % 4);
		SettingsGear::attach(b, false); /* the same menu as a right-click: file, name, clear */
		m_buttons << b;
	}
	l->addLayout(grid, 1);
	auto *row = new QHBoxLayout();
	auto *hint =
		new QLabel("Click a pad to play it (again to stop). Right-click or drop a file on a pad to change it. "
			   "Its volume is the input's fader in the mixer. Hotkeys: OBS Settings > Hotkeys > "
			   "\"Tallyfox: Jingle 1\" to 12.",
			   this);
	hint->setWordWrap(true);
	hint->setStyleSheet("color: palette(placeholder-text);");
	row->addWidget(hint, 1);
	auto *stop = new QPushButton("■ Stop", this);
	connect(stop, &QPushButton::clicked, this, [this]() {
		Jingles::stop(m_key);
		tick();
	});
	row->addWidget(stop);
	l->addLayout(row);
	resize(640, 400);

	connect(ENGINE, &OpenMixEngine::inputUpdated, this, [this](const QString &k) {
		if (k == m_key)
			refresh();
	});
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, [this]() {
		if (!Jingles::isPad(ENGINE->inputByKey(m_key)))
			close();
	});
	/* lights the pad that plays; only while the window is open */
	m_timer = new QTimer(this);
	m_timer->setInterval(250);
	connect(m_timer, &QTimer::timeout, this, &JinglePad::tick);
	m_timer->start();
	refresh();
}

void JinglePad::refresh()
{
	const QVector<Jingles::Slot> s = Jingles::pads(ENGINE->inputByKey(m_key));
	for (int i = 0; i < m_buttons.size(); i++) {
		const bool empty = s[i].file.isEmpty();
		m_buttons[i]->setText(
			QStringLiteral("%1\n%2").arg(i + 1).arg(empty ? QStringLiteral("(empty)") : s[i].label()));
		m_buttons[i]->setToolTip(empty ? QStringLiteral("Click to choose a file") : s[i].file);
	}
	m_lit = -2;
	tick();
}

void JinglePad::tick()
{
	const int now = Jingles::playing(m_key);
	if (now == m_lit)
		return;
	m_lit = now;
	for (int i = 0; i < m_buttons.size(); i++)
		m_buttons[i]->setStyleSheet(i == now ? "QPushButton{background:#1f7a35;color:white;font-weight:bold;}"
						     : QString());
}

void JinglePad::chooseFile(int slot)
{
	const QString f =
		QFileDialog::getOpenFileName(this, QStringLiteral("Jingle %1").arg(slot + 1), QString(),
					     QStringLiteral("Sound and video (%1 %2);;All files (*)")
						     .arg(MediaFiles::audioPatterns(), MediaFiles::videoPatterns()));
	if (!f.isEmpty())
		Jingles::setSlot(m_key, slot, {f, QString()});
}

void JinglePad::slotMenu(int slot, const QPoint &pos)
{
	const Jingles::Slot s = Jingles::pads(ENGINE->inputByKey(m_key))[slot];
	QMenu m(this);
	m.addAction("Choose a file…", [this, slot]() { chooseFile(slot); });
	if (!s.file.isEmpty()) {
		m.addAction("Rename…", [this, slot, s]() {
			bool ok = false;
			const QString n = QInputDialog::getText(this, "Jingle pad", "Name on the pad",
								QLineEdit::Normal, s.label(), &ok);
			if (ok)
				Jingles::setSlot(m_key, slot, {s.file, n.trimmed()});
		});
		m.addAction("Clear the pad", [this, slot]() { Jingles::setSlot(m_key, slot, {}); });
	}
	m.exec(pos);
}

bool JinglePad::eventFilter(QObject *obj, QEvent *ev)
{
	auto *b = qobject_cast<QPushButton *>(obj);
	if (!b)
		return QDialog::eventFilter(obj, ev);
	const int slot = b->property("slot").toInt();
	switch (ev->type()) {
	case QEvent::ContextMenu:
		slotMenu(slot, static_cast<QContextMenuEvent *>(ev)->globalPos());
		return true;
	case QEvent::DragEnter: {
		auto *e = static_cast<QDragEnterEvent *>(ev);
		if (e->mimeData()->hasUrls())
			e->acceptProposedAction();
		return true;
	}
	case QEvent::Drop: {
		auto *e = static_cast<QDropEvent *>(ev);
		const QList<QUrl> urls = e->mimeData()->urls();
		/* several files: this pad and the ones after it */
		int at = slot;
		for (const QUrl &u : urls) {
			const QString f = u.toLocalFile();
			if (at >= Jingles::kSlots || !QFileInfo(f).isFile())
				continue;
			Jingles::setSlot(m_key, at++, {f, QString()});
		}
		e->acceptProposedAction();
		return true;
	}
	default:
		return QDialog::eventFilter(obj, ev);
	}
}
