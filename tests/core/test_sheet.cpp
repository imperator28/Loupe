#include "core/sheet/SheetScene.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <numbers>
#include <sstream>

using namespace loupe::sheet;
using Catch::Approx;

namespace {

using Pairs = std::vector<std::pair<int, std::string>>;

std::string text(const Pairs& pairs)
{
    std::ostringstream out;
    for (const auto& [code, value] : pairs) out << code << '\n' << value << '\n';
    return out.str();
}
std::string number(const double value)
{
    std::ostringstream out;
    out.precision(15);
    out << value;
    return out.str();
}
std::string line(const double x1, const double y1, const double x2, const double y2, const std::string& layer = "0")
{
    return text({{0, "LINE"}, {8, layer}, {10, number(x1)}, {20, number(y1)}, {11, number(x2)}, {21, number(y2)}});
}
std::string circle(const double x, const double y, const double r, const std::string& layer = "0")
{
    return text({{0, "CIRCLE"}, {8, layer}, {10, number(x)}, {20, number(y)}, {40, number(r)}});
}
std::string rectangle(const double x, const double y, const double w, const double h)
{
    return text({{0, "LWPOLYLINE"}, {8, "0"}, {90, "4"}, {70, "1"}, {10, number(x)}, {20, number(y)}, {10, number(x + w)}, {20, number(y)},
                 {10, number(x + w)}, {20, number(y + h)}, {10, number(x)}, {20, number(y + h)}});
}
// A whole file: a CUT layer, a hidden NOTES layer, and a block of one unit circle and a line.
std::string file(const std::string& entities, const std::string& units = "4")
{
    return text({{0, "SECTION"}, {2, "HEADER"}, {9, "$ACADVER"}, {1, "AC1015"}, {9, "$INSUNITS"}, {70, units}, {0, "ENDSEC"},
                 {0, "SECTION"}, {2, "TABLES"}, {0, "TABLE"}, {2, "LAYER"}, {70, "3"},
                 {0, "LAYER"}, {2, "0"}, {70, "0"}, {62, "7"}, {6, "CONTINUOUS"},
                 {0, "LAYER"}, {2, "CUT"}, {70, "0"}, {62, "1"}, {6, "CONTINUOUS"},
                 {0, "LAYER"}, {2, "NOTES"}, {70, "0"}, {62, "-3"}, {6, "CONTINUOUS"}, {0, "ENDTAB"}, {0, "ENDSEC"},
                 {0, "SECTION"}, {2, "BLOCKS"}, {0, "BLOCK"}, {8, "0"}, {2, "HOLE"}, {70, "0"}, {10, "0"}, {20, "0"}})
        + circle(0, 0, 1) + line(0, 0, 1, 0)
        + text({{0, "ENDBLK"}, {8, "0"}, {0, "ENDSEC"}, {0, "SECTION"}, {2, "ENTITIES"}}) + entities + text({{0, "ENDSEC"}, {0, "EOF"}});
}
Scene sceneOf(const std::string& entities)
{
    auto read = readDxf(file(entities));
    INFO(read.error);
    REQUIRE(read.ok);
    return buildScene(std::make_shared<const Document>(std::move(read.document)));
}
Shown everything(const Scene& scene) { return {std::vector<char>(scene.document->layers.size(), 1), {}, {}}; }
Target targetAt(const Scene& scene, const Vec at)
{
    const auto hit = pick(scene, everything(scene), at, 0.5);
    REQUIRE(hit);
    return targetOf(scene, *hit);
}

} // namespace

TEST_CASE("A drawing's units, layers and entities are read")
{
    const auto read = readDxf(file(line(0, 0, 30, 40, "CUT") + circle(5, 6, 7) + text({{0, "WIPEOUT"}, {8, "0"}})));
    REQUIRE(read.ok);
    const auto& document = read.document;
    CHECK(document.insUnits == 4);
    CHECK(millimetresPerUnit(document.insUnits) == Approx(1));
    CHECK(millimetresPerUnit(1) == Approx(25.4));
    CHECK(millimetresPerUnit(0) == 0);
    REQUIRE(document.layers.size() >= 3);
    for (const auto& layer : document.layers) CHECK(layer.off == (layer.name == "NOTES"));
    // What cannot be shown is counted, never dropped in silence.
    REQUIRE(document.notShown.contains("WIPEOUT"));
    CHECK(document.notShown.at("WIPEOUT") == 1);
    // It stays in the list with nothing to draw, so that an export can copy it.
    REQUIRE(document.entities.size() == 3);
    CHECK(document.entities[2].primCount == 0);
    // Each entity knows its own bytes, for an export that leaves it out.
    const auto& first = document.entities.front();
    CHECK(document.bytes.substr(first.begin, first.end - first.begin) == line(0, 0, 30, 40, "CUT"));
}

