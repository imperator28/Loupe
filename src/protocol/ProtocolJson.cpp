#include "protocol/ProtocolTypes.h"

#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRegularExpression>

#include <cmath>
#include <limits>
#include <type_traits>

namespace loupe::protocol {
namespace {

[[noreturn]] void fail(const char* message)
{
    throw ProtocolError(message);
}

QJsonObject versionObject()
{
    return {{QStringLiteral("major"), 2}, {QStringLiteral("minor"), 0}};
}

QJsonObject frame(const QByteArray& bytes)
{
    if (!bytes.endsWith('\n')) {
        fail("Protocol frame must end with newline");
    }
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        fail("Protocol frame must be a JSON object");
    }
    return document.object();
}

void validateVersion(const QJsonObject& object)
{
    const auto version = object.value(QStringLiteral("version"));
    if (!version.isObject()) {
        fail("Protocol version missing");
    }
    const auto major = version.toObject().value(QStringLiteral("major"));
    if (!major.isDouble() || major.toInt(-1) != 2) {
        fail("Unsupported protocol major version");
    }
}

QString stringField(const QJsonObject& object, const QString& name)
{
    const auto value = object.value(name);
    if (!value.isString()) {
        fail("Protocol string field missing");
    }
    return value.toString();
}

std::uint64_t requestId(const QJsonObject& object)
{
    const auto value = object.value(QStringLiteral("requestId"));
    const auto number = value.toDouble(-1.0);
    if (!value.isDouble() || number < 0.0 || std::floor(number) != number
        || number > static_cast<double>(std::numeric_limits<std::uint64_t>::max())) {
        fail("Protocol request id invalid");
    }
    return static_cast<std::uint64_t>(number);
}

QByteArray serialize(QJsonObject object)
{
    object.insert(QStringLiteral("version"), versionObject());
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}

} // namespace

QByteArray encode(const OpenFile& command)
{
    QJsonObject object{{QStringLiteral("type"), QStringLiteral("openFile")},
                       {QStringLiteral("requestId"), static_cast<qint64>(command.requestId)},
                       {QStringLiteral("path"), command.path}};
    if (command.unitOverride) {
        object.insert(QStringLiteral("unitOverride"),
                      QJsonObject{{QStringLiteral("unit"), command.unitOverride->unit},
                                  {QStringLiteral("customFactor"), command.unitOverride->customFactor},
                                  {QStringLiteral("reason"), command.unitOverride->reason}});
    }
    return serialize(std::move(object));
}

