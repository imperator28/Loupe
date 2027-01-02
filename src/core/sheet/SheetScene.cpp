#include "core/sheet/SheetScene.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace loupe::sheet {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr std::size_t kMaximumPrims = 6'000'000;
constexpr int kMaximumDepth = 24;

struct Inherited final {
    Color color{Color::Kind::Foreground, 0};
    std::int32_t linetype{0};
    std::int32_t lineweight{kByLayer};
    std::uint32_t layer{};
    std::uint32_t fileLayer{};
};

void setBoxes(Scene& scene)
{
    const auto& d = *scene.document;
    scene.entityBoxes.assign(d.entities.size(), {});
    scene.box = {};
    for (const auto& item : scene.items) {
        scene.entityBoxes[item.entity].add(item.box);
        if (item.layer >= d.layers.size() || !d.layers[item.layer].frozen) scene.box.add(item.box);
    }
    if (!scene.box.valid())
        for (const auto& item : scene.items) scene.box.add(item.box);
}

class Builder final {
public:
    Builder(Scene& scene, const Document& document, const LayerEdits& edits)
        : s_(scene)
        , d_(document)
        , edits_(edits)
    {
    }
    void run()
    {
        if (s_.page >= d_.pages.size()) return;
        const auto& page = d_.pages[s_.page];
        s_.items.reserve(page.entityCount);
        // What is in the model shows through the sheet's windows, and the sheet's own over it.
        for (auto i = page.firstEntity; i < page.firstEntity + page.entityCount; ++i) {
            view_ = d_.entities[i].viewport;
            if (view_ < 0) continue;
            for (const auto& model : d_.pages)
                if (model.model) addAll(model, &d_.viewports[static_cast<std::size_t>(view_)].place);
        }
        view_ = -1;
        addAll(page, nullptr);
        setBoxes(s_);
    }

private:
    Scene& s_;
    const Document& d_;
    const LayerEdits& edits_;
    std::uint32_t entity_{};
    std::int32_t view_{-1};
    bool annotation_{false};

    void addAll(const Page& page, const Affine* frame)
    {
        for (auto i = page.firstEntity; i < page.firstEntity + page.entityCount; ++i) {
            entity_ = i;
            annotation_ = false;
            add(d_.entities[i], frame, {}, 0);
        }
    }

    void add(const Entity& entity, const Affine* frame, const Inherited& from, int depth)
    {
        if (entity.invisible || entity.primCount == 0) return;
        if (s_.prims.size() > kMaximumPrims) {
            s_.simplified = true;
            return;
        }
        // Layer 0 in a block is the layer the block is on.
        auto layer = depth > 0 && entity.layer == 0 ? from.layer : entity.layer;
        // A view hides what the file has on a layer, wherever it was put since.
        const auto fileLayer = depth > 0 && entity.layer == 0 ? from.fileLayer : entity.layer;
        if (depth == 0 && !edits_.moved.empty())
            if (const auto it = edits_.moved.find(entity_); it != edits_.moved.end()) layer = it->second;
        auto layerStyle = layer < d_.layers.size() ? d_.layers[layer] : Layer{};
        if (layer < edits_.layers.size()) {
            layerStyle.color = edits_.layers[layer].color;
            layerStyle.linetype = edits_.layers[layer].linetype;
        }
        Inherited own;
        own.layer = layer;
        own.fileLayer = fileLayer;
        own.color = entity.color.kind == Color::Kind::ByLayer ? layerStyle.color : entity.color.kind == Color::Kind::ByBlock ? from.color : entity.color;
        own.linetype = entity.linetype == kByLayer ? layerStyle.linetype : entity.linetype == kByBlock ? from.linetype : entity.linetype;
        own.lineweight = entity.lineweight == kByLayer ? layerStyle.lineweight : entity.lineweight == kByBlock ? from.lineweight : entity.lineweight;

        const auto* view = view_ >= 0 ? &d_.viewports[static_cast<std::size_t>(view_)] : nullptr;
        if (view && std::find(view->hiddenLayers.begin(), view->hiddenLayers.end(), fileLayer) != view->hiddenLayers.end()) return;

        Item item;
        item.entity = entity_;
        item.view = view_;
        item.first = static_cast<std::uint32_t>(s_.prims.size());
        item.layer = layer;
        item.color = own.color;
        item.linetype = own.linetype;
        item.linetypeScale = static_cast<float>(entity.linetypeScale * d_.linetypeScale);
        item.lineweight = own.lineweight;
        item.width = entity.width * (frame ? length(frame->u) : 1);
        item.closed = entity.closed;
        const auto wasAnnotation = annotation_;
        annotation_ = annotation_ || entity.type == "DIMENSION" || entity.type == "LEADER" || entity.type == "TABLE";
        item.hatching = entity.type == "HATCH";
        item.annotation = annotation_ || entity.type == "TEXT" || entity.type == "MTEXT" || entity.type == "HATCH";
        for (auto i = entity.firstPrim; i < entity.firstPrim + entity.primCount; ++i) {
            const auto& source = d_.prims[i];
            if (source.kind == Prim::Kind::Insert) continue;
            auto prim = source;
            switch (source.kind) {
            case Prim::Kind::Spline: {
                auto curve = d_.splines[source.index];
                if (frame)
                    for (auto& p : curve.points) p = frame->point(p);
                prim.index = static_cast<std::uint32_t>(s_.splines.size());
                s_.splines.push_back(std::move(curve));
                break;
            }
            case Prim::Kind::Text: {
                auto text = d_.texts[source.index];
                if (frame) text.frame = text.frame.then(*frame);
                prim.index = static_cast<std::uint32_t>(s_.texts.size());
                s_.texts.push_back(std::move(text));
                break;
            }
            case Prim::Kind::Fill: {
                auto fill = d_.fills[source.index];
                if (frame) {
                    for (auto& loop : fill.loops)
                        for (auto& p : loop) p = frame->point(p);
                    for (auto& line : fill.pattern) {
                        const auto along = frame->vector({std::cos(line.angle), std::sin(line.angle)});
                        const auto stretch = length(along);
                        line.angle = std::atan2(along.y, along.x);
                        line.base = frame->point(line.base);
                        line.offset = frame->vector(line.offset);
                        for (auto& dashLength : line.dashes) dashLength *= stretch;
                    }
                }
                prim.index = static_cast<std::uint32_t>(s_.fills.size());
                s_.fills.push_back(std::move(fill));
                break;
            }
            default:
                if (frame) {
                    prim.a = frame->point(prim.a);
                    prim.b = frame->point(prim.b);
                    prim.u = frame->vector(prim.u);
                    prim.v = frame->vector(prim.v);
                }
            }
            item.box.add(primBox(s_, prim));
            s_.prims.push_back(prim);
        }
        item.count = static_cast<std::uint32_t>(s_.prims.size()) - item.first;
        if (view && item.box.valid()) {
            if (item.box.intersects(view->window)) item.box = item.box.within(view->window);
            else {
                s_.prims.resize(item.first);
                item.count = 0;
            }
        }
        if (item.count > 0 && item.box.valid()) s_.items.push_back(item);

        for (auto i = entity.firstPrim; i < entity.firstPrim + entity.primCount; ++i) {
            const auto& source = d_.prims[i];
            if (source.kind != Prim::Kind::Insert) continue;
            const auto& insert = d_.inserts[source.index];
            if (insert.block >= d_.blocks.size()) continue;
            if (depth >= kMaximumDepth) {
                s_.simplified = true;
                continue;
            }
            const auto& block = d_.blocks[insert.block];
            const auto placed = frame ? insert.frame.then(*frame) : insert.frame;
            for (std::uint32_t e = 0; e < block.entityCount; ++e) add(d_.blockEntities[block.firstEntity + e], &placed, own, depth + 1);
        }
        annotation_ = wasAnnotation;
    }
};

