#include "updatepolicy.h"
#include "appimage.h"
#include "store.h"
#include "packagepolicy.h"
#include "brewsetup.h"
#include "activity.h"
#include "sources.h"
#include "removal.h"
#include "ratings.h"
#include "discovercache.h"
#include "flathub.h"
#include <QBuffer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QCoreApplication>
#include <QTranslator>
#include "i18n.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <iostream>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#include <stdexcept>

using namespace Store;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (0)

static void put(const QString &path, const QByteArray &content) {
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly));
    CHECK(f.write(content) == content.size());
}

static void verifyPreviews() {
    {
        QTemporaryDir config;
        CHECK(config.isValid());
        const auto root = config.path();
        const auto path = root + "/autostart/org.koi.Store.Monitor.desktop";
        CHECK(!setMonitorStartup({},true) && !setMonitorStartup("relative",true));
        CHECK(setMonitorStartup(root,false) && !QFile::exists(path));
        CHECK(setMonitorStartup(root,true) && setMonitorStartup(root,true));
        QFile entry(path);
        CHECK(entry.open(QIODevice::ReadOnly) && entry.readAll().contains("Exec=koi-store --background"));
        entry.close();
        CHECK(setMonitorStartup(root,false) && !QFile::exists(path));
        put(path,"[Desktop Entry]\nHidden=true\n");
        CHECK(!setMonitorStartup(root,true) && setMonitorStartup(root,false));
        CHECK(entry.open(QIODevice::ReadOnly) && entry.readAll().contains("Hidden=true"));
        entry.close();
        CHECK(entry.rename(root + "/override"));
        CHECK(QFile::link(root + "/override",path));
        CHECK(!setMonitorStartup(root,true) && setMonitorStartup(root,false) && QFileInfo(path).isSymLink());
    }
    CHECK(Policy::protectRemoval("apt",false,false));
    CHECK(Policy::protectRemoval("cutefish-compositor",false,false));
    CHECK(Policy::protectRemoval("other",true,false) && Policy::protectRemoval("other",false,true));
    CHECK(!Policy::protectRemoval("cutefish-example",false,false));
    CHECK(Policy::storage("firefox-esr").legacyHome == ".mozilla/firefox");
    CHECK(Policy::storage("example").profile == "example" && Policy::storage("example").legacyHome.isEmpty());
    {
        App normal,security;
        normal.id = "example";
        normal.installed = true;
        normal.next = "2";
        security = normal;
        security.id = "other";
        security.securityArchive = true;
        Catalog updates;
        updates.apps = {normal,security};
        CHECK(updates.pendingUpdates().first().id == "other");
        CHECK(normal.updateCategory() == "Package" && security.updateCategory().contains("security"));
    }
    {
        Catalog items;
        App app,tool;
        app.id = "editor-ui";
        app.graphical = true;
        tool.id = "editor";
        tool.summary = "Plain text utility";
        items.apps = {app,tool};
        const auto matches = items.search(Filter::Discover,"editor");
        CHECK(items.search(Filter::Debian,"EDITOR text") == QList<int>{1});
        CHECK(items.search(Filter::Discover,"plain UTILITY") == QList<int>{1});
        const auto groups = items.groupResults(matches);
        CHECK(matches.first() == 1 && groups.applications == QList<int>{0} && groups.tools == QList<int>{1});
        App library;
        library.id = "libeditor1";
        library.summary = "Shared library for editing";
        items.apps << library;
        const auto mixed = items.groupResults(items.search(Filter::Discover,"editor"));
        CHECK(mixed.tools == QList<int>{1} && mixed.libraries == QList<int>{2});
    }
    {
        App estimated;
        CHECK(estimated.toolkitEstimate().isEmpty());
        estimated.toolkit = Toolkit::Qt6;
        CHECK(estimated.toolkitEstimate() == "Likely Qt 6");
    }
    {
        App x,y;
        x.installed = y.installed = x.graphical = y.graphical = true;
        x.name = "Editor 10";
        y.name = "editor 2";
        Catalog installed;
        installed.apps = {x,y};
        CHECK(installed.search(Filter::Installed,{}).first() == 1);
    }
    setOnlineExtras(false);
    CHECK(!onlineExtras() && fetchCatalogData(QUrl(ratingsUrl)).isEmpty());
    CHECK(fetchCatalogData(QUrl("https://flathub.org/api/v2/appstream/org.example.Test")).isEmpty());
    setOnlineExtras(true);
    CHECK(onlineExtras());
    CHECK(!debianPlan(App{}).blocked.isEmpty());
    {
        Catalog suite;
        App package;
        package.id = "office-suite";
        suite.apps << package;
        const int first = suite.addComponent(0,"org.example.Writer.desktop");
        suite.apps[first].summary = "Writer";
        const int second = suite.addComponent(0,"org.example.Calc");
        CHECK(first != second && suite.apps[second].summary.isEmpty());
        suite.apps[first].desktop = "/usr/share/applications/writer.desktop";
        CHECK(suite.apps[first].componentId() == "org.example.Writer");
        CHECK(suite.apps[first].key() != suite.apps[second].key());
        CHECK(suite.apps[first].updateId() == suite.apps[second].updateId());
    }
    {
        auto read = [](Catalog &part) {
            part.apps.append(App{});
            part.confirmedUpdates = {Source::Flatpak,Source::Apt,Source::Brew};
        };
        QList<int> sizes;
        auto all = readSources(read,read,read,[&](Catalog partial) {
            CHECK(partial.indexedSize == partial.apps.size());
            sizes.append(partial.apps.size());
        });
        CHECK(sizes == QList<int>({1,2}) && all.apps.size() == 3);
        auto unavailable = [](Catalog &part) { part.warnings << "Offline"; };
        auto mixed = readSources(read,read,unavailable);
        CHECK(mixed.checkedSource(Source::Flatpak) && mixed.checkedSource(Source::Apt));
        CHECK(!mixed.checkedSource(Source::Brew) && !mixed.warnings.isEmpty());
        CHECK(!readSources(unavailable,read,read).checkedSource(Source::Flatpak));
        auto brokenApt = readSources(read,unavailable,read);
        CHECK(!brokenApt.checkedSource(Source::Apt) && brokenApt.apps.size() == 2);
        const auto down = readSources(unavailable,unavailable,unavailable);
        CHECK(down.incomplete.size() == 3 && down.warnings.size() == 3);
    }
    CHECK(run("/usr/bin/sleep",{"2"},20).text.contains("timed out"));
    CHECK(run("/usr/bin/true",{},-1).ok);
    InstallPlan reviewed;
    reviewed.checked = true;
    reviewed.operations = {"install|editor;1;amd64;repo","update|lib;2;amd64;repo"};
    CHECK(reviewed.matches({reviewed.operations.last(),reviewed.operations.first()}));
    CHECK(!reviewed.matches({reviewed.operations.first()}));
    CHECK(!reviewed.matches({reviewed.operations.first(),"update|lib;3;amd64;repo"}));
    CHECK(!reviewed.matches(reviewed.operations + QStringList{"install|extra;1;amd64;repo"}));
    const auto data = controlFields("Package: example\nArchitecture: amd64\nVersion: 3.1\n"
        "Description-en: A utility\n First line\n continued\n .\n Next paragraph\n"
        "Installed-Size: 2500\nSize: 1500000\nPre-Depends: main\nDepends: liba,\n libb | libc\n"
        "Homepage: file:///tmp/unsafe\n\nPackage: wrong\n");
    const auto p = debianPreview(data);
    CHECK(data.value("Package") == "example");
    CHECK(p.about == "First line continued\nNext paragraph");
    CHECK(p.summary == "A utility" && p.version == "3.1");
    CHECK(p.installedSize.simplified() == "2.6 MB" && p.downloadSize.simplified() == "1.5 MB");
    CHECK(p.dependencies == "main, liba, libb | libc" && p.homepage.isEmpty());
    CHECK(debianPreview({{"Installed-Size","-1"}}).installedSize.isEmpty());

    App app;
    app.id = data.value("Package");
    app.arch = data.value("Architecture");
    app.version = data.value("Version");
    auto candidate = p;
    candidate.plan.checked = true;
    candidate.plan.additional = {"liba"};
    candidate.plan.downloadTotal = "3.2 MB";
    {
        class FixtureTranslator final : public QTranslator {
        public:
            bool isEmpty() const override { return false; }
            QString translate(const char *context,const char *source,const char *,int) const override {
                if (qstrcmp(context,"Koi") != 0) return {};
                if (qstrcmp(source,"Nothing selected") == 0) return "No packages selected";
                if (qstrcmp(source,"Read your home folder") == 0) return "View personal files";
                if (qstrcmp(source,"Architecture") == 0) return "Processor type";
                if (qstrcmp(source,"Remove") == 0) return "Uninstall";
                return {};
            }
        } translator;
        CHECK(QCoreApplication::installTranslator(&translator));
        const auto localized = candidate.review(app);
        CHECK(localized.facts.contains({"Processor type",app.arch}));
        CHECK(localized.technical.contains({"Package ID",app.id}));
        CHECK(Koi::tr("Remove") == "Uninstall");
        CHECK(Job(app,Action::Remove).verb() == "Remove");
        CHECK(updateSize({}) == "No packages selected");
        Preview access;
        readPermissions(access,"org.example.Player","[Application]\nname=org.example.Player\n[Context]\nfilesystems=home:ro;\n");
        CHECK(access.files.contains("View personal files"));
        CHECK(QCoreApplication::removeTranslator(&translator));
    }
    const auto apt = candidate.review(app);
    CHECK(apt.facts.contains({"Version",app.version}) && apt.facts.contains({"Architecture",app.arch}));
    CHECK(!apt.facts.contains({"Est. download","3.2 MB"}) && apt.facts.contains({"Package size",p.downloadSize}));
    CHECK(candidate.installation(app).download == "3.2 MB");
    CHECK(candidate.installation(app).caution.isEmpty() && apt.technical.contains({"Package ID",app.id}));
    app.source = Source::File;
    const auto file = candidate.review(app,QString(64,'b'));
    CHECK(file.facts.contains({"File size",p.downloadSize}) && file.facts.contains({"Version",app.version}));
    CHECK(!candidate.installation(app).caution.isEmpty() && file.technical.contains({"SHA-256",QString(64,'b')}));
    CHECK(candidate.canInstall());
    candidate.plan.blocked = "Unsafe plan";
    CHECK(!candidate.canInstall());
    app.source = Source::Apt;
    app.installed = true;
    auto installed = p.review(app);
    CHECK(installed.facts.contains({"Installed",app.version}) && !installed.facts.contains({"Download",p.downloadSize}));

    Preview download;
    download.downloadSize = "5.5 MB";
    download.runtime = {"GNOME Platform 51","435.0 MB","1.1 GB"};
    CHECK(download.estimatedDownload().simplified() == "440.5 MB");
    App flatpak;
    flatpak.source = Source::Flatpak;
    flatpak.id = "org.example.Editor";
    flatpak.arch = "x86_64";
    flatpak.scope = "system";
    flatpak.origin = "flathub";
    download.summary = "Text editor";
    download.license = "MIT";
    const auto page = download.review(flatpak);
    const auto confirmation = download.installation(flatpak);
    CHECK(page.summary == download.summary && page.facts.contains({"License","MIT"}));
    CHECK(!page.source.contains("all users",Qt::CaseInsensitive) && confirmation.scope.contains("all users"));
    CHECK(page.facts.contains({"App download","5.5 MB"}) && !page.facts.contains({"Est. download",confirmation.download}));
    CHECK(!confirmation.caution.isEmpty());
    CHECK(confirmation.download.simplified() == "440.5 MB");
    CHECK(confirmation.note.contains("GNOME Platform 51") && confirmation.note.contains("435.0 MB"));
    CHECK(page.facts.contains({"Architecture",flatpak.arch}));
    download.runtime.downloadSize = "500 kB";
    CHECK(download.estimatedDownload().simplified() == "6.0 MB");
    download.downloadSize = "185 bytes";
    download.runtime.downloadSize = "1 byte";
    CHECK(download.estimatedDownload().simplified() == "186 bytes");
    download.runtime.downloadSize = "unknown";
    CHECK(download.estimatedDownload().isEmpty());
    download.runtime.installed = true;
    CHECK(download.estimatedDownload() == download.downloadSize);
    CHECK(download.installation(flatpak).note.isEmpty());
    download.runtime.installed = false;
    download.runtime.downloadSize = "435.0 MB";
    download.downloadSize.clear();
    CHECK(download.estimatedDownload().isEmpty());

    Preview project;
    const auto json = R"({
        "id":"org.example.App", "summary":"Text utility", "developer_name":"Example",
        "description":"<p>Write documents.</p>", "project_license":"MIT",
        "urls":{"homepage":"https://example.org/"},
        "metadata":{"flathub::verification::verified":true},
        "content_rating_details":{"en_US":{"minimumAge":3,"contentRatingSystem":"ESRB"}},
        "screenshots":[{"sizes":[{"width":"624","src":"https://dl.flathub.org/media/app.png"},
            {"width":"900","src":"https://dl.flathub.org.evil.example/media/app.png"}]}],
        "releases":[{"version":"3.0","type":"development"},{"version":"2.0","type":"stable",
                     "timestamp":"1704067200","description":"<p>Faster search.</p>"}]})";
    CHECK(!applyFlathub(project,"different",json) && project.summary.isEmpty());
    CHECK(applyFlathub(project,"org.example.App",json));
    CHECK(project.age == "3+ (ESRB)");
    CHECK(project.verified && project.about == "Write documents." && project.license == "MIT");
    CHECK(project.version.isEmpty() && project.release == "2.0" && project.date == "Jan 1, 2024");
    CHECK(project.notes == "Faster search." && project.images.size() == 1);
    CHECK(project.images.front().host() == "dl.flathub.org" && project.homepage.host() == "example.org");
    CHECK(fetchCatalogData(QUrl("file:///tmp/unsafe")).isEmpty());
    CHECK(fetchCatalogData(QUrl("https://example.org/media/outside.png")).isEmpty());
    const auto metadata = "[Application]\nname=org.example.App\n[Context]\n"
        "shared=network;ipc;\nsockets=cups;\nfilesystems=!host;home:ro;xdg-download;xdg-music:ro;\n"
        "[Session Bus Policy]\norg.freedesktop.Flatpak=talk\n";
    const auto delta = permissionDiff("org.example.App",metadata,
        "[Application]\nname=org.example.App\n[Context]\nsockets=pulseaudio;\n");
    CHECK(delta.contains("Added") && delta.contains("pulseaudio") && delta.contains("Audio and microphone") && delta.contains("Removed"));
    const auto changed = comparePermissions("org.example.App",
        QString(metadata) + "[Environment]\nTOKEN=old\n",QString(metadata) + "[Environment]\nTOKEN=secret\n");
    CHECK(changed.verified && changed.changed && changed.text.contains("TOKEN") && !changed.text.contains("secret"));
    CHECK(permissionDiff("bad",metadata,metadata).contains("unavailable"));
    CHECK(permissionDiff("org.example.App",metadata,metadata).startsWith("No changes"));
    const QString header = "[Application]\nname=org.example.App\n";
    const auto files = header + "[Context]\nfilesystems=";
    for (const auto &pair : {QString("home;!~;"),QString("home/;!~/;"),
                             QString("home/Documents;!~/Documents/;"),QString("/tmp/./a;!/tmp//a;")}) {
        const auto reversed = pair.section(';',1,1) + ";" + pair.section(';',0,0) + ";";
        CHECK(!comparePermissions("org.example.App",files + pair,files + reversed).verified);
    }
    const auto reordered = comparePermissions("org.example.App",files + "xdg-documents;~/work;",
                                              files + "~/work;xdg-documents;");
    CHECK(reordered.verified && reordered.changed);
    Preview homeAccess;
    readPermissions(homeAccess,"org.example.App",files + "~/:ro;");
    CHECK(homeAccess.broadAccess && homeAccess.files.contains("Read your home folder"));
    for (auto field : {"[Context]\nfilesystems=home;\\q;\n", "[Context]\nsockets=wayland;\\q;\n",
                       "[Context]\nfilesystems=/tmp/../;\n", "[Context]\nfilesystems=~/work/../;\n",
                       "[Context]\nunset-environment=bad=name;\n",
                       "[Environment]\nLANG=\\q\n", "[USB Devices]\nenumerable-devices=\\q;\n",
                       "[System Bus Policy]\norg.example.Test=invalid\n",
                       "[Context]\nshared=network;\nshared=ipc;\n"}) {
        const auto invalid = header + field;
        CHECK(!comparePermissions("org.example.App",invalid,invalid).verified);
        CHECK(!comparePermissions("org.example.App",metadata,invalid).verified);
        CHECK(!comparePermissions("org.example.App",invalid,metadata).verified);
    }
    const auto escaped = header + "[Context]\nfilesystems=/tmp/a\\;b;\n";
    const auto pathChange = comparePermissions("org.example.App",header,escaped);
    CHECK(pathChange.verified && pathChange.changed && pathChange.text.contains("/tmp/a;b"));
    Preview parsed;
    readPermissions(parsed,"org.example.App",metadata);
    CHECK(!parsed.permissions.isEmpty() && parsed.broadAccess);
    readPermissions(parsed,"org.example.App",header + "[Context]\nshared=network;\nfilesystems=home;\\q;\n");
    CHECK(parsed.accessLevel() == "Access unknown" && parsed.permissions.isEmpty());
    CHECK(parsed.accessSummary().isEmpty() && !parsed.broadAccess);
    readPermissions(parsed,"org.example.App",escaped);
    CHECK(parsed.files.size() == 1 && parsed.files.first().startsWith("/tmp/a;b"));
    readPermissions(parsed,"org.example.App",header);
    CHECK(!parsed.permissions.isEmpty() && parsed.accessSummary().isEmpty());
    readPermissions(project,"different",metadata);
    CHECK(project.permissions.isEmpty());
    readPermissions(project,"org.example.App",metadata);
    CHECK(project.access.contains("Network") && project.access.contains("Printing"));
    CHECK(project.files.contains("Read your home folder") && !project.files.contains("Read and change host files"));
    CHECK(project.files.contains("Music folder (read only)"));
    CHECK(project.systemAccess.contains("Run commands outside the sandbox"));
    CHECK(!project.installation(flatpak).caution.isEmpty());
    Preview player;
    readPermissions(player,"org.example.App","[Application]\nname=org.example.App\n[Context]\nsockets=pulseaudio;\n");
    CHECK(player.installation(flatpak).caution.isEmpty() && player.access.contains("Audio and microphone"));
}

