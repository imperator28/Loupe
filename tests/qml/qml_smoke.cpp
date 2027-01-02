#include "app/ApplicationController.h"
#include "app/DocumentTabs.h"
#include "app/drawing/DrawingWorkspaceController.h"
#include "app/export/ExportWorkspaceController.h"
#include "app/models/AssemblyTreeModel.h"
#include "app/models/VisibilityModel.h"
#include "app/models/ThemePreference.h"
#include "app/platform/FileAssociation.h"
#include "app/platform/UpdateController.h"
#include "app/platform/WindowManager.h"
#include "app/platform/WindowChrome.h"
#include "app/render/CadEdgeGeometry.h"
#include "app/render/HandleRingGeometry.h"
#include "app/sheet/SheetView.h"
#include "app/render/ExplodeLineGeometry.h"
#include "app/render/MeshGeometry.h"
#include "app/tools/CaptureController.h"
#include "app/tools/MeasurementController.h"
#include "app/tools/SectionController.h"
#include "core/domain/AssemblyTypes.h"
#include "protocol/GeometryPayload.h"

#include <functional>
#include <QColor>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QGuiApplication>
#include <QMimeData>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJSValue>
#include <QQuaternion>
#include <QVector4D>
#include <QJsonObject>
#include <QQmlPropertyMap>
#include <QQuickItem>
#include <QQuickWindow>
#include <QPointingDevice>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>
#include <QWheelEvent>
#include <QStandardPaths>
#include <qqml.h>

#include <algorithm>
#include <tuple>
#include <cmath>
#include <limits>
#include <numbers>

namespace {

QQuickItem* findItemByObjectName(QQuickItem* root, const QString& objectName)
{
    if (root->objectName() == objectName) return root;
    for (auto* child : root->childItems()) {
        if (auto* match = findItemByObjectName(child, objectName)) return match;
    }
    return nullptr;
}

QRect opaqueBounds(const QImage& source)
{
    const auto image = source.convertToFormat(QImage::Format_ARGB32);
    int left = image.width();
    int top = image.height();
    int right = -1;
    int bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(row[x]) <= 16) continue;
            left = std::min(left, x);
            top = std::min(top, y);
            right = std::max(right, x);
            bottom = std::max(bottom, y);
        }
    }
    return right >= left && bottom >= top ? QRect{QPoint{left, top}, QPoint{right, bottom}} : QRect{};
}

} // namespace

class QmlSmokeTest final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    // Before mainLoads: that test's synthetic drop, sent to a window it then destroys,
    // leaves pointer state that stops a later window's DragHandler activating. The same
    // drop into this test's own window does not (checked below).
    void tabsDragToReorderAndOffTheStripIntoANewWindow();
    void mainLoads();
    void sidePanelsDragWithinTheirLimitsAndRemember();
    void windowsAndTabsComeBackAfterARestart();
    void the3dViewFillsItsPanelToTheRoundedEdge();
    void exportPickerCheckboxUpdatesDraft();
    void inspectionTaskPanelsLoad();
    void nothingInAPanelIsCutOffAtItsEdge_data();
    void nothingInAPanelIsCutOffAtItsEdge();
    void dialogsShowAllOfTheirContent();
    void captureProgressStaysInCapturePanel();
    void measurementFaceHighlightLoadsTopology();
    void sectionViewActivatesWithRenderedMesh();
    void viewportCaptureUsesRequestedRenderResolution();
    void aCaptureHoldsTheMeasurementOnlyWhenAskedAndWhereItIs();
    void aRoundFaceOffersItsAxisAndACornerStillWins();
    void aMovedPartIsDrawnWithItsExplodeLine();
    void aFingerGetsBiggerTargetsAndALongPressOpensTheMenu();
    void viewportDrawsAFacingFaceInItsPickedColour();
    void viewportRightClickKeepsTheSelectionAndViewsNormalToAFace();
    void explodedViewHandlesMoveAndTurnTheSelection();
    void explodePanelTypesPositionsAndExplodesTheSelectedSubAssembly();
    void floatingToolWindowDragsMinimisesAndStaysInside();
    void updateIndicatorShowsTheDownloadAsARing();
    void whatsNewListsTheReleaseAndIsMarkedSeenWhenClosed();
    void everyWorkspaceSidePanelGoesDownToTheSameMinimum();
    void drawingWorkspaceQueuesOnePartAtSeveralViews();
    void inspectTreeRevealCallsIntoTheModelWithoutAQmlError();
    void inspectTreeTakesModifierClicksAndShiftRanges();
    void inspectTreeStaysWithinItsRowsWhenTheyShrink();
    void inspectTreeRenamesAndDragsRows();
    void theDatumIsPickedOnAFaceAndTyped();
    void theCoordinateSystemIsPickedOnTheModel();
    void drawingPreviewBuildsDrawablePathsFromProjectedGeometry();
    void drawingPreviewOrientationAndScaleSurviveTheScreenTransform();
    void drawingPreviewZoomKeepsThePointUnderTheCursorFixed();
    void drawingQueueThumbnailFlattensTheCapturedPreview();
    void aDrawingIsShownFlatAndMeasuredWhereItIsClicked();
    void aDrawingIsEditedFromItsToolbar();
    void whatIsAddedToADrawingHasItsLookInAStripOfItsOwn();
    void aDrawingsLayersAreEditedInTheirList();
    void aDrawingsTabHasNothingOfTheThreeDimensionalTools();
};

void QmlSmokeTest::initTestCase()
{
    qmlRegisterUncreatableMetaObject(loupe::app::staticMetaObject, "Loupe.App", 1, 0, "AppState", "Application state only");
    qmlRegisterType<loupe::app::ApplicationController>("Loupe.App", 1, 0, "ApplicationController");
    qmlRegisterType<loupe::app::DocumentTabs>("Loupe.App", 1, 0, "DocumentTabs");
    qmlRegisterType<loupe::app::platform::FileAssociation>("Loupe.App", 1, 0, "FileAssociation");
    // One per engine: an instance registered for all of them works only in the first.
    qmlRegisterSingletonType<loupe::app::platform::WindowManager>("Loupe.App", 1, 0, "Windows",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new loupe::app::platform::WindowManager; });
    qmlRegisterType<loupe::app::models::ThemePreference>("Loupe.App", 1, 0, "ThemePreference");
    qmlRegisterType<loupe::app::platform::WindowChrome>("Loupe.App", 1, 0, "WindowChrome");
    qmlRegisterType<loupe::app::render::MeshGeometry>("Loupe.App", 1, 0, "MeshGeometry");
    qmlRegisterType<loupe::app::render::CadEdgeGeometry>("Loupe.App", 1, 0, "CadEdgeGeometry");
    qmlRegisterType<loupe::app::render::HandleRingGeometry>("Loupe.App", 1, 0, "HandleRingGeometry");
    qmlRegisterType<loupe::app::sheet::SheetView>("Loupe.App", 1, 0, "SheetView");
    qmlRegisterType<loupe::app::render::ExplodeLineGeometry>("Loupe.App", 1, 0, "ExplodeLineGeometry");
    // One per engine (the app has one). Checks GitHub for a newer release at launch (#3).
    qmlRegisterSingletonType<loupe::app::platform::UpdateController>("Loupe.App", 1, 0, "Updates",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new loupe::app::platform::UpdateController; });
}

void QmlSmokeTest::mainLoads()
{
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_MAIN_QML_PATH)));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));

    const auto acceptsUrls = [&](const QVariantList& urls) {
        QVariant accepted;
        const auto invoked = QMetaObject::invokeMethod(object.get(), "canOpenDroppedUrls",
                                                       Q_RETURN_ARG(QVariant, accepted),
                                                       Q_ARG(QVariant, QVariant::fromValue(urls)));
        return qMakePair(invoked, accepted.toBool());
    };
    const auto upperStep = acceptsUrls({QUrl(QStringLiteral("file:///tmp/model.STEP"))});
    const auto shortStep = acceptsUrls({QUrl(QStringLiteral("file:///tmp/model.stp"))});
    const auto drawing = acceptsUrls({QUrl(QStringLiteral("file:///tmp/plate.DXF"))});
    QVERIFY(drawing.first && drawing.second);
    const auto unsupported = acceptsUrls({QUrl(QStringLiteral("file:///tmp/model.obj"))});
    const auto multiple = acceptsUrls({QUrl(QStringLiteral("file:///tmp/a.step")),
                                       QUrl(QStringLiteral("file:///tmp/b.step"))});
    QVERIFY(upperStep.first && upperStep.second);
    QVERIFY(shortStep.first && shortStep.second);
    QVERIFY(unsupported.first && !unsupported.second);
    QVERIFY(multiple.first && !multiple.second);

    auto* window = qobject_cast<QQuickWindow*>(object.get());
    QVERIFY(window != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(window->isExposed(), 3000);
    QVERIFY(object->findChild<QObject*>(QStringLiteral("interactionGuidePopup")) != nullptr);
    auto* dropOverlay = findItemByObjectName(window->contentItem(), QStringLiteral("stepFileDropOverlay"));
    QVERIFY(dropOverlay != nullptr);
    // The point is that the overlay traces the window frame, and the two platforms round
    // their frames differently, so a literal here would only be right on one of them.
    // Assert the platform's own expected value, and that the surface really carries it.
    const qreal expectedWindowRadius =
#if defined(Q_OS_WIN)
        8.0;
#else
        18.0;
#endif
    QCOMPARE(dropOverlay->property("cornerRadius").toReal(), expectedWindowRadius);
    auto* dropOverlaySurface = findItemByObjectName(window->contentItem(),
                                                     QStringLiteral("stepFileDropOverlaySurface"));
    QVERIFY(dropOverlaySurface != nullptr);
    QVERIFY(dropOverlaySurface->y() < 0);
    QCOMPARE(dropOverlaySurface->property("radius").toReal(), expectedWindowRadius);
    auto* controller = qobject_cast<loupe::app::ApplicationController*>(
        object->property("controller").value<QObject*>());
    QVERIFY(controller != nullptr);

    QMimeData mimeData;
    mimeData.setUrls({QUrl(QStringLiteral("file:///tmp/missing-dropped-model.step"))});
    QDragEnterEvent enterEvent(QPoint{window->width() / 2, window->height() / 2},
                               Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &enterEvent);
    QVERIFY(enterEvent.isAccepted());
    QDropEvent dropEvent(QPointF{window->width() / 2.0, window->height() / 2.0},
                         Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &dropEvent);
    QVERIFY(dropEvent.isAccepted());
    QTRY_COMPARE(controller->documentState(), loupe::app::DocumentState::Invalid);
    QVERIFY(controller->errorMessage().contains(QStringLiteral("does not exist"), Qt::CaseInsensitive));
}

void QmlSmokeTest::sidePanelsDragWithinTheirLimitsAndRemember()
{
    // Three zones as every workspace lays them out: a picker on the left, a centre with a
    // minimum, settings on the right. Both sides drag, within limits, and remember.
    loupe::app::models::ThemePreference preferences;
    preferences.clearPanelWidth(QStringLiteral("smokePicker"));
    preferences.clearPanelWidth(QStringLiteral("smokeSettings"));
    const auto cleanup = qScopeGuard([&] {
        preferences.clearPanelWidth(QStringLiteral("smokePicker"));
        preferences.clearPanelWidth(QStringLiteral("smokeSettings"));
    });

    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY2(theme != nullptr, qPrintable(themeComponent.errorString()));

    QQmlComponent component(&engine);
    component.setData(QByteArrayLiteral(R"(
import QtQuick
import QtQuick.Layouts
import "inspect" as Inspect
Item {
    id: root
    property QtObject theme
    property QtObject preferences
    readonly property real sidePanelRoom: width - 4 * 12 - 420
    RowLayout {
        id: row
        anchors.fill: parent
        anchors.margins: 12
        spacing: 12
        Rectangle { id: left; objectName: "left"; Layout.fillHeight: true; Layout.preferredWidth: leftSplitter.effectiveWidth }
        Rectangle { objectName: "centre"; Layout.fillHeight: true; Layout.fillWidth: true; Layout.minimumWidth: 420 }
        Rectangle { id: right; objectName: "right"; Layout.fillHeight: true; Layout.preferredWidth: rightSplitter.effectiveWidth }
    }
    Inspect.PanelSplitter {
        id: leftSplitter; objectName: "leftSplitter"; theme: root.theme; preferences: root.preferences
        key: "smokePicker"; panel: left; gap: row.spacing
        defaultWidth: 290; minimumWidth: 220
        maximumWidth: Math.min(560, root.sidePanelRoom - rightSplitter.staticWidth)
    }
    Inspect.PanelSplitter {
        id: rightSplitter; objectName: "rightSplitter"; theme: root.theme; preferences: root.preferences
        key: "smokeSettings"; panel: right; panelOnLeft: false; gap: row.spacing
        defaultWidth: 360; minimumWidth: 300
        maximumWidth: Math.min(640, root.sidePanelRoom - leftSplitter.effectiveWidth)
    }
}
)"), QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/splitter-harness.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("preferences"), QVariant::fromValue(static_cast<QObject*>(&preferences))},
    }));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* harness = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(1400, 600);
    harness->setParentItem(window.contentItem());
    harness->setSize(QSizeF(1400, 600));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    auto* left = findItemByObjectName(harness, QStringLiteral("left"));
    auto* right = findItemByObjectName(harness, QStringLiteral("right"));
    auto* centre = findItemByObjectName(harness, QStringLiteral("centre"));
    auto* leftSplitter = findItemByObjectName(harness, QStringLiteral("leftSplitter"));
    auto* rightSplitter = findItemByObjectName(harness, QStringLiteral("rightSplitter"));
    QVERIFY(left && right && centre && leftSplitter && rightSplitter);
    QTRY_COMPARE(left->width(), 290.0);
    QCOMPARE(right->width(), 360.0);

    const auto drag = [&](QQuickItem* splitter, const qreal dx) {
        const auto start = splitter->mapToScene(QPointF(splitter->width() / 2.0, splitter->height() / 2.0)).toPoint();
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, start);
        for (int step = 1; step <= 5; ++step)
            QTest::mouseMove(&window, start + QPoint(qRound(dx * step / 5.0), 0));
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, start + QPoint(qRound(dx), 0));
    };
    // The divider sits in the gap, not over either panel.
    QVERIFY(leftSplitter->x() >= left->x() + left->width() + 12 - leftSplitter->width());
    QVERIFY(leftSplitter->x() + leftSplitter->width() <= centre->x() + 12);

    drag(leftSplitter, 100);
    QTRY_COMPARE(left->width(), 390.0);
    QCOMPARE(preferences.panelWidths().value(QStringLiteral("smokePicker")).toInt(), 390);
    // A right-hand panel widens leftward.
    drag(rightSplitter, -80);
    QTRY_COMPARE(right->width(), 440.0);
    QCOMPARE(preferences.panelWidths().value(QStringLiteral("smokeSettings")).toInt(), 440);

    // Held to its limit, and the centre keeps its minimum.
    drag(leftSplitter, 2000);
    QTRY_COMPARE(left->width(), 1400.0 - 4 * 12 - 420 - 440);
    QCOMPARE(centre->width(), 420.0);
    drag(leftSplitter, -2000);
    QTRY_COMPARE(left->width(), 220.0);

    // A narrower window narrows the panels rather than the centre; the widths come back.
    drag(leftSplitter, 150);
    QTRY_COMPARE(left->width(), 370.0);
    harness->setWidth(1100);
    QTRY_COMPARE(left->width(), 220.0);
    QTRY_COMPARE(right->width(), 1100.0 - 4 * 12 - 420 - 220);
    QCOMPARE(centre->width(), 420.0);
    QCOMPARE(preferences.panelWidths().value(QStringLiteral("smokePicker")).toInt(), 370);
    harness->setWidth(1400);
    QTRY_COMPARE(left->width(), 370.0);
    QTRY_COMPARE(right->width(), 440.0);

    // A double click puts a panel back at its default and forgets the width.
    const auto leftCentre = leftSplitter->mapToScene(QPointF(leftSplitter->width() / 2.0, leftSplitter->height() / 2.0)).toPoint();
    QTest::mouseDClick(&window, Qt::LeftButton, Qt::NoModifier, leftCentre);
    QTRY_COMPARE(left->width(), 290.0);
    QVERIFY(!preferences.panelWidths().contains(QStringLiteral("smokePicker")));

    // Remembered: a new preferences object reads the stored width back.
    loupe::app::models::ThemePreference reloaded;
    QCOMPARE(reloaded.panelWidths().value(QStringLiteral("smokeSettings")).toInt(), 440);
}

void QmlSmokeTest::tabsDragToReorderAndOffTheStripIntoANewWindow()
{
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_MAIN_QML_PATH)));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    QTRY_VERIFY_WITH_TIMEOUT(window->isExposed(), 3000);
    auto* tabs = qobject_cast<loupe::app::DocumentTabs*>(object->property("documents").value<QObject*>());
    QVERIFY(tabs != nullptr);
    auto* first = tabs->active();
    auto* second = tabs->add();
    auto* third = tabs->add();

    const auto tabItems = [&] {
        QList<QQuickItem*> items;
        std::function<void(QQuickItem*)> walk = [&](QQuickItem* item) {
            if (item->objectName() == QStringLiteral("documentTab") && item->isVisible()) items.append(item);
            for (auto* child : item->childItems()) walk(child);
        };
        walk(window->contentItem());
        std::sort(items.begin(), items.end(), [](QQuickItem* a, QQuickItem* b) { return a->mapToScene({}).x() < b->mapToScene({}).x(); });
        return items;
    };
    QTRY_COMPARE_WITH_TIMEOUT(tabItems().size(), 3, 3000);
    const auto centreOf = [](QQuickItem* item) {
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
    };
    // Where every tab sits, and the window's size: a drag aimed at a tab must start once
    // these stop changing. A fixed wait is not enough on a fresh machine, where the first
    // text layout (cold font caches) and the window settling can run on past it.
    const auto tabLayout = [&] {
        QStringList parts{QStringLiteral("%1x%2").arg(window->width()).arg(window->height())};
        for (auto* item : tabItems()) {
            const auto rect = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
            parts << QStringLiteral("%1,%2 %3x%4").arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height());
        }
        return parts.join(QStringLiteral("; "));
    };
    const auto tabsLaidOut = [&] {
        // A strip not yet laid out has every tab at 0 x 0, which is also perfectly still: a
        // fresh macOS runner sat like that past the first checks, and the drag missed.
        const auto items = tabItems();
        return !items.isEmpty() && std::all_of(items.cbegin(), items.cend(), [](QQuickItem* item) {
            return item->width() > 0 && item->height() > 0;
        });
    };
    const auto waitForSettledTabs = [&] {
        QString previous;
        QDeadlineTimer deadline(8000);
        while (!deadline.hasExpired()) {
            QTest::qWait(100);
            if (!tabsLaidOut()) {
                previous.clear();
                continue;
            }
            const auto current = tabLayout();
            if (current == previous) return true;
            previous = current;
        }
        return false;
    };
    const auto tabOrder = [&] {
        QStringList order;
        for (int i = 0; i < tabs->count(); ++i) {
            const auto* document = tabs->documentAt(i);
            order << (document == first ? QStringLiteral("first") : document == second ? QStringLiteral("second")
                                                                 : document == third ? QStringLiteral("third")
                                                                                     : QStringLiteral("other"));
        }
        return order.join(QStringLiteral(", "));
    };
    const auto drag = [&](const QPoint from, const QPoint to) {
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        for (int step = 1; step <= 12; ++step) {
            QTest::mouseMove(window, from + (to - from) * step / 12, 16);
        }
        QTest::mouseRelease(window, Qt::LeftButton, {}, to);
        QTest::qWait(100);
    };

    // Dropping a file must not stop tabs dragging afterwards.
    {
        QMimeData mimeData;
        mimeData.setUrls({QUrl(QStringLiteral("file:///tmp/missing-dropped-model.step"))});
        QDragEnterEvent enterEvent(QPoint{window->width() / 2, window->height() / 2}, Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &enterEvent);
        QDropEvent dropEvent(QPointF{window->width() / 2.0, window->height() / 2.0}, Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &dropEvent);
    }
    // Drag the first tab past the second: they swap.
    QVERIFY2(waitForSettledTabs(), qPrintable(QStringLiteral("tabs never settled: ") + tabLayout()));
    auto items = tabItems();
    const auto layoutBeforeReorder = tabLayout();
    drag(centreOf(items.at(0)), centreOf(items.at(1)) + QPoint(items.at(1)->width() / 2 - 2, 0));
    QVERIFY2(tabs->documentAt(1) == first && tabs->documentAt(0) == second,
             qPrintable(QStringLiteral("order after the drag: %1; tabs before it: %2; tabs now: %3")
                            .arg(tabOrder(), layoutBeforeReorder, tabLayout())));

    // Drag a tab well below the strip and let go: it leaves for a window of its own.
    const auto windowsBefore = QGuiApplication::topLevelWindows().size();
    items = tabItems();
    drag(centreOf(items.at(2)), centreOf(items.at(2)) + QPoint(0, 260));
    QTRY_COMPARE_WITH_TIMEOUT(tabs->count(), 2, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(QGuiApplication::topLevelWindows().size() > windowsBefore, 3000);
    QQuickWindow* opened = nullptr;
    for (auto* candidate : QGuiApplication::topLevelWindows())
        if (candidate != window && candidate->property("documents").isValid()) opened = qobject_cast<QQuickWindow*>(candidate);
    QVERIFY(opened != nullptr);
    auto* openedTabs = qobject_cast<loupe::app::DocumentTabs*>(opened->property("documents").value<QObject*>());
    QCOMPARE(openedTabs->count(), 1);
    QCOMPARE(openedTabs->active(), third);

    // Side by side, then drag a tab from the first window onto the second one's toolbar
    // and tab area: it moves there.
    window->setPosition(0, 0);
    window->resize(700, 500);
    opened->setPosition(760, 0);
    opened->resize(700, 500);
    QVERIFY2(waitForSettledTabs(), qPrintable(QStringLiteral("tabs never settled: ") + tabLayout()));
    const auto onOpened = opened->contentItem()->mapToGlobal(QPointF(300, 0)).toPoint() + QPoint(0, 40);
    items = tabItems();
    const auto moving = tabs->documentAt(0);
    const auto start = centreOf(items.at(0));
    // While the tab is over the other window, that window marks where it would land, and
    // stops once it is let go.
    auto* dropIndicator = findItemByObjectName(opened->contentItem(), QStringLiteral("tabDropIndicator"));
    QVERIFY(dropIndicator != nullptr);
    QVERIFY(!dropIndicator->isVisible());
    QTest::mousePress(window, Qt::LeftButton, {}, start);
    for (int step = 1; step <= 12; ++step)
        QTest::mouseMove(window, start + (onOpened - window->position() - start) * step / 12, 16);
    QTRY_VERIFY_WITH_TIMEOUT(dropIndicator->isVisible(), 3000);
    QTest::mouseRelease(window, Qt::LeftButton, {}, onOpened - window->position());
    QTest::qWait(100);
    QTRY_VERIFY_WITH_TIMEOUT(!dropIndicator->isVisible(), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(openedTabs->count(), 2, 3000);
    QCOMPARE(tabs->count(), 1);
    QVERIFY(openedTabs->documentAt(0) == moving || openedTabs->documentAt(1) == moving);

    // A window's last tab can go too, and its window closes behind it. A lone empty tab
    // shows no strip to drag from, so give it a file first (an empty one is enough to name
    // the tab; it is never read as geometry here).
    QTemporaryDir files;
    const auto named = QDir(files.path()).filePath(QStringLiteral("last.step"));
    { QFile file(named); QVERIFY(file.open(QIODevice::WriteOnly)); }
    tabs->documentAt(0)->openFile(QUrl::fromLocalFile(named));
    QTRY_COMPARE_WITH_TIMEOUT(tabItems().size(), 1, 3000);
    QVERIFY2(waitForSettledTabs(), qPrintable(QStringLiteral("tabs never settled: ") + tabLayout()));
    items = tabItems();
    const auto last = tabs->documentAt(0);
    drag(centreOf(items.at(0)), onOpened - window->position());
    QTRY_COMPARE_WITH_TIMEOUT(openedTabs->count(), 3, 3000);
    QVERIFY(openedTabs->documentAt(0) == last || openedTabs->documentAt(1) == last || openedTabs->documentAt(2) == last);
    QTRY_VERIFY_WITH_TIMEOUT(!window->isVisible(), 3000);
    opened->close();
}

void QmlSmokeTest::windowsAndTabsComeBackAfterARestart()
{
    QTemporaryDir files;
    const auto session = QDir(files.path()).filePath(QStringLiteral("session"));
    const auto file = [&files](const QString& name) {
        return QVariantMap{{QStringLiteral("path"), QDir(files.path()).filePath(name)}, {QStringLiteral("upAxis"), QStringLiteral("Y")},
                           {QStringLiteral("workspace"), 1}};
    };
    const auto tabsOf = [](QObject* window) { return qobject_cast<loupe::app::DocumentTabs*>(window->property("documents").value<QObject*>()); };
    const auto names = [&](QObject* window) {
        QStringList result;
        for (int index = 0; index < tabsOf(window)->count(); ++index) result << tabsOf(window)->documentAt(index)->documentName();
        return result.join(QStringLiteral(", "));
    };
    QQmlEngine engine;
    auto* windows = engine.singletonInstance<loupe::app::platform::WindowManager*>("Loupe.App", "Windows");
    QVERIFY(windows != nullptr);
    windows->setSessionPath(session);
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_MAIN_QML_PATH)));
    {
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object != nullptr, qPrintable(component.errorString()));
        // Nothing open: nothing kept, and nothing to come back to.
        QVERIFY(!windows->saveSession());
        QVERIFY(!QFile::exists(session));
        windows->restoreSession(object.get());
        QCOMPARE(tabsOf(object.get())->count(), 1);

        auto* tabs = tabsOf(object.get());
        tabs->documentAt(0)->setSession(file(QStringLiteral("a.step")));
        tabs->add()->setSession(file(QStringLiteral("b.step")));
        tabs->add()->setSession(file(QStringLiteral("c.step")));
        tabs->add(); // empty: left out
        tabs->setActiveIndex(1);
        auto* second = qobject_cast<QQuickWindow*>(windows->openWindowWith(new loupe::app::ApplicationController, object.get(), 300, 200));
        QVERIFY(second != nullptr);
        second->resize(1000, 640);
        tabsOf(second)->documentAt(0)->setSession(file(QStringLiteral("d.step")));
        QTRY_COMPARE_WITH_TIMEOUT(second->size(), QSize(1000, 640), 3000);
        QVERIFY(windows->saveSession());
        second->close();
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    std::unique_ptr<QObject> object(component.create());
    windows->restoreSession(object.get());
    // Read once: a file that stops Loupe from starting would do it only once.
    QVERIFY(!QFile::exists(session));
    QObject* second = nullptr;
    for (auto* window : QGuiApplication::topLevelWindows())
        if (window != object.get() && window->isVisible() && window->property("documents").isValid()) second = window;
    QVERIFY(second != nullptr);
    // Whichever of the two was behind comes first.
    auto* three = tabsOf(object.get())->count() == 3 ? object.get() : second;
    auto* one = three == second ? object.get() : second;
    QCOMPARE(names(three), QStringLiteral("a.step, b.step, c.step"));
    QCOMPARE(tabsOf(three)->activeIndex(), 1);
    QCOMPARE(names(one), QStringLiteral("d.step"));
    QTRY_COMPARE_WITH_TIMEOUT(qobject_cast<QWindow*>(one)->size(), QSize(1000, 640), 3000);
    // These files are gone: every tab says so, and none holds up the next.
    for (int index = 0; index < 3; ++index) {
        const auto* document = tabsOf(three)->documentAt(index);
        QTRY_VERIFY_WITH_TIMEOUT(!document->sessionWaiting() && !document->errorMessage().isEmpty(), 3000);
        QCOMPARE(document->upAxis(), QStringLiteral("Y"));
    }
    qobject_cast<QQuickWindow*>(second)->close();
}

