#pragma once

#include "store.h"

namespace Store {
struct RemovalReview {
    enum class Scope { PrivateProfile, PackageOnly };
    QString folder, reason;
    QByteArray fingerprint;
    Scope scope = Scope::PrivateProfile;
    bool available() const {
        return scope == Scope::PrivateProfile && !folder.isEmpty() && !fingerprint.isEmpty() && reason.isEmpty();
    }
    bool operator==(const RemovalReview &) const = default;
};

// Only a verified private Flatpak directory can be moved. A review never grants
// authority to move a caller-supplied path or any of the storage hints.
RemovalReview reviewRemoval(const App &app);
Result removeApp(const App &app, const QString &brew, const std::optional<RemovalReview> &cleanup);
}
