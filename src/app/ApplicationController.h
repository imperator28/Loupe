#pragma once

#include <QObject>
#include <QElapsedTimer>
#include <QProcess>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QQuaternion>
#include <QVector3D>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

#include "app/tools/CaptureController.h"
#include "app/edit/AssemblyEditor.h"
#include "app/models/AssemblyTreeModel.h"
#include "app/models/MaterialLibraryModel.h"
#include "app/models/RemainingTimeEstimator.h"
#include "app/models/VisibilityModel.h"
#include "app/models/SavedViews.h"
#include "app/models/OpenHistory.h"
#include "app/cache/OverrideStore.h"
#include "app/drawing/DrawingWorkspaceController.h"
#include "app/export/ExportWorkspaceController.h"
#include "app/tools/MeasurementController.h"
#include "app/tools/ExplodeController.h"
#include "app/tools/SectionController.h"
#include "app/sheet/SheetController.h"
#include "app/worker/WorkerClient.h"

namespace loupe::app {

namespace cache { class CacheStore; }

Q_NAMESPACE

enum class Workspace { Inspect, Export, Drawing };
Q_ENUM_NS(Workspace)

enum class InspectorMode { Document, Component };
Q_ENUM_NS(InspectorMode)

// SheetReady: a 2D drawing is open, and there is no model.
enum class DocumentState { Empty, Opening, TreeReady, WorkerFailed, Invalid, SheetReady };
Q_ENUM_NS(DocumentState)

enum class ViewerPresentation { Full, Isolate, Ghost };
Q_ENUM_NS(ViewerPresentation)

class ApplicationController : public QObject {
    Q_OBJECT
    Q_PROPERTY(Workspace workspace READ workspace WRITE setWorkspace NOTIFY workspaceChanged)
    Q_PROPERTY(InspectorMode inspectorMode READ inspectorMode NOTIFY inspectorModeChanged)
    Q_PROPERTY(QString activeNodeId READ activeNodeId WRITE setActiveNodeId NOTIFY activeNodeIdChanged)
    Q_PROPERTY(QStringList selectedNodeIds READ selectedNodeIds NOTIFY selectionChanged)
    Q_PROPERTY(int selectedNodeCount READ selectedNodeCount NOTIFY selectionChanged)
    Q_PROPERTY(DocumentState documentState READ documentState NOTIFY documentStateChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)
    Q_PROPERTY(QString snapshotJson READ snapshotJson NOTIFY snapshotChanged)
    // Names, tree and datum as the user has them (#46, #47); the tree above shows them.
    Q_PROPERTY(QObject* assemblyEditor READ assemblyEditorObject CONSTANT)
    // The last change to the tree, a name, the datum, a material or a colour, whichever it was.
    Q_PROPERTY(bool canUndoEdit READ canUndoEdit NOTIFY editHistoryChanged)
    Q_PROPERTY(bool canRedoEdit READ canRedoEdit NOTIFY editHistoryChanged)
    Q_PROPERTY(QObject* assemblyTree READ assemblyTreeModelObject CONSTANT)
    Q_PROPERTY(QObject* materials READ materialLibraryObject CONSTANT)
    Q_PROPERTY(double activeSurfaceAreaMm2 READ activeSurfaceAreaMm2 NOTIFY componentPropertiesChanged)
    Q_PROPERTY(double activeVolumeMm3 READ activeVolumeMm3 NOTIFY componentPropertiesChanged)
    Q_PROPERTY(double estimatedMassKg READ estimatedMassKg NOTIFY componentPropertiesChanged)
    Q_PROPERTY(QString estimatedMassLabel READ estimatedMassLabel NOTIFY componentPropertiesChanged)
    Q_PROPERTY(QString activeMaterialId READ activeMaterialId NOTIFY componentPropertiesChanged)
    Q_PROPERTY(QString activeAppearanceColor READ activeAppearanceColor NOTIFY componentPropertiesChanged)
    Q_PROPERTY(QString activeResolvedAppearanceColor READ activeResolvedAppearanceColor NOTIFY componentPropertiesChanged)
    // The selected parts' materials, or the colours they are drawn in, are not all the same.
    Q_PROPERTY(bool activeMaterialMixed READ activeMaterialMixed NOTIFY componentPropertiesChanged)
    Q_PROPERTY(bool activeAppearanceMixed READ activeAppearanceMixed NOTIFY componentPropertiesChanged)
    // Those colours, each once: at most the three a swatch has room for; "" is uncoloured.
    Q_PROPERTY(QStringList activeAppearanceColors READ activeAppearanceColors NOTIFY componentPropertiesChanged)
    // Some selected part has a colour of the user's, for Clear to take away.
    // Material and colour changes, one step each however many parts they were made to.
    Q_PROPERTY(bool canUndoAppearance READ canUndoAppearance NOTIFY componentPropertiesChanged)
    Q_PROPERTY(bool canRedoAppearance READ canRedoAppearance NOTIFY componentPropertiesChanged)
    Q_PROPERTY(bool activeAppearanceOverridden READ activeAppearanceOverridden NOTIFY componentPropertiesChanged)
    Q_PROPERTY(bool cacheHit READ cacheHit NOTIFY cacheHitChanged)
    Q_PROPERTY(double modelExtentMm READ modelExtentMm NOTIFY modelExtentChanged)
    Q_PROPERTY(ViewerPresentation viewerPresentation READ viewerPresentation NOTIFY viewerPresentationChanged)
    Q_PROPERTY(bool canRestoreVisibility READ canRestoreVisibility NOTIFY visibilityChanged)
    // Export the assembly without the parts that are hidden (#7).
    Q_PROPERTY(int hiddenPartCount READ hiddenPartCount NOTIFY visibilityChanged)
    // Bumped on every visibility change, so QML can re-read per-node states (#14).
    Q_PROPERTY(int visibilityRevision READ visibilityRevision NOTIFY visibilityChanged)
    Q_PROPERTY(bool assemblyExportInProgress READ assemblyExportInProgress NOTIFY assemblyExportChanged)
    Q_PROPERTY(QString assemblyExportMessage READ assemblyExportMessage NOTIFY assemblyExportChanged)
    Q_PROPERTY(bool assemblyExportSucceeded READ assemblyExportSucceeded NOTIFY assemblyExportChanged)
    // While an assembly export runs: what it is doing, and how far along it is (0 to 1).
    Q_PROPERTY(QString assemblyExportStage READ assemblyExportStage NOTIFY assemblyExportProgressChanged)
    Q_PROPERTY(double assemblyExportProgress READ assemblyExportProgress NOTIFY assemblyExportProgressChanged)
    Q_PROPERTY(QUrl suggestedAssemblyExportUrl READ suggestedAssemblyExportUrl NOTIFY documentNameChanged)
    Q_PROPERTY(QUrl suggestedAssemblyExportFolderUrl READ suggestedAssemblyExportFolderUrl NOTIFY documentNameChanged)
    Q_PROPERTY(QString importStage READ importStage NOTIFY importProgressChanged)
    Q_PROPERTY(double importProgress READ importProgress NOTIFY importProgressChanged)
    Q_PROPERTY(qint64 importElapsedSeconds READ importElapsedSeconds NOTIFY importProgressChanged)
    Q_PROPERTY(qint64 importEtaSeconds READ importEtaSeconds NOTIFY importProgressChanged)
    Q_PROPERTY(bool importInProgress READ importInProgress NOTIFY importProgressChanged)
    Q_PROPERTY(bool previewReady READ previewReady NOTIFY importProgressChanged)
    Q_PROPERTY(QString effectiveUnit READ effectiveUnit NOTIFY effectiveUnitChanged)
    // Which model axis points up in this document: "Z" or "Y". STEP carries no
    // reliable up-axis field, so this is a documented convention with a user
    // override, not an inference. It exists because the renderer is Y-up while
    // mechanical CAD is overwhelmingly Z-up, which otherwise makes the view cube
    // call model +Z "Front" and model +Y "Top" -- harmless while orbiting, but
    // wrong for a named view that drives a 1:1 drawing.
    Q_PROPERTY(QString upAxis READ upAxis NOTIFY upAxisChanged)
    // Automatic per-part colours: "file" keeps the file's colours (and the neutral body for
    // uncoloured parts); "shades", "warm" and "muted" give each part definition its own
    // low-contrast colour wherever the file's colours say nothing. Display only -- nothing
    // here reaches an exported file. Persisted by the QML layer, not here, so a controller
    // in a test always starts from "file".
    Q_PROPERTY(QString partColorMode READ partColorMode WRITE setPartColorMode NOTIFY partColorsChanged)
    // Also recolour parts the file does colour.
    Q_PROPERTY(bool recolorFileColors READ recolorFileColors WRITE setRecolorFileColors NOTIFY partColorsChanged)
    Q_PROPERTY(int partColorSeed READ partColorSeed WRITE setPartColorSeed NOTIFY partColorsChanged)
    // The file colours every part, and all in one colour -- a CAD default, not a choice.
    // Such colours are treated as absent, which is the common case auto colour is for.
    Q_PROPERTY(bool fileColorsUniform READ fileColorsUniform NOTIFY partColorsChanged)
    // Solid (0), Solid + Edges (1) or Edges Only (2), shared by every viewport so a mode
    // chosen in one workspace is the mode in the next.
    Q_PROPERTY(int renderMode READ renderMode WRITE setRenderMode NOTIFY renderModeChanged)
    // A DXF or DWG: shown flat in place of the 3D view, with what is measured on it.
    Q_PROPERTY(bool isSheet READ isSheet NOTIFY documentStateChanged)
    Q_PROPERTY(QObject* sheet READ sheetObject CONSTANT)
    Q_PROPERTY(QObject* measurement READ measurementController CONSTANT)
    Q_PROPERTY(QObject* section READ sectionController CONSTANT)
    Q_PROPERTY(QObject* explode READ explodeControllerObject CONSTANT)
    // The Views tool window's saved display states and camera views for this file.
    // The camera to come back to while a file left open across a restart is opened again:
    // the viewport's own camera state, or empty.
    Q_PROPERTY(QVariantMap restoredCamera READ restoredCamera NOTIFY restoredCameraChanged)
    Q_PROPERTY(QObject* savedViews READ savedViewsObject CONSTANT)
    // How long this file took to open (viewMs, previewMs, fullMs; -1 until reached;
    // cached), and every open's record.
    Q_PROPERTY(QVariantMap openTiming READ openTiming NOTIFY openTimingChanged)
    Q_PROPERTY(QObject* openHistory READ openHistoryObject CONSTANT)
    Q_PROPERTY(QObject* capture READ captureController CONSTANT)
    // The open file's name, for its tab and the window title; empty before one is opened.
    Q_PROPERTY(QString documentName READ documentName NOTIFY documentNameChanged)
    Q_PROPERTY(QString documentPath READ documentPath NOTIFY documentNameChanged)
    Q_PROPERTY(QObject* exportWorkspace READ exportWorkspaceController CONSTANT)
    Q_PROPERTY(QObject* drawingWorkspace READ drawingWorkspaceController CONSTANT)
    // Taken from the project version at build time, so the About dialog cannot drift from
    // the build it is running in -- which it had already done once.
    Q_PROPERTY(QString applicationVersion READ applicationVersion CONSTANT)

public:
    explicit ApplicationController(QObject* parent = nullptr);
    explicit ApplicationController(const QString& workerExecutable, QObject* parent = nullptr);
    ApplicationController(const QString& workerExecutable, const QString& cacheRoot, QObject* parent = nullptr);
    ~ApplicationController() override;

