#include "i18n.h"
#include "design.h"
#include <QStyle>
#include <array>
#include <cmath>
#include <QApplication>
#include <QImageReader>
#include <QPluginLoader>
#include <QLibraryInfo>
#include <QImageIOPlugin>
#include <QFile>
#include <QPixmapCache>
#include <QIcon>
#include <QFontMetrics>
#include <QStandardPaths>
#include <QDir>
#include <QFontDatabase>
#ifdef STORE_CUTEFISH_CONTROLS
#include <ui/color_provider.h>
#endif

namespace Design {
double contrast(const QColor &first, const QColor &second) {
    const auto luminance = [](QColor color) {
        auto linear = [](double c) { return c <= 0.04045 ? c/12.92 : std::pow((c+0.055)/1.055,2.4); };
        return 0.2126*linear(color.redF()) + 0.7152*linear(color.greenF()) + 0.0722*linear(color.blueF());
    };
    const auto x = luminance(first), y = luminance(second);
    return (qMax(x,y)+0.05)/(qMin(x,y)+0.05);
}

static QColor buttonFill(QColor accent) {
    while (contrast(accent,Qt::white) < 4.55) accent = accent.darker(105);
    return accent;
}

Theme appearance(bool forceDark, bool ignoreSession, const QVariantMap &properties) {
    bool dark = qApp->palette().color(QPalette::Window).lightness() < 128;
    int accent = 0;
    bool colored = true;
    double pointSize = 9;
    if (!ignoreSession) {
        if (!properties.isEmpty()) {
            dark = properties.value("isDarkMode").toBool();
            accent = properties.value("accentColor").toInt();
            const auto preference = properties.value("coloredWindowControls");
            if (preference.isValid()) colored = preference.toBool();
            const auto icons = properties.value("iconTheme").toString();
            if (!icons.isEmpty()) QIcon::setThemeName(icons);
            const double points = properties.value("systemFontPointSize").toDouble();
            if (points > 0) pointSize = points;
            auto family = properties.value("systemFont").toString();
            if (!family.isEmpty()) {
                auto f = qApp->font();
                f.setFamily(family);
                qApp->setFont(f);
            }
        }
    } else {
        dark = forceDark;
        if (QFontDatabase::families().contains("Inter")) qApp->setFont(QFont("Inter"));
    }
    if (QIcon::themeName().isEmpty() && QDir("/usr/share/icons/Cutefish").exists())
        QIcon::setThemeName("Cutefish");
    QIcon::setFallbackThemeName("hicolor");
    auto font = qApp->font();
    font.setPointSizeF(pointSize);
    qApp->setFont(font);
#ifdef STORE_CUTEFISH_CONTROLS
    namespace ui = cutefish::ui;
    auto native = dark ? ui::Theme::dark() : ui::Theme::light();
    constexpr std::array accents{ui::accent::blue,ui::accent::red,ui::accent::green,ui::accent::purple,
                                 ui::accent::pink,ui::accent::orange,ui::accent::grey};
    const auto chosen = accents.at(qBound(0,accent,int(accents.size()-1)));
    native.highlight = ui::Color::rgb(buttonFill(QColor::fromRgba(chosen.argb())).rgb());
    // Keep the desktop's secondary text color when it is readable on both surfaces.
    QColor secondary = QColor::fromRgba(native.disabledText.argb());
    for (const auto surface : {native.secondBackground,dark ? native.alternateBackground : native.background}) {
        const auto background = QColor::fromRgba(surface.argb());
        for (int i = 0; i < 24 && contrast(secondary,background) < 4.55; ++i)
            secondary = dark ? secondary.lighter(105) : secondary.darker(105);
    }
    native.disabledText = ui::Color::rgb(secondary.rgb());
    static const bool adjusted = [] {
        ui::ColorProvider::addMixer([](ui::ColorMixer &mixer,const ui::Theme &) {
            using Id = ui::ColorId;
            mixer[Id::TextFieldPlaceholder] = Id::DisabledText;
            mixer[Id::DialogButtonDestructiveBackground] = ui::ColorRecipe([](const ui::ColorProvider &colors) {
                const auto red = QColor::fromRgba(colors.get(Id::DestructiveAction).argb());
                return ui::Color::rgb(buttonFill(red).rgb());
            });
            mixer[Id::DialogButtonDestructiveText] = Id::HighlightedText;
        });
        return true;
    }();
    Q_UNUSED(adjusted);
    native.fontPointSize = pointSize;
    native.fontFamily = font.family().toStdString();
    native.iconTheme = QIcon::themeName().toStdString();
    native.coloredWindowControls = colored;
    ui::Theme::setCurrent(native);
    using Id = ui::ColorId;
    const auto color = [](Id id) { return QColor::fromRgba(ui::color(id).argb()); };
    return {color(dark ? Id::Background : Id::SecondBackground),color(dark ? Id::SecondBackground : Id::Background),
            color(dark ? Id::AlternateBackground : Id::Background),color(Id::Text),color(Id::DisabledText),
            color(Id::Separator),color(Id::Highlight),color(Id::ItemPressed),color(Id::DialogButtonDestructiveBackground),dark,colored};
#else
    const QStringList colors = dark ? QStringList{"#79baff","#ff848c","#51d798","#c0a2ff","#ff96c5","#ffb368","#c0c4ce"}
                                    : QStringList{"#0866cf","#c42b40","#04734e","#7544d3","#bc2873","#ae4d05","#505869"};
    QColor primary = buttonFill(QColor(colors.value(accent, colors.first())));
    const auto tint = dark ? QColor(255,255,255,13) : QColor(50,50,56,26);
    if (dark) return {"#1c1c1f","#232429","#292a30","#f7f7fa","#b4b6c0","#393a43",primary,tint,"#ff8888",true,colored};
    return {"#ffffff","#ececf1","#f5f6f9","#181a22","#575965","#e5e7ed",primary,tint,"#bd2938",false,colored};
#endif
}

QFont font(int size, int weight) {
    QFont f = QApplication::font();
    f.setPixelSize(qRound(size*f.pointSizeF()/9.0));
    f.setWeight(QFont::Weight(weight));
    return f;
}

QString style(const Theme &t) {
    const auto location = QString(R"(
        QTextBrowser#detailValue { background: transparent; color: %1; border: 1px solid transparent; }
        QTextBrowser#detailValue:focus { border-color: %1; border-radius: 3px; }
    )").arg(t.dark ? "#8ac1ff" : "#075eb8");
#ifdef STORE_CUTEFISH_CONTROLS
    return QString(R"(
        QWidget#root, QWidget#page, QWidget#sheet, QScrollArea, QListView { background: %1; color: %2; border: 0; }
        QWidget#rail { background: %3; border: 0; }
        QDialog#storeDialog, QDialog#storeDialog QScrollArea, QDialog#storeDialog QWidget#sheet {
            background: %7; color: %2;
        }
        QLabel, QPlainTextEdit, QLineEdit { background: transparent; border: 0; padding: 0; color: %2; selection-background-color: %6; selection-color: white; }
        QLabel#muted { color: %5; }
        QLineEdit { placeholder-text-color: %5; }
        QFrame#rule { color: %4; background: transparent; border: 0; }
        QScrollBar:vertical { width: 8px; background: transparent; }
        QPushButton { border: 0; padding: 0; background: transparent; }
    )").arg(t.background.name(),t.ink.name(),t.rail.name(),t.line.name(QColor::HexArgb),
            t.muted.name(),t.accent.name(),QColor::fromRgba(cutefish::ui::color(cutefish::ui::ColorId::AlertBackground).argb()).name()) + location;
