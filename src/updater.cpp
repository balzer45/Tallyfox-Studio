#include "updater.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/platform.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <QUrl>

#include "plugin-support.h"
#include "settings.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

constexpr const char *kRepo = "balzer45/Tallyfox-Studio";
constexpr int kFirstCheckDelayMs = 20 * 1000;
constexpr int kCheckEveryMs = 6 * 60 * 60 * 1000;
const QString kPluginDirName = QStringLiteral("tallyfox-studio");

QString moduleBinaryPath()
{
	const char *p = obs_get_module_binary_path(obs_current_module());
	return p ? QDir::cleanPath(QString::fromUtf8(p)) : QString();
}

QString moduleDataPath()
{
	const char *p = obs_get_module_data_path(obs_current_module());
	return p ? QDir::cleanPath(QString::fromUtf8(p)) : QString();
}

/* OBS 33 moved third-party plugins:
 *   Windows  ...\plugins\<name>\<name>.dll               (was ...\plugins\<name>\bin\64bit\<name>.dll)
 *   Linux    ~/.local/share/obs-studio/plugins/<name>/<name>.so
 *                                                  (was ~/.config/obs-studio/plugins/<name>/bin/64bit/)
 * OBS 33 loads the new place first and skips a copy in the old one; OBS 31 and 32 only know the
 * old one. Releases ship both, and the updater keeps both up to date. */
bool obsUsesNewPluginLayout()
{
	return (obs_get_version() >> 24) >= 33;
}

/* Windows: the plugin's own folder, plugins\<name>, whichever layout OBS loaded it from */
QString windowsPluginRoot()
{
	QString dir = QFileInfo(moduleBinaryPath()).absolutePath();
	if (dir.endsWith("/bin/64bit"))
		dir = QDir::cleanPath(dir + "/../..");
	return dir;
}

QString linuxNewUserRoot()
{
	QString base = qEnvironmentVariable("XDG_DATA_HOME");
	if (base.isEmpty())
		base = QDir::homePath() + "/.local/share";
	return QDir::cleanPath(base + "/obs-studio/plugins/" + kPluginDirName);
}

QString linuxOldUserRoot()
{
	QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
	if (base.isEmpty())
		base = QDir::homePath() + "/.config";
	return QDir::cleanPath(base + "/obs-studio/plugins/" + kPluginDirName);
}

/* single-quoted for PowerShell or sh */
QString psQuote(const QString &s)
{
	QString r = s;
	r.replace("'", "''");
	return "'" + r + "'";
}
QString shQuote(const QString &s)
{
	QString r = s;
	r.replace("'", "'\\''");
	return "'" + r + "'";
}

bool dirWritable(const QString &dir)
{
	QFile probe(QDir(dir).filePath(".tallyfox-write-test"));
	if (!probe.open(QIODevice::WriteOnly))
		return false;
	probe.close();
	probe.remove();
	return true;
}

