cmake_minimum_required(VERSION 3.20)
set(PSXRECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/psxrecomp" CACHE PATH
    "Path to psxrecomp")
if(NOT EXISTS "${PSXRECOMP_ROOT}/runtime/runtime.cmake")
    message(FATAL_ERROR
        "PSXRecomp runtime is missing: ${PSXRECOMP_ROOT}/runtime/runtime.cmake\n"
        "This project expects the psxrecomp framework checkout at ${PSXRECOMP_ROOT}.\n"
        "Run: git submodule update --init --recursive\n"
        "If psxrecomp/ is not a submodule, set -DPSXRECOMP_ROOT=<path-to-psxrecomp>.")
endif()

# Our changes to the framework (patches/psxrecomp-local.patch), applied once to the
# psxrecomp checkout pinned in framework_pins.txt. A checkout that has them is left alone.
set(TP_FRAMEWORK_PATCH "${CMAKE_CURRENT_SOURCE_DIR}/patches/psxrecomp-local.patch")
find_package(Git QUIET)
if(GIT_FOUND AND EXISTS "${TP_FRAMEWORK_PATCH}" AND EXISTS "${PSXRECOMP_ROOT}/.git")
    execute_process(COMMAND "${GIT_EXECUTABLE}" apply --reverse --check "${TP_FRAMEWORK_PATCH}"
        WORKING_DIRECTORY "${PSXRECOMP_ROOT}" RESULT_VARIABLE _tp_has_patch
        OUTPUT_QUIET ERROR_QUIET)
    if(NOT _tp_has_patch EQUAL 0)
        execute_process(COMMAND "${GIT_EXECUTABLE}" apply --whitespace=nowarn "${TP_FRAMEWORK_PATCH}"
            WORKING_DIRECTORY "${PSXRECOMP_ROOT}" RESULT_VARIABLE _tp_apply)
        if(NOT _tp_apply EQUAL 0)
            message(FATAL_ERROR "patches/psxrecomp-local.patch does not apply to ${PSXRECOMP_ROOT}.\n"
                "Check out the psxrecomp commit named in framework_pins.txt.")
        endif()
        message(STATUS "Applied patches/psxrecomp-local.patch to psxrecomp")
    endif()
endif()

project(TreasurePlanetRecomp LANGUAGES C CXX)

# The launcher's first-run setup: point it at your own disc, it generates the game code
# and rebuilds.
set(PSX_SETUP_WIZARD ON CACHE BOOL
    "Advertise first-run setup wizard + Generate & rebuild in recomp-ui" FORCE)
include("${PSXRECOMP_ROOT}/runtime/runtime.cmake")

# Our mod catalog (mods/preloaded). The framework stages it next to the exe; don't copy
# it there by hand.
set(PSX_PRELOADED_MODS "${CMAKE_CURRENT_SOURCE_DIR}/mods/preloaded")
if(NOT IS_DIRECTORY "${PSX_PRELOADED_MODS}")
    set(PSX_PRELOADED_MODS "NONE")
endif()

# Box art for the launcher is optional: put your own at launcher_assets/img/boxart.tga.
set(TP_BOXART_ARGS)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/launcher_assets/img/boxart.tga")
    set(TP_BOXART_ARGS LAUNCHER_BOXART "${CMAKE_CURRENT_SOURCE_DIR}/launcher_assets/img/boxart.tga")
endif()

psxrecomp_add_game_runtime(psx-runtime
    PRELOADED_MODS_DIR "${PSX_PRELOADED_MODS}"
    ENABLE_SETUP_WIZARD
    WINDOW_TITLE "TreasurePlanet Recompiled"
    DEFAULT_GAME_CONFIG_PATH "game.toml"
    MAX_PLAYERS 1
    ${TP_BOXART_ARGS}
    APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/psxrecomp.ico"
    GEN_MARKER "generated/SCUS_946.47_dispatch.c"
    GEN_FULL_GLOB "generated/SCUS_946.47_full_*.c"
    CODEGEN_SETUP_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/codegen_setup.c"
)

# Stage runtime configs next to the exe for direct build/ launches. Only copy
# files that exist — never fail POST_BUILD when game_options.toml is absent.
foreach(_PSX_RUNTIME_CONFIG game.toml game_options.toml)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_PSX_RUNTIME_CONFIG}")
        add_custom_command(TARGET psx-runtime POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/${_PSX_RUNTIME_CONFIG}"
                "$<TARGET_FILE_DIR:psx-runtime>/${_PSX_RUNTIME_CONFIG}"
            COMMENT "Staging ${_PSX_RUNTIME_CONFIG}"
            VERBATIM)
    endif()
endforeach()

# Treasure Planet trusted mod plugins (see mods/preloaded/packages, docs/ARCHITECTURE.md).
# Every module of src/mods; tests/ builds the same files (except tp_platform.c) into
# the test suite, see tools/run_tests.ps1.
target_sources(psx-runtime PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_plugin.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_platform.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_log.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_guest.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_mem.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_char.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_char_attach.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_spin.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_ride.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_hud.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_widescreen.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_title.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_debug.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_flycam.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_research.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_screen.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_console.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_gamelog.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_watch.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_levelsel.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_customlevels.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_crash.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_render.c")
# The setup host (the download build, no game code yet) links empty stand-ins for the game
# functions the mods call directly. Same test as the framework's for "no game C".
set(TP_HAS_GAME_C FALSE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/generated/SCUS_946.47_dispatch.c")
    set(TP_HAS_GAME_C TRUE)
endif()
if(PSXRECOMP_FORCE_SETUP_HOST OR NOT TP_HAS_GAME_C)
    target_sources(psx-runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/setup_host_stubs.c")
endif()
# The console's disc activity reads the framework's device-event ring (device_trace.h)
# when this framework version has it.
file(GLOB_RECURSE TP_DEVICE_TRACE_SRC "${PSXRECOMP_ROOT}/runtime/*device_trace.c*")
if(TP_DEVICE_TRACE_SRC)
    target_compile_definitions(psx-runtime PRIVATE TP_HAVE_DEVICE_TRACE=1)
endif()
