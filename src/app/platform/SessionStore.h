#pragma once

#include <QString>
#include <QVariantMap>

namespace loupe::app::platform {

// What was open when Loupe restarted itself to update, for the version that opens next:
// its windows, their tabs, and each file's view. Written just before the restart and taken
// away as it is read, so it is used once and a file that will not open again cannot keep
// Loupe from starting.
class SessionStore final {
public:
    explicit SessionStore(const QString& path = defaultPath());
    [[nodiscard]] static QString defaultPath();

    bool save(const QVariantMap& session) const;
    // Empty when there is none, or it cannot be read.
    [[nodiscard]] QVariantMap take() const;

private:
    QString path_;
};

} // namespace loupe::app::platform