/* copies every file below src into dst, replacing what is there */
bool copyTree(const QString &src, const QString &dst, QString &err)
{
	QDirIterator it(src, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
	while (it.hasNext()) {
		const QString from = it.next();
		const QString to = QDir(dst).filePath(QDir(src).relativeFilePath(from));
		QDir().mkpath(QFileInfo(to).absolutePath());
		const QString tmp = to + ".new";
		QFile::remove(tmp);
		if (!QFile::copy(from, tmp)) {
			err = QStringLiteral("Couldn't write %1").arg(QDir::toNativeSeparators(tmp));
			return false;
		}
#ifdef _WIN32
		/* a file in use can't be replaced but can be renamed out of the way */
		if (QFileInfo::exists(to)) {
			QFile::remove(to + ".old");
			if (!QFile::remove(to) && !QFile::rename(to, to + ".old")) {
				QFile::remove(tmp);
				err = QStringLiteral("Couldn't replace %1").arg(QDir::toNativeSeparators(to));
				return false;
			}
		}
		if (!QFile::rename(tmp, to)) {
#else
		/* rename over the old file: a running OBS keeps the old one open until it exits */
		if (::rename(QFile::encodeName(tmp).constData(), QFile::encodeName(to).constData()) != 0) {
#endif
			err = QStringLiteral("Couldn't replace %1").arg(QDir::toNativeSeparators(to));
			return false;
		}
	}
	return true;
}

QString appBundlePath()
{
	/* .../OBS.app/Contents/MacOS/OBS */
	QDir d(QFileInfo(QCoreApplication::applicationFilePath()).absolutePath());
	d.cdUp();
	d.cdUp();
	return d.absolutePath();
}

} // namespace

UpdateManager *UpdateManager::instance()
{
	static UpdateManager *m = new UpdateManager(qApp);
	return m;
}

UpdateManager::UpdateManager(QObject *parent) : QObject(parent)
{
	detectKind();
}

QString UpdateManager::currentVersion() const
{
	return QString::fromUtf8(PLUGIN_VERSION);
}

int UpdateManager::compareVersions(const QString &a, const QString &b)
{
	auto split = [](const QString &v, QList<int> &nums, QString &pre) {
		QString core = v.trimmed();
		if (core.startsWith('v') || core.startsWith('V'))
			core = core.mid(1);
		const qsizetype dash = core.indexOf('-');
		pre = dash >= 0 ? core.mid(dash + 1).toLower() : QString();
		if (dash >= 0)
			core = core.left(dash);
		for (const QString &p : core.split('.'))
			nums << p.toInt();
		while (nums.size() < 3)
			nums << 0;
	};
	QList<int> na, nb;
	QString pa, pb;
	split(a, na, pa);
	split(b, nb, pb);
	for (int i = 0; i < qMax(na.size(), nb.size()); i++) {
		const int x = i < na.size() ? na[i] : 0, y = i < nb.size() ? nb[i] : 0;
		if (x != y)
			return x < y ? -1 : 1;
	}
	if (pa == pb)
		return 0;
	if (pa.isEmpty())
		return 1; /* a release beats its betas */
	if (pb.isEmpty())
		return -1;
	/* beta < rc, then by number */
	auto rank = [](const QString &p, int &n) {
		int r = p.startsWith("rc") ? 2 : p.startsWith("beta") ? 1 : 0;
		QString digits;
		for (QChar c : p)
			if (c.isDigit())
				digits += c;
		n = digits.toInt();
		return r;
	};
	int xa = 0, xb = 0;
	const int ra = rank(pa, xa), rb = rank(pb, xb);
	if (ra != rb)
		return ra < rb ? -1 : 1;
	return xa == xb ? 0 : (xa < xb ? -1 : 1);
}

void UpdateManager::detectKind()
{
	const QString bin = moduleBinaryPath();
	m_kind = Kind::Unsupported;
#if defined(_WIN32)
	if (!bin.isEmpty())
		m_kind = Kind::WindowsFolder;
#elif defined(__APPLE__)
	if (bin.contains(".plugin/Contents/MacOS/"))
		m_kind = Kind::MacBundle;
	else
		m_kindWhy = "Tallyfox isn't installed as a .plugin bundle here.";
#else
	if (qEnvironmentVariableIsSet("FLATPAK_ID") || bin.startsWith("/app/")) {
		m_kindWhy = "OBS runs as a Flatpak here.";
	} else if (bin.startsWith(QDir::homePath() + "/")) {
		if (!bin.startsWith(linuxNewUserRoot() + "/") && !bin.startsWith(linuxOldUserRoot() + "/"))
			m_kindWhy = "Tallyfox is loaded from a folder in your home that OBS doesn't install to "
				    "(it may be self-built).";
		else if (QFileInfo::exists("/etc/arch-release"))
			m_kind = Kind::LinuxUserFolder;
		else
			m_kindWhy = "Tallyfox is installed in your home folder on a system without a matching "
				    "download (it may be self-built).";
	} else if (bin.startsWith("/usr/lib/x86_64-linux-gnu/") && QFileInfo::exists("/usr/bin/dpkg")) {
		m_kind = Kind::LinuxDeb;
	} else if (bin.startsWith("/usr/lib/") && QFileInfo::exists("/usr/bin/pacman")) {
		m_kind = Kind::LinuxPacman;
	} else {
		m_kindWhy = "Tallyfox is installed somewhere the updater doesn't know.";
	}
	if ((m_kind == Kind::LinuxDeb || m_kind == Kind::LinuxPacman) && !QFileInfo::exists("/usr/bin/pkexec")) {
		m_kind = Kind::Unsupported;
		m_kindWhy = "Installing the system package needs pkexec (polkit), which isn't installed.";
	}
#endif
	if (m_kind == Kind::Unsupported && m_kindWhy.isEmpty())
		m_kindWhy = "This kind of installation can't be updated automatically.";
}

QString UpdateManager::kindText() const
{
	switch (m_kind) {
	case Kind::WindowsFolder:
		return "Installs by replacing the plugin's files when OBS closes (Windows asks for permission "
		       "only if its folder needs it).";
	case Kind::MacBundle:
		return "Installs by replacing tallyfox-studio.plugin when OBS closes.";
	case Kind::LinuxDeb:
		return "Installs the new .deb when OBS closes (asks for your password).";
	case Kind::LinuxPacman:
		return "Installs the new package with pacman when OBS closes (asks for your password).";
	case Kind::LinuxUserFolder:
		return "Installs by replacing the files in ~/.local/share/obs-studio/plugins (OBS 33 and newer) "
		       "and ~/.config/obs-studio/plugins (OBS 31 and 32) when OBS closes.";
	case Kind::Unsupported:
		break;
	}
	return m_kindWhy + " New versions are shown, with a link to the download page.";
}

QString UpdateManager::assetSuffix() const
{
	switch (m_kind) {
	case Kind::WindowsFolder:
		return "-windows-x64.zip";
	case Kind::MacBundle:
		return "-macos-universal.zip";
	case Kind::LinuxUserFolder:
		return "-arch-x86_64.tar.xz";
	case Kind::LinuxDeb:
		return "-x86_64-linux-gnu.deb";
	case Kind::LinuxPacman:
		return "-x86_64.pkg.tar.zst";
	case Kind::Unsupported:
		break;
	}
	return QString();
}

QString UpdateManager::manifestUrl() const
{
	const QString over = qEnvironmentVariable("TALLYFOX_UPDATE_URL");
	if (!over.isEmpty())
		return over;
	return QStringLiteral("https://github.com/%1/releases/latest/download/update.json").arg(kRepo);
}

bool UpdateManager::trustedUrl(const QString &url) const
{
	if (qEnvironmentVariableIsSet("TALLYFOX_UPDATE_URL"))
		return true; /* testing against a local server */
	return url.startsWith(QStringLiteral("https://github.com/%1/releases/download/").arg(kRepo));
}

QString UpdateManager::curlPath() const
{
#ifdef _WIN32
	const QString root = qEnvironmentVariable("SystemRoot", "C:\\Windows");
	return QDir(root).filePath("System32/curl.exe");
#elif defined(__APPLE__)
	return "/usr/bin/curl";
#else
	for (const char *p : {"/usr/bin/curl", "/bin/curl", "/usr/local/bin/curl"})
		if (QFileInfo::exists(p))
			return p;
	return "curl";
#endif
}

QStringList UpdateManager::curlArgs() const
{
	QStringList a{"--location", "--fail", "--silent", "--show-error", "--connect-timeout", "20",
		      "--retry", "2", "--user-agent", QStringLiteral("Tallyfox-Studio/%1").arg(currentVersion())};
	if (!qEnvironmentVariableIsSet("TALLYFOX_UPDATE_URL"))
		a << "--proto" << "=https" << "--proto-redir" << "=https";
	return a;
}

QString UpdateManager::stagingRoot() const
{
	char *p = obs_module_config_path("updates");
	const QString r = QString::fromUtf8(p ? p : "");
	bfree(p);
	return QDir::cleanPath(r);
}

QString UpdateManager::stagingDir(const QString &version) const
{
	return QDir(stagingRoot()).filePath(version);
}

void UpdateManager::setState(State s, const QString &message)
{
	m_state = s;
	m_message = message;
	emit changed();
}

/* ------------------------------------------------------------------ startup */

void UpdateManager::cleanupAfterInstall()
{
	/* leftovers of the previous install: renamed files that were in use */
	const QString bin = moduleBinaryPath();
	if (m_kind == Kind::WindowsFolder || m_kind == Kind::LinuxUserFolder) {
		QDirIterator it(QFileInfo(bin).absolutePath(), {"*.old", "*.new"}, QDir::Files);
		while (it.hasNext())
			QFile::remove(it.next());
		const QString data = moduleDataPath();
		if (!data.isEmpty()) {
			QDirIterator dit(data, {"*.old", "*.new"}, QDir::Files, QDirIterator::Subdirectories);
			while (dit.hasNext())
				QFile::remove(dit.next());
		}
	} else if (m_kind == Kind::MacBundle) {
		QDir bundle(QFileInfo(bin).absolutePath());
		bundle.cdUp();
		bundle.cdUp();
		QDir(bundle.absolutePath() + ".old").removeRecursively();
	}
	/* staged updates that are now installed (or older) */
	QDir root(stagingRoot());
	for (const QString &v : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
		if (compareVersions(v, currentVersion()) <= 0) {
			QDir(root.filePath(v)).removeRecursively();
			obs_log(LOG_INFO, "Update %s is installed; removed its download", v.toUtf8().constData());
		}
}

void UpdateManager::loadStaged()
{
	QDir root(stagingRoot());
	QString best;
	for (const QString &v : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
		if (QFileInfo::exists(QDir(root.filePath(v)).filePath("ready.json")) &&
		    (best.isEmpty() || compareVersions(v, best) > 0))
			best = v;
	if (best.isEmpty())
		return;
	QFile f(QDir(root.filePath(best)).filePath("ready.json"));
	if (!f.open(QIODevice::ReadOnly))
		return;
	const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
	m_latest = o.value("version").toString();
	m_page = o.value("page").toString();
	m_notes = o.value("notes").toString();
	m_readyFile = o.value("file").toString();
	m_readyPayload = o.value("payload").toString();
	const bool ok = (!m_readyFile.isEmpty() && QFileInfo::exists(m_readyFile)) ||
			(!m_readyPayload.isEmpty() && QFileInfo::exists(m_readyPayload));
	if (!ok || o.value("kind").toInt() != (int)m_kind) {
		QDir(root.filePath(best)).removeRecursively();
		return;
	}
	obs_log(LOG_INFO, "Update %s is downloaded and installs when OBS closes", m_latest.toUtf8().constData());
	setState(State::Ready);
}

void UpdateManager::startup()
{
	static bool started = false;
	if (started)
		return;
	started = true;
	moveToCurrentLayout();
	cleanupAfterInstall();
	loadStaged();
	obs_log(LOG_INFO, "Updates: %s", kindText().toUtf8().constData());
	m_periodic = new QTimer(this);
	m_periodic->setInterval(kCheckEveryMs);
	connect(m_periodic, &QTimer::timeout, this, [this]() {
		if (OpenMixSettings::get().updateCheck)
			checkNow(false);
	});
	m_periodic->start();
	QTimer::singleShot(kFirstCheckDelayMs, this, [this]() {
		if (OpenMixSettings::get().updateCheck)
			checkNow(false);
	});
}

/* ------------------------------------------------------------------ check */

void UpdateManager::checkNow(bool userAsked)
{
	if (m_state == State::Checking || m_state == State::Downloading)
		return;
	if (m_state == State::Ready && !userAsked)
		return; /* already have the newest we found; it installs on close */
	m_userAsked = userAsked;
	const State before = m_state;
	setState(State::Checking);
	auto *p = new QProcess(this);
	m_proc = p;
	QStringList args = curlArgs();
	args << "--max-time" << "60" << manifestUrl();
	connect(p, &QProcess::finished, this, [this, p, userAsked, before](int code, QProcess::ExitStatus st) {
		p->deleteLater();
		if (st != QProcess::NormalExit || code != 0) {
			const QString err = QString::fromUtf8(p->readAllStandardError()).trimmed();
			obs_log(LOG_WARNING, "Update check failed: %s", err.toUtf8().constData());
			if (before == State::Ready)
				setState(State::Ready);
			else
				setState(State::Failed, err.contains("404") || err.contains("22")
								 ? QStringLiteral("No release with update information was found yet.")
								 : QStringLiteral("Couldn't reach GitHub: %1").arg(err));
			return;
		}
		gotManifest(p->readAllStandardOutput(), userAsked);
	});
	connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
		if (e != QProcess::FailedToStart)
			return;
		p->deleteLater();
		setState(State::Failed, QStringLiteral("Couldn't run %1 to check for updates.").arg(curlPath()));
	});
	p->start(curlPath(), args);
}

void UpdateManager::gotManifest(const QByteArray &json, bool userAsked)
{
	const QJsonObject o = QJsonDocument::fromJson(json).object();
	const QString version = o.value("version").toString();
	if (version.isEmpty()) {
		setState(State::Failed, "The update information couldn't be read.");
		return;
	}
	m_page = o.value("page").toString();
	if (!(m_state == State::Ready && m_latest == version))
		m_notes = o.value("notes").toString();
	if (compareVersions(version, currentVersion()) <= 0) {
		m_latest = version;
		obs_log(LOG_INFO, "Update check: %s is the newest version", currentVersion().toUtf8().constData());
		setState(State::UpToDate);
		return;
	}
	if (m_state == State::Ready && m_latest == version) {
		setState(State::Ready);
		return;
	}
	m_latest = version;
	obs_log(LOG_INFO, "Update check: version %s is available (this is %s)", version.toUtf8().constData(),
		currentVersion().toUtf8().constData());

	m_assetUrl.clear();
	m_assetSha256.clear();
	m_assetSize = 0;
	const QString suffix = assetSuffix();
	const QJsonObject assets = o.value("assets").toObject();
	for (auto it = assets.begin(); it != assets.end() && !suffix.isEmpty(); ++it) {
		if (!it.key().endsWith(suffix))
			continue;
		const QJsonObject a = it.value().toObject();
		m_assetName = it.key();
		m_assetUrl = a.value("url").toString();
		m_assetSha256 = a.value("sha256").toString().toLower();
		m_assetSize = (qint64)a.value("size").toDouble();
	}
	if (m_assetUrl.isEmpty() || m_assetSha256.size() != 64 || !trustedUrl(m_assetUrl)) {
		if (canInstall())
			obs_log(LOG_WARNING, "Update %s has no '%s' file to install", version.toUtf8().constData(),
				suffix.toUtf8().constData());
		setState(State::Available);
		return;
	}
	const auto &st = OpenMixSettings::get();
	if (!userAsked && st.updateSkipVersion == version) {
		setState(State::UpToDate, QStringLiteral("Version %1 is skipped.").arg(version));
		return;
	}
	if (canInstall() && st.updateAutoInstall && !userAsked)
		download();
	else
		setState(State::Available);
}

/* ------------------------------------------------------------------ download */

void UpdateManager::download()
{
	if (!canInstall() || m_assetUrl.isEmpty() || m_state == State::Downloading)
		return;
	const QString dir = stagingDir(m_latest);
	QDir(dir).removeRecursively();
	QDir().mkpath(dir);
	m_downloadPath = QDir(dir).filePath(m_assetName);
	m_progress = 0;
	setState(State::Downloading);
	obs_log(LOG_INFO, "Downloading update %s (%s)", m_latest.toUtf8().constData(), m_assetUrl.toUtf8().constData());

	auto *p = new QProcess(this);
	m_proc = p;
	QStringList args = curlArgs();
	args << "--max-time" << "900" << "--output" << m_downloadPath << m_assetUrl;
	if (!m_progressTimer) {
		m_progressTimer = new QTimer(this);
		m_progressTimer->setInterval(300);
		connect(m_progressTimer, &QTimer::timeout, this, [this]() {
			if (m_assetSize <= 0)
				return;
			const int pc = int(qBound(qint64(0), QFileInfo(m_downloadPath).size() * 100 / m_assetSize, qint64(99)));
			if (pc != m_progress) {
				m_progress = pc;
				emit changed();
			}
		});
	}
	m_progressTimer->start();
	connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus st) {
		p->deleteLater();
		m_progressTimer->stop();
		if (st != QProcess::NormalExit || code != 0) {
			const QString err = QString::fromUtf8(p->readAllStandardError()).trimmed();
			obs_log(LOG_WARNING, "Update download failed: %s", err.toUtf8().constData());
			setState(State::Failed, QStringLiteral("The download failed: %1").arg(err));
			return;
		}
		downloaded(m_downloadPath);
	});
	p->start(curlPath(), args);
}

