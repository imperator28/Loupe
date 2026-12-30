#pragma once

#include <Quantity_Color.hxx>
#include <Standard_Handle.hxx>
#include <TDF_Label.hxx>
#include <TopoDS_Shape.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

// Carrying colours into a written STEP file: the ones the source file has, and the ones the
// user set in Loupe, which stand in for them.
namespace loupe::exporting {

// The colours the user set, by snapshot node id, as sRGB "#RRGGBB". Display-only automatic
// colours are never in here. One covers the whole part (or solid), faces included, as it does
// on screen.
using ColorOverrides = std::unordered_map<std::string, std::string>;

namespace detail {

// Nothing when it is not "#RRGGBB".
[[nodiscard]] std::optional<Quantity_Color> colorFromHex(const std::string& hex);

// The override for a node, when there is a usable one.
[[nodiscard]] std::optional<Quantity_Color> overrideFor(const ColorOverrides& overrides, const std::string& nodeId);

// Copies one label's own colours of every type; those it lacks are left as they are.
void copyLabelColors(const TDF_Label& from, const TDF_Label& to, const occ::handle<XCAFDoc_ColorTool>& targetColors);

// Where the sub-shapes of one shape are in a copy of it. Copying, scaling and placing build new
// topology but keep its order, so a face is found again by its position. Finds nothing when the
// two do not have the same structure.
class ShapeCounterparts final {
public:
    ShapeCounterparts(const TopoDS_Shape& source, const TopoDS_Shape& target);
    ~ShapeCounterparts();
    ShapeCounterparts(const ShapeCounterparts&) = delete;
    ShapeCounterparts& operator=(const ShapeCounterparts&) = delete;

    // Null when `sub` is not part of the source shape.
    [[nodiscard]] TopoDS_Shape find(const TopoDS_Shape& sub) const;

private:
    struct Maps;
    std::unique_ptr<Maps> maps_;
};

// Copies the face, edge and solid colours of `definition` onto `target`, a copy of `source`
// (the definition's shape or a solid of it) that is the shape of `targetLabel` or lies in it.
// What lies in one of `repainted` (solids of `source`) is left out.
void copySubShapeColors(const TDF_Label& definition, const TopoDS_Shape& source, const TopoDS_Shape& target,
                        const TDF_Label& targetLabel, const occ::handle<XCAFDoc_ShapeTool>& targetShapes,
                        const occ::handle<XCAFDoc_ColorTool>& targetColors, const std::vector<TopoDS_Shape>& repainted);

// Colours `shape`, which is the shape of `label` or lies in it.
void paint(const TDF_Label& label, const TopoDS_Shape& shape, const Quantity_Color& color,
           const occ::handle<XCAFDoc_ShapeTool>& shapes, const occ::handle<XCAFDoc_ColorTool>& colors);

} // namespace detail
} // namespace loupe::exporting