#else
    auto hover = t.tint;
    hover.setAlpha(hover.alpha()/2);
    const auto thumb = t.muted.name(), drag = t.ink.name();
    const auto field = QString("background: %1; border-radius: 17px; padding: 5px;").arg(t.background.name());
    return QString(R"(
        QWidget#root, QWidget#page, QWidget#sheet, QScrollArea, QListView { background: %1; color: %2; border: 0; }
        QDialog#storeDialog { background: %1; color: %2; }
        QCheckBox#withoutFuse, QCheckBox#imageSourceChoice, QCheckBox#updateChoice {
            color: %2; background: transparent;
        }
        QCheckBox#withoutFuse:disabled, QCheckBox#imageSourceChoice:disabled, QCheckBox#updateChoice:disabled {
            color: %5;
        }
        QPlainTextEdit { background: transparent; border: none; color: %2; }
        QTextEdit#detailValue { background: transparent; color: %2; border: 1px solid transparent; }
        QTextEdit#detailValue:focus { border-color: %6; }
        QWidget#rail { background: %3; border-right: 1px solid %4; }
        QLabel { color: %2; background: transparent; }
        QLabel#muted { color: %5; }
        QLineEdit { placeholder-text-color: %5; }
        QFrame#rule { background: %4; border: 0; }
        QLineEdit { color: %2; %13 selection-background-color: %6; selection-color: white; }
        QPushButton { border: 1px solid transparent; padding: 4px 10px; border-radius: 10px; color: %2; background: %8; }
        QPushButton:hover { background: %10; }
        QPushButton:pressed { background: %7; }
        QPushButton:focus { border-color: %6; outline: none; }
        QPushButton:disabled { color: %5; }
        QPushButton#refreshCatalog, QPushButton#checkUpdates, QPushButton#updatePreferences {
            padding: 0; border-radius: 15px; }
        QPushButton#checkUpdates { border-top-right-radius: 0; border-bottom-right-radius: 0; border-right-color: %4; }
        QPushButton#updatePreferences { border-top-left-radius: 0; border-bottom-left-radius: 0; }
        QPushButton#nav { padding: 4px; text-align: left; background: transparent; }
        QPushButton#nav:hover { background: %10; }
        QPushButton#nav:checked, QPushButton#nav:pressed { background: %7; }
        QPushButton#action, QPushButton#tab:checked { background: %6; color: white; }
        QPushButton#text { background: transparent; color: %2; padding: 4px 7px; }
        QPushButton#text:disabled { color: %5; }
        QPushButton#remove { color: %9; }
        QFrame#panel { background: %8; border-radius: 12px; }
        QScrollBar:vertical { background: transparent; width: 8px; margin: 1px; }
        QScrollBar::handle:vertical { background: %11; min-height: 32px; border-radius: 3px; }
        QScrollBar::handle:vertical:pressed { background: %12; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
        QProgressBar { border: 0; background: %7; }
        QProgressBar::chunk { background: %6; }
    )").arg(t.background.name(), t.ink.name(), t.rail.name(), t.line.name(QColor::HexArgb), t.muted.name(),
            t.accent.name(), t.tint.name(QColor::HexArgb), t.panel.name(), t.danger.name(),
            hover.name(QColor::HexArgb),thumb,drag,field) + location;