    [[nodiscard]] Workspace workspace() const noexcept { return workspace_; }
    [[nodiscard]] InspectorMode inspectorMode() const noexcept;
    [[nodiscard]] const QString& activeNodeId() const noexcept { return activeNodeId_; }
    [[nodiscard]] const QStringList& selectedNodeIds() const noexcept { return selectedNodeIds_; }
    [[nodiscard]] int selectedNodeCount() const noexcept { return static_cast<int>(selectedNodeIds_.size()); }
    [[nodiscard]] DocumentState documentState() const noexcept { return documentState_; }
    [[nodiscard]] bool isSheet() const noexcept { return isSheet_; }
    [[nodiscard]] QObject* sheetObject() noexcept { return &sheet_; }
    [[nodiscard]] sheet::SheetController& sheet() noexcept { return sheet_; }
    [[nodiscard]] const QString& errorMessage() const noexcept { return errorMessage_; }
    [[nodiscard]] const QString& snapshotJson() const noexcept { return snapshotJson_; }
    [[nodiscard]] models::AssemblyTreeModel* assemblyTreeModel() noexcept { return &assemblyTreeModel_; }
    [[nodiscard]] QObject* assemblyTreeModelObject() noexcept { return &assemblyTreeModel_; }
    [[nodiscard]] QObject* assemblyEditorObject() noexcept { return &assemblyEditor_; }
    [[nodiscard]] edit::AssemblyEditor& assemblyEditor() noexcept { return assemblyEditor_; }
    [[nodiscard]] bool canUndoEdit() const noexcept { return canUndoAppearance() || assemblyEditor_.canUndo(); }
    [[nodiscard]] bool canRedoEdit() const noexcept { return canRedoAppearance() || assemblyEditor_.canRedo(); }
    [[nodiscard]] QObject* materialLibraryObject() noexcept { return &materialLibrary_; }
    [[nodiscard]] double activeSurfaceAreaMm2() const;
    [[nodiscard]] double activeVolumeMm3() const;
    [[nodiscard]] double estimatedMassKg() const;
    [[nodiscard]] QString estimatedMassLabel() const;
    [[nodiscard]] static QString formatMassKg(double massKg);
    [[nodiscard]] QString activeMaterialId() const;
    [[nodiscard]] QString activeAppearanceColor() const;
    [[nodiscard]] QString activeResolvedAppearanceColor() const;
    [[nodiscard]] bool activeMaterialMixed() const;
    [[nodiscard]] bool activeAppearanceMixed() const { return activeAppearanceColors().size() > 1; }
    [[nodiscard]] QStringList activeAppearanceColors() const;
    [[nodiscard]] bool activeAppearanceOverridden() const;
    [[nodiscard]] bool canUndoAppearance() const noexcept { return !appearanceUndo_.isEmpty(); }
    [[nodiscard]] bool canRedoAppearance() const noexcept { return !appearanceRedo_.isEmpty(); }
    [[nodiscard]] bool cacheHit() const noexcept { return cacheHit_; }
    [[nodiscard]] double modelExtentMm() const noexcept { return modelExtentMm_; }
    [[nodiscard]] ViewerPresentation viewerPresentation() const noexcept { return viewerPresentation_; }
    [[nodiscard]] bool canRestoreVisibility() const noexcept { return visibilityModel_.canRestore(); }
    [[nodiscard]] int hiddenPartCount() const;
    [[nodiscard]] int visibilityRevision() const noexcept { return visibilityRevision_; }
    // For the assembly tree: 0 shown, 1 partly hidden (an assembly with some parts hidden),
    // 2 hidden.
    Q_INVOKABLE [[nodiscard]] int nodeVisibilityState(const QString& nodeId) const;
    // Hide or show a part or a whole assembly, undoable as one step.
    Q_INVOKABLE void setNodeHidden(const QString& nodeId, bool hidden);
    [[nodiscard]] bool assemblyExportInProgress() const noexcept { return activeAssemblyExportRequestId_ != 0; }
    [[nodiscard]] const QString& assemblyExportMessage() const noexcept { return assemblyExportMessage_; }
    [[nodiscard]] bool assemblyExportSucceeded() const noexcept { return assemblyExportSucceeded_; }
    [[nodiscard]] QString assemblyExportStage() const;
    [[nodiscard]] double assemblyExportProgress() const noexcept { return assemblyExportProgress_; }
    [[nodiscard]] QString suggestedAssemblyExportPath() const;
    [[nodiscard]] QUrl suggestedAssemblyExportUrl() const;
    [[nodiscard]] QUrl suggestedAssemblyExportFolderUrl() const;
    // Writes the whole assembly, tree, names and colours kept, leaving out every hidden
    // part, in the source file's unit. False if it cannot start.
    Q_INVOKABLE bool exportAssemblyWithoutHiddenParts(const QUrl& destination);
    // The assembly as the exploded view has it (#17), without its hidden parts. The format
    // follows the file's suffix: .step/.stp (the tree kept), .stl (one mesh), or .dxf/.svg/
    // .pdf (one drawing, seen from `viewDirection` with `upDirection` up, as on screen).
    Q_INVOKABLE bool exportExplodedAssembly(const QUrl& destination, const QVector3D& viewDirection,
                                            const QVector3D& upDirection);
    // The format exportExplodedAssembly would write for this file, or "" for none.
    Q_INVOKABLE [[nodiscard]] static QString explodedExportFormat(const QUrl& destination);
    [[nodiscard]] const QString& importStage() const noexcept { return importStage_; }
    [[nodiscard]] double importProgress() const noexcept { return importProgress_; }
    [[nodiscard]] qint64 importElapsedSeconds() const noexcept { return importElapsedSeconds_; }
    [[nodiscard]] qint64 importEtaSeconds() const noexcept;
    [[nodiscard]] QString documentName() const;
    [[nodiscard]] const QString& documentPath() const noexcept { return documentPath_; }
    [[nodiscard]] bool importInProgress() const noexcept { return importInProgress_; }
    [[nodiscard]] bool previewReady() const noexcept { return previewGeometryReceived_; }
    [[nodiscard]] const QString& effectiveUnit() const noexcept { return effectiveUnit_; }
    [[nodiscard]] const QString& upAxis() const noexcept { return upAxis_; }
    [[nodiscard]] const QString& partColorMode() const noexcept { return partColorMode_; }
    void setPartColorMode(const QString& mode);
    [[nodiscard]] bool recolorFileColors() const noexcept { return recolorFileColors_; }
    void setRecolorFileColors(bool recolor);
    [[nodiscard]] int partColorSeed() const noexcept { return static_cast<int>(partColorSeed_); }
    void setPartColorSeed(int seed);
    [[nodiscard]] bool fileColorsUniform() const noexcept { return fileColorsUniform_; }
    [[nodiscard]] int renderMode() const noexcept { return renderMode_; }
    void setRenderMode(int mode);
    [[nodiscard]] QObject* measurementController() noexcept { return &measurementController_; }
    [[nodiscard]] QObject* sectionController() noexcept { return &sectionController_; }
    [[nodiscard]] QObject* explodeControllerObject() noexcept { return &explodeController_; }
    [[nodiscard]] QObject* savedViewsObject() noexcept { return &savedViews_; }
    [[nodiscard]] QVariantMap openTiming() const;
    [[nodiscard]] QObject* openHistoryObject() noexcept { return &models::OpenHistory::shared(); }
    [[nodiscard]] models::SavedViews& savedViews() noexcept { return savedViews_; }

