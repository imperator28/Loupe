#include <QtTest/QTest>
#include <QCoreApplication>
#include <QFileInfo>
#include <QDir>
#include <QSignalSpy>
#include <QVector3D>
#include <QStandardPaths>
#include <QSettings>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QClipboard>
#include <QColor>
#include <QGuiApplication>
#include <QMimeData>
#include <QPainter>
#include <QSvgRenderer>
#include <QFile>
#include <QFontMetricsF>
#include <QTemporaryDir>
#include <QPointer>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <numbers>

#include "app/ApplicationController.h"
#include "app/DocumentTabs.h"
#include "app/drawing/DrawingWorkspaceController.h"
#include "app/export/ExportWorkspaceController.h"
#include "app/models/AssemblyTreeModel.h"
#include "app/platform/SessionStore.h"
#include "app/tools/SectionController.h"
#include "core/domain/AssemblyTypes.h"
#include "fixtures/FixtureFactory.h"

namespace {
// QtTest's report is buffered when stdout is a pipe, so a process that dies before
// exit loses all of it. Unbuffered, each line reaches the CI log as it is written.
[[maybe_unused]] const int unbufferedStdout = std::setvbuf(stdout, nullptr, _IONBF, 0);
} // namespace

class ApplicationControllerTest final : public QObject
{
    Q_OBJECT

private slots:
    void inspectIsDefaultWorkspace();
    void tabsOpenAFileIntoAnEmptyTabOrANewOne();
    void comesBackAsItWasLeftAfterARestart();
    void aDrawingOpensPageByPageAndComesBackAsItWas_data();
    void aDrawingOpensPageByPageAndComesBackAsItWas();
    void whatIsPickedInADrawingIsMeasuredAsInAModel();
    void wordsInADrawingAreFoundWhereTheyAreDrawn();
    void aDrawingIsEditedKeptAndExported();
    void whatIsAddedToADrawingIsShapedByItsHandles();
    void aLineIsBuiltPointByPoint();
    void aDrawingsLayersAreEditedAndKept();
    void aShapeIsSetToASizeAndMeasured();
    void aDrawingThatCannotBeReadSaysWhy();
    void exportsTheAssemblyWithoutItsHiddenParts();
    void treeRowsReportHiddenAndPartlyHidden();
    void closingTabsAlwaysLeavesOneAndKeepsANeighbourActive();
    void tabsReorderAndMoveBetweenWindowsWithoutReloading();
    void resolvesStandardViewsAgainstDocumentUpAxis();
    void rejectsUnknownUpAxisAndViewName();
    void emptyDocumentShowsDocumentInspector();
    void selectionShowsComponentInspector();
    void ownsInspectionTaskControllers();
    void formatsEstimatedMassInAppropriateUnits();
    void rejectsNonStepFilesBeforeStartingImport();
    void opensStepThroughWorkerAndRetainsSnapshot();
    void combinesMultiSelectionMassAndVisibilityActions();
    void selectAllTakesEveryPartShown();
    void reportsWorkerStartupFailure();
    void forwardsWorkerMeshToViewer();
    void replaysGeometryWithoutBlockingTheCaller();
    void fitViewNotifiesViewport();
    void renderModeIsSharedAndClamped();
    void transparencyTogglesTheSelectionAndOthers();
    void displayStatesSaveAndRestoreWhatIsHiddenOrTransparent();
    void eachOpenRecordsHowLongItTook();
    void isolatesHidesAndRestoresTheActiveComponentForViewerPresentation();
    void openingDocumentResetsTransientInspectionState();
    void reopensUnchangedStepFromLocalSnapshotCache();
    void manualUnitOverrideReimportsAtTheRequestedScale();
    void selectedComponentFeedsGeometryBackedMeasurementModes();
    void viewportSelectionDoesNotRecordMeasurementPick();
    void viewportPickRecordsPointMeasurementWithoutChangingSelection();
    void topologyPickRecordsEntityMeasurementWithoutChangingSelection();
    void appearanceOverridesMaterialAndSourceColor();
    void reopensSourceWithPersistedAppearanceOverrides();
    void uncolouredPartsCarryNoColourAndContainersShowTheirGeometry();
    void aMulticolouredPartsSwatchShowsTheColourOfMostOfItsSurface();
    void autoPartColoursGiveEachDefinitionItsOwnColour();
    void materialAndColourApplyToEverythingSelected();
    void materialAndColourChangesUndoAsOneStep();
    void allInstancesReachAPartDefinedMoreThanOnce();
    void exportsCarryTheColoursSetInLoupe();
    void autoPartColoursTreatOneSharedFileColourAsNone();
    void editedNamesTreeAndDatumAreExportedAndKept();
    void undoTakesBackTheLatestEditOfAnyKind();
};

void ApplicationControllerTest::tabsOpenAFileIntoAnEmptyTabOrANewOne()
{
    loupe::app::DocumentTabs tabs(QStringLiteral(LOUPE_WORKER_PATH));
    QCOMPARE(tabs.count(), 1);
    auto* first = tabs.active();
    QVERIFY(first != nullptr);
    // Nothing open: the file goes into the current tab.
    QCOMPARE(tabs.documentForOpening(), first);
    QCOMPARE(tabs.count(), 1);

    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("tab-one.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    first->openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(first->documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    QCOMPARE(tabs.data(tabs.index(0), loupe::app::DocumentTabs::NameRole).toString(), QStringLiteral("tab-one.step"));

    // Something open: a second file gets its own tab, made active, leaving the first as it was.
    QSignalSpy added(&tabs, &loupe::app::DocumentTabs::documentAdded);
    auto* second = tabs.documentForOpening();
    QVERIFY(second != first);
    QCOMPARE(tabs.count(), 2);
    QCOMPARE(tabs.activeIndex(), 1);
    QCOMPARE(tabs.active(), second);
    QCOMPARE(added.count(), 1);
    QCOMPARE(first->documentState(), loupe::app::DocumentState::TreeReady);
    QVERIFY(!tabs.isBusy(0));
}

void ApplicationControllerTest::tabsReorderAndMoveBetweenWindowsWithoutReloading()
{
    loupe::app::DocumentTabs tabs(QStringLiteral(LOUPE_WORKER_PATH));
    auto* first = tabs.active();
    auto* second = tabs.add();
    auto* third = tabs.add();
    tabs.setActiveIndex(0);

    // Reorder: dragging the active first tab to the end keeps it active.
    tabs.move(0, 2);
    QCOMPARE(tabs.documentAt(0), second);
    QCOMPARE(tabs.documentAt(2), first);
    QCOMPARE(tabs.active(), first);
    QCOMPARE(tabs.activeIndex(), 2);
    tabs.move(2, 0);
    QCOMPARE(tabs.documentAt(0), first);

    // Drag out: the document leaves this window's tabs, alive and unchanged, and another
    // window adopts it.
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("tab-move.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    third->openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(third->documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    QPointer<loupe::app::ApplicationController> moving(third);
    auto* taken = tabs.take(2);
    QCOMPARE(taken, third);
    QCOMPARE(tabs.count(), 2);
    loupe::app::DocumentTabs otherWindow(QStringLiteral(LOUPE_WORKER_PATH));
    otherWindow.adopt(taken);
    otherWindow.close(0); // the new window's own empty tab
    QCoreApplication::processEvents();
    QVERIFY(moving);
    QCOMPARE(otherWindow.count(), 1);
    QCOMPARE(otherWindow.active(), third);
    QCOMPARE(third->parent(), &otherWindow);
    QCOMPARE(third->documentState(), loupe::app::DocumentState::TreeReady);

    // The last tab cannot be dragged out of its window.
    QVERIFY(otherWindow.take(0) == nullptr);
}

void ApplicationControllerTest::closingTabsAlwaysLeavesOneAndKeepsANeighbourActive()
{
    loupe::app::DocumentTabs tabs(QStringLiteral(LOUPE_WORKER_PATH));
    auto* first = tabs.active();
    auto* second = tabs.add();
    auto* third = tabs.add();
    QCOMPARE(tabs.count(), 3);
    QCOMPARE(tabs.active(), third);

    // Closing a tab before the active one keeps the same document active.
    tabs.setActiveIndex(2);
    tabs.close(0);
    QCOMPARE(tabs.count(), 2);
    QCOMPARE(tabs.active(), third);
    QCOMPARE(tabs.documentAt(0), second);
    // Closing the active tab moves to its neighbour.
    tabs.close(1);
    QCOMPARE(tabs.active(), second);
    // Closing the last tab leaves a fresh empty one.
    tabs.close(0);
    QCOMPARE(tabs.count(), 1);
    QVERIFY(tabs.active() != nullptr);
    QVERIFY(tabs.active() != second);
    QCOMPARE(tabs.active()->documentState(), loupe::app::DocumentState::Empty);
    Q_UNUSED(first);
}

void ApplicationControllerTest::inspectIsDefaultWorkspace()
{
    loupe::app::ApplicationController controller;

    QCOMPARE(controller.workspace(), loupe::app::Workspace::Inspect);
}

void ApplicationControllerTest::emptyDocumentShowsDocumentInspector()
{
    loupe::app::ApplicationController controller;

    QCOMPARE(controller.inspectorMode(), loupe::app::InspectorMode::Document);
    QVERIFY(controller.activeNodeId().isEmpty());
}

void ApplicationControllerTest::selectionShowsComponentInspector()
{
    loupe::app::ApplicationController controller;
    controller.setActiveNodeId(QStringLiteral("occ-front-cover"));

    QCOMPARE(controller.inspectorMode(), loupe::app::InspectorMode::Component);
}

void ApplicationControllerTest::ownsInspectionTaskControllers()
{
    loupe::app::ApplicationController controller;

    QVERIFY(controller.measurementController() != nullptr);
    QVERIFY(controller.sectionController() != nullptr);
    QVERIFY(controller.captureController() != nullptr);
}

void ApplicationControllerTest::formatsEstimatedMassInAppropriateUnits()
{
    const auto grams = loupe::app::ApplicationController::formatMassKg(0.125);
    const auto kilograms = loupe::app::ApplicationController::formatMassKg(1.5);

    QCOMPARE(grams, QLocale{}.toString(125.0, 'f', 2) + QStringLiteral(" g"));
    QCOMPARE(kilograms, QLocale{}.toString(1.5, 'f', 2) + QStringLiteral(" kg"));
}

void ApplicationControllerTest::rejectsNonStepFilesBeforeStartingImport()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(QStringLiteral("notes.txt"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write("not a STEP file") > 0);
    file.close();

    loupe::app::ApplicationController controller;
    controller.openFile(QUrl::fromLocalFile(path));

    QCOMPARE(controller.documentState(), loupe::app::DocumentState::Invalid);
    QVERIFY(controller.errorMessage().contains(QStringLiteral(".step"), Qt::CaseInsensitive));
    QVERIFY(!controller.importInProgress());
}

void ApplicationControllerTest::opensStepThroughWorkerAndRetainsSnapshot()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-worker.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));

    QTRY_VERIFY_WITH_TIMEOUT(controller.documentState() != loupe::app::DocumentState::Opening, 10'000);
    QVERIFY2(controller.documentState() == loupe::app::DocumentState::TreeReady,
             qPrintable(controller.errorMessage()));
    QVERIFY(!controller.snapshotJson().isEmpty());
    QCOMPARE(controller.documentState(), loupe::app::DocumentState::TreeReady);
    QVERIFY(controller.assemblyTreeModel()->rowCount() > 0);
    QCOMPARE(controller.effectiveUnit(), QStringLiteral("mm"));
    // Output defaults to folders beside the file, named after it (#3).
    const QFileInfo source(QString::fromStdString(fixture.string()));
    const auto* exportWorkspace = controller.property("exportWorkspace").value<QObject*>();
    QCOMPARE(exportWorkspace->property("destination").toString(),
             QDir(source.absolutePath()).filePath(QStringLiteral("controller-worker export")));
    QVERIFY(exportWorkspace->property("destinationIsDefault").toBool());
    const auto geometry = QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object().value(QStringLiteral("geometry")).toArray();
    QVERIFY(!geometry.isEmpty());
    controller.setActiveNodeId(geometry.first().toObject().value(QStringLiteral("nodeId")).toString());
    QTRY_VERIFY_WITH_TIMEOUT(controller.modelExtentMm() > 0.0, 10'000);
    QTRY_VERIFY_WITH_TIMEOUT(controller.activeVolumeMm3() > 0.0, 10'000);
    QVERIFY(controller.assignActiveMaterial(QStringLiteral("aluminum-6061")));
    QVERIFY(controller.estimatedMassKg() > 0.0);
}

void ApplicationControllerTest::combinesMultiSelectionMassAndVisibilityActions()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-multiselect.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress(), 10'000);

    const auto snapshot = QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object();
    const auto geometry = snapshot.value(QStringLiteral("geometry")).toArray();
    QVERIFY(geometry.size() >= 2);
    const auto first = geometry.at(0).toObject().value(QStringLiteral("nodeId")).toString();
    const auto second = geometry.at(1).toObject().value(QStringLiteral("nodeId")).toString();
    controller.setActiveNodeId(first);
    QVERIFY(controller.assignActiveMaterial(QStringLiteral("aluminum-6061")));
    const auto firstMass = controller.estimatedMassKg();
    controller.setActiveNodeId(second);
    QVERIFY(controller.assignActiveMaterial(QStringLiteral("aluminum-6061")));

    controller.setActiveNodeId(first);
    controller.selectNode(second, true);
    QCOMPARE(controller.selectedNodeCount(), 2);
    QVERIFY(controller.isNodeSelected(first));
    QVERIFY(controller.isNodeSelected(second));
    const auto combinedMass = controller.estimatedMassKg();
    QVERIFY(combinedMass > firstMass);

    const auto rootId = snapshot.value(QStringLiteral("nodes")).toArray().first().toObject().value(QStringLiteral("id")).toString();
    controller.setActiveNodeId(rootId);
    QCOMPARE(controller.estimatedMassKg(), combinedMass);
    controller.hideActiveNode();
    QVERIFY(!controller.isNodeVisible(first));
    QVERIFY(!controller.isNodeVisible(second));
}

void ApplicationControllerTest::selectAllTakesEveryPartShown()
{
    // Cmd/Ctrl+A in Inspect: every part with geometry, not the ones hidden, the active one kept.
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-select-all.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress(), 10'000);
    const auto snapshot = QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object();
    const auto geometry = snapshot.value(QStringLiteral("geometry")).toArray();
    QVERIFY(geometry.size() >= 2);
    const auto first = geometry.at(0).toObject().value(QStringLiteral("nodeId")).toString();
    const auto second = geometry.at(1).toObject().value(QStringLiteral("nodeId")).toString();

    controller.setActiveNodeId(second);
    controller.selectAllParts();
    QCOMPARE(controller.selectedNodeCount(), geometry.size());
    QVERIFY(controller.isNodeSelected(first) && controller.isNodeSelected(second));
    QCOMPARE(controller.activeNodeId(), second);

    controller.setActiveNodeId(first);
    controller.hideActiveNode();
    controller.selectAllParts();
    QCOMPARE(controller.selectedNodeCount(), geometry.size() - 1);
    QVERIFY(!controller.isNodeSelected(first));
}

void ApplicationControllerTest::reportsWorkerStartupFailure()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-missing-worker.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    QTemporaryDir cacheDirectory;
    QVERIFY(cacheDirectory.isValid());
    loupe::app::ApplicationController controller(QStringLiteral("/missing/loupe-worker"), cacheDirectory.path());

    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));

    QTRY_COMPARE_WITH_TIMEOUT(controller.documentState(), loupe::app::DocumentState::WorkerFailed, 2'000);
    QVERIFY(!controller.errorMessage().isEmpty());
}

