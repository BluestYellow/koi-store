#include "controls.h"
#include "appimage.h"
#include <QMessageBox>
#include "i18n.h"
#include "window.h"
#include "sources.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QDir>
#include <QLocale>
#include <QUrl>
#include <QDBusConnection>
#include <QDBusAbstractAdaptor>
#include <unistd.h>
#include <QDBusMessage>
#include <QSettings>
#include <QTranslator>
#ifdef STORE_CUTEFISH_CONTROLS
#include <base/event_loop.h>
#include <ui/application.h>
#include <QSocketNotifier>
#endif

class Activation final : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.koi.Store")
public:
    explicit Activation(Window *window) : QDBusAbstractAdaptor(window), store(window) {}
public Q_SLOTS:
    void activateStore(const QString &file, const QString &component) {
        store->activateStore(file,component);
    }
private:
    Window *store;
};

int main(int argc, char **argv) {
    if (geteuid() == 0) {
        qWarning("Run Koi Store as your regular desktop user.");
        return 1;
    }
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    QApplication app(argc, argv);
    QTranslator language;
    if (language.load(QLocale::system(), "koi-store", "_", ":/i18n")) {
        QLocale::setDefault(QLocale::system());
        app.installTranslator(&language);
    }
    app.setOrganizationName("Koi");
    app.setApplicationName("koi-store");
    app.setApplicationDisplayName("Koi Store");
    app.setDesktopFileName("org.koi.Store");
    app.setApplicationVersion(STORE_VERSION);
    app.setWindowIcon(QIcon(":/org.koi.Store.svg"));
    QCommandLineParser parser;
    parser.setApplicationDescription(Koi::tr("Koi Store helps you find and manage applications on Cutefish."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("package", Koi::tr("Review a local package, Flatpak source, or AppStream link."), "[file or link]");
    parser.addOption({"background",Koi::tr("Monitor updates only when enabled in preferences.")});
#ifdef STORE_UI_TESTS
    parser.addOption({"smoke-test", "Render the interface offscreen and exit without installing software."});
#endif
    parser.addOption({"show-app", Koi::tr("Open a catalog entry by package ID."), "id"});
    parser.addOption({"launch-appimage",Koi::tr("Open a managed AppImage by installation ID."),"id"});
    parser.addOption({"run-appimage-once",Koi::tr("Run one reviewed local AppImage."),"sha256"});
    parser.addOption({"without-fuse",Koi::tr("Use extraction for a one-time launch.")});
    parser.process(app);
    const auto path = parser.positionalArguments().value(0);
#ifdef STORE_UI_TESTS
    const bool smoke = parser.isSet("smoke-test");
#else
    constexpr bool smoke = false;
#endif
    // Menu launches need an independent lifetime, even when a store window is open.
    if (parser.isSet("launch-appimage") || parser.isSet("run-appimage-once")) {
        const auto id = parser.value("launch-appimage");
        const auto digest = parser.value("run-appimage-once");
        const bool extract = parser.isSet("without-fuse");
        if (smoke || parser.isSet("background") || parser.isSet("show-app") ||
            (parser.isSet("launch-appimage") && parser.isSet("run-appimage-once")) ||
            (parser.isSet("launch-appimage") ? (id.isEmpty() || !parser.positionalArguments().isEmpty() || extract)
             : (digest.size() != 64 || parser.positionalArguments().size() != 1 || !QDir::isAbsolutePath(path)))) return 2;
        app.setQuitOnLastWindowClosed(false);
        QThreadPool::globalInstance()->start([&app,id,digest,path,extract] {
            auto error = id.isEmpty() ? Store::Image::runOnce(path,digest,extract) : Store::Image::launch(id);
            QMetaObject::invokeMethod(&app,[error] {
                if (!error.isEmpty()) QMessageBox::warning(nullptr,Koi::tr("AppImage launch failed"),error);
                QCoreApplication::exit(error.isEmpty() ? 0 : 1);
            });
        });
        return app.exec();
    }
    if (parser.isSet("without-fuse")) return 2;
    const bool background = !smoke && parser.isSet("background");
    const int mode = QSettings().value("updates/mode",0).toInt();
    if (background && (mode < 1 || mode > 2)) return 0;
    if (smoke && app.platformName() != "offscreen") return 2;
#ifdef STORE_CUTEFISH_CONTROLS
    namespace ui = cutefish::ui;
    ui::Application toolkit(argc,argv,ui::Application::Platform::Embedded);
    Controls::installMenuHost();
    QSocketNotifier events(toolkit.loop().fd(),QSocketNotifier::Read);
    QObject::connect(&events,&QSocketNotifier::activated,&app,[&toolkit] { toolkit.loop().dispatch(); });
#endif
    const auto link = Store::appstreamId(path);
    if (path.startsWith("appstream:",Qt::CaseInsensitive) && link.isEmpty()) {
        qWarning("Invalid AppStream link.");
        return 2;
    }
    const QUrl url(path);
    if (link.isEmpty() && !path.isEmpty() && !QDir::isAbsolutePath(path) && !url.scheme().isEmpty() &&
        (!url.isLocalFile() || (!url.host().isEmpty() && url.host() != "localhost"))) {
        qWarning("Only local packages and AppStream links are supported.");
        return 2;
    }
    const auto file = !link.isEmpty() || path.isEmpty() ? QString() :
        QUrl(path).isLocalFile() ? QUrl(path).toLocalFile() : QFileInfo(path).absoluteFilePath();
    const auto component = link.isEmpty() ? parser.value("show-app") : link;
    auto bus = QDBusConnection::sessionBus();
    if (!smoke && bus.isConnected() && !bus.registerService("org.koi.Store")) {
        if (background) return 0;
        auto call = QDBusMessage::createMethodCall("org.koi.Store","/org/koi/Store","org.koi.Store","activateStore");
        call << file << component;
        if (bus.call(call,QDBus::Block,3000).type() != QDBusMessage::ErrorMessage) return 0;
        qWarning("Unable to open the running Koi Store window.");
        return 1;
    }
    Window window(smoke,file,component,background);
    if (!smoke && bus.isConnected()) {
        new Activation(&window);
        if (!bus.registerObject("/org/koi/Store",&window,QDBusConnection::ExportAdaptors)) {
            qWarning("Unable to register Koi Store for desktop activation.");
            return 1;
        }
    }
    if (!background) window.show();
    return app.exec();
}

#include "main.moc"
