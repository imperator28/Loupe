#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// An opened 2D drawing (a DXF file): what is in it, as exact geometry in the file's own units.
//
// Separate from drawing/DrawingContour.h, which describes the outlines Loupe writes: an opened
// drawing has layers, blocks, text and dimensions of its own, and everything in it has to be
// either shown or reported. No Qt and no OpenCASCADE here, so reading a file waits for neither.
namespace loupe::sheet {

struct Vec final {
    double x{};
    double y{};
};
constexpr Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y}; }
constexpr Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y}; }
constexpr Vec operator*(Vec a, double s) { return {a.x * s, a.y * s}; }
constexpr double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }
constexpr double cross(Vec a, Vec b) { return a.x * b.y - a.y * b.x; }
[[nodiscard]] double length(Vec v);
[[nodiscard]] Vec unit(Vec v);

// world = origin + x * u + y * v
struct Affine final {
    Vec origin;
    Vec u{1, 0};
    Vec v{0, 1};
    [[nodiscard]] constexpr Vec vector(Vec p) const { return u * p.x + v * p.y; }
    [[nodiscard]] constexpr Vec point(Vec p) const { return origin + vector(p); }
    [[nodiscard]] constexpr Affine then(const Affine& outer) const
    {
        return {outer.point(origin), outer.vector(u), outer.vector(v)};
    }
};

struct Box final {
    double minX{1e300};
    double minY{1e300};
    double maxX{-1e300};
    double maxY{-1e300};
    void add(Vec p);
    void add(const Box& other);
    [[nodiscard]] bool valid() const { return maxX >= minX && maxY >= minY; }
    [[nodiscard]] double width() const { return valid() ? maxX - minX : 0; }
    [[nodiscard]] double height() const { return valid() ? maxY - minY : 0; }
    [[nodiscard]] bool intersects(const Box& o) const { return minX <= o.maxX && maxX >= o.minX && minY <= o.maxY && maxY >= o.minY; }
    [[nodiscard]] bool contains(const Box& o) const { return minX <= o.minX && maxX >= o.maxX && minY <= o.minY && maxY >= o.maxY; }
    [[nodiscard]] bool contains(Vec p) const { return minX <= p.x && maxX >= p.x && minY <= p.y && maxY >= p.y; }
    [[nodiscard]] Box within(const Box& o) const { return {std::max(minX, o.minX), std::max(minY, o.minY), std::min(maxX, o.maxX), std::min(maxY, o.maxY)}; }
    [[nodiscard]] Box grown(double by) const { return {minX - by, minY - by, maxX + by, maxY + by}; }
};

// One piece of geometry. Curves stay exact: an arc is centre + cos(t) u + sin(t) v, so a circle
// placed by a stretched block is the ellipse it really is, and a length is never read off the
// line segments it is drawn with.
struct Prim final {
    enum class Kind : std::uint8_t { Line, Arc, Spline, Point, Text, Fill, Insert };
    Kind kind{Kind::Line};
    std::uint32_t index{}; // into splines, texts, fills or inserts
    Vec a;                 // a line's ends, an arc's centre, a point
    Vec b;
    Vec u;
    Vec v;
    double t0{};
    double sweep{};
    [[nodiscard]] Vec at(double t) const; // on an arc, t in radians
};

struct Spline final {
    int degree{3};
    std::vector<double> knots;
    std::vector<Vec> points;
    std::vector<double> weights; // empty when none differ
    [[nodiscard]] Vec at(double t) const;
    [[nodiscard]] double first() const;
    [[nodiscard]] double last() const;
};

struct Text final {
    std::string raw; // as in the file, formatting codes and all
    Affine frame;    // origin at the insertion point, one unit of u per unit of width
    double height{1};
    double widthFactor{1};
    double wrapWidth{}; // 0: none
    double lineSpacing{1};
    double fitWidth{};       // text stretched to end at a second point
    std::int8_t horizontal{}; // 0 left, 1 centre, 2 right
    std::int8_t vertical{};   // 0 baseline, 1 bottom, 2 middle, 3 top
    bool multiline{false};
    std::uint32_t style{};
};

struct PatternLine final {
    double angle{};
    Vec base;
    Vec offset;
    std::vector<double> dashes;
};
struct Fill final {
    std::vector<std::vector<Vec>> loops;
    std::vector<PatternLine> pattern; // empty: solid
};

struct Insert final {
    std::uint32_t block{};
    Affine frame;
};

// Colours as DXF has them: by layer, by block, the "black or white" colour 7, or an RGB.
struct Color final {
    enum class Kind : std::uint8_t { ByLayer, ByBlock, Foreground, Rgb };
    Kind kind{Kind::ByLayer};
    std::uint32_t rgb{};
    bool operator==(const Color& other) const = default;
};

inline constexpr std::int32_t kByLayer = -1;
inline constexpr std::int32_t kByBlock = -2;

struct Entity final {
    std::string_view type; // points to a literal, or into the file
    std::uint32_t firstPrim{};
    std::uint32_t primCount{};
    std::uint32_t layer{};
    Color color;
    std::int32_t linetype{kByLayer};
    double linetypeScale{1};
    std::int32_t lineweight{kByLayer}; // hundredths of a millimetre, or by layer / block
    double width{};                    // a polyline drawn with a real width
    std::uint64_t handle{};
    std::int32_t dimension{-1};
    std::int32_t viewport{-1};
    bool closed{false};
    bool invisible{false};
    // Where the whole entity is in the file (with a polyline's vertices or a block's
    // attributes), so an export can leave it out and copy everything else as it was.
    std::uint64_t begin{};
    std::uint64_t end{};
};

