#include "appimage.h"
#include "i18n.h"
#include "window.h"
#include "surface.h"
#include "chrome.h"
#include "removal.h"
#include "controls.h"
#include "widgets.h"
#include <QApplication>
#include <QAccessible>
#include <QClipboard>
#include <QCloseEvent>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QComboBox>
#include <QSettings>
#include <QSemaphore>
#include <QDBusConnection>
#include <QDateTime>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPixmapCache>
#include <QProcess>
#include <QScrollBar>
#include <QShortcut>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QUrl>

using namespace Widgets;
using namespace Store;

// Report the exact predicate even when several checks fail in the same run.
#define UI_CHECK(...) do { \
    if (!(__VA_ARGS__)) { \
        qCritical().noquote() << __FILE__ << __LINE__ << Q_FUNC_INFO << #__VA_ARGS__; \
        uiPassed = false; \
    } \
} while (false)

bool Window::capture(const QString &name) {
    QApplication::processEvents();
    UI_CHECK(Design::listings().iconWorkers.waitForDone(5000));
    QApplication::processEvents();
    auto image = grab();
    const auto dir = qEnvironmentVariable("STORE_TEST_OUTPUT");
    if (!dir.isEmpty() && !image.save(dir + "/" + name + ".png")) return false;
    return !image.isNull();
}

void Window::verifyAbout(const QString &name) {
    QPushButton *about = nullptr;
    for (auto b : centralWidget()->findChildren<QPushButton *>("nav"))
        if (b->accessibleName() == Koi::tr("About")) about = b;
    if (!about || !about->isVisible() || about->focusPolicy() != Qt::TabFocus) {
        UI_CHECK(false);
        return;
    }
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        UI_CHECK(dialog->windowTitle() == Koi::tr("About %1").arg(QApplication::applicationDisplayName()));
        bool versionShown = false;
        for (auto text : dialog->findChildren<QLabel *>())
            if (text->isVisible() && text->text() == Koi::tr("Version %1").arg(QApplication::applicationVersion()))
                versionShown = text->width() > text->fontMetrics().horizontalAdvance(text->text());
        UI_CHECK(versionShown);
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/" + name + ".png"));
        const auto url = QStringLiteral("https://github.com/BluestYellow/koi-store");
        QPushButton *copy = nullptr;
        QPushButton *github = nullptr;
        for (auto b : dialog->findChildren<QPushButton *>("text")) {
            if (b->text() == Koi::tr("Copy Details")) copy = b;
            if (b->text() == Koi::tr("View on GitHub")) github = b;
        }
        UI_CHECK(github && github->isVisible() && github->isEnabled() && github->toolTip() == url);
        if (copy) {
            copy->click();
            const auto details = QApplication::clipboard()->text();
            UI_CHECK(copy->text() == Koi::tr("Copied") && details.contains(QApplication::applicationVersion())
                && details.contains(QT_VERSION_STR) && details.contains(QApplication::desktopFileName())
                && details.endsWith(url));
        } else UI_CHECK(false);
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
        QApplication::sendEvent(dialog,&escape);
        if (dialog->isVisible()) { UI_CHECK(false); dialog->reject(); }
    });
    about->click();
}

void Window::verifySidebar() {
    UI_CHECK(navigation.size() == 4 && navigation.at(0).first == Filter::Discover &&
             navigation.at(1).first == Filter::Installed && navigation.at(2).first == Filter::Updates &&
             navigation.at(3).second->text() == "Activity");
    for (const auto &[filter,b] : std::as_const(navigation)) {
        UI_CHECK(b->focusPolicy() == Qt::TabFocus);
        UI_CHECK(b->isChecked() == (filter == section));
        if (!b->isChecked()) continue;
        const auto image = b->grab().toImage();
        UI_CHECK(image.pixelColor(image.width()/2,0) != theme.accent);
        UI_CHECK(image.pixelColor(image.width()*4/5,image.height()/2) != theme.rail);
    }
}

void Window::verifyDialog(const QString &name) {
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        auto cancel = dialog->findChild<QPushButton *>("cancel");
        UI_CHECK(cancel && cancel->isDefault());
        UI_CHECK(cancel && cancel->width() > 40 && cancel->height() > 20);
#ifdef STORE_CUTEFISH_CONTROLS
        UI_CHECK(cancel && cancel->parentWidget()->height() == dialog->height());
#endif
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/" + name + ".png"));
        if (cancel) cancel->click();
        else { UI_CHECK(false); dialog->reject(); }
    });
    UI_CHECK(!messageDialog(this,"Remove Example?","Example package for testing. No software will change.","Remove",true));
    // The offscreen platform has no compositor to reactivate the owner.
    activateWindow();
    QApplication::processEvents();
}

// Expand the disclosure and check what the user can actually read.
static bool showsDetails(QDialog *dialog, const QStringList &expected) {
    auto toggle = dialog->findChild<QPushButton *>("technicalDetails");
    if (!toggle || !toggle->isVisible() || !toggle->isEnabled()) return false;
    toggle->click();
    QApplication::processEvents();
    QStringList shown;
    for (auto field : dialog->findChildren<QWidget *>("detailValue"))
        if (field->isVisible()) shown << field->accessibleName();
    for (auto caption : dialog->findChildren<QLabel *>())
        if (caption->isVisible()) shown << caption->text();
    toggle->click();
    for (const auto &item : expected) {
        if (item.isEmpty() || !shown.contains(item)) {
            qWarning() << "Missing reviewed field" << item;
            return false;
        }
    }
    return true;
}

void Window::verifyInstall(const QString &name, bool local) {
    App sample;
    sample.source = local ? Source::File : Source::Flatpak;
    sample.name = local ? "Example" : "Amberol";
    sample.id = local ? "example" : "io.bassi.Amberol";
    sample.arch = local ? "amd64" : "x86_64";
    sample.version = "1.2.3";
    if (!local) sample.icon = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
        "icons/Cutefish/apps/scalable/cutefish-music.svg");
    Store::Preview info;
    info.downloadSize = "5.5 MB";
    if (local) sample.archiveDigest = QString(64,'b');
    else info.revision = QString(64,'a');
    info.summary = "Description shown on the package page";
    info.license = "GPL-3.0-or-later";
    if (!local) {
        sample.origin = "flathub";
        sample.flathub = true;
        sample.scope = "system";
        sample.ref = sample.id + "/x86_64/stable";
        sample.runtime = "org.gnome.Platform/x86_64/51";
        info.installedSize = "11.8 MB";
        info.runtime = {"GNOME Platform 51","435.0 MB","1.1 GB"};
        Store::readPermissions(info,sample.id,"[Application]\nname=" + sample.id +
            "\n[Context]\nfilesystems=xdg-music:ro;\nsockets=pulseaudio;\ndevices=dri;\n");
    }
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        auto cancel = dialog->findChild<QPushButton *>("cancel");
        auto install = dialog->findChild<QPushButton *>("action");
        UI_CHECK(cancel && cancel->isDefault() && install && !install->isDefault());
        if (!install || !cancel) { UI_CHECK(false); dialog->reject(); return; }
        auto review = dialog->findChild<QScrollArea *>();
        if (!review) { UI_CHECK(false); dialog->reject(); return; }
        UI_CHECK(review->mapTo(dialog,QPoint(review->width(),0)).x() == dialog->width());
        for (auto card : review->findChildren<QFrame *>("panel"))
            UI_CHECK(card->layout()->contentsMargins() == QMargins(16,12,16,12));
        UI_CHECK(!cancel->hasFocus() && !install->hasFocus() && dialog->findChild<QPushButton *>("technicalDetails") != nullptr);
        UI_CHECK(!dialog->findChildren<QWidget *>("detailValue").isEmpty());
        QStringList labels;
        for (auto item : dialog->findChildren<QLabel *>())
            if (item->isVisible()) labels << item->text();
        UI_CHECK(labels.contains("Version 1.2.3"));
        if (!local) UI_CHECK(labels.contains("Permissions") && labels.contains("Audio and microphone"));
        if (local) UI_CHECK(labels.join(" ").contains("administrator") &&
            showsDetails(dialog,{"File size",info.downloadSize,"SHA-256",sample.archiveDigest}));
        else UI_CHECK(labels.contains("440.5 MB") && labels.join(" ").contains("GNOME Platform 51") &&
            showsDetails(dialog,{"Remote","flathub","Branch","stable","Reviewed commit",info.revision}));
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/" + name + ".png"));
        if (local) {
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
            QApplication::sendEvent(dialog,&escape);
            if (dialog->isVisible()) { UI_CHECK(false); dialog->reject(); }
        } else if (!darkPreview) {
            QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
            QApplication::sendEvent(review,&enter);
            if (dialog->isVisible()) { UI_CHECK(false); dialog->reject(); }
        } else cancel->click();
    });
    UI_CHECK(!installDialog(this,sample,info));
    if (!local) {
        QTimer::singleShot(0,this,[&] {
            auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!modal) { UI_CHECK(false); return; }
            auto consent = modal->findChild<QCheckBox *>("unknownPermissions");
            auto apply = modal->findChild<QPushButton *>("action");
            UI_CHECK(consent && apply && !apply->isEnabled());
            if (consent) consent->click();
            UI_CHECK(apply && apply->isEnabled());
            modal->reject();
        });
        Preview incomplete;
        Store::readPermissions(incomplete,sample.id,"[Application]\nname=" + sample.id +
                               "\n[Context]\nshared=network;\nfilesystems=home;\\q;\n");
        UI_CHECK(!installDialog(this,sample,incomplete));
    }
    busy("Installing " + sample.name,true,&sample);
    int idleActions = 0;
    for (auto button : centralWidget()->findChildren<QPushButton *>()) {
        if (!button->property("idleAction").toBool()) continue;
        ++idleActions;
        UI_CHECK(!button->isEnabled());
    }
    UI_CHECK(idleActions >= 2);
    QCloseEvent close;
    closeEvent(&close);
    UI_CHECK(!close.isAccepted() && !isVisible() && writing);
    show();
    UI_CHECK(progress->maximum() == 0 && percent->isHidden());
    updateProgress({local ? "Downloading packages…" : "GNOME Platform 51 (1 of 2)",63,"4.2 MB/s"});
    QApplication::processEvents();
    UI_CHECK(footer->isVisible() && progress->value() == 63 && percent->text() == "63%");
    UI_CHECK(stage->text().contains(sample.provider()) && rate->isVisible() && dismiss->isHidden());
    if (!saveDir.isEmpty()) {
        UI_CHECK(capture(name + "-activity"));
        UI_CHECK(centralWidget()->grab(footer->geometry()).save(saveDir + "/" + name + "-progress.png"));
    }
    updateProgress({"Finishing up…"});
    UI_CHECK(progress->maximum() == 0 && percent->isHidden() && rate->isHidden());
    busy({});
    UI_CHECK(footer->isHidden());
    for (auto button : centralWidget()->findChildren<QPushButton *>())
        if (button->property("idleAction").toBool()) UI_CHECK(button->isEnabled());
    activateWindow();
    QApplication::processEvents();
}

