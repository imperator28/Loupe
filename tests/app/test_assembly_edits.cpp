#include <QtTest/QTest>

#include "app/edit/AssemblyEditor.h"
#include "core/domain/AssemblyTypes.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>

using loupe::app::edit::AssemblyEditor;
using loupe::app::edit::AssemblyEdits;
using loupe::domain::NodeKind;

namespace {

QJsonObject node(const QString& id, const QString& parent, const NodeKind kind, const QString& name, const QString& role = {},
                 const QString& definition = {}, const QString& definitionName = {})
{
    QJsonObject object{{QStringLiteral("id"), id}, {QStringLiteral("parentId"), parent}, {QStringLiteral("kind"), static_cast<int>(kind)},
                       {QStringLiteral("name"), name}, {QStringLiteral("definitionId"), QString{}}};
    if (!role.isEmpty()) object.insert(QStringLiteral("componentPath"), role);
    if (!definitionName.isEmpty()) object.insert(QStringLiteral("definitionName"), definitionName);
    if (definition.isEmpty()) return object;
    object.insert(kind == NodeKind::Occurrence ? QStringLiteral("definitionId") : QStringLiteral("assemblyDefinition"), definition);
    return object;
}

// Machine: a Base, and two Carriages with a Plate, two Screws and a Block of two solids each.
QByteArray machine()
{
    QJsonArray nodes;
    for (const auto& name : {"Base", "Plate", "Screw", "Block"})
        nodes.append(node(QStringLiteral("d-%1").arg(QString::fromLatin1(name)), {}, NodeKind::Definition, QString::fromLatin1(name)));
    nodes.append(node(QStringLiteral("root"), {}, NodeKind::Root, QStringLiteral("Machine"), QStringLiteral("0:1"), QStringLiteral("0:1")));
    nodes.append(node(QStringLiteral("base"), QStringLiteral("root"), NodeKind::Occurrence, QStringLiteral("Base:1"), QStringLiteral("0:1:1"),
                      QStringLiteral("d-Base"), QStringLiteral("Base")));
    for (const auto& copy : {QStringLiteral("1"), QStringLiteral("2")}) {
        const auto id = QStringLiteral("c") + copy;
        nodes.append(node(id, QStringLiteral("root"), NodeKind::Subassembly, QStringLiteral("Carriage:") + copy, QStringLiteral("0:1:c") + copy,
                          QStringLiteral("0:2"), QStringLiteral("Carriage")));
        nodes.append(node(id + QStringLiteral("-plate"), id, NodeKind::Occurrence, QStringLiteral("Plate:1"), QStringLiteral("0:2:1"),
                          QStringLiteral("d-Plate"), QStringLiteral("Plate")));
        for (const auto& screw : {QStringLiteral("1"), QStringLiteral("2")})
            nodes.append(node(id + QStringLiteral("-screw") + screw, id, NodeKind::Occurrence, QStringLiteral("Screw:") + screw,
                              QStringLiteral("0:2:s") + screw, QStringLiteral("d-Screw"), QStringLiteral("Screw")));
        nodes.append(node(id + QStringLiteral("-block"), id, NodeKind::Occurrence, QStringLiteral("Block"), QStringLiteral("0:2:4"), QStringLiteral("d-Block")));
        for (const auto& solid : {QStringLiteral("1"), QStringLiteral("2")})
            nodes.append(node(id + QStringLiteral("-block-") + solid, id + QStringLiteral("-block"), NodeKind::Body, QStringLiteral("SOLID")));
    }
    return QJsonDocument(QJsonObject{{QStringLiteral("nodes"), nodes}}).toJson(QJsonDocument::Compact);
}

// "id(child,child(…))" of the tree as shown.
QString shape(const AssemblyEdits& edits, const QString& id = QStringLiteral("root"))
{
    QStringList children;
    for (const auto& child : edits.childrenOf(id)) children.append(shape(edits, child));
    return children.isEmpty() ? id : QStringLiteral("%1(%2)").arg(id, children.join(QLatin1Char(',')));
}

QHash<QString, QJsonObject> shownNodes(const AssemblyEdits& edits)
{
    QHash<QString, QJsonObject> result;
    for (const auto& value : QJsonDocument::fromJson(edits.displaySnapshot()).object().value(QStringLiteral("nodes")).toArray())
        result.insert(value.toObject().value(QStringLiteral("id")).toString(), value.toObject());
    return result;
}

const auto kAsImported = QStringLiteral("root(base,c1(c1-plate,c1-screw1,c1-screw2,c1-block),c2(c2-plate,c2-screw1,c2-screw2,c2-block))");

} // namespace