static void verifyFlathub(const QString &cache) {
    const auto remotes = flathubRemotes("flathub\thttps://example.org/repo/\n"
        "off\thttps://dl.flathub.org/repo/\tdisabled\n"
        "alias\thttps://dl.flathub.org/repo/\nlegacy\thttps://flathub.org/repo\n"
        "other\thttps://dl.flathub.org.example.com/repo/\nbeta\thttps://flathub.org/beta-repo/");
    CHECK(remotes.size() == 2 && remotes.contains("alias") && remotes.contains("legacy"));
    const auto dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/flathub";
    CHECK(dir.startsWith(cache + "/") && QDir().mkpath(dir));
    const QString id = "org.example.Editor";
    const auto path = dir + "/" + id + ".json";
    CHECK(loadFlathubListing(id,true).icon.isNull());
    QBuffer buffer;
    QImage icon(64,64,QImage::Format_ARGB32);
    icon.fill(Qt::blue);
    CHECK(buffer.open(QIODevice::WriteOnly) && icon.save(&buffer,"PNG"));
    QJsonObject record{{"id","wrong"},{"summary","Edit  documents"},{"png",QString::fromLatin1(buffer.data().toBase64())}};
    put(path,QJsonDocument(record).toJson());
    CHECK(loadFlathubListing(id,true).summary.isEmpty());
    record["id"] = id;
    put(path,QJsonDocument(record).toJson());
    const auto cached = loadFlathubListing(id,true);
    CHECK(cached.summary == "Edit documents" && cached.icon.size() == QSize(64,64));
    CHECK(cached.icon.pixelColor(0,0) == Qt::blue);
    Catalog catalog;
    App app;
    app.id = id;
    app.source = Source::Flatpak;
    app.flathub = true;
    catalog.apps << app;
    DiscoverPicks picks;
    picks.local.append(RatedApp{0,{}});
    const auto today = QDate::currentDate();
    const auto snapshot = dir + "/discover.json";
    const auto first = DiscoverCache::capture(catalog,picks,today);
    CHECK(first.listings.value(id).icon == cached.icon);
    CHECK(first.save(snapshot));
    const auto warm = DiscoverCache::read(snapshot,today);
    CHECK(warm.listings.value(id).icon == cached.icon);
    record["png"] = "not a PNG";
    put(path,QJsonDocument(record).toJson());
    CHECK(loadFlathubListing(id,true).icon.isNull());
    CHECK(loadFlathubListing("../unsafe",true).summary.isEmpty());
    QTemporaryDir root;
    CHECK(root.isValid());
    const auto previous = qgetenv("FLATPAK_USER_DIR");
    qputenv("FLATPAK_USER_DIR",root.path().toUtf8());
    const auto icons = root.filePath("appstream/fixture/x86_64/active/icons/128x128");
    CHECK(QDir().mkpath(icons) && icon.save(icons + "/" + id + ".png"));
    auto &remote = catalog.apps.first();
    remote.scope = "user";
    remote.origin = "fixture";
    remote.arch = "x86_64";
    const auto local = DiscoverCache::capture(catalog,picks,today);
    CHECK(local.listings.value(id).icon == cached.icon);
    CHECK(local.save(snapshot));
    CHECK(DiscoverCache::read(snapshot,today).listings.value(id).icon == cached.icon);
    remote.origin = "another";
    CHECK(DiscoverCache::capture(catalog,picks,today).listings.value(id).icon.isNull());
    if (previous.isNull()) qunsetenv("FLATPAK_USER_DIR");
    else qputenv("FLATPAK_USER_DIR",previous);
}

