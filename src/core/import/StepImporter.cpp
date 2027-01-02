#include "core/import/StepImporter.h"
#include "core/import/NodeIds.h"
#include "core/import/SameParts.h"
#include "core/import/StepImporterTestSupport.h"

#include "core/domain/StableId.h"

#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressScope.hxx>
#include <NCollection_Sequence.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <TCollection_AsciiString.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDataStd_Name.hxx>
#include <TDF_Tool.hxx>
#include <TDocStd_Document.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Trsf.hxx>

#include <fstream>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <chrono>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace loupe::import {

namespace {

using domain::AssemblyNode;
using domain::InputClass;
using domain::NodeKind;

std::string labelEntry(const TDF_Label& label)
{
    TCollection_AsciiString entry;
    TDF_Tool::Entry(label, entry);
    return entry.ToCString();
}

std::optional<std::string> labelName(const TDF_Label& label)
{
    auto attribute = occ::handle<TDataStd_Name>();
    if (!label.FindAttribute(TDataStd_Name::GetID(), attribute)) {
        return std::nullopt;
    }
    const auto& value = attribute->Get();
    const auto length = value.LengthOfCString();
    if (length <= 0) {
        return std::nullopt;
    }
    std::vector<char> utf8(static_cast<std::size_t>(length) + 1, '\0');
    auto* output = utf8.data();
    value.ToUTF8CString(output);
    auto name = std::string(utf8.data());
    return name.empty() ? std::nullopt : std::optional<std::string>{std::move(name)};
}

std::string displayName(const TDF_Label& primary, const TDF_Label& secondary, const std::string_view fallback)
{
    if (const auto name = labelName(primary)) {
        if (!name->starts_with("=>[")) return *name;
    }
    if (primary != secondary) {
        if (const auto name = labelName(secondary)) {
            if (!name->starts_with("=>[")) return *name;
        }
    }
    return std::string(fallback);
}

units::LengthUnit unitForName(const std::string_view name)
{
    std::string normalized(name);
    std::ranges::transform(normalized, normalized.begin(), [](const unsigned char value) { return static_cast<char>(std::toupper(value)); });
    if (normalized == "MM" || normalized == "MILLIMETRE" || normalized == "MILLIMETER") return units::LengthUnit::Millimeter;
    if (normalized == "INCH" || normalized == "IN") return units::LengthUnit::Inch;
    return units::LengthUnit::Unknown;
}

units::LengthUnit unitForMeters(const double meters)
{
    if (std::abs(meters - 0.001) < 1.0e-12) return units::LengthUnit::Millimeter;
    if (std::abs(meters - 0.0254) < 1.0e-12) return units::LengthUnit::Inch;
    return units::LengthUnit::Unknown;
}

double millimetersPerDocumentUnit(const double meters, const units::LengthUnit fallback)
{
    if (std::isfinite(meters) && meters > 0.0) return meters * 1000.0;
    if (fallback == units::LengthUnit::Millimeter || fallback == units::LengthUnit::Inch) {
        return units::millimetersPerUnit(fallback);
    }
    return 1.0;
}

std::string sourceHash(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::runtime_error("unable to open STEP file");
    std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    return domain::stableId("step", bytes, "source");
}

domain::Transform identityTransform()
{
    domain::Transform transform;
    transform.columnMajor[0] = transform.columnMajor[5] = transform.columnMajor[10] = transform.columnMajor[15] = 1.0;
    return transform;
}

domain::Transform transformFor(const gp_Trsf& occtTransform)
{
    auto transform = identityTransform();
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            transform.columnMajor[static_cast<std::size_t>(column * 4 + row)] = occtTransform.Value(row + 1, column + 1);
        }
    }
    const gp_XYZ translation = occtTransform.TranslationPart();
    transform.columnMajor[12] = translation.X();
    transform.columnMajor[13] = translation.Y();
    transform.columnMajor[14] = translation.Z();
    return transform;
}

gp_Trsf composedLocation(const TDF_Label& label, const gp_Trsf& parent)
{
    if (!XCAFDoc_ShapeTool::IsComponent(label)) return parent;
    return parent.Multiplied(XCAFDoc_ShapeTool::GetLocation(label).Transformation());
}