class AssemblyEditsTest final : public QObject {
    Q_OBJECT

private slots:
    void init() { edits_.setSource(machine()); }
    void renamingAPartRenamesEveryCopyAndKeepsTheirNumbers();
    void renamingOneCopyLeavesTheOthers();
    void namesGoOutAndInAsAList();
    void aMoveInsideASharedSubassemblyIsMadeInEveryCopy();
    void movingOutOfOneCopyTakesTheSamePartOutOfTheOthers();
    void movingBetweenCopiesMakesThemDifferent();
    void reorderingPutsPartsBeforeAndAfter();
    void whatCannotGoTogetherIsRefused();
    void groupsAreMadeWhereTheirPartsAre();
    void groupingAcrossSubassembliesMakesOneGroup();
    void dissolvingAndFlatteningKeepTheOrder();
    void movingUpALevelLandsAfterTheSubassembly();
    void aUniqueCopyIsEditedAlone();
    void editsComeBackFromStorageAndNotForAnotherFile();
    void nothingLeftToDoLeavesNoTrace();
    void undoAndRedoStepThroughEverything();
    void theDatumTurnsRightHanded();
    void anyTwoAxesDefineTheDatum();
    void typedAnglesReadBack();

private:
    AssemblyEdits edits_;
};

void AssemblyEditsTest::renamingAPartRenamesEveryCopyAndKeepsTheirNumbers()
{
    QVERIFY(!edits_.canRename(QStringLiteral("c1-block-1")));
    QCOMPARE(edits_.copyCount(QStringLiteral("c1-screw1")), 4);
    const auto result = edits_.rename(QStringLiteral("c1-screw1"), QStringLiteral("  M3 x 12 "), false);
    QVERIFY(result.changed);
    QCOMPARE(edits_.displayName(QStringLiteral("c1-screw1")), QStringLiteral("M3 x 12:1"));
    QCOMPARE(edits_.displayName(QStringLiteral("c2-screw2")), QStringLiteral("M3 x 12:2"));
    QCOMPARE(edits_.definitionName(QStringLiteral("c2-screw2")), QStringLiteral("M3 x 12"));
    QCOMPARE(edits_.sourceName(QStringLiteral("c1-screw1")), QStringLiteral("Screw:1"));
    const auto shown = shownNodes(edits_);
    QCOMPARE(shown.value(QStringLiteral("d-Screw")).value(QStringLiteral("name")).toString(), QStringLiteral("M3 x 12"));
    QCOMPARE(shown.value(QStringLiteral("c1-screw1")).value(QStringLiteral("name")).toString(), QStringLiteral("M3 x 12:1"));
    QCOMPARE(shown.value(QStringLiteral("c1-block-1")).value(QStringLiteral("parentId")).toString(), QStringLiteral("c1-block"));

    const auto structure = edits_.exportStructure(true);
    QVERIFY(!structure.contains(QStringLiteral("children")));
    QCOMPARE(structure.value(QStringLiteral("definitionNames")).toObject().size(), 4);
    QCOMPARE(structure.value(QStringLiteral("instanceNames")).toObject().value(QStringLiteral("c2-screw1")).toString(), QStringLiteral("M3 x 12:1"));

    // The name it had is no rename at all.
    QVERIFY(edits_.rename(QStringLiteral("c2-screw1"), QStringLiteral("Screw"), false).changed);
    QVERIFY(!edits_.renamed());
    QVERIFY(edits_.exportStructure(true).isEmpty());

    QVERIFY(!AssemblyEdits::nameError(QStringLiteral("  ")).isEmpty());
    QVERIFY(!AssemblyEdits::nameError(QStringLiteral("a\nb")).isEmpty());
    QVERIFY(!edits_.nameWarning(QStringLiteral("base"), QStringLiteral("Plate")).isEmpty());
    QVERIFY(!edits_.nameWarning(QStringLiteral("base"), QStringLiteral("a/b")).isEmpty());
    QVERIFY(edits_.nameWarning(QStringLiteral("base"), QStringLiteral("Bed")).isEmpty());
}