static void verifyRatings(const QString &cache) {
    const auto json = R"({
        "org.example.Editor":{"star1":0,"star2":0,"star3":1,"star4":0,"star5":9,"total":10},
        "org.example.Editor.desktop":{"star1":0,"star2":0,"star3":0,"star4":0,"star5":80,"total":80},
        "invalid":{"star1":-1,"star2":0,"star3":0,"star4":0,"star5":11,"total":10},
        "inconsistent":{"star1":0,"star2":0,"star3":0,"star4":0,"star5":10,"total":15}
    })";
    CHECK(parseRatings("bad json").isEmpty());
    auto ratings = parseRatings(json);
    CHECK(ratings.size() == 2);
    CHECK(ratings.value("org.example.Editor").distribution[4] == 9);
    const auto comments = reviewText(R"([{"app_id":"app","version":"1.2","description":"Helpful","rating":80},
        {"app_id":"other","description":"Unrelated","rating":100},{"rating":0,"description":"Invalid"}])","app");
    CHECK(comments.contains("1.2") && comments.contains("Helpful") && comments.contains("4.0"));
    CHECK(!comments.contains("Unrelated") && !comments.contains("Invalid"));
    CHECK(reviewText("bad data","app").contains("unavailable"));
    CHECK(fetchCatalogData(QUrl("https://odrs.gnome.org/1.0/reviews/api/ratings?app=example")).isEmpty());
    const auto dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    CHECK(dir.startsWith(cache + "/") && QDir().mkpath(dir));
    CHECK(loadRatings(false,true).isEmpty());
    put(dir + "/ratings.json",json);
    CHECK(loadRatings(false,true).size() == 2);

    Catalog catalog;
    auto add = [&](const QString &id) -> App & {
        App app;
        app.id = app.name = id;
        app.graphical = true;
        app.source = Source::Flatpak;
        app.ref = id + "/x86_64/stable";
        app.toolkit = Toolkit::Qt6;
        catalog.apps.append(app);
        return catalog.apps.last();
    };
    add("org.example.Editor").scope = "user";
    add("org.example.Editor").scope = "system";
    auto &deb = add("editor");
    deb.source = Source::Apt;
    deb.listing = std::make_shared<Listing>();
    deb.listing->component = "org.example.Editor.desktop";
    auto &other = add("viewer");
    other.source = Source::Apt;
    other.listing = std::make_shared<Listing>();
    other.listing->component = "org.example.Viewer";
    ratings.insert("org.example.Viewer.desktop",{4.8,50});
    auto &launcher = add("toolkit");
    launcher.source = Source::Apt;
    launcher.desktop = "/usr/share/applications/org.example.Low.desktop";
    launcher.installed = true;
    ratings.insert("org.example.Low",{4.5,300});
    add("New"); ratings.insert("New",{5,9});
    auto &gtk = add("Gtk");
    gtk.toolkit = Toolkit::Gtk4;
    gtk.listing = std::make_shared<Listing>();
    gtk.listing->categories = {"Photography"};
    add("Tool").graphical = false;
    add("Beta").ref = "Beta/x86_64/beta";
    add("Unrated");
    for (auto id : {"Gtk","Tool","Beta"}) ratings.insert(id,{5,100});
    sortCatalog(catalog);
    const QDate day(2026,12,31);
    const auto offlinePicks = discoverApps(catalog,{},day);
    CHECK(offlinePicks.local.size() == 4 && !offlinePicks.local.first().rating.count);
    CHECK(discoverApps(Catalog{},{},day).local.isEmpty());
    Catalog overlap;
    Ratings votes;
    for (int i = 0; i < 5; ++i) {
        App candidate;
        candidate.graphical = true;
        candidate.source = Source::Flatpak;
        candidate.id = "org.example.Test" + QString::number(i);
        candidate.ref = candidate.id + "/x86_64/stable";
        candidate.listing = std::make_shared<Listing>();
        candidate.listing->categories = {"Graphics","Education"};
        overlap.apps << candidate;
        votes.insert(candidate.id,{4.8,100-i});
    }
    const auto sections = discoverApps(overlap,votes,day);
    CHECK(sections.creative.size() == 4 && sections.work.size() == 1 && sections.work.first().index == 4);
    QTemporaryDir cacheDir;
    const auto path = cacheDir.filePath("discover.json");
    CHECK(DiscoverCache::capture(overlap,sections,day).save(path));
    const auto cached = DiscoverCache::read(path,day);
    CHECK(cached.rows.size() == 5 && cached.groups.work.size() == 1);
    CHECK(DiscoverCache::read(path,day.addDays(1)).rows.isEmpty());
    std::reverse(overlap.apps.begin(),overlap.apps.end());
    const auto resolved = cached.resolve(overlap);
    CHECK(resolved && resolved->work.first().index == 0 && resolved->creative.first().index == 4);
    overlap.apps[0].scope = "system";
    CHECK(!cached.resolve(overlap));
    put(path,"{broken");
    CHECK(DiscoverCache::read(path,day).rows.isEmpty());
    const auto mixed = discoverApps(catalog,ratings,day);
    CHECK(mixed.creative.size() == 1 && catalog.apps.at(mixed.creative.first().index).id == "Gtk");
    const auto empty = discoverQt6(catalog,{},day);
    CHECK(empty.top.isEmpty() && empty.daily.isEmpty());
    const auto picks = discoverQt6(catalog,ratings,day);
    CHECK(picks.top.size() == 1 && catalog.apps.at(picks.top[0].index).id == "toolkit");
    CHECK(picks.daily.size() == 2 && catalog.apps.at(picks.daily[0].index).id == "viewer");
    CHECK(catalog.apps.at(picks.daily[1].index).id == "org.example.Editor");
    CHECK(picks.daily[1].rating.count == 10 && picks.daily[1].rating.average == 4.8);

    add("Below"); ratings.insert("Below",{3.99,500});
    for (int i = 0; i < 9; ++i) {
        auto id = QString::number(i);
        add(id);
        ratings.insert(id,{4.0,i < 4 ? 100 : 99});
    }
    sortCatalog(catalog);
    const auto today = discoverQt6(catalog,ratings,day);
    const auto again = discoverQt6(catalog,ratings,day);
    const auto tomorrow = discoverQt6(catalog,ratings,day.addDays(1));
    auto indices = [](const QList<RatedApp> &entries) {
        QList<int> result;
        for (const auto &entry : entries) result.append(entry.index);
        return result;
    };
    CHECK(today.top.size() == 4 && today.daily.size() == 4 && tomorrow.daily.size() == 4);
    CHECK(indices(today.top) == indices(tomorrow.top));
    CHECK(indices(today.daily) == indices(again.daily));
    QSet<int> unique;
    for (const auto &app : today.top) {
        CHECK(app.rating.count >= 100 && app.rating.average >= 4.0);
        unique.insert(app.index);
    }
    for (const auto &app : today.daily + tomorrow.daily) {
        CHECK(app.rating.count >= 10 && app.rating.average >= 4.0);
        unique.insert(app.index);
    }
    CHECK(unique.size() == 12);
}

static void verifySources() {
    CHECK(appstreamId("appstream://org.example.App.desktop") == "org.example.App");
    CHECK(appstreamId("appstream:org.example.App") == "org.example.App");
    CHECK(appstreamId("appstream://--remove").isEmpty());
    CHECK(appstreamId("appstream://evil/../../x").isEmpty());
    Remote repo{"user","sample","https://example.org/apps.flatpakrepo"};
    CHECK(sourceArgs(repo,RemoteAction::Add).contains("--from"));
    CHECK(!sourceArgs(repo,RemoteAction::Remove).contains("--force"));
    CHECK(sourceArgs(repo,RemoteAction::Disable).contains("--user"));
    repo.name = "--unsafe";
    CHECK(sourceArgs(repo,RemoteAction::Remove).isEmpty());
    CHECK(!httpsSource("https://secret:password@example.org/repo"));
    QTemporaryDir config;
    put(config.filePath("sources.list"),"deb [signed-by=/etc/key] https://reader:secret@example.org/debian stable main\n");
    const auto ref = config.filePath("sample.flatpakref");
    put(ref,"[Flatpak Ref]\nName=org.example.Editor\nBranch=beta\nUrl=https://example.org/repo\n");
    auto selected = inspectFlatpak(ref);
    CHECK(selected.error.isEmpty() && selected.ref.endsWith("/beta") && selected.path != ref);
    CHECK(flatpakFileArgs(selected,"user").contains("--from"));
    CHECK(flatpakFileArgs(selected,"wrong").isEmpty());
    put(ref,"[Flatpak Ref]\nName=org.example.Editor\nUrl=file:///outside\n");
    CHECK(!inspectFlatpak(ref).error.isEmpty());
    const auto file = config.filePath("sample.flatpakrepo");
    put(file,"[Flatpak Repo]\nUrl=https://example.org/repo\nGPGKey=sample\n");
    auto source = inspectFlatpak(file);
    CHECK(source.error.isEmpty() && flatpakFileArgs(source,"system").first() == "remote-add");
    auto urls = aptSources(config.path());
    CHECK(urls.size() == 1 && urls.first().contains("stable") && !urls.first().contains("secret"));
    App deb;
    deb.id = "editor";
    deb.graphical = true;
    deb.name = "Editor";
    deb.listing = std::make_shared<Listing>();
    deb.listing->component = "org.example.Editor.desktop";
    App user;
    user.source = Source::Flatpak;
    user.scope = "user";
    user.id = "org.example.Editor";
    user.graphical = true;
    user.origin = "public";
    user.arch = "aarch64";
    user.ref = user.id + "/aarch64/stable";
    App system = user, beta = user, unrelated = deb;
    system.scope = "system";
    beta.origin = "beta";
    beta.ref = user.id + "/aarch64/beta";
    unrelated.desktop = "/usr/share/applications/other.desktop";
    unrelated.listing.reset();
    Catalog c;
    c.apps = {deb,user,system,beta,unrelated};
    CHECK(c.search(Filter::AllApps, {}) == QList<int>({1,4}));
    CHECK(c.search(Filter::Flatpak, {}).size() == 3);
    const auto baseline = c.search(Filter::Debian,{});
    CHECK(c.search(Filter::Discover,"editor").first() == 0);
    c.prepareIndex();
    CHECK(c.search(Filter::Debian,{}) == baseline && c.find(user.key()) == 1);
    CHECK(c.alternatives(deb) == QList<int>({0,1,2,3}));
    c.preferredChannel = "apt";
    CHECK(c.preferred(1) == 0);
    c.apps[2].installed = true;
    CHECK(c.search(Filter::AllApps,"EDITOR").first() == 0);
    CHECK(c.search(Filter::Discover,"editor").first() == 0);
    CHECK(c.search(Filter::Discover, "org.example.Editor") == QList<int>({2}));
    QTemporaryDir fixture;
    const auto xml = fixture.filePath("catalog.xml");
    put(xml,R"xml(<components version="1.0" origin="public">
      <component type="desktop-application">
        <id>org.example.Editor</id><name>Editor</name><summary>Draw</summary>
        <bundle type="flatpak">app/org.example.Editor/aarch64/stable</bundle>
        <categories><category>Graphics</category></categories>
        <keywords><keyword>painting</keyword></keywords>
        <releases><release version="2" date="2026-10-10"/><release version="1" date="2026-02-02"/></releases>
      </component>
      <component type="addon"><id>org.example.Editor.Paint</id>
        <name>Paint tools</name><summary>Extra brushes</summary><extends>org.example.Editor</extends>
        <bundle type="flatpak">runtime/org.example.Editor.Paint/aarch64/stable</bundle>
      </component>
    </components>)xml");
    Catalog remote;
    remote.apps = {system};
    readFlatpakMetadata(remote,xml,"system","public");
    CHECK(remote.apps.first().name == "Editor" && remote.apps.first().summary == "Draw" &&
          remote.apps.first().version == "2");
    c.apps[2].version = "installed";
    readFlatpakMetadata(c,xml,"system","public");
    CHECK(c.apps.at(2).version == "installed");
    CHECK(c.warnings.isEmpty() && c.apps[2].listing && !c.apps[1].listing);
    auto plugins = c.addons(system);
    CHECK(plugins.size() == 1 && c.addons(user).isEmpty() && c.addons(beta).isEmpty());
    auto plugin = c.apps.at(plugins.first());
    CHECK(plugin.isRuntime && plugin.origin == "public" && plugin.scope == "system");
    CHECK(flatpakArgs(plugin,Action::Install).last() == "runtime/org.example.Editor.Paint/aarch64/stable");
    const QDate date(2026,11,1);
    CHECK(browse(c,{},"Graphics & Photography","painting",date) == QList<int>({2}));
    QList<int> order{4,2};
    orderApps(order,c,{{user.id,{4,60}}},Order::Ratings);
    CHECK(order.first() == 2);
    order = {4,2};
    orderApps(order,c,{},Order::Recent);
    CHECK(order.first() == 2);
    CHECK(browse(c,{},"Development","",date).isEmpty());
    CHECK(browse(c,{},"Recently Updated","",date) == QList<int>({2}));
    CHECK(browse(c,{},"New Releases","",date) == QList<int>({2}));
    CHECK(browse(c,{},"New Releases","",date.addYears(1)).isEmpty());
    CHECK(browse(c,{{user.id,{4,60}}},"Popular Apps","",date) == QList<int>({2}));
    CHECK(c.find(beta.key()) == 3 && c.find(user.key()) == 1);
    CHECK(flatpakArgs(c.apps.at(3),Action::Install).last() == "app/" + beta.ref);
}