    // Everything about the open file that is not kept with it already, for Loupe to come
    // back to after it restarts: what is selected, hidden and sectioned, the exploded
    // layout, pinned measurements, the camera, and what is picked for export. Names, the
    // tree, the datum, materials and colours are kept as they change. Empty with no file.
    [[nodiscard]] QVariantMap sessionState();
    // Names the file a state is of, without opening it yet; openSession() then does.
    void setSession(const QVariantMap& state);
    void openSession();
    [[nodiscard]] bool sessionWaiting() const noexcept { return sessionWaiting_; }
    [[nodiscard]] QVariantMap restoredCamera() const { return restoredCamera_; }
    // The viewport's answer to sessionStateRequested.
    Q_INVOKABLE void setSessionCamera(const QVariantMap& camera) { sessionCamera_ = camera; }

    // Saved views (Views tool window). A display state is what is hidden or transparent,
    // with each transparent part's opacity and edges, and isolate; a camera view is the
    // viewport's own camera state, which it passes in and restores itself.
    Q_INVOKABLE QString saveDisplayState(const QString& name);
    Q_INVOKABLE bool applyDisplayState(const QString& id);
    // Everything shown and opaque: the file as it opened.
    Q_INVOKABLE void resetDisplayState();
    Q_INVOKABLE QString saveCameraView(const QString& name, const QVariantMap& camera, const QString& summary);
    Q_INVOKABLE [[nodiscard]] QVariantMap cameraView(const QString& id) const { return savedViews_.data(id); }
    // A saved exploded layout: where every moved part is, for coming back to a spread or a
    // set of turned parts in one click. Applying it leaves the view on the assembly for the
    // viewport to ease out; updating saves the current layout over the entry.
    Q_INVOKABLE QString saveExplodeLayout(const QString& name);
    Q_INVOKABLE bool applyExplodeLayout(const QString& id);
    Q_INVOKABLE bool updateExplodeLayout(const QString& id);
    // The saved layout that is on screen now, or "".
    Q_INVOKABLE [[nodiscard]] QString currentExplodeLayoutId() const;
    [[nodiscard]] tools::ExplodeController& explodeController() noexcept { return explodeController_; }
    [[nodiscard]] QObject* captureController() noexcept { return &captureController_; }
    [[nodiscard]] QObject* exportWorkspaceController() noexcept { return &exportWorkspaceController_; }
    [[nodiscard]] QObject* drawingWorkspaceController() noexcept { return &drawingWorkspaceController_; }
    [[nodiscard]] static QString applicationVersion();

