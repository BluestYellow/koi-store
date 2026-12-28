#include "i18n.h"
#include "window.h"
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
#include <QUrl>

using namespace Widgets;
using namespace Store;

void Window::verifyUi() {
    if (loadingRatings || listingDelay.isActive() || !fetching.isEmpty()) {
        QTimer::singleShot(20,this,&Window::verifyUi);
        return;
    }
    auto capture = [this](const QString &name) {
        QApplication::processEvents();
        auto image = grab();
        const auto dir = qEnvironmentVariable("STORE_TEST_OUTPUT");
        if (!dir.isEmpty() && !image.save(dir + "/" + name + ".png")) return false;
        return !image.isNull();
    };
    bool ok = capture(integrated ? "controls-hover" : "discover");
    bool finished = false;
    auto verifyContrast = [&] {
        ok &= Design::contrast(theme.muted,theme.panel) >= 4.5;
        ok &= Design::contrast(theme.muted,theme.rail) >= 4.5;
        ok &= Design::contrast(Qt::white,theme.accent) >= 4.5;
#ifdef STORE_CUTEFISH_CONTROLS
        ok &= Design::contrast(Qt::white,theme.danger) >= 4.5;
#endif
    };
    verifyContrast();
    const auto unavailable = catalog.incomplete;
    catalog.incomplete = {Source::Apt,Source::Brew};
    catalogWarning({},true);
    ok &= statusMessage.contains("APT") && statusMessage.contains("Homebrew") && retryCatalog->isVisible();
    catalog.incomplete = unavailable;
    notice({});
    ok &= retryCatalog->isHidden();
    const auto priorLog = log;
    perform(App{},"Clear Cache","Cleanup fixture",[] { return Result{false,"Timeout"}; },
            [&finished](Result result) { finished = !result.ok; });
    ok &= writing && pool.waitForDone(5000);
    QApplication::processEvents();
    ok &= finished && !writing && !log.records.isEmpty() &&
          log.records.first().toObject()["auxiliary"].toBool();
    log = priorLog;
    const auto originalRequests = requests;
    busy("Loading fixture");
    activateStore("first.deb",{});
    activateStore({},"org.example.Second");
    ok &= requests.size() == originalRequests.size()+2 && !nextRequest->isEnabled();
    ok &= requests.at(originalRequests.size()).first == "first.deb" && requests.last().second == "org.example.Second";
    requests = originalRequests;
    busy({});
    const auto priorStatus = statusMessage;
    for (const auto &program : {"/usr/bin/false","/nonexistent/koi-launcher"}) {
        watchLaunch(program,{},"Launch fixture");
        QElapsedTimer deadline;
        deadline.start();
        while (!statusMessage.contains("Launch fixture") && deadline.elapsed() < 2000)
            QApplication::processEvents(QEventLoop::AllEvents,10);
        ok &= statusMessage.contains("Launch fixture");
        notice(priorStatus);
    }
    const auto saveDir = qEnvironmentVariable("STORE_TEST_OUTPUT");
    if (!saveDir.isEmpty()) ok &= windowIcon().pixmap(128,128).save(saveDir + "/icon.png");
    if (integrated) {
        auto close = centralWidget()->findChild<QAbstractButton *>("captionClose");
        auto minimize = centralWidget()->findChild<QAbstractButton *>("captionMinimize");
        auto maximize = centralWidget()->findChild<QAbstractButton *>("captionMaximize");
        auto header = centralWidget()->findChild<QWidget *>("pageHeader");
        if (!close || !minimize || !maximize || !header) { QCoreApplication::exit(1); return; }
        ok &= windowFlags().testFlag(Qt::FramelessWindowHint);
        ok &= close->mapTo(this,QPoint(11,11)) == QPoint(19,20);
        ok &= maximize->x() - minimize->x() == 23;
        ok &= header->mapTo(this,QPoint(0,20)).y() == 20;
        maximize->click();
        QApplication::processEvents();
        ok &= isMaximized() && maximize->accessibleName() == "Restore";
        maximize->click();
        QApplication::processEvents();
        ok &= !isMaximized() && maximize->accessibleName() == "Maximize";
        minimize->click();
        QApplication::processEvents();
        ok &= isMinimized();
        showNormal();
        QApplication::processEvents();
        ok &= !isMinimized();
        theme.coloredControls = false;
        build();
        render();
        ok &= capture("monochrome");
        maximize = centralWidget()->findChild<QAbstractButton *>("captionMaximize");
        minimize = centralWidget()->findChild<QAbstractButton *>("captionMinimize");
        ok &= maximize && minimize && maximize->x() - minimize->x() == 28;
        theme.coloredControls = true;
        build();
        render();
        ok &= capture("discover");
    }
    auto verifyAbout = [&](const QString &name) {
        QPushButton *about = nullptr;
        for (auto b : centralWidget()->findChildren<QPushButton *>("nav"))
            if (b->accessibleName() == Koi::tr("About")) about = b;
        if (!about || !about->isVisible() || about->focusPolicy() != Qt::TabFocus) {
            ok = false;
            return;
        }
        QTimer::singleShot(70,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            ok &= dialog->windowTitle() == Koi::tr("About %1").arg(QApplication::applicationDisplayName());
            bool versionShown = false;
            for (auto text : dialog->findChildren<QLabel *>())
                if (text->isVisible() && text->text() == Koi::tr("Version %1").arg(QApplication::applicationVersion()))
                    versionShown = text->width() > text->fontMetrics().horizontalAdvance(text->text());
            ok &= versionShown;
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + ".png");
            const auto url = QStringLiteral("https://github.com/BluestYellow/koi-store");
            QPushButton *copy = nullptr;
            QPushButton *github = nullptr;
            for (auto b : dialog->findChildren<QPushButton *>("text")) {
                if (b->text() == Koi::tr("Copy Details")) copy = b;
                if (b->text() == Koi::tr("View on GitHub")) github = b;
            }
            ok &= github && github->isVisible() && github->isEnabled() && github->toolTip() == url;
            if (copy) {
                copy->click();
                const auto details = QApplication::clipboard()->text();
                ok &= copy->text() == Koi::tr("Copied") && details.contains(QApplication::applicationVersion())
                    && details.contains(QT_VERSION_STR) && details.contains(QApplication::desktopFileName())
                    && details.endsWith(url);
            } else ok = false;
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
            QApplication::sendEvent(dialog,&escape);
            if (dialog->isVisible()) { ok = false; dialog->reject(); }
        });
        about->click();
    };
    verifyAbout("about");
    auto verifySidebar = [&] {
        for (const auto &[filter,b] : std::as_const(navigation)) {
            ok &= b->focusPolicy() == Qt::TabFocus;
            ok &= b->isChecked() == (filter == section);
            if (!b->isChecked()) continue;
            const auto image = b->grab().toImage();
            ok &= image.pixelColor(image.width()/2,0) != theme.accent;
            ok &= image.pixelColor(image.width()*4/5,image.height()/2) != theme.rail;
        }
    };
    auto historyButton = [&](const QString &id, bool enabled, bool click = false) {
        QApplication::processEvents();
        auto group = layout->itemAt(0)->widget()->findChild<QWidget *>("history");
        auto b = group ? group->findChild<QPushButton *>(id) : nullptr;
        if (!b || !b->isVisible() || b->isEnabled() != enabled || b->width() < 24 || b->height() < 24 ||
            group->childAt(b->geometry().center()) != b) {
            qWarning() << "Unexpected navigation button state" << id << b << (b ? b->geometry() : QRect());
            ok = false;
            return;
        }
        if (click) b->click();
    };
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
        ok &= rail->width() == 232 && sidebarWidth == 232;
        drag(QEvent::MouseButtonDblClick,232);
        drag(QEvent::MouseButtonRelease,232);
        ok &= rail->width() == 188 && sidebarWidth == 188;
    } else ok = false;
    historyButton("previous",false);
    historyButton("next",false);
