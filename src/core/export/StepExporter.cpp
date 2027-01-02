#include "core/export/StepExporter.h"
#include "core/export/AtomicExportFile.h"
#include "core/export/DatumAxes.h"
#include "core/export/ShapeSelection.h"

#include <DESTEP_Parameters.hxx>
#include <Quantity_ColorRGBA.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TCollection_AsciiString.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDF_Tool.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopoDS_Shape.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Iterator.hxx>
#include <XCAFDoc_ColorTool.hxx>

#include <filesystem>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace loupe::exporting {
namespace {

// Colours a written shape from the node it was made from: one part, or every part of a
// sub-assembly, each found by its place in the tree.
class ShapePainter final {
public:
    ShapePainter(const import::ImportResult& imported, const ColorOverrides& overrides,
                 const occ::handle<TDocStd_Document>& target, const TDF_Label& label)
        : source_(imported.native->document)
        , overrides_(overrides)
        , shapes_(XCAFDoc_DocumentTool::ShapeTool(target->Main()))
        , colors_(XCAFDoc_DocumentTool::ColorTool(target->Main()))
        , label_(label)
    {
        for (const auto& node : imported.snapshot.nodes)
            if (node.parentId) children_[*node.parentId].push_back(&node);
    }

    // `source` is the node's shape in the opened document, `target` its copy in the new one.
    void paint(const domain::AssemblyNode& node, const TopoDS_Shape& source, const TopoDS_Shape& target)
    {
        const auto known = children_.find(node.id);
        const auto children = known == children_.end() ? std::vector<const domain::AssemblyNode*>{} : known->second;

        if (node.kind == domain::NodeKind::Subassembly || node.kind == domain::NodeKind::Root) {
            // An assembly's shape holds one shape per component, in the order the tree has them.
            TopoDS_Iterator from(source);
            TopoDS_Iterator to(target);
            for (const auto* child : children) {
                if (!from.More() || !to.More()) return;
                paint(*child, from.Value(), to.Value());
                from.Next();
                to.Next();
            }
            return;
        }

        TDF_Label label;
        TDF_Tool::Label(source_->GetData(), node.hierarchyPath.c_str(), label);
        if (label.IsNull()) return;
        TDF_Label definition = label;
        if (XCAFDoc_ShapeTool::IsComponent(label)) XCAFDoc_ShapeTool::GetReferredShape(label, definition);
        if (const auto color = detail::overrideFor(overrides_, node.id)) {
            detail::paint(label_, target, *color, shapes_, colors_);
            return;
        }
        std::vector<TopoDS_Shape> repainted;
        std::vector<std::pair<TopoDS_Shape, Quantity_Color>> solids;
        if (!node.subSolidIndex) {
            // Several bodies in one part: each has its own node, in the order of the solids.
            TopExp_Explorer from(source, TopAbs_SOLID);
            TopExp_Explorer to(target, TopAbs_SOLID);
            for (const auto* body : children) {
                if (!from.More() || !to.More()) break;
                if (const auto color = detail::overrideFor(overrides_, body->id)) {
                    repainted.push_back(from.Current());
                    solids.emplace_back(to.Current(), *color);
                }
                from.Next();
                to.Next();
            }
        }
        // The file's colour of the part, then of this placement of it, which wins, then of its
        // solids and faces, which win over both.
        for (const auto& from : {definition, label}) {
            Quantity_ColorRGBA color;
            for (const auto type : {XCAFDoc_ColorSurf, XCAFDoc_ColorGen}) {
                if (!XCAFDoc_ColorTool::GetColor(from, type, color)) continue;
                detail::paint(label_, target, color.GetRGB(), shapes_, colors_);
                break;
            }
        }
        const auto placed = XCAFDoc_ShapeTool::GetShape(definition);
        // Sub-shape labels are in the part's own frame; inside an assembly the part is placed.
        const auto local = node.subSolidIndex ? source : source.Located(placed.Location());
        detail::copySubShapeColors(definition, local, target, label_, shapes_, colors_, localized(repainted, source, local));
        for (const auto& [solid, color] : solids) detail::paint(label_, solid, color, shapes_, colors_);
    }

private:
    // The solids of `source` as they are in `local`, the same shape in the part's own frame.
    static std::vector<TopoDS_Shape> localized(const std::vector<TopoDS_Shape>& solids, const TopoDS_Shape& source,
                                               const TopoDS_Shape& local)
    {
        if (solids.empty()) return {};
        const detail::ShapeCounterparts counterparts(source, local);
        std::vector<TopoDS_Shape> result;
        for (const auto& solid : solids)
            if (const auto found = counterparts.find(solid); !found.IsNull()) result.push_back(found);
        return result;
    }