void ApplicationControllerTest::forwardsWorkerMeshToViewer()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-mesh.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    QSignalSpy sharedSpy(&controller, &loupe::app::ApplicationController::sharedMeshReady);
    QSignalSpy meshSpy(&controller, &loupe::app::ApplicationController::meshInstanceReady);

    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));

    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    // Two copies of one box: its mesh is sent once per pass, and each copy is placed.
    QCOMPARE(sharedSpy.count(), 2);
    QVERIFY(!sharedSpy.first().at(2).toByteArray().isEmpty());
    QCOMPARE(meshSpy.count(), 4);
    QSet<QString> nodes;
    QSet<QString> sources;
    QList<QVector3D> positions;
    for (const auto& arguments : meshSpy) {
        QVERIFY(!arguments.at(0).toString().isEmpty());
        QVERIFY(!arguments.at(1).toString().isEmpty());
        nodes.insert(arguments.at(0).toString());
        sources.insert(arguments.at(2).toString());
        positions.append(arguments.at(4).value<QVector3D>());
    }
    QCOMPARE(nodes.size(), 2);
    QCOMPARE(sources.size(), 1);
    QCOMPARE(sources.values().first(), sharedSpy.first().at(0).toString());
    // The copies sit 25 mm apart, as the fixture places them.
    QVERIFY(qAbs(qAbs(positions.at(0).x() - positions.at(1).x()) - 25.0F) < 1.0e-4F);
}

