qt_add_executable(loupe-app
    main.cpp
    ApplicationController.cpp
    DocumentTabs.cpp
    DocumentTabs.h
    platform/FileAssociation.cpp
    platform/FileAssociation.h
    platform/FileOpenRouter.cpp
    platform/FileOpenRouter.h
    platform/GraphicsWarmup.cpp
    platform/GraphicsWarmup.h
    platform/StartupTrace.cpp
    platform/StartupTrace.h
    platform/SessionStore.cpp
    platform/SessionStore.h
    platform/WindowManager.cpp
    platform/WindowManager.h
    platform/TempHygiene.cpp
    platform/TempHygiene.h
    platform/UpdateController.cpp
    platform/UpdateController.h
    ApplicationController.h
    export/ExportWorkspaceController.cpp
    export/ExportWorkspaceController.h
    drawing/DrawingWorkspaceController.cpp
    drawing/DrawingWorkspaceController.h
    edit/AssemblyEdits.cpp
    edit/AssemblyEdits.h
    edit/AssemblyEditor.cpp
    edit/AssemblyEditor.h
    models/AssemblyTreeModel.cpp
    models/PickerComponents.cpp
    models/PickerComponents.h
    models/AssemblyTreeModel.h
    models/SelectionModel.cpp
    models/SelectionModel.h
    models/VisibilityModel.cpp
    models/SavedViews.cpp
    models/OpenHistory.cpp
    models/OpenHistory.h
    models/SavedViews.h
    models/VisibilityModel.h
    models/RemainingTimeEstimator.cpp
    models/RemainingTimeEstimator.h
    models/UnitReviewModel.cpp
    models/UnitReviewModel.h
    models/MaterialLibraryModel.cpp
    models/MaterialLibraryModel.h
    models/ThemePreference.cpp
    models/ThemePreference.h
    cache/OverrideStore.cpp
    cache/OverrideStore.h
    cache/MaterialStore.cpp
    cache/MaterialStore.h
    cache/CacheKey.h
    cache/CacheStore.cpp
    cache/CacheStore.h
    cache/SourceFingerprint.cpp
    cache/SourceFingerprint.h
    worker/WorkerClient.cpp
    worker/WorkerClient.h
    worker/WorkerLaunch.cpp
    worker/WorkerLaunch.h
    tools/MeasurementController.cpp
    tools/MeasurementController.h
    tools/MeasureGeometry.cpp
    tools/MeasureGeometry.h
    tools/CaptureController.cpp
    tools/CaptureController.h
    tools/SectionController.cpp
    tools/SectionController.h
    tools/ExplodeController.cpp
    tools/ExplodeController.h
    render/MeshGeometry.cpp
    render/MeshGeometry.h
    render/SectionMeshBuilder.cpp
    render/SectionMeshBuilder.h
    render/CadEdgeGeometry.cpp
    render/CadEdgeGeometry.h
    render/DefinitionInstances.cpp
    render/DefinitionInstances.h
    render/SceneModel.cpp
    render/SceneModel.h
    render/PartPalette.cpp
    render/PartPalette.h
    render/HandleRingGeometry.cpp
    render/HandleRingGeometry.h
    render/ExplodeLineGeometry.cpp
    render/ExplodeLineGeometry.h
    sheet/DwgConverter.cpp
    sheet/DwgConverter.h
    sheet/SheetController.cpp
    sheet/SheetController.h
    sheet/SheetEdit.cpp
    sheet/SheetEdit.h
    sheet/SheetExport.cpp
    sheet/SheetExport.h
    sheet/SheetMeasure.cpp
    sheet/SheetMeasure.h
    sheet/SheetText.cpp
    sheet/SheetText.h
    sheet/SheetView.cpp
    sheet/SheetView.h
)

# How an opened drawing's lines are drawn.
qt_add_shaders(loupe-app "loupe-sheet-shaders"
    PREFIX "/loupe/sheet"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/sheet"
    FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/sheet/shaders/sheet-line.vert"
        "${CMAKE_CURRENT_SOURCE_DIR}/sheet/shaders/sheet-line.frag"
)

set(loupe_branding_dir "${PROJECT_SOURCE_DIR}/assets/branding")
set(loupe_app_icon_svg "${loupe_branding_dir}/loupe-app-icon.svg")
set(loupe_app_icon_png "${loupe_branding_dir}/loupe-app-icon.png")

# What's New: each release's highlights, shown once after an update.
qt_add_resources(loupe-app "loupe-whats-new"
    PREFIX "/whats-new"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources"
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats-new.json"
)

qt_add_resources(loupe-app "loupe-branding"
    PREFIX "/branding"
    BASE "${loupe_branding_dir}"
    FILES
        "${loupe_app_icon_svg}"
        "${loupe_app_icon_png}"
)

