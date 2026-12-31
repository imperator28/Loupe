#pragma once

#include "core/export/AssemblyStructure.h"
#include "core/units/UnitPolicy.h"

class STEPCAFControl_Writer;

namespace loupe::exporting::detail {

// Writes the datum into the translated file as a named coordinate system, the geometry left
// where it is: an AXIS2_PLACEMENT_3D in a constructive geometry representation of the
// product, the way CAD tools exchange reference coordinate systems.
void addDatumAxes(STEPCAFControl_Writer& writer, const AssemblyStructure& structure, units::LengthUnit outputUnit);

} // namespace loupe::exporting::detail
