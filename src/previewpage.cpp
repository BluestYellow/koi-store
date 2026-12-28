#include "i18n.h"
#include "window.h"
#include "widgets.h"
#include "controls.h"
#include <QBuffer>
#include <QDesktopServices>
#include <QDialog>
#include <QImageReader>
#include <QPixmapCache>
#include <QScreen>

using namespace Widgets;
using Store::Source;

namespace {
void addWebsite(QHBoxLayout *links, const QUrl &site) {
    if (site.isEmpty()) return;
    auto website = button(Koi::tr("Website  ↗"),"text");
    website->setToolTip(site.toDisplayString());
    QObject::connect(website,&QPushButton::clicked,website,[site] { QDesktopServices::openUrl(site); });
    links->addWidget(website);
}

void excerpt(QVBoxLayout *body, const QString &title, const QString &text, int limit, const QUrl &site = {}) {
    if (!text.isEmpty()) body->addWidget(label(title,17,QFont::DemiBold));
    auto part = text.section('\n',0,1).trimmed();
    if (part.size() > limit) {
        const auto sentence = part.lastIndexOf(". ",limit);
        const auto end = part.lastIndexOf(' ',limit);
        if (sentence > limit * 2/3) part.truncate(sentence + 1);
        else part = part.left(end > limit/2 ? end : limit) + "…";
    }
    if (!part.isEmpty()) body->addWidget(paragraph(part,false));
    if (part == text && site.isEmpty()) return;
    auto links = row(body,8);
    if (part != text) {
        auto more = button(Koi::tr("Read More"),"text");
        QObject::connect(more,&QPushButton::clicked,more,[more,title,text] { messageDialog(more,title,text); });
        links->addWidget(more);
    }
    addWebsite(links,site);
    links->addStretch();
}

QImage downloadImage(const QUrl &url) {
    QBuffer buffer;
    buffer.setData(Store::fetchCatalogData(url));
    if (!buffer.open(QIODevice::ReadOnly)) return {};
    const auto header = buffer.peek(12);
    QByteArray format;
    if (header.startsWith("\x89PNG\r\n\x1a\n")) format = "png";
    else if (header.startsWith("\xff\xd8\xff")) format = "jpeg";
    else if (header.startsWith("RIFF") && header.mid(8) == "WEBP") format = "webp";
    else return {};
    QImageReader reader(&buffer,format);
    reader.setAutoDetectImageFormat(false);
    const auto size = reader.size();
    if (size.isEmpty() || size.width() > 4096 || size.height() > 4096 ||
        size.width() * size.height() > 8000000) return {};
    if (size.width() > 1440 || size.height() > 1080)
        reader.setScaledSize(size.scaled(1440,1080,Qt::KeepAspectRatio));
    return reader.read();
}
}

void Window::loadImage() {
    if (details.images.isEmpty() || !imageButton || (smoke && !qEnvironmentVariableIsSet("STORE_TEST_LIVE"))) return;
    auto url = details.images.at(imageIndex);
    auto ready = [this,serial=generation,url](const QPixmap &pixmap) {
        if (generation != serial || !imageButton || details.images.value(imageIndex) != url) return;
        if (pixmap.isNull()) {
            details.images.removeAt(imageIndex);
            imageIndex = 0;
            if (!details.images.isEmpty()) loadImage();
            else imageButton->parentWidget()->hide();
            return;
        }
        screenshot = pixmap;
        Controls::setPicture(imageButton,screenshot);
        imageButton->parentWidget()->show();
    };
    QPixmap cached;
    if (QPixmapCache::find(url.toString(), &cached)) { ready(cached); return; }
    async([url] { return downloadImage(url); }, [ready,url](QImage image) {
        auto picture = QPixmap::fromImage(std::move(image));
        if (!picture.isNull()) QPixmapCache::insert(url.toString(),picture);
        ready(picture);
    }, &previews);
}

