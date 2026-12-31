cmake_minimum_required(VERSION 3.24)

project(ManualTransmission
    VERSION 0.3.0
    DESCRIPTION "Drop-in manual gearbox for GTA VI 1.0.2.1 (VISE plugin), ported from Manual-6"
    LANGUAGES CXX)

# What the release is tagged, less the v. The update check compares it with GitHub's releases.
set(MT_VERSION "${PROJECT_VERSION}")

option(MT_BUILD_TESTS "Build the core unit tests" ON)
set(MT_SOUNDS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/sounds" CACHE PATH "Build the grinding recordings (light1.wav, normal1.wav, hard1.wav, reverse1.wav, ...) in this folder into the .asi")
set(MT_VISE_SDK_DIR "" CACHE PATH "Use a local VISE sdk/include folder instead of downloading the SDK")
set(MT_VISE_TAG "v0.9.8" CACHE STRING "VISE release whose SDK headers we build against (ABI 1.10)")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static CRT: the .asi must not depend on whichever runtime DLLs sit beside the runner.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)

# ---- VISE SDK (headers only) -------------------------------------------------
# SOURCE_SUBDIR points at a folder without a CMakeLists.txt, so FetchContent only
# downloads VISE; we never build VISE itself.
if(MT_VISE_SDK_DIR)
    set(_vise_include "${MT_VISE_SDK_DIR}")
    set(_vise_core_include "${MT_VISE_SDK_DIR}/../../core/include")
else()
    FetchContent_Declare(vise
        GIT_REPOSITORY https://github.com/letilav0/VISE.git
        GIT_TAG        ${MT_VISE_TAG}
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  sdk/include)
    FetchContent_MakeAvailable(vise)
    set(_vise_include "${vise_SOURCE_DIR}/sdk/include")
    set(_vise_core_include "${vise_SOURCE_DIR}/core/include")
endif()
if(NOT EXISTS "${_vise_include}/vise.h")
    message(FATAL_ERROR "vise.h not found in ${_vise_include}")
endif()
if(NOT EXISTS "${_vise_core_include}/vise/game_ui.hpp")
    message(FATAL_ERROR "vise/game_ui.hpp not found in ${_vise_core_include}")
endif()
# vise.h, plus VISE's core/include for its game UI table (vise/game_ui.hpp: the
# gauge prompt's game atlas), which the SDK folder doesn't ship.
add_library(mt_vise_sdk INTERFACE)
target_include_directories(mt_vise_sdk SYSTEM INTERFACE "${_vise_include}" "${_vise_core_include}")