#endif
}

static QImage readDesktopIcon(const QString &path, int pixels) {
    // Cutefish ships an SVG reader backed by librsvg. It supports the masks
    // and shadows used by the desktop theme, including embedded image layers.
    static QPluginLoader loader(QLibraryInfo::path(QLibraryInfo::PluginsPath)
                                + "/imageformats/libqsvg-rsvg.so");
    static auto plugin = qobject_cast<QImageIOPlugin *>(loader.instance());
    QFile source(path);
    const QSize size(pixels,pixels);
    if (plugin && path.endsWith(".svg",Qt::CaseInsensitive) && source.open(QIODevice::ReadOnly)) {
        std::unique_ptr<QImageIOHandler> reader(plugin->create(&source,"svg"));
        if (reader) {
            QImage image;
            reader->setOption(QImageIOHandler::ScaledSize,size);
            if (reader->read(&image))
                return image.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
    }
    QImageReader reader(path);
    reader.setScaledSize(size);
    return reader.read();
}

Listings &listings() {
    static Listings cache;
    return cache;
}

void Listings::requestIcon(const QString &name, const QString &key, bool cutefish) {
    if (pending.contains(key) || pending.size() >= 48) return;
    pending.insert(key);
    iconWorkers.start([this,name,key,cutefish] {
        QString path;
        if (name.startsWith('/')) path = name;
        else if (Store::validId(name)) {
            QStringList patterns{"icons/hicolor/scalable/apps/%1.svg"};
            for (int size : {192,256,512,1024,128,96,64,48,32,24,16})
                patterns << QString("icons/hicolor/%1x%1/apps/%2.png").arg(size);
            patterns << "pixmaps/%1.png" << "pixmaps/%1.svg" << "pixmaps/%1.xpm";
            if (cutefish) patterns.prepend("icons/Cutefish/apps/scalable/%1.svg");
            for (const auto &pattern : patterns) {
                path = QStandardPaths::locate(QStandardPaths::GenericDataLocation,pattern.arg(name));
                if (!path.isEmpty()) break;
            }
        }
        auto image = path.isEmpty() ? QImage{} : readDesktopIcon(path,192);
        QMetaObject::invokeMethod(this,[this,key,name,image=std::move(image)] {
            pending.remove(key);
            icons.insert(key,new QImage(image));
            Q_EMIT iconReady(name);
        },Qt::QueuedConnection);
    });
}

void Listings::insert(const QString &id, Store::FlathubListing data) {
    entries.insert(id,new Store::FlathubListing(std::move(data)));
    Q_EMIT changed(id);
}

QString summary(const Store::App &app) {
    if (app.lastKnownOnly) return Koi::tr("Last known update. Check this source again before installing.");
    if (app.installed && !app.next.isEmpty()) {
        const auto installed = app.version.isEmpty() ? Koi::tr("Unknown") : app.version;
        return Koi::tr("%1 → %2  ·  %3").arg(installed,app.next,Store::updateSize({app}));
    }
    if (const auto info = listings().get(app); info && !info->summary.isEmpty()) return info->summary;
    return app.summary;
}

QPixmap artwork(const Store::App &app, int size, qreal dpr) {
    if (const auto info = listings().get(app); info && !info->icon.isNull()) {
        const int pixels = qRound(size * dpr);
        auto icon = QPixmap::fromImage(info->icon.scaled(pixels,pixels,Qt::KeepAspectRatio,Qt::SmoothTransformation));
        icon.setDevicePixelRatio(dpr);
        return icon;
    }
    const auto suffix = "|" + QString::number(size) + "/" + QString::number(dpr);
    const auto cacheKey = "icon:" + QIcon::themeName() + "|" + QString::number(int(app.source)) + "|" + app.icon + suffix;
    QPixmap image;
    if (QPixmapCache::find(cacheKey, &image)) return image;
    bool waiting = false;
    if (!app.icon.isEmpty()) {
        const auto key = QIcon::themeName() + "|" + app.icon;
        auto &cache = listings();
        if (auto local = cache.icons.object(key)) {
            if (!local->isNull()) {
                const int pixels = qRound(size*dpr);
                image = QPixmap::fromImage(local->scaled(pixels,pixels,Qt::KeepAspectRatio,Qt::SmoothTransformation));
                image.setDevicePixelRatio(dpr);
            }
        } else {
            waiting = true;
            cache.requestIcon(app.icon,key,QIcon::themeName() == "Cutefish");
        }
        if (image.isNull() && !app.icon.startsWith('/'))
            image = QIcon::fromTheme(app.icon).pixmap(QSize(size,size),dpr);
    }
    if (image.isNull()) {
        using Store::Source;
        const QString type = app.source == Source::File || app.source == Source::Apt ? "application-vnd.debian.binary-package" :
            app.source == Source::Flatpak ? "application-vnd.flatpak" :
            app.source == Source::Desktop ? "application-x-executable" : "package-x-generic";
        const auto key = "mime:" + type + suffix;
        if (!QPixmapCache::find(key,&image)) {
            if (image.isNull()) image = QIcon::fromTheme(type,qApp->style()->standardIcon(QStyle::SP_FileIcon))
                                             .pixmap(QSize(size,size),dpr);
            QPixmapCache::insert(key,image);
        }
    }
    if (!waiting) QPixmapCache::insert(cacheKey,image);
    return image;
}

void Model::reset(const Store::Catalog *source, QList<int> indices) {
    beginResetModel();
    catalog = source;
    rows = std::move(indices);
    endResetModel();
}

QVariant Model::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= rows.size()) return {};
    const auto &a = app(index.row());
    if (role == Qt::SizeHintRole) return QSize(200,rowHeight());
