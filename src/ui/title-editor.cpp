/*
 * Tallyfox Studio - title designer window
 */
#include "title-editor.hpp"
#include "box-canvas.hpp"
#include "../engine.hpp"
#include "../title-source.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QTimeEdit>
#include <QVBoxLayout>
#include <QHash>

#include "../production-clock.hpp"

static QHash<QString, QPointer<TitleEditor>> g_editors;

static QString typeLabel(TitleElement::Type t)
{
	switch (t) {
	case TitleElement::Type::Box: return "Box";
	case TitleElement::Type::Image: return "Image";
	case TitleElement::Type::Clock: return "Clock";
	case TitleElement::Type::Countdown: return "Countdown";
	case TitleElement::Type::Production: return "ProductionClock";
	default: return "Text";
	}
}

void TitleEditor::open(const QString &inputKey, QWidget *parent)
{
	if (auto ed = g_editors.value(inputKey)) {
		ed->show();
		ed->raise();
		ed->activateWindow();
		return;
	}
	auto *ed = new TitleEditor(inputKey, parent);
	g_editors.insert(inputKey, ed);
	ed->show();
}

TitleEditor::TitleEditor(const QString &inputKey, QWidget *parent) : QDialog(parent), m_key(inputKey)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowFlag(Qt::WindowMaximizeButtonHint);
	Input *in = ENGINE->inputByKey(inputKey);
	setWindowTitle(QStringLiteral("Title Designer - %1").arg(in ? in->title : inputKey));
	m_doc = TitleSource::doc(source());
	build();
	rebuildList();
	if (!m_doc.elements.empty())
		m_list->setCurrentRow(0);
	else
		loadElement();
	refreshPreview();

	m_applyTimer.setSingleShot(true);
	m_applyTimer.setInterval(50);
	connect(&m_applyTimer, &QTimer::timeout, this, &TitleEditor::apply);
	/* clocks and countdowns tick in the editor preview too */
	m_clockTimer.setInterval(500);
	connect(&m_clockTimer, &QTimer::timeout, this, [this]() {
		/* changed from outside (API, Companion, data sources): show it, keep the selection */
		if (!m_applyTimer.isActive() && !m_loading) {
			const TitleDoc live = TitleSource::doc(source());
			if (live.toJson() != m_doc.toJson()) {
				const int row = m_sel;
				m_doc = live;
				rebuildList();
				m_list->setCurrentRow(std::min(row, (int)m_doc.elements.size() - 1));
				loadElement();
				refreshPreview();
				return;
			}
		}
		for (const auto &e : m_doc.elements)
			if (e.isLive()) {
				refreshPreview();
				return;
			}
	});
	m_clockTimer.start();
	resize(1400, 800);
}

TitleEditor::~TitleEditor()
{
	g_editors.remove(m_key);
}

obs_source *TitleEditor::source() const
{
	Input *in = ENGINE->inputByKey(m_key);
	return in ? in->source : nullptr;
}

TitleElement *TitleEditor::current()
{
	if (m_sel < 0 || m_sel >= (int)m_doc.elements.size())
		return nullptr;
	return &m_doc.elements[(size_t)m_sel];
}

void TitleEditor::setButtonColor(QPushButton *b, const QColor &c)
{
	b->setText(c.alpha() == 0 ? QStringLiteral("none") : c.name(QColor::HexRgb).toUpper() +
								      (c.alpha() < 255 ? QStringLiteral(" %1%").arg(c.alpha() * 100 / 255) : QString()));
	QColor fg = c.alpha() < 128 || c.lightness() > 140 ? Qt::black : Qt::white;
	b->setStyleSheet(QStringLiteral("QPushButton { background: %1; color: %2; }")
				 .arg(c.alpha() == 0 ? QStringLiteral("transparent") : c.name(QColor::HexArgb), fg.name()));
}

QPushButton *TitleEditor::colorButton(QColor *target)
{
	auto *b = new QPushButton(this);
	b->setMinimumWidth(110);
	connect(b, &QPushButton::clicked, this, [this, b, target]() {
		QColor c = QColorDialog::getColor(*target, this, "Colour", QColorDialog::ShowAlphaChannel);
		if (!c.isValid())
			return;
		*target = c;
		setButtonColor(b, c);
		storeElement();
	});
	return b;
}