bool circular(const Prim& prim)
{
    const auto a = length(prim.u);
    const auto b = length(prim.v);
    return std::abs(a - b) <= 1e-6 * std::max(a, b) && std::abs(dot(prim.u, prim.v)) <= 1e-6 * a * b;
}
bool drawn(const Prim& prim) { return prim.kind == Prim::Kind::Line || prim.kind == Prim::Kind::Arc || prim.kind == Prim::Kind::Spline; }

// Whether an arc's parameter t (any turn) is on it; `slack` in radians.
bool onArc(const Prim& prim, double t, double slack)
{
    if (std::abs(prim.sweep) >= 2 * kPi - 1e-9) return true;
    auto along = prim.sweep >= 0 ? t - prim.t0 : prim.t0 - t;
    along = std::fmod(along, 2 * kPi);
    if (along < 0) along += 2 * kPi;
    return along <= std::abs(prim.sweep) + slack || along >= 2 * kPi - slack;
}
// The parameter of the direction from the centre to p, for any arc whose u and v span it.
double arcParameter(const Prim& prim, Vec p)
{
    const auto d = p - prim.a;
    const auto det = cross(prim.u, prim.v);
    if (std::abs(det) < 1e-300) return 0;
    return std::atan2(cross(prim.u, d) / det, cross(d, prim.v) / det);
}

Vec nearestOnSegment(Vec a, Vec b, Vec p)
{
    const auto d = b - a;
    const auto size = dot(d, d);
    return size > 0 ? a + d * std::clamp(dot(p - a, d) / size, 0.0, 1.0) : a;
}

bool inside(const std::vector<Vec>& loop, Vec p)
{
    bool in = false;
    for (std::size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++)
        if ((loop[i].y > p.y) != (loop[j].y > p.y) && p.x < (loop[j].x - loop[i].x) * (p.y - loop[i].y) / (loop[j].y - loop[i].y) + loop[i].x) in = !in;
    return in;
}

Quad guessedQuad(const Text& text)
{
    // Until the letters themselves are laid out by the view.
    std::size_t longest = 0;
    std::size_t current = 0;
    int lines = 1;
    for (std::size_t i = 0; i < text.raw.size(); ++i) {
        if (text.multiline && text.raw[i] == '\\' && i + 1 < text.raw.size()) {
            const auto next = text.raw[i + 1];
            if (next == 'P') {
                ++lines;
                longest = std::max(longest, current);
                current = 0;
                ++i;
                continue;
            }
            if (next != '\\' && next != '{' && next != '}' && next != '~' && next != 'L' && next != 'l' && next != 'O' && next != 'o') {
                while (i < text.raw.size() && text.raw[i] != ';') ++i;
                continue;
            }
            ++i;
            continue;
        }
        if ((static_cast<unsigned char>(text.raw[i]) & 0xC0) != 0x80) ++current;
    }
    longest = std::max(longest, current);
    auto width = static_cast<double>(longest) * text.height * 0.85 * text.widthFactor;
    if (text.fitWidth > 0) width = text.fitWidth;
    if (text.wrapWidth > 0 && width > text.wrapWidth) {
        lines += static_cast<int>(width / text.wrapWidth);
        width = text.wrapWidth;
    }
    const auto height = text.height * (1 + (lines - 1) * 1.67 * text.lineSpacing);
    const auto x = -width * text.horizontal / 2;
    const auto y = text.vertical == 3 ? text.height * 0 - height : text.vertical == 2 ? -height / 2 : 0;
    return {text.frame.point({x, y}), text.frame.point({x + width, y}), text.frame.point({x + width, y + height}), text.frame.point({x, y + height})};
}

// How far outside it a point is.
double distanceTo(const Quad& quad, const Vec at)
{
    if (inside({quad.begin(), quad.end()}, at)) return 0;
    auto nearest = std::numeric_limits<double>::infinity();
    if (length(quad[2] - quad[0]) <= 0) return nearest; // no words
    for (std::size_t i = 0; i < quad.size(); ++i) nearest = std::min(nearest, length(nearestOnSegment(quad[i], quad[(i + 1) % quad.size()], at) - at));
    return nearest;
}

} // namespace

Quad textQuad(const Scene& scene, const Prim& prim) { return prim.index < scene.textQuads.size() ? scene.textQuads[prim.index] : guessedQuad(scene.texts[prim.index]); }

void setTextQuads(Scene& scene, std::vector<Quad> quads)
{
    scene.textQuads = std::move(quads);
    for (auto& item : scene.items) {
        const auto end = item.first + item.count;
        auto words = false;
        for (auto p = item.first; p < end && !words; ++p) words = scene.prims[p].kind == Prim::Kind::Text;
        if (!words) continue;
        Box box;
        for (auto p = item.first; p < end; ++p) box.add(primBox(scene, scene.prims[p]));
        if (item.view >= 0) {
            const auto& window = scene.document->viewports[static_cast<std::size_t>(item.view)].window;
            if (!box.intersects(window)) continue;
            box = box.within(window);
        }
        item.box = box;
    }
    setBoxes(scene);
}

Scene buildScene(std::shared_ptr<const Document> document)
{
    const auto page = document->openPage;
    return buildScene(std::move(document), page);
}

Scene buildScene(std::shared_ptr<const Document> document, const std::size_t page) { return buildScene(std::move(document), page, {}); }