void QmlSmokeTest::the3dViewFillsItsPanelToTheRoundedEdge()
{
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import "inspect"
        Window {
            id: root
            width: 200; height: 160; visible: true
            color: theme.surface
            property QtObject theme: QtObject {
                property int radius3: 8
                property color surface: "#00ff00"
                property color viewport: "#ff0000"
                property color panelHairline: "#0000ff"
            }
            ElevatedPanel {
                x: 20; y: 20; width: 160; height: 120
                theme: root.theme
                wellSurface: true
                Rectangle { anchors.fill: parent; color: "#ff0000" }
                ViewportEdge { theme: root.theme }
            }
        })", QUrl::fromLocalFile(QFileInfo(QStringLiteral(LOUPE_MAIN_QML_PATH)).absolutePath() + QStringLiteral("/Probe.qml")));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto picture = window->grabWindow();
    const auto scale = picture.width() / 200.0;
    const auto at = [&](const double x, const double y) { return picture.pixelColor(static_cast<int>(x * scale), static_cast<int>(y * scale)); };
    // No band between view and edge: the hairline, then the view.
    for (const auto point : {QPointF(22.5, 80.5), QPointF(177.5, 80.5), QPointF(100.5, 22.5), QPointF(100.5, 137.5)})
        QCOMPARE(at(point.x(), point.y()), QColor(Qt::red));
    QCOMPARE(at(20.5, 80.5), QColor(Qt::blue));
    // Nothing of its square corners outside the curve, nor of the cover beyond the panel.
    for (const auto point : {QPointF(20.5, 20.5), QPointF(179.5, 20.5), QPointF(20.5, 139.5), QPointF(179.5, 139.5), QPointF(18.5, 80.5)})
        QCOMPARE(at(point.x(), point.y()), QColor(Qt::green));
}

void QmlSmokeTest::exportPickerCheckboxUpdatesDraft()
{
    loupe::app::exporting::ExportWorkspaceController draft;
    draft.replaceSnapshot(QStringLiteral(R"({"effectiveUnit":"mm","sourceToMillimeters":1,"nodes":[
        {"id":"root","name":"Assembly","kind":0,"parentId":""},
        {"id":"sub","name":"Carrier","kind":1,"parentId":"root"},
        {"id":"cover","name":"Cover","kind":2,"parentId":"sub"}
    ]})"));

    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    QVERIFY2(themeComponent.isReady(), qPrintable(themeComponent.errorString()));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY2(theme != nullptr, qPrintable(themeComponent.errorString()));

    QQmlComponent pickerComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_EXPORT_QML_DIR) + QStringLiteral("/ExportComponentPicker.qml")));
    QVERIFY2(pickerComponent.isReady(), qPrintable(pickerComponent.errorString()));
    const QVariantMap initialProperties{
        {QStringLiteral("draft"), QVariant::fromValue(static_cast<QObject*>(&draft))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("width"), 320},
        {QStringLiteral("height"), 480},
    };
    std::unique_ptr<QObject> pickerObject(pickerComponent.createWithInitialProperties(initialProperties));
    QVERIFY2(pickerObject != nullptr, qPrintable(pickerComponent.errorString()));
    auto* picker = qobject_cast<QQuickItem*>(pickerObject.get());
    QVERIFY(picker != nullptr);

    QQuickWindow window;
    window.resize(320, 480);
    picker->setParentItem(window.contentItem());
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    auto* disclosure = findItemByObjectName(window.contentItem(), QStringLiteral("exportComponentDisclosure-sub"));
    auto* coverRow = findItemByObjectName(window.contentItem(), QStringLiteral("exportComponentRow-cover"));
    QVERIFY(disclosure != nullptr);
    QVERIFY(coverRow != nullptr);
    const auto disclosureCenter = disclosure->mapToScene(QPointF(disclosure->width() / 2.0, disclosure->height() / 2.0));
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, disclosureCenter.toPoint());
    QTRY_VERIFY(!coverRow->property("visible").toBool());
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, disclosureCenter.toPoint());
    QTRY_VERIFY(coverRow->property("visible").toBool());

    auto* checkbox = findItemByObjectName(window.contentItem(), QStringLiteral("exportComponentCheckBox-cover"));
    QTRY_VERIFY_WITH_TIMEOUT(checkbox != nullptr, 3000);
    const auto checkboxCenter = checkbox->mapToScene(QPointF(checkbox->width() / 2.0, checkbox->height() / 2.0));
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, checkboxCenter.toPoint());
    QTRY_COMPARE(draft.checkedCount(), 1);
    QVERIFY(draft.isChecked(QStringLiteral("cover")));
}

void QmlSmokeTest::sectionViewActivatesWithRenderedMesh()
{
    auto theme = std::make_unique<QQmlPropertyMap>();
    theme->insert(QStringLiteral("dark"), true);
    theme->insert(QStringLiteral("surface"), QColor(QStringLiteral("#101418")));
    theme->insert(QStringLiteral("viewport"), QColor(QStringLiteral("#101418")));
    theme->insert(QStringLiteral("surfaceRaised"), QColor(QStringLiteral("#182027")));
    theme->insert(QStringLiteral("surfaceSubtle"), QColor(QStringLiteral("#202a33")));
    theme->insert(QStringLiteral("control"), QColor(QStringLiteral("#26323c")));
    theme->insert(QStringLiteral("border"), QColor(QStringLiteral("#34414b")));
    theme->insert(QStringLiteral("onSurface"), QColor(QStringLiteral("#e6edf3")));
    theme->insert(QStringLiteral("foreground"), QColor(QStringLiteral("#e6edf3")));
    theme->insert(QStringLiteral("muted"), QColor(QStringLiteral("#aeb8c2")));
    theme->insert(QStringLiteral("accent"), QColor(QStringLiteral("#67d5c0")));
    theme->insert(QStringLiteral("selection"), QColor(QStringLiteral("#377f76")));
    theme->insert(QStringLiteral("selectedBody"), QColor(QStringLiteral("#ffd166")));
    theme->insert(QStringLiteral("selectedEdge"), QColor(QStringLiteral("#fff0a6")));
    theme->insert(QStringLiteral("edge"), QColor(QStringLiteral("#eef2ff")));

    loupe::app::ApplicationController controller;
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QVariantMap initialProperties{
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(static_cast<QObject*>(theme.get()))},
    };
    std::unique_ptr<QObject> object(component.createWithInitialProperties(initialProperties));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QVERIFY(viewport != nullptr);

    QQuickWindow window;
    window.resize(640, 480);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(640, 480));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    const QByteArray cube = QByteArrayLiteral(
        "{\"vertices\":[-1,-1,-1,1,-1,-1,1,1,-1,-1,1,-1,-1,-1,1,1,-1,1,1,1,1,-1,1,1],"
        "\"indices\":[0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7]}" );
    QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady",
                                      Q_ARG(QString, QStringLiteral("node")),
                                      Q_ARG(QString, QStringLiteral("segment")),
                                      Q_ARG(QString, QStringLiteral("#67d5c0")),
                                      Q_ARG(QByteArray, cube)));
    QTest::qWait(100);

    auto* section = qobject_cast<loupe::app::tools::SectionController*>(controller.sectionController());
    QVERIFY(section != nullptr);
    section->setEnabled(true);
    QTest::qWait(500);
    QVERIFY(section->enabled());

    // View normal to section looks at the cut: from the side the section takes away, which
    // is against the normal while the positive side is kept.
    const auto normal = section->effectiveNormal();
    QVERIFY(QMetaObject::invokeMethod(viewport, "alignToSection"));
    auto direction = viewport->property("viewDirection").value<QVector3D>();
    QVERIFY2((direction + normal).length() < 1e-3F,
             qPrintable(QStringLiteral("%1 %2 %3").arg(direction.x()).arg(direction.y()).arg(direction.z())));
    // Flipped while looking square at the cut: the other half is kept, and its cut is seen.
    QVERIFY(QMetaObject::invokeMethod(viewport, "flipSection"));
    QVERIFY(section->flipped());
    direction = viewport->property("viewDirection").value<QVector3D>();
    QVERIFY((direction - normal).length() < 1e-3F);

    // The handle is centred on the parts still shown (#56). A second cube, 20 along X and Y.
    const QByteArray farCube = QByteArrayLiteral(
        "{\"vertices\":[19,19,-1,21,19,-1,21,21,-1,19,21,-1,19,19,1,21,19,1,21,21,1,19,21,1],"
        "\"indices\":[0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7]}");
    QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady",
                                      Q_ARG(QString, QStringLiteral("far")),
                                      Q_ARG(QString, QStringLiteral("farSegment")),
                                      Q_ARG(QString, QStringLiteral("#67d5c0")),
                                      Q_ARG(QByteArray, farCube)));
    const auto anchor = [&] { return viewport->property("sectionAnchor").value<QVector3D>(); };
    const auto shown = [&] { return viewport->property("sectionCenter").value<QVector3D>(); };
    QTRY_VERIFY_WITH_TIMEOUT((shown() - QVector3D(10, 10, 0)).length() < 1e-3F, 3000);
    const auto axis = section->effectiveNormal();
    const auto cut = section->effectiveOffset();
    // Hiding a part slides the handle within the cut, and leaves the cut alone.
    auto* visibility = controller.findChild<loupe::app::models::VisibilityModel*>();
    QVERIFY(visibility != nullptr);
    visibility->setNodes({QStringLiteral("node"), QStringLiteral("far")});
    visibility->hide(QStringLiteral("node"));
    QTRY_VERIFY_WITH_TIMEOUT((shown() - QVector3D(20, 20, 0)).length() < 1e-3F, 3000);
    QCOMPARE(section->effectiveOffset(), cut);
    QVERIFY(std::abs(QVector3D::dotProduct(anchor(), axis) - static_cast<float>(cut)) < 1e-3F);
    // Turned on again, the cut goes through what is shown.
    section->setEnabled(false);
    section->setAxisName(QStringLiteral("X"));
    section->setEnabled(true);
    QTRY_VERIFY_WITH_TIMEOUT((anchor() - QVector3D(20, 20, 0)).length() < 1e-3F, 3000);
    controller.showAllNodes();
    QTRY_VERIFY_WITH_TIMEOUT((shown() - QVector3D(10, 10, 0)).length() < 1e-3F, 3000);
    QVERIFY(std::abs(anchor().x() - 20.0F) < 1e-3F);
}

void QmlSmokeTest::viewportDrawsAFacingFaceInItsPickedColour()
{
    // The inspector swatch shows the colour a part is given; a face pointed at the viewer
    // must render that colour. It did not: the head-on key light and fill put ~1.5x the
    // colour on such a face and a specular hot spot washed it toward white (#3070C0 drew
    // as #9BC0FF). A sphere's centre always faces the camera, whatever the view.
    auto theme = std::make_unique<QQmlPropertyMap>();
    for (const auto* key : {"surface", "surfaceRaised", "surfaceSubtle", "control", "border", "onSurface", "foreground",
                            "muted", "accent", "selection", "selectedBody", "selectedEdge", "edge", "neutralBody"})
        theme->insert(QString::fromLatin1(key), QColor(QStringLiteral("#808080")));
    theme->insert(QStringLiteral("viewport"), QColor(QStringLiteral("#000000")));
    theme->insert(QStringLiteral("dark"), false);

    loupe::app::ApplicationController controller;
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QVariantMap initialProperties{
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(static_cast<QObject*>(theme.get()))},
        {QStringLiteral("presentationOnly"), true},
    };
    std::unique_ptr<QObject> object(component.createWithInitialProperties(initialProperties));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QVERIFY(viewport != nullptr);
    QQuickWindow window;
    window.resize(400, 400);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(400, 400));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    loupe::protocol::MeshPayload sphere;
    sphere.requestId = 1;
    sphere.nodeId = sphere.definitionId = QStringLiteral("sphere");
    sphere.segmentKey = QStringLiteral("sphere:0");
    constexpr int rings = 48;
    constexpr int sectors = 96;
    for (int ring = 0; ring <= rings; ++ring) {
        for (int sector = 0; sector <= sectors; ++sector) {
            const double theta = std::numbers::pi * ring / rings;
            const double phi = 2.0 * std::numbers::pi * sector / sectors;
            const auto x = static_cast<float>(std::sin(theta) * std::cos(phi));
            const auto y = static_cast<float>(std::cos(theta));
            const auto z = static_cast<float>(std::sin(theta) * std::sin(phi));
            sphere.vertices << x * 10.0F << y * 10.0F << z * 10.0F;
            sphere.normals << x << y << z;
        }
    }
    for (quint32 ring = 0; ring < rings; ++ring) {
        for (quint32 sector = 0; sector < sectors; ++sector) {
            const quint32 first = ring * (sectors + 1) + sector;
            const quint32 below = first + sectors + 1;
            sphere.indices << first << first + 1 << below << below << first + 1 << below + 1;
        }
    }
    const auto payload = loupe::protocol::encodeGeometry(sphere);

    for (const auto& picked : {QStringLiteral("#3070C0"), QStringLiteral("#9AA2B2"), QStringLiteral("#E0C040"),
                               QStringLiteral("#202020")}) {
        QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady", Q_ARG(QString, sphere.nodeId),
                                          Q_ARG(QString, sphere.segmentKey), Q_ARG(QString, picked),
                                          Q_ARG(QByteArray, payload)));
        // Polled rather than read after a fixed wait: a slow runner may not have drawn the new
        // colour yet, and a fixed wait made this fail intermittently on Windows CI.
        const QColor expected(picked);
        QColor rendered;
        const auto difference = [&] {
            const auto image = window.grabWindow();
            rendered = image.pixelColor(image.width() / 2, image.height() / 2);
            return std::max({std::abs(rendered.red() - expected.red()), std::abs(rendered.green() - expected.green()),
                             std::abs(rendered.blue() - expected.blue())});
        };
        QTRY_VERIFY_WITH_TIMEOUT(difference() <= 8, 5000);
        QVERIFY2(difference() <= 8, qPrintable(QStringLiteral("%1 rendered as %2").arg(picked, rendered.name())));
    }
}

void QmlSmokeTest::viewportRightClickKeepsTheSelectionAndViewsNormalToAFace()
{
    auto theme = std::make_unique<QQmlPropertyMap>();
    for (const auto* key : {"surface", "surfaceRaised", "surfaceSubtle", "control", "border", "onSurface", "foreground",
                            "muted", "accent", "selection", "selectedBody", "selectedEdge", "edge", "neutralBody"})
        theme->insert(QString::fromLatin1(key), QColor(QStringLiteral("#808080")));
    theme->insert(QStringLiteral("viewport"), QColor(QStringLiteral("#000000")));
    theme->insert(QStringLiteral("dark"), false);

    loupe::app::ApplicationController controller;
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(static_cast<QObject*>(theme.get()))}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(400, 400);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(400, 400));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    // A 20 mm square plate tilted 30 degrees about x, centred on the origin, as one face.
    const auto tilt = std::numbers::pi / 6.0;
    const auto c = static_cast<float>(std::cos(tilt));
    const auto sn = static_cast<float>(std::sin(tilt));
    loupe::protocol::MeshPayload plate;
    plate.requestId = 1;
    plate.nodeId = plate.definitionId = QStringLiteral("plate");
    plate.segmentKey = QStringLiteral("plate:0");
    for (const auto& [u, v] : {std::pair{-10.0F, -10.0F}, {10.0F, -10.0F}, {10.0F, 10.0F}, {-10.0F, 10.0F}}) {
        plate.vertices << u << v * c << v * sn;
        plate.normals << 0.0F << -sn << c;
    }
    plate.indices = {0, 1, 2, 0, 2, 3};
    plate.topology = {{5, loupe::protocol::TopologyKind::Face, 0, 6, 400.0F, 0.0F}};
    QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady", Q_ARG(QString, plate.nodeId), Q_ARG(QString, plate.segmentKey),
                                      Q_ARG(QString, QStringLiteral("#3070C0")), Q_ARG(QByteArray, loupe::protocol::encodeGeometry(plate))));
    QVERIFY(QMetaObject::invokeMethod(viewport, "fitCamera"));
    QTRY_VERIFY_WITH_TIMEOUT(viewport->property("hasSceneBounds").toBool(), 3000);

    const auto contextPickAt = [&](const double x, const double y) {
        QVariant hit;
        QMetaObject::invokeMethod(viewport, "contextPickAt", Q_RETURN_ARG(QVariant, hit), Q_ARG(QVariant, x), Q_ARG(QVariant, y));
        return hit.toBool();
    };
    // Right-clicking a part that is in a multi-selection keeps the whole selection.
    controller.selectNode(QStringLiteral("plate"), false);
    controller.selectNode(QStringLiteral("other"), true);
    QTRY_VERIFY_WITH_TIMEOUT(contextPickAt(200, 200), 3000);
    QCOMPARE(controller.selectedNodeIds(), (QStringList{QStringLiteral("plate"), QStringLiteral("other")}));
    // Empty space leaves it alone too.
    QVERIFY(!contextPickAt(2, 2));
    QCOMPARE(controller.selectedNodeIds().size(), 2);
    // A part outside the selection replaces it, as before.
    controller.selectNode(QStringLiteral("other"), false);
    QVERIFY(contextPickAt(200, 200));
    QCOMPARE(controller.selectedNodeIds(), QStringList{QStringLiteral("plate")});

    // Normal to face: straight down the plate's normal, then its other side.
    const QVector3D normal(0.0F, -sn, c);
    QVariant done;
    QVERIFY(QMetaObject::invokeMethod(viewport, "viewNormalToFaceAt", Q_RETURN_ARG(QVariant, done), Q_ARG(QVariant, 200.0), Q_ARG(QVariant, 200.0)));
    QVERIFY(done.toBool());
    auto direction = viewport->property("viewDirection").value<QVector3D>();
    QVERIFY2((direction - normal).length() < 1.0e-4F, qPrintable(QStringLiteral("%1 %2 %3").arg(direction.x()).arg(direction.y()).arg(direction.z())));
    QVERIFY(QMetaObject::invokeMethod(viewport, "viewNormalToFaceAt", Q_RETURN_ARG(QVariant, done), Q_ARG(QVariant, 200.0), Q_ARG(QVariant, 200.0)));
    direction = viewport->property("viewDirection").value<QVector3D>();
    QVERIFY((direction + normal).length() < 1.0e-4F);

    // A saved camera view: going back to it after turning away glides the camera home, and
    // it stays marked as current until the camera moves again.
    QStandardPaths::setTestModeEnabled(true);
    controller.savedViews().setDocument(QStringLiteral("/tmp/loupe-smoke-views.step"));
    auto* navigation = viewport->findChild<QObject*>(QStringLiteral("viewportNavigation"));
    QVERIFY(navigation != nullptr);
    QVariant savedId;
    QVERIFY(QMetaObject::invokeMethod(viewport, "saveCameraView", Q_RETURN_ARG(QVariant, savedId), Q_ARG(QVariant, QStringLiteral("Head on"))));
    QVERIFY(!savedId.toString().isEmpty());
    QCOMPARE(viewport->property("activeCameraViewId").toString(), savedId.toString());
    const auto savedOrientation = navigation->property("orientation").value<QQuaternion>();
    QVERIFY(QMetaObject::invokeMethod(navigation, "orbit", Q_ARG(QVariant, 120.0), Q_ARG(QVariant, 40.0)));
    QVERIFY(viewport->property("activeCameraViewId").toString().isEmpty());
    QVERIFY(qAbs(QQuaternion::dotProduct(navigation->property("orientation").value<QQuaternion>(), savedOrientation)) < 0.999F);
    QVariant went;
    QVERIFY(QMetaObject::invokeMethod(viewport, "goToCameraView", Q_RETURN_ARG(QVariant, went), Q_ARG(QVariant, savedId)));
    QVERIFY(went.toBool());
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(QQuaternion::dotProduct(navigation->property("orientation").value<QQuaternion>(), savedOrientation)) > 0.99999F, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(viewport->property("activeCameraViewId").toString(), savedId.toString(), 3000);
    QCOMPARE(controller.savedViews().cameraViews().constFirst().toMap().value(QStringLiteral("summary")).toString(), QStringLiteral("Orthographic"));
    controller.savedViews().remove(savedId.toString());

    // The empty-space menu is exactly as tall as the entries it shows (the exploded-view
    // entry is hidden here), and as wide as the longest one, so nothing is cut short.
    auto* menu = viewport->findChild<QObject*>(QStringLiteral("viewportContextMenu"));
    QVERIFY(menu != nullptr);
    QVERIFY(QMetaObject::invokeMethod(menu, "popup", Q_ARG(QPointF, QPointF(20, 20))));
    QTRY_VERIFY_WITH_TIMEOUT(menu->property("opened").toBool(), 3000);
    const auto count = menu->property("count").toInt();
    double shownHeight = 0;
    int shown = 0;
    for (int i = 0; i < count; ++i) {
        QQuickItem* item = nullptr;
        QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, i)));
        QVERIFY(item != nullptr);
        if (!item->isVisible()) {
            QCOMPARE(item->height(), 0.0);
            continue;
        }
        ++shown;
        shownHeight += item->height();
        QVERIFY2(item->width() >= item->implicitWidth(), qPrintable(item->property("text").toString()));
    }
    QCOMPARE(shown, count - 1);
    QTRY_COMPARE_WITH_TIMEOUT(menu->property("height").toDouble(),
                              shownHeight + menu->property("topPadding").toDouble() + menu->property("bottomPadding").toDouble(), 3000);
    QVERIFY(QMetaObject::invokeMethod(menu, "close"));
}

