add_library(loupe-core STATIC
    domain/StableId.cpp
    drawing/DrawingContour.cpp
    drawing/DrawingExporter.cpp
    drawing/DrawingPlan.cpp
    drawing/DrawingPreview.cpp
    drawing/DrawingProjector.cpp
    drawing/DrawingValidator.cpp
    drawing/DrawingWriter.cpp
    drawing/DxfWriter.cpp
    drawing/PdfWriter.cpp
    drawing/SvgWriter.cpp
    export/ExportPlan.cpp
    export/OutputNaming.cpp
    export/ShapeColors.cpp
    export/ShapeSelection.cpp
    export/AssemblyExporter.cpp
    export/AssemblyStructure.cpp
    export/DatumAxes.cpp
    export/StepExporter.cpp
    export/StlExporter.cpp
    import/SameParts.cpp
    import/StepImporter.cpp
    inspection/GeometryAnalysis.cpp
    inspection/TopologyAnalysis.cpp
    report/EvidenceWriter.cpp
    units/UnitPolicy.cpp
    validation/OutputValidator.cpp
)
add_library(loupe::core ALIAS loupe-core)

add_library(loupe-materials STATIC
    inspection/MaterialProperties.cpp
    inspection/MaterialProperties.h
)
add_library(loupe::materials ALIAS loupe-materials)
target_include_directories(loupe-materials PUBLIC "${PROJECT_SOURCE_DIR}/src")
loupe_enable_warnings(loupe-materials)

target_include_directories(loupe-core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(loupe-core
    PUBLIC
        nlohmann_json::nlohmann_json
        xxHash::xxhash
        TKXCAF
        TKDESTEP
        TKCAF
        TKBRep
        TKPrim
        TKMesh
        TKDESTL
        # 2D drawing export: TKHLR provides hidden-line removal (the projection
        # engine), TKGeomBase the exact spline decomposition and controlled
        # tessellation, TKShHealing the edge-to-wire stitching, TKTopAlgo the
        # BRepLib plane the HLR result is expressed on. All four already arrive
        # transitively through TKXCAF -> TKVCAF -> TKV3d and are already packaged
        # in releases; listing them makes the dependency explicit rather than
        # incidental. No vcpkg.json change and no new shipped library.
        TKHLR
        TKGeomBase
        TKShHealing
        TKTopAlgo
    PRIVATE
        Qt6::Core
)

loupe_enable_warnings(loupe-core)

# Opened 2D drawings. Needs neither Qt nor OpenCASCADE, so opening one waits for neither.
add_library(loupe-sheet STATIC
    sheet/DxfReader.cpp
    sheet/DxfWriter.cpp
    sheet/SheetDocument.cpp
    sheet/SheetDocument.h
    sheet/SheetNotes.cpp
    sheet/SheetNotes.h
    sheet/SheetRegion.cpp
    sheet/SheetScene.cpp
    sheet/SheetScene.h
)
add_library(loupe::sheet ALIAS loupe-sheet)
target_include_directories(loupe-sheet PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(loupe-sheet PUBLIC cxx_std_23)
loupe_enable_warnings(loupe-sheet)
if(MSVC)
    target_compile_options(loupe-sheet PRIVATE /utf-8) # labels such as ΔX
endif()
# Names in old drawings are in an old code page, which the app converts with iconv: a library of
# its own on macOS.
if(NOT WIN32)
    find_package(Iconv REQUIRED)
    target_link_libraries(loupe-sheet INTERFACE Iconv::Iconv)
endif()