struct DimensionInfo final {
    double measured{-1};
    std::string text; // as typed; empty or "<>" shows the measurement
    bool angular{false};
    std::uint32_t style{};
    // What its text says for each unit drawn: 0.25 on a part drawn four times its size. 0 when
    // it cannot be told.
    double factor{};
};

struct Layer final {
    std::string name;
    Color color{Color::Kind::Foreground, 0};
    std::int32_t linetype{0};
    std::int32_t lineweight{kByLayer};
    bool off{false};
    bool frozen{false};
};

struct Linetype final {
    std::string name;
    std::vector<double> dashes; // positive drawn, negative a gap, 0 a dot
    bool inFile{false}; // not one of the usual ones that the file does not have
};

// What was changed about the file's layers. A layer's number is its place in Document::layers,
// and after those come the ones that were added.
struct LayerEdit final {
    std::string name; // UTF-8; empty for as the file has it
    Color color{Color::Kind::Foreground, 0};
    std::int32_t linetype{0};
    bool removed{false}; // with everything on it
    bool operator==(const LayerEdit& other) const = default;
};
struct LayerEdits final {
    std::vector<LayerEdit> layers;              // all of them, or none when none was changed
    std::map<std::uint32_t, std::uint32_t> moved; // entity -> the layer it was put on
    bool operator==(const LayerEdits& other) const = default;
    [[nodiscard]] bool empty() const { return layers.empty() && moved.empty(); }
};

struct TextStyle final {
    std::string name;
    std::string font;
    double widthFactor{1};
};
struct DimensionStyle final {
    std::string name;
    double lengthFactor{1};
    double arrow{2.5};
    double scale{1};
};
struct Block final {
    std::string name;
    Vec base;
    std::uint32_t firstEntity{};
    std::uint32_t entityCount{};
};

// A window on a sheet through which the model is seen, at a scale.
struct Viewport final {
    Box window;  // on the sheet
    Affine place; // from the model to the sheet
    double scale{1};
    std::vector<std::uint32_t> hiddenLayers;
    std::vector<std::uint64_t> hiddenLayerHandles; // as read, until the layers are known
};

// What the file shows at once: the model, or one sheet of it. Its entities stand together.
struct Page final {
    std::string name; // empty for the model
    bool model{false};
    std::uint32_t firstEntity{};
    std::uint32_t entityCount{};
    double paperWidth{}; // millimetres; 0 when the file does not say
    double paperHeight{};
    // For an export that adds to it: its block record, and where in the file its entities end
    // (0: with those of the ENTITIES section, marked as on a sheet when it is one).
    std::uint64_t record{};
    std::uint64_t insertAt{};
    std::string layout; // the name its entities give, when they give one
    // How many times its size what is on it is drawn, going by its dimensions, and the other
    // scales some of them use.
    double scale{1};
    bool scaleFromDimensions{false};
    std::vector<double> otherScales;
};

// Byte offsets in the file that an export edits around.
struct TableMarks final {
    std::uint64_t end{}; // before its ENDTAB; 0 when the file has no such table
    std::uint64_t handle{};
};
struct FileMarks final {
    TableMarks layers;
    TableMarks linetypes;
    TableMarks textStyles;
    TableMarks blockRecords;
    // Layer 0 as the file has it, to make another like it.
    std::uint64_t layerBegin{};
    std::uint64_t layerEnd{};
    std::uint64_t blocksEnd{};      // before the BLOCKS section's ENDSEC
    std::uint64_t entitiesEnd{};    // before the ENTITIES section's ENDSEC
    std::uint64_t entitiesBegin{};
    std::uint64_t handSeedBegin{};
    std::uint64_t handSeedEnd{};
    std::uint64_t modelSpaceRecord{}; // the *Model_Space block record's handle
};

struct Document final {
    std::string bytes; // the file, as text (a binary DXF is turned into one)
    bool wasBinary{false};
    int version{1009}; // the AC number: 1009 is R12, 1032 is 2018
    std::string codepage;
    int insUnits{}; // $INSUNITS; 0 when the file does not say
    int measurement{-1};
    double linetypeScale{1};

    std::vector<Layer> layers;
    std::vector<Linetype> linetypes;
    std::vector<TextStyle> textStyles;
    std::vector<DimensionStyle> dimensionStyles;
    std::vector<Block> blocks;
    std::vector<DimensionInfo> dimensions;

    std::vector<Entity> entities;      // every page's, page by page
    std::vector<Viewport> viewports;
    std::vector<Page> pages;           // those with something on them, the model first
    std::size_t openPage{};            // the one the file was left at
    std::vector<Entity> blockEntities;
    std::vector<Prim> prims;
    std::vector<Spline> splines;
    std::vector<Text> texts;
    std::vector<Fill> fills;
    std::vector<Insert> inserts;

    bool truncated{false}; // the file ends in the middle
    std::map<std::string, int> notShown; // entity type -> how many
    std::uint64_t highestHandle{};
    FileMarks marks;
};

struct ReadResult final {
    bool ok{false};
    std::string error; // one sentence for the user
    Document document;
};

// Reads a whole DXF file. Never throws for what is in it: a damaged file gives an error, and
// one cut short gives what could be read, marked truncated.
[[nodiscard]] ReadResult readDxf(std::string bytes);

// The RGB of an AutoCAD colour number, 1 to 255.
[[nodiscard]] std::uint32_t indexedColor(int index);

// How many millimetres one drawing unit is, from $INSUNITS; 0 when it is not a length Loupe
// can use (unitless included).
[[nodiscard]] double millimetresPerUnit(int insUnits);

} // namespace loupe::sheet
