#include "ndi-setup.hpp"

#include <obs-module.h>

#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QStandardPaths>
#include <QWidget>
#include <obs-frontend-api.h>
#include <QTimer>
#include <QUrl>

#include <functional>
#include <memory>

#include "plugin-support.h"
#include "projects.hpp"
#include "settings.hpp"

namespace NdiSetup {
namespace {

const char *kReleasesPage = "https://github.com/DistroAV/DistroAV/releases/latest";
const char *kReleaseApi = "https://api.github.com/repos/DistroAV/DistroAV/releases/latest";
#if defined(_WIN32)
const char *kRuntimeUrl = "https://ndi.link/NDIRedistV6";
#elif defined(__APPLE__)
const char *kRuntimeUrl = "https://ndi.link/NDIRedistV6Apple";
#else
const char *kRuntimeUrl = "";
#endif

bool distroAvLoaded()
{
	return obs_get_module("distroav") || obs_get_module("obs-ndi");
}

QString curlPath()
{
#ifdef _WIN32
	return QDir(qEnvironmentVariable("SystemRoot", "C:\\Windows")).filePath("System32/curl.exe");
#elif defined(__APPLE__)
	return "/usr/bin/curl";
#else
	return QFile::exists("/usr/bin/curl") ? "/usr/bin/curl" : "curl";
#endif
}

QStringList curlArgs()
{
	return {"--location", "--fail", "--silent", "--show-error", "--connect-timeout", "20", "--retry", "2",
		"--proto", "=https", "--proto-redir", "=https", "--user-agent", "Tallyfox-Studio"};
}

/* the file really is an installer for this system (not an HTML page) */
bool looksLikeInstaller(const QString &file)
{
	QFile f(file);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QByteArray head = f.read(4);
#if defined(_WIN32)
	return head.startsWith("MZ");
#elif defined(__APPLE__)
	return head == "xar!";
#else
	return !head.isEmpty();
#endif
}

void openInstaller(const QString &file)
{
	obs_log(LOG_INFO, "NDI setup: opening installer %s", file.toUtf8().constData());
#ifdef __APPLE__
	QProcess::startDetached("/usr/bin/open", {file});
#else
	QDesktopServices::openUrl(QUrl::fromLocalFile(file));
#endif
}

/* downloads with curl, step after step, behind a progress window */
class Installer : public QObject {
public:
	Installer(QWidget *parent, bool needRuntime, bool needPlugin)
		: QObject(qApp), m_parent(parent), m_runtime(needRuntime), m_plugin(needPlugin)
	{
		m_dir = QDir(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).filePath("Tallyfox NDI Setup");
		QDir().mkpath(m_dir);
		m_prog = new QProgressDialog("Preparing…", "Cancel", 0, 0, parent);
		m_prog->setWindowTitle("Installing NDI for OBS");
		m_prog->setMinimumDuration(0);
		m_prog->setMinimumWidth(420);
		m_prog->show();
		connect(m_prog, &QProgressDialog::canceled, this, [this]() {
			m_cancelled = true;
			if (m_proc)
				m_proc->kill();
		});
	}
	void start()
	{
		if (m_runtime && *kRuntimeUrl)
			runtimeStep();
		else
			pluginStep();
	}

private:
	void fetch(const QString &url, const QString &out, std::function<void(bool, QString)> done)
	{
		auto *p = new QProcess(this);
		m_proc = p;
		QStringList a = curlArgs();
		a << "--max-time" << "900";
		if (!out.isEmpty())
			a << "--output" << out;
		a << url;
		connect(p, &QProcess::finished, this, [this, p, done](int code, QProcess::ExitStatus st) {
			p->deleteLater();
			if (m_cancelled) {
				finish();
				return;
			}
			const bool ok = st == QProcess::NormalExit && code == 0;
			done(ok, ok ? QString::fromUtf8(p->readAllStandardOutput())
				    : QString::fromUtf8(p->readAllStandardError()).trimmed());
		});
		p->start(curlPath(), a);
	}

