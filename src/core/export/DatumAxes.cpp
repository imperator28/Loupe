#include "core/export/DatumAxes.h"

#include <GeomToStep_MakeAxis2Placement3d.hxx>
#include <Interface_InterfaceModel.hxx>
#include <NCollection_HArray1.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <StepGeom_Axis2Placement3d.hxx>
#include <StepData_StepModel.hxx>
#include <StepRepr_ConstructiveGeometryRepresentation.hxx>
#include <StepRepr_ConstructiveGeometryRepresentationRelationship.hxx>
#include <StepRepr_RepresentationItem.hxx>
#include <StepRepr_ShapeRepresentationRelationshipWithTransformation.hxx>
#include <StepShape_ShapeDefinitionRepresentation.hxx>
#include <TCollection_HAsciiString.hxx>
#include <gp_Ax2.hxx>

#include <algorithm>
#include <stdexcept>
#include <vector>

namespace loupe::exporting::detail {

void addDatumAxes(STEPCAFControl_Writer& writer, const AssemblyStructure& structure, const units::LengthUnit outputUnit)
{
    const auto model = writer.ChangeWriter().Model();
    // The top product's representation: of those that define a product, the one that no
    // other places. Each component's own is placed by a relationship naming it first.
    std::vector<occ::handle<StepRepr_Representation>> placed;
    std::vector<occ::handle<StepRepr_Representation>> defining;
    for (int index = 1; index <= model->NbEntities(); ++index) {
        const auto entity = model->Value(index);
        if (const auto relation = occ::down_cast<StepRepr_ShapeRepresentationRelationshipWithTransformation>(entity); !relation.IsNull())
            placed.push_back(relation->Rep1());
        else if (const auto shape = occ::down_cast<StepShape_ShapeDefinitionRepresentation>(entity); !shape.IsNull())
            defining.push_back(shape->UsedRepresentation());
    }
    const auto top = std::ranges::find_if(defining, [&placed](const auto& representation) {
        return !representation.IsNull() && std::ranges::find(placed, representation) == placed.end();
    });
    if (top == defining.end()) throw std::runtime_error("the coordinate system could not be written");

    const double unit = outputUnit == units::LengthUnit::Inch ? 25.4 : 1.0;
    const auto fromDatum = structure.toDatum.Inverted();
    const gp_XYZ origin = fromDatum.TranslationPart() / unit;
    const gp_Ax2 axes(gp_Pnt(origin), gp_Dir(gp_Vec(0.0, 0.0, 1.0).Transformed(fromDatum)),
                      gp_Dir(gp_Vec(1.0, 0.0, 0.0).Transformed(fromDatum)));
    const GeomToStep_MakeAxis2Placement3d make(axes);
    const auto name = new TCollection_HAsciiString(structure.datumName.empty() ? "Datum" : structure.datumName.c_str());
    const auto axis = make.Value();
    axis->SetName(name);

    const occ::handle<NCollection_HArray1<occ::handle<StepRepr_RepresentationItem>>> items =
        new NCollection_HArray1<occ::handle<StepRepr_RepresentationItem>>(1, 1);
    items->SetValue(1, axis);
    const occ::handle<StepRepr_ConstructiveGeometryRepresentation> geometry = new StepRepr_ConstructiveGeometryRepresentation;
    geometry->Init(name, items, (*top)->ContextOfItems());
    const occ::handle<StepRepr_ConstructiveGeometryRepresentationRelationship> relation =
        new StepRepr_ConstructiveGeometryRepresentationRelationship;
    relation->Init(new TCollection_HAsciiString("supplemental geometry"), new TCollection_HAsciiString(""), *top, geometry);
    model->AddWithRefs(relation);
}

} // namespace loupe::exporting::detail
