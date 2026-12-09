/*
 * OpenMix Studio - native OBS render surface for a single source
 */
#pragma once

#include <obs.hpp>
#include <QWidget>
#include <mutex>

class OMDisplay : public QWidget {
	Q_OBJECT
public:
	explicit OMDisplay(QWidget *parent = nullptr);
	~OMDisplay() override;

	void setSource(obs_source_t *source);
	obs_source_t *source() const { return m_source; }
	void setBackground(uint32_t rgb) { m_bg = rgb; }

	QPaintEngine *paintEngine() const override { return nullptr; }

signals:
	void clicked();
	void doubleClicked();
	void rightClicked(const QPoint &globalPos);

protected:
	void paintEvent(QPaintEvent *) override;
	void resizeEvent(QResizeEvent *) override;
	void showEvent(QShowEvent *) override;
	void hideEvent(QHideEvent *) override;
	void mousePressEvent(QMouseEvent *) override;
	void mouseDoubleClickEvent(QMouseEvent *) override;
	bool event(QEvent *) override;

private:
	void createDisplay();
	void destroyDisplay();
	static void draw(void *data, uint32_t cx, uint32_t cy);

	obs_display_t *m_display = nullptr;
	std::mutex m_mutex;
	OBSSource m_source;
	bool m_showing = false;
	uint32_t m_bg = 0x101010;
};
