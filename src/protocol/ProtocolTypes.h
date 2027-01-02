#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <array>

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <variant>

namespace loupe::protocol {

struct Version { std::uint16_t major{2}; std::uint16_t minor{1}; };
struct UnitOverride { QString unit; double customFactor{1.0}; QString reason; };
struct OpenFile { std::uint64_t requestId{}; QString path; std::optional<UnitOverride> unitOverride; };
struct Cancel { std::uint64_t requestId{}; };
struct ExecuteExportPlan { std::uint64_t requestId{}; QByteArray planJson; QString fingerprint; };
struct ExecuteDrawingPlan { std::uint64_t requestId{}; QByteArray planJson; QString fingerprint; };
// A candidate preview. Superseded by revision rather than by cancellation, because a late
// reply can still arrive and only the revision can tell the app to drop it.
struct RequestDrawingPreview { std::uint64_t requestId{}; QByteArray requestJson; int revision{}; };
struct MeasureAtPoint { std::uint64_t requestId{}; QString nodeId; double x{}; double y{}; double z{}; QString mode; };
struct SetVisible { QString nodeId; bool visible{}; };
// A node's own exploded-view move (#17), in assembly millimetres: a rotation quaternion
// (x, y, z, w) then a translation.
struct NodePlacement {
    QString nodeId;
    std::array<double, 4> rotation{0.0, 0.0, 0.0, 1.0};
    std::array<double, 3> translation{};
};
// A colour the user set for a part or solid, as sRGB "#RRGGBB".
struct NodeColor {
    QString nodeId;
    QString color;
};
// The whole open assembly as one file, leaving out the listed nodes (#7). `format` is
// "step" (the tree kept), "stl" (one mesh), or "dxf" / "svg" / "pdf" (one drawing, seen from
// `viewDirection`); `placements` moves nodes to where the exploded view has them, and `colors`
// are the user's, which a STEP file carries in place of the source file's. `structure` is what the user
// changed about the names, the tree and the origin; the worker reads it as it does a plan's.
struct ExportAssembly {
    std::uint64_t requestId{};
    QString destination;
    QStringList excludedNodeIds;
    QString outputUnit;
    QString format{QStringLiteral("step")};
    QVector<NodePlacement> placements;
    std::array<double, 3> viewDirection{0.0, 0.0, 1.0};
    std::array<double, 3> upDirection{0.0, 1.0, 0.0};
    QVector<NodeColor> colors;
    QJsonObject structure;
};
struct Ready { Version version; };
struct Progress { std::uint64_t requestId{}; QString stage; double fraction{}; };
struct SnapshotReady { std::uint64_t requestId{}; QByteArray snapshotJson; };
struct ComponentMetadata {
    std::uint64_t requestId{};
    QString nodeId;
    double surfaceAreaMm2{};
    double volumeMm3{};
    double widthMm{};
    double heightMm{};
    double depthMm{};
    double longestEdgeMm{};
    double circularRadiusMm{};
    int planarFaceCount{};
};
struct MeshReady { std::uint64_t requestId{}; QString definitionId; int refinement{}; QString segmentKey; QByteArray meshJson; };
struct EdgeReady { std::uint64_t requestId{}; QString nodeId; QByteArray edgeJson; };
struct ImportMetrics {
    std::uint64_t requestId{};
    QString sourceName;
    QString sourceHash;
    qint64 stepReadMs{};
    qint64 xcafTransferMs{};
    qint64 snapshotBuildMs{};
    qint64 treeReadyMs{};
    qint64 firstGeometryMs{};
    qint64 previewReadyMs{};
    qint64 finalReadyMs{};
    qint64 previewTriangleCount{};
    qint64 refinedTriangleCount{};
    int bodyCount{};
};
struct ExportProgress {
    std::uint64_t requestId{};
    int rowIndex{};
    int rowCount{};
    QString stage;
    double fraction{};
};
struct ExportRowResult {
    std::uint64_t requestId{};
    int rowIndex{};
    QString nodeId;
    QString path;
    bool passed{};
    QString message;
};
struct ExportCompleted { std::uint64_t requestId{}; int succeededCount{}; int failedCount{}; };
struct DrawingProgress {
    std::uint64_t requestId{};
    int rowIndex{};
    int rowCount{};
    QString stage;
    double fraction{};
};
struct DrawingRowResult {
    std::uint64_t requestId{};
    int rowIndex{};
    QString drawingId;
    QString path;
    bool passed{};
    QString message;
};
struct DrawingCompleted { std::uint64_t requestId{}; int succeededCount{}; int failedCount{}; };
// approximate says the preview came from the mesh rather than exact projection, so the UI
// can label it instead of implying a fidelity it does not have.
struct DrawingPreviewReady {
    std::uint64_t requestId{};
    int revision{};
    QByteArray previewJson;
    bool approximate{};
};
struct AssemblyExported { std::uint64_t requestId{}; QString path; int partCount{}; int removedCount{}; };
struct Failed { std::uint64_t requestId{}; QString code; QString message; bool recoverable{}; };
struct Canceled { std::uint64_t requestId{}; };

using Command = std::variant<OpenFile, Cancel, ExecuteExportPlan, ExecuteDrawingPlan,
                             RequestDrawingPreview, MeasureAtPoint, SetVisible, ExportAssembly>;
using Event = std::variant<Ready, Progress, SnapshotReady, ComponentMetadata, MeshReady, EdgeReady, ImportMetrics,
                           ExportProgress, ExportRowResult, ExportCompleted, DrawingProgress,
                           DrawingRowResult, DrawingCompleted, DrawingPreviewReady, AssemblyExported, Failed, Canceled>;

class ProtocolError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

QByteArray encode(const OpenFile& command);
QByteArray encode(const Command& command);
Command decodeCommand(const QByteArray& bytes);
Event decodeEvent(const QByteArray& bytes);

} // namespace loupe::protocol
