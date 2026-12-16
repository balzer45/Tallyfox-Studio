/*
 * Tallyfox Studio - the Production Clock window
 */
#include "prod-clock-window.hpp"
#include "../production-clock.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QSpinBox>
#include <QTimeEdit>
#include <QVBoxLayout>

#include <algorithm>

void ClickLabel::mouseReleaseEvent(QMouseEvent *e)
{
	if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint()))
		emit clicked();
	QLabel::mouseReleaseEvent(e);
}

static QPointer<ProductionClockWindow> g_window;

/* size and colour go in the label's own style sheet: the app's style sheet wins over setFont */
static void applyStyle(QLabel *l)
{
	const QString color = l->property("pcColor").toString();
	const int px = l->property("pcPx").toInt();
	QString css;
	if (!color.isEmpty())
		css += QStringLiteral("color:%1;").arg(color);
	if (px > 0)
		css += QStringLiteral("font-size:%1px;").arg(px);
	if (l->objectName() == "pcBig")
		css += QStringLiteral("font-weight:bold;font-family:\"%1\";").arg(l->font().family());
	if (l->styleSheet() != css)
		l->setStyleSheet(css);
}

static const char *phaseColor(ProductionClock::Phase p)
{
	switch (p) {
	case ProductionClock::Phase::Over:
		return "#ff3b30";
	case ProductionClock::Phase::Warning:
		return "#ffb020";
	default:
		return "#e8ebf0";
	}
}

void ProductionClockWindow::open(QWidget *parent)
{
	if (!g_window)
		g_window = new ProductionClockWindow(parent);
	g_window->show();
	g_window->raise();
	g_window->activateWindow();
}

QString ProductionClockWindow::statusText()
{
	const ProductionClock::Snapshot s = PRODCLOCK->snapshot();
	QStringList parts;
	if (s.showRunning || s.showMs > 0)
		parts << QStringLiteral(
				 "<span style='color:#8a93a0;font-size:10px'>SHOW</span> <span style='color:%1'>%2</span>")
				 .arg(s.showRunning ? "#e8ebf0" : "#8a93a0", PRODCLOCK->text("show", QString()));
	if (s.hasTarget) {
		ProductionClock::Phase ph;
		const QString t = PRODCLOCK->text("target", QString(), &ph);
		parts << QStringLiteral(
				 "<span style='color:#8a93a0;font-size:10px'>%1</span> <span style='color:%2'>%3</span>")
				 .arg(s.targetName.isEmpty() ? QStringLiteral("TARGET")
							     : s.targetName.toHtmlEscaped().toUpper(),
				      phaseColor(ph), t);
	}
	if (s.segRunning || s.segElapsedMs > 0) {
		ProductionClock::Phase ph;
		const QString t = PRODCLOCK->text("segment", QString(), &ph);
		parts << QStringLiteral(
				 "<span style='color:#8a93a0;font-size:10px'>SEG</span> <span style='color:%1'>%2</span>")
				 .arg(phaseColor(ph), t);
	}
	parts << PRODCLOCK->text("time", QString());
	return parts.join(QStringLiteral("&nbsp;&nbsp;"));
}