# The shipped binary is named Loupe on every platform, not the target name.
set_target_properties(loupe-app PROPERTIES OUTPUT_NAME Loupe)

if(APPLE)
    set(loupe_app_icon_macos "${loupe_branding_dir}/Loupe.icns")
    set_source_files_properties("${loupe_app_icon_macos}" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources"
    )
    target_sources(loupe-app PRIVATE "${loupe_app_icon_macos}")
    set_target_properties(loupe-app PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME Loupe
        MACOSX_BUNDLE_GUI_IDENTIFIER com.imperator28.Loupe
        MACOSX_BUNDLE_ICON_FILE Loupe.icns
        # Both keys are set explicitly because CMake defaults
        # CFBundleShortVersionString to MAJOR.MINOR only. The bundle therefore
        # advertised "0.1" to Finder and the Get Info panel while the About
        # dialog read the full version from LOUPE_VERSION -- a mismatch with no
        # Windows equivalent, since the Windows resource carries no version at
        # all. Keep both driven by PROJECT_VERSION so every macOS surface agrees
        # with the About dialog.
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        # Declares .step/.stp as documents Loupe opens, so Finder offers it in Open With
        # and Get Info > Change All (#8).
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/platform/Info.plist.in"
    )
    target_sources(loupe-app PRIVATE platform/WindowChrome.h platform/WindowChrome.mm)
    find_library(loupe_appkit_framework AppKit REQUIRED)
    target_link_libraries(loupe-app PRIVATE ${loupe_appkit_framework})

    # The app spawns loupe-worker (out-of-process OpenCASCADE) for all STEP
    # import and geometry work, locating it beside the main executable inside
    # the bundle. A packaged .app has no build-tree fallback, so the worker
    # must be copied into Contents/MacOS or every import fails with
    # "Could not stage the STEP importer for launch". Static Qt/OCCT make the
    # worker self-contained, so the executable alone is sufficient.
    add_dependencies(loupe-app loupe-worker)
    add_custom_command(TARGET loupe-app POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:loupe-worker>"
            "$<TARGET_BUNDLE_CONTENT_DIR:loupe-app>/MacOS/"
        COMMENT "Bundling loupe-worker into Loupe.app"
        VERBATIM
    )
else()
    target_sources(loupe-app PRIVATE platform/WindowChrome.h platform/WindowChrome.cpp)
    if(WIN32)
        set(loupe_app_icon_windows_rc "${loupe_branding_dir}/Loupe.rc")
        set_property(SOURCE "${loupe_app_icon_windows_rc}" APPEND PROPERTY
            OBJECT_DEPENDS "${loupe_branding_dir}/Loupe.ico"
        )
        target_sources(loupe-app PRIVATE "${loupe_app_icon_windows_rc}")
        # WindowChrome.cpp calls DwmSetWindowAttribute to keep the native
        # title bar's dark/light mode in sync with the in-app theme toggle.
        target_link_libraries(loupe-app PRIVATE dwmapi)
        # FileAssociation tells Explorer the registered file types changed (SHChangeNotify).
        target_link_libraries(loupe-app PRIVATE shell32)
        # Without this the target links as a console-subsystem app, so a
        # console window tags along beside the QML window on every launch,
        # showing qDebug/qWarning output. qt_add_executable links Qt's
        # WinMain shim automatically once this is set.
        set_target_properties(loupe-app PROPERTIES WIN32_EXECUTABLE TRUE)
    endif()
endif()

# The DWG reader, when this build has one, goes beside the app like the worker.
if(TARGET loupe-dwg)
    get_target_property(loupe_dwg_program loupe-dwg LOUPE_PROGRAM)
    add_dependencies(loupe-app loupe-dwg)
    add_custom_command(TARGET loupe-app POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${loupe_dwg_program}" "$<TARGET_FILE_DIR:loupe-app>/"
        COMMENT "Placing loupe-dwg beside Loupe"
        VERBATIM
    )
endif()

