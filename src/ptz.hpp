/*
 * Tallyfox Studio - PTZ camera control (VISCA over IP)
 */
#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>
#include <vector>
#include <obs.h>

struct PtzCamera {
	QString protocol = "visca-ip"; /* visca-ip (Sony, UDP 52381), visca-tcp (5678), visca-udp (1259) */
	QString host;
	int port = 52381;
	int address = 1;               /* VISCA camera address 1-7 */
	double speed = 0.5;            /* 0..1 for pan, tilt, zoom and focus */
	int previewPreset = 0;         /* recall this preset when the input goes to Preview (0 = off) */

	/* runtime */
	intptr_t sock = -1;
	bool connected = false, connecting = false;
	QByteArray addr;
	QString resolvedFor;
	quint32 seq = 0;
	bool seqReset = false;
	std::vector<QByteArray> queue; /* waiting for a TCP connection */
	qint64 connectStarted = 0;
	QString status;
};

class Ptz : public QObject {
	Q_OBJECT
public:
	static Ptz *instance();
	static void destroyInstance();

	bool has(const QString &inputKey) const { return m_cams.contains(inputKey); }
	PtzCamera *camera(const QString &inputKey);
	PtzCamera &ensure(const QString &inputKey);
	void removeCamera(const QString &inputKey);
	void changed(const QString &inputKey); /* connection settings edited */

	enum class Dir { Stop, Up, Down, Left, Right, UpLeft, UpRight, DownLeft, DownRight };
	void move(const QString &key, Dir d, double speed = -1);
	void zoom(const QString &key, int dir, double speed = -1); /* 1 in, -1 out, 0 stop */
	void focus(const QString &key, int dir, double speed = -1); /* 1 far, -1 near, 0 stop */
	void focusAuto(const QString &key, bool on);
	void home(const QString &key);
	void recallPreset(const QString &key, int preset);
	void storePreset(const QString &key, int preset);

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);
	void clear();

	/* VISCA bytes (exposed for tests) */
	static QByteArray viscaMove(int address, Dir d, double speed);
	static QByteArray viscaZoom(int address, int dir, double speed);

signals:
	void statusChanged(const QString &inputKey);

private:
	Ptz();
	~Ptz() override;
	void send(const QString &key, const QByteArray &visca);
	void flush(const QString &key, PtzCamera &c);
	void closeSock(PtzCamera &c);
	bool openSock(PtzCamera &c);

	QHash<QString, PtzCamera> m_cams;
	QTimer m_pump;
	QString m_lastPreview;
};

#define PTZ Ptz::instance()