QByteArray encode(const Command& command)
{
    return std::visit([](const auto& value) -> QByteArray {
        using Value = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<Value, OpenFile>) {
            return encode(value);
        } else if constexpr (std::is_same_v<Value, Cancel>) {
            return serialize({{QStringLiteral("type"), QStringLiteral("cancel")},
                              {QStringLiteral("requestId"), static_cast<qint64>(value.requestId)}});
        } else if constexpr (std::is_same_v<Value, ExecuteExportPlan>) {
            return serialize({{QStringLiteral("type"), QStringLiteral("executeExportPlan")},
                              {QStringLiteral("requestId"), static_cast<qint64>(value.requestId)},
                              {QStringLiteral("planBase64"), QString::fromLatin1(value.planJson.toBase64())},
                              {QStringLiteral("fingerprint"), value.fingerprint}});
        } else if constexpr (std::is_same_v<Value, ExecuteDrawingPlan>) {
            return serialize({{QStringLiteral("type"), QStringLiteral("executeDrawingPlan")},
                              {QStringLiteral("requestId"), static_cast<qint64>(value.requestId)},
                              {QStringLiteral("planBase64"), QString::fromLatin1(value.planJson.toBase64())},
                              {QStringLiteral("fingerprint"), value.fingerprint}});
        } else if constexpr (std::is_same_v<Value, RequestDrawingPreview>) {
            return serialize({{QStringLiteral("type"), QStringLiteral("requestDrawingPreview")},
                              {QStringLiteral("requestId"), static_cast<qint64>(value.requestId)},
                              {QStringLiteral("requestBase64"), QString::fromLatin1(value.requestJson.toBase64())},
                              {QStringLiteral("revision"), value.revision}});
        } else if constexpr (std::is_same_v<Value, MeasureAtPoint>) {
            return serialize({{QStringLiteral("type"), QStringLiteral("measureAtPoint")},
                              {QStringLiteral("requestId"), static_cast<qint64>(value.requestId)},
                              {QStringLiteral("nodeId"), value.nodeId}, {QStringLiteral("x"), value.x},
                              {QStringLiteral("y"), value.y}, {QStringLiteral("z"), value.z}, {QStringLiteral("mode"), value.mode}});
        } else if constexpr (std::is_same_v<Value, ExportAssembly>) {
            QJsonArray placements;
            for (const auto& placement : value.placements) {
                placements.append(QJsonObject{
                    {QStringLiteral("nodeId"), placement.nodeId},
                    {QStringLiteral("rotation"), QJsonArray{placement.rotation[0], placement.rotation[1],
                                                            placement.rotation[2], placement.rotation[3]}},
                    {QStringLiteral("translation"), QJsonArray{placement.translation[0], placement.translation[1],
                                                               placement.translation[2]}}});
            }
            QJsonObject colors;
            for (const auto& [nodeId, color] : value.colors) colors.insert(nodeId, color);
            const auto vector = [](const std::array<double, 3>& values) { return QJsonArray{values[0], values[1], values[2]}; };
            return serialize({{QStringLiteral("type"), QStringLiteral("exportAssembly")},
                              {QStringLiteral("structure"), value.structure},
                              {QStringLiteral("requestId"), static_cast<qint64>(value.requestId)},
                              {QStringLiteral("destination"), value.destination},
                              {QStringLiteral("excludedNodeIds"), QJsonArray::fromStringList(value.excludedNodeIds)},
                              {QStringLiteral("outputUnit"), value.outputUnit},
                              {QStringLiteral("format"), value.format},
                              {QStringLiteral("placements"), placements},
                              {QStringLiteral("colors"), colors},
                              {QStringLiteral("viewDirection"), vector(value.viewDirection)},
                              {QStringLiteral("upDirection"), vector(value.upDirection)}});
        } else {
            return serialize({{QStringLiteral("type"), QStringLiteral("setVisible")},
                              {QStringLiteral("nodeId"), value.nodeId},
                              {QStringLiteral("visible"), value.visible}});
        }
    }, command);
}