qt_add_qml_module(loupe-app
    URI Loupe.App
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/OpenStepDialog.qml
        qml/Theme.qml
        qml/export/ExportBucket.qml
        qml/export/ExportComponentPicker.qml
        qml/export/ExportPreview.qml
        qml/export/ExportSettings.qml
        qml/export/ExportWorkspace.qml
        qml/drawing/DrawingComponentPicker.qml
        qml/drawing/DrawingExportSheet.qml
        qml/drawing/DrawingOutputPanel.qml
        qml/drawing/DrawingPreview2D.qml
        qml/drawing/DrawingQueue.qml
        qml/drawing/DrawingSetupPanel.qml
        qml/drawing/DrawingWorkspace.qml
        qml/inspect/InspectWorkspace.qml
        qml/inspect/ViewportNavigation.qml
        qml/inspect/PointerInputRouter.qml
        qml/inspect/PanelSplitter.qml
        qml/inspect/ProjectionControl.qml
        qml/inspect/SectionManipulator.qml
        qml/inspect/SectionClipMaterial.qml
        qml/inspect/SectionOffsetSlider.qml
        qml/inspect/MeasurementFaceHighlight.qml
        qml/inspect/ViewportEdge.qml
        qml/inspect/ViewportVisualTheme.qml
        qml/inspect/AboutLoupeDialog.qml
        qml/inspect/InteractionGuide.qml
        qml/inspect/SymbolButton.qml
        qml/inspect/ThemedButton.qml
        qml/inspect/ThemedMenu.qml
        qml/inspect/ThemedMenuItem.qml
        qml/inspect/ThemedMenuSeparator.qml
        qml/inspect/ThemedMenuBar.qml
        qml/inspect/ThemedMenuBarItem.qml
        qml/inspect/ThemedToolButton.qml
        qml/inspect/ThemedTabButton.qml
        qml/inspect/ThemedCheckBox.qml
        qml/inspect/ThemedColorButton.qml
        qml/inspect/ThemedComboBox.qml
        qml/inspect/ThemedProgressBar.qml
        qml/inspect/ThemedSegmentedControl.qml
        qml/inspect/IconButton.qml
        qml/inspect/ModalBackdrop.qml
        qml/inspect/PanelTitle.qml
        qml/inspect/ThemedSlider.qml
        qml/inspect/ThemedSpinBox.qml
        qml/inspect/UpdateIndicator.qml
        qml/inspect/ViewsPanel.qml
        qml/inspect/SavedViewList.qml
        qml/inspect/OpenHistoryDialog.qml
        qml/inspect/WhatsNewDialog.qml
        qml/inspect/ThemedSwitch.qml
        qml/inspect/ThemedRadioButton.qml
        qml/inspect/ThemedTextField.qml
        qml/inspect/ThemedToolTip.qml
        qml/inspect/ToolIcon.qml
        qml/inspect/ViewCube.qml
        qml/inspect/ElevatedPanel.qml
        qml/inspect/StepViewport.qml
        qml/inspect/InspectionDock.qml
        qml/inspect/ContextPanel.qml
        qml/inspect/MeasurementPanel.qml
        qml/inspect/MeasurementOverlay.qml
        qml/inspect/MeasurementAnnotation.qml
        qml/inspect/NearClip.js
        qml/inspect/SectionPanel.qml
        qml/inspect/CoordinateSystemOverlay.qml
        qml/inspect/CoordinateSystemPicker.qml
        qml/inspect/DatumPanel.qml
        qml/inspect/DatumTriad.qml
        qml/inspect/ExplodePanel.qml
        qml/inspect/MoveToDialog.qml
        qml/inspect/FloatingToolWindow.qml
        qml/inspect/ExplodeHandle.qml
        qml/inspect/ExplodeHandleMath.qml
        qml/inspect/CapturePanel.qml
        qml/inspect/CadEdgeMaterial.qml
        qml/inspect/ThemedColorDialog.qml
        qml/sheet/BarTool.qml
        qml/sheet/SheetHandles.qml
        qml/sheet/SheetLayerList.qml
        qml/sheet/SheetStyleBar.qml
        qml/sheet/SheetTag.qml
        qml/sheet/SheetWorkspace.qml
    RESOURCES
        qml/inspect/viewcube/top.svg
        qml/inspect/viewcube/bottom.svg
        qml/inspect/viewcube/front.svg
        qml/inspect/viewcube/back.svg
        qml/inspect/viewcube/right.svg
        qml/inspect/viewcube/left.svg
        qml/inspect/shaders/section-clip.frag
        qml/inspect/shaders/cad-edge.vert
        qml/inspect/shaders/cad-edge.frag
)

target_link_libraries(loupe-app PRIVATE loupe::core loupe::materials loupe::protocol loupe::sheet PNG::PNG Qt6::Concurrent Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Quick3D Qt6::Network Qt6::Sql Qt6::Svg)
target_include_directories(loupe-app PRIVATE "${PROJECT_SOURCE_DIR}/src")
if(LOUPE_ENABLE_QML_PROFILING)
    target_compile_definitions(loupe-app PRIVATE QT_QML_DEBUG)
endif()
target_compile_definitions(loupe-app PRIVATE LOUPE_VERSION="${PROJECT_VERSION}")
# The tag or beta label a release build is made for (v0.1.5-beta.7), so the app knows which
# pre-release it is when it checks for updates. CI passes it; local builds leave it empty.
set(LOUPE_RELEASE_LABEL "" CACHE STRING "Release tag or beta label this build is for")
if(LOUPE_RELEASE_LABEL)
    target_compile_definitions(loupe-app PRIVATE LOUPE_RELEASE_LABEL="${LOUPE_RELEASE_LABEL}")
endif()

loupe_enable_warnings(loupe-app)
