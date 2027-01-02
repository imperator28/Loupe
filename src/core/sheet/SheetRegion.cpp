#include "core/sheet/SheetScene.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>

// The closed shape around a point: the drawn edges, cut where they meet, walked as the faces
// of a plane map. Areas are exact for lines and arcs, not those of the polygons drawn.
namespace loupe::sheet {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr std::size_t kMaximumEdges = 400'000;
constexpr std::size_t kMaximumCutEdges = 60'000;

struct Edge final {
    Prim prim;
    std::uint32_t from{};
    std::uint32_t to{};
    bool bridge{false}; // closes a gap, to see what would
};

struct Face final {
    double area{};
    double perimeter{};
    std::uint32_t component{};
    bool bridged{false};
    std::vector<std::uint32_t> halves;
    std::vector<Vec> polygon;
    Box box;
};

bool inside(const std::vector<Vec>& loop, Vec p)
{
    bool in = false;
    for (std::size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++)
        if ((loop[i].y > p.y) != (loop[j].y > p.y) && p.x < (loop[j].x - loop[i].x) * (p.y - loop[i].y) / (loop[j].y - loop[i].y) + loop[i].x) in = !in;
    return in;
}

class Map final {
public:
    Map(const Scene& scene, double tolerance)
        : s_(scene)
        , tolerance_(tolerance)
    {
    }
    std::vector<Edge> edges;
    std::vector<Vec> nodes;

    void add(const Prim& prim, bool bridge = false)
    {
        Edge edge;
        edge.prim = prim;
        edge.bridge = bridge;
        const auto start = primStart(s_, prim);
        const auto end = primEnd(s_, prim);
        edge.from = node(start);
        edge.to = node(end);
        // Nothing, or a stub shorter than the joints are wide.
        if (edge.from == edge.to && primLength(s_, prim) <= tolerance_ * 4) return;
        edges.push_back(edge);
    }

    std::vector<Face> faces()
    {
        // Half-edge 2e runs along edge e, 2e + 1 back.
        const auto half = edges.size() * 2;
        std::vector<std::vector<std::uint32_t>> out(nodes.size());
        for (std::uint32_t h = 0; h < half; ++h) out[origin(h)].push_back(h);
        std::vector<double> angle(half);
        for (std::uint32_t h = 0; h < half; ++h) angle[h] = heading(h);
        std::vector<std::uint32_t> place(half);
        for (auto& around : out) {
            std::sort(around.begin(), around.end(), [&](auto a, auto b) { return angle[a] < angle[b]; });
            for (std::uint32_t i = 0; i < around.size(); ++i) place[around[i]] = i;
        }
        std::vector<std::uint32_t> group(nodes.size());
        for (std::uint32_t i = 0; i < group.size(); ++i) group[i] = i;
        const auto root = [&](std::uint32_t n) {
            while (group[n] != n) n = group[n] = group[group[n]];
            return n;
        };
        for (const auto& edge : edges) group[root(edge.from)] = root(edge.to);

        std::vector<char> used(half, 0);
        std::vector<Face> result;
        for (std::uint32_t first = 0; first < half; ++first) {
            if (used[first]) continue;
            Face face;
            face.component = root(origin(first));
            auto h = first;
            while (!used[h]) {
                used[h] = 1;
                face.halves.push_back(h);
                const auto& edge = edges[h / 2];
                const auto size = primLength(s_, edge.prim);
                face.perimeter += size;
                face.area += (h % 2 ? -1 : 1) * swept(edge.prim);
                face.bridged = face.bridged || edge.bridge;
                // At the far end, the next edge clockwise from the way back.
                const auto back = h ^ 1u;
                const auto& around = out[origin(back)];
                h = around[(place[back] + around.size() - 1) % around.size()];
            }
            result.push_back(std::move(face));
        }
        return result;
    }

    void trace(Face& face) const
    {
        std::vector<Vec> points;
        for (const auto h : face.halves) {
            points.clear();
            const auto& prim = edges[h / 2].prim;
            const auto box = primBox(s_, prim);
            flatten(s_, prim, std::max(box.width(), box.height()) / 2000 + 1e-12, points);
            if (h % 2) std::reverse(points.begin(), points.end());
            face.polygon.insert(face.polygon.end(), points.begin(), points.end() - 1);
        }
        for (const auto& p : face.polygon) face.box.add(p);
    }