void TitleEditor::build()
{
	auto *root = new QVBoxLayout(this);

	/* top bar */
	auto *top = new QHBoxLayout();
	m_template = new QComboBox(this);
	m_template->addItems(TitleDoc::presetNames());
	auto *useTpl = new QPushButton("Start from template", this);
	connect(useTpl, &QPushButton::clicked, this, [this]() {
		if (!m_doc.elements.empty() &&
		    QMessageBox::question(this, "Template", "Replace this title's design with the template?") !=
			    QMessageBox::Yes)
			return;
		m_doc = TitleDoc::preset(m_template->currentText(), m_doc.width, m_doc.height);
		rebuildList();
		m_list->setCurrentRow(m_doc.elements.empty() ? -1 : 0);
		elementChanged();
	});
	auto *imp = new QPushButton("Open…", this);
	connect(imp, &QPushButton::clicked, this, [this]() {
		const QString f = QFileDialog::getOpenFileName(this, "Open title design", {},
								"Tallyfox title (*.tftitle *.json)");
		if (f.isEmpty())
			return;
		QFile file(f);
		if (!file.open(QIODevice::ReadOnly))
			return;
		TitleDoc d = TitleDoc::fromJson(QString::fromUtf8(file.readAll()));
		/* keep this input's size; scale the design to it */
		const double sx = (double)m_doc.width / d.width, sy = (double)m_doc.height / d.height;
		for (auto &e : d.elements) {
			e.rect = QRectF(e.rect.x() * sx, e.rect.y() * sy, e.rect.width() * sx, e.rect.height() * sy);
			e.size = std::max(4, (int)(e.size * std::min(sx, sy)));
		}
		d.width = m_doc.width;
		d.height = m_doc.height;
		m_doc = d;
		rebuildList();
		m_list->setCurrentRow(m_doc.elements.empty() ? -1 : 0);
		elementChanged();
	});
	auto *exp = new QPushButton("Save As…", this);
	connect(exp, &QPushButton::clicked, this, [this]() {
		QString f = QFileDialog::getSaveFileName(this, "Save title design", "title.tftitle",
							 "Tallyfox title (*.tftitle)");
		if (f.isEmpty())
			return;
		if (!f.endsWith(".tftitle"))
			f += ".tftitle";
		QFile file(f);
		if (file.open(QIODevice::WriteOnly))
			file.write(m_doc.toJson().toUtf8());
	});
	auto *playIn = new QPushButton("▶ Play In", this);
	connect(playIn, &QPushButton::clicked, this, [this]() { TitleSource::beginAnimation(source(), true); });
	auto *playOut = new QPushButton("◀ Play Out", this);
	connect(playOut, &QPushButton::clicked, this, [this]() { TitleSource::beginAnimation(source(), false); });
	m_sizeLabel = new QLabel(QStringLiteral("%1 × %2").arg(m_doc.width).arg(m_doc.height), this);
	top->addWidget(new QLabel("Template:", this));
	top->addWidget(m_template);
	top->addWidget(useTpl);
	top->addSpacing(12);
	top->addWidget(imp);
	top->addWidget(exp);
	top->addStretch(1);
	top->addWidget(playIn);
	top->addWidget(playOut);
	top->addSpacing(12);
	top->addWidget(m_sizeLabel);
	root->addLayout(top);

	auto *split = new QSplitter(Qt::Horizontal, this);
	root->addWidget(split, 1);

	/* elements */
	auto *left = new QWidget(split);
	auto *ll = new QVBoxLayout(left);
	ll->setContentsMargins(0, 0, 0, 0);
	ll->addWidget(new QLabel("Elements (last one is in front)", left));
	m_list = new QListWidget(left);
	ll->addWidget(m_list, 1);
	auto addRow = new QHBoxLayout();
	auto mk = [&](const QString &t, TitleElement::Type ty) {
		auto *b = new QPushButton(t, left);
		connect(b, &QPushButton::clicked, this, [this, ty]() { addElement(ty); });
		return b;
	};
	addRow->addWidget(mk("+ Text", TitleElement::Type::Text));
	addRow->addWidget(mk("+ Box", TitleElement::Type::Box));
	addRow->addWidget(mk("+ Image", TitleElement::Type::Image));
	ll->addLayout(addRow);
	auto addRow2 = new QHBoxLayout();
	addRow2->addWidget(mk("+ Clock", TitleElement::Type::Clock));
	addRow2->addWidget(mk("+ Countdown", TitleElement::Type::Countdown));
	addRow2->addWidget(mk("+ Production clock", TitleElement::Type::Production));
	ll->addLayout(addRow2);
	auto editRow = new QHBoxLayout();
	auto *up = new QPushButton("Forward", left);
	auto *down = new QPushButton("Back", left);
	auto *dup = new QPushButton("Duplicate", left);
	auto *del = new QPushButton("Delete", left);
	editRow->addWidget(up);
	editRow->addWidget(down);
	editRow->addWidget(dup);
	editRow->addWidget(del);
	ll->addLayout(editRow);
	connect(up, &QPushButton::clicked, this, [this]() { moveElement(1); });
	connect(down, &QPushButton::clicked, this, [this]() { moveElement(-1); });
	connect(dup, &QPushButton::clicked, this, [this]() {
		if (!current())
			return;
		TitleElement e = *current();
		e.name += "Copy";
		e.rect.translate(20, 20);
		m_doc.elements.insert(m_doc.elements.begin() + m_sel + 1, e);
		rebuildList();
		m_list->setCurrentRow(m_sel + 1);
		elementChanged();
	});
	connect(del, &QPushButton::clicked, this, [this]() {
		if (!current())
			return;
		m_doc.elements.erase(m_doc.elements.begin() + m_sel);
		const int next = std::min(m_sel, (int)m_doc.elements.size() - 1);
		m_sel = -1;
		rebuildList();
		m_list->setCurrentRow(next);
		elementChanged();
	});
	connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
		m_sel = row;
		if (!m_loading)
			m_canvas->setSelected(row);
		loadElement();
	});

	/* canvas */
	m_canvas = new BoxCanvas(split);
	m_canvas->setAspect((double)m_doc.width / m_doc.height);
	connect(m_canvas, &BoxCanvas::selectionChanged, this, [this](int i) {
		if (i != m_list->currentRow())
			m_list->setCurrentRow(i);
	});
	auto onRect = [this](int i, const QRectF &r) {
		if (i < 0 || i >= (int)m_doc.elements.size())
			return;
		auto &e = m_doc.elements[(size_t)i];
		e.rect = QRectF(r.x() * m_doc.width, r.y() * m_doc.height, r.width() * m_doc.width,
				r.height() * m_doc.height);
		if (i == m_sel) {
			m_loading = true;
			m_x->setValue(e.rect.x());
			m_y->setValue(e.rect.y());
			m_w->setValue(e.rect.width());
			m_h->setValue(e.rect.height());
			m_loading = false;
		}
		m_applyTimer.start();
	};
	connect(m_canvas, &BoxCanvas::rectChanging, this, onRect);
	connect(m_canvas, &BoxCanvas::rectChanged, this, onRect);

	/* properties */
	auto *scroll = new QScrollArea(split);
	scroll->setWidgetResizable(true);
	auto *props = new QWidget(scroll);
	scroll->setWidget(props);
	m_form = new QFormLayout(props);

	m_name = new QLineEdit(props);
	m_name->setToolTip("The field name for the API and Companion: SetText with SelectedName=Name.Text");
	m_form->addRow("Field name", m_name);
	m_visible = new QCheckBox("Visible", props);
	m_form->addRow("", m_visible);
	m_text = new QPlainTextEdit(props);
	m_text->setMaximumHeight(90);
	m_form->addRow("Text", m_text);
	m_format = new QLineEdit(props);
	m_format->setToolTip("Clock: hh:mm:ss, h:mm AP, dddd d MMMM…   Countdown: mm:ss, hh:mm:ss or ss");
	m_form->addRow("Format", m_format);
	m_prodItem = new QComboBox(props);
	for (const QString &id : ProductionClock::itemIds())
		m_prodItem->addItem(ProductionClock::itemName(id), id);
	m_prodItem->setToolTip("What this element shows from the production clock (Automation → Production Clock)");
	m_form->addRow("Shows", m_prodItem);
	m_phaseColors = new QCheckBox("Amber near zero, red when over", props);
	m_form->addRow("", m_phaseColors);
	m_cdLength = new QTimeEdit(props);
	m_cdLength->setDisplayFormat("HH:mm:ss");
	m_form->addRow("Countdown from", m_cdLength);
	m_cdButtons = new QWidget(props);
	{
		auto *h = new QHBoxLayout(m_cdButtons);
		h->setContentsMargins(0, 0, 0, 0);
		auto *st = new QPushButton("Start", m_cdButtons);
		auto *pa = new QPushButton("Pause", m_cdButtons);
		auto *re = new QPushButton("Reset", m_cdButtons);
		h->addWidget(st);
		h->addWidget(pa);
		h->addWidget(re);
		connect(st, &QPushButton::clicked, this,
			[this]() { TitleSource::countdown(source(), m_sel, TitleSource::Countdown::Start); });
		connect(pa, &QPushButton::clicked, this,
			[this]() { TitleSource::countdown(source(), m_sel, TitleSource::Countdown::Pause); });
		connect(re, &QPushButton::clicked, this,
			[this]() { TitleSource::countdown(source(), m_sel, TitleSource::Countdown::Stop); });
	}
	m_form->addRow("", m_cdButtons);

	m_imageRow = new QWidget(props);
	{
		auto *h = new QHBoxLayout(m_imageRow);
		h->setContentsMargins(0, 0, 0, 0);
		m_image = new QLineEdit(m_imageRow);
		auto *br = new QPushButton("Browse…", m_imageRow);
		h->addWidget(m_image, 1);
		h->addWidget(br);
		connect(br, &QPushButton::clicked, this, [this]() {
			const QString f = QFileDialog::getOpenFileName(this, "Image", {},
									"Images (*.png *.jpg *.jpeg *.gif *.bmp *.webp *.svg)");
			if (!f.isEmpty())
				m_image->setText(f);
		});
	}
	m_form->addRow("Image file", m_imageRow);

	m_fontRow = new QWidget(props);
	{
		auto *h = new QHBoxLayout(m_fontRow);
		h->setContentsMargins(0, 0, 0, 0);
		m_font = new QFontComboBox(m_fontRow);
		m_size = new QSpinBox(m_fontRow);
		m_size->setRange(4, 1000);
		m_size->setSuffix(" px");
		h->addWidget(m_font, 1);
		h->addWidget(m_size);
	}
	m_form->addRow("Font", m_fontRow);
	auto *styleRow = new QWidget(props);
	{
		auto *h = new QHBoxLayout(styleRow);
		h->setContentsMargins(0, 0, 0, 0);
		m_bold = new QCheckBox("Bold", styleRow);
		m_italic = new QCheckBox("Italic", styleRow);
		m_shadow = new QCheckBox("Shadow", styleRow);
		m_shrink = new QCheckBox("Shrink to fit", styleRow);
		h->addWidget(m_bold);
		h->addWidget(m_italic);
		h->addWidget(m_shadow);
		h->addWidget(m_shrink);
		h->addStretch(1);
	}
	m_form->addRow("Style", styleRow);
	m_color = colorButton(&m_colColor);
	m_form->addRow("Text colour", m_color);
	m_align = new QComboBox(props);
	m_align->addItems({"Left", "Centre", "Right"});
	m_valign = new QComboBox(props);
	m_valign->addItems({"Top", "Middle", "Bottom"});
	auto *alignRow = new QWidget(props);
	{
		auto *h = new QHBoxLayout(alignRow);
		h->setContentsMargins(0, 0, 0, 0);
		h->addWidget(m_align);
		h->addWidget(m_valign);
	}
	m_form->addRow("Align", alignRow);
	m_scroll = new QSpinBox(props);
	m_scroll->setRange(0, 3000);
	m_scroll->setSuffix(" px/s");
	m_scroll->setSpecialValueText("off");
	m_scroll->setToolTip("Ticker: the text scrolls from right to left at this speed");
	m_form->addRow("Scroll (ticker)", m_scroll);

	m_fill = colorButton(&m_colFill);
	m_form->addRow("Background", m_fill);
	m_outlineRow = new QWidget(props);
	{
		auto *h = new QHBoxLayout(m_outlineRow);
		h->setContentsMargins(0, 0, 0, 0);
		m_outline = colorButton(&m_colOutline);
		m_outlineW = new QSpinBox(m_outlineRow);
		m_outlineW->setRange(0, 60);
		m_outlineW->setSuffix(" px");
		m_outlineW->setSpecialValueText("none");
		h->addWidget(m_outline);
		h->addWidget(m_outlineW);
	}
	m_form->addRow("Outline / border", m_outlineRow);
	m_radius = new QSpinBox(props);
	m_radius->setRange(0, 500);
	m_radius->setSuffix(" px");
	m_form->addRow("Corner radius", m_radius);
	m_padding = new QSpinBox(props);
	m_padding->setRange(0, 500);
	m_padding->setSuffix(" px");
	m_form->addRow("Padding", m_padding);
	m_opacity = new QSpinBox(props);
	m_opacity->setRange(0, 100);
	m_opacity->setSuffix(" %");
	m_form->addRow("Opacity", m_opacity);

	auto *posRow = new QWidget(props);
	{
		auto *h = new QHBoxLayout(posRow);
		h->setContentsMargins(0, 0, 0, 0);
		for (QDoubleSpinBox **sp : {&m_x, &m_y, &m_w, &m_h}) {
			*sp = new QDoubleSpinBox(posRow);
			(*sp)->setRange(-10000, 10000);
			(*sp)->setDecimals(0);
			h->addWidget(*sp);
		}
		m_w->setMinimum(1);
		m_h->setMinimum(1);
	}
	m_form->addRow("X  Y  W  H", posRow);

	m_animIn = new QComboBox(props);
	m_animOut = new QComboBox(props);
	for (const QString &id : titleAnimIds()) {
		m_animIn->addItem(titleAnimName(id), id);
		m_animOut->addItem(titleAnimName(id), id);
	}
	m_form->addRow("Animation in", m_animIn);
	m_form->addRow("Animation out", m_animOut);
	m_animMs = new QSpinBox(props);
	m_animMs->setRange(0, 10000);
	m_animMs->setSingleStep(50);
	m_animMs->setSuffix(" ms");
	m_form->addRow("Animation length", m_animMs);
	m_delay = new QSpinBox(props);
	m_delay->setRange(0, 10000);
	m_delay->setSingleStep(50);
	m_delay->setSuffix(" ms");
	m_form->addRow("Start after", m_delay);
	auto *help = new QLabel(
		"Titles play their in animations when they go live (Program or an overlay channel) and their out "
		"animations when an overlay channel takes them off. Fields can be set from the API and Companion: "
		"SetText Input=… SelectedName=Headline.Text Value=…",
		props);
	help->setWordWrap(true);
	help->setStyleSheet("color: gray;");
	m_form->addRow(help);

	split->addWidget(left);
	split->addWidget(m_canvas);
	split->addWidget(scroll);
	split->setStretchFactor(0, 0);
	split->setStretchFactor(1, 1);
	split->setStretchFactor(2, 0);
	scroll->setMinimumWidth(420);
	split->setSizes({230, 620, 440});

	/* any property edit stores the element */
	auto s = [this]() { storeElement(); };
	connect(m_name, &QLineEdit::textEdited, this, [this]() { storeElement(); });
	connect(m_text, &QPlainTextEdit::textChanged, this, s);
	connect(m_format, &QLineEdit::textEdited, this, s);
	connect(m_cdLength, &QTimeEdit::timeChanged, this, s);
	connect(m_prodItem, &QComboBox::currentIndexChanged, this, s);
	connect(m_phaseColors, &QCheckBox::toggled, this, s);
	connect(m_image, &QLineEdit::textChanged, this, s);
	connect(m_font, &QFontComboBox::currentFontChanged, this, [this]() {
		if (m_loading)
			return;
		m_fontTouched = true;
		storeElement();
	});
	for (QSpinBox *sp : {m_size, m_outlineW, m_radius, m_padding, m_opacity, m_animMs, m_delay, m_scroll})
		connect(sp, &QSpinBox::valueChanged, this, s);
	for (QDoubleSpinBox *sp : {m_x, m_y, m_w, m_h})
		connect(sp, &QDoubleSpinBox::valueChanged, this, s);
	for (QCheckBox *c : {m_bold, m_italic, m_shadow, m_shrink, m_visible})
		connect(c, &QCheckBox::toggled, this, s);
	for (QComboBox *c : {m_align, m_valign, m_animIn, m_animOut})
		connect(c, &QComboBox::currentIndexChanged, this, s);
}