void Window::verifyRemoval(const QString &name, bool available, RemovalChoice expected, Source provider) {
    App sample;
    sample.name = "Amberol";
    sample.icon = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
        "icons/Cutefish/apps/scalable/cutefish-music.svg");
    sample.id = "io.bassi.Amberol";
    sample.arch = "x86_64";
    sample.installed = true;
    sample.source = Source::Flatpak;
    sample.scope = "system";
    sample.flathub = true;
    sample.origin = "flathub";
    sample.ref = sample.id + "/x86_64/stable";
    Store::RemovalReview review;
    if (provider != Source::Flatpak) {
        sample = {};
        sample.source = provider;
        sample.name = sample.id = provider == Source::Brew ? "jq" : "example-player";
        sample.installed = true;
        sample.version = "1.2.3";
        sample.arch = "amd64";
        review = Store::reviewRemoval(sample);
    } else if (available) review = {QDir::homePath()+"/.var/app/"+sample.id,{},"sample"};
    else review.reason = "Another installation or branch may use this folder.";
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        auto cancel = dialog->findChild<QPushButton *>("cancel");
        auto remove = dialog->findChild<QPushButton *>("remove");
        auto deep = dialog->findChild<QCheckBox *>("deepCleanup");
        UI_CHECK(cancel && cancel->isDefault() && !cancel->hasFocus() && remove && !remove->isDefault());
        UI_CHECK(bool(deep) == available && (!deep || !deep->isChecked()));
        if (provider != Source::Flatpak) {
            QStringList captions;
            for (auto field : dialog->findChildren<QLabel *>()) captions << field->text();
            UI_CHECK(captions.contains(review.reason) && !captions.join(" ").contains("Deep cleanup"));
        }
        if (deep && expected != RemovalChoice::Remove) {
            deep->click();
            UI_CHECK(remove && remove->text() == "Remove and Clean Up");
        }
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/" + name + ".png"));
        if (expected == RemovalChoice::Cancel) {
            QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
            QApplication::sendEvent(dialog,&enter);
            if (dialog->isVisible()) { UI_CHECK(false); dialog->reject(); }
        } else if (remove) remove->click();
        else dialog->reject();
    });
    UI_CHECK(removalDialog(this,sample,review) == expected);
    activateWindow();
    QApplication::processEvents();
}

void Window::verifySetup(const QString &suffix) {
    const auto saved = catalog;
    catalog = {};
    catalog.flatpakState = FlatpakState::NoSources;
    auto emptyHeading = [&](const QString &topic) {
        navigate(Filter::AllApps,topic);
        render(QList<int>{});
        QApplication::processEvents();
        // Previous pages can still have hidden labels awaiting deferred deletion.
        for (auto title : container->findChildren<QLabel *>("emptyTitle"))
            if (title->isVisible()) return title->text();
        return QString{};
    };
    UI_CHECK(emptyHeading("Popular Apps") == "No ratings available");
    UI_CHECK(emptyHeading("New Releases") == "No recent releases");

    auto findAction = [&](const QString &text) -> QPushButton * {
        if (scrollArea) for (auto b : scrollArea->findChildren<QPushButton *>())
            if (b->text() == text) return b;
        return nullptr;
    };
    auto click = [&](const QString &text) {
        if (auto b = findAction(text)) b->click();
        else { qWarning() << "Missing setup action" << text; UI_CHECK(false); }
    };
    navigate(Filter::Discover);
    UI_CHECK(capture("setup" + suffix));
    auto suggestion = findAction("Set Up Flatpak");
    auto browse = findAction("Show All Apps");
    UI_CHECK(suggestion && browse && suggestion->mapTo(this,QPoint()).y() > browse->mapTo(this,QPoint()).y());
    click("Set Up Flatpak");
    UI_CHECK(section == Filter::Flatpak && capture("setup-flatpak" + suffix));
    auto cancelReview = [&](const QString &action, const QString &file) {
        auto add = findAction(action);
        if (!add) { UI_CHECK(false); return; }
        QTimer::singleShot(0,add,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { UI_CHECK(dialog); return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            UI_CHECK(cancel && cancel->isDefault());
            if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/" + file + suffix + ".png"));
            dialog->reject();
        });
        add->click();
        UI_CHECK(!loading);
        activateWindow();
    };
    cancelReview("Add Flathub…","setup-review");
    for (auto state : {FlatpakState::Disabled,FlatpakState::Configured,FlatpakState::Unavailable}) {
        catalog.flatpakState = state;
        render();
        UI_CHECK(!findAction("Add Flathub…") && findAction("Software Sources"));
    }
    catalog.flatpakState = FlatpakState::Missing;
    render();
    click("Copy Command");
    UI_CHECK(QApplication::clipboard()->text() == "sudo apt install flatpak");
    back();
    click("Set Up Homebrew");
    UI_CHECK(section == Filter::Brew && capture("setup-brew" + suffix));
    UI_CHECK(!findAction("Copy Command") && findAction("Check Again"));
    cancelReview("Install Homebrew…","setup-brew-review");
    back();
    click("Dismiss");
    UI_CHECK(!findAction("Set Up Homebrew") && !findAction("Set Up Flatpak"));
    suggestionsDismissed = false;
    catalog.flatpakState = FlatpakState::Configured;
    catalog.brew = "/example/bin/brew";
    render();
    UI_CHECK(findAction("Check Flatpak") != nullptr);
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        for (auto action : dialog->findChildren<QPushButton *>()) {
            if (action->text() == "Manage Homebrew") { action->click(); return; }
        }
        dialog->reject();
        UI_CHECK(false);
    });
    sourcesDialog({});
    activateWindow();
    QApplication::processEvents();
    UI_CHECK(section == Filter::Brew && findAction("Retry Inventory") && !findAction("Install Homebrew…"));
    back();
    UI_CHECK(!findAction("Set Up Homebrew") && !findAction("Set Up Flatpak"));
    catalog = saved;
    render();
}

void Window::verifyBatch(const QString &name) {
    const auto incomplete = catalog.incomplete;
    const auto confirmed = catalog.confirmedUpdates;
    catalog.confirmedUpdates = {Source::Apt,Source::Flatpak};
    catalog.incomplete.clear();
    App one, two;
    one.id = one.name = "Editor";
    one.installed = true;
    one.next = "2.1";
    one.version = "2.0";
    one.approvedPlan.checked = true;
    one.updateBytes = 4200000;
    const auto summary = Design::summary(one);
    UI_CHECK(summary.contains("2.0 → 2.1") && summary.contains("MB"));
    auto unknown = one;
    unknown.updateBytes = -1;
    UI_CHECK(Design::summary(unknown).contains("size unavailable"));

    two = one;
    two.id = "org.example.Player";
    two.name = "Player";
    two.source = Source::Flatpak;
    two.origin = "flathub";
    two.scope = "user";
    two.arch = "x86_64";
    two.ref = two.id + "/x86_64/stable";
    two.revision = QString(64,'a');
    const QString unsupported = "[Application]\nname=" + two.id + "\n[Context]\nfuture=access;\n";
    two.accessChanges = comparePermissions(two.id,unsupported,unsupported);
    QTimer::singleShot(0,this,[&] {
        auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!modal) { UI_CHECK(false); return; }
        const auto choices = modal->findChildren<QCheckBox *>("updateChoice");
        UI_CHECK(choices.size() == 2 && !choices.last()->isEnabled() && !choices.last()->isChecked());
        auto apply = modal->findChild<QPushButton *>("action");
        UI_CHECK(apply && apply->text() == "Update Selected");
        // A stale check state on a disabled item must never enter the approved list.
        if (choices.size() == 2) choices.last()->setChecked(true);
        modal->accept();
    });
    const auto safe = reviewUpdates({one,two});
    UI_CHECK(safe.size() == 1 && safe.first().id == one.id);
    const auto paths = "[Application]\nname=" + two.id + "\n[Context]\nfilesystems=";
    two.accessChanges = comparePermissions(two.id,paths + "home;!~;",paths + "!~;home;");
    QTimer::singleShot(0,this,[&] {
        auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!modal) { UI_CHECK(false); return; }
        auto choice = modal->findChild<QCheckBox *>("updateChoice");
        UI_CHECK(choice && !choice->isEnabled() && !choice->isChecked());
        modal->accept();
    });
    UI_CHECK(reviewUpdates({two}).isEmpty());
    const QString installed = "[Application]\nname=" + two.id + "\n[Context]\nshared=network;\n";
    const auto candidate = installed + "filesystems=home;\nsockets=pulseaudio;\n";
    two.accessChanges = comparePermissions(two.id,installed,candidate);
    UI_CHECK(two.accessChanges.text.contains("Audio and microphone") && two.accessChanges.changed);
    QTimer::singleShot(0,this,[&] {
        auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!modal) { UI_CHECK(false); return; }
        const auto choices = modal->findChildren<QCheckBox *>("updateChoice");
        auto toggle = modal->findChild<QPushButton *>("toggleSelection");
        auto apply = modal->findChild<QPushButton *>("action");
        if (choices.size() != 2 || !toggle || !apply) { UI_CHECK(false); modal->reject(); return; }
        auto warning = modal->findChild<QLabel *>("accessChanges");
        UI_CHECK(warning && warning->isVisible() && warning->text() == two.accessChanges.text);
        UI_CHECK(!choices.last()->isChecked() && choices.last()->isEnabled());
        UI_CHECK(apply->text() == "Update Selected" && choices.last()->accessibleDescription().contains("flathub"));
        toggle->click();
        UI_CHECK(!apply->isEnabled() && !choices.first()->isChecked() && !choices.last()->isChecked());
        toggle->click();
        UI_CHECK(!choices.last()->isChecked());
        choices.last()->click();
        UI_CHECK(apply->text() == "Update All");
        choices.first()->click();
        UI_CHECK(apply->isEnabled() && apply->text() == "Update Selected");
        modal->layout()->activate();
        UI_CHECK(toggle->width() >= toggle->fontMetrics().horizontalAdvance(toggle->text()) + 24);
        auto area = modal->findChild<QScrollArea *>();
        UI_CHECK(area && area->verticalScrollBar()->maximum() == 0);
        auto group = area ? area->findChild<QFrame *>("panel") : nullptr;
        UI_CHECK(group && area->viewport()->height() - group->height() < 80);

        if (!saveDir.isEmpty()) UI_CHECK(modal->grab().save(saveDir + "/" + name + ".png"));
        modal->accept();
    });
    const auto chosen = reviewUpdates({one,two});
    UI_CHECK(chosen.size() == 1 && chosen.first().id == two.id);
    catalog.incomplete.insert(Source::Apt);
    QTimer::singleShot(0,this,[&] {
        auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!modal) { UI_CHECK(false); return; }
        auto choice = modal->findChild<QCheckBox *>("updateChoice");
        UI_CHECK(choice && !choice->isEnabled() && !choice->isChecked());
        modal->reject();
    });
    UI_CHECK(reviewUpdates({one}).isEmpty());
    catalog.incomplete = incomplete;
    catalog.confirmedUpdates = confirmed;
}

void Window::verifyContrast() {
    UI_CHECK(Design::contrast(theme.muted,theme.panel) >= 4.5);
    UI_CHECK(Design::contrast(theme.muted,theme.rail) >= 4.5);
    UI_CHECK(Design::contrast(Qt::white,theme.accent) >= 4.5);
#ifdef STORE_CUTEFISH_CONTROLS
    UI_CHECK(Design::contrast(Qt::white,theme.danger) >= 4.5);
    // A row separator must stay one physical pixel at fractional and high scales.
    auto line = centralWidget()->findChild<QFrame *>("rule");
    if (line && line->isVisible()) {
        auto pixels = line->grab().toImage();
        if (pixels.height() > 1)
            UI_CHECK(pixels.pixelColor(pixels.width()/2,0) != pixels.pixelColor(pixels.width()/2,1));
    }
#endif
}

void Window::historyButton(const QString &id, bool enabled, bool click) {
    QApplication::processEvents();
    auto group = layout->itemAt(0)->widget()->findChild<QWidget *>("history");
    auto b = group ? group->findChild<QPushButton *>(id) : nullptr;
    if (!b || !b->isVisible() || b->isEnabled() != enabled || b->width() < 24 || b->height() < 24 ||
        group->childAt(b->geometry().center()) != b) {
        qWarning() << "Unexpected navigation button state" << id << b << (b ? b->geometry() : QRect());
        UI_CHECK(false);
        return;
    }
    if (click) b->click();
}

