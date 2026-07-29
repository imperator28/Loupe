#pragma once

#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_TShape.hxx>

#include <cstddef>
#include <unordered_map>

namespace loupe::inspection {

// Remembers exact face areas, in square source units, for one imported document.
//
// Integrating a trimmed surface is the most expensive step of an import, and the
// result depends only on the CAD face: not on tessellation quality, and not on
// where an occurrence is placed, because placements are rigid. Entries are
// therefore keyed by the underlying TShape, so refinement, mass properties and
// repeated occurrences all reuse the first result.
//
// Not thread-safe: use one instance per import thread.
class FaceAreaCache final {
public:
    [[nodiscard]] double area(const TopoDS_Face& face);

    // Counts a face once per appearance in the shape, exactly as
    // BRepGProp::SurfaceProperties does for a whole shape by default.
    [[nodiscard]] double totalArea(const TopoDS_Shape& shape);

    // Number of distinct faces integrated so far.
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

private:
    struct Entry final {
        occ::handle<TopoDS_TShape> keepAlive; // keeps the key address from being reused
        double area{};
    };

    std::unordered_map<const TopoDS_TShape*, Entry> entries_;
};

} // namespace loupe::inspection
