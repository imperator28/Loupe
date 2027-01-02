#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/export/AssemblyExporter.h"
#include "core/export/ShapeSelection.h"
#include "core/export/StepExporter.h"
#include "core/import/StepImporter.h"

#include <BRepBndLib.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <Bnd_Box.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopLoc_Location.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <numbers>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using loupe::domain::NodeKind;
using loupe::exporting::AssemblyExportRequest;
using loupe::exporting::AssemblyStructure;
using loupe::import::ImportResult;

class ScopedDirectory {
public:
    explicit ScopedDirectory(const std::string& name)
        : path_(std::filesystem::temp_directory_path() / ("loupe-assembly-structure-" + name))
    {
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~ScopedDirectory() { std::filesystem::remove_all(path_); }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

TDF_Label named(const TDF_Label& label, const char* name)
{
    TDataStd_Name::Set(label, TCollection_ExtendedString(name));
    return label;
}

TopLoc_Location at(const double x, const double y, const double z = 0.0, const double degrees = 0.0)
{
    gp_Trsf turn;
    turn.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), degrees * std::numbers::pi / 180.0);
    gp_Trsf shift;
    shift.SetTranslation(gp_Vec(x, y, z));
    return TopLoc_Location(shift.Multiplied(turn));
}

// Machine: a Base, and two copies of Carriage, the second turned 90 degrees. A Carriage has a
// Plate and two Screws.
ImportResult machine(const std::filesystem::path& file)
{
    occ::handle<TDocStd_Document> document;
    XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", document);
    XCAFDoc_DocumentTool::SetLengthUnit(document, 1.0, UnitsMethods_LengthUnit_Millimeter);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const auto base = named(shapes->AddShape(BRepPrimAPI_MakeBox(200.0, 50.0, 10.0).Shape(), false), "Base");
    const auto plate = named(shapes->AddShape(BRepPrimAPI_MakeBox(30.0, 20.0, 5.0).Shape(), false), "Plate");
    const auto screw = named(shapes->AddShape(BRepPrimAPI_MakeCylinder(1.5, 12.0).Shape(), false), "Screw");
    const auto carriage = named(shapes->NewShape(), "Carriage");
    named(shapes->AddComponent(carriage, plate, at(0, 0)), "Plate:1");
    named(shapes->AddComponent(carriage, screw, at(5, 5, 1)), "Screw:1");
    named(shapes->AddComponent(carriage, screw, at(25, 5, 2)), "Screw:2");
    const auto root = named(shapes->NewShape(), "Machine");
    named(shapes->AddComponent(root, base, at(0, 0)), "Base:1");
    named(shapes->AddComponent(root, carriage, at(10, 10, 10)), "Carriage:1");
    named(shapes->AddComponent(root, carriage, at(150, 10, 10, 90)), "Carriage:2");
    shapes->UpdateAssemblies();
    STEPCAFControl_Writer writer;
    writer.SetNameMode(true);
    REQUIRE(writer.Perform(document, file.string().c_str()));
    return loupe::import::StepImporter{}.read(file);
}

// The path of each node by name ("Machine/Carriage:1/Screw:2") to its id.
std::map<std::string, std::string> paths(const ImportResult& imported)
{
    std::map<std::string, std::string> byId;
    std::map<std::string, std::string> result;
    for (const auto& node : imported.snapshot.nodes) {
        if (node.kind == NodeKind::Definition) continue;
        const auto path = node.parentId ? byId.at(*node.parentId) + "/" + node.name : node.name;
        byId.emplace(node.id, path);
        result.emplace(path, node.id);
    }
    return result;
}

std::set<std::string> pathSet(const ImportResult& imported)
{
    std::set<std::string> result;
    for (const auto& [path, id] : paths(imported)) result.insert(path);
    return result;
}

// The source tree as a structure lists it, to edit from.
AssemblyStructure sourceTree(const ImportResult& imported)
{
    AssemblyStructure structure;
    structure.children = loupe::exporting::detail::arrangedChildren(imported.snapshot, {});
    return structure;
}

void move(AssemblyStructure& structure, const std::string& id, const std::string& target)
{
    for (auto& [parent, children] : structure.children) std::erase(children, id);
    structure.children[target].push_back(id);
}