static void verifyUpdates() {
    App runtime;
    runtime.source = Source::Flatpak;
    runtime.id = "org.example.Platform";
    runtime.arch = "x86_64";
    runtime.scope = "user";
    runtime.origin = "public";
    runtime.ref = runtime.id + "/x86_64/1";
    runtime.installed = runtime.isRuntime = true;
    runtime.next = "2";
    runtime.updateBytes = 1200;
    CHECK(flatpakArgs(runtime,Action::Update).last() == "runtime/" + runtime.ref);
    CHECK(flatpakArgs(runtime,Action::Remove).isEmpty());
    App app = runtime;
    app.isRuntime = false;
    CHECK(runtime.key() != app.key());
    CHECK(!automaticCandidate(app));
    auto trusted = app;
    trusted.flathub = true;
    trusted.ref = trusted.id + "/x86_64/stable";
    CHECK(automaticCandidate(trusted));
    trusted.revision = QString(64,'a');
    CHECK(flatpakArgs(trusted,Action::Update).contains("--commit=" + trusted.revision));
    auto systemRuntime = runtime;
    systemRuntime.scope = "system";
    systemRuntime.revision = trusted.revision;
    const auto systemArgs = flatpakArgs(systemRuntime,Action::Update);
    CHECK(systemArgs.contains("--system") && !systemArgs.contains("--commit=" + trusted.revision));
    Catalog schedule;
    trusted.unchangedAccess = true;
    schedule.apps = {trusted};
    schedule.confirmedUpdates.insert(Source::Flatpak);
    CHECK(scheduleUpdates(schedule,true,false).automatic.isEmpty());
    schedule.apps.first().accessChanges.verified = true;
    CHECK(scheduleUpdates(schedule,true,false).automatic.size() == 1);
    CHECK(scheduleUpdates(schedule,false,false).manual == 1);
    schedule.incomplete.insert(Source::Flatpak);
    CHECK(scheduleUpdates(schedule,true,false).automatic.isEmpty());
    trusted.revision = "--override";
    CHECK(flatpakArgs(trusted,Action::Update).isEmpty());
    trusted.scope = "system";
    CHECK(!automaticCandidate(trusted));
    const auto now = QDateTime::currentDateTime();
    CHECK(checkDue({},now) && !checkDue(now.addSecs(-3600),now) && checkDue(now.addSecs(-21600),now));
    CHECK(pageCheckDue({},now) && pageCheckDue(now.addSecs(1),now));
    CHECK(!pageCheckDue(now.addSecs(-899),now) && pageCheckDue(now.addSecs(-900),now));
    CHECK(aptCheck(false,{}) == AptCheck::Local && aptCheck(false,"available") == AptCheck::Local);
    CHECK(aptCheck(true,{}) == AptCheck::Refresh && aptCheck(true,"up-to-date") == AptCheck::Refresh);
    CHECK(aptCheck(true,"installing") == AptCheck::Busy && aptCheck(false,"checking") == AptCheck::Busy);
    CHECK(canCheckAlongsideDesktop("idle") && !canCheckAlongsideDesktop("installing"));
    JobQueue queue;
    CHECK(queue.enqueue({app,Action::Update}));
    CHECK(!queue.enqueue({app,Action::Update}));
    CHECK(queue.enqueue({runtime,Action::Update}));
    CHECK(queue.startNext() && !queue.startNext());
    CHECK(!queue.cancel(app.updateId()) && queue.cancel(runtime.updateId()));
    ActivityLog log;
    QTemporaryDir isolated;
    CHECK(isolated.isValid());
    const auto path = isolated.filePath("log.json");
    for (int i = 0; i < 110; ++i) log.append(*queue.current,{false,"private text"});
    log.append(*queue.current,{false,"timed out at /private/path?token=private"});
    CHECK(log.save(path));
    auto loaded = ActivityLog::load(path);
    CHECK(loaded.records.size() == 100);
    CHECK(recoveryHint(loaded.records.first().toObject()).contains("Timed out"));
    CHECK(!QJsonDocument(loaded.records).toJson().contains("/private"));
    CHECK(!QJsonDocument(loaded.records).toJson().contains("private text"));
    CHECK(loaded.records.first().toObject()["scope"].toString() == app.scope);
    CHECK(loaded.records.first().toObject()["diagnostic"] == "timeout");
    log.append(*queue.current,run("/usr/bin/false",{}));
    CHECK(log.save(path));
    const auto provider = ActivityLog::load(path).records.first().toObject();
    CHECK(provider["diagnostic"] == "provider" && provider["exitCode"].toInt() == 1);
    CHECK(recoveryHint(provider).contains("exit code 1"));
    CHECK(recoveryHint({{"reason","Previous message"}}) == "Previous message");
    CHECK(!provider.contains("output") && !provider.contains("path"));

    log.append(*queue.current,{false,"Can't update to a specific commit without root permissions\nhttps://user:secret@test /private/path"});
    CHECK(log.save(path));
    const auto failureRecord = ActivityLog::load(path).records.first().toObject();
    CHECK(recoveryHint(failureRecord).contains("specific commit without root permissions"));
    CHECK(!QJsonDocument(failureRecord).toJson().contains("secret"));
    log.append(*queue.current,{false,"Download failed at https://user:secret@test /private/path token=secret"});
    const auto detail = recoveryHint(log.records.first().toObject());
    CHECK(detail.contains("Download failed") && !detail.contains("secret") && !detail.contains("/private"));

    App launcher;
    launcher.id = "sample";
    launcher.installed = true;
    launcher.next = "3";
    launcher.arch = "amd64";
    App archive = launcher;
    archive.source = Source::File;
    archive.installed = false;
    archive.ref = "/test/editor.deb";
    JobQueue files;
    CHECK(files.enqueue({archive,Action::Install}));
    CHECK(!files.enqueue({launcher,Action::Update}));
    CHECK(files.startNext() && files.contains(launcher));
    archive.ref = "/test/other.deb";
    CHECK(files.contains(archive));
    launcher.arch = "arm64";
    CHECK(!files.contains(launcher));
    launcher.arch = "all";
    CHECK(files.contains(launcher));
    JobQueue packages;
    CHECK(packages.enqueue({launcher,Action::Remove}) && packages.contains(archive));

    App second = launcher;
    second.desktop = "app.desktop";
    Catalog previous;
    previous.apps = {runtime,app,launcher,second};
    CHECK(previous.pendingUpdates().size() == 3);
    CHECK(updateSize(previous.pendingUpdates()).contains("1 unknown"));
    Catalog offline;
    offline.incomplete = {Source::Flatpak,Source::Apt};
    offline.prepareIndex();
    offline.retainUpdates(previous,true,{},{});
    CHECK(offline.pendingUpdates().size() == 3);
    CHECK(offline.search(Filter::Updates,{}).size() == 3);
    CHECK(offline.search(Filter::Installed,{}).isEmpty() && offline.search(Filter::Packages,{}).isEmpty());
    CHECK(offline.search(Filter::Discover,"sample").isEmpty());
    CHECK(scheduleUpdates(offline,true,false).manual == 0);
    Catalog again;
    again.incomplete = offline.incomplete;
    again.retainUpdates(offline,true,{},{launcher.updateId()});
    CHECK(again.pendingUpdates().size() == 2);
    Catalog recovered;
    recovered.confirmedUpdates = {Source::Flatpak,Source::Apt};
    recovered.retainUpdates(again,true,{},{});
    CHECK(recovered.pendingUpdates().isEmpty());
    Catalog fresh = previous;
    fresh.apps[0].next.clear();
    fresh.apps[1].next.clear();
    fresh.retainUpdates(previous,false,{},{app.updateId()});
    CHECK(fresh.apps[0].next == "2" && fresh.apps[1].next.isEmpty());
    fresh.apps[0].next.clear();
    fresh.confirmedUpdates.insert(Source::Flatpak);
    fresh.retainUpdates(previous,true,Source::Flatpak,{});
    CHECK(fresh.apps[0].next.isEmpty());
    Catalog failed;
    failed.incomplete.insert(Source::Flatpak);
    failed.apps = {app};
    failed.apps.first().next.clear();
    failed.retainUpdates(previous,true,{},{});
    Catalog unrelated;
    unrelated.apps = {app};
    unrelated.apps.first().next.clear();
    unrelated.retainUpdates(failed,true,Source::Brew,{});
    CHECK(!unrelated.checkedSource(Source::Flatpak));
    CHECK(unrelated.incomplete.isEmpty() && unrelated.pendingUpdates().size() == 1);
    CHECK(scheduleUpdates(unrelated,true,false).manual == 0);
    CHECK(!Catalog{}.checkedSource(Source::Brew));
    Catalog partial = previous;
    partial.incomplete = {Source::Flatpak,Source::Apt};
    for (auto &item : partial.apps) item.next.clear();
    partial.apps[1].version = "updated";
    partial.retainUpdates(previous,true,{},{});
    CHECK(partial.apps[0].next == "2" && partial.apps[1].next.isEmpty());
    CHECK(partial.apps[2].next == "3" && partial.pendingUpdates().size() == 2);
    for (auto &item : partial.apps) item.next.clear();
    partial.retainUpdates(previous,true,{},{launcher.updateId()});
    CHECK(partial.apps[2].next.isEmpty() && partial.apps[3].next.isEmpty());
    fresh.apps[0].origin = "other";
    fresh.retainUpdates(previous,false,{},{});
    CHECK(fresh.apps[0].next.isEmpty());
}

static void verifyBrewSetup() {
    CHECK(brewPrefix("/home/alex") == "/home/alex/.linuxbrew");
    CHECK(brewPrefix("/home/longername") == "/home/longername/.brew");
    CHECK(brewPrefix("/home/a very long name").isEmpty());
    CHECK(brewPrefix("/home/verylongusername").isEmpty());
    CHECK(brewPrefix("/home/../tmp").isEmpty());
    CHECK(!verifiedBrewInstaller({}) && !verifiedBrewInstaller("#!/bin/bash\nexit 0\n"));
    Catalog catalog;
    for (const auto name : {"build-essential","procps","curl","file","git"}) {
        App package;
        package.id = name;
        package.arch = "amd64";
        package.version = "1.0";
        package.installed = package.id != "git";
        catalog.apps << package;
    }
    auto result = brewRequirements(catalog,"amd64");
    CHECK(result.error.isEmpty() && result.missing.size() == 1 && result.missing.first().id == "git");
    CHECK(!brewRequirements(catalog,"i386").error.isEmpty());
    catalog.apps.last().installed = true;
    result = brewRequirements(catalog,"amd64");
    CHECK(result.error.isEmpty() && result.missing.isEmpty());
    CHECK(brewPrerequisites(result.missing,result.changes,false).ok && result.changes.isEmpty());
    catalog.apps.last().arch = "arm64";
    CHECK(!brewRequirements(catalog,"amd64").error.isEmpty());
    catalog.apps.last().arch = "amd64";
    catalog.apps.last().source = Source::Brew;
    CHECK(!brewRequirements(catalog,"amd64").error.isEmpty());
    BrewSetup blocked;
    blocked.error = "Preview failed";
    CHECK(!installHomebrew(blocked,{}).ok);
    blocked.error.clear();
    blocked.prefix = "/usr/local";
    CHECK(!installHomebrew(blocked,{}).ok);
}

