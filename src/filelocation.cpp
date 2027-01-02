#include "widgets.h"
#include "design.h"
#include "i18n.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDesktopServices>
#include <QFileInfo>
#include <QKeyEvent>
#include <QTextBrowser>

namespace Widgets {
namespace {
// Only FileManager1 receives the file URL. A desktop handler must never launch the AppImage.
void openFolder(QWidget *parent, const QString &directory) {
    if (!QFileInfo(directory).isDir() || !QDesktopServices::openUrl(QUrl::fromLocalFile(directory)))
        messageDialog(parent,Koi::tr("Could not open the folder"),directory);
}

void showFile(QWidget *parent, const QString &path) {
    const QFileInfo file(path);
    const auto directory = file.absolutePath();
    if (!file.isFile()) return openFolder(parent,directory);
    auto request = QDBusMessage::createMethodCall("org.freedesktop.FileManager1","/org/freedesktop/FileManager1",
                                                  "org.freedesktop.FileManager1","ShowItems");
    request << QStringList{QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded)} << QString();
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(request,3000),parent);
    QObject::connect(watcher,&QDBusPendingCallWatcher::finished,parent,[parent,directory,watcher] {
        watcher->deleteLater();
        if (watcher->isError()) openFolder(parent,directory);
    });
}

class LocationLink final : public QTextBrowser {
    const QString file;
public:
    LocationLink(const QString &value, const QString &path) : file(path) {
        setObjectName("detailValue");
        setAccessibleName(value);
        setToolTip(Koi::tr("Show in File Manager"));
        setAccessibleDescription(toolTip());
        setOpenLinks(false);
        setOpenExternalLinks(false);
        setTabChangesFocus(true);
        setFont(Design::font(12));
        setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFrameStyle(QFrame::NoFrame);
        document()->setDocumentMargin(0);
        QTextCharFormat format;
        format.setAnchor(true);
        format.setAnchorHref(QUrl::fromLocalFile(QFileInfo(path).absolutePath()).toString(QUrl::FullyEncoded));
        format.setFontUnderline(true);
        textCursor().insertText(value,format);
        moveCursor(QTextCursor::Start);
        connect(this,&QTextBrowser::anchorClicked,this,[this] { showFile(this,file); });
        QSizePolicy policy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }
    QSize minimumSizeHint() const override { return {0,fontMetrics().height()+2}; }
    QSize sizeHint() const override { return minimumSizeHint(); }
    int heightForWidth(int width) const override {
        document()->setTextWidth(qMax(1,width-2));
        return qCeil(document()->size().height())+2;
    }
    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            showFile(this,file);
        else QTextBrowser::keyPressEvent(event);
    }
};
}

QWidget *fileLocation(const QString &value, const QString &path) {
    return new LocationLink(value,path);
}
}
