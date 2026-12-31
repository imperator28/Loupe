#include "core/export/AssemblyExporter.h"
#include "core/drawing/DrawingExporter.h"
#include "core/export/AtomicExportFile.h"
#include "core/export/ShapeSelection.h"
#include "core/export/StlExporter.h"
#include "core/import/NodeIds.h"

#include <BRepBuilderAPI_Copy.hxx>
#include <BRep_Builder.hxx>
#include <DESTEP_Parameters.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressScope.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <STEPControl_StepModelType.hxx>
#include <TCollection_AsciiString.hxx>
#include <TDF_Tool.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <NCollection_Sequence.hxx>
#include <GeomToStep_MakeAxis2Placement3d.hxx>
#include <NCollection_HArray1.hxx>
#include <StepData_StepModel.hxx>
#include <StepGeom_Axis2Placement3d.hxx>
#include <StepRepr_ConstructiveGeometryRepresentation.hxx>
#include <StepRepr_ConstructiveGeometryRepresentationRelationship.hxx>
#include <StepRepr_RepresentationItem.hxx>
#include <StepRepr_ShapeRepresentationRelationshipWithTransformation.hxx>
#include <StepShape_ShapeDefinitionRepresentation.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TCollection_HAsciiString.hxx>
#include <gp_Ax2.hxx>
#include <gp_Trsf.hxx>

#include <cmath>
#include <functional>
#include <optional>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace loupe::exporting {
namespace {

std::string labelEntry(const TDF_Label& label)
{
    TCollection_AsciiString entry;
    TDF_Tool::Entry(label, entry);
    return entry.ToCString();
}

// One node of the tree to write, as one copy: a sub-assembly used twice is two of these, each
// with its own ids, exactly as the snapshot the app selected from has them.
struct PlannedNode final {
    std::string id;
    TDF_Label component;    // what places it in the file; null for a sub-assembly made in Loupe
    TDF_Label definition;   // null for one too
    bool isAssembly{false};
    gp_Trsf world;          // where the file has it, in assembly millimetres
    gp_Trsf placement;      // the same, in its parent's frame
    std::vector<std::string> solidIds;     // a part that bundles several solids: one per solid
    std::vector<PlannedNode> components;   // an assembly: one per component, in order
    // The colour set in Loupe for this part, or for each of its solids; empty for the file's own.
    std::string color;
    std::vector<std::string> solidColors;
    // The names given in Loupe to what this is a copy of, and to this copy.
    std::string definitionName;
    std::string instanceName;
};

// The same rigid placement to within rounding: far below any CAD tolerance, but enough for
// one worked out through two copies of a sub-assembly to count as one.
bool samePlacement(const gp_Trsf& left, const gp_Trsf& right)
{
    for (int row = 1; row <= 3; ++row) {
        for (int column = 1; column <= 4; ++column) {
            if (std::abs(left.Value(row, column) - right.Value(row, column)) > (column == 4 ? 1e-6 : 1e-10)) return false;
        }
    }
    return true;
}

// Copies a source document's tree into a new one, leaving out excluded occurrences, with the
// user's structure applied. Ids are made by StepImporter's own rule in its own order, before
// anything is copied, so they match the snapshot whichever copies end up shared or left out.
class TreeCopy final {
public:
    TreeCopy(const import::ImportResult& imported, const AssemblyExportRequest& request,
             const occ::handle<TDocStd_Document>& target)
        : ids_(imported.snapshot.sourceHash)
        , request_(request)
        , scale_(request.nativeToMillimeters)
        , shapes_(XCAFDoc_DocumentTool::ShapeTool(target->Main()))
        , colors_(XCAFDoc_DocumentTool::ColorTool(target->Main()))
    {
    }

