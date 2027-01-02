#include "core/export/ShapeColors.h"

#include <NCollection_Sequence.hxx>
#include <Quantity_ColorRGBA.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <algorithm>
#include <cctype>

namespace loupe::exporting::detail {

std::optional<Quantity_Color> colorFromHex(const std::string& hex)
{
    if (hex.size() != 7 || hex.front() != '#'
        || !std::all_of(hex.begin() + 1, hex.end(), [](const unsigned char digit) { return std::isxdigit(digit) != 0; }))
        return std::nullopt;
    const auto channel = [&hex](const std::size_t at) { return std::stoi(hex.substr(at, 2), nullptr, 16) / 255.0; };
    // Quantity_Color holds linear RGB; the hex the user picked is sRGB.
    return Quantity_Color(channel(1), channel(3), channel(5), Quantity_TOC_sRGB);
}

std::optional<Quantity_Color> overrideFor(const ColorOverrides& overrides, const std::string& nodeId)
{
    const auto found = overrides.find(nodeId);
    return found == overrides.end() ? std::nullopt : colorFromHex(found->second);
}

void copyLabelColors(const TDF_Label& from, const TDF_Label& to, const occ::handle<XCAFDoc_ColorTool>& targetColors)
{
    for (const auto type : {XCAFDoc_ColorGen, XCAFDoc_ColorSurf, XCAFDoc_ColorCurv}) {
        Quantity_ColorRGBA color;
        if (XCAFDoc_ColorTool::GetColor(from, type, color)) targetColors->SetColor(to, color, type);
    }
}

struct ShapeCounterparts::Maps final {
    TopTools_IndexedMapOfShape source;
    TopTools_IndexedMapOfShape target;
};

ShapeCounterparts::ShapeCounterparts(const TopoDS_Shape& source, const TopoDS_Shape& target)
    : maps_(std::make_unique<Maps>())
{
    TopExp::MapShapes(source, maps_->source);
    TopExp::MapShapes(target, maps_->target);
    if (maps_->source.Extent() != maps_->target.Extent()) maps_->source.Clear();
}

ShapeCounterparts::~ShapeCounterparts() = default;

TopoDS_Shape ShapeCounterparts::find(const TopoDS_Shape& sub) const
{
    const int index = maps_->source.FindIndex(sub);
    if (index == 0) return {};
    const auto& found = maps_->target.FindKey(index);
    return found.ShapeType() == sub.ShapeType() ? found : TopoDS_Shape{};
}

void copySubShapeColors(const TDF_Label& definition, const TopoDS_Shape& source, const TopoDS_Shape& target,
                        const TDF_Label& targetLabel, const occ::handle<XCAFDoc_ShapeTool>& targetShapes,
                        const occ::handle<XCAFDoc_ColorTool>& targetColors, const std::vector<TopoDS_Shape>& repainted)
{
    NCollection_Sequence<TDF_Label> subShapes;
    XCAFDoc_ShapeTool::GetSubShapes(definition, subShapes);
    if (subShapes.IsEmpty()) return;
    TopTools_IndexedMapOfShape covered;
    for (const auto& solid : repainted) TopExp::MapShapes(solid, covered);
    const ShapeCounterparts counterparts(source, target);
    for (int index = 1; index <= subShapes.Length(); ++index) {
        const auto& from = subShapes.Value(index);
        const auto shape = XCAFDoc_ShapeTool::GetShape(from);
        if (covered.Contains(shape)) continue;
        const auto counterpart = counterparts.find(shape);
        if (counterpart.IsNull()) continue;
        // A lone solid taken out of a multi-body part is the written shape itself.
        const auto to = counterpart.IsSame(XCAFDoc_ShapeTool::GetShape(targetLabel))
            ? targetLabel : targetShapes->AddSubShape(targetLabel, counterpart);
        if (!to.IsNull()) copyLabelColors(from, to, targetColors);
    }
}

void paint(const TDF_Label& label, const TopoDS_Shape& shape, const Quantity_Color& color,
           const occ::handle<XCAFDoc_ShapeTool>& shapes, const occ::handle<XCAFDoc_ColorTool>& colors)
{
    if (shape.IsSame(XCAFDoc_ShapeTool::GetShape(label))) {
        colors->SetColor(label, color, XCAFDoc_ColorGen);
        return;
    }
    // STEP has no item for a compound inside a part to hang a colour on, so what it bundles
    // is coloured instead.
    for (const auto type : {TopAbs_SOLID, TopAbs_SHELL, TopAbs_FACE}) {
        bool painted = false;
        for (TopExp_Explorer explorer(shape, type); explorer.More(); explorer.Next()) {
            const auto sub = shapes->AddSubShape(label, explorer.Current());
            if (sub.IsNull()) continue;
            colors->SetColor(sub, color, XCAFDoc_ColorGen);
            painted = true;
        }
        if (painted) return;
    }
}

} // namespace loupe::exporting::detail
