#include "i18n.h"
#include "controls.h"
#include "surface.h"
#include "design.h"
#include <QButtonGroup>
#include <QFile>
#include <QMouseEvent>
#include <QScrollBar>
#include <QPainter>
#include <QProgressBar>
#include <QStyle>
#include <QTimer>

#ifdef STORE_CUTEFISH_CONTROLS
#include <ui/button.h>
#include <ui/check_box.h>
#include <ui/dialog_window.h>
#include <ui/embedded_window.h>
#include <ui/header_button.h>
#include <ui/header_button_group.h>
#include <ui/icon.h>
#include <ui/label.h>
#include <ui/color_provider.h>
#include <QScreen>
#include <ui/navigation_buttons.h>
#include <ui/progress_bar.h>
#include <ui/search_field.h>
#include <ui/text_field.h>
#include <ui/scroll_bar.h>
#include <ui/segmented_control.h>
#include <ui/theme.h>
#include <ui/window_controls.h>

namespace {
namespace ui = cutefish::ui;

// A transparent Qt hit target for each segment, including disabled arrows.
class Segment final : public QPushButton {
public:
    explicit Segment(const QString &text = {}) : QPushButton(text) {
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    }
    QSize sizeHint() const override { return {0,0}; }
    void paintEvent(QPaintEvent *) override {
        if (!hasFocus()) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor::fromRgba(ui::color(ui::ColorId::ButtonFocusRing).argb()),2));
        p.drawRoundedRect(rect().adjusted(1,1,-1,-1),height()/2,height()/2);
    }
};
}
#endif