void UpdateManager::downloaded(const QString &file)
{
	QFile f(file);
	QCryptographicHash hash(QCryptographicHash::Sha256);
	if (!f.open(QIODevice::ReadOnly) || !hash.addData(&f)) {
		setState(State::Failed, "The downloaded update couldn't be read.");
		return;
	}
	f.close();
	const QString got = QString::fromLatin1(hash.result().toHex());
	if (got != m_assetSha256 || (m_assetSize > 0 && QFileInfo(file).size() != m_assetSize)) {
		obs_log(LOG_WARNING, "Update %s: checksum mismatch (got %s, expected %s); discarded",
			m_latest.toUtf8().constData(), got.toUtf8().constData(), m_assetSha256.toUtf8().constData());
		QDir(stagingDir(m_latest)).removeRecursively();
		setState(State::Failed, "The downloaded update was damaged (its checksum didn't match), so it was "
					"deleted. It's downloaded again at the next check.");
		return;
	}
	m_progress = 100;

	if (m_kind == Kind::LinuxDeb || m_kind == Kind::LinuxPacman) {
		m_readyFile = file;
		m_readyPayload.clear();
		writeReady(QString());
		return;
	}
	/* unpack with the system's own tools */
	const QString out = QDir(stagingDir(m_latest)).filePath("payload");
	QDir(out).removeRecursively();
	QDir().mkpath(out);
	QString program;
	QStringList args;
#if defined(_WIN32)
	program = QDir(qEnvironmentVariable("SystemRoot", "C:\\Windows")).filePath("System32/tar.exe");
	args << "-xf" << QDir::toNativeSeparators(file) << "-C" << QDir::toNativeSeparators(out);
#elif defined(__APPLE__)
	program = "/usr/bin/ditto";
	args << "-x" << "-k" << file << out;
#else
	program = "tar";
	args << "-xJf" << file << "-C" << out;
#endif
	auto *p = new QProcess(this);
	m_proc = p;
	connect(p, &QProcess::finished, this, [this, p, out, program](int code, QProcess::ExitStatus st) {
		p->deleteLater();
		if (st != QProcess::NormalExit || code != 0) {
			const QString err = QString::fromUtf8(p->readAllStandardError()).trimmed();
			obs_log(LOG_WARNING, "Unpacking the update failed (%s): %s", program.toUtf8().constData(),
				err.toUtf8().constData());
			setState(State::Failed, QStringLiteral("Unpacking the update failed: %1").arg(err));
			return;
		}
		unpacked(out);
	});
	connect(p, &QProcess::errorOccurred, this, [this, p, program](QProcess::ProcessError e) {
		if (e != QProcess::FailedToStart)
			return;
		p->deleteLater();
		setState(State::Failed, QStringLiteral("Couldn't run %1 to unpack the update.").arg(program));
	});
	p->start(program, args);
}

