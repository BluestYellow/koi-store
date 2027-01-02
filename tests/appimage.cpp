#include "imageupdates.h"
#include "activity.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QImage>
#include "store.h"
#include "appimage.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <elf.h>

using namespace Store::Image;

#define CHECK(x) do { if (!(x)) { qCritical() << __LINE__ << #x; return 1; } } while (false)

static bool writeFile(const QString &path, const QByteArray &data) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.flush();
}

static QByteArray fixture(const QString &root, const QByteArray &version, bool legacy, const QString &link = {}) {
    auto dir = root + "/AppDir";
    if (!QDir().mkpath(dir) ||
        !writeFile(dir + "/AppRun","#!/bin/sh\nexit 0\n") ||
        !QFile::setPermissions(dir + "/AppRun",QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner) ||
        !writeFile(dir + "/Demo.desktop","[Desktop Entry]\nName=Demo Tool\nType=Application\n"
            "Exec=do-not-import %U\nX-AppImage-Version=" + version + "\n")) return {};
    if (!link.isEmpty() && (!QDir().mkpath(dir+"/usr/bin") ||
        !QFile::rename(dir+"/AppRun",dir+"/usr/bin/Tool") ||
        !QFile::link("usr/bin/Tool",dir+"/start") || !QFile::link(link,dir+"/AppRun"))) return {};
    QImage icon(32,32,QImage::Format_RGB32);
    icon.fill(Qt::blue);
    if (legacy ? !icon.save(dir+"/.DirIcon","PNG") : !writeFile(dir+"/.DirIcon","invalid")) return {};
    if (QProcess::execute("/usr/bin/mksquashfs",{dir,root+"/test.sqfs","-noappend","-quiet","-no-progress",
            "-processors","1","-comp",legacy ? "gzip" : "zstd"}) != 0) return {};
    QFile payload(root+"/test.sqfs");
    if (!payload.open(QIODevice::ReadOnly)) return {};
    Elf64_Ehdr h{};
    memcpy(h.e_ident,"\177ELF\2\1\1\0AI\2",11);
    h.e_version = EV_CURRENT;
    h.e_type = ET_EXEC;
    h.e_machine = EM_X86_64;
    h.e_ehsize = sizeof(h);
    h.e_shoff = 512;
    h.e_shnum = 2;
    h.e_shentsize = sizeof(Elf64_Shdr);
    QByteArray data(reinterpret_cast<const char *>(&h), sizeof(h));
    if (legacy) data.append("libfuse.so.2");
    data.append("--appimage-extract-and-run");
    data.resize(640,0);
    return data + payload.readAll();
}