void TitleEditor::rebuildList()
{
	m_loading = true;
	m_list->clear();
	std::vector<BoxCanvas::Box> boxes;
	for (size_t i = 0; i < m_doc.elements.size(); i++) {
		const auto &e = m_doc.elements[i];
		m_list->addItem(QStringLiteral("%1  (%2)").arg(e.name.isEmpty() ? QStringLiteral("unnamed") : e.name,
								typeLabel(e.type)));
		BoxCanvas::Box b;
		b.label = e.name;
		b.rect = QRectF(e.rect.x() / m_doc.width, e.rect.y() / m_doc.height, e.rect.width() / m_doc.width,
				e.rect.height() / m_doc.height);
		b.enabled = e.visible;
		boxes.push_back(b);
	}
	m_canvas->setBoxes(boxes);
	m_loading = false;
}

void TitleEditor::loadElement()
{
	TitleElement *e = current();
	m_loading = true;
	const bool has = e != nullptr;
	const bool textual = has && e->isTextual();
	const bool isText = has && e->type == TitleElement::Type::Text;
	const bool isClock = has && e->isLive();
	const bool isProd = has && e->type == TitleElement::Type::Production;
	const bool isCd = has && e->type == TitleElement::Type::Countdown;
	const bool isImage = has && e->type == TitleElement::Type::Image;
	const bool isBox = has && e->type == TitleElement::Type::Box;

	for (int r = 0; r < m_form->rowCount(); r++)
		m_form->setRowVisible(r, has);
	auto vis = [&](QWidget *w, bool on) { m_form->setRowVisible(w, on); };
	vis(m_text, isText);
	vis(m_format, isClock);
	vis(m_cdLength, isCd);
	vis(m_prodItem, isProd);
	vis(m_phaseColors, isProd);
	vis(m_cdButtons, isCd);
	vis(m_imageRow, isImage);
	vis(m_fontRow, textual);
	vis(m_bold->parentWidget(), textual);
	vis(m_color, textual);
	vis(m_align->parentWidget(), textual);
	vis(m_scroll, isText);
	vis(m_fill, textual || isBox);
	vis(m_outlineRow, textual || isBox);
	vis(m_radius, textual || isBox);
	vis(m_padding, textual);
	if (!has) {
		m_loading = false;
		return;
	}
	m_name->setText(e->name);
	m_visible->setChecked(e->visible);
	m_text->setPlainText(e->text);
	m_format->setText(e->text);
	m_cdLength->setTime(QTime(0, 0).addSecs(e->countdownSec));
	m_prodItem->setCurrentIndex(std::max(0, m_prodItem->findData(e->item)));
	m_phaseColors->setChecked(e->phaseColors);
	m_image->setText(e->image);
	m_font->setCurrentFont(QFont(e->font));
	m_size->setValue(e->size);
	m_bold->setChecked(e->bold);
	m_italic->setChecked(e->italic);
	m_shadow->setChecked(e->shadow);
	m_shrink->setChecked(e->shrink);
	m_colColor = e->color;
	m_colOutline = e->outline;
	m_colFill = e->fill;
	setButtonColor(m_color, e->color);
	setButtonColor(m_outline, e->outline);
	setButtonColor(m_fill, e->fill);
	m_align->setCurrentIndex(e->align);
	m_valign->setCurrentIndex(e->valign);
	m_scroll->setValue((int)e->scrollSpeed);
	m_outlineW->setValue(e->outlineWidth);
	m_radius->setValue(e->radius);
	m_padding->setValue(e->padding);
	m_opacity->setValue((int)std::lround(e->opacity * 100));
	m_x->setValue(e->rect.x());
	m_y->setValue(e->rect.y());
	m_w->setValue(e->rect.width());
	m_h->setValue(e->rect.height());
	m_animIn->setCurrentIndex(std::max(0, m_animIn->findData(e->animIn)));
	m_animOut->setCurrentIndex(std::max(0, m_animOut->findData(e->animOut)));
	m_animMs->setValue(e->animMs);
	m_delay->setValue(e->delayMs);
	m_loading = false;
}

