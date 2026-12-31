#include "worker/WorkerServer.h"
#include "worker/StructureJson.h"

#include "core/import/StepImporter.h"
#include "core/drawing/DrawingExporter.h"
#include "core/drawing/DrawingPlan.h"
#include "core/drawing/DrawingPreview.h"
#include "core/export/AssemblyExporter.h"
#include "core/drawing/DrawingProjector.h"
#include "core/export/ExportPlan.h"
#include "core/export/ShapeSelection.h"
#include "core/export/StepExporter.h"
#include "core/export/StlExporter.h"
#include "core/inspection/GeometryAnalysis.h"
#include "core/inspection/TopologyAnalysis.h"
#include "core/units/UnitPolicy.h"
#include "core/validation/OutputValidator.h"
#include "protocol/GeometryPayload.h"
#include "protocol/ProtocolFrame.h"
#include "protocol/ProtocolTypes.h"

#ifdef LOUPE_WORKER_MIMALLOC
#include <mimalloc.h>
#endif

#if defined(LOUPE_WORKER_MIMALLOC) && defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

#include <QFileInfo>
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QMetaObject>
#include <QPointer>
#include <QThread>
#include <QThreadPool>
#include <QTimer>

#include <utility>
#include <QElapsedTimer>

#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <BRepLib_ToolTriangulatedShape.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <GProp_GProps.hxx>
#include <GeomAbs_CurveType.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>

#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Quaternion.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <Quantity_ColorRGBA.hxx>
#include <TopoDS_Compound.hxx>

#include <atomic>
#include <cstdlib>
#include <exception>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace loupe::worker {
namespace {

#if defined(LOUPE_WORKER_MIMALLOC) && defined(_WIN32)
// Modules from outside Windows and the worker's own folder that the loader brought in before
// mimalloc's redirect DLL. Endpoint-security agents (SentinelOne's InProcessClient64.dll, for
// one) inject such a module into every process ahead of the executable's own imports, and when
// it starts the C runtime (ucrtbase.dll) first the redirect declines to replace malloc, however
// the worker's imports are ordered. Naming it tells that machine apart from a broken build.
QStringList modulesLoadedBeforeRedirect()
{
    const HMODULE redirect = GetModuleHandleW(L"mimalloc-redirect.dll");
    if (redirect == nullptr) return {};
    std::vector<HMODULE> modules(1024);
    DWORD needed = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), modules.data(), static_cast<DWORD>(modules.size() * sizeof(HMODULE)),
                               &needed)) {
        return {};
    }
    modules.resize(std::min<std::size_t>(needed / sizeof(HMODULE), modules.size()));
    wchar_t windowsDirectory[MAX_PATH] = {};
    GetWindowsDirectoryW(windowsDirectory, MAX_PATH);
    const auto systemRoot = QDir::cleanPath(QString::fromWCharArray(windowsDirectory)) + QLatin1Char('/');
    const auto ownFolder = QDir::cleanPath(QCoreApplication::applicationDirPath()) + QLatin1Char('/');
    QStringList found;
    // The list is in load order and starts with the executable itself.
    for (std::size_t index = 1; index < modules.size() && modules[index] != redirect; ++index) {
        wchar_t path[MAX_PATH] = {};
        if (GetModuleFileNameW(modules[index], path, MAX_PATH) == 0) continue;
        const auto modulePath = QDir::cleanPath(QDir::fromNativeSeparators(QString::fromWCharArray(path)));
        if (modulePath.startsWith(systemRoot, Qt::CaseInsensitive) || modulePath.startsWith(ownFolder, Qt::CaseInsensitive)) {
            continue;
        }
        found.append(QFileInfo(modulePath).fileName());
    }
    return found;
}
#endif

// The allocator malloc actually goes to, for the import metrics: a build that links mimalloc
// but whose override did not take (a DLL loaded too late, a static link that kept the system
// malloc) reports it, rather than benchmarking the system allocator under mimalloc's name.
// On Windows it also names any module that got into the process ahead of mimalloc's redirect,
// which is what stops the override on machines running some endpoint-security agents.
QString activeAllocator()
{
#ifdef LOUPE_WORKER_MIMALLOC
    void* probe = std::malloc(64);
    const bool fromMimalloc = mi_is_in_heap_region(probe);
    std::free(probe);
    if (fromMimalloc) return QStringLiteral("mimalloc");
#ifdef _WIN32
    if (const auto blockers = modulesLoadedBeforeRedirect(); !blockers.isEmpty()) {
        return QStringLiteral("system (mimalloc not in effect; loaded before it: %1)").arg(blockers.join(QStringLiteral(", ")));
    }
#endif
    return QStringLiteral("system (mimalloc not in effect)");
#else
    return QStringLiteral("system");
#endif
}

std::optional<loupe::units::UnitOverride> toUnitOverride(const QString& unit, const double factor, const QString& reason)
{
    if (unit.isEmpty()) return std::nullopt;
    const auto interpretAs = unit == QStringLiteral("mm") ? loupe::units::LengthUnit::Millimeter
                           : unit == QStringLiteral("in") ? loupe::units::LengthUnit::Inch
                                                           : loupe::units::LengthUnit::Unknown;
    return loupe::units::UnitOverride{interpretAs, factor, reason.toStdString()};
}

struct DecodedExportPlan final {
    loupe::exporting::PlanRequest request;
    std::vector<std::string> reviewedNodeOrder;
    // The user's colours. Beside the reviewed plan, not part of its fingerprint: they change
    // nothing about which files are written or where.
    loupe::exporting::ColorOverrides colors;
    // The user's names, tree and origin, likewise: the plan names the files after them already.
    loupe::exporting::AssemblyStructure structure;
};

DecodedExportPlan decodeExportPlan(const QByteArray& bytes)
{
    const auto document = QJsonDocument::fromJson(bytes);
    if (!document.isObject()) throw std::runtime_error("reviewed export plan is not valid JSON");
    const auto object = document.object();
    if (object.value(QStringLiteral("schemaVersion")).toInt() != 1) {
        throw std::runtime_error("reviewed export plan version is not supported");
    }

    DecodedExportPlan decoded;
    auto& request = decoded.request;
    request.destination = object.value(QStringLiteral("destination")).toString().toUtf8().toStdString();
    const auto format = object.value(QStringLiteral("format")).toString();
    request.format = format == QStringLiteral("STL") ? loupe::exporting::Format::Stl : loupe::exporting::Format::Step;
    const auto coordinates = object.value(QStringLiteral("coordinates")).toString();
    request.coordinates = coordinates == QStringLiteral("Local")
        ? loupe::exporting::Coordinates::Local : loupe::exporting::Coordinates::Assembly;
    request.grouping = loupe::exporting::Grouping::SeparateFiles;
    request.stepOutputUnit = loupe::exporting::StepOutputUnit::Millimeter;
    request.requestedUnitToMillimeters = 1.0;
    const auto effectiveUnit = object.value(QStringLiteral("effectiveUnit")).toString();
    const auto sourceScale = object.value(QStringLiteral("sourceToMillimeters")).toDouble(0.0);
    request.unitDecision = {effectiveUnit == QStringLiteral("in") ? loupe::units::LengthUnit::Inch
                                                                   : loupe::units::LengthUnit::Millimeter,
                            loupe::units::UnitConfidence::Confirmed, sourceScale, "reviewed in Loupe"};

    const auto selections = object.value(QStringLiteral("selections"));
    if (!selections.isArray()) throw std::runtime_error("reviewed export selections are missing");
    for (const auto& value : selections.toArray()) {
        const auto selection = value.toObject();
        const auto nodeId = selection.value(QStringLiteral("nodeId")).toString().toUtf8().toStdString();
        const auto hierarchyPath = selection.value(QStringLiteral("hierarchyPath")).toString().toUtf8().toStdString();
        const auto leafName = selection.value(QStringLiteral("leafName")).toString().toUtf8().toStdString();
        const auto kind = selection.value(QStringLiteral("kind"));
        if (nodeId.empty() || hierarchyPath.empty() || leafName.empty() || !kind.isDouble()) {
            throw std::runtime_error("reviewed export selection is incomplete");
        }
        request.selections.push_back({nodeId, static_cast<loupe::exporting::SelectionKind>(kind.toInt(-1))});
        request.hierarchyPaths.emplace(nodeId, hierarchyPath);
        request.outputLeafNames.emplace(nodeId, leafName);
        decoded.reviewedNodeOrder.push_back(nodeId);
    }
    const auto colors = object.value(QStringLiteral("colors")).toObject();
    for (auto entry = colors.begin(); entry != colors.end(); ++entry)
        decoded.colors.emplace(entry.key().toStdString(), entry.value().toString().toStdString());
    decoded.structure = decodeStructure(object.value(QStringLiteral("structure")).toObject());
    return decoded;
}

QByteArray encodeSnapshot(const loupe::import::ImportResult& imported, const loupe::units::UnitDecision& unitDecision)
{
    QJsonArray nodes;
    for (const auto& node : imported.snapshot.nodes) {
        QJsonObject object{
            {QStringLiteral("id"), QString::fromStdString(node.id)},
            {QStringLiteral("name"), QString::fromStdString(node.name)},
            {QStringLiteral("kind"), static_cast<int>(node.kind)},
            {QStringLiteral("parentId"), node.parentId ? QString::fromStdString(*node.parentId) : QString{}},
            {QStringLiteral("definitionId"), node.definitionId ? QString::fromStdString(*node.definitionId) : QString{}},
        };
        // Only where a part is defined more than once in the file; else the definition says it.
        if (node.partId) object.insert(QStringLiteral("partId"), QString::fromStdString(*node.partId));
        if (node.kind != loupe::domain::NodeKind::Definition) {
            // Where its own coordinate system is, row-major 3x4; left out when that is the file's.
            const auto& matrix = node.placement.columnMajor;
            constexpr std::array<double, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            if (matrix != identity) {
                QJsonArray placement;
                for (std::size_t row = 0; row < 3; ++row)
                    for (std::size_t column = 0; column < 4; ++column) placement.append(matrix[column * 4 + row]);
                object.insert(QStringLiteral("placement"), placement);
            }
            // The same component in every copy of a sub-assembly has the same path in the file.
            object.insert(QStringLiteral("componentPath"), QString::fromStdString(node.hierarchyPath));
            if (node.assemblyDefinition)
                object.insert(QStringLiteral("assemblyDefinition"), QString::fromStdString(*node.assemblyDefinition));
            if (!node.definitionName.empty() && node.definitionName != node.name)
                object.insert(QStringLiteral("definitionName"), QString::fromStdString(node.definitionName));
        }
        nodes.append(object);
    }
    QJsonArray geometry;
    for (std::size_t index = 0; index < imported.native->shapes.size() && index < imported.native->shapeNodeIds.size(); ++index) {
        geometry.append(QJsonObject{
            {QStringLiteral("nodeId"), QString::fromStdString(imported.native->shapeNodeIds[index])},
        });
    }
    return QJsonDocument(QJsonObject{
        {QStringLiteral("sourceHash"), QString::fromStdString(imported.snapshot.sourceHash)},
        {QStringLiteral("classification"), static_cast<int>(imported.snapshot.classification)},
        {QStringLiteral("definitionCount"), static_cast<qint64>(imported.definitionCount)},
        {QStringLiteral("occurrenceCount"), static_cast<qint64>(imported.occurrenceCount)},
        {QStringLiteral("nodes"), nodes},
        {QStringLiteral("geometry"), geometry},
        {QStringLiteral("effectiveUnit"), unitDecision.effectiveUnit == loupe::units::LengthUnit::Inch ? QStringLiteral("in") : QStringLiteral("mm")},
        {QStringLiteral("sourceToMillimeters"), unitDecision.sourceToMillimeters},
    }).toJson(QJsonDocument::Compact);
}