    // Everything in the source document, from its free (top-level) shapes down.
    void copy(const import::ImportResult& imported)
    {
        NCollection_Sequence<TDF_Label> labels;
        XCAFDoc_DocumentTool::ShapeTool(imported.native->document->Main())->GetFreeShapes(labels);
        std::vector<PlannedNode> roots;
        roots.reserve(static_cast<std::size_t>(labels.Length()));
        for (int index = 1; index <= labels.Length(); ++index)
            roots.push_back(plan(labels.Value(index), labels.Value(index), std::nullopt, gp_Trsf{}));
        if (request_.structure.restructured()) roots = rearranged(imported.snapshot, std::move(roots));
        const auto toDatum = request_.structure.movesGeometry() ? request_.structure.toDatum : gp_Trsf{};
        for (const auto& root : roots) copyRoot(root, toDatum);
    }

    [[nodiscard]] AssemblyExportResult result() const { return {parts_, removed_}; }

private:
    void copyRoot(const PlannedNode& planned, const gp_Trsf& toDatum)
    {
        const auto move = toDatum.Multiplied(moveOf(planned.id)).Multiplied(planned.world);
        if (planned.isAssembly) {
            copyAssembly(planned, move);
            return;
        }
        // A single part file: its one body is the whole export.
        if (excluded(planned.id)) {
            ++removed_;
            return;
        }
        copyPart(planned, planned.world, move);
    }

    // The planned nodes in the tree the user made of them.
    [[nodiscard]] std::vector<PlannedNode> rearranged(const domain::AssemblySnapshot& snapshot, std::vector<PlannedNode> roots) const
    {
        const auto children = detail::arrangedChildren(snapshot, request_.structure);
        std::unordered_map<std::string, PlannedNode> loose;
        std::unordered_map<std::string, std::string> sourceParent;
        const std::function<void(std::vector<PlannedNode>&, const std::string&)> takeApart =
            [&](std::vector<PlannedNode>& nodes, const std::string& parent) {
                for (auto& node : nodes) {
                    takeApart(node.components, node.id);
                    node.components.clear();
                    sourceParent.emplace(node.id, parent);
                    const auto id = node.id;
                    loose.emplace(id, std::move(node));
                }
            };
        takeApart(roots, {});
        const auto frameOf = [&](const std::string& id) {
            const auto group = request_.structure.groups.find(id);
            const auto known = loose.find(group == request_.structure.groups.end() ? id : group->second.frameOf);
            return known == loose.end() ? gp_Trsf{} : known->second.world;
        };
        const std::function<std::vector<PlannedNode>(const std::string&)> build = [&](const std::string& parent) {
            std::vector<PlannedNode> nodes;
            const auto list = children.find(parent);
            if (list == children.end()) return nodes;
            for (const auto& id : list->second) {
                PlannedNode node;
                const auto world = frameOf(id);
                if (const auto group = request_.structure.groups.find(id); group != request_.structure.groups.end()) {
                    node.id = id;
                    node.isAssembly = true;
                    node.definitionName = group->second.name;
                    applyNames(node);
                } else {
                    node = loose.at(id);
                }
                // Left where it was, it keeps the file's placement to the last digit.
                const auto from = sourceParent.find(id);
                if (from == sourceParent.end() || from->second != parent) node.placement = frameOf(parent).Inverted().Multiplied(world);
                node.world = world;
                if (node.isAssembly) node.components = build(id);
                nodes.push_back(std::move(node));
            }
            return nodes;
        };
        return build({});
    }

    void applyNames(PlannedNode& node) const
    {
        if (const auto name = request_.structure.definitionNames.find(node.id); name != request_.structure.definitionNames.end())
            node.definitionName = name->second;
        if (const auto name = request_.structure.instanceNames.find(node.id); name != request_.structure.instanceNames.end())
            node.instanceName = name->second;
    }

    static void setName(const TDF_Label& label, const std::string& name)
    {
        if (!name.empty()) TDataStd_Name::Set(label, TCollection_ExtendedString(name.c_str(), true));
    }

    [[nodiscard]] bool excluded(const std::string& id) const { return request_.excludedNodeIds.contains(id); }

    // The node's own exploded-view move, or none.
    [[nodiscard]] gp_Trsf moveOf(const std::string& id) const
    {
        const auto found = request_.moved.find(id);
        return found == request_.moved.end() ? gp_Trsf{} : found->second;
    }