namespace Controls {
QCheckBox *checkBox(const QString &title) {
    auto host = new QCheckBox(title);
#ifdef STORE_CUTEFISH_CONTROLS
    auto view = std::make_unique<ui::CheckBox>(title.toStdString());
    view->setPadding({2,4,2,4});
    auto check = view.get();
    auto surface = new Surface(host,std::move(view),2);
    surface->bind(host,check);
    surface->prepare = [host,check] { check->setChecked(host->isChecked()); };
#endif
    return host;
}

bool alert(QDialog &dialog, QVBoxLayout *body, const QString &title, const QString &message, const QString &action, bool destructive) {
#ifdef STORE_CUTEFISH_CONTROLS
    // Keep long manifests, paths and checksums in a scrollable review.
    if (message.size() > 600 || title.size() > 80) return false;
    const int lineWidth = ui::AlertView::kWidth - 44;
    const auto metrics = QFontMetrics(Design::font(13,QFont::DemiBold));
    for (const auto &word : (title + " " + message).simplified().split(' '))
        if (metrics.horizontalAdvance(word) > lineWidth) return false;
    auto control = std::make_unique<ui::AlertView>();
    auto alert = control.get();
    alert->title()->setText(title.toStdString());
    alert->title()->setWrap(true);
    alert->setText(message.toStdString());
    alert->cancel()->setText(Koi::tr("Cancel").toStdString());
    alert->confirm()->setText(action.toStdString());
    alert->confirm()->setDestructive(destructive);
    const auto width = ui::AlertView::kWidth;
    const auto height = qCeil(alert->heightForWidth(width));
    if (height + 64 > dialog.screen()->availableGeometry().height()) return false;
    auto host = new QWidget;
    host->setAccessibleName(title);
    host->setAccessibleDescription(message);
    host->setFixedSize(width,height);
    body->setContentsMargins(0,0,0,0);
    dialog.setFixedWidth(width);
    body->addWidget(host);
    auto surface = new Surface(host,std::move(control),0,false);
    auto cancel = new Segment(Koi::tr("Cancel"));
    auto accept = new Segment(action);
    for (auto b : {cancel,accept}) {
        b->setParent(host);
        b->setAutoDefault(false);
        surface->bind(b,b == cancel ? alert->cancel() : alert->confirm());
    }
    cancel->setObjectName("cancel");
    cancel->setDefault(true);
    cancel->setFocus();
    QObject::connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    QObject::connect(accept,&QPushButton::clicked,&dialog,&QDialog::accept);
    surface->prepare = [cancel,accept,alert] {
        for (auto b : {cancel,accept}) {
            auto target = b == cancel ? alert->cancel() : alert->confirm();
            const auto &r = target->geometry();
            b->setGeometry(qRound(r.x),qRound(r.y),qRound(r.width),qRound(r.height));
        }
    };
    // Keyboard focus and accessibility can arrive before the first paint.
    surface->layoutControl();
    return true;
#else
    Q_UNUSED(dialog); Q_UNUSED(body); Q_UNUSED(title); Q_UNUSED(message); Q_UNUSED(action); Q_UNUSED(destructive);
    return false;
#endif
}

QWidget *arrows(const QString &previous, const QString &next, bool canBack, bool canForward,
                std::function<void()> back, std::function<void()> forward) {
    auto group = new QWidget;
    auto row = new QHBoxLayout(group);
    row->setSpacing(0);
#ifdef STORE_CUTEFISH_CONTROLS
    constexpr int pad = ui::window_controls::kShadowMargin;
    row->setContentsMargins(pad,pad,pad,pad);
    auto nav = std::make_unique<ui::NavigationButtons>();
    auto left = nav->back();
    auto right = nav->forward();
    auto surface = new Surface(group,std::move(nav),pad);
    group->setFixedWidth(group->minimumWidth());
#else
    row->setContentsMargins(0,0,0,0);
#endif
    for (bool first : {true,false}) {
#ifdef STORE_CUTEFISH_CONTROLS
        auto b = new Segment;
#else
        auto b = new QPushButton;
        b->setIcon(group->style()->standardIcon(first ? QStyle::SP_ArrowBack : QStyle::SP_ArrowForward));
        b->setFixedSize(36,30);
#endif
        const auto name = first ? previous : next;
        b->setAccessibleName(name);
        b->setToolTip(name);
        b->setObjectName(first ? "previous" : "next");
        b->setEnabled(first ? canBack : canForward);
        row->addWidget(b,1);
#ifdef STORE_CUTEFISH_CONTROLS
        surface->bind(b,first ? left : right);
#endif
        QObject::connect(b,&QPushButton::clicked,group,first ? back : forward);
    }
    return group;
}

RefreshButtons refreshButtons(bool updates) {
    auto group = new QWidget;
    auto row = new QHBoxLayout(group);
    row->setSpacing(0);
#ifdef STORE_CUTEFISH_CONTROLS
    constexpr int pad = ui::window_controls::kShadowMargin;
    row->setContentsMargins(pad,pad,pad,pad);
    auto plate = std::make_unique<ui::HeaderButtonGroup>();
    // The refresh glyph has more whitespace around its strokes than the gear.
    auto refresh = plate->addButton("refresh",18);
    ui::HeaderButton *options = nullptr;
    if (updates) {
        static const auto gear = [] {
            QFile svg(":/preferences.svg");
            if (svg.open(QIODevice::ReadOnly))
                ui::Icon::registerGlyph("koi-preferences",svg.readAll().toStdString());
            return "koi-preferences";
        }();
        options = plate->addButton(gear,14);
    }
    auto surface = new Surface(group,std::move(plate),pad);
    group->setFixedWidth(group->minimumWidth());
    auto check = new Segment;
    auto preferences = updates ? new Segment : nullptr;
    surface->bind(check,refresh);
    if (preferences) surface->bind(preferences,options);
    surface->prepare = [check,refresh] { refresh->setEnabled(check->isEnabled()); };
#else
    row->setContentsMargins(0,0,0,0);
    constexpr int side = 30;
    group->setFixedSize(updates ? 2*side : side,side);
    auto segment = [](const QString &icon) {
        auto button = new QPushButton;
        button->setIcon(QIcon(icon));
        button->setIconSize({16,16});
        button->setFixedSize(side,side);
        return button;
    };
    auto check = segment(":/refresh.svg");
    auto preferences = updates ? segment(":/preferences.svg") : nullptr;
#endif
    check->setObjectName(updates ? "checkUpdates" : "refreshCatalog");
    check->setAccessibleName(updates ? Koi::tr("Check for Updates") : Koi::tr("Refresh catalog"));
    check->setToolTip(updates ? Koi::tr("Check for Updates and refresh APT (F5)") : Koi::tr("Refresh catalog (F5)"));
    row->addWidget(check,1);
    if (preferences) {
        preferences->setObjectName("updatePreferences");
        preferences->setAccessibleName(Koi::tr("Update Preferences"));
        preferences->setToolTip(preferences->accessibleName());
        row->addWidget(preferences,1);
    }
    return {group,check,preferences};
}

QPushButton *closeButton() {
    auto b = new QPushButton;
    b->setAutoDefault(false);
    b->setAccessibleName(Koi::tr("Close"));
    b->setToolTip(b->accessibleName());
#ifdef STORE_CUTEFISH_CONTROLS
    // Use Cutefish's dedicated dialog artwork, even with colored window controls.
    auto control = std::make_unique<ui::HeaderButton>("dialog-close",ui::window_controls::kButton);
    control->setWindowControl(true);
    auto target = control.get();
    auto surface = new Surface(b,std::move(control),ui::window_controls::kShadowMargin);
    b->setFixedWidth(b->minimumWidth());
    surface->bind(b,target);
#else
    b->setIcon(b->style()->standardIcon(QStyle::SP_DialogCloseButton));
#endif
    return b;
}

QPushButton *button(const QString &text, const QString &kind) {
    auto b = new QPushButton(text);
    b->setObjectName(kind);
    b->setAutoDefault(false);
    b->setFont(Design::font(12));
    b->setMinimumHeight(32);
#ifdef STORE_CUTEFISH_CONTROLS
    {
        std::unique_ptr<ui::View> control;
        if (kind.isEmpty() || kind == "text") {
            control = std::make_unique<ui::Button>(text.toStdString());
        }
        else {
            auto dialog = std::make_unique<ui::DialogButton>(text.toStdString(),kind == "action");
            dialog->setDestructive(kind == "remove");
            control = std::move(dialog);
        }
        auto target = control.get();
        auto surface = new Surface(b,std::move(control),2);
        surface->bind(b,target);
        if (kind.isEmpty() || kind == "text") {
            surface->prepare = [b,label=static_cast<ui::Button *>(target),current=text]() mutable {
                if (b->text() == current) return;
                current = b->text();
                label->setText(current.toStdString());
            };
        } else {
            surface->prepare = [b,label=static_cast<ui::DialogButton *>(target),current=text]() mutable {
                if (b->text() == current) return;
                current = b->text();
                label->setText(current.toStdString());
            };
        }
    }
#endif
    return b;
}

QLineEdit *textField(QVBoxLayout *layout,const QString &label,const QString &value) {
    auto edit = new QLineEdit(value);
    edit->setAccessibleName(label);
    edit->setPlaceholderText(label);
    edit->setFont(Design::font(12));
    useTextMenu(edit);
#ifdef STORE_CUTEFISH_CONTROLS
    auto box = new QWidget;
    auto row = new QHBoxLayout(box);
    auto field = std::make_unique<ui::TextField>();
    field->setTextColor(ui::Color{0,0,0,0});
    const int padding = qRound(ui::Theme::current().largeSpacing);
    row->setContentsMargins(padding,3,padding,3);
    box->setFocusProxy(edit);
    auto surface = new Surface(box,std::move(field),3);
    box->setMinimumWidth(0);
    edit->setFrame(false);
    edit->installEventFilter(surface);
    row->addWidget(edit);
    layout->addWidget(box);
#else
    layout->addWidget(edit);
#endif
    return edit;
}

QLineEdit *search(QVBoxLayout *layout, const QString &query) {
    auto edit = new QLineEdit(query);
    useTextMenu(edit);
    edit->setPlaceholderText(Koi::tr("Search"));
    edit->setAccessibleName(Koi::tr("Search apps and packages"));
    edit->setFont(Design::font(12));
#ifdef STORE_CUTEFISH_CONTROLS
    auto box = new QWidget;
    auto row = new QHBoxLayout(box);
    box->setFocusProxy(edit);
    row->setSpacing(0);
    row->setContentsMargins(34,3,6,3);
    // Exactly one placeholder is drawn, with the same contrast as secondary labels.
    auto control = std::make_unique<ui::SearchField>(edit->placeholderText().toStdString());
    edit->setPlaceholderText({});
    control->setPlaceholderColor(ui::ColorId::DisabledText);
    auto field = control.get();
    if (ui::Theme::current().darkMode) field->setFill(ui::ColorId::AlternateBackground);
    // Leave editing, the caret, selection and input methods to QLineEdit.
    field->setTextColor(ui::Color{0,0,0,0});
    auto surface = new Surface(box,std::move(control),3);
    box->setMinimumWidth(0);
    edit->installEventFilter(surface);
    row->addWidget(edit,1);
    auto clear = new Segment;
    clear->setFixedSize(28,28);
    clear->setObjectName("clearSearch");
    clear->setAccessibleName(Koi::tr("Clear search"));
    clear->setFocusPolicy(Qt::NoFocus);
    row->addWidget(clear);
    QObject::connect(clear,&QPushButton::clicked,edit,[edit] {
        edit->clear();
        edit->setFocus();
    });
    auto sync = [clear,field](const QString &text) {
        clear->setVisible(!text.isEmpty());
        field->setText(text.isEmpty() ? "" : " ");
    };
    QObject::connect(edit,&QLineEdit::textChanged,box,sync);
    sync(query);
    layout->addWidget(box);
#else
    edit->setClearButtonEnabled(true);
    edit->setFixedHeight(34);
    edit->addAction(QIcon::fromTheme("system-search"),QLineEdit::LeadingPosition);
    layout->addWidget(edit);
#endif
    return edit;
}

QWidget *tabs(const QStringList &labels, std::function<void(int)> select) {
    auto group = new QWidget;
    auto row = new QHBoxLayout(group);
    row->setSpacing(0);
#ifdef STORE_CUTEFISH_CONTROLS
    row->setContentsMargins(4,4,4,4);
    std::vector<std::string> items;
    for (const auto &label : labels) items.push_back(label.toStdString());
    auto control = std::make_unique<ui::SegmentedControl>(items);
    auto tabs = control.get();

    double width = 0;
    for (size_t i = 0; i < items.size(); ++i) width = std::max(width,tabs->implicitItemWidth(i));
    auto surface = new Surface(group,std::move(control),2);
    group->setFixedWidth(qCeil(width+32)*labels.size()+8);
#else
    row->setContentsMargins(0,0,0,0);
#endif
    auto buttons = new QButtonGroup(group);
    QObject::connect(buttons,&QButtonGroup::idClicked,group,std::move(select));
    for (int i = 0; i < labels.size(); ++i) {
#ifdef STORE_CUTEFISH_CONTROLS
        auto b = new Segment(labels[i]);
        surface->bind(b,nullptr);
        QObject::connect(b,&QPushButton::toggled,group,[tabs,i,group](bool checked) {
            if (checked) tabs->setCurrentIndex(i,group->isVisible());
        });
#else
        auto b = new QPushButton(labels[i]);
        b->setObjectName("tab");
#endif
        b->setCheckable(true);
        buttons->addButton(b,i);
        row->addWidget(b,1);
    }
    return group;
}

void selectTab(QWidget *tabs, int index) {
    tabs->findChild<QButtonGroup *>()->button(index)->setChecked(true);
}

void useScrollBar(QAbstractScrollArea *area) {
#ifdef STORE_CUTEFISH_CONTROLS
    auto bar = area->verticalScrollBar();
    auto control = std::make_unique<ui::ScrollBar>(ui::ScrollBar::Orientation::Vertical);
    auto native = control.get();
    auto surface = new Surface(bar,std::move(control),0);
    surface->follow(bar,native);
    surface->prepare = [bar,native] {
        const auto inset = ui::ScrollBar::inset;
        const auto corner = ui::ScrollBar::cornerPadding(ui::Theme::current().windowRadius);
        const int bottom = bar->mapTo(bar->window(),QPoint(0,bar->height())).y();
        native->setPadding(inset,qMax(inset,corner - (bar->window()->height()-bottom)));
    };
#else
    Q_UNUSED(area);
#endif
}

QProgressBar *progress() {
    auto bar = new QProgressBar;
    bar->setTextVisible(false);
    bar->setFixedHeight(6);
#ifdef STORE_CUTEFISH_CONTROLS
    auto control = std::make_unique<ui::ProgressBar>();
    auto native = control.get();
    auto surface = new Surface(bar,std::move(control),0,false);
    surface->prepare = [bar,native] {
        native->setIndeterminate(bar->maximum() == 0);
        if (bar->maximum()) native->setValue(bar->value() / 100.0);
    };
#endif
    return bar;
}
}
