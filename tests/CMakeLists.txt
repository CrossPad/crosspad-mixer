# Host tests for the mixer engine: the engine alone, no LVGL, no app. Two
# binaries over the same tests: crosspad_mixer_tests takes render()'s scalar
# path, crosspad_mixer_tests_dsp the firmware's esp-dsp path through
# esp_dsp_stub/ (the same arithmetic as dsps_mulc_f32 + dsps_add_f32 on the
# ESP32-S3). A third, crosspad_mixer_ui_tests (ui/), measures the texts under a
# strip's name in the strip's font, with LVGL alone. Build and run:
#   cmake -S tests -B tests/build && cmake --build tests/build && ctest --test-dir tests/build
# Offline, point FetchContent at sources already on disk, e.g. crosspad-core's:
#   -DFETCHCONTENT_SOURCE_DIR_CATCH2=<dir> -DFETCHCONTENT_SOURCE_DIR_ARDUINOJSON=<dir>
# crosspad-core is used for its headers (and OutputEq.cpp, dsp/AudioKernels.cpp); by default it is the sibling
# component of a platform checkout, else pass -DCROSSPAD_CORE_DIR=<path>.
# LVGL is the platform checkout's managed component (the board's version, so
# the board's Montserrat 10), else -DLVGL_DIR=<path>, else it is fetched.

cmake_minimum_required(VERSION 3.14)
project(crosspad-mixer-tests C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CROSSPAD_CORE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../crosspad-core"
    CACHE PATH "crosspad-core checkout (headers only)")

include(FetchContent)

FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.5.0
)
FetchContent_MakeAvailable(Catch2)

# The engine saves its state as JSON
FetchContent_Declare(
    ArduinoJson
    GIT_REPOSITORY https://github.com/bblanchon/ArduinoJson.git
    GIT_TAG        v7.3.0
)
FetchContent_MakeAvailable(ArduinoJson)

set(MIXER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/..)

file(GLOB TEST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp")

include(CTest)
include(Catch)

function(mixer_tests target)
    add_executable(${target}
        ${TEST_SOURCES}
        ${MIXER_DIR}/src/AudioMixerEngine.cpp
        ${MIXER_DIR}/src/MixerState.cpp       # the desk as JSON (split out to build it -Os)
        ${CROSSPAD_CORE_DIR}/src/audio/OutputEq.cpp   # the EQ across the outputs (0.9.x)
        ${CROSSPAD_CORE_DIR}/src/dsp/AudioKernels.cpp # the render's kernels (0.14.2)
    )
    target_include_directories(${target} PRIVATE
        ${MIXER_DIR}/include
        ${CROSSPAD_CORE_DIR}/include
    )
    target_link_libraries(${target} PRIVATE
        Catch2::Catch2WithMain
        ArduinoJson
    )
endfunction()

mixer_tests(crosspad_mixer_tests)
catch_discover_tests(crosspad_mixer_tests)

# The preset files (presets/test_presets.cpp), over files of the host; the one
# test that needs crosspad-core built (its file system and services).
add_subdirectory(${CROSSPAD_CORE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/crosspad-core EXCLUDE_FROM_ALL)
add_executable(crosspad_mixer_preset_tests
    presets/test_presets.cpp
    ${MIXER_DIR}/src/MixerPresets.cpp
    ${MIXER_DIR}/src/AudioMixerEngine.cpp
    ${MIXER_DIR}/src/MixerState.cpp
)
target_include_directories(crosspad_mixer_preset_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/presets      # crosspad-gui/twin/app_feed.h
    ${MIXER_DIR}/include
)
target_link_libraries(crosspad_mixer_preset_tests PRIVATE crosspad-core Catch2::Catch2WithMain)
# ArduinoJson's malloc in the test's hands: no memory for a document (GNU ld).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(crosspad_mixer_preset_tests PRIVATE -Wl,--wrap=malloc -Wl,--wrap=realloc)
    target_compile_definitions(crosspad_mixer_preset_tests PRIVATE MIXER_TEST_WRAPS_MALLOC)
endif()
catch_discover_tests(crosspad_mixer_preset_tests)

mixer_tests(crosspad_mixer_tests_dsp)
target_compile_definitions(crosspad_mixer_tests_dsp PRIVATE CROSSPAD_USE_ESP_DSP=1)
target_include_directories(crosspad_mixer_tests_dsp PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/esp_dsp_stub
)
catch_discover_tests(crosspad_mixer_tests_dsp TEST_PREFIX "esp-dsp.")

# ── the strip's texts, measured (ui/test_strip_text.cpp) ────────────────────
set(LVGL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../managed_components/lvgl__lvgl"
    CACHE PATH "LVGL source tree (the board builds 9.3.0)")
if(NOT EXISTS "${LVGL_DIR}/src/lv_init.c")
    FetchContent_Declare(
        lvgl
        GIT_REPOSITORY https://github.com/lvgl/lvgl.git
        GIT_TAG        v9.3.0
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  none          # its sources only: built below with ui/lv_conf.h
    )
    FetchContent_MakeAvailable(lvgl)
    set(LVGL_DIR "${lvgl_SOURCE_DIR}" CACHE PATH "LVGL source tree (the board builds 9.3.0)" FORCE)
endif()
file(GLOB_RECURSE _lvgl_srcs "${LVGL_DIR}/src/*.c")
add_library(mixer_test_lvgl STATIC ${_lvgl_srcs})
target_compile_definitions(mixer_test_lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)
target_include_directories(mixer_test_lvgl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ui ${LVGL_DIR} ${LVGL_DIR}/src)
target_compile_options(mixer_test_lvgl PRIVATE -O1 -w)

add_executable(crosspad_mixer_ui_tests ui/test_strip_text.cpp)
target_include_directories(crosspad_mixer_ui_tests PRIVATE ${MIXER_DIR}/src)
target_compile_definitions(crosspad_mixer_ui_tests PRIVATE
    MIXER_APP_SOURCE="${MIXER_DIR}/src/MixerApp.cpp")
target_compile_options(crosspad_mixer_ui_tests PRIVATE -Wall -Wextra -O2)
target_link_libraries(crosspad_mixer_ui_tests PRIVATE mixer_test_lvgl Catch2::Catch2WithMain)
catch_discover_tests(crosspad_mixer_ui_tests TEST_PREFIX "ui.")
