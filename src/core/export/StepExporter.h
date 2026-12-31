#pragma once

#include "core/export/AssemblyStructure.h"
#include "core/export/ExportPlan.h"
#include "core/export/ShapeColors.h"
#include "core/import/StepImporter.h"

#include <cstddef>

namespace loupe::exporting {

struct ExportResult {
    bool written{};
    std::size_t outputCount{};
    bool binary{};
    units::LengthUnit outputUnit{units::LengthUnit::Unknown};
};

class StepExporter {
public:
    // Writes the part in the file's own colours, except where `colors` has the user's. A `structure`
    // whose datum is an axis placement adds it, in assembly coordinates; the rest of it is for
    // `imported` to have (arranged).
    [[nodiscard]] ExportResult write(const import::ImportResult& imported, const OutputRow& output,
                                     const ColorOverrides& colors = {},
                                     const AssemblyStructure& structure = {}) const;
};

} // namespace loupe::exporting
