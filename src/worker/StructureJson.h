#pragma once

#include "core/export/AssemblyStructure.h"

#include <QJsonObject>

namespace loupe::worker {

// The user's names, tree and datum as the app sends them with an export. Throws when they are
// not usable; that the tree has every part once is checked as it is applied.
[[nodiscard]] exporting::AssemblyStructure decodeStructure(const QJsonObject& object);

} // namespace loupe::worker