Scene buildScene(std::shared_ptr<const Document> document, const std::size_t page, const LayerEdits& edits)
{
    Scene scene;
    scene.document = document;
    scene.page = page;
    scene.scale = document->pages[page].scale;
    if (document->pages.front().model) scene.modelScale = document->pages.front().scale;
    Builder(scene, *document, edits).run();
    return scene;
}

Box primBox(const Scene& scene, const Prim& prim)
{
    Box box;
    switch (prim.kind) {
    case Prim::Kind::Line:
        box.add(prim.a);
        box.add(prim.b);
        break;
    case Prim::Kind::Point: box.add(prim.a); break;
    case Prim::Kind::Arc:
        box.add(prim.at(prim.t0));
        box.add(prim.at(prim.t0 + prim.sweep));
        for (const auto t : {std::atan2(prim.v.x, prim.u.x), std::atan2(prim.v.y, prim.u.y)})
            for (const auto turn : {0.0, kPi})
                if (onArc(prim, t + turn, 0)) box.add(prim.at(t + turn));
        break;
    case Prim::Kind::Spline: {
        std::vector<Vec> points;
        const auto& curve = scene.splines[prim.index];
        const auto steps = static_cast<int>(std::min<std::size_t>(curve.points.size() * 8, 2000));
        for (int i = 0; i <= steps; ++i) box.add(curve.at(curve.first() + (curve.last() - curve.first()) * i / steps));
        break;
    }
    case Prim::Kind::Text:
        for (const auto& corner : textQuad(scene, prim)) box.add(corner);
        break;
    case Prim::Kind::Fill:
        for (const auto& loop : scene.fills[prim.index].loops)
            for (const auto& p : loop) box.add(p);
        break;
    case Prim::Kind::Insert: break;
    }
    return box;
}

void flatten(const Scene& scene, const Prim& prim, double tolerance, std::vector<Vec>& out)
{
    if (prim.kind == Prim::Kind::Line) {
        out.push_back(prim.a);
        out.push_back(prim.b);
    } else if (prim.kind == Prim::Kind::Arc) {
        const auto radius = std::max(length(prim.u), length(prim.v));
        const auto step = radius > tolerance ? 2 * std::acos(1 - tolerance / radius) : kPi / 2;
        const auto count = static_cast<int>(std::clamp(std::ceil(std::abs(prim.sweep) / step), 2.0, 4000.0));
        for (int i = 0; i <= count; ++i) out.push_back(prim.at(prim.t0 + prim.sweep * i / count));
    } else if (prim.kind == Prim::Kind::Spline) {
        const auto& curve = scene.splines[prim.index];
        double polygon = 0;
        for (std::size_t i = 1; i < curve.points.size(); ++i) polygon += length(curve.points[i] - curve.points[i - 1]);
        // Each knot span in steps short enough for a curve as tight as its control polygon.
        const auto spans = curve.points.size() - static_cast<std::size_t>(curve.degree);
        const auto each = static_cast<int>(std::clamp(std::sqrt(polygon / static_cast<double>(spans) / std::max(tolerance, 1e-12)) * 0.6, 2.0, 200.0));
        for (std::size_t s = 0; s < spans; ++s) {
            const auto from = curve.knots[static_cast<std::size_t>(curve.degree) + s];
            const auto to = curve.knots[static_cast<std::size_t>(curve.degree) + s + 1];
            if (to <= from) continue;
            for (int i = out.empty() || s == 0 ? 0 : 1; i <= each; ++i) out.push_back(curve.at(from + (to - from) * i / each));
        }
    }
}

Vec primStart(const Scene& scene, const Prim& prim)
{
    if (prim.kind == Prim::Kind::Arc) return prim.at(prim.t0);
    if (prim.kind == Prim::Kind::Spline) return scene.splines[prim.index].at(scene.splines[prim.index].first());
    return prim.a;
}
Vec primEnd(const Scene& scene, const Prim& prim)
{
    if (prim.kind == Prim::Kind::Arc) return prim.at(prim.t0 + prim.sweep);
    if (prim.kind == Prim::Kind::Spline) return scene.splines[prim.index].at(scene.splines[prim.index].last());
    return prim.kind == Prim::Kind::Line ? prim.b : prim.a;
}

double primLength(const Scene& scene, const Prim& prim)
{
    if (prim.kind == Prim::Kind::Line) return length(prim.b - prim.a);
    if (prim.kind == Prim::Kind::Arc && circular(prim)) return length(prim.u) * std::abs(prim.sweep);
    if (prim.kind == Prim::Kind::Arc) {
        // An ellipse's length has no closed form; Simpson's rule settles far below a micron.
        const auto speed = [&](double t) { return length(prim.v * std::cos(t) - prim.u * std::sin(t)); };
        constexpr int steps = 512;
        const auto h = prim.sweep / steps;
        double sum = speed(prim.t0) + speed(prim.t0 + prim.sweep);
        for (int i = 1; i < steps; ++i) sum += speed(prim.t0 + h * i) * (i % 2 ? 4 : 2);
        return std::abs(sum * h / 3);
    }
    if (prim.kind != Prim::Kind::Spline) return 0;
    // Chords, twice as fine the second time, and the error between them taken out.
    const auto& curve = scene.splines[prim.index];
    const auto chords = [&](int each) {
        double sum = 0;
        const auto degree = static_cast<std::size_t>(curve.degree);
        for (auto k = degree; k < curve.points.size(); ++k) {
            const auto from = curve.knots[k];
            const auto to = curve.knots[k + 1];
            if (to <= from) continue;
            auto before = curve.at(from);
            for (int i = 1; i <= each; ++i) {
                const auto now = curve.at(from + (to - from) * i / each);
                sum += length(now - before);
                before = now;
            }
        }
        return sum;
    };
    const auto coarse = chords(64);
    const auto fine = chords(128);
    return fine + (fine - coarse) / 3;
}

