#pragma once

#include <QString>

#include <atomic>
#include <map>
#include <string>

namespace loupe::app::sheet {

// Turns a DWG into DXF with the loupe-dwg program beside Loupe: a program of its own, so a
// damaged file cannot take Loupe down with it. Blocks; not for the interface's thread.
struct Converted final {
    std::string dxf;
    std::map<std::string, int> lost; // what could not be carried over, by type
    QString error; // a sentence for the user, or empty
};
[[nodiscard]] Converted dxfFromDwg(const QString& path, const std::atomic_bool& cancelled);
// Where the program is, or empty when this build came without it.
[[nodiscard]] QString dwgConverterPath();

} // namespace loupe::app::sheet