Command decodeCommand(const QByteArray& bytes)
{
    const auto object = frame(bytes);
    validateVersion(object);
    const auto type = stringField(object, QStringLiteral("type"));
    if (type == QStringLiteral("openFile")) {
        std::optional<UnitOverride> unitOverride;
        const auto value = object.value(QStringLiteral("unitOverride"));
        if (!value.isUndefined()) {
            if (!value.isObject()) {
                fail("Protocol unit override invalid");
            }
            const auto override = value.toObject();
            const auto factor = override.value(QStringLiteral("customFactor"));
            if (!factor.isDouble() || !std::isfinite(factor.toDouble())) {
                fail("Protocol unit factor invalid");
            }
            unitOverride = UnitOverride{stringField(override, QStringLiteral("unit")), factor.toDouble(),
                                        stringField(override, QStringLiteral("reason"))};
        }
        return OpenFile{requestId(object), stringField(object, QStringLiteral("path")), std::move(unitOverride)};
    }
    if (type == QStringLiteral("cancel")) {
        return Cancel{requestId(object)};
    }
    if (type == QStringLiteral("executeExportPlan")) {
        const auto encoded = stringField(object, QStringLiteral("planBase64")).toLatin1();
        const auto planJson = QByteArray::fromBase64(encoded, QByteArray::AbortOnBase64DecodingErrors);
        if (planJson.isEmpty()) fail("Protocol export plan invalid");
        const auto fingerprint = stringField(object, QStringLiteral("fingerprint"));
        if (fingerprint.isEmpty()) fail("Protocol export fingerprint invalid");
        return ExecuteExportPlan{requestId(object), planJson, fingerprint};
    }
    if (type == QStringLiteral("executeDrawingPlan")) {
        const auto planJson = QByteArray::fromBase64(stringField(object, QStringLiteral("planBase64")).toLatin1());
        if (planJson.isEmpty()) fail("Protocol drawing plan payload invalid");
        const auto fingerprint = stringField(object, QStringLiteral("fingerprint"));
        if (fingerprint.isEmpty()) fail("Protocol drawing fingerprint invalid");
        return ExecuteDrawingPlan{requestId(object), planJson, fingerprint};
    }
    if (type == QStringLiteral("requestDrawingPreview")) {
        const auto requestJson = QByteArray::fromBase64(stringField(object, QStringLiteral("requestBase64")).toLatin1());
        if (requestJson.isEmpty()) fail("Protocol drawing preview payload invalid");
        const auto revision = object.value(QStringLiteral("revision"));
        // A zero revision would make every reply look like the newest one.
        if (!revision.isDouble() || revision.toInt(-1) < 1) fail("Protocol drawing preview revision invalid");
        return RequestDrawingPreview{requestId(object), requestJson, revision.toInt()};
    }
    if (type == QStringLiteral("measureAtPoint")) {
        const auto x = object.value(QStringLiteral("x")); const auto y = object.value(QStringLiteral("y")); const auto z = object.value(QStringLiteral("z"));
        if (!x.isDouble() || !y.isDouble() || !z.isDouble() || !std::isfinite(x.toDouble()) || !std::isfinite(y.toDouble()) || !std::isfinite(z.toDouble())) fail("Protocol measurement point invalid");
        return MeasureAtPoint{requestId(object), stringField(object, QStringLiteral("nodeId")), x.toDouble(), y.toDouble(), z.toDouble(), stringField(object, QStringLiteral("mode"))};
    }
    if (type == QStringLiteral("exportAssembly")) {
        const auto destination = stringField(object, QStringLiteral("destination"));
        if (destination.isEmpty()) fail("Protocol assembly export destination invalid");
        const auto excluded = object.value(QStringLiteral("excludedNodeIds"));
        if (!excluded.isArray()) fail("Protocol assembly export exclusions invalid");
        QStringList excludedNodeIds;
        for (const auto& value : excluded.toArray()) {
            if (!value.isString()) fail("Protocol assembly export exclusions invalid");
            excludedNodeIds.append(value.toString());
        }
        const auto outputUnit = stringField(object, QStringLiteral("outputUnit"));
        if (outputUnit != QStringLiteral("mm") && outputUnit != QStringLiteral("in")) fail("Protocol assembly export unit invalid");
        ExportAssembly command;
        command.requestId = requestId(object);
        command.destination = destination;
        command.excludedNodeIds = excludedNodeIds;
        command.outputUnit = outputUnit;
        // The exploded-view fields are optional: an older app sends none of them.
        if (object.contains(QStringLiteral("format"))) {
            command.format = stringField(object, QStringLiteral("format"));
            static const QStringList formats{QStringLiteral("step"), QStringLiteral("stl"), QStringLiteral("dxf"),
                                             QStringLiteral("svg"), QStringLiteral("pdf")};
            if (!formats.contains(command.format)) fail("Protocol assembly export format invalid");
        }
        const auto numbers = [](const QJsonValue& value, const qsizetype count, const char* what) {
            if (!value.isArray() || value.toArray().size() != count) fail(what);
            QVector<double> result;
            for (const auto& entry : value.toArray()) {
                if (!entry.isDouble() || !std::isfinite(entry.toDouble())) fail(what);
                result.append(entry.toDouble());
            }
            return result;
        };
        if (object.contains(QStringLiteral("placements"))) {
            const auto placements = object.value(QStringLiteral("placements"));
            if (!placements.isArray()) fail("Protocol assembly export placements invalid");
            for (const auto& entry : placements.toArray()) {
                const auto placement = entry.toObject();
                const auto nodeId = stringField(placement, QStringLiteral("nodeId"));
                if (nodeId.isEmpty()) fail("Protocol assembly export placement invalid");
                const auto rotation = numbers(placement.value(QStringLiteral("rotation")), 4, "Protocol assembly export placement invalid");
                const auto translation = numbers(placement.value(QStringLiteral("translation")), 3, "Protocol assembly export placement invalid");
                if (std::hypot(std::hypot(rotation[0], rotation[1]), std::hypot(rotation[2], rotation[3])) < 1e-9)
                    fail("Protocol assembly export placement invalid");
                command.placements.append({nodeId, {rotation[0], rotation[1], rotation[2], rotation[3]},
                                           {translation[0], translation[1], translation[2]}});
            }
        }
        if (object.contains(QStringLiteral("colors"))) {
            const auto colors = object.value(QStringLiteral("colors"));
            if (!colors.isObject()) fail("Protocol assembly export colors invalid");
            static const QRegularExpression hexColor(QStringLiteral("\\A#[0-9A-Fa-f]{6}\\z"));
            const auto entries = colors.toObject();
            for (auto entry = entries.begin(); entry != entries.end(); ++entry) {
                if (entry.key().isEmpty() || !entry.value().isString() || !hexColor.match(entry.value().toString()).hasMatch())
                    fail("Protocol assembly export colors invalid");
                command.colors.append({entry.key(), entry.value().toString()});
            }
        }
        if (object.contains(QStringLiteral("structure"))) {
            if (!object.value(QStringLiteral("structure")).isObject()) fail("Protocol assembly export structure invalid");
            command.structure = object.value(QStringLiteral("structure")).toObject();
        }
        for (const auto& [key, target] : {std::pair{QStringLiteral("viewDirection"), &command.viewDirection},
                                          std::pair{QStringLiteral("upDirection"), &command.upDirection}}) {
            if (!object.contains(key)) continue;
            const auto values = numbers(object.value(key), 3, "Protocol assembly export direction invalid");
            if (std::hypot(values[0], values[1], values[2]) < 1e-9) fail("Protocol assembly export direction invalid");
            *target = {values[0], values[1], values[2]};
        }
        return command;
    }
    if (type == QStringLiteral("setVisible")) {
        const auto visible = object.value(QStringLiteral("visible"));
        if (!visible.isBool()) {
            fail("Protocol visibility invalid");
        }
        return SetVisible{stringField(object, QStringLiteral("nodeId")), visible.toBool()};
    }
    fail("Unknown protocol command type");
}

