/*
 * Tallyfox Studio - the jingle pad window
 */
#pragma once

#include <QDialog>
#include <QVector>

class QPushButton;
class QTimer;

class JinglePad : public QDialog {
	Q_OBJECT
public:
	/* one window per pad input */
	static void openWindow(const QString &key, QWidget *parent = nullptr);

protected:
	bool eventFilter(QObject *obj, QEvent *ev) override;

private:
	explicit JinglePad(const QString &key, QWidget *parent);
	void refresh();
	void tick();
	void slotMenu(int slot, const QPoint &globalPos);
	void chooseFile(int slot);

	QString m_key;
	QVector<QPushButton *> m_buttons;
	QTimer *m_timer = nullptr;
	int m_lit = -2;
};