    [[nodiscard]] std::vector<std::uint32_t> looseEnds() const
    {
        std::vector<int> degree(nodes.size(), 0);
        for (const auto& edge : edges) {
            ++degree[edge.from];
            ++degree[edge.to];
        }
        std::vector<std::uint32_t> ends;
        for (std::uint32_t i = 0; i < degree.size(); ++i)
            if (degree[i] == 1) ends.push_back(i);
        return ends;
    }

private:
    const Scene& s_;
    double tolerance_;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> cells_;

    static std::uint64_t key(std::int64_t x, std::int64_t y)
    {
        return static_cast<std::uint64_t>(x) * 0x9E3779B97F4A7C15ull ^ static_cast<std::uint64_t>(y) * 0xC2B2AE3D27D4EB4Full;
    }
    std::uint32_t node(Vec p)
    {
        const auto cell = tolerance_ * 2;
        const auto x = static_cast<std::int64_t>(std::floor(p.x / cell));
        const auto y = static_cast<std::int64_t>(std::floor(p.y / cell));
        for (auto i = x - 1; i <= x + 1; ++i)
            for (auto j = y - 1; j <= y + 1; ++j) {
                const auto it = cells_.find(key(i, j));
                if (it == cells_.end()) continue;
                for (const auto n : it->second)
                    if (length(nodes[n] - p) <= tolerance_) return n;
            }
        nodes.push_back(p);
        const auto index = static_cast<std::uint32_t>(nodes.size() - 1);
        cells_[key(x, y)].push_back(index);
        return index;
    }
    [[nodiscard]] std::uint32_t origin(std::uint32_t h) const { return h % 2 ? edges[h / 2].to : edges[h / 2].from; }

