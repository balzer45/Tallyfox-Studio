/*
 * Tallyfox Studio - remote control API
 *
 *  HTTP  (default port 8088):
 *    GET /api/?Function=Cut&Input=2       run a function
 *    GET /api                             XML state document
 *    GET /tallyupdate/?key=<inputKey>     tally colour for an input
 *    GET /                                built-in web controller
 *  TCP   (default port 8099), line based:
 *    FUNCTION <Name> [Input=1&Value=..]   -> FUNCTION OK Completed
 *    XML                                  -> XML <len>\r\n<xml>
 *    TALLY                                -> TALLY OK 0120...
 *    SUBSCRIBE TALLY | SUBSCRIBE ACTS     push updates
 *    UNSUBSCRIBE TALLY | UNSUBSCRIBE ACTS
 *    VERSION / QUIT
 *
 * Both protocols follow the widely supported vMix API conventions so
 * Bitfocus Companion, Stream Deck plugins, tally lights etc. can drive
 * Tallyfox without changes.
 *
 * Sockets are serviced on a background thread; every command is executed
 * on the Qt main thread.
 */
#pragma once

#include <QObject>
#include <QString>
#include <atomic>
#include <thread>
#include <mutex>
#include <vector>
#include <string>
#include <obs.hpp>
#include <QStringList>
#include <QMap>
#include <QTimer>
#include <functional>

class ApiServer : public QObject {
	Q_OBJECT
public:
	static ApiServer *instance();
	static void destroyInstance();

	struct Settings {
		bool httpEnabled = true;
		int httpPort = 8088;
		bool tcpEnabled = true;
		int tcpPort = 8099;
		bool localhostOnly = false;
		bool allowLocalOnlyFunctions = false; /* e.g. RunCommand over the network */
	};

	Settings settings() const { return m_settings; }
	void setSettings(const Settings &s);
	void start();
	void stop();
	bool httpRunning() const { return m_httpFd >= 0; }
	bool tcpRunning() const { return m_tcpFd >= 0; }
	QString lastError() const { return m_lastError; }

	/* state builders, also used by the web controller */
	static QString stateXml();
	static QString tallyString();

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);

signals:
	void statusChanged();

private:
	enum class Kind { Http, Tcp };
	struct Client {
		intptr_t fd;
		Kind kind;
		std::string buffer;
		bool tally = false;
		bool acts = false;
		bool closeAfterWrite = false;
	};

	ApiServer();
	~ApiServer() override;
	void loop();
	std::string handleHttp(const std::string &request);
	std::string handleTcpLine(Client &client, const std::string &line, bool &quit);
	void onTally();
	void pushTally();
	void pushAct(const QString &act);
	static QMap<QString, QString> actsSnapshot();
	std::string runOnMain(const std::function<std::string()> &fn);
	static intptr_t openListener(int port, bool localhostOnly, QString &err);

	Settings m_settings;
	std::atomic<bool> m_running{false};
	std::thread m_thread;
	intptr_t m_httpFd = -1;
	intptr_t m_tcpFd = -1;
	QString m_lastError;

	std::vector<Client> m_clients; /* network thread only */
	std::mutex m_pushMutex;
	struct Push {
		std::string text;
		bool tally; /* true: TALLY subscribers, false: ACTS subscribers */
	};
	std::vector<Push> m_pushes;
	QString m_lastTally;
	QString m_lastProgram, m_lastPreview;
	QStringList m_lastOverlays;
	QMap<QString, QString> m_lastActs; /* "InputVolume 3" -> "0.85" */
	QTimer m_stateTimer; /* polls for state that has no signal (volumes, outputs...) */
};

#define API_SERVER (ApiServer::instance())