// Every part's corners in the assembly, rounded and sorted: the same list means nothing moved.
std::multiset<std::array<long, 6>> placedParts(const ImportResult& imported)
{
    std::multiset<std::array<long, 6>> result;
    const auto& native = *imported.native;
    for (std::size_t index = 0; index < native.shapes.size(); ++index) {
        Bnd_Box bounds;
        BRepBndLib::AddOptimal(native.shapes[index].Moved(TopLoc_Location(native.shapePlacements[index])), bounds, false, false);
        std::array<double, 6> corner{};
        bounds.Get(corner[0], corner[1], corner[2], corner[3], corner[4], corner[5]);
        std::array<long, 6> rounded{};
        for (std::size_t axis = 0; axis < 6; ++axis) rounded[axis] = std::lround(corner[axis] * 1000.0);
        result.insert(rounded);
    }
    return result;
}

ImportResult written(const ImportResult& imported, const AssemblyStructure& structure, const std::filesystem::path& file)
{
    AssemblyExportRequest request;
    request.destination = file;
    request.structure = structure;
    static_cast<void>(loupe::exporting::AssemblyExporter{}.write(imported, request));
    return loupe::import::StepImporter{}.read(file);
}

std::string text(const std::filesystem::path& file)
{
    std::ifstream input(file);
    std::stringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

} // namespace

TEST_CASE("names given in Loupe are written as part and instance names", "[export][structure][names]")
{
    ScopedDirectory directory("names");
    const auto imported = machine(directory.path() / "machine.step");
    AssemblyStructure structure;
    for (const auto& [path, id] : paths(imported)) {
        if (path.find("Screw:") == std::string::npos) continue;
        structure.definitionNames[id] = "DIN 912 M3\xC3\x97" "12";
        structure.instanceNames[id] = path.ends_with(":1") ? "Left screw" : "Right screw";
    }
    const auto result = written(imported, structure, directory.path() / "named.step");
    CHECK(pathSet(result) == std::set<std::string>{
        "Machine", "Machine/Base:1", "Machine/Carriage:1", "Machine/Carriage:1/Plate:1", "Machine/Carriage:1/Left screw",
        "Machine/Carriage:1/Right screw", "Machine/Carriage:2", "Machine/Carriage:2/Plate:1",
        "Machine/Carriage:2/Left screw", "Machine/Carriage:2/Right screw"});
    CHECK(result.definitionCount == 3);
    int renamed = 0;
    for (const auto& node : result.snapshot.nodes)
        if (node.kind == NodeKind::Definition && node.name == "DIN 912 M3\xC3\x97" "12") ++renamed;
    CHECK(renamed == 1);
    CHECK(placedParts(result) == placedParts(imported));
}

TEST_CASE("a part moved to another sub-assembly stays where it is", "[export][structure][tree]")
{
    ScopedDirectory directory("move");
    const auto imported = machine(directory.path() / "machine.step");
    const auto ids = paths(imported);
    auto structure = sourceTree(imported);
    // Out of the turned copy, up to the top; and the base into the first copy.
    move(structure, ids.at("Machine/Carriage:2/Screw:2"), ids.at("Machine"));
    move(structure, ids.at("Machine/Base:1"), ids.at("Machine/Carriage:1"));
    const auto result = written(imported, structure, directory.path() / "moved.step");
    CHECK(pathSet(result) == std::set<std::string>{
        "Machine", "Machine/Carriage:1", "Machine/Carriage:1/Plate:1", "Machine/Carriage:1/Screw:1", "Machine/Carriage:1/Screw:2",
        "Machine/Carriage:1/Base:1", "Machine/Carriage:2", "Machine/Carriage:2/Plate:1", "Machine/Carriage:2/Screw:1",
        "Machine/Screw:2"});
    CHECK(placedParts(result) == placedParts(imported));
    // The screw is still one part, wherever its copies went.
    CHECK(result.definitionCount == 3);

    // A single sub-assembly written on its own holds what it holds now.
    const auto edited = loupe::exporting::arranged(imported, structure, 1.0);
    const auto shape = loupe::exporting::detail::localShape(
        edited, loupe::exporting::detail::selectedNode(edited, ids.at("Machine/Carriage:1")));
    CHECK(shape.NbChildren() == 4);
    CHECK(loupe::exporting::detail::localShape(edited, loupe::exporting::detail::selectedNode(edited, ids.at("Machine/Carriage:2")))
              .NbChildren() == 2);
}

