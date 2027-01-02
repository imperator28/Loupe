#pragma once

#include "core/domain/StableId.h"

#include <optional>
#include <string>
#include <unordered_set>
#include <utility>

namespace loupe::import {

// A node's id: from its label, and unique. A sub-assembly used more than once brings the same
// component labels in each time; the first copy keeps the label's id (what saved views and
// settings name), and every other copy is named by its parent as well, so each copy is a node
// of its own. All copies used to share the first one's ids and collapsed into it: one copy
// shown, the others' geometry drawn over it.
//
// Which copy is "first" depends on the order the ids are made in, so anything that has to
// name the same nodes again (the assembly exporter) must make them in the importer's order:
// depth first, each node before its components, and a part before its separate solids.
class NodeIds final {
public:
    explicit NodeIds(std::string hash) : hash_(std::move(hash)) {}
    [[nodiscard]] std::string make(const std::string& entry, const std::string& kind, const std::optional<std::string>& parentId)
    {
        auto id = domain::stableId(hash_, entry, kind);
        if (used_.insert(id).second) return id;
        id = domain::stableId(hash_, (parentId ? *parentId : std::string{}) + "/" + entry, kind);
        used_.insert(id);
        return id;
    }

private:
    std::string hash_;
    std::unordered_set<std::string> used_;
};

} // namespace loupe::import
