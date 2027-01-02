#include "app/sheet/DwgConverter.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

namespace loupe::app::sheet {
namespace {

QString say(const char* text) { return QCoreApplication::translate("DwgConverter", text); }

} // namespace

QString dwgConverterPath()
{
    const auto named = qEnvironmentVariable("LOUPE_DWG_CONVERTER");
    if (!named.isEmpty()) return QFileInfo::exists(named) ? named : QString();
#ifdef Q_OS_WIN
    const auto name = QStringLiteral("loupe-dwg.exe");
#else
    const auto name = QStringLiteral("loupe-dwg");
#endif
    const auto path = QDir(QCoreApplication::applicationDirPath()).filePath(name);
    return QFileInfo::exists(path) ? path : QString();
}

Converted dxfFromDwg(const QString& path, const std::atomic_bool& cancelled)
{
    Converted result;
    const auto converter = dwgConverterPath();
    if (converter.isEmpty()) {
        result.error = say("This copy of Loupe came without its DWG reader. Save the drawing as DXF to open it.");
        return result;
    }
    QProcess process;
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start(converter, {QDir::toNativeSeparators(path)}, QIODevice::ReadOnly);
    if (!process.waitForStarted(10'000)) {
        result.error = say("Loupe's DWG reader did not start.");
        return result;
    }
    QByteArray output;
    constexpr int kLongest = 120'000;
    for (int waited = 0; process.state() != QProcess::NotRunning;) {
        if (cancelled || waited >= kLongest) {
            process.kill();
            process.waitForFinished(2'000);
            if (!cancelled) result.error = say("The DWG file took too long to read.");
            return result;
        }
        if (!process.waitForReadyRead(50)) waited += 50;
        output += process.readAllStandardOutput();
        process.waitForFinished(0);
    }
    output += process.readAllStandardOutput();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0 || output.isEmpty()) {
        result.error = process.exitCode() == 3 && process.exitStatus() == QProcess::NormalExit
            ? say("This DWG is from a version of AutoCAD that Loupe cannot read. Save it as AutoCAD 2000 or later, or as DXF.")
            : say("This DWG could not be read. It may be damaged; opening it in CAD and saving it as DXF often helps.");
        return result;
    }
    for (const auto& line : process.readAllStandardError().split('\n')) {
        const auto words = line.trimmed().split(' ');
        if (words.size() == 3 && words[0] == "lost") result.lost[words[1].toStdString()] = words[2].toInt();
    }
    result.dxf.assign(output.constData(), static_cast<std::size_t>(output.size()));
    return result;
}

} // namespace loupe::app::sheet