void AssemblyEditsTest::renamingOneCopyLeavesTheOthers()
{
    QVERIFY(edits_.rename(QStringLiteral("c1"), QStringLiteral("Left carriage"), true).changed);
    QCOMPARE(edits_.displayName(QStringLiteral("c1")), QStringLiteral("Left carriage"));
    QCOMPARE(edits_.displayName(QStringLiteral("c2")), QStringLiteral("Carriage:2"));
    // One screw of the carriage is that screw in each carriage: they are one definition.
    QVERIFY(edits_.rename(QStringLiteral("c1-screw1"), QStringLiteral("Front screw"), true).changed);
    QCOMPARE(edits_.displayName(QStringLiteral("c2-screw1")), QStringLiteral("Front screw"));
    QCOMPARE(edits_.displayName(QStringLiteral("c2-screw2")), QStringLiteral("Screw:2"));
    QVERIFY(edits_.revertName(QStringLiteral("c1-screw1")).changed);
    QCOMPARE(edits_.displayName(QStringLiteral("c2-screw1")), QStringLiteral("Screw:1"));
}

void AssemblyEditsTest::namesGoOutAndInAsAList()
{
    QVERIFY(edits_.rename(QStringLiteral("base"), QStringLiteral("Bed, 200 \"long\""), false).changed);
    const auto csv = edits_.namesCsv();
    QVERIFY(csv.contains(QStringLiteral("Base,\"Bed, 200 \"\"long\"\"\"\n")));
    QCOMPARE(csv.count(QStringLiteral("Screw")), 1);
    edits_.setState({});
    QVERIFY(edits_.applyNamesCsv(csv).changed);
    QCOMPARE(edits_.definitionName(QStringLiteral("base")), QStringLiteral("Bed, 200 \"long\""));
    // As a German Excel writes it.
    const auto result = edits_.applyNamesCsv(QStringLiteral("\uFEFFOriginal name;New name\r\nScrew;M3\r\nNo such;X\r\nPlate;\r\n"));
    QVERIFY(result.changed);
    QVERIFY(result.message.contains(QStringLiteral("No such")));
    QCOMPARE(edits_.displayName(QStringLiteral("c1-screw2")), QStringLiteral("M3:2"));
    QCOMPARE(edits_.definitionName(QStringLiteral("c1-plate")), QStringLiteral("Plate"));
}

void AssemblyEditsTest::aMoveInsideASharedSubassemblyIsMadeInEveryCopy()
{
    const auto made = edits_.addEmptyGroup(QStringLiteral("c1"), QStringLiteral("Fasteners"));
    QVERIFY(made.changed);
    const auto group = made.nodes.front();
    QCOMPARE(edits_.childrenOf(QStringLiteral("c2")).size(), 5);
    const auto result = edits_.move({QStringLiteral("c1-screw1"), QStringLiteral("c1-screw2")}, group, {});
    QVERIFY(result.changed);
    QCOMPARE(edits_.childrenOf(group), (QStringList{QStringLiteral("c1-screw1"), QStringLiteral("c1-screw2")}));
    const auto other = edits_.childrenOf(QStringLiteral("c2")).back();
    QCOMPARE(edits_.childrenOf(other), (QStringList{QStringLiteral("c2-screw1"), QStringLiteral("c2-screw2")}));
    // Still one Carriage, used twice.
    QCOMPARE(edits_.copyCount(QStringLiteral("c1")), 2);
    const auto groups = edits_.exportStructure(false).value(QStringLiteral("groups")).toObject();
    QCOMPARE(groups.value(other).toObject().value(QStringLiteral("frameOf")).toString(), QStringLiteral("c2"));
    QCOMPARE(groups.value(other).toObject().value(QStringLiteral("name")).toString(), QStringLiteral("Fasteners"));
}

void AssemblyEditsTest::movingOutOfOneCopyTakesTheSamePartOutOfTheOthers()
{
    const auto result = edits_.move({QStringLiteral("c1-plate")}, QStringLiteral("root"), {});
    QVERIFY(result.changed);
    QVERIFY(result.message.contains(QStringLiteral("Carriage")));
    QCOMPARE(shape(edits_), QStringLiteral("root(base,c1(c1-screw1,c1-screw2,c1-block),c2(c2-screw1,c2-screw2,c2-block),c1-plate,c2-plate)"));
    QCOMPARE(edits_.copyCount(QStringLiteral("c1")), 2);
}

