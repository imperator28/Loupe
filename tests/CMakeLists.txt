find_package(Catch2 3 CONFIG REQUIRED)
find_package(Python3 COMPONENTS Interpreter REQUIRED)

add_test(
    NAME qml-theme-contrast
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/check_theme_contrast.py"
)
add_test(
    NAME qml-style-gates
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/check_qml_style_gates.py"
)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_loupe_qt_runtime_root "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/Qt6")
    set(_loupe_qt_runtime_bin "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/bin")
else()
    set(_loupe_qt_runtime_root "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/Qt6")
    set(_loupe_qt_runtime_bin "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
endif()
if(APPLE)
    set(_loupe_qpa_platform "cocoa")
else()
    set(_loupe_qpa_platform "minimal")
endif()

add_executable(loupe-sheet-tests core/test_sheet.cpp core/test_sheet_notes.cpp)
target_compile_definitions(loupe-sheet-tests PRIVATE LOUPE_FIXTURES_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures")
target_link_libraries(loupe-sheet-tests PRIVATE loupe::sheet Catch2::Catch2WithMain)
loupe_enable_warnings(loupe-sheet-tests)
include(Catch)
catch_discover_tests(loupe-sheet-tests TEST_PREFIX "sheet: ")

add_executable(loupe-core-tests
    core/test_bootstrap.cpp
    core/test_stable_id.cpp
    core/test_unit_policy.cpp
    core/test_step_import.cpp
    core/test_drawing_contour.cpp
    core/test_drawing_plan.cpp
    core/test_drawing_projection.cpp
    core/test_drawing_validation.cpp
    core/test_drawing_writers.cpp
    core/test_export_plan.cpp
    core/test_output_naming.cpp
    core/test_selected_export.cpp
    core/test_assembly_export.cpp
    core/test_assembly_structure.cpp
    core/test_export_colors.cpp
    core/test_output_validation.cpp
    core/test_geometry_analysis.cpp
    core/test_material_properties.cpp
    core/test_spike_cli.cpp
    fixtures/FixtureFactory.cpp
)
target_link_libraries(loupe-core-tests PRIVATE Catch2::Catch2WithMain loupe::core loupe::materials)
target_include_directories(loupe-core-tests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_compile_definitions(loupe-core-tests PRIVATE LOUPE_SPIKE_PATH="$<TARGET_FILE:loupe-spike>")
add_dependencies(loupe-core-tests loupe-spike)
loupe_enable_warnings(loupe-core-tests)

catch_discover_tests(loupe-core-tests)

add_executable(loupe-protocol-tests
    protocol/test_protocol.cpp
)
target_link_libraries(loupe-protocol-tests PRIVATE Qt6::Test loupe::protocol)
target_include_directories(loupe-protocol-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-protocol-tests)

add_test(NAME protocol COMMAND loupe-protocol-tests)

add_executable(loupe-protocol-frame-tests
    protocol/test_protocol_frame.cpp
)
target_link_libraries(loupe-protocol-frame-tests PRIVATE Qt6::Test loupe::protocol)
target_include_directories(loupe-protocol-frame-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-protocol-frame-tests)

add_test(NAME protocol-frame COMMAND loupe-protocol-frame-tests)

add_executable(loupe-geometry-payload-tests
    protocol/test_geometry_payload.cpp
)
target_link_libraries(loupe-geometry-payload-tests PRIVATE Qt6::Test loupe::protocol)
target_include_directories(loupe-geometry-payload-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-geometry-payload-tests)

add_test(NAME geometry-payload COMMAND loupe-geometry-payload-tests)

add_executable(loupe-worker-process-tests
    worker/test_worker_process.cpp
    fixtures/FixtureFactory.cpp
)
target_link_libraries(loupe-worker-process-tests PRIVATE Qt6::Core Qt6::Network Qt6::Test loupe::core loupe::protocol)
target_include_directories(loupe-worker-process-tests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_compile_definitions(loupe-worker-process-tests PRIVATE LOUPE_WORKER_PATH="$<TARGET_FILE:loupe-worker>")
add_dependencies(loupe-worker-process-tests loupe-worker)
loupe_enable_warnings(loupe-worker-process-tests)

add_test(NAME worker-process COMMAND loupe-worker-process-tests)
# Whether the worker should report mimalloc as its allocator (src/worker/CMakeLists.txt).
get_property(loupe_worker_uses_mimalloc GLOBAL PROPERTY LOUPE_WORKER_USES_MIMALLOC)
if (loupe_worker_uses_mimalloc)
    target_compile_definitions(loupe-worker-process-tests PRIVATE LOUPE_EXPECT_WORKER_MIMALLOC=1)
endif()

# Benchmark assemblies, generated rather than stored: the website's demo stage, and a grid of
# copies of it (scripts/benchmark/compare-allocators.py).
add_executable(loupe-demo-stage "${PROJECT_SOURCE_DIR}/scripts/website/linear-stage.cpp")
target_link_libraries(loupe-demo-stage PRIVATE TKDESTEP TKXCAF TKFillet TKBool TKBO TKPrim TKTopAlgo TKBRep)
add_executable(loupe-stage-grid "${PROJECT_SOURCE_DIR}/scripts/benchmark/stage-grid.cpp")
target_link_libraries(loupe-stage-grid PRIVATE TKDESTEP TKXCAF TKBRep)

add_executable(loupe-application-controller-tests
    app/test_application_controller.cpp
    fixtures/FixtureFactory.cpp
    "${PROJECT_SOURCE_DIR}/src/app/platform/SessionStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/ApplicationController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/DwgConverter.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetController.h"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetEdit.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetEdit.h"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetExport.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetExport.h"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetMeasure.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetMeasure.h"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetText.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/edit/AssemblyEditor.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/edit/AssemblyEditor.h"
    "${PROJECT_SOURCE_DIR}/src/app/edit/AssemblyEdits.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/platform/StartupTrace.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/worker/WorkerLaunch.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/PartPalette.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/PartPalette.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/RemainingTimeEstimator.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/RemainingTimeEstimator.h"
    "${PROJECT_SOURCE_DIR}/src/app/ApplicationController.h"
    "${PROJECT_SOURCE_DIR}/src/app/DocumentTabs.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/DocumentTabs.h"
    "${PROJECT_SOURCE_DIR}/src/app/export/ExportWorkspaceController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/export/ExportWorkspaceController.h"
    "${PROJECT_SOURCE_DIR}/src/app/drawing/DrawingWorkspaceController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/drawing/DrawingWorkspaceController.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/PickerComponents.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/PickerComponents.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/AssemblyTreeModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/AssemblyTreeModel.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/MaterialLibraryModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/MaterialLibraryModel.h"
    "${PROJECT_SOURCE_DIR}/src/app/cache/MaterialStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/MaterialStore.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/VisibilityModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/SavedViews.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/OpenHistory.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/OpenHistory.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/SavedViews.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/VisibilityModel.h"
    "${PROJECT_SOURCE_DIR}/src/app/worker/WorkerClient.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/worker/WorkerClient.h"
    "${PROJECT_SOURCE_DIR}/src/app/cache/CacheStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/CacheStore.h"
    "${PROJECT_SOURCE_DIR}/src/app/cache/SourceFingerprint.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/SourceFingerprint.h"
    "${PROJECT_SOURCE_DIR}/src/app/cache/OverrideStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/OverrideStore.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasurementController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasurementController.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasureGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasureGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/CaptureController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/CaptureController.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/SectionController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/SectionController.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/ExplodeController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/ExplodeController.h"
)
target_link_libraries(loupe-application-controller-tests PRIVATE loupe::core loupe::materials loupe::protocol loupe::sheet PNG::PNG Qt6::Concurrent Qt6::Core Qt6::Gui Qt6::Network Qt6::Sql Qt6::Svg Qt6::Test)
target_include_directories(loupe-application-controller-tests PRIVATE "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/tests")
target_compile_definitions(loupe-application-controller-tests PRIVATE LOUPE_WORKER_PATH="$<TARGET_FILE:loupe-worker>"
    LOUPE_FIXTURES_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures")
if(TARGET loupe-dwg)
    get_target_property(loupe_dwg_program loupe-dwg LOUPE_PROGRAM)
    add_dependencies(loupe-application-controller-tests loupe-dwg)
    target_compile_definitions(loupe-application-controller-tests PRIVATE LOUPE_DWG_PATH="${loupe_dwg_program}")
endif()
add_dependencies(loupe-application-controller-tests loupe-worker)
loupe_enable_warnings(loupe-application-controller-tests)

add_test(NAME application-controller COMMAND loupe-application-controller-tests -o application-controller.log,txt -o -,txt)
set_tests_properties(application-controller PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${_loupe_qpa_platform};QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-export-workspace-tests
    app/test_export_workspace_controller.cpp
    "${PROJECT_SOURCE_DIR}/src/app/export/ExportWorkspaceController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/export/ExportWorkspaceController.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/PickerComponents.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/PickerComponents.h"
)
target_link_libraries(loupe-export-workspace-tests PRIVATE loupe::core Qt6::Core Qt6::Test)
target_include_directories(loupe-export-workspace-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-export-workspace-tests)

add_test(NAME export-workspace COMMAND loupe-export-workspace-tests)

add_executable(loupe-drawing-workspace-tests
    app/test_drawing_workspace_controller.cpp
    "${PROJECT_SOURCE_DIR}/src/app/drawing/DrawingWorkspaceController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/drawing/DrawingWorkspaceController.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/PickerComponents.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/PickerComponents.h"
)
target_link_libraries(loupe-drawing-workspace-tests PRIVATE loupe::core Qt6::Core Qt6::Test)
target_include_directories(loupe-drawing-workspace-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-drawing-workspace-tests)

add_test(NAME drawing-workspace COMMAND loupe-drawing-workspace-tests)

add_executable(loupe-material-store-tests
    app/test_material_store.cpp
    "${PROJECT_SOURCE_DIR}/src/app/cache/MaterialStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/MaterialStore.h"
)
target_link_libraries(loupe-material-store-tests PRIVATE Qt6::Core Qt6::Sql Qt6::Test)
target_include_directories(loupe-material-store-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-material-store-tests)

add_test(NAME material-store COMMAND loupe-material-store-tests)
# MaterialStore throws when the QSQLITE driver cannot load. With shared Qt
# (Windows CI) the driver is a runtime plugin whose own sqlite3 dependency
# resolves through PATH, so this test needs the same runtime environment the
# other Qt-plugin-dependent tests already declare.
set_tests_properties(material-store PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${_loupe_qpa_platform};QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-worker-client-tests
    app/test_worker_client.cpp
    "${PROJECT_SOURCE_DIR}/src/app/worker/WorkerClient.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/worker/WorkerClient.h"
)
target_link_libraries(loupe-worker-client-tests PRIVATE loupe::protocol Qt6::Core Qt6::Network Qt6::Test)
target_include_directories(loupe-worker-client-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-worker-client-tests)

add_test(NAME worker-client COMMAND loupe-worker-client-tests)

add_executable(loupe-qml-smoke-tests
    qml/qml_smoke.cpp
    "${PROJECT_SOURCE_DIR}/src/app/platform/FileAssociation.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/platform/FileAssociation.h"
    "${PROJECT_SOURCE_DIR}/src/app/platform/SessionStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/platform/WindowManager.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/platform/UpdateController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/platform/UpdateController.h"
    "${PROJECT_SOURCE_DIR}/src/app/platform/WindowManager.h"
    "${PROJECT_SOURCE_DIR}/src/app/ApplicationController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/DwgConverter.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetController.h"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetEdit.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetEdit.h"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetExport.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetExport.h"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetMeasure.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetMeasure.h"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetText.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/edit/AssemblyEditor.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/edit/AssemblyEditor.h"
    "${PROJECT_SOURCE_DIR}/src/app/edit/AssemblyEdits.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/platform/StartupTrace.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/worker/WorkerLaunch.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/PartPalette.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/PartPalette.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/RemainingTimeEstimator.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/RemainingTimeEstimator.h"
    "${PROJECT_SOURCE_DIR}/src/app/ApplicationController.h"
    "${PROJECT_SOURCE_DIR}/src/app/DocumentTabs.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/DocumentTabs.h"
    "${PROJECT_SOURCE_DIR}/src/app/export/ExportWorkspaceController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/drawing/DrawingWorkspaceController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/drawing/DrawingWorkspaceController.h"
    "${PROJECT_SOURCE_DIR}/src/app/export/ExportWorkspaceController.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/PickerComponents.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/PickerComponents.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/ThemePreference.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/ThemePreference.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/AssemblyTreeModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/AssemblyTreeModel.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/MaterialLibraryModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/MaterialLibraryModel.h"
    "${PROJECT_SOURCE_DIR}/src/app/cache/MaterialStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/MaterialStore.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/VisibilityModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/SavedViews.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/OpenHistory.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/OpenHistory.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/SavedViews.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/VisibilityModel.h"
    "${PROJECT_SOURCE_DIR}/src/app/worker/WorkerClient.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/worker/WorkerClient.h"
    "${PROJECT_SOURCE_DIR}/src/app/cache/CacheStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/CacheStore.h"
    "${PROJECT_SOURCE_DIR}/src/app/cache/SourceFingerprint.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/SourceFingerprint.h"
    "${PROJECT_SOURCE_DIR}/src/app/cache/OverrideStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/OverrideStore.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasurementController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasurementController.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasureGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasureGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/CaptureController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/CaptureController.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/SectionController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/SectionController.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/ExplodeController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/ExplodeController.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/MeshGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/MeshGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/CadEdgeGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/CadEdgeGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/HandleRingGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/HandleRingGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/ExplodeLineGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/ExplodeLineGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/SectionMeshBuilder.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/SectionMeshBuilder.h"
    "${PROJECT_SOURCE_DIR}/src/app/platform/WindowChrome.h"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetView.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/sheet/SheetView.h"
)
qt_add_shaders(loupe-qml-smoke-tests "loupe-sheet-shaders-tests"
    PREFIX "/loupe/sheet"
    BASE "${PROJECT_SOURCE_DIR}/src/app/sheet"
    FILES
        "${PROJECT_SOURCE_DIR}/src/app/sheet/shaders/sheet-line.vert"
        "${PROJECT_SOURCE_DIR}/src/app/sheet/shaders/sheet-line.frag"
)
if(APPLE)
    target_sources(loupe-qml-smoke-tests PRIVATE "${PROJECT_SOURCE_DIR}/src/app/platform/WindowChrome.mm")
    find_library(loupe_appkit_framework AppKit REQUIRED)
    target_link_libraries(loupe-qml-smoke-tests PRIVATE ${loupe_appkit_framework})
else()
    target_sources(loupe-qml-smoke-tests PRIVATE "${PROJECT_SOURCE_DIR}/src/app/platform/WindowChrome.cpp")
    if(WIN32)
        # WindowChrome.cpp calls DwmSetWindowAttribute (native title-bar theme).
        target_link_libraries(loupe-qml-smoke-tests PRIVATE dwmapi)
        target_link_libraries(loupe-qml-smoke-tests PRIVATE shell32)
    endif()
endif()
if (MSVC)
    # Debug info in a separate .pdb, so a crash in these tests names the functions on its
    # stack: QTest's crash handler symbolicates through it. Without, it shows system frames only.
    target_compile_options(loupe-qml-smoke-tests PRIVATE /Zi)
    target_link_options(loupe-qml-smoke-tests PRIVATE /DEBUG)
endif()
target_link_libraries(loupe-qml-smoke-tests PRIVATE loupe::core loupe::materials loupe::protocol loupe::sheet PNG::PNG Qt6::Concurrent Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Quick3D Qt6::Network Qt6::Sql Qt6::Svg Qt6::Test)
if(NOT QT6_IS_SHARED_LIBS_BUILD)
    target_link_libraries(loupe-qml-smoke-tests PRIVATE
        Qt6::qtquick2plugin
        Qt6::qtquickcontrols2plugin
        Qt6::qquicklayoutsplugin
        Qt6::qtquickdialogsplugin
        Qt6::qquick3dplugin
    )
    if(APPLE)
        target_link_libraries(loupe-qml-smoke-tests PRIVATE
            Qt6::qtquickcontrols2macosstyleplugin
            Qt6::effectsplugin
            Qt6::qmlshapesplugin
        )
    endif()
endif()
target_include_directories(loupe-qml-smoke-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_compile_definitions(loupe-qml-smoke-tests PRIVATE
    LOUPE_MAIN_QML_PATH="${PROJECT_SOURCE_DIR}/src/app/qml/Main.qml"
    LOUPE_QML_DIR="${PROJECT_SOURCE_DIR}/src/app/qml"
    LOUPE_EXPORT_QML_DIR="${PROJECT_SOURCE_DIR}/src/app/qml/export"
    LOUPE_INSPECT_QML_DIR="${PROJECT_SOURCE_DIR}/src/app/qml/inspect"
    LOUPE_FIXTURES_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures"
)
loupe_enable_warnings(loupe-qml-smoke-tests)

# The smoke test drives real Quick3D scene setup, which needs surfaces and
# an RHI device. The surfaceless minimal platform crashes it and the
# offscreen platform deadlocks it, so on Windows it uses the real windows
# platform — CI runners provide a desktop session, and D3D11 falls back to
# the WARP software rasterizer without a GPU. The TIMEOUT turns any future
# hang into a three-minute failure instead of consuming the whole job
# budget (a hung run burned the full six-hour limit once).
if(WIN32)
    set(_loupe_smoke_qpa_platform "windows")
else()
    set(_loupe_smoke_qpa_platform "${_loupe_qpa_platform}")
endif()

# Also logged to a file: on Windows CI the test's console output has not reached the job
# log, so an intermittent failure there showed nothing at all. The release workflows print
# this file when the Test step fails.
add_test(NAME qml-smoke COMMAND loupe-qml-smoke-tests -o qml-smoke.log,txt -o -,txt)
set_tests_properties(qml-smoke PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=${_loupe_smoke_qpa_platform};QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins;QML2_IMPORT_PATH=${_loupe_qt_runtime_root}/qml"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-qml-tests
    qml/qml_tests_main.cpp
)
target_link_libraries(loupe-qml-tests PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::QuickTest)
if(NOT QT6_IS_SHARED_LIBS_BUILD)
    target_link_libraries(loupe-qml-tests PRIVATE
        Qt6::qtquick2plugin
        Qt6::QuickTestplugin
        Qt6::qtquickcontrols2plugin
        Qt6::qquicklayoutsplugin
        Qt6::qquick3dplugin
    )
    if(APPLE)
        target_link_libraries(loupe-qml-tests PRIVATE
            Qt6::qtquickcontrols2macosstyleplugin
            Qt6::effectsplugin
            Qt6::qmlshapesplugin
        )
    endif()
endif()
target_compile_definitions(loupe-qml-tests PRIVATE QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/qml")
loupe_enable_warnings(loupe-qml-tests)

add_test(NAME qml-inspection-tools COMMAND loupe-qml-tests)
set_tests_properties(qml-inspection-tools PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${_loupe_qpa_platform};QT_QUICK_BACKEND=software;QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins;QML2_IMPORT_PATH=${_loupe_qt_runtime_root}/qml"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-saved-views-tests
    app/test_saved_views.cpp
    "${PROJECT_SOURCE_DIR}/src/app/models/SavedViews.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/SavedViews.h"
)
target_link_libraries(loupe-saved-views-tests PRIVATE Qt6::Core Qt6::Test)
target_include_directories(loupe-saved-views-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-saved-views-tests)

add_test(NAME saved-views COMMAND loupe-saved-views-tests)

add_executable(loupe-assembly-edits-tests
    app/test_assembly_edits.cpp
    "${PROJECT_SOURCE_DIR}/src/app/edit/AssemblyEditor.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/edit/AssemblyEditor.h"
    "${PROJECT_SOURCE_DIR}/src/app/edit/AssemblyEdits.cpp"
)
target_link_libraries(loupe-assembly-edits-tests PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
target_include_directories(loupe-assembly-edits-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-assembly-edits-tests)

add_test(NAME assembly-edits COMMAND loupe-assembly-edits-tests)

add_executable(loupe-assembly-tree-tests
    app/test_assembly_tree_model.cpp
    "${PROJECT_SOURCE_DIR}/src/app/models/AssemblyTreeModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/AssemblyTreeModel.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/SelectionModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/SelectionModel.h"
)
target_link_libraries(loupe-assembly-tree-tests PRIVATE Qt6::Core Qt6::Test)
target_include_directories(loupe-assembly-tree-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-assembly-tree-tests)

add_test(NAME assembly-tree COMMAND loupe-assembly-tree-tests)

add_executable(loupe-scene-model-tests
    app/test_scene_model.cpp
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasureGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasureGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/MeshGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/MeshGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/SectionMeshBuilder.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/SectionMeshBuilder.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/CadEdgeGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/CadEdgeGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/HandleRingGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/HandleRingGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/ExplodeLineGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/ExplodeLineGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/DefinitionInstances.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/DefinitionInstances.h"
    "${PROJECT_SOURCE_DIR}/src/app/render/SceneModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/SceneModel.h"
)
target_link_libraries(loupe-scene-model-tests PRIVATE loupe::protocol Qt6::Concurrent Qt6::Core Qt6::Gui Qt6::Quick3D Qt6::Test)
target_include_directories(loupe-scene-model-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-scene-model-tests)

add_test(NAME scene-model COMMAND loupe-scene-model-tests)
set_tests_properties(scene-model PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${_loupe_qpa_platform};QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins;QML2_IMPORT_PATH=${_loupe_qt_runtime_root}/qml"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-part-palette-tests
    app/test_part_palette.cpp
    "${PROJECT_SOURCE_DIR}/src/app/render/PartPalette.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/render/PartPalette.h"
)
target_link_libraries(loupe-part-palette-tests PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
target_include_directories(loupe-part-palette-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-part-palette-tests)
add_test(NAME part-palette COMMAND loupe-part-palette-tests)
set_tests_properties(part-palette PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${_loupe_qpa_platform};QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-file-open-tests
    app/test_file_open_router.cpp
    "${PROJECT_SOURCE_DIR}/src/app/platform/FileOpenRouter.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/platform/FileOpenRouter.h"
)
target_link_libraries(loupe-file-open-tests PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Test)
target_include_directories(loupe-file-open-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-file-open-tests)
add_test(NAME file-open COMMAND loupe-file-open-tests)
set_tests_properties(file-open PROPERTIES
    # Without a console Qt on Windows logs to the debugger, so a failure printed nothing.
    ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1;QT_QPA_PLATFORM=${_loupe_qpa_platform};QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-remaining-time-tests
    app/test_remaining_time_estimator.cpp
    "${PROJECT_SOURCE_DIR}/src/app/models/RemainingTimeEstimator.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/RemainingTimeEstimator.h"
)
target_link_libraries(loupe-remaining-time-tests PRIVATE Qt6::Core Qt6::Test)
target_include_directories(loupe-remaining-time-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-remaining-time-tests)
add_test(NAME remaining-time COMMAND loupe-remaining-time-tests)
set_tests_properties(remaining-time PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${_loupe_qpa_platform};QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-visibility-model-tests
    app/test_visibility_model.cpp
    "${PROJECT_SOURCE_DIR}/src/app/models/VisibilityModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/VisibilityModel.h"
)
target_link_libraries(loupe-visibility-model-tests PRIVATE Qt6::Core Qt6::Test)
target_include_directories(loupe-visibility-model-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-visibility-model-tests)

add_test(NAME visibility-model COMMAND loupe-visibility-model-tests)

add_executable(loupe-override-store-tests
    app/test_override_store.cpp
    "${PROJECT_SOURCE_DIR}/src/app/cache/OverrideStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/OverrideStore.h"
    "${PROJECT_SOURCE_DIR}/src/app/models/UnitReviewModel.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/models/UnitReviewModel.h"
)
target_link_libraries(loupe-override-store-tests PRIVATE Qt6::Core Qt6::Gui Qt6::Sql Qt6::Test)
target_include_directories(loupe-override-store-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-override-store-tests)

add_test(NAME override-store COMMAND loupe-override-store-tests)
set_tests_properties(override-store PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${_loupe_qpa_platform};QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-inspection-tools-tests
    app/test_inspection_tools.cpp
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasurementController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasurementController.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasureGeometry.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/MeasureGeometry.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/CaptureController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/CaptureController.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/SectionController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/SectionController.h"
    "${PROJECT_SOURCE_DIR}/src/app/tools/ExplodeController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/tools/ExplodeController.h"
)
target_link_libraries(loupe-inspection-tools-tests PRIVATE PNG::PNG Qt6::Core Qt6::Gui Qt6::Test)
target_include_directories(loupe-inspection-tools-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-inspection-tools-tests)

add_test(NAME inspection-tools COMMAND loupe-inspection-tools-tests)
set_tests_properties(inspection-tools PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${_loupe_qpa_platform};QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-update-controller-tests
    app/test_update_controller.cpp
    "${PROJECT_SOURCE_DIR}/src/app/platform/UpdateController.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/platform/UpdateController.h"
    "${PROJECT_SOURCE_DIR}/src/app/platform/TempHygiene.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/platform/TempHygiene.h"
)
target_link_libraries(loupe-update-controller-tests PRIVATE Qt6::Core Qt6::Test)
target_include_directories(loupe-update-controller-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_compile_definitions(loupe-update-controller-tests PRIVATE LOUPE_VERSION="0.1.5" LOUPE_RELEASE_LABEL="v0.1.5-beta.6"
    LOUPE_SOURCE_DIR="${PROJECT_SOURCE_DIR}" LOUPE_PROJECT_VERSION="${PROJECT_VERSION}")
loupe_enable_warnings(loupe-update-controller-tests)

add_test(NAME update-controller COMMAND loupe-update-controller-tests -o update-controller.log,txt -o -,txt)
set_tests_properties(update-controller PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${_loupe_qpa_platform};QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)

add_executable(loupe-cache-store-tests
    app/test_cache_store.cpp
    "${PROJECT_SOURCE_DIR}/src/app/cache/CacheKey.h"
    "${PROJECT_SOURCE_DIR}/src/app/cache/CacheStore.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/CacheStore.h"
)
target_link_libraries(loupe-cache-store-tests PRIVATE Qt6::Core Qt6::Sql Qt6::Test)
target_include_directories(loupe-cache-store-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-cache-store-tests)

add_test(NAME cache-store COMMAND loupe-cache-store-tests)

add_executable(loupe-source-fingerprint-tests
    app/test_source_fingerprint.cpp
    "${PROJECT_SOURCE_DIR}/src/app/cache/SourceFingerprint.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/cache/SourceFingerprint.h"
)
target_link_libraries(loupe-source-fingerprint-tests PRIVATE Qt6::Core Qt6::Test)
target_include_directories(loupe-source-fingerprint-tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-source-fingerprint-tests)

add_test(NAME source-fingerprint COMMAND loupe-source-fingerprint-tests)
set_tests_properties(cache-store PROPERTIES
    ENVIRONMENT "QT_PLUGIN_PATH=${_loupe_qt_runtime_root}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_loupe_qt_runtime_bin}"
)