    // Which way a half-edge leaves, a little along it so that a tangent arc and line differ.
    [[nodiscard]] double heading(std::uint32_t h) const
    {
        const auto& prim = edges[h / 2].prim;
        Vec from;
        Vec to;
        if (prim.kind == Prim::Kind::Line) {
            from = h % 2 ? prim.b : prim.a;
            to = h % 2 ? prim.a : prim.b;
        } else if (prim.kind == Prim::Kind::Arc) {
            const auto step = prim.sweep * std::min(0.02, 0.2 / std::max(0.01, std::abs(prim.sweep)));
            const auto t = h % 2 ? prim.t0 + prim.sweep : prim.t0;
            from = prim.at(t);
            to = prim.at(h % 2 ? t - step : t + step);
        } else {
            const auto& curve = s_.splines[prim.index];
            const auto step = (curve.last() - curve.first()) * 0.002;
            from = curve.at(h % 2 ? curve.last() : curve.first());
            to = curve.at(h % 2 ? curve.last() - step : curve.first() + step);
        }
        return std::atan2(to.y - from.y, to.x - from.x);
    }
    // Twice... half the integral of x dy - y dx along it.
    [[nodiscard]] double swept(const Prim& prim) const
    {
        if (prim.kind == Prim::Kind::Line) return cross(prim.a, prim.b) / 2;
        if (prim.kind == Prim::Kind::Arc)
            return (cross(prim.a, prim.at(prim.t0 + prim.sweep) - prim.at(prim.t0)) + cross(prim.u, prim.v) * prim.sweep) / 2;
        const auto& curve = s_.splines[prim.index];
        const auto steps = static_cast<int>(std::min<std::size_t>(curve.points.size() * 64, 20'000));
        double sum = 0;
        auto before = curve.at(curve.first());
        for (int i = 1; i <= steps; ++i) {
            const auto now = curve.at(curve.first() + (curve.last() - curve.first()) * i / steps);
            sum += cross(before, now) / 2;
            before = now;
        }
        return sum;
    }
};

// An edge cut where others meet it. Splines and ellipses are left whole.
void cut(const Scene& scene, const Prim& prim, std::vector<Vec>& at, double tolerance, std::vector<Prim>& out)
{
    const auto whole = prim.kind == Prim::Kind::Arc && std::abs(prim.sweep) >= 2 * kPi - 1e-9;
    std::vector<double> places;
    const auto size = primLength(scene, prim);
    for (const auto& p : at) {
        double f = 0;
        if (prim.kind == Prim::Kind::Line) {
            f = dot(p - prim.a, prim.b - prim.a) / dot(prim.b - prim.a, prim.b - prim.a);
        } else {
            const auto det = cross(prim.u, prim.v);
            const auto d = p - prim.a;
            auto along = std::atan2(cross(prim.u, d) / det, cross(d, prim.v) / det) - prim.t0;
            if (prim.sweep < 0) along = -along;
            along = std::fmod(along, 2 * kPi);
            if (along < 0) along += 2 * kPi;
            f = along / std::abs(prim.sweep);
        }
        if (whole || (f * size > tolerance && (1 - f) * size > tolerance && f < 1)) places.push_back(f);
    }
    std::sort(places.begin(), places.end());
    places.erase(std::unique(places.begin(), places.end(), [&](double a, double b) { return (b - a) * size <= tolerance; }), places.end());
    if (whole && places.size() > 1 && (1 - places.back() + places.front()) * size <= tolerance) places.pop_back();
    if (places.empty()) {
        out.push_back(prim);
        return;
    }
    const auto piece = [&](double from, double to) {
        auto part = prim;
        if (prim.kind == Prim::Kind::Line) {
            part.a = prim.a + (prim.b - prim.a) * from;
            part.b = prim.a + (prim.b - prim.a) * to;
        } else {
            part.t0 = prim.t0 + prim.sweep * from;
            part.sweep = prim.sweep * (to - from);
        }
        out.push_back(part);
    };
    if (whole) {
        for (std::size_t i = 0; i < places.size(); ++i) piece(places[i], i + 1 < places.size() ? places[i + 1] : places[0] + 1);
        return;
    }
    double from = 0;
    for (const auto f : places) {
        piece(from, f);
        from = f;
    }
    piece(from, 1);
}

Region readRegion(Map& map, Vec at, double smallest)
{
    Region region;
    auto faces = map.faces();
    Face* best = nullptr;
    for (auto& face : faces) {
        if (face.area <= smallest || (best && face.area >= best->area)) continue;
        map.trace(face);
        if (face.box.minX > at.x || face.box.maxX < at.x || face.box.minY > at.y || face.box.maxY < at.y) continue;
        if (inside(face.polygon, at)) best = &face;
    }
    if (!best) return region;
    region.closed = !best->bridged;
    region.area = best->area;
    region.perimeter = best->perimeter;
    region.loops.push_back(best->polygon);
    if (best->bridged)
        for (const auto h : best->halves)
            if (map.edges[h / 2].bridge) region.gaps.emplace_back(map.edges[h / 2].prim.a, map.edges[h / 2].prim.b);
    // Holes: the outlines of whatever lies loose inside it, outermost ones only.
    std::vector<Face*> within;
    for (auto& face : faces) {
        if (face.area >= -smallest || face.component == best->component) continue;
        if (face.polygon.empty()) map.trace(face);
        if (!best->box.contains(face.box) || !inside(best->polygon, face.polygon.front())) continue;
        within.push_back(&face);
    }
    for (const auto* hole : within) {
        const auto nested = std::any_of(within.begin(), within.end(), [&](const Face* other) {
            return other != hole && other->box.contains(hole->box) && -other->area > -hole->area && inside(other->polygon, hole->polygon.front());
        });
        if (nested) continue;
        region.area += hole->area;
        region.perimeter += hole->perimeter;
        ++region.holes;
        region.loops.push_back(hole->polygon);
    }
    return region;
}

} // namespace

Region regionAt(const Scene& scene, const Shown& shown, Vec at)
{
    const auto size = std::max(scene.box.width(), scene.box.height());
    if (!(size > 0)) return {};
    // Drawn corners often miss by a hair; anything closer than this is meant to meet.
    const auto tolerance = size * 2e-6;
    std::vector<Prim> prims;
    std::vector<Box> boxes;
    // On a sheet, within the view it is in, and as big as the real thing.
    std::int32_t view = -1;
    auto scale = scaleIn(scene, -1);
    for (const auto& item : scene.items) {
        if (item.view < 0 || item.view == view) continue;
        const auto& through = scene.document->viewports[static_cast<std::size_t>(item.view)];
        if (!through.window.contains(at)) continue;
        view = item.view;
        scale = scaleIn(scene, view);
    }
    const auto real = [scale](Region found) {
        found.area /= scale * scale;
        found.perimeter /= scale;
        found.scale = scale;
        return found;
    };
    for (const auto& item : scene.items) {
        if (!shown.has(item) || item.annotation || item.view != view) continue;
        // Centre lines and hidden lines are not where a shape ends.
        if (!scene.document->linetypes[static_cast<std::size_t>(std::max(0, item.linetype))].dashes.empty()) continue;
        for (auto p = item.first; p < item.first + item.count; ++p) {
            const auto& prim = scene.prims[p];
            if (prim.kind != Prim::Kind::Line && prim.kind != Prim::Kind::Arc && prim.kind != Prim::Kind::Spline) continue;
            prims.push_back(prim);
            boxes.push_back(primBox(scene, prim).grown(tolerance));
        }
        if (prims.size() > kMaximumEdges) return {};
    }
    Map map(scene, tolerance);
    if (prims.size() <= kMaximumCutEdges) {
        std::vector<std::uint32_t> order(prims.size());
        for (std::uint32_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](auto a, auto b) { return boxes[a].minX < boxes[b].minX; });
        std::vector<std::vector<Vec>> cuts(prims.size());
        std::vector<Vec> met;
        for (std::size_t i = 0; i < order.size(); ++i)
            for (std::size_t j = i + 1; j < order.size() && boxes[order[j]].minX <= boxes[order[i]].maxX; ++j) {
                const auto a = order[i];
                const auto b = order[j];
                if (!boxes[a].intersects(boxes[b])) continue;
                met.clear();
                intersections(scene, prims[a], prims[b], met);
                // An end that stops just short of the other line still meets it.
                for (const auto& [one, other] : {std::pair{a, b}, std::pair{b, a}})
                    for (const auto& end : {primStart(scene, prims[one]), primEnd(scene, prims[one])})
                        if (length(nearestOn(scene, prims[other], end) - end) <= tolerance) cuts[other].push_back(end);
                for (const auto& p : met) {
                    cuts[a].push_back(p);
                    cuts[b].push_back(p);
                }
            }
        std::vector<Prim> parts;
        for (std::size_t i = 0; i < prims.size(); ++i) {
            const auto curved = prims[i].kind == Prim::Kind::Spline;
            if (curved || cuts[i].empty()) parts.push_back(prims[i]);
            else cut(scene, prims[i], cuts[i], tolerance, parts);
        }
        for (const auto& prim : parts) map.add(prim);
    } else {
        for (const auto& prim : prims) map.add(prim);
    }
    const auto smallest = tolerance * tolerance;
    auto region = readRegion(map, at, smallest);