#ifdef STORE_CUTEFISH_CONTROLS
    auto checkPicker = [&](QComboBox *box,const QString &name,bool select) {
        if (!box) { ok = false; return; }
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
            ok = false;
            return;
        }
        if (!saveDir.isEmpty()) ok &= menu->grab().save(saveDir + "/" + name + ".png");
        if (select) {
            press(menu,Qt::Key_Down);
            press(menu,Qt::Key_Return);
        } else press(menu,Qt::Key_Escape);
        QApplication::processEvents();
        if (QApplication::activePopupWidget() || box->currentIndex() != previous + int(select)) {
            qWarning() << "Unexpected selection" << name << box->currentIndex();
            box->hidePopup();
            ok = false;
        }
    };
#endif
    for (auto title : scrollArea->findChildren<QLabel *>("collectionTitle"))
        ok &= !title->toolTip().isEmpty() && title->accessibleDescription() == title->toolTip() &&
              !title->text().contains("+ ratings");
    const auto rows = scrollArea->findChildren<QPushButton *>("collectionRow");
    ok &= rows.size() == 4;
    for (auto choice : rows) ok &= !choice->accessibleName().isEmpty() && !choice->accessibleDescription().isEmpty();
    auto topics = scrollArea ? scrollArea->findChild<QComboBox *>("categories") : nullptr;
    if (!topics || topics->count() != 11) { QCoreApplication::exit(1); return; }
#ifdef STORE_CUTEFISH_CONTROLS
    checkPicker(topics,"categories-menu",false);
