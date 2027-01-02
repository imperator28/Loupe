#pragma once

#include "core/sheet/SheetScene.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

// What is added to an opened drawing: dimensions, text, arrows and plain shapes. Each is kept as
// the few points it was drawn with; the lines, arrowheads and words come from those, the same
// for the screen, a PDF, a picture and a DXF file.
namespace loupe::sheet {

struct NoteFont final {
    std::string family; // empty for the interface's own
    bool bold{false};
    bool italic{false};
    auto operator<=>(const NoteFont& other) const = default;
};

// A point of a line with bends. Its handles, from the point, pull the line into a curve on
// either side; without them it is a corner.
struct PathNode final {
    Vec at;
    Vec in;
    Vec out;
    bool automatic{false}; // handles that follow from the points next to it
    [[nodiscard]] bool curved() const { return in.x != 0 || in.y != 0 || out.x != 0 || out.y != 0; }
};

struct Note final {
    enum class Kind : std::uint8_t { Line, Rectangle, Circle, Arrow, Text, Dimension };
    enum class Measure : std::uint8_t { Aligned, Horizontal, Vertical, Radius, Diameter };
    std::uint32_t id{};
    std::uint32_t page{};
    std::int32_t layer{-1}; // the one it was drawn on; -1 for one of Loupe's own
    Kind kind{Kind::Line};
    Measure measure{Measure::Aligned};
    // A line's ends, opposite corners (before it is turned), a centre and a point on the rim, an
    // arrow's tip and tail, the top of a text at the side it is aligned to; of a dimension the
    // two points (or centre and rim) measured.
    Vec a;
    Vec b;
    // Of a line or an arrow with bends all its points, `a` the first and `b` the last.
    std::vector<PathNode> path;
    // What is at `a` and at `b` of a line or an arrow. Usual: a tip where an arrow points.
    enum class End : std::uint8_t { Usual, None, Arrow, Open, Dot, Ring, Square, Diamond, Bar };
    End start{End::Usual};
    End finish{End::Usual};
    Vec c;           // where a dimension's line and number are
    double scale{1}; // a dimension's: how many times its size what it measures is drawn
    std::string text; // UTF-8, lines apart by \n
    Color color{Color::Kind::Foreground, 0};
    double weight{0.35}; // millimetres on paper
    bool dashed{false};
    double size{2.5};    // height of its capitals
    NoteFont font;