TEST_CASE("parts grouped in every copy of a sub-assembly keep it one definition", "[export][structure][tree]")
{
    ScopedDirectory directory("group");
    const auto imported = machine(directory.path() / "machine.step");
    const auto ids = paths(imported);
    auto structure = sourceTree(imported);
    for (const std::string copy : {"Machine/Carriage:1", "Machine/Carriage:2"}) {
        const auto group = "group-" + copy;
        structure.groups[group] = {"Hardware", ids.at(copy)};
        structure.children[ids.at(copy)].push_back(group);
        move(structure, ids.at(copy + "/Screw:1"), group);
        move(structure, ids.at(copy + "/Screw:2"), group);
    }
    const auto result = written(imported, structure, directory.path() / "grouped.step");
    CHECK(pathSet(result) == std::set<std::string>{
        "Machine", "Machine/Base:1", "Machine/Carriage:1", "Machine/Carriage:1/Plate:1", "Machine/Carriage:1/Hardware",
        "Machine/Carriage:1/Hardware/Screw:1", "Machine/Carriage:1/Hardware/Screw:2", "Machine/Carriage:2",
        "Machine/Carriage:2/Plate:1", "Machine/Carriage:2/Hardware", "Machine/Carriage:2/Hardware/Screw:1",
        "Machine/Carriage:2/Hardware/Screw:2"});
    CHECK(placedParts(result) == placedParts(imported));
    std::set<std::string> carriages;
    std::set<std::string> groups;
    for (const auto& node : result.snapshot.nodes) {
        if (node.definitionName == "Carriage") carriages.insert(node.assemblyDefinition.value());
        if (node.definitionName == "Hardware") groups.insert(node.assemblyDefinition.value());
    }
    CHECK(carriages.size() == 1);
    CHECK(groups.size() == 1);

    // Dissolved again, it is the file it was; an empty sub-assembly is not written.
    for (auto& [group, children] : std::map(structure.children.begin(), structure.children.end())) {
        if (!group.starts_with("group-")) continue;
        for (const auto& child : children) move(structure, child, ids.at(group.substr(6)));
    }
    const auto back = written(imported, structure, directory.path() / "dissolved.step");
    CHECK(pathSet(back) == pathSet(imported));
    CHECK(placedParts(back) == placedParts(imported));
}

TEST_CASE("a copy made unique changes alone", "[export][structure][tree]")
{
    ScopedDirectory directory("unique");
    const auto imported = machine(directory.path() / "machine.step");
    const auto ids = paths(imported);
    auto structure = sourceTree(imported);
    structure.definitionNames[ids.at("Machine/Carriage:2")] = "Carriage-2";
    structure.instanceNames[ids.at("Machine/Carriage:2")] = "Carriage-2";
    move(structure, ids.at("Machine/Carriage:2/Screw:1"), ids.at("Machine"));
    const auto result = written(imported, structure, directory.path() / "unique.step");
    CHECK(pathSet(result) == std::set<std::string>{
        "Machine", "Machine/Base:1", "Machine/Carriage:1", "Machine/Carriage:1/Plate:1", "Machine/Carriage:1/Screw:1",
        "Machine/Carriage:1/Screw:2", "Machine/Carriage-2", "Machine/Carriage-2/Plate:1", "Machine/Carriage-2/Screw:2",
        "Machine/Screw:1"});
    CHECK(placedParts(result) == placedParts(imported));
    CHECK(result.definitionCount == 3);
}

TEST_CASE("a tree that loses or repeats a part is refused", "[export][structure][tree]")
{
    ScopedDirectory directory("refused");
    const auto imported = machine(directory.path() / "machine.step");
    const auto ids = paths(imported);
    AssemblyExportRequest request;
    request.destination = directory.path() / "bad.step";
    request.structure = sourceTree(imported);
    std::erase(request.structure.children[ids.at("Machine")], ids.at("Machine/Base:1"));
    CHECK_THROWS(loupe::exporting::AssemblyExporter{}.write(imported, request));
    request.structure = sourceTree(imported);
    request.structure.children[ids.at("Machine")].push_back(ids.at("Machine/Carriage:1/Plate:1"));
    CHECK_THROWS(loupe::exporting::AssemblyExporter{}.write(imported, request));
    CHECK(!std::filesystem::exists(request.destination));
}

namespace {

// The corner of the turned carriage as the origin, its own +X as Z and +Z as X.
gp_Trsf cornerDatum()
{
    gp_Trsf datum;
    datum.SetTransformation(gp_Ax3(gp_Pnt(150, 10, 10), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)));
    return datum;
}

} // namespace