QString UpdateManager::findPluginRoot(const QString &payload) const
{
	if (m_kind == Kind::MacBundle) {
		QDirIterator it(payload, {"tallyfox-studio.plugin"}, QDir::Dirs, QDirIterator::Subdirectories);
		while (it.hasNext()) {
			const QString d = it.next();
			if (QFileInfo::exists(d + "/Contents/MacOS/tallyfox-studio"))
				return d;
		}
		return QString();
	}
	/* .../tallyfox-studio/<binary> (OBS 33+) and/or .../tallyfox-studio/bin/64bit/<binary> */
	const QString binary = QFileInfo(moduleBinaryPath()).fileName();
	QDirIterator it(payload, {kPluginDirName}, QDir::Dirs, QDirIterator::Subdirectories);
	while (it.hasNext()) {
		const QString d = it.next();
		if (QFileInfo::exists(d + "/" + binary) || QFileInfo::exists(d + "/bin/64bit/" + binary))
			return d;
	}
	return QString();
}

void UpdateManager::moveToCurrentLayout()
{
	if (!obsUsesNewPluginLayout())
		return;
	const QString bin = moduleBinaryPath();
	const QString binary = QFileInfo(bin).fileName();
	if (!QFileInfo(bin).absolutePath().endsWith("/bin/64bit"))
		return; /* already the current layout (or a package / bundle) */
	QString err;
	if (m_kind == Kind::WindowsFolder) {
		const QString root = windowsPluginRoot();
		const QString target = root + "/" + binary;
		if (QFileInfo::exists(target))
			return;
		/* the data folder (root\data) is the same in both layouts */
		const QString tmp = target + ".new";
		QFile::remove(tmp);
		if (QFile::copy(bin, tmp) && QFile::rename(tmp, target))
			obs_log(LOG_INFO, "Copied the plugin to %s, where OBS 33 and newer look for it (used from the "
					  "next start of OBS)",
				QDir::toNativeSeparators(target).toUtf8().constData());
		else
			obs_log(LOG_WARNING, "Couldn't copy the plugin to %s (OBS 33's plugin folder); it keeps "
					     "loading from the legacy folder",
				QDir::toNativeSeparators(target).toUtf8().constData());
	} else if (m_kind == Kind::LinuxUserFolder) {
		const QString root = linuxNewUserRoot();
		if (QFileInfo::exists(root + "/" + binary) || !bin.startsWith(linuxOldUserRoot() + "/"))
			return;
		const QString stage = QDir::cleanPath(root + "/../." + kPluginDirName + ".moving");
		QDir(stage).removeRecursively();
		QDir().mkpath(stage);
		bool ok = QFile::copy(bin, stage + "/" + binary);
		const QString data = moduleDataPath();
		if (ok && QFileInfo(data).isDir())
			ok = copyTree(data, stage + "/data", err);
		if (ok)
			ok = copyTree(stage, root, err);
		QDir(stage).removeRecursively();
		if (ok)
			obs_log(LOG_INFO, "Copied the plugin to %s, where OBS 33 and newer look for it (used from the "
					  "next start of OBS)",
				root.toUtf8().constData());
		else
			obs_log(LOG_WARNING, "Couldn't copy the plugin to %s (OBS 33's plugin folder): %s",
				root.toUtf8().constData(), err.toUtf8().constData());
	}
}