void QmlSmokeTest::explodedViewHandlesMoveAndTurnTheSelection()
{
    auto theme = std::make_unique<QQmlPropertyMap>();
    for (const auto* key : {"surface", "surfaceRaised", "surfaceSubtle", "control", "border", "onSurface", "foreground",
                            "muted", "accent", "selection", "selectedBody", "selectedEdge", "edge", "neutralBody"})
        theme->insert(QString::fromLatin1(key), QColor(QStringLiteral("#808080")));
    theme->insert(QStringLiteral("axisX"), QColor(QStringLiteral("#D92D20")));
    theme->insert(QStringLiteral("axisY"), QColor(QStringLiteral("#079455")));
    theme->insert(QStringLiteral("axisZ"), QColor(QStringLiteral("#4F46E5")));
    theme->insert(QStringLiteral("handleActive"), QColor(QStringLiteral("#EAAA08")));
    theme->insert(QStringLiteral("viewport"), QColor(QStringLiteral("#000000")));
    theme->insert(QStringLiteral("dark"), false);
    theme->insert(QStringLiteral("durSpatial"), 0);

    loupe::app::ApplicationController controller;
    auto& explode = controller.explodeController();
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(static_cast<QObject*>(theme.get()))},
        {QStringLiteral("explodedLayoutEnabled"), true},
        {QStringLiteral("explodeToolActive"), true}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(600, 600);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(600, 600));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    // Two 20 mm plates in the XY plane, facing +Z: "a" at the origin, "b" 40 mm along X.
    const auto plate = [&](const QString& id, const float centreX) {
        loupe::protocol::MeshPayload mesh;
        mesh.requestId = 1;
        mesh.nodeId = mesh.definitionId = id;
        mesh.segmentKey = id + QStringLiteral(":0");
        for (const auto& [u, v] : {std::pair{-10.0F, -10.0F}, {10.0F, -10.0F}, {10.0F, 10.0F}, {-10.0F, 10.0F}}) {
            mesh.vertices << centreX + u << v << 0.0F;
            mesh.normals << 0.0F << 0.0F << 1.0F;
        }
        mesh.indices = {0, 1, 2, 0, 2, 3};
        mesh.topology = {{5, loupe::protocol::TopologyKind::Face, 0, 6, 400.0F, 0.0F}};
        explode.includePartBounds(id, {centreX - 10, -10, 0}, {centreX + 10, 10, 0});
        QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady", Q_ARG(QString, id), Q_ARG(QString, mesh.segmentKey),
                                          Q_ARG(QString, QStringLiteral("#3070C0")), Q_ARG(QByteArray, loupe::protocol::encodeGeometry(mesh))));
    };
    explode.setHierarchy({{QStringLiteral("a"), QString{}}, {QStringLiteral("b"), QString{}}});
    plate(QStringLiteral("a"), 0.0F);
    plate(QStringLiteral("b"), 40.0F);
    QTRY_VERIFY_WITH_TIMEOUT(viewport->property("hasSceneBounds").toBool(), 3000);
    QVERIFY(QMetaObject::invokeMethod(viewport, "setStandardView", Q_ARG(QVariant, QVariant::fromValue(QVector3D(0, 0, 1)))));
    QVERIFY(QMetaObject::invokeMethod(viewport, "fitCamera"));

    const auto partNode = [&](const QString& id) {
        return viewport->property("partNodeByNode").value<QJSValue>().property(id).toQObject();
    };
    QVERIFY(partNode(QStringLiteral("a")) != nullptr);

    // The handles show on the selection, and nowhere without one.
    QVERIFY(!viewport->property("handlesShown").toBool());
    controller.selectNode(QStringLiteral("a"), false);
    QTRY_VERIFY_WITH_TIMEOUT(viewport->property("handlesShown").toBool(), 3000);
    QTest::qWait(100);

    const auto layout = [&] {
        QVariant value;
        QMetaObject::invokeMethod(viewport, "handleLayout", Q_RETURN_ARG(QVariant, value));
        return value.toMap();
    };
    const auto point = [](const QVariant& value) {
        const auto map = value.toMap();
        return QPointF(map.value(QStringLiteral("x")).toDouble(), map.value(QStringLiteral("y")).toDouble());
    };
    auto handles = layout();
    QVERIFY(!handles.isEmpty());
    const auto centre = point(handles.value(QStringLiteral("centre")));
    const auto xTip = point(handles.value(QStringLiteral("tips")).toList().at(0));
    QVERIFY2((xTip - centre).manhattanLength() > 40, "the X arrow is drawn across the screen");

    // Drag the X arrow by its own length on screen: the plate moves along X, in whole steps.
    const auto grab = (centre + (xTip - centre) * 0.6).toPoint();
    const auto drop = (centre + (xTip - centre) * 1.6).toPoint();
    QTest::mousePress(&window, Qt::LeftButton, {}, grab);
    for (int step = 1; step <= 10; ++step) QTest::mouseMove(&window, grab + (drop - grab) * step / 10, 10);
    QVERIFY(explode.interacting());
    QTest::mouseRelease(&window, Qt::LeftButton, {}, drop);
    QVERIFY(!explode.interacting());
    const auto offset = explode.offsetOf(QStringLiteral("a"));
    QVERIFY2(offset.x() > 4.0F && std::abs(offset.y()) < 1e-3F && std::abs(offset.z()) < 1e-3F,
             qPrintable(QStringLiteral("%1 %2 %3").arg(offset.x()).arg(offset.y()).arg(offset.z())));
    QCOMPARE(std::fmod(offset.x(), 5.0F), 0.0F); // snapped to the 5 mm step
    QVERIFY(!explode.isMoved(QStringLiteral("b")));
    // Grabbing a handle is not a click: the selection stays as it was.
    QCOMPARE(controller.selectedNodeIds(), QStringList{QStringLiteral("a")});
    // The part's node is where the controller says.
    QTRY_VERIFY_WITH_TIMEOUT((partNode(QStringLiteral("a"))->property("position").value<QVector3D>()
                              - explode.displayedPosition(QStringLiteral("a"))).length() < 1e-3F, 3000);

    // Turn it on the Z ring, seen face-on: a quarter of the way round, from 45 degrees (clear
    // of the arrows, which take a press where they cross the ring) to 135.
    handles = layout();
    const auto zRing = handles.value(QStringLiteral("rings")).toList().at(2).toList();
    QCOMPARE(zRing.size(), 48);
    QTest::mousePress(&window, Qt::LeftButton, {}, point(zRing.at(6)).toPoint());
    QVERIFY(explode.interacting());
    for (int index = 7; index <= 18; ++index) QTest::mouseMove(&window, point(zRing.at(index)).toPoint(), 10);
    QTest::mouseRelease(&window, Qt::LeftButton, {}, point(zRing.at(18)).toPoint());
    const auto angles = explode.anglesOf(QStringLiteral("a"));
    QVERIFY2(std::abs(angles.z() - 90.0F) < 1e-2F,
             qPrintable(QStringLiteral("%1 %2 %3").arg(angles.x()).arg(angles.y()).arg(angles.z())));
    // Undo takes the turn back, one drag at a time.
    explode.undo();
    QVERIFY(std::abs(explode.anglesOf(QStringLiteral("a")).z()) < 1e-2F);
    QVERIFY(std::abs(explode.offsetOf(QStringLiteral("a")).x() - offset.x()) < 1e-3F);

    // The ball in the middle drags freely in the screen's plane, here X and Y (seen down Z),
    // each axis snapped on its own.
    handles = layout();
    const auto ball = point(handles.value(QStringLiteral("centre"))).toPoint();
    const auto beforeFree = explode.offsetOf(QStringLiteral("a"));
    QTest::mousePress(&window, Qt::LeftButton, {}, ball);
    QVERIFY(explode.interacting());
    for (int step = 1; step <= 8; ++step) QTest::mouseMove(&window, ball + QPoint(60, -40) * step / 8, 10);
    QTest::mouseRelease(&window, Qt::LeftButton, {}, ball + QPoint(60, -40));
    const auto freeMove = explode.offsetOf(QStringLiteral("a")) - beforeFree;
    QVERIFY2(freeMove.x() > 4.0F && freeMove.y() > 4.0F && std::abs(freeMove.z()) < 1e-3F,
             qPrintable(QStringLiteral("%1 %2 %3").arg(freeMove.x()).arg(freeMove.y()).arg(freeMove.z())));
    QCOMPARE(std::fmod(std::round(freeMove.x() * 1000.0F) / 1000.0F, 5.0F), 0.0F);
    QCOMPARE(std::fmod(std::round(freeMove.y() * 1000.0F) / 1000.0F, 5.0F), 0.0F);
    QCOMPARE(controller.selectedNodeIds(), QStringList{QStringLiteral("a")});
    explode.undo();

    // View normal to face follows the turned part: tipped a quarter about X, its face now
    // looks along -Y, and that is the way the view turns.
    explode.setAngles(QStringLiteral("a"), {90, 0, 0});
    QVERIFY(QMetaObject::invokeMethod(viewport, "setStandardView", Q_ARG(QVariant, QVariant::fromValue(QVector3D(0.4F, -0.8F, 0.45F).normalized()))));
    QTest::qWait(150);
    handles = layout();
    const auto plateCentre = point(handles.value(QStringLiteral("centre")));
    // Once only: asked again for the face it is already square to, it shows the back.
    QVariant done;
    QVERIFY(QMetaObject::invokeMethod(viewport, "viewNormalToFaceAt", Q_RETURN_ARG(QVariant, done),
                                      Q_ARG(QVariant, plateCentre.x()), Q_ARG(QVariant, plateCentre.y())));
    QVERIFY(done.toBool());
    const auto direction = viewport->property("viewDirection").value<QVector3D>();
    QVERIFY2((direction - QVector3D(0, -1, 0)).length() < 1e-3F,
             qPrintable(QStringLiteral("%1 %2 %3").arg(direction.x()).arg(direction.y()).arg(direction.z())));

    // A section of the moved part is cut against its own frame.
    QVariant plane;
    QVERIFY(QMetaObject::invokeMethod(viewport, "sectionPlaneFor", Q_RETURN_ARG(QVariant, plane), Q_ARG(QVariant, QStringLiteral("a")),
                                      Q_ARG(QVariant, QVariant::fromValue(QVector3D(1, 0, 0))), Q_ARG(QVariant, 2.0)));
    QCOMPARE(plane.value<QVector4D>(), explode.localPlane(QStringLiteral("a"), {1, 0, 0}, 2.0));

    // With a section on, moving parts holds their caps back until they stop, then re-cuts
    // them where the parts now are.
    auto* section = qobject_cast<loupe::app::tools::SectionController*>(controller.sectionController());
    section->setEnabled(true);
    QTRY_VERIFY_WITH_TIMEOUT(!viewport->property("sectionFinalizing").toBool(), 3000);
    explode.setOffset(QStringLiteral("a"), {0, 0, 12});
    QVERIFY(viewport->property("explodeSettling").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(!viewport->property("explodeSettling").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!viewport->property("sectionFinalizing").toBool(), 3000);
    section->setEnabled(false);

    // Several parts selected move together, by the same amount.
    explode.resetAll();
    QVERIFY(QMetaObject::invokeMethod(viewport, "setStandardView", Q_ARG(QVariant, QVariant::fromValue(QVector3D(0, 0, 1)))));
    QVERIFY(QMetaObject::invokeMethod(viewport, "fitCamera"));
    controller.selectNode(QStringLiteral("a"), false);
    controller.selectNode(QStringLiteral("b"), true);
    QCOMPARE(controller.selectedNodeIds().size(), 2);
    QTRY_VERIFY_WITH_TIMEOUT(viewport->property("handlesShown").toBool(), 3000);
    QTest::qWait(100);
    handles = layout();
    const auto pairCentre = point(handles.value(QStringLiteral("centre")));
    const auto pairTip = point(handles.value(QStringLiteral("tips")).toList().at(1)); // Y arrow
    const auto pairGrab = (pairCentre + (pairTip - pairCentre) * 0.6).toPoint();
    QTest::mousePress(&window, Qt::LeftButton, {}, pairGrab);
    for (int step = 1; step <= 8; ++step) QTest::mouseMove(&window, pairGrab + QPoint(0, -60) * step / 8, 10);
    QTest::mouseRelease(&window, Qt::LeftButton, {}, pairGrab + QPoint(0, -60));
    const auto pairA = explode.offsetOf(QStringLiteral("a"));
    QVERIFY2(pairA.y() > 4.0F, qPrintable(QString::number(pairA.y())));
    QVERIFY((explode.offsetOf(QStringLiteral("b")) - pairA).length() < 1e-3F);

    // A picked pivot: the handle goes to the point clicked on the part, and stays on it as
    // the part moves.
    controller.selectNode(QStringLiteral("b"), false);
    QVERIFY(QMetaObject::invokeMethod(viewport, "beginPivotPick"));
    QVERIFY(viewport->property("pickingPivot").toBool());
    QVERIFY(!viewport->property("handlesShown").toBool());
    QVariant bCentre;
    QMetaObject::invokeMethod(viewport, "screenPoint", Q_RETURN_ARG(QVariant, bCentre),
                              Q_ARG(QVariant, QVariant::fromValue(QVector3D(45.0F, 5.0F, 0.0F) + explode.offsetOf(QStringLiteral("b")))));
    const auto pivotClick = point(bCentre).toPoint();
    // A pick sees the scene as last drawn: let the moved parts be drawn where they now are.
    QTest::qWait(150);
    QTest::mouseClick(&window, Qt::LeftButton, {}, pivotClick);
    QTRY_VERIFY_WITH_TIMEOUT(!viewport->property("pickingPivot").toBool(), 3000);
    QVERIFY(!viewport->property("handlePivot").isNull());
    QCOMPARE(controller.selectedNodeIds(), QStringList{QStringLiteral("b")}); // the click selected nothing
    const auto pivotAt = viewport->property("handleCentre").value<QVector3D>();
    QVERIFY2((pivotAt - (QVector3D(45, 5, 0) + explode.offsetOf(QStringLiteral("b")))).length() < 0.5F,
             qPrintable(QStringLiteral("%1 %2 %3").arg(pivotAt.x()).arg(pivotAt.y()).arg(pivotAt.z())));
    explode.translateBy({QStringLiteral("b")}, {0, 0, 7});
    QTRY_VERIFY_WITH_TIMEOUT((viewport->property("handleCentre").value<QVector3D>() - (pivotAt + QVector3D(0, 0, 7))).length() < 1e-2F, 3000);
    // Typed in the panel, a turn is about the picked point too: it stays put, the plate goes round.
    {
        QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
        std::unique_ptr<QObject> panelTheme(themeComponent.create());
        QQmlComponent panelComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/ExplodePanel.qml")));
        std::unique_ptr<QObject> panel(panelComponent.createWithInitialProperties({
            {QStringLiteral("theme"), QVariant::fromValue(panelTheme.get())},
            {QStringLiteral("taskController"), QVariant::fromValue(controller.explodeControllerObject())},
            {QStringLiteral("documentController"), QVariant::fromValue(static_cast<QObject*>(&controller))},
            {QStringLiteral("viewport"), QVariant::fromValue(viewport)}}));
        QVERIFY2(panel != nullptr, qPrintable(panelComponent.errorString()));
        auto* panelItem = qobject_cast<QQuickItem*>(panel.get());
        const auto pivotNow = viewport->property("handleCentre").value<QVector3D>();
        const auto centreBefore = explode.movedCentre({QStringLiteral("b")});
        const auto anglesBefore = explode.anglesOf(QStringLiteral("b"));
        auto* turnZ = findItemByObjectName(panelItem, QStringLiteral("explodeTurnByField2"));
        QVERIFY(turnZ != nullptr);
        turnZ->setProperty("text", QStringLiteral("90"));
        auto* turnButton = findItemByObjectName(panelItem, QStringLiteral("explodeTurnByButton"));
        QVERIFY(turnButton != nullptr);
        QVERIFY(QMetaObject::invokeMethod(turnButton, "clicked"));
        const auto arm = centreBefore - pivotNow;
        QVERIFY(arm.length() > 1.0F);
        QVERIFY((explode.movedCentre({QStringLiteral("b")}) - (pivotNow + QVector3D(-arm.y(), arm.x(), arm.z()))).length() < 1e-2F);
        QTRY_VERIFY_WITH_TIMEOUT((viewport->property("handleCentre").value<QVector3D>() - pivotNow).length() < 1e-2F, 3000);
        auto* angleZ = findItemByObjectName(panelItem, QStringLiteral("explodeAngleField2"));
        angleZ->setProperty("text", QString::number(anglesBefore.z()));
        QVERIFY(QMetaObject::invokeMethod(angleZ, "editingFinished"));
        QVERIFY((explode.movedCentre({QStringLiteral("b")}) - centreBefore).length() < 1e-2F);
        QTRY_VERIFY_WITH_TIMEOUT((viewport->property("handleCentre").value<QVector3D>() - pivotNow).length() < 1e-2F, 3000);
    }
    // Lined up with the picked face: the plate faces +Z, so the handle's Z is the face normal.
    viewport->setProperty("handleAlignToFace", true);
    const auto frame = viewport->property("handleFrame").value<QQuaternion>();
    QVERIFY((frame.rotatedVector({0, 0, 1}) - QVector3D(0, 0, 1)).length() < 1e-3F);
    // The pivot is kept for that part: selecting another part uses its centre, and selecting
    // this one again brings the pivot back, until Use centre clears it.
    controller.selectNode(QStringLiteral("a"), false);
    QVERIFY(viewport->property("handlePivot").isNull());
    controller.selectNode(QStringLiteral("b"), false);
    QVERIFY(!viewport->property("handlePivot").isNull());
    QTRY_VERIFY_WITH_TIMEOUT((viewport->property("handleCentre").value<QVector3D>() - (pivotAt + QVector3D(0, 0, 7))).length() < 1e-2F, 3000);
    QVERIFY(QMetaObject::invokeMethod(viewport, "clearPivot"));
    QVERIFY(viewport->property("handlePivot").isNull());
    controller.selectNode(QStringLiteral("a"), false);
    controller.selectNode(QStringLiteral("b"), false);
    QVERIFY(viewport->property("handlePivot").isNull());

    // Assembled and Exploded: the view eases between the assembly and the layout, keeping it.
    QVERIFY(QMetaObject::invokeMethod(viewport, "showAssembled"));
    QTRY_VERIFY_WITH_TIMEOUT(explode.blend() < 1e-3, 3000);
    QVERIFY(explode.exploded());
    QTRY_VERIFY_WITH_TIMEOUT(partNode(QStringLiteral("b"))->property("position").value<QVector3D>().length() < 1e-3F, 3000);
    QVERIFY(QMetaObject::invokeMethod(viewport, "showExploded"));
    QTRY_VERIFY_WITH_TIMEOUT(explode.blend() > 0.999, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(viewport->property("handlesShown").toBool(), 3000);

    // On the assembly the handles stay: a move there starts a new layout from where the parts
    // are assembled, and the layout kept aside is saved first rather than lost.
    QVERIFY(QMetaObject::invokeMethod(viewport, "showAssembled"));
    QTRY_VERIFY_WITH_TIMEOUT(explode.blend() < 1e-3, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(viewport->property("handlesShown").toBool(), 3000);
    QVERIFY(controller.savedViews().explodeLayouts().isEmpty());
    explode.translateBy({QStringLiteral("b")}, {0, 0, 3});
    QCOMPARE(explode.blend(), 1.0);
    QVERIFY((explode.offsetOf(QStringLiteral("b")) - QVector3D(0, 0, 3)).length() < 1e-3F);
    QVERIFY(!explode.isMoved(QStringLiteral("a")));
    QCOMPARE(controller.savedViews().explodeLayouts().size(), 1);
    // The kept layout comes back from Saved layouts, easing out of the assembly.
    const auto keptId = controller.savedViews().explodeLayouts().constFirst().toMap().value(QStringLiteral("id")).toString();
    QVariant wentBack;
    QVERIFY(QMetaObject::invokeMethod(viewport, "goToExplodeLayout", Q_RETURN_ARG(QVariant, wentBack), Q_ARG(QVariant, keptId)));
    QVERIFY(wentBack.toBool());
    QTRY_VERIFY_WITH_TIMEOUT(explode.blend() > 0.999, 3000);
    QVERIFY(explode.isMoved(QStringLiteral("a")));
    QTRY_COMPARE_WITH_TIMEOUT(viewport->property("activeExplodeLayoutId").toString(), keptId, 3000);

    // Reset brings everything home.
    QVERIFY(QMetaObject::invokeMethod(viewport, "animateExplodeReset"));
    QTRY_VERIFY_WITH_TIMEOUT(!explode.exploded(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(partNode(QStringLiteral("a"))->property("position").value<QVector3D>().length() < 1e-3F, 3000);
}

void QmlSmokeTest::explodePanelTypesPositionsAndExplodesTheSelectedSubAssembly()
{
    loupe::app::ApplicationController controller;
    auto& explode = controller.explodeController();
    explode.setHierarchy({
        {QStringLiteral("root"), QString{}},
        {QStringLiteral("sub"), QStringLiteral("root")},
        {QStringLiteral("left"), QStringLiteral("sub")},
        {QStringLiteral("right"), QStringLiteral("sub")},
    });
    explode.includePartBounds(QStringLiteral("left"), {-11, -1, -1}, {-9, 1, 1});
    explode.includePartBounds(QStringLiteral("right"), {9, -1, -1}, {11, 1, 1});

    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    QVERIFY2(themeComponent.isReady(), qPrintable(themeComponent.errorString()));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/ExplodePanel.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> panel(component.createWithInitialProperties({
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("taskController"), QVariant::fromValue(controller.explodeControllerObject())},
        {QStringLiteral("documentController"), QVariant::fromValue(static_cast<QObject*>(&controller))}}));
    QVERIFY2(panel != nullptr, qPrintable(component.errorString()));
    auto* scopeLabel = panel->findChild<QObject*>(QStringLiteral("explodeScopeLabel"));
    QVERIFY(scopeLabel != nullptr);
    QVERIFY(scopeLabel->property("text").toString().startsWith(QStringLiteral("Whole model")));

    // A part selected: auto-explode takes apart the sub-assembly it is in.
    controller.selectNode(QStringLiteral("left"), false);
    QCOMPARE(panel->property("scopeId").toString(), QStringLiteral("sub"));
    QVERIFY(scopeLabel->property("text").toString().startsWith(QStringLiteral("Sub-assembly")));
    QSignalSpy autoExplode(panel.get(), SIGNAL(autoExplodeRequested(QString,double)));
    auto* stateSwitch = panel->findChild<QObject*>(QStringLiteral("explodeStateSwitch"));
    QVERIFY(stateSwitch != nullptr);
    QCOMPARE(stateSwitch->property("currentIndex").toInt(), 0);
    QVERIFY(QMetaObject::invokeMethod(stateSwitch, "activated", Q_ARG(int, 1)));
    QCOMPARE(autoExplode.count(), 1);
    QCOMPARE(autoExplode.at(0).at(0).toString(), QStringLiteral("sub"));
    QVERIFY(autoExplode.at(0).at(1).toDouble() >= 1.0);

    // Typing a position moves the part there, and the field shows where it is.
    // Repeater delegates are children in the item tree, not of the panel object.
    const std::function<QQuickItem*(QQuickItem*, const QString&)> findItem = [&](QQuickItem* item, const QString& name) -> QQuickItem* {
        if (item->objectName() == name) return item;
        for (auto* child : item->childItems()) {
            if (auto* found = findItem(child, name)) return found;
        }
        return nullptr;
    };
    auto* panelItem = qobject_cast<QQuickItem*>(panel.get());
    auto* offsetX = findItem(panelItem, QStringLiteral("explodeOffsetField0"));
    QVERIFY(offsetX != nullptr);
    offsetX->setProperty("text", QStringLiteral("15"));
    QVERIFY(QMetaObject::invokeMethod(offsetX, "editingFinished"));
    QVERIFY(std::abs(explode.offsetOf(QStringLiteral("left")).x() - 15.0F) < 1e-3F);
    auto* angleZ = findItem(panelItem, QStringLiteral("explodeAngleField2"));
    QVERIFY(angleZ != nullptr);
    angleZ->setProperty("text", QStringLiteral("45"));
    QVERIFY(QMetaObject::invokeMethod(angleZ, "editingFinished"));
    QVERIFY(std::abs(explode.anglesOf(QStringLiteral("left")).z() - 45.0F) < 1e-2F);
    QVERIFY(std::abs(explode.offsetOf(QStringLiteral("left")).x() - 15.0F) < 1e-3F);
    QCOMPARE(angleZ->property("text").toString(), QStringLiteral("45"));
    QVERIFY(panel->findChild<QObject*>(QStringLiteral("explodeResetAllButton"))->property("enabled").toBool());

    // "Move by" adds an exact distance to where the selection is; an empty field is 0.
    const auto before = explode.offsetOf(QStringLiteral("left"));
    findItem(panelItem, QStringLiteral("explodeMoveByField0"))->setProperty("text", QStringLiteral("2.5"));
    findItem(panelItem, QStringLiteral("explodeMoveByField2"))->setProperty("text", QStringLiteral("-10"));
    QVERIFY(QMetaObject::invokeMethod(findItem(panelItem, QStringLiteral("explodeMoveByButton")), "clicked"));
    const auto moved = explode.offsetOf(QStringLiteral("left")) - before;
    QVERIFY2((moved - QVector3D(2.5F, 0, -10)).length() < 1e-3F,
             qPrintable(QStringLiteral("%1 %2 %3").arg(moved.x()).arg(moved.y()).arg(moved.z())));
    QVERIFY(explode.canUndo());

    // Export… asks for a file; the format follows its suffix.
    QSignalSpy exportRequested(panel.get(), SIGNAL(exportRequested()));
    QVERIFY(QMetaObject::invokeMethod(panel->findChild<QObject*>(QStringLiteral("explodeExportButton")), "clicked"));
    QCOMPARE(exportRequested.count(), 1);
    using loupe::app::ApplicationController;
    QCOMPARE(ApplicationController::explodedExportFormat(QUrl::fromLocalFile(QStringLiteral("/x/a.STP"))), QStringLiteral("step"));
    QCOMPARE(ApplicationController::explodedExportFormat(QUrl::fromLocalFile(QStringLiteral("/x/a.stl"))), QStringLiteral("stl"));
    QCOMPARE(ApplicationController::explodedExportFormat(QUrl::fromLocalFile(QStringLiteral("/x/a.pdf"))), QStringLiteral("pdf"));
    QCOMPARE(ApplicationController::explodedExportFormat(QUrl::fromLocalFile(QStringLiteral("/x/a.obj"))), QString{});
    // Nothing to export from an empty document.
    QVERIFY(!controller.exportExplodedAssembly(QUrl::fromLocalFile(QStringLiteral("/x/a.step")), {0, 0, 1}, {0, 1, 0}));
}

void QmlSmokeTest::floatingToolWindowDragsMinimisesAndStaysInside()
{
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine);
    component.setData(QByteArrayLiteral(R"(
import QtQuick
Item {
    width: 800; height: 600
    property alias window: tool
    FloatingToolWindow {
        id: tool
        objectName: "tool"
        title: "Section"
        shown: true
        defaultRightMargin: 40
        defaultBottomMargin: 40
        Rectangle { implicitWidth: 300; implicitHeight: 400 }
    }
}
)"), QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/harness.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* harness = qobject_cast<QQuickItem*>(object.get());
    auto* tool = harness->property("window").value<QQuickItem*>();
    tool->setProperty("theme", QVariant::fromValue(theme.get()));
    QQuickWindow window;
    window.resize(800, 600);
    harness->setParentItem(window.contentItem());
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    // Opens at its corner, sized to the panel under a title bar.
    const auto titleHeight = tool->property("titleHeight").toDouble();
    QCOMPARE(tool->width(), 300.0);
    QCOMPARE(tool->height(), 400.0 + titleHeight);
    QCOMPARE(tool->x(), 800.0 - 40 - 300);
    QCOMPARE(tool->y(), 600.0 - 40 - tool->height());

    // Dragged by its title bar.
    const QPoint grab(qRound(tool->x() + 150), qRound(tool->y() + titleHeight / 2));
    QTest::mousePress(&window, Qt::LeftButton, {}, grab);
    for (int step = 1; step <= 6; ++step) QTest::mouseMove(&window, grab + QPoint(-200, -60) * step / 6, 10);
    QTest::mouseRelease(&window, Qt::LeftButton, {}, grab + QPoint(-200, -60));
    QCOMPARE(tool->x(), 800.0 - 40 - 300 - 200);
    QCOMPARE(tool->y(), 600.0 - 40 - (400.0 + titleHeight) - 60);

    // Never off the workspace, however far it is dragged.
    const QPoint again(qRound(tool->x() + 150), qRound(tool->y() + titleHeight / 2));
    QTest::mousePress(&window, Qt::LeftButton, {}, again);
    for (int step = 1; step <= 6; ++step) QTest::mouseMove(&window, again + QPoint(-2000, -2000) * step / 6, 10);
    QTest::mouseRelease(&window, Qt::LeftButton, {}, again + QPoint(-2000, -2000));
    QCOMPARE(tool->x(), 8.0);
    QCOMPARE(tool->y(), 8.0);

    // Minimised to its title bar, which stays where it is; a double-click restores it.
    QVERIFY(QMetaObject::invokeMethod(tool, "toggleMinimized"));
    QCOMPARE(tool->height(), titleHeight);
    QCOMPARE(tool->y(), 8.0);
    QTest::mouseDClick(&window, Qt::LeftButton, {}, QPoint(qRound(tool->x() + 150), qRound(tool->y() + titleHeight / 2)));
    QTRY_COMPARE(tool->height(), 400.0 + titleHeight);

    // A workspace too short for the panel scrolls it instead of pushing it off screen.
    harness->setHeight(300);
    QTRY_VERIFY(tool->height() <= 300.0 - 16);
}

void QmlSmokeTest::updateIndicatorShowsTheDownloadAsARing()
{
    auto theme = std::make_unique<QQmlPropertyMap>();
    for (const auto* key : {"foreground", "muted", "accent", "error", "border", "control", "surfaceRaised", "surface3", "accentTint", "selection"})
        theme->insert(QString::fromLatin1(key), QColor(QStringLiteral("#808080")));
    for (const auto* key : {"spacing1", "spacing2", "spacing4", "radius1", "radius2", "radius3", "fontCaption"})
        theme->insert(QString::fromLatin1(key), 4);
    theme->insert(QStringLiteral("durIndeterminateTravel"), 1200);

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(QByteArrayLiteral(
        "import QtQuick\n"
        "import Loupe.App\n"
        "Item {\n"
        "  property QtObject theme\n"
        "  property alias indicator: indicator\n"
        "  property QtObject updates: QtObject {\n"
        "    property int state: Updates.Idle\n"
        "    property string availableVersion: \"0.2.0\"\n"
        "    property string currentVersion: \"0.1.5\"\n"
        "    property double progress: 0\n"
        "    property real bytesReceived: 0\n"
        "    property real bytesTotal: 0\n"
        "    property string message: \"\"\n"
        "    property string releaseUrl: \"\"\n"
        "    property bool dismissed: false\n"
        "    property bool userInitiated: false\n"
        "    signal changed()\n"
        "    signal quitRequested()\n"
        "  }\n"
        "  UpdateIndicator { id: indicator; theme: parent.theme; updates: parent.updates }\n"
        "}\n"), QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/UpdateIndicatorHost.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> host(component.createWithInitialProperties(
        {{QStringLiteral("theme"), QVariant::fromValue(static_cast<QObject*>(theme.get()))}}));
    QVERIFY2(host != nullptr, qPrintable(component.errorString()));
    auto* indicator = host->property("indicator").value<QObject*>();
    QVERIFY(indicator != nullptr);
    auto* updates = host->property("updates").value<QObject*>();

    // Nothing to say: not in the toolbar at all. An automatic check stays quiet too.
    QVERIFY(!indicator->property("visible").toBool());
    updates->setProperty("state", static_cast<int>(loupe::app::platform::UpdateController::State::Checking));
    QVERIFY(!indicator->property("visible").toBool());
    // A newer version: the icon, with its dot.
    updates->setProperty("state", static_cast<int>(loupe::app::platform::UpdateController::State::Available));
    QVERIFY(indicator->property("visible").toBool());
    // Downloading: the ring fills with the download, its percentage beside it.
    updates->setProperty("state", static_cast<int>(loupe::app::platform::UpdateController::State::Downloading));
    updates->setProperty("progress", 0.42);
    QCOMPARE(indicator->property("percent").toInt(), 42);
    auto* ring = indicator->findChild<QObject*>(QStringLiteral("updateProgressRing"));
    QVERIFY(ring != nullptr);
    QVERIFY(ring->property("visible").toBool());
    QCOMPARE(ring->property("sweep").toDouble(), 360.0 * 42 / 100);
    auto* percent = indicator->findChild<QObject*>(QStringLiteral("updatePercent"));
    QVERIFY(percent != nullptr);
    QCOMPARE(percent->property("text").toString(), QStringLiteral("42%"));
    // Ready: a full ring. Later hides it until the next launch.
    updates->setProperty("state", static_cast<int>(loupe::app::platform::UpdateController::State::Ready));
    QCOMPARE(ring->property("sweep").toDouble(), 360.0);
    updates->setProperty("dismissed", true);
    QVERIFY(!indicator->property("visible").toBool());
}

void QmlSmokeTest::whatsNewListsTheReleaseAndIsMarkedSeenWhenClosed()
{
    // Updated from 0.1.4 to 0.1.6: both releases since are marked, 0.1.6 shown first, 0.1.5 a
    // click (or Down, or Older) away, and closing marks it seen.
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(QByteArrayLiteral(
        "import QtQuick\n"
        "import Loupe.App\n"
        "import \"..\"\n"
        "Window {\n"
        "  id: host\n"
        "  width: 900; height: 640; visible: true\n"
        "  property alias dialog: dialog\n"
        "  property int seen: 0\n"
        "  Theme { id: theme }\n"
        "  property QtObject updates: QtObject {\n"
        "    property var whatsNewReleases: [\n"
        "      {version: \"0.1.6\", current: true, unseen: true, items: [\n"
        "        {icon: \"fit\", title: \"Opens faster\", body: \"Big assemblies open in about a third less time, and repeated parts load once.\"},\n"
        "        {icon: \"measure\", title: \"Measure by snapping\", body: \"See what a click takes, from corners and hole centres to the axes of round features.\"},\n"
        "        {icon: \"section\", title: \"Sections you aim\", body: \"Cut along a face or through a hole's axis.\"}]},\n"
        "      {version: \"0.1.5\", current: false, unseen: true, items: [\n"
        "        {icon: \"tabs\", title: \"Tabs and windows\", body: \"Several files.\"},\n"
        "        {icon: \"explode\", title: \"Exploded view\", body: \"Pull it apart.\"}]},\n"
        "      {version: \"0.1.4\", current: false, unseen: false, items: [\n"
        "        {icon: \"check\", title: \"Earlier\", body: \"Before.\"}]}]\n"
        "    function markWhatsNewSeen() { seen += 1 }\n"
        "  }\n"
        "  WhatsNewDialog { id: dialog; theme: theme; updates: host.updates }\n"
        "}\n"), QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/WhatsNewHost.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> host(component.create());
    QVERIFY2(host != nullptr, qPrintable(component.errorString()));
    auto* window = qobject_cast<QQuickWindow*>(host.get());
    QVERIFY(window != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(window->isExposed(), 3000);
    auto* dialog = host->property("dialog").value<QObject*>();
    QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
    QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 3000);
    QCOMPARE(dialog->property("currentIndex").toInt(), 0);
    QCOMPARE(dialog->property("items").toList().size(), 3);
    QCOMPARE(dialog->property("unseenCount").toInt(), 2);
    auto* title = findItemByObjectName(window->contentItem(), QStringLiteral("whatsNewTitle"));
    QVERIFY(title != nullptr);
    QCOMPARE(title->property("text").toString(), QStringLiteral("Loupe 0.1.6"));
    auto* list = findItemByObjectName(window->contentItem(), QStringLiteral("whatsNewReleaseList"));
    QVERIFY(list != nullptr && list->isVisible());
    if (const auto path = qEnvironmentVariable("LOUPE_WHATS_NEW_SCREENSHOT"); !path.isEmpty()) {
        QTest::qWait(300);
        window->grabWindow().save(path);
    }

    // Both lines and the dot are in the middle of their row, with as much room in the
    // highlight (8 px in from the row) on the right of the dot as on the left of the words.
    QQuickItem* row = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((row = findItemByObjectName(window->contentItem(), QStringLiteral("whatsNewRelease-0.1.6"))) != nullptr, 3000);
    window->grabWindow();
    auto* words = findItemByObjectName(row, QStringLiteral("whatsNewReleaseWords"));
    auto* dot = findItemByObjectName(row, QStringLiteral("whatsNewUnseenDot"));
    QVERIFY(words != nullptr && dot != nullptr);
    const auto wordsIn = words->mapRectToItem(row, {0, 0, words->width(), words->height()});
    const auto dotIn = dot->mapRectToItem(row, {0, 0, dot->width(), dot->height()});
    QVERIFY(std::abs(wordsIn.center().y() - row->height() / 2) <= 1);
    QVERIFY(std::abs(dotIn.center().y() - row->height() / 2) <= 1);
    QVERIFY(wordsIn.top() >= 6 && row->height() - wordsIn.bottom() >= 6);
    QVERIFY(std::abs(wordsIn.left() - (row->width() - dotIn.right())) <= 0.5);

    // Older steps to 0.1.5; its row is selectable directly too.
    auto* older = findItemByObjectName(window->contentItem(), QStringLiteral("whatsNewOlder"));
    QVERIFY(older != nullptr);
    QVERIFY(QMetaObject::invokeMethod(older, "clicked"));
    QCOMPARE(dialog->property("currentIndex").toInt(), 1);
    QCOMPARE(title->property("text").toString(), QStringLiteral("Loupe 0.1.5"));
    QCOMPARE(dialog->property("items").toList().size(), 2);
    // The list makes its rows once it is laid out.
    QQuickItem* earliest = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((earliest = findItemByObjectName(window->contentItem(), QStringLiteral("whatsNewRelease-0.1.4"))) != nullptr, 3000);
    QVERIFY(QMetaObject::invokeMethod(earliest, "clicked"));
    QCOMPARE(dialog->property("currentIndex").toInt(), 2);
    QVERIFY(!older->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(dialog, "step", Q_ARG(QVariant, -2)));
    QCOMPARE(dialog->property("currentIndex").toInt(), 0);

    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("visible").toBool(), 3000);
    QCOMPARE(host->property("seen").toInt(), 1);
}

void QmlSmokeTest::everyWorkspaceSidePanelGoesDownToTheSameMinimum()
{
    // The panels are as wide as their dividers say, down to the same minimums in every
    // workspace: Export's and Drawing's settings column used to fill half the spare width as
    // well, standing at 525 px when its divider said 260.
    const QList<std::tuple<const char*, const char*, double>> expected{
        {"/inspect/InspectWorkspace.qml", "inspectTreeSplitter", 180.0},
        {"/inspect/InspectWorkspace.qml", "inspectPropertiesSplitter", 260.0},
        {"/export/ExportWorkspace.qml", "pickerSplitter", 180.0},
        {"/export/ExportWorkspace.qml", "settingsSplitter", 260.0},
        {"/drawing/DrawingWorkspace.qml", "pickerSplitter", 180.0},
        {"/drawing/DrawingWorkspace.qml", "settingsSplitter", 260.0},
    };
    loupe::app::models::ThemePreference preferences;
    const QStringList keys{QStringLiteral("outputPicker"), QStringLiteral("outputSettings"),
                           QStringLiteral("inspectTree"), QStringLiteral("inspectProperties")};
    for (const auto& key : keys) preferences.setPanelWidth(key, 120); // under every minimum
    const auto restore = qScopeGuard([&] { for (const auto& key : keys) preferences.clearPanelWidth(key); });
    for (const auto& [file, splitterName, minimum] : expected) {
        loupe::app::ApplicationController controller;
        QQmlEngine engine;
        QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
        std::unique_ptr<QObject> theme(themeComponent.create());
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QString::fromLatin1(file)));
        std::unique_ptr<QObject> object(component.createWithInitialProperties({
            {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
            {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
            {QStringLiteral("preferences"), QVariant::fromValue(static_cast<QObject*>(&preferences))}}));
        QVERIFY2(object != nullptr, qPrintable(component.errorString()));
        auto* workspace = qobject_cast<QQuickItem*>(object.get());
        QQuickWindow window;
        window.resize(1600, 900);
        workspace->setParentItem(window.contentItem());
        workspace->setSize({1600, 900});
        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
        auto* splitter = workspace->findChild<QQuickItem*>(QString::fromLatin1(splitterName));
        QVERIFY2(splitter != nullptr, splitterName);
        auto* panel = splitter->property("panel").value<QQuickItem*>();
        QCOMPARE(splitter->property("effectiveWidth").toDouble(), minimum);
        QTRY_VERIFY2_WITH_TIMEOUT(std::abs(panel->width() - minimum) < 0.5,
                                  qPrintable(QStringLiteral("%1 %2: %3").arg(QString::fromLatin1(file), QString::fromLatin1(splitterName))
                                                 .arg(panel->width())), 3000);
    }
}

void QmlSmokeTest::aFingerGetsBiggerTargetsAndALongPressOpensTheMenu()
{
    loupe::app::ApplicationController controller;
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(400, 300);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(400, 300));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    QVERIFY(!viewport->property("touchInput").toBool());
    const auto mouseVertexPixels = viewport->property("measureVertexPixels").toDouble();

    // A finger on the touchscreen, held still on empty space: touch is noticed, the snap radius
    // grows, and the view's menu comes up after the hold.
    std::unique_ptr<QPointingDevice> screen(QTest::createTouchDevice(QInputDevice::DeviceType::TouchScreen));
    QTest::touchEvent(&window, screen.get()).press(0, QPoint(200, 150));
    QTRY_VERIFY_WITH_TIMEOUT(viewport->property("touchInput").toBool(), 1000);
    QVERIFY(viewport->property("measureVertexPixels").toDouble() > mouseVertexPixels);
    auto* menu = viewport->findChild<QObject*>(QStringLiteral("viewportContextMenu"));
    QVERIFY(menu != nullptr);
    QTRY_VERIFY2_WITH_TIMEOUT(menu->property("opened").toBool() || menu->property("visible").toBool(),
                              qPrintable(QStringLiteral("touchInput %1").arg(viewport->property("touchInput").toBool())), 2000);
    QTest::touchEvent(&window, screen.get()).release(0, QPoint(200, 150));
    QMetaObject::invokeMethod(menu, "close");
    QTRY_VERIFY_WITH_TIMEOUT(!menu->property("visible").toBool(), 2000);

    // A quick tap does not open it.
    QTest::touchEvent(&window, screen.get()).press(0, QPoint(150, 120));
    QTest::qWait(80);
    QTest::touchEvent(&window, screen.get()).release(0, QPoint(150, 120));
    QTest::qWait(600);
    QVERIFY(!menu->property("visible").toBool());

    // A mouse moving over the view (hovering) is a mouse again.
    QTest::mouseMove(&window, QPoint(100, 100));
    QTest::mouseMove(&window, QPoint(120, 110));
    QTRY_VERIFY_WITH_TIMEOUT(!viewport->property("touchInput").toBool(), 1000);
    QCOMPARE(viewport->property("measureVertexPixels").toDouble(), mouseVertexPixels);
}

void QmlSmokeTest::aMovedPartIsDrawnWithItsExplodeLine()
{
    loupe::app::ApplicationController controller;
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("explodedLayoutEnabled"), true}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(320, 240);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(320, 240));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    const QByteArray cube = QByteArrayLiteral(
        "{\"vertices\":[-1,-1,-1,1,-1,-1,1,1,-1,-1,1,-1,-1,-1,1,1,-1,1,1,1,1,-1,1,1],"
        "\"indices\":[0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7]}" );
    // The explode controller learns the parts from the document; here, from the test.
    controller.explodeController().setHierarchy({{QStringLiteral("moved"), QString{}}, {QStringLiteral("still"), QString{}}});
    for (const auto& node : {QStringLiteral("moved"), QStringLiteral("still")}) {
        controller.explodeController().includePartBounds(node, {-1, -1, -1}, {1, 1, 1});
        QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady", Q_ARG(QString, node), Q_ARG(QString, node + QStringLiteral("-segment")),
                                          Q_ARG(QString, QStringLiteral("#67d5c0")), Q_ARG(QByteArray, cube)));
    }
    QTest::qWait(200);
    auto* lines = viewport->findChild<QObject*>(QStringLiteral("explodeLines"));
    QVERIFY(lines != nullptr);
    auto* geometry = lines->property("geometry").value<QObject*>();
    QVERIFY(geometry != nullptr);
    QCOMPARE(geometry->property("segmentCount").toInt(), 0);

    auto* explode = controller.property("explode").value<QObject*>();
    QVERIFY(explode != nullptr);
    QVERIFY(QMetaObject::invokeMethod(explode, "translateBy", Q_ARG(QStringList, QStringList{QStringLiteral("moved")}),
                                      Q_ARG(QVector3D, QVector3D(0, 0, 30))));
    QTRY_VERIFY_WITH_TIMEOUT(geometry->property("segmentCount").toInt() > 0, 2000);
    QVERIFY(lines->property("visible").toBool());
    // Only the moved part has a line; putting it back takes the line away.
    QVariantList list;
    QVERIFY(QMetaObject::invokeMethod(explode, "explodeLines", Q_RETURN_ARG(QVariantList, list)));
    QCOMPARE(list.size(), 1);
    QCOMPARE(list.front().toMap().value(QStringLiteral("nodeId")).toString(), QStringLiteral("moved"));
    QVERIFY(QMetaObject::invokeMethod(explode, "resetNode", Q_ARG(QString, QStringLiteral("moved"))));
    QTRY_COMPARE_WITH_TIMEOUT(geometry->property("segmentCount").toInt(), 0, 2000);
    QVERIFY(!lines->property("visible").toBool());

    // A pin in a bore, both round about the same line along z: pulled out, the pin's line runs
    // along that shared axis, as a centerline. (Whole cylinders: a sliver of one, a fillet's,
    // says nothing about where a part seats.)
    const auto roundPart = [&](const QString& id, const float radius, const float z0, const float z1, const float sweep = 1.0F) {
        QVector<float> vertices;
        QVector<float> normals;
        QVector<quint32> indices;
        for (int column = 0; column <= 8; ++column) {
            const auto angle = static_cast<float>(column) / 8.0F * sweep * static_cast<float>(2.0 * std::numbers::pi);
            for (const auto z : {z0, z1}) {
                vertices << 20.0F + radius * std::cos(angle) << radius * std::sin(angle) << z;
                normals << std::cos(angle) << std::sin(angle) << 0.0F;
            }
        }
        for (quint32 column = 0; column < 8; ++column)
            indices << column * 2 << column * 2 + 1 << column * 2 + 3 << column * 2 << column * 2 + 3 << column * 2 + 2;
        loupe::protocol::TopologyRange range{9, loupe::protocol::TopologyKind::Face, 0, static_cast<quint32>(indices.size()), 10.0F, radius};
        range.axisOrigin = {20.0F, 0.0F, 0.0F};
        range.axisDirection = {0.0F, 0.0F, 1.0F};
        const loupe::protocol::MeshPayload mesh{1, 1, id, id, id + QStringLiteral("-segment"), QStringLiteral("#67d5c0"), 1,
                                                vertices, normals, indices, {range}};
        controller.explodeController().includePartBounds(id, {20.0F - radius, -radius, z0}, {20.0F + radius, radius, z1});
        QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady", Q_ARG(QString, id), Q_ARG(QString, id + QStringLiteral("-segment")),
                                          Q_ARG(QString, QStringLiteral("#67d5c0")), Q_ARG(QByteArray, loupe::protocol::encodeGeometry(mesh))));
    };
    controller.explodeController().setHierarchy({{QStringLiteral("pin"), QString{}}, {QStringLiteral("bore"), QString{}}});
    roundPart(QStringLiteral("pin"), 2.0F, 0.0F, 10.0F);
    roundPart(QStringLiteral("bore"), 2.05F, 2.0F, 8.0F);
    QVERIFY(QMetaObject::invokeMethod(explode, "translateBy", Q_ARG(QStringList, QStringList{QStringLiteral("pin")}),
                                      Q_ARG(QVector3D, QVector3D(0, 0, 25))));
    const auto pinLineIsACenterline = [&]() {
        QVariantList now;
        QMetaObject::invokeMethod(explode, "explodeLines", Q_RETURN_ARG(QVariantList, now));
        if (now.size() != 1) return false;
        const auto segments = now.front().toMap().value(QStringLiteral("segments")).toList();
        return segments.size() == 1 && segments.front().toMap().value(QStringLiteral("centerline")).toBool();
    };
    QTRY_VERIFY_WITH_TIMEOUT(pinLineIsACenterline(), 3000);

    // Coaxial only as two fillets are (quarter cylinders): no seat, so a plain line from the
    // part's middle.
    controller.explodeController().setHierarchy({{QStringLiteral("cap"), QString{}}, {QStringLiteral("edge"), QString{}}});
    roundPart(QStringLiteral("cap"), 2.0F, 0.0F, 10.0F, 0.25F);
    roundPart(QStringLiteral("edge"), 2.0F, 2.0F, 8.0F, 0.25F);
    QVERIFY(QMetaObject::invokeMethod(explode, "translateBy", Q_ARG(QStringList, QStringList{QStringLiteral("cap")}),
                                      Q_ARG(QVector3D, QVector3D(0, 0, 25))));
    QTest::qWait(400);
    QVariantList plain;
    QVERIFY(QMetaObject::invokeMethod(explode, "explodeLines", Q_RETURN_ARG(QVariantList, plain)));
    QCOMPARE(plain.size(), 1);
    QVERIFY(!plain.front().toMap().value(QStringLiteral("segments")).toList().front().toMap().value(QStringLiteral("centerline")).toBool());
}