    Q_INVOKABLE void setWorkspace(Workspace workspace);
    Q_INVOKABLE void setActiveNodeId(const QString& activeNodeId);
    Q_INVOKABLE void selectNode(const QString& nodeId, bool additive);
    // Several at once, the tree's Shift-click range: in place of the selection, or added to it.
    Q_INVOKABLE void selectNodes(const QStringList& nodeIds, const QString& activeNodeId, bool additive);
    // Every part shown, as Cmd/Ctrl+A selects them: each part with geometry that is not hidden.
    Q_INVOKABLE void selectAllParts();
    Q_INVOKABLE bool isNodeSelected(const QString& nodeId) const;
    Q_INVOKABLE void openFile(const QUrl& file);
    Q_INVOKABLE void cancelImport();
    Q_INVOKABLE void fitView();
    // View > Normal to Face. The visible viewport answers: the face under the pointer, else
    // the face last clicked there.
    Q_INVOKABLE void viewNormalToFace();
    // File > Export Exploded Assembly. The Inspect workspace answers: it knows the view a
    // drawing should be seen from.
    // Opens the Datum tool window in the Inspect workspace, or closes it.
    Q_INVOKABLE void requestDatum();
    Q_INVOKABLE void requestExplodedExport();
    Q_INVOKABLE void replayGeometry();
    // Which payload a viewport is being handed. Bumped only when a segment's geometry
    // genuinely changes (a refinement pass, a reimport), and left alone by a replay, so a
    // viewport that already holds this revision can skip it instead of decoding it again.
    // Zero means unknown: apply it.
    Q_INVOKABLE int meshRevision(const QString& segmentKey) const { return meshRevisionBySegment_.value(segmentKey); }
    Q_INVOKABLE int edgeRevision(const QString& nodeId) const { return edgeRevisionByNode_.value(nodeId); }
    Q_INVOKABLE int sharedMeshRevision(const QString& sourceKey) const { return sharedMeshRevisionByKey_.value(sourceKey); }
    Q_INVOKABLE int sharedEdgesRevision(const QString& sourceKey) const { return sharedEdgesRevisionByKey_.value(sourceKey); }
    Q_INVOKABLE void isolateActiveNode();
    Q_INVOKABLE void toggleIsolateActiveNode();
    Q_INVOKABLE void hideActiveNode();
    Q_INVOKABLE void hideOtherNodes();
    Q_INVOKABLE void showAllNodes();
    Q_INVOKABLE void restoreVisibility();
    Q_INVOKABLE void restoreFullAssembly();
    Q_INVOKABLE bool isNodeVisible(const QString& nodeId) const;
    // Semi-transparent instead of hidden: toggles the selection, or makes everything but
    // the selection transparent. Show All and Restore undo either.
    Q_INVOKABLE void toggleTransparentSelection();
    Q_INVOKABLE void makeOthersTransparent();
    Q_INVOKABLE bool isNodeTransparent(const QString& nodeId) const;
    // Whether every part of the selection is transparent: the menus then offer
    // "Make opaque" instead of making it transparent again.
    Q_INVOKABLE [[nodiscard]] bool isSelectionTransparent() const;
    // As nodeVisibilityState, for transparency: 0 opaque, 1 partly transparent, 2 transparent.
    Q_INVOKABLE [[nodiscard]] int nodeTransparencyState(const QString& nodeId) const;
    // The tree row's own toggle: that part, or every part under that assembly.
    Q_INVOKABLE void setNodeTransparent(const QString& nodeId, bool transparent);
    // How opaque a part draws: 1 unless it is transparent, then its own setting, which
    // starts at the default and is changed with the Properties panel's Opacity slider.
    Q_INVOKABLE [[nodiscard]] double nodeOpacity(const QString& nodeId) const;
    // The opacity the selection draws with (its first transparent part's), or 1.
    Q_INVOKABLE [[nodiscard]] double selectionOpacity() const;
    // Below 1 makes the selection transparent at that opacity; 1 makes it opaque again.
    Q_INVOKABLE void setSelectionOpacity(double opacity);
    // Whether a transparent part still draws its edges: yes unless turned off for it, in
    // the Properties panel.
    Q_INVOKABLE [[nodiscard]] bool nodeShowsTransparentEdges(const QString& nodeId) const;
    Q_INVOKABLE [[nodiscard]] bool selectionShowsTransparentEdges() const;
    Q_INVOKABLE void setSelectionTransparentEdges(bool shown);
    // Whether a click in the view can take the part: yes unless turned off for it ("Selectable"
    // in Properties, as Fusion's Selectable and Rhino's Lock). Transparency no longer decides it:
    // a see-through part stays selectable unless made unselectable, and an unselectable part lets
    // clicks through to what is behind it. The tree still selects it.
    Q_INVOKABLE [[nodiscard]] bool isNodeSelectable(const QString& nodeId) const;
    Q_INVOKABLE [[nodiscard]] bool selectionSelectable() const;
    Q_INVOKABLE void setSelectionSelectable(bool selectable);
    static constexpr double kDefaultTransparentOpacity = 0.45;
    Q_INVOKABLE bool assignActiveMaterial(const QString& materialId);
    Q_INVOKABLE bool assignActiveMaterial(const QString& materialId, const QString& scope);
    Q_INVOKABLE bool setActiveAppearanceColor(const QString& color, const QString& scope);
    Q_INVOKABLE bool clearActiveAppearanceColor(const QString& scope);
    Q_INVOKABLE bool undoAppearance();
    Q_INVOKABLE bool redoAppearance();
    Q_INVOKABLE bool undoEdit();
    Q_INVOKABLE bool redoEdit();
    Q_INVOKABLE QString resolvedAppearanceColor(const QString& nodeId, const QString& sourceColor) const;
    // A new arrangement of the same palette.
    Q_INVOKABLE void shufflePartColors();
    Q_INVOKABLE bool setUnitOverride(const QString& unit);
    // Unlike a unit override this must NOT reimport: it only renames views.
    Q_INVOKABLE bool setUpAxis(const QString& axis);
    // Resolved world-space direction for a named standard view, honouring the
    // document's up axis. Returns a zero vector for an unknown name.
    Q_INVOKABLE QVector3D directionForStandardView(const QString& name) const;
    // The up direction that goes with that view, resolved against the same up axis. A
    // drawing needs it to know which way is up on the page, and it must never be parallel
    // to the view direction -- that leaves the in-plane axis undefined.
    Q_INVOKABLE QVector3D upForStandardView(const QString& name) const;
    Q_INVOKABLE QString labelForStandardView(const QString& name) const;
    // The name the assembly tree shows for a node.
    Q_INVOKABLE [[nodiscard]] QString nodeDisplayName(const QString& nodeId) const;
    Q_INVOKABLE void acceptViewSelection(const QString& nodeId, double x, double y, double z, double normalX, double normalY, double normalZ,
                                         bool additive = false);
    Q_INVOKABLE void acceptViewPick(const QString& nodeId, double x, double y, double z, double normalX, double normalY, double normalZ);
    // A measurement pick the viewport built from the part's geometry (a MeasureEntity).
    // `additive` (Shift or Ctrl/Cmd) adds it to a total, where the mode adds up.
    Q_INVOKABLE bool acceptMeasureEntity(const QString& nodeId, const QVariant& entity, bool additive = false);
    // Sections along a picked face's plane (Section > Pick face plane). False for anything
    // but a flat face: a curved one has no plane to cut along.
    Q_INVOKABLE bool sectionAlongFace(const QString& nodeId, const QVariant& entity);
    // Sections about a picked axis of a part: square to it at `point` to begin with; the
    // Section panel turns it to a plane through the axis at any angle.
    Q_INVOKABLE bool sectionAlongAxis(const QString& nodeId, const QVector3D& point, const QVector3D& direction);
    // The coordinate system a part or sub-assembly was modelled in, where the file places it:
    // its name, `position`, `rotation`, and `own`: false when it is the file's own. Empty for
    // a node the tree does not have.
    Q_INVOKABLE [[nodiscard]] QVariantMap partFrame(const QString& nodeId) const;
    // Sections along a plane that is no face: one of a coordinate system's.
    Q_INVOKABLE bool sectionAlongPlane(const QVector3D& normal, const QVector3D& point, const QString& label);
    Q_INVOKABLE bool acceptTopologyPick(const QString& nodeId, const QString& entityKind, quint32 topologyId,
                                        double x, double y, double z, double normalX, double normalY, double normalZ,
                                        double measureMm, double radiusMm);

signals:
    void workspaceChanged();
    void inspectorModeChanged();
    void activeNodeIdChanged();
    void selectionChanged();
    void documentStateChanged();
    void errorMessageChanged();
    void snapshotChanged();
    // The same file with another tree or other names; selection, visibility and views stay.
    void treeEdited();
    void editHistoryChanged();
    void componentPropertiesChanged();
    void cacheHitChanged();
    void modelExtentChanged();
    void fitRequested();
    void sessionStateRequested();
    void restoredCameraChanged();
    // The file is as it was left: its camera last, now that nothing moves it any more.
    void sessionRestored(const QVariantMap& camera);
    void documentNameChanged();
    void assemblyExportChanged();
    void assemblyExportProgressChanged();
    void viewNormalToFaceRequested();
    void datumRequested();
    void explodedExportRequested();
    void viewerPresentationChanged();
    void visibilityChanged();
    void importProgressChanged();
    void openTimingChanged();
    void effectiveUnitChanged();
    void upAxisChanged();
    void partColorsChanged();
    void renderModeChanged();
    void meshReady(const QString& nodeId, const QString& segmentKey, const QString& sourceColor, const QByteArray& meshJson);
    void edgeReady(const QString& nodeId, const QByteArray& edgeJson);
    // A part's mesh segment (or edges) in its own coordinates, drawn by every copy of the part;
    // each copy follows as an instance, placed by a rigid position and rotation.
    void sharedMeshReady(const QString& sourceKey, const QString& sourceColor, const QByteArray& meshJson);
    void sharedEdgesReady(const QString& sourceKey, const QByteArray& edgeJson);
    void meshInstanceReady(const QString& nodeId, const QString& segmentKey, const QString& sourceKey,
                           const QString& sourceColor, const QVector3D& position, const QQuaternion& rotation);
    void edgeInstanceReady(const QString& nodeId, const QString& sourceKey, const QVector3D& position, const QQuaternion& rotation);
    // approximate is carried through rather than dropped, so the preview can say when it
    // is not the exact projection instead of implying a fidelity it does not have.
    void drawingPreviewReady(const QString& previewJson, int revision, bool approximate);

private:
    void connectWorker();
    // Takes the importer process to talk to and watches it for failure.
    void useWorkerProcess(std::unique_ptr<QProcess> process);
    void setErrorMessage(const QString& errorMessage);
    void applySnapshotToTree(const QByteArray& snapshot);
    // The tree, names and quantities in a snapshot, and nothing of what the user has set.
    void applyTree(const QJsonObject& document, bool rearranged);
    // A file's snapshot has come: shown with the edits kept for it.
    void openSnapshot(const QByteArray& snapshot);
    void showEditedTree();
    void applyActiveGeometryToMeasurement();
    void setSelection(const QStringList& nodeIds, const QString& activeNodeId);
    [[nodiscard]] QVariantMap displayState() const;
    void applyDisplay(const QVariantMap& state);
    void applySession();
    void forgetSession();
    void openSheet();
    [[nodiscard]] QStringList geometryNodesForAction(const QString& nodeId) const;
    [[nodiscard]] QStringList geometryNodesForSelection() const;
    [[nodiscard]] QStringList geometryNodesForScope(const QString& scope) const;
    [[nodiscard]] QStringList appearanceTargetsForScope(const QString& scope) const;
    void loadAppearanceOverrides();
    void applyAppearanceOverride(const cache::AppearanceOverride& record);
    // One material or colour change: what was stored and shown before it, and after.
    struct AppearanceState final {
        QVector<cache::AppearanceOverride> records;
        QHash<QString, QString> materials;   // by node; empty where it had none
        QHash<QString, QString> colors;
    };
    struct AppearanceStep final { AppearanceState before; AppearanceState after; quint64 stamp{}; };
    // Sets one property of the selection's appearance, stored and shown, as one undoable step.
    [[nodiscard]] bool changeAppearance(const QString& scope, const std::function<void(cache::AppearanceOverride&)>& changeRecord,
                                        const std::function<void(AppearanceState&, const QString& nodeId)>& changeNode);
    [[nodiscard]] bool applyAppearance(const AppearanceState& state);
    void resetImportProgress();
    void setImportProgress(const QString& stage, double fraction);
    void appendCachedMesh(const QString& nodeId, const QString& segmentKey, const QString& sourceColor, const QByteArray& payload);
    void appendCachedEdges(const QString& nodeId, const QByteArray& payload);
    void appendCachedShared(quint8 kind, const QString& sourceKey, const QString& sourceColor, const QByteArray& payload);
    void appendCachedInstance(quint8 kind, const QString& nodeId, const QString& segmentKey, const QString& sourceKey,
                              const QString& sourceColor, const QVector<float>& placement);
    void handleSharedMesh(const QString& sourceKey, const QString& sourceColor, const QByteArray& payload, bool fromCache);
    void handleSharedEdges(const QString& sourceKey, const QByteArray& payload, bool fromCache);
    void handleMeshInstance(const QString& nodeId, const QString& segmentKey, const QString& sourceKey,
                            const QString& sourceColor, const QVector<float>& placement, bool fromCache);
    void handleEdgeInstance(const QString& nodeId, const QString& sourceKey, const QVector<float>& placement, bool fromCache);
    void replayCachedGeometry(const QByteArray& archive);
    void replayGeometryChunk();
    void noteImportedColor(const QString& nodeId, const QString& color);
    // Records one face-colour segment of a part and makes the part's imported colour the one
    // covering the most face area. True when that colour changed.
    bool noteSegmentColor(const QString& nodeId, const QString& segmentKey, const QString& color, const QByteArray& payload);
    // Each drawn part's assembled bounds, for the exploded view.
    void notePartBounds(const QString& nodeId, const QByteArray& payload);
    // The same for a copy of a shared mesh, as drawn under its placement.
    void notePartBounds(const QString& nodeId, const QByteArray& sharedPayload, const QVector<float>& placement);
    void rebuildPartColorOrder();
    // The colours the user chose, by appearance or material, for each part that has one.
    [[nodiscard]] QVector<protocol::NodeColor> userColors() const;
    [[nodiscard]] QString autoPartColor(const QString& nodeId) const;
    void partColorsUpdated();
    void saveGeometryCache();

