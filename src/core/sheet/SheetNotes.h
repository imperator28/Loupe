#pragma once

#include "core/sheet/SheetDocument.h"

#include <functional>
#include <string>
#include <vector>

// What is added to an opened drawing: dimensions, text, arrows and plain shapes. Each is kept as
// the few points it was drawn with; the lines, arrowheads and words come from those, the same
// for the screen, a PDF, a picture and a DXF file.
namespace loupe::sheet {

struct Note final {
    enum class Kind : std::uint8_t { Line, Rectangle, Circle, Arrow, Text, Dimension };
    enum class Measure : std::uint8_t { Aligned, Horizontal, Vertical, Radius, Diameter };
    std::uint32_t id{};
    std::uint32_t page{};
    Kind kind{Kind::Line};
    Measure measure{Measure::Aligned};
    // A line's ends, opposite corners, a centre and a point on the rim, an arrow's tip and tail,
    // the top left of a text; of a dimension the two points (or centre and rim) measured.
    Vec a;
    Vec b;
    Vec c;           // where a dimension's line and number are
    double scale{1}; // a dimension's: how many times its size what it measures is drawn
    std::string text; // UTF-8, lines apart by \n
    Color color{Color::Kind::Foreground, 0};
    double weight{0.35}; // millimetres on paper
    bool dashed{false};
    double size{2.5};    // height of its capitals
    bool operator==(const Note& other) const;
};

// One line of words, from the middle or the left end of its baseline.
struct NoteLabel final {
    std::string text;
    Vec at;
    Vec along{1, 0};
    double height{};
    bool centred{false};
};
struct NoteShape final {
    std::vector<std::vector<Vec>> strokes;
    std::vector<std::vector<Vec>> fills; // arrowheads
    std::vector<NoteLabel> labels;
    Box box;
};
// How wide a line of words is for each unit of its height, and how a size is written.
struct NoteStyle final {
    std::function<double(const std::string&)> width;
    int decimals{2};
};
// Arrowheads, in heights of the text: a dimension's, and an arrow's own, which is to be seen.
inline constexpr double kDimensionArrow = 1.25;
inline constexpr double kNoteArrow = 1.8;
inline constexpr double kNoteLineStep = 5.0 / 3.0; // from one line of text to the next, in heights

[[nodiscard]] NoteShape shapeOf(const Note& note, const NoteStyle& style);
// A dimension's size in the file's units, and as it is written: "Ø12.5".
[[nodiscard]] double dimensionValue(const Note& note);
[[nodiscard]] std::string dimensionText(const Note& note, int decimals);
// Dash and gap of a dashed note.
[[nodiscard]] std::vector<double> dashesOf(const Note& note);
[[nodiscard]] double distanceTo(const NoteShape& shape, const NoteStyle& style, Vec at);
[[nodiscard]] Note moved(Note note, Vec by);

// The file with some entities left out and notes added, on a layer of their own. Every other
// byte is as it was. `removed` is by entity.
[[nodiscard]] std::string writeDxf(const Document& document, const std::vector<char>& removed, const std::vector<Note>& notes, const NoteStyle& style);
inline constexpr std::string_view kNotesLayer = "LOUPE_NOTES";

} // namespace loupe::sheet