void Window::checkPicker(QComboBox *box,const QString &name,bool select) {
    if (!box) { UI_CHECK(false); return; }
    auto press = [](QWidget *widget,Qt::Key code) {
        QKeyEvent key(QEvent::KeyPress,code,Qt::NoModifier);
        QApplication::sendEvent(widget,&key);
    };
    const int previous = box->currentIndex();
    if (select) press(box,Qt::Key_Space);
    else box->showPopup();
    QApplication::processEvents();
    auto menu = QApplication::activePopupWidget();
    if (!menu || menu->objectName() != "cutefishMenu") {
        qWarning() << "Missing Cutefish menu" << name;
        box->hidePopup();
        UI_CHECK(false);
        return;
    }
    if (!saveDir.isEmpty()) UI_CHECK(menu->grab().save(saveDir + "/" + name + ".png"));
    if (select) {
        press(menu,Qt::Key_Down);
        press(menu,Qt::Key_Return);
    } else press(menu,Qt::Key_Escape);
    QApplication::processEvents();
    if (QApplication::activePopupWidget() || box->currentIndex() != previous + int(select)) {
        qWarning() << "Unexpected selection" << name << box->currentIndex();
        box->hidePopup();
        UI_CHECK(false);
    }
}

void Window::verifyListReturn(const QString &name) {
    if (!model || !model->rowCount()) return;
    QApplication::processEvents();
    auto bar = list->verticalScrollBar();
    bar->setValue(qMin(156,bar->maximum()));
    const int position = bar->value();
    const QPoint point(40,Design::rowHeight()/2);
    const auto index = list->indexAt(point);
    if (!index.isValid()) { UI_CHECK(false); return; }
    UI_CHECK(list->visualRect(index).height() == Design::rowHeight());
    UI_CHECK(index.row() == (position + point.y())/Design::rowHeight());
    const auto app = model->app(index.row());
    const QPointer<QListView> originalList = list;
    const QPointer<Design::Model> originalModel = model;
    auto viewport = list->viewport();
    for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
        QMouseEvent click(type,point,viewport->mapToGlobal(point),Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(viewport,&click);
    }
    UI_CHECK(selected && selected->key() == app.key());
    historyButton("previous",true,true);
    UI_CHECK(capture(name));
    UI_CHECK(originalList && originalList == list && originalModel && originalModel == model);
    if (!list || selected || !list->hasFocus()) {
        qWarning() << "List focus after navigation" << name << focusWidget() << isActiveWindow();
        UI_CHECK(false);
    }
    if (list) {
        UI_CHECK(list->verticalScrollBar()->value() == position);
        const auto row = list->currentIndex();
        UI_CHECK(row.isValid() && model->app(row.row()).key() == app.key());
        const auto image = list->grab().toImage();
        UI_CHECK(image.pixelColor(image.width()/2,0) != theme.accent);
    }
    historyButton("next",true,true);
    UI_CHECK(selected && selected->key() == app.key());
    back();
}

void Window::verifySources(const QString &name) {
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/" + name + ".png"));
        auto privacy = dialog->findChild<QPushButton *>("privacyDisclosure");
        auto extras = dialog->findChild<QCheckBox *>("onlineExtras");
        UI_CHECK(privacy && extras && !extras->isVisible());
        if (privacy) {
            privacy->click();
            UI_CHECK(extras && extras->isVisible());
            privacy->click();
        }
        auto field = dialog->findChild<QLineEdit *>("remoteName");
        auto expand = dialog->findChild<QPushButton *>("addSourceForm");
        UI_CHECK(field && !field->isVisible() && expand);
        if (expand) expand->click();
        QApplication::processEvents();
        UI_CHECK(field && field->isVisible());
#ifdef STORE_CUTEFISH_CONTROLS
        if (field) {
            field->setFocus();
            field->selectAll();
            field->customContextMenuRequested(field->rect().center());
            QApplication::processEvents();
            auto menu = QApplication::activePopupWidget();
            if (menu && menu->objectName() == "cutefishMenu") {
                if (!saveDir.isEmpty()) UI_CHECK(menu->grab().save(saveDir + "/" + name + "-edit.png"));
                menu->close();
            } else UI_CHECK(false);
            UI_CHECK(field->text() == "flathub");
        } else UI_CHECK(false);
        if (expand) expand->click();
        QApplication::processEvents();
        auto preferred = dialog->findChild<QComboBox *>("preferredSource");
        checkPicker(preferred,name + "-menu",true);
        UI_CHECK(preferred && preferred->currentData().toString() == "apt");
        if (preferred) {
            preferred->showPopup();
            QApplication::processEvents();
            if (auto menu = QApplication::activePopupWidget()) {
                QPointF firstRow(menu->width()/2.0,menu->height()/6.0);
                for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
                    QMouseEvent click(type,firstRow,menu->mapToGlobal(firstRow),Qt::LeftButton,
                        type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
                    QApplication::sendEvent(menu,&click);
                }
                QApplication::processEvents();
                UI_CHECK(!QApplication::activePopupWidget() && preferred->currentIndex() == 0);
            } else UI_CHECK(false);
        }
#endif
        dialog->reject();
    });
    sourcesDialog({{{"user","sample","https://example.org/repo",false}},{"Debian · trixie"},{}});
}

void Window::verifyUpdates(int searchTop) {
    auto header = layout->itemAt(0)->widget();
    auto check = header->findChild<QPushButton *>("checkUpdates");
    auto history = header->findChild<QWidget *>("history");
    auto settings = header->findChild<QPushButton *>("updatePreferences");
    if (!check || !history || !settings) { UI_CHECK(false); return; }
    UI_CHECK(check->text().isEmpty() && check->accessibleName() == "Check for Updates");
    UI_CHECK(settings->text().isEmpty() && settings->accessibleName() == "Update Preferences");
    UI_CHECK(check->toolTip().contains("F5") && settings->toolTip() == settings->accessibleName());
    UI_CHECK((check->focusPolicy() & Qt::TabFocus) && (settings->focusPolicy() & Qt::TabFocus));
    auto group = check->parentWidget();
    UI_CHECK(group != header && group == settings->parentWidget());
    UI_CHECK(check->size() == settings->size() &&
             check->mapTo(header,QPoint(check->width(),0)) == settings->mapTo(header,QPoint()));
    UI_CHECK(settings->mapTo(this,QPoint(settings->width(),0)).x() <= width() - 12);
    const int center = check->mapTo(header,check->rect().center()).y();
    if (integrated) {
        UI_CHECK(group->size() == history->size());
        auto close = centralWidget()->findChild<QAbstractButton *>("captionClose");
        UI_CHECK(close && qAbs(close->mapTo(this,close->rect().center()).y() -
                           check->mapTo(this,check->rect().center()).y()) <= 1);
        UI_CHECK(search->mapTo(this,QPoint()).y() == searchTop);
    }
    UI_CHECK(header->height() == 40);
    UI_CHECK(qAbs(center - header->rect().center().y()) <= 1);
    UI_CHECK(width() - check->mapTo(this,QPoint(check->width(),0)).x() >= 18);
    UI_CHECK(qAbs(center - history->geometry().center().y()) <= 1);

    // A lone refresh occupies the same square as the rightmost Updates action.
    const QRect rightAction(settings->mapTo(this,QPoint()),settings->size());
    const QSize singlePlate = group->size() - QSize(check->width(),0);
    auto snapshot = std::exchange(catalog,Catalog{});
    const auto originalSection = section;
    for (auto page : {Filter::Discover,Filter::AllApps,Filter::Installed,Filter::System,
                      Filter::Packages,Filter::Flatpak,Filter::Debian,Filter::Brew}) {
        section = page;
        render(QList<int>{});
        QApplication::processEvents();
        auto bar = layout->itemAt(0)->widget();
        UI_CHECK(!bar->findChild<QPushButton *>("updatePreferences"));
        QPushButton *refresh = nullptr;
        for (auto button : bar->findChildren<QPushButton *>())
            if (button->accessibleName() == "Refresh catalog") refresh = button;
        if (!refresh) { UI_CHECK(false); continue; }
        UI_CHECK(refresh->isVisible() && refresh->isEnabled() && refresh->toolTip().contains("F5"));
        UI_CHECK(refresh->focusPolicy() & Qt::TabFocus);
        UI_CHECK(QRect(refresh->mapTo(this,QPoint()),refresh->size()) == rightAction);
        UI_CHECK(refresh->parentWidget()->size() == singlePlate);
    }
    section = originalSection;
    const bool wasChecked = std::exchange(checked,false);
    const auto previousCheck = lastCheck;
    const auto previousAttempt = pageAttempted;
    pageAttempted = false;
    catalog.incomplete = {Source::Flatpak};
    render();
    UI_CHECK(capture(darkPreview ? "update-sources-dark" : "update-sources"));
    auto title = [&] {
        for (auto l : container->findChildren<QLabel *>("emptyTitle"))
            if (l->isVisible()) return l->text();
        return QString();
    };
    auto readableTitle = [&] {
        for (auto l : container->findChildren<QLabel *>("emptyTitle"))
            if (l->isVisible()) return l->height() >= l->heightForWidth(l->width());
        return false;
    };
    UI_CHECK(title() != "Update check incomplete");
    UI_CHECK(readableTitle());
    const bool loaded = std::exchange(catalogLoaded,false);
    render();
    QApplication::processEvents();
    UI_CHECK(title() == "Finding installed software…" && readableTitle());
    catalogLoaded = loaded;
    checkingSources = {Source::Apt,Source::Flatpak};
    sourceCount = checkingSources.size();
    render();
    UI_CHECK(capture(darkPreview ? "checking-empty-dark" : "checking-empty"));
    UI_CHECK(title() == "Checking for updates…");
    checkingSources.clear();
    pageAttempted = true;
    render();
    UI_CHECK(capture(darkPreview ? "partial-dark" : "partial"));
    UI_CHECK(title() == "Update check incomplete");
    catalog.incomplete.clear();
    lastCheck = QDateTime::currentDateTime();
    localApt = checked = true;
    render();
    UI_CHECK(capture(darkPreview ? "current-dark" : "current"));
    UI_CHECK(title() == "No updates available");
    for (auto button : container->findChildren<QPushButton *>("action"))
        UI_CHECK(!button->isVisible());
    App pending;
    pending.name = "Text Editor";
    pending.id = "editor";
    pending.version = "1.0";
    pending.next = "1.1";
    pending.icon = "accessories-text-editor";
    pending.arch = "amd64";
    pending.installed = true;
    pending.updateBytes = 1300000;
    catalog.apps = {pending};
    catalog.confirmedUpdates = {Source::Apt};
    catalog.prepareIndex();
    render();
    UI_CHECK(capture(darkPreview ? "pending-dark" : "pending"));
    QPushButton *review = nullptr;
    for (auto b : container->findChildren<QPushButton *>("action"))
        if (b->isVisible()) review = b;
    UI_CHECK(review && review->text() == "Update All" && review->isEnabled() &&
             review->mapTo(this,QPoint()).y() >= layout->itemAt(0)->widget()->mapTo(this,QPoint(0,40)).y() &&
             review->mapTo(this,QPoint(0,review->height())).y() <= list->mapTo(this,QPoint()).y());
    UI_CHECK(list && list->horizontalScrollBar()->maximum() == 0 && width() >= minimumWidth());
    lastCheck = previousCheck;
    pageAttempted = previousAttempt;
    catalog = std::move(snapshot);
    checked = wasChecked;
    render();
}

void Window::previewCapture(const QString &name) {
    UI_CHECK(capture(name));
    auto area = qobject_cast<QScrollArea *>(layout->itemAt(1)->widget());
    if (!area) { UI_CHECK(false); return; }
    UI_CHECK(area->horizontalScrollBar()->maximum() == 0);
    area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
    UI_CHECK(capture(name + "-info"));
    // capture() dispatches pending listing callbacks and may replace the page.
    if (!scrollArea) { UI_CHECK(false); return; }
    scrollArea->verticalScrollBar()->setValue(0);
}

