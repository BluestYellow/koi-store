#pragma once

#include <QString>
#include <QIODevice>
namespace Store::Image {
struct Revision {
    QString name, version, digest;
    bool legacy = false, extract = false, withoutFuse = false;
    qint64 bytes = 0;
};
struct Review {
    Revision image;
    QString path, error;
};
struct Host {
    bool library = false, device = false, helper = false;
};
struct Compatibility {
    bool normal = false, missingLibrary = false;
    QString warning;
};
QString copyDigest(const QString &path, QIODevice *copy = nullptr);
Review inspect(const QString &path);
Compatibility check(const Revision &image, Host host);
Host probe();
}