void TitleEditor::storeElement()
{
	TitleElement *e = current();
	if (m_loading || !e)
		return;
	const bool nameChanged = e->name != m_name->text() || e->visible != m_visible->isChecked();
	e->name = m_name->text().trimmed();
	e->visible = m_visible->isChecked();
	if (e->type == TitleElement::Type::Text)
		e->text = m_text->toPlainText();
	else if (e->isLive())
		e->text = m_format->text();
	e->item = m_prodItem->currentData().toString();
	e->phaseColors = m_phaseColors->isChecked();
	e->countdownSec = QTime(0, 0).secsTo(m_cdLength->time());
	e->image = m_image->text();
	if (m_fontTouched) /* only when picked: the box shows a substitute for fonts this computer lacks */
		e->font = m_font->currentFont().family();
	m_fontTouched = false;
	e->size = m_size->value();
	e->bold = m_bold->isChecked();
	e->italic = m_italic->isChecked();
	e->shadow = m_shadow->isChecked();
	e->shrink = m_shrink->isChecked();
	e->color = m_colColor;
	e->outline = m_colOutline;
	e->fill = m_colFill;
	e->align = m_align->currentIndex();
	e->valign = m_valign->currentIndex();
	e->scrollSpeed = m_scroll->value();
	e->outlineWidth = m_outlineW->value();
	e->radius = m_radius->value();
	e->padding = m_padding->value();
	e->opacity = m_opacity->value() / 100.0;
	e->rect = QRectF(m_x->value(), m_y->value(), m_w->value(), m_h->value());
	e->animIn = m_animIn->currentData().toString();
	e->animOut = m_animOut->currentData().toString();
	e->animMs = m_animMs->value();
	e->delayMs = m_delay->value();
	elementChanged(nameChanged);
}

