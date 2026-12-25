# The launcher (launcher/main.cpp): standalone, no game code, only SDL3. Built on its own:
#   cmake -S launcher -B build-launcher -G Ninja && ninja -C build-launcher
cmake_minimum_required(VERSION 3.21)
project(rc_launcher CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
find_package(SDL3 CONFIG REQUIRED COMPONENTS SDL3-shared)
add_executable(rc-launcher main.cpp disc_image.cpp)
target_link_libraries(rc-launcher PRIVATE SDL3::SDL3)
# A crash report names the version, as of the last configure.
execute_process(COMMAND git describe --tags --always --dirty WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE RC_LAUNCHER_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(RC_RELEASE_NAME)
    set(RC_LAUNCHER_VERSION "${RC_RELEASE_NAME}")
endif()
target_compile_definitions(rc-launcher PRIVATE "RC_LAUNCHER_VERSION=\"${RC_LAUNCHER_VERSION}\"")
target_compile_options(rc-launcher PRIVATE -Wall -Wextra)
if(WIN32)
    # A windowed program (no console window); --disc's messages still reach a console it was started from.
    set_target_properties(rc-launcher PROPERTIES WIN32_EXECUTABLE ON)
    include(../platform/windows_manifest.cmake) # UTF-8 paths
    rc_add_manifest(rc-launcher)
endif()
if(WIN32)
    target_link_libraries(rc-launcher PRIVATE shell32 ole32 uuid) # CommandLineToArgvW; the Start menu shortcut
endif()