TEST_CASE("Windows line ends and a file cut short still open")
{
    auto bytes = file(line(0, 0, 30, 40) + circle(5, 6, 7));
    std::string windows;
    for (const char c : bytes) windows += c == '\n' ? std::string("\r\n") : std::string(1, c);
    const auto read = readDxf(windows);
    REQUIRE(read.ok);
    CHECK(read.document.entities.size() == 2);
    CHECK_FALSE(read.document.truncated);

    const auto cut = readDxf(bytes.substr(0, bytes.find("ENDSEC\n0\nEOF")));
    REQUIRE(cut.ok);
    CHECK(cut.document.truncated);
    CHECK(cut.document.entities.size() >= 1);
}

TEST_CASE("A file that is no drawing says so, at every length of a real one")
{
    for (const auto* bytes : {"", "hello", "0\nSECTION", "ISO-10303-21;\nHEADER;\n", "%PDF-1.7\n"}) {
        const auto read = readDxf(bytes);
        CHECK_FALSE(read.ok);
        CHECK_FALSE(read.error.empty());
    }
    const auto whole = file(rectangle(0, 0, 4, 3) + circle(5, 6, 7) + text({{0, "INSERT"}, {8, "0"}, {2, "HOLE"}, {10, "1"}, {20, "1"}}));
    for (std::size_t length = 0; length < whole.size(); ++length) {
        auto read = readDxf(whole.substr(0, length));
        if (read.ok) static_cast<void>(buildScene(std::make_shared<const Document>(std::move(read.document))));
    }
    // And with each byte damaged in turn.
    for (std::size_t at = 0; at < whole.size(); ++at) {
        auto damaged = whole;
        damaged[at] = static_cast<char>(damaged[at] ^ 0x15);
        auto read = readDxf(damaged);
        if (read.ok) static_cast<void>(buildScene(std::make_shared<const Document>(std::move(read.document))));
    }
}

TEST_CASE("A block is drawn where it is placed, stretched and turned")
{
    const auto scene = sceneOf(text({{0, "INSERT"}, {8, "CUT"}, {2, "HOLE"}, {10, "100"}, {20, "50"}, {41, "2"}, {42, "3"}, {50, "90"}}));
    REQUIRE(scene.items.size() == 2);
    // Two wide and three high, then on its side.
    CHECK(scene.box.minX == Approx(97));
    CHECK(scene.box.maxX == Approx(103));
    CHECK(scene.box.minY == Approx(48));
    CHECK(scene.box.maxY == Approx(52));
    // Its parts are on layer 0, so they take the layer and colour of the block.
    CHECK(scene.document->layers[scene.items[0].layer].name == "CUT");
    CHECK(scene.items[0].color.kind == Color::Kind::Rgb);
    CHECK(scene.items[0].color.rgb == indexedColor(1));
    // One click takes the whole block.
    CHECK(scene.items[0].entity == scene.items[1].entity);
}

