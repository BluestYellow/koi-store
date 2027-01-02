#include "appimage.h"
#include <QHostAddress>
#include <QRegularExpression>
#include <QUrl>

namespace Store::Image {
namespace {
const QRegularExpression github(R"(\Ahttps://github\.com/([A-Za-z0-9_-]+)/([A-Za-z0-9_][A-Za-z0-9_.-]*)(?:/releases(?:/latest(?:/download/([A-Za-z0-9._+*-]+\.AppImage))?)?)?/?\z)",
                                QRegularExpression::CaseInsensitiveOption);
}

bool validSource(const QString &source) {
    if (source.isEmpty() || source.size() > 1024 || !source.startsWith("https://") ||
        source.contains('@') || source.contains('\\') || source.contains("/../") || source.contains("/./")) return false;
    for (auto c : source) if (c.unicode() < 33 || c.unicode() > 126) return false;
    const QUrl url(source,QUrl::StrictMode);
    const auto host = url.host();
    if (!url.isValid() || url.port() != -1 || url.hasFragment() || url.hasQuery() || !host.contains('.') ||
        !QHostAddress(host).isNull() || host.endsWith(".local") || host.endsWith(".localhost")) return false;
    if (github.match(source).hasMatch()) return source.count('*') <= 3;
    return !source.contains('*') && (url.path().endsWith(".AppImage",Qt::CaseInsensitive) ||
                                    url.path().endsWith(".zsync",Qt::CaseInsensitive));
}
}