void UpdateManager::unpacked(const QString &dir)
{
	const QString root = findPluginRoot(dir);
	if (root.isEmpty()) {
		setState(State::Failed, "The update doesn't contain the plugin for this system.");
		return;
	}
	m_readyPayload = root;
	m_readyFile.clear();
	writeReady(root);
}

void UpdateManager::writeReady(const QString &payload)
{
	QJsonObject o;
	o["version"] = m_latest;
	o["page"] = m_page;
	o["notes"] = m_notes;
	o["kind"] = (int)m_kind;
	o["file"] = m_readyFile;
	o["payload"] = payload;
	QFile f(QDir(stagingDir(m_latest)).filePath("ready.json"));
	if (f.open(QIODevice::WriteOnly))
		f.write(QJsonDocument(o).toJson());
	obs_log(LOG_INFO, "Update %s is downloaded and verified; it installs when OBS closes",
		m_latest.toUtf8().constData());
	setState(State::Ready);
}

void UpdateManager::skipThisVersion()
{
	OpenMixSettings::get().updateSkipVersion = m_latest;
	OpenMixSettings::get().save();
	if (m_state == State::Ready)
		dontInstall();
	else
		setState(State::UpToDate, QStringLiteral("Version %1 is skipped.").arg(m_latest));
}