    [[nodiscard]] bool isMoved(const std::string& id) const { return moveOf(id).Form() != gp_Identity; }

    // The colour set for a node, empty when it keeps the file's.
    [[nodiscard]] std::string colorOf(const std::string& id) const
    {
        const auto found = request_.colors.find(id);
        return found != request_.colors.end() && detail::colorFromHex(found->second) ? found->second : std::string{};
    }

    // Mirrors StepImporter's visit(): the same kinds, in the same order.
    [[nodiscard]] PlannedNode plan(const TDF_Label& label, const TDF_Label& definition, const std::optional<std::string>& parentId,
                                   const gp_Trsf& parentWorld)
    {
        PlannedNode node;
        node.component = label;
        node.definition = definition;
        if (parentId) node.placement = scaled(XCAFDoc_ShapeTool::GetLocation(label).Transformation());
        node.world = parentWorld.Multiplied(node.placement);
        node.isAssembly = XCAFDoc_ShapeTool::IsAssembly(definition);
        const auto entry = labelEntry(label);
        node.id = ids_.make(entry, node.isAssembly ? (parentId ? "subassembly" : "root")
                                                   : (parentId ? "occurrence" : "body"), parentId);
        applyNames(node);
        if (node.isAssembly) {
            NCollection_Sequence<TDF_Label> components;
            XCAFDoc_ShapeTool::GetComponents(definition, components);
            node.components.reserve(static_cast<std::size_t>(components.Length()));
            for (int index = 1; index <= components.Length(); ++index) {
                TDF_Label referred;
                XCAFDoc_ShapeTool::GetReferredShape(components.Value(index), referred);
                node.components.push_back(plan(components.Value(index), referred, node.id, node.world));
            }
            return node;
        }
        node.color = colorOf(node.id);
        int solidCount = 0;
        const auto shape = XCAFDoc_ShapeTool::GetShape(definition);
        for (TopExp_Explorer explorer(shape, TopAbs_SOLID); explorer.More(); explorer.Next()) ++solidCount;
        for (int index = 0; solidCount > 1 && index < solidCount; ++index) {
            const auto& solidId = node.solidIds.emplace_back(ids_.make(entry, "body-solid:" + std::to_string(index), node.id));
            node.solidColors.push_back(colorOf(solidId));
        }
        return node;
    }

    // A move given in assembly coordinates, expressed in the frame `frame` places things in:
    // what a placement inside that frame has to gain for the part to land where it was moved.
    [[nodiscard]] static gp_Trsf inFrame(const gp_Trsf& move, const gp_Trsf& frame)
    {
        return frame.Inverted().Multiplied(move).Multiplied(frame);
    }

    static void copyName(const TDF_Label& from, const TDF_Label& to)
    {
        occ::handle<TDataStd_Name> name;
        if (from.FindAttribute(TDataStd_Name::GetID(), name)) TDataStd_Name::Set(to, name->Get());
    }

    void copyAttributes(const TDF_Label& from, const TDF_Label& to)
    {
        copyName(from, to);
        detail::copyLabelColors(from, to, colors_);
    }

    [[nodiscard]] gp_Trsf scaled(gp_Trsf placement) const
    {
        if (std::abs(scale_ - 1.0) > 1e-12) placement.SetTranslationPart(placement.TranslationPart() * scale_);
        return placement;
    }

    [[nodiscard]] TopoDS_Shape scaled(const TopoDS_Shape& shape) const
    {
        return std::abs(scale_ - 1.0) > 1e-12 ? detail::scaledAboutOrigin(shape, scale_) : shape;
    }