void QmlSmokeTest::aRoundFaceOffersItsAxisAndACornerStillWins()
{
    // The shared picker (measure, pivot, section): over a round face it takes the face's axis,
    // but a corner inside the snap radius still wins; Alt takes the point on the face.
    loupe::app::ApplicationController controller;
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(640, 480);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(640, 480));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    // A quarter of a hole's wall, radius 10 about z, 20 deep, and the straight edge along one side.
    QVector<float> vertices;
    QVector<float> normals;
    QVector<quint32> indices;
    for (int column = 0; column <= 8; ++column) {
        const auto angle = static_cast<float>(column) / 8.0F * static_cast<float>(std::numbers::pi / 2.0);
        for (const auto z : {0.0F, 20.0F}) {
            vertices << 10.0F * std::cos(angle) << 10.0F * std::sin(angle) << z;
            normals << -std::cos(angle) << -std::sin(angle) << 0.0F;
        }
    }
    for (quint32 column = 0; column < 8; ++column)
        indices << column * 2 << column * 2 + 1 << column * 2 + 3 << column * 2 << column * 2 + 3 << column * 2 + 2;
    loupe::protocol::TopologyRange wall{41, loupe::protocol::TopologyKind::Face, 0, static_cast<quint32>(indices.size()), 314.0F, 10.0F};
    wall.axisOrigin = {0.0F, 0.0F, 0.0F};
    wall.axisDirection = {0.0F, 0.0F, 1.0F};
    const loupe::protocol::MeshPayload mesh{1, 1, QStringLiteral("definition"), QStringLiteral("node"), QStringLiteral("segment"),
                                            QStringLiteral("#67d5c0"), 1, vertices, normals, indices, {wall}};
    const loupe::protocol::EdgePayload edge{1, 1, QStringLiteral("definition"), QStringLiteral("node"), 1,
                                            {10.0F, 0.0F, 0.0F, 10.0F, 0.0F, 20.0F}, {0, 1},
                                            {{7, loupe::protocol::TopologyKind::Edge, 0, 2, 20.0F, 0.0F}}};
    QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady", Q_ARG(QString, QStringLiteral("node")),
                                      Q_ARG(QString, QStringLiteral("segment")), Q_ARG(QString, QStringLiteral("#67d5c0")),
                                      Q_ARG(QByteArray, loupe::protocol::encodeGeometry(mesh))));
    QVERIFY(QMetaObject::invokeMethod(&controller, "edgeReady", Q_ARG(QString, QStringLiteral("node")),
                                      Q_ARG(QByteArray, loupe::protocol::encodeGeometry(edge))));
    QTest::qWait(300);

    // What the picker takes for a hit at `at`, with Alt held or not, as point to point does.
    const auto pickKind = [&](const QVector3D& at, const QVector3D& normal, bool alternate) {
        viewport->setProperty("pickAlternate", alternate);
        QQmlExpression expression(qmlContext(viewport), viewport,
            QStringLiteral("(function() { const pick = measureCandidateAt({ objectHit: modelByNode['segment'], "
                           "scenePosition: Qt.vector3d(%1, %2, %3), sceneNormal: Qt.vector3d(%4, %5, %6) }, false, 0); "
                           "return pick ? pick.info.kind + '|' + (pick.info.hint || '') + '|' + pick.info.point.z : 'none' })()")
                .arg(at.x()).arg(at.y()).arg(at.z()).arg(normal.x()).arg(normal.y()).arg(normal.z()));
        const auto value = expression.evaluate().toString();
        if (expression.hasError()) return expression.error().toString();
        return value;
    };
    // Snap radius in scene units at this zoom: the middle of the wall must be well outside it.
    QQmlExpression tolerance(qmlContext(viewport), viewport, QStringLiteral("worldPerPixelAt(Qt.vector3d(7, 7, 10)) * measureVertexPixels"));
    const auto radius = tolerance.evaluate().toDouble();
    QVERIFY2(radius > 0.0 && radius < 3.0, qPrintable(QString::number(radius)));

    const auto middle = pickKind({7.071F, 7.071F, 10.0F}, {-0.7071F, -0.7071F, 0.0F}, false);
    QVERIFY2(middle.startsWith(QStringLiteral("axis|")), qPrintable(middle));
    QVERIFY2(middle.endsWith(QStringLiteral("|10")), qPrintable(middle)); // its point: on the axis, level with the hit
    const auto surface = pickKind({7.071F, 7.071F, 10.0F}, {-0.7071F, -0.7071F, 0.0F}, true);
    QVERIFY2(surface.startsWith(QStringLiteral("surfacePoint|")), qPrintable(surface));
    const auto corner = pickKind({10.0F, static_cast<float>(radius * 0.2), 20.0F}, {-1.0F, 0.0F, 0.0F}, false);
    QVERIFY2(corner.startsWith(QStringLiteral("vertex|")), qPrintable(corner));
    viewport->setProperty("pickAlternate", false);
}

void QmlSmokeTest::aCaptureHoldsTheMeasurementOnlyWhenAskedAndWhereItIs()
{
    // The measurements are drawn over the 3D view, not in it: a capture that asks for them has
    // them, at the capture's size and where they are on the model; one that does not, has none.
    loupe::app::ApplicationController controller;
    auto* capture = qobject_cast<loupe::app::tools::CaptureController*>(controller.captureController());
    auto* measurement = qobject_cast<loupe::app::tools::MeasurementController*>(controller.measurementController());
    QVERIFY(capture != nullptr && measurement != nullptr);
    capture->setTransparentBackground(true);

    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY2(theme != nullptr, qPrintable(themeComponent.errorString()));
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(320, 240);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(320, 240));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(capture->resolvedWidth() > 0 && capture->resolvedHeight() > 0, 3000);

    const QByteArray cube = QByteArrayLiteral(
        "{\"vertices\":[-1,-1,-1,1,-1,-1,1,1,-1,-1,1,-1,-1,-1,1,1,-1,1,1,1,1,-1,1,1],"
        "\"indices\":[0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7]}" );
    QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady", Q_ARG(QString, QStringLiteral("node")),
                                      Q_ARG(QString, QStringLiteral("segment")), Q_ARG(QString, QStringLiteral("#67d5c0")),
                                      Q_ARG(QByteArray, cube)));
    QTest::qWait(500);

    // A distance across the cube's top face, front corner to front corner.
    measurement->setModeName(QStringLiteral("point"));
    QVERIFY(measurement->acceptEntity(loupe::app::tools::MeasurementController::surfacePointEntity({-1, 1, 1}, {0, 0, 1}), QStringLiteral("Cube")));
    QVERIFY(measurement->acceptEntity(loupe::app::tools::MeasurementController::surfacePointEntity({1, 1, 1}, {0, 0, 1}), QStringLiteral("Cube")));
    QCOMPARE(measurement->pickedPoints().size(), 2);
    QTest::qWait(200);

    QVariant amberValue;
    QVERIFY(QMetaObject::invokeMethod(theme.get(), "measureColor", Q_RETURN_ARG(QVariant, amberValue), Q_ARG(QVariant, QStringLiteral("amber"))));
    const QColor amber = amberValue.value<QColor>();
    QVERIFY(amber.isValid());
    // Where the measurement's own colour is in an image: its bounds, normalised to the image.
    const auto amberBounds = [&](const QImage& image, int* count) {
        QRect bounds;
        *count = 0;
        const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < argb.height(); ++y) {
            for (int x = 0; x < argb.width(); ++x) {
                const QColor pixel = QColor::fromRgba(argb.pixel(x, y));
                if (pixel.alpha() < 200) continue;
                if (std::abs(pixel.red() - amber.red()) + std::abs(pixel.green() - amber.green()) + std::abs(pixel.blue() - amber.blue()) > 40) continue;
                ++*count;
                bounds |= QRect(x, y, 1, 1);
            }
        }
        return QRectF(double(bounds.x()) / argb.width(), double(bounds.y()) / argb.height(),
                      double(bounds.width()) / argb.width(), double(bounds.height()) / argb.height());
    };

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto captureTo = [&](double scale, bool include, const QString& name, QImage* result) {
        capture->setCustomScale(scale);
        capture->setIncludeMeasurements(include);
        const auto expectedSize = capture->resolvedSize();
        const auto path = directory.filePath(name);
        QVERIFY(QMetaObject::invokeMethod(viewport, "captureToFile", Q_ARG(QVariant, QVariant::fromValue(QUrl::fromLocalFile(path)))));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(path), 10'000);
        QTRY_VERIFY_WITH_TIMEOUT(!capture->inProgress(), 10'000);
        *result = QImage(path);
        QVERIFY(!result->isNull());
        QCOMPARE(result->size(), expectedSize);
    };

    QImage without;
    QImage with2x;
    QImage with3x;
    captureTo(2.0, false, QStringLiteral("without.png"), &without);
    captureTo(2.0, true, QStringLiteral("with-2x.png"), &with2x);
    captureTo(3.0, true, QStringLiteral("with-3x.png"), &with3x);
    int withoutCount = 0;
    int with2xCount = 0;
    int with3xCount = 0;
    amberBounds(without, &withoutCount);
    const auto bounds2x = amberBounds(with2x, &with2xCount);
    const auto bounds3x = amberBounds(with3x, &with3xCount);
    QVERIFY2(withoutCount < 20, qPrintable(QStringLiteral("unasked, the capture still has %1 measurement pixels").arg(withoutCount)));
    QVERIFY2(with2xCount > 100, qPrintable(QStringLiteral("asked, the capture has only %1 measurement pixels").arg(with2xCount)));
    QVERIFY(with3xCount > with2xCount);
    // The same place in both, whatever the capture's size: laid out for it, not for the window.
    QVERIFY2(std::abs(bounds2x.center().x() - bounds3x.center().x()) < 0.03 && std::abs(bounds2x.center().y() - bounds3x.center().y()) < 0.03,
             qPrintable(QStringLiteral("2x at (%1, %2), 3x at (%3, %4)").arg(bounds2x.center().x()).arg(bounds2x.center().y())
                            .arg(bounds3x.center().x()).arg(bounds3x.center().y())));
    // And where the picks are on the model: the points as the view projects them on screen.
    QVariant fromScreen;
    QVERIFY(QMetaObject::invokeMethod(viewport->findChild<QObject*>(QStringLiteral("measurementOverlay")), "project",
                                      Q_RETURN_ARG(QVariant, fromScreen), Q_ARG(QVariant, QVariant::fromValue(QVector3D(-1, 1, 1)))));
    QVariant toScreen;
    QVERIFY(QMetaObject::invokeMethod(viewport->findChild<QObject*>(QStringLiteral("measurementOverlay")), "project",
                                      Q_RETURN_ARG(QVariant, toScreen), Q_ARG(QVariant, QVariant::fromValue(QVector3D(1, 1, 1)))));
    const QPointF middle = (fromScreen.toPointF() + toScreen.toPointF()) / 2.0;
    const QPointF expected(middle.x() / viewport->width(), middle.y() / viewport->height());
    QVERIFY2(std::abs(bounds2x.center().x() - expected.x()) < 0.08 && std::abs(bounds2x.center().y() - expected.y()) < 0.12,
             qPrintable(QStringLiteral("measurement at (%1, %2), picks around (%3, %4)").arg(bounds2x.center().x()).arg(bounds2x.center().y())
                            .arg(expected.x()).arg(expected.y())));
}

