#include "appimage.h"
#include "i18n.h"
#include "store.h"
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <packagekit-glib2/packagekit.h>

namespace Store::Image {
bool repairCandidate(const Revision &image,Host host,const App &app) {
    return image.legacy && !host.library && host.device && host.helper &&
        app.source == Source::Apt && !app.installed && app.arch == "amd64" &&
        app.id == "libfuse2t64" && !app.version.isEmpty();
}

bool safeRepair(const App &app,const InstallPlan &plan) {
    if (app.source != Source::Apt || app.installed || app.arch != "amd64" ||
        app.id != "libfuse2t64" || app.version.isEmpty() || !plan.checked ||
        !plan.blocked.isEmpty() || plan.operations.size() != 1 || !plan.additional.isEmpty() ||
        !plan.upgrades.isEmpty()) return false;
    const auto operation = plan.operations.first();
    if (operation.count('|') != 1 || operation.count(';') != 3) return false;
    const auto kind = operation.section('|',0,0).toInt();
    return (kind == PK_INFO_ENUM_INSTALL || kind == PK_INFO_ENUM_INSTALLING) &&
        operation.section('|',1,1).section(';',0,2) == app.id+";"+app.version+";"+app.arch;
}

namespace {
QString scratch() {
    const auto base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    return base+"/koi-store/appimage-runs";
}

bool usable(const QString &path) {
    struct statvfs fs{};
    return statvfs(QFile::encodeName(path),&fs) == 0 && !(fs.f_flag & ST_NOEXEC);
}

QString run(const QString &path,const Revision &image) {
    const auto changed = Koi::tr("The installed AppImage changed. Review the file before running it.");
    QFile input;
    const int fd = open(QFile::encodeName(path),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (fd < 0) return changed;
    if (!input.open(fd,QIODevice::ReadOnly,QFileDevice::AutoCloseHandle)) {
        close(fd);
        return changed;
    }
    struct stat info{};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (fstat(fd,&info) != 0 || !S_ISREG(info.st_mode) || info.st_uid != getuid() ||
        info.st_size != image.bytes || !hash.addData(&input) || hash.result().toHex() != image.digest)
        return changed;
    if (!(info.st_mode & S_IXUSR) || !usable(path))
        return Koi::tr("This file or its filesystem does not allow execution.");
    const auto compatibility = check(image,probe());
    if (!image.withoutFuse && !compatibility.normal)
        return compatibility.warning + (image.extract ? Koi::tr(" Select Run without FUSE in Koi Store.") : QString());
    if (image.withoutFuse && !image.extract)
        return Koi::tr("This AppImage does not advertise extraction support.");

    auto env = QProcessEnvironment::systemEnvironment();
    for (auto name : {"APPIMAGE_EXTRACT_AND_RUN","NO_CLEANUP","TARGET_APPIMAGE","FUSERMOUNT_PROG",
                      "APPIMAGE","APPDIR","ARGV0"}) env.remove(name);
    std::unique_ptr<QTemporaryDir> temp;
    QStringList args;
    if (image.withoutFuse) {
        if (!QDir().mkpath(scratch()) || !usable(scratch()))
            return Koi::tr("Extraction needs a writable cache on an executable filesystem.");
        temp = std::make_unique<QTemporaryDir>(scratch()+"/run-XXXXXX");
        // The runtime removes its extracted tree. Never recurse through child-created files.
        temp->setAutoRemove(false);
        if (!temp->isValid()) return Koi::tr("Could not create a private extraction folder.");
        env.insert("TMPDIR",temp->path());
        args << "--appimage-extract-and-run";
    }
    QProcess child;
    child.setProcessEnvironment(env);
    child.setStandardInputFile(QProcess::nullDevice());
    child.setStandardOutputFile(QProcess::nullDevice());
    child.setReadChannel(QProcess::StandardError);
    child.setWorkingDirectory(QDir::homePath());
    // Execute the descriptor we hashed, even if the original path is replaced.
    child.start("/proc/self/fd/"+QString::number(fd),args);
    const bool started = child.waitForStarted(5000);
    QByteArray diagnostics;
    QElapsedTimer clock;
    clock.start();
    while (child.state() != QProcess::NotRunning) {
        child.waitForReadyRead(500);
        auto chunk = child.readAllStandardError();
        if (diagnostics.size() < 8192) diagnostics += chunk.left(8192-diagnostics.size());
    }
    if (temp) QDir().rmdir(temp->path());
    if (!started) return Koi::tr("Could not start the AppImage. Check the architecture, interpreter and execution permissions.");
    if (child.exitStatus() == QProcess::NormalExit && !child.exitCode()) return {};
    if (diagnostics.contains("libfuse.so.2"))
        return Koi::tr("The runtime could not load libfuse.so.2. Review launch options in Koi Store.");
    if (diagnostics.contains("fusermount") || diagnostics.contains("Cannot mount AppImage"))
        return Koi::tr("FUSE mounting failed. Check device access and the mount helper, or choose Run without FUSE.");
    if (diagnostics.contains("Failed to extract") || diagnostics.contains("No space left"))
        return Koi::tr("Extraction failed. Check free space and permissions.");
    return clock.elapsed() < 15000 ? Koi::tr("The application stopped unexpectedly during startup.") : QString();
}
}

QString launch(const QString &id) {
    auto entry = lookup(id);
    if (entry.id.isEmpty()) return Koi::tr("This AppImage installation could not be found.");
    const int fd = open(QFile::encodeName(root()+"/"+id),O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if (fd < 0) return Koi::tr("The AppImage folder is unavailable.");
    const bool locked = flock(fd,LOCK_SH|LOCK_NB) == 0;
    auto error = locked && lookup(id).current == entry.current ? run(entry.path(),entry.current)
        : Koi::tr("The installation is changing. Try again.");
    close(fd);
    return error;
}

QString runOnce(const QString &file,const QString &digest,bool extract) {
    auto review = inspect(file);
    if (!review.error.isEmpty()) return review.error;
    if (digest != review.image.digest || !usable(file)) return Koi::tr("The file changed or its filesystem blocks execution.");
    if (!QDir().mkpath(scratch())) return Koi::tr("Could not create a temporary launch folder.");
    QTemporaryDir dir(scratch()+"/once-XXXXXX");
    if (!dir.isValid()) return Koi::tr("The temporary launch folder is unavailable.");
    QFile copy(dir.filePath("Launch.AppImage"));
    if (!copy.open(QIODevice::WriteOnly|QIODevice::NewOnly) || copyDigest(file,&copy) != digest ||
        !copy.flush() || !copy.setPermissions(QFile::ReadOwner|QFile::ExeOwner))
        return Koi::tr("Could not prepare a verified executable copy.");
    copy.close();
    dir.setAutoRemove(false);
    review.image.withoutFuse = extract;
    auto error = run(copy.fileName(),review.image);
    if (copyDigest(copy.fileName()) == digest) copy.remove();
    QDir().rmdir(dir.path());
    return error;
}
}