struct MeshSegment final {
    QString color;
    QVector<float> vertices;
    QVector<float> normals;
    QVector<quint32> indices;
    QVector<protocol::TopologyRange> topology;
};

struct EdgePayload final {
    QVector<float> vertices;
    QVector<quint32> indices;
    QVector<protocol::TopologyRange> topology;
};

struct TessellationProfile final {
    QString progressStage;
    double linearDeflectionMm{};
    double angularDeflectionRadians{};
    quint8 refinement{};
};

const TessellationProfile kPreviewProfile{
    QStringLiteral("Showing preview geometry"), 0.35, 0.42, 0};
const TessellationProfile kRefinedProfile{
    QStringLiteral("Refining viewport geometry"), 0.025, 0.12, 1};

QString colorString(const Quantity_ColorRGBA& color)
{
    // Quantity_Color holds LINEAR RGB; Red()/Green()/Blue() return it as such. A hex colour
    // is sRGB, which is also what STEP writes and what the CAD tool showed, so convert. Read
    // raw, a file's #CAD1EE came out as #979FDA -- every file colour darker and more
    // saturated in Loupe than in the CAD tool that set it.
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    color.GetRGB().Values(red, green, blue, Quantity_TOC_sRGB);
    const auto channel = [](const double value) {
        return QStringLiteral("%1").arg(std::clamp(qRound(value * 255.0), 0, 255), 2, 16, QLatin1Char('0'));
    };
    return (QStringLiteral("#") + channel(red) + channel(green) + channel(blue)).toUpper();
}

// A face's own colour, if it has one. Finding it searches the document's colour table for the
// face, which made colours most of the cost of encoding an assembly of repeated parts; the answer
// is the same for every copy of the face, so each is looked up once. Empty: no colour of its own.
using FaceColors = std::unordered_map<TopoDS_Shape, QString>;

QString faceColorFor(const occ::handle<XCAFDoc_ColorTool>& colors, const TopoDS_Face& face, FaceColors& faceColors)
{
    if (const auto found = faceColors.find(face); found != faceColors.end()) return found->second;
    Quantity_ColorRGBA color;
    QString value;
    if (colors && (colors->GetColor(face, XCAFDoc_ColorSurf, color) || colors->GetColor(face, XCAFDoc_ColorGen, color)))
        value = colorString(color);
    faceColors.emplace(face, value);
    return value;
}

// A body's colour where its face has none: the occurrence's, else its own when it is one of
// several solids in a part, else its definition's. No colour,
// rather than a stand-in one. A placeholder was indistinguishable from a part genuinely coloured
// that way, so the app could neither show its own neutral fallback (which the inspector swatch
// did, so the two disagreed) nor tell which parts to auto-colour.
QString bodyColorFor(const occ::handle<XCAFDoc_ColorTool>& colors, const TopoDS_Shape& shape,
                     const TDF_Label& occurrence, const TDF_Label& definition)
{
    Quantity_ColorRGBA color;
    const auto hasOwnColor = [&] {
        return !shape.IsSame(XCAFDoc_ShapeTool::GetShape(definition))
            && (colors->GetColor(shape, XCAFDoc_ColorSurf, color) || colors->GetColor(shape, XCAFDoc_ColorGen, color));
    };
    if (colors && (XCAFDoc_ColorTool::GetColor(occurrence, XCAFDoc_ColorSurf, color)
                   || XCAFDoc_ColorTool::GetColor(occurrence, XCAFDoc_ColorGen, color)
                   || hasOwnColor()
                   || XCAFDoc_ColorTool::GetColor(definition, XCAFDoc_ColorSurf, color)
                   || XCAFDoc_ColorTool::GetColor(definition, XCAFDoc_ColorGen, color))) {
        return colorString(color);
    }
    return {};
}

// A placement as the row-major 3x4 [R | t] (t in millimetres) an InstancePayload carries, when it
// is rigid. A mirrored or scaled one is not: drawn through a node it would turn the part inside
// out or change its size, so such a copy is sent as its own mesh in assembly coordinates.
std::optional<std::array<float, 12>> rigidPlacementMm(const gp_Trsf& placement, const double sourceToMillimeters)
{
    double rotation[3][3];
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 3; ++column) rotation[row][column] = placement.Value(row + 1, column + 1);
    for (int row = 0; row < 3; ++row) {
        for (int other = 0; other < 3; ++other) {
            double dot = 0.0;
            for (int column = 0; column < 3; ++column) dot += rotation[row][column] * rotation[other][column];
            if (std::abs(dot - (row == other ? 1.0 : 0.0)) > 1.0e-6) return std::nullopt;
        }
    }
    const auto determinant = rotation[0][0] * (rotation[1][1] * rotation[2][2] - rotation[1][2] * rotation[2][1])
                           - rotation[0][1] * (rotation[1][0] * rotation[2][2] - rotation[1][2] * rotation[2][0])
                           + rotation[0][2] * (rotation[1][0] * rotation[2][1] - rotation[1][1] * rotation[2][0]);
    if (determinant < 0.0) return std::nullopt;
    const auto translation = placement.TranslationPart();
    const double offsets[3]{translation.X(), translation.Y(), translation.Z()};
    std::array<float, 12> matrix{};
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column)
            matrix[static_cast<std::size_t>(row * 4 + column)] = static_cast<float>(rotation[row][column]);
        matrix[static_cast<std::size_t>(row * 4 + 3)] = static_cast<float>(offsets[row] * sourceToMillimeters);
    }
    return matrix;
}

void prepareTessellation(const TopoDS_Shape& shape, const double sourceToMillimeters,
                         const TessellationProfile& profile)
{
    const auto linearDeflection = std::clamp(profile.linearDeflectionMm / std::max(sourceToMillimeters, 1.0e-9), 1.0e-5, 1.0);
    BRepMesh_IncrementalMesh mesher(shape, linearDeflection, false, profile.angularDeflectionRadians, true);
}

// OCCT's GProp mass (a face area or edge length) can come back as a tiny
// negative value from floating-point roundoff on near-degenerate geometry.
// The wire protocol requires every topology measure to be finite and
// non-negative, so clamp numerical noise to zero here rather than emit a
// schema-invalid payload — which fails validation in encodeGeometry and, since
// that runs on the main thread's event loop, would terminate the whole worker.
float sanitizeMeasure(const double value)
{
    return (std::isfinite(value) && value > 0.0) ? static_cast<float>(value) : 0.0F;
}

// A face's area and radius, which the exact integration makes the costliest part of encoding a
// mesh. They depend only on the B-rep, so they are worked out once per face and reused by every
// copy of a part and by both tessellation passes.
struct FaceMeasure final {
    float areaMm2{};
    float radiusMm{};
    // A round face's centerline in the shape's own coordinates (source units), when it has one.
    std::optional<gp_Ax1> axis;
};
using FaceMeasures = std::unordered_map<TopoDS_Shape, FaceMeasure>;

FaceMeasure measureFace(const TopoDS_Face& face, const double sourceToMillimeters)
{
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(face, properties);
    float radiusMm = 0.0F;
    std::optional<gp_Ax1> axis;
    try {
        // The adaptor carries the face's own location, so the axis is in the shape's coordinates.
        const BRepAdaptor_Surface surface(face);
        switch (surface.GetType()) {
        case GeomAbs_Cylinder:
            radiusMm = static_cast<float>(surface.Cylinder().Radius() * sourceToMillimeters);
            axis = surface.Cylinder().Axis();
            break;
        case GeomAbs_Sphere:
            radiusMm = static_cast<float>(surface.Sphere().Radius() * sourceToMillimeters);
            break;
        case GeomAbs_Cone: axis = surface.Cone().Axis(); break;
        case GeomAbs_Torus: axis = surface.Torus().Axis(); break;
        case GeomAbs_SurfaceOfRevolution: axis = surface.AxeOfRevolution(); break;
        default: break;
        }
    } catch (const Standard_Failure&) {
        axis.reset();
    }
    return {sanitizeMeasure(properties.Mass() * sourceToMillimeters * sourceToMillimeters), sanitizeMeasure(radiusMm), axis};
}

// The face's axis placed as its mesh is, in millimetres, on its topology range.
void setAxis(protocol::TopologyRange& range, const std::optional<gp_Ax1>& axis, const gp_Trsf& placement,
             const double sourceToMillimeters)
{
    if (!axis) return;
    const auto placed = axis->Transformed(placement);
    const auto& origin = placed.Location();
    const auto& direction = placed.Direction();
    const std::array<double, 6> values{origin.X() * sourceToMillimeters, origin.Y() * sourceToMillimeters,
                                       origin.Z() * sourceToMillimeters, direction.X(), direction.Y(), direction.Z()};
    if (!std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v); })) return;
    range.axisOrigin = {static_cast<float>(values[0]), static_cast<float>(values[1]), static_cast<float>(values[2])};
    // Normalised again in single precision, so the payload's unit check holds.
    const double length = std::sqrt(values[3] * values[3] + values[4] * values[4] + values[5] * values[5]);
    if (!(length > 0.0)) return;
    range.axisDirection = {static_cast<float>(values[3] / length), static_cast<float>(values[4] / length),
                           static_cast<float>(values[5] / length)};
}