    // A part definition, minus any of its solids that were excluded one by one. Shared
    // between occurrences whenever it is copied whole, so instancing survives. `world` is
    // where the occurrence sits in the assembly (millimetres); `wholeMove` moves a lone part
    // file's whole shape, which has no placement of its own to carry it.
    std::optional<TDF_Label> copyPart(const PlannedNode& planned, const gp_Trsf& world, const gp_Trsf& wholeMove = gp_Trsf{})
    {
        const auto& definition = planned.definition;
        const auto shape = XCAFDoc_ShapeTool::GetShape(definition);
        std::vector<TopoDS_Shape> keptSolids;
        std::vector<gp_Trsf> solidMoves;
        std::vector<TopoDS_Shape> repainted;
        std::vector<Quantity_Color> solidPaint;
        const int solidCount = static_cast<int>(planned.solidIds.size());
        int removedSolids = 0;
        bool solidsMoved = false;
        TopExp_Explorer explorer(shape, TopAbs_SOLID);
        for (std::size_t index = 0; index < planned.solidIds.size(); ++index) {
            const auto& bodyId = planned.solidIds[index];
            const auto solid = explorer.Current();
            explorer.Next();
            if (excluded(bodyId)) {
                ++removedSolids;
                continue;
            }
            keptSolids.push_back(solid);
            if (const auto color = detail::colorFromHex(planned.solidColors[index]); color && planned.color.empty()) {
                repainted.push_back(solid);
                solidPaint.push_back(*color);
            }
            // One body of a multi-body part moved on its own: the move happens inside the
            // part, so this occurrence gets a definition of its own.
            solidMoves.push_back(inFrame(moveOf(bodyId), world));
            solidsMoved = solidsMoved || isMoved(bodyId);
        }
        const bool wholeMoved = wholeMove.Form() != gp_Identity;
        if (solidCount > 1 && removedSolids == solidCount) {
            removed_ += removedSolids;
            return std::nullopt;
        }
        // Copies share one part as long as they are the same colours: a recoloured copy of a part
        // gets its own, which every CAD tool reads, where a colour on the placement alone is
        // hidden by any colour the part's faces have.
        auto key = labelEntry(definition) + "|" + planned.definitionName + "|" + planned.color;
        for (const auto& color : planned.solidColors) key += "|" + color;
        const bool shared = removedSolids == 0 && !solidsMoved && !wholeMoved;
        if (shared) {
            if (const auto known = parts_by_definition_.find(key); known != parts_by_definition_.end()) return known->second;
        }

        TopoDS_Shape kept = scaled(shape);
        // What the written shape was made from, piece by piece, to find its faces again.
        struct Piece final { TopoDS_Shape source; TopoDS_Shape target; };
        std::vector<Piece> pieces;
        // The document knows a shape by its geometry, so one with colours of its own must not
        // be the same geometry as the copy that keeps the file's.
        const bool recoloured = !planned.color.empty() || !repainted.empty();
        const auto own = [recoloured](const TopoDS_Shape& part) {
            return recoloured ? BRepBuilderAPI_Copy(part, false, false).Shape() : part;
        };
        if (removedSolids > 0 || solidsMoved) {
            removed_ += removedSolids;
            TopoDS_Compound compound;
            BRep_Builder builder;
            builder.MakeCompound(compound);
            for (std::size_t index = 0; index < keptSolids.size(); ++index) {
                auto solid = own(scaled(keptSolids[index]));
                if (solidMoves[index].Form() != gp_Identity) solid = solid.Moved(TopLoc_Location(solidMoves[index]));
                builder.Add(compound, solid);
                pieces.push_back({keptSolids[index], solid});
            }
            kept = compound;
        } else {
            kept = own(kept);
            pieces.push_back({shape, kept});
        }
        if (wholeMoved) {
            kept = kept.Moved(TopLoc_Location(wholeMove));
            for (auto& piece : pieces) piece.target = piece.target.Moved(TopLoc_Location(wholeMove));
        }
        const auto label = shapes_->AddShape(kept, false, false);
        copyName(definition, label);
        setName(label, planned.definitionName);
        if (const auto color = detail::colorFromHex(planned.color)) {
            colors_->SetColor(label, *color, XCAFDoc_ColorGen);
            if (shared) parts_by_definition_.emplace(key, label);
            return label;
        }
        detail::copyLabelColors(definition, label, colors_);
        // Face and edge colours live on sub-shape labels. Scaling builds new geometry, so
        // they are found through the unscaled shape and re-attached by position in it.
        for (const auto& [source, target] : pieces)
            detail::copySubShapeColors(definition, source, target, label, shapes_, colors_, repainted);
        if (!repainted.empty()) {
            for (const auto& [source, target] : pieces) {
                const detail::ShapeCounterparts counterparts(source, target);
                for (std::size_t index = 0; index < repainted.size(); ++index) {
                    if (const auto solid = counterparts.find(repainted[index]); !solid.IsNull())
                        detail::paint(label, solid, solidPaint[index], shapes_, colors_);
                }
            }
        }
        if (shared) parts_by_definition_.emplace(key, label);
        return label;
    }

