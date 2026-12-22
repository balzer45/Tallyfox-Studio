/*
 * Tallyfox Studio - native OBS render surface for a single source
 */
#pragma once

#include <obs.hpp>
#include <QPointer>
#include <QList>
#include <QWidget>
#include <atomic>
#include <mutex>

class OMDisplay : public QWidget {
	Q_OBJECT
public:
	/* How the display is drawn (see DisplayGovernor in obs-display.cpp):
	 *  Main      - every frame while it can be seen (preview, program, projectors)
	 *  Thumbnail - at the "thumbnail frame rate" setting while it can be seen (input bar,
	 *              monitor wall tiles)
	 *  Output    - always every frame: it IS an output (HDMI / display outputs) */
	enum class Role { Main, Thumbnail, Output };

	explicit OMDisplay(QWidget *parent = nullptr, Role role = Role::Main);
	~OMDisplay() override;

	void setRole(Role role);
	Role role() const { return m_role; }
	/* re-read the performance settings in every display */
	static void applyPerformanceSettings();
	/* for the debug report: how many previews draw every frame, how many are throttled or paused */
	static QString describeAll();

	void setSource(obs_source_t *source);
	obs_source_t *source() const { return m_source; }
	void setBackground(uint32_t rgb) { m_bg = rgb; }

	QPaintEngine *paintEngine() const override { return nullptr; }

signals:
	void clicked();
	void dragRequested(); /* pressed and moved: the caller may start a drag */
	void doubleClicked();
	void rightClicked(const QPoint &globalPos);

protected:
	void paintEvent(QPaintEvent *) override;
	void resizeEvent(QResizeEvent *) override;
	void showEvent(QShowEvent *) override;
	void hideEvent(QHideEvent *) override;
	void mousePressEvent(QMouseEvent *) override;
	void mouseDoubleClickEvent(QMouseEvent *) override;
	void mouseMoveEvent(QMouseEvent *) override;
	bool event(QEvent *) override;
	bool eventFilter(QObject *watched, QEvent *e) override;

private:
	QPoint m_pressPos;
	bool m_dragArmed = false;
	void createDisplay();
	/* Qt moves a native view only when the widget itself moves, not when a parent does (a
	 * scroll area scrolling, a splitter or the window settling): follow every ancestor */
	void watchAncestors();
	/* force: also re-apply what was last set (a pass once scrolling or resizing settles) */
	void syncNativeGeometry(bool force = false);
	QList<QPointer<QWidget>> m_watched;
	QRect m_clip; /* the part of the display its ancestors let be seen */
	void destroyDisplay();
	static void draw(void *data, uint32_t cx, uint32_t cy);

	friend class DisplayGovernor;
	bool canBeSeen() const;

	std::atomic<obs_display_t *> m_display{nullptr};
	std::atomic<bool> m_throttled{false}; /* draw one frame, then wait for the governor */
	Role m_role = Role::Main;
	std::mutex m_mutex;
	OBSSource m_source;
	bool m_showing = false;
	QTimer *m_resizeTimer = nullptr; /* resizes at most every 50 ms while dragging */
	bool m_resizePending = false;
	void applySize();
	uint32_t m_bg = 0x26282d; /* around the picture; the picture area itself is black */
	/* Wayland: the visible part of a partly scrolled-out display (its surface is cut to it) */
	QRect m_partial;
	QSize surfaceSize() const;
	std::atomic<int> m_fullW{0}, m_fullH{0}, m_offX{0}, m_offY{0}; /* device pixels, for draw() */
	bool m_visibleHooked = false;
	std::atomic<bool> m_parked{false};
};
