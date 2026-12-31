#pragma once

#include "app/edit/AssemblyEdits.h"

#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QVector3D>

namespace loupe::app::edit {

// The user's edits to the open assembly, for QML: renaming (#46), restructuring (#47) and the
// datum, with undo. The controller shows the edited tree and stores the edits.
class AssemblyEditor final : public QObject {
    Q_OBJECT
    // Bumped by every change, so bindings re-read what the invokables say.
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool restructured READ restructured NOTIFY changed)
    Q_PROPERTY(bool renamed READ renamed NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    // What the last edit also did, or why it did nothing.
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    // The datum: "" (none), "move" or "axes"; its origin and axes in assembly millimetres.
    Q_PROPERTY(bool datumSet READ datumSet NOTIFY changed)
    Q_PROPERTY(QString datumMode READ datumMode WRITE setDatumMode NOTIFY changed)
    Q_PROPERTY(QVector3D datumOrigin READ datumOrigin NOTIFY changed)
    Q_PROPERTY(QVector3D datumX READ datumX NOTIFY changed)
    Q_PROPERTY(QVector3D datumY READ datumY NOTIFY changed)
    Q_PROPERTY(QVector3D datumZ READ datumZ NOTIFY changed)
    // How the datum's axes are turned from the file's, in degrees about X, then Y, then Z.
    Q_PROPERTY(QVector3D datumAngles READ datumAngles NOTIFY changed)
    // How the exported model moves: turned by these angles, the same way, then shifted.
    Q_PROPERTY(QVector3D modelAngles READ modelAngles NOTIFY changed)
    Q_PROPERTY(QVector3D datumShift READ datumShift NOTIFY changed)
    // Coordinates are read in the new datum instead of the file's.
    Q_PROPERTY(bool readInDatum READ readInDatum WRITE setReadInDatum NOTIFY changed)

public:
    explicit AssemblyEditor(QObject* parent = nullptr) : QObject(parent) {}

    void open(const QByteArray& snapshotJson, const QJsonObject& saved);
    void close();
    [[nodiscard]] const AssemblyEdits& edits() const noexcept { return edits_; }

    [[nodiscard]] int revision() const noexcept { return revision_; }
    [[nodiscard]] bool ready() const noexcept { return edits_.hasSource(); }
    [[nodiscard]] bool restructured() const noexcept { return edits_.restructured(); }
    [[nodiscard]] bool renamed() const noexcept { return edits_.renamed(); }
    [[nodiscard]] bool canUndo() const noexcept { return !undo_.isEmpty(); }
    [[nodiscard]] bool canRedo() const noexcept { return !redo_.isEmpty(); }
    // When the change that undo would take back, or redo bring back, was made (editClock).
    [[nodiscard]] quint64 undoStamp() const noexcept { return undo_.isEmpty() ? 0 : undo_.last().stamp; }
    [[nodiscard]] quint64 redoStamp() const noexcept { return redo_.isEmpty() ? 0 : redo_.last().stamp; }
    void dropRedo();
    [[nodiscard]] const QString& message() const noexcept { return message_; }

    Q_INVOKABLE [[nodiscard]] bool canRename(const QString& id) const { return edits_.canRename(id); }
    Q_INVOKABLE [[nodiscard]] bool isRenamed(const QString& id) const { return edits_.isRenamed(id); }
    Q_INVOKABLE [[nodiscard]] QString displayName(const QString& id) const { return edits_.displayName(id); }
    Q_INVOKABLE [[nodiscard]] QString sourceName(const QString& id) const { return edits_.sourceName(id); }
    // What a rename of the part starts from.
    Q_INVOKABLE [[nodiscard]] QString partName(const QString& id) const { return edits_.definitionName(id); }
    Q_INVOKABLE [[nodiscard]] int copyCount(const QString& id) const { return edits_.copyCount(id); }
    Q_INVOKABLE [[nodiscard]] QString nameError(const QString& name) const { return AssemblyEdits::nameError(name); }
    Q_INVOKABLE [[nodiscard]] QString nameWarning(const QString& id, const QString& name) const { return edits_.nameWarning(id, name); }
    Q_INVOKABLE bool rename(const QString& id, const QString& name, bool onlyThisInstance);
    Q_INVOKABLE void revertName(const QString& id);
    Q_INVOKABLE bool exportNames(const QUrl& file);
    Q_INVOKABLE bool importNames(const QUrl& file);

    Q_INVOKABLE [[nodiscard]] bool isAssembly(const QString& id) const { return edits_.isAssembly(id); }
    // What the node is in, as the tree shows it: "" at the top.
    Q_INVOKABLE [[nodiscard]] QString parentOf(const QString& id) const { return edits_.visibleParentOf(id); }
    Q_INVOKABLE [[nodiscard]] bool canMove(const QString& id) const { return edits_.canMove(id); }
    Q_INVOKABLE [[nodiscard]] bool canMoveUp(const QString& id) const { return edits_.canMove(id) && edits_.canMove(edits_.visibleParentOf(id)); }
    // Whether the nodes could go into, or beside, this one.
    Q_INVOKABLE [[nodiscard]] bool canDrop(const QStringList& ids, const QString& target, bool into) const;
    // Sub-assemblies the nodes can go into: id, name, depth and whether they are in it now.
    Q_INVOKABLE [[nodiscard]] QVariantList moveTargets(const QStringList& ids) const;
    Q_INVOKABLE bool moveInto(const QStringList& ids, const QString& target);
    // Beside a node in the tree, before or after it.
    Q_INVOKABLE bool moveBeside(const QStringList& ids, const QString& sibling, bool after);
    Q_INVOKABLE bool moveUp(const QStringList& ids);
    // Makes a sub-assembly of the nodes, or an empty one in `parent`; returns its id, or "".
    Q_INVOKABLE QString group(const QStringList& ids);
    Q_INVOKABLE QString addEmptyGroup(const QString& parent);
    Q_INVOKABLE bool dissolve(const QStringList& ids);
    Q_INVOKABLE bool flatten(const QString& id);
    Q_INVOKABLE bool makeUnique(const QString& id);
    Q_INVOKABLE void resetStructure();

    [[nodiscard]] const Datum& datum() const noexcept { return edits_.state().datum; }
    [[nodiscard]] bool datumSet() const { return !datum().mode.isEmpty(); }
    [[nodiscard]] const QString& datumMode() const { return datum().mode; }
    void setDatumMode(const QString& mode);
    [[nodiscard]] QVector3D datumOrigin() const;
    [[nodiscard]] QVector3D datumX() const;
    [[nodiscard]] QVector3D datumY() const;
    [[nodiscard]] QVector3D datumZ() const;
    [[nodiscard]] QVector3D datumShift() const;
    [[nodiscard]] QVector3D datumAngles() const;
    [[nodiscard]] QVector3D modelAngles() const;
    [[nodiscard]] bool readInDatum() const noexcept { return readInDatum_ && datumSet(); }
    void setReadInDatum(bool read);
    Q_INVOKABLE void setDatumOrigin(double x, double y, double z);
    // Turns the datum so that this axis ("x", "y" or "z") points along the direction, with as
    // little other change as there can be. With an axis `kept` still, it points as near the
    // direction as square to that one allows; not at all when the two are parallel.
    Q_INVOKABLE bool alignDatum(const QString& axis, const QVector3D& direction, const QString& kept = {});
    // What alignDatum would come to: {x, y, z}, or empty.
    Q_INVOKABLE [[nodiscard]] QVariantMap alignedDatum(const QString& axis, const QVector3D& direction, const QString& kept = {}) const;
    // The whole datum at once, from another coordinate system: one undo step.
    Q_INVOKABLE void matchDatum(const QVector3D& origin, const QVector3D& xAxis, const QVector3D& zAxis);
    Q_INVOKABLE void setDatumAngles(double x, double y, double z);
    // Turns the datum a number of degrees about one of its own axes.
    Q_INVOKABLE void turnDatum(const QString& axis, double degrees);
    Q_INVOKABLE void clearDatum();
    Q_INVOKABLE [[nodiscard]] QVector3D pointInDatum(const QVector3D& point) const;

    Q_INVOKABLE bool undo();
    Q_INVOKABLE bool redo();
    Q_INVOKABLE void clearMessage() { say({}); }

signals:
    void changed();
    void messageChanged();
    // The tree or a name in it is different: show it again.
    void treeChanged();
    // To be stored for the file.
    void editsChanged();
    void selectRequested(const QStringList& ids);
    // A new edit: nothing undone before it can be brought back, here or elsewhere.
    void edited();

private:
    struct Step { AssemblyEdits::State state; quint64 stamp{}; };
    bool apply(const AssemblyEdits::State& before, const AssemblyEdits::Result& result);
    void setDatum(Datum datum);
    void restore(const AssemblyEdits::State& state);
    void say(const QString& message);

    AssemblyEdits edits_;
    QVector<Step> undo_;
    QVector<Step> redo_;
    QString message_;
    int revision_{};
    bool readInDatum_{true};
};

// Counts the user's edits, of any kind, so that undo can take back the latest one.
[[nodiscard]] quint64 editClock();

} // namespace loupe::app::edit