    // Open: join loose ends that nearly meet and look again, to say where the gaps are. Also
    // when a shape around it was found, if a smaller one only just fails to close.
    const auto ends = map.looseEnds();
    if (ends.size() < 2 || ends.size() > 4000) return real(region);
    const auto reach = size * 0.05;
    std::vector<char> joined(ends.size(), 0);
    struct Join {
        double distance;
        std::size_t a, b;
    };
    std::vector<Join> joins;
    for (std::size_t i = 0; i < ends.size(); ++i)
        for (auto j = i + 1; j < ends.size(); ++j) {
            const auto d = length(map.nodes[ends[i]] - map.nodes[ends[j]]);
            if (d <= reach) joins.push_back({d, i, j});
        }
    std::sort(joins.begin(), joins.end(), [](const Join& a, const Join& b) { return a.distance < b.distance; });
    for (const auto& join : joins) {
        if (joined[join.a] || joined[join.b]) continue;
        joined[join.a] = joined[join.b] = 1;
        Prim bridge;
        bridge.a = map.nodes[ends[join.a]];
        bridge.b = map.nodes[ends[join.b]];
        map.add(bridge, true);
    }
    auto bridged = readRegion(map, at, smallest);
    if (!bridged.gaps.empty() && (!region.closed || bridged.area < region.area)) return real(bridged);
    return real(region);
}

} // namespace loupe::sheet