void AssemblyEditsTest::movingBetweenCopiesMakesThemDifferent()
{
    const auto result = edits_.move({QStringLiteral("c1-plate")}, QStringLiteral("c2"), {});
    QVERIFY(result.changed);
    QCOMPARE(edits_.childrenOf(QStringLiteral("c1")).size(), 3);
    QCOMPARE(edits_.childrenOf(QStringLiteral("c2")).size(), 5);
    QCOMPARE(edits_.copyCount(QStringLiteral("c1")), 1);
    const QSet<QString> names{edits_.definitionName(QStringLiteral("c1")), edits_.definitionName(QStringLiteral("c2"))};
    QCOMPARE(names, (QSet<QString>{QStringLiteral("Carriage"), QStringLiteral("Carriage-2")}));
}

void AssemblyEditsTest::reorderingPutsPartsBeforeAndAfter()
{
    QVERIFY(edits_.move({QStringLiteral("c1")}, {}, QStringLiteral("base")).changed);
    QCOMPARE(edits_.childrenOf(QStringLiteral("root")), (QStringList{QStringLiteral("c1"), QStringLiteral("base"), QStringLiteral("c2")}));
    // Beside itself, or one that goes along: nothing to do.
    QVERIFY(!edits_.move({QStringLiteral("c1"), QStringLiteral("base")}, {}, QStringLiteral("c1")).changed);
    QVERIFY(edits_.move({QStringLiteral("c1-block")}, {}, QStringLiteral("c1-screw1")).changed);
    QCOMPARE(edits_.childrenOf(QStringLiteral("c2")), (QStringList{QStringLiteral("c2-plate"), QStringLiteral("c2-block"), QStringLiteral("c2-screw1"),
                                                                   QStringLiteral("c2-screw2")}));
}

void AssemblyEditsTest::whatCannotGoTogetherIsRefused()
{
    QVERIFY(!edits_.move({QStringLiteral("root")}, QStringLiteral("c1"), {}).changed);
    QVERIFY(!edits_.move({QStringLiteral("c1-block-1")}, QStringLiteral("root"), {}).changed);
    QVERIFY(!edits_.move({QStringLiteral("base")}, QStringLiteral("c1-plate"), {}).changed);
    QVERIFY(!edits_.move({QStringLiteral("c1")}, QStringLiteral("c1"), {}).changed);
    QVERIFY(!edits_.move({QStringLiteral("base")}, {}, {}).changed);
    QVERIFY(!edits_.dissolve({QStringLiteral("base")}).changed);
    QVERIFY(!edits_.dissolve({QStringLiteral("root")}).changed);
    QVERIFY(!edits_.makeUnique(QStringLiteral("root")).changed);
    QVERIFY(!edits_.restructured());
    // A carriage goes in the other: then they are not the same any more.
    QVERIFY(edits_.move({QStringLiteral("c1")}, QStringLiteral("c2"), {}).changed);
    QCOMPARE(edits_.parentOf(QStringLiteral("c1")), QStringLiteral("c2"));
    QCOMPARE(edits_.copyCount(QStringLiteral("c1")), 1);
}

void AssemblyEditsTest::groupsAreMadeWhereTheirPartsAre()
{
    const auto result = edits_.group({QStringLiteral("c1-screw1"), QStringLiteral("c1-screw2")}, QStringLiteral("New sub-assembly"));
    QVERIFY(result.changed);
    const auto group = result.nodes.front();
    QCOMPARE(edits_.childrenOf(QStringLiteral("c1")), (QStringList{QStringLiteral("c1-plate"), group, QStringLiteral("c1-block")}));
    QCOMPARE(edits_.childrenOf(QStringLiteral("c2")).size(), 3);
    QCOMPARE(edits_.copyCount(group), 2);
    QCOMPARE(edits_.copyCount(QStringLiteral("c1")), 2);
    // Renaming it renames both.
    QVERIFY(edits_.rename(group, QStringLiteral("Fasteners"), false).changed);
    QCOMPARE(edits_.displayName(edits_.childrenOf(QStringLiteral("c2")).at(1)), QStringLiteral("Fasteners"));
    QVERIFY(edits_.resetStructure().changed);
    QCOMPARE(shape(edits_), kAsImported);
    QVERIFY(!edits_.renamed());
}