    // An assembly definition with its kept components; nothing if none are kept. `rootMove`
    // is the top assembly's own placement, which nothing else can carry, so its components do.
    std::optional<TDF_Label> copyAssembly(const PlannedNode& planned, const gp_Trsf& rootMove)
    {
        struct Kept final { const PlannedNode* node; TDF_Label child; gp_Trsf placement; };
        std::vector<Kept> kept;
        for (const auto& node : planned.components) {
            // The component lands where it was moved: its move, given in assembly space,
            // brought into this assembly's frame, and the top assembly's own move on top.
            const auto movedPlacement = rootMove.Multiplied(inFrame(moveOf(node.id), planned.world)).Multiplied(node.placement);
            std::optional<TDF_Label> child;
            if (node.isAssembly) {
                child = copyAssembly(node, gp_Trsf{});
            } else if (excluded(node.id)) {
                ++removed_;
            } else {
                child = copyPart(node, node.world);
                if (child) ++parts_;
            }
            if (child) kept.push_back({&node, *child, movedPlacement});
        }
        if (kept.empty()) return std::nullopt;

        // Two copies of one sub-assembly can be taken apart, coloured or moved differently.
        // Those that come out the same share one, so instancing survives; the others get their
        // own. The same is: the same components, by the same names, in the same places.
        const auto entryOf = [](const TDF_Label& label) { return label.IsNull() ? std::string{"-"} : labelEntry(label); };
        auto key = entryOf(planned.definition) + "|" + planned.definitionName;
        for (const auto& [node, child, placement] : kept)
            key += "|" + labelEntry(child) + ";" + entryOf(node->component) + ";" + (node->color.empty() ? "" : "c") + node->instanceName;
        auto& written = assemblies_[key];
        for (const auto& known : written) {
            bool same = known.placements.size() == kept.size();
            for (std::size_t index = 0; same && index < kept.size(); ++index)
                same = samePlacement(known.placements[index], kept[index].placement);
            if (same) return known.label;
        }

        const auto assembly = shapes_->NewShape();
        if (!planned.definition.IsNull()) copyAttributes(planned.definition, assembly);
        setName(assembly, planned.definitionName);
        WrittenAssembly result{assembly, {}};
        for (const auto& [node, child, placement] : kept) {
            result.placements.push_back(placement);
            const auto added = shapes_->AddComponent(assembly, child, TopLoc_Location(placement));
            if (added.IsNull()) continue;
            if (!node->component.IsNull()) {
                copyName(node->component, added);
                if (node->color.empty()) detail::copyLabelColors(node->component, added, colors_);
            }
            setName(added, !node->instanceName.empty() || !node->component.IsNull() ? node->instanceName : node->definitionName);
        }
        written.push_back(std::move(result));
        return assembly;
    }

    // An assembly already written, and where it has its components.
    struct WrittenAssembly final {
        TDF_Label label;
        std::vector<gp_Trsf> placements;
    };

    import::NodeIds ids_;
    const AssemblyExportRequest& request_;
    double scale_;
    occ::handle<XCAFDoc_ShapeTool> shapes_;
    occ::handle<XCAFDoc_ColorTool> colors_;
    std::unordered_map<std::string, TDF_Label> parts_by_definition_;
    std::unordered_map<std::string, std::vector<WrittenAssembly>> assemblies_;
    int parts_{};
    int removed_{};
};

} // namespace

