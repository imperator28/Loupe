#include "worker/StructureJson.h"

#include <QJsonArray>

#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <cmath>
#include <stdexcept>

namespace loupe::worker {
namespace {

[[noreturn]] void fail() { throw std::runtime_error("the edited assembly could not be read"); }

std::unordered_map<std::string, std::string> names(const QJsonValue& value)
{
    if (!value.isUndefined() && !value.isObject()) fail();
    std::unordered_map<std::string, std::string> result;
    const auto object = value.toObject();
    for (auto entry = object.begin(); entry != object.end(); ++entry) {
        if (!entry.value().isString() || entry.value().toString().isEmpty()) fail();
        result.emplace(entry.key().toStdString(), entry.value().toString().toStdString());
    }
    return result;
}

gp_XYZ vector(const QJsonValue& value)
{
    const auto array = value.toArray();
    if (array.size() != 3) fail();
    gp_XYZ result;
    for (int index = 0; index < 3; ++index) {
        if (!array.at(index).isDouble() || !std::isfinite(array.at(index).toDouble())) fail();
        result.SetCoord(index + 1, array.at(index).toDouble());
    }
    return result;
}

} // namespace

exporting::AssemblyStructure decodeStructure(const QJsonObject& object)
{
    exporting::AssemblyStructure structure;
    const auto children = object.value(QStringLiteral("children")).toObject();
    for (auto entry = children.begin(); entry != children.end(); ++entry) {
        if (!entry.value().isArray()) fail();
        auto& list = structure.children[entry.key().toStdString()];
        for (const auto& child : entry.value().toArray()) {
            if (!child.isString() || child.toString().isEmpty()) fail();
            list.push_back(child.toString().toStdString());
        }
    }
    const auto groups = object.value(QStringLiteral("groups")).toObject();
    for (auto entry = groups.begin(); entry != groups.end(); ++entry) {
        const auto group = entry.value().toObject();
        structure.groups.emplace(entry.key().toStdString(),
                                 exporting::AssemblyStructure::Group{group.value(QStringLiteral("name")).toString().toStdString(),
                                                                     group.value(QStringLiteral("frameOf")).toString().toStdString()});
    }
    structure.definitionNames = names(object.value(QStringLiteral("definitionNames")));
    structure.instanceNames = names(object.value(QStringLiteral("instanceNames")));
    if (object.contains(QStringLiteral("datum"))) {
        const auto datum = object.value(QStringLiteral("datum")).toObject();
        const auto mode = datum.value(QStringLiteral("mode")).toString();
        if (mode != QStringLiteral("move") && mode != QStringLiteral("axes")) fail();
        const auto x = vector(datum.value(QStringLiteral("xAxis")));
        const auto z = vector(datum.value(QStringLiteral("zAxis")));
        if (x.Modulus() < 1e-9 || z.Modulus() < 1e-9 || x.Crossed(z).Modulus() < 1e-6 * x.Modulus() * z.Modulus()) fail();
        const gp_Ax3 axes(gp_Pnt(vector(datum.value(QStringLiteral("origin")))), gp_Dir(z), gp_Dir(x));
        structure.toDatum.SetTransformation(axes);
        structure.datumMode = mode == QStringLiteral("move") ? exporting::AssemblyStructure::DatumMode::MoveGeometry
                                                             : exporting::AssemblyStructure::DatumMode::AxisPlacement;
        structure.datumName = datum.value(QStringLiteral("name")).toString(QStringLiteral("Datum")).toStdString();
    }
    return structure;
}

} // namespace loupe::worker