# ---- MinHook (inline hooks: the input libraries, and whole functions of the game) ------
# SOURCE_SUBDIR points at a folder without a CMakeLists.txt, so FetchContent only
# downloads it; we compile its five sources ourselves (its CMakeLists predates CMake 4).
if(WIN32)
    enable_language(C)
    FetchContent_Declare(minhook
        GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
        GIT_TAG        v1.3.4
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  include)
    FetchContent_MakeAvailable(minhook)
    add_library(mt_minhook STATIC
        ${minhook_SOURCE_DIR}/src/buffer.c
        ${minhook_SOURCE_DIR}/src/hook.c
        ${minhook_SOURCE_DIR}/src/trampoline.c
        ${minhook_SOURCE_DIR}/src/hde/hde32.c
        ${minhook_SOURCE_DIR}/src/hde/hde64.c)
    target_include_directories(mt_minhook SYSTEM PUBLIC ${minhook_SOURCE_DIR}/include)

    # SafetyHook (hooks in the middle of a function of the game's, for some of the optional features),
    # with Zydis, which it downloads itself.
    set(SAFETYHOOK_FETCH_ZYDIS ON CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(safetyhook
        GIT_REPOSITORY https://github.com/cursey/safetyhook.git
        GIT_TAG        v0.6.9
        GIT_SHALLOW    TRUE
        SYSTEM)
    FetchContent_MakeAvailable(safetyhook)
endif()

# ---- Warnings ----------------------------------------------------------------
add_library(mt_warnings INTERFACE)
if(MSVC)
    target_compile_options(mt_warnings INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus)
else()
    target_compile_options(mt_warnings INTERFACE -Wall -Wextra -Wpedantic)
endif()

# ---- core: pure logic, no Windows / VISE / game memory -----------------------
add_library(mt_core STATIC
    src/core/chassis_physics.cpp
    src/core/config.cpp
    src/core/drivetrain_assist.cpp
    src/core/exhaust_logic.cpp
    src/core/extras.cpp
    src/core/font_metrics.cpp
    src/core/game_text.cpp
    src/core/gear_logic.cpp
    src/core/hud.cpp
    src/core/keyboard.cpp
    src/core/native_page.cpp
    src/core/pad.cpp
    src/core/pause_menu_logic.cpp
    src/core/player_detect.cpp
    src/core/shift_input.cpp
    src/core/telemetry_logic.cpp
    src/core/trigger_haptics.cpp
    src/core/triggers.cpp
    src/core/vehicle_filter.cpp
    src/core/vehicle_tunes.cpp
    src/core/version.cpp
    src/core/widget_layout.cpp)
target_include_directories(mt_core PUBLIC src)
target_link_libraries(mt_core PRIVATE mt_warnings)

# ---- plugin: the .asi VISE loads ---------------------------------------------
if(WIN32)
    add_library(ManualTransmission MODULE
        src/plugin/plugin_main.cpp
        src/plugin/host_log.cpp
        src/plugin/exhaust_fx.cpp
        src/plugin/extras_tick.cpp
        src/plugin/game_atlas.cpp
        src/plugin/game_prompt.cpp
        src/plugin/gauge_draw.cpp
        src/plugin/gearbox_hook.cpp
        src/plugin/grind_sound.cpp
        src/plugin/hud.cpp
        src/plugin/hud_widgets.cpp
        src/plugin/input_gameinput.cpp
        src/plugin/input_keyboard.cpp
        src/plugin/input_drive_keys.cpp
        src/plugin/input_sdl3.cpp
        src/plugin/memory.cpp
        src/plugin/menu_watch.cpp
        src/plugin/mid_hooks.cpp
        src/plugin/native_settings.cpp
        src/plugin/overlay.cpp
        src/plugin/pad_reader.cpp
        src/plugin/pause_menu.cpp
        src/plugin/plugin_state.cpp
        src/plugin/settings_page.cpp
        src/plugin/update_check.cpp
        src/plugin/vehicle_ecs.cpp
        src/plugin/vehicle_probe.cpp)
    target_link_libraries(ManualTransmission PRIVATE mt_core mt_vise_sdk mt_minhook safetyhook::safetyhook mt_warnings
        winhttp bcrypt setupapi hid winmm)
    if(MT_SOUNDS_DIR)
        enable_language(RC)
        file(GLOB _sounds CONFIGURE_DEPENDS "${MT_SOUNDS_DIR}/*.wav")
        set(_rc "")
        foreach(_wav IN LISTS _sounds)
            get_filename_component(_name "${_wav}" NAME_WE)
            string(TOUPPER "${_name}" _name)
            string(APPEND _rc "${_name} RCDATA \"${_wav}\"\n")
        endforeach()
        file(CONFIGURE OUTPUT sounds.rc CONTENT "${_rc}" @ONLY)
        target_sources(ManualTransmission PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/sounds.rc")
        set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/sounds.rc" PROPERTIES OBJECT_DEPENDS "${_sounds}")
    endif()
    target_compile_definitions(ManualTransmission PRIVATE
        MT_VERSION="${MT_VERSION}"
        WIN32_LEAN_AND_MEAN NOMINMAX)
    set_target_properties(ManualTransmission PROPERTIES
        PREFIX ""
        SUFFIX ".asi")
    if(MSVC)
        # Keep a .pdb for every config so crashes in the runner can be read.
        target_compile_options(ManualTransmission PRIVATE $<$<NOT:$<CONFIG:Debug>>:/Zi>)
        target_link_options(ManualTransmission PRIVATE $<$<NOT:$<CONFIG:Debug>>:/DEBUG /INCREMENTAL:NO /OPT:REF /OPT:ICF>)
    endif()
endif()

# ---- tests -------------------------------------------------------------------
if(MT_BUILD_TESTS)
    enable_testing()
    # Header only; its own CMakeLists predates CMake 4, so we don't add_subdirectory it.
    FetchContent_Declare(doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG        v2.4.12
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  doctest)
    FetchContent_MakeAvailable(doctest)
    add_library(mt_doctest INTERFACE)
    add_library(doctest::doctest ALIAS mt_doctest)
    target_include_directories(mt_doctest SYSTEM INTERFACE "${doctest_SOURCE_DIR}")
    # Real <ostream> instead of doctest's forward declarations (needed for string_view on MSVC 17.14).
    target_compile_definitions(mt_doctest INTERFACE DOCTEST_CONFIG_USE_STD_HEADERS)

    add_executable(mt_tests
        tests/test_main.cpp
        tests/test_chassis_physics.cpp
        tests/test_config.cpp
        tests/test_drive_cut.cpp
        tests/test_drivetrain_suite.cpp
        tests/test_electric.cpp
        tests/test_extras.cpp
        tests/test_font_metrics.cpp
        tests/test_game_text.cpp
        tests/test_gear_logic.cpp
        tests/test_cold_start.cpp
        tests/test_gear_memory.cpp
        tests/test_hud.cpp
        tests/test_keyboard.cpp
        tests/test_native_page.cpp
        tests/test_pad.cpp
        tests/test_pause_menu.cpp
        tests/test_phone_use.cpp
        tests/test_player_detect.cpp
        tests/test_player_gearbox.cpp
        tests/test_realism.cpp
        tests/test_rpm_match.cpp
        tests/test_settings_look.cpp
        tests/test_shared_state.cpp
        tests/test_shift_input.cpp
        tests/test_trigger_haptics.cpp
        tests/test_triggers.cpp
        tests/test_vehicle_filter.cpp
        tests/test_vehicle_tunes.cpp
        tests/test_version.cpp
        tests/test_auto_gears.cpp)
    target_link_libraries(mt_tests PRIVATE mt_core doctest::doctest mt_warnings)
    target_compile_definitions(mt_tests PRIVATE MT_INI="${CMAKE_CURRENT_SOURCE_DIR}/config/ManualTransmission.ini")
    add_test(NAME core COMMAND mt_tests)
endif()