void UpdateManager::dontInstall()
{
	if (!m_latest.isEmpty())
		QDir(stagingDir(m_latest)).removeRecursively();
	m_readyFile.clear();
	m_readyPayload.clear();
	obs_log(LOG_INFO, "Update %s won't be installed", m_latest.toUtf8().constData());
	setState(State::Available);
}

/* ------------------------------------------------------------------ install */

bool UpdateManager::restartNow(QString *whyNot)
{
	if (m_state != State::Ready) {
		if (whyNot)
			*whyNot = "No update is downloaded yet.";
		return false;
	}
	if (obs_frontend_streaming_active() || obs_frontend_recording_active() ||
	    obs_frontend_virtualcam_active()) {
		if (whyNot)
			*whyNot = "OBS is streaming, recording or running the virtual camera. Stop it first, or "
				  "let the update install when you close OBS.";
		return false;
	}
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	if (!main)
		return false;
	m_restartRequested = true;
	obs_log(LOG_INFO, "Closing OBS to install update %s", m_latest.toUtf8().constData());
	QTimer::singleShot(0, main, [main]() { main->close(); });
	/* if closing was cancelled (OBS asked and the answer was no), forget the restart */
	QTimer::singleShot(5000, this, [this]() { m_restartRequested = false; });
	return true;
}