void TitleEditor::elementChanged(bool listToo)
{
	if (listToo) {
		const int row = m_sel;
		rebuildList();
		m_loading = true;
		m_list->setCurrentRow(row);
		m_loading = false;
		m_canvas->setSelected(row);
	} else if (TitleElement *e = current()) {
		BoxCanvas::Box b = m_canvas->boxes().at((size_t)m_sel);
		b.rect = QRectF(e->rect.x() / m_doc.width, e->rect.y() / m_doc.height, e->rect.width() / m_doc.width,
				e->rect.height() / m_doc.height);
		m_canvas->setBox(m_sel, b);
	} else {
		rebuildList();
	}
	m_applyTimer.start();
}

void TitleEditor::apply()
{
	TitleSource::setDoc(source(), m_doc);
	refreshPreview();
}

void TitleEditor::refreshPreview()
{
	const double scale = std::min(1.0, std::max(240, m_canvas->width()) * devicePixelRatioF() / (double)m_doc.width);
	m_canvas->setBackgroundImage(TitleRender::composite(m_doc, scale));
}

void TitleEditor::addElement(TitleElement::Type type)
{
	TitleElement e;
	e.type = type;
	const double sx = m_doc.width / 1920.0;
	int n = 1;
	const QString base = typeLabel(type);
	auto taken = [&](const QString &nm) {
		for (const auto &x : m_doc.elements)
			if (x.name == nm)
				return true;
		return false;
	};
	while (taken(base + QString::number(n)))
		n++;
	e.name = base + QString::number(n);
	e.rect = QRectF(m_doc.width * 0.3, m_doc.height * 0.4, m_doc.width * 0.4, m_doc.height * 0.12);
	e.size = (int)(64 * sx);
	switch (type) {
	case TitleElement::Type::Text: e.text = "Text"; break;
	case TitleElement::Type::Box:
		e.fill = QColor(15, 20, 30, 220);
		e.radius = (int)(8 * sx);
		break;
	case TitleElement::Type::Image: e.rect = QRectF(m_doc.width * 0.4, m_doc.height * 0.35, m_doc.width * 0.2, m_doc.height * 0.3); break;
	case TitleElement::Type::Clock:
		e.text = "hh:mm:ss";
		e.align = 1;
		break;
	case TitleElement::Type::Countdown:
		e.text = "mm:ss";
		e.align = 1;
		e.countdownSec = 300;
		break;
	case TitleElement::Type::Production:
		e.item = "time";
		e.align = 1;
		e.bold = true;
		break;
	}
	m_doc.elements.push_back(e);
	rebuildList();
	m_list->setCurrentRow((int)m_doc.elements.size() - 1);
	elementChanged();
}

void TitleEditor::moveElement(int delta)
{
	const int to = m_sel + delta;
	if (!current() || to < 0 || to >= (int)m_doc.elements.size())
		return;
	std::swap(m_doc.elements[(size_t)m_sel], m_doc.elements[(size_t)to]);
	rebuildList();
	m_list->setCurrentRow(to);
	elementChanged();
}