static void verifyTaskRanking() {
    struct Scenario { QString query, distractor, target; };
    const QList<Scenario> matrix{
        {"navegador","Web Browser for PyQt6 based on QtWebEngine","Web browser"},
        {"editor de texto","Edit text in books","Plain text editor"},
        {"editor de vídeo","Edit video metadata","Video editor"},
        {"ler pdf","Merge PDF documents","PDF reader"},
        {"enviar email","Email attachment viewer","Email client"},
        {"gravar tela","Take screenshots","Screen recorder"},
        {"editar fotos","View images","Retouch pictures"}
    };
    for (const auto &test : matrix) {
        Catalog sample;
        for (const auto &description : {test.distractor,test.target}) {
            App item;
            item.id = item.name = QString("sample%1").arg(sample.apps.size());
            item.summary = description;
            item.graphical = true;
            sample.apps << item;
        }
        for (bool indexed : {false,true}) {
            if (indexed) sample.prepareIndex();
            const auto matches = sample.search(Filter::Discover,test.query);
            if (matches.value(0,-1) != 1) qWarning() << test.query << matches;
            CHECK(matches.value(0,-1) == 1);
            CHECK(sample.search(Filter::Discover,"sample0").first() == 0);
        }
    }
}

static void verifyDiscoverSearch() {
    auto graphical = [](QString name, QString summary) {
        App app;
        app.name = name;
        app.id = name.toLower();
        app.summary = summary;
        app.graphical = true;
        app.listing = std::make_shared<Listing>();
        app.listing->component = "org.example." + name;
        return app;
    };
    Catalog tasks;
    tasks.apps = {graphical("E-book Editor","Edit text in e-books"), graphical("Write","Plain text editor"),
                  graphical("Letter","Email client"),graphical("PDF Organizer","Arrange PDFs"),
                  graphical("View","PDF viewer"),graphical("Mobile","Webbrowser for mobile devices"),
                  graphical("Browse","Web browser")};
    tasks.prepareIndex();
    CHECK(tasks.search(Filter::Discover,"editor de texto").value(0,-1) == 1);
    CHECK(tasks.search(Filter::Discover,"enviar email").value(0,-1) == 2);
    CHECK(tasks.search(Filter::Discover,"ler pdf").value(0,-1) == 4);
    CHECK(tasks.search(Filter::Discover,"navegador").value(0,-1) == 6);
    tasks.apps[1].installed = true;
    CHECK(tasks.search(Filter::AllApps,"editor de texto").value(0,-1) == 1);
    CHECK(tasks.search(Filter::Installed,"editor de texto") == QList<int>{1});
    CHECK(tasks.search(Filter::Installed,"enviar email").isEmpty());
    auto tags = graphical("Tune","Edit sound tags");
    tags.listing->categories = {"AudioVideo","Audio","AudioVideoEditing"};
    auto clips = graphical("Clip","Video editor");
    clips.listing->categories = {"AudioVideo","Video","AudioVideoEditing"};
    Catalog media;
    media.apps = {tags,clips};
    CHECK(media.search(Filter::Discover,"editor de vídeo") == QList<int>{1});
    media.prepareIndex();
    CHECK(media.search(Filter::Discover,"video") == QList<int>{1});
    CHECK(media.search(Filter::Discover,"audio") == QList<int>{0});
    auto native = graphical("Text Editor","Edit text documents");
    native.id = "cutefish-texteditor";
    Catalog desktop;
    desktop.apps = {graphical("Other","Plain text editor"),native};
    CHECK(desktop.search(Filter::Discover,"editor de texto").first() == 1);
    desktop.prepareIndex();
    CHECK(desktop.search(Filter::Discover,"editor de texto").first() == 1);
    CHECK(desktop.search(Filter::Discover,"other").first() == 0);
    auto firmware = graphical("Firmware","System image editor");
    firmware.listing->categories = {"System","Development"};
    auto viewer = graphical("Album","View images");
    auto editor = graphical("Canvas","Retouch pictures");
    auto browser = graphical("Orbit","Explore the web");
    browser.listing->categories = {"WebBrowser"};
    auto recorder = graphical("Studio","Share videos");
    recorder.listing->keywords = "screencast";
    auto player = graphical("Café","Audio player");
    auto variant = editor;
    variant.source = Source::Flatpak;
    variant.id = editor.componentId();
    variant.origin = "sample";
    variant.scope = "user";
    variant.arch = "aarch64";
    variant.ref = variant.id + "/aarch64/stable";
    variant.summary.clear();
    variant.listing.reset();
    App cli;
    cli.source = Source::Brew;
    cli.name = cli.id = "photo";
    auto runtime = recorder;
    runtime.isRuntime = true;
    runtime.id = runtime.name = "Photos";
    Catalog catalog;
    catalog.apps = {viewer,editor,browser,recorder,player,variant,cli,runtime,
                    graphical("Photobook","Organize albums"),graphical("Video","Edit films"),firmware};
    for (bool indexed : {false,true}) {
        if (indexed) catalog.prepareIndex();
        auto find = [&](QString query) { return catalog.search(Filter::Discover,query); };
        CHECK(find("  EDITAR   fot  ") == QList<int>{5});
        CHECK(find("editor de fotos") == QList<int>{5});
        CHECK(find("photo editor") == QList<int>{5});
        CHECK(find("app para editar fotos") == QList<int>{5});
        CHECK(find("firmware image").contains(10));
        CHECK(find("photo").mid(0,2) == QList<int>({6,8}));
        CHECK(!find("photo").contains(7));
        CHECK(find("naveg") == QList<int>{2});
        CHECK(find("browser") == QList<int>{2});
        CHECK(find("gravar tela") == QList<int>{3});
        CHECK(find("ouvir música") == QList<int>{4});
        CHECK(find("cafe") == QList<int>{4});
        CHECK(find("editor de música").isEmpty());
        CHECK(find("org.example.Canvas") == QList<int>{5});
        CHECK(catalog.apps.at(find("editor de fotos").first()).key() == variant.key());
        CHECK(catalog.search(Filter::Installed,"photo").isEmpty());
    }
}

static void verifyBrewApproval() {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const auto brew = dir.filePath("brew");
    put(brew,R"sh(#!/bin/sh
case "$1" in
  info) cat "$0.json" ;;
  --cellar) echo /example/Cellar/fish ;;
  deps) exit 0 ;;
  install|upgrade) echo "$1" > "$0.called" ;;
  *) exit 1 ;;
esac
)sh");
    CHECK(QFile::setPermissions(brew,QFile::ReadOwner | QFile::ExeOwner));
    const auto installed = QJsonArray{QJsonObject{{"version","1.0"}}};
    QJsonObject formula{{"name","fish"},{"tap","homebrew/core"},{"versions",QJsonObject{{"stable","2.0"}}},
                        {"ruby_source_checksum",QJsonObject{{"sha256",QString(64,'a')}}},
                        {"installed",installed},{"pinned",false},{"outdated",true}};
    auto reply = [&](const QJsonObject &data) {
        put(brew + ".json",QJsonDocument(QJsonObject{{"formulae",QJsonArray{data}}}).toJson());
    };
    App fish;
    fish.id = "fish";
    fish.source = Source::Brew;
    fish.installed = true;
    fish.version = "1.0";
    fish.next = "2.0";
    reply(formula);
    fish.approvedPlan = prepareUpdates({fish},brew).first().approvedPlan;
    CHECK(fish.approvedPlan.checked);
    auto reject = [&](const QString &key, QJsonValue value) {
        auto changed = formula;
        changed.insert(key,value);
        reply(changed);
        const auto result = transact(fish,fish.installed ? Action::Update : Action::Install,brew);
        CHECK(!result.ok && !QFile::exists(brew + ".called"));
    };
    reject("ruby_source_checksum",QJsonObject{{"sha256",QString(64,'b')}});
    reject("ruby_source_checksum",QJsonObject{{"sha256","bad"}});
    reject("installed",QJsonArray{QJsonObject{{"version","2.0"}}});
    reject("installed",QJsonArray{QJsonObject{{"version","0.9"}}});
    reject("installed",QJsonArray{});
    reject("outdated",false);
    reject("pinned",true);
    for (auto field : {"installed","pinned","outdated","ruby_source_checksum"})
        reject(field,QJsonValue::Undefined);
    fish.installed = false;
    fish.version.clear();
    fish.next.clear();
    formula.insert("installed",QJsonArray{});
    formula.insert("outdated",false);
    reply(formula);
    fish.approvedPlan = preview(fish,brew).plan;
    CHECK(fish.approvedPlan.checked);
    reject("installed",installed);
    reject("ruby_source_checksum",QJsonObject{{"sha256",QString(64,'c')}});
    reply(formula);
    CHECK(transact(fish,Action::Install,brew).ok && QFile::exists(brew + ".called"));
}

static void verifyPageResults() {
    App apt;
    apt.id = "editor";
    apt.arch = "amd64";
    apt.name = "Editor";
    apt.installed = true;
    apt.version = "1";
    apt.protectedPackage = true;
    App launcher = apt;
    launcher.desktop = "editor.desktop";
    App flat = apt;
    flat.source = Source::Flatpak;
    flat.scope = "user";
    flat.origin = "remote";
    flat.ref = "editor/x86_64/stable";
    flat.next = "2";
    Catalog page;
    page.apps = {apt,launcher,flat};
    page.prepareIndex();
    const auto keys = page.byKey;

    Catalog data;
    data.confirmedUpdates.insert(Source::Apt);
    data.apps = {apt};
    data.apps[0].next = "3";
    data.apps[0].securityArchive = true;
    data.apps[0].protectedPackage = false;
    mergeUpdates(page,Source::Apt,data);
    CHECK(page.apps[0].next == "3" && page.apps[1].next == "3");
    CHECK(page.apps[0].protectedPackage && page.apps[1].desktop == launcher.desktop);
    CHECK(page.pendingUpdates().size() == 2 && page.pendingUpdates().first().securityArchive);
    CHECK(page.canUpdate(page.apps[1]) && page.byKey == keys);
    data.apps[0].next.clear();
    mergeUpdates(page,Source::Apt,data);
    CHECK(page.pendingUpdates().size() == 1 && page.apps[1].next.isEmpty());

    data.confirmedUpdates = {Source::Flatpak};
    data.apps = {flat};
    data.apps[0].catalogCommit = "123456789abc";
    data.apps[0].next = "4";
    for (auto field : {&App::scope,&App::origin,&App::ref,&App::version}) {
        auto changed = data;
        changed.apps[0].*field = "different";
        mergeUpdates(page,Source::Flatpak,changed);
        CHECK(!page.canUpdate(page.apps[2]) && page.incomplete.contains(Source::Flatpak));
        CHECK(page.apps[2].next == "2" && !page.warnings.isEmpty());
    }
    mergeUpdates(page,Source::Flatpak,data);
    CHECK(page.apps[2].next == "4" && page.canUpdate(page.apps[2]));
    CHECK(page.apps[2].catalogCommit == "123456789abc");
    data.warnings << "offline";
    data.apps.clear();
    mergeUpdates(page,Source::Flatpak,data);
    CHECK(page.apps[2].next == "4" && !page.canUpdate(page.apps[2]));
    CHECK(page.checkedSource(Source::Apt));

    App image = apt;
    image.source = Source::AppImage;
    auto installed = std::make_shared<Image::Entry>();
    installed->source = "https://example.org/release";
    installed->host.device = true;
    image.image = installed;
    page.apps << image;
    page.prepareIndex();
    auto offer = std::make_shared<Image::Entry>(*installed);
    offer->checked = true;
    offer->host = {};
    offer->offer.url = *installed->source;
    offer->offer.version = "2";
    data = {};
    data.apps = {image};
    data.apps[0].image = offer;
    data.apps[0].next = "2";
    data.confirmedUpdates = {Source::AppImage};
    mergeUpdates(page,Source::AppImage,data);
    CHECK(page.canUpdate(page.apps.last()) && page.apps.last().image->host.device);
    offer->current.digest = "replaced";
    mergeUpdates(page,Source::AppImage,data);
    CHECK(!page.canUpdate(page.apps.last()) && page.incomplete.contains(Source::AppImage));
}