void AssemblyEditsTest::groupingAcrossSubassembliesMakesOneGroup()
{
    const auto result = edits_.group({QStringLiteral("base"), QStringLiteral("c1-plate"), QStringLiteral("c2-plate")}, QStringLiteral("Plates"));
    QVERIFY(result.changed);
    const auto group = result.nodes.front();
    QCOMPARE(edits_.childrenOf(QStringLiteral("root")), (QStringList{group, QStringLiteral("c1"), QStringLiteral("c2")}));
    QCOMPARE(edits_.childrenOf(group), (QStringList{QStringLiteral("base"), QStringLiteral("c1-plate"), QStringLiteral("c2-plate")}));
    QCOMPARE(edits_.copyCount(QStringLiteral("c1")), 2);
}

void AssemblyEditsTest::dissolvingAndFlatteningKeepTheOrder()
{
    QVERIFY(edits_.dissolve({QStringLiteral("c1")}).changed);
    QCOMPARE(shape(edits_), QStringLiteral("root(base,c1-plate,c1-screw1,c1-screw2,c1-block,c2(c2-plate,c2-screw1,c2-screw2,c2-block))"));
    QVERIFY(!shownNodes(edits_).contains(QStringLiteral("c1")));
    QCOMPARE(shownNodes(edits_).value(QStringLiteral("c1-plate")).value(QStringLiteral("parentId")).toString(), QStringLiteral("root"));
    edits_.setState({});
    QVERIFY(edits_.flatten(QStringLiteral("root")).changed);
    QCOMPARE(edits_.childrenOf(QStringLiteral("root")).size(), 9);
    QVERIFY(!edits_.flatten(QStringLiteral("root")).changed);
}

void AssemblyEditsTest::movingUpALevelLandsAfterTheSubassembly()
{
    QVERIFY(edits_.makeUnique(QStringLiteral("c1")).changed);
    QVERIFY(edits_.moveUp({QStringLiteral("c1-screw1"), QStringLiteral("c1-screw2")}).changed);
    QCOMPARE(edits_.childrenOf(QStringLiteral("root")), (QStringList{QStringLiteral("base"), QStringLiteral("c1"), QStringLiteral("c1-screw1"),
                                                                     QStringLiteral("c1-screw2"), QStringLiteral("c2")}));
    QVERIFY(!edits_.moveUp({QStringLiteral("base")}).changed);
}

void AssemblyEditsTest::aUniqueCopyIsEditedAlone()
{
    const auto result = edits_.makeUnique(QStringLiteral("c2"));
    QVERIFY(result.changed);
    QCOMPARE(edits_.definitionName(QStringLiteral("c2")), QStringLiteral("Carriage-2"));
    QCOMPARE(edits_.definitionName(QStringLiteral("c1")), QStringLiteral("Carriage"));
    QVERIFY(edits_.move({QStringLiteral("c2-plate")}, QStringLiteral("root"), {}).changed);
    QCOMPARE(edits_.childrenOf(QStringLiteral("c1")).size(), 4);
    QCOMPARE(edits_.childrenOf(QStringLiteral("c2")).size(), 3);
    QVERIFY(!edits_.makeUnique(QStringLiteral("c2")).changed);
}

void AssemblyEditsTest::editsComeBackFromStorageAndNotForAnotherFile()
{
    QVERIFY(edits_.group({QStringLiteral("c1-screw1"), QStringLiteral("c1-screw2")}, QStringLiteral("Fasteners")).changed);
    QVERIFY(edits_.makeUnique(QStringLiteral("c1")).changed);
    QVERIFY(edits_.rename(QStringLiteral("base"), QStringLiteral("Bed"), false).changed);
    const auto saved = edits_.toJson();
    const auto state = edits_.state();
    AssemblyEdits again;
    again.setSource(machine());
    QVERIFY(again.fromJson(QJsonDocument::fromJson(QJsonDocument(saved).toJson()).object()));
    QVERIFY(again.state() == state);
    QCOMPARE(again.displaySnapshot(), edits_.displaySnapshot());

    auto other = machine();
    other.replace("c1-plate", "x1-plate");
    again.setSource(other);
    QVERIFY(!again.fromJson(saved));
    QVERIFY(!again.restructured());
    QVERIFY(again.fromJson({}));
}