namespace {

// OCCT's progress through the STEP translation, mapped into [from, to] of the whole.
class StageProgress final : public Message_ProgressIndicator {
public:
    StageProgress(const AssemblyExportRequest& request, double from, double to) : request_(request), from_(from), to_(to) {}

    void Show(const Message_ProgressScope&, const bool isForce) override
    {
        const auto position = std::clamp(GetPosition(), 0.0, 1.0);
        if (!isForce && position - lastReported_ < 0.01) return;
        lastReported_ = position;
        request_.progress("translate", from_ + (to_ - from_) * position);
    }

private:
    const AssemblyExportRequest& request_;
    double from_;
    double to_;
    double lastReported_{-1.0};
};

// Writes the datum into the translated file as a named coordinate system, the geometry left
// where it is: an AXIS2_PLACEMENT_3D in a constructive geometry representation of the
// product, the way CAD tools exchange reference coordinate systems.
void addDatumAxes(STEPCAFControl_Writer& writer, const AssemblyExportRequest& request)
{
    const auto model = writer.ChangeWriter().Model();
    // The top product's representation: of those that define a product, the one that no
    // other places. Each component's own is placed by a relationship naming it first.
    std::vector<occ::handle<StepRepr_Representation>> placed;
    std::vector<occ::handle<StepRepr_Representation>> defining;
    for (int index = 1; index <= model->NbEntities(); ++index) {
        const auto entity = model->Value(index);
        if (const auto relation = occ::down_cast<StepRepr_ShapeRepresentationRelationshipWithTransformation>(entity); !relation.IsNull())
            placed.push_back(relation->Rep1());
        else if (const auto shape = occ::down_cast<StepShape_ShapeDefinitionRepresentation>(entity); !shape.IsNull())
            defining.push_back(shape->UsedRepresentation());
    }
    const auto top = std::ranges::find_if(defining, [&placed](const auto& representation) {
        return !representation.IsNull() && std::ranges::find(placed, representation) == placed.end();
    });
    if (top == defining.end()) throw std::runtime_error("the coordinate system could not be written");

    const double unit = request.outputUnit == units::LengthUnit::Inch ? 25.4 : 1.0;
    const auto fromDatum = request.structure.toDatum.Inverted();
    const gp_XYZ origin = fromDatum.TranslationPart() / unit;
    const gp_Ax2 axes(gp_Pnt(origin), gp_Dir(gp_Vec(0.0, 0.0, 1.0).Transformed(fromDatum)),
                      gp_Dir(gp_Vec(1.0, 0.0, 0.0).Transformed(fromDatum)));
    const GeomToStep_MakeAxis2Placement3d make(axes);
    const auto name = new TCollection_HAsciiString(request.structure.datumName.empty() ? "Datum" : request.structure.datumName.c_str());
    const auto axis = make.Value();
    axis->SetName(name);

    const occ::handle<NCollection_HArray1<occ::handle<StepRepr_RepresentationItem>>> items =
        new NCollection_HArray1<occ::handle<StepRepr_RepresentationItem>>(1, 1);
    items->SetValue(1, axis);
    const occ::handle<StepRepr_ConstructiveGeometryRepresentation> geometry = new StepRepr_ConstructiveGeometryRepresentation;
    geometry->Init(name, items, (*top)->ContextOfItems());
    const occ::handle<StepRepr_ConstructiveGeometryRepresentationRelationship> relation =
        new StepRepr_ConstructiveGeometryRepresentationRelationship;
    relation->Init(new TCollection_HAsciiString("supplemental geometry"), new TCollection_HAsciiString(""), *top, geometry);
    model->AddWithRefs(relation);
}

void report(const AssemblyExportRequest& request, const std::string& stage, const double fraction)
{
    if (request.progress) request.progress(stage, fraction);
}

} // namespace

