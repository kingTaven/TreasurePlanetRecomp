# tests/CMakeLists.txt - the plugin test suite. Not part of the game build.
# Built and run by tools/run_tests.ps1, which passes the game build's compiler.
#   tp_tests <project folder>      (results on the console, the plugins' log in tests.log)
cmake_minimum_required(VERSION 3.20)
project(tp_tests C)

set(TP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
file(GLOB TP_MODULES "${TP_ROOT}/src/mods/*.c")
list(FILTER TP_MODULES EXCLUDE REGEX "tp_platform\\.c$")     # the tests bring a fake host (fake_platform.c)
file(GLOB TP_TESTS "${CMAKE_CURRENT_SOURCE_DIR}/*.c")

add_executable(tp_tests ${TP_MODULES} ${TP_TESTS} "${TP_ROOT}/psxrecomp/runtime/src/psx_stick.c")   # test_stick.c
set_property(TARGET tp_tests PROPERTY C_STANDARD 11)
# stubs/ first: its cpu_state.h stands in for the framework's
target_include_directories(tp_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/stubs"
    "${TP_ROOT}/src/mods"
    "${TP_ROOT}/psxrecomp/runtime/include")
if(MSVC)
    target_compile_definitions(tp_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(tp_tests PRIVATE m)
endif()
