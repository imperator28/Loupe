#pragma once

#include <TDF_Label.hxx>

#include <string>
#include <unordered_map>
#include <vector>

namespace loupe::import {

// One part definition of the opened document.
struct PartDefinition final {
    std::string id;
    std::string name;
    TDF_Label label;
};

// Many CAD exporters write a part again, as a product definition of its own, for every
// sub-assembly that uses it. This finds those: definitions with the same name (less a ":2"
// copy suffix) and the same geometry in the part's own frame. The answer gives every such
// definition the id of the first of them; a definition that stands alone is not listed.
//
// A mirrored part, a same-named configuration of another size, and an equal shape under
// another name are all different parts.
[[nodiscard]] std::unordered_map<std::string, std::string> samePartIds(const std::vector<PartDefinition>& definitions);

} // namespace loupe::import
