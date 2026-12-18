# Entry point for the macOS / Linux build (see docs/Compilation_Unix.md).
# The Windows player is built with mpc-hc.sln instead.

cmake_minimum_required(VERSION 3.19)
project(mpc-hc-unix LANGUAGES NONE)

if(WIN32)
    message(FATAL_ERROR "On Windows build MPC-HC with mpc-hc.sln (see docs/Compilation.md).")
endif()

# Tests: ctest --test-dir <build directory>
enable_testing()

add_subdirectory(src/mpc-hc-qt)