QVector<MeshSegment> encodeMesh(const TopoDS_Shape& shape, const gp_Trsf& placement, const double sourceToMillimeters,
                                const occ::handle<XCAFDoc_ColorTool>& colors,
                                const TDF_Label& occurrence, const TDF_Label& definition, FaceMeasures& faceMeasures,
                                FaceColors& faceColors)
{
    QHash<QString, int> segmentIndexes;
    std::optional<QString> bodyColor;
    QVector<MeshSegment> segments;
    TopTools_IndexedMapOfShape faceMap;
    TopExp::MapShapes(shape, TopAbs_FACE, faceMap);
    for (int faceIndex = 1; faceIndex <= faceMap.Extent(); ++faceIndex) {
        const auto face = TopoDS::Face(faceMap(faceIndex));
        TopLoc_Location location;
        const auto triangulation = BRep_Tool::Triangulation(face, location);
        if (triangulation.IsNull()) continue;
        auto color = faceColorFor(colors, face, faceColors);
        if (color.isEmpty()) {
            if (!bodyColor) bodyColor = bodyColorFor(colors, shape, occurrence, definition);
            color = *bodyColor;
        }
        const auto segmentIndex = segmentIndexes.value(color, -1);
        if (segmentIndex < 0) {
            segmentIndexes.insert(color, segments.size());
            segments.append({color, {}, {}, {}, {}});
        }
        auto& segment = segments[segmentIndexes.value(color)];
        const int vertexOffset = segment.vertices.size() / 3;
        const auto transform = placement.Multiplied(location.Transformation());
        // Copies of a part share its triangulation, so its normals are computed once.
        if (!triangulation->HasNormals()) BRepLib_ToolTriangulatedShape::ComputeNormals(face, triangulation);
        const auto firstIndex = static_cast<quint32>(segment.indices.size());
        for (int node = 1; node <= triangulation->NbNodes(); ++node) {
            const auto point = triangulation->Node(node).Transformed(transform);
            segment.vertices.append(static_cast<float>(point.X() * sourceToMillimeters));
            segment.vertices.append(static_cast<float>(point.Y() * sourceToMillimeters));
            segment.vertices.append(static_cast<float>(point.Z() * sourceToMillimeters));
            auto normal = triangulation->HasNormals() ? triangulation->Normal(node) : gp_Dir{0.0, 0.0, 1.0};
            normal.Transform(transform);
            if (face.Orientation() == TopAbs_REVERSED) normal.Reverse();
            segment.normals.append(static_cast<float>(normal.X()));
            segment.normals.append(static_cast<float>(normal.Y()));
            segment.normals.append(static_cast<float>(normal.Z()));
        }
        for (int triangle = 1; triangle <= triangulation->NbTriangles(); ++triangle) {
            int first = 0;
            int second = 0;
            int third = 0;
            triangulation->Triangle(triangle).Get(first, second, third);
            if (face.Orientation() == TopAbs_REVERSED) std::swap(second, third);
            segment.indices.append(static_cast<quint32>(vertexOffset + first - 1));
            segment.indices.append(static_cast<quint32>(vertexOffset + second - 1));
            segment.indices.append(static_cast<quint32>(vertexOffset + third - 1));
        }
        auto measure = faceMeasures.find(faceMap(faceIndex));
        if (measure == faceMeasures.end()) measure = faceMeasures.emplace(faceMap(faceIndex), measureFace(face, sourceToMillimeters)).first;
        protocol::TopologyRange range{static_cast<quint32>(faceIndex), protocol::TopologyKind::Face,
                                      firstIndex, static_cast<quint32>(segment.indices.size()) - firstIndex,
                                      measure->second.areaMm2, measure->second.radiusMm};
        setAxis(range, measure->second.axis, placement, sourceToMillimeters);
        segment.topology.append(range);
    }
    return segments;
}

// An edge's polyline in its part's own coordinates, with its length and radius. Every copy of a
// part draws the same polyline, placed differently, so within one tessellation pass it is
// sampled once. Empty points mark an edge that draws nothing (degenerate, or unreadable).
struct EdgeSample final {
    std::vector<gp_Pnt> points;
    float lengthMm{};
    float radiusMm{};
};
using EdgeSamples = std::unordered_map<TopoDS_Shape, EdgeSample>;

EdgeSample sampleEdge(const TopoDS_Edge& edge, const double sourceToMillimeters, const double linearDeflection,
                      const TessellationProfile& profile)
{
    EdgeSample sample;
    if (BRep_Tool::Degenerated(edge)) return sample;
    try {
        const BRepAdaptor_Curve curve(edge);
        const auto first = curve.FirstParameter();
        const auto last = curve.LastParameter();
        if (!std::isfinite(first) || !std::isfinite(last) || qFuzzyCompare(first, last)) return sample;
        const GCPnts_TangentialDeflection points(curve, first, last, profile.angularDeflectionRadians, linearDeflection, 2);
        if (points.NbPoints() < 2) return sample;
        GProp_GProps properties;
        BRepGProp::LinearProperties(edge, properties);
        sample.lengthMm = sanitizeMeasure(properties.Mass() * sourceToMillimeters);
        sample.radiusMm = curve.GetType() == GeomAbs_Circle
            ? sanitizeMeasure(curve.Circle().Radius() * sourceToMillimeters) : 0.0F;
        sample.points.reserve(static_cast<std::size_t>(points.NbPoints()));
        for (int pointIndex = 1; pointIndex <= points.NbPoints(); ++pointIndex) sample.points.push_back(points.Value(pointIndex));
    } catch (const Standard_Failure&) {
        sample.points.clear();
    }
    return sample;
}

EdgePayload encodeEdges(const TopoDS_Shape& shape, const gp_Trsf& placement, const double sourceToMillimeters,
                        const TessellationProfile& profile, EdgeSamples& edgeSamples)
{
    EdgePayload payload;
    TopTools_IndexedMapOfShape edgeMap;
    TopExp::MapShapes(shape, TopAbs_EDGE, edgeMap);
    const auto linearDeflection = std::clamp(profile.linearDeflectionMm / std::max(sourceToMillimeters, 1.0e-9), 1.0e-5, 1.0);
    for (int edgeIndex = 1; edgeIndex <= edgeMap.Extent(); ++edgeIndex) {
        auto sample = edgeSamples.find(edgeMap(edgeIndex));
        if (sample == edgeSamples.end()) {
            sample = edgeSamples.emplace(edgeMap(edgeIndex),
                                         sampleEdge(TopoDS::Edge(edgeMap(edgeIndex)), sourceToMillimeters, linearDeflection, profile)).first;
        }
        const auto& points = sample->second.points;
        if (points.size() < 2) continue;
        const auto firstVertex = static_cast<quint32>(payload.vertices.size() / 3);
        const auto firstIndex = static_cast<quint32>(payload.indices.size());
        for (quint32 pointIndex = 0; pointIndex < points.size(); ++pointIndex) {
            const auto point = points[pointIndex].Transformed(placement);
            payload.vertices.append(static_cast<float>(point.X() * sourceToMillimeters));
            payload.vertices.append(static_cast<float>(point.Y() * sourceToMillimeters));
            payload.vertices.append(static_cast<float>(point.Z() * sourceToMillimeters));
            if (pointIndex > 0) {
                payload.indices.append(firstVertex + pointIndex - 1);
                payload.indices.append(firstVertex + pointIndex);
            }
        }
        payload.topology.append({static_cast<quint32>(edgeIndex), protocol::TopologyKind::Edge,
                                 firstIndex, static_cast<quint32>(payload.indices.size()) - firstIndex,
                                 sample->second.lengthMm, sample->second.radiusMm});
    }
    return payload;
}

} // namespace

struct WorkerServer::DocumentSession final {
    import::ImportResult imported;
    units::UnitDecision unitDecision;
};

WorkerServer::WorkerServer(QObject* parent)
    : QObject(parent)
{
    connect(&server_, &QLocalServer::newConnection, this, &WorkerServer::acceptConnection);
}

bool WorkerServer::listen(const QString& serverName)
{
    QLocalServer::removeServer(serverName);
    return server_.listen(serverName);
}

void WorkerServer::acceptConnection()
{
    if (socket_) {
        server_.nextPendingConnection()->disconnectFromServer();
        return;
    }
    socket_ = server_.nextPendingConnection();
    commandFrames_.clear();
    connect(socket_, &QLocalSocket::readyRead, this, &WorkerServer::readCommands);
    connect(socket_, &QLocalSocket::disconnected, this, [this] {
        for (const auto& job : std::as_const(activeSessions_)) job->canceled.store(true);
        for (const auto& job : std::as_const(activeExports_)) job->canceled.store(true);
        socket_.clear();
        server_.close();
        QCoreApplication::quit();
    });
    send({{QStringLiteral("type"), QStringLiteral("ready")}});
    holdUntilConnected_ = false;
    for (const auto& frame : std::exchange(heldFrames_, {})) socket_->write(frame);
    socket_->flush();
}

void WorkerServer::openBeforeConnection(const std::uint64_t requestId, const QString& path)
{
    holdUntilConnected_ = true;
    open(requestId, path, std::nullopt);
    // An app that never connects (it crashed, or was closed first) must not leave this
    // process behind for good.
    QTimer::singleShot(120'000, this, [this] {
        if (!socket_ && holdUntilConnected_) QCoreApplication::quit();
    });
}

void WorkerServer::readCommands()
{
    if (!socket_) return;
    try {
        commandFrames_.append(socket_->readAll());
    } catch (const protocol::ProtocolError&) {
        fail(0, QStringLiteral("protocol_error"), QStringLiteral("Worker command exceeds frame bounds"));
        socket_->disconnectFromServer();
        return;
    }
    for (;;) {
        try {
            const auto frame = commandFrames_.take();
            if (!frame) return;
            if (frame->type != protocol::FrameType::ControlJson) {
                throw protocol::ProtocolError("Worker commands must be control frames");
            }
            const auto command = protocol::decodeCommand(frame->payload);
            std::visit([this](const auto& value) {
                using Value = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<Value, protocol::OpenFile>) {
                    open(value.requestId, value.path, value.unitOverride);
                } else if constexpr (std::is_same_v<Value, protocol::Cancel>) {
                    cancel(value.requestId);
                } else if constexpr (std::is_same_v<Value, protocol::ExecuteExportPlan>) {
                    executeExportPlan(value.requestId, value.planJson, value.fingerprint);
                } else if constexpr (std::is_same_v<Value, protocol::ExecuteDrawingPlan>) {
                    executeDrawingPlan(value.requestId, value.planJson, value.fingerprint);
                } else if constexpr (std::is_same_v<Value, protocol::RequestDrawingPreview>) {
                    requestDrawingPreview(value.requestId, value.requestJson, value.revision);
                } else if constexpr (std::is_same_v<Value, protocol::ExportAssembly>) {
                    exportAssembly(value);
                }
            }, command);
        } catch (const protocol::ProtocolError&) {
            fail(0, QStringLiteral("protocol_error"), QStringLiteral("Invalid worker command"));
        }
    }
}