TEST_CASE("A block inside itself is left out instead of drawn for ever")
{
    auto bytes = file(text({{0, "INSERT"}, {8, "0"}, {2, "HOLE"}, {10, "0"}, {20, "0"}}));
    const auto at = bytes.find("0\nENDBLK");
    bytes.insert(at, text({{0, "INSERT"}, {8, "0"}, {2, "HOLE"}, {10, "1"}, {20, "0"}}));
    auto read = readDxf(bytes);
    REQUIRE(read.ok);
    const auto scene = buildScene(std::make_shared<const Document>(std::move(read.document)));
    CHECK(scene.simplified);
    CHECK(scene.items.size() >= 2);
    CHECK(scene.items.size() < 10'000);
}

TEST_CASE("One click measures a length or a diameter")
{
    const auto scene = sceneOf(line(0, 0, 30, 40) + circle(100, 0, 12.5)
                               + text({{0, "ARC"}, {8, "0"}, {10, "200"}, {20, "0"}, {40, "10"}, {50, "350"}, {51, "80"}}));
    CHECK(measure(scene, targetAt(scene, {15, 20})).main.value == Approx(50));
    const auto hole = targetAt(scene, {112.5, 0});
    CHECK(hole.kind == Target::Kind::Circle);
    CHECK(hole.radius == Approx(12.5));
    const auto measured = measure(scene, hole);
    CHECK(measured.main.label == "Diameter");
    CHECK(measured.main.value == Approx(25));
    // An arc past the zero angle is the quarter turn it is, not the three quarters left.
    const auto& arc = scene.prims[scene.items[2].first];
    CHECK(primLength(scene, arc) == Approx(10 * std::numbers::pi / 2));
}

TEST_CASE("Two clicks measure a distance or an angle")
{
    const auto scene = sceneOf(line(0, 0, 100, 0) + line(0, 25, 100, 25) + line(200, 0, 300, 100) + circle(50, 100, 5) + circle(80, 140, 5));
    const auto bottom = targetAt(scene, {50, 0});
    CHECK(measure(bottom, targetAt(scene, {50, 25})).main.value == Approx(25));
    const auto angle = measure(bottom, targetAt(scene, {250, 50}));
    CHECK(angle.main.quantity == Quantity::Angle);
    // The corner is at 200, and the click was left of it: the wide side, with the other beside it.
    CHECK(angle.main.value == Approx(std::numbers::pi * 3 / 4));
    CHECK(angle.details.at(0).value == Approx(std::numbers::pi / 4));
    CHECK(angle.corner.x == Approx(200));
    // Holes are measured between centres.
    CHECK(measure(targetAt(scene, {55, 100}), targetAt(scene, {85, 140})).main.value == Approx(50));
    CHECK(measure(targetOf(Vec{0, 0}), targetOf(Vec{3, 4})).main.value == Approx(5));
}

TEST_CASE("Inside a closed shape: its area and perimeter, less its holes")
{
    const auto scene = sceneOf(rectangle(0, 0, 100, 60) + circle(50, 30, 10));
    const auto shown = everything(scene);
    const auto plate = regionAt(scene, shown, {5, 5});
    REQUIRE(plate.closed);
    CHECK(plate.holes == 1);
    CHECK(plate.area == Approx(6000 - 100 * std::numbers::pi).epsilon(1e-6));
    CHECK(plate.perimeter == Approx(320 + 20 * std::numbers::pi).epsilon(1e-6));
    const auto hole = regionAt(scene, shown, {50, 30});
    REQUIRE(hole.closed);
    CHECK(hole.area == Approx(100 * std::numbers::pi).epsilon(1e-6));
    CHECK_FALSE(regionAt(scene, shown, {500, 500}).closed);
}

TEST_CASE("Separate lines that meet, or cross, close a shape; a gap is pointed at")
{
    const auto crossing = sceneOf(line(-5, 0, 45, 0) + line(40, -5, 40, 35) + line(45, 30, -5, 30) + line(0, 35, 0, -5));
    const auto region = regionAt(crossing, everything(crossing), {20, 15});
    REQUIRE(region.closed);
    CHECK(region.area == Approx(1200));
    CHECK(region.perimeter == Approx(140));

    const auto open = sceneOf(line(0, 0, 40, 0) + line(40, 0, 40, 30) + line(40, 30, 0, 30) + line(0, 30, 0, 0.5));
    const auto gap = regionAt(open, everything(open), {20, 15});
    CHECK_FALSE(gap.closed);
    REQUIRE(gap.gaps.size() == 1);
    CHECK(length(gap.gaps[0].first - gap.gaps[0].second) == Approx(0.5));
}

TEST_CASE("Snapping finds ends, middles, centres and crossings")
{
    const auto scene = sceneOf(line(0, 0, 100, 0) + line(30, -20, 30, 20) + circle(200, 0, 10));
    const auto shown = everything(scene);
    const auto at = [&](const Vec point) { return snap(scene, shown, point, 2, true); };
    CHECK(at({0.5, 0.5}).kind == SnapKind::End);
    CHECK(length(at({0.5, 0.5}).at) < 1e-9);
    CHECK(at({50.5, 0.5}).kind == SnapKind::Middle);
    CHECK(at({200.5, 0.5}).kind == SnapKind::Centre);
    CHECK(at({29.5, 0}).at.x == Approx(30));
    const auto on = at({70, 1});
    CHECK(on.kind == SnapKind::On);
    CHECK(on.at.y == Approx(0).margin(1e-9));
    CHECK(at({70, 30}).kind == SnapKind::None);
}

TEST_CASE("A click on a circle takes it, not a hatch line that ends on it")
{
    const auto scene = sceneOf(circle(0, 0, 10) + line(10, 0, 30, 20) + line(6, 8, 6, 30));
    Shown shown;
    shown.layers.assign(scene.document->layers.size(), 1);
    const auto hit = pick(scene, shown, {10.05, 0.1}, 1);
    REQUIRE(hit);
    CHECK(targetOf(scene, *hit).kind == Target::Kind::Circle);
    // Well along the line it is the line.
    const auto other = pick(scene, shown, {20, 10.1}, 1);
    REQUIRE(other);
    CHECK(targetOf(scene, *other).kind == Target::Kind::Line);
}

TEST_CASE("What is hidden or taken out is neither drawn, picked nor measured")
{
    const auto scene = sceneOf(line(0, 0, 100, 0, "CUT") + line(0, 50, 100, 50));
    auto shown = everything(scene);
    for (std::size_t layer = 0; layer < shown.layers.size(); ++layer) shown.layers[layer] = scene.document->layers[layer].name != "CUT";
    CHECK_FALSE(pick(scene, shown, {50, 0}, 1));
    REQUIRE(pick(scene, shown, {50, 50}, 1));
    shown.removed = {0, 1};
    CHECK_FALSE(pick(scene, shown, {50, 50}, 1));
    MeshOptions options;
    options.region = scene.box.grown(10);
    options.color = [](const Color&) { return 0xFF000000U; };
    CHECK(buildMesh(scene, shown, options).triangles.empty());
    CHECK(buildMesh(scene, everything(scene), options).triangles.size() == 12);
    // A drag from corner to corner: only what is wholly inside, or whatever it touches.
    Box half;
    half.add(Vec{-1, -1});
    half.add(Vec{50, 60});
    CHECK(pickBox(scene, everything(scene), half, false).empty());
    CHECK(pickBox(scene, everything(scene), half, true).size() == 2);
}

TEST_CASE("A spline known only by its points is the curve CAD programs draw through them")
{
    const auto scene = sceneOf(text({{0, "SPLINE"}, {8, "0"}, {70, "0"}, {71, "3"}, {74, "4"}, {11, "0"}, {21, "150"}, {11, "5"}, {21, "160"},
                                     {11, "12"}, {21, "140"}, {11, "25"}, {21, "155"}}));
    REQUIRE(scene.prims.size() == 1);
    // Worked out separately, with ezdxf's fit_points_to_cad_cv.
    CHECK(primLength(scene, scene.prims[0]) == Approx(54.3927).epsilon(1e-5));
    for (const Vec through : {Vec{5, 160}, Vec{12, 140}}) CHECK(length(nearestOn(scene, scene.prims[0], through) - through) < 1e-3);
}

TEST_CASE("A filled shape leaves its holes empty")
{
    std::vector<Vec> triangles;
    triangulate({{{0, 0}, {10, 0}, {10, 10}, {0, 10}}, {{2, 2}, {2, 6}, {6, 6}, {6, 2}}}, triangles);
    double area = 0;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) area += std::abs(cross(triangles[i + 1] - triangles[i], triangles[i + 2] - triangles[i])) / 2;
    CHECK(area == Approx(84));
}