void Window::verifyActions(const QString &name) {
    App app;
    app.id = "org.example.Player";
    app.name = "Player";
    app.source = Source::Flatpak;
    app.installed = true;
    app.version = "2.1.0";
    app.origin = "flathub";
    app.scope = "user";
    app.ref = app.id + "/x86_64/stable";
    app.arch = "x86_64";
    app.flathub = true;
    app.icon = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
        "icons/Cutefish/apps/scalable/cutefish-music.svg");
    if (darkPreview) app.next = "2.2.0";
    app.graphical = true;
    clearSelection();
    const auto originalRatings = ratings;
    if (!ratings) ratings.emplace();
    ratings->insert(app.id,{4.5,20,{0,1,1,5,13}});
    details.release = "2.2.0";
    details.notes = "Improved playback controls.";
    details.age = "Everyone";
    details.license = "GPL-3.0-or-later";
    Store::readPermissions(details,app.id,"[Application]\nname=" + app.id + "\n[Context]\nshared=network;\n");
    UI_CHECK(details.access.contains("Network"));
    details.effectiveAccess = "Network";
    if (darkPreview) {
        const auto next = details.permissions + "\nfilesystems=home;\n";
        details.permissionChanges = permissionDiff(app.id,details.permissions,next);
        UI_CHECK(details.permissionChanges.contains("home folder"));
    }
    App addon = app;
    addon.extends = {app.id};
    addon.id += ".Plugin";
    addon.ref = addon.id + "/x86_64/stable";
    addon.installed = addon.graphical = false;
    addon.isRuntime = true;
    addon.name = "Audio plug-in";
    addon.next.clear();
    catalog.apps.append(addon);
    selected = app;
    inspecting = false;
    const auto base = QDir::homePath() + "/.var/app/" + app.id;
    paths = {{"Settings",base + "/config",false},{"Cache",base + "/cache",true},{"Temporary files",base + "/tmp",true}};
    render();
    previewCapture(name);
    auto area = qobject_cast<QScrollArea *>(layout->itemAt(1)->widget());
    if (area) {
        const auto bars = area->findChildren<QProgressBar *>();
        UI_CHECK(bars.size() == 5 && bars.first()->value() == 65 &&
            !bars.last()->accessibleName().isEmpty());
        QStringList texts;
        for (auto l : area->findChildren<QLabel *>()) texts << l->text();
        UI_CHECK(texts.contains("Add-ons") && texts.contains("Ratings and reviews"));
        if (darkPreview) UI_CHECK(texts.contains("Permission changes in this update"));
        if (!bars.isEmpty()) {
            area->ensureWidgetVisible(bars.first(),0,200);
            // Exercise a provider completing while the screenshot is taken.
            QTimer::singleShot(0,this,[this] {
                if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
                render();
            });
            UI_CHECK(capture(name + "-ratings"));
            area = qobject_cast<QScrollArea *>(scrollArea.data());
            if (area) area->verticalScrollBar()->setValue(0);
        }
    }
    catalog.apps.removeLast();
    ratings = originalRatings;
    auto actions = area ? area->widget()->findChild<QHBoxLayout *>("appActions") : nullptr;
    if (!actions || actions->count() != (darkPreview ? 4 : 5)) { UI_CHECK(false); return; }
    int right = -1, center = -1;
    QStringList labels{"Open","Clear Cache","Remove"};
    if (!darkPreview) labels.insert(1,"Check for Updates");
    UI_CHECK(area->widget()->findChildren<QPushButton *>("action").size() == 1);
    for (int i = 0; i < labels.size(); ++i) {
        auto b = qobject_cast<QPushButton *>(actions->itemAt(i)->widget());
        if (!b) { UI_CHECK(false); continue; }
        UI_CHECK(b->isEnabled() && b->text() == labels[i] && b->geometry().left() > right);
        if (labels[i] == "Clear Cache") UI_CHECK(b->objectName() == "secondary");
        if (labels[i] == "Remove") UI_CHECK(b->objectName() == "remove");
        if (i) UI_CHECK(qAbs(center - b->geometry().center().y()) <= 1);
        center = b->geometry().center().y();
        right = b->geometry().right();
    }
    UI_CHECK(right < area->viewport()->width());
    UI_CHECK(area->mapTo(this,QPoint(area->width(),0)).x() == width());
    if (darkPreview) {
        UI_CHECK(changeButton && changeButton->text() == "Check source first");
        UI_CHECK(changeButton && changeButton->width() >= changeButton->fontMetrics().horizontalAdvance(changeButton->text()) + 16);
        queue.current.emplace(app,Action::Remove);
        busy("Removing Player",true,&app);
        UI_CHECK(changeButton && changeButton->text() == "Removing…" && !changeButton->isEnabled());
        queue.current.reset();
        busy("Clearing cache",true,&app);
        UI_CHECK(changeButton && changeButton->text() != "Updating…" && !changeButton->isEnabled());
        busy({});
    }
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        auto cancel = dialog->findChild<QPushButton *>("cancel");
        auto clear = dialog->findChild<QPushButton *>("remove");
        UI_CHECK(cancel && cancel->isDefault() && !cancel->hasFocus() && clear && clear->text() == "Clear Cache");
        QStringList visible;
        for (auto value : dialog->findChildren<QWidget *>("detailValue"))
            if (value->isVisible()) visible << value->accessibleName();
        auto estimate = dialog->findChild<QLabel *>("cacheEstimate");
        UI_CHECK(estimate && estimate->text().contains("MB"));
        UI_CHECK(visible == QStringList({base + "/cache",base + "/tmp"}));
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/" + name + "-cache.png"));
        QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QApplication::sendEvent(dialog,&enter);
        if (dialog->isVisible()) { UI_CHECK(false); dialog->reject(); }
    });
    UI_CHECK(!cacheDialog(this,app,{base + "/cache",base + "/tmp"},4200000));
    clearSelection();
    paths.clear();
    activateWindow();
    render();
}

void Window::verifyDebian(const QString &name, Store::Deb deb) {
    clearSelection();
    selected = deb.app;
    reviewed = deb;
    details = deb.preview;
    inspecting = false;
    render();
    previewCapture(name);
    if (!details.canInstall()) {
        UI_CHECK(!installDialog(this,deb.app,details));
        clearSelection();
        render();
        return;
    }
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        UI_CHECK(dialog->findChild<QPushButton *>("technicalDetails") != nullptr);
        QStringList labels;
        for (auto item : dialog->findChildren<QLabel *>())
            if (item->isVisible()) labels << item->text();
        UI_CHECK(showsDetails(dialog,{"Architecture",deb.app.arch,"Package ID",deb.app.id}));
        if (!details.plan.downloadTotal.isEmpty()) UI_CHECK(labels.contains(details.plan.downloadTotal));
        if (!deb.digest.isEmpty()) UI_CHECK(labels.join(" ").contains("administrator"));
        const auto updates = details.plan.upgrades.size();
        const auto extras = details.plan.additional.size();
        if (updates) UI_CHECK(labels.contains(updates > 3 ? QString::number(updates) + " packages to update" : "Updates"));
        if (extras) UI_CHECK(labels.contains(extras > 3 ? QString::number(extras) + " additional packages" : "Also installs"));
        for (auto field : dialog->findChildren<QWidget *>("detailValue"))
            UI_CHECK(field->height() >= field->heightForWidth(field->width()));
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/" + name + "-install.png"));
        dialog->reject();
    });
    UI_CHECK(!installDialog(this,deb.app,details));
    clearSelection();
    activateWindow();
    render();
}

void Window::verifyBrew(const QString &name) {
    App formula;
    formula.name = formula.id = darkPreview ? "openssl@3" : "jq";
    formula.source = Source::Brew;
    Catalog formulas;
    formulas.apps << formula;
    Design::Model row(nullptr);
    row.reset(&formulas,{0});
    UI_CHECK(row.index(0).data(Qt::ToolTipRole).toString().contains("Homebrew"));
    UI_CHECK(row.index(0).data(Qt::DisplayRole).toString().contains("Homebrew"));
    clearSelection();
    selected = formula;
    inspecting = false;
    if (qEnvironmentVariableIsSet("STORE_TEST_BREW")) {
        showApp(formula,{},false);
        UI_CHECK(previews.waitForDone(24000));
        QApplication::processEvents();
        UI_CHECK(!inspecting && !details.summary.isEmpty() && !details.brew.cellar.isEmpty()
            && details.plan.checked && !details.brew.bottle.isEmpty());
    } else {
        details.summary = "Example command-line tool";
        details.version = "1.2.3";
        details.section = "homebrew/core";
        details.license = "MIT";
        details.brew.cellar = "/example/Cellar/" + formula.id;
        details.brew.architecture = "x86_64";
        details.brew.bottle = "Prebuilt package available";
        details.plan.checked = true;
        details.plan.additional = {"example-lib"};
        details.dependencies = "example-lib";
        render();
    }
    previewCapture(name);
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        auto cancel = dialog->findChild<QPushButton *>("cancel");
        UI_CHECK(cancel && cancel->isDefault());
        UI_CHECK(dialog->findChild<QPushButton *>("technicalDetails") != nullptr);
        UI_CHECK(showsDetails(dialog,{"Version",details.version,"Linux binary",details.brew.bottle,"Location",details.brew.cellar}));
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/" + name + "-install.png"));
        dialog->reject();
    });
    UI_CHECK(!installDialog(this,formula,details));
    auto standalone = details;
    standalone.plan = {};
    standalone.plan.checked = true;
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        auto scroll = dialog->findChild<QScrollArea *>();
        auto confirm = dialog->findChild<QPushButton *>("action");
        UI_CHECK(scroll && scroll->isVisible() && confirm && dialog->rect().contains(confirm->geometry()));
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/" + name + "-standalone.png"));
        QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QApplication::sendEvent(dialog,&enter);
        if (dialog->isVisible()) { UI_CHECK(false); dialog->reject(); }
    });
    UI_CHECK(!installDialog(this,formula,standalone));
    busy("Installing " + formula.name,true,&formula);
    updateProgress({"Installing dependencies…"});
    UI_CHECK(changeButton && !changeButton->isEnabled() && changeButton->text() == "Installing…");
    updateTheme();
    UI_CHECK(changeButton && !changeButton->isEnabled() && stage->text().contains("Installing dependencies"));
    UI_CHECK(capture(name + "-activity"));
    busy({});
    UI_CHECK(changeButton && changeButton->isEnabled() && changeButton->text() == "Install");
    notice("Install failed.","Test error");
    UI_CHECK(!showDetails->isHidden() && !dismiss->isHidden() && progress->isHidden());
    dismiss->click();
    UI_CHECK(footer->isHidden());
    clearSelection();
    activateWindow();
    render();
}