    // Behind words, and inside a rectangle or a circle.
    bool filled{false};
    Color fill{Color::Kind::Rgb, 0xFFFFFF};
    double fillOpacity{1};
    // The line around: a shape's own, in `color`, or one around a text, in `outline`.
    bool outlined{true};
    Color outline{Color::Kind::Foreground, 0};
    double corner{-1}; // its corners' radius; negative for what suits it
    double turn{0};    // counterclockwise, in radians
    enum class Align : std::uint8_t { Left, Centre, Right };
    Align align{Align::Left};
    double wrap{0};    // how wide the lines may be; 0 for as they were typed
    double leading{1}; // between lines, and around the words: times what is usual
    double margin{1};
    bool operator==(const Note& other) const;
};

// One line of words, from the middle or the left end of its baseline.
struct NoteLabel final {
    std::string text;
    Vec at;
    Vec along{1, 0};
    double height{};
    bool centred{false};
    NoteFont font;
};
struct NoteShape final {
    std::vector<Vec> backdrop; // closed and convex, in the fill's colour, under the rest
    std::vector<Vec> border;   // closed, around words, in the outline's
    std::vector<std::vector<Vec>> strokes;
    std::vector<std::vector<Vec>> marks; // ends that are lines, never dashed
    std::vector<std::vector<Vec>> fills; // arrowheads and other solid ends, each convex
    std::vector<NoteLabel> labels;
    Box box;
};
// How wide a line of words is for each unit of its height, and how a size is written.
struct NoteStyle final {
    std::function<double(const std::string&, const NoteFont&)> width;
    int decimals{2};
};
// Arrowheads, in heights of the text: a dimension's, and an arrow's own, which is to be seen.
inline constexpr double kDimensionArrow = 1.25;
inline constexpr double kNoteArrow = 1.8;
inline constexpr double kNoteLineStep = 5.0 / 3.0; // from one line of text to the next, in heights

[[nodiscard]] NoteShape shapeOf(const Note& note, const NoteStyle& style);

// The box a text, a rectangle or a circle fills, turned as it is.
struct NoteFrame final {
    Vec centre;
    Vec along{1, 0};
    double width{};
    double height{};
    [[nodiscard]] Vec at(double x, double y) const; // from -1 to 1 either way, y up
    [[nodiscard]] bool contains(Vec point) const;
};
[[nodiscard]] bool hasFrame(const Note& note);
[[nodiscard]] NoteFrame frameOf(const Note& note, const NoteStyle& style);
// Where its words are, without the room around them: of a text, or beside an arrow.
[[nodiscard]] NoteFrame wordsOf(const Note& note, const NoteStyle& style);
// The radius its corners are drawn with, and the largest they can have.
[[nodiscard]] double cornerOf(const Note& note, const NoteFrame& frame);
// A rectangle whose corners bend gradually into its sides, as an app's icon has, instead of
// starting a circle all at once. Closed; only its four corners when they are sharp.
[[nodiscard]] std::vector<Vec> roundedOutline(const NoteFrame& frame, double radius);
// --- its size, in the drawing's units, whatever it is drawn at ---------------------------------
struct NoteSize final {
    double width{};  // of a rectangle
    double height{};
    double diameter{}; // of a circle
    double length{};   // of a straight line or an arrow
    [[nodiscard]] bool any() const { return width > 0 || diameter > 0 || length > 0; }
};
// `scale`: how many times its size things are drawn where it is.
[[nodiscard]] NoteSize sizeOf(const Note& note, double scale);
// As large as that, from the corner it was begun at, its centre or its first point; what is 0
// stays as it is.
[[nodiscard]] Note withSize(Note note, const NoteSize& size, double scale);
[[nodiscard]] Vec middleOf(const Note& note);
// Its lines and curves to measure on, after the items of `scene`, one item for each that has any:
// shapes, lines and arrows. `on` is the page they are on. The notes they belong to, in order.
[[nodiscard]] std::vector<std::uint32_t> addNotes(Scene& scene, const std::vector<Note>& notes, const Scene& on, const NoteStyle& style);

// --- a line's points ------------------------------------------------------------------------
// The points of a line or an arrow, two for a straight one.
[[nodiscard]] std::vector<PathNode> nodesOf(const Note& note);
// The note with these for its points: the handles that follow from others are worked out.
[[nodiscard]] Note withNodes(Note note, std::vector<PathNode> nodes);
// With one more point where segment `segment` is at `t`, which changes nothing of its course.
[[nodiscard]] std::vector<PathNode> withNodeAt(std::vector<PathNode> nodes, std::size_t segment, double t);
// What is at its first and its last point, never Usual.
[[nodiscard]] std::pair<Note::End, Note::End> endsOf(const Note& note);
// Its points as far as the line is drawn: a ring at an end is empty.
[[nodiscard]] std::vector<PathNode> drawnNodesOf(const Note& note);
[[nodiscard]] Vec pointOn(const PathNode& from, const PathNode& to, double t);
[[nodiscard]] std::vector<Vec> flattened(const std::vector<PathNode>& nodes);

// What its words, or its lines, are drawn in: plain ones show on whatever is behind them.
[[nodiscard]] Color inkOf(const Note& note);
// Its lines of words as they are broken to fit.
[[nodiscard]] std::vector<std::string> linesOf(const Note& note, const NoteStyle& style);
// A dimension's size in the file's units, and as it is written: "Ø12.5".
[[nodiscard]] double dimensionValue(const Note& note);
[[nodiscard]] std::string dimensionText(const Note& note, int decimals);
// Dash and gap of a dashed note.
[[nodiscard]] std::vector<double> dashesOf(const Note& note);
[[nodiscard]] double distanceTo(const NoteShape& shape, const NoteStyle& style, Vec at);
[[nodiscard]] Note moved(Note note, Vec by);

// In its layer's colour, when it was given none and is on one.
[[nodiscard]] Note onLayer(Note note, const Document& document, const LayerEdits& edits);
// The entities that are gone with the layer they are on, and those of `removed`, by entity.
[[nodiscard]] std::vector<char> removedWith(const Document& document, const LayerEdits& edits, const std::vector<std::uint32_t>& removed);

// The file with some entities left out, its layers changed, and notes added on a layer of their
// own or the one they were drawn on. Every other byte is as it was. `removed` is by entity.
[[nodiscard]] std::string writeDxf(const Document& document, const std::vector<char>& removed, const std::vector<Note>& notes, const NoteStyle& style, const LayerEdits& edits = {});
inline constexpr std::string_view kNotesLayer = "LOUPE_NOTES";

} // namespace loupe::sheet
