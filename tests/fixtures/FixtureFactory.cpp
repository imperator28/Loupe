#include "fixtures/FixtureFactory.h"

#include <BRepBuilderAPI_Transform.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <DESTEP_Parameters.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TDocStd_Document.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shape.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <BRep_Builder.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <TDataStd_Name.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <stdexcept>

namespace loupe::tests {
namespace {

occ::handle<TDocStd_Document> makeDocument(const FixtureUnit unit)
{
    auto document = occ::handle<TDocStd_Document>();
    XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", document);
    XCAFDoc_DocumentTool::SetLengthUnit(
        document,
        unit == FixtureUnit::Inch ? 1.0 : 1.0,
        unit == FixtureUnit::Inch ? UnitsMethods_LengthUnit_Inch : UnitsMethods_LengthUnit_Millimeter);
    return document;
}

std::filesystem::path write(const occ::handle<TDocStd_Document>& document, const std::filesystem::path& file, const FixtureUnit unit)
{
    std::filesystem::create_directories(file.parent_path().empty() ? std::filesystem::current_path() : file.parent_path());
    STEPCAFControl_Writer writer;
    writer.SetNameMode(true);
    writer.SetColorMode(true);
    DESTEP_Parameters parameters;
    parameters.WriteUnit = unit == FixtureUnit::Inch ? UnitsMethods_LengthUnit_Inch : UnitsMethods_LengthUnit_Millimeter;
    if (!writer.Perform(document, file.string().c_str(), parameters)) {
        throw std::runtime_error("failed to write generated STEP fixture");
    }
    return file;
}

} // namespace

std::filesystem::path writeRepeatedBoxAssembly(const std::filesystem::path& file, const FixtureUnit unit)
{
    const auto document = makeDocument(unit);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const TopoDS_Shape definition = BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape();
    const auto definitionLabel = shapes->AddShape(definition, false);
    BRep_Builder builder;
    TopoDS_Compound assembly;
    builder.MakeCompound(assembly);
    builder.Add(assembly, definition);
    gp_Trsf shift;
    shift.SetTranslation(gp_Vec(25.0, 0.0, 0.0));
    builder.Add(assembly, BRepBuilderAPI_Transform(definition, shift).Shape());
    const auto assemblyLabel = shapes->AddShape(assembly, true);
    (void)definitionLabel;
    (void)assemblyLabel;
    return write(document, file, unit);
}

std::filesystem::path writeTwoDefinitionAssembly(const std::filesystem::path& file)
{
    return writeTwoDefinitionAssembly(file, std::nullopt);
}

std::filesystem::path writeTwoDefinitionAssembly(const std::filesystem::path& file, const std::optional<Quantity_Color>& bothPartsColor)
{
    const auto document = makeDocument(FixtureUnit::Millimeter);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape();
    const TopoDS_Shape cylinder = BRepPrimAPI_MakeCylinder(3.0, 17.0).Shape();
    const auto boxLabel = shapes->AddShape(box, false);
    const auto cylinderLabel = shapes->AddShape(cylinder, false);
    if (bothPartsColor) {
        const auto colors = XCAFDoc_DocumentTool::ColorTool(document->Main());
        colors->SetColor(boxLabel, *bothPartsColor, XCAFDoc_ColorGen);
        colors->SetColor(cylinderLabel, *bothPartsColor, XCAFDoc_ColorGen);
    }
    BRep_Builder builder;
    TopoDS_Compound assembly;
    builder.MakeCompound(assembly);
    builder.Add(assembly, box);
    gp_Trsf shift;
    shift.SetTranslation(gp_Vec(30.0, 0.0, 0.0));
    builder.Add(assembly, BRepBuilderAPI_Transform(cylinder, shift).Shape());
    shapes->AddShape(assembly, true);
    return write(document, file, FixtureUnit::Millimeter);
}

std::filesystem::path writeDuplicatedDefinitionAssembly(const std::filesystem::path& file)
{
    const auto document = makeDocument(FixtureUnit::Millimeter);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const auto named = [](const TDF_Label& label, const char* name) {
        TDataStd_Name::Set(label, TCollection_ExtendedString(name));
        return label;
    };
    const auto at = [](const double x, const double y) {
        gp_Trsf shift;
        shift.SetTranslation(gp_Vec(x, y, 0.0));
        return TopLoc_Location(shift);
    };
    // Not its own mirror image: a step on one side, then a smaller one along it.
    const auto bolt = [](const double length) {
        const auto stem = BRepPrimAPI_MakeBox(4.0, 6.0, length).Shape();
        const auto step = BRepPrimAPI_MakeBox(gp_Pnt(4.0, 0.0, 0.0), 2.0, 3.0, 5.0).Shape();
        return BRepAlgoAPI_Fuse(stem, step).Shape();
    };
    gp_Trsf mirror;
    mirror.SetMirror(gp_Ax2(gp_Pnt(0.0, 3.0, 0.0), gp_Dir(0.0, 1.0, 0.0)));
    const TopoDS_Shape others[] = {bolt(30.0), bolt(20.0), BRepBuilderAPI_Transform(bolt(20.0), mirror, true).Shape()};
    const char* const otherNames[] = {"Bolt", "Pin", "Bolt"};
    const char* const units[] = {"Left", "Middle", "Right"};
    const auto root = named(shapes->NewShape(), "Machine");
    for (int index = 0; index < 3; ++index) {
        const auto unit = named(shapes->NewShape(), units[index]);
        shapes->AddComponent(unit, named(shapes->AddShape(bolt(20.0), false), "Bolt"), at(0.0, 0.0));
        shapes->AddComponent(unit, named(shapes->AddShape(others[index], false), otherNames[index]), at(0.0, 50.0));
        shapes->AddComponent(root, unit, at(100.0 * index, 0.0));
    }
    shapes->UpdateAssemblies();
    return write(document, file, FixtureUnit::Millimeter);
}

std::filesystem::path writeNestedBoxAssembly(const std::filesystem::path& file)
{
    const auto document = makeDocument(FixtureUnit::Millimeter);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const auto box = shapes->AddShape(BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape(), false);
    const auto subassembly = shapes->NewShape();
    gp_Trsf componentShift;
    componentShift.SetTranslation(gp_Vec(10.0, 0.0, 0.0));
    shapes->AddComponent(subassembly, box, TopLoc_Location(componentShift));
    const auto root = shapes->NewShape();
    gp_Trsf assemblyShift;
    assemblyShift.SetTranslation(gp_Vec(20.0, 0.0, 0.0));
    shapes->AddComponent(root, subassembly, TopLoc_Location(assemblyShift));
    shapes->UpdateAssemblies();
    return write(document, file, FixtureUnit::Millimeter);
}

std::filesystem::path writeFlatTwoSolidStep(const std::filesystem::path& file)
{
    const auto document = makeDocument(FixtureUnit::Millimeter);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    shapes->AddShape(BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape(), false);
    shapes->AddShape(BRepPrimAPI_MakeBox(5.0, 5.0, 5.0).Shape(), false);
    return write(document, file, FixtureUnit::Millimeter);
}

std::filesystem::path writeSingleCylinderStep(const std::filesystem::path& file)
{
    const auto document = makeDocument(FixtureUnit::Millimeter);
    XCAFDoc_DocumentTool::ShapeTool(document->Main())->AddShape(
        BRepPrimAPI_MakeCylinder(5.0, 20.0).Shape(), false);
    return write(document, file, FixtureUnit::Millimeter);
}

// One free shape whose own definition is a compound of disjoint solids, i.e. a
// single STEP product/component containing multiple separately meaningful
// bodies (the shape a `PlanRequest::Body` split should apply to) -- distinct
// from writeFlatTwoSolidStep, where each solid is its own top-level free shape.
std::filesystem::path writeMultiSolidBodyStep(const std::filesystem::path& file)
{
    const auto document = makeDocument(FixtureUnit::Millimeter);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    BRep_Builder builder;
    TopoDS_Compound body;
    builder.MakeCompound(body);
    builder.Add(body, BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape());
    gp_Trsf shift;
    shift.SetTranslation(gp_Vec(30.0, 0.0, 0.0));
    builder.Add(body, BRepBuilderAPI_Transform(BRepPrimAPI_MakeBox(6.0, 6.0, 6.0).Shape(), shift).Shape());
    shapes->AddShape(body, false);
    return write(document, file, FixtureUnit::Millimeter);
}

std::filesystem::path writeMostlyOrangeBoxWithAGreenFace(const std::filesystem::path& file)
{
    const auto document = makeDocument(FixtureUnit::Millimeter);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const auto colors = XCAFDoc_DocumentTool::ColorTool(document->Main());
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(40.0, 40.0, 10.0).Shape();
    const auto label = shapes->AddShape(box, false);
    colors->SetColor(label, Quantity_Color(0.85, 0.35, 0.0, Quantity_TOC_sRGB), XCAFDoc_ColorGen);
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(box, TopAbs_FACE, faces);
    // Face 2 is the box's +X side, 40 x 10: after the first (orange) face, so its segment
    // is not the first to arrive, and a tenth of the surface.
    const auto face = shapes->AddSubShape(label, faces(2));
    colors->SetColor(face, Quantity_Color(0.0, 1.0, 0.0, Quantity_TOC_sRGB), XCAFDoc_ColorSurf);
    return write(document, file, FixtureUnit::Millimeter);
}

} // namespace loupe::tests
