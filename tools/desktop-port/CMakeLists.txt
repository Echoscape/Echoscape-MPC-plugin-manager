# ECHOSCAPE desktop port - CLAP + VST3 from an MPC plugin's own source
#
#   cmake -S desktop -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build --config Release
#
# The CLAP SDK, clap-wrapper and the VST3 SDK (all MIT) are downloaded at configure time.
# To build offline, pass -DCLAP_WRAPPER_ROOT=... -DCLAP_SDK_ROOT=... -DVST3_SDK_ROOT=...
cmake_minimum_required(VERSION 3.21)

set(CMAKE_OSX_DEPLOYMENT_TARGET 10.13 CACHE STRING "")
# Desktop port (CLAP + VST3) of any ECHOSCAPE MPC plugin written for the MPC Plugin Builder SDK framework.
# The plugin's own MPC source is compiled unchanged against the bridge in bridge/. Configure with:
#   -DPLUGIN_SRC=<path to the plugin's main .cpp> -DPRODUCT_NAME="Glaze" -DPLUGIN_SLUG=glaze -DPLUGIN_VERSION=1.0.0
#   -DECHO_IS_INSTRUMENT=0|1 -DECHO_FEATURES="audio-effect,stereo" [-DECHO_DESCRIPTION=...] [-DECHO_CONTENT_DIRS=...]
# (tools/desktop-port/build_all.sh does this for every plugin in plugins.json.)
if (NOT PLUGIN_VERSION)
    set(PLUGIN_VERSION 1.0.0)
endif()
project(echoscape-${PLUGIN_SLUG} VERSION ${PLUGIN_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(PRODUCT_VENDOR "ECHOSCAPE")
get_filename_component(PLUGIN_SRC_DIR "${PLUGIN_SRC}" DIRECTORY)

# --- SDKs ----------------------------------------------------------------------------------------
include(FetchContent)
if (POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)   # FetchContent_Populate: clap-wrapper is added below, excluded from "all"
endif()
if (NOT CLAP_WRAPPER_ROOT)
    FetchContent_Declare(clap-wrapper
        GIT_REPOSITORY https://github.com/free-audio/clap-wrapper.git
        GIT_TAG c3a2531a5e66572b4246fc64271e2103d0de37bb
        GIT_SHALLOW FALSE)
    FetchContent_GetProperties(clap-wrapper)
    if (NOT clap-wrapper_POPULATED)
        FetchContent_Populate(clap-wrapper)
    endif()
    set(CLAP_WRAPPER_ROOT ${clap-wrapper_SOURCE_DIR})
endif()
if (NOT CLAP_SDK_ROOT OR NOT VST3_SDK_ROOT)
    set(CLAP_WRAPPER_DOWNLOAD_DEPENDENCIES TRUE CACHE BOOL "" FORCE)
endif()
add_subdirectory(${CLAP_WRAPPER_ROOT} clap-wrapper EXCLUDE_FROM_ALL)

# --- the plugin: MPC source + desktop bridge ------------------------------------------------------
add_library(plugin-impl STATIC
    ${PLUGIN_SRC}
    bridge/clap_bridge.cpp)
target_include_directories(plugin-impl PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/framework
    ${CMAKE_CURRENT_SOURCE_DIR}/bridge
    ${PLUGIN_SRC_DIR} ${PLUGIN_INCLUDES})
set(ECHO_CLAP_ID "com.echoscape.${PLUGIN_SLUG}")
set(ECHO_URL "https://www.thumpermusic.us/")
if (NOT ECHO_DESCRIPTION)
    set(ECHO_DESCRIPTION "${PRODUCT_NAME} by ECHOSCAPE")
endif()
if (NOT DEFINED ECHO_IS_INSTRUMENT)
    set(ECHO_IS_INSTRUMENT 0)
endif()
if (NOT ECHO_FEATURES)
    set(ECHO_FEATURES "audio-effect,stereo")
endif()
if (NOT DEFINED ECHO_CONTENT_DIRS)
    set(ECHO_CONTENT_DIRS "Content")
endif()
configure_file(bridge/echo_config.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/echo_config.h @ONLY)
target_include_directories(plugin-impl PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(plugin-impl PUBLIC MPC_DESKTOP=1)
target_link_libraries(plugin-impl PUBLIC clap)
if (WIN32)
    target_link_libraries(plugin-impl PUBLIC shell32 ole32)
endif()
if (MINGW)
    target_link_options(plugin-impl PUBLIC -static -static-libgcc -static-libstdc++)
elseif (UNIX AND NOT APPLE)
    # carry the C++ runtime inside the plugin so it loads on older distros too
    target_link_options(plugin-impl PUBLIC -static-libgcc -static-libstdc++)
endif()
if (MSVC)
    target_compile_options(plugin-impl PRIVATE /utf-8 /W3)
    target_compile_definitions(plugin-impl PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(plugin-impl PRIVATE -O2 -Wall -Wno-unused-parameter)
endif()

if (APPLE)
    set(ECHO_FORMATS CLAP VST3)
else()
    set(ECHO_FORMATS CLAP VST3)
endif()

make_clapfirst_plugins(
    TARGET_NAME echoplug
    IMPL_TARGET plugin-impl
    OUTPUT_NAME "${PRODUCT_NAME}"
    ENTRY_SOURCE bridge/clap_entry.cpp
    BUNDLE_IDENTIFIER "com.echoscape.${PLUGIN_SLUG}"
    BUNDLE_VERSION ${PROJECT_VERSION}
    COPY_AFTER_BUILD FALSE
    WINDOWS_FOLDER_VST3 TRUE
    PLUGIN_FORMATS ${ECHO_FORMATS}
    ASSET_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/out)

# MinGW adds a "lib" prefix to shared modules; VST3 bundles must hold <Name>.vst3 exactly.
foreach(t echoplug_vst3 echoplug_clap)
    if (TARGET ${t})
        set_target_properties(${t} PROPERTIES PREFIX "")
    endif()
endforeach()