static void verify() {
    verifyPageResults();
    verifyTaskRanking();
    verifyDiscoverSearch();
    verifyBrewSetup();
    verifyBrewApproval();
    verifyUpdates();
    verifySources();
    verifyPreviews();
    CHECK(dependencyToolkit("libqt6core6t64") == Toolkit::Qt6);
    CHECK(dependencyToolkit("libqt5gui5") == Toolkit::Qt5);
    CHECK(dependencyToolkit("libgtk-4-1") == Toolkit::Gtk4);
    CHECK(dependencyToolkit("libgtk-3-0t64") == Toolkit::Gtk3);
    CHECK(runtimeToolkit("org.kde.Platform/x86_64/5.15-24.08") == Toolkit::Qt5);
    CHECK(runtimeToolkit("org.kde.Platform/x86_64/6.10") == Toolkit::Qt6);
    CHECK(runtimeToolkit("org.gnome.Platform/x86_64/48") == Toolkit::Gtk4);
    CHECK(runtimeToolkit("") == Toolkit::Other);
    CHECK(!validId("../escape") && !validId("--system") && !validId("oops;whoami"));
    Catalog ranked;
    for (const auto toolkit : {Toolkit::Gtk3,Toolkit::Other,Toolkit::Qt5,Toolkit::Gtk4,Toolkit::Qt6}) {
        App sample;
        sample.name = sample.id = QString::number(int(toolkit)) + "-sample";
        sample.graphical = true;
        sample.toolkit = toolkit;
        ranked.apps.append(sample);
    }
    sortCatalog(ranked);
    for (int i = 0; i < 5; ++i) CHECK(int(ranked.apps[i].toolkit) == i);
    CHECK(ranked.search(Filter::AllApps,"SAMPLE").size() == 5);
    CHECK(ranked.search(Filter::Installed,{}).isEmpty());
    App a;
    a.source = Source::Flatpak;
    a.id = "org.example.App";
    a.arch = "x86_64";
    a.scope = "user";
    a.ref = a.id + "/x86_64/beta";
    a.origin = "testing";
    a.installed = true;
    QList<Progress> events;
    const auto line = flatpakProgress(a,[&](const Progress &event) { events << event; });
    line("1.\t   \torg.gnome.Platform\t51\ti\tfixture\t< 435 MB");
    line("2.\t   \torg.example.App\tbeta\ti\tfixture\t< 5 MB");
    line("Unrelated output 99%");
    line("Installing 3/2… 50%");
    CHECK(events.isEmpty());
    line("Installing 1/2… ████████████▌   63%  4.2\u00a0MB/s  00:12");
    CHECK(events.last().stage == "GNOME Platform 51 (1 of 2)" && events.last().percent == 63 &&
          events.last().rate == "4.2 MB/s");
    line("Installing 2/2…");
    CHECK(events.last().stage == "Application (2 of 2)" && events.last().percent == -1 && events.last().rate.isEmpty());
    line("Installing 2/2… 0%  0 bytes/s");
    CHECK(events.last().percent == 0 && events.last().rate.isEmpty());
    line("Updating…   101%");
    CHECK(events.last().percent == -1);
    line("Updating…   100%");
    CHECK(events.last().percent == 100);
    CHECK(flatpakArgs(a, Action::Install).endsWith("app/" + a.ref));
    CHECK(flatpakArgs(a, Action::Install).contains("testing"));
    CHECK(flatpakArgs(a, Action::Remove).contains("--user"));
    CHECK(!flatpakArgs(a, Action::Remove).contains("--delete-data"));
    CHECK(flatpakArgs(a, Action::Remove).contains("--no-related"));
    for (auto source : {Source::Apt,Source::File,Source::Brew,Source::Desktop}) {
        auto unmanaged = a;
        unmanaged.source = source;
        const auto review = reviewRemoval(unmanaged);
        CHECK(!review.available() && review.folder.isEmpty() && review.fingerprint.isEmpty());
        CHECK((review.scope == RemovalReview::Scope::PackageOnly) == (source == Source::Apt || source == Source::Brew));
        if (source == Source::Apt) CHECK(review.reason.contains("APT"));
        if (source == Source::Brew) CHECK(review.reason.contains("Homebrew"));
        CHECK(!removeApp(unmanaged,{},RemovalReview{"/tmp",{},"fake"}).ok);
    }
    auto other = a;
    other.scope = "system";
    CHECK(a.key() != other.key());
    other.ref = "org.example.App/x86_64/../test";
    CHECK(flatpakArgs(other, Action::Update).isEmpty());
    other.source = Source::Desktop;
    CHECK(!transact(other, Action::Remove, {}).ok);
    other.source = Source::Apt;
    other.protectedPackage = true;
    CHECK(!changeDebian(other, Action::Remove, true).ok);
    QTemporaryDir temp;
    CHECK(temp.isValid());
    auto home = temp.path();
    qputenv("HOME", home.toUtf8());
    qputenv("XDG_CACHE_HOME", (home + "/.cache").toUtf8());
    verifyRatings(home + "/.cache");
    verifyFlathub(home + "/.cache");
    auto base = home + "/.var/app/" + a.id;
    CHECK(QDir().mkpath(base + "/cache/nested"));
    CHECK(QDir().mkpath(base + "/tmp"));
    CHECK(QDir().mkpath(base + "/data"));
    put(base + "/data/save", "keep");
    put(base + "/cache/nested/blob", "discard");
    put(base + "/tmp/.hidden", "discard");
    CHECK(!clearCache(a,{{"Data",base+"/data",true,"untrusted"}}).ok);
    CHECK(QFile::exists(base + "/data/save"));
    App ambiguous = a;
    ambiguous.source = Source::Apt;
    CHECK(cacheFingerprint(ambiguous,base+"/cache").isEmpty());
    put(home + "/invalid.deb", "not a package");
    CHECK(!inspectDeb(home + "/invalid.deb").error.isEmpty());
    CHECK(!inspectDeb(home + "/missing.deb").error.isEmpty());
    CHECK(QDir().mkpath(home + "/sample/DEBIAN"));
    put(home + "/sample/DEBIAN/control", "Package: store-test\nVersion: 1.0\nArchitecture: all\n"
        "Maintainer: Store Test <test@example.org>\nInstalled-Size: 100\nDepends: example-data\nDescription: Test file\n More information.\n");
    auto path = home + "/sample file.deb";
    CHECK(run("dpkg-deb", {"--build", home + "/sample", path}).ok);
    auto deb = inspectDeb(path);
    CHECK(deb.error.isEmpty() && deb.app.id == "store-test" && deb.app.arch == "all");
    CHECK(deb.digest.size() == 64);
    CHECK(deb.preview.about == "More information." && deb.preview.dependencies == "example-data");
    CHECK(!deb.preview.downloadSize.isEmpty() && !deb.preview.installedSize.isEmpty());
    CHECK(QFile::remove(path) && QFile::exists(deb.app.ref));
    CHECK(deb.app.matchesArchive());
    put(deb.app.ref,"changed");
    CHECK(!deb.app.matchesArchive());
    CHECK(!changeDebian(deb.app,Action::Install,true).ok);
    const auto fake = home + "/.linuxbrew/bin/brew";
    CHECK(QDir().mkpath(QFileInfo(fake).absolutePath()));
    put(fake, "#!/bin/sh\ncase \"$1\" in\nlist) echo 'fish 1.0';;\nformulae) printf 'fish\\nnew-tool\\n';;\n"
              R"brew(desc) printf 'new-tool: Searchable sample\nunknown: Unlisted\n';;
--cellar) echo "/example/Cellar/$2";;
--prefix) echo /example;;
install) test "$2 $3" = '--formula new-tool' || exit 1
printf '==> Fetching downloads for: new-tool\n==> Installing new-tool dependency: libb (1.0)\n'
printf '==> Pouring libb--1.0.x86_64_linux.bottle.tar.gz\n==> Installing new-tool dependency: <invalid>\n'
printf '==> Installing new-tool\nOther output';;
deps) if test "$2 $3 $4" = '--formula --missing fish'; then
  test -n "$KOI_TEST_DEPS" || exit 1
  echo "$KOI_TEST_DEPS"; exit 0
fi
test "$2 $3 $4" = '--formula --missing new-tool' || exit 1
printf 'libb\nlibc\n';;
info) test "$2 $3" = '--json=v2 --formula' || exit 1
case "$4" in
new-tool) echo '{"formulae":[{"installed":[],"pinned":false,"outdated":false,"ruby_source_checksum":{"sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},"name":"new-tool","desc":"Sample","tap":"homebrew/core","revision":1,"versions":{"stable":"2.0"},"license":"MIT","dependencies":["liba","libb"],"build_dependencies":["make"],"keg_only":true,"caveats":"Look in $HOMEBREW_PREFIX/bin","bottle":{"stable":{"files":{"x86_64_linux":{"cellar":":any"},"arm64_linux":{"cellar":":any"}}}}}]}';;
fish) printf '{"formulae":[{"installed":[{"version":"1.0"}],"pinned":false,"outdated":true,"ruby_source_checksum":{"sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},"name":"fish","versions":{"stable":"1.2"},"tap":"%s","build_dependencies":["%s"],"dependencies":["%s"],"desc":"Shell","deprecated":true}]}\n' \
  "$KOI_TEST_TAP" "$KOI_TEST_BUILD" "$KOI_TEST_LIB" ;;