	void runtimeStep()
	{
		m_prog->setLabelText("Downloading the NDI Runtime from NDI…");
#ifdef _WIN32
		const QString file = QDir(m_dir).filePath("NDI Runtime Installer.exe");
#else
		const QString file = QDir(m_dir).filePath("NDI Runtime.pkg");
#endif
		fetch(kRuntimeUrl, file, [this, file](bool ok, const QString &err) {
			if (ok && looksLikeInstaller(file)) {
				m_opened << file;
				openInstaller(file);
			} else {
				obs_log(LOG_WARNING, "NDI setup: runtime download failed (%s); opening the link",
					err.toUtf8().constData());
				m_notes << "The NDI Runtime opened in your browser to download (run it once it's downloaded).";
				QDesktopServices::openUrl(QUrl(kRuntimeUrl));
			}
			pluginStep();
		});
	}

	void pluginStep()
	{
		if (!m_plugin) {
			finish();
			return;
		}
		m_prog->setLabelText("Looking up the latest DistroAV release…");
		fetch(kReleaseApi, QString(), [this](bool ok, const QString &json) {
			QString url, name;
			if (ok) {
				const QJsonArray assets = QJsonDocument::fromJson(json.toUtf8()).object().value("assets").toArray();
				for (const QJsonValue v : assets) {
					const QString n = v.toObject().value("name").toString();
					const QString l = n.toLower();
#if defined(_WIN32)
					const bool match = l.endsWith(".exe") && (l.contains("windows") || l.contains("win"));
#elif defined(__APPLE__)
					const bool match = l.endsWith(".pkg");
#else
					const bool match = false;
#endif
					if (match && (url.isEmpty() || l.contains("x64") || l.contains("universal") || l.contains("macos"))) {
						url = v.toObject().value("browser_download_url").toString();
						name = n;
					}
				}
			}
			if (url.isEmpty() || !url.startsWith("https://github.com/DistroAV/")) {
				m_notes << "DistroAV's download page opened in your browser: download the installer for "
					   "your system and run it.";
				QDesktopServices::openUrl(QUrl(kReleasesPage));
				finish();
				return;
			}
			m_prog->setLabelText(QStringLiteral("Downloading %1…").arg(name));
			const QString file = QDir(m_dir).filePath(name);
			fetch(url, file, [this, file](bool ok2, const QString &err) {
				if (ok2 && looksLikeInstaller(file)) {
					m_opened << file;
					openInstaller(file);
				} else {
					obs_log(LOG_WARNING, "NDI setup: DistroAV download failed: %s", err.toUtf8().constData());
					m_notes << "DistroAV's download page opened in your browser: download the installer "
						   "for your system and run it.";
					QDesktopServices::openUrl(QUrl(kReleasesPage));
				}
				finish();
			});
		});
	}

	void finish()
	{
		m_prog->hide();
		m_prog->deleteLater();
		if (!m_cancelled) {
			QString text;
			if (!m_opened.isEmpty())
				text = QStringLiteral("The installer%1 opened: go through %2 (it asks for your password), "
						      "then quit and restart OBS. NDI sources work from then on.")
					       .arg(m_opened.size() > 1 ? "s have" : " has", m_opened.size() > 1 ? "each" : "it");
			if (!m_notes.isEmpty())
				text += (text.isEmpty() ? "" : "\n\n") + m_notes.join("\n\n") +
					"\n\nThen quit and restart OBS.";
			text += QStringLiteral("\n\nDownloads are in %1.").arg(QDir::toNativeSeparators(m_dir));
			QMessageBox::information(m_parent, "Installing NDI for OBS", text);
		}
		deleteLater();
	}