Event decodeEvent(const QByteArray& bytes)
{
    const auto object = frame(bytes);
    validateVersion(object);
    const auto type = stringField(object, QStringLiteral("type"));
    if (type == QStringLiteral("ready")) {
        return Ready{};
    }
    if (type == QStringLiteral("progress")) {
        return Progress{requestId(object), stringField(object, QStringLiteral("stage")), object.value(QStringLiteral("fraction")).toDouble()};
    }
    if (type == QStringLiteral("snapshotReady")) {
        return SnapshotReady{requestId(object), QByteArray::fromBase64(stringField(object, QStringLiteral("snapshotBase64")).toLatin1())};
    }
    if (type == QStringLiteral("componentMetadata")) {
        const auto bounds = object.value(QStringLiteral("boundsMm"));
        if (!bounds.isObject()) fail("Protocol component bounds missing");
        const auto boundsObject = bounds.toObject();
        const auto surfaceArea = object.value(QStringLiteral("surfaceAreaMm2"));
        const auto volume = object.value(QStringLiteral("volumeMm3"));
        const auto width = boundsObject.value(QStringLiteral("width"));
        const auto height = boundsObject.value(QStringLiteral("height"));
        const auto depth = boundsObject.value(QStringLiteral("depth"));
        const auto longest = object.value(QStringLiteral("longestEdgeMm"));
        const auto radius = object.value(QStringLiteral("circularRadiusMm"));
        const auto planarCount = object.value(QStringLiteral("planarFaceCount"));
        if (!surfaceArea.isDouble() || !volume.isDouble() || !width.isDouble() || !height.isDouble() || !depth.isDouble()
            || !longest.isDouble() || !radius.isDouble() || !planarCount.isDouble()) fail("Protocol component metadata invalid");
        return ComponentMetadata{requestId(object), stringField(object, QStringLiteral("nodeId")), surfaceArea.toDouble(), volume.toDouble(),
                                 width.toDouble(), height.toDouble(), depth.toDouble(), longest.toDouble(), radius.toDouble(), planarCount.toInt()};
    }
    if (type == QStringLiteral("importMetrics")) {
        const auto number = [&object](const QString& name) {
            const auto value = object.value(name);
            if (!value.isDouble()) fail("Import metrics numeric field missing");
            return static_cast<qint64>(value.toDouble());
        };
        return ImportMetrics{requestId(object), stringField(object, QStringLiteral("sourceName")),
                             stringField(object, QStringLiteral("sourceHash")),
                             number(QStringLiteral("stepReadMs")), number(QStringLiteral("xcafTransferMs")),
                             number(QStringLiteral("snapshotBuildMs")),
                             number(QStringLiteral("treeReadyMs")), number(QStringLiteral("firstGeometryMs")),
                             number(QStringLiteral("previewReadyMs")), number(QStringLiteral("finalReadyMs")),
                             number(QStringLiteral("previewTriangleCount")), number(QStringLiteral("refinedTriangleCount")),
                             static_cast<int>(number(QStringLiteral("bodyCount")))};
    }
    if (type == QStringLiteral("meshReady")) {
        return MeshReady{requestId(object), stringField(object, QStringLiteral("definitionId")), object.value(QStringLiteral("refinement")).toInt(),
                         stringField(object, QStringLiteral("segmentKey")),
                         QByteArray::fromBase64(stringField(object, QStringLiteral("meshBase64")).toLatin1())};
    }
    if (type == QStringLiteral("edgeReady")) {
        return EdgeReady{requestId(object), stringField(object, QStringLiteral("nodeId")),
                         QByteArray::fromBase64(stringField(object, QStringLiteral("edgeBase64")).toLatin1())};
    }
    if (type == QStringLiteral("exportProgress")) {
        const auto rowIndex = object.value(QStringLiteral("rowIndex"));
        const auto rowCount = object.value(QStringLiteral("rowCount"));
        const auto fraction = object.value(QStringLiteral("fraction"));
        if (!rowIndex.isDouble() || !rowCount.isDouble() || !fraction.isDouble()
            || rowIndex.toInt(-1) < 0 || rowCount.toInt(-1) < 1
            || !std::isfinite(fraction.toDouble())) {
            fail("Protocol export progress invalid");
        }
        return ExportProgress{requestId(object), rowIndex.toInt(), rowCount.toInt(),
                              stringField(object, QStringLiteral("stage")), fraction.toDouble()};
    }
    if (type == QStringLiteral("exportRowResult")) {
        const auto rowIndex = object.value(QStringLiteral("rowIndex"));
        const auto passed = object.value(QStringLiteral("passed"));
        if (!rowIndex.isDouble() || rowIndex.toInt(-1) < 0 || !passed.isBool()) {
            fail("Protocol export row result invalid");
        }
        return ExportRowResult{requestId(object), rowIndex.toInt(),
                               stringField(object, QStringLiteral("nodeId")),
                               stringField(object, QStringLiteral("path")), passed.toBool(),
                               stringField(object, QStringLiteral("message"))};
    }
    if (type == QStringLiteral("exportCompleted")) {
        const auto succeeded = object.value(QStringLiteral("succeededCount"));
        const auto failed = object.value(QStringLiteral("failedCount"));
        if (!succeeded.isDouble() || !failed.isDouble() || succeeded.toInt(-1) < 0 || failed.toInt(-1) < 0) {
            fail("Protocol export completion invalid");
        }
        return ExportCompleted{requestId(object), succeeded.toInt(), failed.toInt()};
    }
    if (type == QStringLiteral("drawingProgress")) {
        const auto rowIndex = object.value(QStringLiteral("rowIndex"));
        const auto rowCount = object.value(QStringLiteral("rowCount"));
        const auto fraction = object.value(QStringLiteral("fraction"));
        if (!rowIndex.isDouble() || !rowCount.isDouble() || !fraction.isDouble()
            || rowIndex.toInt(-1) < 0 || rowCount.toInt(-1) < 1
            || !std::isfinite(fraction.toDouble())) {
            fail("Protocol drawing progress invalid");
        }
        return DrawingProgress{requestId(object), rowIndex.toInt(), rowCount.toInt(),
                               stringField(object, QStringLiteral("stage")), fraction.toDouble()};
    }
    if (type == QStringLiteral("drawingRowResult")) {
        const auto rowIndex = object.value(QStringLiteral("rowIndex"));
        const auto passed = object.value(QStringLiteral("passed"));
        if (!rowIndex.isDouble() || rowIndex.toInt(-1) < 0 || !passed.isBool()) {
            fail("Protocol drawing row result invalid");
        }
        const auto drawingId = stringField(object, QStringLiteral("drawingId"));
        // The app reconciles a result against the reviewed row by ID and path, so an empty
        // ID cannot be reconciled at all.
        if (drawingId.isEmpty()) fail("Protocol drawing row result has no drawing id");
        return DrawingRowResult{requestId(object), rowIndex.toInt(), drawingId,
                                stringField(object, QStringLiteral("path")), passed.toBool(),
                                stringField(object, QStringLiteral("message"))};
    }
    if (type == QStringLiteral("drawingCompleted")) {
        const auto succeeded = object.value(QStringLiteral("succeededCount"));
        const auto failed = object.value(QStringLiteral("failedCount"));
        if (!succeeded.isDouble() || !failed.isDouble() || succeeded.toInt(-1) < 0 || failed.toInt(-1) < 0) {
            fail("Protocol drawing completion invalid");
        }
        return DrawingCompleted{requestId(object), succeeded.toInt(), failed.toInt()};
    }
    if (type == QStringLiteral("drawingPreviewReady")) {
        const auto revision = object.value(QStringLiteral("revision"));
        const auto approximate = object.value(QStringLiteral("approximate"));
        if (!revision.isDouble() || revision.toInt(-1) < 1 || !approximate.isBool()) {
            fail("Protocol drawing preview invalid");
        }
        return DrawingPreviewReady{requestId(object), revision.toInt(),
                                   QByteArray::fromBase64(stringField(object, QStringLiteral("previewBase64")).toLatin1()),
                                   approximate.toBool()};
    }
    if (type == QStringLiteral("assemblyExported")) {
        const auto parts = object.value(QStringLiteral("partCount"));
        const auto removed = object.value(QStringLiteral("removedCount"));
        if (!parts.isDouble() || !removed.isDouble() || parts.toInt(-1) < 0 || removed.toInt(-1) < 0)
            fail("Protocol assembly export result invalid");
        return AssemblyExported{requestId(object), stringField(object, QStringLiteral("path")), parts.toInt(), removed.toInt()};
    }
    if (type == QStringLiteral("failed")) {
        const auto recoverable = object.value(QStringLiteral("recoverable"));
        if (!recoverable.isBool()) {
            fail("Protocol recoverable invalid");
        }
        return Failed{requestId(object), stringField(object, QStringLiteral("code")), stringField(object, QStringLiteral("message")),
                      recoverable.toBool()};
    }
    if (type == QStringLiteral("canceled")) {
        return Canceled{requestId(object)};
    }
    fail("Unknown protocol event type");
}

} // namespace loupe::protocol