    struct ComponentGeometry final { double surfaceAreaMm2{}; double volumeMm3{}; QVector3D boundsMm; double longestEdgeMm{}; double circularRadiusMm{}; int planarFaceCount{}; };
    struct GeometryReplayEntry final {
        quint8 kind{};
        QString nodeId;
        QString segmentKey;
        QString sourceColor;
        QByteArray payload;
        QString sourceKey;
        QVector<float> placement;
    };
    [[nodiscard]] static std::optional<QVector<GeometryReplayEntry>> decodeGeometryArchive(const QByteArray& archive);

    Workspace workspace_{Workspace::Inspect};
    QString activeNodeId_;
    QStringList selectedNodeIds_;
    QString workerExecutable_;
    QString stagedWorkerPath_;
    QString serverName_;
    QString pendingPath_;
    QString snapshotJson_;
    QString errorMessage_;
    DocumentState documentState_{DocumentState::Empty};
    // Replaced, not restarted, when a document takes over the importer started at launch.
    std::unique_ptr<QProcess> workerProcess_;
    // The request an importer started at launch is already running, until connected to.
    std::uint64_t adoptedRequestId_{};
    bool stoppingWorker_{false};
    worker::WorkerClient workerClient_{this};
    int connectionAttempts_{};
    std::uint64_t activeRequestId_{};
    std::uint64_t activeExportRequestId_{};
    std::uint64_t activeAssemblyExportRequestId_{};
    bool activeAssemblyExportExploded_{false};
    int visibilityRevision_{};
    // A transparent part's own opacity, when it was set to other than the default.
    QHash<QString, double> opacityByNode_;
    // Transparent parts whose edges are turned off.
    QSet<QString> transparentWithoutEdges_;
    // Parts a click in the view passes through.
    QSet<QString> unselectableNodes_;
    QString assemblyExportMessage_;
    bool assemblyExportSucceeded_{false};
    QString assemblyExportStageKey_;
    double assemblyExportProgress_{0.0};
    std::uint64_t activeDrawingRequestId_{};
    // Only the newest preview may reach the UI; a late reply for an older revision is
    // dropped rather than shown over a newer one.
    std::uint64_t activeDrawingPreviewRequestId_{};
    int activeDrawingPreviewRevision_{};
    models::AssemblyTreeModel assemblyTreeModel_{this};
    models::MaterialLibraryModel materialLibrary_{this};
    models::VisibilityModel visibilityModel_{this};
    std::unique_ptr<cache::CacheStore> cacheStore_;
    std::unique_ptr<cache::OverrideStore> overrideStore_;
    std::optional<cache::SourceIdentity> pendingSource_;
    std::optional<QString> pendingUnitOverride_;
    bool cacheHit_{false};
    QString importStage_;
    double importProgress_{};
    qint64 importElapsedSeconds_{};
    bool importInProgress_{false};
    bool preservePreviewOnCancel_{false};
    bool previewGeometryReceived_{false};
    bool cachedGeometryLoaded_{false};
    QByteArray geometryCacheArchive_;
    QVector<GeometryReplayEntry> geometryReplayQueue_;
    qsizetype geometryReplayIndex_{};
    quint64 geometryReplayGeneration_{};
    QTimer geometryReplayTimer_{this};
    QHash<QString, int> meshRevisionBySegment_;
    QHash<QString, int> edgeRevisionByNode_;
    // The shared meshes the copies of parts are drawn from, by key, for their colours and bounds.
    QHash<QString, QByteArray> sharedMeshPayloads_;
    QHash<QString, int> sharedMeshRevisionByKey_;
    QHash<QString, int> sharedEdgesRevisionByKey_;
    int geometryRevisionCounter_{};
    QElapsedTimer importElapsed_;
    QString documentPath_;
    models::RemainingTimeEstimator importRemaining_;
    QTimer importProgressTimer_{this};
    double modelExtentMm_{};
    ViewerPresentation viewerPresentation_{ViewerPresentation::Full};
    QString effectiveUnit_{QStringLiteral("mm")};
    // Z-up is the mechanical CAD norm and therefore the default.
    QString upAxis_{QStringLiteral("Z")};
    QHash<QString, ComponentGeometry> geometryByNode_;
    QHash<QString, QString> parentByNode_;
    QHash<QString, QString> definitionByNode_;
    // The part each node is a copy of: its definition, or the first of several where the file
    // defines one part more than once.
    QHash<QString, QString> partByNode_;
    QHash<QString, QString> materialByNode_;
    QHash<QString, QString> appearanceByNode_;
    // A part's file colour for its swatch: the colour of most of its surface. A part arrives
    // as one segment per face colour, so the colour of whichever segment came last (a small
    // logo face, say) was not the colour the part reads as.
    QHash<QString, QString> importedColorByNode_;
    struct SegmentColor final {
        QString color;
        double areaMm2{};
    };
    QHash<QString, QHash<QString, SegmentColor>> segmentColorsByNode_;
    QString partColorMode_{QStringLiteral("file")};
    bool recolorFileColors_{false};
    std::uint32_t partColorSeed_{};
    // Distinct face colours the file has given, and whether any face had none: together
    // they decide fileColorsUniform_ without rescanning every part per arriving mesh.
    QSet<QString> importedFaceColors_;
    bool importedUncolouredFace_{false};
    bool fileColorsUniform_{false};
    int renderMode_{1}; // Solid + Edges
    // Part definitions in tree order, then each one's position in the palette walk.
    QStringList partColorKeys_;
    QHash<QString, int> partColorPositionByKey_;
    mutable QHash<QString, QString> autoPartColorByKey_;
    QHash<QString, QString> displayNameByNode_;
    // Row-major 3x4, of the nodes whose coordinate system is not the file's.
    QHash<QString, QVector<float>> placementByNode_;
    QHash<QString, cache::AppearanceOverride> persistedAppearanceByKey_;
    QVector<AppearanceStep> appearanceUndo_;
    QVector<AppearanceStep> appearanceRedo_;
    tools::MeasurementController measurementController_{this};
    tools::SectionController sectionController_{this};
    tools::ExplodeController explodeController_{this};
    edit::AssemblyEditor assemblyEditor_{this};
    models::SavedViews savedViews_{this};
    QVariantMap session_; // still to be applied
    bool sessionWaiting_{false};
    QVariantMap sessionCamera_;
    QVariantMap restoredCamera_;
    // Opening time, from the moment the file is opened: first geometry on screen, every
    // part shown, every part fully detailed (ms; -1 until reached).
    void markOpenMilestone(qint64& milestone);
    void recordOpen();
    QElapsedTimer openClock_;
    qint64 openViewMs_{-1};
    qint64 openPreviewMs_{-1};
    qint64 openFullMs_{-1};
    qint64 openSizeBytes_{};
    bool openRecorded_{false};
    tools::CaptureController captureController_{this};
    exporting::ExportWorkspaceController exportWorkspaceController_{this};
    drawing::DrawingWorkspaceController drawingWorkspaceController_{this};
    sheet::SheetController sheet_;
    bool isSheet_{false};
};

} // namespace loupe::app