TEST_CASE("Dashes keep their length along a line")
{
    std::vector<Vec> pieces;
    double phase = 0;
    dash({{0, 0}, {10, 0}}, {3, -1}, 1, phase, pieces);
    double drawn = 0;
    for (std::size_t i = 0; i + 1 < pieces.size(); i += 2) drawn += length(pieces[i + 1] - pieces[i]);
    CHECK(drawn == Approx(8)); // 3 + 3 + 2
}

namespace {

// A 100 x 60 plate with a hole in the model, and two sheets. The first was left open: a border
// and the plate at 1:2 in a window that cuts off its right end; the second has only a note line.
std::string pagedFile()
{
    const auto layout = [](const std::string& name, const std::string& order, const std::string& record) {
        return text({{0, "LAYOUT"}, {5, "F" + order}, {100, "AcDbPlotSettings"}, {1, ""}, {44, "420"}, {45, "297"}, {100, "AcDbLayout"}, {1, name}, {71, order}, {330, record}});
    };
    const auto onSheet = [](std::string entity) { return entity.insert(entity.find("\n8\n") + 1, "67\n1\n"); };
    return text({{0, "SECTION"}, {2, "HEADER"}, {9, "$ACADVER"}, {1, "AC1015"}, {9, "$INSUNITS"}, {70, "4"}, {9, "$TILEMODE"}, {70, "0"}, {0, "ENDSEC"},
                 {0, "SECTION"}, {2, "TABLES"}, {0, "TABLE"}, {2, "BLOCK_RECORD"}, {70, "3"}, {0, "BLOCK_RECORD"}, {5, "A0"}, {2, "*Model_Space"},
                 {0, "BLOCK_RECORD"}, {5, "A1"}, {2, "*Paper_Space"}, {0, "BLOCK_RECORD"}, {5, "A2"}, {2, "*Paper_Space0"}, {0, "ENDTAB"}, {0, "ENDSEC"},
                 {0, "SECTION"}, {2, "BLOCKS"}, {0, "BLOCK"}, {2, "*Paper_Space"}, {0, "ENDBLK"}, {0, "BLOCK"}, {2, "*Paper_Space0"}})
        + onSheet(line(0, 0, 10, 0))
        + text({{0, "ENDBLK"}, {0, "ENDSEC"}, {0, "SECTION"}, {2, "ENTITIES"}}) + rectangle(1000, 500, 100, 60) + circle(1050, 530, 10)
        + onSheet(rectangle(0, 0, 420, 297))
        + text({{0, "VIEWPORT"}, {67, "1"}, {8, "0"}, {10, "210"}, {20, "148"}, {40, "420"}, {41, "297"}, {68, "1"}, {69, "1"}, {12, "0"}, {22, "0"}, {45, "297"}})
        + text({{0, "VIEWPORT"}, {67, "1"}, {8, "0"}, {10, "100"}, {20, "100"}, {40, "40"}, {41, "40"}, {68, "2"}, {69, "2"}, {12, "1030"}, {22, "530"},
                {16, "0"}, {26, "0"}, {36, "1"}, {45, "80"}})
        + text({{0, "ENDSEC"}, {0, "SECTION"}, {2, "OBJECTS"}}) + layout("Notes", "2", "A2") + layout("Assembly", "1", "A1") + layout("Empty", "3", "A9")
        + text({{0, "ENDSEC"}, {0, "EOF"}});
}

} // namespace

