# smartLoad - realistic loading for X-Plane 12
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
project(smartLoad VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# Only the XPlugin* entry points (PLUGIN_API) are exported from the plugin.
set(CMAKE_C_VISIBILITY_PRESET hidden)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(SMARTLOAD_BUILD_PLUGIN "Build the X-Plane plugin (needs the X-Plane SDK)" ON)
option(SMARTLOAD_BUILD_TESTS "Build unit tests" ON)
option(SMARTLOAD_BUILD_DEVHOST "Build the development host" ON)
option(SMARTLOAD_FETCH_SDK "Download the X-Plane SDK if XPSDK_DIR is not set" ON)
set(XPSDK_DIR "" CACHE PATH "X-Plane SDK folder (the one containing CHeaders/)")
set(SMARTLOAD_SDK_URL
    "https://developer.x-plane.com/wp-content/plugins/code-sample-generation/sdk_zip_files/XPSDK411.zip"
    CACHE STRING "Download URL of the X-Plane SDK")

if(WIN32)
    message(FATAL_ERROR "Windows is not supported yet (milestone M6)")
endif()

# POSIX functions (localtime_r, clock_gettime, nanosleep) with strict C11.
add_compile_definitions(_POSIX_C_SOURCE=200809L)
if(APPLE)
    add_compile_definitions(_DARWIN_C_SOURCE)
endif()

set(SL_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes)

# ---- third party -----------------------------------------------------------

add_library(cjson STATIC third_party/cjson/cJSON.c)
target_include_directories(cjson PUBLIC third_party/cjson)

# ---- core (no XPLM, unit-testable) ----------------------------------------

add_library(smartload_core STATIC
    src/adapter_generic.c
    src/adapter_toliss.c
    src/app.c
    src/config.c
    src/doors.c
    src/engine.c
    src/ground.c
    src/load.c
    src/log.c
    src/net.c
    src/probe.c
    src/profile.c
    src/rng.c
    src/sim_io_mock.c
    src/turn.c
)
target_include_directories(smartload_core PUBLIC src)
target_compile_definitions(smartload_core PUBLIC SL_VERSION="${PROJECT_VERSION}")
target_compile_options(smartload_core PRIVATE ${SL_WARNINGS})
target_link_libraries(smartload_core PUBLIC cjson)
if(NOT APPLE)
    target_link_libraries(smartload_core PUBLIC m)
endif()

# ---- plugin ----------------------------------------------------------------

if(SMARTLOAD_BUILD_PLUGIN)
    if(NOT XPSDK_DIR)
        if(SMARTLOAD_FETCH_SDK)
            include(FetchContent)
            FetchContent_Declare(xpsdk URL "${SMARTLOAD_SDK_URL}"
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
            FetchContent_MakeAvailable(xpsdk)
            set(XPSDK_DIR "${xpsdk_SOURCE_DIR}")
        else()
            message(FATAL_ERROR
                "Set XPSDK_DIR to the X-Plane SDK, enable SMARTLOAD_FETCH_SDK, "
                "or disable SMARTLOAD_BUILD_PLUGIN")
        endif()
    endif()
    if(NOT EXISTS "${XPSDK_DIR}/CHeaders/XPLM/XPLMDefs.h")
        message(FATAL_ERROR "No X-Plane SDK found in '${XPSDK_DIR}'")
    endif()
    message(STATUS "X-Plane SDK: ${XPSDK_DIR}")

    if(APPLE)
        set(SL_XPL_DIR mac_x64)
    else()
        set(SL_XPL_DIR lin_x64)
    endif()

    add_library(smartLoad MODULE
        src/main.c
        src/sim_io_xplm.c
    )
    target_include_directories(smartLoad PRIVATE
        "${XPSDK_DIR}/CHeaders/XPLM"
    )
    target_compile_definitions(smartLoad PRIVATE
        XPLM200=1 XPLM210=1 XPLM300=1 XPLM301=1 XPLM302=1 XPLM303=1
        XPLM400=1 XPLM410=1
    )
    if(APPLE)
        target_compile_definitions(smartLoad PRIVATE APL=1 IBM=0 LIN=0)
        target_link_libraries(smartLoad PRIVATE
            "-F${XPSDK_DIR}/Libraries/Mac" "-framework XPLM")
    else()
        target_compile_definitions(smartLoad PRIVATE APL=0 IBM=0 LIN=1)
    endif()
    target_compile_options(smartLoad PRIVATE ${SL_WARNINGS})
    target_link_libraries(smartLoad PRIVATE smartload_core)
    set_target_properties(smartLoad PROPERTIES
        PREFIX ""
        SUFFIX ".xpl"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/smartLoad/${SL_XPL_DIR}"
    )

    # cmake --install build --prefix "<X-Plane 12>/Resources/plugins"
    install(TARGETS smartLoad LIBRARY DESTINATION "smartLoad/${SL_XPL_DIR}")
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../profiles/"
        DESTINATION "smartLoad/profiles" FILES_MATCHING PATTERN "*.json")
endif()

# ---- dev host --------------------------------------------------------------

if(SMARTLOAD_BUILD_DEVHOST)
    add_executable(smartload_devhost tools/devhost.c)
    target_compile_options(smartload_devhost PRIVATE ${SL_WARNINGS})
    target_link_libraries(smartload_devhost PRIVATE smartload_core)
endif()

# ---- tests -----------------------------------------------------------------

if(SMARTLOAD_BUILD_TESTS)
    enable_testing()
    add_executable(smartload_tests
        tests/test_main.c
        tests/test_app.c
        tests/test_client.c
        tests/test_config.c
        tests/test_engine.c
        tests/test_ground.c
        tests/test_profile.c
        tests/test_protocol.c
        tests/test_turn.c
    )
    target_compile_options(smartload_tests PRIVATE ${SL_WARNINGS})
    target_compile_definitions(smartload_tests PRIVATE
        SL_PROFILES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../profiles")
    target_link_libraries(smartload_tests PRIVATE smartload_core)
    add_test(NAME smartload_tests COMMAND smartload_tests)
endif()