void AssemblyEditsTest::nothingLeftToDoLeavesNoTrace()
{
    QVERIFY(edits_.move({QStringLiteral("base")}, QStringLiteral("root"), {}).changed);
    QVERIFY(edits_.restructured());
    QVERIFY(edits_.move({QStringLiteral("base")}, {}, QStringLiteral("c1")).changed);
    QVERIFY(!edits_.restructured());
    QVERIFY(edits_.toJson().isEmpty());
}

void AssemblyEditsTest::undoAndRedoStepThroughEverything()
{
    AssemblyEditor editor;
    editor.open(machine(), {});
    QSignalSpy trees(&editor, &AssemblyEditor::treeChanged);
    QSignalSpy saves(&editor, &AssemblyEditor::editsChanged);
    const auto group = editor.group({QStringLiteral("base"), QStringLiteral("c1")});
    QVERIFY(!group.isEmpty());
    QVERIFY(editor.rename(group, QStringLiteral("Frame"), false));
    editor.setDatumOrigin(10.0, 20.0, 30.0);
    QCOMPARE(trees.count(), 2);
    QCOMPARE(saves.count(), 3);
    QVERIFY(editor.undo());
    QVERIFY(!editor.datumSet());
    QCOMPARE(trees.count(), 2);
    QVERIFY(editor.undo());
    QCOMPARE(editor.displayName(group), QStringLiteral("New sub-assembly"));
    QVERIFY(editor.undo());
    QVERIFY(!editor.restructured());
    QVERIFY(!editor.undo());
    QVERIFY(editor.redo() && editor.redo() && editor.redo());
    QVERIFY(!editor.canRedo());
    QCOMPARE(editor.displayName(group), QStringLiteral("Frame"));
    QCOMPARE(editor.datumOrigin(), QVector3D(10, 20, 30));
    // A refused edit is no step.
    QVERIFY(!editor.moveInto({QStringLiteral("root")}, group));
    QVERIFY(!editor.message().isEmpty());
    QVERIFY(editor.undo());
    QVERIFY(!editor.datumSet());

    const auto targets = editor.moveTargets({QStringLiteral("c1")});
    QStringList ids;
    for (const auto& target : targets) ids.append(target.toMap().value(QStringLiteral("nodeId")).toString());
    QCOMPARE(ids, (QStringList{QStringLiteral("root"), group, QStringLiteral("c2")}));
    QVERIFY(targets.at(1).toMap().value(QStringLiteral("current")).toBool());

    QTemporaryDir folder;
    const auto file = QUrl::fromLocalFile(folder.filePath(QStringLiteral("names.csv")));
    QVERIFY(editor.exportNames(file));
    QFile csv(file.toLocalFile());
    QVERIFY(csv.open(QIODevice::ReadWrite));
    auto text = csv.readAll();
    text.replace("Screw,", "Screw,M3");
    csv.resize(0);
    csv.seek(0);
    csv.write(text);
    csv.close();
    QVERIFY(editor.importNames(file));
    QCOMPARE(editor.displayName(QStringLiteral("c1-screw1")), QStringLiteral("M3:1"));
}