void WorkerServer::send(QJsonObject event)
{
    if (!socket_ && !holdUntilConnected_) {
        return;
    }
    event.insert(QStringLiteral("version"), QJsonObject{{QStringLiteral("major"), 2}, {QStringLiteral("minor"), 0}});
    auto frame = protocol::encodeFrame(protocol::FrameType::ControlJson, QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n');
    if (!socket_) {
        heldFrames_.append(std::move(frame));
        return;
    }
    socket_->write(frame);
    socket_->flush();
}

void WorkerServer::sendGeometry(const protocol::GeometryPayload& payload)
{
    if (!socket_ && !holdUntilConnected_) return;
    // encodeGeometry validates the payload and throws ProtocolError on any
    // malformed body. This runs on the main thread via a queued call from the
    // tessellation thread, so an escaping exception has no handler and would
    // terminate the whole worker (observed as WER 0xC0000409). Contain it: drop
    // the offending body and keep the import alive rather than crashing.
    QByteArray frame;
    try {
        frame = protocol::encodeFrame(protocol::FrameType::Geometry, protocol::encodeGeometry(payload));
    } catch (const std::exception& error) {
        qWarning("loupe-worker: dropping geometry payload that failed to encode: %s", error.what());
        return;
    }
    if (!socket_) {
        heldFrames_.append(std::move(frame));
        return;
    }
    socket_->write(frame);
    socket_->flush();
}

void WorkerServer::fail(const std::uint64_t requestId, const QString& code, const QString& message)
{
    send({{QStringLiteral("type"), QStringLiteral("failed")}, {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
          {QStringLiteral("code"), code}, {QStringLiteral("message"), message}, {QStringLiteral("recoverable"), true}});
}

void WorkerServer::open(const std::uint64_t requestId, const QString& path, const std::optional<protocol::UnitOverride>& unitOverride)
{
    if (!QFileInfo::exists(path)) {
        fail(requestId, QStringLiteral("read_failed"), QStringLiteral("The requested file does not exist"));
        return;
    }
    if (!activeSessions_.isEmpty() || !activeExports_.isEmpty()) {
        fail(requestId, QStringLiteral("busy"), QStringLiteral("A request is already active"));
        return;
    }
    documentSession_.reset();
    const auto job = std::make_shared<ImportJob>();
    activeSessions_.insert(requestId, job);
    const auto unit = unitOverride ? unitOverride->unit : QString{};
    const auto factor = unitOverride ? unitOverride->customFactor : 1.0;
    const auto reason = unitOverride ? unitOverride->reason : QString{};
    QTimer::singleShot(25, this, [this, requestId, path, unit, factor, reason, job] {
        if (job->canceled.load()) {
            activeSessions_.remove(requestId);
            return;
        }
        QPointer<WorkerServer> server(this);
        auto post = [server](QJsonObject event) {
            if (!server) return;
            QMetaObject::invokeMethod(server, [server, event = std::move(event)] {
                if (server) server->send(event);
            }, Qt::QueuedConnection);
        };
        // finalEvent goes out only after the job is released. "Ready" used to be posted from
        // the import thread before finish() was queued, so a client acting on it at once could
        // be answered "busy" -- a request is still active -- whenever that thread was
        // descheduled between the two.
        auto finish = [server, requestId, job](std::optional<QJsonObject> finalEvent = std::nullopt) {
            if (!server) return;
            QMetaObject::invokeMethod(server, [server, requestId, job, finalEvent = std::move(finalEvent)] {
                if (server && server->activeSessions_.value(requestId) == job) server->activeSessions_.remove(requestId);
                if (server && finalEvent) server->send(*finalEvent);
            }, Qt::QueuedConnection);
        };
        auto retain = [server, requestId, job](const std::shared_ptr<DocumentSession>& session) {
            if (!server) return;
            QMetaObject::invokeMethod(server, [server, requestId, job, session] {
                if (server && server->activeSessions_.value(requestId) == job) server->documentSession_ = session;
            }, Qt::QueuedConnection);
        };
        auto postGeometry = [server](protocol::GeometryPayload payload) {
            if (!server) return;
            QMetaObject::invokeMethod(server, [server, payload = std::move(payload)] {
                if (server) server->sendGeometry(payload);
            }, Qt::QueuedConnection);
        };
        auto* thread = QThread::create([requestId, path, unit, factor, reason, job, post, postGeometry, finish, retain] {
            QElapsedTimer elapsed;
            elapsed.start();
            qint64 treeReadyMs = 0;
            qint64 firstGeometryMs = 0;
            qint64 previewReadyMs = 0;
            qint64 previewTriangleCount = 0;
            qint64 refinedTriangleCount = 0;
            const auto progress = [requestId, &post](const QString& stage, const double fraction) {
                post({{QStringLiteral("type"), QStringLiteral("progress")}, {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                      {QStringLiteral("stage"), stage}, {QStringLiteral("fraction"), fraction}});
            };
            try {
                // Each stage's share of the bar is its typical share of the time, measured on
                // a 12-part 1.5 MB assembly and a 29-part demo stage (within a few percent of
                // each other): parse ~10%, translate ~32%, preview ~24%, refine ~33%. A bar that
                // misjudges a stage skews the remaining-time estimate: it once gave translation
                // 45% and refinement 19%, so the estimate started at half the truth and crept up.
                // Refinement was ~50% until mass properties moved off it and parts were meshed
                // across all cores; assemblies of many repeated parts still mesh for longer.
                progress(QStringLiteral("Reading STEP file"), 0.01);
                if (job->canceled.load()) { finish(); return; }
                auto imported = import::StepImporter{}.read(path.toStdString(), [&progress](const double fraction) {
                    progress(QStringLiteral("Translating XCAF assembly"), 0.10 + 0.32 * fraction);
                });
                if (job->canceled.load()) { finish(); return; }
                progress(QStringLiteral("Building assembly tree and colors"), 0.42);
                const auto unitDecision = loupe::units::decide(imported.unitEvidence, toUnitOverride(unit, factor, reason));
                auto documentSession = std::make_shared<DocumentSession>(DocumentSession{std::move(imported), unitDecision});
                const auto& sessionImport = documentSession->imported;
                const auto snapshot = encodeSnapshot(sessionImport, unitDecision);
                if (job->canceled.load()) { finish(); return; }
                progress(QStringLiteral("Preparing viewport geometry"), 0.43);
                post({{QStringLiteral("type"), QStringLiteral("snapshotReady")}, {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                      {QStringLiteral("snapshotBase64"), QString::fromLatin1(snapshot.toBase64())}});
                treeReadyMs = elapsed.elapsed();
                const auto shapeCount = std::min({sessionImport.native->shapes.size(), sessionImport.native->shapePlacements.size(), sessionImport.native->shapeNodeIds.size(),
                                                  sessionImport.native->definitionLabels.size(), sessionImport.native->definitionIds.size()});
                const auto colors = XCAFDoc_DocumentTool::ColorTool(sessionImport.native->document->Main());
                // Native coordinates to millimetres. The same product export and drawing use,
                // so the viewer, measurements and mass cannot disagree with a written file:
                // the reviewed factor applies to the file's own numbers, and the rebase takes
                // OCCT's normalised native coordinates back to those numbers first.
                const auto nativeToMillimeters = unitDecision.sourceToMillimeters
                    * loupe::exporting::detail::nativeUnitRebase(sessionImport);
                // Mass properties (volume, area, bounds) and the topology summary, worked out once
                // per distinct shape -- every copy of a part has the same ones -- on a background
                // thread while the viewport geometry is meshed and streamed. They run on copies:
                // meshing writes triangulations and polygons into the shapes' edges and faces,
                // which the integration reads, so sharing them across threads would race. A copy
                // that shares the geometry costs a few percent of the integration.
                std::vector<TopoDS_Shape> analysisShapes;
                std::vector<TopoDS_Shape> analysisSources;
                std::vector<std::vector<QString>> analysisNodeIds;
                {
                    std::unordered_map<TopoDS_Shape, std::size_t> analysisIndexByShape;
                    for (std::size_t index = 0; index < shapeCount; ++index) {
                        const auto& shape = sessionImport.native->shapes[index];
                        auto found = analysisIndexByShape.find(shape);
                        if (found == analysisIndexByShape.end()) {
                            found = analysisIndexByShape.emplace(shape, analysisShapes.size()).first;
                            TopoDS_Shape copy;
                            try {
                                copy = BRepBuilderAPI_Copy(shape, false, false).Shape();
                            } catch (const Standard_Failure&) {
                            }
                            analysisShapes.push_back(copy);
                            analysisSources.push_back(shape);
                            analysisNodeIds.emplace_back();
                        }
                        analysisNodeIds[found->second].push_back(QString::fromStdString(sessionImport.native->shapeNodeIds[index]));
                    }
                }
                struct ShapeMetadata final {
                    inspection::GeometryAnalysis analysis;
                    inspection::TopologyAnalysis topology;
                };
                std::vector<ShapeMetadata> analysisResults(analysisShapes.size());
                // Its own pool, not OCCT's: an OCCT parallel loop takes every thread of the pool
                // it runs on, so sharing one with the mesher would leave the mesher a single core.
                // Declared after what its tasks read, so its destructor waits for them -- on every
                // way out of this scope, cancellation and errors included -- before those go.
                QThreadPool analysisPool;
                analysisPool.setMaxThreadCount(std::max(1, QThread::idealThreadCount()));
                // Raised when this scope is left early -- an error, not only a cancel -- so the
                // queued analyses are skipped rather than run for a result no one will read.
                // Declared after the pool, so it is raised before the pool waits.
                std::atomic<bool> abandonAnalysis{false};
                struct RaiseOnExit final {
                    std::atomic<bool>& flag;
                    ~RaiseOnExit() { flag.store(true); }
                } raiseAbandonOnExit{abandonAnalysis};
                for (std::size_t shapeIndex = 0; shapeIndex < analysisShapes.size(); ++shapeIndex) {
                    analysisPool.start([&analysisShapes, &analysisResults, &abandonAnalysis, job, nativeToMillimeters, shapeIndex] {
                        const auto& shape = analysisShapes[shapeIndex];
                        if (shape.IsNull() || job->canceled.load() || abandonAnalysis.load()) return;
                        try {
                            auto& result = analysisResults[shapeIndex];
                            result.analysis = inspection::analyze(shape, nativeToMillimeters);
                            result.topology = inspection::analyzeTopology(shape, nativeToMillimeters);
                        } catch (const Standard_Failure&) {
                        }
                    });
                }

                // Distinct part shapes in the order the bodies first need them, so meshing can run
                // ahead in batches. One mesher call over many parts spreads their faces across
                // every core; a call per part left small parts on one core while the rest idled.
                // Batches, not one call for everything, keep the first geometry and the progress
                // bar arriving early on a large assembly.
                struct MeshItem final {
                    QString definitionId;
                    TopoDS_Shape shape;
                    int faceCount{};
                };
                std::vector<MeshItem> meshOrder;
                int totalFaceCount = 0;
                {
                    QSet<QString> seen;
                    for (std::size_t index = 0; index < shapeCount; ++index) {
                        const auto definitionId = QString::fromStdString(sessionImport.native->definitionIds[index]);
                        if (seen.contains(definitionId)) continue;
                        seen.insert(definitionId);
                        auto definitionShape = XCAFDoc_ShapeTool::GetShape(sessionImport.native->definitionLabels[index]);
                        TopTools_IndexedMapOfShape faces;
                        TopExp::MapShapes(definitionShape, TopAbs_FACE, faces);
                        totalFaceCount += faces.Extent();
                        meshOrder.push_back({definitionId, std::move(definitionShape), faces.Extent()});
                    }
                }
                const int batchFaceCount = std::max(256, totalFaceCount / 8);
                // Face areas are exact, so they hold for both passes; edge polylines depend on the
                // pass's tolerance, so they are sampled afresh for each.
                FaceMeasures faceMeasures;
                FaceColors faceColors;
                // Keys of the shared meshes (per shape and body colour) and edges (per shape),
                // the same in both passes, so the refined tessellation replaces the preview's.
                std::unordered_map<TopoDS_Shape, QHash<QString, QString>> sharedMeshKeys;
                std::unordered_map<TopoDS_Shape, QString> sharedEdgeKeys;
                int sharedKeyCounter = 0;

                // How long each body took in the preview pass. Refinement repeats the same work
                // body by body at finer tolerance, so these weight its progress: a uniform step
                // per body let one large part stall the bar while the estimate climbed.
                std::vector<double> previewSeconds(shapeCount, 0.0);
                const auto sendProfile = [&](const TessellationProfile& profile, const double start, const double end) {
                    const bool preview = profile.refinement == kPreviewProfile.refinement;
                    double totalWeight = 0.0;
                    for (const auto seconds : previewSeconds) totalWeight += seconds;
                    const bool weighted = !preview && totalWeight > 0.0;
                    double doneWeight = 0.0;
                    QSet<QString> preparedDefinitions;
                    std::size_t nextToMesh = 0;
                    EdgeSamples edgeSamples;
                    // The shared meshes and edges this pass has sent: each pass sends its own
                    // tessellation once, then places it for every copy.
                    QHash<QString, QVector<QPair<qsizetype, QString>>> sentSegments;
                    QHash<QString, qint64> sentTriangles;
                    QHash<QString, bool> sentEdges;
                    for (std::size_t index = 0; index < shapeCount; ++index) {
                        if (job->canceled.load()) return false;
                        QElapsedTimer bodyTimer;
                        bodyTimer.start();
                        const auto& shape = sessionImport.native->shapes[index];
                        const auto nodeId = QString::fromStdString(sessionImport.native->shapeNodeIds[index]);
                        const auto definitionId = QString::fromStdString(sessionImport.native->definitionIds[index]);
                        while (!preparedDefinitions.contains(definitionId) && nextToMesh < meshOrder.size()) {
                            BRep_Builder builder;
                            TopoDS_Compound batch;
                            builder.MakeCompound(batch);
                            // The first batch is the first part alone, so geometry appears as soon as before.
                            const int target = nextToMesh == 0 ? 1 : batchFaceCount;
                            int faces = 0;
                            do {
                                const auto& item = meshOrder[nextToMesh++];
                                builder.Add(batch, item.shape);
                                preparedDefinitions.insert(item.definitionId);
                                faces += item.faceCount;
                            } while (nextToMesh < meshOrder.size() && faces < target);
                            prepareTessellation(batch, nativeToMillimeters, profile);
                        }
                        const auto& placement = sessionImport.native->shapePlacements[index];
                        const auto countTriangles = [&](const qint64 triangles) {
                            if (firstGeometryMs == 0) firstGeometryMs = elapsed.elapsed();
                            if (preview) previewTriangleCount += triangles;
                            else refinedTriangleCount += triangles;
                        };
                        const auto rigidPlacement = rigidPlacementMm(placement, nativeToMillimeters);
                        if (!rigidPlacement) {
                            // Mirrored or scaled: drawn as its own mesh, in assembly coordinates.
                            const auto segments = encodeMesh(shape, placement, nativeToMillimeters, colors,
                                                             sessionImport.native->labels[index], sessionImport.native->definitionLabels[index],
                                                             faceMeasures, faceColors);
                            if (job->canceled.load()) return false;
                            for (qsizetype segmentIndex = 0; segmentIndex < segments.size(); ++segmentIndex) {
                                if (job->canceled.load()) return false;
                                const auto& segment = segments[segmentIndex];
                                if (segment.indices.isEmpty()) continue;
                                countTriangles(static_cast<qint64>(segment.indices.size() / 3));
                                postGeometry(protocol::MeshPayload{requestId, requestId, nodeId, nodeId,
                                                                   QStringLiteral("%1:%2").arg(nodeId).arg(segmentIndex), segment.color,
                                                                   profile.refinement, segment.vertices, segment.normals, segment.indices,
                                                                   segment.topology});
                            }
                            const auto edges = encodeEdges(shape, placement, nativeToMillimeters, profile, edgeSamples);
                            if (!edges.indices.isEmpty()) {
                                postGeometry(protocol::EdgePayload{requestId, requestId, nodeId, nodeId, profile.refinement,
                                                                   edges.vertices, edges.indices, edges.topology});
                            }
                        } else {
                            // Every copy of a part draws one shared mesh, sent once per pass in the
                            // part's own coordinates, and is sent only where it goes. Copies whose
                            // body colour differs share no mesh: faces without their own colour take it.
                            const auto bodyColor = bodyColorFor(colors, shape, sessionImport.native->labels[index],
                                                                sessionImport.native->definitionLabels[index]);
                            auto& keysByColor = sharedMeshKeys[shape];
                            auto meshKey = keysByColor.value(bodyColor);
                            if (meshKey.isEmpty()) {
                                meshKey = QStringLiteral("shared-mesh-%1").arg(++sharedKeyCounter);
                                keysByColor.insert(bodyColor, meshKey);
                            }
                            if (!sentSegments.contains(meshKey)) {
                                const auto segments = encodeMesh(shape, gp_Trsf(), nativeToMillimeters, colors,
                                                                 sessionImport.native->labels[index], sessionImport.native->definitionLabels[index],
                                                                 faceMeasures, faceColors);
                                if (job->canceled.load()) return false;
                                QVector<QPair<qsizetype, QString>> sent;
                                for (qsizetype segmentIndex = 0; segmentIndex < segments.size(); ++segmentIndex) {
                                    const auto& segment = segments[segmentIndex];
                                    if (segment.indices.isEmpty()) continue;
                                    const auto sourceKey = QStringLiteral("%1:%2").arg(meshKey).arg(segmentIndex);
                                    protocol::MeshPayload shared{requestId, requestId, definitionId, sourceKey, sourceKey, segment.color,
                                                                 profile.refinement, segment.vertices, segment.normals, segment.indices,
                                                                 segment.topology};
                                    shared.shared = true;
                                    postGeometry(std::move(shared));
                                    sent.append({segmentIndex, segment.color});
                                    sentTriangles.insert(sourceKey, static_cast<qint64>(segment.indices.size() / 3));
                                }
                                sentSegments.insert(meshKey, sent);
                            }
                            for (const auto& [segmentIndex, color] : std::as_const(sentSegments[meshKey])) {
                                if (job->canceled.load()) return false;
                                const auto sourceKey = QStringLiteral("%1:%2").arg(meshKey).arg(segmentIndex);
                                countTriangles(sentTriangles.value(sourceKey));
                                postGeometry(protocol::InstancePayload{requestId, requestId, nodeId,
                                                                       QStringLiteral("%1:%2").arg(nodeId).arg(segmentIndex), sourceKey, color,
                                                                       profile.refinement, false, *rigidPlacement});
                            }
                            auto& edgeKey = sharedEdgeKeys[shape];
                            if (edgeKey.isEmpty()) edgeKey = QStringLiteral("shared-edges-%1").arg(++sharedKeyCounter);
                            if (!sentEdges.contains(edgeKey)) {
                                const auto edges = encodeEdges(shape, gp_Trsf(), nativeToMillimeters, profile, edgeSamples);
                                if (!edges.indices.isEmpty()) {
                                    protocol::EdgePayload shared{requestId, requestId, definitionId, edgeKey, profile.refinement,
                                                                 edges.vertices, edges.indices, edges.topology};
                                    shared.shared = true;
                                    postGeometry(std::move(shared));
                                }
                                sentEdges.insert(edgeKey, !edges.indices.isEmpty());
                            }
                            if (sentEdges.value(edgeKey)) {
                                postGeometry(protocol::InstancePayload{requestId, requestId, nodeId, {}, edgeKey, {},
                                                                       profile.refinement, true, *rigidPlacement});
                            }
                        }
                        if (preview) previewSeconds[index] = static_cast<double>(bodyTimer.nsecsElapsed()) * 1.0e-9;
                        doneWeight += weighted ? previewSeconds[index] : 1.0;
                        const auto fraction = shapeCount == 0 ? end
                            : start + (end - start) * std::min(1.0, doneWeight / (weighted ? totalWeight : static_cast<double>(shapeCount)));
                        progress(profile.progressStage, fraction);
                    }
                    return true;
                };
                if (!sendProfile(kPreviewProfile, 0.43, 0.67)) { finish(); return; }
                previewReadyMs = elapsed.elapsed();
                progress(QStringLiteral("Preview ready - refining geometry"), 0.67);
                if (!sendProfile(kRefinedProfile, 0.67, 0.99)) { finish(); return; }
                // Usually done by now; it ran alongside both passes.
                analysisPool.waitForDone();
                if (job->canceled.load()) { finish(); return; }
                for (std::size_t shapeIndex = 0; shapeIndex < analysisShapes.size(); ++shapeIndex) {
                    auto result = analysisResults[shapeIndex];
                    if (!result.analysis.valid) continue;
                    // Bounds from the meshed original, not the copy: OCCT bounds a meshed shape by
                    // its triangulation, which is what the viewport shows and what these always were.
                    const auto bounds = inspection::measureBounds(analysisSources[shapeIndex], nativeToMillimeters);
                    if (!bounds) continue;
                    result.analysis.boundsMm = *bounds;
                    for (const auto& nodeId : analysisNodeIds[shapeIndex]) {
                        post({{QStringLiteral("type"), QStringLiteral("componentMetadata")},
                              {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                              {QStringLiteral("nodeId"), nodeId},
                              {QStringLiteral("surfaceAreaMm2"), result.analysis.surfaceAreaMm2},
                              {QStringLiteral("volumeMm3"), result.analysis.volumeMm3},
                              {QStringLiteral("boundsMm"), QJsonObject{{QStringLiteral("width"), result.analysis.boundsMm.width},
                                                                      {QStringLiteral("height"), result.analysis.boundsMm.height},
                                                                      {QStringLiteral("depth"), result.analysis.boundsMm.depth}}},
                              {QStringLiteral("longestEdgeMm"), result.topology.longestEdgeMm},
                              {QStringLiteral("circularRadiusMm"), result.topology.circularRadiusMm},
                              {QStringLiteral("planarFaceCount"), result.topology.planarFaceCount}});
                    }
                }
                if (!job->canceled.load()) {
                    retain(documentSession);
                    post({{QStringLiteral("type"), QStringLiteral("importMetrics")},
                          {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                          {QStringLiteral("sourceName"), QFileInfo(path).fileName()},
                          {QStringLiteral("sourceHash"), QString::fromStdString(sessionImport.snapshot.sourceHash)},
                          {QStringLiteral("stepReadMs"), static_cast<qint64>(sessionImport.phaseTimes.stepReadMs)},
                          {QStringLiteral("xcafTransferMs"), static_cast<qint64>(sessionImport.phaseTimes.xcafTransferMs)},
                          {QStringLiteral("snapshotBuildMs"), static_cast<qint64>(sessionImport.phaseTimes.snapshotBuildMs)},
                          {QStringLiteral("treeReadyMs"), treeReadyMs},
                          {QStringLiteral("firstGeometryMs"), firstGeometryMs},
                          {QStringLiteral("previewReadyMs"), previewReadyMs},
                          {QStringLiteral("finalReadyMs"), elapsed.elapsed()},
                          {QStringLiteral("previewTriangleCount"), previewTriangleCount},
                          {QStringLiteral("refinedTriangleCount"), refinedTriangleCount},
                          {QStringLiteral("bodyCount"), static_cast<int>(shapeCount)},
                          {QStringLiteral("allocator"), activeAllocator()}});
                    finish(QJsonObject{{QStringLiteral("type"), QStringLiteral("progress")},
                                       {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                                       {QStringLiteral("stage"), QStringLiteral("Ready")},
                                       {QStringLiteral("fraction"), 1.0}});
                    return;
                }
            } catch (const std::exception&) {
                if (!job->canceled.load()) post({{QStringLiteral("type"), QStringLiteral("failed")}, {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                                                  {QStringLiteral("code"), QStringLiteral("import_failed")}, {QStringLiteral("message"), QStringLiteral("The STEP file could not be imported")},
                                                  {QStringLiteral("recoverable"), true}});
            }
            finish();
        });
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        thread->start();
    });
}

namespace {

template <typename Session>
loupe::import::ImportResult arrangedForExport(const Session& session, const loupe::exporting::AssemblyStructure& structure)
{
    return loupe::exporting::arranged(session.imported, structure,
                                      session.unitDecision.sourceToMillimeters
                                          * loupe::exporting::detail::nativeUnitRebase(session.imported));
}

} // namespace

void WorkerServer::executeExportPlan(const std::uint64_t requestId, const QByteArray& planJson,
                                     const QString& fingerprint)
{
    if (!documentSession_) {
        fail(requestId, QStringLiteral("document_not_ready"),
             QStringLiteral("Wait for geometry refinement to finish before exporting"));
        return;
    }
    if (!activeSessions_.isEmpty() || !activeExports_.isEmpty()) {
        fail(requestId, QStringLiteral("busy"), QStringLiteral("Another worker request is already active"));
        return;
    }

    std::optional<loupe::exporting::ExportPlan> reviewedPlan;
    std::vector<std::string> reviewedNodeOrder;
    loupe::exporting::ColorOverrides colors;
    loupe::exporting::AssemblyStructure structure;
    try {
        auto decoded = decodeExportPlan(planJson);
        colors = std::move(decoded.colors);
        structure = std::move(decoded.structure);
        reviewedNodeOrder = std::move(decoded.reviewedNodeOrder);
        reviewedPlan.emplace(loupe::exporting::buildPlan(decoded.request));
        if (QString::fromStdString(reviewedPlan->fingerprint()) != fingerprint) {
            throw std::runtime_error("reviewed export plan changed before execution");
        }
        const QFileInfo destination(QString::fromStdString(decoded.request.destination));
        if (!destination.exists() || !destination.isDir() || !destination.isWritable()) {
            throw std::runtime_error("export destination is not a writable folder");
        }
    } catch (const std::exception& error) {
        fail(requestId, QStringLiteral("export_gate_failed"), QString::fromUtf8(error.what()));
        return;
    }

    const auto document = documentSession_;
    std::vector<int> reviewedRowIndexes;
    reviewedRowIndexes.reserve(reviewedPlan->outputs().size());
    for (const auto& output : reviewedPlan->outputs()) {
        const auto found = std::ranges::find(reviewedNodeOrder, output.nodeId());
        if (found == reviewedNodeOrder.end()) {
            fail(requestId, QStringLiteral("export_gate_failed"),
                 QStringLiteral("reviewed output order is incomplete"));
            return;
        }
        reviewedRowIndexes.push_back(static_cast<int>(std::distance(reviewedNodeOrder.begin(), found)));
    }
    const auto job = std::make_shared<ExportJob>();
    activeExports_.insert(requestId, job);
    QPointer<WorkerServer> server(this);
    auto post = [server](QJsonObject event) {
        if (!server) return;
        QMetaObject::invokeMethod(server, [server, event = std::move(event)] {
            if (server) server->send(event);
        }, Qt::QueuedConnection);
    };
    auto finish = [server, requestId, job] {
        if (!server) return;
        QMetaObject::invokeMethod(server, [server, requestId, job] {
            if (server && server->activeExports_.value(requestId) == job) server->activeExports_.remove(requestId);
        }, Qt::QueuedConnection);
    };

    auto* thread = QThread::create([requestId, plan = std::move(*reviewedPlan),
                                    reviewedRowIndexes = std::move(reviewedRowIndexes), colors = std::move(colors),
                                    structure = std::move(structure), document, job, post, finish] {
        int succeeded{};
        int failed{};
        const auto& outputs = plan.outputs();
        const int rowCount = static_cast<int>(outputs.size());
        loupe::import::ImportResult imported;
        try {
            imported = arrangedForExport(*document, structure);
        } catch (const std::exception& error) {
            post({{QStringLiteral("type"), QStringLiteral("failed")},
                  {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                  {QStringLiteral("code"), QStringLiteral("export_gate_failed")},
                  {QStringLiteral("message"), QString::fromUtf8(error.what())},
                  {QStringLiteral("recoverable"), true}});
            finish();
            return;
        }
        for (int outputIndex = 0; outputIndex < rowCount; ++outputIndex) {
            if (job->canceled.load()) {
                post({{QStringLiteral("type"), QStringLiteral("canceled")},
                      {QStringLiteral("requestId"), static_cast<qint64>(requestId)}});
                finish();
                return;
            }
            const auto& output = outputs.at(static_cast<std::size_t>(outputIndex));
            const auto rowIndex = reviewedRowIndexes.at(static_cast<std::size_t>(outputIndex));
            const auto nodeId = QString::fromStdString(output.nodeId());
            const auto path = QString::fromStdString(output.finalPath());
            const auto fraction = static_cast<double>(outputIndex) / static_cast<double>(rowCount);
            post({{QStringLiteral("type"), QStringLiteral("exportProgress")},
                  {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                  {QStringLiteral("rowIndex"), rowIndex}, {QStringLiteral("rowCount"), rowCount},
                  {QStringLiteral("stage"), QStringLiteral("Writing %1").arg(QFileInfo(path).fileName())},
                  {QStringLiteral("fraction"), fraction}});
            try {
                if (output.format() == loupe::exporting::Format::Step) {
                    static_cast<void>(loupe::exporting::StepExporter{}.write(imported, output, colors, structure));
                } else {
                    static_cast<void>(loupe::exporting::StlExporter{}.write(imported, output));
                }
                post({{QStringLiteral("type"), QStringLiteral("exportProgress")},
                      {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                      {QStringLiteral("rowIndex"), rowIndex}, {QStringLiteral("rowCount"), rowCount},
                      {QStringLiteral("stage"), QStringLiteral("Validating %1").arg(QFileInfo(path).fileName())},
                      {QStringLiteral("fraction"), (static_cast<double>(outputIndex) + 0.75) / static_cast<double>(rowCount)}});
                const auto unit = output.format() == loupe::exporting::Format::Stl
                    || output.stepOutputUnit() == loupe::exporting::StepOutputUnit::Millimeter
                    ? loupe::validation::OutputUnit::Millimeter : loupe::validation::OutputUnit::Inch;
                const auto validation = loupe::validation::OutputValidator{}.validate(
                    {std::filesystem::path(output.finalPath()), unit, 1, {}, {}, 1.0e-5, false, false});
                if (!validation.passed) {
                    const auto message = validation.errors.empty() ? std::string{"output validation failed"}
                                                                    : validation.errors.front().message;
                    std::error_code ignored;
                    std::filesystem::remove(std::filesystem::path(output.finalPath()), ignored);
                    throw std::runtime_error(message);
                }
                ++succeeded;
                post({{QStringLiteral("type"), QStringLiteral("exportRowResult")},
                      {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                      {QStringLiteral("rowIndex"), rowIndex}, {QStringLiteral("nodeId"), nodeId},
                      {QStringLiteral("path"), path}, {QStringLiteral("passed"), true},
                      {QStringLiteral("message"), QStringLiteral("Exported and validated")}});
            } catch (const std::exception& error) {
                ++failed;
                post({{QStringLiteral("type"), QStringLiteral("exportRowResult")},
                      {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                      {QStringLiteral("rowIndex"), rowIndex}, {QStringLiteral("nodeId"), nodeId},
                      {QStringLiteral("path"), path}, {QStringLiteral("passed"), false},
                      {QStringLiteral("message"), QString::fromUtf8(error.what())}});
            }
        }
        post({{QStringLiteral("type"), QStringLiteral("exportCompleted")},
              {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
              {QStringLiteral("succeededCount"), succeeded}, {QStringLiteral("failedCount"), failed}});
        finish();
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

namespace {

struct DecodedDrawingPlan final {
    loupe::drawing::DrawingPlanRequest request;
    // Reviewed queue order, so every rowIndex reported back indexes the row the user is
    // looking at rather than the plan's canonical order.
    std::vector<std::string> reviewedDrawingOrder;
    bool includeScaleFiducial{};
    // The user's names and tree; a drawing's origin is its own, so the datum has no part in it.
    loupe::exporting::AssemblyStructure structure;
};

[[nodiscard]] loupe::drawing::DrawingContent drawingContentFor(const QString& mode)
{
    if (mode == QStringLiteral("Outer contour only")) return loupe::drawing::DrawingContent::OuterContourOnly;
    if (mode == QStringLiteral("Technical view")) return loupe::drawing::DrawingContent::TechnicalView;
    if (mode == QStringLiteral("Cut contours")) return loupe::drawing::DrawingContent::CutContours;
    throw std::runtime_error("reviewed drawing content mode is not recognised");
}

[[nodiscard]] loupe::drawing::DrawingFormat drawingFormatFor(const QString& format)
{
    if (format == QStringLiteral("DXF")) return loupe::drawing::DrawingFormat::Dxf;
    if (format == QStringLiteral("SVG")) return loupe::drawing::DrawingFormat::Svg;
    if (format == QStringLiteral("PDF")) return loupe::drawing::DrawingFormat::Pdf;
    throw std::runtime_error("reviewed drawing format is not recognised");
}

[[nodiscard]] double finiteNumber(const QJsonObject& object, const QString& name)
{
    const auto value = object.value(name);
    if (!value.isDouble() || !std::isfinite(value.toDouble())) {
        throw std::runtime_error("reviewed drawing selection has a non-numeric field");
    }
    return value.toDouble();
}

DecodedDrawingPlan decodeDrawingPlan(const QByteArray& bytes)
{
    const auto document = QJsonDocument::fromJson(bytes);
    if (!document.isObject()) throw std::runtime_error("reviewed drawing plan is not valid JSON");
    const auto object = document.object();
    if (object.value(QStringLiteral("schemaVersion")).toInt() != 1) {
        throw std::runtime_error("reviewed drawing plan version is not supported");
    }

    DecodedDrawingPlan decoded;
    auto& request = decoded.request;
    request.destination = object.value(QStringLiteral("destination")).toString().toUtf8().toStdString();
    request.format = drawingFormatFor(object.value(QStringLiteral("format")).toString());
    decoded.includeScaleFiducial = object.value(QStringLiteral("includeScaleFiducial")).toBool();
    request.includeScaleFiducial = decoded.includeScaleFiducial;
    const auto sourceScale = object.value(QStringLiteral("sourceToMillimeters")).toDouble(0.0);
    request.unitDecision = {loupe::units::LengthUnit::Millimeter, loupe::units::UnitConfidence::Confirmed,
                            sourceScale, "reviewed in Loupe"};

    const auto selections = object.value(QStringLiteral("selections"));
    if (!selections.isArray()) throw std::runtime_error("reviewed drawing selections are missing");
    for (const auto& value : selections.toArray()) {
        const auto selection = value.toObject();
        const auto drawingId = selection.value(QStringLiteral("drawingId")).toString().toUtf8().toStdString();
        const auto nodeId = selection.value(QStringLiteral("nodeId")).toString().toUtf8().toStdString();
        const auto hierarchyPath = selection.value(QStringLiteral("hierarchyPath")).toString().toUtf8().toStdString();
        if (drawingId.empty() || nodeId.empty() || hierarchyPath.empty()) {
            throw std::runtime_error("reviewed drawing selection is incomplete");
        }
        const auto numerator = selection.value(QStringLiteral("scaleNumerator"));
        const auto denominator = selection.value(QStringLiteral("scaleDenominator"));
        if (!numerator.isDouble() || !denominator.isDouble()) {
            throw std::runtime_error("reviewed drawing scale is missing");
        }
        loupe::drawing::DrawingSelection decodedSelection;
        decodedSelection.drawingId = drawingId;
        decodedSelection.nodeId = nodeId;
        decodedSelection.viewLabel = selection.value(QStringLiteral("viewLabel")).toString().toUtf8().toStdString();
        decodedSelection.viewDirection = {finiteNumber(selection, QStringLiteral("viewX")),
                                          finiteNumber(selection, QStringLiteral("viewY")),
                                          finiteNumber(selection, QStringLiteral("viewZ"))};
        decodedSelection.upDirection = {finiteNumber(selection, QStringLiteral("upX")),
                                        finiteNumber(selection, QStringLiteral("upY")),
                                        finiteNumber(selection, QStringLiteral("upZ"))};
        decodedSelection.content = drawingContentFor(selection.value(QStringLiteral("contentMode")).toString());
        decodedSelection.scaleNumerator = numerator.toInt();
        decodedSelection.scaleDenominator = denominator.toInt();
        request.selections.push_back(std::move(decodedSelection));
        request.hierarchyPaths.emplace(nodeId, hierarchyPath);
        const auto leafName = selection.value(QStringLiteral("leafName")).toString();
        if (!leafName.isEmpty()) request.outputLeafNames.emplace(drawingId, leafName.toUtf8().toStdString());
        decoded.reviewedDrawingOrder.push_back(drawingId);
    }
    decoded.structure = decodeStructure(object.value(QStringLiteral("structure")).toObject());
    return decoded;
}

} // namespace

void WorkerServer::executeDrawingPlan(const std::uint64_t requestId, const QByteArray& planJson,
                                      const QString& fingerprint)
{
    if (!documentSession_) {
        fail(requestId, QStringLiteral("document_not_ready"),
             QStringLiteral("Wait for geometry refinement to finish before exporting drawings"));
        return;
    }
    if (!activeSessions_.isEmpty() || !activeExports_.isEmpty()) {
        fail(requestId, QStringLiteral("busy"), QStringLiteral("Another worker request is already active"));
        return;
    }

    std::optional<loupe::drawing::DrawingPlan> reviewedPlan;
    std::vector<std::string> reviewedDrawingOrder;
    bool includeScaleFiducial{};
    loupe::exporting::AssemblyStructure structure;
    try {
        auto decoded = decodeDrawingPlan(planJson);
        structure = std::move(decoded.structure);
        reviewedDrawingOrder = std::move(decoded.reviewedDrawingOrder);
        includeScaleFiducial = decoded.includeScaleFiducial;
        // Rebuilt here rather than trusted: the plan the worker executes has to be the one
        // the user reviewed, and the fingerprint is the only thing that can prove it.
        reviewedPlan.emplace(loupe::drawing::buildDrawingPlan(decoded.request));
        if (QString::fromStdString(reviewedPlan->fingerprint()) != fingerprint) {
            throw std::runtime_error("reviewed drawing plan changed before execution");
        }
        const QFileInfo destination(QString::fromStdString(decoded.request.destination));
        if (!destination.exists() || !destination.isDir() || !destination.isWritable()) {
            throw std::runtime_error("drawing destination is not a writable folder");
        }
    } catch (const std::exception& error) {
        fail(requestId, QStringLiteral("drawing_gate_failed"), QString::fromUtf8(error.what()));
        return;
    }

    std::vector<int> reviewedRowIndexes;
    reviewedRowIndexes.reserve(reviewedPlan->outputs().size());
    for (const auto& output : reviewedPlan->outputs()) {
        const auto found = std::ranges::find(reviewedDrawingOrder, output.drawingId());
        if (found == reviewedDrawingOrder.end()) {
            fail(requestId, QStringLiteral("drawing_gate_failed"),
                 QStringLiteral("reviewed drawing order is incomplete"));
            return;
        }
        reviewedRowIndexes.push_back(static_cast<int>(std::distance(reviewedDrawingOrder.begin(), found)));
    }

    const auto document = documentSession_;
    const auto job = std::make_shared<ExportJob>();
    activeExports_.insert(requestId, job);
    QPointer<WorkerServer> server(this);
    auto post = [server](QJsonObject event) {
        if (!server) return;
        QMetaObject::invokeMethod(server, [server, event = std::move(event)] {
            if (server) server->send(event);
        }, Qt::QueuedConnection);
    };
    auto finish = [server, requestId, job] {
        if (!server) return;
        QMetaObject::invokeMethod(server, [server, requestId, job] {
            if (server && server->activeExports_.value(requestId) == job) server->activeExports_.remove(requestId);
        }, Qt::QueuedConnection);
    };

    // One thread, and rows are projected one at a time on it. BRepLib::Plane() is a mutable
    // global static that hidden-line removal reads, so HLR jobs cannot be parallelised.
    auto* thread = QThread::create([requestId, plan = std::move(*reviewedPlan),
                                    reviewedRowIndexes = std::move(reviewedRowIndexes),
                                    structure = std::move(structure), document, job,
                                    includeScaleFiducial, post, finish] {
        int succeeded{};
        int failed{};
        const auto& outputs = plan.outputs();
        const int rowCount = static_cast<int>(outputs.size());
        loupe::import::ImportResult imported;
        try {
            imported = arrangedForExport(*document, structure);
        } catch (const std::exception& error) {
            post({{QStringLiteral("type"), QStringLiteral("failed")},
                  {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                  {QStringLiteral("code"), QStringLiteral("export_gate_failed")},
                  {QStringLiteral("message"), QString::fromUtf8(error.what())},
                  {QStringLiteral("recoverable"), true}});
            finish();
            return;
        }
        for (int outputIndex = 0; outputIndex < rowCount; ++outputIndex) {
            if (job->canceled.load()) {
                post({{QStringLiteral("type"), QStringLiteral("canceled")},
                      {QStringLiteral("requestId"), static_cast<qint64>(requestId)}});
                finish();
                return;
            }
            const auto& output = outputs.at(static_cast<std::size_t>(outputIndex));
            const auto rowIndex = reviewedRowIndexes.at(static_cast<std::size_t>(outputIndex));
            const auto drawingId = QString::fromStdString(output.drawingId());
            const auto path = QString::fromStdString(output.finalPath());
            post({{QStringLiteral("type"), QStringLiteral("drawingProgress")},
                  {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                  {QStringLiteral("rowIndex"), rowIndex}, {QStringLiteral("rowCount"), rowCount},
                  {QStringLiteral("stage"), QStringLiteral("Projecting %1").arg(QFileInfo(path).fileName())},
                  {QStringLiteral("fraction"), static_cast<double>(outputIndex) / static_cast<double>(rowCount)}});
            try {
                const auto result = loupe::drawing::DrawingExporter{}.write(imported, output,
                                                                           includeScaleFiducial);
                ++succeeded;
                auto message = QStringLiteral("Written and validated");
                if (result.approximate) {
                    // The exact algorithm could not project this view, so the file is not
                    // strictly 1:1. Said out loud on the row that produced it.
                    message = QStringLiteral("Written from a tilted view; not strictly 1:1");
                }
                if (result.openContours > 0) {
                    // Said out loud rather than passed silently: an open contour will not cut.
                    message = QStringLiteral("Written, but %1 contour(s) are not closed")
                                  .arg(result.openContours);
                }
                post({{QStringLiteral("type"), QStringLiteral("drawingRowResult")},
                      {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                      {QStringLiteral("rowIndex"), rowIndex}, {QStringLiteral("drawingId"), drawingId},
                      {QStringLiteral("path"), path}, {QStringLiteral("passed"), true},
                      {QStringLiteral("message"), message}});
            } catch (const std::exception& error) {
                ++failed;
                // A half-written file is worse than no file: it looks cuttable.
                std::error_code ignored;
                std::filesystem::remove(std::filesystem::path(output.finalPath()), ignored);
                post({{QStringLiteral("type"), QStringLiteral("drawingRowResult")},
                      {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                      {QStringLiteral("rowIndex"), rowIndex}, {QStringLiteral("drawingId"), drawingId},
                      {QStringLiteral("path"), path}, {QStringLiteral("passed"), false},
                      {QStringLiteral("message"), QString::fromUtf8(error.what())}});
            }
        }
        post({{QStringLiteral("type"), QStringLiteral("drawingCompleted")},
              {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
              {QStringLiteral("succeededCount"), succeeded}, {QStringLiteral("failedCount"), failed}});
        finish();
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void WorkerServer::requestDrawingPreview(const std::uint64_t requestId, const QByteArray& requestJson,
                                         const int revision)
{
    if (!documentSession_) {
        fail(requestId, QStringLiteral("document_not_ready"),
             QStringLiteral("Wait for geometry refinement to finish before previewing a drawing"));
        return;
    }
    const auto document = QJsonDocument::fromJson(requestJson);
    if (!document.isObject()) {
        fail(requestId, QStringLiteral("drawing_preview_failed"),
             QStringLiteral("drawing preview request is not valid JSON"));
        return;
    }
    const auto object = document.object();
    const auto nodeId = object.value(QStringLiteral("nodeId")).toString();
    if (nodeId.isEmpty()) {
        fail(requestId, QStringLiteral("drawing_preview_failed"),
             QStringLiteral("drawing preview request names no part"));
        return;
    }

    // A superseded preview is dropped here rather than computed and thrown away: the
    // newest revision is the only one worth the projection cost.
    if (revision < latestPreviewRevision_) {
        send({{QStringLiteral("type"), QStringLiteral("canceled")},
              {QStringLiteral("requestId"), static_cast<qint64>(requestId)}});
        return;
    }
    latestPreviewRevision_ = revision;

    const auto session = documentSession_;
    const auto contentMode = object.value(QStringLiteral("contentMode")).toString();
    const auto numerator = object.value(QStringLiteral("scaleNumerator")).toInt(1);
    const auto denominator = object.value(QStringLiteral("scaleDenominator")).toInt(1);
    const auto sourceToMillimeters = object.value(QStringLiteral("sourceToMillimeters")).toDouble(1.0);
    const auto view = std::array<double, 3>{object.value(QStringLiteral("viewX")).toDouble(),
                                            object.value(QStringLiteral("viewY")).toDouble(),
                                            object.value(QStringLiteral("viewZ")).toDouble()};
    const auto up = std::array<double, 3>{object.value(QStringLiteral("upX")).toDouble(),
                                          object.value(QStringLiteral("upY")).toDouble(),
                                          object.value(QStringLiteral("upZ")).toDouble()};

    QPointer<WorkerServer> server(this);
    auto post = [server](QJsonObject event) {
        if (!server) return;
        QMetaObject::invokeMethod(server, [server, event = std::move(event)] {
            if (server) server->send(event);
        }, Qt::QueuedConnection);
    };

    auto* thread = QThread::create([requestId, revision, nodeId, contentMode, numerator, denominator,
                                    sourceToMillimeters, view, up, session, post, server,
                                    structureJson = object.value(QStringLiteral("structure")).toObject()] {
        try {
            const auto imported = arrangedForExport(*session, decodeStructure(structureJson));
            const auto& node = loupe::exporting::detail::selectedNode(imported,
                                                                     nodeId.toUtf8().toStdString());
            auto shape = loupe::exporting::detail::localShape(imported, node);
            shape = loupe::exporting::detail::placedInAssembly(shape, node);

            loupe::drawing::ProjectionRequest projection;
            projection.shape = shape;
            projection.viewDirection = gp_Dir(view[0], view[1], view[2]);
            projection.upDirection = gp_Dir(up[0], up[1], up[2]);
            projection.mode = contentMode == QStringLiteral("Outer contour only")
                ? loupe::drawing::ContentMode::OuterContourOnly
                : contentMode == QStringLiteral("Technical view")
                    ? loupe::drawing::ContentMode::TechnicalView
                    : loupe::drawing::ContentMode::CutContours;
            projection.sourceToMillimeters = sourceToMillimeters
                * loupe::exporting::detail::nativeUnitRebase(imported)
                * (static_cast<double>(numerator) / static_cast<double>(denominator));
            const auto projected = loupe::drawing::project(projection);

            // The preview is the exact projection, so what is reviewed is what is written.
            // Gate A measured this fast enough to stay interactive on the corpus.
            post({{QStringLiteral("type"), QStringLiteral("drawingPreviewReady")},
                  {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                  {QStringLiteral("revision"), revision},
                  {QStringLiteral("previewBase64"),
                   QString::fromLatin1(QByteArray::fromStdString(loupe::drawing::encodePreview(projected)).toBase64())},
                  {QStringLiteral("approximate"), projected.approximate}});
        } catch (const std::exception& error) {
            post({{QStringLiteral("type"), QStringLiteral("failed")},
                  {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                  {QStringLiteral("code"), QStringLiteral("drawing_preview_failed")},
                  {QStringLiteral("message"), QString::fromUtf8(error.what())},
                  {QStringLiteral("recoverable"), true}});
        }
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void WorkerServer::exportAssembly(const protocol::ExportAssembly& command)
{
    const auto requestId = command.requestId;
    const auto& destination = command.destination;
    if (!documentSession_) {
        fail(requestId, QStringLiteral("document_not_ready"),
             QStringLiteral("Wait for geometry refinement to finish before exporting the assembly"));
        return;
    }
    loupe::exporting::AssemblyExportRequest request;
    request.destination = std::filesystem::path(destination.toStdWString());
    for (const auto& nodeId : command.excludedNodeIds) request.excludedNodeIds.insert(nodeId.toStdString());
    request.outputUnit = command.outputUnit == QStringLiteral("in") ? units::LengthUnit::Inch : units::LengthUnit::Millimeter;
    using loupe::exporting::AssemblyOutput;
    request.output = command.format == QStringLiteral("stl") ? AssemblyOutput::Stl
                   : command.format == QStringLiteral("dxf") ? AssemblyOutput::Dxf
                   : command.format == QStringLiteral("svg") ? AssemblyOutput::Svg
                   : command.format == QStringLiteral("pdf") ? AssemblyOutput::Pdf
                                                             : AssemblyOutput::Step;
    for (const auto& placement : command.placements) {
        gp_Quaternion rotation(placement.rotation[0], placement.rotation[1], placement.rotation[2], placement.rotation[3]);
        rotation.Normalize();
        gp_Trsf move;
        move.SetRotation(rotation);
        move.SetTranslationPart(gp_Vec(placement.translation[0], placement.translation[1], placement.translation[2]));
        request.moved.emplace(placement.nodeId.toStdString(), move);
    }
    for (const auto& [nodeId, color] : command.colors) request.colors.emplace(nodeId.toStdString(), color.toStdString());
    try {
        request.structure = decodeStructure(command.structure);
    } catch (const std::exception& error) {
        fail(requestId, QStringLiteral("assembly_export_failed"), QString::fromUtf8(error.what()));
        return;
    }
    const gp_Vec view(command.viewDirection[0], command.viewDirection[1], command.viewDirection[2]);
    const gp_Vec up(command.upDirection[0], command.upDirection[1], command.upDirection[2]);
    if (view.Magnitude() > 1e-9 && up.Magnitude() > 1e-9 && !view.IsParallel(up, 1e-6)) {
        request.viewDirection = gp_Dir(view);
        request.upDirection = gp_Dir(up);
    }
    const auto session = documentSession_;
    // The same native-to-millimetre factor as display, measurement and part export, so the
    // re-exported assembly cannot come out at a different size from what was reviewed.
    request.nativeToMillimeters = session->unitDecision.sourceToMillimeters
        * loupe::exporting::detail::nativeUnitRebase(session->imported);

    QPointer<WorkerServer> server(this);
    auto post = [server](QJsonObject event) {
        if (!server) return;
        QMetaObject::invokeMethod(server, [server, event = std::move(event)] {
            if (server) server->send(event);
        }, Qt::QueuedConnection);
    };
    // How far along it is, for the app's progress notice.
    request.progress = [post, requestId](const std::string& stage, const double fraction) {
        post({{QStringLiteral("type"), QStringLiteral("progress")}, {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
              {QStringLiteral("stage"), QString::fromStdString(stage)}, {QStringLiteral("fraction"), fraction}});
    };
    auto* thread = QThread::create([requestId, request, session, post, destination] {
        try {
            const auto result = loupe::exporting::AssemblyExporter{}.write(session->imported, request);
            post({{QStringLiteral("type"), QStringLiteral("assemblyExported")},
                  {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                  {QStringLiteral("path"), destination},
                  {QStringLiteral("partCount"), result.partCount},
                  {QStringLiteral("removedCount"), result.removedCount}});
        } catch (const std::exception& error) {
            post({{QStringLiteral("type"), QStringLiteral("failed")},
                  {QStringLiteral("requestId"), static_cast<qint64>(requestId)},
                  {QStringLiteral("code"), QStringLiteral("assembly_export_failed")},
                  {QStringLiteral("message"), QString::fromUtf8(error.what())},
                  {QStringLiteral("recoverable"), true}});
        }
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void WorkerServer::cancel(const std::uint64_t requestId)
{
    if (const auto job = activeSessions_.value(requestId)) job->canceled.store(true);
    if (const auto job = activeExports_.value(requestId)) {
        job->canceled.store(true);
        return;
    }
    send({{QStringLiteral("type"), QStringLiteral("canceled")}, {QStringLiteral("requestId"), static_cast<qint64>(requestId)}});
}

} // namespace loupe::worker
