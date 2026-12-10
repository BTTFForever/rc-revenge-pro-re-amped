cmake_minimum_required(VERSION 3.21)

project(ps2xIOP LANGUAGES CXX)

option(PS2X_IOP_BUILD_TESTS "Build ps2xIOP emulator smoke tests" OFF)

# RC: PS2X_IOP_EMULATOR=OFF leaves the IOP emulator (R3000 interpreter, kernel imports, SIO2, emulated SPU2, CDVD,
# module loader) out of the library. IopSubsystem then runs in its host mode only (IOP RAM a plain IopMemory block,
# modules answered by the HLE services, RPCs on the host); IopSubsystem::emulatorAvailable() reports false and
# setHostMode(false) is refused with a log line. The compile definition PS2X_IOP_EMULATOR=0|1 is public.
option(PS2X_IOP_EMULATOR "Build the IOP emulator (R3000 interpreter, SIO2, SPU2, CDVD, module loader)" ON)

set(PS2X_IOP_CORE_SOURCES
    src/audio_trace.cpp
    src/ps2_path.cpp
    src/iop_module_manager.cpp
    src/iop_subsystem.cpp
    src/emulator/core/iop_memory.cpp
    src/modules/dbcman.cpp
    src/modules/libsd.cpp
    src/modules/mcserv.cpp
)
set(PS2X_IOP_EMULATOR_SOURCES
    src/emulator/iop_emulator.cpp
    src/emulator/core/iop_cpu.cpp
    src/emulator/core/iop_kernel.cpp
    src/emulator/devices/iop_dualshock2.cpp
    src/emulator/devices/iop_memcard.cpp
    src/emulator/devices/iop_sio2.cpp
    src/emulator/devices/iop_spu2.cpp
    src/emulator/services/iop_module_loader.cpp
    src/emulator/services/iop_rpc.cpp
    src/emulator/imports/iop_cdvd.cpp
    src/emulator/imports/iop_heaplib.cpp
    src/emulator/imports/iop_imports.cpp
    src/emulator/imports/iop_intrman.cpp
    src/emulator/imports/iop_ioman.cpp
    src/emulator/imports/iop_loadcore.cpp
    src/emulator/imports/iop_stdio.cpp
    src/emulator/imports/iop_sysclib.cpp
    src/emulator/imports/iop_sysmem.cpp
    src/emulator/imports/iop_timrman.cpp
    src/emulator/imports/iop_vblank.cpp
)
if(PS2X_IOP_EMULATOR)
    add_library(ps2_iop STATIC ${PS2X_IOP_CORE_SOURCES} ${PS2X_IOP_EMULATOR_SOURCES})
    target_compile_definitions(ps2_iop PUBLIC PS2X_IOP_EMULATOR=1)
else()
    add_library(ps2_iop STATIC ${PS2X_IOP_CORE_SOURCES})
    target_compile_definitions(ps2_iop PUBLIC PS2X_IOP_EMULATOR=0)
    message(STATUS "ps2xIOP: PS2X_IOP_EMULATOR=OFF: the IOP emulator is left out (host IOP mode only)")
endif()

target_compile_features(ps2_iop PUBLIC cxx_std_20)

target_include_directories(ps2_iop
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_library(ps2x::iop ALIAS ps2_iop)

if(PS2X_IOP_BUILD_TESTS AND PS2X_IOP_EMULATOR) # RC: the tests exercise the emulator
    enable_testing()
    add_executable(ps2_iop_emulator_tests tests/iop_emulator_tests.cpp)
    target_link_libraries(ps2_iop_emulator_tests PRIVATE ps2_iop)
    add_test(NAME ps2_iop_emulator_tests COMMAND ps2_iop_emulator_tests)

    add_executable(ps2_iop_import_tests tests/iop_import_tests.cpp)
    target_link_libraries(ps2_iop_import_tests PRIVATE ps2_iop)
    target_include_directories(ps2_iop_import_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    add_test(NAME ps2_iop_import_tests COMMAND ps2_iop_import_tests)

    add_executable(ps2_iop_compatibility_tests tests/iop_compatibility_tests.cpp)
    target_link_libraries(ps2_iop_compatibility_tests PRIVATE ps2_iop)
    add_test(NAME ps2_iop_compatibility_tests COMMAND ps2_iop_compatibility_tests)

    add_executable(ps2_iop_sio2_tests tests/iop_sio2_tests.cpp)
    target_link_libraries(ps2_iop_sio2_tests PRIVATE ps2_iop)
    target_include_directories(ps2_iop_sio2_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    add_test(NAME ps2_iop_sio2_tests COMMAND ps2_iop_sio2_tests)

    add_executable(ps2_iop_spu2_tests tests/iop_spu2_tests.cpp)
    target_link_libraries(ps2_iop_spu2_tests PRIVATE ps2_iop)
    target_include_directories(ps2_iop_spu2_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    add_test(NAME ps2_iop_spu2_tests COMMAND ps2_iop_spu2_tests)

    add_executable(ps2_iop_import_version_tests tests/iop_import_version_tests.cpp)
    target_link_libraries(ps2_iop_import_version_tests PRIVATE ps2_iop)
    target_include_directories(ps2_iop_import_version_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    add_test(NAME ps2_iop_import_version_tests COMMAND ps2_iop_import_version_tests)

endif()

install(TARGETS ps2_iop
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
    RUNTIME DESTINATION bin
)

install(DIRECTORY include/
    DESTINATION include
)