void QmlSmokeTest::viewportCaptureUsesRequestedRenderResolution()
{
    auto theme = std::make_unique<QQmlPropertyMap>();
    theme->insert(QStringLiteral("dark"), true);
    theme->insert(QStringLiteral("surface"), QColor(QStringLiteral("#101418")));
    theme->insert(QStringLiteral("viewport"), QColor(QStringLiteral("#101418")));
    theme->insert(QStringLiteral("surfaceRaised"), QColor(QStringLiteral("#182027")));
    theme->insert(QStringLiteral("surfaceSubtle"), QColor(QStringLiteral("#202a33")));
    theme->insert(QStringLiteral("control"), QColor(QStringLiteral("#26323c")));
    theme->insert(QStringLiteral("border"), QColor(QStringLiteral("#34414b")));
    theme->insert(QStringLiteral("onSurface"), QColor(QStringLiteral("#e6edf3")));
    theme->insert(QStringLiteral("foreground"), QColor(QStringLiteral("#e6edf3")));
    theme->insert(QStringLiteral("muted"), QColor(QStringLiteral("#aeb8c2")));
    theme->insert(QStringLiteral("accent"), QColor(QStringLiteral("#67d5c0")));
    theme->insert(QStringLiteral("selection"), QColor(QStringLiteral("#377f76")));
    theme->insert(QStringLiteral("selectedBody"), QColor(QStringLiteral("#ffd166")));
    theme->insert(QStringLiteral("selectedEdge"), QColor(QStringLiteral("#fff0a6")));
    theme->insert(QStringLiteral("edge"), QColor(QStringLiteral("#eef2ff")));

    loupe::app::ApplicationController controller;
    auto* capture = qobject_cast<loupe::app::tools::CaptureController*>(controller.captureController());
    QVERIFY(capture != nullptr);
    capture->setCustomScale(2.0);

    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QVariantMap initialProperties{
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(static_cast<QObject*>(theme.get()))},
    };
    std::unique_ptr<QObject> object(component.createWithInitialProperties(initialProperties));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QVERIFY(viewport != nullptr);

    QQuickWindow window;
    window.resize(320, 240);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(320, 240));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(capture->resolvedWidth() > 0 && capture->resolvedHeight() > 0, 3000);

    const QByteArray cube = QByteArrayLiteral(
        "{\"vertices\":[-1,-1,-1,1,-1,-1,1,1,-1,-1,1,-1,-1,-1,1,1,-1,1,1,1,1,-1,1,1],"
        "\"indices\":[0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7]}" );
    QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady",
                                      Q_ARG(QString, QStringLiteral("node")),
                                      Q_ARG(QString, QStringLiteral("segment")),
                                      Q_ARG(QString, QStringLiteral("#67d5c0")),
                                      Q_ARG(QByteArray, cube)));
    QTest::qWait(500);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto captureAtScale = [&](double scale, const QString& fileName, QImage* result) {
        capture->setCustomScale(scale);
        const auto expectedSize = capture->resolvedSize();
        const auto path = directory.filePath(fileName);
        const auto url = QUrl::fromLocalFile(path);
        QVERIFY(QMetaObject::invokeMethod(viewport, "captureToFile", Q_ARG(QVariant, QVariant::fromValue(url))));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(path), 10'000);
        QTRY_VERIFY_WITH_TIMEOUT(!capture->inProgress(), 10'000);
        const QImage image(path);
        QVERIFY(!image.isNull());
        QCOMPARE(image.size(), expectedSize);
        *result = image;
    };

    QImage image2x;
    QImage image3x;
    QImage imageCustom;
    captureAtScale(2.0, QStringLiteral("viewport-capture-2x.png"), &image2x);
    captureAtScale(3.0, QStringLiteral("viewport-capture-3x.png"), &image3x);
    captureAtScale(2.35, QStringLiteral("viewport-capture-2.35x.png"), &imageCustom);
    const auto bounds2x = opaqueBounds(image2x);
    const auto bounds3x = opaqueBounds(image3x);
    const auto boundsCustom = opaqueBounds(imageCustom);
    QVERIFY(!bounds2x.isEmpty());
    QVERIFY(!bounds3x.isEmpty());
    QVERIFY(!boundsCustom.isEmpty());
    const auto normalizedWidth2x = static_cast<double>(bounds2x.width()) / image2x.width();
    const auto normalizedWidth3x = static_cast<double>(bounds3x.width()) / image3x.width();
    const auto normalizedHeight2x = static_cast<double>(bounds2x.height()) / image2x.height();
    const auto normalizedHeight3x = static_cast<double>(bounds3x.height()) / image3x.height();
    const auto normalizedWidthCustom = static_cast<double>(boundsCustom.width()) / imageCustom.width();
    const auto normalizedHeightCustom = static_cast<double>(boundsCustom.height()) / imageCustom.height();
    QVERIFY2(std::abs(normalizedWidth2x - normalizedWidth3x) < 0.02,
             qPrintable(QStringLiteral("Capture width framing changed: %1 vs %2")
                            .arg(normalizedWidth2x).arg(normalizedWidth3x)));
    QVERIFY2(std::abs(normalizedHeight2x - normalizedHeight3x) < 0.02,
             qPrintable(QStringLiteral("Capture height framing changed: %1 vs %2")
                            .arg(normalizedHeight2x).arg(normalizedHeight3x)));
    QVERIFY2(std::abs(normalizedWidth2x - normalizedWidthCustom) < 0.02,
             qPrintable(QStringLiteral("Custom capture width framing changed: %1 vs %2")
                            .arg(normalizedWidth2x).arg(normalizedWidthCustom)));
    QVERIFY2(std::abs(normalizedHeight2x - normalizedHeightCustom) < 0.02,
             qPrintable(QStringLiteral("Custom capture height framing changed: %1 vs %2")
                            .arg(normalizedHeight2x).arg(normalizedHeightCustom)));
    QCOMPARE(capture->progress(), 1.0);
    QVERIFY(!capture->inProgress());
}

void QmlSmokeTest::measurementFaceHighlightLoadsTopology()
{
    const loupe::protocol::MeshPayload payload{
        1, 1, QStringLiteral("definition"), QStringLiteral("node"), QStringLiteral("segment"),
        QStringLiteral("#ffffff"), 1,
        {0.0F, 0.0F, 0.0F, 2.0F, 0.0F, 0.0F, 2.0F, 2.0F, 0.0F, 0.0F, 2.0F, 0.0F},
        {0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F},
        {0, 1, 2, 0, 2, 3},
        {{17, loupe::protocol::TopologyKind::Face, 0, 6, 4.0F, 0.0F}}};
    loupe::app::render::MeshGeometry source;
    QVERIFY(source.appendWorkerMesh(loupe::protocol::encodeGeometry(payload)));

    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/MeasurementFaceHighlight.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    object->setProperty("active", true);

    const bool invoked = QMetaObject::invokeMethod(
        object.get(), "setTopology",
        Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(&source))),
        Q_ARG(QVariant, QVariant::fromValue(17)));
    QVERIFY(invoked);
    QVERIFY(object->property("faceReady").toBool());
    QVERIFY(object->property("boundaryReady").toBool());

    auto* fill = object->findChild<QObject*>(QStringLiteral("measurementFaceFill"));
    auto* boundary = object->findChild<QObject*>(QStringLiteral("measurementFaceBoundary"));
    QVERIFY(fill != nullptr);
    QVERIFY(boundary != nullptr);
    QVERIFY(fill->property("visible").toBool());
    QVERIFY(boundary->property("visible").toBool());

    QVERIFY(QMetaObject::invokeMethod(object.get(), "clearTopology"));
    QVERIFY(!object->property("faceReady").toBool());
    QVERIFY(!object->property("boundaryReady").toBool());
    QVERIFY(!fill->property("visible").toBool());
    QVERIFY(!boundary->property("visible").toBool());
}

void QmlSmokeTest::captureProgressStaysInCapturePanel()
{
    loupe::app::tools::CaptureController capture;
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    QVERIFY2(themeComponent.isReady(), qPrintable(themeComponent.errorString()));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY2(theme != nullptr, qPrintable(themeComponent.errorString()));

    QQmlComponent panelComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/CapturePanel.qml")));
    QVERIFY2(panelComponent.isReady(), qPrintable(panelComponent.errorString()));
    const QVariantMap initialProperties{
        {QStringLiteral("taskController"), QVariant::fromValue(static_cast<QObject*>(&capture))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
    };
    std::unique_ptr<QObject> panel(panelComponent.createWithInitialProperties(initialProperties));
    QVERIFY2(panel != nullptr, qPrintable(panelComponent.errorString()));
    auto* progressBar = panel->findChild<QObject*>(QStringLiteral("captureProgressBar"));
    QVERIFY(progressBar != nullptr);
    QVERIFY(!progressBar->property("visible").toBool());

    capture.beginCapture();
    QTRY_VERIFY(progressBar->property("visible").toBool());
    QCOMPARE(progressBar->property("value").toDouble(), capture.progress());
}

void QmlSmokeTest::inspectionTaskPanelsLoad()
{
    QQmlEngine engine;
    const QStringList panelFiles{
        QStringLiteral("MeasurementPanel.qml"),
        QStringLiteral("SectionPanel.qml"),
        QStringLiteral("CapturePanel.qml"),
        QStringLiteral("ViewsPanel.qml"),
        QStringLiteral("DatumPanel.qml"),
        QStringLiteral("OpenHistoryDialog.qml"),
    };

    for (const auto& panelFile : panelFiles) {
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QLatin1Char('/') + panelFile));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    }
}

// Everything in `item` that runs past the edge it is laid out in, or whose words do not fit.
// Where it is shown or hidden is left out: a panel's rows show in many combinations, and a
// row too wide in one of them pushes the whole panel wide, so all are laid out at once. A
// panel's title decides for itself: its count gives way when there is no room.
void showEveryRow(QQuickItem* item)
{
    for (auto* child : item->childItems()) {
        if (item->inherits("QQuickLayout") && !QByteArray(item->metaObject()->className()).startsWith("PanelTitle")
            && !child->isVisible() && child->implicitWidth() > 0)
            child->setVisible(true);
        showEveryRow(child);
    }
}

void findCutOff(QQuickItem* item, QQuickItem* panel, QStringList& found)
{
    for (auto* child : item->childItems()) {
        if (!child->isVisible() || child->width() <= 0) continue;
        const auto describe = [&](const char* what, const double by) {
            auto words = child->property("text").toString();
            if (words.isEmpty() && !child->childItems().isEmpty()) {
                QStringList inside;
                for (auto* nested : child->childItems()) inside << nested->property("text").toString();
                words = inside.join(QLatin1Char('|'));
            }
            found << QStringLiteral("%1 %2 \"%3\" %4 by %5").arg(QString::fromLatin1(child->metaObject()->className()).section(QLatin1Char('_'), 0, 0),
                                                                 child->objectName(), words.left(70), QString::fromLatin1(what)).arg(by, 0, 'f', 1);
        };
        if (item->inherits("QQuickLayout")) {
            if (const auto over = child->x() + child->width() - item->width(); over > 0.5) describe("is wider than its row", over);
        }
        if (child->inherits("QQuickText")) {
            const auto edge = child->mapToItem(panel, QPointF(0, 0)).x();
            const auto over = edge + std::max(child->width(), 0.0) - panel->width();
            if (over > 0.5) describe("runs past the panel", over);
            const auto needed = child->property("contentWidth").toDouble() + child->property("leftPadding").toDouble() - child->width();
            if (child->property("truncated").toBool()) describe("is shortened", 0);
            else if (needed > 0.5) describe("is wider than its place", needed);
        }
        if (!child->clip() || child->inherits("QQuickFlickable")) findCutOff(child, panel, found);
    }
}

// What is still cut off once `item` is laid out. Rows take their widths as frames are drawn,
// and a busy machine draws them late: until then a wrapping label measures as one long line.
QStringList cutOffOnceLaidOut(QQuickItem* item, const bool everyRow)
{
    QStringList found;
    QDeadlineTimer deadline(5000);
    do {
        if (everyRow) showEveryRow(item);
        QTest::qWait(60);
        found.clear();
        findCutOff(item, item, found);
    } while (!found.isEmpty() && !deadline.hasExpired());
    return found;
}

// Opens each dialog `owner` has in turn, adding what is cut off in it; how many there were.
int openEveryDialog(QObject* owner, QQuickWindow* window, QStringList& found)
{
    int opened = 0;
    for (auto* popup : owner->findChildren<QObject*>()) {
        if (!popup->inherits("QQuickPopup") || popup->inherits("QQuickToolTip") || popup->inherits("QQuickMenu")) continue;
        auto* content = popup->property("contentItem").value<QQuickItem*>();
        if (!content || content->inherits("QQuickListView")) continue;
        if (!QMetaObject::invokeMethod(popup, "open")) continue;
        QTest::qWait(40);
        if (content->width() > 0) {
            ++opened;
            auto here = cutOffOnceLaidOut(content, false);
            if (qEnvironmentVariableIsSet("LOUPE_PANEL_SHOTS"))
                window->grabWindow().save(QStringLiteral("%1/dialog%2.png").arg(qEnvironmentVariable("LOUPE_PANEL_SHOTS")).arg(opened));
            const auto tall = popup->property("height").toDouble();
            if (tall > window->height()) here << QStringLiteral("is %1 tall in a window of %2").arg(tall).arg(window->height());
            if (!here.isEmpty())
                found << QString::fromLatin1(popup->metaObject()->className()) + QLatin1Char(' ') + popup->objectName() + QStringLiteral(": ") + here.join(QStringLiteral("\n  "));
        }
        QMetaObject::invokeMethod(popup, "close");
        QTest::qWait(10);
    }
    return opened;
}

void QmlSmokeTest::nothingInAPanelIsCutOffAtItsEdge_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("width"); // 0: its own; the narrowest its divider goes otherwise
    for (const auto* file : {"MeasurementPanel", "SectionPanel", "CapturePanel", "ViewsPanel", "DatumPanel", "ExplodePanel"})
        QTest::newRow(file) << QStringLiteral("inspect/%1.qml").arg(QString::fromLatin1(file)) << 0.0;
    QTest::newRow("ContextPanel") << QStringLiteral("inspect/ContextPanel.qml") << 260.0;
    QTest::newRow("ExportSettings") << QStringLiteral("export/ExportSettings.qml") << 260.0;
    QTest::newRow("ExportBucket") << QStringLiteral("export/ExportBucket.qml") << 260.0;
    QTest::newRow("DrawingSetupPanel") << QStringLiteral("drawing/DrawingSetupPanel.qml") << 260.0;
    QTest::newRow("DrawingOutputPanel") << QStringLiteral("drawing/DrawingOutputPanel.qml") << 260.0;
    QTest::newRow("DrawingQueue") << QStringLiteral("drawing/DrawingQueue.qml") << 260.0;
    QTest::newRow("ExportComponentPicker") << QStringLiteral("export/ExportComponentPicker.qml") << 180.0;
    QTest::newRow("DrawingComponentPicker") << QStringLiteral("drawing/DrawingComponentPicker.qml") << 180.0;
}

void QmlSmokeTest::nothingInAPanelIsCutOffAtItsEdge()
{
    QFETCH(QString, file);
    QFETCH(double, width);
    // Each platform's own font is a different width, and only one is here: letters are set
    // wider apart, past the widest of them, so that a fit here is a fit on every one.
    const auto usual = QGuiApplication::font();
    const auto restore = qScopeGuard([&] { QGuiApplication::setFont(usual); });
    auto wide = usual;
    wide.setLetterSpacing(QFont::PercentageSpacing, 108);
    QGuiApplication::setFont(wide);

    loupe::app::ApplicationController controller;
    controller.explodeController().setHierarchy({{QStringLiteral("root"), QString{}}, {QStringLiteral("left"), QStringLiteral("root")},
                                                 {QStringLiteral("right"), QStringLiteral("root")}});
    controller.explodeController().includePartBounds(QStringLiteral("left"), {-11, -1, -1}, {-9, 1, 1});
    controller.explodeController().includePartBounds(QStringLiteral("right"), {9, -1, -1}, {11, 1, 1});
    controller.selectNode(QStringLiteral("left"), false);
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QLatin1Char('/') + file));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.beginCreate(engine.rootContext()));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* panel = qobject_cast<QQuickItem*>(object.get());
    QVERIFY(panel != nullptr);
    const auto give = [&](const char* name, QObject* value) {
        if (panel->metaObject()->indexOfProperty(name) >= 0) panel->setProperty(name, QVariant::fromValue(value));
    };
    give("theme", theme.get());
    give("controller", &controller);
    give("documentController", &controller);
    give("viewResolver", &controller);
    give("draft", file.startsWith(QStringLiteral("drawing")) ? controller.drawingWorkspaceController() : controller.exportWorkspaceController());
    give("taskController", file.contains(QStringLiteral("Measurement")) ? controller.measurementController()
                         : file.contains(QStringLiteral("Section"))     ? controller.sectionController()
                         : file.contains(QStringLiteral("Capture"))     ? controller.captureController()
                                                                        : controller.explodeControllerObject());
    component.completeCreate();
    QQuickWindow window;
    window.resize(700, 1400);
    panel->setParentItem(window.contentItem());
    panel->setWidth(width > 0 ? width : panel->implicitWidth());
    if (panel->height() <= 0) panel->setHeight(900);
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    showEveryRow(panel);
    QTest::qWait(60);
    auto found = cutOffOnceLaidOut(panel, true);
    if (qEnvironmentVariableIsSet("LOUPE_PANEL_SHOTS"))
        window.grabWindow().save(qEnvironmentVariable("LOUPE_PANEL_SHOTS") + QLatin1Char('/') + QString::fromLatin1(QTest::currentDataTag()) + QStringLiteral(".png"));
    QVERIFY2(found.isEmpty(), qPrintable(found.join(QLatin1Char('\n'))));

    // The properties, in a window too short for all of them, scroll to the last.
    if (auto* scroller = panel->findChild<QQuickItem*>(QStringLiteral("propertiesScroller"))) {
        panel->setHeight(400);
        QTRY_VERIFY(scroller->height() < 400);
        QVERIFY(scroller->property("interactive").toBool());
        QVERIFY(scroller->property("contentHeight").toDouble() > 700);
        window.resize(960, 640);
        QVERIFY(openEveryDialog(panel, &window, found) >= 4);
        QVERIFY2(found.isEmpty(), qPrintable(found.join(QLatin1Char('\n'))));
    }
}

void QmlSmokeTest::dialogsShowAllOfTheirContent()
{
    const auto usual = QGuiApplication::font();
    const auto restore = qScopeGuard([&] { QGuiApplication::setFont(usual); });
    auto wide = usual;
    wide.setLetterSpacing(QFont::PercentageSpacing, 108);
    QGuiApplication::setFont(wide);
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_MAIN_QML_PATH)));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    QVERIFY(window != nullptr);
    window->resize(960, 640);
    QTRY_VERIFY_WITH_TIMEOUT(window->isExposed(), 3000);
    QStringList found;
    const auto opened = openEveryDialog(object.get(), window, found);
    QVERIFY(opened >= 5);
    QVERIFY2(found.isEmpty(), qPrintable(found.join(QLatin1Char('\n'))));
}

void QmlSmokeTest::drawingWorkspaceQueuesOnePartAtSeveralViews()
{
    // The case the whole queue design exists for, driven through the real QML: pick a part
    // in the picker, choose two different views, and end up with two independent rows.
    loupe::app::drawing::DrawingWorkspaceController draft;
    draft.replaceSnapshot(QStringLiteral(R"({"effectiveUnit":"mm","sourceToMillimeters":1,"nodes":[
        {"id":"root","name":"Assembly","kind":0,"parentId":""},
        {"id":"plate","name":"Base plate","kind":2,"parentId":"root"}
    ]})"));
    draft.setDocumentReady(true);
    draft.setDestination(QStringLiteral("/out"));

    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    QVERIFY2(themeComponent.isReady(), qPrintable(themeComponent.errorString()));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY2(theme != nullptr, qPrintable(themeComponent.errorString()));

    // The picker chooses the part.
    QQmlComponent pickerComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/drawing/DrawingComponentPicker.qml")));
    QVERIFY2(pickerComponent.isReady(), qPrintable(pickerComponent.errorString()));
    std::unique_ptr<QObject> pickerObject(pickerComponent.createWithInitialProperties({
        {QStringLiteral("draft"), QVariant::fromValue(static_cast<QObject*>(&draft))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("width"), 300},
        {QStringLiteral("height"), 400},
    }));
    QVERIFY2(pickerObject != nullptr, qPrintable(pickerComponent.errorString()));
    auto* picker = qobject_cast<QQuickItem*>(pickerObject.get());
    QVERIFY(picker != nullptr);

    QQuickWindow window;
    window.resize(360, 760);
    picker->setParentItem(window.contentItem());

    // The setup panel chooses the view and adds to the queue. The controller resolves
    // standard views, so it stands in as the view resolver.
    loupe::app::ApplicationController controller;
    QQmlComponent setupComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/drawing/DrawingSetupPanel.qml")));
    QVERIFY2(setupComponent.isReady(), qPrintable(setupComponent.errorString()));
    std::unique_ptr<QObject> setupObject(setupComponent.createWithInitialProperties({
        {QStringLiteral("draft"), QVariant::fromValue(static_cast<QObject*>(&draft))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("viewResolver"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("width"), 340},
    }));
    QVERIFY2(setupObject != nullptr, qPrintable(setupComponent.errorString()));
    auto* setup = qobject_cast<QQuickItem*>(setupObject.get());
    QVERIFY(setup != nullptr);
    setup->setParentItem(window.contentItem());
    setup->setY(410);

    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    auto* partRow = findItemByObjectName(window.contentItem(), QStringLiteral("drawingComponentRow-plate"));
    QVERIFY(partRow != nullptr);
    const auto partCenter = partRow->mapToScene(QPointF(partRow->width() / 2.0, 16.0));
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, partCenter.toPoint());
    QTRY_COMPARE(draft.candidateNodeId(), QStringLiteral("plate"));

    // The add action now lives in the workspace beside the review action, not in this panel,
    // and the workspace needs a live 3D viewport that the offscreen platform cannot give us.
    // So the button's own binding is asserted instead: it is enabled on candidateValid, and
    // nothing can be queued before a view is chosen.
    QVERIFY(!draft.candidateValid());

    auto* topButton = findItemByObjectName(window.contentItem(), QStringLiteral("drawingStandardView-Top"));
    auto* frontButton = findItemByObjectName(window.contentItem(), QStringLiteral("drawingStandardView-Front"));
    QVERIFY(topButton != nullptr);
    QVERIFY(frontButton != nullptr);

    const auto clickCentre = [&window](QQuickItem* item) {
        const auto centre = item->mapToScene(QPointF(item->width() / 2.0, item->height() / 2.0));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centre.toPoint());
    };

    // Views are still chosen by real clicks on the real panel; only the add itself is invoked
    // directly, since its button is in the workspace.
    clickCentre(topButton);
    QTRY_COMPARE(draft.candidateViewLabel(), QStringLiteral("Top"));
    QVERIFY(draft.candidateValid());
    QVERIFY(!draft.addCandidateToQueue().isEmpty());
    QTRY_COMPARE(draft.queueCount(), 1);

    clickCentre(frontButton);
    QTRY_COMPARE(draft.candidateViewLabel(), QStringLiteral("Front"));
    QVERIFY(!draft.addCandidateToQueue().isEmpty());
    QTRY_COMPARE(draft.queueCount(), 2);

    // Two rows for one part, with different views and non-colliding filenames.
    QCOMPARE(draft.drawingCountForNode(QStringLiteral("plate")), 2);
    QCOMPARE(draft.planRows().size(), 2);
    const auto firstPath = draft.planRows().at(0).toMap().value(QStringLiteral("path")).toString();
    const auto secondPath = draft.planRows().at(1).toMap().value(QStringLiteral("path")).toString();
    QVERIFY(firstPath != secondPath);
    QVERIFY(draft.planError().isEmpty());
}

namespace {

// Collects QML warnings so a test can assert a specific one is absent.
//
// Needed because the defect this guards against is invisible by construction: a call to a
// non-Q_INVOKABLE method fails as a caught QML TypeError. Nothing crashes, nothing returns
// an error, and the only evidence is a warning on stderr that no assertion was reading.
QStringList g_capturedMessages;
QtMessageHandler g_previousHandler = nullptr;

void capturingMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    g_capturedMessages.append(message);
    if (g_previousHandler) g_previousHandler(type, context, message);
}

} // namespace

void QmlSmokeTest::inspectTreeStaysWithinItsRowsWhenTheyShrink()
{
    loupe::app::ApplicationController controller;
    auto* treeModel = qobject_cast<loupe::app::models::AssemblyTreeModel*>(
        controller.property("assemblyTree").value<QObject*>());
    QVERIFY(treeModel != nullptr);
    // Two sub-assemblies of 60 parts, far more than fit.
    std::vector<loupe::app::models::AssemblyTreeModel::SnapshotNode> nodes{{QStringLiteral("root"), {}, QStringLiteral("assembly"), QStringLiteral("Housing"), 1}};
    for (const auto& sub : {QStringLiteral("s1"), QStringLiteral("s2")}) {
        nodes.push_back({sub, QStringLiteral("root"), QStringLiteral("assembly"), sub, 1});
        for (int part = 0; part < 60; ++part) {
            const auto id = sub + QStringLiteral("p%1").arg(part);
            nodes.push_back({id, sub, QStringLiteral("part"), id, 1});
        }
    }
    treeModel->replaceSnapshot(nodes);
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY(theme != nullptr);
    QQmlComponent workspaceComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/InspectWorkspace.qml")));
    QVERIFY2(workspaceComponent.isReady(), qPrintable(workspaceComponent.errorString()));
    std::unique_ptr<QObject> workspaceObject(workspaceComponent.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("width"), 900},
        {QStringLiteral("height"), 600},
    }));
    QVERIFY2(workspaceObject != nullptr, qPrintable(workspaceComponent.errorString()));
    auto* workspace = qobject_cast<QQuickItem*>(workspaceObject.get());
    QQuickWindow window;
    window.resize(900, 600);
    workspace->setParentItem(window.contentItem());
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    auto* tree = findItemByObjectName(window.contentItem(), QStringLiteral("assemblyTree"));
    QVERIFY(tree != nullptr);
    const auto number = [&](const char* name) { return tree->property(name).toReal(); };
    const auto scrollToEnd = [&] {
        QMetaObject::invokeMethod(tree, "expandRecursively");
        QTRY_COMPARE_WITH_TIMEOUT(tree->property("rows").toInt(), 123, 3000);
        QTest::qWait(50);
        tree->setProperty("contentY", number("originY") + number("contentHeight") - tree->height());
        QTest::qWait(50);
        QVERIFY(number("contentY") > number("originY") + 1000);
    };

    scrollToEnd();
    QVERIFY(QMetaObject::invokeMethod(tree, "collapseToTopLevel"));
    QTRY_COMPARE_WITH_TIMEOUT(tree->property("rows").toInt(), 3, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(number("contentY") - number("originY")) < 0.5, 3000);

    // One node collapsed by its chevron: back only as far as the last row.
    scrollToEnd();
    QVERIFY(QMetaObject::invokeMethod(tree, "collapse", Q_ARG(int, 62)));
    QTRY_COMPARE_WITH_TIMEOUT(tree->property("rows").toInt(), 63, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(number("contentY") - (number("originY") + number("contentHeight") - tree->height())) < 1.0, 3000);
    QVERIFY(number("contentY") > number("originY") + 100);
}

