#include "window.h"
#include "widgets.h"
#include "i18n.h"
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QUrl>
#include <QSysInfo>

void Window::aboutDialog() {
    using namespace Widgets;
    const auto name = QApplication::applicationDisplayName();
    const auto version = Koi::tr("Version %1").arg(QApplication::applicationVersion());

    QDialog dialog(this);
    auto body = dialogBody(dialog,Koi::tr("About %1").arg(name));
    dialog.setFixedWidth(dialogWidth(*this,356));
    auto identity = new QVBoxLayout;
    identity->setSpacing(4);
    body->addLayout(identity);
    auto icon = new QLabel;
    icon->setPixmap(windowIcon().pixmap(QSize(80,80),devicePixelRatioF()));
    identity->addWidget(icon,0,Qt::AlignHCenter);
    identity->addWidget(label(name,21,QFont::DemiBold),0,Qt::AlignHCenter);
    auto release = label(version,13,QFont::Normal,true);
    release->setAlignment(Qt::AlignCenter);
    identity->addWidget(release);
    auto description = label(Koi::tr("Find, install, and update apps on Cutefish."),13);
    description->setAlignment(Qt::AlignCenter);
    description->setWordWrap(true);
    body->addWidget(description);

    auto facts = panel(body);
    QStringList details{name + " " + QApplication::applicationVersion()};
    auto addFact = [&](const QString &title, const QString &value) {
        auto line = row(facts);
        line->addWidget(label(title,12,QFont::Normal,true));
        auto text = label(value,12);
        text->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        text->setWordWrap(true);
        line->addWidget(text,1);
        details.append(title + " - " + value);
    };
    addFact(Koi::tr("Developer"),"bluex");
    addFact(Koi::tr("Built with"),QStringLiteral("C++20  ·  Qt %1").arg(QT_VERSION_STR));
#ifdef STORE_CUTEFISH_CONTROLS
    addFact(Koi::tr("Interface"),"Cutefish Toolkit");
#else
    addFact(Koi::tr("Interface"),"Qt Widgets");
#endif
    addFact(Koi::tr("Architecture"),QSysInfo::buildCpuArchitecture());
    addFact(Koi::tr("License"),"BSD-3-Clause");
    addFact(Koi::tr("Application ID"),QApplication::desktopFileName());

    const QUrl repository(QStringLiteral("https://github.com/BluestYellow/koi-store"));
    details.append(repository.toString());
    auto actions = dialogActions(body);
    auto copy = button(Koi::tr("Copy Details"),"text");
    actions->addWidget(copy,1);
    auto reset = new QTimer(copy);
    reset->setSingleShot(true);
    connect(reset,&QTimer::timeout,copy,[copy] { copy->setText(Koi::tr("Copy Details")); });
    connect(copy,&QPushButton::clicked,&dialog,[copy,reset,details] {
        QApplication::clipboard()->setText(details.join('\n'));
        copy->setText(Koi::tr("Copied"));
        reset->start(1800);
    });
    auto github = button(Koi::tr("View on GitHub"),"text");
    github->setToolTip(repository.toString());
    github->setAccessibleDescription(repository.toString());
    connect(github,&QPushButton::clicked,&dialog,[&dialog,repository] {
        if (!QDesktopServices::openUrl(repository))
            messageDialog(&dialog,Koi::tr("Could not open the repository"),repository.toString());
    });
    actions->addWidget(github,1);
    dialog.exec();
}
