cmake_minimum_required(VERSION 3.25)
cmake_policy(SET CMP0141 NEW)
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)
project(foo_colorfacet LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")

# Avoid mspdbsrv.exe (/Zi) issues in sandboxed builds by using embedded debug info (/Z7)
if(MSVC)
    string(REGEX REPLACE "/Z[iI]" "/Z7" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    string(REGEX REPLACE "/Z[iI]" "/Z7" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
    string(REGEX REPLACE "/Z[iI]" "/Z7" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
    add_compile_options(/utf-8 /EHsc)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

set(SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/sdk")

# --- pfc static library ---
file(GLOB PFC_SOURCES "${SDK_ROOT}/pfc/*.cpp")
list(FILTER PFC_SOURCES EXCLUDE REGEX ".*(nix|mac|apple|stdafx)\\.cpp$")
add_library(pfc STATIC ${PFC_SOURCES})
target_include_directories(pfc PUBLIC "${SDK_ROOT}")
target_compile_definitions(pfc PRIVATE PFC_WINDOWS_DESKTOP_APP)

# --- foobar2000_SDK static library ---
file(GLOB FB2K_SDK_SOURCES "${SDK_ROOT}/foobar2000/SDK/*.cpp")
list(FILTER FB2K_SDK_SOURCES EXCLUDE REGEX ".*(stdafx|mac|apple)\\.cpp$")
add_library(foobar2000_SDK STATIC ${FB2K_SDK_SOURCES})
target_include_directories(foobar2000_SDK PUBLIC
    "${SDK_ROOT}"
    "${SDK_ROOT}/foobar2000"
    "${SDK_ROOT}/foobar2000/SDK"
)
target_link_libraries(foobar2000_SDK PUBLIC pfc)

# --- foobar2000_component_client static library ---
file(GLOB FB2K_CLIENT_SOURCES "${SDK_ROOT}/foobar2000/foobar2000_component_client/*.cpp")
add_library(foobar2000_component_client STATIC ${FB2K_CLIENT_SOURCES})
target_include_directories(foobar2000_component_client PUBLIC
    "${SDK_ROOT}"
    "${SDK_ROOT}/foobar2000"
)
target_link_libraries(foobar2000_component_client PUBLIC foobar2000_SDK)

# --- foo_colorfacet component DLL ---
add_library(foo_colorfacet SHARED
    src/main.cpp
    src/colorfacet_config.cpp
    src/facet_model.cpp
    src/art_cache.cpp
    src/preferences_page.cpp
    src/pane_view.cpp
    src/colorfacet_elem.cpp
)

target_include_directories(foo_colorfacet PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${SDK_ROOT}"
    "${SDK_ROOT}/foobar2000"
)

target_link_libraries(foo_colorfacet PRIVATE
    foobar2000_component_client
    foobar2000_SDK
    pfc
    "${SDK_ROOT}/foobar2000/shared/shared-x64.lib"
    d2d1
    dwrite
    windowscodecs
    comctl32
    uxtheme
    dwmapi
    ole32
    shlwapi
    gdi32
    user32
)

set_target_properties(foo_colorfacet PROPERTIES
    PREFIX ""
    OUTPUT_NAME "foo_colorfacet"
    SUFFIX ".dll"
)

# --- foo_colorfacet_art standalone Artwork Downloader component DLL ---
add_library(foo_colorfacet_art SHARED
    src/art_downloader_main.cpp
    src/downloader_config.cpp
    src/art_downloader.cpp
    src/downloader_window.cpp
    src/match_picker.cpp
    src/downloader_prefs_page.cpp
)

target_include_directories(foo_colorfacet_art PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${SDK_ROOT}"
    "${SDK_ROOT}/foobar2000"
)

target_link_libraries(foo_colorfacet_art PRIVATE
    foobar2000_component_client
    foobar2000_SDK
    pfc
    "${SDK_ROOT}/foobar2000/shared/shared-x64.lib"
    d2d1
    dwrite
    windowscodecs
    comctl32
    uxtheme
    dwmapi
    ole32
    shlwapi
    gdi32
    user32
)

set_target_properties(foo_colorfacet_art PROPERTIES
    PREFIX ""
    OUTPUT_NAME "foo_colorfacet_art"
    SUFFIX ".dll"
)
