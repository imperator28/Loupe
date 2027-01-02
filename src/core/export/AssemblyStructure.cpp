#include "core/export/AssemblyStructure.h"
#include "core/export/ShapeSelection.h"

#include <functional>
#include <optional>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace loupe::exporting {
namespace {

using domain::NodeKind;

bool isAssembly(const domain::AssemblyNode& node)
{
    return node.kind == NodeKind::Root || node.kind == NodeKind::Subassembly;
}

} // namespace

namespace detail {

std::unordered_map<std::string, std::vector<std::string>>
arrangedChildren(const domain::AssemblySnapshot& snapshot, const AssemblyStructure& structure)
{
    std::unordered_map<std::string, const domain::AssemblyNode*> nodes;
    for (const auto& node : snapshot.nodes)
        if (node.kind != NodeKind::Definition) nodes.emplace(node.id, &node);

    // The solids of a part are its geometry, not components that can be moved.
    std::unordered_map<std::string, std::vector<std::string>> source;
    for (const auto& node : snapshot.nodes) {
        if (node.kind == NodeKind::Definition) continue;
        const auto parent = node.parentId ? nodes.find(*node.parentId) : nodes.end();
        if (parent != nodes.end() && !isAssembly(*parent->second)) continue;
        source[parent == nodes.end() ? std::string{} : *node.parentId].push_back(node.id);
    }
    if (!structure.restructured()) return source;

    std::unordered_map<std::string, std::vector<std::string>> result;
    std::unordered_set<std::string> placed;
    const std::function<void(const std::string&)> place = [&](const std::string& parent) {
        const auto children = structure.children.find(parent);
        if (children == structure.children.end()) return;
        for (const auto& child : children->second) {
            const auto known = nodes.find(child);
            const bool group = structure.groups.contains(child);
            if (!group && known == nodes.end()) throw std::runtime_error("the edited assembly tree names a part this file does not have");
            if (!placed.insert(child).second) throw std::runtime_error("the edited assembly tree has a part in two places");
            result[parent].push_back(child);
            if (group || isAssembly(*known->second)) place(child);
        }
    };
    place({});
    // A dissolved sub-assembly is gone on purpose; its parts have to be somewhere.
    for (const auto& [parent, children] : source) {
        for (const auto& child : children)
            if (!placed.contains(child) && !isAssembly(*nodes.at(child))) throw std::runtime_error("the edited assembly tree leaves a part out");
    }
    return result;
}

} // namespace detail

import::ImportResult arranged(const import::ImportResult& imported, const AssemblyStructure& structure,
                              const double nativeToMillimeters)
{
    auto result = imported;
    if (structure.empty()) return result;
    auto& nodes = result.snapshot.nodes;

    std::unordered_map<std::string, const domain::AssemblyNode*> known;
    std::unordered_map<std::string, std::vector<const domain::AssemblyNode*>> bodies;
    std::vector<domain::AssemblyNode> ordered;
    ordered.reserve(nodes.size() + structure.groups.size());
    for (const auto& node : imported.snapshot.nodes) {
        if (node.kind == NodeKind::Definition) {
            ordered.push_back(node);
            continue;
        }
        known.emplace(node.id, &node);
        if (node.subSolidIndex && node.parentId) bodies[*node.parentId].push_back(&node);
    }
    const auto children = detail::arrangedChildren(imported.snapshot, structure);
    const std::function<void(const std::string&)> add = [&](const std::string& parent) {
        const auto list = children.find(parent);
        if (list == children.end()) return;
        for (const auto& id : list->second) {
            domain::AssemblyNode node;
            if (const auto group = structure.groups.find(id); group != structure.groups.end()) {
                node.id = id;
                node.kind = NodeKind::Subassembly;
                node.name = group->second.name;
                const auto frame = known.find(group->second.frameOf);
                if (frame != known.end()) node.placement = frame->second->placement;
                else node.placement = detail::placementOf(gp_Trsf{});
            } else {
                node = *known.at(id);
            }
            node.parentId = parent.empty() ? std::nullopt : std::optional<std::string>{parent};
            if (const auto name = structure.definitionNames.find(id); name != structure.definitionNames.end()) {
                node.name = name->second;
                node.definitionName = name->second;
            }
            ordered.push_back(std::move(node));
            add(id);
            if (const auto solids = bodies.find(id); solids != bodies.end())
                for (const auto* solid : solids->second) ordered.push_back(*solid);
        }
    };
    add({});

    if (structure.movesGeometry()) {
        auto toDatum = structure.toDatum;
        toDatum.SetTranslationPart(toDatum.TranslationPart() / nativeToMillimeters);
        for (auto& node : ordered) {
            if (node.kind == NodeKind::Definition) continue;
            node.placement = detail::placementOf(toDatum.Multiplied(detail::transformOf(node)));
        }
    }
    nodes = std::move(ordered);
    result.snapshot.rearranged = structure.restructured();
    result.snapshot.rootIds = children.contains({}) ? children.at({}) : std::vector<std::string>{};
    return result;
}

} // namespace loupe::exporting