void QmlSmokeTest::inspectTreeRenamesAndDragsRows()
{
    loupe::app::ApplicationController controller;
    auto& editor = controller.assemblyEditor();
    // Kinds as in domain::NodeKind: 0 the top, 1 a definition, 2 a component, 3 a sub-assembly.
    const auto node = [](const char* id, const char* parent, int kind, const char* name, const char* role, const char* definition) {
        return QJsonObject{{QStringLiteral("id"), QLatin1String(id)}, {QStringLiteral("parentId"), QLatin1String(parent)},
                           {QStringLiteral("kind"), kind}, {QStringLiteral("name"), QLatin1String(name)},
                           {QStringLiteral("componentPath"), QLatin1String(role)},
                           {QStringLiteral("definitionId"), kind == static_cast<int>(loupe::domain::NodeKind::Occurrence) ? QLatin1String(definition) : QLatin1String()},
                           {QStringLiteral("assemblyDefinition"), kind == static_cast<int>(loupe::domain::NodeKind::Occurrence) ? QLatin1String() : QLatin1String(definition)}};
    };
    using Kind = loupe::domain::NodeKind;
    const QJsonArray nodes{node("root", "", static_cast<int>(Kind::Root), "Machine", "r", "R"),
                           node("p1", "root", static_cast<int>(Kind::Occurrence), "Plate", "r1", "P"),
                           node("p2", "root", static_cast<int>(Kind::Occurrence), "Screw", "r2", "S"),
                           node("sub", "root", static_cast<int>(Kind::Subassembly), "Carriage", "r3", "C"),
                           node("p3", "sub", static_cast<int>(Kind::Occurrence), "Screw", "c1", "S"),
                           node("p4", "sub", static_cast<int>(Kind::Occurrence), "Rail", "c2", "L")};
    editor.open(QJsonDocument(QJsonObject{{QStringLiteral("nodes"), nodes}}).toJson(), {});
    emit editor.treeChanged();

    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY(theme != nullptr);
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/InspectWorkspace.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("width"), 900},
        {QStringLiteral("height"), 600},
    }));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* workspace = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(900, 600);
    workspace->setParentItem(window.contentItem());
    window.show();
    window.requestActivate();
    QTRY_VERIFY_WITH_TIMEOUT(window.isActive(), 3000);
    const auto row = [&](const QString& id) { return findItemByObjectName(window.contentItem(), QStringLiteral("treeRow-") + id); };
    const auto at = [&](const QString& id, double down) {
        auto* item = row(id);
        return item ? item->mapToScene(QPointF(item->width() * 0.3, item->height() * down)).toPoint() : QPoint(-1, -1);
    };
    QTRY_VERIFY_WITH_TIMEOUT(row(QStringLiteral("p4")) != nullptr, 3000);
    QTest::qWait(100);

    // Double-click: the part's name, in the row; both screws are renamed, and it says so.
    QTest::mouseDClick(&window, Qt::LeftButton, Qt::NoModifier, at(QStringLiteral("p2"), 0.5));
    const auto field = [&] { return findItemByObjectName(window.contentItem(), QStringLiteral("treeRenameField")); };
    QTRY_VERIFY_WITH_TIMEOUT(field() != nullptr && field()->hasActiveFocus(), 3000);
    QCOMPARE(field()->property("text").toString(), QStringLiteral("Screw"));
    QVERIFY(findItemByObjectName(window.contentItem(), QStringLiteral("renameScopeLabel"))->property("text").toString().contains(QStringLiteral("all 2")));
    for (const auto key : {Qt::Key_M, Qt::Key_3}) QTest::keyClick(&window, key);
    QTest::keyClick(&window, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(editor.displayName(QStringLiteral("p3")), QStringLiteral("m3"), 3000);
    QCOMPARE(row(QStringLiteral("p2"))->property("name").toString(), QStringLiteral("m3"));
    QTRY_VERIFY(field() == nullptr);

    // F2, then Esc: as it was. An empty name is not taken.
    controller.selectNode(QStringLiteral("p1"), false);
    QTest::keyClick(&window, Qt::Key_F2);
    QTRY_VERIFY_WITH_TIMEOUT(field() != nullptr && field()->hasActiveFocus(), 3000);
    QTest::keyClick(&window, Qt::Key_X);
    QTest::keyClick(&window, Qt::Key_Escape);
    QTRY_VERIFY(field() == nullptr);
    QCOMPARE(editor.displayName(QStringLiteral("p1")), QStringLiteral("Plate"));

    const auto drag = [&](const QString& from, const QString& to, double down, const QString& side, int sideways = 0) {
        const auto start = at(from, 0.5);
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, start);
        const auto end = at(to, down) + QPoint(sideways, 0);
        for (int step = 1; step <= 8; ++step) {
            QTest::mouseMove(&window, start + (end - start) * step / 8);
            QTest::qWait(15);
        }
        const auto target = object->property("dropTarget").value<QJSValue>().toVariant().toMap();
        const auto shown = target.value(QStringLiteral("side")).toString();
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, end);
        QTest::qWait(80);
        if (shown != side) qWarning() << from << to << "showed" << shown << "expected" << side;
        return shown == side;
    };
    // The rows on screen, top to bottom, are the tree's.
    const auto rowsMatch = [&] {
        QStringList expected;
        const std::function<void(const QString&)> visit = [&](const QString& id) {
            for (const auto& child : editor.edits().childrenOf(id)) { expected.append(child); visit(child); }
        };
        visit(QString{});
        auto* view = findItemByObjectName(window.contentItem(), QStringLiteral("assemblyTree"));
        for (int index = 0; index < expected.size(); ++index) {
            auto* item = row(expected.at(index));
            const auto held = view->property("model").value<QAbstractItemModel*>();
            if (!item || !held || std::abs(item->y() - index * item->height()) > 0.5) {
                qWarning() << "row" << index << "should be" << expected.at(index) << (item ? item->y() : -1.0);
                return false;
            }
        }
        return view->property("rows").toInt() == expected.size();
    };
    const auto children = [&](const char* id) { return editor.edits().childrenOf(QLatin1String(id)).join(QLatin1Char(',')); };
    // Onto the sub-assembly's middle: into it. The two selected rows go together.
    controller.selectNodes({QStringLiteral("p1"), QStringLiteral("p2")}, QStringLiteral("p1"), false);
    QTest::qWait(50);
    QVERIFY(drag(QStringLiteral("p1"), QStringLiteral("sub"), 0.5, QStringLiteral("into")));
    QCOMPARE(children("root"), QStringLiteral("sub"));
    QCOMPARE(children("sub"), QStringLiteral("p3,p4,p1,p2"));
    QTRY_VERIFY_WITH_TIMEOUT(rowsMatch(), 1000);
    // Between rows: a new order.
    controller.selectNode(QStringLiteral("p2"), false);
    QTest::qWait(50);
    QVERIFY(drag(QStringLiteral("p2"), QStringLiteral("p3"), 0.2, QStringLiteral("before")));
    QCOMPARE(children("sub"), QStringLiteral("p2,p3,p4,p1"));
    // A sub-assembly cannot go into itself: nothing is offered, nothing moves.
    QVERIFY(drag(QStringLiteral("sub"), QStringLiteral("p4"), 0.8, QString{}));
    QCOMPARE(children("sub"), QStringLiteral("p2,p3,p4,p1"));
    QVERIFY(findItemByObjectName(window.contentItem(), QStringLiteral("treeEditedRow"))->isVisible());
    // The datum is asked for from the View menu, not the toolbar.
    QVERIFY(findItemByObjectName(window.contentItem(), QStringLiteral("dock-measure")) != nullptr);
    QVERIFY(findItemByObjectName(window.contentItem(), QStringLiteral("dock-datum")) == nullptr);
    controller.requestDatum();
    QCOMPARE(object->property("activeTask").toString(), QStringLiteral("datum"));
    QVERIFY(object->property("taskPanelVisible").toBool());
    controller.requestDatum();
    QVERIFY(!object->property("taskPanelVisible").toBool());

    // A closed branch stays closed when the tree changes.
    auto* tree = findItemByObjectName(window.contentItem(), QStringLiteral("assemblyTree"));
    QVERIFY(QMetaObject::invokeMethod(tree, "collapse", Q_ARG(int, 1)));
    QTRY_COMPARE(tree->property("rows").toInt(), 2);
    QVERIFY(controller.undoEdit());
    QTest::qWait(80);
    QCOMPARE(tree->property("rows").toInt(), 2);

    // Grouped, and at once ready to be named.
    controller.selectNodes({QStringLiteral("p3"), QStringLiteral("p4")}, QStringLiteral("p3"), false);
    QVERIFY(QMetaObject::invokeMethod(object.get(), "groupSelected"));
    QTRY_VERIFY_WITH_TIMEOUT(field() != nullptr && field()->hasActiveFocus(), 3000);
    QCOMPARE(field()->property("text").toString(), QStringLiteral("New sub-assembly"));
    QTest::keyClick(&window, Qt::Key_R);
    QTest::keyClick(&window, Qt::Key_Return);
    const auto group = editor.edits().childrenOf(QStringLiteral("sub")).constFirst();
    QTRY_COMPARE_WITH_TIMEOUT(editor.displayName(group), QStringLiteral("r"), 3000);
    QCOMPARE(editor.edits().childrenOf(group).join(QLatin1Char(',')), QStringLiteral("p3,p4"));

    // The gap at the end of a sub-assembly belongs to several levels: sideways picks one.
    // root > sub > (group > p3, p4), p1, p2 to begin with.
    QCOMPARE(children("sub"), group + QStringLiteral(",p1,p2"));
    QTRY_VERIFY_WITH_TIMEOUT(rowsMatch(), 1000);
    const auto alone = [&](const char* id) { controller.selectNode(QLatin1String(id), false); QTest::qWait(50); };
    alone("p2");
    QVERIFY(drag(QStringLiteral("p2"), QStringLiteral("p2"), 0.9, QStringLiteral("after"), -20));
    QCOMPARE(children("root"), QStringLiteral("sub,p2"));
    QCOMPARE(children("sub"), group + QStringLiteral(",p1"));
    QTRY_VERIFY_WITH_TIMEOUT(rowsMatch(), 1000);
    QVERIFY(drag(QStringLiteral("p2"), QStringLiteral("p1"), 0.9, QStringLiteral("after"), 20));
    QCOMPARE(children("sub"), group + QStringLiteral(",p1,p2"));
    QTRY_VERIFY_WITH_TIMEOUT(rowsMatch(), 1000);
    // Straight down, a row keeps its level: after the group, not in it.
    QVERIFY(drag(QStringLiteral("p2"), QStringLiteral("p4"), 0.9, QStringLiteral("after")));
    QCOMPARE(children("sub"), group + QStringLiteral(",p2,p1"));
    QTRY_VERIFY_WITH_TIMEOUT(rowsMatch(), 1000);
    QVERIFY(drag(QStringLiteral("p1"), QStringLiteral("p4"), 0.9, QStringLiteral("after"), 24));
    QCOMPARE(editor.edits().childrenOf(group).join(QLatin1Char(',')), QStringLiteral("p3,p4,p1"));

    // While dragging: the line at its level, what it goes into outlined, and words for it.
    alone("p2");
    const auto from = at(QStringLiteral("p2"), 0.5);
    const auto to = at(QStringLiteral("p3"), 0.9);
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, from);
    for (int step = 1; step <= 8; ++step) {
        QTest::mouseMove(&window, from + (to - from) * step / 8);
        QTest::qWait(15);
    }
    auto* line = findItemByObjectName(window.contentItem(), QStringLiteral("treeDropLine"));
    QVERIFY(line && line->isVisible());
    QCOMPARE(line->property("level").toInt(), 3);
    QCOMPARE(findItemByObjectName(window.contentItem(), QStringLiteral("treeDropText"))->property("text").toString(), QStringLiteral("Into r"));
    QVERIFY(findItemByObjectName(row(group), QStringLiteral("treeReceivingRow")) != nullptr);
    // Esc: nothing moves, though the button is let go over a place to drop.
    const auto before = children("sub");
    QTest::keyClick(&window, Qt::Key_Escape);
    QVERIFY(!line->isVisible());
    QTest::mouseMove(&window, to + QPoint(2, 0));
    QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, to);
    QTest::qWait(50);
    QCOMPARE(children("sub"), before);
    // Into a closed one: it opens to show what arrived.
    QVERIFY(QMetaObject::invokeMethod(tree, "collapse", Q_ARG(int, 2)));
    QTest::qWait(50);
    QVERIFY(drag(QStringLiteral("p2"), group, 0.5, QStringLiteral("into")));
    QCOMPARE(editor.edits().childrenOf(group).join(QLatin1Char(',')), QStringLiteral("p3,p4,p1,p2"));
    QTRY_VERIFY_WITH_TIMEOUT(row(QStringLiteral("p2")) != nullptr && tree->property("rows").toInt() == 7, 3000);
}

// One selector for every tool: the model's system or the selected part's, clicked on the model.
void QmlSmokeTest::theCoordinateSystemIsPickedOnTheModel()
{
    loupe::app::ApplicationController controller;
    auto& editor = controller.assemblyEditor();
    using Kind = loupe::domain::NodeKind;
    // The bracket is modelled at its own origin and placed at (30, 0, 0), a quarter turn about Z.
    const QJsonArray nodes{
        QJsonObject{{QStringLiteral("id"), QStringLiteral("root")}, {QStringLiteral("parentId"), QString{}}, {QStringLiteral("kind"), static_cast<int>(Kind::Root)},
                    {QStringLiteral("name"), QStringLiteral("Machine")}},
        QJsonObject{{QStringLiteral("id"), QStringLiteral("bracket")}, {QStringLiteral("parentId"), QStringLiteral("root")}, {QStringLiteral("kind"), static_cast<int>(Kind::Occurrence)},
                    {QStringLiteral("name"), QStringLiteral("Bracket")}, {QStringLiteral("definitionId"), QStringLiteral("B")},
                    {QStringLiteral("placement"), QJsonArray{0, -1, 0, 30, 1, 0, 0, 0, 0, 0, 1, 0}}}};
    editor.open(QJsonDocument(QJsonObject{{QStringLiteral("nodes"), nodes}}).toJson(), {});
    emit editor.treeChanged();

    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(800, 600);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(800, 600));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    const auto box = [&](const char* id, const float x) {
        QStringList corners;
        for (const auto& [u, v, w] : {std::tuple{-5, -5, -5}, {5, -5, -5}, {5, 5, -5}, {-5, 5, -5}, {-5, -5, 5}, {5, -5, 5}, {5, 5, 5}, {-5, 5, 5}})
            corners.append(QStringLiteral("%1,%2,%3").arg(u + x).arg(v).arg(w));
        const auto mesh = QStringLiteral("{\"vertices\":[%1],\"indices\":[0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7]}")
                              .arg(corners.join(QLatin1Char(',')));
        QMetaObject::invokeMethod(&controller, "meshReady", Q_ARG(QString, QLatin1String(id)), Q_ARG(QString, QLatin1String(id) + QStringLiteral(":0")),
                                  Q_ARG(QString, QStringLiteral("#67d5c0")), Q_ARG(QByteArray, mesh.toUtf8()));
    };
    box("bracket", 30);
    box("other", 0);
    const auto evaluate = [&](const QString& code) { return QQmlExpression(qmlContext(viewport), viewport, code).evaluate(); };
    evaluate(QStringLiteral("fitCamera()"));
    QTest::qWait(300);
    auto* system = findItemByObjectName(viewport, QStringLiteral("coordinateSystem"));
    QVERIFY(system != nullptr);
    // Nothing over the model until a tool asks for a plane, an axis or a point.
    QVERIFY(!system->property("shown").toBool());
    viewport->setProperty("sectionToolActive", true);
    QTRY_VERIFY(system->property("shown").toBool());
    QCOMPARE(system->property("source").toString(), QStringLiteral("model"));

    // Where a plane's square (by the axis square to it) or an arrow is on screen.
    const auto spot = [&](const QString& offset) {
        const auto at = evaluate(QStringLiteral("(function() { const s = systemOverlay, f = s.frame; const p = view.mapFrom3DScene(s.anchor.plus((%1).times(s.length)));"
                                                " return Qt.point(p.x, p.y) })()").arg(offset)).toPointF();
        return viewport->mapToScene(at).toPoint();
    };
    const auto click = [&](const QPoint& at) {
        QTest::mouseMove(&window, at);
        QTest::qWait(30);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, at);
        QTest::qWait(30);
    };
    auto* section = qobject_cast<loupe::app::tools::SectionController*>(controller.sectionController());
    section->setEnabled(true);
    QTest::mouseMove(&window, spot(QStringLiteral("f.y.plus(f.z).times(0.5)")));
    QTRY_VERIFY(findItemByObjectName(viewport, QStringLiteral("coordinateSystemHint"))->isVisible());
    click(spot(QStringLiteral("f.y.plus(f.z).times(0.5)")));
    QCOMPARE(section->axisName(), QStringLiteral("X"));
    QVERIFY(!section->usingSelectedPlane());
    QCOMPARE(viewport->property("systemSectionPlane").toInt(), 0);
    // A click on the system selects nothing behind it.
    QVERIFY(controller.selectedNodeIds().isEmpty());
    // Chosen, it is out of the way of the cut, until the tool shows it again.
    QVERIFY(!system->property("shown").toBool());
    QCOMPARE(viewport->property("systemSectionPlane").toInt(), 0);
    section->setPosition(1);
    QVERIFY(!system->property("shown").toBool());
    viewport->setProperty("sectionSystemShown", true);
    QTRY_VERIFY(system->property("shown").toBool());

    // The part selected: its own system, where the part is.
    controller.selectNode(QStringLiteral("bracket"), false);
    QTRY_COMPARE(system->property("source").toString(), QStringLiteral("part"));
    QCOMPARE(system->property("name").toString(), QStringLiteral("Bracket"));
    QVERIFY((system->property("anchor").value<QVector3D>() - QVector3D(30, 0, 0)).length() < 1e-3F);
    click(spot(QStringLiteral("f.x.times(0.9)")));
    QVERIFY(section->usingSelectedPlane());
    // Its X runs along the model's Y.
    QVERIFY((section->effectiveNormal() - QVector3D(0, 1, 0)).length() < 1e-4F);
    QCOMPARE(section->planeLabel(), QStringLiteral("Bracket, YZ plane"));
    QCOMPARE(viewport->property("systemSectionPlane").toInt(), 0);
    // Picked by hand, the model's; another selection goes back to following it.
    system->setProperty("choice", QStringLiteral("model"));
    QCOMPARE(system->property("source").toString(), QStringLiteral("model"));
    controller.selectNode(QString{}, false);
    controller.selectNode(QStringLiteral("bracket"), false);
    QCOMPARE(system->property("source").toString(), QStringLiteral("part"));

    // The same for the datum: an arrow for an axis, the origin for the origin, or all of it.
    QVERIFY(!system->property("shown").toBool());
    section->setEnabled(false);
    QVERIFY(system->property("shown").toBool());
    viewport->setProperty("sectionToolActive", false);
    viewport->setProperty("datumToolActive", true);
    evaluate(QStringLiteral("beginDatumPick('datumAxis', 'x', '')"));
    QTRY_VERIFY(system->property("shown").toBool());
    click(spot(QStringLiteral("f.x.times(0.9)")));
    QVERIFY((editor.datumX() - QVector3D(0, 1, 0)).length() < 1e-4F);
    evaluate(QStringLiteral("beginDatumPick('datumOrigin')"));
    click(spot(QStringLiteral("f.x.times(0)")));
    QCOMPARE(editor.datumOrigin(), QVector3D(30, 0, 0));
    editor.clearDatum();
    evaluate(QStringLiteral("matchDatumToSystem()"));
    QCOMPARE(editor.datumOrigin(), QVector3D(30, 0, 0));
    QVERIFY((editor.datumX() - QVector3D(0, 1, 0)).length() < 1e-4F);
    QVERIFY(editor.undo());
    QVERIFY(!editor.datumSet());

    // And for measuring: from the part's origin to the model's.
    viewport->setProperty("datumToolActive", false);
    viewport->setProperty("measurementActive", true);
    QVERIFY(!system->property("shown").toBool());
    viewport->setProperty("measureFromSystem", true);
    auto* measurement = controller.measurementController();
    QVERIFY(QMetaObject::invokeMethod(measurement, "setModeName", Q_ARG(QString, QStringLiteral("point"))));
    QTRY_VERIFY(system->property("shown").toBool());
    click(spot(QStringLiteral("f.x.times(0)")));
    system->setProperty("choice", QStringLiteral("model"));
    click(spot(QStringLiteral("f.x.times(0)")));
    QVERIFY2(measurement->property("resultText").toString().contains(QStringLiteral("30")), qPrintable(measurement->property("resultText").toString()));
}

void QmlSmokeTest::theDatumIsPickedOnAFaceAndTyped()
{
    loupe::app::ApplicationController controller;
    auto& editor = controller.assemblyEditor();
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/DatumPanel.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> panel(component.createWithInitialProperties({
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("taskController"), QVariant::fromValue(static_cast<QObject*>(&editor))},
        {QStringLiteral("documentController"), QVariant::fromValue(static_cast<QObject*>(&controller))}}));
    QVERIFY2(panel != nullptr, qPrintable(component.errorString()));
    auto* panelItem = qobject_cast<QQuickItem*>(panel.get());
    const auto type = [&](const char* name, const QString& text) {
        auto* field = findItemByObjectName(panelItem, QLatin1String(name));
        if (!field) return QStringLiteral("no field");
        field->setProperty("text", text);
        QMetaObject::invokeMethod(field, "editingFinished");
        return field->property("text").toString();
    };
    QVERIFY(!editor.datumSet());
    QCOMPARE(type("datumOriginField1", QStringLiteral("12.5")), QStringLiteral("12.5"));
    QCOMPARE(editor.datumOrigin(), QVector3D(0, 12.5F, 0));
    // Not a number: back to what it was.
    QCOMPARE(type("datumOriginField1", QStringLiteral("abc")), QStringLiteral("12.5"));
    QCOMPARE(type("datumAngleField2", QStringLiteral("90")), QStringLiteral("90"));
    QVERIFY(findItemByObjectName(panelItem, QStringLiteral("datumSummary"))->property("text").toString().contains(QStringLiteral("after turning")));
    QVERIFY(QMetaObject::invokeMethod(findItemByObjectName(panelItem, QStringLiteral("datumClear")), "clicked"));
    QVERIFY(!editor.datumSet());
    QVERIFY(QMetaObject::invokeMethod(panel.get(), "useMethod", Q_ARG(QVariant, 2)));
    QVERIFY(QMetaObject::invokeMethod(findItemByObjectName(panelItem, QStringLiteral("datumTurn-x-minus")), "clicked"));
    QCOMPARE(editor.datumZ(), QVector3D(0, 1, 0));
    // X, then Z reversed about it.
    QVERIFY(QMetaObject::invokeMethod(panel.get(), "useMethod", Q_ARG(QVariant, 1)));
    QVERIFY(QMetaObject::invokeMethod(findItemByObjectName(panelItem, QStringLiteral("datumPickFirstReverse")), "clicked"));
    QCOMPARE(editor.datumZ(), QVector3D(0, -1, 0));
    QCOMPARE(editor.datumX(), QVector3D(1, 0, 0));
    editor.clearDatum();

    // On the model: the XY plane on a tilted face, then the origin on it.
    QQmlComponent viewportComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/StepViewport.qml")));
    QVERIFY2(viewportComponent.isReady(), qPrintable(viewportComponent.errorString()));
    std::unique_ptr<QObject> object(viewportComponent.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("explodedLayoutEnabled"), true},
        {QStringLiteral("datumToolActive"), true}}));
    QVERIFY2(object != nullptr, qPrintable(viewportComponent.errorString()));
    auto* viewport = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(600, 600);
    viewport->setParentItem(window.contentItem());
    viewport->setSize(QSizeF(600, 600));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    loupe::protocol::MeshPayload mesh;
    mesh.requestId = 1;
    mesh.nodeId = mesh.definitionId = QStringLiteral("tilted");
    mesh.segmentKey = QStringLiteral("tilted:0");
    for (const auto& [u, v] : {std::pair{-10.0F, -10.0F}, {10.0F, -10.0F}, {10.0F, 10.0F}, {-10.0F, 10.0F}}) {
        mesh.vertices << u << 0.8F * v << 0.6F * v;
        mesh.normals << 0.0F << -0.6F << 0.8F;
    }
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.topology = {{5, loupe::protocol::TopologyKind::Face, 0, 6, 400.0F, 0.0F}};
    QVERIFY(QMetaObject::invokeMethod(&controller, "meshReady", Q_ARG(QString, mesh.nodeId), Q_ARG(QString, mesh.segmentKey),
                                      Q_ARG(QString, QString{}), Q_ARG(QByteArray, loupe::protocol::encodeGeometry(mesh))));
    QVERIFY(QMetaObject::invokeMethod(viewport, "fitCamera"));
    QTest::qWait(300);
    panel->setProperty("viewport", QVariant::fromValue(viewport));
    QVERIFY(QMetaObject::invokeMethod(findItemByObjectName(panelItem, QStringLiteral("datumPickFirst")), "clicked"));
    QVERIFY(viewport->property("pickingPivot").toBool());
    QCOMPARE(viewport->property("pivotPickPurpose").toString(), QStringLiteral("datumPlane"));
    // Hovering shows the datum it would give; nothing is set yet.
    QTest::mouseMove(&window, QPoint(300, 290));
    const auto shownZ = [&] { return viewport->property("datumFrame").value<QJSValue>().property(QStringLiteral("z")).toVariant().value<QVector3D>(); };
    QTRY_VERIFY_WITH_TIMEOUT((shownZ() - QVector3D(0, -0.6F, 0.8F)).length() < 1e-3F, 3000);
    QVERIFY(!editor.datumSet());
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(300, 290));
    // On to the axis in the plane.
    QTRY_COMPARE_WITH_TIMEOUT(viewport->property("pivotPickPurpose").toString(), QStringLiteral("datumAxis"), 3000);
    QCOMPARE(viewport->property("datumPickAxis").toString(), QStringLiteral("x"));
    QCOMPARE(viewport->property("datumPickKept").toString(), QStringLiteral("z"));
    // The face again: its normal is Z itself, so it cannot be X.
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(310, 290));
    QVERIFY(viewport->property("pickingPivot").toBool());
    QVERIFY(QMetaObject::invokeMethod(viewport, "cancelPivotPick"));
    QVERIFY2((editor.datumZ() - QVector3D(0, -0.6F, 0.8F)).length() < 1e-3F,
             qPrintable(QStringLiteral("%1 %2 %3").arg(editor.datumZ().x()).arg(editor.datumZ().y()).arg(editor.datumZ().z())));
    QVERIFY(QMetaObject::invokeMethod(findItemByObjectName(panelItem, QStringLiteral("datumPickOrigin")), "clicked"));
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(320, 290));
    QTRY_VERIFY_WITH_TIMEOUT(!editor.datumOrigin().isNull(), 3000);
    QVERIFY(QMetaObject::invokeMethod(viewport, "cancelPivotPick"));
    const auto origin = editor.datumOrigin();
    QVERIFY(!origin.isNull());
    QVERIFY(std::abs(QVector3D::dotProduct(origin, QVector3D(0, -0.6F, 0.8F))) < 1e-2F);
    QVERIFY(controller.selectedNodeIds().isEmpty());
    // Rotate: the rings turn the datum about its own axes, 90 degrees held as 90, one undo step.
    QVERIFY(QMetaObject::invokeMethod(panel.get(), "useMethod", Q_ARG(QVariant, 2)));
    QVERIFY(viewport->property("datumHandlesShown").toBool());
    const auto evaluate = [&](const QString& code) { return QQmlExpression(qmlContext(viewport), viewport, code).evaluate(); };
    const auto heldZ = editor.datumZ();
    const auto heldX = editor.datumX();
    evaluate(QStringLiteral("beginHandleDrag({kind: 'rotate', axis: 2}, 0, 0); handleDrag.mode = 'tangent'; handleDrag.tangentX = 10; handleDrag.tangentY = 0"));
    // 10 px is a fifth of a radian: 78 px is 89.4 degrees.
    evaluate(QStringLiteral("updateHandleDrag(78, 0, false)"));
    QCOMPARE(editor.datumX(), heldX);
    evaluate(QStringLiteral("endHandleDrag(true)"));
    QVERIFY((editor.datumX() - QVector3D::crossProduct(heldZ, heldX)).length() < 1e-4F);
    QVERIFY((editor.datumZ() - heldZ).length() < 1e-4F);
    QVERIFY(editor.undo());
    QCOMPARE(editor.datumX(), heldX);
    QVERIFY(QMetaObject::invokeMethod(panel.get(), "useMethod", Q_ARG(QVariant, 0)));
    // An edit of the tree keeps the model on screen; another file takes it away.
    const auto models = [&] {
        QQmlExpression count(qmlContext(viewport), viewport, QStringLiteral("Object.keys(modelByNode).length"));
        return count.evaluate().toInt();
    };
    QCOMPARE(models(), 1);
    emit controller.treeEdited();
    QCOMPARE(models(), 1);
    // Closing the panel ends a pick that is still on.
    QVERIFY(QMetaObject::invokeMethod(findItemByObjectName(panelItem, QStringLiteral("datumPickSecond")), "clicked"));
    QVERIFY(viewport->property("pickingPivot").toBool());
    viewport->setProperty("datumToolActive", false);
    QVERIFY(!viewport->property("pickingPivot").toBool());
    emit controller.snapshotChanged();
    QCOMPARE(models(), 0);
}

