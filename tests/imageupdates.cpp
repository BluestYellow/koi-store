#include "imageupdates.h"
#include "updatepolicy.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include "appimage.h"
#include <QCoreApplication>
#include <QDebug>
#include <QTemporaryFile>
#include <elf.h>
#include <cstring>

using namespace Store::Image;
#define CHECK(x) do { if (!(x)) { qCritical() << __LINE__ << #x; return 1; } } while (false)

static QString embedded(QByteArray hint, bool invalid = false) {
    QTemporaryFile file;
    if (!file.open()) return {};
    Elf64_Ehdr h{};
    memcpy(h.e_ident,"\177ELF\2\1\1\0AI\2",11);
    h.e_type = ET_EXEC;
    h.e_machine = EM_X86_64;
    h.e_ehsize = sizeof(h);
    h.e_shoff = 1024;
    h.e_shnum = 3;
    h.e_shstrndx = 1;
    h.e_shentsize = sizeof(Elf64_Shdr);
    Elf64_Shdr sections[3]{};
    sections[1].sh_type = SHT_STRTAB;
    sections[1].sh_offset = 64;
    sections[1].sh_size = 11;
    sections[2].sh_name = 1;
    sections[2].sh_type = SHT_PROGBITS;
    sections[2].sh_offset = invalid ? UINT64_MAX : 128;
    sections[2].sh_size = hint.size()+1;
    QByteArray bytes(1312,0);
    memcpy(bytes.data(),&h,sizeof(h));
    memcpy(bytes.data()+64,"\0.upd_info\0",11);
    memcpy(bytes.data()+128,hint.data(),hint.size());
    memcpy(bytes.data()+1024,sections,sizeof(sections));
    memcpy(bytes.data()+1216,"hsqs",4);
    bytes[1229] = 16;
    bytes[1244] = 4;
    bytes[1256] = 96;
    if (file.write(bytes) != bytes.size() || !file.flush()) return {};
    return updateHint(file.fileName());
}

