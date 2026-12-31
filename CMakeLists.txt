cmake_minimum_required(VERSION 3.20)

# POST_BUILD runs this file in script mode, without configuring the project again.
if(CMAKE_SCRIPT_MODE_FILE)
    if(NOT EXISTS "${WEBMAP_SOURCE}/index.html" OR NOT WEBMAP_DEST)
        message(FATAL_ERROR "Invalid webmap paths: ${WEBMAP_SOURCE} -> ${WEBMAP_DEST}")
    endif()

    if(CMAKE_HOST_WIN32)
        find_program(ROBOCOPY robocopy.exe HINTS "$ENV{SystemRoot}/System32")
    endif()
    # Keep locally generated airport tiles and their manifest together when
    # repackaging a web root that otherwise ships the older fallback dataset.
    set(geo "assets/geojson")
    if(EXISTS "${WEBMAP_DEST}/${geo}/tiles_manifest.json"
       AND IS_DIRECTORY "${WEBMAP_DEST}/${geo}/tiled_small/airport_markings"
       AND NOT IS_DIRECTORY "${WEBMAP_SOURCE}/${geo}/tiled_small/airport_markings")
        file(TO_NATIVE_PATH "${WEBMAP_SOURCE}/${geo}" geo_source)
        set(robocopy_exclusions /XD "${geo_source}")
        set(copy_exclusions PATTERN "geojson" EXCLUDE)
    endif()
    if(ROBOCOPY)
        # Copy changed files without purging runtime downloads.
        set(log "${CMAKE_CURRENT_BINARY_DIR}/webmap-copy.log")
        execute_process(
            COMMAND "${ROBOCOPY}" "${WEBMAP_SOURCE}" "${WEBMAP_DEST}"
                /E /XJ /R:3 /W:1 /NP /NDL /NJH /NJS "/UNILOG:${log}" ${robocopy_exclusions}
            RESULT_VARIABLE result
            OUTPUT_QUIET
        )
        # Robocopy uses exit codes 0 through 7 for successful copies.
        if(NOT result MATCHES "^[0-7]$")
            message(FATAL_ERROR "Webmap copy failed (${result}): ${WEBMAP_SOURCE} -> ${WEBMAP_DEST}\nSee ${log}")
        endif()
    else()
        file(COPY "${WEBMAP_SOURCE}/" DESTINATION "${WEBMAP_DEST}" ${copy_exclusions})
    endif()
    return()
endif()

project(FlightMap VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# X-Plane plugins must statically link the MSVC runtime
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# ========== Options ==========
option(BUILD_XPLM_PLUGIN "Build X-Plane 12 .xpl plugin" ON)
option(BUILD_DESKTOP_TEST "Build desktop test executable" ON)

# ========== Output directory ==========
set(FLIGHTMAP_OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/FlightMap")

# Keep the desktop web root and the deployable plugin on the same copy policy.
function(copy_webmap target destination)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DWEBMAP_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/res/webmap"
            "-DWEBMAP_DEST=${destination}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
        COMMENT "Copying web resources for ${target}"
        VERBATIM
    )
endfunction()

# Never expose the databases or development inputs through the HTTP web root.
function(copy_takeoff target root)
    set(perf "${CMAKE_CURRENT_SOURCE_DIR}/src/performance")
    set(db "${perf}/db/aircraft.dat" "${perf}/db/runways.dat")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${root}/webmap/takeoff" "${root}/performance"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${perf}/takeoff.html" "${perf}/takeoff.css" "${perf}/takeoff.js"
            "${root}/webmap/takeoff"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${db}
            "${root}/performance"
        VERBATIM)
endfunction()

