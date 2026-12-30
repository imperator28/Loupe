#include <catch2/catch_test_macros.hpp>

#include "core/export/AssemblyExporter.h"
#include "core/export/ExportPlan.h"
#include "core/export/StepExporter.h"
#include "core/import/StepImporter.h"

#include <BRepBndLib.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <Quantity_ColorRGBA.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS_Compound.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace {

using loupe::domain::NodeKind;

const std::string kNone = "none";
const std::string kFileRed = "#CC1A1A";
const std::string kFileGreen = "#00FF00";
const std::string kFileBlue = "#1A33CC";
const std::string kUserPurple = "#8040C0";
const std::string kUserOrange = "#E08020";

class ScopedDirectory {
public:
    explicit ScopedDirectory(const std::string& name)
        : path_(std::filesystem::temp_directory_path() / ("loupe-export-colors-" + name))
    {
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~ScopedDirectory() { std::filesystem::remove_all(path_); }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

Quantity_Color colorOf(const std::string& hex) { return *loupe::exporting::detail::colorFromHex(hex); }

std::string hexOf(const Quantity_Color& color)
{
    double red = 0.0, green = 0.0, blue = 0.0;
    color.Values(red, green, blue, Quantity_TOC_sRGB);
    char text[8];
    std::snprintf(text, sizeof text, "#%02X%02X%02X", static_cast<unsigned>(std::lround(red * 255)) & 0xFFU,
                  static_cast<unsigned>(std::lround(green * 255)) & 0xFFU, static_cast<unsigned>(std::lround(blue * 255)) & 0xFFU);
    return text;
}

TopLoc_Location at(const double x)
{
    gp_Trsf shift;
    shift.SetTranslation(gp_Vec(x, 0.0, 0.0));
    return TopLoc_Location(shift);
}

// One Block, with two solids (blue and plain), and a Plate that is red with one green face:
//   Machine: Unit at 0 {Plate at 0, Plate at 100}, Unit at 1000 (the same), Block at 5000.
std::filesystem::path writeColouredMachine(const std::filesystem::path& file)
{
    occ::handle<TDocStd_Document> document;
    XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", document);
    XCAFDoc_DocumentTool::SetLengthUnit(document, 1.0, UnitsMethods_LengthUnit_Millimeter);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const auto colors = XCAFDoc_DocumentTool::ColorTool(document->Main());
    const auto named = [](const TDF_Label& label, const char* name) {
        TDataStd_Name::Set(label, TCollection_ExtendedString(name));
        return label;
    };

    const TopoDS_Shape box = BRepPrimAPI_MakeBox(40.0, 40.0, 10.0).Shape();
    const auto plate = named(shapes->AddShape(box, false), "Plate");
    colors->SetColor(plate, colorOf(kFileRed), XCAFDoc_ColorGen);
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(box, TopAbs_FACE, faces);
    colors->SetColor(shapes->AddSubShape(plate, faces(2)), colorOf(kFileGreen), XCAFDoc_ColorSurf);

    BRep_Builder builder;
    TopoDS_Compound solids;
    builder.MakeCompound(solids);
    const TopoDS_Shape first = BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape();
    builder.Add(solids, first);
    builder.Add(solids, BRepPrimAPI_MakeBox(gp_Pnt(50.0, 0.0, 0.0), 6.0, 6.0, 6.0).Shape());
    const auto block = named(shapes->AddShape(solids, false), "Block");
    TopTools_IndexedMapOfShape firstFaces;
    TopExp::MapShapes(first, TopAbs_FACE, firstFaces);
    for (int index = 1; index <= firstFaces.Extent(); ++index)
        colors->SetColor(shapes->AddSubShape(block, firstFaces(index)), colorOf(kFileBlue), XCAFDoc_ColorSurf);

    const auto unit = named(shapes->NewShape(), "Unit");
    shapes->AddComponent(unit, plate, at(0.0));
    shapes->AddComponent(unit, plate, at(100.0));
    const auto root = named(shapes->NewShape(), "Machine");
    shapes->AddComponent(root, unit, at(0.0));
    shapes->AddComponent(root, unit, at(1000.0));
    shapes->AddComponent(root, block, at(5000.0));
    shapes->UpdateAssemblies();

    STEPCAFControl_Writer writer;
    writer.SetNameMode(true);
    writer.SetColorMode(true);
    REQUIRE(writer.Perform(document, file.string().c_str()));
    return file;
}

using FaceColors = std::map<std::string, int>;

// How many faces of each solid are drawn in which colour, by the solid's left edge. The colour
// is resolved as the viewport does: the face's own, else the placement's, the solid's, the part's.
std::map<int, FaceColors> drawnColors(const loupe::import::ImportResult& imported)
{
    const auto& native = *imported.native;
    const auto colors = XCAFDoc_DocumentTool::ColorTool(native.document->Main());
    std::map<int, FaceColors> result;
    for (std::size_t index = 0; index < native.shapes.size(); ++index) {
        const auto placed = native.shapes[index].Moved(TopLoc_Location(native.shapePlacements[index]));
        TopExp_Explorer placedSolid(placed, TopAbs_SOLID);
        for (TopExp_Explorer solid(native.shapes[index], TopAbs_SOLID); solid.More(); solid.Next(), placedSolid.Next()) {
            Quantity_ColorRGBA color;
            const auto ofShape = [&](const TopoDS_Shape& shape) -> std::optional<std::string> {
                if (colors->GetColor(shape, XCAFDoc_ColorSurf, color) || colors->GetColor(shape, XCAFDoc_ColorGen, color))
                    return hexOf(color.GetRGB());
                return std::nullopt;
            };
            const auto ofLabel = [&](const TDF_Label& label) -> std::optional<std::string> {
                if (XCAFDoc_ColorTool::GetColor(label, XCAFDoc_ColorSurf, color) || XCAFDoc_ColorTool::GetColor(label, XCAFDoc_ColorGen, color))
                    return hexOf(color.GetRGB());
                return std::nullopt;
            };
            auto body = ofLabel(native.labels[index]);
            if (!body) body = ofShape(solid.Current());
            if (!body) body = ofLabel(native.definitionLabels[index]);
            Bnd_Box bounds;
            BRepBndLib::AddOptimal(placedSolid.Current(), bounds, false, false);
            double x = 0, y = 0, z = 0, xMax = 0, yMax = 0, zMax = 0;
            bounds.Get(x, y, z, xMax, yMax, zMax);
            for (TopExp_Explorer face(solid.Current(), TopAbs_FACE); face.More(); face.Next())
                ++result[static_cast<int>(std::lround(x))][ofShape(face.Current()).value_or(body.value_or(kNone))];
        }
    }
    return result;
}

const FaceColors kFilePlate{{kFileRed, 5}, {kFileGreen, 1}};
FaceColors all(const std::string& color) { return {{color, 6}}; }

// The node of a kind placed at x, in the order of the tree.
const loupe::domain::AssemblyNode& nodeAt(const loupe::import::ImportResult& imported, const std::string& name, const double x)
{
    for (const auto& node : imported.snapshot.nodes)
        if (node.name == name && node.kind != NodeKind::Definition && std::abs(node.placement.columnMajor[12] - x) < 1e-6) return node;
    FAIL("no such node: " << name << " at " << x);
    return imported.snapshot.nodes.front();
}

std::map<int, FaceColors> exportAssembly(const loupe::import::ImportResult& imported, loupe::exporting::AssemblyExportRequest request,
                                         const std::filesystem::path& file, loupe::import::ImportResult* reread = nullptr)
{
    request.destination = file;
    static_cast<void>(loupe::exporting::AssemblyExporter{}.write(imported, request));
    const auto read = loupe::import::StepImporter{}.read(file);
    if (reread) *reread = read;
    return drawnColors(read);
}

std::map<int, FaceColors> exportNode(const loupe::import::ImportResult& imported, const loupe::domain::AssemblyNode& node,
                                     const loupe::exporting::ColorOverrides& colors, const std::filesystem::path& directory,
                                     const loupe::exporting::Coordinates coordinates = loupe::exporting::Coordinates::Assembly)
{
    using namespace loupe::exporting;
    PlanRequest request;
    request.selections = {{node.id, node.kind == NodeKind::Occurrence ? SelectionKind::Occurrence
                                    : node.kind == NodeKind::Body     ? SelectionKind::Body
                                                                      : SelectionKind::Subassembly}};
    request.hierarchyPaths = {{node.id, node.hierarchyPath}};
    request.destination = directory.string();
    request.coordinates = coordinates;
    request.stepOutputUnit = StepOutputUnit::Millimeter;
    const auto plan = buildPlan(request);
    static_cast<void>(StepExporter{}.write(imported, plan.outputs().front(), colors));
    return drawnColors(loupe::import::StepImporter{}.read(plan.outputs().front().finalPath()));
}

} // namespace

TEST_CASE("an assembly export carries the colours set in Loupe, on the right copies", "[export][assembly][color]")
{
    const ScopedDirectory directory("assembly");
    const auto imported = loupe::import::StepImporter{}.read(writeColouredMachine(directory.path() / "machine.step"));
    const std::map<int, FaceColors> fromFile{{0, kFilePlate}, {100, kFilePlate}, {1000, kFilePlate}, {1100, kFilePlate},
                                             {5000, all(kFileBlue)}, {5050, all(kNone)}};
    REQUIRE(drawnColors(imported) == fromFile);

    // Nothing recoloured: the file's own colours, one part and one sub-assembly shared by all.
    loupe::import::ImportResult reread;
    CHECK(exportAssembly(imported, {}, directory.path() / "plain.step", &reread) == fromFile);
    CHECK(reread.definitionCount == imported.definitionCount);

    // One copy in the second Unit, whose twin in the first must keep the file's colours.
    loupe::exporting::AssemblyExportRequest one;
    one.colors.emplace(nodeAt(imported, "Plate", 1100.0).id, kUserPurple);
    auto expected = fromFile;
    expected[1100] = all(kUserPurple);
    CHECK(exportAssembly(imported, one, directory.path() / "one.step") == expected);

    // Every copy: the green face goes too, as on screen, and they still share one part.
    loupe::exporting::AssemblyExportRequest every;
    expected = fromFile;
    for (const int x : {0, 100, 1000, 1100}) {
        every.colors.emplace(nodeAt(imported, "Plate", x).id, kUserOrange);
        expected[x] = all(kUserOrange);
    }
    CHECK(exportAssembly(imported, every, directory.path() / "every.step", &reread) == expected);
    CHECK(reread.definitionCount == imported.definitionCount);

    // One solid of a part that bundles two, and the other.
    const auto& block = nodeAt(imported, "Block", 5000.0);
    REQUIRE(block.bodyIds.size() == 2);
    for (const std::size_t body : {0U, 1U}) {
        loupe::exporting::AssemblyExportRequest solid;
        solid.colors.emplace(block.bodyIds[body], kUserPurple);
        expected = fromFile;
        expected[body == 0 ? 5000 : 5050] = all(kUserPurple);
        CHECK(exportAssembly(imported, solid, directory.path() / "solid.step") == expected);
    }
}

TEST_CASE("colours survive an assembly export that scales, moves and leaves parts out", "[export][assembly][color]")
{
    const ScopedDirectory directory("assembly-changed");
    const auto imported = loupe::import::StepImporter{}.read(writeColouredMachine(directory.path() / "machine.step"));

    // Scaled geometry is new geometry: its face colours are found again by position.
    loupe::exporting::AssemblyExportRequest scaled;
    scaled.nativeToMillimeters = 2.0;
    scaled.colors.emplace(nodeAt(imported, "Plate", 100.0).id, kUserPurple);
    CHECK(exportAssembly(imported, scaled, directory.path() / "scaled.step")
          == std::map<int, FaceColors>{{0, kFilePlate}, {200, all(kUserPurple)}, {2000, kFilePlate}, {2200, kFilePlate},
                                       {10000, all(kFileBlue)}, {10100, all(kNone)}});

    const auto& block = nodeAt(imported, "Block", 5000.0);
    loupe::exporting::AssemblyExportRequest changed;
    gp_Trsf move;
    move.SetTranslation(gp_Vec(500.0, 0.0, 0.0));
    changed.moved.emplace(block.bodyIds[1], move);
    changed.colors.emplace(block.bodyIds[1], kUserPurple);
    changed.excludedNodeIds.insert(nodeAt(imported, "Plate", 0.0).id);
    CHECK(exportAssembly(imported, changed, directory.path() / "changed.step")
          == std::map<int, FaceColors>{{100, kFilePlate}, {1000, kFilePlate}, {1100, kFilePlate},
                                       {5000, all(kFileBlue)}, {5550, all(kUserPurple)}});
}

TEST_CASE("a part export carries its colours", "[export][step][color]")
{
    const ScopedDirectory directory("part");
    const auto imported = loupe::import::StepImporter{}.read(writeColouredMachine(directory.path() / "machine.step"));
    const auto& plate = nodeAt(imported, "Plate", 1100.0);
    const auto& block = nodeAt(imported, "Block", 5000.0);

    // The file's own colours, faces included, when nothing was recoloured.
    CHECK(exportNode(imported, plate, {}, directory.path()) == std::map<int, FaceColors>{{1100, kFilePlate}});
    CHECK(exportNode(imported, plate, {{plate.id, kUserPurple}}, directory.path())
          == std::map<int, FaceColors>{{1100, all(kUserPurple)}});
    // Another copy's colour is not this one's.
    CHECK(exportNode(imported, plate, {{nodeAt(imported, "Plate", 0.0).id, kUserPurple}}, directory.path())
          == std::map<int, FaceColors>{{1100, kFilePlate}});

    CHECK(exportNode(imported, block, {{block.bodyIds[1], kUserPurple}}, directory.path())
          == std::map<int, FaceColors>{{5000, all(kFileBlue)}, {5050, all(kUserPurple)}});
    const auto body = [&](const std::size_t index) -> const loupe::domain::AssemblyNode& {
        for (const auto& node : imported.snapshot.nodes)
            if (node.id == block.bodyIds[index]) return node;
        return block;
    };
    CHECK(exportNode(imported, body(0), {}, directory.path(), loupe::exporting::Coordinates::Local)
          == std::map<int, FaceColors>{{0, all(kFileBlue)}});
    CHECK(exportNode(imported, body(1), {{block.bodyIds[1], kUserOrange}}, directory.path())
          == std::map<int, FaceColors>{{5050, all(kUserOrange)}});
}

TEST_CASE("a sub-assembly export carries the colours of each part in it", "[export][step][color]")
{
    const ScopedDirectory directory("subassembly");
    const auto imported = loupe::import::StepImporter{}.read(writeColouredMachine(directory.path() / "machine.step"));
    const auto& unit = nodeAt(imported, "Unit", 1000.0);
    CHECK(exportNode(imported, unit, {}, directory.path())
          == std::map<int, FaceColors>{{1000, kFilePlate}, {1100, kFilePlate}});
    CHECK(exportNode(imported, unit, {{nodeAt(imported, "Plate", 1100.0).id, kUserPurple}}, directory.path())
          == std::map<int, FaceColors>{{1000, kFilePlate}, {1100, all(kUserPurple)}});
}
