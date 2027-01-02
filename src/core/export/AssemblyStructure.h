#pragma once

#include "core/import/StepImporter.h"

#include <gp_Trsf.hxx>

#include <string>
#include <unordered_map>
#include <vector>

namespace loupe::exporting {

// What the user changed about the assembly itself in Loupe, applied when a file is written
// (#46, #47): other names, another tree, and another origin. The opened document is never
// touched. Everything is by snapshot node id, one entry per copy.
struct AssemblyStructure {
    // A sub-assembly made in Loupe. Its parts keep their place; its own frame is that of the
    // file's sub-assembly it was made in (`frameOf`, empty for the assembly's own), so that
    // one made in every copy of a sub-assembly is the same in each.
    struct Group {
        std::string name;
        std::string frameOf;
    };
    std::unordered_map<std::string, Group> groups;
    // Each assembly's components in order, "" for the top level. Empty when the tree is the
    // file's own; otherwise every assembly is listed.
    std::unordered_map<std::string, std::vector<std::string>> children;
    // The name of the part or sub-assembly a node is a copy of, and of that one copy.
    std::unordered_map<std::string, std::string> definitionNames;
    std::unordered_map<std::string, std::string> instanceNames;

    enum class DatumMode { None, MoveGeometry, AxisPlacement };
    DatumMode datumMode{DatumMode::None};
    // Takes the file's coordinates to the new datum's, in assembly millimetres.
    gp_Trsf toDatum;
    std::string datumName;

    [[nodiscard]] bool restructured() const noexcept { return !children.empty(); }
    [[nodiscard]] bool movesGeometry() const noexcept { return datumMode == DatumMode::MoveGeometry; }
    [[nodiscard]] bool empty() const noexcept
    {
        return children.empty() && definitionNames.empty() && instanceNames.empty() && datumMode == DatumMode::None;
    }
};

namespace detail {

// Every assembly's components once `structure` is applied, "" for the top level. Throws when
// it does not account for each component of the file exactly once: a part must never go
// missing from an export, or come out twice.
[[nodiscard]] std::unordered_map<std::string, std::vector<std::string>>
arrangedChildren(const domain::AssemblySnapshot& snapshot, const AssemblyStructure& structure);

} // namespace detail

// The import with `structure` applied to its snapshot: names, the tree, sub-assemblies made in
// Loupe and, when the datum moves the geometry, every placement. The native document is the
// same one. For exporting single nodes; AssemblyExporter applies a structure by itself.
[[nodiscard]] import::ImportResult arranged(const import::ImportResult& imported, const AssemblyStructure& structure,
                                            double nativeToMillimeters);

} // namespace loupe::exporting