void triangulate(const std::vector<std::vector<Vec>>& loops, std::vector<Vec>& triangles)
{
    // Slabs between the corners' heights: within one no edge starts, ends or (for a shape that
    // does not cross itself) meets another, so it is a row of trapezoids.
    struct Edge {
        Vec low, high;
    };
    std::vector<Edge> edges;
    std::vector<double> heights;
    for (const auto& loop : loops)
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const auto a = loop[i];
            const auto b = loop[(i + 1) % loop.size()];
            heights.push_back(a.y);
            if (a.y == b.y) continue;
            edges.push_back(a.y < b.y ? Edge{a, b} : Edge{b, a});
        }
    std::sort(heights.begin(), heights.end());
    heights.erase(std::unique(heights.begin(), heights.end()), heights.end());
    std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return a.low.y < b.low.y; });
    std::vector<std::size_t> active;
    std::size_t next = 0;
    struct Crossing {
        double low, high;
    };
    std::vector<Crossing> row;
    for (std::size_t h = 0; h + 1 < heights.size(); ++h) {
        const auto y0 = heights[h];
        const auto y1 = heights[h + 1];
        while (next < edges.size() && edges[next].low.y <= y0) active.push_back(next++);
        std::erase_if(active, [&](std::size_t e) { return edges[e].high.y <= y0; });
        row.clear();
        for (const auto e : active) {
            const auto& edge = edges[e];
            const auto slope = (edge.high.x - edge.low.x) / (edge.high.y - edge.low.y);
            row.push_back({edge.low.x + slope * (y0 - edge.low.y), edge.low.x + slope * (y1 - edge.low.y)});
        }
        std::sort(row.begin(), row.end(), [](const Crossing& a, const Crossing& b) { return a.low + a.high < b.low + b.high; });
        for (std::size_t i = 0; i + 1 < row.size(); i += 2) {
            const Vec a{row[i].low, y0};
            const Vec b{row[i + 1].low, y0};
            const Vec c{row[i + 1].high, y1};
            const Vec d{row[i].high, y1};
            triangles.insert(triangles.end(), {a, b, c, a, c, d});
        }
    }
}

void dash(const std::vector<Vec>& points, const std::vector<double>& pattern, double scale, double& phase, std::vector<Vec>& pieces)
{
    double total = 0;
    for (const auto d : pattern) total += std::abs(d) * scale;
    if (!(total > 0)) return;
    // Where in the pattern this starts.
    auto into = std::fmod(phase, total);
    std::size_t index = 0;
    while (into >= std::abs(pattern[index]) * scale && into > 0) {
        into -= std::abs(pattern[index]) * scale;
        index = (index + 1) % pattern.size();
        if (index == 0 && into <= 0) break;
    }
    auto left = std::abs(pattern[index]) * scale - into;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const auto size = length(points[i] - points[i - 1]);
        if (size <= 0) continue;
        const auto along = (points[i] - points[i - 1]) * (1 / size);
        double at = 0;
        while (at < size) {
            const auto step = std::min(left, size - at);
            if (pattern[index] >= 0) {
                pieces.push_back(points[i - 1] + along * at);
                pieces.push_back(points[i - 1] + along * (at + step));
            }
            at += step;
            left -= step;
            if (left <= total * 1e-9) {
                index = (index + 1) % pattern.size();
                left = std::abs(pattern[index]) * scale;
                if (left <= 0 && at >= size) break;
                if (left <= 0) left = total * 1e-9; // a dot
            }
        }
        phase += size;
    }
}

namespace {

// The part of a line within a box, or false.
bool clip(Vec& a, Vec& b, const Box& box)
{
    double low = 0;
    double high = 1;
    const auto d = b - a;
    const auto narrow = [&](double from, double delta, double least, double most) {
        if (delta == 0) return from >= least && from <= most;
        auto s = (least - from) / delta;
        auto t = (most - from) / delta;
        if (s > t) std::swap(s, t);
        low = std::max(low, s);
        high = std::min(high, t);
        return low <= high;
    };
    if (!narrow(a.x, d.x, box.minX, box.maxX) || !narrow(a.y, d.y, box.minY, box.maxY)) return false;
    b = a + d * high;
    a = a + d * low;
    return true;
}

void clipTriangles(std::vector<Vec>& triangles, const Box& box)
{
    std::vector<Vec> result;
    std::vector<Vec> shape;
    std::vector<Vec> next;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        shape.assign(triangles.begin() + static_cast<std::ptrdiff_t>(i), triangles.begin() + static_cast<std::ptrdiff_t>(i) + 3);
        // Cut by each side in turn; `depth` is how far inside it a point is.
        for (int side = 0; side < 4 && !shape.empty(); ++side) {
            const auto depth = [&](Vec p) { return side == 0 ? p.x - box.minX : side == 1 ? box.maxX - p.x : side == 2 ? p.y - box.minY : box.maxY - p.y; };
            next.clear();
            for (std::size_t p = 0; p < shape.size(); ++p) {
                const auto a = shape[p];
                const auto b = shape[(p + 1) % shape.size()];
                const auto da = depth(a);
                const auto db = depth(b);
                if (da >= 0) next.push_back(a);
                if ((da >= 0) != (db >= 0)) next.push_back(a + (b - a) * (da / (da - db)));
            }
            shape.swap(next);
        }
        for (std::size_t p = 1; p + 1 < shape.size(); ++p) result.insert(result.end(), {shape[0], shape[p], shape[p + 1]});
    }
    triangles.swap(result);
}

// Whether a point is in the window an item is seen through.
bool seenAt(const Scene& scene, const Item& item, Vec at)
{
    return item.view < 0 || item.added || scene.document->viewports[static_cast<std::size_t>(item.view)].window.contains(at);
}

double scaleOf(const Scene& scene, std::uint32_t item) { return scaleIn(scene, item < scene.items.size() ? scene.items[item].view : -1); }

} // namespace

double scaleIn(const Scene& scene, const std::int32_t view)
{
    return view < 0 ? scene.scale : scene.document->viewports[static_cast<std::size_t>(view)].scale * scene.modelScale;
}

std::int32_t viewAt(const Scene& scene, const Vec at)
{
    std::int32_t view = -1;
    for (const auto& item : scene.items)
        if (item.view >= 0 && item.view != view && scene.document->viewports[static_cast<std::size_t>(item.view)].window.contains(at)) view = item.view;
    return view;
}

double scaleAt(const Scene& scene, const Vec at) { return scaleIn(scene, viewAt(scene, at)); }

