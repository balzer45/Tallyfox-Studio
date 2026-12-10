/*
 * Tallyfox Studio - update installer that runs while OBS starts.
 *
 * OBS loads plugins one after another in name order, so this small module ("tallyfox-boot")
 * is loaded and run before "tallyfox-studio" is even opened. When Tallyfox has downloaded an
 * update and asked for it to be installed (plugin_config/tallyfox-studio/updates/pending.json),
 * this shows a window with a progress bar, puts the new files in place, writes result.json for
 * Tallyfox to report, and returns: OBS then carries on starting and loads the new version.
 *
 * The steps in pending.json come from Tallyfox itself (it knows how it was installed):
 *   {"op":"copy",  "from":..., "to":...}   a file or a folder, each file replaced in place
 *   {"op":"swap",  "from":..., "to":...}   a folder (macOS .plugin bundle) replaced whole
 *   {"op":"run",   "program":..., "args":[...], "label":...}   e.g. pkexec dpkg -i
 * Nothing here ever stops OBS from starting: every failure is written to result.json.
 */
#include <obs-module.h>
#include <util/base.h>

#include <QApplication>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QProcess>
#include <QProgressBar>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>

#include <atomic>
#include <mutex>
#include <thread>

#ifndef _WIN32
#include <cstdio>
#endif

OBS_DECLARE_MODULE()

MODULE_EXPORT const char *obs_module_name(void)
{
	return "Tallyfox Studio Updater";
}

MODULE_EXPORT const char *obs_module_description(void)
{
	return "Installs a downloaded Tallyfox Studio update while OBS starts, before Tallyfox loads.";
}

