/*
 * Tallyfox Studio - Mix controls window
 */
#include "mix-window.hpp"
#include "obs-display.hpp"
#include "flow-layout.hpp"
#include "../mix-source.hpp"
#include "../engine.hpp"

#include <obs-module.h>
#include <QComboBox>
#include <QDialog>
#include <QGridLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QTimer>
#include <functional>
#include <memory>

static QHash<QString, QPointer<QDialog>> g_open;

namespace {
class InputButton : public QPushButton {
public:
	using QPushButton::QPushButton;
	std::function<void()> onDoubleClick;

protected:
	void mouseDoubleClickEvent(QMouseEvent *) override
	{
		if (onDoubleClick)
			onDoubleClick();
	}
};
}

void MixWindow::open(const QString &key, QWidget *parent)
{
	if (QDialog *d = g_open.value(key)) {
		d->show();
		d->raise();
		d->activateWindow();
		return;
	}
	Input *mixIn = ENGINE->inputByKey(key);
	if (!mixIn || !Mixes::isMix(mixIn->source))
		return;
	auto *dlg = new QDialog(parent);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	g_open.insert(key, dlg);
	dlg->resize(900, 640);
	auto mixSrc = [key]() -> obs_source_t * {
		Input *i = ENGINE->inputByKey(key);
		return i && Mixes::isMix(i->source) ? i->source.Get() : nullptr;
	};
	auto *root = new QVBoxLayout(dlg);

	/* preview | program */
	auto *views = new QGridLayout();
	auto *pvLabel = new QLabel(dlg);
	auto *pgLabel = new QLabel(dlg);
	pvLabel->setStyleSheet("background:#1f7a4d;color:white;font-weight:600;padding:2px 6px;");
	pgLabel->setStyleSheet("background:#b3261e;color:white;font-weight:600;padding:2px 6px;");
	auto *pv = new OMDisplay(dlg);
	auto *pg = new OMDisplay(dlg);
	pv->setMinimumSize(320, 180);
	pg->setMinimumSize(320, 180);
	views->addWidget(pvLabel, 0, 0);
	views->addWidget(pgLabel, 0, 1);
	views->addWidget(pv, 1, 0);
	views->addWidget(pg, 1, 1);
	views->setRowStretch(1, 1);
	root->addLayout(views, 1);

	/* transition buttons */
	auto *tr = new QHBoxLayout();
	auto *cut = new QPushButton("Cut", dlg);
	cut->setObjectName("cutBtn");
	auto *effect = new QComboBox(dlg);
	effect->addItem("Fade", "fade_transition");
	effect->addItem("Merge", "swipe_transition");
	effect->addItem("Slide", "slide_transition");
	effect->addItem("Wipe", "wipe_transition");
	effect->addItem("Dip to colour", "fade_to_color_transition");
	auto *ms = new QSpinBox(dlg);
	ms->setRange(0, 10000);
	ms->setSingleStep(100);
	ms->setValue(1000);
	ms->setSuffix(" ms");
	auto *go = new QPushButton("Transition", dlg);
	go->setObjectName("transBtn");
	tr->addWidget(cut, 1);
	tr->addWidget(effect);
	tr->addWidget(ms);
	tr->addWidget(go, 1);
	root->addLayout(tr);
	QObject::connect(cut, &QPushButton::clicked, dlg, [mixSrc]() {
		if (auto *s = mixSrc())
			MIXES->cut(s);
	});
	QObject::connect(go, &QPushButton::clicked, dlg, [mixSrc, effect, ms]() {
		if (auto *s = mixSrc())
			MIXES->transition(s, effect->currentData().toString(), ms->value());
	});

	/* inputs: click = Preview, double-click = straight to Program */
	auto *hint = new QLabel("Click an input to put it on this mix's Preview; double-click to take it straight to "
				"Program. Audio stays on the main mixer.",
				dlg);
	hint->setWordWrap(true);
	hint->setStyleSheet("color:#9aa1ab;font-size:11px;");
	root->addWidget(hint);
	auto *btnHost = new QWidget(dlg);
	auto *flow = new FlowLayout(btnHost, 0, 4, 4);
	root->addWidget(btnHost);

	auto refresh = std::make_shared<std::function<void()>>();
	*refresh = [=]() {
		obs_source_t *s = mixSrc();
		if (!s) {
			dlg->close();
			return;
		}
		Input *self = ENGINE->inputByKey(key);
		const QString pvKey = MIXES->previewKey(s), pgKey = MIXES->programKey(s);
		Input *pvIn = ENGINE->inputByKey(pvKey), *pgIn = ENGINE->inputByKey(pgKey);
		dlg->setWindowTitle(QStringLiteral("Mix %1 – %2").arg(Mixes::number(s)).arg(self ? self->title : QString()));
		pvLabel->setText("PREVIEW  " + (pvIn ? pvIn->title : QStringLiteral("(none)")));
		pgLabel->setText("PROGRAM  " + (pgIn ? pgIn->title : QStringLiteral("(none)")));
		if (pv->source() != (pvIn ? pvIn->sceneSource() : nullptr))
			pv->setSource(pvIn ? pvIn->sceneSource() : nullptr);
		if (pg->source() != s)
			pg->setSource(s);
		/* rebuild the buttons */
		while (QLayoutItem *it = flow->takeAt(0)) {
			delete it->widget();
			delete it;
		}
		for (int i = 0; i < ENGINE->inputCount(); i++) {
			Input *in = ENGINE->inputAt(i);
			if (!in || in->key == key)
				continue;
			auto *b = new InputButton(QStringLiteral("%1  %2").arg(i + 1).arg(in->title.left(18)), btnHost);
			b->setMinimumWidth(110);
			if (in->key == pgKey)
				b->setStyleSheet("background:#b3261e;border-color:#e5484d;color:white;font-weight:600;");
			else if (in->key == pvKey)
				b->setStyleSheet("background:#1f7a4d;border-color:#34b37a;color:white;font-weight:600;");
			const QString k = in->key;
			QObject::connect(b, &QPushButton::clicked, b, [mixSrc, k]() {
				if (auto *ms = mixSrc())
					MIXES->setPreview(ms, k);
			});
			b->onDoubleClick = [mixSrc, k]() {
				if (auto *ms = mixSrc())
					MIXES->cutDirect(ms, k);
			};
			flow->addWidget(b);
		}
	};
	(*refresh)();
	QObject::connect(MIXES, &Mixes::mixChanged, dlg, [dlg, refresh]() {
		QTimer::singleShot(0, dlg, [refresh]() { (*refresh)(); }); /* not inside the clicked button's signal */
	});
	QObject::connect(ENGINE, &OpenMixEngine::inputsChanged, dlg, [dlg, refresh]() {
		QTimer::singleShot(0, dlg, [refresh]() { (*refresh)(); });
	});
	dlg->show();
}