void addDefinition(const TDF_Label& label, const std::string& hash, ImportResult& result,
                   std::unordered_map<std::string, std::string>& definitions)
{
    const auto entry = labelEntry(label);
    if (definitions.contains(entry)) return;
    const auto id = domain::stableId(hash, entry, "definition");
    definitions.emplace(entry, id);
    result.snapshot.nodes.push_back({id, NodeKind::Definition, displayName(label, label, "definition"), entry, std::nullopt, std::nullopt, identityTransform()});
    ++result.definitionCount;
}

void visit(const TDF_Label& label, const std::optional<std::string>& parentId, const std::string& hash,
           const occ::handle<XCAFDoc_ShapeTool>& shapes, ImportResult& result,
           std::unordered_map<std::string, std::string>& definitions, const gp_Trsf& parentLocation, NodeIds& ids)
{
    const auto entry = labelEntry(label);
    if (XCAFDoc_ShapeTool::IsExternRef(label)) {
        result.snapshot.classification = InputClass::ExternalReferences;
    }
    const bool component = XCAFDoc_ShapeTool::IsComponent(label);
    TDF_Label referred = label;
    if (component) XCAFDoc_ShapeTool::GetReferredShape(label, referred);
    if (XCAFDoc_ShapeTool::IsAssembly(referred)) {
        const gp_Trsf location = composedLocation(label, parentLocation);
        const bool root = !component && !parentId;
        const auto id = ids.make(entry, root ? "root" : "subassembly", parentId);
        result.snapshot.nodes.push_back({id, root ? NodeKind::Root : NodeKind::Subassembly, displayName(label, referred, "assembly"), entry, parentId, std::nullopt, transformFor(location)});
        result.snapshot.nodes.back().assemblyDefinition = labelEntry(referred);
        result.snapshot.nodes.back().definitionName = displayName(referred, referred, "");
        if (root) result.snapshot.rootIds.push_back(id);
        NCollection_Sequence<TDF_Label> components;
        XCAFDoc_ShapeTool::GetComponents(referred, components);
        for (int i = 1; i <= components.Length(); ++i) visit(components.Value(i), id, hash, shapes, result, definitions, location, ids);
        return;
    }

    TDF_Label definition = referred;
    const auto location = composedLocation(label, parentLocation);
    addDefinition(definition, hash, result, definitions);
    const auto definitionId = definitions.at(labelEntry(definition));
    const auto id = ids.make(entry, component ? "occurrence" : "body", parentId);
    const auto nodeIndex = result.snapshot.nodes.size();
    result.snapshot.nodes.push_back({id, component ? NodeKind::Occurrence : NodeKind::Body,
                                     displayName(label, definition, component ? "occurrence" : "body"), entry, parentId, definitionId,
                                     transformFor(location)});
    result.snapshot.nodes.back().definitionName = displayName(definition, definition, "");
    if (!parentId) result.snapshot.rootIds.push_back(id);
    if (component) ++result.occurrenceCount;
    const auto wholeShape = XCAFDoc_ShapeTool::GetShape(definition);
    auto native = std::const_pointer_cast<NativeDocument>(result.native);

    // A single STEP product can bundle several disjoint solids into one compound
    // (e.g. a PCB plus its standoffs modeled as one part). Surface each as its own
    // selectable/exportable/renderable Body child so individual solids can be
    // picked out and previewed. The container keeps no mesh entry of its own in
    // that case -- matching every other container kind (Root/Subassembly, which
    // never have one either) -- so the same faces are never registered twice
    // for rendering, which would otherwise z-fight where the split solids meet.
    // The whole compound stays exportable as one file regardless, since export
    // re-resolves the shape from hierarchyPath rather than from this array.
    int solidCount = 0;
    for (TopExp_Explorer explorer(wholeShape, TopAbs_SOLID); explorer.More(); explorer.Next()) ++solidCount;
    if (solidCount > 1) {
        int solidIndex = 0;
        for (TopExp_Explorer explorer(wholeShape, TopAbs_SOLID); explorer.More(); explorer.Next(), ++solidIndex) {
            const auto bodyId = ids.make(entry, "body-solid:" + std::to_string(solidIndex), id);
            // Each split body is a physically distinct solid, not a repeated
            // instance of a shared part, so its snapshot definitionId must be
            // its own -- reusing the container's here would make Inspect's
            // quantity grouping (which counts nodes sharing a definitionId)
            // miscount three unrelated bodies as "3x" copies of one, and would
            // make per-definition material assignment leak across siblings.
            AssemblyNode bodyNode{bodyId, NodeKind::Body, "Body " + std::to_string(solidIndex + 1), entry, id, bodyId,
                                  transformFor(location)};
            bodyNode.subSolidIndex = solidIndex;
            result.snapshot.nodes.push_back(std::move(bodyNode));
            result.snapshot.nodes[nodeIndex].bodyIds.push_back(bodyId);

            native->labels.push_back(label);
            native->definitionLabels.push_back(definition);
            native->shapes.push_back(explorer.Current());
            native->shapePlacements.push_back(location);
            native->shapeNodeIds.push_back(bodyId);
            // Unlike the snapshot definitionId above, this one is purely a
            // mesh-tessellation cache key (see WorkerServer's preparedDefinitions):
            // all split bodies share the same underlying compound shape, so
            // reusing the container's here correctly triangulates it once
            // instead of redundantly per solid.
            native->definitionIds.push_back(definitionId);
        }
    } else {
        native->labels.push_back(label);
        native->definitionLabels.push_back(definition);
        native->shapes.push_back(wholeShape);
        native->shapePlacements.push_back(location);
        native->shapeNodeIds.push_back(id);
        native->definitionIds.push_back(definitionId);
    }
}