#endif
    topics->activated(5);
    ok &= section == Filter::AllApps && collection == "Development";
    ok &= capture("development");
    QPointer<QComboBox> oldFilter = container->findChild<QComboBox *>("catalogFilter");
    ok &= oldFilter && oldFilter->isVisible();
    back();
    ok &= !oldFilter || !oldFilter->isVisible();
    ok &= collection.isEmpty() && section == Filter::Discover;
    QApplication::processEvents();
    auto all = scrollArea ? scrollArea->findChild<QPushButton *>("showAllApps") : nullptr;
    if (!all || !all->isVisible() || all->text() != "Show All Apps") { QCoreApplication::exit(1); return; }
    all->click();
    ok &= section == Filter::AllApps;
    QApplication::processEvents();
    listingDelay.stop();
    loadVisibleListings();
    while (!fetching.isEmpty()) {
        if (!listingWorkers.waitForDone(12000)) { ok = false; break; }
        QApplication::processEvents();
    }
    ok &= capture("all-apps");
    historyButton("previous",true,true);
    ok &= section == Filter::Discover;
    historyButton("next",true,true);
    ok &= section == Filter::AllApps;
    back();
    auto verifyListReturn = [&](const QString &name) {
        if (!model || !model->rowCount()) return;
        QApplication::processEvents();
        auto bar = list->verticalScrollBar();
        bar->setValue(qMin(156,bar->maximum()));
        const int position = bar->value();
        const QPoint point(40,Design::rowHeight()/2);
        const auto index = list->indexAt(point);
        if (!index.isValid()) { ok = false; return; }
        ok &= list->visualRect(index).height() == Design::rowHeight();
        ok &= index.row() == (position + point.y())/Design::rowHeight();
        const auto app = model->app(index.row());
        auto viewport = list->viewport();
        for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
            QMouseEvent click(type,point,viewport->mapToGlobal(point),Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(viewport,&click);
        }
        ok &= selected && selected->key() == app.key();
        historyButton("previous",true,true);
        ok &= capture(name);
        if (!list || selected || !list->hasFocus()) {
            qWarning() << "List focus after navigation" << name << focusWidget() << isActiveWindow();
            ok = false;
        }
        if (list) {
            ok &= list->verticalScrollBar()->value() == position;
            const auto image = list->grab().toImage();
            ok &= image.pixelColor(image.width()/2,0) != theme.accent;
        }
        historyButton("next",true,true);
        ok &= selected && selected->key() == app.key();
        back();
    };
    auto verifyDialog = [&](const QString &name) {
        QTimer::singleShot(40,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            ok &= cancel && cancel->isDefault();
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + ".png");
            if (cancel && cancel->width() > 40 && cancel->height() > 20) cancel->click();
            else { ok = false; dialog->reject(); }
        });
        ok &= !messageDialog(this,"Remove Example?","Example package for testing. No software will change.","Remove");
        // The offscreen platform has no compositor to reactivate the owner.
        activateWindow();
        QApplication::processEvents();
    };
    auto verifyInstall = [&](const QString &name, bool local = false) {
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
        QTimer::singleShot(50,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            auto install = dialog->findChild<QPushButton *>("action");
            ok &= cancel && cancel->isDefault() && install && !install->isDefault();
            if (!install || !cancel) { ok = false; dialog->reject(); return; }
            auto review = dialog->findChild<QScrollArea *>();
            if (!review) { ok = false; dialog->reject(); return; }
            ok &= !cancel->hasFocus() && !install->hasFocus() && dialog->findChild<QPushButton *>("technicalDetails") != nullptr;
            ok &= !dialog->findChildren<QWidget *>("detailValue").isEmpty();
            QStringList labels;
            for (auto item : dialog->findChildren<QLabel *>())
                if (item->isVisible()) labels << item->text();
            ok &= labels.contains("Version 1.2.3");
            if (!local) ok &= labels.contains("Permissions") && labels.contains("Audio and microphone");
            if (local) ok &= !labels.contains(info.downloadSize) && labels.join(" ").contains("administrator");
            else ok &= labels.contains("440.5 MB") && labels.join(" ").contains("GNOME Platform 51");
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + ".png");
            if (local) {
                QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                QApplication::sendEvent(dialog,&escape);
                if (dialog->isVisible()) { ok = false; dialog->reject(); }
            } else if (!darkPreview) {
                QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
                QApplication::sendEvent(review,&enter);
                if (dialog->isVisible()) { ok = false; dialog->reject(); }
            } else cancel->click();
        });
        ok &= !installDialog(this,sample,info);
        busy("Installing " + sample.name,true,&sample);
        int idleActions = 0;
        for (auto button : centralWidget()->findChildren<QPushButton *>()) {
            if (!button->property("idleAction").toBool()) continue;
            ++idleActions;
            ok &= !button->isEnabled();
        }
        ok &= idleActions >= 2;
        QCloseEvent close;
        closeEvent(&close);
        ok &= !close.isAccepted() && !isVisible() && writing;
        show();
        ok &= progress->maximum() == 0 && percent->isHidden();
        updateProgress({local ? "Downloading packages…" : "GNOME Platform 51 (1 of 2)",63,"4.2 MB/s"});
        QApplication::processEvents();
        ok &= footer->isVisible() && progress->value() == 63 && percent->text() == "63%";
        ok &= stage->text().contains(sample.provider()) && rate->isVisible() && dismiss->isHidden();
        if (!saveDir.isEmpty()) {
            ok &= capture(name + "-activity");
            ok &= centralWidget()->grab(footer->geometry()).save(saveDir + "/" + name + "-progress.png");
        }
        updateProgress({"Finishing up…"});
        ok &= progress->maximum() == 0 && percent->isHidden() && rate->isHidden();
        busy({});
        ok &= footer->isHidden();
        for (auto button : centralWidget()->findChildren<QPushButton *>())
            if (button->property("idleAction").toBool()) ok &= button->isEnabled();
        activateWindow();
        QApplication::processEvents();
    };
    auto verifyRemoval = [&](const QString &name, bool available, RemovalChoice expected, Source provider = Source::Flatpak) {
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
        QTimer::singleShot(50,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            auto remove = dialog->findChild<QPushButton *>("remove");
            auto deep = dialog->findChild<QCheckBox *>("deepCleanup");
            ok &= cancel && cancel->isDefault() && !cancel->hasFocus() && remove && !remove->isDefault();
            ok &= bool(deep) == available && (!deep || !deep->isChecked());
            if (provider != Source::Flatpak) {
                QStringList captions;
                for (auto field : dialog->findChildren<QLabel *>()) captions << field->text();
                ok &= captions.contains(review.reason) && !captions.join(" ").contains("Deep cleanup");
            }
            if (deep && expected != RemovalChoice::Remove) {
                deep->click();
                ok &= remove && remove->text() == "Remove and Clean Up";
            }
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + ".png");
            if (expected == RemovalChoice::Cancel) {
                QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
                QApplication::sendEvent(dialog,&enter);
                if (dialog->isVisible()) { ok = false; dialog->reject(); }
            } else if (remove) remove->click();
            else dialog->reject();
        });
        ok &= removalDialog(this,sample,review) == expected;
        activateWindow();
        QApplication::processEvents();
    };
    verifyRemoval("remove",true,RemovalChoice::Remove);
    verifyRemoval("remove-blocked",false,RemovalChoice::Remove);
    verifyRemoval("remove-apt",false,RemovalChoice::Cancel,Source::Apt);
    verifyRemoval("remove-brew",false,RemovalChoice::Cancel,Source::Brew);
    verifyRemoval("remove-cancel",true,RemovalChoice::Cancel);
    verifyInstall("install");
    verifyInstall("install-local",true);
    auto verifySources = [&](const QString &name) {
        QTimer::singleShot(70,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + ".png");
            auto field = dialog->findChild<QLineEdit *>("remoteName");
            auto expand = dialog->findChild<QPushButton *>("addSourceForm");
            ok &= field && !field->isVisible() && expand;
            if (expand) expand->click();
            QApplication::processEvents();
            ok &= field && field->isVisible();
#ifdef STORE_CUTEFISH_CONTROLS
            if (field) {
                field->setFocus();
                field->selectAll();
                field->customContextMenuRequested(field->rect().center());
                QApplication::processEvents();
                auto menu = QApplication::activePopupWidget();
                if (menu && menu->objectName() == "cutefishMenu") {
                    if (!saveDir.isEmpty()) ok &= menu->grab().save(saveDir + "/" + name + "-edit.png");
                    menu->close();
                } else ok = false;
                ok &= field->text() == "flathub";
            } else ok = false;
            if (expand) expand->click();
            QApplication::processEvents();
            auto preferred = dialog->findChild<QComboBox *>("preferredSource");
            checkPicker(preferred,name + "-menu",true);
            ok &= preferred && preferred->currentData().toString() == "apt";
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
                    ok &= !QApplication::activePopupWidget() && preferred->currentIndex() == 0;
                } else ok = false;
            }
