/*
 * Tallyfox Studio - automatic updates.
 *
 * Every release on GitHub carries an update.json (version, and the SHA-256 and size of each
 * file). Tallyfox reads the latest one (at startup, then every few hours), downloads the file
 * for this system with the system's own curl, checks its SHA-256, and unpacks it next to its
 * settings. The update is installed when OBS closes, so a running show is never touched, and
 * is in use the next time OBS starts. "Restart OBS Now" closes OBS, installs and starts it
 * again.
 *
 * How it installs depends on how Tallyfox was installed:
 *   Windows (plugins folder)     replaces the plugin's files (asks for admin rights only
 *                                if the folder isn't writable)
 *   macOS (.plugin bundle)       swaps the bundle in ~/Library/Application Support/...
 *   Ubuntu / Debian (.deb)       runs "pkexec dpkg -i" (asks for your password)
 *   Arch / CachyOS (pacman)      runs "pkexec pacman -U" (asks for your password)
 *   Arch, per-user install       replaces the files in ~/.config/obs-studio/plugins
 * Anything else (Flatpak, self-built) is told about new versions and gets the download page.
 */
#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

class QProcess;
class QTimer;

class UpdateManager : public QObject {
	Q_OBJECT
public:
	enum class State {
		Idle,        /* nothing checked yet */
		Checking,
		UpToDate,
		Available,   /* newer version found, not downloaded (auto-install off, or manual) */
		Downloading,
		Ready,       /* downloaded and verified: installs when OBS closes */
		Failed,
	};
	enum class Kind { Unsupported, WindowsFolder, MacBundle, LinuxUserFolder, LinuxDeb, LinuxPacman };

	static UpdateManager *instance();

	void startup();                 /* OBS finished loading */
	void checkNow(bool userAsked);
	void download();                /* Available -> Downloading -> Ready */
	void skipThisVersion();
	void dontInstall();             /* Ready -> discard the download */
	bool restartNow(QString *whyNot); /* close OBS, install, start OBS again */
	void onObsExit();               /* installs a Ready update */

	State state() const { return m_state; }
	Kind kind() const { return m_kind; }
	bool canInstall() const { return m_kind != Kind::Unsupported; }
	QString kindText() const;       /* how updates are installed here */
	QString currentVersion() const;
	QString latestVersion() const { return m_latest; }
	QString pageUrl() const { return m_page; }
	QString releaseNotes() const { return m_notes; } /* the new version's patch notes (Markdown) */
	QString message() const { return m_message; }
	int progress() const { return m_progress; } /* 0-100 while downloading */

	/* "1.2.3" > "1.2.3-beta2" > "1.2.2" */
	static int compareVersions(const QString &a, const QString &b);

signals:
	void changed();

private:
	explicit UpdateManager(QObject *parent = nullptr);
	void setState(State s, const QString &message = QString());
	void detectKind();
	QString assetSuffix() const;
	QString stagingRoot() const;
	QString stagingDir(const QString &version) const;
	void cleanupAfterInstall();
	void loadStaged();
	void gotManifest(const QByteArray &json, bool userAsked);
	void downloaded(const QString &file);
	void unpacked(const QString &dir);
	void writeReady(const QString &payload);
	bool install(bool restart);
	bool installFiles(const QString &payload, QString &err);
	bool installMacBundle(const QString &payload, QString &err);
	void relaunchWhenClosed(const QString &waitForFile = QString());
	QString findPluginRoot(const QString &payload) const;
	void moveToCurrentLayout(); /* OBS 33+: copy a legacy-folder install to the new folder */
	QString curlPath() const;
	QStringList curlArgs() const;
	QString manifestUrl() const;
	bool trustedUrl(const QString &url) const;

	State m_state = State::Idle;
	Kind m_kind = Kind::Unsupported;
	QString m_kindWhy;
	QString m_latest, m_page, m_message, m_notes;
	QString m_assetUrl, m_assetSha256, m_assetName;
	qint64 m_assetSize = 0;
	int m_progress = 0;
	QString m_readyFile;    /* downloaded file (deb / pacman package) */
	QString m_readyPayload; /* unpacked plugin (Windows / macOS / per-user Linux) */
	bool m_restartRequested = false;
	bool m_userAsked = false;
	QPointer<QProcess> m_proc;
	QTimer *m_periodic = nullptr;
	QTimer *m_progressTimer = nullptr;
	QString m_downloadPath;
};

#define UPDATER UpdateManager::instance()