// Notes on every node which part it is a copy of, where a part is defined more than once.
void markSameParts(ImportResult& result)
{
    std::vector<PartDefinition> definitions;
    for (const auto& node : result.snapshot.nodes) {
        if (node.kind != NodeKind::Definition) continue;
        TDF_Label label;
        TDF_Tool::Label(result.native->document->GetData(), node.hierarchyPath.c_str(), label);
        if (!label.IsNull()) definitions.push_back({node.id, node.name, label});
    }
    const auto parts = samePartIds(definitions);
    if (parts.empty()) return;
    for (auto& node : result.snapshot.nodes) {
        const auto found = parts.find(node.kind == NodeKind::Definition ? node.id : node.definitionId.value_or(std::string{}));
        if (found != parts.end()) node.partId = found->second;
    }
}

// Forwards OCCT's progress to a callback, at most once per half percent.
class CallbackProgress final : public Message_ProgressIndicator {
public:
    explicit CallbackProgress(TransferProgress callback) : callback_(std::move(callback)) {}

    void Show(const Message_ProgressScope&, const bool isForce) override
    {
        const auto position = GetPosition();
        if (!isForce && position - lastReported_ < 0.005) return;
        lastReported_ = position;
        // STEPCAFControl_Reader gives translating the shapes the first quarter of its range
        // and names, colours and layers the rest, but the shapes are nearly all of the time:
        // 86-94% on a 200-part and a 12-part file. Re-spread it so the reported fraction
        // tracks time, which is what a remaining-time estimate needs.
        const auto clamped = std::clamp(position, 0.0, 1.0);
        callback_(clamped <= kShapeShare ? clamped / kShapeShare * kShapeTime
                                         : kShapeTime + (clamped - kShapeShare) / (1.0 - kShapeShare) * (1.0 - kShapeTime));
    }

private:
    static constexpr double kShapeShare = 0.25;
    static constexpr double kShapeTime = 0.9;
    TransferProgress callback_;
    double lastReported_{-1.0};
};

} // namespace