bool Window::verifyStartup() {
    bool finished = false;
    verifyContrast();
#ifdef STORE_CUTEFISH_CONTROLS
    const QWheelEvent wheel({}, {}, {}, QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
    const auto motion = Controls::scrollEvent(wheel);
    UI_CHECK(!motion.precise && motion.value120Y == -120 && motion.deltaY == -40);
    const QWheelEvent touch({}, {}, QPoint(0,8),{},Qt::NoButton,Qt::NoModifier,Qt::ScrollEnd,false);
    const auto precise = Controls::scrollEvent(touch);
    UI_CHECK(precise.precise && precise.stop && precise.deltaY == -8);
#endif
    {
        QTemporaryDir data;
        const auto previous = qgetenv("XDG_DATA_HOME");
        UI_CHECK(data.isValid());
        const auto icons = data.filePath("icons/hicolor/512x512/apps");
        UI_CHECK(QDir().mkpath(icons));
        QImage fixture(512,512,QImage::Format_ARGB32);
        fixture.fill(Qt::green);
        UI_CHECK(fixture.save(icons + "/koi-test-large.png"));
        qputenv("XDG_DATA_HOME",data.path().toUtf8());
        App large;
        large.icon = "koi-test-large";
        Design::artwork(large,36);
        UI_CHECK(Design::listings().iconWorkers.waitForDone(5000));
        QApplication::processEvents();
        UI_CHECK(Design::artwork(large,36).toImage().pixelColor(18,18) == Qt::green);
        large.id = "org.example.StableIcon";
        large.name = "Stable icon";
        large.flathub = true;
        std::unique_ptr<QPushButton> row(Controls::ratedAppRow(large,"4.5","100 ratings",1));
        row->resize(540,row->height());
        const auto before = row->grab().toImage();
        fixture.fill(Qt::red);
        Design::listings().insert(large.id,{"Late summary",fixture});
        UI_CHECK(row->grab().toImage() == before);
        if (previous.isNull()) qunsetenv("XDG_DATA_HOME");
        else qputenv("XDG_DATA_HOME",previous);
    }
    const auto unavailable = catalog.incomplete;
    catalog.incomplete = {Source::Apt,Source::Brew};
    catalogWarning({},true);
    UI_CHECK(statusMessage.contains("APT") && statusMessage.contains("Homebrew") && retryCatalog->isVisible());
    catalog.incomplete = unavailable;
    notice({});
    UI_CHECK(retryCatalog->isHidden());
    const auto priorLog = log;
    perform(App{},"Clear Cache","Cleanup fixture",[] { return Result{false,"Timeout"}; },
            [&finished](Result result) { finished = !result.ok; });
    UI_CHECK(writing && pool.waitForDone(5000));
    QApplication::processEvents();
    UI_CHECK(finished && !writing && !log.records.isEmpty() &&
          log.records.first().toObject()["auxiliary"].toBool());
    log = priorLog;
    const auto originalRequests = requests;
    busy("Loading fixture");
    activateStore("first.deb",{});
    activateStore({},"org.example.Second");
    UI_CHECK(requests.size() == originalRequests.size()+2 && !nextRequest->isEnabled());
    UI_CHECK(requests.at(originalRequests.size()).first == "first.deb" && requests.last().second == "org.example.Second");
    // Recreating the sidebar must not advance a queue waiting for user input.
    holdNextRequest = true;
    const auto previousButton = nextRequest;
    updateTheme();
    UI_CHECK(nextRequest != previousButton && holdNextRequest && !requestTimer.isActive());
    UI_CHECK(requests.size() == originalRequests.size()+2 && !nextRequest->isEnabled());
    requests.clear();
    syncRequests();
    UI_CHECK(!holdNextRequest && !requestTimer.isActive());
    requests = originalRequests;
    busy({});
    QApplication::processEvents();
    const auto priorStatus = statusMessage;
    for (const auto &program : {"/usr/bin/false","/nonexistent/koi-launcher"}) {
        watchLaunch(program,{},"Launch fixture");
        QElapsedTimer deadline;
        deadline.start();
        while (!statusMessage.contains("Launch fixture") && deadline.elapsed() < 2000)
            QApplication::processEvents(QEventLoop::AllEvents,10);
        UI_CHECK(statusMessage.contains("Launch fixture"));
        notice(priorStatus);
    }

    if (!saveDir.isEmpty()) UI_CHECK(windowIcon().pixmap(128,128).save(saveDir + "/icon.png"));
    if (integrated) {
        auto close = centralWidget()->findChild<QAbstractButton *>("captionClose");
        auto minimize = centralWidget()->findChild<QAbstractButton *>("captionMinimize");
        auto maximize = centralWidget()->findChild<QAbstractButton *>("captionMaximize");
        auto header = centralWidget()->findChild<QWidget *>("pageHeader");
        if (!close || !minimize || !maximize || !header) { UI_CHECK(false); return false; }
        UI_CHECK(windowFlags().testFlag(Qt::FramelessWindowHint));
        UI_CHECK(close->mapTo(this,QPoint(11,11)) == QPoint(19,20));
        UI_CHECK(maximize->x() - minimize->x() == 23);
        UI_CHECK(header->mapTo(this,QPoint(0,20)).y() == 20);
        maximize->click();
        QApplication::processEvents();
        UI_CHECK(isMaximized() && maximize->accessibleName() == "Restore");
        maximize->click();
        QApplication::processEvents();
        UI_CHECK(!isMaximized() && maximize->accessibleName() == "Maximize");
        minimize->click();
        QApplication::processEvents();
        UI_CHECK(isMinimized());
        showNormal();
        QApplication::processEvents();
        UI_CHECK(!isMinimized());
        theme.coloredControls = false;
        build();
        render();
        UI_CHECK(capture("monochrome"));
        maximize = centralWidget()->findChild<QAbstractButton *>("captionMaximize");
        minimize = centralWidget()->findChild<QAbstractButton *>("captionMinimize");
        UI_CHECK(maximize && minimize && maximize->x() - minimize->x() == 28);
        theme.coloredControls = true;
        build();
        render();
        UI_CHECK(capture("discover"));
    }
    return true;
}

bool Window::verifyBrowsing() {
    // The build host may have no graphical packages in its catalog.
    Catalog previous;
    App editor;
    editor.graphical = true;
    editor.id = "example-editor";
    editor.name = "Example Editor";
    previous.apps.append(editor);
    const auto today = QDate::currentDate();
    discoverCache = DiscoverCache::capture(previous,discoverApps(previous,{},today),today);
    catalogLoaded = false;
    render();
    auto warm = scrollArea->findChildren<QPushButton *>("appRow");
    UI_CHECK(warm.size() == 1 && !scrollArea->findChild<QWidget *>("discoverLoading"));
    if (!warm.isEmpty()) {
        warm.first()->click();
        UI_CHECK(!selected && pendingDiscoverKey == editor.key());
        pendingDiscoverKey.clear();
    }
    discoverCache = {};
    const auto savedRatings = ratings;
    for (bool partial : {true,false}) {
        catalogLoaded = !partial;
        if (!partial) ratings.reset();
        loadingRatings = true;
        render();
        UI_CHECK(scrollArea->findChild<QWidget *>("discoverLoading"));
        if (partial) UI_CHECK(capture("discover-loading"));
        UI_CHECK(scrollArea->findChildren<QLabel *>("collectionTitle").isEmpty());
    }
    ratings = savedRatings;
    loadingRatings = false;
    render();
    UI_CHECK(!scrollArea->findChild<QWidget *>("discoverLoading"));
    auto divider = centralWidget()->findChild<QWidget *>("sidebarDivider");
    auto rail = centralWidget()->findChild<QWidget *>("rail");
    if (divider && rail) {
        auto drag = [divider](QEvent::Type event, int x) {
            const auto button = event == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
            const auto held = event == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
            QMouseEvent mouse(event,QPointF(4,50),QPointF(x,50),button,held,Qt::NoModifier);
            QApplication::sendEvent(divider,&mouse);
        };
        drag(QEvent::MouseButtonPress,188);
        drag(QEvent::MouseMove,232);
        drag(QEvent::MouseButtonRelease,232);
        UI_CHECK(rail->width() == 232 && sidebarWidth == 232);
        drag(QEvent::MouseButtonDblClick,232);
        drag(QEvent::MouseButtonRelease,232);
        UI_CHECK(rail->width() == 188 && sidebarWidth == 188);
    } else UI_CHECK(false);
    historyButton("previous",false);
    historyButton("next",false);
    for (auto title : scrollArea->findChildren<QLabel *>("collectionTitle")) {
        UI_CHECK(!title->toolTip().isEmpty() && title->accessibleDescription() == title->toolTip() &&
              !title->text().contains("+ ratings"));
        UI_CHECK(title->x() == 16);
    }
    const auto rows = scrollArea->findChildren<QPushButton *>("collectionRow");
    UI_CHECK(rows.size() == 4);
    for (auto choice : rows) UI_CHECK(!choice->accessibleName().isEmpty() && !choice->accessibleDescription().isEmpty());
    auto topics = scrollArea ? scrollArea->findChild<QComboBox *>("categories") : nullptr;
    if (!topics || topics->count() != 11) { UI_CHECK(false); return false; }
#ifdef STORE_CUTEFISH_CONTROLS
    checkPicker(topics,"categories-menu",false);
#endif
    topics->activated(5);
    UI_CHECK(section == Filter::AllApps && collection == "Development");
    UI_CHECK(capture("development"));
    QPointer<QComboBox> oldFilter = container->findChild<QComboBox *>("catalogFilter");
    UI_CHECK(oldFilter && oldFilter->isVisible());
    back();
    UI_CHECK(!oldFilter || !oldFilter->isVisible());
    UI_CHECK(collection.isEmpty() && section == Filter::Discover);
    QApplication::processEvents();
    auto all = scrollArea ? scrollArea->findChild<QPushButton *>("showAllApps") : nullptr;
    if (!all || !all->isVisible() || all->text() != "Show All Apps") { UI_CHECK(false); return false; }
    all->click();
    UI_CHECK(section == Filter::AllApps);
    QApplication::processEvents();
    listingDelay.stop();
    loadVisibleListings();
    while (!fetching.isEmpty()) {
        if (!listingWorkers.waitForDone(12000)) { UI_CHECK(false); break; }
        QApplication::processEvents();
    }
    UI_CHECK(capture("all-apps"));
    historyButton("previous",true,true);
    UI_CHECK(section == Filter::Discover);
    historyButton("next",true,true);
    UI_CHECK(section == Filter::AllApps);
    back();
    return true;
}

void Window::verifyInstalledNavigation() {
    navigate(Filter::Installed);
    historyButton("next",false);
    UI_CHECK(capture("installed"));
    verifyListReturn("installed-back");
    if (installedTabs) {
        auto tabs = installedTabs->findChildren<QPushButton *>();
        if (tabs.size() != 3) UI_CHECK(false);
        else {
            tabs.at(1)->click();
            UI_CHECK(section == Filter::System && tabs.at(1)->isChecked());
        }
    }
    UI_CHECK(capture("system"));
    navigate(Filter::Discover);
    UI_CHECK(search->hasFocus());
}

void Window::verifySearchFlow() {
    const auto loadedCatalog = catalog;
    catalog = {};
    catalogLoaded = false;
    render();
    container->setFocus();
    auto typeKey = [&](int code, const QString &text, Qt::KeyboardModifiers modifiers = {}) {
        QKeyEvent event(QEvent::KeyPress,code,modifiers,text);
        QApplication::sendEvent(focusWidget(),&event);
    };
    typeKey(Qt::Key_K,"k",Qt::ControlModifier);
    UI_CHECK(query.isEmpty());
    typeKey(Qt::Key_K,"k");
    UI_CHECK(query == "k" && search->hasFocus() && debounce.isActive());
    auto settleSearch = [&]() {
        QElapsedTimer timer;
        timer.start();
        while (debounce.isActive() && timer.elapsed() < 2000)
            QApplication::processEvents(QEventLoop::AllEvents,10);
        UI_CHECK(!debounce.isActive() && searches.waitForDone(8000));
        QApplication::processEvents();
    };
    settleSearch();
    UI_CHECK(search->hasFocus() && query == "k" && !list);
    App photo;
    photo.graphical = true;
    photo.name = "Sketch";
    photo.id = "sketch";
    photo.summary = "Retouch pictures";
    catalog.apps.append(photo);
    catalog.prepareIndex();
    render();
    settleSearch();
    UI_CHECK(search->hasFocus() && query == "k" && list && model && model->rowCount() == 1);
    search->setText("unrelated");
    UI_CHECK(list && !list->isEnabled() && search->isEnabled());
    if (list && model) list->clicked(model->index(0));
    UI_CHECK(!selected);
    search->setText("editar fot");
    settleSearch();
    UI_CHECK(model && model->rowCount() == 1 && model->app(0).key() == photo.key());
    UI_CHECK(list && list->isEnabled());
    typeKey(Qt::Key_Return,"\r");
    settleSearch();
    UI_CHECK(list && list->hasFocus() && list->currentIndex().row() == 0);
    App earlier = photo;
    earlier.id = earlier.name = "Earlier";
    catalog.apps.append(earlier);
    catalog.prepareIndex();
    render(QList<int>{1,0});
    UI_CHECK(list && list->currentIndex().row() == 1 && model->app(1).key() == photo.key());
    render(QList<int>{1});
    UI_CHECK(list && (!list->currentIndex().isValid() || list->currentIndex().row() == 0));
    navigate(Filter::Discover);
    catalog = loadedCatalog;
    catalogLoaded = true;
    render();
    search->setText("stale-query");
    debounce.stop();
    render();
    const auto firstSearch = searchSerial;
    search->selectAll();
    typeKey(Qt::Key_K,"k");
    typeKey(Qt::Key_A,"a");
    typeKey(Qt::Key_T,"t");
    typeKey(Qt::Key_E,"e");
    settleSearch();
    UI_CHECK(searchSerial > firstSearch && search->hasFocus());
    UI_CHECK(query == "kate" && !container->findChildren<QLabel *>().isEmpty());
    UI_CHECK(capture("search"));
    search->setText("editar fot");
    settleSearch();
    UI_CHECK(search->hasFocus() && capture("semantic-search"));
    search->setText("kate");
    settleSearch();
    navigate(Filter::Installed);
    back();
    UI_CHECK(query == "kate" && search->text() == query);
    historyButton("next",true);
    if (auto clear = centralWidget()->findChild<QPushButton *>("clearSearch")) {
        UI_CHECK(clear->isVisible());
        clear->click();
        UI_CHECK(query.isEmpty() && clear->isHidden());
    } else search->clear();
    UI_CHECK(!debounce.isActive() && scrollArea && !list);
    historyButton("next",false);
    navigate(Filter::Discover);
    container->setFocus();
}

void Window::verifyPageChecks() {
    const auto original = catalog;
    const auto previousCheck = lastCheck;
    const auto previousMonitor = monitorCheck;
    const auto wasChecked = checked;
    const auto wasAttempted = pageAttempted;
    const auto wasLocal = localApt;
    catalog = {};
    checked = false;
    lastCheck = QDateTime::currentDateTime();
    App editor;
    editor.id = editor.name = "Editor";
    editor.installed = true;
    editor.version = "1";
    App unconfigured;
    unconfigured.source = Source::AppImage;
    unconfigured.installed = true;
    auto image = std::make_shared<Image::Entry>();
    image->suggestion = "https://example.org/app.AppImage";
    unconfigured.image = image;
    catalog.apps = {editor,unconfigured};
    catalog.prepareIndex();
    auto gate = std::make_shared<QSemaphore>();
    std::atomic<int> calls = 0, forced = 0;
    simulateCheck = [&,gate,editor](Source source,bool force) {
        ++calls;
        if (force) ++forced;
        Catalog result;
        result.confirmedUpdates.insert(source);
        if (source == Source::Apt) {
            result.apps = {editor};
            result.apps[0].next = "2";
        } else if (source == Source::Flatpak && !force) gate->tryAcquire(1,5000);
        if (source == Source::Flatpak && force) result.warnings << "Offline";
        return result;
    };
    auto waitFor = [](auto ready) {
        QElapsedTimer timer;
        timer.start();
        while (!ready() && timer.elapsed() < 2500)
            QApplication::processEvents(QEventLoop::WaitForMoreEvents,10);
        return ready();
    };
    catalogLoaded = false;
    navigate(Filter::Updates);
    UI_CHECK(!loading && calls == 0);
    catalogLoaded = true;
    render();
    UI_CHECK(loading);
    if (loading) {
        UI_CHECK(waitFor([&] { return list && model && model->rowCount() == 1; }));
        UI_CHECK(loading && !checked && catalog.pendingUpdates().size() == 1);
        UI_CHECK(capture("checking-updates"));
        auto header = layout->itemAt(0)->widget();
        auto check = header->findChild<QPushButton *>("checkUpdates");
        auto preferences = header->findChild<QPushButton *>("updatePreferences");
        UI_CHECK(check && !check->isEnabled() && preferences && preferences->isEnabled());
        auto bar = container->findChild<QProgressBar *>("updateProgress");
        UI_CHECK(bar && bar->isVisible() && bar->value() == 50 && bar->accessibleName().contains("Flatpak"));
        UI_CHECK(footer->isHidden());
        navigate(Filter::Installed);
        back();
        UI_CHECK(section == Filter::Updates && loading);
        forward();
        QPointer<QWidget> installedHeader = layout->itemAt(0)->widget();
        gate->release();
        UI_CHECK(waitFor([&] { return !loading; }));
        UI_CHECK(section == Filter::Installed && checked && calls == 2 && forced == 0);
        UI_CHECK(installedHeader && installedHeader == layout->itemAt(0)->widget());
        UI_CHECK(monitorCheck == previousMonitor);
        const auto lastSuccess = lastCheck;
        navigate(Filter::Updates);
        render();
        UI_CHECK(!loading && calls == 2);
        auto refresh = layout->itemAt(0)->widget()->findChild<QPushButton *>("checkUpdates");
        UI_CHECK(refresh && refresh->isEnabled());
        if (refresh) refresh->click();
        UI_CHECK(loading && waitFor([&] { return !loading; }));
        UI_CHECK(!checked && lastCheck == lastSuccess && catalog.incomplete.contains(Source::Flatpak));
        UI_CHECK(calls == 4 && forced == 2 && catalog.canUpdate(catalog.apps.first()));
        dismiss->click();
        UI_CHECK(capture("partial-pending"));
        const auto labels = container->findChildren<QLabel *>();
        UI_CHECK(std::any_of(labels.cbegin(),labels.cend(),[](auto label) {
            return label->isVisible() && label->text().contains("Flatpak") &&
                   label->text().contains("incomplete",Qt::CaseInsensitive);
        }));
        UI_CHECK(!queue.current && autoMode == 0);
        for (auto shortcut : findChildren<QShortcut *>())
            if (shortcut->key() == QKeySequence(QKeySequence::Refresh)) {
                shortcut->activated();
                break;
            }
        UI_CHECK(loading && waitFor([&] { return !loading; }));
        UI_CHECK(calls == 6 && forced == 4);
        gate->release();
        navigate(Filter::Installed);
        back();
        UI_CHECK(loading && waitFor([&] { return !loading; }));
        UI_CHECK(checked && calls == 8 && forced == 4);
        lastCheck = lastCheck.addSecs(-900);
        gate->release();
        navigate(Filter::Updates);
        UI_CHECK(loading && waitFor([&] { return !loading; }));
        UI_CHECK(checked && calls == 10 && forced == 4 && monitorCheck == previousMonitor);
    }
    gate->release();
    UI_CHECK(pool.waitForDone(6000) && catalogs.waitForDone(6000));
    QApplication::processEvents();
    simulateCheck = {};
    catalog = original;
    checked = wasChecked;
    pageAttempted = wasAttempted;
    localApt = wasLocal;
    lastCheck = previousCheck;
    notice({});
    navigate(Filter::Discover);
}

void Window::verifyUpdatePreferences(int searchTop) {
    {
        const auto snapshot = catalog;
        App update;
        update.id = update.name = "package";
        update.next = "2";
        update.installed = true;
        catalog = {};
        catalog.apps = {update,update};
        catalog.prepareIndex();
        navigate(Filter::Updates);
        for (auto [filter,nav] : navigation) if (filter == Filter::Updates)
            UI_CHECK(nav->text() == "Updates (1)" && nav->accessibleName() == nav->text());
        catalog = {};
        render();
        for (auto [filter,nav] : navigation) if (filter == Filter::Updates)
            UI_CHECK(nav->text() == "Updates");
        catalog = snapshot;
        navigate(Filter::Discover);
    }
    navigate(Filter::Updates);
    container->setFocus();
    UI_CHECK(capture("updates"));
    verifyUpdates(searchTop);
    auto preferences = layout->itemAt(0)->widget()->findChild<QPushButton *>("updatePreferences");
    if (!preferences || !preferences->isEnabled()) { UI_CHECK(false); return; }
    QTimer::singleShot(0,this,[&] {
        auto dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dlg) { UI_CHECK(false); return; }
        UI_CHECK(dlg->windowTitle() == Koi::tr("Update Preferences"));
        if (integrated) {
            bool centered = false;
            for (auto title : dlg->findChildren<QLabel *>()) {
                if (title->text() != dlg->windowTitle()) continue;
                centered = title->alignment().testFlag(Qt::AlignHCenter) &&
                    qAbs(title->mapTo(dlg,title->rect().center()).x() - dlg->rect().center().x()) <= 1;
            }
            UI_CHECK(centered);
        }
        auto cancel = dlg->findChild<QPushButton *>("cancel");
        auto save = dlg->findChild<QPushButton *>("action");
        UI_CHECK(cancel && save && cancel->isDefault());
        if (cancel && save) {
            int gap = save->x() - cancel->x() - cancel->width();
#ifdef STORE_CUTEFISH_CONTROLS
            gap += 4; // Each embedded button reserves two pixels for its focus outline.
#endif
            UI_CHECK(gap == 8);
        }
        auto notes = dlg->findChild<QScrollArea *>();
        UI_CHECK(notes && notes->mapTo(dlg,QPoint(notes->width(),0)).x() == dlg->width());
        if (!saveDir.isEmpty()) UI_CHECK(dlg->grab().save(saveDir + "/automatic.png"));
        dlg->reject();
    });
    preferences->click();
    const auto originalFont = qApp->font();
    auto largeFont = originalFont;
    largeFont.setPointSize(14);
    qApp->setFont(largeFont);
    QTimer::singleShot(0,this,[&] {
        auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!modal) { UI_CHECK(false); return; }
        auto picker = modal->findChild<QComboBox *>();
        UI_CHECK(picker && picker->width() >= picker->fontMetrics().horizontalAdvance(picker->itemText(2)) + 36);
        auto text = modal->findChild<QScrollArea *>();
        UI_CHECK(text && text->widget() && text->horizontalScrollBar()->maximum() == 0);
        if (text && text->widget()) for (auto l : text->widget()->findChildren<QLabel *>())
            UI_CHECK(l->height() >= l->heightForWidth(l->width()));
        if (!saveDir.isEmpty()) UI_CHECK(modal->grab().save(saveDir + "/preferences-large.png"));
        modal->reject();
    });
    updateOptions();
    qApp->setFont(originalFont);
    UI_CHECK(autoMode == 0);
}