#endif
            dialog->reject();
        });
        sourcesDialog({{{"user","sample","https://example.org/repo",false}},{"Debian · trixie"},{}});
    };
    auto verifySetup = [&](const QString &suffix) {
        const auto saved = catalog;
        catalog = {};
        catalog.flatpakState = FlatpakState::NoSources;
        auto findAction = [&](const QString &text) -> QPushButton * {
            if (scrollArea) for (auto b : scrollArea->findChildren<QPushButton *>())
                if (b->text() == text) return b;
            return nullptr;
        };
        auto click = [&](const QString &text) {
            if (auto b = findAction(text)) b->click();
            else { qWarning() << "Missing setup action" << text; ok = false; }
        };
        navigate(Filter::Discover);
        ok &= capture("setup" + suffix);
        click("Set Up Flatpak");
        ok &= section == Filter::Flatpak && capture("setup-flatpak" + suffix);
        auto cancelReview = [&](const QString &action, const QString &file) {
            auto add = findAction(action);
            if (!add) { ok = false; return; }
            QTimer::singleShot(40,add,[&] {
                auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog) { ok = false; return; }
                auto cancel = dialog->findChild<QPushButton *>("cancel");
                ok &= cancel && cancel->isDefault();
                if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + file + suffix + ".png");
                dialog->reject();
            });
            add->click();
            ok &= !loading;
            activateWindow();
        };
        cancelReview("Add Flathub…","setup-review");
        for (auto state : {FlatpakState::Disabled,FlatpakState::Configured,FlatpakState::Unavailable}) {
            catalog.flatpakState = state;
            render();
            ok &= !findAction("Add Flathub…") && findAction("Software Sources");
        }
        catalog.flatpakState = FlatpakState::Missing;
        render();
        click("Copy Command");
        ok &= QApplication::clipboard()->text() == "sudo apt install flatpak";
        back();
        click("Set Up Homebrew");
        ok &= section == Filter::Brew && capture("setup-brew" + suffix);
        ok &= !findAction("Copy Command") && findAction("Check Again");
        cancelReview("Install Homebrew…","setup-brew-review");
        back();
        click("Dismiss");
        ok &= !findAction("Set Up Homebrew") && !findAction("Set Up Flatpak");
        suggestionsDismissed = false;
        catalog.flatpakState = FlatpakState::Configured;
        catalog.brew = "/example/bin/brew";
        render();
        ok &= findAction("Check Flatpak") != nullptr;
        navigate(Filter::Brew);
        ok &= findAction("Retry Inventory") && !findAction("Install Homebrew…");
        back();
        ok &= !findAction("Set Up Homebrew") && !findAction("Set Up Flatpak");
        catalog = saved;
        render();
    };
    verifySetup("-light");
    verifySources("sources");
    verifyDialog("confirmation");
    QTimer::singleShot(60,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { ok = false; return; }
        auto content = dialog->findChild<QWidget *>("document");
        ok &= content && content->isVisible() && content->height() <= 320;
        if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/document.png");
        dialog->reject();
    });
    messageDialog(this,"Declared dependencies",QString("Example package and dependency information.\n").repeated(40));
    activateWindow();
    QApplication::processEvents();
    navigate(Filter::Installed);
    historyButton("next",false);
    ok &= capture("installed");
    verifyListReturn("installed-back");
    if (installedTabs) {
        auto tabs = installedTabs->findChildren<QPushButton *>();
        if (tabs.size() != 3) ok = false;
        else {
            tabs.at(1)->click();
            ok &= section == Filter::System && tabs.at(1)->isChecked();
        }
    }
    ok &= capture("system");
    navigate(Filter::Flatpak);
    ok &= capture("flatpak");
    navigate(Filter::Discover);
    search->setText("kate");
    debounce.stop();
    render();
    search->setFocus();
    ok &= capture("search");
    navigate(Filter::Brew);
    back();
    ok &= query == "kate" && search->text() == query;
    historyButton("next",true);
    if (auto clear = centralWidget()->findChild<QPushButton *>("clearSearch")) {
        ok &= clear->isVisible();
        clear->click();
        ok &= query.isEmpty() && clear->isHidden();
    } else search->clear();
    debounce.stop();
    render();
    historyButton("next",false);
    navigate(Filter::Debian);
    ok &= capture("debian");
    navigate(Filter::Brew);
    container->setFocus();
    ok &= capture("brew");
    verifySidebar();
    const auto searchTop = search->mapTo(this,QPoint()).y();
    navigate(Filter::Updates);
    container->setFocus();
    ok &= capture("updates");
    auto verifyUpdates = [&] {
        auto header = layout->itemAt(0)->widget();
        auto check = header->findChild<QPushButton *>("action");
        auto history = header->findChild<QWidget *>("history");
        if (!check || !history) { ok = false; return; }
        if (integrated) {
            auto close = centralWidget()->findChild<QAbstractButton *>("captionClose");
            ok &= close && qAbs(close->mapTo(this,close->rect().center()).y() -
                               check->mapTo(this,check->rect().center()).y()) <= 1;
            ok &= search->mapTo(this,QPoint()).y() == searchTop;
        }
        ok &= check->mapTo(this,QPoint()).y() >= 10;
        ok &= width() - check->mapTo(this,QPoint(check->width(),0)).x() >= 18;
        ok &= qAbs(check->geometry().center().y() - history->geometry().center().y()) <= 1;
    };
    verifyUpdates();
    QTimer::singleShot(60,this,[&] {
        auto dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dlg) { ok = false; return; }
        if (!saveDir.isEmpty()) ok &= dlg->grab().save(saveDir + "/automatic.png");
        dlg->reject();
    });
    updateOptions();
    ok &= autoMode == 0;
    auto verifyBatch = [&](const QString &name) {
        App one, two;
        one.id = one.name = "Editor";
        one.installed = true;
        one.next = "2.1";
        one.version = "2.0";
        one.approvedPlan.checked = true;
        one.updateBytes = 4200000;
        two = one;
        two.id = "org.example.Player";
        two.name = "Player";
        two.source = Source::Flatpak;
        two.origin = "flathub";
        two.scope = "user";
        two.arch = "x86_64";
        two.ref = two.id + "/x86_64/stable";
        two.revision = QString(64,'a');
        two.accessChanges = "Added access to your home folder.";
        QTimer::singleShot(80,this,[&] {
            auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!modal) { ok = false; return; }
            const auto choices = modal->findChildren<QCheckBox *>("updateChoice");
            auto toggle = modal->findChild<QPushButton *>("toggleSelection");
            auto apply = modal->findChild<QPushButton *>("action");
            if (choices.size() != 2 || !toggle || !apply) { ok = false; modal->reject(); return; }
            auto warning = modal->findChild<QLabel *>("accessChanges");
            ok &= warning && warning->isVisible() && warning->text() == two.accessChanges;
            ok &= apply->text() == "Update All" && choices.last()->accessibleDescription().contains("flathub");
            toggle->click();
            ok &= !apply->isEnabled() && !choices.first()->isChecked() && !choices.last()->isChecked();
            toggle->click();
            choices.first()->click();
            ok &= apply->isEnabled() && apply->text() == "Update Selected";
            if (!saveDir.isEmpty()) ok &= modal->grab().save(saveDir + "/" + name + ".png");
            modal->accept();
        });
        const auto chosen = reviewUpdates({one,two});
        ok &= chosen.size() == 1 && chosen.first().id == two.id;
    };
    verifyBatch("batch");
    navigate(Filter::Discover);
    auto previewCapture = [&](const QString &name) {
        ok &= capture(name);
        auto area = qobject_cast<QScrollArea *>(layout->itemAt(1)->widget());
        if (!area) { ok = false; return; }
        ok &= area->horizontalScrollBar()->maximum() == 0;
        area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
        ok &= capture(name + "-info");
        area->verticalScrollBar()->setValue(0);
    };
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
        ok &= hint.contains(app.origin) && hint.contains(app.arch) && hint.contains("stable");
        app.scope = "system";
        catalog.apps.append(app);
        render();
        previewCapture("source-picker");
        auto picker = scrollArea->findChild<QComboBox *>("sourcePicker");
        ok &= picker && picker->count() == 2;
        if (picker) {
            picker->activated(1);
            ok &= selected && selected->key() == app.key();
        }
        clearSelection();
        past.clear();
        catalog.apps.removeLast();
        catalog.apps.removeLast();
    }
    auto verifyActions = [&](const QString &name) {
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
        ok &= details.access.contains("Network");
        details.effectiveAccess = "Network";
        if (darkPreview) details.permissionChanges = "Added access to your home folder.";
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
        auto actions = area ? area->widget()->findChild<QHBoxLayout *>("appActions") : nullptr;
        if (area) {
            const auto bars = area->findChildren<QProgressBar *>();
            ok &= bars.size() == 5 && bars.first()->value() == 65 &&
                !bars.last()->accessibleName().isEmpty();
            QStringList texts;
            for (auto l : area->findChildren<QLabel *>()) texts << l->text();
            ok &= texts.contains("Add-ons") && texts.contains("Ratings and reviews");
            if (darkPreview) ok &= texts.contains("Permission changes in this update");
            if (!bars.isEmpty()) {
                area->ensureWidgetVisible(bars.first(),0,200);
                ok &= capture(name + "-ratings");
                area->verticalScrollBar()->setValue(0);
            }
        }
        catalog.apps.removeLast();
        ratings = originalRatings;
        if (!actions || actions->count() != (darkPreview ? 4 : 5)) { ok = false; return; }
        int right = -1, center = -1;
        QStringList labels{"Open","Clear Cache","Remove…"};
        if (!darkPreview) labels.insert(1,"Check for Updates");
        ok &= area->widget()->findChildren<QPushButton *>("action").size() == 1;
        for (int i = 0; i < labels.size(); ++i) {
            auto b = qobject_cast<QPushButton *>(actions->itemAt(i)->widget());
            if (!b) { ok = false; continue; }
            ok &= b->isEnabled() && b->text() == labels[i] && b->geometry().left() > right;
            if (i) ok &= qAbs(center - b->geometry().center().y()) <= 1;
            center = b->geometry().center().y();
            right = b->geometry().right();
        }
        ok &= right < area->viewport()->width();
        QTimer::singleShot(45,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            auto clear = dialog->findChild<QPushButton *>("remove");
            ok &= cancel && cancel->isDefault() && !cancel->hasFocus() && clear && clear->text() == "Clear Cache";
            QStringList visible;
            for (auto value : dialog->findChildren<QWidget *>("detailValue"))
                if (value->isVisible()) visible << value->accessibleName();
            ok &= visible == QStringList({base + "/cache",base + "/tmp"});
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + "-cache.png");
            QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
            QApplication::sendEvent(dialog,&enter);
            if (dialog->isVisible()) { ok = false; dialog->reject(); }
        });
        ok &= !cacheDialog(this,app,{base + "/cache",base + "/tmp"});
        clearSelection();
        paths.clear();
        activateWindow();
        render();
    };
    auto verifyDebian = [&](const QString &name, Store::Deb deb) {
        clearSelection();
        selected = deb.app;
        reviewed = deb;
        details = deb.preview;
        inspecting = false;
        render();
        previewCapture(name);
        if (!details.canInstall()) {
            ok &= !installDialog(this,deb.app,details);
            clearSelection();
            render();
            return;
        }
        QTimer::singleShot(45,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            ok &= dialog->findChild<QPushButton *>("technicalDetails") != nullptr;
            QStringList labels;
            for (auto item : dialog->findChildren<QLabel *>())
                if (item->isVisible()) labels << item->text();
            ok &= !labels.contains(details.summary) && !labels.contains("Architecture") && !labels.contains("File size");
            if (!details.plan.downloadTotal.isEmpty()) ok &= labels.contains(details.plan.downloadTotal);
            if (!deb.digest.isEmpty()) ok &= labels.join(" ").contains("administrator");
            const auto updates = details.plan.upgrades.size();
            const auto extras = details.plan.additional.size();
            if (updates) ok &= labels.contains(updates > 3 ? QString::number(updates) + " packages to update" : "Updates");
            if (extras) ok &= labels.contains(extras > 3 ? QString::number(extras) + " additional packages" : "Also installs");
            for (auto field : dialog->findChildren<QWidget *>("detailValue"))
                ok &= field->height() >= field->heightForWidth(field->width());
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + "-install.png");
            dialog->reject();
        });
        ok &= !installDialog(this,deb.app,details);
        clearSelection();
        activateWindow();
        render();
    };
    verifyActions("actions");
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
            ok &= previews.waitForDone(25000);
            QApplication::processEvents();
            ok &= !inspecting && details.plan.checked;
            apt.app = entry;
            apt.preview = details;
            break;
        }
    }
    verifyDebian("apt-review",apt);
    auto verifyBrew = [&](const QString &name) {
        App formula;
        formula.name = formula.id = darkPreview ? "openssl@3" : "jq";
        formula.source = Source::Brew;
        clearSelection();
        selected = formula;
        inspecting = false;
        if (qEnvironmentVariableIsSet("STORE_TEST_BREW")) {
            showApp(formula,{},false);
            ok &= previews.waitForDone(24000);
            QApplication::processEvents();
            ok &= !inspecting && !details.summary.isEmpty() && !details.brew.cellar.isEmpty()
                && details.plan.checked && !details.brew.bottle.isEmpty();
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
        QTimer::singleShot(40,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            ok &= cancel && cancel->isDefault();
            ok &= dialog->findChild<QPushButton *>("technicalDetails") != nullptr;
            ok &= dialog->findChild<QPushButton *>("technicalDetails")->isVisible();
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + "-install.png");
            dialog->reject();
        });
        ok &= !installDialog(this,formula,details);
        auto standalone = details;
        standalone.plan = {};
        standalone.plan.checked = true;
        QTimer::singleShot(45,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto scroll = dialog->findChild<QScrollArea *>();
            auto confirm = dialog->findChild<QPushButton *>("action");
            ok &= scroll && scroll->isVisible() && confirm && dialog->rect().contains(confirm->geometry());
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + "-standalone.png");
            QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
            QApplication::sendEvent(dialog,&enter);
            if (dialog->isVisible()) { ok = false; dialog->reject(); }
        });
        ok &= !installDialog(this,formula,standalone);
        busy("Installing " + formula.name,true,&formula);
        updateProgress({"Installing dependencies…"});
        ok &= changeButton && !changeButton->isEnabled() && changeButton->text() == "Installing…";
        updateTheme();
        ok &= changeButton && !changeButton->isEnabled() && stage->text().contains("Installing dependencies");
        ok &= capture(name + "-activity");
        busy({});
        ok &= changeButton && changeButton->isEnabled() && changeButton->text() == "Install";
        notice("Install failed.","Test error");
        ok &= !showDetails->isHidden() && !dismiss->isHidden() && progress->isHidden();
        dismiss->click();
        ok &= footer->isHidden();
        clearSelection();
        activateWindow();
        render();
    };
    verifyBrew("brew-preview");
    if (!requests.isEmpty() && !requests.first().first.isEmpty()) {
        auto deb = Store::inspectDeb(requests.first().first);
        ok &= deb.error.isEmpty();
        if (qEnvironmentVariableIsSet("STORE_TEST_APT")) {
            deb.preview.plan = Store::debianPlan(deb.app);
            ok &= deb.preview.plan.checked || !deb.preview.plan.blocked.isEmpty();
        }
        verifyDebian("local-review",deb);
        showApp(deb.app,deb);
        previewCapture("preview-local");
        back();
        forward();
        ok &= selected && reviewed.staging == deb.staging && reviewed.digest == deb.digest;
    }
    if (qEnvironmentVariableIsSet("STORE_TEST_LIVE")) {
        for (const auto &id : {"kate","org.kde.kate"}) {
            for (const auto &app : std::as_const(catalog.apps)) {
                if (app.installed || app.id != id || (app.source == Source::Flatpak && !app.ref.endsWith("/stable"))) continue;
                showApp(app);
                ok &= previews.waitForDone(16000);
                QApplication::processEvents();
                ok &= previews.waitForDone(7000);
                QApplication::processEvents();
                ok &= !inspecting && !details.downloadSize.isEmpty() && !details.about.isEmpty();
                if (app.source == Source::Flatpak)
                    ok &= !screenshot.isNull() && !details.permissions.isEmpty() && !details.release.isEmpty();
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
        ok &= previews.waitForDone(10000);
        QApplication::processEvents();
        ok &= selected && selected->id == sample.id && details.version == "1.2.3";
        previewCapture("preview-offline");
        const auto overview = scrollArea->findChild<QHBoxLayout *>("productOverview");
        ok &= overview && overview->count() == 1 && overview->geometry().height() < 130;
        const auto facts = scrollArea->findChild<QVBoxLayout *>("productFacts");
        ok &= overview && facts && overview->geometry().top() <
              facts->parentWidget()->mapTo(overview->parentWidget(),QPoint()).y();
    }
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
    ok &= capture("dark");
    verifyAbout("about-dark");
    verifySources("sources-dark");
    verifyBatch("batch-dark");
    verifyDialog("confirmation-dark");
    verifyInstall("install-dark");
    verifyRemoval("remove-dark",true,RemovalChoice::RemoveAndTrash);
    verifySidebar();
    resize(minimumSize());
    ok &= capture("narrow");
    verifySetup("-dark");
    navigate(Filter::Updates);
    ok &= capture("updates-dark");
    verifyUpdates();
    navigate(Filter::Installed);
    ok &= capture("installed-dark");
    verifyListReturn("installed-back-dark");
    if (model && model->rowCount()) {
        auto a = model->app(0);
        for (const auto &app : std::as_const(catalog.apps))
            if (app.installed && app.source == Source::Flatpak) { a = app; break; }
        showApp(a);
        ok &= pool.waitForDone(10000);
        QApplication::processEvents();
        ok &= !inspecting && selected && selected->key() == a.key();
        resize(1080,800);
        ok &= capture("detail");
    }
    {
        // Exercise the production dispatcher and Activity window without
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
        simulateJob = [player](const Job &job) {
            return job.app.id == player.id ? Result{false,"The source is offline."} : Result{true,{}};
        };
        auto finish = [&] {
            for (int attempts = 0; queue.current && attempts < 8; ++attempts) {
                ok &= pool.waitForDone(5000);
                QApplication::processEvents();
            }
            ok &= !queue.current && queue.pending.isEmpty() && !loading;
        };
        enqueue({Job{editor,Action::Update},Job{player,Action::Update},Job{editor,Action::Update}});
        finish();
        ok &= failures.size() == 1 && log.records.size() == 2 && statusMessage.startsWith("1 completed, 1 failed");
        QTimer::singleShot(80,this,[&] {
            auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!modal) { ok = false; return; }
            if (!saveDir.isEmpty()) ok &= modal->grab().save(saveDir + "/activity-dark.png");
            int playerRows = 0;
            for (auto caption : modal->findChildren<QLabel *>())
                if (caption->text().startsWith(player.name)) ++playerRows;
            ok &= playerRows == 1 && modal->findChild<QComboBox *>();
            auto retry = modal->findChild<QPushButton *>("retry");
            if (retry) retry->click();
            else { ok = false; modal->reject(); }
        });
        activityDialog();
        ok &= selected && selected->key() == player.key();
        simulateJob = [](const Job &) { return Result{true,{}}; };
        enqueue({Job{player,Action::Update}});
        finish();
        ok &= failures.isEmpty() && log.records.size() == 3 && completedUpdates.contains(player.updateId());
        simulateJob = {};
    }
    if (integrated) {
        auto close = centralWidget()->findChild<QAbstractButton *>("captionClose");
        if (close) close->click();
        ok &= !isVisible();
    }
    QCoreApplication::exit(ok ? 0 : 1);
}
