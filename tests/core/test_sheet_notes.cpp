#include "core/sheet/SheetNotes.h"
#include "core/sheet/SheetScene.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace loupe::sheet;
using Catch::Approx;

namespace {

std::string contents(const char* name)
{
    std::ifstream in(std::filesystem::path(LOUPE_FIXTURES_DIR) / name, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}
std::shared_ptr<const Document> open(std::string bytes)
{
    auto read = readDxf(std::move(bytes));
    INFO(read.error);
    REQUIRE(read.ok);
    return std::make_shared<const Document>(std::move(read.document));
}
const NoteStyle kStyle{[](const std::string& text, const NoteFont&) { return 0.7 * static_cast<double>(text.size()); }, 2};

Note dimension(const Note::Measure measure, const Vec a, const Vec b, const Vec c, const std::uint32_t page = 0)
{
    Note note;
    note.kind = Note::Kind::Dimension;
    note.measure = measure;
    note.a = a;
    note.b = b;
    note.c = c;
    note.page = page;
    return note;
}

} // namespace

TEST_CASE("A drawing nothing was done to is written as it was, byte for byte")
{
    const auto bytes = contents("three-sheets.dxf");
    REQUIRE(bytes.size() > 1000);
    CHECK(writeDxf(*open(bytes), {}, {}, kStyle) == bytes);
}

TEST_CASE("What is taken out is gone and everything else is still the file's own bytes")
{
    const auto bytes = contents("three-sheets.dxf");
    const auto document = open(bytes);
    std::vector<char> removed(document->entities.size(), 0);
    removed[1] = 1;
    const auto& gone = document->entities[1];
    const auto written = writeDxf(*document, removed, {}, kStyle);
    CHECK(written == bytes.substr(0, gone.begin) + bytes.substr(gone.end));
    CHECK(open(written)->entities.size() == document->entities.size() - 1);
}

TEST_CASE("Dimensions, text and shapes added are in the file where CAD looks for them")
{
    const auto document = open(contents("three-sheets.dxf"));
    std::vector<Note> notes;
    notes.push_back(dimension(Note::Measure::Horizontal, {0, 0}, {200, 0}, {100, -20}));
    notes.push_back(dimension(Note::Measure::Diameter, {60, 60}, {85, 60}, {110, 100}));
    notes.push_back(dimension(Note::Measure::Aligned, {10, 10}, {40, 50}, {20, 60}, 2));
    Note text;
    text.outlined = false;
    text.kind = Note::Kind::Text;
    text.a = {20, 30};
    text.text = "Deburr \xE5\x8E\xBB\xE6\xAF\x9B\xE5\x88\xBA\nall {edges}";
    text.page = 1;
    notes.push_back(text);
    Note dashed;
    dashed.kind = Note::Kind::Rectangle;
    dashed.a = {5, 5};
    dashed.b = {50, 40};
    dashed.dashed = true;
    dashed.color = {Color::Kind::Rgb, 0xFF3B30};
    notes.push_back(dashed);
    Note arrow;
    arrow.kind = Note::Kind::Arrow;
    arrow.a = {85, 60};
    arrow.b = {120, 80};
    arrow.text = "Datum A";
    notes.push_back(arrow);

    const auto written = open(writeDxf(*document, {}, notes, kStyle));
    REQUIRE(written->pages.size() == document->pages.size());
    const auto added = [&](const std::size_t page) { return written->pages[page].entityCount - document->pages[page].entityCount; };
    CHECK(added(0) == 5); // two dimensions, a rectangle, an arrow and its words
    CHECK(added(1) == 1);
    CHECK(added(2) == 1);
    CHECK(std::any_of(written->layers.begin(), written->layers.end(), [](const Layer& l) { return l.name == kNotesLayer; }));
    REQUIRE(written->dimensions.size() == document->dimensions.size() + 3);
    std::vector<double> sizes;
    for (const auto& entity : written->entities)
        if (entity.dimension >= 0 && written->layers[entity.layer].name == kNotesLayer) sizes.push_back(written->dimensions[static_cast<std::size_t>(entity.dimension)].measured);
    REQUIRE(sizes.size() == 3);
    CHECK(sizes[0] == Approx(200));
    CHECK(sizes[1] == Approx(50));
    CHECK(sizes[2] == Approx(50));
    // Once more is the same again: the layer is not added twice.
    const auto again = open(writeDxf(*written, {}, {dashed}, kStyle));
    CHECK(std::count_if(again->layers.begin(), again->layers.end(), [](const Layer& l) { return l.name == kNotesLayer; }) == 1);
}

TEST_CASE("A dimension says the real size of what is drawn larger")
{
    auto note = dimension(Note::Measure::Radius, {0, 0}, {30, 40}, {80, 0});
    CHECK(dimensionText(note, 2) == "R50");
    note.scale = 4;
    CHECK(dimensionText(note, 2) == "R12.5");
    note.measure = Note::Measure::Diameter;
    CHECK(dimensionText(note, 2) == "\xC3\x98" "25");
    note.measure = Note::Measure::Vertical;
    CHECK(dimensionText(note, 2) == "10");
    note.scale = 3;
    CHECK(dimensionText(note, 2) == "13.33");
    note.b = {0, 2.9999 * 3};
    CHECK(dimensionText(note, 2) == "3");
}

TEST_CASE("A dimension too narrow for its number has it outside, clear of the arrows")
{
    const auto shape = shapeOf(dimension(Note::Measure::Horizontal, {0, 0}, {4, 0}, {2, 10}), kStyle);
    REQUIRE(shape.labels.size() == 1);
    CHECK(shape.labels.front().at.x > 4 + 2.5);
    // And one wide enough has it in the middle, above the line.
    const auto wide = shapeOf(dimension(Note::Measure::Horizontal, {0, 0}, {100, 0}, {48, 10}), kStyle);
    CHECK(wide.labels.front().at.x == Approx(50));
    CHECK(wide.labels.front().at.y > 10);
    // A vertical one reads from the right.
    const auto upright = shapeOf(dimension(Note::Measure::Vertical, {0, 0}, {0, 100}, {-10, 50}), kStyle);
    CHECK(upright.labels.front().along.y == Approx(1));
    CHECK(upright.labels.front().at.x < -10);
}

TEST_CASE("The scale a part is drawn at is read from its dimensions")
{
    // Its one dimension says 20000 for 200 drawn: at 1:100.
    const auto document = open(contents("three-sheets.dxf"));
    CHECK(document->pages.front().scale == Approx(0.01));
    CHECK(document->pages.front().scaleFromDimensions);
    // More that say twice what is drawn, and the one is the exception.
    auto note = dimension(Note::Measure::Horizontal, {0, 0}, {200, 0}, {100, -20});
    note.scale = 0.5;
    const std::vector<Note> three(3, note);
    const auto scaled = open(writeDxf(*document, {}, three, kStyle));
    const auto& page = scaled->pages.front();
    CHECK(page.scale == Approx(0.5));
    REQUIRE(page.otherScales.size() == 1);
    CHECK(page.otherScales.front() == Approx(0.01));
}

TEST_CASE("A rectangle's corners go from sharp to a squircle to round, and never past its sides")
{
    Note note;
    note.kind = Note::Kind::Rectangle;
    note.a = {0, 0};
    note.b = {100, 40};
    const auto frame = frameOf(note, kStyle);
    CHECK(roundedOutline(frame, cornerOf(note, frame)).size() == 5);
    note.corner = 10;
    const auto soft = roundedOutline(frame, cornerOf(note, frame));
    REQUIRE(soft.size() > 60);
    CHECK(length(soft.front() - soft.back()) == 0);
    for (const auto& p : soft) {
        CHECK(p.x >= -1e-9);
        CHECK(p.x <= 100 + 1e-9);
        CHECK(p.y >= -1e-9);
        CHECK(p.y <= 40 + 1e-9);
    }
    // It starts to bend further along the side than a circle of that radius would.
    const auto flat = [](const std::vector<Vec>& line) {
        double most = 0;
        for (const auto& p : line)
            if (p.y > 40 - 1e-9) most = std::max(most, p.x);
        return most;
    };
    CHECK(flat(soft) == Approx(84));
    // Every step turns the same way: no dent where curve and arc meet.
    for (std::size_t i = 2; i < soft.size(); ++i) CHECK(cross(soft[i - 1] - soft[i - 2], soft[i] - soft[i - 1]) <= 1e-9);
    note.corner = 1000;
    CHECK(cornerOf(note, frame) == Approx(20));
    for (const auto& p : roundedOutline(frame, 20)) CHECK(std::abs(std::hypot(std::max(std::abs(p.x - 50) - 30, 0.0), p.y - 20) - 20) < 1e-6);
    // Turned, it is as large and about the same middle.
    note.turn = 0.5;
    const auto turned = shapeOf(note, kStyle);
    CHECK((turned.box.minX + turned.box.maxX) / 2 == Approx(50));
}

TEST_CASE("Text with a background has room around it, lines that fit, and a colour that reads")
{
    Note note;
    note.kind = Note::Kind::Text;
    note.outlined = false;
    note.size = 10;
    note.text = "one two three";
    const auto bare = shapeOf(note, kStyle);
    CHECK(bare.backdrop.empty());
    note.filled = true;
    note.fill = {Color::Kind::Rgb, 0x007AFF};
    const auto shape = shapeOf(note, kStyle);
    REQUIRE(shape.labels.size() == 1);
    // The words stay where they were, 9 clear at the side and 7 above the capitals.
    CHECK(shape.labels[0].at.x == Approx(bare.labels[0].at.x));
    CHECK(shape.box.minX == Approx(-9));
    CHECK(shape.box.maxY == Approx(7));
    CHECK(shape.box.minY == Approx(-17));
    CHECK(inkOf(note).rgb == 0xFFFFFF);
    note.fill.rgb = 0xFFE58A;
    CHECK(inkOf(note).rgb == 0x1D1D1F);
    CHECK(distanceTo(shape, kStyle, {40, -5}) == 0);
    CHECK(distanceTo(shape, kStyle, {40, 27}) == Approx(20));
    // Seven units a character: two words to a line, and no space left at its end.
    note.wrap = 50;
    CHECK(linesOf(note, kStyle) == std::vector<std::string>{"one two", "three"});
    note.text = "\xE5\x8E\xBB\xE6\xAF\x9B\xE5\x88\xBA";
    CHECK(linesOf(note, kStyle).size() == 2);
    // Aligned to the other side it hangs from its point that way.
    note.align = Note::Align::Right;
    CHECK(frameOf(note, kStyle).at(1, 0).x == Approx(9));
}

TEST_CASE("A line with bends is one line, curved where it is asked to be")
{
    Note note;
    note.kind = Note::Kind::Line;
    PathNode corner;
    std::vector<PathNode> nodes(3, corner);
    nodes[1].at = {50, 0};
    nodes[2].at = {50, 50};
    auto bent = withNodes(note, nodes);
    CHECK(shapeOf(bent, kStyle).strokes.front().size() == 3);
    nodes[1].automatic = true;
    auto curved = withNodes(note, nodes);
    REQUIRE(curved.path.size() == 3);
    CHECK(curved.path[1].out.x == Approx(curved.path[1].out.y));
    CHECK(shapeOf(curved, kStyle).strokes.front().size() == 65);
    // A point more leaves it where it is.
    const auto more = withNodes(note, withNodeAt(curved.path, 0, 0.5));
    REQUIRE(more.path.size() == 4);
    const auto line = flattened(curved.path);
    for (const auto& p : flattened(more.path)) {
        auto off = 1e9;
        for (std::size_t i = 1; i < line.size(); ++i) {
            const auto d = line[i] - line[i - 1];
            off = std::min(off, length(p - line[i - 1] - d * std::clamp(dot(p - line[i - 1], d) / dot(d, d), 0.0, 1.0)));
        }
        CHECK(off < 0.05); // as near as straight pieces come
    }
    // An arrow's head lies along its curve, and two points in line are just a line.
    curved.kind = Note::Kind::Arrow;
    CHECK(shapeOf(curved, kStyle).fills.size() == 1);
    CHECK(withNodes(note, {nodes[0], nodes[2]}).path.empty());

    // In the file: a polyline, a spline, a fill and a font of its own.
    Note box;
    box.kind = Note::Kind::Text;
    box.text = "Check";
    box.filled = true;
    box.fillOpacity = 0.5;
    box.font.family = "Georgia";
    box.font.bold = true;
    curved.kind = Note::Kind::Line;
    for (const auto* name : {"three-sheets.dxf"}) {
        const auto document = open(contents(name));
        const auto written = writeDxf(*document, {}, {bent, curved, box}, kStyle);
        const auto read = open(written);
        CHECK(read->entities.size() == document->entities.size() + 5);
        for (const auto* type : {"POLYLINE", "SPLINE", "HATCH", "TEXT"}) {
            INFO(type);
            CHECK(std::any_of(read->entities.begin(), read->entities.end(), [&](const Entity& e) { return e.type == type && read->layers[e.layer].name == kNotesLayer; }));
        }
        CHECK(written.find("georgiab.ttf") != std::string::npos);
    }
}

TEST_CASE("Each end of a line has the mark it was given", "[sheet][notes]")
{
    using End = Note::End;
    Note note;
    note.a = {0, 0};
    note.b = {100, 0};
    CHECK(shapeOf(note, kStyle).fills.empty());
    CHECK(endsOf(note) == std::pair{End::None, End::None});
    note.start = End::Arrow;
    note.finish = End::Ring;
    auto shape = shapeOf(note, kStyle);
    CHECK(shape.fills.size() == 1);
    REQUIRE(shape.marks.size() == 1);
    // The ring is empty: the line ends at its edge.
    CHECK(shape.strokes.front().back().x < 99.5);
    CHECK(shape.strokes.front().front().x > 1);
    note.finish = End::Diamond;
    shape = shapeOf(note, kStyle);
    CHECK(shape.fills.size() == 2);
    // On a line too short for both, each has half of it.
    note.b = {2, 0};
    for (const auto& p : shapeOf(note, kStyle).fills.front()) CHECK(p.x < 1.001);

    // An arrow without its tip, curved, with a ring; and the words keep clear of a dot.
    Note arrow;
    arrow.kind = Note::Kind::Arrow;
    arrow.b = {50, 0};
    arrow.text = "Weld";
    CHECK(endsOf(arrow) == std::pair{End::Arrow, End::None});
    const auto before = wordsOf(arrow, kStyle).at(-1, 0).x;
    arrow.finish = End::Dot;
    CHECK(wordsOf(arrow, kStyle).at(-1, 0).x > before + 0.5);
    arrow.start = End::Ring;
    arrow = withNodes(arrow, {{{0, 0}, {}, {10, 20}, false}, {{50, 0}, {-10, 20}, {}, false}});
    const auto nodes = drawnNodesOf(arrow);
    REQUIRE(nodes.size() == 2);
    CHECK(std::abs(std::hypot(nodes.front().at.x, nodes.front().at.y) - arrow.size * kNoteArrow * 0.27) < 1e-6);
}

namespace {
std::uint32_t layerNamed(const Document& document, const std::string& name)
{
    for (std::uint32_t i = 0; i < document.layers.size(); ++i)
        if (document.layers[i].name == name) return i;
    return ~0u;
}
LayerEdits asRead(const Document& document)
{
    LayerEdits edits;
    for (const auto& layer : document.layers) edits.layers.push_back({{}, layer.color, layer.linetype, false});
    return edits;
}
} // namespace

TEST_CASE("Layers are renamed, recoloured, removed and added, and nothing else changes", "[sheet][layers]")
{
    const auto bytes = contents("three-sheets.dxf");
    const auto document = open(bytes);
    const auto part = layerNamed(*document, "PART");
    const auto hidden = layerNamed(*document, "HIDDEN_IN_VIEW");
    REQUIRE(part < document->layers.size());
    REQUIRE(hidden < document->layers.size());
    auto edits = asRead(*document);
    CHECK(writeDxf(*document, {}, {}, kStyle, edits) == bytes);

    const auto on = [](const Document& d, const std::uint32_t layer) {
        return std::count_if(d.entities.begin(), d.entities.end(), [&](const Entity& e) { return e.layer == layer; });
    };
    edits.layers[part].name = "Housing \xE5\xA4\x96\xE5\xA3\xB3";
    edits.layers[part].color = {Color::Kind::Rgb, 0x123456};
    edits.layers[part].linetype = static_cast<std::int32_t>(std::find_if(document->linetypes.begin(), document->linetypes.end(), [](const Linetype& l) { return l.name == "HIDDEN"; }) - document->linetypes.begin());
    edits.layers[hidden].removed = true;
    edits.layers.push_back({"Inspection", {Color::Kind::Rgb, 0xFF0000}, 0, false});
    const auto added = static_cast<std::uint32_t>(edits.layers.size() - 1);
    std::uint32_t movedEntity = 0;
    while (document->entities[movedEntity].layer != part) ++movedEntity;
    edits.moved[movedEntity] = added;
    Note note;
    note.b = {10, 0};
    note.layer = static_cast<std::int32_t>(added);
    const auto gone = removedWith(*document, edits, {});
    CHECK(std::count(gone.begin(), gone.end(), 1) == on(*document, hidden));

    const auto after = open(writeDxf(*document, gone, {note}, kStyle, edits));
    const auto housing = layerNamed(*after, edits.layers[part].name);
    const auto inspection = layerNamed(*after, "Inspection");
    REQUIRE(housing < after->layers.size());
    REQUIRE(inspection < after->layers.size());
    CHECK(layerNamed(*after, "PART") == ~0u);
    CHECK(layerNamed(*after, "HIDDEN_IN_VIEW") == ~0u);
    CHECK(layerNamed(*after, std::string(kNotesLayer)) == ~0u);
    CHECK(after->layers[housing].color == Color{Color::Kind::Rgb, 0x123456});
    CHECK(after->linetypes[static_cast<std::size_t>(after->layers[housing].linetype)].name == "HIDDEN");
    CHECK(after->layers[inspection].color == Color{Color::Kind::Rgb, 0xFF0000});
    CHECK(on(*after, housing) == on(*document, part) - 1);
    CHECK(on(*after, inspection) == 2);
    CHECK(after->entities.size() == document->entities.size() - static_cast<std::size_t>(on(*document, hidden)) + 1);
    // No view still hides a layer that is not there.
    for (const auto& view : after->viewports) CHECK(view.hiddenLayerHandles.size() == view.hiddenLayers.size());

    // On the screen the same things in the same order, so what is measured stays measured.
    const auto was = buildScene(document, 0);
    const auto now = buildScene(document, 0, edits);
    REQUIRE(was.items.size() == now.items.size());
    CHECK(was.prims.size() == now.prims.size());
    CHECK(std::any_of(now.items.begin(), now.items.end(), [&](const Item& item) { return item.layer == added; }));
    CHECK(std::any_of(now.items.begin(), now.items.end(), [&](const Item& item) { return item.layer == part && item.color == Color{Color::Kind::Rgb, 0x123456}; }));
}

TEST_CASE("A shape is set to a size from where it was begun, and has edges to measure", "[sheet][notes]")
{
    const auto document = open(contents("three-sheets.dxf"));
    const auto page = buildScene(document, 0);
    Note box;
    box.id = 7;
    box.kind = Note::Kind::Rectangle;
    box.a = {100, 50};
    box.b = {60, 90};
    box.turn = 0.5;
    const auto corner = [](const Note& n) { return frameOf(n, kStyle).at(n.a.x < n.b.x ? -1 : 1, n.a.y < n.b.y ? -1 : 1); };
    const auto sized = withSize(box, {120, 0, 0, 0}, 2);
    CHECK(sizeOf(sized, 2).width == Catch::Approx(120));
    CHECK(sizeOf(sized, 2).height == Catch::Approx(20));
    CHECK(corner(sized).x == Catch::Approx(corner(box).x));
    CHECK(corner(sized).y == Catch::Approx(corner(box).y));
    CHECK(sized.b.x < sized.a.x);

    const auto lengths = [&](const Note& note) {
        auto scene = page;
        const auto ids = addNotes(scene, {note}, page, kStyle);
        REQUIRE(ids == std::vector<std::uint32_t>{7});
        REQUIRE(scene.items.size() == page.items.size() + 1);
        std::vector<double> lines;
        double all = 0;
        for (auto p = scene.items.back().first; p < scene.prims.size(); ++p) {
            all += primLength(scene, scene.prims[p]);
            if (scene.prims[p].kind == Prim::Kind::Line) lines.push_back(primLength(scene, scene.prims[p]));
        }
        return std::pair{lines, all};
    };
    const auto [sharp, around] = lengths(sized);
    REQUIRE(sharp.size() == 4);
    CHECK(around == Catch::Approx(2 * (240 + 40)));
    // Rounded, its sides are still straight, and what is between them is round.
    auto rounded = sized;
    rounded.corner = 5;
    const auto [sides, outline] = lengths(rounded);
    REQUIRE(sides.size() == 4);
    CHECK(outline < around);
    CHECK(outline > around - 4 * 5);
    Note text;
    text.kind = Note::Kind::Text;
    text.text = "words";
    auto scene = page;
    CHECK(addNotes(scene, {text}, page, kStyle).empty());
}