# ========== X-Plane SDK ==========
if(BUILD_XPLM_PLUGIN)
    if(NOT DEFINED XPLM_SDK_DIR)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/SDK4.4.0r2/CHeaders/XPLM/XPLMPlugin.h")
            set(XPLM_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/SDK4.4.0r2" CACHE PATH "Path to X-Plane SDK root")
        else()
            set(XPLM_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/SDK" CACHE PATH "Path to X-Plane SDK root")
        endif()
    endif()
    if(NOT EXISTS "${XPLM_SDK_DIR}/CHeaders/XPLM/XPLMPlugin.h")
        message(WARNING "X-Plane SDK not found at ${XPLM_SDK_DIR}")
    endif()
endif()

# ========== Source files ==========
set(NAV_SOURCES
    src/nav/NavDataService.cpp
    src/nav/CifpParser.cpp
    src/nav/RouteFinder.cpp
    src/nav/FmsExporter.cpp
)

set(NAV_HEADERS
    src/nav/NavDataService.h
    src/nav/CifpParser.h
    src/nav/RouteFinder.h
    src/nav/FmsExporter.h
)

set(CORE_SOURCES
    src/core/Plugin.cpp
    src/core/Log.cpp
    src/core/FlightMapBriefInterceptor.cpp
)

set(CORE_HEADERS
    src/core/Plugin.h
    src/core/FlightMapBriefInterceptor.h
)

set(BROWSER_SOURCES
    src/browser/MapBrowser.cpp
)

set(BROWSER_HEADERS
    src/browser/MapBrowser.h
)

set(BRIDGE_SOURCES
    src/performance/Database.cpp
    src/performance/Calibration.cpp
    src/performance/Engine.cpp
    src/performance/Takeoff.cpp
    src/performance/Landing.cpp
    src/bridge/JsBridge.cpp
    src/bridge/HttpServer.cpp
    src/bridge/BriefingStore.cpp
    src/bridge/MapCache.cpp
    src/bridge/FlightMapBriefXmlToJson.cpp
)

set(BRIDGE_HEADERS
    src/bridge/BriefingStore.h
    src/bridge/JsBridge.h
    src/bridge/MapCache.h
    src/bridge/FlightMapBriefXmlToJson.h
)

# ========== Nav static library ==========
add_library(flightmap_nav STATIC
    ${NAV_SOURCES}
    ${NAV_HEADERS}
)

target_include_directories(flightmap_nav PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_definitions(flightmap_nav PRIVATE NAVDATA_STATIC_LIB)

# Propagate XPLM log capability to nav library when building for X-Plane
if(BUILD_XPLM_PLUGIN)
    target_compile_definitions(flightmap_nav PUBLIC BUILD_XPLM_PLUGIN)
    target_include_directories(flightmap_nav PUBLIC "${XPLM_SDK_DIR}/CHeaders/XPLM")
endif()

# ========== GRIB2 decoder (adapted from NCEPLIBS-g2c, C++) ==========
file(GLOB GRIB2_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/nav/grib2/*.cpp")
list(APPEND NAV_SOURCES ${GRIB2_SOURCES})
target_sources(flightmap_nav PRIVATE ${GRIB2_SOURCES})

# Single-component, lossless JPEG 2000 profile used by the GRIB2 chart reader.
if(BUILD_DESKTOP_TEST OR (WIN32 AND BUILD_XPLM_PLUGIN))
    add_subdirectory(src/nav/openjpeg)
endif()

# ========== X-Plane .xpl plugin ==========
if(BUILD_XPLM_PLUGIN)
    add_library(flightmap_xpl MODULE
        ${CORE_SOURCES}
        ${CORE_HEADERS}
        ${BROWSER_SOURCES}
        ${BROWSER_HEADERS}
        ${BRIDGE_SOURCES}
        ${BRIDGE_HEADERS}
    )

    target_include_directories(flightmap_xpl PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )

    # X-Plane SDK headers
    if(EXISTS "${XPLM_SDK_DIR}/CHeaders/XPLM")
        target_include_directories(flightmap_xpl PRIVATE
            "${XPLM_SDK_DIR}/CHeaders/XPLM"
            "${XPLM_SDK_DIR}/CHeaders/Widgets"
        )
    endif()

    target_link_libraries(flightmap_xpl PRIVATE flightmap_nav)

    target_compile_definitions(flightmap_xpl PRIVATE BUILD_XPLM_PLUGIN NOMINMAX)

    # XPLM platform macro
    if(WIN32)
        target_link_libraries(flightmap_xpl PRIVATE flightmap_openjpeg)
        target_compile_definitions(flightmap_xpl PRIVATE IBM=1)
    elseif(APPLE)
        target_compile_definitions(flightmap_xpl PRIVATE APL=1)
    else()
        target_compile_definitions(flightmap_xpl PRIVATE LIN=1)
    endif()

    # XPLM API versions
    target_compile_definitions(flightmap_xpl PRIVATE
        XPLM200=1 XPLM210=1 XPLM300=1 XPLM301=1
        XPLM400=1 XPLM410=1 XPLM420=1 XPLM430=1 XPLM440=1
    )

    if(WIN32)
        set_target_properties(flightmap_xpl PROPERTIES
            SUFFIX ".xpl"
            PREFIX ""
        )

        # Keep the MinGW build self-contained (no libstdc++/libgcc runtime DLLs)
        if(MINGW)
            target_link_options(flightmap_xpl PRIVATE
                -static -static-libgcc -static-libstdc++
            )
        endif()

        # XPLM library
        if(EXISTS "${XPLM_SDK_DIR}/Libraries/Win/XPLM_64.lib")
            target_link_libraries(flightmap_xpl PRIVATE
                "${XPLM_SDK_DIR}/Libraries/Win/XPLM_64.lib"
            )
        endif()

        # Winsock (embedded HTTP server)
        target_link_libraries(flightmap_xpl PRIVATE ws2_32 bcrypt)
    endif()

    copy_webmap(flightmap_xpl "$<TARGET_FILE_DIR:flightmap_xpl>/res/webmap")
    copy_takeoff(flightmap_xpl "$<TARGET_FILE_DIR:flightmap_xpl>/res")
endif()

# ========== Desktop test ==========
if(BUILD_DESKTOP_TEST)
    enable_testing()
    add_executable(flightmap_j2k_test test/J2kDecoderTest.cpp)
    target_include_directories(flightmap_j2k_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(flightmap_j2k_test PRIVATE flightmap_openjpeg)
    add_test(NAME grib2_jpeg2000 COMMAND flightmap_j2k_test)

    add_executable(flightmap_desktop
        test/main.cpp
        test/NavDataService_Test.cpp
    )

    target_include_directories(flightmap_desktop PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )

    target_link_libraries(flightmap_desktop PRIVATE flightmap_nav)
    if(WIN32)
        target_link_libraries(flightmap_desktop PRIVATE ws2_32)
    endif()
    if(MINGW)
        target_link_options(flightmap_desktop PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
endif()

# ========== Package target ==========
add_custom_target(package_flightmap ALL COMMENT "Packaging FlightMap plugin...")

if(BUILD_XPLM_PLUGIN)
    add_dependencies(package_flightmap flightmap_xpl)
    add_custom_command(TARGET package_flightmap POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${FLIGHTMAP_OUTPUT_DIR}/win_x64"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:flightmap_xpl>"
            "${FLIGHTMAP_OUTPUT_DIR}/win_x64/flightmap.xpl"
        COMMENT "  -> FlightMap/win_x64/flightmap.xpl"
    )
endif()

copy_webmap(package_flightmap "${FLIGHTMAP_OUTPUT_DIR}/res/webmap")
copy_takeoff(package_flightmap "${FLIGHTMAP_OUTPUT_DIR}/res")

add_custom_command(TARGET package_flightmap POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${FLIGHTMAP_OUTPUT_DIR}/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/download_ofm_tiles.js"
        "${FLIGHTMAP_OUTPUT_DIR}/tools/download_ofm_tiles.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/generate_aviation_geojson.js"
        "${FLIGHTMAP_OUTPUT_DIR}/tools/generate_aviation_geojson.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/tile_geojson.js"
        "${FLIGHTMAP_OUTPUT_DIR}/tools/tile_geojson.js"
    COMMENT "  -> FlightMap/tools/ (only runtime-used tools)"
)

# ========== Compiler options ==========
if(MSVC)
    add_compile_options(/W3 /utf-8)
else()
    add_compile_options(-Wall -Wextra)
endif()