void UpdateManager::onObsExit()
{
	if (m_proc && m_proc->state() != QProcess::NotRunning) {
		m_proc->kill();
		m_proc->waitForFinished(2000);
	}
	if (m_state != State::Ready)
		return;
	install(m_restartRequested);
}

void UpdateManager::relaunchWhenClosed(const QString &waitForFile)
{
	const qint64 pid = QCoreApplication::applicationPid();
	const QString exe = QCoreApplication::applicationFilePath();
	/* OBS's own options (--portable, --collection, ...) come along */
	const QStringList obsArgs = QCoreApplication::arguments().mid(1);
#if defined(_WIN32)
	QString cmd = QStringLiteral("Wait-Process -Id %1 -ErrorAction SilentlyContinue; ").arg(pid);
	if (!waitForFile.isEmpty())
		cmd += QStringLiteral("$t=0; while (-not (Test-Path -LiteralPath %1) -and $t -lt 600) "
				      "{ Start-Sleep -Milliseconds 500; $t++ }; ")
			       .arg(psQuote(waitForFile));
	cmd += QStringLiteral("Start-Process -FilePath %1 -WorkingDirectory %2")
		       .arg(psQuote(QDir::toNativeSeparators(exe)),
			    psQuote(QDir::toNativeSeparators(QFileInfo(exe).absolutePath())));
	if (!obsArgs.isEmpty()) {
		QStringList quoted;
		for (const QString &a : obsArgs)
			quoted << psQuote(a.contains(' ') ? "\"" + a + "\"" : a);
		cmd += " -ArgumentList " + quoted.join(',');
	}
	QProcess::startDetached("powershell.exe",
				{"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", cmd});
#elif defined(__APPLE__)
	Q_UNUSED(waitForFile);
	QString script = QStringLiteral("while kill -0 %1 2>/dev/null; do sleep 0.5; done; sleep 1; open %2")
				 .arg(pid)
				 .arg(shQuote(appBundlePath()));
	if (!obsArgs.isEmpty()) {
		script += " --args";
		for (const QString &a : obsArgs)
			script += " " + shQuote(a);
	}
	QProcess::startDetached("/bin/sh", {"-c", script});
#else
	Q_UNUSED(waitForFile);
	QString script = QStringLiteral("while kill -0 %1 2>/dev/null; do sleep 0.5; done; sleep 1; cd %2 && exec %3")
				 .arg(pid)
				 .arg(shQuote(QFileInfo(exe).absolutePath()), shQuote(exe));
	for (const QString &a : obsArgs)
		script += " " + shQuote(a);
	QProcess::startDetached("/bin/sh", {"-c", script});
#endif
}

bool UpdateManager::installFiles(const QString &payload, QString &err)
{
	if (m_kind == Kind::WindowsFolder) /* both layouts live in the one folder */
		return copyTree(payload, windowsPluginRoot(), err);

	/* Linux, per-user: both places OBS looks, as install.sh does */
	const QString binary = QFileInfo(moduleBinaryPath()).fileName();
	const QString data = payload + "/data";
	const QString newRoot = linuxNewUserRoot(), oldRoot = linuxOldUserRoot();
	const QString scratch = QFileInfo(payload).absolutePath() + "/.layout";
	QDir(scratch).removeRecursively();
	bool ok = true;
	if (QFileInfo::exists(payload + "/" + binary)) {
		QDir().mkpath(scratch + "/new");
		ok = QFile::copy(payload + "/" + binary, scratch + "/new/" + binary) &&
		     (!QFileInfo(data).isDir() || copyTree(data, scratch + "/new/data", err)) &&
		     copyTree(scratch + "/new", newRoot, err);
	}
	if (ok && QFileInfo::exists(payload + "/bin/64bit/" + binary)) {
		QDir().mkpath(scratch + "/old");
		ok = copyTree(payload + "/bin/64bit", scratch + "/old/bin/64bit", err) &&
		     (!QFileInfo(data).isDir() || copyTree(data, scratch + "/old/data", err)) &&
		     copyTree(scratch + "/old", oldRoot, err);
	}
	QDir(scratch).removeRecursively();
	if (!ok && err.isEmpty())
		err = "Couldn't copy the plugin's files";
	return ok;
}

