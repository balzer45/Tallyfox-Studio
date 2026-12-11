/*
 * Tallyfox Studio - PTZ camera window: connection, joystick pad, zoom, focus and presets
 */
#include "ptz-dialog.hpp"
#include "../ptz.hpp"
#include "../engine.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

static QHash<QString, QPointer<QDialog>> g_open;

static int defaultPort(const QString &proto)
{
	return proto == "visca-tcp" ? 5678 : proto == "visca-udp" ? 1259 : 52381;
}

void PtzDialog::open(const QString &key, QWidget *parent)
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
	dlg->setWindowTitle("PTZ Camera – " + in->title);
	g_open.insert(key, dlg);
	PtzCamera &cam = PTZ->ensure(key);
	auto *root = new QVBoxLayout(dlg);

	/* connection */
	auto *conn = new QGroupBox("Connection", dlg);
	auto *cf = new QFormLayout(conn);
	auto *proto = new QComboBox(conn);
	proto->addItem("VISCA over IP (Sony, UDP 52381)", "visca-ip");
	proto->addItem("VISCA over TCP (PTZOptics and most others, 5678)", "visca-tcp");
	proto->addItem("VISCA over UDP (1259)", "visca-udp");
	proto->setCurrentIndex(std::max(0, proto->findData(cam.protocol)));
	auto *host = new QLineEdit(cam.host, conn);
	host->setPlaceholderText("Camera IP address or name");
	auto *port = new QSpinBox(conn);
	port->setRange(1, 65535);
	port->setValue(cam.port);
	auto *addr = new QSpinBox(conn);
	addr->setRange(1, 7);
	addr->setValue(cam.address);
	auto *status = new QLabel(cam.status, conn);
	status->setWordWrap(true);
	cf->addRow("Protocol", proto);
	cf->addRow("Address", host);
	cf->addRow("Port", port);
	cf->addRow("Camera number", addr);
	cf->addRow("Status", status);
	root->addWidget(conn);

	auto apply = [key, proto, host, port, addr]() {
		PtzCamera &c = PTZ->ensure(key);
		c.protocol = proto->currentData().toString();
		c.host = host->text().trimmed();
		c.port = port->value();
		c.address = addr->value();
		PTZ->changed(key);
	};
	QObject::connect(proto, &QComboBox::currentIndexChanged, dlg, [=]() {
		QSignalBlocker b(port);
		port->setValue(defaultPort(proto->currentData().toString()));
		apply();
	});
	QObject::connect(host, &QLineEdit::editingFinished, dlg, apply);
	QObject::connect(port, &QSpinBox::valueChanged, dlg, apply);
	QObject::connect(addr, &QSpinBox::valueChanged, dlg, apply);
	QObject::connect(PTZ, &Ptz::statusChanged, dlg, [key, status](const QString &k) {
		if (k == key)
			if (PtzCamera *c = PTZ->camera(key))
				status->setText(c->status);
	});

	/* speed */
	auto *sp = new QHBoxLayout();
	auto *speed = new QSlider(Qt::Horizontal, dlg);
	speed->setRange(1, 100);
	speed->setValue((int)(cam.speed * 100 + 0.5));
	sp->addWidget(new QLabel("Speed", dlg));
	sp->addWidget(speed, 1);
	root->addLayout(sp);
	QObject::connect(speed, &QSlider::valueChanged, dlg, [key](int v) { PTZ->ensure(key).speed = v / 100.0; });

	/* hold-to-move buttons */
	auto hold = [dlg](const QString &text, std::function<void()> press, std::function<void()> release) {
		auto *b = new QPushButton(text, dlg);
		b->setAutoRepeat(false);
		b->setMinimumSize(48, 40);
		QObject::connect(b, &QPushButton::pressed, dlg, press);
		QObject::connect(b, &QPushButton::released, dlg, release);
		return b;
	};
	auto *mid = new QHBoxLayout();
	auto *pad = new QGroupBox("Pan / Tilt", dlg);
	auto *pg = new QGridLayout(pad);
	using D = Ptz::Dir;
	const struct {
		const char *t;
		D d;
		int r, c;
	} dirs[] = {{"↖", D::UpLeft, 0, 0},   {"↑", D::Up, 0, 1},     {"↗", D::UpRight, 0, 2},
		    {"←", D::Left, 1, 0},     {"→", D::Right, 1, 2},  {"↙", D::DownLeft, 2, 0},
		    {"↓", D::Down, 2, 1},     {"↘", D::DownRight, 2, 2}};
	for (const auto &d : dirs) {
		const D dir = d.d;
		pg->addWidget(hold(d.t, [key, dir]() { PTZ->move(key, dir); }, [key]() { PTZ->move(key, D::Stop); }),
			      d.r, d.c);
	}
	auto *homeB = new QPushButton("Home", pad);
	homeB->setMinimumSize(48, 40);
	QObject::connect(homeB, &QPushButton::clicked, dlg, [key]() { PTZ->home(key); });
	pg->addWidget(homeB, 1, 1);
	mid->addWidget(pad);

	auto *lens = new QGroupBox("Lens", dlg);
	auto *lg = new QGridLayout(lens);
	lg->addWidget(new QLabel("Zoom", lens), 0, 0);
	lg->addWidget(hold("In", [key]() { PTZ->zoom(key, 1); }, [key]() { PTZ->zoom(key, 0); }), 0, 1);
	lg->addWidget(hold("Out", [key]() { PTZ->zoom(key, -1); }, [key]() { PTZ->zoom(key, 0); }), 0, 2);
	lg->addWidget(new QLabel("Focus", lens), 1, 0);
	lg->addWidget(hold("Near", [key]() { PTZ->focus(key, -1); }, [key]() { PTZ->focus(key, 0); }), 1, 1);
	lg->addWidget(hold("Far", [key]() { PTZ->focus(key, 1); }, [key]() { PTZ->focus(key, 0); }), 1, 2);
	auto *af = new QPushButton("Auto Focus", lens);
	QObject::connect(af, &QPushButton::clicked, dlg, [key]() { PTZ->focusAuto(key, true); });
	lg->addWidget(af, 2, 1, 1, 2);
	mid->addWidget(lens);
	root->addLayout(mid);

	/* presets */
	auto *pre = new QGroupBox("Presets", dlg);
	auto *prl = new QVBoxLayout(pre);
	auto *grid = new QGridLayout();
	auto *store = new QPushButton("Store…", pre);
	store->setCheckable(true);
	store->setToolTip("Turn on, then click a preset number to save the camera's current position to it");
	for (int i = 1; i <= 16; i++) {
		auto *b = new QPushButton(QString::number(i), pre);
		b->setMinimumWidth(36);
		QObject::connect(b, &QPushButton::clicked, dlg, [key, i, store]() {
			if (store->isChecked()) {
				PTZ->storePreset(key, i);
				store->setChecked(false);
			} else {
				PTZ->recallPreset(key, i);
			}
		});
		grid->addWidget(b, (i - 1) / 8, (i - 1) % 8);
	}
	prl->addLayout(grid);
	auto *pr = new QHBoxLayout();
	pr->addWidget(store);
	pr->addStretch(1);
	pr->addWidget(new QLabel("When this input goes to Preview, recall preset", pre));
	auto *pv = new QSpinBox(pre);
	pv->setRange(0, 16);
	pv->setSpecialValueText("Off");
	pv->setValue(cam.previewPreset);
	pr->addWidget(pv);
	prl->addLayout(pr);
	root->addWidget(pre);
	QObject::connect(pv, &QSpinBox::valueChanged, dlg, [key](int v) { PTZ->ensure(key).previewPreset = v; });

	auto *close = new QPushButton("Close", dlg);
	QObject::connect(close, &QPushButton::clicked, dlg, &QDialog::close);
	auto *br = new QHBoxLayout();
	br->addStretch(1);
	br->addWidget(close);
	root->addLayout(br);
	dlg->show();
}
