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

# Our changes to the framework (patches/*.patch), applied once to the checkouts pinned in framework_pins.txt: psxrecomp,
# its disc reader (a checkout of its own inside psxrecomp) and the launcher, recomp-ui. A checkout that has them is left
# alone, and so are the plain copies in a release zip, which have them already (no .git). Working on the framework
# itself: -DTP_FRAMEWORK_AS_IS=ON takes the checkouts as they are.
option(TP_FRAMEWORK_AS_IS "Don't apply patches/*.patch: the framework checkouts are being worked on" OFF)
find_package(Git QUIET)
foreach(_tp_pair "psxrecomp-local|${PSXRECOMP_ROOT}"
                 "recomp-image-core-local|${PSXRECOMP_ROOT}/external/shared-cores/recomp-image-core"
                 "recomp-ui-local|${CMAKE_CURRENT_SOURCE_DIR}/recomp-ui")
    string(REPLACE "|" ";" _tp_pair "${_tp_pair}")
    list(GET _tp_pair 0 _tp_name)
    list(GET _tp_pair 1 _tp_dir)
    set(_tp_patch "${CMAKE_CURRENT_SOURCE_DIR}/patches/${_tp_name}.patch")
    if(NOT TP_FRAMEWORK_AS_IS AND GIT_FOUND AND EXISTS "${_tp_patch}" AND EXISTS "${_tp_dir}/.git")
        execute_process(COMMAND "${GIT_EXECUTABLE}" apply --reverse --check "${_tp_patch}"
            WORKING_DIRECTORY "${_tp_dir}" RESULT_VARIABLE _tp_has_patch
            OUTPUT_QUIET ERROR_QUIET)
        if(NOT _tp_has_patch EQUAL 0)
            execute_process(COMMAND "${GIT_EXECUTABLE}" apply --whitespace=nowarn "${_tp_patch}"
                WORKING_DIRECTORY "${_tp_dir}" RESULT_VARIABLE _tp_apply)
            if(NOT _tp_apply EQUAL 0)
                message(FATAL_ERROR "patches/${_tp_name}.patch does not apply to ${_tp_dir}.\n"
                    "Check out the commit named in framework_pins.txt.")
            endif()
            message(STATUS "Applied patches/${_tp_name}.patch")
        endif()
    endif()
endforeach()

project(TreasurePlanetRecomp LANGUAGES C CXX)

# The launcher's first-run setup: point it at your own disc, it generates the game code
# and rebuilds.
set(PSX_SETUP_WIZARD ON CACHE BOOL
    "Advertise first-run setup wizard + Generate & rebuild in recomp-ui" FORCE)
# This game is raced: its instructions cost what they do on a PlayStation. The framework's default, a rougher count for
# games that need the speed, would change how long every busy picture takes.
set(PSX_NATIVE_CPU_SPANS OFF CACHE BOOL "Approximate CPU timing: off, this game keeps the console's")
# A player's copy is merged while it is linked: a tenth less work for the same game (measured 2026-12-30). Ours for testing isn't, it links in
# seconds that way. A compiler that can't do it builds the copy as before. Decided once in every build folder, not only in a new one: a folder
# that 0.3.0 made has the switch in it already, as "off", and an update there would never be merged. One given on the command line stays.
if(PSX_PLAYER_REBUILD AND NOT TP_MERGE_DECIDED)
    get_property(TP_MERGE_GIVEN CACHE PSX_RUNTIME_IPO PROPERTY TYPE)
    if(NOT "${TP_MERGE_GIVEN}" STREQUAL "UNINITIALIZED")
        include(CheckIPOSupported)
        check_ipo_supported(RESULT TP_CAN_MERGE OUTPUT TP_MERGE_SAYS LANGUAGES C CXX)
        if(TP_CAN_MERGE)
            set(PSX_RUNTIME_IPO ON CACHE BOOL "Merge the program while it is linked" FORCE)
        else()
            message(STATUS "Treasure Planet: built without merging at link time")
        endif()
    endif()
    set(TP_MERGE_DECIDED ON CACHE INTERNAL "Whether this folder's copy is merged at link time is decided")
endif()
# Texture packs read PNG and JPEG; WebP would be one more library to download and build at every setup. So would LZ4, which
# only keeps preloaded packs smaller in memory. With both off a setup that has the compiler pack needs no internet.
option(PSX_TEXTURE_WEBP "Read WebP pictures in texture packs (needs libwebp)" OFF)
option(PSX_HD_TEXTURE_LZ4 "Compress preloaded HD textures in memory" OFF)
# An update is unzipped over the old folder, so what this version no longer has stays behind. One of 0.2.0's leftovers does
# harm: the mod PGXP Precision (since 0.3.0 a setting, Wobble fix). Its code is gone, and with the mod on the game refused
# to start. Taken away before the list of mods is made; a mod the player added lies elsewhere and is never touched.
foreach(_tp_gone IN ITEMS "${PSXRECOMP_ROOT}/mods/builtin/packages" "${CMAKE_CURRENT_SOURCE_DIR}/mods/bundled"
                          "${CMAKE_CURRENT_BINARY_DIR}/mods/bundled")
    file(REMOVE_RECURSE "${_tp_gone}/psx.enhancement.pgxp")
endforeach()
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

# PGXP: the hook sites in the game's code are calls. They follow each vertex from the console's 3D unit into the picture's
# commands, for two things: steady shapes and textures (game.toml [video] geometry_correction, perspective_texturing) and
# Smooth Motion (src/mods/tp_sixty.c, psxrecomp/runtime/include/psx_motion.h). The picture alone: the game sees none of it.
# Two of the framework's own mods stay off the Mods page: 8 MB of memory (nothing of this game's can use it) and the debug
# connection (for development: PSX_DEBUG_SERVER=1 opens it).
psxrecomp_add_game_runtime(psx-runtime
    PRELOADED_MODS_DIR "${PSX_PRELOADED_MODS}"
    ENABLE_SETUP_WIZARD
    PGXP
    WINDOW_TITLE "TreasurePlanet Recompiled"
    DEFAULT_GAME_CONFIG_PATH "game.toml"
    MAX_PLAYERS 1
    ${TP_BOXART_ARGS}
    APP_ICON "${TP_APP_ICON}"
    EXCLUDE_BUILTIN_MODS psx.enhancement.8mb-ram psx.integration.debug-server
    GEN_MARKER "generated/SCUS_946.47_dispatch.c"
    GEN_FULL_GLOB "generated/SCUS_946.47_full_*.c"
    GAME_OVERLAY_STATIC_C "${CMAKE_CURRENT_SOURCE_DIR}/generated/overlays_static.c"      # the 28 level files, aot/overlays.json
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
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_live.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_autosave.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_feats.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_keep.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_menu.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_research.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_screen.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_console.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_gamelog.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_watch.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_levelsel.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_customlevels.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_crash.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_render.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_order.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_scene.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_pictures.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_things.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_gool.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_tunes.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_goolview.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_sixty.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mods/tp_report.c")
# The settings menu draws with the launcher's own Dear ImGui (recomp-ui).
target_include_directories(psx-runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/recomp-ui/src/third_party/imgui")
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