void Window::verifyVariants() {
    {
        App app;
        app.graphical = true;
        app.name = "Editor";
        app.id = "org.example.EditorFixture";
        app.source = Source::Flatpak;
        app.origin = "example";
        app.arch = "x86_64";
        app.ref = app.id + "/x86_64/stable";
        app.scope = "user";
        catalog.apps.append(app);
        selected = app;
        Design::Model accessible(nullptr);
        accessible.reset(&catalog,{int(catalog.apps.size()-1)});
        const auto hint = accessible.index(0).data(Qt::AccessibleDescriptionRole).toString();
        UI_CHECK(hint.contains(app.origin) && hint.contains(app.arch) && hint.contains("stable"));
        app.scope = "system";
        catalog.apps.append(app);
        render();
        previewCapture("source-picker");
        auto picker = scrollArea->findChild<QComboBox *>("sourcePicker");
        UI_CHECK(picker && picker->count() == 2);
        if (picker) {
            picker->activated(1);
            UI_CHECK(selected && selected->key() == app.key());
        }
        clearSelection();
        past.clear();
        catalog.apps.removeLast();
        catalog.apps.removeLast();
    }
}

void Window::verifyDarkTheme(Store::Deb apt, int searchTop) {
    darkPreview = true;
    updateTheme();
    resize(minimumSize());
    verifyContrast();
    previewCapture("preview-narrow");
    verifyActions("actions-dark");
    verifyDebian("apt-review-dark",apt);
    verifyBrew("brew-preview-dark");
    resize(1120,770);
    navigate(Filter::Discover);
    updateTheme();
    UI_CHECK(capture("dark"));
    verifyAbout("about-dark");
    verifySources("sources-dark");
    verifyBatch("batch-dark");
    verifyDialog("confirmation-dark");
    verifyInstall("install-dark");
    verifyRemoval("remove-dark",true,RemovalChoice::RemoveAndTrash);
    verifySidebar();
    resize(minimumSize());
    UI_CHECK(capture("narrow"));
    verifySetup("-dark");
    verifyAppImage("-dark");
    navigate(Filter::Updates);
    UI_CHECK(capture("updates-dark"));
    verifyUpdates(searchTop);
    navigate(Filter::Installed);
    UI_CHECK(capture("installed-dark"));
    verifyListReturn("installed-back-dark");
    if (model && model->rowCount()) {
        auto a = model->app(0);
        for (const auto &app : std::as_const(catalog.apps))
            if (app.installed && app.source == Source::Flatpak) { a = app; break; }
        showApp(a);
        UI_CHECK(pool.waitForDone(10000));
        QApplication::processEvents();
        UI_CHECK(!inspecting && selected && selected->key() == a.key());
        resize(1080,800);
        UI_CHECK(capture("detail"));
    }
}