int main(int argc, char **argv) {
    QCoreApplication app(argc,argv);
    if (QFileInfo(app.applicationFilePath()).fileName().endsWith(".AppImage")) {
        if (argc != 2 || QByteArray(argv[1]) != "--appimage-extract-and-run" ||
            qgetenv("TMPDIR").isEmpty() || qEnvironmentVariableIsSet("TARGET_APPIMAGE")) return 3;
        return writeFile(qEnvironmentVariable("KOI_TEST_PROOF"),"ran") ? 0 : 4;
    }
    QTemporaryDir home;
    CHECK(home.isValid());
    qputenv("XDG_DATA_HOME",home.filePath("data").toUtf8());
    qputenv("XDG_CACHE_HOME",home.filePath("cache").toUtf8());
    const auto file = home.filePath("-Example %f.AppImage");
    CHECK(writeFile(file,"#!/bin/sh\ntouch \"$XDG_DATA_HOME\"\n"));
    CHECK(QFile::setPermissions(file,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
    CHECK(!inspect(file).error.isEmpty());
    CHECK(!QFileInfo::exists(home.filePath("data")));
    if (!QFileInfo::exists("/usr/bin/mksquashfs") ||
        QProcess::execute("/usr/bin/bwrap",{"--unshare-all","--ro-bind","/usr","/usr","--symlink","usr/lib","/lib",
            "--symlink","usr/lib64","/lib64","/usr/bin/true"}) != 0) return 77;
    const auto one = fixture(home.path(),"1",true);
    CHECK(one.size() > 640);
    CHECK(writeFile(file,one));
    CHECK(QFile::setPermissions(file,QFile::ReadOwner|QFile::WriteOwner));
    auto review = inspect(file);
    if (!review.error.isEmpty()) qWarning() << review.error;
    CHECK(review.error.isEmpty());
    CHECK(review.image.name == "Demo Tool" && review.image.version == "1");
    CHECK(review.image.extract && review.image.legacy && review.image.digest.size() == 64);
    CHECK(!QFileInfo(file).isExecutable());
    const auto unavailable = check(review.image,Host{});
    CHECK(unavailable.missingLibrary);
    CHECK(unavailable.warning.split('\n').size() == 3);
    CHECK(!check(review.image,Host{true,false,true}).normal);
    CHECK(check(review.image,Host{true,true,true}).normal);
    auto other = one;
    other[18] = char(EM_AARCH64);
    CHECK(writeFile(file,other) && !inspect(file).error.isEmpty());
    other = one;
    other[47] = char(0xff);
    CHECK(writeFile(file,other) && !inspect(file).error.isEmpty());
    CHECK(writeFile(file,one.left(650)) && !inspect(file).error.isEmpty());
    CHECK(writeFile(file,one));
    CHECK(QFile::link(file,file+".link") && !inspect(file+".link").error.isEmpty());
    const auto two = fixture(home.path(),"2",false);
    CHECK(writeFile(file,two));
    auto next = inspect(file);
    CHECK(next.error.isEmpty() && !next.image.legacy && next.image.version == "2");
    CHECK(check(next.image,Host{false,true,true}).normal && !check(next.image,Host{}).missingLibrary);
    QByteArray broken;
    for (const QString link : {"start","missing","AppRun","Demo.desktop","usr/bin","/bin/sh","../external"}) {
        QTemporaryDir temp;
        const auto linked = fixture(temp.path(),"2",false,link);
        CHECK(!linked.isEmpty() && writeFile(file,linked));
        CHECK(inspect(file).error.isEmpty() == (link == "start"));
        if (link == "missing") broken = linked;
    }
    CHECK(writeFile(file,two));
    Store::App apt;
    apt.id = "libfuse2t64";
    apt.arch = "amd64";
    apt.version = "2.9.9-9";
    CHECK(repairCandidate(review.image,Host{false,true,true},apt));
    CHECK(!repairCandidate(next.image,Host{false,true,true},apt));
    CHECK(!repairCandidate(review.image,Host{true,true,true},apt));
    CHECK(!repairCandidate(review.image,Host{false,false,true},apt));
    Store::InstallPlan plan;
    plan.checked = true;
    plan.operations = {"12|libfuse2t64;2.9.9-9;amd64;debian"};
    CHECK(safeRepair(apt,plan));
    plan.operations << "12|fuse3;1;amd64;debian";
    CHECK(!safeRepair(apt,plan));
    for (const auto operation : {"13|libfuse2t64;2.9.9-9;amd64;debian", "12|libfuse2t64;1;amd64;debian",
                                 "12|fuse3;2.9.9-9;amd64;debian", "12|libfuse2t64;2.9.9-9;amd64;debian|extra"}) {
        plan.operations = {operation};
        CHECK(!safeRepair(apt,plan));
    }
    plan.operations = {"12|libfuse2t64;2.9.9-9;i386;debian"};
    CHECK(!safeRepair(apt,plan));
    apt.installed = true;
    CHECK(!repairCandidate(review.image,Host{false,true,true},apt));
    CHECK(!launch("../example").isEmpty());

    Entry target{newId()};
    CHECK(!apply({Change::Install,target,review}).isEmpty());
    CHECK(installed().isEmpty());
    CHECK(writeFile(file,one));
    CHECK(apply({Change::Install,target,review}).isEmpty());
    auto first = lookup(target.id);
    CHECK(!first.source && updateHint(first.path()).isEmpty());
    CHECK(!apply({Change::Configure,first,{},false,"http://localhost/app.AppImage"}).isEmpty());
    const QString source = "https://github.com/example/editor";
    CHECK(apply({Change::Configure,first,{},false,source}).isEmpty());
    CHECK(!apply({Change::Remove,first}).isEmpty());
    first = lookup(target.id);
    CHECK(first.source == source);
    CHECK(installed().size() == 1 && first.current.digest == review.image.digest);
    CHECK(copyDigest(first.path()) == first.current.digest && QFileInfo(first.path()).isExecutable());
    CHECK(!QFileInfo(file).isExecutable());
    Store::Catalog inventory;
    Store::App shortcut;
    shortcut.source = Store::Source::Desktop;
    shortcut.desktop = first.desktop();
    inventory.apps << shortcut;
    addInstalled(inventory);
    inventory.prepareIndex();
    CHECK(inventory.apps.size() == 1 && inventory.apps.front().source == Store::Source::AppImage);
    CHECK(inventory.search(Store::Filter::Installed,"demo").size() == 1);
    CHECK(inventory.search(Store::Filter::Discover,"demo").size() == 1);
    CHECK(inventory.apps.front().provider() == "AppImage" && inventory.pendingUpdates().isEmpty());
    const auto summary = Store::Preview{}.review(inventory.apps.front());
    CHECK(summary.source == "AppImage · Current user");
    CHECK(summary.facts.contains({"Installed",first.current.version}));
    CHECK(summary.facts.contains({"Architecture","x86-64"}));
    CHECK(summary.facts.contains({"On disk",QLocale().formattedDataSize(first.current.bytes)}));
    CHECK(summary.facts.last().revealPath == first.path());
    const auto icon = inventory.apps.front().icon;
    CHECK(QFileInfo(icon).isAbsolute() && QImage(icon).pixelColor(0,0) == Qt::blue);
    QFile launcher(first.desktop());
    CHECK(launcher.open(QIODevice::ReadOnly));
    auto generated = launcher.readAll();
    launcher.close();
    CHECK(generated.contains("Icon="+icon.toUtf8()));
    CHECK(!generated.contains("do-not-import") && generated.contains(target.id.toUtf8()));
    CHECK(QProcess::execute("desktop-file-validate",{first.desktop()}) == 0);
    // Both preview launchers have a known template. Preserve hand-edited files.
    for (auto command : {"/.local/lib/koi-store-appimage-test/koi-store","/.local/bin/koi-store-appimage-test"}) {
        auto preview = generated;
        const int exec = preview.indexOf("\nExec=")+6;
        preview.replace(exec,preview.indexOf(" --launch-appimage",exec)-exec,
                        (QDir::homePath()+command).toUtf8());
        CHECK(writeFile(first.desktop(),preview+"Comment=custom\n"));
        Store::Catalog custom;
        addInstalled(custom);
        CHECK(launcher.open(QIODevice::ReadOnly) && launcher.readAll() == preview+"Comment=custom\n");
        launcher.close();
        CHECK(!apply({Change::Remove,first}).isEmpty());
        CHECK(writeFile(first.desktop(),preview));
        Store::Catalog migrated;
        migrated.apps << shortcut;
        addInstalled(migrated);
        CHECK(migrated.apps.size() == 1 && migrated.apps.first().source == Store::Source::AppImage);
        CHECK(launcher.open(QIODevice::ReadOnly) && launcher.readAll() == generated);
        launcher.close();
        CHECK(lookup(first.id).current == first.current && lookup(first.id).source == first.source);
    }
    CHECK(apply({Change::Preference,first,{},true}).isEmpty());
    first = lookup(target.id);
    CHECK(first.current.withoutFuse);
    // Exercise the same replacement path as an online update with a local response.
    Store::Catalog monitor;
    monitor.monitorOnly = true;
    addInstalled(monitor);
    CHECK(monitor.apps.size() == 1 && monitor.apps.front().image->source == source);
    CHECK(monitor.apps.front().desktop.isEmpty() && monitor.apps.front().icon.isEmpty());
    CHECK(monitor.apps.front().key() == inventory.apps.front().key());
    QByteArray payload = two;
    QString expected = next.image.digest;
    int downloads = 0;
    Fetch fetch = [&](const Transfer &request) -> Response {
        if (request.file) {
            ++downloads;
            request.file->write(payload);
            return {{},payload.size()};
        }
        QJsonObject asset{{"name","demo-x86_64.AppImage"},{"size",payload.size()},{"digest","sha256:"+expected}};
        return {QJsonDocument(QJsonObject{{"tag_name","v2.0.0"},{"assets",QJsonArray{asset}}}).toJson()};
    };
    checkUpdates(monitor,{},fetch);
    CHECK(monitor.pendingUpdates().size() == 1);
    Store::Catalog visible;
    addInstalled(visible);
    visible.retainUpdates(monitor,false,{},{});
    CHECK(visible.pendingUpdates().size() == 1 && visible.canUpdate(visible.apps.first()));
    auto update = monitor.apps.first();
    std::stop_source stop;
    stop.request_stop();
    CHECK(installUpdate(update,{},stop.get_token(),fetch).canceled && !downloads);
    expected = QString(64,'b');
    CHECK(!installUpdate(update,{},{},fetch).ok && !downloads);
    expected = next.image.digest;
    payload[340] = 'x';
    CHECK(!installUpdate(update,{},{},fetch).ok && downloads == 1);
    CHECK(lookup(target.id).current == first.current);
    payload = broken;
    expected = QString::fromLatin1(QCryptographicHash::hash(payload,QCryptographicHash::Sha256).toHex());
    checkUpdates(monitor,{},fetch);
    CHECK(!installUpdate(monitor.apps.first(),{},{},fetch).ok);
    CHECK(lookup(target.id).current == first.current && lookup(target.id).previous.digest.isEmpty());
    CHECK(launcher.open(QIODevice::ReadOnly) && launcher.readAll() == generated);
    launcher.close();
    expected = next.image.digest;
    payload = two;
    CHECK(installUpdate(update,{},{},fetch).ok);
    auto upgraded = lookup(target.id);
    CHECK(upgraded.current.digest == expected && upgraded.current.withoutFuse && upgraded.source == source);
    CHECK(upgraded.previous == first.current && upgraded.desktop() == first.desktop());
    CHECK(Store::Job(update,Store::Action::Update).installedVersion({}) == "2");
    CHECK(!installUpdate(update,{},{},fetch).ok);
    CHECK(apply({Change::Rollback,upgraded}).isEmpty());
    monitor = {};
    addInstalled(monitor);
    checkUpdates(monitor,{},fetch);
    CHECK(installUpdate(monitor.apps.first(),{},{},fetch).ok);
    CHECK(lookup(target.id).current.digest == expected);
    // A repackaged release should not keep prompting after version verification.
    for (bool zsync : {false,true}) {
        auto url = QString("https://example.org/demo.AppImage") + (zsync ? ".zsync" : "");
        CHECK(apply({Change::Configure,lookup(target.id),{},false,url}).isEmpty());
        QByteArray rebuilt = two + QByteArray(4096,0);
        Fetch changedFile = [&](const Transfer &request) -> Response {
            if (request.file) request.file->write(rebuilt);
            if (request.file || request.head) return {{},rebuilt.size()};
            auto sha = QCryptographicHash::hash(rebuilt,QCryptographicHash::Sha1).toHex();
            return {"zsync: 0.6.2\nLength: "+QByteArray::number(rebuilt.size())+
                    "\nSHA-1: "+sha+"\nURL: demo.AppImage\n\n"};
        };
        Store::Catalog before,after;
        addInstalled(before);
        checkUpdates(before,{},changedFile);
        CHECK(before.pendingUpdates().size() == 1);
        CHECK(!installUpdate(before.apps.first(),{},{},changedFile).ok);
        CHECK(lookup(target.id).current.digest == expected);
        addInstalled(after);
        after.retainUpdates(before,false,{},{});
        CHECK(after.pendingUpdates().isEmpty());
        checkUpdates(after,{},changedFile);
        CHECK(after.pendingUpdates().isEmpty());
        const auto refused = rebuilt;
        if (zsync) rebuilt[340] = 'x';
        else rebuilt.append('x');
        checkUpdates(after,{},changedFile);
        CHECK(after.pendingUpdates().size() == 1);
        rebuilt = refused;
        CHECK(apply({Change::Configure,lookup(target.id),{},false,url}).isEmpty());
        CHECK(!resolve(lookup(target.id),changedFile).offer.url.isEmpty());
    }
    CHECK(apply({Change::Remove,lookup(target.id)}).isEmpty());
    CHECK(writeFile(file,one));
    CHECK(apply({Change::Install,target,review,true,source}).isEmpty());
    first = lookup(target.id);
    CHECK(writeFile(file,two));
    CHECK(apply({Change::Replace,first,next}).isEmpty());
    auto second = lookup(target.id);
    CHECK(launcher.open(QIODevice::ReadOnly));
    CHECK(launcher.readAll().contains("Icon=application-x-executable"));
    launcher.close();
    CHECK(second.current.digest == next.image.digest && !second.current.withoutFuse);
    CHECK(second.previous.digest == first.current.digest && second.previous.withoutFuse);
    CHECK(!apply({Change::Remove,first}).isEmpty());
    CHECK(apply({Change::Rollback,second}).isEmpty());
    auto restored = lookup(target.id);
    CHECK(restored.source == source);
    CHECK(apply({Change::Configure,restored,{},false,QString()}).isEmpty());
    restored = lookup(target.id);
    CHECK(restored.source && restored.source->isEmpty());
    CHECK(restored.current.digest == first.current.digest && restored.current.withoutFuse);
    CHECK(copyDigest(restored.path()) == first.current.digest);
    CHECK(!apply({Change::Remove,Entry{"../external"}}).isEmpty());
    CHECK(writeFile(first.desktop(),"edited"));
    CHECK(!apply({Change::Remove,restored}).isEmpty() && QFileInfo(first.path()).exists());
    CHECK(writeFile(first.desktop(),generated));
    auto profile = first.path()+".home";
    CHECK(QDir().mkdir(profile) && writeFile(profile+"/settings","keep"));
    CHECK(apply({Change::Remove,restored}).isEmpty());
    CHECK(installed().isEmpty() && !QFileInfo::exists(first.desktop()));
    CHECK(!QFileInfo::exists(icon));
    CHECK(!QFileInfo::exists(first.path()) && !QFileInfo::exists(second.path()));
    CHECK(QFileInfo::exists(profile+"/settings") && copyDigest(file) == next.image.digest);
    // Recovery must work on a fresh inventory after a file was moved or an
    // earlier removal stopped before it could retire the record.
    for (int scenario = 0; scenario < 6; ++scenario) {
        Entry test{newId()};
        CHECK(writeFile(file,one) && apply({Change::Install,test,review,true,source}).isEmpty());
        const auto original = lookup(test.id);
        CHECK(writeFile(file,two) && apply({Change::Replace,original,next}).isEmpty());
        const auto active = lookup(test.id);
        if (scenario == 0) {
            CHECK(QFile::remove(original.path()));
            CHECK(apply({Change::Configure,lookup(test.id),{},false,QString()}).isEmpty());
            CHECK(lookup(test.id).previous.digest.isEmpty());
            CHECK(writeFile(file,one) && apply({Change::Replace,lookup(test.id),review,true}).isEmpty());
            CHECK(lookup(test.id).previous == active.current);
        } else if (scenario == 1) {
            CHECK(QFile::remove(active.path()));
            CHECK(apply({Change::Rollback,lookup(test.id)}).isEmpty());
            auto back = lookup(test.id);
            CHECK(back.current == original.current && back.previous.digest.isEmpty() && back.source == source);
        } else if (scenario == 2) {
            CHECK(QFile::remove(active.desktop()) && QFile::remove(active.path()));
        } else if (scenario == 3) {
            CHECK(QFile::remove(original.path()) && writeFile(original.path(),"changed"));
            CHECK(!apply({Change::Remove,lookup(test.id)}).isEmpty());
            CHECK(QFileInfo::exists(active.path()) && QFileInfo::exists(active.desktop()));
            CHECK(QFile::remove(original.path()) && QFile::link(active.path(),original.path()));
            CHECK(!apply({Change::Remove,lookup(test.id)}).isEmpty());
            CHECK(QFile::remove(original.path()));
        } else if (scenario == 4) {
            CHECK(QFile::remove(original.path()));
            CHECK(writeFile(file,one) && apply({Change::Replace,lookup(test.id),review,true}).isEmpty());
            CHECK(lookup(test.id).current == original.current);
        } else {
            CHECK(QFile::remove(active.path()));
            CHECK(lookup(test.id).currentMissing);
            CHECK(apply({Change::Replace,lookup(test.id),next}).isEmpty());
            CHECK(lookup(test.id).current == active.current && lookup(test.id).previous == original.current);
        }
        CHECK(apply({Change::Remove,lookup(test.id)}).isEmpty());
        CHECK(lookup(test.id).id.isEmpty() && !QFileInfo::exists(active.desktop()));
        CHECK(!QFileInfo::exists(QFileInfo(active.path()).absolutePath()));
    }
    // A trusted test executable exercises the launch contract without a mount.
    auto proof = home.filePath("proof");
    qputenv("KOI_TEST_PROOF",proof.toUtf8());
    qputenv("TARGET_APPIMAGE","unrelated");
    QFile self(app.applicationFilePath());
    CHECK(self.open(QIODevice::ReadOnly));
    CHECK(writeFile(file,self.readAll()));
    review.image.digest = copyDigest(file);
    review.image.bytes = QFileInfo(file).size();
    target.id = newId();
    CHECK(apply({Change::Install,target,review,true}).isEmpty());
    auto error = launch(target.id);
    if (!error.isEmpty()) qWarning() << error;
    CHECK(error.isEmpty() && QFile::remove(proof));
    QProcess menu;
    menu.setProcessEnvironment(QProcessEnvironment::systemEnvironment());
    menu.start(app.applicationDirPath()+"/koi-store",{"--launch-appimage",target.id});
    CHECK(menu.waitForFinished(8000) && menu.exitCode() == 0 && QFile::remove(proof));
    auto path = lookup(target.id).path();
    CHECK(QFile::remove(path) && writeFile(path,"changed"));
    CHECK(!launch(target.id).isEmpty() && !QFileInfo::exists(proof));
    return 0;
}