Mesh buildMesh(const Scene& scene, const Shown& shown, const MeshOptions& options)
{
    Mesh mesh;
    mesh.scale = options.scale;
    mesh.region = options.region;
    mesh.origin = {(options.region.minX + options.region.maxX) / 2, (options.region.minY + options.region.maxY) / 2};
    const auto tolerance = options.tolerancePixels / options.scale;
    std::vector<std::uint32_t> lineTriangles;
    std::vector<Vec> points;
    std::vector<Vec> pieces;
    std::vector<Vec> triangles;
    const auto local = [&](Vec p) { return std::pair{static_cast<float>(p.x - mesh.origin.x), static_cast<float>(p.y - mesh.origin.y)}; };

    const Box* window = nullptr; // what the item is seen through
    const auto segment = [&](Vec a, Vec b, float pixels, float units, std::uint32_t rgba) {
        if (window && !clip(a, b, *window)) return;
        auto along = unit(b - a);
        if (along.x == 0 && along.y == 0) along = {1, 0};
        const auto base = static_cast<std::uint32_t>(mesh.corners.size());
        const auto [ax, ay] = local(a);
        const auto [bx, by] = local(b);
        const auto dx = static_cast<float>(along.x);
        const auto dy = static_cast<float>(along.y);
        mesh.corners.push_back({ax, ay, dx, dy, -1, -1, pixels, units, rgba});
        mesh.corners.push_back({ax, ay, dx, dy, 1, -1, pixels, units, rgba});
        mesh.corners.push_back({bx, by, dx, dy, 1, 1, pixels, units, rgba});
        mesh.corners.push_back({bx, by, dx, dy, -1, 1, pixels, units, rgba});
        for (const auto corner : {0u, 1u, 2u, 0u, 2u, 3u}) lineTriangles.push_back(base + corner);
    };
    const auto area = [&](const std::vector<std::vector<Vec>>& loops, std::uint32_t rgba) {
        triangles.clear();
        triangulate(loops, triangles);
        if (window) clipTriangles(triangles, *window);
        for (const auto& p : triangles) {
            const auto [x, y] = local(p);
            mesh.triangles.push_back(static_cast<std::uint32_t>(mesh.corners.size()));
            mesh.corners.push_back({x, y, 0, 0, 0, 0, 0, 0, rgba});
        }
    };

    for (std::size_t index = 0; index < scene.items.size(); ++index) {
        const auto& item = scene.items[index];
        if (!shown.has(item) || !item.box.intersects(options.region)) continue;
        window = item.view >= 0 ? &scene.document->viewports[static_cast<std::size_t>(item.view)].window : nullptr;
        const auto rgba = options.color(item.color);
        // Plain lines are hairlines on screen; only clearly heavier ones look heavier.
        const auto weight = item.lineweight > 0 ? item.lineweight / 100.0 : 0.25;
        const auto pixels = static_cast<float>(options.physicalWidths ? weight * options.millimetresToPixels
                                                                       : std::clamp(weight / 0.3, 1.0, 3.0) * 1.15 * options.lineWidthScale);
        const auto units = static_cast<float>(item.width);
        if ((item.box.width() + item.box.height()) * options.scale < 0.8) {
            segment({item.box.minX, item.box.minY}, {item.box.maxX, item.box.maxY}, pixels, 0, rgba);
            continue;
        }
        const auto& pattern = scene.document->linetypes[static_cast<std::size_t>(std::max(0, item.linetype))].dashes;
        double patternLength = 0;
        for (const auto d : pattern) patternLength += std::abs(d) * static_cast<double>(item.linetypeScale);
        const auto extent = (item.box.width() + item.box.height()) * 2;
        const auto dashed = patternLength * options.scale > 3 && extent / patternLength < 20'000;
        double phase = 0;
        for (auto i = item.first; i < item.first + item.count; ++i) {
            const auto& prim = scene.prims[i];
            switch (prim.kind) {
            case Prim::Kind::Line:
                if (!dashed) {
                    segment(prim.a, prim.b, pixels, units, rgba);
                    break;
                }
                [[fallthrough]];
            case Prim::Kind::Arc:
            case Prim::Kind::Spline:
                points.clear();
                flatten(scene, prim, tolerance, points);
                if (dashed) {
                    pieces.clear();
                    dash(points, pattern, static_cast<double>(item.linetypeScale), phase, pieces);
                    for (std::size_t p = 0; p + 1 < pieces.size(); p += 2) segment(pieces[p], pieces[p + 1], pixels, units, rgba);
                } else {
                    for (std::size_t p = 1; p < points.size(); ++p) segment(points[p - 1], points[p], pixels, units, rgba);
                }
                break;
            case Prim::Kind::Point: segment(prim.a, prim.a, pixels * 2, 0, rgba); break;
            case Prim::Kind::Text: {
                const auto& text = scene.texts[prim.index];
                if (window && !window->contains(text.frame.origin)) break;
                const auto height = text.height * length(text.frame.v) * options.scale;
                if (height >= options.minimumTextPixels) {
                    mesh.texts.push_back(prim.index);
                    mesh.textItems.push_back(static_cast<std::uint32_t>(index));
                } else if (height > 0.6) {
                    // Too small to read: a grey bar where the words are.
                    const auto quad = textQuad(scene, prim);
                    segment((quad[0] + quad[3]) * 0.5, (quad[1] + quad[2]) * 0.5, static_cast<float>(std::max(1.0, height * 0.5)), 0, (rgba & 0x00FFFFFFu) | 0x50000000u);
                }
                break;
            }
            case Prim::Kind::Fill: {
                const auto& fill = scene.fills[prim.index];
                if (fill.pattern.empty()) {
                    area(fill.loops, rgba);
                    break;
                }
                for (const auto& family : fill.pattern) {
                    const Vec along{std::cos(family.angle), std::sin(family.angle)};
                    const Vec square{-along.y, along.x};
                    const auto spacing = dot(family.offset, square);
                    if (std::abs(spacing) * options.scale < 2.5) {
                        // Lines too close to tell apart read as a tint.
                        if (&family == &fill.pattern.front()) area(fill.loops, (rgba & 0x00FFFFFFu) | 0x38000000u);
                        continue;
                    }
                    double low = 1e300;
                    double high = -1e300;
                    for (const auto corner : {Vec{std::max(item.box.minX, options.region.minX), std::max(item.box.minY, options.region.minY)},
                                              Vec{std::min(item.box.maxX, options.region.maxX), std::max(item.box.minY, options.region.minY)},
                                              Vec{std::min(item.box.maxX, options.region.maxX), std::min(item.box.maxY, options.region.maxY)},
                                              Vec{std::max(item.box.minX, options.region.minX), std::min(item.box.maxY, options.region.maxY)}}) {
                        const auto n = dot(corner - family.base, square) / spacing;
                        low = std::min(low, n);
                        high = std::max(high, n);
                    }
                    if (high - low > 20'000) continue;
                    std::vector<double> crossings;
                    for (auto n = std::ceil(low); n <= high; ++n) {
                        const auto base = family.base + family.offset * n;
                        const auto level = dot(base, square);
                        crossings.clear();
                        for (const auto& loop : fill.loops)
                            for (std::size_t p = 0; p < loop.size(); ++p) {
                                const auto a = loop[p];
                                const auto b = loop[(p + 1) % loop.size()];
                                const auto da = dot(a, square) - level;
                                const auto db = dot(b, square) - level;
                                if ((da > 0) == (db > 0)) continue;
                                crossings.push_back(dot(a + (b - a) * (da / (da - db)) - base, along));
                            }
                        std::sort(crossings.begin(), crossings.end());
                        for (std::size_t c = 0; c + 1 < crossings.size(); c += 2) {
                            const auto from = base + along * crossings[c];
                            const auto to = base + along * crossings[c + 1];
                            double whole = 0;
                            for (const auto d : family.dashes) whole += std::abs(d);
                            if (family.dashes.empty() || whole * options.scale < 3 || (crossings[c + 1] - crossings[c]) / whole > 5000) {
                                segment(from, to, pixels, 0, rgba);
                                continue;
                            }
                            auto start = std::fmod(crossings[c], whole);
                            if (start < 0) start += whole;
                            points = {from, to};
                            pieces.clear();
                            dash(points, family.dashes, 1, start, pieces);
                            for (std::size_t p = 0; p + 1 < pieces.size(); p += 2) segment(pieces[p], pieces[p + 1], pixels, 0, rgba);
                        }
                    }
                }
                break;
            }
            case Prim::Kind::Insert: break;
            }
        }
    }
    mesh.triangles.insert(mesh.triangles.end(), lineTriangles.begin(), lineTriangles.end());
    return mesh;
}

// --- under the pointer ------------------------------------------------------------------------

Vec nearestOn(const Scene& scene, const Prim& prim, Vec at)
{
    if (prim.kind == Prim::Kind::Line) return nearestOnSegment(prim.a, prim.b, at);
    if (prim.kind == Prim::Kind::Arc && circular(prim)) {
        const auto t = arcParameter(prim, at);
        if (onArc(prim, t, 0)) return prim.at(t);
        const auto start = primStart(scene, prim);
        const auto end = primEnd(scene, prim);
        return length(at - start) < length(at - end) ? start : end;
    }
    if (!drawn(prim)) return prim.a;
    // The nearest of some samples, then closed in on.
    const auto* curve = prim.kind == Prim::Kind::Spline ? &scene.splines[prim.index] : nullptr;
    const auto from = curve ? curve->first() : prim.t0;
    const auto to = curve ? curve->last() : prim.t0 + prim.sweep;
    const auto point = [&](double t) { return curve ? curve->at(t) : prim.at(t); };
    const auto steps = curve ? static_cast<int>(std::min<std::size_t>(curve->points.size() * 8, 2000)) : 96;
    auto best = 0;
    auto bestDistance = 1e300;
    for (int i = 0; i <= steps; ++i) {
        const auto d = length(point(from + (to - from) * i / steps) - at);
        if (d < bestDistance) {
            bestDistance = d;
            best = i;
        }
    }
    auto low = from + (to - from) * std::max(0, best - 1) / steps;
    auto high = from + (to - from) * std::min(steps, best + 1) / steps;
    for (int i = 0; i < 60; ++i) {
        const auto m1 = low + (high - low) / 3;
        const auto m2 = high - (high - low) / 3;
        if (length(point(m1) - at) < length(point(m2) - at)) high = m2;
        else low = m1;
    }
    return point((low + high) / 2);
}

std::optional<Hit> pick(const Scene& scene, const Shown& shown, Vec at, double tolerance, bool hatching)
{
    std::optional<Hit> best;
    double bestScore = 0;
    std::optional<Hit> under; // a fill: taken only where there is nothing on it
    const Box near{at.x - tolerance, at.y - tolerance, at.x + tolerance, at.y + tolerance};
    for (std::size_t i = 0; i < scene.items.size(); ++i) {
        const auto& item = scene.items[i];
        if ((item.hatching && !hatching) || !item.box.intersects(near) || !shown.has(item) || !seenAt(scene, item, at)) continue;
        for (auto p = item.first; p < item.first + item.count; ++p) {
            const auto& prim = scene.prims[p];
            if (prim.kind == Prim::Kind::Fill) {
                bool in = false;
                for (const auto& loop : scene.fills[prim.index].loops) in ^= inside(loop, at);
                if (in) under = Hit{static_cast<std::uint32_t>(i), p, at, 0};
                continue;
            }
            if (prim.kind == Prim::Kind::Text) {
                // Anywhere among the words, or just beside them: a line has to be nearer than that.
                // Of two texts, the one on top.
                const auto distance = distanceTo(textQuad(scene, prim), at);
                const auto score = tolerance * 0.6 + distance;
                if (distance <= tolerance * 0.3 && (!best || score <= bestScore)) {
                    best = Hit{static_cast<std::uint32_t>(i), p, at, score};
                    bestScore = score;
                }
                continue;
            }
            if (!primBox(scene, prim).intersects(near)) continue;
            const auto on = nearestOn(scene, prim, at);
            const auto distance = std::max(0.0, length(on - at) - item.width / 2);
            // Hatching and leaders end on a circle; who clicks there means the circle.
            const auto whole = prim.kind == Prim::Kind::Arc && std::abs(prim.sweep) >= 2 * kPi - 1e-9;
            const auto score = distance - (whole ? tolerance * 0.3 : 0);
            if (distance <= tolerance && (!best || score <= bestScore)) {
                best = Hit{static_cast<std::uint32_t>(i), p, on, distance};
                bestScore = score;
            }
        }
    }
    return best ? best : under;
}

std::vector<std::uint32_t> pickBox(const Scene& scene, const Shown& shown, const Box& box, bool touching)
{
    // 0 nothing of it met yet, 1 taken, 2 partly outside
    std::vector<char> state(scene.entityBoxes.size(), 0);
    std::vector<Vec> points;
    for (const auto& item : scene.items) {
        if (!shown.has(item)) continue;
        auto& s = state[item.entity];
        if (box.contains(item.box)) {
            if (s == 0) s = 1;
            continue;
        }
        if (!touching) {
            s = 2;
            continue;
        }
        if (s == 1 || !box.intersects(item.box)) continue;
        for (auto p = item.first; p < item.first + item.count && s != 1; ++p) {
            const auto& prim = scene.prims[p];
            if (!drawn(prim)) {
                if (primBox(scene, prim).intersects(box)) s = 1;
                continue;
            }
            points.clear();
            flatten(scene, prim, std::max(item.box.width(), item.box.height()) / 500, points);
            for (std::size_t i = 1; i < points.size() && s != 1; ++i) {
                // Clip the piece to the box: anything left touches it.
                auto from = points[i - 1];
                auto to = points[i];
                if (clip(from, to, box)) s = 1;
            }
        }
    }
    std::vector<std::uint32_t> result;
    for (std::size_t i = 0; i < state.size(); ++i)
        if (state[i] == 1) result.push_back(static_cast<std::uint32_t>(i));
    return result;
}

void intersections(const Scene& scene, const Prim& a, const Prim& b, std::vector<Vec>& out)
{
    const auto isLine = [](const Prim& p) { return p.kind == Prim::Kind::Line; };
    const auto isArc = [](const Prim& p) { return p.kind == Prim::Kind::Arc && circular(p); };
    if (isLine(a) && isLine(b)) {
        const auto da = a.b - a.a;
        const auto db = b.b - b.a;
        const auto det = cross(da, db);
        if (std::abs(det) <= 1e-9 * length(da) * length(db)) return;
        const auto s = cross(b.a - a.a, db) / det;
        const auto t = cross(b.a - a.a, da) / det;
        const auto slackA = 1e-7;
        if (s >= -slackA && s <= 1 + slackA && t >= -slackA && t <= 1 + slackA) out.push_back(a.a + da * s);
        return;
    }
    if (isArc(a) && isLine(b)) {
        intersections(scene, b, a, out);
        return;
    }
    if (isLine(a) && isArc(b)) {
        const auto d = a.b - a.a;
        const auto f = a.a - b.a;
        const auto radius = length(b.u);
        const auto qa = dot(d, d);
        const auto qb = 2 * dot(f, d);
        const auto qc = dot(f, f) - radius * radius;
        auto root = qb * qb - 4 * qa * qc;
        if (qa <= 0 || root < -1e-9 * qb * qb) return;
        root = std::sqrt(std::max(0.0, root));
        for (const auto s : {(-qb - root) / (2 * qa), (-qb + root) / (2 * qa)}) {
            if (s < -1e-7 || s > 1 + 1e-7) continue;
            const auto p = a.a + d * s;
            if (onArc(b, arcParameter(b, p), 1e-7)) out.push_back(p);
            if (root == 0) break;
        }
        return;
    }
    if (isArc(a) && isArc(b)) {
        const auto d = b.a - a.a;
        const auto size = length(d);
        const auto ra = length(a.u);
        const auto rb = length(b.u);
        if (size < 1e-12 || size > (ra + rb) * (1 + 1e-9) || size < std::abs(ra - rb) * (1 - 1e-9)) return;
        const auto along = (size * size + ra * ra - rb * rb) / (2 * size);
        const auto up = std::sqrt(std::max(0.0, ra * ra - along * along));
        const auto n = d * (1 / size);
        for (const auto side : {1.0, -1.0}) {
            const auto p = a.a + n * along + Vec{-n.y, n.x} * (up * side);
            if (onArc(a, arcParameter(a, p), 1e-7) && onArc(b, arcParameter(b, p), 1e-7)) out.push_back(p);
            if (up <= 1e-9 * ra) break;
        }
    }
}

Snap snap(const Scene& scene, const Shown& shown, Vec at, double tolerance, bool onLines)
{
    Snap best;
    auto bestScore = 1e300;
    const auto offer = [&](SnapKind kind, Vec p, double handicap, std::size_t item, std::uint32_t prim) {
        const auto distance = length(p - at);
        if (distance > tolerance || distance * handicap >= bestScore) return;
        bestScore = distance * handicap;
        best = {kind, p, static_cast<std::uint32_t>(item), prim};
    };
    struct Near {
        std::uint32_t item, prim;
        double distance;
    };
    std::vector<Near> near;
    const Box window{at.x - tolerance, at.y - tolerance, at.x + tolerance, at.y + tolerance};
    for (std::size_t i = 0; i < scene.items.size(); ++i) {
        const auto& item = scene.items[i];
        if (item.hatching || !item.box.intersects(window) || !shown.has(item) || !seenAt(scene, item, at)) continue;
        for (auto p = item.first; p < item.first + item.count; ++p) {
            const auto& prim = scene.prims[p];
            if (prim.kind == Prim::Kind::Point) offer(SnapKind::End, prim.a, 1, i, p);
            if (!drawn(prim)) continue;
            if (prim.kind == Prim::Kind::Arc) offer(SnapKind::Centre, prim.a, 1.1, i, p);
            if (!primBox(scene, prim).intersects(window)) continue;
            if (!(prim.kind == Prim::Kind::Arc && std::abs(prim.sweep) >= 2 * kPi - 1e-9)) {
                offer(SnapKind::End, primStart(scene, prim), 1, i, p);
                offer(SnapKind::End, primEnd(scene, prim), 1, i, p);
                if (prim.kind == Prim::Kind::Line) offer(SnapKind::Middle, (prim.a + prim.b) * 0.5, 1.3, i, p);
                if (prim.kind == Prim::Kind::Arc) offer(SnapKind::Middle, prim.at(prim.t0 + prim.sweep / 2), 1.3, i, p);
            } else {
                // A whole circle's four sides stand for its middles.
                for (int q = 0; q < 4; ++q) offer(SnapKind::Middle, prim.at(q * kPi / 2), 1.5, i, p);
            }
            const auto distance = length(nearestOn(scene, prim, at) - at);
            if (distance <= tolerance && near.size() < 24) near.push_back({static_cast<std::uint32_t>(i), p, distance});
        }
    }
    std::vector<Vec> crossings;
    for (std::size_t i = 0; i < near.size(); ++i)
        for (std::size_t j = i + 1; j < near.size(); ++j) {
            crossings.clear();
            intersections(scene, scene.prims[near[i].prim], scene.prims[near[j].prim], crossings);
            for (const auto& p : crossings) offer(SnapKind::Intersection, p, 1.05, near[i].item, near[i].prim);
        }
    if (best.kind == SnapKind::None && onLines && !near.empty()) {
        const auto nearest = std::min_element(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.distance < b.distance; });
        best = {SnapKind::On, nearestOn(scene, scene.prims[nearest->prim], at), nearest->item, nearest->prim};
    }
    return best;
}

