/*
 * Tallyfox Studio - title designer window (GT-style)
 */
#pragma once

#include <QDialog>
#include <QPointer>
#include <QTimer>
#include "../title-doc.hpp"

class QListWidget;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QDoubleSpinBox;
class QCheckBox;
class QComboBox;
class QFontComboBox;
class QPushButton;
class QFormLayout;
class QTimeEdit;
class QLabel;
class BoxCanvas;

class TitleEditor : public QDialog {
	Q_OBJECT
public:
	static void open(const QString &inputKey, QWidget *parent);
	~TitleEditor() override;

private:
	TitleEditor(const QString &inputKey, QWidget *parent);
	void build();
	void rebuildList();
	void loadElement();
	void storeElement();
	void elementChanged(bool listToo = false);
	void apply();
	void refreshPreview();
	void addElement(TitleElement::Type type);
	void moveElement(int delta);
	TitleElement *current();
	struct obs_source *source() const;
	QPushButton *colorButton(QColor *target);
	void setButtonColor(QPushButton *b, const QColor &c);

	QString m_key;
	TitleDoc m_doc;
	int m_sel = -1;
	bool m_loading = false;
	bool m_fontTouched = false;
	QTimer m_applyTimer, m_clockTimer;

	QListWidget *m_list = nullptr;
	BoxCanvas *m_canvas = nullptr;
	QFormLayout *m_form = nullptr;
	QLabel *m_sizeLabel = nullptr;
	QComboBox *m_template = nullptr;

	QLineEdit *m_name = nullptr;
	QPlainTextEdit *m_text = nullptr;
	QLineEdit *m_format = nullptr;
	QTimeEdit *m_cdLength = nullptr;
	QComboBox *m_prodItem = nullptr;
	QCheckBox *m_phaseColors = nullptr;
	QFontComboBox *m_font = nullptr;
	QSpinBox *m_size = nullptr;
	QCheckBox *m_bold = nullptr, *m_italic = nullptr, *m_shrink = nullptr, *m_shadow = nullptr,
		  *m_visible = nullptr;
	QPushButton *m_color = nullptr, *m_outline = nullptr, *m_fill = nullptr;
	QComboBox *m_align = nullptr, *m_valign = nullptr, *m_animIn = nullptr, *m_animOut = nullptr;
	QSpinBox *m_outlineW = nullptr, *m_radius = nullptr, *m_padding = nullptr, *m_opacity = nullptr,
		 *m_animMs = nullptr, *m_delay = nullptr, *m_scroll = nullptr;
	QDoubleSpinBox *m_x = nullptr, *m_y = nullptr, *m_w = nullptr, *m_h = nullptr;
	QLineEdit *m_image = nullptr;
	QWidget *m_imageRow = nullptr, *m_fontRow = nullptr, *m_outlineRow = nullptr, *m_cdButtons = nullptr;
	QColor m_colColor, m_colOutline, m_colFill;
};