void Window::previewContent(QVBoxLayout *body, const App &app, const Store::PackageReview &review) {
    const auto &p = details;
    if (inspecting) {
        body->addWidget(paragraph(app.installed ? Koi::tr("Reading package details…") : Koi::tr("Checking installation requirements…")));
        return;
    }
    if (!p.warning.isEmpty()) body->addWidget(paragraph(p.warning,false));
    if (!p.plan.blocked.isEmpty()) body->addWidget(paragraph(p.plan.blocked,false));
    const bool hasCopy = !p.about.trimmed().isEmpty() || !p.homepage.isEmpty();
    if (hasCopy || !p.images.isEmpty()) {
        auto about = row(body,24);
        about->setObjectName("productOverview");
        if (hasCopy) {
            auto copy = new QVBoxLayout;
            copy->setSpacing(9);
            copy->setAlignment(Qt::AlignTop);
            about->addLayout(copy,3);
            excerpt(copy,app.source == Source::Brew ? Koi::tr("Installation notes") : Koi::tr("About"),
                    p.about.trimmed(),360,p.homepage);
        }
        if (!p.images.isEmpty()) {
            auto gallery = new QWidget;
            auto stack = new QVBoxLayout(gallery);
            stack->setContentsMargins(0,0,0,0);
            stack->setSpacing(2);
            auto picture = Controls::picture(screenshot);
            imageButton = picture;
            connect(picture,&QPushButton::clicked,this,[this,name=app.name] {
                QDialog dialog(this);
                auto content = dialogBody(dialog,name);
                auto view = new QLabel;
                const auto available = screen()->availableGeometry().size() * 0.85;
                view->setFixedSize(screenshot.size().scaled(screenshot.size().boundedTo(available),Qt::KeepAspectRatio));
                Controls::setPicture(view,screenshot);
                content->addWidget(view);
                dialog.exec();
            });
            stack->addWidget(picture);
            if (p.images.size() > 1) {
                auto controls = row(stack);
                controls->addStretch();
                auto step = [this](int offset) {
                    const int count = details.images.size();
                    if (count < 2) return;
                    imageIndex = (imageIndex + offset + count) % count;
                    loadImage();
                };
                controls->addWidget(Controls::arrows(Koi::tr("Previous screenshot"),Koi::tr("Next screenshot"),true,true,
                    [step] { step(-1); },[step] { step(1); }));
                controls->addStretch();
            }
            about->addWidget(gallery,hasCopy ? 2 : 1,Qt::AlignTop);
            gallery->setVisible(!screenshot.isNull());
        }
    }
    packageSummary(body,app,p,review);
    const auto extras = catalog.addons(app);
    if (!extras.isEmpty()) {
        auto addOns = panel(body);
        addOns->addWidget(label(Koi::tr("Add-ons"),15,QFont::DemiBold));
        for (int index : extras) {
            const auto &addon = catalog.apps.at(index);
            auto line = row(addOns);
            auto title = label(addon.name,13,QFont::Medium);
            title->setWordWrap(true);
            line->addWidget(title,1);
            if (addon.installed) line->addWidget(label(Koi::tr("Installed"),12,QFont::Normal,true));
            auto view = button(Koi::tr("View"),"secondary");
            view->setAccessibleName(Koi::tr("View %1").arg(addon.name));
            line->addWidget(view);
            connect(view,&QPushButton::clicked,this,[this,key=addon.key()] {
                const auto i = catalog.find(key);
                if (i >= 0) showApp(catalog.apps.at(i));
            });
            if (!addon.summary.isEmpty()) addOns->addWidget(paragraph(addon.summary));
        }
    }
    const auto component = app.componentId();
    if (Store::validId(component)) {
        auto scores = panel(body);
        auto heading = row(scores);
        heading->addWidget(label(Koi::tr("Ratings and reviews"),15,QFont::DemiBold));
        heading->addStretch();
        auto read = button(Koi::tr("Read Reviews"),"text");
        read->setEnabled(Store::onlineExtras());
        heading->addWidget(read);
        const auto score = ratings ? Store::ratingFor(app,*ratings) : Store::Rating{};
        if (score.count > 0) {
            scores->addWidget(label(Koi::tr("★ %1 out of 5  ·  %2 ratings").arg(QLocale().toString(score.average,'f',2))
                .arg(QLocale().toString(score.count)),14,QFont::Medium));
            for (int i = 4; i >= 0; --i) {
                auto line = row(scores);
                auto stars = label(QString::number(i+1) + " ★",12);
                stars->setMinimumWidth(35);
                line->addWidget(stars);
                auto bar = Controls::progress();
                bar->setRange(0,100);
                bar->setValue(qRound(100.0*score.distribution[i]/score.count));
                bar->setAccessibleName(i == 0 ? Koi::tr("1 star") : Koi::tr("%1 stars").arg(i+1));
                bar->setAccessibleDescription(QLocale().toString(score.distribution[i]));
                line->addWidget(bar,1);
                auto votes = label(QLocale().toString(score.distribution[i]),12,QFont::Normal,true);
                votes->setMinimumWidth(55);
                votes->setAlignment(Qt::AlignRight);
                line->addWidget(votes);
            }
        } else scores->addWidget(paragraph(Koi::tr("No rating data available.")));
        scores->addWidget(paragraph(Store::onlineExtras()
            ? Koi::tr("Reading reviews sends this app’s ID to GNOME’s Open Desktop Ratings Service.")
            : Koi::tr("Online content is disabled in Software Sources.")));
        connect(read,&QPushButton::clicked,this,[this,component,serial=generation,guard=QPointer(read)] {
            if (smoke || !guard) return;
            guard->setEnabled(false);
            async([component] { return Store::fetchReviews(component); },[this,guard,serial](QString text) {
                if (guard) guard->setEnabled(true);
                if (serial == generation) messageDialog(this,Koi::tr("Community Reviews"),text);
            },&previews);
        });
    }
    if (!p.notes.isEmpty()) {
        body->addWidget(rule());
        excerpt(body,Koi::tr("What’s New in %1").arg(p.release),p.notes,280);
    }
    body->addWidget(rule());
    body->addWidget(label(Koi::tr("Package information"),17,QFont::DemiBold));
    body->addWidget(technicalDetails(review,p));
}
