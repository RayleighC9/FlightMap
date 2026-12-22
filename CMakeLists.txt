cmake_minimum_required(VERSION 3.20)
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
)

set(CORE_HEADERS
    src/core/Plugin.h
)

set(BROWSER_SOURCES
    src/browser/MapBrowser.cpp
)

set(BROWSER_HEADERS
    src/browser/MapBrowser.h
)

set(BRIDGE_SOURCES
    src/bridge/JsBridge.cpp
    src/bridge/HttpServer.cpp
)

set(BRIDGE_HEADERS
    src/bridge/JsBridge.h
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
        target_link_libraries(flightmap_xpl PRIVATE ws2_32)
    endif()

    # Copy web resources (skip unchanged files; assets/tiles is large)
    add_custom_command(TARGET flightmap_xpl POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/res/webmap"
            "$<TARGET_FILE_DIR:flightmap_xpl>/res/webmap"
        COMMENT "Copying web resources"
    )
endif()

# ========== Desktop test ==========
if(BUILD_DESKTOP_TEST)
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

add_custom_command(TARGET package_flightmap POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${FLIGHTMAP_OUTPUT_DIR}/res/webmap"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/res/webmap"
        "${FLIGHTMAP_OUTPUT_DIR}/res/webmap"
    COMMENT "  -> FlightMap/res/webmap/"
)

add_custom_command(TARGET package_flightmap POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${FLIGHTMAP_OUTPUT_DIR}/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/download_tiles.ps1"
        "${FLIGHTMAP_OUTPUT_DIR}/tools/download_tiles.ps1"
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
