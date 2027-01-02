#include "core/import/SameParts.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GeomAbs_CurveType.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Vertex.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <optional>
#include <utility>

namespace loupe::import {
namespace {

// "Bolt:2" is a copy of "Bolt".
std::string withoutCopySuffix(const std::string& name)
{
    const auto colon = name.rfind(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 == name.size()) return name;
    const bool number = std::all_of(name.begin() + static_cast<std::ptrdiff_t>(colon) + 1, name.end(),
                                    [](const unsigned char digit) { return std::isdigit(digit) != 0; });
    return number ? name.substr(0, colon) : name;
}

// A point of the shape and what it is a point of: a vertex, the middle of an edge or face, and
// the kind of curve or surface there.
struct Landmark final {
    int kind{};
    gp_Pnt point;
};

// Enough of a shape to tell it from any other: how many of each thing it has, and where they
// are. Positions, unlike volume and area, also tell a part from its mirror image, and cost
// far less than integrating over the shape.
struct Fingerprint final {
    std::array<int, 4> counts{};   // solids, faces, edges, vertices
    std::vector<Landmark> landmarks;
    double extent{};
};

std::array<int, 4> countsOf(const TopoDS_Shape& shape)
{
    std::array<int, 4> counts{};
    std::size_t at = 0;
    for (const auto type : {TopAbs_SOLID, TopAbs_FACE, TopAbs_EDGE, TopAbs_VERTEX}) {
        TopTools_IndexedMapOfShape map;
        TopExp::MapShapes(shape, type, map);
        counts[at++] = map.Extent();
    }
    return counts;
}

// Nothing when some of the geometry cannot be evaluated, or there is none.
std::optional<Fingerprint> fingerprintOf(const TopoDS_Shape& shape, const std::array<int, 4>& counts)
{
    Fingerprint result;
    result.counts = counts;
    result.landmarks.reserve(static_cast<std::size_t>(counts[1] + counts[2] + counts[3]));
    try {
        TopTools_IndexedMapOfShape vertices;
        TopExp::MapShapes(shape, TopAbs_VERTEX, vertices);
        for (int index = 1; index <= vertices.Extent(); ++index)
            result.landmarks.push_back({0, BRep_Tool::Pnt(TopoDS::Vertex(vertices(index)))});
        TopTools_IndexedMapOfShape edges;
        TopExp::MapShapes(shape, TopAbs_EDGE, edges);
        for (int index = 1; index <= edges.Extent(); ++index) {
            const auto edge = TopoDS::Edge(edges(index));
            if (BRep_Tool::Degenerated(edge)) continue;
            const BRepAdaptor_Curve curve(edge);
            const auto first = curve.FirstParameter();
            const auto last = curve.LastParameter();
            if (Precision::IsInfinite(first) || Precision::IsInfinite(last)) return std::nullopt;
            result.landmarks.push_back({100 + static_cast<int>(curve.GetType()), curve.Value((first + last) / 2.0)});
        }
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(shape, TopAbs_FACE, faces);
        for (int index = 1; index <= faces.Extent(); ++index) {
            const auto face = TopoDS::Face(faces(index));
            double uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
            BRepTools::UVBounds(face, uMin, uMax, vMin, vMax);
            const BRepAdaptor_Surface surface(face, false);
            result.landmarks.push_back({200 + static_cast<int>(surface.GetType()),
                                        surface.Value((uMin + uMax) / 2.0, (vMin + vMax) / 2.0)});
        }
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
    if (result.landmarks.empty()) return std::nullopt;
    gp_XYZ low = result.landmarks.front().point.XYZ();
    gp_XYZ high = low;
    for (const auto& landmark : result.landmarks) {
        for (int axis = 1; axis <= 3; ++axis) {
            const auto value = landmark.point.Coord(axis);
            if (!std::isfinite(value)) return std::nullopt;
            low.SetCoord(axis, std::min(low.Coord(axis), value));
            high.SetCoord(axis, std::max(high.Coord(axis), value));
        }
    }
    result.extent = (high - low).Modulus();
    // Sorted along x, the landmarks near one of another shape are a short run to search.
    std::ranges::sort(result.landmarks, {}, [](const Landmark& landmark) { return landmark.point.X(); });
    return result;
}

// Whether every landmark of one has its own in the other, whatever order they were written in.
bool sameGeometry(const Fingerprint& a, const Fingerprint& b)
{
    if (a.counts != b.counts || a.landmarks.size() != b.landmarks.size()) return false;
    const auto tolerance = std::max(1.0e-6 * std::max(a.extent, b.extent), 1.0e-6);
    if (std::abs(a.extent - b.extent) > 4.0 * tolerance) return false;
    std::vector<bool> taken(b.landmarks.size(), false);
    std::size_t start = 0;
    for (const auto& landmark : a.landmarks) {
        while (start < b.landmarks.size() && b.landmarks[start].point.X() < landmark.point.X() - tolerance) ++start;
        bool found = false;
        for (auto at = start; at < b.landmarks.size() && b.landmarks[at].point.X() <= landmark.point.X() + tolerance; ++at) {
            if (taken[at] || b.landmarks[at].kind != landmark.kind || b.landmarks[at].point.Distance(landmark.point) > tolerance)
                continue;
            taken[at] = true;
            found = true;
            break;
        }
        if (!found) return false;
    }
    return true;
}

} // namespace

std::unordered_map<std::string, std::string> samePartIds(const std::vector<PartDefinition>& definitions)
{
    // Only same-named definitions are looked at closely, so an assembly whose parts all have
    // names of their own costs nothing here.
    std::unordered_map<std::string, std::vector<const PartDefinition*>> byName;
    for (const auto& definition : definitions) byName[withoutCopySuffix(definition.name)].push_back(&definition);

    std::unordered_map<std::string, std::string> result;
    for (const auto& [name, candidates] : byName) {
        if (name.empty() || candidates.size() < 2) continue;
        struct Counted final { const PartDefinition* definition; TopoDS_Shape shape; std::array<int, 4> counts; };
        std::vector<Counted> counted;
        for (const auto* definition : candidates) {
            const auto shape = XCAFDoc_ShapeTool::GetShape(definition->label);
            if (!shape.IsNull()) counted.push_back({definition, shape, countsOf(shape)});
        }
        struct Part final { std::string id; Fingerprint fingerprint; };
        std::vector<Part> parts;
        for (const auto& candidate : counted) {
            const auto alike = std::ranges::count(counted, candidate.counts, &Counted::counts);
            if (alike < 2) continue;
            auto fingerprint = fingerprintOf(candidate.shape, candidate.counts);
            if (!fingerprint) continue;
            const auto known = std::ranges::find_if(parts, [&](const Part& part) { return sameGeometry(part.fingerprint, *fingerprint); });
            if (known == parts.end()) {
                parts.push_back({candidate.definition->id, std::move(*fingerprint)});
                continue;
            }
            result.insert_or_assign(known->id, known->id);
            result.insert_or_assign(candidate.definition->id, known->id);
        }
    }
    return result;
}

} // namespace loupe::import