void QmlSmokeTest::inspectTreeTakesModifierClicksAndShiftRanges()
{
    loupe::app::ApplicationController controller;
    auto* treeModel = qobject_cast<loupe::app::models::AssemblyTreeModel*>(
        controller.property("assemblyTree").value<QObject*>());
    QVERIFY(treeModel != nullptr);
    treeModel->replaceSnapshot({
        {QStringLiteral("root"), {}, QStringLiteral("assembly"), QStringLiteral("Housing"), 1},
        {QStringLiteral("p1"), QStringLiteral("root"), QStringLiteral("part"), QStringLiteral("One"), 1},
        {QStringLiteral("p2"), QStringLiteral("root"), QStringLiteral("part"), QStringLiteral("Two"), 1},
        {QStringLiteral("p3"), QStringLiteral("root"), QStringLiteral("part"), QStringLiteral("Three"), 1},
        {QStringLiteral("p4"), QStringLiteral("root"), QStringLiteral("part"), QStringLiteral("Four"), 1},
    });
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY(theme != nullptr);
    QQmlComponent workspaceComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/InspectWorkspace.qml")));
    QVERIFY2(workspaceComponent.isReady(), qPrintable(workspaceComponent.errorString()));
    std::unique_ptr<QObject> workspaceObject(workspaceComponent.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("width"), 900},
        {QStringLiteral("height"), 600},
    }));
    QVERIFY2(workspaceObject != nullptr, qPrintable(workspaceComponent.errorString()));
    auto* workspace = qobject_cast<QQuickItem*>(workspaceObject.get());
    QQuickWindow window;
    window.resize(900, 600);
    workspace->setParentItem(window.contentItem());
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    const auto rowCentre = [&](const char* id) {
        auto* row = findItemByObjectName(window.contentItem(), QStringLiteral("treeRow-") + QLatin1String(id));
        return row ? row->mapToScene(QPointF(row->width() * 0.3, row->height() / 2)).toPoint() : QPoint(-1, -1);
    };
    QTRY_VERIFY_WITH_TIMEOUT(rowCentre("p4").x() >= 0, 3000);
    const auto click = [&](const char* id, Qt::KeyboardModifiers modifiers) {
        QTest::mouseClick(&window, Qt::LeftButton, modifiers, rowCentre(id));
        QTest::qWait(50);
    };
    const auto selected = [&] { auto ids = controller.selectedNodeIds(); ids.sort(); return ids.join(QLatin1Char(',')); };

    click("p1", Qt::NoModifier);
    QCOMPARE(selected(), QStringLiteral("p1"));
    // ⌘ (Qt's Control on a Mac) or Ctrl: add a row, and again to take it out.
    click("p3", Qt::ControlModifier);
    QCOMPARE(selected(), QStringLiteral("p1,p3"));
    click("p3", Qt::ControlModifier);
    QCOMPARE(selected(), QStringLiteral("p1"));
    // Shift: every row from the anchor to the one clicked, either way.
    click("p2", Qt::NoModifier);
    click("p4", Qt::ShiftModifier);
    QCOMPARE(selected(), QStringLiteral("p2,p3,p4"));
    click("p1", Qt::ShiftModifier);
    QCOMPARE(selected(), QStringLiteral("p1,p2"));
    // Shift with ⌘: the range is added to what is selected.
    click("p4", Qt::NoModifier);
    click("p1", Qt::ControlModifier);
    click("p3", Qt::ShiftModifier | Qt::ControlModifier);
    QCOMPARE(selected(), QStringLiteral("p1,p2,p3,p4"));
}

void QmlSmokeTest::inspectTreeRevealCallsIntoTheModelWithoutAQmlError()
{
    // Exercises the real reveal path: InspectWorkspace.revealActiveNode() calls
    // assemblyTree.indexForStableId(), then hands the result to TreeView.expandToIndex and
    // TableView.positionViewAtIndex. All three have to accept a QModelIndex from QML.
    loupe::app::ApplicationController controller;
    auto* treeModel = qobject_cast<loupe::app::models::AssemblyTreeModel*>(
        controller.property("assemblyTree").value<QObject*>());
    QVERIFY(treeModel != nullptr);
    treeModel->replaceSnapshot({
        {QStringLiteral("occ-root"), {}, QStringLiteral("assembly"), QStringLiteral("Housing"), 1},
        {QStringLiteral("occ-carrier"), QStringLiteral("occ-root"), QStringLiteral("assembly"), QStringLiteral("Carrier"), 1},
        {QStringLiteral("occ-cover"), QStringLiteral("occ-carrier"), QStringLiteral("part"), QStringLiteral("Cover"), 1},
    });

    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    QVERIFY2(themeComponent.isReady(), qPrintable(themeComponent.errorString()));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY2(theme != nullptr, qPrintable(themeComponent.errorString()));

    QQmlComponent workspaceComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_INSPECT_QML_DIR) + QStringLiteral("/InspectWorkspace.qml")));
    QVERIFY2(workspaceComponent.isReady(), qPrintable(workspaceComponent.errorString()));
    std::unique_ptr<QObject> workspaceObject(workspaceComponent.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("width"), 900},
        {QStringLiteral("height"), 600},
    }));
    QVERIFY2(workspaceObject != nullptr, qPrintable(workspaceComponent.errorString()));
    auto* workspace = qobject_cast<QQuickItem*>(workspaceObject.get());
    QVERIFY(workspace != nullptr);

    QQuickWindow window;
    window.resize(900, 600);
    workspace->setParentItem(window.contentItem());
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    // Capture only around the reveal, so unrelated Quick3D warnings from construction under
    // the offscreen platform are not in scope.
    g_capturedMessages.clear();
    g_previousHandler = qInstallMessageHandler(capturingMessageHandler);

    // The workspace reveals on activeNodeIdChanged, via Qt.callLater.
    controller.setActiveNodeId(QStringLiteral("occ-cover"));
    QTest::qWait(200);
    // Called directly as well, so the assertion does not depend on callLater having fired.
    QVERIFY(QMetaObject::invokeMethod(workspaceObject.get(), "revealActiveNode"));
    QTest::qWait(50);

    qInstallMessageHandler(g_previousHandler);
    g_previousHandler = nullptr;

    const auto offending = g_capturedMessages.filter(QStringLiteral("is not a function"))
        + g_capturedMessages.filter(QStringLiteral("indexForStableId"));
    QVERIFY2(offending.isEmpty(), qPrintable(QStringLiteral("QML reveal path reported: ")
                                             + offending.join(QStringLiteral(" | "))));

    // And the reveal genuinely resolved the node rather than bailing out at the valid check.
    QVERIFY(treeModel->indexForStableId(QStringLiteral("occ-cover")).isValid());

    // Tree search selects the first match, and stepping walks the rest in tree order.
    QVERIFY(QMetaObject::invokeMethod(workspaceObject.get(), "runTreeSearch", Q_ARG(QVariant, QStringLiteral("r"))));
    QCOMPARE(workspaceObject->property("treeMatches").toStringList(),
             (QStringList{QStringLiteral("occ-carrier"), QStringLiteral("occ-cover")}));
    QCOMPARE(controller.selectedNodeIds(), QStringList{QStringLiteral("occ-carrier")});
    QVERIFY(QMetaObject::invokeMethod(workspaceObject.get(), "stepTreeMatch", Q_ARG(QVariant, 1)));
    QCOMPARE(controller.selectedNodeIds(), QStringList{QStringLiteral("occ-cover")});
    QVERIFY(QMetaObject::invokeMethod(workspaceObject.get(), "stepTreeMatch", Q_ARG(QVariant, 1)));
    QCOMPARE(controller.selectedNodeIds(), QStringList{QStringLiteral("occ-carrier")});
    QVERIFY(QMetaObject::invokeMethod(workspaceObject.get(), "runTreeSearch", Q_ARG(QVariant, QStringLiteral("gasket"))));
    QVERIFY(workspaceObject->property("treeMatches").toStringList().isEmpty());
}

void QmlSmokeTest::drawingPreviewBuildsDrawablePathsFromProjectedGeometry()
{
    // Guards the failure this was shipped with: the preview reported its extents and contour
    // counts correctly while drawing nothing at all, because the geometry was built with a
    // Repeater over ShapePath. Repeater requires an Item delegate and ShapePath is not one,
    // so the Shape stayed empty and no warning was ever emitted. Asserting on the point
    // lists the Shape consumes is what makes that visible to a test.
    loupe::app::drawing::DrawingWorkspaceController draft;
    draft.replaceSnapshot(QStringLiteral(R"({"effectiveUnit":"mm","sourceToMillimeters":1,"nodes":[
        {"id":"root","name":"Assembly","kind":0,"parentId":""},
        {"id":"plate","name":"Base plate","kind":2,"parentId":"root"}
    ]})"));
    draft.setCandidateNodeId(QStringLiteral("plate"));
    draft.setCandidateStandardView(QStringLiteral("Top"), 0.0, 0.0, 1.0, 0.0, 1.0, 0.0);
    QVERIFY(draft.candidateValid());
    const auto revision = draft.previewRevision();
    QVERIFY(revision > 0);

    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    QVERIFY2(themeComponent.isReady(), qPrintable(themeComponent.errorString()));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY2(theme != nullptr, qPrintable(themeComponent.errorString()));

    QQmlComponent previewComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/drawing/DrawingPreview2D.qml")));
    QVERIFY2(previewComponent.isReady(), qPrintable(previewComponent.errorString()));
    std::unique_ptr<QObject> previewObject(previewComponent.createWithInitialProperties({
        {QStringLiteral("draft"), QVariant::fromValue(static_cast<QObject*>(&draft))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("width"), 360},
        {QStringLiteral("height"), 420},
    }));
    QVERIFY2(previewObject != nullptr, qPrintable(previewComponent.errorString()));
    auto* previewItem = qobject_cast<QQuickItem*>(previewObject.get());
    QVERIFY(previewItem != nullptr);

    QQuickWindow window;
    window.resize(400, 460);
    previewItem->setParentItem(window.contentItem());
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    // One closed 10x20 rectangle and one open two-segment contour, in the shape the worker
    // sends back.
    const auto previewJson = QStringLiteral(R"({"schemaVersion":1,"widthMm":10,"heightMm":20,
        "minX":0,"minY":0,"empty":false,"closedContours":1,"openContours":1,
        "layers":[{"name":"cut","role":"cut","contours":[
            {"closed":true,"points":[0,0,10,0,10,20,0,20,0,0]},
            {"closed":false,"points":[2,2,8,2,8,10]}]}],
        "warnings":[{"code":"open_contour","count":1}]})");
    QVERIFY(QMetaObject::invokeMethod(previewObject.get(), "applyPreview",
                                      Q_ARG(QVariant, previewJson),
                                      Q_ARG(QVariant, revision),
                                      Q_ARG(QVariant, false)));

    QTRY_VERIFY(previewObject->property("hasGeometry").toBool());
    QCOMPARE(previewObject->property("previewRevision").toInt(), revision);

    // The two stroke styles are separate, so an open contour can be drawn as a warning
    // rather than being indistinguishable from a cuttable one.
    const auto closedPaths = previewObject->property("closedPaths").toList();
    const auto openPaths = previewObject->property("openPaths").toList();
    QCOMPARE(closedPaths.size(), 1);
    QCOMPARE(openPaths.size(), 1);
    // Five points for the rectangle, three for the open chain: the polylines actually carry
    // geometry rather than being empty placeholders.
    QCOMPARE(closedPaths.at(0).toList().size(), 5);
    QCOMPARE(openPaths.at(0).toList().size(), 3);

    // Extents are stated, since they are what a user checks a 1:1 drawing against.
    auto* extents = findItemByObjectName(window.contentItem(), QStringLiteral("drawingPreviewExtents"));
    QVERIFY(extents != nullptr);
    QVERIFY(extents->property("text").toString().contains(QStringLiteral("10.00")));
    QVERIFY(extents->property("text").toString().contains(QStringLiteral("20.00")));

    // A superseded candidate must blank the geometry rather than leave it looking current.
    draft.setCandidateStandardView(QStringLiteral("Front"), 0.0, -1.0, 0.0, 0.0, 0.0, 1.0);
    QTRY_VERIFY(!previewObject->property("hasGeometry").toBool());
    QVERIFY(previewObject->property("closedPaths").toList().isEmpty());
}

namespace {

// The preview JSON for an L-shaped part: 10 mm wide, 20 mm tall, tall on the left and short
// on the right. Deliberately asymmetric in both axes, because a symmetric outline cannot
// detect a flip and a square one cannot detect a transposed scale.
QString lShapedPreviewJson()
{
    return QStringLiteral(R"({"schemaVersion":1,"widthMm":10,"heightMm":20,
        "minX":0,"minY":0,"empty":false,"closedContours":1,"openContours":0,
        "layers":[{"name":"cut","role":"cut","contours":[
            {"closed":true,"points":[0,0,10,0,10,5,4,5,4,20,0,20,0,0]}]}],
        "warnings":[]})");
}

// Builds a DrawingPreview2D holding that drawing, parented into `window`.
// Returns the preview object; the controller and theme are owned by the caller.
QObject* buildPreviewWithLShape(QQmlEngine& engine, QQuickWindow& window,
                                loupe::app::drawing::DrawingWorkspaceController& draft,
                                QObject* theme, std::unique_ptr<QObject>& keepAlive)
{
    draft.replaceSnapshot(QStringLiteral(R"({"effectiveUnit":"mm","sourceToMillimeters":1,"nodes":[
        {"id":"root","name":"Assembly","kind":0,"parentId":""},
        {"id":"plate","name":"Base plate","kind":2,"parentId":"root"}
    ]})"));
    draft.setCandidateNodeId(QStringLiteral("plate"));
    draft.setCandidateStandardView(QStringLiteral("Top"), 0.0, 0.0, 1.0, 0.0, 1.0, 0.0);
    if (!draft.candidateValid()) return nullptr;

    QQmlComponent previewComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/drawing/DrawingPreview2D.qml")));
    if (!previewComponent.isReady()) return nullptr;
    keepAlive.reset(previewComponent.createWithInitialProperties({
        {QStringLiteral("draft"), QVariant::fromValue(static_cast<QObject*>(&draft))},
        {QStringLiteral("theme"), QVariant::fromValue(theme)},
        {QStringLiteral("width"), 360},
        {QStringLiteral("height"), 460},
    }));
    if (!keepAlive) return nullptr;
    auto* item = qobject_cast<QQuickItem*>(keepAlive.get());
    if (!item) return nullptr;
    item->setParentItem(window.contentItem());
    window.show();
    if (!QTest::qWaitForWindowExposed(&window, 3000)) return nullptr;

    if (!QMetaObject::invokeMethod(keepAlive.get(), "applyPreview",
                                   Q_ARG(QVariant, lShapedPreviewJson()),
                                   Q_ARG(QVariant, draft.previewRevision()),
                                   Q_ARG(QVariant, false))) {
        return nullptr;
    }
    return keepAlive.get();
}

} // namespace

void QmlSmokeTest::drawingPreviewOrientationAndScaleSurviveTheScreenTransform()
{
    // Orientation and scale are the two properties of the preview a test can check but a
    // glance cannot reliably confirm -- an upside-down drawing of a nearly-symmetric part
    // looks fine. The IR is Y-up and the scene is Y-down, so exactly one flip must happen
    // here, and the extents must map proportionally.
    std::unique_ptr<QObject> theme;
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    QVERIFY2(themeComponent.isReady(), qPrintable(themeComponent.errorString()));
    theme.reset(themeComponent.create());
    QVERIFY(theme != nullptr);

    loupe::app::drawing::DrawingWorkspaceController draft;
    QQuickWindow window;
    window.resize(400, 500);
    std::unique_ptr<QObject> previewKeepAlive;
    auto* preview = buildPreviewWithLShape(engine, window, draft, theme.get(), previewKeepAlive);
    QVERIFY(preview != nullptr);
    QTRY_VERIFY(preview->property("hasGeometry").toBool());

    const auto paths = preview->property("closedPaths").toList();
    QCOMPARE(paths.size(), 1);
    const auto polyline = paths.at(0).toList();
    QCOMPARE(polyline.size(), 7);

    const auto surfaceHeight = preview->property("surfaceHeight").toReal();
    const auto surfaceWidth = preview->property("surfaceWidth").toReal();
    QVERIFY(surfaceWidth > 1.0);
    QVERIFY(surfaceHeight > 1.0);
    // 10 x 20 mm must stay twice as tall as it is wide. A transposed scale would still fill
    // the frame and still report the right extents in the label.
    QVERIFY2(std::abs(surfaceHeight / surfaceWidth - 2.0) < 0.01,
             qPrintable(QStringLiteral("aspect was %1").arg(surfaceHeight / surfaceWidth)));

    double minY = std::numeric_limits<double>::max();
    double maxY = std::numeric_limits<double>::lowest();
    double minX = std::numeric_limits<double>::max();
    double maxX = std::numeric_limits<double>::lowest();
    for (const auto& value : polyline) {
        const auto point = value.toPointF();
        minX = std::min(minX, point.x());
        maxX = std::max(maxX, point.x());
        minY = std::min(minY, point.y());
        maxY = std::max(maxY, point.y());
    }
    // The drawing fills its surface exactly, so the transform neither crops nor pads.
    QVERIFY(std::abs(maxX - minX - surfaceWidth) < 0.5);
    QVERIFY(std::abs(maxY - minY - surfaceHeight) < 0.5);
    QVERIFY(std::abs(minX) < 0.5);
    QVERIFY(std::abs(minY) < 0.5);

    // The flip itself: mm (0,20) is the top of the part, so it must land at the TOP of the
    // scene (y near 0), and mm (0,0) at the bottom. Getting this backwards is the classic
    // mirrored-output failure the requirements call out as highest severity.
    const auto firstPoint = polyline.at(0).toPointF();   // mm (0,0)   -> bottom-left
    const auto fifthPoint = polyline.at(4).toPointF();   // mm (4,20)  -> top
    QVERIFY2(firstPoint.y() > surfaceHeight - 0.5,
             qPrintable(QStringLiteral("mm y=0 mapped to scene y=%1, expected near %2")
                            .arg(firstPoint.y()).arg(surfaceHeight)));
    QVERIFY2(fifthPoint.y() < 0.5,
             qPrintable(QStringLiteral("mm y=20 mapped to scene y=%1, expected near 0")
                            .arg(fifthPoint.y())));

    // And the short-on-the-right asymmetry is preserved rather than mirrored in X: mm x=10
    // is the right edge, and it belongs to the short (lower) part of the L.
    const auto secondPoint = polyline.at(1).toPointF();  // mm (10,0)
    QVERIFY(secondPoint.x() > surfaceWidth - 0.5);
}

void QmlSmokeTest::drawingPreviewZoomKeepsThePointUnderTheCursorFixed()
{
    // Zoom-to-cursor is the one bit of the canvas navigation with real arithmetic in it, and
    // getting it wrong is not obviously wrong -- the drawing still zooms, it just drifts.
    std::unique_ptr<QObject> theme;
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    QVERIFY2(themeComponent.isReady(), qPrintable(themeComponent.errorString()));
    theme.reset(themeComponent.create());
    QVERIFY(theme != nullptr);

    loupe::app::drawing::DrawingWorkspaceController draft;
    QQuickWindow window;
    window.resize(400, 500);
    std::unique_ptr<QObject> previewKeepAlive;
    auto* preview = buildPreviewWithLShape(engine, window, draft, theme.get(), previewKeepAlive);
    QVERIFY(preview != nullptr);
    QTRY_VERIFY(preview->property("hasGeometry").toBool());

    auto* frame = findItemByObjectName(window.contentItem(), QStringLiteral("drawingPreviewSurface"));
    QVERIFY(frame != nullptr);
    auto* canvas = frame->parentItem();
    QVERIFY(canvas != nullptr);

    // A drawing opens fitted.
    QCOMPARE(preview->property("viewScale").toReal(), 1.0);
    QCOMPARE(preview->property("panX").toReal(), 0.0);

    // Where a given canvas point sits in surface-local space, before and after zooming.
    const auto surfaceLocalOf = [&](double canvasX, double canvasY) {
        const auto scale = preview->property("viewScale").toReal();
        const auto panX = preview->property("panX").toReal();
        const auto panY = preview->property("panY").toReal();
        const auto centreX = canvasX - canvas->width() / 2.0;
        const auto centreY = canvasY - canvas->height() / 2.0;
        return QPointF((centreX - panX) / scale, (centreY - panY) / scale);
    };

    const double pointX = canvas->width() * 0.72;
    const double pointY = canvas->height() * 0.31;
    const auto before = surfaceLocalOf(pointX, pointY);

    QVERIFY(QMetaObject::invokeMethod(preview, "zoomAt", Q_ARG(QVariant, 2.5),
                                      Q_ARG(QVariant, pointX), Q_ARG(QVariant, pointY)));
    QCOMPARE(preview->property("viewScale").toReal(), 2.5);
    const auto after = surfaceLocalOf(pointX, pointY);
    QVERIFY2(std::abs(after.x() - before.x()) < 0.01 && std::abs(after.y() - before.y()) < 0.01,
             qPrintable(QStringLiteral("cursor point moved from (%1,%2) to (%3,%4) in the drawing")
                            .arg(before.x()).arg(before.y()).arg(after.x()).arg(after.y())));

    // Zoom is clamped, so a wheel held down cannot leave the drawing unreachable.
    QVERIFY(QMetaObject::invokeMethod(preview, "zoomAt", Q_ARG(QVariant, 1000.0),
                                      Q_ARG(QVariant, pointX), Q_ARG(QVariant, pointY)));
    QVERIFY(preview->property("viewScale").toReal() <= 40.0);

    QVERIFY(QMetaObject::invokeMethod(preview, "resetView"));
    QCOMPARE(preview->property("viewScale").toReal(), 1.0);
    QCOMPARE(preview->property("panX").toReal(), 0.0);
    QCOMPARE(preview->property("panY").toReal(), 0.0);
    QCOMPARE(preview->property("viewRotation").toReal(), 0.0);

    // And navigation is display-only: the geometry handed to the Shape is unchanged by it.
    const auto pathsBefore = preview->property("closedPaths").toList();
    QVERIFY(QMetaObject::invokeMethod(preview, "zoomAt", Q_ARG(QVariant, 3.0),
                                      Q_ARG(QVariant, pointX), Q_ARG(QVariant, pointY)));
    QCOMPARE(preview->property("closedPaths").toList(), pathsBefore);
}

void QmlSmokeTest::aDrawingIsShownFlatAndMeasuredWhereItIsClicked()
{
    // three-sheets.dxf: a 200 x 120 plate with a 50 mm hole at 60,60 and a 20 mm one at 150,60.
    loupe::app::ApplicationController controller;
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/sheet/SheetWorkspace.qml")));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* workspace = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(1100, 700);
    workspace->setParentItem(window.contentItem());
    workspace->setSize({1100, 700});
    window.show();
    window.requestActivate();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);

    controller.openFile(QUrl::fromLocalFile(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf")));
    QTRY_VERIFY_WITH_TIMEOUT(controller.sheet().ready(), 5000);
    auto& sheet = controller.sheet();
    sheet.setPage(0);
    sheet.setScale(1);
    auto* view = workspace->findChild<loupe::app::sheet::SheetView*>(QStringLiteral("sheetView"));
    QVERIFY(view != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(view->drawn(), 5000);

    const auto at = [view](const double x, const double y) { return view->mapToScene(view->toScreen(x, y)).toPoint(); };
    const auto value = [&sheet] { return sheet.measure().valueText(); };
    // The line is where a click on it is taken, and only there.
    const auto edgeDrawn = [&](const double x, const double y) {
        const auto image = window.grabWindow();
        const auto ratio = image.devicePixelRatio();
        const auto p = (QPointF(at(x, y)) * ratio).toPoint();
        const auto paper = view->property("paper").value<QColor>();
        int furthest = 0;
        for (int dx = -2; dx <= 2; ++dx)
            for (int dy = -2; dy <= 2; ++dy) {
                const auto c = image.pixelColor(p + QPoint(dx, dy));
                furthest = std::max({furthest, std::abs(c.red() - paper.red()), std::abs(c.green() - paper.green()), std::abs(c.blue() - paper.blue())});
            }
        return furthest > 60;
    };
    const QPointF rim(150 + 10 * 0.6, 60 + 10 * 0.8);
    QTRY_VERIFY_WITH_TIMEOUT(edgeDrawn(rim.x(), rim.y()), 3000);
    QVERIFY(!edgeDrawn(150, 60));

    // A drawing opens to be looked at: nothing lights up under the pointer and a click picks
    // nothing until Measure is on.
    auto* measureWindow = findItemByObjectName(workspace, QStringLiteral("sheetMeasureWindow"));
    QVERIFY(measureWindow != nullptr);
    QVERIFY(!measureWindow->property("shown").toBool() && !view->measuring());
    QTest::mouseMove(&window, at(rim.x() - 3, rim.y()));
    QTest::mouseMove(&window, at(rim.x(), rim.y()));
    QCoreApplication::processEvents();
    QVERIFY(sheet.measure().hover().isEmpty());
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(rim.x(), rim.y()));
    QVERIFY(value().isEmpty() && sheet.measure().picks().empty() && !measureWindow->property("shown").toBool());

    // M, as on a model.
    QTest::keyClick(&window, Qt::Key_M);
    QTRY_VERIFY_WITH_TIMEOUT(measureWindow->property("shown").toBool() && view->measuring(), 2000);
    QTest::mouseMove(&window, at(rim.x() - 3, rim.y()));
    QTest::mouseMove(&window, at(rim.x(), rim.y()));
    QTRY_VERIFY_WITH_TIMEOUT(!sheet.measure().hover().isEmpty(), 2000);
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(rim.x(), rim.y()));
    QVERIFY2(value().contains(QStringLiteral("20 mm")), qPrintable(value()));
    auto* tag = findItemByObjectName(workspace, QStringLiteral("sheetTag"));
    QVERIFY(tag != nullptr && tag->isVisible());
    // Both holes, the second added to the first: 90 mm between their centres.
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(60 + 25 * 0.6, 60 + 25 * 0.8));
    QVERIFY2(value().contains(QStringLiteral("90")), qPrintable(value()));
    QTest::keyClick(&window, Qt::Key_Escape);
    QVERIFY(value().isEmpty());

    // The wheel zooms at the pointer: what is under it stays there.
    const auto under = at(150, 60);
    const auto before = view->zoom();
    QWheelEvent wheel(under, window.mapToGlobal(QPointF(under)), {}, {0, 240}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&window, &wheel);
    QVERIFY(view->zoom() > before * 1.3);
    QVERIFY(QLineF(at(150, 60), under).length() < 2);
    // The middle button drags the page along.
    QTest::mousePress(&window, Qt::MiddleButton, {}, under);
    QTest::mouseMove(&window, under + QPoint(20, 10));
    QTest::mouseMove(&window, under + QPoint(40, 25));
    QTest::mouseRelease(&window, Qt::MiddleButton, {}, under + QPoint(40, 25));
    QVERIFY(QLineF(at(150, 60), under + QPoint(40, 25)).length() < 2);
    QVERIFY(value().isEmpty());
    QTest::keyClick(&window, Qt::Key_F);
    QVERIFY(std::abs(view->zoom() - 1) < 1e-6);

    // A hidden layer is not drawn and not there to click.
    auto* layers = qobject_cast<loupe::app::sheet::SheetLayers*>(sheet.layersObject());
    for (int row = 0; row < layers->count(); ++row)
        if (layers->data(layers->index(row), loupe::app::sheet::SheetLayers::NameRole).toString() == QStringLiteral("HIDDEN_IN_VIEW")) layers->setShown(row, false);
    QCOMPARE(layers->hiddenCount(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!edgeDrawn(rim.x(), rim.y()), 3000);
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(rim.x(), rim.y()));
    QVERIFY2(!value().contains(QStringLiteral("20 mm")), qPrintable(value()));

    // Escape lets go of what is picked, then of Measure.
    QTest::keyClick(&window, Qt::Key_Escape);
    QVERIFY(value().isEmpty() && view->measuring());
    QTest::keyClick(&window, Qt::Key_Escape);
    QVERIFY(!view->measuring() && !measureWindow->property("shown").toBool());
    QVERIFY(sheet.measure().hover().isEmpty());

    // Pages, by key and by row.
    QTest::keyClick(&window, Qt::Key_PageDown);
    QCOMPARE(sheet.page(), 1);
    QVERIFY(value().isEmpty());
    auto* next = findItemByObjectName(workspace, QStringLiteral("nextPage"));
    QVERIFY(next != nullptr && next->isVisible());
    QTest::mouseClick(&window, Qt::LeftButton, {}, next->mapToScene(next->boundingRect().center()).toPoint());
    QCOMPARE(sheet.page(), 2);
    QTRY_VERIFY_WITH_TIMEOUT(view->drawn(), 3000);
}

