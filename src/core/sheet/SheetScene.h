#pragma once

#include "core/sheet/SheetDocument.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>

// An opened drawing as it is looked at: every block put in place, every colour and layer
// settled, and the questions the view asks of it -- what to draw at this zoom, what is under
// the pointer, what to snap to, how big it is.
namespace loupe::sheet {

// One entity, or one of those a placed block is made of.
struct Item final {
    std::uint32_t entity{}; // the one in Document::entities it belongs to: what a click takes
    std::uint32_t first{};
    std::uint32_t count{};
    std::uint32_t layer{};
    Color color; // settled: Foreground or Rgb
    std::int32_t linetype{};
    float linetypeScale{1};
    std::int32_t lineweight{};
    double width{};
    bool closed{false};
    std::int32_t view{-1};  // the viewport it is seen through, in Document::viewports
    bool annotation{false}; // a dimension, leader or text: never the edge of a shape
    bool hatching{false};   // can be selected, but is no edge to measure or snap to
    bool added{false};      // not the file's: shown whatever its layer is, and seen past its view
    Box box;
};

// A text's outline, turned with it: from where its first line starts, around.
using Quad = std::array<Vec, 4>;

struct Scene final {
    std::shared_ptr<const Document> document;
    std::size_t page{};
    std::vector<Item> items;
    std::vector<Prim> prims;
    std::vector<Spline> splines;
    std::vector<Text> texts;
    std::vector<Quad> textQuads; // by text, as laid out with the fonts there are; empty: guessed
    std::vector<Fill> fills;
    Box box;
    // How many times its size what is on the page is drawn, and what the model is that a sheet's
    // views look at. Nothing that draws the scene reads these, so they can be changed.
    double scale{1};
    double modelScale{1};
    bool simplified{false}; // blocks within blocks past what can be drawn were left out
    std::vector<Box> entityBoxes; // by entity
};

[[nodiscard]] Scene buildScene(std::shared_ptr<const Document> document, std::size_t page);
// With its layers changed: the same items in the same order, in other colours and lines.
[[nodiscard]] Scene buildScene(std::shared_ptr<const Document> document, std::size_t page, const LayerEdits& edits);
// The page the file was left at.
[[nodiscard]] Scene buildScene(std::shared_ptr<const Document> document);
// How many times its size something is drawn: on the page itself (view -1) or through a view.
[[nodiscard]] double scaleIn(const Scene& scene, std::int32_t view);
// The same at a place on the page, by the view that is there.
[[nodiscard]] double scaleAt(const Scene& scene, Vec at);
// That view itself, or -1.
[[nodiscard]] std::int32_t viewAt(const Scene& scene, Vec at);
// What the words cover once laid out, which only the view knows: where they are found and how
// far what they are in goes follow from it.
void setTextQuads(Scene& scene, std::vector<Quad> quads);
[[nodiscard]] Quad textQuad(const Scene& scene, const Prim& prim);
[[nodiscard]] Box primBox(const Scene& scene, const Prim& prim);
// A curve's points close enough together that no gap to it exceeds `tolerance`.
void flatten(const Scene& scene, const Prim& prim, double tolerance, std::vector<Vec>& out);
[[nodiscard]] double primLength(const Scene& scene, const Prim& prim);
[[nodiscard]] Vec primStart(const Scene& scene, const Prim& prim);
[[nodiscard]] Vec primEnd(const Scene& scene, const Prim& prim);

// What is shown: layers switched on, and entities taken out.
struct Shown final {
    std::vector<char> layers;   // by layer, non-zero shown
    std::vector<char> removed;  // by entity, non-zero taken out; may be shorter than the list
    std::vector<char> gone;     // by layer, non-zero removed with what is on it; may be shorter
    [[nodiscard]] bool has(const Item& item) const
    {
        return item.added || (layers[item.layer] && !(item.layer < gone.size() && gone[item.layer]) && !(item.entity < removed.size() && removed[item.entity]));
    }
};

// A corner of a line's quad. The renderer widens it to a width in pixels, so lines stay sharp
// and as thin at any zoom without being built again.
struct Corner final {
    float x{}, y{};           // from Mesh::origin
    float alongX{}, alongY{}; // the line's direction; zero for a filled shape
    float side{}, end{};
    float pixels{}; // width on screen, and
    float units{};  // width in the drawing, whichever is more
    std::uint32_t rgba{};
};
struct Mesh final {
    Vec origin;
    std::vector<Corner> corners;
    std::vector<std::uint32_t> triangles; // fills first, then lines
    std::vector<std::uint32_t> texts;     // big enough to read: index into Scene::texts
    std::vector<std::uint32_t> textItems; // the item each belongs to
    double scale{};
    Box region;
};
struct MeshOptions final {
    Box region;       // only what touches it
    double scale{1};  // pixels per drawing unit
    std::function<std::uint32_t(const Color&)> color; // as 0xAABBGGRR, the bytes r g b a
    double minimumTextPixels{4};
    double lineWidthScale{1};
    bool physicalWidths{false}; // line weights as they print, not as they show
    double millimetresToPixels{1};
    double tolerancePixels{0.2};
};
[[nodiscard]] Mesh buildMesh(const Scene& scene, const Shown& shown, const MeshOptions& options);
// A closed, possibly holed shape as triangles, even-odd.
void triangulate(const std::vector<std::vector<Vec>>& loops, std::vector<Vec>& triangles);
// The dashes of `pattern` along `points`; each piece drawn is a pair.
void dash(const std::vector<Vec>& points, const std::vector<double>& pattern, double scale, double& phase, std::vector<Vec>& pieces);

// --- under the pointer ----------------------------------------------------------------------

struct Hit final {
    std::uint32_t item{};
    std::uint32_t prim{};
    Vec at; // on it, nearest the pointer
    double distance{};
};
[[nodiscard]] std::optional<Hit> pick(const Scene& scene, const Shown& shown, Vec at, double tolerance, bool hatching = false);
// Entities wholly inside a box, or touching it.
[[nodiscard]] std::vector<std::uint32_t> pickBox(const Scene& scene, const Shown& shown, const Box& box, bool touching);

enum class SnapKind : std::uint8_t { None, End, Middle, Centre, Intersection, On };
struct Snap final {
    SnapKind kind{SnapKind::None};
    Vec at;
    std::uint32_t item{};
    std::uint32_t prim{};
};
// The point a click near `at` most likely means; On, the nearest spot on a line, only when
// `onLines` and nothing better is near.
[[nodiscard]] Snap snap(const Scene& scene, const Shown& shown, Vec at, double tolerance, bool onLines);
[[nodiscard]] Vec nearestOn(const Scene& scene, const Prim& prim, Vec at);
void intersections(const Scene& scene, const Prim& a, const Prim& b, std::vector<Vec>& out);

// --- measuring ------------------------------------------------------------------------------

struct Target final {
    enum class Kind : std::uint8_t { None, Point, Line, Circle, Curve };
    Kind kind{Kind::None};
    Vec at;
    Vec a; // a line's ends
    Vec b;
    Vec centre;
    double radius{};
    double scale{1}; // of the viewport it is seen through: a length on the sheet is this much of the real one
    std::uint32_t item{};
    std::uint32_t prim{};
};
[[nodiscard]] Target targetOf(const Scene& scene, const Hit& hit);
[[nodiscard]] Target targetOf(Vec point, double scale = 1);

enum class Quantity : std::uint8_t { Length, Angle, Area };
struct Value final {
    std::string_view label; // one of the fixed English keys the interface translates
    Quantity quantity{Quantity::Length};
    double value{}; // drawing units, squared for an area; radians
};
struct Measurement final {
    bool valid{false};
    bool onSheet{false}; // between views at different scales: as it is on the sheet
    Value main;
    std::vector<Value> details;
    // What to draw: between two points, an angle at a corner, or a label at a place.
    enum class Mark : std::uint8_t { None, Distance, Angle, Radius, Label };
    Mark mark{Mark::None};
    Vec from;
    Vec to;
    Vec corner;
};
[[nodiscard]] Measurement measure(const Scene& scene, const Target& target);
[[nodiscard]] Measurement measure(const Target& first, const Target& second);

struct Region final {
    bool closed{false};
    double area{};
    double perimeter{};
    int holes{};
    double scale{1}; // of the view it is in, on a sheet: the loops and gaps are as on the sheet
    std::vector<std::vector<Vec>> loops; // the outside, then the holes, to show
    // Where it is open, when closing these gaps would close it.
    std::vector<std::pair<Vec, Vec>> gaps;
};
// The closed shape around a point.
[[nodiscard]] Region regionAt(const Scene& scene, const Shown& shown, Vec at);

} // namespace loupe::sheet
