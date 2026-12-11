/*
 * Tallyfox Studio - tally and under-monitor display (TSL UMD 3.1 / 5.0) output
 */
#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <QByteArray>
#include <memory>
#include <vector>
#include <obs.h>

struct TslDestination {
	QString id;
	bool enabled = true;
	QString protocol = "5.0-udp"; /* 3.1-udp, 5.0-udp, 5.0-tcp */
	QString host = "127.0.0.1";
	int port = 8900;
	int firstAddress = 1;         /* address / index of input 1 */
	int screen = 0;               /* TSL 5.0 screen */

	/* runtime */
	intptr_t sock = -1;
	bool connected = false, connecting = false;
	QByteArray addr;              /* resolved sockaddr */
	QString resolvedFor;          /* host:port the address belongs to */
	qint64 retryAt = 0;
	QString status;
};

class TslOutput : public QObject {
	Q_OBJECT
public:
	static TslOutput *instance();
	static void destroyInstance();

	int count() const { return (int)m_dests.size(); }
	TslDestination *at(int i) { return i >= 0 && i < count() ? m_dests[(size_t)i].get() : nullptr; }
	TslDestination *add();
	void remove(const QString &id);
	void changed(TslDestination *d); /* settings edited */

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);
	void clear();

	/* packets for the current tally (exposed for tests) */
	static QByteArray packet31(int address, bool program, bool preview, const QString &text);
	static QByteArray packet50(int screen, const std::vector<std::tuple<int, int, QString>> &displays);
	static QByteArray wrapTcp(const QByteArray &packet);

signals:
	void statusChanged();

private:
	TslOutput();
	~TslOutput() override;
	void scheduleSend();
	void sendAll();
	void send(TslDestination *d, const std::vector<QByteArray> &packets);
	void closeSock(TslDestination *d);
	bool resolve(TslDestination *d, bool tcp);

	std::vector<std::unique_ptr<TslDestination>> m_dests;
	QTimer m_keepAlive;
	bool m_pending = false;
};

#define TSL TslOutput::instance()