	QPointer<QWidget> m_parent;
	QProgressDialog *m_prog = nullptr;
	QPointer<QProcess> m_proc;
	QString m_dir;
	QStringList m_opened, m_notes;
	bool m_runtime, m_plugin, m_cancelled = false;
};

/* the collection's own file names NDI source, filter or output types */
bool collectionUsesNdi()
{
	QFile f(Projects::currentCollectionFile());
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QByteArray all = f.readAll();
	for (const char *id : {"\"ndi_source\"", "\"ndi_filter\"", "\"ndi_audiofilter\"", "\"ndi_output\""})
		if (all.contains(id))
			return true;
	return false;
}

bool s_needed = false;

/* the Tallyfox window if it is open, otherwise OBS's own */
QWidget *promptParent()
{
	for (QWidget *w : QApplication::topLevelWidgets())
		if (w->inherits("OpenMixWindow") && w->isVisible())
			return w;
	return static_cast<QWidget *>(obs_frontend_get_main_window());
}

} // namespace

bool needed()
{
	return s_needed && !available();
}

bool available()
{
	return obs_source_get_display_name("ndi_source") != nullptr;
}

void offerInstall(QWidget *parent, const QString &why)
{
	const bool plugin = !distroAvLoaded();
	if (!parent)
		parent = promptParent();
	QMessageBox box(parent);
	box.setIcon(QMessageBox::Warning);
	box.setWindowTitle("NDI isn't installed");
	box.setWindowModality(Qt::ApplicationModal);
	box.setText(why);
#if defined(_WIN32) || defined(__APPLE__)
	box.setInformativeText(
		plugin ? "NDI in OBS needs two free downloads: the NDI Runtime (from NDI) and DistroAV (the NDI "
			 "plugin for OBS). Tallyfox can download both and start their installers for you. "
			 "Restart OBS afterwards."
		       : "DistroAV (the NDI plugin for OBS) is installed, but the NDI Runtime it needs is missing. "
			 "Tallyfox can download it from NDI and start its installer. Restart OBS afterwards.");
	QPushButton *install = box.addButton(plugin ? "Install DistroAV and NDI Runtime" : "Install NDI Runtime",
					     QMessageBox::AcceptRole);
#else
	box.setInformativeText("NDI in OBS needs DistroAV (the NDI plugin for OBS) and the NDI Runtime. On Linux "
			       "they're installed from DistroAV's page (Flatpak, or the package for your system).");
	QPushButton *install = box.addButton("Open DistroAV's Page", QMessageBox::AcceptRole);
#endif
	QPushButton *later = box.addButton("Not Now", QMessageBox::RejectRole);
	QPushButton *never = box.addButton("Don't Ask Again", QMessageBox::DestructiveRole);
	Q_UNUSED(later);
	box.setDefaultButton(install);
	QTimer::singleShot(0, &box, [&box]() {
		box.raise();
		box.activateWindow();
	});
	box.exec();
	if (box.clickedButton() == never) {
		OpenMixSettings::get().ndiDontAsk = true;
		OpenMixSettings::get().save();
		return;
	}
	if (box.clickedButton() != install)
		return;
#if defined(_WIN32) || defined(__APPLE__)
	obs_log(LOG_INFO, "NDI setup: installing%s%s", plugin ? " DistroAV" : "", " + NDI Runtime");
	(new Installer(parent, true, plugin))->start();
#else
	Q_UNUSED(plugin);
	QDesktopServices::openUrl(QUrl("https://github.com/DistroAV/DistroAV/wiki/1.-Installation"));
#endif
}

void checkCollection()
{
	s_needed = !available() && collectionUsesNdi();
	if (!s_needed)
		return;
	static bool logged = false;
	if (!logged) {
		logged = true;
		obs_log(LOG_WARNING, "This scene collection uses NDI, but OBS has no NDI source (DistroAV %s)",
			distroAvLoaded() ? "is loaded without the NDI Runtime" : "isn't installed");
	}
	static bool askedThisSession = false;
	static int waits = 0;
	if (askedThisSession || OpenMixSettings::get().ndiDontAsk)
		return;
	/* another dialog is up (the update report, a project warning): ask once it has closed */
	if (QApplication::activeModalWidget() && waits++ < 120) {
		QTimer::singleShot(1500, qApp, []() { checkCollection(); });
		return;
	}
	askedThisSession = true;
	obs_log(LOG_INFO, "NDI setup: offering to install");
	offerInstall(nullptr, "This project uses NDI, but NDI isn't working in this OBS, so its NDI inputs "
			      "and outputs are blank.");
}

} // namespace NdiSetup
