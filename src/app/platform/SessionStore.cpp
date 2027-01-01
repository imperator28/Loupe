#include "app/platform/SessionStore.h"

#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

namespace loupe::app::platform {
namespace {

constexpr quint32 kMagic = 0x4C505345; // "LPSE"
constexpr quint32 kVersion = 1;

} // namespace

SessionStore::SessionStore(const QString& path)
    : path_(path)
{
}

QString SessionStore::defaultPath()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("restart-session"));
}

bool SessionStore::save(const QVariantMap& session) const
{
    if (!QDir().mkpath(QFileInfo(path_).absolutePath())) return false;
    QSaveFile file(path_);
    if (!file.open(QIODevice::WriteOnly)) return false;
    QDataStream stream(&file);
    stream.setVersion(QDataStream::Qt_6_8);
    stream << kMagic << kVersion << session;
    return stream.status() == QDataStream::Ok && file.commit();
}

QVariantMap SessionStore::take() const
{
    QFile file(path_);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto bytes = file.readAll();
    file.close();
    file.remove();
    QDataStream stream(bytes);
    stream.setVersion(QDataStream::Qt_6_8);
    quint32 magic{};
    quint32 version{};
    stream >> magic >> version;
    if (magic != kMagic || version != kVersion) return {};
    QVariantMap session;
    stream >> session;
    return stream.status() == QDataStream::Ok ? session : QVariantMap{};
}

} // namespace loupe::app::platform
