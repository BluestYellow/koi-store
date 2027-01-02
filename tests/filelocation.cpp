#include "appimage.h"
#include "design.h"
#include "widgets.h"
#include <QApplication>
#include <QClipboard>
#include <QDBusConnection>
#include <QDeadlineTimer>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimer>
#ifdef STORE_CUTEFISH_CONTROLS
#include <ui/application.h>
#endif

using namespace Store;
#define CHECK(x) do { if (!(x)) { qCritical() << __LINE__ << #x; return 1; } } while (false)

class FileManager : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.freedesktop.FileManager1")
public:
    QStringList selected;
    QList<QUrl> opened;
public Q_SLOTS:
    void ShowItems(const QStringList &items,const QString &) { selected.append(items); }
    void openFolder(const QUrl &url) { opened.append(url); }
};

int main(int argc,char **argv) {
    QTemporaryDir home;
    CHECK(home.isValid());
    qputenv("HOME",home.path().toUtf8());
    qputenv("XDG_DATA_HOME",home.filePath("Apps #1 & 2%").toUtf8());
    QApplication application(argc,argv);
#ifdef STORE_CUTEFISH_CONTROLS
    using Toolkit = cutefish::ui::Application;
    Toolkit toolkit(argc,argv,Toolkit::Platform::Embedded);
#endif
    FileManager manager;
    auto bus = QDBusConnection::sessionBus();
    CHECK(bus.registerService("org.freedesktop.FileManager1"));
    CHECK(bus.registerObject("/org/freedesktop/FileManager1",&manager,QDBusConnection::ExportAllSlots));
    QDesktopServices::setUrlHandler("file",&manager,"openFolder");

    auto record = std::make_shared<Image::Entry>();
    record->id = Image::newId();
    record->current.digest = QString(64,'a');
    const auto path = record->path();
    const auto dir = QFileInfo(path).absolutePath();
    CHECK(dir.startsWith(home.path()+"/") && QDir().mkpath(dir));
    QFile image(path);
    CHECK(image.open(QIODevice::WriteOnly));
    image.close();
    App app;
    app.source = Source::AppImage;
    app.installed = true;
    app.image = record;
    QWidget page;
    page.setStyleSheet(Design::style(Design::appearance(false,true)));
    Preview preview;
    Widgets::packageSummary(new QVBoxLayout(&page),app,preview,preview.review(app));
    page.resize(490,260);
    page.show();
    QApplication::processEvents();
    auto link = page.findChild<QTextBrowser *>("detailValue");
    CHECK(link && link->isVisible() && link->focusPolicy() != Qt::NoFocus);
    CHECK(link->toPlainText() == "~"+path.mid(home.path().size()));
    CHECK(!link->openLinks() && !link->openExternalLinks());
    auto mouse = [&](QEvent::Type type,int x) {
        auto viewport = link->viewport();
        QPoint p(x,6);
        QMouseEvent event(type,p,viewport->mapToGlobal(p),type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(viewport,&event);
    };
    mouse(QEvent::MouseButtonPress,3);
    mouse(QEvent::MouseMove,70);
    mouse(QEvent::MouseButtonRelease,70);
    CHECK(link->textCursor().hasSelection());
    link->selectAll();
    link->copy();
    CHECK(QApplication::clipboard()->text() == link->toPlainText());
    CHECK(manager.selected.isEmpty() && manager.opened.isEmpty());
    link->moveCursor(QTextCursor::Start);
    mouse(QEvent::MouseButtonPress,3);
    mouse(QEvent::MouseButtonRelease,3);
    const auto uri = QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
    CHECK(manager.selected == QStringList{uri} && manager.opened.isEmpty());
    auto enter = [&] {
        QKeyEvent event(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QApplication::sendEvent(link,&event);
        QApplication::processEvents();
    };
    enter();
    CHECK(manager.selected.size() == 2 && manager.selected.last() == uri);
    bus.unregisterObject("/org/freedesktop/FileManager1");
    enter();
    QDeadlineTimer timeout(1200);
    while (manager.opened.isEmpty() && !timeout.hasExpired())
        QApplication::processEvents(QEventLoop::AllEvents,25);
    CHECK(manager.opened == QList<QUrl>{QUrl::fromLocalFile(dir)});
    CHECK(image.remove());
    enter();
    CHECK(manager.opened.size() == 2 && manager.opened.last() == QUrl::fromLocalFile(dir));
    CHECK(QDir().rmdir(dir));
    bool warned = false;
    QTimer::singleShot(0,[&] {
        if (auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            warned = true;
            dialog->reject();
        }
    });
    enter();
    CHECK(warned && manager.opened.size() == 2);
    QDesktopServices::unsetUrlHandler("file");
    return 0;
}
#include "filelocation.moc"