void ApplicationControllerTest::replaysGeometryWithoutBlockingTheCaller()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(
        QStringLiteral("controller-replay.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    QTemporaryDir cacheDirectory;
    QVERIFY(cacheDirectory.isValid());
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress(), 10'000);

    QSignalSpy meshSpy(&controller, &loupe::app::ApplicationController::meshInstanceReady);
    controller.replayGeometry();

    QCOMPARE(meshSpy.count(), 0);
    QTRY_VERIFY_WITH_TIMEOUT(meshSpy.count() > 0, 3'000);
}

void ApplicationControllerTest::renderModeIsSharedAndClamped()
{
    // One mode for every viewport, so switching workspace keeps it.
    loupe::app::ApplicationController controller;
    QSignalSpy spy(&controller, &loupe::app::ApplicationController::renderModeChanged);
    // Solid + Edges by default (#13).
    QCOMPARE(controller.renderMode(), 1);
    controller.setRenderMode(0);
    controller.setRenderMode(0);
    QCOMPARE(controller.renderMode(), 0);
    QCOMPARE(spy.count(), 1);
    controller.setRenderMode(7);
    QCOMPARE(controller.renderMode(), 2);
}

namespace {
QStringList geometryNodeIds(const loupe::app::ApplicationController& controller);
} // namespace

void ApplicationControllerTest::transparencyTogglesTheSelectionAndOthers()
{
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-transparent.step").toStdString());
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    const auto parts = geometryNodeIds(controller);
    QCOMPARE(parts.size(), 2);
    QSignalSpy visibility(&controller, &loupe::app::ApplicationController::visibilityChanged);

    controller.setActiveNodeId(parts.at(0));
    QVERIFY(!controller.isSelectionTransparent());
    QCOMPARE(controller.nodeOpacity(parts.at(0)), 1.0);
    controller.toggleTransparentSelection();
    QVERIFY(controller.isNodeTransparent(parts.at(0)));
    QVERIFY(!controller.isNodeTransparent(parts.at(1)));
    QVERIFY(controller.isNodeVisible(parts.at(0)));
    QVERIFY(visibility.count() > 0);
    // The menus now offer Make opaque; the part draws at the default opacity.
    QVERIFY(controller.isSelectionTransparent());
    QCOMPARE(controller.nodeTransparencyState(parts.at(0)), 2);
    QCOMPARE(controller.nodeTransparencyState(parts.at(1)), 0);
    QCOMPARE(controller.nodeOpacity(parts.at(0)), loupe::app::ApplicationController::kDefaultTransparentOpacity);
    QCOMPARE(controller.selectionOpacity(), loupe::app::ApplicationController::kDefaultTransparentOpacity);
    // Opacity is adjustable, and says so to the viewport even though the part stays transparent.
    const auto before = visibility.count();
    controller.setSelectionOpacity(0.2);
    QVERIFY(visibility.count() > before);
    QCOMPARE(controller.nodeOpacity(parts.at(0)), 0.2);
    // It is kept across a toggle off and on.
    controller.toggleTransparentSelection();
    QVERIFY(!controller.isSelectionTransparent());
    QCOMPARE(controller.nodeOpacity(parts.at(0)), 1.0);
    controller.toggleTransparentSelection();
    QCOMPARE(controller.nodeOpacity(parts.at(0)), 0.2);
    // All the way up makes it opaque and forgets the setting.
    controller.setSelectionOpacity(1.0);
    QVERIFY(!controller.isNodeTransparent(parts.at(0)));
    // The slider on an opaque part makes it transparent at that opacity.
    controller.setSelectionOpacity(0.6);
    QVERIFY(controller.isNodeTransparent(parts.at(0)));
    QCOMPARE(controller.nodeOpacity(parts.at(0)), 0.6);
    controller.setSelectionOpacity(1.0);
    controller.toggleTransparentSelection();
    QCOMPARE(controller.nodeOpacity(parts.at(0)), loupe::app::ApplicationController::kDefaultTransparentOpacity);
    controller.toggleTransparentSelection();
    QVERIFY(!controller.isNodeTransparent(parts.at(0)));
    // Edges stay on a transparent part by default, and can be turned off for it.
    controller.toggleTransparentSelection();
    QVERIFY(controller.nodeShowsTransparentEdges(parts.at(0)));
    QVERIFY(controller.selectionShowsTransparentEdges());
    const auto beforeEdges = visibility.count();
    controller.setSelectionTransparentEdges(false);
    QVERIFY(visibility.count() > beforeEdges);
    QVERIFY(!controller.nodeShowsTransparentEdges(parts.at(0)));
    QVERIFY(controller.nodeShowsTransparentEdges(parts.at(1)));
    controller.setSelectionTransparentEdges(true);
    QVERIFY(controller.nodeShowsTransparentEdges(parts.at(0)));
    controller.toggleTransparentSelection();
    // The tree row's own toggle.
    controller.setNodeTransparent(parts.at(1), true);
    QVERIFY(controller.isNodeTransparent(parts.at(1)));
    controller.setNodeTransparent(parts.at(1), false);
    QVERIFY(!controller.isNodeTransparent(parts.at(1)));

    controller.makeOthersTransparent();
    QVERIFY(!controller.isNodeTransparent(parts.at(0)));
    QVERIFY(controller.isNodeTransparent(parts.at(1)));
    controller.showAllNodes();
    QVERIFY(!controller.isNodeTransparent(parts.at(1)));
}

void ApplicationControllerTest::eachOpenRecordsHowLongItTook()
{
    // Outlives the test: later opens still write the shared history to this path.
    static QTemporaryDir storage;
    auto& history = loupe::app::models::OpenHistory::shared();
    history.setStoragePath(QDir(storage.path()).filePath(QStringLiteral("open-history.json")));
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-open-time.step").toStdString());
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QVERIFY(controller.openTiming().value(QStringLiteral("opening")).toBool());
    QTRY_COMPARE_WITH_TIMEOUT(history.records().size(), 1, 15'000);

    const auto record = history.records().constFirst().toMap();
    QCOMPARE(record.value(QStringLiteral("file")).toString(), QStringLiteral("controller-open-time.step"));
    QCOMPARE(record.value(QStringLiteral("parts")).toInt(), 2);
    QVERIFY(record.value(QStringLiteral("sizeBytes")).toLongLong() > 0);
    // In order: first geometry on screen, every part shown, fully detailed.
    const auto view = record.value(QStringLiteral("viewMs")).toLongLong();
    const auto preview = record.value(QStringLiteral("previewMs")).toLongLong();
    const auto full = record.value(QStringLiteral("fullMs")).toLongLong();
    QVERIFY2(view >= 0 && view <= full, qPrintable(QStringLiteral("%1 %2 %3").arg(view).arg(preview).arg(full)));
    QVERIFY2(preview < 0 || (preview >= view && preview <= full), qPrintable(QStringLiteral("%1 %2 %3").arg(view).arg(preview).arg(full)));
    QVERIFY(!controller.openTiming().value(QStringLiteral("opening")).toBool());
    QCOMPARE(controller.openTiming().value(QStringLiteral("fullMs")).toLongLong(), full);

    // As CSV, for setting against another program's times.
    const auto csv = history.csv();
    QVERIFY(csv.startsWith(QStringLiteral("opened_at,file,size_mb,parts,from_cache,ready_to_view_s")));
    QVERIFY(csv.contains(QStringLiteral("controller-open-time.step")));
    QCOMPARE(csv.count(QLatin1Char('\n')), 2);
    history.clear();
    QVERIFY(history.records().isEmpty());
}

void ApplicationControllerTest::displayStatesSaveAndRestoreWhatIsHiddenOrTransparent()
{
    QStandardPaths::setTestModeEnabled(true);
    // As the app does in main: without an organisation, QSettings on Windows (the
    // registry) neither reads nor writes, so nothing would be kept with the file.
    QCoreApplication::setOrganizationName(QStringLiteral("Loupe"));
    QCoreApplication::setApplicationName(QStringLiteral("LoupeApplicationControllerTests"));
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-display-states.step").toStdString());
    QSettings().remove(loupe::app::models::SavedViews::storageKeyFor(QFileInfo(QString::fromStdString(fixture.string())).absoluteFilePath()));
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    const auto parts = geometryNodeIds(controller);
    QCOMPARE(parts.size(), 2);
    auto& views = controller.savedViews();
    QVERIFY(views.displayStates().isEmpty());

    // Part 0 hidden, part 1 transparent at 30% with its edges off: saved under a name.
    controller.setActiveNodeId(parts.at(0));
    controller.hideActiveNode();
    controller.setActiveNodeId(parts.at(1));
    controller.setSelectionOpacity(0.3);
    controller.setSelectionTransparentEdges(false);
    const auto id = controller.saveDisplayState(QStringLiteral("Cover off"));
    QVERIFY(!id.isEmpty());
    QCOMPARE(views.displayStates().size(), 1);
    const auto entry = views.displayStates().constFirst().toMap();
    QCOMPARE(entry.value(QStringLiteral("name")).toString(), QStringLiteral("Cover off"));
    QCOMPARE(entry.value(QStringLiteral("summary")).toString(), QStringLiteral("1 hidden · 1 transparent"));

    // Reset to default: everything shown and opaque; then the saved state comes back whole.
    controller.resetDisplayState();
    QVERIFY(controller.isNodeVisible(parts.at(0)));
    QVERIFY(!controller.isNodeTransparent(parts.at(1)));
    QVERIFY(controller.applyDisplayState(id));
    QVERIFY(!controller.isNodeVisible(parts.at(0)));
    QVERIFY(controller.isNodeTransparent(parts.at(1)));
    QCOMPARE(controller.nodeOpacity(parts.at(1)), 0.3);
    QVERIFY(!controller.nodeShowsTransparentEdges(parts.at(1)));
    // Undoable as one step.
    QVERIFY(controller.canRestoreVisibility());

    // Default names count up; rename and delete.
    controller.resetDisplayState();
    const auto second = controller.saveDisplayState({});
    QCOMPARE(views.displayStates().constFirst().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Display 1"));
    QCOMPARE(views.displayStates().constFirst().toMap().value(QStringLiteral("summary")).toString(), QStringLiteral("Everything shown"));
    views.rename(second, QStringLiteral("All parts"));
    QCOMPARE(views.displayStates().constFirst().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("All parts"));

    // Kept with the file: another controller opening it sees both.
    {
        loupe::app::models::SavedViews reopened;
        reopened.setDocument(QFileInfo(QString::fromStdString(fixture.string())).absoluteFilePath());
        QCOMPARE(reopened.displayStates().size(), 2);
        QCOMPARE(reopened.data(id).value(QStringLiteral("hidden")).toList().size(), 1);
    }
    views.remove(second);
    views.remove(id);
    QVERIFY(views.displayStates().isEmpty());

    // Camera views are stored as given.
    const auto camera = controller.saveCameraView(QStringLiteral("Front"), {{QStringLiteral("distance"), 42.0}}, QStringLiteral("Orthographic · Front"));
    QCOMPARE(controller.cameraView(camera).value(QStringLiteral("distance")).toDouble(), 42.0);
    QCOMPARE(views.cameraViews().size(), 1);
    views.remove(camera);
}

void ApplicationControllerTest::comesBackAsItWasLeftAfterARestart()
{
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-restart.step").toStdString());
    const auto path = QFileInfo(QString::fromStdString(fixture.string())).absoluteFilePath();
    const auto opened = [](loupe::app::ApplicationController& controller) {
        return !controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady;
    };
    QTemporaryDir cache;
    QVariantMap left;
    QStringList parts;
    {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
        QVERIFY(controller.sessionState().isEmpty());
        // Stands in for the viewport, which answers with its camera.
        connect(&controller, &loupe::app::ApplicationController::sessionStateRequested, &controller, [&controller] {
            controller.setSessionCamera({{QStringLiteral("distance"), 42.0}, {QStringLiteral("position"), QVariantList{1.0, 2.0, 3.0}}});
        });
        controller.openFile(QUrl::fromLocalFile(path));
        QTRY_VERIFY_WITH_TIMEOUT(opened(controller), 10'000);
        parts = geometryNodeIds(controller);
        QCOMPARE(parts.size(), 2);
        controller.setActiveNodeId(parts.at(0));
        controller.hideActiveNode();
        controller.setActiveNodeId(parts.at(1));
        controller.setSelectionOpacity(0.3);
        controller.explodeController().setOffset(parts.at(1), {12, 0, 0});
        auto* section = qobject_cast<loupe::app::tools::SectionController*>(controller.sectionController());
        section->useAxis({1, 2, 3}, {0, 1, 0}, QStringLiteral("Hole axis"));
        section->setAxisMode(QStringLiteral("through"));
        section->setAxisAngle(30);
        auto* exporting = qobject_cast<loupe::app::exporting::ExportWorkspaceController*>(controller.exportWorkspaceController());
        exporting->setChecked(parts.at(0), true);
        exporting->setFilenameOverride(parts.at(0), QStringLiteral("bracket-v2"));
        exporting->setFormat(QStringLiteral("STL"));
        auto* drawing = qobject_cast<loupe::app::drawing::DrawingWorkspaceController*>(controller.drawingWorkspaceController());
        drawing->setCandidateNodeId(parts.at(1));
        drawing->setCandidateStandardView(QStringLiteral("Top"), 0, 0, -1, 0, 1, 0);
        drawing->setCandidateScale(1, 2);
        QVERIFY(!drawing->addCandidateToQueue().isEmpty());
        controller.setWorkspace(loupe::app::Workspace::Export);

        // Through the file, as the next Loupe reads it; and only once.
        const loupe::app::platform::SessionStore store(QDir(cache.path()).filePath(QStringLiteral("session")));
        QVERIFY(store.save(controller.sessionState()));
        left = store.take();
        QVERIFY(!left.isEmpty());
        QVERIFY(store.take().isEmpty());
    }

    // Opened from the importer, then from the cache.
    for (const auto& root : {QDir(cache.path()).filePath(QStringLiteral("empty")), cache.path()}) {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), root);
        QSignalSpy restored(&controller, &loupe::app::ApplicationController::sessionRestored);
        controller.setSession(left);
        // Named before it opens; and left again before it has, it is as it was.
        QCOMPARE(controller.documentName(), QStringLiteral("controller-restart.step"));
        QVERIFY(controller.sessionWaiting());
        QCOMPARE(controller.sessionState(), left);
        controller.openSession();
        QCOMPARE(controller.restoredCamera().value(QStringLiteral("distance")).toDouble(), 42.0);
        QTRY_COMPARE_WITH_TIMEOUT(restored.size(), 1, 10'000);
        QCOMPARE(restored.at(0).at(0).toMap().value(QStringLiteral("position")).toList().size(), 3);
        QTRY_VERIFY_WITH_TIMEOUT(opened(controller), 10'000);
        QCOMPARE(restored.size(), 1);
        QVERIFY(controller.restoredCamera().isEmpty());
        QCOMPARE(controller.workspace(), loupe::app::Workspace::Export);
        QCOMPARE(controller.selectedNodeIds(), QStringList{parts.at(1)});
        QVERIFY(!controller.isNodeVisible(parts.at(0)));
        QCOMPARE(controller.nodeOpacity(parts.at(1)), 0.3);
        QVERIFY(std::abs(controller.explodeController().offsetOf(parts.at(1)).x() - 12.0F) < 1e-3F);
        QVERIFY(controller.explodeController().blend() > 0.99);
        const auto* section = qobject_cast<loupe::app::tools::SectionController*>(controller.sectionController());
        QVERIFY(section->enabled());
        QCOMPARE(section->axisMode(), QStringLiteral("through"));
        QCOMPARE(section->axisAngle(), 30.0);
        QCOMPARE(section->planeLabel(), QStringLiteral("Hole axis"));
        const auto* exporting = qobject_cast<loupe::app::exporting::ExportWorkspaceController*>(controller.exportWorkspaceController());
        QVERIFY(exporting->isChecked(parts.at(0)));
        QCOMPARE(exporting->format(), QStringLiteral("STL"));
        QVERIFY(exporting->planRows().constFirst().toMap().value(QStringLiteral("filename")).toString().startsWith(QStringLiteral("bracket-v2")));
        const auto* drawing = qobject_cast<loupe::app::drawing::DrawingWorkspaceController*>(controller.drawingWorkspaceController());
        QCOMPARE(drawing->queueCount(), 1);
    }

    // A file that has changed since opens as new; one that is gone says so.
    {
        auto changed = left;
        changed.insert(QStringLiteral("source"), QStringLiteral("another"));
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
        controller.setSession(changed);
        controller.openSession();
        QTRY_VERIFY_WITH_TIMEOUT(opened(controller), 10'000);
        QVERIFY(controller.isNodeVisible(parts.at(0)));
        QVERIFY(controller.restoredCamera().isEmpty());
        changed.insert(QStringLiteral("path"), QStringLiteral("/nowhere/gone.step"));
        loupe::app::ApplicationController missing(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
        missing.setSession(changed);
        missing.openSession();
        QCOMPARE(missing.documentState(), loupe::app::DocumentState::Invalid);
        QVERIFY(!missing.errorMessage().isEmpty());
    }
}

namespace {
using Spot = loupe::sheet::Vec;
void clickIn(loupe::app::sheet::SheetEdit& edit, const Spot at, const bool shift = false, const bool twice = false)
{
    edit.move({at, 2, shift, false}, false);
    edit.press({at, 2, shift, twice});
    edit.release({at, 2, shift, false});
}
void dragIn(loupe::app::sheet::SheetEdit& edit, const Spot from, const Spot to, const bool shift = false)
{
    edit.press({from, 2, shift, false});
    edit.move({to, 2, shift, false}, true);
    edit.release({to, 2, shift, false});
}
} // namespace

void ApplicationControllerTest::whatIsPickedInADrawingIsMeasuredAsInAModel()
{
    loupe::app::sheet::SheetController sheet;
    sheet.open(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf"));
    QTRY_VERIFY_WITH_TIMEOUT(sheet.ready(), 5000);
    sheet.setPage(0);
    sheet.setScale(1);
    auto& measure = sheet.measure();
    const auto number = [&] { return measure.property("resultText").toString().toDouble(); };
    const auto near = [](const double a, const double b) { return std::abs(a - b) < 1e-3; };

    // Points: a corner, a circle's centre, anywhere on a line, and anywhere at all.
    measure.setModeName(QStringLiteral("point"));
    measure.hoverAt({60.5, 60.5}, 2);
    QCOMPARE(measure.property("hover").toMap().value(QStringLiteral("kind")).toString(), QStringLiteral("centre"));
    measure.clickAt({60.5, 60.5}, 2, false);
    measure.clickAt({0.4, 0.3}, 2, false);
    QVERIFY2(near(number(), std::hypot(60, 60)), qPrintable(measure.valueText()));
    measure.clearPicks();
    measure.clickAt({0, 0}, 2, false);
    measure.clickAt({33, 91}, 0.5, false);
    QVERIFY2(near(number(), std::hypot(33, 91)), qPrintable(measure.valueText()));

    // A radius only of something round, and it says why.
    measure.clearPicks();
    measure.setModeName(QStringLiteral("radius"));
    measure.clickAt({40, 0}, 1, false);
    QVERIFY(!measure.property("refusal").toString().isEmpty());
    QVERIFY(measure.valueText().isEmpty());
    measure.clickAt({60 + 25 * 0.6, 60 + 25 * 0.8}, 1, false);
    QVERIFY2(near(number(), 50), qPrintable(measure.valueText())); // a whole circle: its diameter first

    // Edges add up.
    measure.clearPicks();
    measure.setModeName(QStringLiteral("edge"));
    measure.clickAt({40, 0}, 1, false);
    const auto one = number();
    measure.clickAt({60 + 25 * 0.6, 60 + 25 * 0.8}, 1, true);
    QVERIFY2(near(number() - one, 50 * std::numbers::pi), qPrintable(measure.valueText()));

    // Kept ones follow the scale, and the one from a known length is exact.
    measure.pinResult();
    measure.clearPicks();
    measure.setModeName(QStringLiteral("auto"));
    measure.clickAt({60 + 25 * 0.6, 60 + 25 * 0.8}, 1, false);
    QVERIFY2(near(number(), 50), qPrintable(measure.valueText()));
    sheet.setScaleFromLength(12.5);
    QCOMPARE(sheet.scale(), 4.0);
    QVERIFY2(near(number(), 12.5), qPrintable(measure.valueText()));
    const auto pins = measure.property("pinnedResults").toList();
    QCOMPARE(pins.size(), 1);
    const auto kept = pins.first().toMap().value(QStringLiteral("text")).toString();
    QVERIFY2(std::abs(kept.section(QLatin1Char(' '), 0, 0).toDouble() - (one + 50 * std::numbers::pi) / 4) < 0.01, qPrintable(kept));
}

void ApplicationControllerTest::wordsInADrawingAreFoundWhereTheyAreDrawn()
{
    // Words whose size does not follow from how many letters the file has for them: narrow
    // ones, ones made larger on the way, Chinese, and turned ones; two close together.
    QTemporaryDir directory;
    const auto path = directory.filePath(QStringLiteral("words.dxf"));
    const auto words = [](const QByteArray& x, const QByteArray& y, const QByteArray& turn, const QByteArray& text) {
        return QByteArray("0\nMTEXT\n8\n0\n10\n" + x + "\n20\n" + y + "\n40\n5\n71\n1\n50\n" + turn + "\n1\n" + text + "\n");
    };
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("0\nSECTION\n2\nENTITIES\n" + words("0", "0", "0", "illi illi illi illi") + words("0", "-100", "0", "{\\H3x;WIDE}")
               + words("0", "-60", "0", "\\U+4E2D\\U+6587\\U+6CE8\\U+89E3") + words("100", "-60", "45", "Turned with its line") + "0\nENDSEC\n0\nEOF\n");
    file.close();
    loupe::app::sheet::SheetController sheet;
    sheet.open(path);
    QTRY_VERIFY_WITH_TIMEOUT(sheet.ready(), 5000);
    const auto page = sheet.current();
    const auto& scene = page->scene;
    QCOMPARE(page->words.size(), std::size_t{4});
    for (const auto& word : page->words) {
        const QFontMetricsF metrics(word.piece.font);
        const auto width = metrics.horizontalAdvance(word.piece.text);
        const auto spot = [&](const double along) { return word.piece.placed.point({width * along, -metrics.capHeight() / 2}); };
        for (const auto along : {0.02, 0.5, 0.98}) {
            const auto hit = loupe::sheet::pick(scene, sheet.shown(), spot(along), 0.5, true);
            QVERIFY2(hit && hit->item == word.item, qPrintable(QStringLiteral("%1 at %2").arg(word.piece.text).arg(along)));
        }
        // Beyond its end, and above the middle of it, is none of it: a turned one has no more
        // room around it than a level one.
        for (const auto at : {spot(1.15), word.piece.placed.point({width / 2, -metrics.capHeight() * 2.2})})
            QVERIFY2(!loupe::sheet::pick(scene, sheet.shown(), at, 0.5, true), qPrintable(word.piece.text));
    }
}

void ApplicationControllerTest::aDrawingIsEditedKeptAndExported()
{
    using Note = loupe::sheet::Note;
    QTemporaryDir place;
    QTemporaryDir cache;
    const auto file = place.filePath(QStringLiteral("plate.dxf"));
    QVERIFY(QFile::copy(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf"), file));
    QFile original(file);
    QVERIFY(original.open(QIODevice::ReadOnly));
    const auto bytes = original.readAll();
    original.close();
    const auto wait = [](QSignalSpy& spy) { return !spy.isEmpty() || spy.wait(10'000); };
    std::size_t entities = 0;
    {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
        controller.openFile(QUrl::fromLocalFile(file));
        QTRY_VERIFY_WITH_TIMEOUT(controller.documentState() == loupe::app::DocumentState::SheetReady, 10'000);
        auto& sheet = controller.sheet();
        auto& edit = sheet.edit();
        sheet.setPage(0);
        sheet.setScale(2);
        entities = sheet.current()->scene.document->entities.size();
        edit.setActive(true);

        // A click on a circle and one for the place is a whole dimension.
        edit.setTool(QStringLiteral("dimension"));
        clickIn(edit, {60 + 25 * 0.6, 60 + 25 * 0.8});
        clickIn(edit, {110, 100});
        QCOMPARE(edit.notes().size(), std::size_t{1});
        QCOMPARE(edit.notes().back().measure, Note::Measure::Diameter);
        QCOMPARE(QString::fromStdString(loupe::sheet::dimensionText(edit.notes().back(), 2)), QStringLiteral("Ø25"));
        // Between two points, straight up because it is put beside them.
        clickIn(edit, {0.5, 0.5});
        clickIn(edit, {60.5, 60.5});
        clickIn(edit, {-20, 30});
        QCOMPARE(edit.notes().back().measure, Note::Measure::Vertical);
        QCOMPARE(loupe::sheet::dimensionValue(edit.notes().back()), 30.0);

        // Shift keeps a line at 45 degrees.
        edit.setTool(QStringLiteral("line"));
        edit.set(QStringLiteral("dashed"), true);
        edit.set(QStringLiteral("color"), QStringLiteral("#FF3B30"));
        dragIn(edit, {220, 30}, {250, 64}, true);
        const auto line = edit.notes().back();
        QVERIFY(std::abs((line.b.x - line.a.x) - (line.b.y - line.a.y)) < 1e-9);
        QVERIFY(line.dashed && line.color.rgb == 0xFF3B30);

        // Text, and what ends it otherwise than Enter keeps it too.
        edit.setTool(QStringLiteral("text"));
        clickIn(edit, {220, 100});
        QVERIFY(!edit.typing().isEmpty());
        edit.typed(QStringLiteral("Deburr 去毛刺"));
        edit.setTool(QStringLiteral("select"));
        QCOMPARE(QString::fromStdString(edit.notes().back().text), QStringLiteral("Deburr 去毛刺"));
        QCOMPARE(edit.notes().size(), std::size_t{4});

        // Moved, restyled, undone step by step.
        const auto before = edit.notes().back().a;
        dragIn(edit, {before.x + 1, before.y - 1}, {before.x + 11, before.y + 4});
        QVERIFY(std::abs(edit.notes().back().a.x - before.x - 10) < 1e-9);
        QCOMPARE(edit.selectedCount(), 1);
        edit.stepSize(1);
        edit.undo();
        edit.undo();
        QCOMPARE(edit.notes().back().a.x, before.x);

        // Removed things are neither drawn nor there to click; Original shows them.
        clickIn(edit, {60 + 25 * 0.6, 60 - 25 * 0.8});
        QCOMPARE(edit.selectedEntities().size(), std::size_t{1});
        edit.removeSelection();
        const auto hole = [&] { return loupe::sheet::pick(sheet.current()->scene, sheet.shown(), {60 + 25 * 0.6, 60 - 25 * 0.8}, 0.5).has_value(); };
        QVERIFY(!hole());
        edit.setShowOriginal(true);
        QVERIFY(hole());
        QVERIFY(edit.notesShown().empty());
        edit.setShowOriginal(false);
        edit.undo();
        QVERIFY(hole());
        edit.redo();
        QVERIFY(!hole());
    }

    // The next time the file is opened it is as it was left, and the file never changed.
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
    controller.openFile(QUrl::fromLocalFile(file));
    QTRY_VERIFY_WITH_TIMEOUT(controller.documentState() == loupe::app::DocumentState::SheetReady, 10'000);
    auto& sheet = controller.sheet();
    auto& edit = sheet.edit();
    sheet.setPage(0);
    QCOMPARE(edit.notes().size(), std::size_t{4});
    QVERIFY(edit.edited());
    QCOMPARE(sheet.scale(), 2.0);

    QSignalSpy exported(&sheet, &loupe::app::sheet::SheetController::exported);
    const auto dxf = QUrl::fromLocalFile(place.filePath(QStringLiteral("out.dxf")));
    sheet.exportDxf(dxf);
    QVERIFY(wait(exported));
    QVERIFY2(exported.first().first().toBool(), qPrintable(exported.first().at(1).toString()));
    loupe::app::sheet::SheetController again;
    again.open(dxf.toLocalFile());
    QTRY_VERIFY_WITH_TIMEOUT(again.ready(), 5000);
    QCOMPARE(again.current()->scene.document->entities.size(), entities - 1 + 4);
    // Not over the file that is open.
    exported.clear();
    sheet.exportDxf(QUrl::fromLocalFile(file));
    QVERIFY(wait(exported));
    QVERIFY(!exported.first().first().toBool());
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), bytes);

    // At true size a page is as large as the drawing; fitted it is the paper asked for.
    for (const auto& paper : {QStringLiteral("true"), QStringLiteral("a4")}) {
        exported.clear();
        const auto to = place.filePath(paper + QStringLiteral(".pdf"));
        sheet.exportPdf(QUrl::fromLocalFile(to), true, paper);
        QVERIFY(wait(exported));
        QVERIFY2(exported.first().first().toBool(), qPrintable(exported.first().at(1).toString()));
        QFile pdf(to);
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        const auto text = QString::fromLatin1(pdf.readAll());
        static const QRegularExpression box(QStringLiteral("/MediaBox \\[0 0 ([0-9.]+) ([0-9.]+)\\]"));
        auto matches = box.globalMatch(text);
        int pages = 0;
        while (matches.hasNext()) {
            const auto match = matches.next();
            const auto wide = match.captured(1).toDouble() / 72 * 25.4;
            const auto high = match.captured(2).toDouble() / 72 * 25.4;
            ++pages;
            if (paper == QStringLiteral("a4")) QVERIFY2(std::abs(std::max(wide, high) - 297) < 1 && std::abs(std::min(wide, high) - 210) < 1, qPrintable(match.captured()));
            else QVERIFY2(wide > 200 && high > 120, qPrintable(match.captured()));
        }
        QVERIFY(pages >= 4);
    }

    // A picture: nothing behind the lines.
    exported.clear();
    const auto png = place.filePath(QStringLiteral("out.png"));
    sheet.capturePicture(QUrl::fromLocalFile(png), 0, 0, 0, 0, 1000, QStringLiteral("black"));
    QVERIFY(wait(exported));
    const QImage image(png);
    QVERIFY(image.width() > 1000 && image.hasAlphaChannel());
    QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
    int solid = 0;
    for (int y = 0; y < image.height(); y += 3)
        for (int x = 0; x < image.width(); x += 3) solid += image.pixelColor(x, y).alpha() > 200 ? 1 : 0;
    QVERIFY(solid > 200 && solid < image.width() * image.height() / 9 / 4);

    // The same as lines: nothing in it is a picture, and drawn it is the same as the picture.
    const auto svg = place.filePath(QStringLiteral("out.svg"));
    exported.clear();
    sheet.capturePicture(QUrl::fromLocalFile(svg), 0, 0, 0, 0, 1000, QStringLiteral("black"), QStringLiteral("svg"));
    QVERIFY(wait(exported));
    QFile svgFile(svg);
    QVERIFY(svgFile.open(QIODevice::ReadOnly));
    const auto source = svgFile.readAll();
    QVERIFY(source.contains("<path") && !source.contains("<image") && !source.contains("<text"));
    QSvgRenderer renderer(source);
    QVERIFY(renderer.isValid());
    QImage drawn(image.size(), QImage::Format_ARGB32_Premultiplied);
    drawn.fill(Qt::transparent);
    {
        QPainter painter(&drawn);
        painter.setRenderHint(QPainter::Antialiasing);
        renderer.render(&painter);
    }
    int same = 0;
    int inked = 0;
    for (int y = 3; y + 3 < image.height(); y += 3)
        for (int x = 3; x + 3 < image.width(); x += 3) {
            if (image.pixelColor(x, y).alpha() < 200) continue;
            ++inked;
            auto near = false;
            for (int dy = -2; dy <= 2 && !near; ++dy)
                for (int dx = -2; dx <= 2 && !near; ++dx) near = drawn.pixelColor(x + dx, y + dy).alpha() > 120;
            same += near ? 1 : 0;
        }
    QVERIFY2(inked > 200 && same > inked * 0.98, qPrintable(QStringLiteral("%1 of %2").arg(same).arg(inked)));
    const auto vectorPdf = place.filePath(QStringLiteral("capture.pdf"));
    exported.clear();
    sheet.capturePicture(QUrl::fromLocalFile(vectorPdf), 0, 0, 50, 25, 1000, QStringLiteral("color"), QStringLiteral("pdf"));
    QVERIFY(wait(exported));
    QFile pdfFile(vectorPdf);
    QVERIFY(pdfFile.open(QIODevice::ReadOnly));
    const auto pdfSource = pdfFile.readAll();
    QVERIFY(pdfSource.startsWith("%PDF") && !pdfSource.contains("/Subtype /Image"));
    // Copied, with a picture beside it for what takes no lines.
    sheet.capturePicture({}, 0, 0, 0, 0, 1000, QStringLiteral("black"), QStringLiteral("svg"));
    QVERIFY(QGuiApplication::clipboard()->mimeData()->data(QStringLiteral("image/svg+xml")).contains("<svg"));
    QVERIFY(QGuiApplication::clipboard()->mimeData()->hasImage());
}

void ApplicationControllerTest::whatIsAddedToADrawingIsShapedByItsHandles()
{
    using Note = loupe::sheet::Note;
    using Edit = loupe::app::sheet::SheetEdit;
    using Grip = Edit::Grip;
    loupe::app::sheet::SheetController sheet;
    sheet.open(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf"));
    QTRY_VERIFY_WITH_TIMEOUT(sheet.ready(), 5000);
    sheet.setPage(0);
    sheet.setScale(1);
    auto& edit = sheet.edit();
    edit.setActive(true);
    constexpr double pixel = 0.1;
    const auto grip = [&](const Grip kind, const int index) -> Spot {
        for (const auto& point : edit.grips(pixel))
            if (point.grip == kind && point.index == index) return point.at;
        return {1e9, 1e9};
    };
    const auto pull = [&](const Spot from, const Spot to, const bool shift = false, const bool alt = false) {
        edit.press({from, 0.8, shift, false, alt, pixel});
        edit.move({to, 0.8, shift, false, alt, pixel}, true);
        edit.release({to, 0.8, shift, false, alt, pixel});
    };
    const auto last = [&]() -> const Note& { return edit.notes().back(); };
    const auto near = [](const Spot p, const double x, const double y) { return std::hypot(p.x - x, p.y - y) < 1e-6; };
    const auto look = [&](const char* key) { return edit.look().value(QLatin1String(key)); };

    // Drawn, it is selected, with its handles; the tool is done.
    edit.setTool(QStringLiteral("rectangle"));
    dragIn(edit, {100, 150}, {140, 170});
    QCOMPARE(edit.tool(), QStringLiteral("select"));
    QCOMPARE(edit.selectedCount(), 1);
    // A dot inside a corner rounds them all, up to half of the shorter side.
    auto dot = grip(Grip::Radius, 0);
    pull(dot, {dot.x + 5, dot.y - 5});
    QVERIFY2(last().corner > 3 && last().corner < 8, qPrintable(QString::number(last().corner)));
    dot = grip(Grip::Radius, 0);
    pull(dot, {dot.x + 50, dot.y - 50});
    QCOMPARE(last().corner, 10.0);
    dot = grip(Grip::Radius, 0);
    pull(dot, {dot.x - 50, dot.y + 50});
    QCOMPARE(last().corner, 0.0);
    // A corner moves and the opposite one stays; Shift keeps the proportions.
    pull(grip(Grip::Corner, 1), {160, 180});
    QVERIFY(near(loupe::sheet::frameOf(last(), edit.style()).at(-1, -1), 100, 150));
    QVERIFY(near(loupe::sheet::frameOf(last(), edit.style()).at(1, 1), 160, 180));
    pull(grip(Grip::Corner, 1), {220, 190}, true);
    QVERIFY(near(loupe::sheet::frameOf(last(), edit.style()).at(1, 1), 220, 210));
    // Turned about its middle, upright again near it, and in steps with Shift.
    const auto middle = loupe::sheet::frameOf(last(), edit.style()).centre;
    pull(grip(Grip::Turn, 0), {middle.x + 50, middle.y + 1});
    QVERIFY(std::abs(look("turn").toDouble() + 90) < 1e-9);
    pull(grip(Grip::Turn, 0), {middle.x + 50, middle.y + 42}, true);
    QVERIFY(std::abs(look("turn").toDouble() + 45) < 1e-9);
    QVERIFY(near(loupe::sheet::frameOf(last(), edit.style()).centre, middle.x, middle.y));
    // Each of them is one step to undo, and the selection stays.
    edit.undo();
    QVERIFY(std::abs(look("turn").toDouble() + 90) < 1e-9);
    QCOMPARE(edit.selectedCount(), 1);
    // Never neither filled nor outlined.
    edit.set(QStringLiteral("stroke"), QStringLiteral("none"));
    QVERIFY(last().filled && !last().outlined);
    edit.set(QStringLiteral("fill"), QStringLiteral("none"));
    QVERIFY(!last().filled && last().outlined);

    // Text grows by its corner from the opposite one, and wraps by its side.
    edit.setTool(QStringLiteral("text"));
    clickIn(edit, {20, 300});
    edit.set(QStringLiteral("fill"), QStringLiteral("#FFE58A"));
    edit.typed(QStringLiteral("Break all sharp edges"));
    edit.finishTyping(QStringLiteral("Break all sharp edges"));
    QVERIFY(last().filled);
    const auto size = last().size;
    auto frame = loupe::sheet::frameOf(last(), edit.style());
    const auto words = loupe::sheet::wordsOf(last(), edit.style());
    QVERIFY(frame.width > words.width + size && frame.height > words.height + size);
    const auto fixed = frame.at(-1, 1);
    const auto corner = grip(Grip::Corner, 2);
    pull(corner, {fixed.x + (corner.x - fixed.x) * 2, fixed.y + (corner.y - fixed.y) * 2});
    QVERIFY(std::abs(last().size - size * 2) < size * 0.02);
    frame = loupe::sheet::frameOf(last(), edit.style());
    QVERIFY(std::hypot(frame.at(-1, 1).x - fixed.x, frame.at(-1, 1).y - fixed.y) < 1e-6);
    edit.stepSize(1);
    QVERIFY(last().size > size * 2);
    edit.stepSize(-1);
    edit.stepSize(-1);
    QVERIFY(last().size < size * 2);
    QCOMPARE(loupe::sheet::linesOf(last(), edit.style()).size(), std::size_t{1});
    const auto side = grip(Grip::Side, 1);
    pull(side, {side.x - frame.width * 0.45, side.y});
    QVERIFY(loupe::sheet::linesOf(last(), edit.style()).size() > 1);
    // A slider is one step, however often it reports.
    const auto before = last();
    for (const auto gap : {1.1, 1.2, 1.3}) edit.set(QStringLiteral("leading"), gap);
    QCOMPARE(last().leading, 1.3);
    edit.undo();
    QVERIFY(last() == before);
    // The next text looks the same.
    edit.setTool(QStringLiteral("text"));
    QCOMPARE(look("fill").toString(), QStringLiteral("#FFE58A"));
    edit.setTool(QStringLiteral("select"));
}

void ApplicationControllerTest::aDrawingsLayersAreEditedAndKept()
{
    using Layers = loupe::app::sheet::SheetLayers;
    QTemporaryDir cache;
    QTemporaryDir place;
    const auto file = place.filePath(QStringLiteral("plate.dxf"));
    QVERIFY(QFile::copy(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf"), file));
    const auto layersOf = [](loupe::app::sheet::SheetController& sheet) { return qobject_cast<Layers*>(sheet.layersObject()); };
    const auto named = [](const Layers& layers, const QString& name) {
        for (int row = 0; row < layers.count(); ++row)
            if (layers.data(layers.index(row), Layers::NameRole).toString() == name) return layers.data(layers.index(row), Layers::NumberRole).toInt();
        return -1;
    };
    {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
        controller.openFile(QUrl::fromLocalFile(file));
        QTRY_VERIFY_WITH_TIMEOUT(controller.documentState() == loupe::app::DocumentState::SheetReady, 10'000);
        auto& sheet = controller.sheet();
        auto& edit = sheet.edit();
        auto& layers = *layersOf(sheet);
        sheet.setPage(0);
        edit.setActive(true);
        const auto part = named(layers, QStringLiteral("PART"));
        const auto other = named(layers, QStringLiteral("HIDDEN_IN_VIEW"));
        QVERIFY(part > 0 && other > 0);

        // Names as CAD takes them, each once.
        QVERIFY(!layers.rename(part, QStringLiteral("a/b")).isEmpty());
        QVERIFY(!layers.rename(part, QStringLiteral("hidden_in_view")).isEmpty());
        QVERIFY(!layers.rename(part, QStringLiteral("  ")).isEmpty());
        QVERIFY(!edit.canUndo());
        QVERIFY(layers.rename(part, QStringLiteral("Housing")).isEmpty());
        QCOMPARE(named(layers, QStringLiteral("Housing")), part);
        layers.setColor({part}, QStringLiteral("#FF3B30"));
        const auto itemsIn = [&](const int layer) {
            const auto& items = sheet.current()->scene.items;
            return std::count_if(items.begin(), items.end(), [&](const auto& item) { return static_cast<int>(item.layer) == layer && sheet.shown().has(item); });
        };
        const auto onPart = itemsIn(part);
        QVERIFY(onPart > 1);
        for (const auto& item : sheet.current()->scene.items)
            if (static_cast<int>(item.layer) == part) QCOMPARE(item.color.rgb, 0xFF3B30u);

        // Removed with what is on it, and back.
        layers.remove({other});
        QCOMPARE(itemsIn(other), 0);
        QCOMPARE(named(layers, QStringLiteral("HIDDEN_IN_VIEW")), -1);
        edit.undo();
        QVERIFY(itemsIn(other) > 0);
        QCOMPARE(named(layers, QStringLiteral("HIDDEN_IN_VIEW")), other);
        edit.redo();
        // Layer 0 is always there.
        const auto zero = named(layers, QStringLiteral("0"));
        if (zero == 0) {
            layers.remove({0});
            QCOMPARE(named(layers, QStringLiteral("0")), 0);
        }

        // A new one is drawn on, and takes what is selected.
        const auto added = layers.add();
        QCOMPARE(layers.drawnOn(), added);
        QVERIFY(layers.rename(added, QStringLiteral("Check")).isEmpty());
        layers.setColor({added}, QStringLiteral("#007AFF"));
        edit.setTool(QStringLiteral("rectangle"));
        clickIn(edit, {20, 300});
        clickIn(edit, {50, 320});
        QCOMPARE(edit.notes().size(), std::size_t{1});
        QCOMPARE(edit.notes().front().layer, added);
        QCOMPARE(edit.notesShown().front().color.rgb, 0x007AFFu);
        layers.selectOn(part);
        QVERIFY(edit.selectedCount() > 0);
        layers.moveSelectionTo(added);
        QCOMPARE(itemsIn(part), 0);
        QCOMPARE(itemsIn(added), onPart);
        edit.undo();
        QCOMPARE(itemsIn(part), onPart);
        // Hidden with its layer.
        layers.setShown(layers.rowOf(added), false);
        QVERIFY(edit.notesShown().empty());
        layers.setShown(layers.rowOf(added), true);
        // The file as it was, for a look.
        edit.setShowOriginal(true);
        QCOMPARE(named(layers, QStringLiteral("PART")), part);
        edit.setShowOriginal(false);
        QCOMPARE(named(layers, QStringLiteral("Housing")), part);
    }
    // As it was left.
    loupe::app::ApplicationController again(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
    again.openFile(QUrl::fromLocalFile(file));
    QTRY_VERIFY_WITH_TIMEOUT(again.documentState() == loupe::app::DocumentState::SheetReady, 10'000);
    auto& sheet = again.sheet();
    sheet.setPage(0);
    auto& layers = *layersOf(sheet);
    QVERIFY(named(layers, QStringLiteral("Housing")) > 0);
    QVERIFY(named(layers, QStringLiteral("Check")) > 0);
    QCOMPARE(named(layers, QStringLiteral("HIDDEN_IN_VIEW")), -1);
    QCOMPARE(sheet.edit().notes().size(), std::size_t{1});
    QCOMPARE(sheet.edit().notes().front().layer, named(layers, QStringLiteral("Check")));
}

void ApplicationControllerTest::aShapeIsSetToASizeAndMeasured()
{
    QTemporaryDir cache;
    QTemporaryDir place;
    const auto file = place.filePath(QStringLiteral("plate.dxf"));
    QVERIFY(QFile::copy(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf"), file));
    const auto close = [](const double a, const double b) { return std::abs(a - b) < 1e-6 * std::max(1.0, std::abs(b)); };
    QVariantMap view;
    {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
        controller.openFile(QUrl::fromLocalFile(file));
        QTRY_VERIFY_WITH_TIMEOUT(controller.documentState() == loupe::app::DocumentState::SheetReady, 10'000);
        auto& sheet = controller.sheet();
        auto& edit = sheet.edit();
        auto& measure = sheet.measure();
        sheet.setPage(0);
        sheet.setScale(1);
        const auto box = sheet.current()->scene.box;
        // Well clear of the drawing.
        const auto x = box.maxX + 1000;
        const auto y = box.maxY + 1000;
        edit.setActive(true);
        edit.setTool(QStringLiteral("rectangle"));
        QVERIFY(!edit.look().value(QStringLiteral("width")).toBool());
        clickIn(edit, {x, y});
        clickIn(edit, {x + 33.3, y - 21.7});
        const auto look = [&](const char* key) { return edit.look().value(QLatin1String(key)).toDouble(); };
        QVERIFY(close(look("width"), 33.3) && close(look("height"), 21.7));
        QCOMPARE(edit.measures().value(QStringLiteral("text")).toString(), QStringLiteral("33.3 × 21.7 ") + edit.look().value(QStringLiteral("unit")).toString());

        // Exactly as large as it is told, from the corner it was begun at.
        edit.set(QStringLiteral("width"), 120);
        edit.set(QStringLiteral("height"), 60.25);
        QVERIFY(close(look("width"), 120) && close(look("height"), 60.25));
        QVERIFY(close(edit.notes().front().a.x, x) && close(edit.notes().front().a.y, y));
        QVERIFY(edit.notes().front().b.y < y);
        edit.set(QStringLiteral("width"), -4);
        edit.set(QStringLiteral("width"), QStringLiteral("wide"));
        QVERIFY(close(look("width"), 120));

        // Shown with the digits that say something, in another unit if that is asked for. The
        // drawing and what is measured on it stay in theirs.
        QCOMPARE(sheet.unit(), QStringLiteral("mm"));
        const std::pair<double, const char*> written[]{{1054.1516, "1054.15"}, {27.0758, "27.076"}, {0.5, ".5"}, {60, "60"}, {100.5, "100.5"}, {0.00042, ".00042"}, {12345678, "12345678"}};
        for (const auto& [value, text] : written) QCOMPARE(edit.sizeText(value), QLatin1String(text));
        QCOMPARE(edit.sizeText(1054.1516, true), QStringLiteral("1054.1516"));
        QCOMPARE(edit.sizeUnits(), (QStringList{QStringLiteral("mm"), QStringLiteral("in"), QStringLiteral("pt")}));
        edit.setSizeUnit(QStringLiteral("in"));
        QCOMPARE(edit.sizeText(12.7), QStringLiteral(".5"));
        QCOMPARE(edit.measures().value(QStringLiteral("text")).toString(), QStringLiteral("4.7244 × 2.372 in"));
        QVERIFY(close(look("width"), 120));
        edit.setSize(QStringLiteral("width"), QStringLiteral("1/2"));
        QVERIFY(close(look("width"), 12.7));
        edit.setSize(QStringLiteral("width"), QStringLiteral(" 72 pt"));
        QVERIFY(close(look("width"), 25.4));
        edit.setSize(QStringLiteral("width"), QStringLiteral("12 parsecs"));
        edit.setSize(QStringLiteral("width"), QStringLiteral("1/0"));
        QVERIFY(close(look("width"), 25.4));
        edit.setSize(QStringLiteral("width"), QStringLiteral("120,0 mm"));
        QVERIFY(close(look("width"), 120));
        edit.setSizeUnit(QStringLiteral("pt"));
        QCOMPARE(edit.sizeText(25.4), QStringLiteral("72"));
        QCOMPARE(sheet.unit(), QStringLiteral("mm"));

        // At the drawing's scale.
        sheet.setScale(0.5);
        QVERIFY(close(look("width"), 240));
        edit.set(QStringLiteral("width"), 120);
        QVERIFY(close(edit.notes().front().b.x, x + 60));
        edit.undo();
        sheet.setScale(1);
        QVERIFY(close(look("width"), 120));

        // Measured like the rest of the drawing: a side, and what is inside.
        edit.setActive(false);
        measure.clickAt({x + 30, y}, 2, false);
        QCOMPARE(measure.valueText(), QStringLiteral("120 mm"));
        measure.clearPicks();
        measure.clickAt({x + 50, y - 20}, 2, false);
        QCOMPARE(measure.resultText(), QStringLiteral("7230"));
        measure.clearPicks();
        // Across it, kept in the view; it follows the shape.
        measure.clickAt({x, y - 15}, 2, false);
        measure.clickAt({x + 120, y - 40}, 2, false);
        QCOMPARE(measure.valueText(), QStringLiteral("120 mm"));
        measure.pinResult();
        edit.setActive(true);
        edit.selectAll();
        QVERIFY(edit.selectedNotes().size() == 1);
        edit.setTool(QStringLiteral("select"));
        clickIn(edit, {x, y - 15});
        edit.set(QStringLiteral("width"), 90);
        QCOMPARE(measure.pinnedResults().size(), 1);
        QCOMPARE(measure.pinnedResults().front().toMap().value(QStringLiteral("text")).toString(), QStringLiteral("90 mm"));

        // A circle by its diameter and a line by its length.
        edit.setTool(QStringLiteral("circle"));
        clickIn(edit, {x + 500, y});
        clickIn(edit, {x + 510, y});
        edit.set(QStringLiteral("diameter"), 42);
        QVERIFY(close(look("diameter"), 42) && close(edit.notes().back().a.x, x + 500));
        edit.setTool(QStringLiteral("line"));
        clickIn(edit, {x, y + 500});
        clickIn(edit, {x + 30, y + 540});
        QVERIFY(edit.stepBack());
        QVERIFY(close(look("length"), 50));
        edit.set(QStringLiteral("length"), 100);
        QVERIFY(close(edit.notes().back().b.x, x + 60) && close(edit.notes().back().b.y, y + 580));
        edit.setActive(false);
        measure.clickAt({x + 521, y}, 1, false);
        QCOMPARE(measure.pickedEntities().size(), 1);
        measure.setModeName(QStringLiteral("radius"));
        measure.clickAt({x + 500 + 21 * 0.6, y + 21 * 0.8}, 1, false);
        QCOMPARE(measure.valueText(), QStringLiteral("42 mm"));
        // Gone with what it was on.
        measure.pinResult();
        QCOMPARE(measure.pinnedResults().size(), 2);
        edit.undo();
        edit.undo();
        edit.undo();
        QCOMPARE(measure.pinnedResults().size(), 2);
        edit.undo();
        QCOMPARE(measure.pinnedResults().size(), 1);
        view = sheet.state();
    }
    // Kept with the file, and measured again.
    loupe::app::ApplicationController again(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
    again.sheet().restoreState(view);
    again.openFile(QUrl::fromLocalFile(file));
    QTRY_VERIFY_WITH_TIMEOUT(again.documentState() == loupe::app::DocumentState::SheetReady, 10'000);
    again.sheet().setPage(0);
    QCOMPARE(again.sheet().edit().notes().size(), std::size_t{1});
    QCOMPARE(again.sheet().edit().sizeUnit(), QStringLiteral("pt"));
    QCOMPARE(again.sheet().unit(), QStringLiteral("mm"));
    QCOMPARE(again.sheet().measure().pinnedResults().size(), 1);
    QCOMPARE(again.sheet().measure().pinnedResults().front().toMap().value(QStringLiteral("text")).toString(), QStringLiteral("90 mm"));
}

void ApplicationControllerTest::aLineIsBuiltPointByPoint()
{
    using Note = loupe::sheet::Note;
    using Grip = loupe::app::sheet::SheetEdit::Grip;
    QTemporaryDir cache;
    QTemporaryDir place;
    const auto file = place.filePath(QStringLiteral("plate.dxf"));
    QVERIFY(QFile::copy(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf"), file));
    std::vector<Note> kept;
    {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
        controller.openFile(QUrl::fromLocalFile(file));
        QTRY_VERIFY_WITH_TIMEOUT(controller.documentState() == loupe::app::DocumentState::SheetReady, 10'000);
        auto& sheet = controller.sheet();
        auto& edit = sheet.edit();
        sheet.setPage(0);
        edit.setActive(true);
        const auto last = [&]() -> const Note& { return edit.notes().back(); };

        // Each click is a bend; Shift keeps each stretch straight or at 45 degrees.
        edit.setTool(QStringLiteral("line"));
        clickIn(edit, {20, 300});
        clickIn(edit, {50, 303}, true);
        clickIn(edit, {72, 320}, true);
        QCOMPARE(edit.notes().size(), std::size_t{0});
        // Its last point back, and another.
        edit.undo();
        clickIn(edit, {70, 318}, true);
        QVERIFY(edit.finishLine());
        QCOMPARE(edit.notes().size(), std::size_t{1});
        QCOMPARE(last().path.size(), std::size_t{3});
        QVERIFY(std::abs(last().path[1].at.y - 300) < 1e-9);
        QVERIFY(std::abs((last().b.x - last().path[1].at.x) - (last().b.y - last().path[1].at.y)) < 1e-9);
        QCOMPARE(edit.tool(), QStringLiteral("select"));

        // A point is put in by dragging the middle of a stretch, made smooth and taken out.
        const auto press = [&](const Spot at, const bool twice) {
            edit.press({at, 0.8, false, twice, false, 0.1});
            edit.release({at, 0.8, false, false, false, 0.1});
        };
        edit.press({{last().path[1].at.x / 2 + 10, 300}, 0.8, false, false, false, 0.1});
        edit.move({{35, 280}, 0.8, false, false, false, 0.1}, true);
        edit.release({{35, 280}, 0.8, false, false, false, 0.1});
        QCOMPARE(last().path.size(), std::size_t{4});
        press({35, 280}, false);
        QCOMPARE(edit.activeNode(), 1);
        press({35, 280}, true);
        QVERIFY(last().path[1].curved());
        // Its handles turn together, but with Alt.
        Spot handle{};
        for (const auto& point : edit.grips(0.1))
            if (point.grip == Grip::Out) handle = point.at;
        edit.press({handle, 0.8, false, false, true, 0.1});
        edit.move({{handle.x, handle.y + 12}, 0.8, false, false, true, 0.1}, true);
        edit.release({{handle.x, handle.y + 12}, 0.8, false, false, true, 0.1});
        const auto& node = last().path[1];
        QVERIFY(std::abs(node.in.x * node.out.y - node.in.y * node.out.x) > 1);
        edit.removeSelection();
        QCOMPARE(last().path.size(), std::size_t{3});

        // Pulled while it is set, a point is smooth; a second click where it ends is the end.
        edit.setTool(QStringLiteral("arrow"));
        clickIn(edit, {100, 300});
        dragIn(edit, {130, 320}, {145, 320});
        clickIn(edit, {170, 300});
        clickIn(edit, {170, 300}, false, true);
        QVERIFY(!edit.typing().isEmpty());
        edit.finishTyping(QStringLiteral("Weld here"));
        QCOMPARE(edit.notes().size(), std::size_t{2});
        QCOMPARE(QString::fromStdString(last().text), QStringLiteral("Weld here"));
        QVERIFY(last().path[1].curved() && std::abs(last().path[1].in.x + 15) < 1e-9);

        // Left for another tool, what was built so far is kept; one point is nothing.
        edit.setTool(QStringLiteral("line"));
        clickIn(edit, {200, 300});
        clickIn(edit, {230, 320});
        edit.setTool(QStringLiteral("line"));
        edit.setTool(QStringLiteral("circle"));
        QCOMPARE(edit.notes().size(), std::size_t{3});
        edit.setTool(QStringLiteral("line"));
        clickIn(edit, {200, 340});
        edit.setTool(QStringLiteral("select"));
        QCOMPARE(edit.notes().size(), std::size_t{3});
        kept = edit.notes();
    }
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
    controller.openFile(QUrl::fromLocalFile(file));
    QTRY_VERIFY_WITH_TIMEOUT(controller.documentState() == loupe::app::DocumentState::SheetReady, 10'000);
    controller.sheet().setPage(0);
    const auto& notes = controller.sheet().edit().notes();
    QCOMPARE(notes.size(), kept.size());
    for (std::size_t i = 0; i < notes.size(); ++i) {
        auto same = kept[i];
        same.id = notes[i].id;
        QVERIFY(notes[i] == same);
    }
}

void ApplicationControllerTest::aDrawingOpensPageByPageAndComesBackAsItWas_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("dxf") << QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf");
#ifdef LOUPE_DWG_PATH
    QTest::newRow("dwg") << QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dwg");
#endif
}

void ApplicationControllerTest::aDrawingOpensPageByPageAndComesBackAsItWas()
{
#ifdef LOUPE_DWG_PATH
    qputenv("LOUPE_DWG_CONVERTER", LOUPE_DWG_PATH);
#endif
    QFETCH(QString, file);
    using loupe::app::DocumentState;
    const auto value = [](loupe::app::sheet::SheetController& sheet) { return sheet.measure().valueText(); };
    QTemporaryDir cache;
    QVariantMap left;
    {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
        controller.openFile(QUrl::fromLocalFile(file));
        QVERIFY(controller.isSheet());
        QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress(), 10'000);
        QVERIFY2(controller.documentState() == DocumentState::SheetReady, qPrintable(controller.errorMessage()));
        QVERIFY(controller.openTiming().value(QStringLiteral("viewMs")).toLongLong() >= 0);
        auto& sheet = controller.sheet();
        QStringList names;
        for (const auto& page : sheet.pages()) names += page.toMap().value(QStringLiteral("name")).toString();
        QCOMPARE(names, (QStringList{QStringLiteral("Model"), QStringLiteral("General 总图"), QStringLiteral("Detail"), QStringLiteral("Turned")}));
        QCOMPARE(sheet.unit(), QStringLiteral("mm"));
        QVERIFY(sheet.unitKnown());

        // Its dimension says 20000 where 200 is drawn: at 1:100, until told otherwise.
        sheet.setPage(0);
        QVERIFY(std::abs(sheet.scale() - 0.01) < 1e-9);
        sheet.setScale(1);
        // The edge of the 50 mm hole.
        sheet.measure().clickAt({60 + 25 * 0.6, 60 + 25 * 0.8}, 0.5, false);
        QVERIFY2(value(sheet).contains(QStringLiteral("50 mm")), qPrintable(value(sheet)));
        // In another unit it is another size, and the file is asked about again only if told.
        sheet.setUnit(QStringLiteral("in"));
        QVERIFY2(value(sheet).contains(QStringLiteral("50 in")) || value(sheet).contains(QStringLiteral("1270")), qPrintable(value(sheet)));
        sheet.setUnit(QStringLiteral("cm"));

        sheet.setPage(2);
        auto* layers = qobject_cast<loupe::app::sheet::SheetLayers*>(sheet.layersObject());
        QVERIFY(layers->count() > 1);
        layers->setShown(1, false);
        QCOMPARE(layers->hiddenCount(), 1);
        sheet.setView({{12, 34}, 5});
        left = controller.sessionState();
        QVERIFY(!left.isEmpty());
    }
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache.path());
    controller.setSession(left);
    controller.openSession();
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == DocumentState::SheetReady, 10'000);
    auto& sheet = controller.sheet();
    QCOMPARE(sheet.page(), 2);
    QCOMPARE(sheet.unit(), QStringLiteral("cm"));
    QCOMPARE(qobject_cast<loupe::app::sheet::SheetLayers*>(sheet.layersObject())->hiddenCount(), 1);
    QCOMPARE(sheet.view().centre.y, 34.0);
    QCOMPARE(sheet.view().scale, 5.0);
    sheet.setPage(0);
    QCOMPARE(sheet.scale(), 1.0);

    // A model in the same tab afterwards has nothing of the drawing left.
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-after-sheet.step").toStdString());
    controller.openFile(QUrl::fromLocalFile(QFileInfo(QString::fromStdString(fixture.string())).absoluteFilePath()));
    QVERIFY(!controller.isSheet());
    QVERIFY(!sheet.ready());
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == DocumentState::TreeReady, 10'000);
}

void ApplicationControllerTest::aDrawingThatCannotBeReadSaysWhy()
{
#ifdef LOUPE_DWG_PATH
    qputenv("LOUPE_DWG_CONVERTER", LOUPE_DWG_PATH);
#endif
    QTemporaryDir folder;
    for (const auto& [name, bytes] : {std::pair{"empty.dxf", QByteArray()}, std::pair{"words.dxf", QByteArray("This is not a drawing.\n")},
                                      std::pair{"cut.dwg", QByteArray("AC1032").append(QByteArray(200, '\0'))}, std::pair{"old.dwg", QByteArray("AC1004").append(QByteArray(9000, '\0'))}}) {
        QFile file(folder.filePath(QString::fromLatin1(name)));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(bytes);
        file.close();
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), folder.filePath(QStringLiteral("cache")));
        controller.openFile(QUrl::fromLocalFile(file.fileName()));
        QTRY_VERIFY2_WITH_TIMEOUT(!controller.importInProgress(), name, 10'000);
        QCOMPARE(controller.documentState(), loupe::app::DocumentState::Invalid);
        QVERIFY2(controller.errorMessage().size() > 10, name);
        QVERIFY(!controller.sheet().ready());
    }
}

void ApplicationControllerTest::exportsTheAssemblyWithoutItsHiddenParts()
{
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-strip.step").toStdString());
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    const auto parts = geometryNodeIds(controller);
    QCOMPARE(parts.size(), 2);
    QCOMPARE(controller.hiddenPartCount(), 0);
    controller.setActiveNodeId(parts.at(0));
    controller.hideActiveNode();
    QCOMPARE(controller.hiddenPartCount(), 1);

    QTemporaryDir output;
    QVERIFY(output.isValid());
    const auto destination = QDir(output.path()).filePath(QStringLiteral("stripped.step"));
    QVERIFY(controller.exportAssemblyWithoutHiddenParts(QUrl::fromLocalFile(destination)));
    QVERIFY(controller.assemblyExportInProgress());
    QTRY_VERIFY_WITH_TIMEOUT(!controller.assemblyExportInProgress(), 10'000);
    QVERIFY2(controller.assemblyExportSucceeded(), qPrintable(controller.assemblyExportMessage()));
    QVERIFY(QFileInfo::exists(destination));

    // Read back: one of the two parts is left.
    loupe::app::ApplicationController reread(QStringLiteral(LOUPE_WORKER_PATH));
    reread.openFile(QUrl::fromLocalFile(destination));
    QTRY_VERIFY_WITH_TIMEOUT(!reread.importInProgress() && reread.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    QCOMPARE(geometryNodeIds(reread).size(), 1);
}

void ApplicationControllerTest::treeRowsReportHiddenAndPartlyHidden()
{
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-tree-visibility.step").toStdString());
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    const auto parts = geometryNodeIds(controller);
    QCOMPARE(parts.size(), 2);
    const auto root = controller.assemblyTreeModel()->data(controller.assemblyTreeModel()->index(0, 0),
                                                           loupe::app::models::AssemblyTreeModel::StableIdRole).toString();
    QCOMPARE(controller.nodeVisibilityState(root), 0);

    const auto revision = controller.visibilityRevision();
    controller.setNodeHidden(parts.at(0), true);
    QVERIFY(controller.visibilityRevision() > revision);
    QCOMPARE(controller.nodeVisibilityState(parts.at(0)), 2);
    QCOMPARE(controller.nodeVisibilityState(parts.at(1)), 0);
    QCOMPARE(controller.nodeVisibilityState(root), 1);

    controller.setNodeHidden(root, true);
    QCOMPARE(controller.nodeVisibilityState(root), 2);
    controller.setNodeHidden(root, false);
    QCOMPARE(controller.nodeVisibilityState(root), 0);
    // Showing the assembly is one undoable step.
    controller.restoreVisibility();
    QCOMPARE(controller.nodeVisibilityState(root), 2);
}

void ApplicationControllerTest::fitViewNotifiesViewport()
{
    loupe::app::ApplicationController controller;
    QSignalSpy fitSpy(&controller, &loupe::app::ApplicationController::fitRequested);

    controller.fitView();

    QCOMPARE(fitSpy.count(), 1);
}

void ApplicationControllerTest::isolatesHidesAndRestoresTheActiveComponentForViewerPresentation()
{
    loupe::app::ApplicationController controller;
    controller.setActiveNodeId(QStringLiteral("occ-1"));

    controller.isolateActiveNode();
    QCOMPARE(controller.viewerPresentation(), loupe::app::ViewerPresentation::Isolate);
    controller.hideActiveNode();
    QCOMPARE(controller.viewerPresentation(), loupe::app::ViewerPresentation::Isolate);
    controller.restoreFullAssembly();
    QCOMPARE(controller.viewerPresentation(), loupe::app::ViewerPresentation::Full);
}

void ApplicationControllerTest::openingDocumentResetsTransientInspectionState()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-reset.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.setActiveNodeId(QStringLiteral("occ-1"));
    controller.isolateActiveNode();
    auto* section = qobject_cast<loupe::app::tools::SectionController*>(controller.sectionController());
    QVERIFY(section != nullptr);
    section->setEnabled(true);

    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));

    QCOMPARE(controller.viewerPresentation(), loupe::app::ViewerPresentation::Full);
    QVERIFY(!section->enabled());
}

void ApplicationControllerTest::reopensUnchangedStepFromLocalSnapshotCache()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-cache.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    QTemporaryDir cacheDirectory;
    QVERIFY(cacheDirectory.isValid());
    {
        loupe::app::ApplicationController initial(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
        initial.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
        QTRY_COMPARE_WITH_TIMEOUT(initial.documentState(), loupe::app::DocumentState::TreeReady, 10'000);
        QVERIFY(!initial.cacheHit());
    }

    loupe::app::ApplicationController reopened(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
    QSignalSpy meshSpy(&reopened, &loupe::app::ApplicationController::meshInstanceReady);
    QSignalSpy snapshotSpy(&reopened, &loupe::app::ApplicationController::snapshotChanged);
    reopened.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));

    QTRY_COMPARE_WITH_TIMEOUT(reopened.documentState(), loupe::app::DocumentState::TreeReady, 10'000);
    QVERIFY(reopened.cacheHit());
    QTRY_VERIFY_WITH_TIMEOUT(meshSpy.count() > 0, 10'000);
    QTRY_VERIFY_WITH_TIMEOUT(!reopened.importInProgress(), 10'000);
    // Opening emits one reset before the cached snapshot; the background worker must not add a third reset.
    QCOMPARE(snapshotSpy.count(), 2);
}

void ApplicationControllerTest::manualUnitOverrideReimportsAtTheRequestedScale()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-unit-override.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    QTemporaryDir cacheDirectory;
    QVERIFY(cacheDirectory.isValid());
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());

    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_COMPARE_WITH_TIMEOUT(controller.documentState(), loupe::app::DocumentState::TreeReady, 10'000);
    QTRY_VERIFY_WITH_TIMEOUT(controller.modelExtentMm() > 0.0, 10'000);
    const auto millimeterExtent = controller.modelExtentMm();
    QCOMPARE(controller.effectiveUnit(), QStringLiteral("mm"));

    QVERIFY(controller.setUnitOverride(QStringLiteral("in")));
    QTRY_COMPARE_WITH_TIMEOUT(controller.documentState(), loupe::app::DocumentState::TreeReady, 10'000);
    QCOMPARE(controller.effectiveUnit(), QStringLiteral("in"));
    QTRY_VERIFY_WITH_TIMEOUT(controller.modelExtentMm() > 0.0, 10'000);
    QVERIFY(qAbs(controller.modelExtentMm() - millimeterExtent * 25.4) < 0.01);
}

void ApplicationControllerTest::selectedComponentFeedsGeometryBackedMeasurementModes()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-measurement.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_COMPARE_WITH_TIMEOUT(controller.documentState(), loupe::app::DocumentState::TreeReady, 10'000);

    const auto geometry = QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object().value(QStringLiteral("geometry")).toArray();
    QVERIFY(!geometry.isEmpty());
    controller.setActiveNodeId(geometry.first().toObject().value(QStringLiteral("nodeId")).toString());
    QTRY_VERIFY_WITH_TIMEOUT(controller.activeVolumeMm3() > 0.0, 10'000);
    auto* measurement = qobject_cast<loupe::app::tools::MeasurementController*>(controller.measurementController());
    QVERIFY(measurement != nullptr);
    measurement->setMode(loupe::app::tools::MeasurementMode::Volume);
    QVERIFY(measurement->resultValue() > 0.0);
    QCOMPARE(measurement->resultUnit(), QStringLiteral("mm³"));
}

void ApplicationControllerTest::viewportPickRecordsPointMeasurementWithoutChangingSelection()
{
    loupe::app::ApplicationController controller;
    controller.acceptViewPick(QStringLiteral("occ-picked"), 0.0, 0.0, 0.0, 0.0, 0.0, 1.0);
    controller.acceptViewPick(QStringLiteral("occ-picked"), 25.4, 0.0, 0.0, 0.0, 0.0, 1.0);

    QVERIFY(controller.activeNodeId().isEmpty());
    auto* measurement = qobject_cast<loupe::app::tools::MeasurementController*>(controller.measurementController());
    QVERIFY(measurement != nullptr);
    QCOMPARE(measurement->resultLabel(), QStringLiteral("25.4 mm"));
}

void ApplicationControllerTest::topologyPickRecordsEntityMeasurementWithoutChangingSelection()
{
    loupe::app::ApplicationController controller;
    auto* measurement = qobject_cast<loupe::app::tools::MeasurementController*>(controller.measurementController());
    QVERIFY(measurement != nullptr);
    measurement->setMode(loupe::app::tools::MeasurementMode::EdgeLength);

    QVERIFY(controller.acceptTopologyPick(QStringLiteral("occ-picked"), QStringLiteral("edge"), 6,
                                          1.0, 2.0, 3.0, 0.0, 0.0, 1.0, 431.0, 0.0));

    QVERIFY(controller.activeNodeId().isEmpty());
    QCOMPARE(measurement->resultLabel(), QStringLiteral("Edge length: 431 mm"));
}

void ApplicationControllerTest::viewportSelectionDoesNotRecordMeasurementPick()
{
    loupe::app::ApplicationController controller;
    auto* measurement = qobject_cast<loupe::app::tools::MeasurementController*>(controller.measurementController());
    QVERIFY(measurement != nullptr);

    controller.acceptViewSelection(QStringLiteral("occ-selected"), 12.0, 4.0, 2.0, 0.0, 0.0, 1.0);

    QCOMPARE(controller.activeNodeId(), QStringLiteral("occ-selected"));
    QVERIFY(measurement->pickedPoints().isEmpty());
}

void ApplicationControllerTest::appearanceOverridesMaterialAndSourceColor()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-appearance.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_COMPARE_WITH_TIMEOUT(controller.documentState(), loupe::app::DocumentState::TreeReady, 10'000);

    const auto geometry = QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object().value(QStringLiteral("geometry")).toArray();
    QVERIFY(!geometry.isEmpty());
    controller.setActiveNodeId(geometry.first().toObject().value(QStringLiteral("nodeId")).toString());
    QVERIFY(controller.assignActiveMaterial(QStringLiteral("aluminum-6061")));
    QCOMPARE(controller.resolvedAppearanceColor(controller.activeNodeId(), QStringLiteral("#112233")), QStringLiteral("#B8C2CC"));
    QVERIFY(controller.setActiveAppearanceColor(QStringLiteral("#FF0055"), QStringLiteral("occurrence")));
    QCOMPARE(controller.resolvedAppearanceColor(controller.activeNodeId(), QStringLiteral("#112233")), QStringLiteral("#FF0055"));
    QVERIFY(controller.clearActiveAppearanceColor(QStringLiteral("occurrence")));
    QCOMPARE(controller.resolvedAppearanceColor(controller.activeNodeId(), QStringLiteral("#112233")), QStringLiteral("#B8C2CC"));
}

void ApplicationControllerTest::uncolouredPartsCarryNoColourAndContainersShowTheirGeometry()
{
    // The inspector swatch and the viewport must resolve a part's colour the same way. An
    // uncoloured part used to arrive painted with a teal placeholder while the swatch fell
    // back on its own, and a subassembly's swatch showed a colour none of its parts had.
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-uncoloured.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    QSignalSpy meshSpy(&controller, &loupe::app::ApplicationController::meshInstanceReady);
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    QVERIFY(meshSpy.count() > 0);
    for (const auto& arguments : meshSpy) QVERIFY(arguments.at(3).toString().isEmpty());

    const auto document = QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object();
    const auto geometry = document.value(QStringLiteral("geometry")).toArray();
    QVERIFY(geometry.size() >= 2);
    QString rootId;
    for (const auto& value : document.value(QStringLiteral("nodes")).toArray()) {
        if (value.toObject().value(QStringLiteral("kind")).toInt() == static_cast<int>(loupe::domain::NodeKind::Root))
            rootId = value.toObject().value(QStringLiteral("id")).toString();
    }
    QVERIFY(!rootId.isEmpty());

    const auto partId = geometry.first().toObject().value(QStringLiteral("nodeId")).toString();
    controller.setActiveNodeId(partId);
    QCOMPARE(controller.activeResolvedAppearanceColor(), QString{});
    controller.setActiveNodeId(rootId);
    QCOMPARE(controller.activeResolvedAppearanceColor(), QString{});

    controller.setActiveNodeId(partId);
    QVERIFY(controller.setActiveAppearanceColor(QStringLiteral("#FF0055"), QStringLiteral("occurrence")));
    controller.setActiveNodeId(rootId);
    QCOMPARE(controller.activeResolvedAppearanceColor(), QStringLiteral("#FF0055"));
}

void ApplicationControllerTest::aMulticolouredPartsSwatchShowsTheColourOfMostOfItsSurface()
{
    // A part arrives as one segment per face colour. The swatch took whichever segment came
    // last, so an orange part with one green face showed a green swatch.
    const auto fixture = loupe::tests::writeMostlyOrangeBoxWithAGreenFace(QStringLiteral("controller-two-colour.step").toStdString());
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    QSignalSpy meshSpy(&controller, &loupe::app::ApplicationController::meshInstanceReady);
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    QSet<QString> colours;
    for (const auto& arguments : meshSpy) colours.insert(arguments.at(3).toString());
    QCOMPARE(colours, (QSet<QString>{QStringLiteral("#D95900"), QStringLiteral("#00FF00")}));

    const auto geometry = QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object().value(QStringLiteral("geometry")).toArray();
    QCOMPARE(geometry.size(), 1);
    controller.setActiveNodeId(geometry.first().toObject().value(QStringLiteral("nodeId")).toString());
    QCOMPARE(controller.activeResolvedAppearanceColor(), QStringLiteral("#D95900"));

    // The same after the geometry is replayed from the session's cache, as a workspace
    // switch or a reopened tab does.
    const auto beforeReplay = meshSpy.count();
    controller.replayGeometry();
    QTRY_VERIFY_WITH_TIMEOUT(meshSpy.count() >= beforeReplay + 2, 5'000);
    QCOMPARE(controller.activeResolvedAppearanceColor(), QStringLiteral("#D95900"));
}

namespace {

QStringList geometryNodeIds(const loupe::app::ApplicationController& controller)
{
    QStringList nodeIds;
    for (const auto& value : QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object().value(QStringLiteral("geometry")).toArray())
        nodeIds.append(value.toObject().value(QStringLiteral("nodeId")).toString());
    return nodeIds;
}

loupe::app::exporting::ExportWorkspaceController* exportWorkspaceOf(loupe::app::ApplicationController& controller)
{
    return qobject_cast<loupe::app::exporting::ExportWorkspaceController*>(controller.exportWorkspaceController());
}

} // namespace

void ApplicationControllerTest::autoPartColoursGiveEachDefinitionItsOwnColour()
{
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-auto-colour.step").toStdString());
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    const auto parts = geometryNodeIds(controller);
    QCOMPARE(parts.size(), 2);

    // A fresh controller keeps the file's colours; these parts have none.
    QCOMPARE(controller.partColorMode(), QStringLiteral("file"));
    QCOMPARE(controller.resolvedAppearanceColor(parts.at(0), {}), QString{});

    QSignalSpy appearanceSpy(&controller, &loupe::app::ApplicationController::componentPropertiesChanged);
    controller.setPartColorMode(QStringLiteral("shades"));
    QCOMPARE(appearanceSpy.count(), 1);
    const auto first = controller.resolvedAppearanceColor(parts.at(0), {});
    const auto second = controller.resolvedAppearanceColor(parts.at(1), {});
    QVERIFY(QColor(first).isValid() && QColor(second).isValid());
    QVERIFY(first != second);

    // A user's own colour and a material still win over an automatic one.
    controller.setActiveNodeId(parts.at(0));
    QVERIFY(controller.setActiveAppearanceColor(QStringLiteral("#FF0055"), QStringLiteral("occurrence")));
    QCOMPARE(controller.resolvedAppearanceColor(parts.at(0), {}), QStringLiteral("#FF0055"));

    controller.shufflePartColors();
    QVERIFY(controller.resolvedAppearanceColor(parts.at(1), {}) != second);
    controller.setPartColorMode(QStringLiteral("unknown"));
    QCOMPARE(controller.partColorMode(), QStringLiteral("file"));
    QCOMPARE(controller.resolvedAppearanceColor(parts.at(1), {}), QString{});
}

void ApplicationControllerTest::materialAndColourApplyToEverythingSelected()
{
    // They went to the part clicked last only (#48).
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-selection-appearance.step").toStdString());
    QTemporaryDir cacheDirectory;
    const auto file = QUrl::fromLocalFile(QString::fromStdString(fixture.string()));
    const auto aluminium = QStringLiteral("aluminum-6061");
    const auto occurrence = QStringLiteral("occurrence");
    QStringList parts;
    {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
        controller.openFile(file);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
        parts = geometryNodeIds(controller);
        QCOMPARE(parts.size(), 2);

        controller.selectNode(parts.at(0), false);
        QVERIFY(controller.assignActiveMaterial(aluminium, occurrence));
        QVERIFY(controller.setActiveAppearanceColor(QStringLiteral("#FF0055"), occurrence));
        // The panel says so when the parts differ, and Clear is offered for any of them.
        controller.selectNode(parts.at(1), true);
        QVERIFY(controller.activeMaterialMixed());
        QCOMPARE(controller.activeMaterialId(), QString{});
        QVERIFY(controller.activeAppearanceMixed());
        QCOMPARE(controller.activeAppearanceColors().size(), 2);
        QVERIFY(controller.activeAppearanceOverridden());

        QVERIFY(controller.assignActiveMaterial(aluminium, occurrence));
        QVERIFY(controller.setActiveAppearanceColor(QStringLiteral("#00AA55"), occurrence));
        QVERIFY(!controller.activeMaterialMixed());
        QVERIFY(!controller.activeAppearanceMixed());
        QCOMPARE(controller.activeMaterialId(), aluminium);
        for (const auto& part : parts) QCOMPARE(controller.resolvedAppearanceColor(part, {}), QStringLiteral("#00AA55"));
    }
    // Both were stored, and Clear takes both away.
    loupe::app::ApplicationController reopened(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
    reopened.openFile(file);
    QTRY_VERIFY_WITH_TIMEOUT(!reopened.importInProgress() && reopened.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    for (const auto& part : parts) {
        reopened.selectNode(part, false);
        QCOMPARE(reopened.activeMaterialId(), aluminium);
        QCOMPARE(reopened.activeAppearanceColor(), QStringLiteral("#00AA55"));
    }
    reopened.selectNodes(parts, parts.at(0), false);
    QVERIFY(reopened.clearActiveAppearanceColor(occurrence));
    QVERIFY(!reopened.activeAppearanceOverridden());
}

void ApplicationControllerTest::materialAndColourChangesUndoAsOneStep()
{
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-appearance-undo.step").toStdString());
    QTemporaryDir cacheDirectory;
    const auto file = QUrl::fromLocalFile(QString::fromStdString(fixture.string()));
    const auto occurrence = QStringLiteral("occurrence");
    const auto red = QStringLiteral("#FF0055");
    const auto green = QStringLiteral("#00AA55");
    QStringList parts;
    {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
        controller.openFile(file);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
        parts = geometryNodeIds(controller);
        QCOMPARE(parts.size(), 2);
        QVERIFY(!controller.canUndoAppearance());
        QVERIFY(!controller.undoAppearance());

        controller.selectNode(parts.at(0), false);
        QVERIFY(controller.setActiveAppearanceColor(red, occurrence));
        controller.selectNodes(parts, parts.at(0), false);
        QVERIFY(controller.setActiveAppearanceColor(green, occurrence));
        // The same again is no step of its own.
        QVERIFY(controller.setActiveAppearanceColor(green, occurrence));
        QVERIFY(controller.assignActiveMaterial(QStringLiteral("aluminum-6061"), occurrence));

        // The undo does not depend on what is selected by then.
        controller.selectNode(parts.at(1), false);
        QVERIFY(controller.undoAppearance());
        QCOMPARE(controller.activeMaterialId(), QString{});
        QCOMPARE(controller.activeAppearanceColor(), green);
        QVERIFY(controller.undoAppearance());
        // Each part is back to what it was, not both to one colour.
        QCOMPARE(controller.resolvedAppearanceColor(parts.at(0), {}), red);
        QCOMPARE(controller.resolvedAppearanceColor(parts.at(1), {}), QString{});
        QVERIFY(controller.redoAppearance());
        for (const auto& part : parts) QCOMPARE(controller.resolvedAppearanceColor(part, {}), green);
        QVERIFY(controller.canRedoAppearance());
        QVERIFY(controller.undoAppearance());

        // A new change leaves nothing to redo.
        QVERIFY(controller.assignActiveMaterial(QStringLiteral("aluminum-6061"), occurrence));
        QVERIFY(!controller.canRedoAppearance());
        QVERIFY(controller.undoAppearance());
    }
    // What was undone is not stored either.
    loupe::app::ApplicationController reopened(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
    reopened.openFile(file);
    QTRY_VERIFY_WITH_TIMEOUT(!reopened.importInProgress() && reopened.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    QCOMPARE(reopened.resolvedAppearanceColor(parts.at(0), {}), red);
    QCOMPARE(reopened.resolvedAppearanceColor(parts.at(1), {}), QString{});
    QVERIFY(!reopened.canUndoAppearance());
}

void ApplicationControllerTest::allInstancesReachAPartDefinedMoreThanOnce()
{
    // One bolt in each of three sub-assemblies, each with a definition of its own (#51).
    const auto fixture = loupe::tests::writeDuplicatedDefinitionAssembly(QStringLiteral("controller-duplicated.step").toStdString());
    QTemporaryDir cacheDirectory;
    const auto file = QUrl::fromLocalFile(QString::fromStdString(fixture.string()));
    const auto blue = QStringLiteral("#2060C0");
    QStringList bolts;
    QStringList others;
    {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
        controller.openFile(file);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
        const auto parts = geometryNodeIds(controller);
        QCOMPARE(parts.size(), 6);
        // Bolt and other, sub-assembly by sub-assembly.
        for (qsizetype index = 0; index < parts.size(); ++index) (index % 2 == 0 ? bolts : others).append(parts.at(index));

        controller.selectNode(bolts.at(1), false);
        QVERIFY(controller.setActiveAppearanceColor(blue, QStringLiteral("definition")));
        for (const auto& bolt : bolts) QCOMPARE(controller.resolvedAppearanceColor(bolt, {}), blue);
        for (const auto& other : others) QCOMPARE(controller.resolvedAppearanceColor(other, {}), QString{});

        // The export bucket lists them once, and the other three parts each on their own.
        exportWorkspaceOf(controller)->setAllChecked(true);
        QList<int> copies;
        for (const auto& row : exportWorkspaceOf(controller)->bucketRows())
            if (bolts.contains(row.toMap().value(QStringLiteral("nodeId")).toString())) copies.append(row.toMap().value(QStringLiteral("copyCount")).toInt());
        QCOMPARE(copies, QList<int>{3});
    }
    loupe::app::ApplicationController reopened(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
    reopened.openFile(file);
    QTRY_VERIFY_WITH_TIMEOUT(!reopened.importInProgress() && reopened.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    for (const auto& bolt : bolts) QCOMPARE(reopened.resolvedAppearanceColor(bolt, {}), blue);
    for (const auto& other : others) QCOMPARE(reopened.resolvedAppearanceColor(other, {}), QString{});
}

void ApplicationControllerTest::exportsCarryTheColoursSetInLoupe()
{
    // Both ways out of the app, through the worker, and read back by a fresh one (#53).
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-export-colours.step").toStdString(),
                                                                  Quantity_Color(0.792, 0.820, 0.933, Quantity_TOC_sRGB));
    QTemporaryDir directory;
    const auto fileColor = QStringLiteral("#CAD1EE");
    const auto purple = QStringLiteral("#8040C0");
    // The colours a file opens with, by tree order.
    const auto coloursOf = [](const QString& path) {
        loupe::app::ApplicationController reader(QStringLiteral(LOUPE_WORKER_PATH));
        reader.openFile(QUrl::fromLocalFile(path));
        static_cast<void>(QTest::qWaitFor([&reader] {
            return !reader.importInProgress() && reader.documentState() == loupe::app::DocumentState::TreeReady;
        }, 10'000));
        QStringList colours;
        for (const auto& nodeId : geometryNodeIds(reader)) {
            reader.setActiveNodeId(nodeId);
            colours.append(reader.activeResolvedAppearanceColor());
        }
        return colours;
    };

    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), directory.filePath(QStringLiteral("cache")));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    const auto parts = geometryNodeIds(controller);
    QCOMPARE(parts.size(), 2);
    controller.selectNode(parts.at(1), false);
    QVERIFY(controller.setActiveAppearanceColor(purple, QStringLiteral("occurrence")));
    // On screen only: an automatic colour is not the user's, and is not written.
    controller.setPartColorMode(QStringLiteral("shades"));

    const auto assembly = directory.filePath(QStringLiteral("assembly.step"));
    QVERIFY(controller.exportAssemblyWithoutHiddenParts(QUrl::fromLocalFile(assembly)));
    QTRY_VERIFY_WITH_TIMEOUT(controller.assemblyExportSucceeded(), 10'000);
    QCOMPARE(coloursOf(assembly), (QStringList{fileColor, purple}));

    auto* workspace = exportWorkspaceOf(controller);
    workspace->setDestination(directory.path());
    workspace->setFormat(QStringLiteral("STEP"));
    for (const auto& part : parts) workspace->setChecked(part, true);
    QVERIFY(workspace->exportReviewedPlan());
    QTRY_VERIFY_WITH_TIMEOUT(!workspace->exporting(), 10'000);
    QCOMPARE(workspace->planRows().size(), 2);
    for (const auto& row : workspace->planRows()) {
        const auto map = row.toMap();
        const auto recoloured = map.value(QStringLiteral("nodeId")).toString() == parts.at(1);
        QCOMPARE(coloursOf(map.value(QStringLiteral("path")).toString()), QStringList{recoloured ? purple : fileColor});
    }
}

void ApplicationControllerTest::autoPartColoursTreatOneSharedFileColourAsNone()
{
    // The supplied sample gives all twelve parts SolidWorks' default #CAD1EE. A colour every
    // part shares tells them apart no better than none, so auto colour must still apply.
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-uniform-colour.step").toStdString(),
                                                                  Quantity_Color(0.792, 0.820, 0.933, Quantity_TOC_sRGB));
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    QSignalSpy meshSpy(&controller, &loupe::app::ApplicationController::meshInstanceReady);
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    const auto parts = geometryNodeIds(controller);
    QCOMPARE(parts.size(), 2);
    QVERIFY(controller.fileColorsUniform());
    // The colour arrives as the file wrote it (sRGB), not as OCCT's linear value in hex,
    // which turned #CAD1EE into #979FDA.
    QVERIFY(meshSpy.count() > 0);
    for (const auto& arguments : meshSpy) QCOMPARE(arguments.at(3).toString(), QStringLiteral("#CAD1EE"));
    const auto fileColor = QStringLiteral("#CAD1EE");
    QCOMPARE(controller.resolvedAppearanceColor(parts.at(0), fileColor), fileColor);

    controller.setPartColorMode(QStringLiteral("muted"));
    const auto first = controller.resolvedAppearanceColor(parts.at(0), fileColor);
    const auto second = controller.resolvedAppearanceColor(parts.at(1), fileColor);
    QVERIFY(first != fileColor && second != fileColor && first != second);
}

void ApplicationControllerTest::editedNamesTreeAndDatumAreExportedAndKept()
{
    // #46 and #47, through the worker, read back by a fresh app, and there again on reopening.
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-edits.step").toStdString());
    const auto file = QUrl::fromLocalFile(QString::fromStdString(fixture.string()));
    QTemporaryDir directory;
    const auto cache = directory.filePath(QStringLiteral("cache"));
    const auto ready = [](loupe::app::ApplicationController& controller) {
        return QTest::qWaitFor([&controller] {
            return !controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady;
        }, 10'000);
    };
    // "name(child,child)" of the tree as shown.
    const auto outline = [](const loupe::app::ApplicationController& controller) {
        const auto* tree = qobject_cast<const QAbstractItemModel*>(controller.property("assemblyTree").value<QObject*>());
        const std::function<QString(const QModelIndex&)> of = [&](const QModelIndex& index) {
            QStringList children;
            for (int row = 0; row < tree->rowCount(index); ++row) children.append(of(tree->index(row, 0, index)));
            const auto name = tree->data(index, loupe::app::models::AssemblyTreeModel::NameRole).toString();
            return children.isEmpty() ? name : QStringLiteral("%1(%2)").arg(name, children.join(QLatin1Char(',')));
        };
        return of(tree->index(0, 0));
    };
    const auto minimumOf = [](loupe::app::ApplicationController& controller, const QString& nodeId) {
        QVector3D minimum(1e9F, 0, 0);
        QVector3D maximum;
        static_cast<void>(controller.explodeController().assembledBox({nodeId}, &minimum, &maximum));
        return minimum;
    };

    QString edited;
    QString group;
    QVector3D sourceMinimum;
    const auto exported = directory.filePath(QStringLiteral("edited.step"));
    {
        loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH), cache);
        controller.openFile(file);
        QVERIFY(ready(controller));
        const auto parts = geometryNodeIds(controller);
        QCOMPARE(parts.size(), 2);
        sourceMinimum = minimumOf(controller, parts.at(0));
        QVERIFY(sourceMinimum.x() < 1e8F);
        controller.selectNode(parts.at(1), false);
        controller.hideActiveNode();
        QSignalSpy reloaded(&controller, &loupe::app::ApplicationController::snapshotChanged);
        auto& editor = controller.assemblyEditor();
        QVERIFY(editor.rename(parts.at(0), QStringLiteral("Lid"), false));
        group = editor.group(parts);
        QVERIFY(!group.isEmpty());
        QCOMPARE(controller.selectedNodeIds(), QStringList{group});
        QVERIFY(editor.rename(group, QStringLiteral("Covers"), false));
        editor.setDatumOrigin(5.0, -7.0, 11.0);
        // The view keeps its meshes, and what was hidden stays hidden.
        QCOMPARE(reloaded.count(), 0);
        QCOMPARE(controller.hiddenPartCount(), 1);
        QCOMPARE(controller.nodeVisibilityState(group), 1);
        controller.showAllNodes();
        QCOMPARE(controller.nodeDisplayName(parts.at(0)), QStringLiteral("Lid"));
        edited = outline(controller);
        QVERIFY2(edited.contains(QStringLiteral("(Covers(Lid")), qPrintable(edited));

        QVERIFY(controller.exportAssemblyWithoutHiddenParts(QUrl::fromLocalFile(exported)));
        QTRY_VERIFY_WITH_TIMEOUT(!controller.assemblyExportInProgress(), 10'000);
        QVERIFY2(controller.assemblyExportSucceeded(), qPrintable(controller.assemblyExportMessage()));

        // Part by part too: under its new name, in the new datum.
        auto* workspace = exportWorkspaceOf(controller);
        workspace->setDestination(directory.path());
        workspace->setFormat(QStringLiteral("STEP"));
        workspace->setChecked(parts.at(0), true);
        QVERIFY(workspace->exportReviewedPlan());
        QTRY_VERIFY_WITH_TIMEOUT(!workspace->exporting(), 10'000);
        const auto path = workspace->planRows().constFirst().toMap().value(QStringLiteral("path")).toString();
        QVERIFY2(QFileInfo(path).fileName().contains(QStringLiteral("Lid")), qPrintable(path));
        QVERIFY(QFileInfo::exists(path));
    }
    {
        loupe::app::ApplicationController reader(QStringLiteral(LOUPE_WORKER_PATH));
        reader.openFile(QUrl::fromLocalFile(exported));
        QVERIFY(ready(reader));
        QCOMPARE(outline(reader), edited);
        QVERIFY(!reader.assemblyEditor().restructured());
        const auto moved = minimumOf(reader, geometryNodeIds(reader).constFirst()) - sourceMinimum;
        QVERIFY2((moved - QVector3D(-5, 7, -11)).length() < 1e-3F,
                 qPrintable(QStringLiteral("%1 %2 %3").arg(moved.x()).arg(moved.y()).arg(moved.z())));
    }
    loupe::app::ApplicationController reopened(QStringLiteral(LOUPE_WORKER_PATH), cache);
    reopened.openFile(file);
    QVERIFY(ready(reopened));
    QCOMPARE(outline(reopened), edited);
    QCOMPARE(reopened.assemblyEditor().datumOrigin(), QVector3D(5, -7, 11));
    QVERIFY(!reopened.canUndoEdit());
    reopened.assemblyEditor().resetStructure();
    QVERIFY(!outline(reopened).contains(QStringLiteral("Covers")));
    QVERIFY(reopened.undoEdit());
    QCOMPARE(outline(reopened), edited);
}

void ApplicationControllerTest::undoTakesBackTheLatestEditOfAnyKind()
{
    const auto fixture = loupe::tests::writeTwoDefinitionAssembly(QStringLiteral("controller-edit-undo.step").toStdString());
    loupe::app::ApplicationController controller(QStringLiteral(LOUPE_WORKER_PATH));
    controller.openFile(QUrl::fromLocalFile(QString::fromStdString(fixture.string())));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.importInProgress() && controller.documentState() == loupe::app::DocumentState::TreeReady, 10'000);
    const auto part = geometryNodeIds(controller).constFirst();
    const auto original = controller.nodeDisplayName(part);
    auto& editor = controller.assemblyEditor();
    controller.selectNode(part, false);
    QVERIFY(!controller.canUndoEdit());
    QVERIFY(editor.rename(part, QStringLiteral("First"), false));
    QVERIFY(controller.setActiveAppearanceColor(QStringLiteral("#8040C0"), QStringLiteral("occurrence")));
    QVERIFY(editor.rename(part, QStringLiteral("Second"), false));
    QVERIFY(controller.undoEdit());
    QCOMPARE(controller.nodeDisplayName(part), QStringLiteral("First"));
    QCOMPARE(controller.activeAppearanceColor(), QStringLiteral("#8040C0"));
    QVERIFY(controller.undoEdit());
    QVERIFY(controller.activeAppearanceColor().isEmpty());
    QVERIFY(controller.undoEdit());
    QCOMPARE(controller.nodeDisplayName(part), original);
    QVERIFY(!controller.undoEdit());
    QVERIFY(controller.redoEdit());
    QCOMPARE(controller.nodeDisplayName(part), QStringLiteral("First"));
    QVERIFY(controller.activeAppearanceColor().isEmpty());
    QVERIFY(controller.redoEdit());
    QCOMPARE(controller.activeAppearanceColor(), QStringLiteral("#8040C0"));
    // Something new after an undo: what was undone, of either kind, is gone.
    QVERIFY(controller.undoEdit());
    QVERIFY(editor.rename(part, QStringLiteral("Third"), false));
    QVERIFY(!controller.canRedoEdit());
    QVERIFY(controller.undoEdit());
    QVERIFY(controller.setActiveAppearanceColor(QStringLiteral("#00AA55"), QStringLiteral("occurrence")));
    QVERIFY(!controller.canRedoEdit());
}

void ApplicationControllerTest::reopensSourceWithPersistedAppearanceOverrides()
{
    const auto fixture = loupe::tests::writeRepeatedBoxAssembly(QStringLiteral("controller-persisted-appearance.step").toStdString(), loupe::tests::FixtureUnit::Millimeter);
    QTemporaryDir cacheDirectory;
    QVERIFY(cacheDirectory.isValid());
    const auto file = QUrl::fromLocalFile(QString::fromStdString(fixture.string()));
    QString selectedNodeId;

    {
        loupe::app::ApplicationController initial(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
        initial.openFile(file);
        QTRY_COMPARE_WITH_TIMEOUT(initial.documentState(), loupe::app::DocumentState::TreeReady, 10'000);
        const auto geometry = QJsonDocument::fromJson(initial.snapshotJson().toUtf8()).object().value(QStringLiteral("geometry")).toArray();
        QVERIFY(!geometry.isEmpty());
        selectedNodeId = geometry.first().toObject().value(QStringLiteral("nodeId")).toString();
        initial.setActiveNodeId(selectedNodeId);
        QVERIFY(initial.assignActiveMaterial(QStringLiteral("aluminum-6061"), QStringLiteral("occurrence")));
        QVERIFY(initial.setActiveAppearanceColor(QStringLiteral("#FF0055"), QStringLiteral("occurrence")));
    }

    loupe::app::ApplicationController reopened(QStringLiteral(LOUPE_WORKER_PATH), cacheDirectory.path());
    reopened.openFile(file);
    QTRY_COMPARE_WITH_TIMEOUT(reopened.documentState(), loupe::app::DocumentState::TreeReady, 10'000);
    reopened.setActiveNodeId(selectedNodeId);
    QCOMPARE(reopened.activeMaterialId(), QStringLiteral("aluminum-6061"));
    QCOMPARE(reopened.activeAppearanceColor(), QStringLiteral("#FF0055"));
}


// The renderer is Y-up while mechanical CAD is overwhelmingly Z-up, so a named
// view has to resolve against the document's own convention. Getting this wrong
// makes "Top" produce a front elevation, which in a 1:1 drawing is a wrong part
// rather than a cosmetic annoyance.
void ApplicationControllerTest::resolvesStandardViewsAgainstDocumentUpAxis()
{
    loupe::app::ApplicationController controller;

    QCOMPARE(controller.upAxis(), QStringLiteral("Z"));
    QCOMPARE(controller.directionForStandardView(QStringLiteral("Top")), QVector3D(0, 0, 1));
    QCOMPARE(controller.directionForStandardView(QStringLiteral("Bottom")), QVector3D(0, 0, -1));
    QCOMPARE(controller.directionForStandardView(QStringLiteral("Front")), QVector3D(0, -1, 0));
    QCOMPARE(controller.directionForStandardView(QStringLiteral("Back")), QVector3D(0, 1, 0));

    QSignalSpy spy(&controller, &loupe::app::ApplicationController::upAxisChanged);
    QVERIFY(controller.setUpAxis(QStringLiteral("Y")));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(controller.upAxis(), QStringLiteral("Y"));
    QCOMPARE(controller.directionForStandardView(QStringLiteral("Top")), QVector3D(0, 1, 0));
    QCOMPARE(controller.directionForStandardView(QStringLiteral("Front")), QVector3D(0, 0, 1));

    // Left and right are the same axis under either convention.
    QCOMPARE(controller.directionForStandardView(QStringLiteral("Right")), QVector3D(1, 0, 0));
    QCOMPARE(controller.directionForStandardView(QStringLiteral("Left")), QVector3D(-1, 0, 0));

    // Setting the same axis again must not emit a spurious change.
    QVERIFY(controller.setUpAxis(QStringLiteral("Y")));
    QCOMPARE(spy.count(), 1);

    // Every named view must be a unit direction, or the camera alignment would
    // scale as well as rotate.
    for (const auto* name : {"Top", "Bottom", "Front", "Back", "Left", "Right"}) {
        const auto direction = controller.directionForStandardView(QString::fromLatin1(name));
        QVERIFY(qFuzzyCompare(direction.length(), 1.0F));
    }
}

void ApplicationControllerTest::rejectsUnknownUpAxisAndViewName()
{
    loupe::app::ApplicationController controller;

    QVERIFY(!controller.setUpAxis(QStringLiteral("X")));
    QVERIFY(!controller.setUpAxis(QString()));
    QCOMPARE(controller.upAxis(), QStringLiteral("Z"));
    // An unknown name yields a zero vector so a caller can reject it rather than
    // silently aiming the camera somewhere arbitrary.
    QCOMPARE(controller.directionForStandardView(QStringLiteral("Isometric")), QVector3D());
}

QTEST_MAIN(ApplicationControllerTest)

#include "test_application_controller.moc"
