#include "core/inspection/FaceAreaCache.h"

#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

namespace loupe::inspection {

double FaceAreaCache::area(const TopoDS_Face& face)
{
    if (face.IsNull()) return 0.0;
    const auto* key = face.TShape().get();
    if (const auto found = entries_.find(key); found != entries_.end()) return found->second.area;

    GProp_GProps properties;
    BRepGProp::SurfaceProperties(face, properties);
    const auto area = properties.Mass();
    entries_.emplace(key, Entry{face.TShape(), area});
    return area;
}

double FaceAreaCache::totalArea(const TopoDS_Shape& shape)
{
    double total = 0.0;
    for (TopExp_Explorer explorer(shape, TopAbs_FACE); explorer.More(); explorer.Next()) {
        total += area(TopoDS::Face(explorer.Current()));
    }
    return total;
}

} // namespace loupe::inspection