ImportResult StepImporter::read(const std::filesystem::path& file, const TransferProgress& transferProgress) const
{
    STEPCAFControl_Reader reader;
    reader.SetNameMode(true);
    reader.SetColorMode(true);
    const auto readStarted = std::chrono::steady_clock::now();
    if (reader.ReadFile(file.string().c_str()) != IFSelect_RetDone) throw std::runtime_error("STEP read failed");
    const auto readFinished = std::chrono::steady_clock::now();

    NCollection_Sequence<TCollection_AsciiString> lengthNames, angleNames, solidAngleNames;
    reader.ChangeReader().FileUnits(lengthNames, angleNames, solidAngleNames);

    auto native = std::make_shared<NativeDocument>();
    const auto transferStarted = std::chrono::steady_clock::now();
    XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", native->document);
    occ::handle<CallbackProgress> progress;
    if (transferProgress) progress = new CallbackProgress(transferProgress);
    if (!reader.Transfer(native->document, progress.IsNull() ? Message_ProgressRange() : progress->Start()))
        throw std::runtime_error("STEP transfer failed");
    const auto transferFinished = std::chrono::steady_clock::now();

    ImportResult result;
    result.native = native;
    result.snapshot.sourceHash = sourceHash(file);
    result.snapshot.stage = domain::LoadStage::TreeReady;
    result.snapshot.classification = InputClass::SinglePart;
    result.phaseTimes.stepReadMs = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(readFinished - readStarted).count());
    result.phaseTimes.xcafTransferMs = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(transferFinished - transferStarted).count());
    for (int i = 1; i <= lengthNames.Length(); ++i) result.unitEvidence.declaredRepresentationUnits.push_back(unitForName(lengthNames.Value(i).ToCString()));
    double xcafMeters = 0.0;
    const bool hasXcafUnit = XCAFDoc_DocumentTool::GetLengthUnit(native->document, xcafMeters);
    result.unitEvidence.xcafUnit = hasXcafUnit ? unitForMeters(xcafMeters) : units::LengthUnit::Unknown;

    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(native->document->Main());
    NCollection_Sequence<TDF_Label> freeShapes;
    shapes->GetFreeShapes(freeShapes);
    std::unordered_map<std::string, std::string> definitions;
    NodeIds ids(result.snapshot.sourceHash);
    bool hasAssembly = false;
    const gp_Trsf identity;
    for (int i = 1; i <= freeShapes.Length(); ++i) {
        hasAssembly = hasAssembly || XCAFDoc_ShapeTool::IsAssembly(freeShapes.Value(i));
        visit(freeShapes.Value(i), std::nullopt, result.snapshot.sourceHash, shapes, result, definitions, identity, ids);
    }
    markSameParts(result);
    Bnd_Box bounds;
    const auto mutableNative = std::const_pointer_cast<NativeDocument>(result.native);
    for (std::size_t index = 0; index < mutableNative->shapes.size() && index < mutableNative->shapePlacements.size(); ++index) {
        BRepBndLib::Add(mutableNative->shapes[index].Located(TopLoc_Location(mutableNative->shapePlacements[index])), bounds);
    }
    if (!bounds.IsVoid()) {
        double minX, minY, minZ, maxX, maxY, maxZ;
        bounds.Get(minX, minY, minZ, maxX, maxY, maxZ);
        const auto largestSourceExtent = std::max({maxX - minX, maxY - minY, maxZ - minZ});
        const auto fallback = result.unitEvidence.declaredRepresentationUnits.empty()
            ? units::LengthUnit::Unknown : result.unitEvidence.declaredRepresentationUnits.front();
        result.unitEvidence.normalizedLongestExtentMm = largestSourceExtent * millimetersPerDocumentUnit(xcafMeters, fallback);
    }
    if (result.snapshot.classification != InputClass::ExternalReferences) {
        result.snapshot.classification = hasAssembly ? InputClass::StructuredAssembly
            : freeShapes.Length() > 1 ? InputClass::FlatMultiSolid : InputClass::SinglePart;
    }
    result.phaseTimes.snapshotBuildMs = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - transferFinished).count());
    return result;
}

domain::AssemblySnapshot detail::snapshotForTesting(const occ::handle<TDocStd_Document>& document)
{
    ImportResult result;
    auto native = std::make_shared<NativeDocument>();
    native->document = document;
    result.native = native;
    result.snapshot.sourceHash = "in-memory-xcaf";
    result.snapshot.stage = domain::LoadStage::TreeReady;
    result.snapshot.classification = domain::InputClass::SinglePart;
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    NCollection_Sequence<TDF_Label> freeShapes;
    shapes->GetFreeShapes(freeShapes);
    std::unordered_map<std::string, std::string> definitions;
    NodeIds ids(result.snapshot.sourceHash);
    const gp_Trsf identity;
    for (int index = 1; index <= freeShapes.Length(); ++index) {
        visit(freeShapes.Value(index), std::nullopt, result.snapshot.sourceHash, shapes, result, definitions, identity, ids);
    }
    return result.snapshot;
}

domain::AssemblySnapshot detail::snapshotForTesting(const occ::handle<TDocStd_Document>& document, const TDF_Label& root)
{
    ImportResult result;
    auto native = std::make_shared<NativeDocument>();
    native->document = document;
    result.native = native;
    result.snapshot.sourceHash = "in-memory-xcaf";
    result.snapshot.stage = domain::LoadStage::TreeReady;
    result.snapshot.classification = domain::InputClass::StructuredAssembly;
    std::unordered_map<std::string, std::string> definitions;
    NodeIds ids(result.snapshot.sourceHash);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const gp_Trsf identity;
    visit(root, std::nullopt, result.snapshot.sourceHash, shapes, result, definitions, identity, ids);
    return result.snapshot;
}

} // namespace loupe::import