namespace {

constexpr int kMaxAttempts = 2;

void bootLog(int level, const char *fmt, const QString &a = QString(), const QString &b = QString())
{
	blog(level, fmt, a.toUtf8().constData(), b.toUtf8().constData());
}

QString updatesDir()
{
	/* .../plugin_config/tallyfox-boot/ -> .../plugin_config/tallyfox-studio/updates */
	char *p = obs_module_config_path("");
	QString own = QDir::cleanPath(QString::fromUtf8(p ? p : ""));
	bfree(p);
	if (own.isEmpty())
		return QString();
	return QDir::cleanPath(QFileInfo(own).absolutePath() + "/tallyfox-studio/updates");
}

bool writeJson(const QString &path, const QJsonObject &o)
{
	QFile f(path + ".new");
	if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return false;
	f.write(QJsonDocument(o).toJson());
	f.close();
	QFile::remove(path);
	return QFile::rename(path + ".new", path);
}

struct Progress {
	std::atomic<int> done{0};
	std::atomic<int> total{1};
	std::atomic<bool> finished{false};
	std::atomic<bool> busy{false}; /* a step without measurable progress (package install) */
	std::mutex lock;
	QString status;
	void setStatus(const QString &s)
	{
		std::lock_guard<std::mutex> g(lock);
		status = s;
	}
	QString getStatus()
	{
		std::lock_guard<std::mutex> g(lock);
		return status;
	}
};

QStringList filesBelow(const QString &dir)
{
	QStringList out;
	QDirIterator it(dir, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
	while (it.hasNext())
		out << it.next();
	return out;
}

/* replaces one file: copy to <to>.new, then rename over (a file in use on Windows is renamed
 * to <to>.old first; Tallyfox removes those the next time it starts) */
bool replaceFile(const QString &from, const QString &to, QString &err)
{
	QDir().mkpath(QFileInfo(to).absolutePath());
	const QString tmp = to + ".new";
	QFile::remove(tmp);
	if (!QFile::copy(from, tmp)) {
		err = QStringLiteral("Couldn't write %1").arg(QDir::toNativeSeparators(tmp));
		return false;
	}
#ifdef _WIN32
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
	if (::rename(QFile::encodeName(tmp).constData(), QFile::encodeName(to).constData()) != 0) {
#endif
		err = QStringLiteral("Couldn't replace %1").arg(QDir::toNativeSeparators(to));
		return false;
	}
	return true;
}

bool runCopy(const QString &from, const QString &to, Progress &pr, QString &err)
{
	if (!QFileInfo::exists(from)) {
		err = QStringLiteral("The downloaded update is missing %1").arg(QDir::toNativeSeparators(from));
		return false;
	}
	if (QFileInfo(from).isFile()) {
		const bool ok = replaceFile(from, to, err);
		pr.done++;
		return ok;
	}
	for (const QString &f : filesBelow(from)) {
		if (!replaceFile(f, QDir(to).filePath(QDir(from).relativeFilePath(f)), err))
			return false;
		pr.done++;
	}
	return true;
}

bool runSwap(const QString &from, const QString &to, Progress &pr, QString &err)
{
	if (!QFileInfo(from).isDir()) {
		err = QStringLiteral("The downloaded update is missing %1").arg(QDir::toNativeSeparators(from));
		return false;
	}
	const QString old = to + ".old";
	QDir(old).removeRecursively();
	if (QFileInfo::exists(to) && !QDir().rename(to, old)) {
		err = QStringLiteral("Couldn't move %1 aside").arg(QDir::toNativeSeparators(to));
		return false;
	}
	bool moved = QDir().rename(from, to);
	if (!moved) {
		/* another volume: copy instead */
		QString e;
		moved = runCopy(from, to, pr, e);
	}
	if (!moved) {
		QDir(to).removeRecursively();
		QDir().rename(old, to);
		err = QStringLiteral("Couldn't put the new %1 in place").arg(QFileInfo(to).fileName());
		return false;
	}
	QDir(old).removeRecursively();
	pr.done += int(filesBelow(to).size());
	return true;
}

bool runProgram(const QJsonObject &step, Progress &pr, QString &err)
{
	const QString program = step.value("program").toString();
	QStringList args;
	for (const QJsonValue v : step.value("args").toArray())
		args << v.toString();
	pr.busy = true;
	QProcess p;
	p.setProcessChannelMode(QProcess::MergedChannels);
	p.start(program, args);
	if (!p.waitForStarted(10000)) {
		pr.busy = false;
		err = QStringLiteral("Couldn't run %1").arg(program);
		return false;
	}
	p.waitForFinished(-1); /* a password prompt can take as long as it takes */
	pr.busy = false;
	pr.done++;
	if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
		const QString out = QString::fromUtf8(p.readAll()).trimmed().right(600);
		if (p.exitCode() == 126 || p.exitCode() == 127)
			err = "The password prompt was cancelled, so the update wasn't installed.";
		else
			err = QStringLiteral("%1 failed (exit code %2): %3")
				      .arg(QFileInfo(program).fileName())
				      .arg(p.exitCode())
				      .arg(out);
		return false;
	}
	return true;
}

/* the installer's window: title, what it is doing, a progress bar */
class InstallWindow : public QDialog {
public:
	explicit InstallWindow(const QString &version) : QDialog(nullptr)
	{
		setWindowTitle("Tallyfox Studio");
		setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowStaysOnTopHint);
		setModal(true);
		setMinimumWidth(440);
		auto *v = new QVBoxLayout(this);
		v->setContentsMargins(22, 20, 22, 20);
		v->setSpacing(10);
		m_title = new QLabel(QStringLiteral("Installing Tallyfox Studio %1").arg(version), this);
		QFont f = m_title->font();
		f.setPointSizeF(f.pointSizeF() * 1.3);
		f.setBold(true);
		m_title->setFont(f);
		m_status = new QLabel("Preparing…", this);
		m_status->setWordWrap(true);
		m_bar = new QProgressBar(this);
		m_bar->setRange(0, 100);
		m_bar->setValue(0);
		m_bar->setTextVisible(true);
		m_note = new QLabel("OBS carries on starting when this is done.", this);
		m_note->setStyleSheet("color: #8b93a1;");
		v->addWidget(m_title);
		v->addWidget(m_status);
		v->addWidget(m_bar);
		v->addWidget(m_note);
	}
	void setProgress(int done, int total, bool busy, const QString &status)
	{
		if (busy) {
			m_bar->setRange(0, 0); /* bouncing: a package manager shows no progress */
		} else {
			m_bar->setRange(0, 100);
			m_bar->setValue(total > 0 ? qBound(0, done * 100 / total, 100) : 0);
		}
		if (!status.isEmpty())
			m_status->setText(status);
	}
	void finish(bool ok, const QString &text)
	{
		m_bar->setRange(0, 100);
		m_bar->setValue(ok ? 100 : m_bar->value());
		m_title->setText(ok ? "Update installed ✓" : "The update couldn't be installed");
		m_status->setText(text);
		m_note->setText("Starting OBS…");
		adjustSize(); /* room for a longer message */
	}
	void reject() override {} /* Esc doesn't close it while files are being replaced */

private:
	QLabel *m_title, *m_status, *m_note;
	QProgressBar *m_bar;
};

