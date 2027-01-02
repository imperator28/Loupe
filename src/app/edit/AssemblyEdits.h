#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <array>

namespace loupe::app::edit {

using Vector = std::array<double, 3>;

// Where the user wants the file's origin (#46): a point and two directions, in assembly
// millimetres. The third axis follows, right-handed.
struct Datum {
    // "" for none, "move" to move the geometry, "axes" to write a coordinate system.
    QString mode;
    Vector origin{0.0, 0.0, 0.0};
    Vector xAxis{1.0, 0.0, 0.0};
    Vector zAxis{0.0, 0.0, 1.0};

    [[nodiscard]] Vector yAxis() const;
    // It is somewhere other than the file's own.
    [[nodiscard]] bool moved() const;
    // A point, or a direction, of the file as the datum has it.
    [[nodiscard]] Vector pointFromFile(const Vector& point) const;
    [[nodiscard]] Vector directionFromFile(const Vector& direction) const;
    bool operator==(const Datum&) const = default;
};

// The user's edits to an assembly: names (#46), the tree (#47) and the datum, worked out on
// top of the file's own tree, which stays as it was imported. Nothing here moves a part in
// space; a part's place is the file's, whatever sub-assembly it is in.
//
// A sub-assembly used several times has one definition, so a change inside one copy is made
// in every copy that is still the same ("linked"). A copy that comes out different gets a
// definition, and a name, of its own.
class AssemblyEdits final {
public:
    struct Group {
        QString name;
        QString frameOf;   // the file's sub-assembly it was made in; "" for the top
        QString role;      // the same for the one made in each copy of a sub-assembly
        bool operator==(const Group&) const = default;
    };
    // All of the edits, by value: undo keeps earlier ones, and this is what is saved.
    struct State {
        // Every assembly's components, "" for the top level; empty while the tree is the file's.
        QHash<QString, QStringList> children;
        QHash<QString, Group> groups;
        // Copies that have a definition of their own, by node.
        QHash<QString, QString> ownDefinitions;
        // Names by definition (linkKey), and of single copies by node.
        QHash<QString, QString> definitionNames;
        QHash<QString, QString> instanceNames;
        Datum datum;
        int serial{};
        bool operator==(const State&) const = default;
    };
    struct Result {
        bool changed{false};
        QString message;     // why not, or what else it did
        QStringList nodes;   // what to select afterwards
    };

    // The file's tree. Clears the edits.
    void setSource(const QByteArray& snapshotJson);
    [[nodiscard]] bool hasSource() const noexcept { return !order_.isEmpty(); }

    [[nodiscard]] const State& state() const noexcept { return state_; }
    void setState(const State& state);
    [[nodiscard]] QJsonObject toJson() const;
    // False, leaving no edits, when they are not of this file's tree.
    bool fromJson(const QJsonObject& saved);

    [[nodiscard]] bool restructured() const noexcept { return !state_.children.isEmpty(); }
    [[nodiscard]] bool renamed() const noexcept { return !state_.definitionNames.isEmpty() || !state_.instanceNames.isEmpty(); }
    // The snapshot as edited, for everything that shows the tree.
    [[nodiscard]] QByteArray displaySnapshot() const;
    // What the worker applies when it writes a file; empty when there is nothing to.
    [[nodiscard]] QJsonObject exportStructure(bool withDatum) const;

    [[nodiscard]] QString displayName(const QString& id) const;
    [[nodiscard]] QString sourceName(const QString& id) const;
    [[nodiscard]] QString definitionName(const QString& id) const;
    [[nodiscard]] bool canRename(const QString& id) const;
    [[nodiscard]] bool isRenamed(const QString& id) const;
    [[nodiscard]] bool isAssembly(const QString& id) const;
    [[nodiscard]] bool canMove(const QString& id) const;
    [[nodiscard]] QString parentOf(const QString& id) const { return parents_.value(id); }
    // As the tree shows it, past sub-assemblies it does not show ("COMPOUND").
    [[nodiscard]] QString visibleParentOf(const QString& id) const;
    [[nodiscard]] QStringList childrenOf(const QString& id) const { return tree().value(id); }
    [[nodiscard]] bool contains(const QString& ancestor, const QString& id) const;
    // How many copies share this one's definition, itself included.
    [[nodiscard]] int copyCount(const QString& id) const;
    // Every sub-assembly as the tree shows them, top first.
    [[nodiscard]] QStringList assemblies() const;