TEST_CASE("the geometry moves to a new datum as a whole", "[export][structure][datum]")
{
    ScopedDirectory directory("datum");
    const auto imported = machine(directory.path() / "machine.step");
    AssemblyStructure structure;
    structure.datumMode = AssemblyStructure::DatumMode::MoveGeometry;
    structure.toDatum = cornerDatum();
    // The picked corner is the origin, and the picked face's normal is +Z.
    CHECK(gp_Pnt(150, 10, 10).Transformed(structure.toDatum).Distance(gp_Pnt(0, 0, 0)) < 1e-9);
    CHECK(gp_Dir(0, 1, 0).Transformed(structure.toDatum).IsEqual(gp_Dir(0, 0, 1), 1e-9));

    const auto result = written(imported, structure, directory.path() / "datum.step");
    CHECK(pathSet(result) == pathSet(imported));
    CHECK(result.definitionCount == 3);
    // Carriage:2's plate had its corner there, 30 mm long along the new Z.
    const auto parts = placedParts(result);
    CHECK(parts.contains({0, -20000, 0, 5000, 0, 30000}));

    SECTION("a part written by itself lands in the same place")
    {
        const auto edited = loupe::exporting::arranged(imported, structure, 1.0);
        const auto id = paths(imported).at("Machine/Carriage:2/Plate:1");
        loupe::exporting::PlanRequest plan;
        plan.destination = directory.path().string();
        plan.selections = {{id, loupe::exporting::SelectionKind::Occurrence}};
        plan.hierarchyPaths = {{id, "Plate"}};
        plan.coordinates = loupe::exporting::Coordinates::Assembly;
        plan.stepOutputUnit = loupe::exporting::StepOutputUnit::Millimeter;
        const auto reviewed = loupe::exporting::buildPlan(plan);
        static_cast<void>(loupe::exporting::StepExporter{}.write(edited, reviewed.outputs().front()));
        const auto part = loupe::import::StepImporter{}.read(reviewed.outputs().front().finalPath());
        CHECK(placedParts(part) == std::multiset<std::array<long, 6>>{{0, -20000, 0, 5000, 0, 30000}});
        CHECK(part.snapshot.nodes.back().name == "Plate");
    }
    SECTION("a file that is one part moves too")
    {
        const auto file = directory.path() / "block.step";
        occ::handle<TDocStd_Document> document;
        XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", document);
        named(XCAFDoc_DocumentTool::ShapeTool(document->Main())->AddShape(BRepPrimAPI_MakeBox(gp_Pnt(150, 10, 10), 1.0, 2.0, 3.0).Shape(), false), "Block");
        STEPCAFControl_Writer writer;
        REQUIRE(writer.Perform(document, file.string().c_str()));
        const auto block = loupe::import::StepImporter{}.read(file);
        CHECK(placedParts(written(block, structure, directory.path() / "block-datum.step"))
              == std::multiset<std::array<long, 6>>{{0, 0, 0, 3000, 1000, 2000}});
    }
}

TEST_CASE("the datum can be written as a coordinate system instead", "[export][structure][datum]")
{
    ScopedDirectory directory("axes");
    const auto imported = machine(directory.path() / "machine.step");
    AssemblyExportRequest request;
    request.destination = directory.path() / "axes.step";
    request.structure.datumMode = AssemblyStructure::DatumMode::AxisPlacement;
    request.structure.toDatum = cornerDatum();
    request.structure.datumName = "Mounting corner";
    static_cast<void>(loupe::exporting::AssemblyExporter{}.write(imported, request));
    const auto file = text(request.destination);
    CHECK(file.find("AXIS2_PLACEMENT_3D('Mounting corner'") != std::string::npos);
    CHECK(file.find("CONSTRUCTIVE_GEOMETRY_REPRESENTATION('Mounting corner'") != std::string::npos);
    CHECK(file.find("CONSTRUCTIVE_GEOMETRY_REPRESENTATION_RELATIONSHIP(") != std::string::npos);
    CHECK(file.find("CARTESIAN_POINT('',(150.,10.,10.))") != std::string::npos);
    const auto result = loupe::import::StepImporter{}.read(request.destination);
    CHECK(pathSet(result) == pathSet(imported));
    CHECK(placedParts(result) == placedParts(imported));
}