ProductionClockWindow::ProductionClockWindow(QWidget *parent) : QWidget(parent, Qt::Window)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle("Production Clock");
	setObjectName("prodClock");
	setStyleSheet("#prodClock{background:#0b0d12;}"
		      "QLabel#pcBig{color:#e8ebf0;}"
		      "QLabel#pcCap{color:#8a93a0;font-weight:600;letter-spacing:2px;}"
		      "QWidget#pcControls{background:#161a22;border-top:1px solid #262c38;}"
		      "QWidget#pcControls QLabel{color:#aab1bc;}");

	QFont digits = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	digits.setBold(true);
	auto big = [&](QWidget *p) {
		auto *l = new QLabel(p);
		l->setObjectName("pcBig");
		l->setFont(digits);
		l->setAlignment(Qt::AlignCenter);
		l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
		return l;
	};
	auto cap = [&](QWidget *p, const QString &t) {
		auto *l = new QLabel(t, p);
		l->setObjectName("pcCap");
		l->setAlignment(Qt::AlignCenter);
		return l;
	};

	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(0);
	m_time = big(this);
	m_time->setToolTip("Time of day");
	v->addWidget(m_time, 5);
	auto *row = new QHBoxLayout();
	row->setContentsMargins(12, 0, 12, 12);
	auto col = [&](QLabel *&c, QLabel *&val, const QString &t) {
		auto *cv = new QVBoxLayout();
		cv->setSpacing(0);
		c = cap(this, t);
		val = big(this);
		cv->addWidget(c);
		cv->addWidget(val, 1);
		row->addLayout(cv, 1);
	};
	col(m_showCap, m_show, "SHOW");
	col(m_targetCap, m_target, "TARGET");
	col(m_segCap, m_seg, "SEGMENT");
	v->addLayout(row, 3);

	/* controls */
	m_controls = new QWidget(this);
	m_controls->setObjectName("pcControls");
	m_controls->setAttribute(Qt::WA_StyledBackground);
	auto *g = new QGridLayout(m_controls);
	g->setContentsMargins(12, 8, 12, 8);
	g->setHorizontalSpacing(8);
	g->setVerticalSpacing(6);
	auto rowLabel = [&](const QString &t, int r) {
		auto *l = new QLabel(t, m_controls);
		l->setStyleSheet("font-weight:600;color:#e8ebf0;");
		g->addWidget(l, r, 0);
	};
	auto hbox = [&](int r) {
		auto *h = new QHBoxLayout();
		h->setSpacing(6);
		g->addLayout(h, r, 1);
		return h;
	};

	/* show timer */
	rowLabel("Show", 0);
	auto *h0 = hbox(0);
	m_showStart = new QPushButton("Start", m_controls);
	auto *showReset = new QPushButton("Reset", m_controls);
	m_auto = new QComboBox(m_controls);
	m_auto->addItem("Started by hand", (int)ProductionClock::AutoStart::Manual);
	m_auto->addItem("Starts when streaming starts", (int)ProductionClock::AutoStart::Stream);
	m_auto->addItem("Starts when the Record button starts", (int)ProductionClock::AutoStart::Record);
	m_auto->addItem("Starts when streaming or recording starts", (int)ProductionClock::AutoStart::StreamOrRecord);
	m_auto->setToolTip("Automatic: the show timer starts from zero when you go live and stops when you stop");
	h0->addWidget(m_showStart);
	h0->addWidget(showReset);
	h0->addSpacing(12);
	h0->addWidget(m_auto);
	h0->addStretch(1);
	connect(m_showStart, &QPushButton::clicked, this,
		[]() { PRODCLOCK->snapshot().showRunning ? PRODCLOCK->showStop() : PRODCLOCK->showStart(); });
	connect(showReset, &QPushButton::clicked, this, []() { PRODCLOCK->showReset(); });
	connect(m_auto, &QComboBox::currentIndexChanged, this, [this]() {
		if (!m_loading)
			PRODCLOCK->setAutoStart((ProductionClock::AutoStart)m_auto->currentData().toInt());
	});

	/* target */
	rowLabel("Target", 1);
	auto *h1 = hbox(1);
	m_targetOn = new QCheckBox("Count down to", m_controls);
	m_targetTime = new QTimeEdit(m_controls);
	m_targetTime->setDisplayFormat("HH:mm:ss");
	m_targetName = new QLineEdit(m_controls);
	m_targetName->setPlaceholderText("Off air, On air, News…");
	m_targetName->setMaximumWidth(160);
	m_targetWarn = new QSpinBox(m_controls);
	m_targetWarn->setRange(0, 120);
	m_targetWarn->setSuffix(" min");
	m_targetWarn->setToolTip("Turns amber this many minutes before the target, red after it");
	h1->addWidget(m_targetOn);
	h1->addWidget(m_targetTime);
	h1->addWidget(new QLabel("named", m_controls));
	h1->addWidget(m_targetName);
	h1->addWidget(new QLabel("amber", m_controls));
	h1->addWidget(m_targetWarn);
	h1->addWidget(new QLabel("before", m_controls));
	h1->addStretch(1);
	auto applyTarget = [this]() {
		if (!m_loading)
			PRODCLOCK->setTarget(m_targetOn->isChecked() ? m_targetTime->time() : QTime());
	};
	connect(m_targetOn, &QCheckBox::toggled, this, applyTarget);
	connect(m_targetTime, &QTimeEdit::timeChanged, this, applyTarget);
	connect(m_targetName, &QLineEdit::textEdited, this, [](const QString &t) { PRODCLOCK->setTargetName(t); });
	connect(m_targetWarn, &QSpinBox::valueChanged, this, [this](int m) {
		if (!m_loading)
			PRODCLOCK->setTargetWarn(m * 60);
	});

	/* segment */
	rowLabel("Segment", 2);
	auto *h2 = hbox(2);
	m_segName = new QLineEdit(m_controls);
	m_segName->setPlaceholderText("Segment name");
	m_segName->setMaximumWidth(160);
	m_segLength = new QTimeEdit(m_controls);
	m_segLength->setDisplayFormat("HH:mm:ss");
	m_segLength->setToolTip("The segment's length. 00:00:00 makes the segment timer a stopwatch");
	m_segStart = new QPushButton("Start", m_controls);
	auto *segReset = new QPushButton("Reset", m_controls);
	auto *minus = new QPushButton("−1:00", m_controls);
	auto *plus = new QPushButton("+1:00", m_controls);
	minus->setToolTip("A minute less");
	plus->setToolTip("A minute more");
	m_segWarn = new QSpinBox(m_controls);
	m_segWarn->setRange(0, 600);
	m_segWarn->setSuffix(" s");
	m_segWarn->setToolTip("Turns amber this many seconds before the end, red when over");
	h2->addWidget(m_segName);
	h2->addWidget(m_segLength);
	h2->addWidget(m_segStart);
	h2->addWidget(segReset);
	h2->addWidget(minus);
	h2->addWidget(plus);
	h2->addWidget(new QLabel("amber", m_controls));
	h2->addWidget(m_segWarn);
	h2->addWidget(new QLabel("before", m_controls));
	h2->addStretch(1);
	connect(m_segName, &QLineEdit::textEdited, this, [](const QString &t) { PRODCLOCK->setSegName(t); });
	connect(m_segLength, &QTimeEdit::timeChanged, this, [this](const QTime &t) {
		if (!m_loading)
			PRODCLOCK->setSegLength((qint64)QTime(0, 0).msecsTo(t));
	});
	connect(m_segStart, &QPushButton::clicked, this,
		[]() { PRODCLOCK->snapshot().segRunning ? PRODCLOCK->segPause() : PRODCLOCK->segStart(); });
	connect(segReset, &QPushButton::clicked, this, []() { PRODCLOCK->segReset(); });
	connect(minus, &QPushButton::clicked, this, []() { PRODCLOCK->segAdjust(-60000); });
	connect(plus, &QPushButton::clicked, this, []() { PRODCLOCK->segAdjust(60000); });
	connect(m_segWarn, &QSpinBox::valueChanged, this, [this](int s) {
		if (!m_loading)
			PRODCLOCK->setSegWarn(s);
	});

	/* options */
	auto *h3 = hbox(3);
	m_clock24 = new QCheckBox("24-hour clock", m_controls);
	m_onTop = new QCheckBox("Always on top", m_controls);
	auto *addInput = new QPushButton("Add as Input ▾", m_controls);
	addInput->setToolTip("A Production Clock input: put it on any output, overlay, multiview or NDI, and "
			     "restyle it in the title designer");
	h3->addWidget(m_clock24);
	h3->addWidget(m_onTop);
	h3->addStretch(1);
	h3->addWidget(addInput);
	connect(m_clock24, &QCheckBox::toggled, this, [this](bool on) {
		if (!m_loading)
			PRODCLOCK->setClock24(on);
	});
	connect(m_onTop, &QCheckBox::toggled, this, [this](bool on) {
		const bool vis = isVisible();
		setWindowFlag(Qt::WindowStaysOnTopHint, on);
		if (vis)
			show();
	});
	connect(addInput, &QPushButton::clicked, this, [this, addInput]() {
		QMenu m;
		auto add = [this](const QString &preset) {
			if (ProductionClock::createInput(preset).isEmpty())
				QMessageBox::warning(this, "Production Clock", "Could not add the input.");
		};
		m.addAction("Full screen (time, show, target and segment)", [add]() { add("Production clock"); });
		m.addAction("Corner (time and segment)", [add]() { add("Production clock (corner)"); });
		m.exec(addInput->mapToGlobal(QPoint(0, addInput->height())));
	});
	v->addWidget(m_controls, 0);

	m_showControls = new QCheckBox("Controls", this);
	m_showControls->setChecked(true);
	m_showControls->setStyleSheet("color:#8a93a0;margin:2px 8px;");
	m_showControls->setToolTip("Hide the controls to use this window as a clean clock (on a second screen)");
	v->addWidget(m_showControls, 0, Qt::AlignRight);
	connect(m_showControls, &QCheckBox::toggled, this, [this](bool on) {
		m_controls->setVisible(on);
		fitFonts();
	});

	connect(PRODCLOCK, &ProductionClock::changed, this, [this]() {
		load();
		tick();
	});
	m_timer.setInterval(100);
	connect(&m_timer, &QTimer::timeout, this, &ProductionClockWindow::tick);
	load();
	resize(960, 600);
	tick();
}

