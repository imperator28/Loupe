# loupe-dwg turns a DWG into DXF, which Loupe reads itself. It is C#, compiled ahead of time
# into one program that needs no .NET where it runs; building it needs the .NET 10 SDK.
# Without one Loupe is built all the same, and says so when a DWG is opened.
set(LOUPE_DWG "AUTO" CACHE STRING "Build the DWG reader: ON, OFF, or AUTO for when the .NET 10 SDK is there")
set_property(CACHE LOUPE_DWG PROPERTY STRINGS AUTO ON OFF)
if(LOUPE_DWG STREQUAL "OFF")
    return()
endif()

find_program(LOUPE_DOTNET dotnet)
set(loupe_dotnet_10 FALSE)
if(LOUPE_DOTNET)
    execute_process(COMMAND "${LOUPE_DOTNET}" --list-sdks OUTPUT_VARIABLE loupe_dotnet_sdks ERROR_QUIET)
    if(loupe_dotnet_sdks MATCHES "(^|\n)10\\.")
        set(loupe_dotnet_10 TRUE)
    endif()
endif()
if(NOT loupe_dotnet_10)
    if(LOUPE_DWG STREQUAL "AUTO")
        message(STATUS "No .NET 10 SDK: building without the DWG reader")
        return()
    endif()
    message(FATAL_ERROR "LOUPE_DWG is ON and no .NET 10 SDK was found")
endif()

if(WIN32)
    set(loupe_dwg_runtime "win-x64")
elseif(APPLE)
    # The architecture being built for, which on a release may not be the one building.
    if(CMAKE_OSX_ARCHITECTURES MATCHES "x86_64" OR (NOT CMAKE_OSX_ARCHITECTURES AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64"))
        set(loupe_dwg_runtime "osx-x64")
    else()
        set(loupe_dwg_runtime "osx-arm64")
    endif()
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    set(loupe_dwg_runtime "linux-arm64")
else()
    set(loupe_dwg_runtime "linux-x64")
endif()

set(loupe_dwg_out "${CMAKE_CURRENT_BINARY_DIR}/publish")
set(loupe_dwg_program "${loupe_dwg_out}/loupe-dwg${CMAKE_EXECUTABLE_SUFFIX}")
# Built from a copy: dotnet leaves its bin and obj folders beside the project.
set(loupe_dwg_project "${CMAKE_CURRENT_BINARY_DIR}/project")
set(loupe_dwg_sources Program.cs loupe-dwg.csproj)
list(TRANSFORM loupe_dwg_sources PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
add_custom_command(
    OUTPUT "${loupe_dwg_program}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${loupe_dwg_project}"
    COMMAND "${CMAKE_COMMAND}" -E copy ${loupe_dwg_sources} "${loupe_dwg_project}"
    COMMAND "${CMAKE_COMMAND}" -E env DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1
        "${LOUPE_DOTNET}" publish "${loupe_dwg_project}/loupe-dwg.csproj" -c Release -r ${loupe_dwg_runtime}
        -o "${loupe_dwg_out}"
    DEPENDS ${loupe_dwg_sources}
    COMMENT "Building the DWG reader (loupe-dwg)"
    VERBATIM
)
add_custom_target(loupe-dwg ALL DEPENDS "${loupe_dwg_program}")
set_target_properties(loupe-dwg PROPERTIES LOUPE_PROGRAM "${loupe_dwg_program}")