#ifndef STORE_CUTEFISH_CONTROLS
    if (role == Qt::DecorationRole) return artwork(a,36);
    if (role == Qt::DisplayRole && a.source == Store::Source::Brew)
        return a.name + "  ·  " + a.provider() + "  ·  " + (a.installed ? Koi::tr("Installed") + " " + a.version : Koi::tr("Available")) +
               (a.next.isEmpty() ? QString() : " → " + a.next) + "\n" + summary(a);
    if (role == Qt::DisplayRole)
        return a.name + "  ·  " + a.provider() + "  ·  " + (a.installed ? Koi::tr("Installed") : a.toolkitEstimate()) + "\n" + summary(a);
#endif
    if (role == Qt::DisplayRole || role == Qt::AccessibleTextRole)
        return a.name + ", " + a.provider() + (a.installed ? Koi::tr(", installed") : QString());
    if (role == Qt::AccessibleDescriptionRole) {
        QStringList info{summary(a),a.version,a.toolkitEstimate()};
        if (!a.next.isEmpty()) info << a.updateCategory() << Koi::tr("Update available to %1").arg(a.next);
        if (a.source == Store::Source::Flatpak)
            info << a.origin << (a.scope == "user" ? Koi::tr("Current user") : Koi::tr("All users"))
                 << a.ref.section('/',2) << a.arch;
        info.removeAll(QString());
        return info.join(". ");
    }
    if (role == Qt::ToolTipRole && !a.next.isEmpty())
        return a.name + " • " + a.provider() + " • " + a.updateCategory() + "\n" + summary(a);
    if (role == Qt::ToolTipRole) return a.name + " • " + a.id + " • " + a.provider() +
        (a.toolkitEstimate().isEmpty() ? QString() : "\n" + a.toolkitEstimate() + Koi::tr(" (estimated from runtime or dependencies)"));
    return {};
}

int rowHeight() {
    const int line = QFontMetrics(font(12)).height();
    return qMax(56,2*line+20);
}
}