bool UpdateManager::installMacBundle(const QString &payload, QString &err)
{
	QDir d(QFileInfo(moduleBinaryPath()).absolutePath());
	d.cdUp();
	d.cdUp();
	const QString bundle = d.absolutePath();
	const QString old = bundle + ".old";
	QDir(old).removeRecursively();
	if (!QDir().rename(bundle, old)) {
		err = QStringLiteral("Couldn't move %1 aside").arg(bundle);
		return false;
	}
	bool moved = QDir().rename(payload, bundle);
	if (!moved) {
		/* another volume: copy with ditto (keeps the code signature) */
		moved = QProcess::execute("/usr/bin/ditto", {payload, bundle}) == 0;
	}
	if (!moved) {
		QDir(bundle).removeRecursively();
		QDir().rename(old, bundle);
		err = QStringLiteral("Couldn't put the new %1 in place").arg(QFileInfo(bundle).fileName());
		return false;
	}
	QDir(old).removeRecursively();
	return true;
}

bool UpdateManager::install(bool restart)
{
	obs_log(LOG_INFO, "Installing update %s (%s)", m_latest.toUtf8().constData(), restart ? "then restarting OBS" : "on close");
	QString err;
	bool ok = false;
	switch (m_kind) {
	case Kind::WindowsFolder: {
		const QString root = windowsPluginRoot();
		const bool legacyThere = QFileInfo(root + "/bin/64bit").isDir();
		const bool dataThere = QFileInfo(root + "/data").isDir();
		if (dirWritable(root) && (!legacyThere || dirWritable(root + "/bin/64bit")) &&
		    (!dataThere || dirWritable(root + "/data"))) {
			ok = installFiles(m_readyPayload, err);
			break;
		}
#ifdef _WIN32
		/* a folder that needs admin rights: copy from an elevated PowerShell once OBS has exited */
		const QString done = QDir(stagingDir(m_latest)).filePath("installed.flag");
		const QString script = QDir(stagingDir(m_latest)).filePath("install.ps1");
		QFile::remove(done);
		QFile f(script);
		if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			QString s;
			s += QStringLiteral("Wait-Process -Id %1 -ErrorAction SilentlyContinue\r\n")
				     .arg(QCoreApplication::applicationPid());
			s += "Start-Sleep -Milliseconds 500\r\n";
			/* the whole folder: <name>.dll (OBS 33+), bin\64bit (OBS 31/32) and data */
			s += QStringLiteral("Copy-Item -Path %1 -Destination %2 -Recurse -Force\r\n")
				     .arg(psQuote(QDir::toNativeSeparators(m_readyPayload + "/*")),
					  psQuote(QDir::toNativeSeparators(root)));
			s += QStringLiteral("New-Item -ItemType File -Force -Path %1 | Out-Null\r\n")
				     .arg(psQuote(QDir::toNativeSeparators(done)));
			f.write(s.toUtf8());
			f.close();
			const std::wstring params =
				QStringLiteral("-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"%1\"")
					.arg(QDir::toNativeSeparators(script))
					.toStdWString();
			SHELLEXECUTEINFOW sei = {};
			sei.cbSize = sizeof(sei);
			sei.fMask = SEE_MASK_NOASYNC;
			sei.lpVerb = L"runas";
			sei.lpFile = L"powershell.exe";
			sei.lpParameters = params.c_str();
			sei.nShow = SW_HIDE;
			ok = ShellExecuteExW(&sei) != FALSE;
			if (!ok)
				err = "Windows didn't allow the installer to run as administrator.";
			if (ok && restart) {
				relaunchWhenClosed(done);
				restart = false;
			}
		} else {
			err = QStringLiteral("Couldn't write %1").arg(script);
		}
#endif
		break;
	}
	case Kind::LinuxUserFolder:
		ok = installFiles(m_readyPayload, err);
		break;
	case Kind::MacBundle:
		ok = installMacBundle(m_readyPayload, err);
		break;
	case Kind::LinuxDeb:
	case Kind::LinuxPacman: {
		/* pkexec asks for the password; the shell stays as its parent while OBS exits */
		const QString cmd = m_kind == Kind::LinuxDeb
					    ? QStringLiteral("pkexec /usr/bin/dpkg -i %1").arg(shQuote(m_readyFile))
					    : QStringLiteral("pkexec /usr/bin/pacman -U --noconfirm %1").arg(shQuote(m_readyFile));
		QString script = cmd;
		if (restart)
		{
			script += QStringLiteral("; while kill -0 %1 2>/dev/null; do sleep 0.5; done; sleep 1; exec %2")
					  .arg(QCoreApplication::applicationPid())
					  .arg(shQuote(QCoreApplication::applicationFilePath()));
			for (const QString &a : QCoreApplication::arguments().mid(1))
				script += " " + shQuote(a);
		}
		ok = QProcess::startDetached("/bin/sh", {"-c", script});
		restart = false;
		if (!ok)
			err = "Couldn't start pkexec.";
		break;
	}
	case Kind::Unsupported:
		err = kindText();
		break;
	}
	if (!ok) {
		obs_log(LOG_ERROR, "Installing update %s failed: %s", m_latest.toUtf8().constData(), err.toUtf8().constData());
		return false;
	}
	obs_log(LOG_INFO, "Update %s installed; it is used from the next start of OBS", m_latest.toUtf8().constData());
	if (restart)
		relaunchWhenClosed();
	return true;
}
