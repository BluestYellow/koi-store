#pragma once

#include <QImage>
#include <QUrl>

namespace Store {
struct FlathubListing {
    QString summary;
    QImage icon;
};

FlathubListing loadFlathubListing(const QString &id, bool offline);
}
