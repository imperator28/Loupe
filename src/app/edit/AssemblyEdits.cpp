#include "app/edit/AssemblyEdits.h"

#include "core/domain/AssemblyTypes.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <functional>

namespace loupe::app::edit {
namespace {

using domain::NodeKind;

QString tr(const char* text) { return QCoreApplication::translate("AssemblyEdits", text); }

bool isKind(const int kind, const NodeKind expected) { return kind == static_cast<int>(expected); }

double dot(const Vector& a, const Vector& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

QJsonArray toArray(const Vector& vector) { return {vector[0], vector[1], vector[2]}; }

bool readVector(const QJsonValue& value, Vector& vector)
{
    const auto array = value.toArray();
    if (array.size() != 3) return false;
    for (int index = 0; index < 3; ++index) {
        if (!array.at(index).isDouble() || !std::isfinite(array.at(index).toDouble())) return false;
        vector[static_cast<std::size_t>(index)] = array.at(index).toDouble();
    }
    return true;
}

QJsonObject toObject(const QHash<QString, QString>& map)
{
    QJsonObject object;
    for (auto it = map.cbegin(); it != map.cend(); ++it) object.insert(it.key(), it.value());
    return object;
}

QHash<QString, QString> toHash(const QJsonObject& object)
{
    QHash<QString, QString> map;
    for (auto it = object.begin(); it != object.end(); ++it)
        if (it.value().isString()) map.insert(it.key(), it.value().toString());
    return map;
}

} // namespace

bool isImplementationName(const QString& name)
{
    static const QSet<QString> names{
        QStringLiteral("SOLID"), QStringLiteral("COMPOUND"), QStringLiteral("COMPSOLID"), QStringLiteral("SHELL"),
        QStringLiteral("WIRE"), QStringLiteral("FACE"), QStringLiteral("EDGE"), QStringLiteral("VERTEX"),
    };
    return names.contains(name.trimmed().toUpper());
}

Vector Datum::yAxis() const
{
    return {zAxis[1] * xAxis[2] - zAxis[2] * xAxis[1], zAxis[2] * xAxis[0] - zAxis[0] * xAxis[2],
            zAxis[0] * xAxis[1] - zAxis[1] * xAxis[0]};
}

bool Datum::moved() const
{
    const Datum none;
    return origin != none.origin || xAxis != none.xAxis || zAxis != none.zAxis;
}

Vector Datum::directionFromFile(const Vector& direction) const
{
    return {dot(xAxis, direction), dot(yAxis(), direction), dot(zAxis, direction)};
}

Vector Datum::pointFromFile(const Vector& point) const
{
    return directionFromFile({point[0] - origin[0], point[1] - origin[1], point[2] - origin[2]});
}

void AssemblyEdits::setSource(const QByteArray& snapshotJson)
{
    snapshot_ = QJsonDocument::fromJson(snapshotJson).object();
    source_.clear();
    order_.clear();
    sourceChildren_.clear();
    solids_.clear();
    state_ = {};
    for (const auto& value : snapshot_.value(QStringLiteral("nodes")).toArray()) {
        const auto object = value.toObject();
        SourceNode node;
        node.id = object.value(QStringLiteral("id")).toString();
        node.kind = object.value(QStringLiteral("kind")).toInt();
        if (node.id.isEmpty() || isKind(node.kind, NodeKind::Definition) || source_.contains(node.id)) continue;
        node.parentId = object.value(QStringLiteral("parentId")).toString();
        node.name = object.value(QStringLiteral("name")).toString();
        node.role = object.value(QStringLiteral("componentPath")).toString(node.id);
        node.definitionName = object.value(QStringLiteral("definitionName")).toString();
        if (node.definitionName.isEmpty()) node.definitionName = node.name;
        const auto assembly = object.value(QStringLiteral("assemblyDefinition")).toString();
        const auto part = object.value(QStringLiteral("partId")).toString(object.value(QStringLiteral("definitionId")).toString());
        node.definition = !assembly.isEmpty() ? QStringLiteral("assembly:") + assembly
                        : !part.isEmpty() ? QStringLiteral("part:") + part : QStringLiteral("node:") + node.id;
        order_.append(node.id);
        source_.insert(node.id, node);
    }
    for (const auto& id : std::as_const(order_)) {
        auto& node = source_[id];
        if (!source_.contains(node.parentId)) node.parentId.clear();
        const bool inPart = !node.parentId.isEmpty() && !isAssembly(node.parentId);
        (inPart ? solids_ : sourceChildren_)[node.parentId].append(id);
    }
    rebuildParents();
}

void AssemblyEdits::setState(const State& state)
{
    state_ = state;
    rebuildParents();
}

void AssemblyEdits::beginStructureEdit()
{
    if (state_.children.isEmpty()) state_.children = sourceChildren_;
}

void AssemblyEdits::rebuildParents()
{
    parents_.clear();
    const auto add = [this](const QHash<QString, QStringList>& children) {
        for (auto it = children.cbegin(); it != children.cend(); ++it)
            for (const auto& child : it.value()) parents_.insert(child, it.key());
    };
    add(tree());
    add(solids_);
}

bool AssemblyEdits::isAssembly(const QString& id) const
{
    if (state_.groups.contains(id)) return true;
    const auto node = source_.constFind(id);
    return node != source_.cend() && (isKind(node->kind, NodeKind::Root) || isKind(node->kind, NodeKind::Subassembly));
}

bool AssemblyEdits::isTop(const QString& id) const
{
    const auto node = source_.constFind(id);
    return node != source_.cend() && isKind(node->kind, NodeKind::Root);
}

bool AssemblyEdits::isWrapper(const QString& id) const
{
    const auto node = source_.constFind(id);
    return node != source_.cend() && isAssembly(id) && isImplementationName(node->name);
}

bool AssemblyEdits::canMove(const QString& id) const
{
    if (state_.groups.contains(id)) return true;
    const auto node = source_.constFind(id);
    return node != source_.cend() && !isTop(id) && parents_.contains(id) && (parents_.value(id).isEmpty() || isAssembly(parents_.value(id)));
}

bool AssemblyEdits::canRename(const QString& id) const
{
    // The solids of a part have no name of their own in a STEP file.
    return state_.groups.contains(id) || (source_.contains(id) && parents_.contains(id)
                                          && (parents_.value(id).isEmpty() || isAssembly(parents_.value(id))));
}

QString AssemblyEdits::linkKey(const QString& id) const
{
    if (const auto own = state_.ownDefinitions.constFind(id); own != state_.ownDefinitions.cend()) return own.value();
    if (const auto group = state_.groups.constFind(id); group != state_.groups.cend()) return group->role;
    return source_.value(id).definition;
}

QString AssemblyEdits::roleOf(const QString& id) const
{
    const auto group = state_.groups.constFind(id);
    return group != state_.groups.cend() ? group->role : source_.value(id).role;
}

QStringList AssemblyEdits::walk(const QString& from) const
{
    QStringList result;
    const auto& children = tree();
    const std::function<void(const QString&)> visit = [&](const QString& id) {
        for (const auto& child : children.value(id)) {
            result.append(child);
            if (isAssembly(child)) visit(child);
        }
    };
    visit(from);
    return result;
}

QStringList AssemblyEdits::copiesOf(const QString& id) const
{
    const auto key = linkKey(id);
    QStringList result;
    for (const auto& node : walk({}))
        if (linkKey(node) == key) result.append(node);
    return result;
}

int AssemblyEdits::copyCount(const QString& id) const { return static_cast<int>(copiesOf(id).size()); }

QStringList AssemblyEdits::assemblies() const
{
    QStringList result;
    for (const auto& id : walk({}))
        if (isAssembly(id) && !isWrapper(id)) result.append(id);
    return result;
}

QStringList AssemblyEdits::inTreeOrder(const QStringList& ids) const
{
    const QSet<QString> wanted(ids.cbegin(), ids.cend());
    QStringList result;
    for (const auto& id : walk({}))
        if (wanted.contains(id)) result.append(id);
    return result;
}

bool AssemblyEdits::contains(const QString& ancestor, const QString& id) const
{
    auto current = id;
    while (!current.isEmpty()) {
        if (current == ancestor) return true;
        current = parents_.value(current);
    }
    return ancestor.isEmpty();
}

QStringList AssemblyEdits::topmost(const QStringList& ids) const
{
    QStringList result;
    for (const auto& id : inTreeOrder(ids)) {
        const bool inside = std::ranges::any_of(ids, [this, &id](const QString& other) { return other != id && contains(other, id); });
        if (!inside) result.append(id);
    }
    return result;
}

QString AssemblyEdits::visibleParentOf(const QString& id) const
{
    auto parent = parents_.value(id);
    while (!parent.isEmpty() && isWrapper(parent)) parent = parents_.value(parent);
    return parent;
}

// Names -------------------------------------------------------------------------------------

QString AssemblyEdits::sourceName(const QString& id) const
{
    const auto group = state_.groups.constFind(id);
    return group != state_.groups.cend() ? group->name : source_.value(id).name;
}

QString AssemblyEdits::definitionName(const QString& id) const
{
    if (const auto name = state_.definitionNames.constFind(linkKey(id)); name != state_.definitionNames.cend()) return name.value();
    const auto group = state_.groups.constFind(id);
    return group != state_.groups.cend() ? group->name : source_.value(id).definitionName;
}

// A copy is usually named after its part and numbered ("Bolt:3", "Bolt-3", "Bolt <3>"): it then
// keeps its number under the new name. Any other name it had is replaced.
QString AssemblyEdits::derivedName(const QString& instance, const QString& oldName, const QString& newName)
{
    if (!instance.startsWith(oldName)) return newName;
    const auto suffix = instance.mid(oldName.size());
    static const QRegularExpression number(QStringLiteral("\\A(?:[:._\\-\\s]+\\d+|\\s*[<(]\\d+[>)])\\z"));
    return number.match(suffix).hasMatch() ? newName + suffix : newName;
}

QString AssemblyEdits::displayName(const QString& id) const
{
    if (const auto name = state_.instanceNames.constFind(id); name != state_.instanceNames.cend()) return name.value();
    const auto name = state_.definitionNames.constFind(linkKey(id));
    if (name == state_.definitionNames.cend()) return sourceName(id);
    if (state_.groups.contains(id)) return name.value();
    const auto node = source_.value(id);
    return derivedName(node.name, node.definitionName, name.value());
}

bool AssemblyEdits::isRenamed(const QString& id) const
{
    return state_.instanceNames.contains(id) || state_.definitionNames.contains(linkKey(id));
}

QString AssemblyEdits::nameError(const QString& name)
{
    const auto trimmed = name.trimmed();
    if (trimmed.isEmpty()) return tr("Type a name.");
    for (const auto character : trimmed)
        if (character.category() == QChar::Other_Control) return tr("A name cannot have line breaks or tabs in it.");
    return {};
}

QSet<QString> AssemblyEdits::definitionNamesInUse(const QString& exceptKey) const
{
    QSet<QString> names;
    for (const auto& id : walk({}))
        if (exceptKey.isEmpty() || linkKey(id) != exceptKey) names.insert(definitionName(id));
    return names;
}

QString AssemblyEdits::nameWarning(const QString& id, const QString& name) const
{
    const auto trimmed = name.trimmed();
    if (trimmed.isEmpty()) return {};
    if (definitionNamesInUse(linkKey(id)).contains(trimmed)) return tr("Another part already has this name.");
    static const QRegularExpression risky(QStringLiteral("[\\\\/:*?\"<>|@]"));
    if (const auto match = risky.match(trimmed); match.hasMatch())
        return tr("Some CAD tools do not accept %1 in a part name.").arg(match.captured());
    return {};
}

AssemblyEdits::Result AssemblyEdits::finish(const State& before, Result result)
{
    normalise();
    rebuildParents();
    result.changed = !(state_ == before);
    return result;
}

AssemblyEdits::Result AssemblyEdits::rename(const QString& id, const QString& name, const bool onlyThisInstance)
{
    if (!canRename(id)) return {false, tr("This cannot be renamed."), {}};
    if (const auto error = nameError(name); !error.isEmpty()) return {false, error, {}};
    const auto trimmed = name.trimmed();
    const auto before = state_;
    Result result;
    if (onlyThisInstance) {
        // The copy's name belongs to the sub-assembly it is in, so linked copies of that have it too.
        const auto others = counterparts(id);
        for (const auto& node : QStringList{id} + others) state_.instanceNames.insert(node, trimmed);
        if (!others.isEmpty())
            result.message = tr("Renamed in all %1 copies of %2.").arg(others.size() + 1).arg(definitionName(parentOf(id)));
    } else {
        const auto copies = copiesOf(id);
        for (const auto& copy : copies) state_.instanceNames.remove(copy);
        const bool original = !state_.groups.contains(id) && !state_.ownDefinitions.contains(id)
            && trimmed == source_.value(id).definitionName;
        if (original) state_.definitionNames.remove(linkKey(id));
        else state_.definitionNames.insert(linkKey(id), trimmed);
        if (copies.size() > 1) result.message = tr("Renamed all %1 copies.").arg(copies.size());
    }
    return finish(before, result);
}

AssemblyEdits::Result AssemblyEdits::revertName(const QString& id)
{
    const auto before = state_;
    if (state_.instanceNames.contains(id)) {
        for (const auto& node : QStringList{id} + counterparts(id)) state_.instanceNames.remove(node);
    } else {
        state_.definitionNames.remove(linkKey(id));
    }
    return finish(before, {});
}

namespace {

QString csvField(QString text)
{
    // A spreadsheet runs a field that starts with one of these as a formula.
    if (!text.isEmpty() && QStringLiteral("=+-@").contains(text.front())) text.prepend(QLatin1Char('\''));
    if (!text.contains(QLatin1Char(',')) && !text.contains(QLatin1Char('"')) && !text.contains(QLatin1Char('\n'))) return text;
    return QLatin1Char('"') + text.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"');
}

// Rows of fields, comma or semicolon (or tab) separated as spreadsheets write them.
QVector<QStringList> csvRows(QString text)
{
    if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);
    const auto firstLine = text.left(text.indexOf(QLatin1Char('\n')));
    const auto separator = firstLine.contains(QLatin1Char('\t')) ? QLatin1Char('\t')
                         : firstLine.contains(QLatin1Char(',')) ? QLatin1Char(',') : QLatin1Char(';');
    QVector<QStringList> rows;
    QStringList row;
    QString field;
    bool quoted = false;
    const auto endField = [&] {
        field = field.trimmed();
        if (field.size() > 1 && field.front() == QLatin1Char('\'') && QStringLiteral("=+-@").contains(field.at(1))) field.remove(0, 1);
        row.append(field);
        field.clear();
    };
    for (qsizetype index = 0; index < text.size(); ++index) {
        const auto character = text.at(index);
        if (quoted) {
            if (character != QLatin1Char('"')) field += character;
            else if (index + 1 < text.size() && text.at(index + 1) == QLatin1Char('"')) { field += character; ++index; }
            else quoted = false;
        } else if (character == QLatin1Char('"') && field.trimmed().isEmpty()) {
            quoted = true;
            field.clear();
        } else if (character == separator) {
            endField();
        } else if (character == QLatin1Char('\n')) {
            endField();
            rows.append(row);
            row.clear();
        } else if (character != QLatin1Char('\r')) {
            field += character;
        }
    }
    if (!field.isEmpty() || !row.isEmpty()) {
        endField();
        rows.append(row);
    }
    return rows;
}

} // namespace

QString AssemblyEdits::namesCsv() const
{
    QString csv = QStringLiteral("Original name,New name\n");
    QSet<QString> written;
    for (const auto& id : walk({})) {
        const auto key = linkKey(id);
        if (written.contains(key) || state_.groups.contains(id) || isWrapper(id)) continue;
        written.insert(key);
        csv += csvField(source_.value(id).definitionName) + QLatin1Char(',')
            + csvField(state_.definitionNames.value(key)) + QLatin1Char('\n');
    }
    return csv;
}

AssemblyEdits::Result AssemblyEdits::applyNamesCsv(const QString& csv)
{
    const auto before = state_;
    QMultiHash<QString, QString> keysByName;
    for (const auto& id : walk({})) {
        if (state_.groups.contains(id)) continue;
        const auto node = source_.value(id);
        for (const auto& name : {node.definitionName, node.name})
            if (!keysByName.contains(name, linkKey(id))) keysByName.insert(name, linkKey(id));
    }
    int renamed = 0;
    QStringList unknown;
    const auto rows = csvRows(csv);
    for (qsizetype index = 0; index < rows.size(); ++index) {
        const auto& row = rows.at(index);
        if (row.size() < 2 || row.at(0).isEmpty() || row.at(1).isEmpty()) continue;
        const auto keys = keysByName.values(row.at(0));
        if (keys.isEmpty()) {
            if (index > 0) unknown.append(row.at(0));   // the first row is usually the headings
            continue;
        }
        if (!nameError(row.at(1)).isEmpty()) continue;
        for (const auto& key : keys) state_.definitionNames.insert(key, row.at(1).trimmed());
        renamed += static_cast<int>(keys.size());
    }
    Result result;
    result.message = renamed == 0 ? tr("No name in the list matches a part of this assembly.")
                                  : tr("%1 parts and sub-assemblies renamed.").arg(renamed);
    if (!unknown.isEmpty() && renamed > 0)
        result.message += QLatin1Char(' ') + tr("%1 names in the list were not found, such as “%2”.").arg(unknown.size()).arg(unknown.front());
    return finish(before, result);
}

// Tree --------------------------------------------------------------------------------------

QString AssemblyEdits::childInRole(const QString& parent, const QString& child) const
{
    const auto role = roleOf(child);
    const auto key = linkKey(child);
    for (const auto& candidate : tree().value(parent))
        if (roleOf(candidate) == role && linkKey(candidate) == key) return candidate;
    return {};
}

QStringList AssemblyEdits::counterparts(const QString& id) const
{
    const auto parent = parentOf(id);
    if (parent.isEmpty()) return {};
    QStringList result;
    for (const auto& copy : copiesOf(parent)) {
        if (copy == parent) continue;
        if (const auto same = childInRole(copy, id); !same.isEmpty()) result.append(same);
    }
    return result;
}

QString AssemblyEdits::counterpartTarget(const QString& parent, const QString& target, const QString& otherParent, bool& found) const
{
    found = false;
    // Up from both parents in step, to the assembly that also holds the target ...
    auto from = parent;
    auto to = otherParent;
    while (from != to && !contains(from, target)) {
        const auto fromParent = parentOf(from);
        const auto toParent = parentOf(to);
        if (fromParent != toParent && (toParent.isEmpty() || fromParent.isEmpty() || roleOf(from) != roleOf(to)
                                       || linkKey(fromParent) != linkKey(toParent)))
            return {};
        from = fromParent;
        to = toParent;
    }
    found = true;
    if (from == to) return target;
    // ... and down again by the same components.
    QStringList path;
    for (auto current = target; current != from; current = parentOf(current)) path.prepend(current);
    for (const auto& step : path) {
        to = childInRole(to, step);
        if (to.isEmpty()) {
            found = false;
            return {};
        }
    }
    return to;
}

void AssemblyEdits::place(const QString& id, const QString& target, const QString& before)
{
    if (parents_.contains(id)) state_.children[parents_.value(id)].removeAll(id);
    auto& siblings = state_.children[target];
    const auto index = before.isEmpty() ? qsizetype{-1} : siblings.indexOf(before);
    if (index < 0) siblings.append(id);
    else siblings.insert(index, id);
    parents_.insert(id, target);
}

QString AssemblyEdits::numberedName(const QString& name) const
{
    const auto used = definitionNamesInUse();
    auto base = name;
    static const QRegularExpression numbered(QStringLiteral("\\A(.+)-\\d+\\z"));
    if (const auto match = numbered.match(name); match.hasMatch() && used.contains(match.captured(1))) base = match.captured(1);
    for (int number = 2;; ++number) {
        const auto candidate = QStringLiteral("%1-%2").arg(base).arg(number);
        if (!used.contains(candidate)) return candidate;
    }
}

// After an edit, copies of one definition may no longer hold the same components. The largest
// lot of them keeps the definition; the others get one of their own. That changes what their
// parents hold in turn.
QString AssemblyEdits::splitDiverged(QSet<QString> touched)
{
    QStringList split;
    const auto original = touched;
    while (!touched.isEmpty()) {
        const auto id = *touched.cbegin();
        touched.erase(touched.cbegin());
        if (id.isEmpty() || !parents_.contains(id)) continue;
        QHash<QString, QStringList> bySignature;
        QStringList signatures;
        for (const auto& copy : copiesOf(id)) {
            QString signature;
            for (const auto& child : tree().value(copy)) signature += roleOf(child) + QLatin1Char('\n') + linkKey(child) + QLatin1Char('\n');
            if (!bySignature.contains(signature)) signatures.append(signature);
            bySignature[signature].append(copy);
        }
        if (signatures.size() < 2) continue;
        const auto edited = [&](const QString& signature) {
            return std::ranges::count_if(bySignature.value(signature), [&original](const QString& copy) { return original.contains(copy); });
        };
        const auto kept = *std::ranges::max_element(signatures, [&](const QString& left, const QString& right) {
            const auto leftSize = bySignature.value(left).size();
            const auto rightSize = bySignature.value(right).size();
            return leftSize != rightSize ? leftSize < rightSize : edited(left) > edited(right);
        });
        for (const auto& signature : signatures) {
            if (signature == kept) continue;
            const auto& copies = bySignature.value(signature);
            const auto name = numberedName(definitionName(copies.front()));
            const auto key = QStringLiteral("own:%1").arg(++state_.serial);
            for (const auto& copy : copies) {
                state_.ownDefinitions.insert(copy, key);
                touched.insert(parentOf(copy));
            }
            state_.definitionNames.insert(key, name);
            split.append(name);
        }
    }
    return split.isEmpty() ? QString{} : tr("That copy is now different from the others, so it became %1.").arg(split.join(QStringLiteral(", ")));
}

// Leaves no trace of edits that came to nothing, so "Restructured" means what it says.
void AssemblyEdits::normalise()
{
    if (state_.children.isEmpty()) return;
    if (state_.groups.isEmpty() && state_.ownDefinitions.isEmpty()) {
        bool same = true;
        for (auto it = state_.children.cbegin(); same && it != state_.children.cend(); ++it)
            same = it.value() == sourceChildren_.value(it.key());
        for (auto it = sourceChildren_.cbegin(); same && it != sourceChildren_.cend(); ++it)
            same = it.value() == state_.children.value(it.key());
        if (same) state_.children.clear();
    }
}

AssemblyEdits::Result AssemblyEdits::move(const QStringList& requested, const QString& requestedTarget, const QString& requestedBefore)
{
    const auto ids = topmost(requested);
    if (ids.isEmpty() || !std::ranges::all_of(ids, [this](const QString& id) { return canMove(id); }))
        return {false, tr("The top assembly and the bodies of a part cannot be moved."), {}};
    auto before = requestedBefore;
    const auto target = before.isEmpty() ? requestedTarget : parentOf(before);
    // Next to one that moves too: next to the first after it that stays.
    if (!before.isEmpty()) {
        const auto siblings = tree().value(target);
        auto index = siblings.indexOf(before);
        while (index >= 0 && index < siblings.size() && ids.contains(siblings.at(index))) ++index;
        before = index >= 0 && index < siblings.size() ? siblings.at(index) : QString{};
    }
    if (!target.isEmpty() && !isAssembly(target)) return {false, tr("Parts can only go into a sub-assembly."), {}};
    if (target.isEmpty() && std::ranges::any_of(order_, [this](const QString& id) { return isTop(id); }))
        return {false, tr("Everything stays inside the top assembly."), {}};
    for (const auto& id : ids)
        if (!target.isEmpty() && contains(id, target)) return {false, tr("A sub-assembly cannot go inside itself."), {}};

    const auto undo = state_;
    beginStructureEdit();
    struct Step { QString id; QString target; QString before; };
    QVector<Step> steps;
    QSet<QString> touched;
    int linkedCopies = 0;
    QString linkedName;
    for (const auto& id : ids) {
        const auto parent = parentOf(id);
        steps.append({id, target, before});
        touched += {parent, target};
        if (parent.isEmpty()) continue;
        int copies = 1;
        for (const auto& copy : copiesOf(parent)) {
            if (copy == parent) continue;
            const auto other = childInRole(copy, id);
            if (other.isEmpty() || ids.contains(other)) continue;
            bool found = false;
            const auto otherTarget = counterpartTarget(parent, target, copy, found);
            if (!found || contains(other, otherTarget)) continue;
            const auto otherBefore = before.isEmpty() ? QString{} : otherTarget == target ? before : childInRole(otherTarget, before);
            // Already there: it was moved between two copies.
            if (parent != target && copy == otherTarget) continue;
            steps.append({other, otherTarget, otherBefore});
            touched += {copy, otherTarget};
            ++copies;
        }
        if (copies > linkedCopies) {
            linkedCopies = copies;
            linkedName = definitionName(parent);
        }
    }
    for (const auto& step : steps) place(step.id, step.target, step.before);
    Result result;
    result.nodes = ids;
    result.message = splitDiverged(touched);
    if (result.message.isEmpty() && linkedCopies > 1) result.message = tr("Applied to all %1 copies of %2.").arg(linkedCopies).arg(linkedName);
    return finish(undo, result);
}

AssemblyEdits::Result AssemblyEdits::addEmptyGroup(const QString& requestedParent, const QString& name)
{
    auto parent = requestedParent;
    if (parent.isEmpty()) {
        const auto top = std::ranges::find_if(order_, [this](const QString& id) { return isTop(id); });
        if (top != order_.cend()) parent = *top;
    }
    if (!parent.isEmpty() && !isAssembly(parent)) return {false, tr("Choose a sub-assembly to make it in."), {}};
    if (const auto error = nameError(name); !error.isEmpty()) return {false, error, {}};
    const auto undo = state_;
    beginStructureEdit();
    const auto used = definitionNamesInUse();
    auto uniqueName = name.trimmed();
    for (int number = 2; used.contains(uniqueName); ++number) uniqueName = QStringLiteral("%1 %2").arg(name.trimmed()).arg(number);
    const auto role = QStringLiteral("group:%1").arg(++state_.serial);
    Result result;
    auto parents = parent.isEmpty() ? QStringList{QString{}} : copiesOf(parent);
    parents.removeAll(parent);
    parents.prepend(parent);
    for (qsizetype index = 0; index < parents.size(); ++index) {
        const auto& owner = parents.at(index);
        const auto id = QStringLiteral("%1:%2").arg(role).arg(index);
        const auto group = state_.groups.constFind(owner);
        const auto frame = group != state_.groups.cend() ? group->frameOf : owner;
        state_.groups.insert(id, {uniqueName, frame, role});
        state_.children.insert(id, {});
        place(id, owner, {});
        if (index == 0) result.nodes = {id};
    }
    if (parents.size() > 1) result.message = tr("Applied to all %1 copies of %2.").arg(parents.size()).arg(definitionName(parent));
    return finish(undo, result);
}

AssemblyEdits::Result AssemblyEdits::group(const QStringList& requested, const QString& name)
{
    const auto ids = topmost(requested);
    if (ids.isEmpty() || !std::ranges::all_of(ids, [this](const QString& id) { return canMove(id); }))
        return {false, tr("The top assembly and the bodies of a part cannot be moved."), {}};
    // In the smallest sub-assembly that has all of them.
    auto parent = parentOf(ids.front());
    while (!parent.isEmpty() && !std::ranges::all_of(ids, [this, &parent](const QString& id) { return contains(parent, id); }))
        parent = parentOf(parent);
    const auto undo = state_;
    auto made = addEmptyGroup(parent, name);
    if (!made.changed) return made;
    const auto id = made.nodes.front();
    // Where the first of them was.
    auto first = ids.front();
    while (parentOf(first) != parent) first = parentOf(first);
    const auto role = roleOf(id);
    for (const auto& node : QStringList(state_.groups.keys())) {
        if (roleOf(node) != role) continue;
        const auto next = childInRole(parentOf(node), first);
        if (!next.isEmpty()) place(node, parentOf(node), next);
    }
    auto result = move(ids, id, {});
    result.nodes = {id};
    // A copy that has none of them does not need the sub-assembly either.
    QSet<QString> touched;
    for (const auto& node : QStringList(state_.groups.keys())) {
        if (roleOf(node) != role || !state_.children.value(node).isEmpty()) continue;
        touched.insert(parentOf(node));
        state_.children[parentOf(node)].removeAll(node);
        state_.children.remove(node);
        state_.groups.remove(node);
        state_.ownDefinitions.remove(node);
        parents_.remove(node);
    }
    if (const auto message = splitDiverged(touched); !message.isEmpty()) result.message = message;
    return finish(undo, result);
}

AssemblyEdits::Result AssemblyEdits::dissolve(const QStringList& requested)
{
    const auto undo = state_;
    Result result;
    QSet<QString> touched;
    int copies = 0;
    QString parentName;
    for (const auto& id : inTreeOrder(requested)) {
        // One of them may have gone with another's copy already.
        if (!isAssembly(id) || !canMove(id) || !parents_.contains(id)) continue;
        beginStructureEdit();
        const auto all = QStringList{id} + counterparts(id);
        if (all.size() > copies) {
            copies = static_cast<int>(all.size());
            parentName = definitionName(parentOf(id));
        }
        for (const auto& node : all) {
            const auto parent = parentOf(node);
            const auto children = state_.children.value(node);
            for (const auto& child : children) place(child, parent, node);
            state_.children[parent].removeAll(node);
            state_.children.remove(node);
            state_.groups.remove(node);
            state_.ownDefinitions.remove(node);
            state_.instanceNames.remove(node);
            parents_.remove(node);
            touched.insert(parent);
            if (node == id) result.nodes += children;
        }
    }
    if (touched.isEmpty()) return {false, tr("Select a sub-assembly to dissolve."), {}};
    result.nodes.removeIf([this](const QString& id) { return !parents_.contains(id); });
    result.message = splitDiverged(touched);
    if (result.message.isEmpty() && copies > 1) result.message = tr("Applied to all %1 copies of %2.").arg(copies).arg(parentName);
    return finish(undo, result);
}

AssemblyEdits::Result AssemblyEdits::flatten(const QString& id)
{
    if (!isAssembly(id)) return {false, tr("Select a sub-assembly to flatten."), {}};
    QStringList inside;
    for (const auto& node : walk(id))
        if (isAssembly(node)) inside.append(node);
    if (inside.isEmpty()) return {false, tr("There are no sub-assemblies in it."), {}};
    auto result = dissolve(inside);
    result.nodes = {id};
    return result;
}

AssemblyEdits::Result AssemblyEdits::moveUp(const QStringList& requested)
{
    const auto ids = topmost(requested);
    const auto undo = state_;
    // Those that share a sub-assembly go together, to right after it, in their order.
    QStringList parents;
    for (const auto& id : ids)
        if (const auto parent = visibleParentOf(id); canMove(id) && canMove(parent) && !parents.contains(parent)) parents.append(parent);
    if (parents.isEmpty()) return {false, tr("Already at the top level."), {}};
    Result result;
    for (const auto& parent : parents) {
        // Linked copies may have gone up with an earlier one.
        QStringList members;
        for (const auto& id : ids)
            if (visibleParentOf(id) == parent) members.append(id);
        if (members.isEmpty()) continue;
        const auto siblings = tree().value(parentOf(parent));
        const auto next = siblings.value(siblings.indexOf(parent) + 1);
        const auto step = move(members, parentOf(parent), next);
        if (!step.message.isEmpty()) result.message = step.message;
    }
    result.nodes = ids;
    return finish(undo, result);
}

AssemblyEdits::Result AssemblyEdits::makeUnique(const QString& id)
{
    if (!isAssembly(id) || !canMove(id)) return {false, tr("Select one copy of a sub-assembly."), {}};
    if (copyCount(id) < 2) return {false, tr("%1 is used only once, so it is already unique.").arg(displayName(id)), {}};
    const auto undo = state_;
    beginStructureEdit();
    const auto name = numberedName(definitionName(id));
    const auto key = QStringLiteral("own:%1").arg(++state_.serial);
    state_.ownDefinitions.insert(id, key);
    state_.definitionNames.insert(key, name);
    Result result;
    result.nodes = {id};
    result.message = tr("This copy is now %1. Changes in it leave the others as they are.").arg(name);
    if (const auto split = splitDiverged({parentOf(id)}); !split.isEmpty()) result.message += QLatin1Char(' ') + split;
    return finish(undo, result);
}

AssemblyEdits::Result AssemblyEdits::resetStructure()
{
    const auto undo = state_;
    for (auto it = state_.ownDefinitions.cbegin(); it != state_.ownDefinitions.cend(); ++it) state_.definitionNames.remove(it.value());
    for (auto it = state_.groups.cbegin(); it != state_.groups.cend(); ++it) {
        state_.definitionNames.remove(it->role);
        state_.instanceNames.remove(it.key());
    }
    state_.children.clear();
    state_.groups.clear();
    state_.ownDefinitions.clear();
    return finish(undo, {});
}

// In and out --------------------------------------------------------------------------------

QByteArray AssemblyEdits::displaySnapshot() const
{
    auto snapshot = snapshot_;
    QJsonArray nodes;
    QHash<QString, QJsonObject> objects;
    for (const auto& value : snapshot_.value(QStringLiteral("nodes")).toArray()) {
        auto object = value.toObject();
        if (!isKind(object.value(QStringLiteral("kind")).toInt(), NodeKind::Definition)) {
            objects.insert(object.value(QStringLiteral("id")).toString(), object);
            continue;
        }
        const auto key = QStringLiteral("part:") + object.value(QStringLiteral("partId")).toString(object.value(QStringLiteral("id")).toString());
        if (const auto name = state_.definitionNames.constFind(key); name != state_.definitionNames.cend())
            object.insert(QStringLiteral("name"), name.value());
        nodes.append(object);
    }
    const auto add = [&](const QString& id, const QString& parent) {
        auto object = objects.value(id);
        if (const auto group = state_.groups.constFind(id); group != state_.groups.cend()) {
            object = {{QStringLiteral("id"), id}, {QStringLiteral("kind"), static_cast<int>(NodeKind::Subassembly)},
                      {QStringLiteral("definitionId"), QString{}}, {QStringLiteral("made"), true}};
        } else {
            // What it is called in the file still says whether it is a mere wrapper.
            object.insert(QStringLiteral("sourceName"), object.value(QStringLiteral("name")));
        }
        object.insert(QStringLiteral("parentId"), parent);
        object.insert(QStringLiteral("name"), displayName(id));
        object.insert(QStringLiteral("definitionName"), definitionName(id));
        nodes.append(object);
    };
    for (const auto& id : walk({})) {
        add(id, parents_.value(id));
        for (const auto& solid : solids_.value(id)) add(solid, id);
    }
    snapshot.insert(QStringLiteral("nodes"), nodes);
    return QJsonDocument(snapshot).toJson(QJsonDocument::Compact);
}

QJsonObject AssemblyEdits::exportStructure(const bool withDatum) const
{
    QJsonObject structure;
    if (restructured()) {
        QJsonObject children;
        for (auto it = state_.children.cbegin(); it != state_.children.cend(); ++it)
            children.insert(it.key(), QJsonArray::fromStringList(it.value()));
        structure.insert(QStringLiteral("children"), children);
        QJsonObject groups;
        for (auto it = state_.groups.cbegin(); it != state_.groups.cend(); ++it)
            groups.insert(it.key(), QJsonObject{{QStringLiteral("name"), definitionName(it.key())}, {QStringLiteral("frameOf"), it->frameOf}});
        structure.insert(QStringLiteral("groups"), groups);
    }
    if (renamed()) {
        QJsonObject definitions;
        QJsonObject instances;
        for (const auto& id : walk({})) {
            if (const auto name = state_.definitionNames.constFind(linkKey(id)); name != state_.definitionNames.cend())
                definitions.insert(id, name.value());
            if (const auto name = displayName(id); name != sourceName(id)) instances.insert(id, name);
        }
        structure.insert(QStringLiteral("definitionNames"), definitions);
        structure.insert(QStringLiteral("instanceNames"), instances);
    }
    const auto& datum = state_.datum;
    if (withDatum && !datum.mode.isEmpty() && datum.moved()) {
        structure.insert(QStringLiteral("datum"), QJsonObject{{QStringLiteral("mode"), datum.mode}, {QStringLiteral("origin"), toArray(datum.origin)},
                                                              {QStringLiteral("xAxis"), toArray(datum.xAxis)}, {QStringLiteral("zAxis"), toArray(datum.zAxis)}});
    }
    return structure;
}

QJsonObject AssemblyEdits::toJson() const
{
    if (state_ == State{}) return {};
    QJsonObject children;
    for (auto it = state_.children.cbegin(); it != state_.children.cend(); ++it)
        children.insert(it.key(), QJsonArray::fromStringList(it.value()));
    QJsonObject groups;
    for (auto it = state_.groups.cbegin(); it != state_.groups.cend(); ++it)
        groups.insert(it.key(), QJsonObject{{QStringLiteral("name"), it->name}, {QStringLiteral("frameOf"), it->frameOf}, {QStringLiteral("role"), it->role}});
    return {{QStringLiteral("version"), 1},
            {QStringLiteral("children"), children},
            {QStringLiteral("groups"), groups},
            {QStringLiteral("ownDefinitions"), toObject(state_.ownDefinitions)},
            {QStringLiteral("definitionNames"), toObject(state_.definitionNames)},
            {QStringLiteral("instanceNames"), toObject(state_.instanceNames)},
            {QStringLiteral("serial"), state_.serial},
            {QStringLiteral("datum"), QJsonObject{{QStringLiteral("mode"), state_.datum.mode}, {QStringLiteral("origin"), toArray(state_.datum.origin)},
                                                  {QStringLiteral("xAxis"), toArray(state_.datum.xAxis)}, {QStringLiteral("zAxis"), toArray(state_.datum.zAxis)}}}};
}

bool AssemblyEdits::fromJson(const QJsonObject& saved)
{
    setState({});
    if (saved.value(QStringLiteral("version")).toInt() != 1) return saved.isEmpty();
    State state;
    const auto children = saved.value(QStringLiteral("children")).toObject();
    for (auto it = children.begin(); it != children.end(); ++it) {
        QStringList ids;
        for (const auto& id : it.value().toArray()) ids.append(id.toString());
        state.children.insert(it.key(), ids);
    }
    const auto groups = saved.value(QStringLiteral("groups")).toObject();
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        const auto group = it.value().toObject();
        state.groups.insert(it.key(), {group.value(QStringLiteral("name")).toString(), group.value(QStringLiteral("frameOf")).toString(),
                                       group.value(QStringLiteral("role")).toString()});
    }
    state.ownDefinitions = toHash(saved.value(QStringLiteral("ownDefinitions")).toObject());
    state.definitionNames = toHash(saved.value(QStringLiteral("definitionNames")).toObject());
    state.instanceNames = toHash(saved.value(QStringLiteral("instanceNames")).toObject());
    state.serial = saved.value(QStringLiteral("serial")).toInt();
    const auto datum = saved.value(QStringLiteral("datum")).toObject();
    Datum read;
    read.mode = datum.value(QStringLiteral("mode")).toString();
    if (readVector(datum.value(QStringLiteral("origin")), read.origin) && readVector(datum.value(QStringLiteral("xAxis")), read.xAxis)
        && readVector(datum.value(QStringLiteral("zAxis")), read.zAxis) && std::abs(dot(read.xAxis, read.zAxis)) < 1e-6
        && std::abs(dot(read.xAxis, read.xAxis) - 1.0) < 1e-6 && std::abs(dot(read.zAxis, read.zAxis) - 1.0) < 1e-6)
        state.datum = read;

    // Each part of the file has to be in the tree once, and nothing else.
    if (!state.children.isEmpty()) {
        QSet<QString> seen;
        bool valid = true;
        const std::function<void(const QString&)> visit = [&](const QString& parent) {
            for (const auto& id : state.children.value(parent)) {
                const bool group = state.groups.contains(id);
                if (seen.contains(id) || (!group && !source_.contains(id))) {
                    valid = false;
                    return;
                }
                seen.insert(id);
                if (group || isAssembly(id)) visit(id);
                if (!valid) return;
            }
        };
        visit({});
        for (const auto& children : std::as_const(sourceChildren_))
            for (const auto& id : children) valid = valid && (seen.contains(id) || (isAssembly(id) && !isTop(id)));
        if (!valid) return false;
    }
    setState(state);
    return true;
}

} // namespace loupe::app::edit
