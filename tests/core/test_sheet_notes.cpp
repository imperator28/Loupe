#include "core/sheet/SheetNotes.h"
#include "core/sheet/SheetScene.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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
const NoteStyle kStyle{[](const std::string& text) { return 0.7 * static_cast<double>(text.size()); }, 2};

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