void installPending(const QString &dir)
{
	const QString pendingPath = QDir(dir).filePath("pending.json");
	const QString resultPath = QDir(dir).filePath("result.json");
	QFile pf(pendingPath);
	if (!pf.open(QIODevice::ReadOnly))
		return;
	QJsonObject pending = QJsonDocument::fromJson(pf.readAll()).object();
	pf.close();
	const QString version = pending.value("version").toString();

	QJsonObject result = pending; /* version, from, page, notes */
	result.remove("steps");
	result.remove("attempts");
	result["time"] = QDateTime::currentDateTime().toString(Qt::ISODate);

	const int attempts = pending.value("attempts").toInt();
	if (version.isEmpty() || attempts >= kMaxAttempts) {
		/* it was tried and OBS didn't get past it: don't try again at every start */
		bootLog(LOG_WARNING, "[Tallyfox] Update %s: given up after earlier attempts didn't finish%s", version);
		result["ok"] = false;
		result["error"] = "Installing was started before but didn't finish (OBS may have closed during "
				  "it), so it was stopped to let OBS start normally.";
		writeJson(resultPath, result);
		QFile::remove(pendingPath);
		return;
	}
	pending["attempts"] = attempts + 1;
	writeJson(pendingPath, pending);

	const QJsonArray steps = pending.value("steps").toArray();
	bootLog(LOG_INFO, "[Tallyfox] Installing update %s before Tallyfox loads (%s steps)", version,
	     QString::number(steps.size()));

	Progress pr;
	int total = 0;
	for (const QJsonValue sv : steps) {
		const QJsonObject s = sv.toObject();
		const QString op = s.value("op").toString();
		const QString from = s.value("from").toString();
		if (op == "copy")
			total += QFileInfo(from).isFile() ? 1 : int(filesBelow(from).size());
		else if (op == "swap")
			total += int(filesBelow(from).size());
		else
			total += 1;
	}
	pr.total = qMax(1, total);

	InstallWindow *win = nullptr;
	if (qobject_cast<QApplication *>(QCoreApplication::instance())) {
		win = new InstallWindow(version);
		win->adjustSize();
		if (QScreen *sc = QGuiApplication::primaryScreen())
			win->move(sc->availableGeometry().center() - win->rect().center());
		win->show();
		win->raise();
		win->activateWindow();
	}

	QString err;
	std::thread worker([&]() {
		bool ok = true;
		for (const QJsonValue sv : steps) {
			const QJsonObject s = sv.toObject();
			const QString op = s.value("op").toString();
			const QString from = s.value("from").toString(), to = s.value("to").toString();
			const QString label = s.value("label").toString();
			if (op == "copy") {
				pr.setStatus(label.isEmpty() ? QStringLiteral("Copying to %1").arg(QDir::toNativeSeparators(to))
							     : label);
				ok = runCopy(from, to, pr, err);
			} else if (op == "swap") {
				pr.setStatus(label.isEmpty() ? QStringLiteral("Replacing %1").arg(QFileInfo(to).fileName())
							     : label);
				ok = runSwap(from, to, pr, err);
			} else if (op == "run") {
				pr.setStatus(label.isEmpty() ? QStringLiteral("Running %1").arg(s.value("program").toString())
							     : label);
				ok = runProgram(s, pr, err);
			} else {
				err = QStringLiteral("Unknown install step \"%1\"").arg(op);
				ok = false;
			}
			if (!ok)
				break;
		}
		if (ok)
			err.clear();
		else if (err.isEmpty())
			err = "Installing failed.";
		pr.finished = true;
	});

	/* keep the window painted while the worker runs; at least ~0.8 s so it can be read */
	QElapsedTimer shown;
	shown.start();
	QEventLoop loop;
	QTimer tick;
	tick.setInterval(40);
	QObject::connect(&tick, &QTimer::timeout, &loop, [&]() {
		if (win)
			win->setProgress(pr.done, pr.total, pr.busy, pr.getStatus());
		if (pr.finished && shown.elapsed() > 800)
			loop.quit();
	});
	tick.start();
	loop.exec(QEventLoop::ExcludeUserInputEvents); /* OBS's own window isn't ready for input */
	tick.stop();
	worker.join();

	const bool ok = err.isEmpty();
	result["ok"] = ok;
	if (!ok)
		result["error"] = err;
	writeJson(resultPath, result);
	QFile::remove(pendingPath);
	if (ok)
		bootLog(LOG_INFO, "[Tallyfox] Update %s installed%s", version);
	else
		bootLog(LOG_ERROR, "[Tallyfox] Update %s failed: %s", version, err);

	if (win) {
		win->finish(ok, ok ? QStringLiteral("Tallyfox Studio %1 is in place.").arg(version)
				   : err + "\n\nTallyfox tells you more once OBS has started.");
		QEventLoop pause;
		QTimer::singleShot(ok ? 900 : 2500, &pause, &QEventLoop::quit);
		pause.exec(QEventLoop::ExcludeUserInputEvents);
		win->hide();
		win->deleteLater();
	}
}

} // namespace

bool obs_module_load(void)
{
	const QString dir = updatesDir();
	if (!dir.isEmpty() && QFileInfo::exists(QDir(dir).filePath("pending.json")))
		installPending(dir);
	return true;
}