void Window::verifyActivityQueue() {
    {
        // Exercise the production dispatcher and Activity page without
        // touching a real provider, history file, or notification service.
        App editor;
        editor.id = "org.example.QueueEditor";
        editor.name = "Editor";
        editor.source = Source::Flatpak;
        editor.arch = "aarch64";
        editor.scope = "user";
        editor.origin = "fixture";
        editor.installed = true;
        editor.version = "1";
        editor.next = "2";
        editor.ref = editor.id + "/aarch64/stable";
        auto player = editor;
        player.id = "org.example.QueuePlayer";
        player.ref = player.id + "/aarch64/stable";
        player.name = "Player";
        catalog.apps.append(player);
        queue.pending.append(Job{editor,Action::Update});
        busy("In progress",true,&player);
        if (navigation.size() != 4) { UI_CHECK(false); return; }
        auto timeline = navigation.at(3).second;
        const auto previous = section;
        timeline->click();
        QApplication::processEvents();
        UI_CHECK(!QApplication::activeModalWidget() && timeline->isChecked() && !list);
        UI_CHECK(!layout->itemAt(0)->widget()->findChild<QPushButton *>("refreshCatalog"));
        auto visible = [&](const QString &word) {
            for (auto caption : scrollArea->findChildren<QLabel *>())
                if (caption->isVisible() && caption->text().contains(word)) return true;
            return false;
        };
        auto choose = [&](const QString &name) {
            for (auto b : container->findChildren<QPushButton *>()) {
                if (b->isVisible() && b->text() == name) {
                    b->click();
                    QApplication::processEvents();
                    return;
                }
            }
            UI_CHECK(false);
        };
        UI_CHECK(scrollArea && visible("Queued") && footer->isVisible());
        for (auto name : {"Completed","Needs attention"}) {
            choose(name);
            UI_CHECK(!visible("Queued") && visible("No matching activity"));
        }
        choose("All activity");
        UI_CHECK(visible("Queued"));
        choose("Cancel");
        UI_CHECK(queue.pending.isEmpty() && !visible("Queued"));
        back();
        UI_CHECK(section == previous && !timeline->isChecked());
        forward();
        UI_CHECK(timeline->isChecked());
        navigate(Filter::Discover);
        for (auto shortcut : findChildren<QShortcut *>())
            if (shortcut->key() == QKeySequence("Ctrl+J")) shortcut->activated();
        UI_CHECK(timeline->isChecked() && !QApplication::activeModalWidget());
        busy({});
        simulateJob = [player](const Job &job) {
            return job.app.id == player.id ? Result{false,"The source is offline."} : Result{true,{}};
        };
        auto finish = [&]() {
            for (int attempts = 0; queue.current && attempts < 8; ++attempts) {
                UI_CHECK(pool.waitForDone(5000));
                QApplication::processEvents();
            }
            UI_CHECK(!queue.current && queue.pending.isEmpty() && !loading);
        };
        enqueue({Job{editor,Action::Update},Job{player,Action::Update},Job{editor,Action::Update}});
        finish();
        UI_CHECK(failures.size() == 1 && log.records.size() == 2 && statusMessage.startsWith("1 completed, 1 failed"));
        UI_CHECK(capture("activity-dark"));
        UI_CHECK(scrollArea && scrollArea->mapTo(this,QPoint(scrollArea->width(),0)).x() == width());
        auto cards = scrollArea->findChildren<QFrame *>("panel");
        UI_CHECK(cards.size() == 2 && cards.at(1)->y() - cards.first()->geometry().bottom() - 1 == 12);
        for (auto heading : scrollArea->findChildren<QLabel *>()) {
            if (heading->text() != "History" || cards.isEmpty()) continue;
            UI_CHECK(heading->x() == cards.first()->x() + 16);
            UI_CHECK(cards.first()->y() - heading->geometry().bottom() - 1 == 8);
        }
        darkPreview = false;
        resize(minimumSize());
        updateTheme();
        UI_CHECK(capture("activity-narrow"));
        UI_CHECK(scrollArea && scrollArea->horizontalScrollBar()->maximum() == 0);
        UI_CHECK(visible("Update failed") && visible("Update completed"));
        choose("Completed");
        UI_CHECK(!visible("Update failed") && visible("Update completed"));
        choose("Needs attention");
        UI_CHECK(visible("Update failed") && !visible("Update completed"));
        choose("All activity");
        UI_CHECK(scrollArea->horizontalScrollBar()->maximum() == 0);
        UI_CHECK(scrollArea->findChildren<QLabel *>("activityTime").size() == 2);
        UI_CHECK(scrollArea->findChildren<QLabel *>("activityOutcome").size() == 2);
        UI_CHECK(scrollArea->findChildren<QLabel *>("activityReason").size() == 1);
        choose("Review and Retry");
        UI_CHECK(selected && selected->key() == player.key());
        simulateJob = [](const Job &) { return Result{true,{}}; };
        enqueue({Job{player,Action::Update}});
        finish();
        UI_CHECK(failures.isEmpty() && log.records.size() == 3 && completedUpdates.contains(player.updateId()));
        simulateJob = {};
    }
}

Store::Deb Window::debianFixture() {
    Store::Deb apt;
    apt.app.id = "example-player";
    apt.app.name = "Example Player";
    apt.app.arch = "amd64";
    apt.app.version = "2.0.1-2";
    apt.preview = Store::debianPreview({{"Version",apt.app.version},{"Size","1567200"},{"Installed-Size","4020"},
        {"Description","Play music and podcasts"},{"Maintainer","Example Team <team@example.org>"},
        {"Section","sound"},{"Depends","libaudio, libplayer (>= 2.0)"}});
    apt.preview.plan.checked = true;
    apt.preview.plan.additional = {"libaudio","libplayer"};
    apt.preview.plan.upgrades = {"player-data"};
    if (qEnvironmentVariableIsSet("STORE_TEST_APT")) {
        for (const auto &entry : std::as_const(catalog.apps)) {
            if (entry.source != Source::Apt || entry.id != "kate" || entry.installed) continue;
            showApp(entry,{},false);
            UI_CHECK(previews.waitForDone(25000));
            QApplication::processEvents();
            UI_CHECK(!inspecting && details.plan.checked);
            apt.app = entry;
            apt.preview = details;
            break;
        }
    }
    return apt;
}

void Window::verifyPreviewFlow() {
    if (!requests.isEmpty() && !requests.first().first.isEmpty()) {
        auto deb = Store::inspectDeb(requests.first().first);
        UI_CHECK(deb.error.isEmpty());
        if (qEnvironmentVariableIsSet("STORE_TEST_APT")) {
            deb.preview.plan = Store::debianPlan(deb.app);
            UI_CHECK(deb.preview.plan.checked || !deb.preview.plan.blocked.isEmpty());
        }
        verifyDebian("local-review",deb);
        showApp(deb.app,deb);
        previewCapture("preview-local");
        back();
        forward();
        UI_CHECK(selected && reviewed.staging == deb.staging && reviewed.digest == deb.digest);
    }
    if (qEnvironmentVariableIsSet("STORE_TEST_LIVE")) {
        for (const auto &id : {"kate","org.kde.kate"}) {
            for (const auto &app : std::as_const(catalog.apps)) {
                if (app.installed || app.id != id || (app.source == Source::Flatpak && !app.ref.endsWith("/stable"))) continue;
                showApp(app);
                UI_CHECK(previews.waitForDone(16000));
                QApplication::processEvents();
                UI_CHECK(previews.waitForDone(7000));
                QApplication::processEvents();
                UI_CHECK(!inspecting && !details.downloadSize.isEmpty() && !details.about.isEmpty());
                if (app.source == Source::Flatpak)
                    UI_CHECK(!screenshot.isNull() && !details.permissions.isEmpty() && !details.release.isEmpty());
                previewCapture("preview-" + app.id);
                break;
            }
        }
    }
    if (!selected) {
        App sample;
        sample.source = Source::File;
        sample.name = "Example";
        sample.id = "example";
        sample.arch = "amd64";
        Store::Deb package;
        package.preview.version = "1.2.3";
        package.preview.about = "Test application for the offline package review.";
        package.preview.downloadSize = "1.2 MB";
        package.preview.installedSize = "3.5 MB";
        package.preview.dependencies = "example-data";
        App earlier;
        earlier.source = Source::Brew;
        earlier.id = earlier.name = "--invalid-id";
        showApp(earlier);
        showApp(sample,package);
        UI_CHECK(previews.waitForDone(10000));
        QApplication::processEvents();
        UI_CHECK(selected && selected->id == sample.id && details.version == "1.2.3");
        previewCapture("preview-offline");
        const auto overview = scrollArea->findChild<QHBoxLayout *>("productOverview");
        UI_CHECK(overview && overview->count() == 1 && overview->geometry().height() < 130);
        const auto facts = scrollArea->findChild<QVBoxLayout *>("productFacts");
        UI_CHECK(overview && facts && overview->geometry().top() <
              facts->parentWidget()->mapTo(overview->parentWidget(),QPoint()).y());
    }
}

void Window::verifyUi() {
    if (loadingRatings || listingDelay.isActive() || !fetching.isEmpty()) {
        QTimer::singleShot(20,this,&Window::verifyUi);
        return;
    }
    saveDir = qEnvironmentVariable("STORE_TEST_OUTPUT");
    UI_CHECK(capture(integrated ? "controls-hover" : "discover"));
    if (!verifyStartup()) { QCoreApplication::exit(1); return; }
    verifyAbout("about");
    if (!verifyBrowsing()) { QCoreApplication::exit(1); return; }
    verifyRemoval("remove",true,RemovalChoice::Remove);
    verifyRemoval("remove-blocked",false,RemovalChoice::Remove);
    verifyRemoval("remove-apt",false,RemovalChoice::Cancel,Source::Apt);
    verifyRemoval("remove-brew",false,RemovalChoice::Cancel,Source::Brew);
    verifyRemoval("remove-cancel",true,RemovalChoice::Cancel);
    verifyInstall("install");
    verifyInstall("install-local",true);
    verifySetup("-light");
    verifyAppImage("-light");
    navigate(Filter::Discover);
    verifySources("sources");
    verifyDialog("confirmation");
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        auto content = dialog->findChild<QWidget *>("document");
        UI_CHECK(content && content->isVisible() && content->height() <= 320);
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/document.png"));
        dialog->reject();
    });
    messageDialog(this,"Declared dependencies",QString("Example package and dependency information.\n").repeated(40));
    activateWindow();
    QApplication::processEvents();
    verifyInstalledNavigation();
    verifySearchFlow();
    UI_CHECK(capture("sidebar"));
    verifySidebar();
    const auto searchTop = search->mapTo(this,QPoint()).y();
    verifyPageChecks();
    verifyUpdatePreferences(searchTop);
    verifyBatch("batch");
    navigate(Filter::Discover);
    verifyVariants();
    verifyActions("actions");
    const auto apt = debianFixture();
    verifyDebian("apt-review",apt);
    verifyBrew("brew-preview");
    verifyPreviewFlow();
    verifyDarkTheme(apt,searchTop);
    verifyActivityQueue();
    if (integrated) {
        auto close = centralWidget()->findChild<QAbstractButton *>("captionClose");
        if (close) close->click();
        UI_CHECK(!isVisible());
    }
    QCoreApplication::exit(uiPassed ? 0 : 1);
}

