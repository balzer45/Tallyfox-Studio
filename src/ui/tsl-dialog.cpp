/*
 * Tallyfox Studio - Tally Lights (TSL UMD) window
 */
#include "tsl-dialog.hpp"
#include "../tsl-output.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

static QPointer<QDialog> g_tslDialog;

static void build(QDialog *dlg)
{
	auto *root = new QVBoxLayout(dlg);
	auto *help = new QLabel(
		"Send tally (red = Program, green = Preview) and each input's name to tally lights, multiviewers and "
		"under-monitor displays that speak TSL UMD. Input 1 uses the first address, input 2 the next, and so on.",
		dlg);
	help->setWordWrap(true);
	root->addWidget(help);
	auto *table = new QTableWidget(0, 7, dlg);
	table->setHorizontalHeaderLabels({"On", "Protocol", "Address (IP or name)", "Port", "Input 1 address", "Screen", "Status"});
	table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
	table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
	table->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Stretch);
	table->verticalHeader()->setVisible(false);
	root->addWidget(table, 1);
	auto *row = new QHBoxLayout();
	auto *add = new QPushButton("Add Destination", dlg);
	auto *del = new QPushButton("Remove", dlg);
	row->addWidget(add);
	row->addWidget(del);
	row->addStretch(1);
	root->addLayout(row);

	auto refresh = [table]() {
		table->setRowCount(TSL->count());
		for (int r = 0; r < TSL->count(); r++) {
			TslDestination *d = TSL->at(r);
			const QString id = d->id;
			auto find = [id]() -> TslDestination * {
				for (int i = 0; i < TSL->count(); i++)
					if (TSL->at(i)->id == id)
						return TSL->at(i);
				return nullptr;
			};
			auto *on = new QCheckBox(table);
			on->setChecked(d->enabled);
			auto *proto = new QComboBox(table);
			proto->addItem("TSL 5.0 (UDP)", "5.0-udp");
			proto->addItem("TSL 5.0 (TCP)", "5.0-tcp");
			proto->addItem("TSL 3.1 (UDP)", "3.1-udp");
			proto->setCurrentIndex(std::max(0, proto->findData(d->protocol)));
			auto *host = new QLineEdit(d->host, table);
			auto *port = new QSpinBox(table);
			port->setRange(1, 65535);
			port->setValue(d->port);
			auto *first = new QSpinBox(table);
			first->setRange(0, 65535);
			first->setValue(d->firstAddress);
			auto *screen = new QSpinBox(table);
			screen->setRange(0, 65535);
			screen->setValue(d->screen);
			table->setCellWidget(r, 0, on);
			table->setCellWidget(r, 1, proto);
			table->setCellWidget(r, 2, host);
			table->setCellWidget(r, 3, port);
			table->setCellWidget(r, 4, first);
			table->setCellWidget(r, 5, screen);
			table->setItem(r, 6, new QTableWidgetItem(d->status));
			QObject::connect(on, &QCheckBox::toggled, table, [find](bool v) {
				if (auto *x = find()) {
					x->enabled = v;
					TSL->changed(x);
				}
			});
			QObject::connect(proto, &QComboBox::currentIndexChanged, table, [find, proto]() {
				if (auto *x = find()) {
					x->protocol = proto->currentData().toString();
					TSL->changed(x);
				}
			});
			QObject::connect(host, &QLineEdit::editingFinished, table, [find, host]() {
				if (auto *x = find(); x && x->host != host->text().trimmed()) {
					x->host = host->text().trimmed();
					TSL->changed(x);
				}
			});
			QObject::connect(port, &QSpinBox::valueChanged, table, [find](int v) {
				if (auto *x = find()) {
					x->port = v;
					TSL->changed(x);
				}
			});
			QObject::connect(first, &QSpinBox::valueChanged, table, [find](int v) {
				if (auto *x = find()) {
					x->firstAddress = v;
					TSL->changed(x);
				}
			});
			QObject::connect(screen, &QSpinBox::valueChanged, table, [find](int v) {
				if (auto *x = find()) {
					x->screen = v;
					TSL->changed(x);
				}
			});
		}
	};
	refresh();
	QObject::connect(add, &QPushButton::clicked, dlg, [refresh]() {
		TSL->add();
		refresh();
	});
	QObject::connect(del, &QPushButton::clicked, dlg, [table, refresh]() {
		const int r = table->currentRow();
		if (TslDestination *d = TSL->at(r >= 0 ? r : TSL->count() - 1)) {
			TSL->remove(d->id);
			refresh();
		}
	});
	/* only the status column follows along; the editors stay put while typing */
	QObject::connect(TSL, &TslOutput::statusChanged, table, [table]() {
		for (int r = 0; r < TSL->count() && r < table->rowCount(); r++)
			if (auto *it = table->item(r, 6))
				it->setText(TSL->at(r)->status);
	});
}

void TslDialog::open(QWidget *parent)
{
	if (!g_tslDialog) {
		g_tslDialog = new QDialog(parent);
		g_tslDialog->setAttribute(Qt::WA_DeleteOnClose);
		g_tslDialog->setWindowTitle("Tally Lights (TSL UMD)");
		g_tslDialog->resize(980, 360);
		build(g_tslDialog);
	}
	g_tslDialog->show();
	g_tslDialog->raise();
	g_tslDialog->activateWindow();
}