blocked) echo '{"formulae":[{"name":"blocked","disabled":true,"disable_replacement_formula":"new-tool"}]}';;
mismatch) echo '{"formulae":[{"name":"wrong","desc":"Wrong package"}]}';;
partial) echo '{"formulae":[{"name":"partial","dependencies":["one"]}]}';;
*) echo '{"formulae":[]}';;
esac;;)brew"
              "\nuninstall) test \"$2 $3 $HOMEBREW_NO_AUTOREMOVE $HOMEBREW_NO_INSTALL_CLEANUP\" = '--formula fish 1 1';;"
              "\noutdated) echo '{\"formulae\":[{\"name\":\"fish\",\"current_version\":\"1.2\"}]}';;\nupgrade) test \"$2 $3\" = '--formula fish';;\nupdate) exit 17;;\n*) exit 1;;\nesac\n");
    CHECK(QFile::setPermissions(fake, QFile::ReadOwner | QFile::ExeOwner));
    const auto pathBefore = qgetenv("PATH");
    CHECK(qputenv("PATH",home.toUtf8()));
    Catalog missing;
    addFlatpaks(missing,false,false);
    CHECK(missing.flatpakState == FlatpakState::Missing && missing.warnings.size() == 1);
    put(home + "/flatpak","#!/bin/sh\nexit 1\n");
    CHECK(QFile::setPermissions(home + "/flatpak",QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    Catalog broken;
    addFlatpaks(broken,false,false);
    CHECK(broken.flatpakState == FlatpakState::Unavailable);
    App candidate;
    candidate.id = "org.example.Player";
    candidate.name = "Player";
    candidate.source = Source::Flatpak;
    candidate.arch = "x86_64";
    candidate.ref = candidate.id + "/x86_64/stable";
    candidate.flathub = candidate.installed = candidate.graphical = true;
    candidate.next = "2";
    candidate.origin = "flathub";
    candidate.scope = "user";
    put(home + "/flatpak",R"sh(#!/bin/sh
case "$*" in
  *--show-commit*) printf '%064d\n' 0 ;;
  *--show-metadata*) printf '%s\n' "$KOI_TEST_MANIFEST" ;;
  *) exit 1 ;;
esac
)sh");
    for (auto data : {"invalid", "[Application]\nname=org.example.Wrong", "[Application]\nname=org.example.Player"}) {
        qputenv("KOI_TEST_MANIFEST",data);
        Catalog check;
        check.apps << candidate;
        checkAutomaticAccess(check);
        const bool valid = QByteArray(data).endsWith("Player");
        CHECK(check.apps.first().unchangedAccess == valid);
        CHECK(check.apps.first().revision.size() == (valid ? 64 : 0));
    }
    for (const char *extra : {"[Extra Permissions]\nresource=all", "[Context]\nfuture=special;",
                              "[Context]\nfilesystems=home;\\q;", "[Context]\nshared=unknown;",
                              "[Context]\nfilesystems=home;!home;", "[Context]\nshared=ipc;!ipc;",
                              "[Context]\nfilesystems=home;!~;", "[Context]\nfilesystems=/tmp/../;",
                              "[Session Bus Policy]\ninvalid=talk",
                              "[Application]\nname=org.example.Player"}) {
        qputenv("KOI_TEST_MANIFEST",QByteArray("[Application]\nname=org.example.Player\n") + extra);
        Catalog check;
        check.apps << candidate;
        checkAutomaticAccess(check);
        check.confirmedUpdates.insert(Source::Flatpak);
        CHECK(scheduleUpdates(check,true,false).automatic.isEmpty());
        CHECK(!check.apps.first().accessChanges.verified);
        CHECK(check.apps.first().revision.isEmpty());
    }
    // A monitor must understand declarations written by flatpak build-finish.
    const QList<QPair<QByteArray,bool>> queries{
        {"enumerable-devices=vnd:0123+dev:4567;\nhidden-devices=vnd:0001;",true},
        {"enumerable-devices=cls:03:*;",true}, {"hidden-devices=all;",true},
        {"enumerable-devices=dev:4567;",false}, {"hidden-devices=unknown;",false},
        {"hidden-devices=vnd:0000;",false}, {"enumerable-devices=cls:00:0;",false}
    };
    for (const auto &[field,valid] : queries) {
        const auto data = QByteArray("[Application]\nname=org.example.Player\n[USB Devices]\n") + field;
        qputenv("KOI_TEST_MANIFEST",data);
        Catalog monitor;
        monitor.monitorOnly = true;
        monitor.apps = {candidate};
        monitor.confirmedUpdates.insert(Source::Flatpak);
        checkAutomaticAccess(monitor);
        CHECK(monitor.apps.first().accessChanges.verified == valid);
        CHECK(scheduleUpdates(monitor,true,false).automatic.size() == (valid ? 1 : 0));
    }
    qunsetenv("KOI_TEST_MANIFEST");
    put(home + "/flatpak",R"sh(#!/bin/sh
case "$*" in
 list*--app*) printf '%s\n' "$KOI_INSTALLED_APPS" ;;
 list*--runtime*) printf '%s\n' "$KOI_INSTALLED_RUNTIMES" ;;
 remotes*) printf 'fixture\thttps://example.org/repo\t\n' ;;
 remote-ls*--updates*) printf '%s\n' "$KOI_UPDATE_LIST" ;;
 remote-ls*)
    if test -n "$KOI_PROBE"; then : > "$KOI_PROBE"; fi
    if test -n "$KOI_BARRIER"; then
        : > "$KOI_BARRIER/$2"
        for n in 1 2 3 4 5 6 7 8 9 10; do
            if test -f "$KOI_BARRIER/--user" && test -f "$KOI_BARRIER/--system"; then
                case "$*" in *--columns=ref,runtime,origin,installed-size,download-size,commit*)
                    printf 'app/org.example.Remote/x86_64/stable\torg.kde.Platform/x86_64/6.8\tfixture\t3 MB\t2 MB\tabcd01237890\n'; exit 0 ;;
                esac
                exit 1
            fi
            /bin/sleep 0.05
        done
        exit 1
    fi
    echo cached ;;
 *) exit 1 ;;
esac
)sh");
    auto listed = [](const QByteArray &reply) {
        qputenv("KOI_UPDATE_LIST",reply);
        auto empty = [](Catalog &) {};
        return readSources([](Catalog &c) { addFlatpaks(c,false,true,{"user"}); },empty,empty);
    };
    const QByteArray valid = "app/org.example.Player/x86_64/stable\tfixture\t2.0\t1 MB\tabcd01237890";
    const QByteArray player = "app/org.example.Player/x86_64/stable\tPlayer\tSample\t1.0\t\tfixture";
    qputenv("KOI_INSTALLED_APPS",player);
    qunsetenv("KOI_INSTALLED_RUNTIMES");
    qputenv("KOI_BARRIER",home.toUtf8());
    Catalog parallel;
    addFlatpaks(parallel,false,false);
    qunsetenv("KOI_BARRIER");
    CHECK(parallel.apps.size() == 4 && parallel.apps.first().scope == "user" &&
          parallel.apps.last().scope == "system" && parallel.flatpaks == 4);
    CHECK(parallel.apps.last().catalogCommit == "abcd01237890" &&
          parallel.apps.last().origin == "fixture" && parallel.apps.last().toolkit == Toolkit::Qt6);
    CHECK(!parallel.warnings.join(" ").contains("Flatpak cache"));
    qputenv("KOI_PROBE",home.toUtf8()+"/browse-called");
    qputenv("KOI_UPDATE_LIST",valid);
    const auto quick = checkInstalled(Source::Flatpak,AptCheck::Local,{});
    CHECK(quick.monitorOnly && quick.indexedSize == -1 && quick.checkedSource(Source::Flatpak));
    CHECK(quick.apps.size() == 2 && quick.pendingUpdates().size() == 2);
    CHECK(quick.apps.first().scope == "user" && quick.apps.last().scope == "system");
    CHECK(!QFile::exists(home + "/browse-called"));
    qunsetenv("KOI_PROBE");
    auto baseline = listed(valid);
    CHECK(baseline.checkedSource(Source::Flatpak) && baseline.pendingUpdates().size() == 1);
    auto verifyLostInventory = [](const Catalog &before, Catalog broken, Source source) {
        CHECK(!broken.checkedSource(source) && broken.incomplete.contains(source) && !broken.warnings.isEmpty());
        broken.retainUpdates(before,true,{},{});
        const auto pending = broken.pendingUpdates();
        CHECK(pending.size() == 1 && pending.first().lastKnownOnly);
        CHECK(pending.first().updateId() == before.pendingUpdates().first().updateId());
        CHECK(pending.first().next == before.pendingUpdates().first().next);
        CHECK(broken.search(Filter::Installed,{}).isEmpty());
        CHECK(scheduleUpdates(broken,true,false).automatic.isEmpty());
        return broken;
    };
    for (const auto &inventory : QList<QByteArray>{
             "app/org.example.Player/x86_64/stable\tPlayer", player + "\ntruncated",
             player + "\n" + QByteArray(player).replace("1.0","2.0"),
             player + "\n" + QByteArray(player).replace("fixture","other"),
             player + "\textra", QByteArray(player).replace("x86_64",""), player + "\r"}) {
        qputenv("KOI_INSTALLED_APPS",inventory);
        verifyLostInventory(baseline,listed(""),Source::Flatpak);
    }
    qputenv("KOI_INSTALLED_APPS",player);
    qputenv("KOI_INSTALLED_RUNTIMES","runtime/org.example.Platform");
    const auto staleFlatpak = verifyLostInventory(baseline,listed(""),Source::Flatpak);
    qunsetenv("KOI_INSTALLED_RUNTIMES");
    auto confirmedFlatpak = listed("");
    confirmedFlatpak.retainUpdates(staleFlatpak,true,{},{});
    CHECK(confirmedFlatpak.checkedSource(Source::Flatpak) && confirmedFlatpak.pendingUpdates().isEmpty());
    for (const auto &reply : QList<QByteArray>{
            "bad-ref\tfixture\t2.0\t1 MB\tabcd01237890", valid.left(valid.size()-12) + "invalid",
            valid + "\textra", valid + "\n" + valid, valid + "\ntruncated",
            QByteArray(valid).replace("fixture","different")}) {
        auto broken = listed(reply);
        CHECK(!broken.checkedSource(Source::Flatpak) && !broken.warnings.isEmpty());
        CHECK(broken.pendingUpdates().isEmpty());
        broken.retainUpdates(baseline,true,{},{});
        CHECK(broken.pendingUpdates().size() == 1 && broken.pendingUpdates().first().next == "2.0");
    }
    CHECK(listed("").checkedSource(Source::Flatpak));
    qunsetenv("KOI_INSTALLED_APPS");
    qunsetenv("KOI_UPDATE_LIST");
    CHECK(qputenv("PATH",pathBefore));
    const auto malformed = home + "/bad-brew";
    put(malformed,R"sh(#!/bin/sh
case "$1" in
  list) printf '%s\n' "$KOI_BREW_INVENTORY" ;;
  formulae) echo fish ;;
  outdated) printf '%s\n' "$KOI_BAD_REPLY" ;;
  *) exit 1 ;;