void QmlSmokeTest::aDrawingIsEditedFromItsToolbar()
{
    QTemporaryDir cache;
    loupe::app::ApplicationController controller(QStringLiteral("no-worker"), cache.path());
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/sheet/SheetWorkspace.qml")));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* workspace = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(1100, 700);
    workspace->setParentItem(window.contentItem());
    workspace->setSize({1100, 700});
    window.show();
    window.requestActivate();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    controller.openFile(QUrl::fromLocalFile(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf")));
    QTRY_VERIFY_WITH_TIMEOUT(controller.sheet().ready(), 5000);
    auto& sheet = controller.sheet();
    sheet.setPage(0);
    sheet.setScale(1);
    auto& edit = sheet.edit();
    auto* view = workspace->findChild<loupe::app::sheet::SheetView*>(QStringLiteral("sheetView"));
    QTRY_VERIFY_WITH_TIMEOUT(view->drawn(), 5000);
    const auto at = [view](const double x, const double y) { return view->mapToScene(view->toScreen(x, y)).toPoint(); };
    const auto press = [&](const QString& name) {
        auto* item = findItemByObjectName(workspace, name);
        if (!item || !item->isVisible() || !item->isEnabled()) return false;
        QCoreApplication::processEvents();
        QTest::mouseClick(&window, Qt::LeftButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
        QCoreApplication::processEvents();
        return true;
    };

    // Looking is the default: nothing is changed until Edit is on.
    QTest::keyClick(&window, Qt::Key_Delete);
    QVERIFY(!edit.edited());
    QVERIFY(press(QStringLiteral("sheetEdit")));
    QVERIFY(edit.active());
    // The whole toolbar is inside the drawing's panel.
    auto* dock = findItemByObjectName(workspace, QStringLiteral("sheetDock"));
    QTRY_VERIFY_WITH_TIMEOUT(dock->x() >= 0 && dock->x() + dock->width() <= dock->parentItem()->width(), 2000);

    // Text typed where it is clicked; a letter that is a shortcut elsewhere is a letter here.
    QVERIFY(press(QStringLiteral("sheetTool-text")));
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(100, 30));
    auto* words = findItemByObjectName(workspace, QStringLiteral("sheetWords"));
    QTRY_VERIFY_WITH_TIMEOUT(words != nullptr && words->isVisible() && words->hasActiveFocus(), 2000);
    for (const auto key : {Qt::Key_F, Qt::Key_I, Qt::Key_T}) QTest::keyClick(&window, key);
    QTest::keyClick(&window, Qt::Key_Return);
    QCOMPARE(edit.notes().size(), std::size_t{1});
    QCOMPARE(QString::fromStdString(edit.notes().front().text).toLower(), QStringLiteral("fit"));

    // A dimension with two clicks, in red.
    QVERIFY(press(QStringLiteral("sheetTool-dimension")));
    edit.set(QStringLiteral("color"), QStringLiteral("#FF3B30"));
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(150 + 10 * 0.6, 60 + 10 * 0.8));
    QTest::mouseMove(&window, at(175, 90));
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(180, 95));
    QCOMPARE(edit.notes().size(), std::size_t{2});
    const auto redNear = [&](const double x, const double y) {
        const auto image = window.grabWindow();
        const auto p = (QPointF(at(x, y)) * image.devicePixelRatio()).toPoint();
        for (int dx = -3; dx <= 3; ++dx)
            for (int dy = -3; dy <= 3; ++dy)
                if (const auto c = image.pixelColor(p + QPoint(dx, dy)); c.red() > 180 && c.green() < 130 && c.blue() < 130) return true;
        return false;
    };
    // On its leader, past the circle.
    const QPointF middle(150 + (180 - 150) * 0.7, 60 + (95 - 60) * 0.7);
    QTRY_VERIFY_WITH_TIMEOUT(redNear(middle.x(), middle.y()), 3000);

    // Selected by a click and taken out by a key; undone by the button.
    QVERIFY(press(QStringLiteral("sheetTool-select")));
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(middle.x(), middle.y()));
    QCOMPARE(edit.selectedCount(), 1);
    QTest::keyClick(&window, Qt::Key_Delete);
    QCOMPARE(edit.notes().size(), std::size_t{1});
    QTRY_VERIFY_WITH_TIMEOUT(!redNear(middle.x(), middle.y()), 3000);
    QVERIFY(press(QStringLiteral("sheetUndo")));
    QCOMPARE(edit.notes().size(), std::size_t{2});

    QVERIFY(press(QStringLiteral("sheetDone")));
    QVERIFY(!edit.active());
    // What was added stays in the view; a click picks nothing until Measure is on.
    QTRY_VERIFY_WITH_TIMEOUT(redNear(middle.x(), middle.y()), 3000);
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(60 + 25 * 0.6, 60 + 25 * 0.8));
    QVERIFY(sheet.measure().picks().empty());
    QVERIFY(press(QStringLiteral("sheetMeasure")));
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(60 + 25 * 0.6, 60 + 25 * 0.8));
    QVERIFY(sheet.measure().valueText().contains(QStringLiteral("50")));

    // A capture is a picture or lines, and the button says which it saves.
    QVERIFY(press(QStringLiteral("sheetCapture")));
    QVERIFY(!view->measuring());
    auto* format = findItemByObjectName(workspace, QStringLiteral("captureFormat"));
    auto* save = findItemByObjectName(workspace, QStringLiteral("captureSave"));
    QTRY_VERIFY_WITH_TIMEOUT(format != nullptr && format->isVisible() && save != nullptr, 2000);
    QVERIFY(save->property("text").toString().contains(QStringLiteral("PNG")));
    QTest::mouseClick(&window, Qt::LeftButton, {}, format->mapToScene(QPointF(format->width() / 2, format->height() / 2)).toPoint());
    QTRY_VERIFY_WITH_TIMEOUT(save->property("text").toString().contains(QStringLiteral("SVG")), 2000);
}

void QmlSmokeTest::whatIsAddedToADrawingHasItsLookInAStripOfItsOwn()
{
    QTemporaryDir cache;
    loupe::app::ApplicationController controller(QStringLiteral("no-worker"), cache.path());
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/sheet/SheetWorkspace.qml")));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* workspace = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(1100, 700);
    workspace->setParentItem(window.contentItem());
    workspace->setSize({1100, 700});
    window.show();
    window.requestActivate();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    controller.openFile(QUrl::fromLocalFile(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf")));
    QTRY_VERIFY_WITH_TIMEOUT(controller.sheet().ready(), 5000);
    auto& sheet = controller.sheet();
    sheet.setPage(0);
    sheet.setScale(1);
    auto& edit = sheet.edit();
    auto* view = workspace->findChild<loupe::app::sheet::SheetView*>(QStringLiteral("sheetView"));
    QTRY_VERIFY_WITH_TIMEOUT(view->drawn(), 5000);
    const auto at = [view](const double x, const double y) { return view->mapToScene(view->toScreen(x, y)).toPoint(); };
    const auto press = [&](const QString& name) {
        auto* item = findItemByObjectName(workspace, name);
        if (!item || !item->isVisible() || !item->isEnabled()) return false;
        QCoreApplication::processEvents();
        window.grabWindow(); // laid out as it is drawn: what shows in the strip moves the rest of it
        QTest::mouseClick(&window, Qt::LeftButton, {}, item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
        QCoreApplication::processEvents();
        return true;
    };

    const auto item = [&](const char* name) { return findItemByObjectName(workspace, QLatin1String(name)); };
    const auto shown = [&](const char* name) { const auto* one = item(name); return one && one->isVisible(); };
    QVERIFY(press(QStringLiteral("sheetEdit")));
    QVERIFY(!shown("sheetStyle")); // nothing to set yet

    QVERIFY(press(QStringLiteral("sheetTool-text")));
    QVERIFY(shown("sheetStyle") && shown("styleFont") && shown("styleFill") && !shown("styleCurved"));
    // Laid out, which takes a frame.
    QTRY_VERIFY_WITH_TIMEOUT(item("styleItalic")->x() > item("styleBold")->x() && item("styleFill")->x() > 0, 2000);
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(100, 30));
    auto* words = item("sheetWords");
    QTRY_VERIFY_WITH_TIMEOUT(words->isVisible() && words->hasActiveFocus(), 2000);
    QTest::keyClick(&window, Qt::Key_A);
    // Its look changes while it is typed, and the typing goes on.
    const auto size = edit.look().value(QStringLiteral("size")).toDouble();
    QVERIFY(press(QStringLiteral("styleLarger")));
    QVERIFY(edit.look().value(QStringLiteral("size")).toDouble() > size);
    QVERIFY(press(QStringLiteral("styleBold")));
    QCOMPARE(edit.look().value(QStringLiteral("bold")).toBool(), true);
    QVERIFY(press(QStringLiteral("styleFill")));
    QQuickItem* yellow = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((yellow = findItemByObjectName(window.contentItem(), QStringLiteral("styleChoice-#FFE58A"))) != nullptr && yellow->isVisible(), 2000);
    QTest::qWait(200);
    QTest::mouseClick(&window, Qt::LeftButton, {}, yellow->mapToScene(yellow->boundingRect().center()).toPoint());
    QCOMPARE(edit.look().value(QStringLiteral("fill")).toString(), QStringLiteral("#FFE58A"));
    QVERIFY(words->hasActiveFocus());
    QTest::keyClick(&window, Qt::Key_B);
    QTest::keyClick(&window, Qt::Key_Return);
    QCOMPARE(edit.notes().size(), std::size_t{1});
    const auto& note = edit.notes().front();
    QCOMPARE(QString::fromStdString(note.text).toLower(), QStringLiteral("ab"));
    QVERIFY(note.filled);
    QVERIFY(note.font.bold);
    QVERIFY(note.size > size);
    QTRY_VERIFY_WITH_TIMEOUT(shown("sheetGrip-turn") && shown("sheetGrip-corner"), 2000);
    QVERIFY(press(QStringLiteral("styleFill"))); // closed

    // Yellow is what there is beside the words.
    const auto words1 = loupe::sheet::frameOf(note, edit.style());
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(0, 75)); // nothing selected
    QTRY_VERIFY_WITH_TIMEOUT(!shown("sheetStyle"), 2000);
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        const auto p = words1.at(-0.9, 0);
        const auto image = window.grabWindow();
        const auto c = image.pixelColor((QPointF(at(p.x, p.y)) * image.devicePixelRatio()).toPoint());
        return std::abs(c.red() - 0xFF) < 4 && std::abs(c.green() - 0xE5) < 4 && std::abs(c.blue() - 0x8A) < 4;
    }(), 3000);

    // A rectangle is rounded by a dot in its corner.
    QVERIFY(press(QStringLiteral("sheetTool-rectangle")));
    const auto drag = [&](const QPoint from, const QPoint to) {
        QTest::mouseMove(&window, from);
        QTest::mousePress(&window, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 4; ++i) QTest::mouseMove(&window, from + (to - from) * i / 4);
        QTest::mouseRelease(&window, Qt::LeftButton, {}, to);
    };
    drag(at(20, 20), at(120, 50));
    QCOMPARE(edit.notes().size(), std::size_t{2});
    QVERIFY(!shown("styleFont") && shown("styleStroke"));
    // Its size, and another typed for it.
    QTRY_VERIFY_WITH_TIMEOUT(shown("sheetMeasures") && shown("style-width") && shown("style-height") && !shown("style-length"), 2000);
    // Laid out, which takes a frame.
    const auto across = [&](const char* name) { return item(name)->mapToScene({0, 0}).x(); };
    QTRY_VERIFY_WITH_TIMEOUT(across("style-height") > across("style-width") && across("styleFill") > across("style-height"), 2000);
    QVERIFY(press(QStringLiteral("style-width")));
    QTRY_VERIFY_WITH_TIMEOUT(item("style-width")->hasActiveFocus(), 2000);
    for (const auto key : {Qt::Key_9, Qt::Key_0}) QTest::keyClick(&window, key);
    QTest::keyClick(&window, Qt::Key_Tab);
    QVERIFY(std::abs(edit.look().value(QStringLiteral("width")).toDouble() - 90) < 1e-9);
    QVERIFY(item("style-height")->hasActiveFocus());
    QTest::keyClick(&window, Qt::Key_Escape);
    // None of a long number is cut off, in whatever unit it is shown.
    const auto fits = [&](const QString& text) {
        const auto* field = item("style-width");
        return field->property("text").toString() == text
            && field->property("contentWidth").toDouble() <= field->width() - field->property("leftPadding").toDouble() - field->property("rightPadding").toDouble();
    };
    edit.set(QStringLiteral("width"), 1054.1516);
    QTRY_VERIFY_WITH_TIMEOUT(fits(QStringLiteral("1054.15")), 2000);
    QVERIFY(press(QStringLiteral("style-width-unit")));
    QQuickItem* inches = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((inches = findItemByObjectName(window.contentItem(), QStringLiteral("sizesIn-in"))) != nullptr && inches->isVisible() && inches->height() > 10, 2000);
    QTRY_VERIFY_WITH_TIMEOUT(!window.grabWindow().isNull() && inches->parentItem() && inches->y() > 20 && inches->y() < 50, 2000);
    QTest::mouseClick(&window, Qt::LeftButton, {}, inches->mapToScene({inches->width() / 2, inches->height() / 2}).toPoint());
    QTRY_COMPARE_WITH_TIMEOUT(edit.sizeUnit(), QStringLiteral("in"), 2000);
    QTRY_VERIFY_WITH_TIMEOUT(fits(QStringLiteral("41.502")), 2000);
    edit.setSizeUnit(QStringLiteral("mm"));
    // Sizes set one right after the other are one step back.
    edit.undo();
    QTRY_VERIFY_WITH_TIMEOUT(shown("sheetGrip-radius"), 2000);
    const auto dot = item("sheetGrip-radius")->mapToScene({0, 0}).toPoint();
    const auto centre = at(70, 35);
    drag(dot, dot + QPoint(centre.x() > dot.x() ? 20 : -20, centre.y() > dot.y() ? 20 : -20));
    QVERIFY(edit.notes().back().corner > 0);

    // The tools of both bars are in even steps, their symbols on one line.
    const auto even = [&](const std::initializer_list<const char*> names) {
        const auto* first = item(*names.begin());
        for (const auto* name : names) {
            const auto* one = item(name);
            if (!one || one->width() != first->width() || one->mapToScene({0, 0}).y() != first->mapToScene({0, 0}).y()) return false;
        }
        return first->width() > 30;
    };
    QTRY_VERIFY_WITH_TIMEOUT(even({"sheetTool-select", "sheetTool-dimension", "sheetTool-text", "sheetTool-rectangle", "sheetRemove", "sheetOriginal", "sheetDone"}), 2000);

    // Each end of a line has a mark of its own.
    QVERIFY(press(QStringLiteral("sheetTool-line")));
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(30, 60));
    QTest::mouseClick(&window, Qt::LeftButton, {}, at(110, 62));
    QTest::keyClick(&window, Qt::Key_Return);
    QCOMPARE(edit.notes().size(), std::size_t{3});
    QTRY_VERIFY_WITH_TIMEOUT(shown("styleFinish") && even({"styleColor", "styleStart", "styleFinish", "styleCurved", "styleMore"}), 2000);
    QVERIFY(press(QStringLiteral("styleFinish")));
    QQuickItem* diamond = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((diamond = findItemByObjectName(window.contentItem(), QStringLiteral("styleEnd-diamond"))) != nullptr && diamond->isVisible(), 2000);
    QTest::qWait(200);
    QTest::mouseClick(&window, Qt::LeftButton, {}, diamond->mapToScene(diamond->boundingRect().center()).toPoint());
    QCOMPARE(edit.look().value(QStringLiteral("finish")).toString(), QStringLiteral("diamond"));
    QCOMPARE(edit.look().value(QStringLiteral("start")).toString(), QStringLiteral("none"));
    QVERIFY(edit.notes().back().finish == loupe::sheet::Note::End::Diamond);
    QVERIFY(press(QStringLiteral("styleFinish"))); // closed

    // In a narrow window both strips are still inside the drawing's panel.
    workspace->setSize({700, 600});
    QVERIFY(press(QStringLiteral("sheetTool-text")));
    for (const auto* name : {"sheetStyle", "sheetDock"}) {
        const auto* strip = item(name);
        QTRY_VERIFY2_WITH_TIMEOUT(strip->x() >= 0 && strip->x() + strip->width() <= strip->parentItem()->width(), qPrintable(QStringLiteral("%1: %2 in %3").arg(QLatin1String(name)).arg(strip->width()).arg(strip->parentItem()->width())), 2000);
    }
    QVERIFY(!shown("styleFont"));
}

void QmlSmokeTest::aDrawingsLayersAreEditedInTheirList()
{
    QTemporaryDir cache;
    loupe::app::ApplicationController controller(QStringLiteral("no-worker"), cache.path());
    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/sheet/SheetWorkspace.qml")));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&controller))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())}}));
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* workspace = qobject_cast<QQuickItem*>(object.get());
    QQuickWindow window;
    window.resize(1100, 700);
    workspace->setParentItem(window.contentItem());
    workspace->setSize({1100, 700});
    window.show();
    window.requestActivate();
    QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(), 3000);
    controller.openFile(QUrl::fromLocalFile(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf")));
    QTRY_VERIFY_WITH_TIMEOUT(controller.sheet().ready(), 5000);
    auto& sheet = controller.sheet();
    sheet.setPage(0);
    sheet.setScale(1);
    auto& edit = sheet.edit();
    auto* view = workspace->findChild<loupe::app::sheet::SheetView*>(QStringLiteral("sheetView"));
    QTRY_VERIFY_WITH_TIMEOUT(view->drawn(), 5000);
    const auto press = [&](const QString& name) {
        auto* item = findItemByObjectName(workspace, name);
        if (!item || !item->isVisible() || !item->isEnabled()) return false;
        QCoreApplication::processEvents();
        QTest::mouseClick(&window, Qt::LeftButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
        QCoreApplication::processEvents();
        return true;
    };

    const auto item = [&](const char* name) { return findItemByObjectName(workspace, QLatin1String(name)); };
    auto& layers = *qobject_cast<loupe::app::sheet::SheetLayers*>(sheet.layersObject());
    const auto named = [&](const QString& name) {
        for (int i = 0; i < layers.count(); ++i)
            if (layers.data(layers.index(i), loupe::app::sheet::SheetLayers::NameRole).toString() == name) return i;
        return -1;
    };
    auto* list = item("sheetLayers");
    QVERIFY(list != nullptr);
    const auto row = [&](const int index) {
        QQuickItem* found = nullptr;
        QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, found), Q_ARG(int, index));
        return found;
    };
    const auto click = [&](QQuickItem* one, const Qt::KeyboardModifiers keys = {}) {
        QTest::mouseClick(&window, Qt::LeftButton, keys, one->mapToScene(QPointF(70, one->height() / 2)).toPoint());
        QCoreApplication::processEvents();
    };
    const auto before = layers.count();
    QVERIFY(!edit.active());

    // A new one has its name typed at once, and what is added goes on it.
    QVERIFY(press(QStringLiteral("addLayer")));
    QVERIFY(edit.active());
    QCOMPARE(layers.count(), before + 1);
    QQuickItem* field = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((field = item("layerName")) != nullptr && field->hasActiveFocus(), 2000);
    for (const auto key : {Qt::Key_Q, Qt::Key_C}) QTest::keyClick(&window, key);
    QTest::keyClick(&window, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(named(QStringLiteral("qc")) >= 0, 2000);
    QCOMPARE(layers.drawnOn(), layers.data(layers.index(named(QStringLiteral("qc"))), loupe::app::sheet::SheetLayers::NumberRole).toInt());
    QTRY_VERIFY_WITH_TIMEOUT(item("layerName") == nullptr, 2000);

    // Two selected, and deleted with the keyboard. Undo brings them back.
    QTRY_VERIFY_WITH_TIMEOUT(row(named(QStringLiteral("PART"))) != nullptr && row(named(QStringLiteral("qc"))) != nullptr, 2000);
    click(row(named(QStringLiteral("PART"))));
    QCOMPARE(list->property("chosen").toList().size(), 1);
    click(row(named(QStringLiteral("qc"))), Qt::ControlModifier);
    QCOMPARE(list->property("chosen").toList().size(), 2);
    QTest::keyClick(&window, Qt::Key_Delete);
    QCOMPARE(layers.count(), before - 1);
    QCOMPARE(named(QStringLiteral("PART")), -1);
    edit.undo();
    QCOMPARE(layers.count(), before + 1);

    // The eye only hides.
    QTRY_VERIFY_WITH_TIMEOUT(row(named(QStringLiteral("PART"))) != nullptr, 2000);
    auto* eye = findItemByObjectName(row(named(QStringLiteral("PART"))), QStringLiteral("layerEye"));
    QVERIFY(eye != nullptr);
    QTest::mouseClick(&window, Qt::LeftButton, {}, eye->mapToScene(eye->boundingRect().center()).toPoint());
    QCOMPARE(layers.hiddenCount(), 1);
    QVERIFY(named(QStringLiteral("PART")) >= 0);

    // Its colour, from the list beside it.
    auto* swatch = findItemByObjectName(row(named(QStringLiteral("PART"))), QStringLiteral("layerSwatch"));
    QVERIFY(swatch != nullptr);
    QTest::mouseClick(&window, Qt::LeftButton, {}, swatch->mapToScene(swatch->boundingRect().center()).toPoint());
    QQuickItem* red = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((red = findItemByObjectName(window.contentItem(), QStringLiteral("layerColor-#FF3B30"))) != nullptr && red->isVisible(), 2000);
    QTest::qWait(200);
    QTest::mouseClick(&window, Qt::LeftButton, {}, red->mapToScene(red->boundingRect().center()).toPoint());
    QCOMPARE(layers.data(layers.index(named(QStringLiteral("PART"))), loupe::app::sheet::SheetLayers::ColorRole).toString().toUpper(), QStringLiteral("#FF3B30"));
}

void QmlSmokeTest::aDrawingsTabHasNothingOfTheThreeDimensionalTools()
{
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(LOUPE_MAIN_QML_PATH)));
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object != nullptr, qPrintable(component.errorString()));
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    QVERIFY(window != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(window->isExposed(), 3000);
    QVERIFY(QMetaObject::invokeMethod(object.get(), "openStepFile",
                                      Q_ARG(QVariant, QVariant::fromValue(QUrl::fromLocalFile(QStringLiteral(LOUPE_FIXTURES_DIR "/three-sheets.dxf"))))));
    auto* controller = object->property("controller").value<loupe::app::ApplicationController*>();
    QVERIFY(controller != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(controller->sheet().ready(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(findItemByObjectName(window->contentItem(), QStringLiteral("sheetView")) != nullptr, 3000);
    auto* view = findItemByObjectName(window->contentItem(), QStringLiteral("sheetView"));
    QTRY_VERIFY_WITH_TIMEOUT(view->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(view->property("drawn").toBool(), 5000);
    for (const auto* name : {"inspectTreeSplitter", "viewCubeBody"}) {
        const auto* item = findItemByObjectName(window->contentItem(), QString::fromLatin1(name));
        QVERIFY2(item == nullptr || !item->isVisible(), name);
    }
}

void QmlSmokeTest::drawingQueueThumbnailFlattensTheCapturedPreview()
{
    // The queue thumbnail is fed a preview captured when the drawing was queued. This covers
    // the consumer: given that data it produces drawable polylines, and given none it produces
    // an empty list rather than a broken path.
    loupe::app::drawing::DrawingWorkspaceController draft;
    draft.replaceSnapshot(QStringLiteral(R"({"effectiveUnit":"mm","sourceToMillimeters":1,"nodes":[
        {"id":"root","name":"Assembly","kind":0,"parentId":""},
        {"id":"plate","name":"Base plate","kind":2,"parentId":"root"}
    ]})"));
    draft.setDestination(QStringLiteral("/out"));
    draft.setCandidateNodeId(QStringLiteral("plate"));
    draft.setCandidateStandardView(QStringLiteral("Top"), 0.0, 0.0, 1.0, 0.0, 1.0, 0.0);
    const auto drawingId = draft.addCandidateToQueue();
    QVERIFY(!drawingId.isEmpty());

    QQmlEngine engine;
    QQmlComponent themeComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/Theme.qml")));
    QVERIFY2(themeComponent.isReady(), qPrintable(themeComponent.errorString()));
    std::unique_ptr<QObject> theme(themeComponent.create());
    QVERIFY(theme != nullptr);

    QQmlComponent queueComponent(&engine, QUrl::fromLocalFile(
        QStringLiteral(LOUPE_QML_DIR) + QStringLiteral("/drawing/DrawingQueue.qml")));
    QVERIFY2(queueComponent.isReady(), qPrintable(queueComponent.errorString()));
    std::unique_ptr<QObject> queueObject(queueComponent.createWithInitialProperties({
        {QStringLiteral("draft"), QVariant::fromValue(static_cast<QObject*>(&draft))},
        {QStringLiteral("theme"), QVariant::fromValue(theme.get())},
        {QStringLiteral("width"), 360},
        {QStringLiteral("height"), 300},
    }));
    QVERIFY2(queueObject != nullptr, qPrintable(queueComponent.errorString()));

    // No capture yet: an empty list, not a malformed one.
    QVariant emptyPaths;
    QVERIFY(QMetaObject::invokeMethod(queueObject.get(), "thumbnailPaths",
                                      Q_RETURN_ARG(QVariant, emptyPaths),
                                      Q_ARG(QVariant, drawingId), Q_ARG(QVariant, 1.0),
                                      Q_ARG(QVariant, 40.0)));
    QVERIFY(emptyPaths.toList().isEmpty());

    // A fresh map, exactly as the workspace must assign it: mutating the existing object and
    // assigning the same reference back emits no change signal, which is what left every
    // thumbnail on its placeholder.
    QVariantMap previews;
    previews.insert(drawingId, QJsonDocument::fromJson(QByteArrayLiteral(
        R"({"widthMm":10,"heightMm":20,"minX":0,"minY":0,"empty":false,
            "closedContours":1,"openContours":0,
            "layers":[{"name":"cut","role":"cut","contours":[
                {"closed":true,"points":[0,0,10,0,10,20,0,20,0,0]}]}],"warnings":[]})")).object().toVariantMap());
    queueObject->setProperty("previews", previews);

    QVariant paths;
    QVERIFY(QMetaObject::invokeMethod(queueObject.get(), "thumbnailPaths",
                                      Q_RETURN_ARG(QVariant, paths),
                                      Q_ARG(QVariant, drawingId), Q_ARG(QVariant, 2.0),
                                      Q_ARG(QVariant, 40.0)));
    const auto polylines = paths.toList();
    QCOMPARE(polylines.size(), 1);
    QCOMPARE(polylines.at(0).toList().size(), 5);
}

int main(int argc, char* argv[])
{
    QGuiApplication application(argc, argv);
    // Settings of their own, never the app's, and somewhere every platform reads back from.
    QCoreApplication::setOrganizationName(QStringLiteral("Loupe"));
    QCoreApplication::setApplicationName(QStringLiteral("LoupeQmlSmokeTests"));
    QmlSmokeTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "qml_smoke.moc"