AssemblyExportResult AssemblyExporter::write(const import::ImportResult& imported, const AssemblyExportRequest& request) const
{
    report(request, "copy", 0.0);
    if (!imported.native || imported.native->document.IsNull()) throw std::runtime_error("import has no native XCAF document");
    occ::handle<TDocStd_Document> document;
    XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", document);
    TreeCopy copy(imported, request, document);
    copy.copy(imported);
    auto result = copy.result();
    // A lone part file counts as one part when kept.
    NCollection_Sequence<TDF_Label> written;
    XCAFDoc_DocumentTool::ShapeTool(document->Main())->GetFreeShapes(written);
    if (written.IsEmpty()) throw std::runtime_error("every part is hidden, so there is nothing to export");
    if (result.partCount == 0) result.partCount = written.Length();
    XCAFDoc_DocumentTool::ShapeTool(document->Main())->UpdateAssemblies();

    report(request, request.output == AssemblyOutput::Step ? "translate"
                    : request.output == AssemblyOutput::Stl ? "mesh" : "draw", 0.15);
    if (request.output != AssemblyOutput::Step) {
        // One shape of everything kept, each part where it was placed (or moved), in mm.
        const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
        TopoDS_Compound everything;
        BRep_Builder builder;
        builder.MakeCompound(everything);
        for (int index = 1; index <= written.Length(); ++index) builder.Add(everything, shapes->GetShape(written.Value(index)));
        if (request.output == AssemblyOutput::Stl) {
            const auto unitScale = request.outputUnit == units::LengthUnit::Inch ? 1.0 / 25.4 : 1.0;
            detail::writeStlShape(detail::scaledAboutOrigin(everything, unitScale), request.destination);
            report(request, "write", 1.0);
            return result;
        }
        drawing::ShapeDrawingRequest drawingRequest;
        drawingRequest.destination = request.destination;
        drawingRequest.format = request.output == AssemblyOutput::Dxf ? drawing::DrawingFormat::Dxf
                              : request.output == AssemblyOutput::Svg ? drawing::DrawingFormat::Svg
                                                                      : drawing::DrawingFormat::Pdf;
        drawingRequest.viewDirection = request.viewDirection;
        drawingRequest.upDirection = request.upDirection;
        try {
            static_cast<void>(drawing::DrawingExporter{}.writeShape(everything, drawingRequest));
        } catch (...) {
            std::error_code ignored;
            std::filesystem::remove(request.destination, ignored);
            throw;
        }
        report(request, "write", 1.0);
        return result;
    }

    // Geometry is in millimetres now; the writer converts to the requested unit.
    XCAFDoc_DocumentTool::SetLengthUnit(document, 1.0, UnitsMethods_LengthUnit_Millimeter);
    const bool inches = request.outputUnit == units::LengthUnit::Inch;
    std::filesystem::create_directories(request.destination.parent_path());
    detail::AtomicExportFile partial(request.destination);
    STEPCAFControl_Writer writer;
    writer.SetNameMode(true);
    writer.SetColorMode(true);
    DESTEP_Parameters parameters;
    parameters.WriteUnit = inches ? UnitsMethods_LengthUnit_Inch : UnitsMethods_LengthUnit_Millimeter;
    // Translating is nearly all of the time; writing the file the rest.
    bool transferred = false;
    if (request.progress) {
        const occ::handle<StageProgress> indicator = new StageProgress(request, 0.15, 0.85);
        transferred = writer.Transfer(document, parameters, STEPControl_AsIs, nullptr, indicator->Start());
    } else {
        transferred = writer.Transfer(document, parameters);
    }
    if (!transferred) throw std::runtime_error("STEP writer could not translate the assembly");
    if (request.structure.datumMode == AssemblyStructure::DatumMode::AxisPlacement) addDatumAxes(writer, request);
    report(request, "write", 0.85);
    if (writer.Write(partial.partial().string().c_str()) != IFSelect_RetDone) throw std::runtime_error("STEP writer failed");
    partial.finalize();
    report(request, "write", 1.0);
    return result;
}

} // namespace loupe::exporting