esac
)sh");
    CHECK(QFile::setPermissions(malformed,QFile::ReadOwner | QFile::ExeOwner));
    qputenv("KOI_BREW_INVENTORY","fish 1.0");
    for (auto reply : {"invalid","{}",R"({"formulae":[{"name":"fish"}]})",R"({"formulae":[null]})",
                       R"({"formulae":[{"name":"fish","current_version":"1.0"}]})",
                       R"({"formulae":[{"name":"fish","current_version":"1.2","installed_versions":["0.9"]}]})",
                       R"({"formulae":[{"name":"fish","current_version":"1.2"},{"name":"fish","current_version":"1.3"}]})",
                       R"({"formulae":[{"name":"fish","current_version":"1.2"},{}]})"}) {
        qputenv("KOI_BAD_REPLY",reply);
        auto empty = [](Catalog &) {};
        auto result = readSources(empty,empty,[&](Catalog &c) { addBrew(c,true,malformed); });
        CHECK(!result.checkedSource(Source::Brew) && result.pendingUpdates().isEmpty());
        CHECK(result.apps.size() == 1 && result.apps.first().installed);
    }
    qunsetenv("KOI_BAD_REPLY");
    Catalog catalog;
    addBrew(catalog, true, fake);
    CHECK(catalog.brew == fake && catalog.warnings.isEmpty() && catalog.checkedSource(Source::Brew));
    auto brewInventory = [&](const QByteArray &rows, bool monitor) {
        qputenv("KOI_BREW_INVENTORY",rows);
        qputenv("KOI_BAD_REPLY",R"({"formulae":[]})");
        auto empty = [](Catalog &) {};
        return readSources(empty,empty,[&](Catalog &c) { addBrew(c,true,malformed); },{},monitor);
    };
    for (bool monitor : {false,true}) {
        for (auto rows : {"fish", "fish ", "fish 1.0\ntruncated", "fish 1.5\nfish 1.0",
                          "fish 1.0\nfish 1.0","fish 1.0\r","fish 1.0 1.0"}) {
            const auto stale = verifyLostInventory(catalog,brewInventory(rows,monitor),Source::Brew);
            auto confirmed = brewInventory("fish 1.0 1.2",monitor);
            confirmed.retainUpdates(stale,true,{},{});
            CHECK(confirmed.checkedSource(Source::Brew) && confirmed.pendingUpdates().isEmpty());
        }
        CHECK(brewInventory("",monitor).checkedSource(Source::Brew));
    }
    qunsetenv("KOI_BREW_INVENTORY");
    qunsetenv("KOI_BAD_REPLY");
    Catalog inventory;
    addBrew(inventory,false,fake);
    CHECK(!inventory.checkedSource(Source::Brew) && inventory.incomplete.isEmpty());
    CHECK(!run(fake,{"update"},-1).ok);
    CHECK(catalog.apps.size() == 2 && catalog.search(Filter::Updates, {}).size() == 1);
    auto tool = catalog.apps.at(catalog.search(Filter::Brew,"new-tool").first());
    const auto formula = preview(tool,fake);
    CHECK(catalog.search(Filter::Brew,"searchable").size() == 1 && tool.summary == "Searchable sample");
    CHECK(formula.summary == "Sample" && formula.version == "2.0_1" && formula.license == "MIT");
    CHECK(formula.section == "homebrew/core" && formula.brew.cellar == "/example/Cellar/new-tool");
    CHECK(formula.brew.kegOnly && formula.about == "Look in /example/bin");
    CHECK(formula.plan.checked && formula.plan.additional == QStringList({"libb","libc"}));
    CHECK(formula.brew.buildDependencies == "make");
    if (formula.brew.architecture == "x86_64" || formula.brew.architecture == "arm64")
        CHECK(formula.brew.bottle == "Prebuilt package available");
    auto sample = tool;
    sample.id = "blocked";
    auto blocked = preview(sample,fake);
    CHECK(blocked.brew.disabled && blocked.warning.contains("new-tool"));
    sample.id = "mismatch";
    CHECK(!preview(sample,fake).warning.isEmpty() && preview(sample,fake).summary != "Wrong package");
    sample.id = "empty";
    CHECK(!preview(sample,fake).warning.isEmpty());
    sample.id = "partial";
    auto partial = preview(sample,fake);
    CHECK(!partial.plan.checked && partial.dependencies == "one");
    CHECK(!partial.canInstall() && !partial.plan.blocked.isEmpty());
    CHECK(formula.canInstall());
    CHECK(!preview(sample,{}).canInstall());
    CHECK(formula.dependencies == "liba, libb");
    QStringList stages;
    CHECK(!transact(tool,Action::Install,fake).ok);
    tool.approvedPlan = formula.plan;
    const auto result = transact(tool,Action::Install,fake,[&](const Progress &event) { CHECK(event.percent == -1); stages << event.stage; });
    CHECK(result.ok && result.text.startsWith("==> Fetching") && result.text.endsWith("Other output"));
    CHECK(stages == QStringList({"Downloading packages…","Setting up libb…",
                                 "Unpacking libb…","Installing formula…"}));
    auto fish = catalog.apps.at(catalog.search(Filter::Updates, {}).first());
    Catalog noManager;
    noManager.monitorOnly = true;
    addBrew(noManager,true,{});
    noManager.retainUpdates(catalog,true,{},{});
    CHECK(noManager.pendingUpdates().size() == 1 && noManager.pendingUpdates().first().lastKnownOnly);
    CHECK(noManager.incomplete.contains(Source::Brew) && !noManager.warnings.isEmpty());
    const auto compact = checkInstalled(Source::Brew,AptCheck::Local,fake);
    CHECK(compact.monitorOnly && compact.indexedSize == -1);
    CHECK(compact.apps.size() == 1 && compact.checkedSource(Source::Brew));
    CHECK(compact.pendingUpdates().first().updateId() == fish.updateId());
    CHECK(Job(fish,Action::Update).installedVersion(fake) == "1.0");
    CHECK(Job(tool,Action::Install).installedVersion(fake).isEmpty());
    CHECK(Job(fish,Action::Remove).installedVersion(fake).isEmpty());
    qputenv("KOI_TEST_TAP","homebrew/core");
    qputenv("KOI_TEST_BUILD","make");
    qputenv("KOI_TEST_LIB","sound");
    const auto installedInfo = preview(fish,fake);
    CHECK(!installedInfo.canInstall() && !installedInfo.plan.checked);
    CHECK(!transact(fish,Action::Update,fake).ok);
    qputenv("KOI_TEST_DEPS","libsound");
    const auto reviewedFish = prepareUpdates({fish},fake).first();
    CHECK(reviewedFish.key() == fish.key() && reviewedFish.updateId() == fish.updateId());
    fish.approvedPlan = reviewedFish.approvedPlan;
    CHECK(fish.approvedPlan.formulaReview.contains("homebrew/core") && fish.approvedPlan.formulaReview.contains("make"));
    CHECK(fish.approvedPlan.checked && fish.approvedPlan.additional == QStringList{"libsound"});
    for (auto field : {"KOI_TEST_TAP","KOI_TEST_BUILD","KOI_TEST_LIB"}) {
        const auto initial = qgetenv(field);
        qputenv(field,initial == "homebrew/core" ? "another/tap" : "different");
        const auto altered = preview(fish,fake);
        CHECK(altered.canInstall() && !fish.approvedPlan.matches(altered.plan.operations));
        CHECK(!transact(fish,Action::Update,fake).ok);
        qputenv(field,initial);
    }
    qunsetenv("KOI_TEST_TAP");
    CHECK(!preview(fish,fake).canInstall() && !transact(fish,Action::Update,fake).ok);
    qputenv("KOI_TEST_TAP","homebrew/core");
    qputenv("KOI_TEST_DEPS","libchanged");
    CHECK(!transact(fish,Action::Update,fake).ok);
    qputenv("KOI_TEST_DEPS","libsound");
    auto stale = fish;
    stale.next = "1.1";
    CHECK(!preview(stale,fake).canInstall() && !transact(stale,Action::Update,fake).ok);
    CHECK(installedInfo.version == "1.2" && installedInfo.warning.contains("deprecated"));
    CHECK(fish.icon == "utilities-terminal" && fish.next == "1.2" && !tool.installed);
    std::stop_source stop;
    const auto aborted = transact(fish,Action::Update,fake,[&](const Progress &event) {
        if (event.cancellable) stop.request_stop();
    },stop.get_token());
    CHECK(aborted.canceled && !aborted.ok && stop.stop_requested());
    CHECK(fish.version == "1.0" && transact(fish, Action::Update, fake).ok);
    qunsetenv("KOI_TEST_TAP");
    qunsetenv("KOI_TEST_BUILD");
    qunsetenv("KOI_TEST_LIB");
    qunsetenv("KOI_TEST_DEPS");
    CHECK(removeApp(fish,fake,std::nullopt).ok);
}

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
#if defined(__GLIBC__)
    // Optional integration check against a real, read-only catalog. Measure
    // reclaimable pages rather than imposing one RSS ceiling on every catalog.
    if (argc == 2 && QByteArray(argv[1]) == "--catalog-memory") {
        auto residentKiB = []() -> qint64 {
            QFile status("/proc/self/status");
            if (status.open(QIODevice::ReadOnly))
                for (const auto &line : status.readAll().split('\n'))
                    if (line.startsWith("VmRSS:")) return line.simplified().split(' ').value(1).toLongLong();
            return -1;
        };
        const auto data = load(false,false,{},false,[](Catalog) {});
        const auto before = residentKiB();
        malloc_trim(0);
        const auto after = residentKiB();
        qInfo() << data.apps.size() << "entries, RSS in KiB" << before << "after extra trim" << after;
        return data.apps.isEmpty() || before < 0 || after < 0 || before - after > 64 * 1024 ||
               data.indexedSize != data.apps.size() || data.search(Filter::Packages,{}).isEmpty();
    }
#endif
    if (argc == 2 && QByteArray(argv[1]) == "--monitor-inventory") {
        const auto data = load(false,true,{},true);
        qInfo() << "Monitor inventory" << data.apps.size() << "indexed" << data.indexedSize;
        return data.apps.isEmpty() || data.indexedSize >= 0 ||
               std::any_of(data.apps.cbegin(),data.apps.cend(),[](const App &app) {
                   return !app.installed || app.listing || !app.desktop.isEmpty();
               });
    }
    if (argc == 3 && QByteArray(argv[1]) == "--simulate") {
        const auto deb = inspectDeb(QString::fromLocal8Bit(argv[2]));
        if (!deb.error.isEmpty()) { qWarning() << deb.error; return 1; }
        // Exercise the actual review logic and compare two independent plans.
        // Neither request permits applying the transaction.
        auto stablePlan = [](const App &app) {
            const auto first = debianPlan(app);
            const auto second = debianPlan(app);
            const bool stable = second.checked && first.matches(second.operations);
            qInfo() << app.id << "simulation" << stable << first.blocked << second.blocked;
            return stable;
        };
        const bool local = deb.app.matchesArchive() && stablePlan(deb.app);
        const auto catalog = load();
        bool remote = false;
        for (const App &app : catalog.apps) {
            if (app.source == Source::Apt && !app.installed && app.id == "ninja-build") {
                remote = stablePlan(app);
                break;
            }
        }
        return !(local && remote);
    }
    if (argc > 1 && QByteArray(argv[1]) == "--inventory") {
        QElapsedTimer timer;
        timer.start();
        const Catalog c = load();
        qInfo() << "Catalog" << c.apps.size() << "in" << timer.elapsed() << "ms" << c.warnings;
        qInfo() << "Installed" << c.search(Filter::Installed, {}).size() << "Flatpaks" << c.flatpaks
                << "System" << c.search(Filter::System, {}).size() << "All packages" << c.search(Filter::Packages, {}).size();
        for (const auto &a : c.apps) {
            if ((a.installed && a.graphical) || (a.source == Source::Flatpak && QStringList{"org.kde.kate",
                "org.kde.okular", "org.kde.elisa", "org.kde.kdenlive", "org.kde.kasts", "org.kde.filelight"}.contains(a.id)))
                qInfo() << a.provider() << a.id << a.name << a.technology() << a.icon << a.version;
        }
        timer.restart();
        for (int i = 0; i < 50; ++i) c.search(Filter::Discover, "kate");
        qInfo() << "50 catalog searches in" << timer.elapsed() << "ms";
        return c.apps.isEmpty();
    }
    try {
        verify();
        std::cout << "All engine checks passed.\n";
    } catch (const std::exception &e) {
        std::cerr << "Failed - " << e.what() << "\n";
        return 1;
    }
}