// --- measuring --------------------------------------------------------------------------------

Target targetOf(Vec point, const double scale)
{
    Target target;
    target.kind = Target::Kind::Point;
    target.at = point;
    target.scale = scale;
    return target;
}

Target targetOf(const Scene& scene, const Hit& hit)
{
    Target target;
    const auto& prim = scene.prims[hit.prim];
    target.at = hit.at;
    target.item = hit.item;
    target.scale = scaleOf(scene, hit.item);
    target.prim = hit.prim;
    if (prim.kind == Prim::Kind::Line) {
        target.kind = Target::Kind::Line;
        target.a = prim.a;
        target.b = prim.b;
    } else if (prim.kind == Prim::Kind::Arc && circular(prim)) {
        target.kind = Target::Kind::Circle;
        target.centre = prim.a;
        target.radius = length(prim.u);
    } else if (drawn(prim)) {
        target.kind = Target::Kind::Curve;
    }
    return target;
}

namespace {

Measurement measureOnPage(const Scene& scene, const Target& target)
{
    Measurement m;
    if (target.kind == Target::Kind::None || target.kind == Target::Kind::Point) return m;
    const auto& item = scene.items[target.item];
    const auto& prim = scene.prims[target.prim];
    m.valid = true;
    if (target.kind == Target::Kind::Line) {
        const auto d = target.b - target.a;
        m.main = {"Length", Quantity::Length, length(d)};
        m.details = {{"ΔX", Quantity::Length, std::abs(d.x)}, {"ΔY", Quantity::Length, std::abs(d.y)}};
        auto angle = std::atan2(d.y, d.x);
        if (angle < 0) angle += kPi;
        if (angle >= kPi - 1e-12) angle = 0;
        m.details.push_back({"Angle to X", Quantity::Angle, angle});
        m.mark = Measurement::Mark::Distance;
        m.from = target.a;
        m.to = target.b;
    } else if (target.kind == Target::Kind::Circle) {
        const auto whole = std::abs(prim.sweep) >= 2 * kPi - 1e-9;
        m.main = whole ? Value{"Diameter", Quantity::Length, target.radius * 2} : Value{"Radius", Quantity::Length, target.radius};
        m.details.push_back(whole ? Value{"Radius", Quantity::Length, target.radius} : Value{"Diameter", Quantity::Length, target.radius * 2});
        m.details.push_back({whole ? std::string_view("Circumference") : std::string_view("Arc length"), Quantity::Length, primLength(scene, prim)});
        if (!whole) m.details.push_back({"Arc angle", Quantity::Angle, std::abs(prim.sweep)});
        m.mark = Measurement::Mark::Radius;
        const auto out = unit(target.at - target.centre) * target.radius;
        m.from = whole ? target.centre - out : target.centre;
        m.to = target.centre + out;
    } else {
        m.main = {"Length", Quantity::Length, primLength(scene, prim)};
        m.mark = Measurement::Mark::Label;
        m.from = m.to = target.at;
    }
    if (item.count > 1) {
        double total = 0;
        for (auto p = item.first; p < item.first + item.count; ++p) total += primLength(scene, scene.prims[p]);
        m.details.push_back({item.closed ? std::string_view("Whole perimeter") : std::string_view("Whole length"), Quantity::Length, total});
    }
    return m;
}

Measurement measureOnPage(const Target& first, const Target& second)
{
    using Kind = Target::Kind;
    Measurement m;
    if (first.kind == Kind::None || second.kind == Kind::None) return m;
    const auto between = [&](Vec from, Vec to, std::string_view label) {
        m.valid = true;
        m.main = {label, Quantity::Length, length(to - from)};
        m.details = {{"ΔX", Quantity::Length, std::abs(to.x - from.x)}, {"ΔY", Quantity::Length, std::abs(to.y - from.y)}};
        m.mark = Measurement::Mark::Distance;
        m.from = from;
        m.to = to;
    };
    const auto foot = [](const Target& line, Vec p) {
        const auto along = unit(line.b - line.a);
        return line.a + along * dot(p - line.a, along);
    };
    const auto pointOf = [](const Target& t) { return t.kind == Kind::Circle ? t.centre : t.at; };
    if (first.kind == Kind::Line && second.kind == Kind::Line) {
        const auto da = unit(first.b - first.a);
        const auto db = unit(second.b - second.a);
        const auto turn = std::abs(cross(da, db));
        // Within a hundredth of a degree is parallel: closer than any drawing means.
        if (turn < 1.75e-4) {
            between(first.at, foot(second, first.at), "Distance");
            return m;
        }
        m.valid = true;
        const auto corner = first.a + (first.b - first.a) * (cross(second.a - first.a, second.b - second.a) / cross(first.b - first.a, second.b - second.a));
        // The angle of the corner the two clicks are in.
        auto ra = first.at - corner;
        auto rb = second.at - corner;
        if (length(ra) < 1e-9) ra = da;
        if (length(rb) < 1e-9) rb = db;
        const auto angle = std::atan2(std::abs(cross(ra, rb)), dot(ra, rb));
        m.main = {"Angle", Quantity::Angle, angle};
        m.details = {{"Other side", Quantity::Angle, kPi - angle}};
        m.mark = Measurement::Mark::Angle;
        m.corner = corner;
        m.from = first.at;
        m.to = second.at;
        return m;
    }
    if (first.kind == Kind::Line || second.kind == Kind::Line) {
        const auto& line = first.kind == Kind::Line ? first : second;
        const auto& other = first.kind == Kind::Line ? second : first;
        const auto p = pointOf(other);
        between(p, foot(line, p), other.kind == Kind::Circle ? "Centre to line" : "Distance");
        if (other.kind == Kind::Circle) m.details.push_back({"Gap", Quantity::Length, std::max(0.0, m.main.value - other.radius)});
        return m;
    }
    const auto circles = first.kind == Kind::Circle && second.kind == Kind::Circle;
    between(pointOf(first), pointOf(second), circles ? "Centre to centre" : "Distance");
    if (circles) {
        if (m.main.value < 1e-9 * (first.radius + second.radius)) {
            // One inside the other on one centre: what matters is the wall between them.
            m.main = {"Wall", Quantity::Length, std::abs(first.radius - second.radius)};
            m.details = {};
            const auto out = unit(first.at - first.centre);
            m.from = first.centre + out * first.radius;
            m.to = first.centre + out * second.radius;
        } else if (m.main.value > first.radius + second.radius) {
            m.details.push_back({"Gap", Quantity::Length, m.main.value - first.radius - second.radius});
        }
    }
    return m;
}

// From what it is on the sheet to what it is.
Measurement real(Measurement m, const double scale)
{
    const auto resize = [scale](Value& value) {
        if (value.quantity == Quantity::Length) value.value /= scale;
        if (value.quantity == Quantity::Area) value.value /= scale * scale;
    };
    resize(m.main);
    for (auto& detail : m.details) resize(detail);
    return m;
}

} // namespace

Measurement measure(const Scene& scene, const Target& target) { return real(measureOnPage(scene, target), target.scale); }

Measurement measure(const Target& first, const Target& second)
{
    auto m = measureOnPage(first, second);
    if (std::abs(first.scale - second.scale) <= 1e-9 * first.scale) return real(std::move(m), first.scale);
    m.onSheet = m.main.quantity == Quantity::Length;
    return m;
}

} // namespace loupe::sheet