void AssemblyEditsTest::theDatumTurnsRightHanded()
{
    AssemblyEditor editor;
    editor.open(machine(), {});
    editor.setDatumOrigin(100.0, 50.0, 10.0);
    // A face looking along +Y becomes the top; an edge along +Z then the X axis.
    QVERIFY(editor.alignDatum(QStringLiteral("z"), QVector3D(1e-6F, 1.0F, 0.0F)));
    QCOMPARE(editor.datumZ(), QVector3D(0, 1, 0));
    QVERIFY(editor.alignDatum(QStringLiteral("x"), QVector3D(0.0F, 0.3F, 1.0F), QStringLiteral("z")));
    QCOMPARE(editor.datumX(), QVector3D(0, 0, 1));
    QCOMPARE(editor.datumY(), QVector3D(1, 0, 0));
    QCOMPARE(QVector3D::crossProduct(editor.datumX(), editor.datumY()), editor.datumZ());
    // X cannot go along Z.
    QVERIFY(!editor.alignDatum(QStringLiteral("x"), QVector3D(0.0F, -1.0F, 0.0F), QStringLiteral("z")));
    // A corner at the datum is the new origin; a point above the face has a positive Z.
    QCOMPARE(editor.pointInDatum(QVector3D(100, 50, 10)), QVector3D(0, 0, 0));
    QCOMPARE(editor.pointInDatum(QVector3D(103, 55, 17)), QVector3D(7, 3, 5));
    QCOMPARE(editor.datumShift(), QVector3D(-10, -100, -50));
    editor.setReadInDatum(false);
    QCOMPARE(editor.pointInDatum(QVector3D(103, 55, 17)), QVector3D(103, 55, 17));

    const auto datum = editor.edits().exportStructure(true).value(QStringLiteral("datum")).toObject();
    QCOMPARE(datum.value(QStringLiteral("mode")).toString(), QStringLiteral("move"));
    QCOMPARE(datum.value(QStringLiteral("zAxis")).toArray().at(1).toDouble(), 1.0);
    QVERIFY(editor.edits().exportStructure(false).isEmpty());
    editor.setDatumMode(QStringLiteral("axes"));
    QCOMPARE(editor.datumMode(), QStringLiteral("axes"));
    editor.clearDatum();
    QVERIFY(!editor.datumSet());
    QCOMPARE(editor.datumX(), QVector3D(1, 0, 0));
}

void AssemblyEditsTest::anyTwoAxesDefineTheDatum()
{
    AssemblyEditor editor;
    editor.open(machine(), {});
    const auto first = QVector3D(1, 2, 2).normalized();
    const QVector3D second(0.2F, -1.0F, 3.0F);
    const QStringList axes{QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("z")};
    const auto read = [&](const QString& axis) { return axis == u"x" ? editor.datumX() : axis == u"y" ? editor.datumY() : editor.datumZ(); };
    for (const auto& one : axes) {
        for (const auto& other : axes) {
            if (one == other) continue;
            editor.clearDatum();
            // The first is exactly as picked, the second as near as square to it allows.
            QVERIFY(editor.alignDatum(one, first));
            const auto expected = editor.alignedDatum(other, second, one);
            QVERIFY(editor.alignDatum(other, second, one));
            QVERIFY((read(one) - first).length() < 1e-5F);
            const auto squared = (second - QVector3D::dotProduct(second, first) * first).normalized();
            QVERIFY((read(other) - squared).length() < 1e-5F);
            QVERIFY((QVector3D::crossProduct(editor.datumX(), editor.datumY()) - editor.datumZ()).length() < 1e-5F);
            for (const auto& axis : axes) QCOMPARE(expected.value(axis).value<QVector3D>(), read(axis));
            // Along the first there is nothing to go by.
            QVERIFY(!editor.alignDatum(other, -first, one));
            QVERIFY(editor.alignedDatum(other, first, one).isEmpty());
        }
    }
}

void AssemblyEditsTest::typedAnglesReadBack()
{
    AssemblyEditor editor;
    editor.open(machine(), {});
    for (const auto& angles : {QVector3D(90, 0, 0), QVector3D(0, 0, -90), QVector3D(10, 20, 30), QVector3D(-35, 5, 170)}) {
        editor.setDatumAngles(angles.x(), angles.y(), angles.z());
        QVERIFY((editor.datumAngles() - angles).length() < 1e-3F);
    }
    // Y up to Z up: the axes turn one way, the model the other.
    editor.clearDatum();
    editor.turnDatum(QStringLiteral("x"), -90.0);
    QCOMPARE(editor.datumZ(), QVector3D(0, 1, 0));
    QCOMPARE(editor.datumAngles(), QVector3D(-90, 0, 0));
    QCOMPARE(editor.modelAngles(), QVector3D(90, 0, 0));
    // Four quarter turns are none.
    editor.setDatumAngles(0.0, 0.0, 0.0);
    for (int turn = 0; turn < 4; ++turn) editor.turnDatum(QStringLiteral("x"), 90.0);
    QVERIFY(!editor.datum().moved());
    editor.turnDatum(QStringLiteral("x"), 90.0);
    QCOMPARE(editor.datumZ(), QVector3D(0, -1, 0));
}

QTEST_GUILESS_MAIN(AssemblyEditsTest)
#include "test_assembly_edits.moc"