TEST_CASE("A file's sheets are its pages, and empty ones are left out")
{
    auto read = readDxf(pagedFile());
    REQUIRE(read.ok);
    const auto& pages = read.document.pages;
    REQUIRE(pages.size() == 3);
    CHECK(pages[0].model);
    CHECK(pages[1].name == "Assembly");
    CHECK(pages[1].paperWidth == Approx(420));
    CHECK(pages[2].name == "Notes");
    CHECK(read.document.openPage == 1);
    const auto document = std::make_shared<const Document>(std::move(read.document));
    CHECK(buildScene(document, 0).items.size() == 2);
    CHECK(buildScene(document, 2).items.size() == 1);
    CHECK(buildScene(document, 2).box.width() == Approx(10));
    CHECK(buildScene(document, 9).items.empty());
}

TEST_CASE("The model on a sheet is cut off at its window, and measures its real size")
{
    auto read = readDxf(pagedFile());
    REQUIRE(read.ok);
    const auto scene = buildScene(std::make_shared<const Document>(std::move(read.document)));
    const auto shown = everything(scene);
    // The plate's left edge, 60 long, is 15 left of the window's middle... and its right end is outside it.
    const auto left = targetAt(scene, {85, 100});
    CHECK(measure(scene, left).main.value == Approx(60));
    CHECK_FALSE(pick(scene, shown, {135, 100}, 1));
    const auto hole = targetAt(scene, {115, 100});
    CHECK(measure(scene, hole).main.value == Approx(20));
    CHECK(measure(left, hole).main.value == Approx(50));
    const auto inside = regionAt(scene, shown, {110, 100});
    REQUIRE(inside.closed);
    CHECK(inside.area == Approx(100 * std::numbers::pi).epsilon(1e-6));
    // Between a view and the border there is only the distance on the sheet.
    const auto border = targetAt(scene, {0, 100});
    CHECK(measure(border, left).onSheet);
    CHECK(measure(border, left).main.value == Approx(85));
    // Nothing of the model is drawn outside its window.
    MeshOptions options;
    options.region = scene.box.grown(10);
    options.color = [](const Color&) { return 0xFF000000U; };
    const auto mesh = buildMesh(scene, shown, options);
    for (const auto& corner : mesh.corners) {
        const Vec at{static_cast<double>(corner.x) + mesh.origin.x, static_cast<double>(corner.y) + mesh.origin.y};
        const auto onBorder = at.x < 1 || at.x > 419 || at.y < 1 || at.y > 296;
        CHECK((onBorder || (at.x > 79.9 && at.x < 120.1 && at.y > 79.9 && at.y < 120.1)));
    }
}