int main(int argc,char **argv) {
    QCoreApplication application(argc,argv);
    const QByteArray github = "gh-releases-zsync|localsend|localsend|latest|LocalSend-*-linux-x86-64.AppImage.zsync";
    CHECK(embedded(github) == "https://github.com/localsend/localsend/releases/latest/download/LocalSend-*-linux-x86-64.AppImage");
    CHECK(embedded(github,true).isEmpty());
    CHECK(embedded("zsync|https://downloads.example.org/app.AppImage.zsync") == "https://downloads.example.org/app.AppImage.zsync");
    CHECK(embedded("zsync|file:///tmp/test.zsync").isEmpty());
    CHECK(embedded("gh-releases-zsync|org|repo|latest|../app.AppImage.zsync").isEmpty());
    CHECK(validSource("https://github.com/example/tool"));
    CHECK(validSource("https://cdn.example.org/latest.AppImage"));
    for (const auto &s : {"http://example.org/latest.AppImage","https://127.0.0.1/a.AppImage",
                          "https://user:pass@example.org/t.AppImage","https://example.org:1234/a.AppImage",
                          "https://example.org/a.AppImage#secret","https://example.org/a.AppImage?token=test",
                          "https://github.com/user/../repo","https://example.org/dir/*"}) CHECK(!validSource(s));
    CHECK(!publicAddress("127.0.0.1") && !publicAddress("::1") && !publicAddress("::ffff:10.1.2.3"));
    CHECK(!publicAddress("169.254.169.254") && !publicAddress("fc00::2") && publicAddress("1.1.1.1"));
    CHECK(!allowedRedirect(QUrl("https://example.org/file"),QUrl("https://other.org/file")));
    CHECK(!allowedRedirect(QUrl("https://example.org/file"),QUrl("http://example.org/file")));
    CHECK(allowedRedirect(QUrl("https://github.com/o/r/releases/download/v2/a.AppImage"),
                          QUrl("https://release-assets.githubusercontent.com/a?sig=download")));
    Entry entry{newId()};
    entry.current = {"Demo","1.0",QString(64,'a'),false,true,true,4096};
    entry.source = embedded(github);
    const QString digest(64,'b');
    const QJsonObject asset{{"name","LocalSend-2.0-linux-x86-64.AppImage"},{"size",12345},
                            {"digest","sha256:"+digest}};
    QJsonObject release{{"tag_name","v2.0"},{"assets",QJsonArray{asset}}};
    int requests = 0;
    Fetch fetch = [&](const Transfer &request) -> Response {
        ++requests;
        if (request.url.toString() != "https://api.github.com/repos/localsend/localsend/releases/latest") return {};
        return {QJsonDocument(release).toJson()};
    };
    Store::App app;
    app.id = entry.id;
    app.name = entry.current.name;
    app.installed = app.graphical = true;
    app.version = entry.current.version;
    app.source = Store::Source::AppImage;
    app.image = std::make_shared<Entry>(entry);
    Store::Catalog catalog;
    catalog.apps << app;
    catalog.prepareIndex();
    CHECK(catalog.pendingUpdates().isEmpty());
    checkUpdates(catalog,{},fetch);
    CHECK(requests == 1 && catalog.checkedSource(app.source));
    auto pending = catalog.pendingUpdates();
    CHECK(pending.size() == 1 && pending[0].next == "2.0" && pending[0].updateBytes == 12345);
    CHECK(pending[0].image->offer.sha256 == digest && catalog.canUpdate(pending[0]));
    CHECK(Store::scheduleUpdates(catalog,true,false).manual == 1);
    CHECK(Store::scheduleUpdates(catalog,true,false).automatic.isEmpty());
    Store::Catalog reload;
    reload.apps << app;
    reload.retainUpdates(catalog,false,{},{});
    CHECK(reload.apps.first().next == "2.0" && reload.canUpdate(reload.apps.first()));
    release["assets"] = QJsonArray{asset,asset};
    checkUpdates(reload,{},fetch);
    reload.retainUpdates(catalog,true,{},{});
    CHECK(reload.incomplete.contains(app.source) && reload.pendingUpdates().isEmpty());
    release["assets"] = QJsonArray{asset};
    for (auto tag : {"v0.9","v1.0"}) {
        release["tag_name"] = tag;
        checkUpdates(catalog,{},fetch);
        CHECK(catalog.pendingUpdates().isEmpty());
    }
    auto offered = [&](const QString &installed,const QString &tag) {
        entry.current.version = installed;
        release["tag_name"] = tag;
        return !resolve(entry,fetch).offer.url.isEmpty();
    };
    CHECK(!offered("2.0.0-beta","v1.9.0"));
    CHECK(!offered("2.0.0+build1","v1.9.0"));
    CHECK(!offered("2.0.0+build1","v2.0+build2"));
    CHECK(!offered("2.0.0","v2.0.0-rc.2"));
    CHECK(!offered("2.0-rc.10","v2.0.0-rc.2"));
    CHECK(offered("2.0-rc.2","v2.0.0-rc.10"));
    CHECK(offered("v2.0.0-beta","v2.0.0"));
    CHECK(!offered("release-current","v1.9"));
    entry.current.version = "1.0";
    entry.source = QString();
    app.image = std::make_shared<Entry>(entry);
    reload.apps = {app};
    requests = 0;
    checkUpdates(reload,{},fetch);
    reload.retainUpdates(catalog,false,{},{});
    CHECK(!requests && !reload.apps.first().image->checked && reload.pendingUpdates().isEmpty());
    entry.source = "https://example.org/demo.AppImage.zsync";
    QByteArray target = "demo-2.AppImage";
    auto zsync = [&](const Transfer &) -> Response {
        return {"zsync: 0.6.2\nLength: 5000\nSHA-1: "+QByteArray(40,'d')+"\nURL: "+target+"\n\nbinary"};
    };
    auto result = resolve(entry,zsync);
    CHECK(result.error.isEmpty() && result.offer.url == "https://example.org/demo-2.AppImage" && result.offer.bytes == 5000);
    target = "https://unrelated.example/demo.AppImage";
    CHECK(!resolve(entry,zsync).error.isEmpty());
    entry.source = "https://example.org/demo.AppImage";
    auto direct = [](const Transfer &t) -> Response { return {{},t.head ? 9999 : 0,"tag"}; };
    CHECK(resolve(entry,direct).offer.bytes == 9999);
    CHECK(!resolve(entry,[](const Transfer &) -> Response { return {}; }).error.isEmpty());
    return 0;
}