void ProductionClockWindow::load()
{
	const ProductionClock::Snapshot s = PRODCLOCK->snapshot();
	m_loading = true;
	m_auto->setCurrentIndex(std::max(0, m_auto->findData((int)s.autoStart)));
	m_targetOn->setChecked(s.hasTarget);
	if (s.hasTarget)
		m_targetTime->setTime(s.target);
	if (!m_targetName->hasFocus())
		m_targetName->setText(s.targetName);
	m_targetWarn->setValue(s.targetWarnSec / 60);
	if (!m_segName->hasFocus())
		m_segName->setText(s.segName);
	if (!m_segLength->hasFocus())
		m_segLength->setTime(QTime(0, 0).addMSecs((int)std::min<qint64>(s.segLengthMs, 86399000)));
	m_segWarn->setValue(s.segWarnSec);
	m_clock24->setChecked(s.clock24);
	m_loading = false;
}

void ProductionClockWindow::tick()
{
	const ProductionClock::Snapshot s = PRODCLOCK->snapshot();
	auto set = [](QLabel *l, const QString &t, const char *color) {
		if (l->text() != t)
			l->setText(t);
		l->setProperty("pcColor", QString::fromLatin1(color));
		applyStyle(l);
	};
	set(m_time, PRODCLOCK->text("time", QString()), "#e8ebf0");
	set(m_show, PRODCLOCK->text("show", QString()), s.showRunning ? "#e8ebf0" : "#6b7380");
	ProductionClock::Phase ph;
	const QString tg = PRODCLOCK->text("target", QString(), &ph);
	set(m_target, tg, s.hasTarget ? phaseColor(ph) : "#4a515c");
	const QString targetCap = s.hasTarget ? PRODCLOCK->text("targetName", QString()).toUpper()
					      : QStringLiteral("TARGET");
	if (m_targetCap->text() != targetCap)
		m_targetCap->setText(targetCap);
	const QString sg = PRODCLOCK->text("segment", QString(), &ph);
	set(m_seg, sg, s.segRunning || s.segElapsedMs > 0 ? phaseColor(ph) : "#6b7380");
	const QString segCap = s.segName.isEmpty() ? QStringLiteral("SEGMENT") : s.segName.toUpper();
	if (m_segCap->text() != segCap)
		m_segCap->setText(segCap);
	m_showStart->setText(s.showRunning ? "Stop" : "Start");
	m_segStart->setText(s.segRunning ? "Pause" : "Start");
}

void ProductionClockWindow::fitFonts()
{
	const int ctl = m_controls->isVisible() ? m_controls->sizeHint().height() : 0;
	const int avail = std::max(120, height() - ctl - 30);
	auto px = [](QLabel *l, int size) {
		l->setProperty("pcPx", size);
		applyStyle(l);
	};
	const int timePx = std::max(24, std::min((int)(width() * 0.15), (int)(avail * 0.42)));
	const int valPx = std::max(16, std::min((int)(width() * 0.065), (int)(avail * 0.22)));
	px(m_time, timePx);
	for (QLabel *l : {m_show, m_target, m_seg})
		px(l, valPx);
	for (QLabel *l : {m_showCap, m_targetCap, m_segCap})
		px(l, std::max(11, valPx / 4));
}

void ProductionClockWindow::resizeEvent(QResizeEvent *e)
{
	QWidget::resizeEvent(e);
	fitFonts();
}

void ProductionClockWindow::showEvent(QShowEvent *e)
{
	QWidget::showEvent(e);
	fitFonts();
	m_timer.start();
}

void ProductionClockWindow::hideEvent(QHideEvent *e)
{
	QWidget::hideEvent(e);
	m_timer.stop(); /* nothing to draw */
}