    occ::handle<TDocStd_Document> source_;
    const ColorOverrides& overrides_;
    occ::handle<XCAFDoc_ShapeTool> shapes_;
    occ::handle<XCAFDoc_ColorTool> colors_;
    TDF_Label label_;
    std::unordered_map<std::string, std::vector<const domain::AssemblyNode*>> children_;
};

} // namespace

ExportResult StepExporter::write(const import::ImportResult& imported, const OutputRow& output,
                                 const ColorOverrides& colors, const AssemblyStructure& structure) const
{
    if (output.format() != Format::Step) throw std::invalid_argument("STEP exporter requires a STEP output row");
    if (!imported.native || imported.native->document.IsNull()) throw std::runtime_error("import has no native XCAF document");
    const auto& node = detail::selectedNode(imported, output.nodeId());
    const TopoDS_Shape source = detail::localShape(imported, node);
    TopoDS_Shape shape = source;
    if (output.coordinates() == Coordinates::Assembly) shape = detail::placedInAssembly(shape, node);
    // OCCT may normalize source STEP coordinates into the XCAF native unit.  Rebase the
    // reviewed source->output factor once, preserving an explicit override's multiplier.
    shape = detail::scaledAboutOrigin(shape, output.sourceToOutputScale() * detail::nativeUnitRebase(imported));

    occ::handle<TDocStd_Document> document;
    XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", document);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const auto label = shapes->AddShape(shape, false);
    // The part's name, or the one it was given in Loupe: without one the file says "SOLID".
    const auto& name = node.definitionName.empty() ? node.name : node.definitionName;
    TDataStd_Name::Set(label, TCollection_ExtendedString(name.c_str(), true));
    ShapePainter(imported, colors, document, label).paint(node, source, XCAFDoc_ShapeTool::GetShape(label));
    const bool inches = output.stepOutputUnit() == StepOutputUnit::Inch;
    XCAFDoc_DocumentTool::SetLengthUnit(
        document, 1.0, inches ? UnitsMethods_LengthUnit_Inch : UnitsMethods_LengthUnit_Millimeter);

    const std::filesystem::path final(output.finalPath());
    std::filesystem::create_directories(final.parent_path());
    detail::AtomicExportFile partial(final);
    STEPCAFControl_Writer writer;
    writer.SetNameMode(true);
    writer.SetColorMode(true);
    DESTEP_Parameters parameters;
    parameters.WriteUnit = inches ? UnitsMethods_LengthUnit_Inch : UnitsMethods_LengthUnit_Millimeter;
    if (!writer.Transfer(document, parameters)) throw std::runtime_error("STEP writer could not translate the part");
    if (structure.datumMode == AssemblyStructure::DatumMode::AxisPlacement && output.coordinates() == Coordinates::Assembly)
        detail::addDatumAxes(writer, structure, inches ? units::LengthUnit::Inch : units::LengthUnit::Millimeter);
    if (writer.Write(partial.partial().string().c_str()) != IFSelect_RetDone) throw std::runtime_error("STEP writer failed");
    partial.finalize();
    return {true, 1, false, inches ? units::LengthUnit::Inch : units::LengthUnit::Millimeter};
}

} // namespace loupe::exporting