void Window::verifyAppImage(const QString &suffix) {
    QMimeData input;
    input.setUrls({QUrl::fromLocalFile("/tmp/Local.AppImage")});
    QDragEnterEvent drag({},Qt::CopyAction,&input,Qt::LeftButton,Qt::NoModifier);
    dragEnterEvent(&drag);
    UI_CHECK(drag.isAccepted());
    App app;
    app.source = Source::AppImage;
    app.graphical = app.installed = true;
    app.scope = "user";
    app.name = "Example Editor";
    app.icon = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
        "icons/Cutefish/apps/scalable/accessories-text-editor.svg");
    app.arch = "amd64";
    app.version = "2.0";
    app.id = Image::newId();
    auto record = std::make_shared<Image::Entry>();
    record->id = app.id;
    record->current = {app.name,app.version,QString(64,'a'),true,true,true,12345678};
    record->suggestion = "https://github.com/example/editor/releases/latest/download/Example-*-linux-x86-64.AppImage";
    if (darkPreview) record->previous = {app.name,"1.0",QString(64,'b'),false,true,false,12000000};
    else record->host = {true,true,true};
    app.image = record;
    QTimer::singleShot(0,this,[this,suffix] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(dialog); return; }
        auto mode = dialog->findChild<QCheckBox *>("withoutFuse");
        auto scroll = dialog->findChild<QScrollArea *>();
        UI_CHECK(scroll && scroll->widget() && !scroll->widget()->autoFillBackground());
        UI_CHECK(mode && mode->isChecked());
#ifndef STORE_CUTEFISH_CONTROLS
        UI_CHECK(mode && mode->palette().color(QPalette::WindowText).name() == theme.ink.name());
#endif
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir + "/appimage-review"+suffix+".png"));
        auto items = dialog->findChildren<QPushButton *>();
        auto run = std::find_if(items.begin(),items.end(),[](auto b) { return b->text() == "Run Once"; });
        UI_CHECK(run != items.end() && (*run)->isEnabled());
        auto cancel = dialog->findChild<QPushButton *>("cancel");
        auto install = dialog->findChild<QPushButton *>("action");
        auto source = dialog->findChild<QCheckBox *>("imageSourceChoice");
        if (!scroll || !mode || !cancel || !install || !source || run == items.end()) {
            UI_CHECK(false);
            dialog->reject();
            return;
        }
        dialog->activateWindow();
        QApplication::processEvents();
        UI_CHECK(cancel->isDefault() && scroll->hasFocus());
        const QList<QWidget *> controls{cancel,*run,install,mode,source};
        // Qt can report the correct focus while several embedded controls still draw rings.
        QHash<QWidget *,QImage> idle;
        for (auto control : controls) idle.insert(control,control->grab().toImage());
        for (bool reverse : {false,true}) {
            QSet<QWidget *> visited;
            while (!visited.contains(dialog->focusWidget())) {
                auto previous = dialog->focusWidget();
                if (!previous) { UI_CHECK(false); break; }
                visited.insert(previous);
                QKeyEvent key(QEvent::KeyPress,reverse ? Qt::Key_Backtab : Qt::Key_Tab,
                              reverse ? Qt::ShiftModifier : Qt::NoModifier);
                QApplication::sendEvent(previous,&key);
                QApplication::processEvents();
                auto current = dialog->focusWidget();
                if (idle.contains(previous)) UI_CHECK(previous->grab().toImage() == idle.value(previous));
#ifdef STORE_CUTEFISH_CONTROLS
                if (idle.contains(current)) UI_CHECK(current->grab().toImage() != idle.value(current));
#endif
                if (!reverse && current == *run && !saveDir.isEmpty())
                    UI_CHECK(dialog->grab().save(saveDir + "/appimage-focus"+suffix+".png"));
            }
            for (auto control : controls) UI_CHECK(visited.contains(control));
            UI_CHECK(scroll->hasFocus());
        }
        UI_CHECK(cancel->isDefault() && mode->isChecked() && !source->isChecked());
        mode->click();
        UI_CHECK(!(*run)->isEnabled());
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
        QApplication::sendEvent(dialog,&escape);
        UI_CHECK(!dialog->isVisible() && dialog->result() == QDialog::Rejected);
        if (dialog->isVisible()) dialog->reject();
    });
    reviewImage({record->current,"/Downloads/Example.AppImage",{},{},record->suggestion},{});
    auto replacement = record->current;
    replacement.withoutFuse = false;
    QTimer::singleShot(0,this,[this] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(false); return; }
        const auto mode = dialog->findChild<QCheckBox *>("withoutFuse");
        UI_CHECK(mode && mode->isEnabled() && mode->isChecked());
        QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QApplication::sendEvent(dialog,&enter);
        UI_CHECK(!dialog->isVisible() && dialog->result() == QDialog::Rejected);
        if (dialog->isVisible()) dialog->reject();
    });
    reviewImage({replacement,"/Downloads/New.AppImage",{}},{true,true,true},record);
    activateWindow();
    QApplication::processEvents();
    UI_CHECK(!loading && !writing);
    showApp(app,{},false);
    UI_CHECK(capture("appimage"+suffix));
    auto area = qobject_cast<QScrollArea *>(scrollArea.data());
    if (!area || !area->widget()) { UI_CHECK(false); return; }
    UI_CHECK(area->horizontalScrollBar()->maximum() == 0);
    auto page = area->widget();
    QHash<QString,QPushButton *> actions;
    for (auto button : page->findChildren<QPushButton *>())
        if (button->isVisible()) actions.insert(button->text(),button);
    UI_CHECK(actions.contains("Roll Back") == !record->previous.digest.isEmpty());
    UI_CHECK(!actions.contains("Check for Updates") && !actions.contains("Clear Cache"));
    auto open = actions.value("Open");
    auto replace = actions.value("Replace from File");
    auto remove = actions.value("Remove");
    if (!open || !replace || !remove) { UI_CHECK(false); return; }
    UI_CHECK(open->objectName() == "action" && replace->objectName() == "secondary" && remove->objectName() == "remove");
    UI_CHECK(page->findChild<QHBoxLayout *>("appActions"));
    QLabel *title = nullptr;
    for (auto label : page->findChildren<QLabel *>())
        if (label->text() == app.name) title = label;
    UI_CHECK(title && title->x() == open->x() && title->geometry().bottom() < open->y());
    const int gap = replace->x() - open->geometry().right();
    UI_CHECK(gap > 0 && remove->x() - replace->geometry().right() == gap);
    UI_CHECK(open->y() == replace->y() && replace->y() == remove->y());
    UI_CHECK(remove->geometry().right() < area->viewport()->width());
    auto facts = page->findChild<QVBoxLayout *>("productFacts");
    auto mode = page->findChild<QCheckBox *>("withoutFuse");
    UI_CHECK(mode && mode->isChecked() && mode->isEnabled());
    if (!facts || !mode) { UI_CHECK(false); return; }
    UI_CHECK(facts->parentWidget()->geometry().bottom() < mode->mapTo(page,QPoint()).y());
    QStringList values;
    for (auto field : facts->parentWidget()->findChildren<QWidget *>("detailValue"))
        values << field->accessibleName();
    UI_CHECK(values.contains(app.version) && values.contains(QLocale().formattedDataSize(record->current.bytes)));
    UI_CHECK(values.contains("x86-64") && values.join('\n').contains(record->current.digest+".AppImage"));
    auto location = facts->parentWidget()->findChild<QTextBrowser *>("detailValue");
    UI_CHECK(location && location->isVisible() && location->toPlainText().endsWith(record->current.digest+".AppImage"));
    UI_CHECK(location && location->height() >= location->heightForWidth(location->width()) &&
             location->horizontalScrollBar()->maximum() == 0 && location->verticalScrollBar()->maximum() == 0);
    UI_CHECK(actions.contains("Set Up Updates…"));
    auto inventory = std::exchange(catalog.apps,QList<App>{app});
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(false); return; }
        auto choices = dialog->findChildren<QCheckBox *>();
        UI_CHECK(choices.size() == 1 && !choices.last()->isChecked());
#ifndef STORE_CUTEFISH_CONTROLS
        UI_CHECK(!choices.isEmpty() && choices.last()->palette().color(QPalette::WindowText).name() == theme.ink.name());
#endif
        if (!choices.isEmpty()) choices.last()->click();
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir+"/appimage-consent"+suffix+".png"));
        dialog->accept();
    });
    const auto approved = chooseImageSources();
    UI_CHECK(!approved.isEmpty() && approved.last().target.id == app.id && approved.last().source == record->suggestion);
    catalog.apps = std::move(inventory);
    if (auto setup = actions.value("Set Up Updates…")) {
        QTimer::singleShot(0,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { UI_CHECK(false); return; }
            auto edit = dialog->findChild<QLineEdit *>("imageSource");
            auto save = dialog->findChild<QPushButton *>("action");
            UI_CHECK(edit && edit->text() == record->suggestion && save && save->isEnabled());
            UI_CHECK(edit && edit->cursorPosition() == 0);
            if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir+"/appimage-source"+suffix+".png"));
            if (edit) edit->setText("file:///tmp/not-an-update");
            UI_CHECK(save && !save->isEnabled());
            dialog->reject();
        });
        setup->click();
    }
    record->source = record->suggestion;
    record->checked = true;
    record->offer = {"https://github.com/example/editor/releases/download/v3.0/Editor.AppImage",
                     "3.0",QString(64,'b'),{},{},14000000};
    app.next = record->offer.version;
    app.updateBytes = record->offer.bytes;
    showApp(app,{},false);
    UI_CHECK(capture("appimage-update"+suffix));
    UI_CHECK(changeButton && changeButton->isEnabled() && changeButton->text() == "Update");
    UI_CHECK(scrollArea && scrollArea->horizontalScrollBar()->maximum() == 0);
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(false); return; }
        auto choice = dialog->findChild<QCheckBox *>("updateChoice");
        auto apply = dialog->findChild<QPushButton *>("action");
        UI_CHECK(choice && choice->isEnabled() && !choice->isChecked() && apply && !apply->isEnabled());
        UI_CHECK(choice && choice->accessibleDescription().contains("github.com"));
#ifndef STORE_CUTEFISH_CONTROLS
        UI_CHECK(choice && choice->palette().color(QPalette::WindowText).name() == theme.ink.name());
#endif
        if (choice) choice->click();
        if (!saveDir.isEmpty()) UI_CHECK(dialog->grab().save(saveDir+"/appimage-batch"+suffix+".png"));
        UI_CHECK(apply && apply->isEnabled() && apply->text() == "Update");
        dialog->accept();
    });
    UI_CHECK(reviewUpdates({app}).size() == 1);
    record->offer.sha256.clear();
    QTimer::singleShot(0,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { UI_CHECK(false); return; }
        auto choice = dialog->findChild<QCheckBox *>("updateChoice");
        UI_CHECK(choice && choice->accessibleDescription().contains("no checksum"));
        dialog->reject();
    });
    UI_CHECK(reviewUpdates({app}).isEmpty());
    record->currentMissing = true;
    record->previousMissing = !record->previous.digest.isEmpty();
    showApp(app,{},false);
    QApplication::processEvents();
    actions.clear();
    for (auto button : scrollArea->findChildren<QPushButton *>())
        if (button->isVisible()) actions.insert(button->text(),button);
    UI_CHECK(actions.contains("Open") && !actions.value("Open")->isEnabled());
    UI_CHECK(!actions.contains("Roll Back") && actions.contains("Replace from File"));
    activateWindow();
    QApplication::processEvents();
}
