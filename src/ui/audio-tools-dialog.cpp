/*
 * Tallyfox Studio - audio tools window: noise suppression, gate, EQ, compressor, limiter
 */
#include "audio-tools-dialog.hpp"
#include "../audio-tools.hpp"
#include "../engine.hpp"

#include <obs.hpp>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

using namespace AudioTools;

static QHash<QString, QPointer<QDialog>> g_open;

struct Param {
	const char *key;
	const char *label;
	double lo, hi, step;
	const char *suffix;
	bool isInt;
};

static std::vector<Param> params(Tool t)
{
	switch (t) {
	case Gate:
		return {{"close_threshold", "Close below", -96, 0, 1, " dB", false},
			{"open_threshold", "Open above", -96, 0, 1, " dB", false},
			{"attack_time", "Attack", 0, 10000, 5, " ms", true},
			{"hold_time", "Hold", 0, 10000, 10, " ms", true},
			{"release_time", "Release", 0, 10000, 10, " ms", true}};
	case EQ:
		return {{"low", "Low", -20, 20, 0.5, " dB", false},
			{"mid", "Mid", -20, 20, 0.5, " dB", false},
			{"high", "High", -20, 20, 0.5, " dB", false}};
	case Compressor:
		return {{"ratio", "Ratio", 1, 32, 0.5, " :1", false},
			{"threshold", "Threshold", -60, 0, 1, " dB", false},
			{"attack_time", "Attack", 1, 500, 1, " ms", true},
			{"release_time", "Release", 1, 1000, 5, " ms", true},
			{"output_gain", "Make-up gain", -32, 32, 0.5, " dB", false}};
	case Limiter:
		return {{"threshold", "Ceiling", -60, 0, 0.5, " dB", false},
			{"release_time", "Release", 1, 1000, 5, " ms", true}};
	case NoiseSuppression:
		return {{"suppress_level", "Level (Speex)", -60, 0, 1, " dB", true}};
	default:
		return {};
	}
}

static const char *help(Tool t)
{
	switch (t) {
	case NoiseSuppression: return "Removes steady background noise (fans, hum, hiss). RNNoise sounds best.";
	case Gate: return "Mutes the input when it is quieter than the threshold, e.g. between sentences.";
	case EQ: return "Turn the bass, mids and treble up or down.";
	case Compressor: return "Evens out loud and quiet parts. Use make-up gain to bring the level back up.";
	case Limiter: return "Never lets the input go above the ceiling, so it can't clip.";
	default: return "";
	}
}

void AudioToolsDialog::open(const QString &key, QWidget *parent)
{
	if (QDialog *d = g_open.value(key)) {
		d->show();
		d->raise();
		d->activateWindow();
		return;
	}
	Input *in = ENGINE->inputByKey(key);
	if (!in)
		return;
	auto *dlg = new QDialog(parent);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	dlg->setWindowTitle("Audio Tools – " + in->title);
	g_open.insert(key, dlg);
	auto *root = new QVBoxLayout(dlg);
	auto src = [key]() -> obs_source_t * {
		Input *i = ENGINE->inputByKey(key);
		return i ? i->source.Get() : nullptr;
	};
	auto reloadAll = std::make_shared<std::vector<std::function<void()>>>();

	auto *cols = new QHBoxLayout();
	auto *left = new QVBoxLayout();
	auto *right = new QVBoxLayout();
	cols->addLayout(left);
	cols->addLayout(right);
	root->addLayout(cols);

	for (int ti = 0; ti < Count; ti++) {
		const Tool t = (Tool)ti;
		auto *box = new QGroupBox(filterName(t).mid(9), dlg);
		box->setCheckable(true);
		box->setToolTip(help(t));
		auto *form = new QFormLayout(box);
		auto *h = new QLabel(help(t), box);
		h->setWordWrap(true);
		h->setStyleSheet("color:#9aa1ab;font-size:11px;");
		form->addRow(h);
		QComboBox *method = nullptr;
		if (t == NoiseSuppression) {
			method = new QComboBox(box);
			method->addItem("RNNoise (better)", "rnnoise");
			method->addItem("Speex (lighter)", "speex");
			form->addRow("Method", method);
			QObject::connect(method, &QComboBox::activated, dlg, [src, method]() {
				OBSDataAutoRelease c = obs_data_create();
				obs_data_set_string(c, "method", method->currentData().toString().toUtf8().constData());
				update(src(), NoiseSuppression, c);
			});
		}
		std::vector<std::pair<Param, QDoubleSpinBox *>> spins;
		for (const Param &p : params(t)) {
			auto *sp = new QDoubleSpinBox(box);
			sp->setRange(p.lo, p.hi);
			sp->setSingleStep(p.step);
			sp->setDecimals(p.isInt ? 0 : 1);
			sp->setSuffix(p.suffix);
			sp->setKeyboardTracking(false);
			form->addRow(p.label, sp);
			spins.push_back({p, sp});
			QObject::connect(sp, &QDoubleSpinBox::valueChanged, dlg, [src, t, p](double v) {
				OBSDataAutoRelease c = obs_data_create();
				if (p.isInt)
					obs_data_set_int(c, p.key, (long long)v);
				else
					obs_data_set_double(c, p.key, v);
				update(src(), t, c);
			});
		}
		auto reload = [src, t, box, method, spins]() {
			OBSDataAutoRelease s = settings(src(), t);
			QSignalBlocker b(box);
			box->setChecked(isOn(src(), t));
			if (method) {
				QSignalBlocker mb(method);
				method->setCurrentIndex(std::max(0, method->findData(QString(obs_data_get_string(s, "method")))));
			}
			for (const auto &[p, sp] : spins) {
				QSignalBlocker sb(sp);
				sp->setValue(p.isInt ? (double)obs_data_get_int(s, p.key) : obs_data_get_double(s, p.key));
			}
		};
		reload();
		reloadAll->push_back(reload);
		QObject::connect(box, &QGroupBox::toggled, dlg, [src, t](bool on) {
			setOn(src(), t, on);
			ENGINE->notifyAudioToolsChanged();
		});
		(ti < 2 ? left : right)->addWidget(box);
	}
	left->addStretch(1);

	auto *br = new QHBoxLayout();
	auto *voice = new QPushButton("Voice Preset", dlg);
	voice->setToolTip("Turn on noise suppression, a gate, a compressor and a limiter tuned for a speaking voice");
	QObject::connect(voice, &QPushButton::clicked, dlg, [src, reloadAll]() {
		applyVoicePreset(src());
		for (auto &r : *reloadAll)
			r();
		ENGINE->notifyAudioToolsChanged();
	});
	auto *allOff = new QPushButton("All Off", dlg);
	QObject::connect(allOff, &QPushButton::clicked, dlg, [src, reloadAll]() {
		for (int i = 0; i < Count; i++)
			setOn(src(), (Tool)i, false);
		for (auto &r : *reloadAll)
			r();
		ENGINE->notifyAudioToolsChanged();
	});
	auto *close = new QPushButton("Close", dlg);
	QObject::connect(close, &QPushButton::clicked, dlg, &QDialog::close);
	br->addWidget(voice);
	br->addWidget(allOff);
	br->addStretch(1);
	br->addWidget(close);
	root->addLayout(br);
	/* follow changes made with functions while the window is open */
	QObject::connect(ENGINE, &OpenMixEngine::audioToolsChanged, dlg, [reloadAll]() {
		for (auto &r : *reloadAll)
			r();
	});
	dlg->show();
}
