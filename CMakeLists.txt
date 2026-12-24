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

# The same for recomp-ui (patches/recomp-ui-local.patch: the disc pickers list every format the
# setup reads). A release zip's recomp-ui is a plain copy that has them already (no .git).
set(TP_UI_PATCH "${CMAKE_CURRENT_SOURCE_DIR}/patches/recomp-ui-local.patch")
set(TP_UI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/recomp-ui")
if(GIT_FOUND AND EXISTS "${TP_UI_PATCH}" AND EXISTS "${TP_UI_ROOT}/.git")
    execute_process(COMMAND "${GIT_EXECUTABLE}" apply --reverse --check "${TP_UI_PATCH}"
        WORKING_DIRECTORY "${TP_UI_ROOT}" RESULT_VARIABLE _tp_ui_has_patch
        OUTPUT_QUIET ERROR_QUIET)
    if(NOT _tp_ui_has_patch EQUAL 0)
        execute_process(COMMAND "${GIT_EXECUTABLE}" apply --whitespace=nowarn "${TP_UI_PATCH}"
            WORKING_DIRECTORY "${TP_UI_ROOT}" RESULT_VARIABLE _tp_ui_apply)
        if(NOT _tp_ui_apply EQUAL 0)
            message(FATAL_ERROR "patches/recomp-ui-local.patch does not apply to ${TP_UI_ROOT}.\n"
                "Check out the recomp-ui commit named in framework_pins.txt.")
        endif()
        message(STATUS "Applied patches/recomp-ui-local.patch to recomp-ui")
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

# The setup host (the download build) has no game code yet: it builds the game on the player's PC,
# from their disc. Same test as the framework's for "no game C".
set(TP_HAS_GAME_C FALSE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/generated/SCUS_946.47_dispatch.c")
    set(TP_HAS_GAME_C TRUE)
endif()

# The program icon: the game's memory-card skull, copied off your disc when the game is built
# (scripts/game_icon.py; nothing of the game's is in this repo or the download, whose setup host
# keeps the framework's icon). Your own psxrecomp.ico (and psxrecomp.png) at launcher_assets/icon/
# wins. The framework copies psxrecomp.png from the icon's folder beside the exe (the window icon).
set(TP_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/psxrecomp.ico")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/launcher_assets/icon/psxrecomp.ico")
    set(TP_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/launcher_assets/icon/psxrecomp.ico")
elseif(TP_HAS_GAME_C AND NOT PSXRECOMP_FORCE_SETUP_HOST)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/game_icon.py")
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            execute_process(
                COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/game_icon.py"
                        --project-root "${CMAKE_CURRENT_SOURCE_DIR}" --out "${CMAKE_CURRENT_BINARY_DIR}/game_icon"
                RESULT_VARIABLE _tp_icon_result
                OUTPUT_VARIABLE _tp_icon_said ERROR_VARIABLE _tp_icon_said
                OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_STRIP_TRAILING_WHITESPACE)
            message(STATUS "Program icon: ${_tp_icon_said}")
            if(_tp_icon_result EQUAL 0)
                set(TP_APP_ICON "${CMAKE_CURRENT_BINARY_DIR}/game_icon/psxrecomp.ico")
            endif()
        endif()
    endif()
endif()

psxrecomp_add_game_runtime(psx-runtime
    PRELOADED_MODS_DIR "${PSX_PRELOADED_MODS}"
    ENABLE_SETUP_WIZARD
    WINDOW_TITLE "TreasurePlanet Recompiled"
    DEFAULT_GAME_CONFIG_PATH "game.toml"
    MAX_PLAYERS 1
    ${TP_BOXART_ARGS}
    APP_ICON "${TP_APP_ICON}"
    GEN_MARKER "generated/SCUS_946.47_dispatch.c"
    GEN_FULL_GLOB "generated/SCUS_946.47_full_*.c"
    CODEGEN_SETUP_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/codegen_setup.c"
)

# Copy game.toml and game_options.toml (when there is one) next to the exe, for launches from build/.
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

# The mod plugins: every module of src/mods (docs/ARCHITECTURE.md). tests/ builds the same
# files, except tp_platform.c, into the test suite (tools/run_tests.ps1).
target_sources(psx-runtime PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_plugin.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_platform.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_files.c"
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
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_tag.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_debug.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_pace.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_flycam.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_research.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_screen.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_console.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_gamelog.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_watch.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_levelsel.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_customlevels.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_crash.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_render.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_sixty.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_report.c")
# Smooth Motion (src/mods/tp_sixty.c) needs to know which vertex each polygon corner came from: the framework's
# PGXP hook sites in the game's code, off in a normal build, carry that (psxrecomp/runtime/include/psx_motion.h).
# With Smooth Motion off each site is one test of a flag. They feed Smooth Motion alone: the PGXP Precision mod and
# [video] geometry_correction work as in a build without them.
file(GLOB TP_GAME_C "${CMAKE_CURRENT_SOURCE_DIR}/generated/SCUS_946.47_full_*.c")
if(TP_GAME_C)
    set_property(SOURCE ${TP_GAME_C} TARGET_DIRECTORY psx-runtime APPEND PROPERTY COMPILE_DEFINITIONS PSX_PGXP=1
        psx_pgxp_load=psx_motion_hook_load psx_pgxp_store=psx_motion_hook_store psx_pgxp_alu=psx_motion_hook_alu
        psx_pgxp_muldiv=psx_motion_hook_muldiv psx_pgxp_cop2=psx_motion_hook_cop2)
endif()

# The setup host links empty stand-ins for the game functions the mods call directly.
if(PSXRECOMP_FORCE_SETUP_HOST OR NOT TP_HAS_GAME_C)
    target_sources(psx-runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/setup_host_stubs.c")
    # No game runs in the setup host, and it ends by handing over (ExitProcess): no crash reports (tp_report.c).
    target_compile_definitions(psx-runtime PRIVATE TP_SETUP_HOST=1)
endif()
# The console's disc activity reads the framework's device-event ring (device_trace.h)
# when this framework version has it.
file(GLOB_RECURSE TP_DEVICE_TRACE_SRC "${PSXRECOMP_ROOT}/runtime/*device_trace.c*")
if(TP_DEVICE_TRACE_SRC)
    target_compile_definitions(psx-runtime PRIVATE TP_HAVE_DEVICE_TRACE=1)
endif()