    // "" when the name can be used; otherwise what is wrong with it.
    [[nodiscard]] static QString nameError(const QString& name);
    // Something to know about a usable name, or "".
    [[nodiscard]] QString nameWarning(const QString& id, const QString& name) const;
    Result rename(const QString& id, const QString& name, bool onlyThisInstance);
    Result revertName(const QString& id);
    // "original name, new name" for every part and sub-assembly, and back.
    [[nodiscard]] QString namesCsv() const;
    Result applyNamesCsv(const QString& csv);

    // Into `target`, before `before` in it or at its end. `before` may sit in a sub-assembly
    // the tree does not show; it then goes there.
    Result move(const QStringList& ids, const QString& target, const QString& before);
    Result group(const QStringList& ids, const QString& name);
    Result addEmptyGroup(const QString& parent, const QString& name);
    // Its components take its place. With `all`, those of every sub-assembly in it too, and it stays.
    Result dissolve(const QStringList& ids);
    Result flatten(const QString& id);
    Result moveUp(const QStringList& ids);
    Result makeUnique(const QString& id);
    Result resetStructure();

private:
    struct SourceNode {
        QString id;
        QString parentId;
        int kind{};
        QString name;
        QString role;
        QString definition;       // linkKey while it has none of its own
        QString definitionName;
    };

    [[nodiscard]] const QHash<QString, QStringList>& tree() const { return state_.children.isEmpty() ? sourceChildren_ : state_.children; }
    void beginStructureEdit();
    void rebuildParents();
    // Puts the state back to `before` when nothing came of it.
    Result finish(const State& before, Result result);
    [[nodiscard]] QString linkKey(const QString& id) const;
    [[nodiscard]] QString roleOf(const QString& id) const;
    [[nodiscard]] bool isWrapper(const QString& id) const;
    [[nodiscard]] bool isTop(const QString& id) const;
    [[nodiscard]] QStringList copiesOf(const QString& id) const;
    [[nodiscard]] QStringList inTreeOrder(const QStringList& ids) const;
    // Only those not inside another of them.
    [[nodiscard]] QStringList topmost(const QStringList& ids) const;
    [[nodiscard]] QString childInRole(const QString& parent, const QString& child) const;
    // The same component in every other linked copy of the sub-assembly it is in.
    [[nodiscard]] QStringList counterparts(const QString& id) const;
    // Where `target` is as seen from `otherParent`, a linked copy of `parent`; "" for nowhere.
    [[nodiscard]] QString counterpartTarget(const QString& parent, const QString& target, const QString& otherParent, bool& found) const;
    void place(const QString& id, const QString& target, const QString& before);
    QString splitDiverged(QSet<QString> touched);
    [[nodiscard]] QString numberedName(const QString& name) const;
    [[nodiscard]] QSet<QString> definitionNamesInUse(const QString& exceptKey = {}) const;
    [[nodiscard]] QStringList walk(const QString& from) const;
    void normalise();
    [[nodiscard]] static QString derivedName(const QString& instance, const QString& oldName, const QString& newName);

    QJsonObject snapshot_;
    QHash<QString, SourceNode> source_;
    QStringList order_;
    QHash<QString, QStringList> sourceChildren_;
    QHash<QString, QStringList> solids_;
    QHash<QString, QString> parents_;
    State state_;
};

// The names of nodes that only wrap geometry in a file, not something an engineer named.
[[nodiscard]] bool isImplementationName(const QString& name);

} // namespace loupe::app::edit
