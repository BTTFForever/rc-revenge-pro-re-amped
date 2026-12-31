# RC Revenge Pro (SLUS-20153, SLES-50077) built against the Shadow of the Colossus PS2Recomp fork
# (https://github.com/LightVelox/PS2Recomp @ d06a4ab plus local changes), vendored in third_party/ps2recomp.
# tools/setup.sh goes from a game disc to a build; see README.md.
cmake_minimum_required(VERSION 3.21)
project(RCRevengeProFork C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# The runtime (third_party/ps2recomp/VENDORED.md). A normal variable, so it overrides a PS2RECOMP_DIR left in an older cache.
set(PS2RECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ps2recomp")

# The runtime fetches raylib, imgui and rlImGui with FetchContent. RC_FETCH_CACHE can name a folder that already holds
# <name>-src checkouts (for example another build's _deps) to build offline.
set(RC_FETCH_CACHE "" CACHE PATH "Optional folder with raylib-src, imgui-src and rlimgui-src checkouts")
if(RC_FETCH_CACHE)
    foreach(dep raylib imgui rlimgui)
        string(TOUPPER ${dep} DEP)
        if(EXISTS "${RC_FETCH_CACHE}/${dep}-src")
            set(FETCHCONTENT_SOURCE_DIR_${DEP} "${RC_FETCH_CACHE}/${dep}-src" CACHE PATH "")
        endif()
    endforeach()
endif()

set(PS2X_ENABLE_AGRESSIVE_LOGS OFF CACHE BOOL "")
set(PS2X_ENABLE_SCCACHE OFF CACHE BOOL "")

# The fork targets AVX2. FMA stays off and contraction is disabled because the PS2's
# float results depend on each operation being rounded separately.
# ARM64 (Android, ANDROID_DESIGN.md): the Intel instructions come from sse2neon, whose folder stands in for Intel's
# headers; char is signed as on Intel.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    # -frounding-math: the VU code changes the rounding mode as it runs, and Clang must not move sums across that.
    add_compile_options(-ffp-contract=off -fsigned-char -frounding-math)
    add_compile_definitions(USE_SSE2NEON=1 SSE2NEON_PRECISE_MINMAX=1)
    include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sse2neon/include")
else()
    add_compile_options(-mavx2 -msse4.2 -ffp-contract=off)
endif()
# MinGW defaults to the MSVC bitfield layout; the PS2 structs (rc_types.h, rc_layout_check.cpp) need GCC's.
if(MINGW)
    add_compile_options(-mno-ms-bitfields)
endif()
# Clang applies type-based aliasing from -O1 up; recompiled code reads guest memory through casts.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-fno-strict-aliasing)
    add_link_options(-fuse-ld=lld) # The runtime is built with LTO, which GNU ld cannot read from Clang.
endif()

# The IOP emulator (PADS_CARD_DESIGN decision 11): in the development builds as the reference (RC_IOP=emu and
# RC_AUDIO=emu run it; RC_IOP=host is the default). OFF leaves it out, as in the release builds (tools/release/build.ps1);
# those two then fall back to host and native sound, logged (rc_settings.cpp).
option(RC_IOP_EMULATOR "Build the IOP emulator (RC_IOP=emu, RC_AUDIO=emu)" ON)
set(PS2X_IOP_EMULATOR ${RC_IOP_EMULATOR} CACHE BOOL "" FORCE)
# Save states (F5 / F9, PS2X_STATE_SAVE_AT / _LOAD_AT): a development aid, left out of the release builds
# (tools/release/build.ps1 passes OFF), since the game freezes after a load (NOTES.md, "Save states: development builds
# only"). The frame record and rc_replay keep their own use of the same code either way.
option(RC_SAVE_STATES "Build save states (F5 / F9; development only: a load freezes the game)" ON)
set(PS2X_SAVE_STATES ${RC_SAVE_STATES} CACHE BOOL "" FORCE)
# Android has two kinds of build folder (ANDROID_DESIGN.md). The app's (tools/android/build_app.sh): SDL3_DIR names an SDL3
# built for Android, RC_XXHASH_INCLUDE a folder with xxhash.h, and rc_revenge_pro is the app's library. The command-line
# tests': RC_SDL3_HEADERS names a folder with SDL3's headers (SDL3/) and xxhash.h, and the
# command-line tests link a stand-in (tools/arm_check/sdl_tests.cpp).
if(ANDROID AND RC_SDL3_HEADERS)
    add_library(rc_sdl_tests STATIC EXCLUDE_FROM_ALL tools/arm_check/sdl_tests.cpp)
    target_include_directories(rc_sdl_tests SYSTEM PUBLIC "${RC_SDL3_HEADERS}")
    add_library(SDL3::SDL3 ALIAS rc_sdl_tests)
    set(RC_XXHASH_INCLUDE "${RC_SDL3_HEADERS}")
endif()
add_subdirectory("${PS2RECOMP_DIR}/ps2xIOP" ps2xIOP EXCLUDE_FROM_ALL)
add_subdirectory("${PS2RECOMP_DIR}/ps2xRuntime" ps2xRuntime EXCLUDE_FROM_ALL)

# Each EE thread runs on a fiber from ico-pc's platform layer.
add_subdirectory(third_party/ico_platform EXCLUDE_FROM_ALL)
target_link_libraries(ps2_runtime PUBLIC rc_ico_platform)
target_compile_definitions(ps2_runtime PUBLIC PS2X_EE_FIBERS=1)

# Which executable the build is for: usa (SLUS_201.53, game/usa) or eu (SLES_500.77, game/eu). Each version has its own
# recompiled code (output/, output_eu/) and its own address headers (decomp/generated/<version>/, tools/gen_addrs.py);
# the native code is the same source, compiled against them. See NOTES.md, "Europe version".
set(RC_VERSION "usa" CACHE STRING "Game version: usa or eu")
set_property(CACHE RC_VERSION PROPERTY STRINGS usa eu)
if(RC_VERSION STREQUAL "usa")
    set(RC_OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/output")
    set(RC_ELF_NAME "SLUS_201.53")
    set(RC_VERSION_EU 0)
elseif(RC_VERSION STREQUAL "eu")
    set(RC_OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/output_eu")
    set(RC_ELF_NAME "SLES_500.77")
    set(RC_VERSION_EU 1)
else()
    message(FATAL_ERROR "RC_VERSION must be usa or eu, not ${RC_VERSION}")
endif()
set(RC_GENERATED_VERSION_DIR "${CMAKE_CURRENT_SOURCE_DIR}/decomp/generated/${RC_VERSION}")
foreach(f rc_addrs.h rc_fns.h rc_globals.h rc_types.h rc_layout_check.cpp)
    if(NOT EXISTS "${RC_GENERATED_VERSION_DIR}/${f}")
        message(FATAL_ERROR "${RC_GENERATED_VERSION_DIR}/${f} is missing: run tools/setup.sh (README.md)")
    endif()
endforeach()

file(GLOB GAME_SOURCES CONFIGURE_DEPENDS "${RC_OUTPUT_DIR}/*.cpp")

if(ANDROID)
    # A library the app loads (platform/android_main.cpp, the first source: its constructor opens the log), without the debug panel.
    add_library(rc_revenge_pro SHARED
        platform/android_main.cpp
        ${GAME_SOURCES}
        "${PS2RECOMP_DIR}/ps2xRuntime/src/main.cpp"
    )
    set_target_properties(rc_revenge_pro PROPERTIES OUTPUT_NAME "rc_${RC_VERSION}")
    set_source_files_properties(platform/android_main.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE)
    set_source_files_properties("${PS2RECOMP_DIR}/ps2xRuntime/src/main.cpp" PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE
        COMPILE_DEFINITIONS "main=rc_game_main;RC_ANDROID_APP=1")
    target_link_libraries(rc_revenge_pro PRIVATE ps2_runtime SDL3::SDL3 log android)
    target_link_options(rc_revenge_pro PRIVATE -Wl,--wrap=pthread_create -Wl,--build-id=sha1 -Wl,--no-undefined)
else()
    add_executable(rc_revenge_pro
        ${GAME_SOURCES}
        "${PS2RECOMP_DIR}/ps2xRuntime/src/main.cpp"
        "${PS2RECOMP_DIR}/ps2xRuntime/src/lib/ps2_debug_panel.cpp"
    )
    target_link_libraries(rc_revenge_pro PRIVATE ps2_runtime rlImGui imgui)
    target_compile_definitions(rc_revenge_pro PRIVATE PS2X_ENABLE_DEBUG_UI=1)
endif()
target_include_directories(rc_revenge_pro PRIVATE "${RC_OUTPUT_DIR}")
set_target_properties(rc_revenge_pro PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 32)
# Set on the target: per-source options would exclude the files from unity builds.
set(RC_GAME_OPT "-O1" CACHE STRING "Optimization flags for the recompiled game code")
set(RC_VU1_OPT "-O2" CACHE STRING "Optimization flags for the recompiled VU1 microcode")
separate_arguments(RC_GAME_OPT_LIST UNIX_COMMAND "${RC_GAME_OPT}")
separate_arguments(RC_VU1_OPT_LIST UNIX_COMMAND "${RC_VU1_OPT}")
target_compile_options(rc_revenge_pro PRIVATE ${RC_GAME_OPT_LIST})

file(GLOB OVERRIDE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/overrides/*.cpp")
target_sources(rc_revenge_pro PRIVATE ${OVERRIDE_SOURCES})
set_source_files_properties(${OVERRIDE_SOURCES} PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE
    INCLUDE_DIRECTORIES "${RC_GENERATED_VERSION_DIR}")

# Decompiled game code. Its headers are generated from the game's debug data: see tools/stabs2c.py.
file(GLOB DECOMP_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/decomp/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/decomp/src/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1/*.cpp")
list(APPEND DECOMP_SOURCES "${RC_GENERATED_VERSION_DIR}/rc_layout_check.cpp")
target_sources(rc_revenge_pro PRIVATE ${DECOMP_SOURCES})
set_source_files_properties(${DECOMP_SOURCES} PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE
    COMPILE_OPTIONS "-O2;-fwrapv;-fno-strict-aliasing"
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/decomp;${RC_GENERATED_VERSION_DIR};${CMAKE_CURRENT_SOURCE_DIR}/decomp/generated;${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1;${PS2RECOMP_DIR}/ps2xRuntime/src/lib/vu")

# The version defines reach only the hand-written code (the recompiled code is per version already).
set_property(SOURCE ${OVERRIDE_SOURCES} ${DECOMP_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/decomp/oracle/rc_oracle.cpp"
    APPEND PROPERTY COMPILE_DEFINITIONS RC_VERSION_EU=${RC_VERSION_EU} RC_ELF_NAME="${RC_ELF_NAME}")
# Side tags (render/gfx/tags.h, RENDERER_FRAME_RECORD.md section 5): on in the game's own build of the native and
# override code only. The same sources compiled into rc_oracle (or any other target) keep RC_GFX_TAGS 0, so every tag
# call compiles to nothing there.
set_property(SOURCE ${OVERRIDE_SOURCES} ${DECOMP_SOURCES}
    APPEND PROPERTY COMPILE_DEFINITIONS "$<$<STREQUAL:$<TARGET_PROPERTY:NAME>,rc_revenge_pro>:RC_GFX_TAGS=1>")

# The track shader is compiled into the game from the same file tools/shader_check.cpp tests.
set(RC_TRACK_SHADER "${CMAKE_CURRENT_SOURCE_DIR}/decomp/shaders/trdr_shape.vert")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${RC_TRACK_SHADER}")
file(READ "${RC_TRACK_SHADER}" RC_TRACK_SHADER_TEXT)
# Written through a temporary file and copied only when it differs, so a CMake re-run does not touch the header (and
# relink the game) when the shader is unchanged.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/trdr_shape_glsl.h.tmp" "R\"RCGLSL(${RC_TRACK_SHADER_TEXT})RCGLSL\"\n")
file(COPY_FILE "${CMAKE_CURRENT_BINARY_DIR}/generated/trdr_shape_glsl.h.tmp" "${CMAKE_CURRENT_BINARY_DIR}/generated/trdr_shape_glsl.h" ONLY_IF_DIFFERENT)
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1/track_draw.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/generated")

file(GLOB VU1_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/vu1/*.cpp")
if(VU1_SOURCES)
    add_library(rc_vu1_code STATIC ${VU1_SOURCES})
    target_include_directories(rc_vu1_code PRIVATE "${PS2RECOMP_DIR}/ps2xRuntime/src/lib/vu")
    target_link_libraries(rc_vu1_code PUBLIC ps2_runtime)
    target_compile_options(rc_vu1_code PRIVATE ${RC_VU1_OPT_LIST} -w)
    # Generated files only register themselves through static initializers.
    target_link_libraries(rc_revenge_pro PRIVATE -Wl,--whole-archive rc_vu1_code -Wl,--no-whole-archive)
endif()

add_subdirectory(third_party/port_engine EXCLUDE_FROM_ALL)
if(ANDROID AND RC_XXHASH_INCLUDE)
    target_include_directories(rc_port_engine SYSTEM PRIVATE "${RC_XXHASH_INCLUDE}") # xxhash.h
endif()
target_sources(rc_revenge_pro PRIVATE third_party/port_engine/rc_backend.cpp)
set_source_files_properties(third_party/port_engine/rc_backend.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE COMPILE_OPTIONS "-w")
target_link_libraries(rc_revenge_pro PRIVATE rc_port_engine)

# RC_RENDERER=vk (renderer plan P0 step 3, NOTES.md "RC_RENDERER=vk"): an SDL3 window and input and the vendored RHI
# (third_party/ico_rhi, Vulkan) presenting, in place of the runtime's raylib window. platform/vk_host.cpp installs
# the runtime's host platform hooks only when RC_RENDERER=vk, so the default run is unchanged. The game only: the
# oracle neither links it nor installs hooks. The RHI uses port_engine's Vulkan-Headers and volk (one volk).
include(FetchContent)
FetchContent_GetProperties(vulkan_headers)
FetchContent_GetProperties(volk)
set(RC_VULKAN_INCLUDE_DIR "${vulkan_headers_SOURCE_DIR}/include")
set(RC_VOLK_DIR "${volk_SOURCE_DIR}")
set(RC_VOLK_TARGET volk::volk)
add_subdirectory(third_party/ico_rhi EXCLUDE_FROM_ALL)
set(RC_PLATFORM_SHADER_HEADERS "")
foreach(stage vert frag)
    set(_src "${CMAKE_CURRENT_SOURCE_DIR}/platform/present.${stage}")
    set(_out "${CMAKE_CURRENT_BINARY_DIR}/generated/present_${stage}.h")
    add_custom_command(OUTPUT "${_out}"
        COMMAND ${RC_GLSLANG} -V --target-env vulkan1.0 --vn spv_present_${stage} -o "${_out}" "${_src}"
        DEPENDS "${_src}" COMMENT "glslangValidator present.${stage}" VERBATIM)
    list(APPEND RC_PLATFORM_SHADER_HEADERS "${_out}")
endforeach()
# (Vulkan R4) the native picture's own pass
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/present_native_frag.h"
    COMMAND ${RC_GLSLANG} -V --target-env vulkan1.0 --vn spv_present_native_frag -o "${CMAKE_CURRENT_BINARY_DIR}/generated/present_native_frag.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/present_native.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/platform/present_native.frag" COMMENT "glslangValidator present_native.frag" VERBATIM)
list(APPEND RC_PLATFORM_SHADER_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/generated/present_native_frag.h")
target_sources(rc_revenge_pro PRIVATE platform/vk_host.cpp platform/gs_off.cpp ${RC_PLATFORM_SHADER_HEADERS})
if(WIN32)
    # The discrete GPU on hybrid laptops; started with no arguments, hand over to rc-launcher.exe beside it. The window
    # icon from icon.ico (decomp/rc_save_icon.h).
    target_sources(rc_revenge_pro PRIVATE platform/win_gpu.cpp platform/win_icon.cpp platform/crash_report.cpp)
    target_link_libraries(rc_revenge_pro PRIVATE shell32)
    include(platform/windows_manifest.cmake) # UTF-8 paths
    rc_add_manifest(rc_revenge_pro)
    set_source_files_properties(platform/win_gpu.cpp platform/win_icon.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE) # windows.h vs raylib
    # The crash report names the version (the last tag) and the commit: as of the last configure, so a release is
    # configured anew (tools/release/build.ps1).
    execute_process(COMMAND git describe --tags --always --dirty WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE RC_CRASH_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND git rev-parse --short HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE RC_CRASH_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(RC_RELEASE_NAME) # (tools/release/build.ps1 -Name)
        set(RC_CRASH_VERSION "${RC_RELEASE_NAME}")
    endif()
    set_source_files_properties(platform/crash_report.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/decomp;${RC_GENERATED_VERSION_DIR};${CMAKE_CURRENT_SOURCE_DIR}/decomp/generated"
        COMPILE_DEFINITIONS "RC_VERSION_EU=${RC_VERSION_EU};RC_BUILD_VERSION=\"${RC_CRASH_VERSION} (commit ${RC_CRASH_COMMIT})\"")
endif()
set_source_files_properties(platform/vk_host.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/generated")
set_source_files_properties(platform/gs_off.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE)
target_link_libraries(rc_revenge_pro PRIVATE rc_ico_rhi)

# The frame record (renderer plan P1 step 4, RENDERER_FRAME_RECORD.md; NOTES.md "Frame record"). rc_record: the format,
# page shadow, chain walker, writer and reader (needs only zlib); rc_record_emu: keyframe state <-> the runtime. The game
# links both and render/record/capture.cpp, which installs the runtime's capture hooks only when RC_FRAME_RECORD is set.
# The oracle links none of it. No usage requirements leak into the game's other sources (their compile lines stay
# as they were): include folders are set per source.
find_package(ZLIB REQUIRED)
set(RC_RECORD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/render/record")
add_library(rc_record STATIC "${RC_RECORD_DIR}/page_tracker.cpp" "${RC_RECORD_DIR}/chain_walk.cpp" "${RC_RECORD_DIR}/writer.cpp"
    "${RC_RECORD_DIR}/reader.cpp" "${RC_RECORD_DIR}/ram_image.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/render/gfx/tags.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/render/gfx/draw3d_record.cpp")
target_link_libraries(rc_record PRIVATE ZLIB::ZLIB)
target_compile_definitions(rc_record PRIVATE RC_GFX_TAGS=1)
target_compile_options(rc_record PRIVATE -O2)
add_library(rc_record_emu STATIC "${RC_RECORD_DIR}/emu_state.cpp")
target_link_libraries(rc_record_emu PRIVATE ps2_runtime)
target_compile_options(rc_record_emu PRIVATE -O2)
execute_process(COMMAND git describe --always --dirty WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE RC_BUILD_DESCRIBE OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT RC_BUILD_DESCRIBE)
    set(RC_BUILD_DESCRIBE "unknown")
endif()
target_sources(rc_revenge_pro PRIVATE "${RC_RECORD_DIR}/capture.cpp")
set_source_files_properties("${RC_RECORD_DIR}/capture.cpp" PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE COMPILE_OPTIONS "-O2"
    COMPILE_DEFINITIONS "RC_VERSION_EU=${RC_VERSION_EU};RC_ELF_NAME=\"${RC_ELF_NAME}\";RC_BUILD_DESCRIBE=\"${RC_BUILD_DESCRIBE}\";RC_GFX_TAGS=1")
target_link_libraries(rc_revenge_pro PRIVATE rc_record_emu rc_record)
# rc_replay (tools/rc_replay): reads dumps and feeds consumers; links the runtime and the VU1 library, no recompiled
# game code, no disc. ninja -C build-decomp rc_replay. rc_record_test: the container's round trip without the game.
add_executable(rc_replay EXCLUDE_FROM_ALL tools/rc_replay/rc_replay.cpp tools/rc_replay/emu.cpp)
target_include_directories(rc_replay PRIVATE "${RC_RECORD_DIR}")
target_link_libraries(rc_replay PRIVATE rc_record rc_record_emu ps2_runtime ZLIB::ZLIB)
if(WIN32)
    # MinGW: the inline thread_local vu1_impl::packetSink of an LTO object (the runtime) and of a plain one
    # (vif_survey.cpp) do not merge as COMDAT; they are one variable, so the first definition serves both.
    target_link_options(rc_replay PRIVATE -Wl,--allow-multiple-definition)
endif()
# (step 8 batch R) --rereference names the build in the copy's NOTE.
set_source_files_properties(tools/rc_replay/emu.cpp PROPERTIES COMPILE_DEFINITIONS "RC_BUILD_DESCRIBE=\"${RC_BUILD_DESCRIBE}\"")
if(TARGET rc_vu1_code)
    target_compile_definitions(rc_replay PRIVATE RC_HAVE_VU1_CODE=1)
    target_link_libraries(rc_replay PRIVATE -Wl,--whole-archive rc_vu1_code -Wl,--no-whole-archive)
endif()
# rc_tex (render/tex; renderer plan P1 step 5, RENDERER_FRAME_RECORD.md section 17): the host's shadow of GS texture
# memory, the GIF walker, texture decode and the texture cache. Linked by rc_replay (the tex consumer) and rc_tex_test
# only: nothing of it is in the game or the oracle yet (the live reader of steps 6-9 will link it).
set(RC_TEX_DIR "${CMAKE_CURRENT_SOURCE_DIR}/render/tex")
add_library(rc_tex STATIC EXCLUDE_FROM_ALL "${RC_TEX_DIR}/gs_layout.cpp" "${RC_TEX_DIR}/gs_memory.cpp" "${RC_TEX_DIR}/gif_walk.cpp"
    "${RC_TEX_DIR}/tex_decode.cpp" "${RC_TEX_DIR}/tex_cache.cpp" "${RC_TEX_DIR}/tex_shadow.cpp")
target_compile_options(rc_tex PRIVATE -O2)
target_link_libraries(rc_tex PRIVATE rc_record)
target_sources(rc_replay PRIVATE tools/rc_replay/tex.cpp)
target_link_libraries(rc_replay PRIVATE rc_tex)
# rc_blit (render/blit; renderer plan P1 step 6, RENDERER_FRAME_RECORD.md section 18): the displayed picture from uploads
# into the frame buffer and DISPFB2 (FrameBlit, CPU, on rc_tex), and rc_blit_vk, its GPU half on the vendored RHI
# (BlitPresenter: upload, draw with the presentation transform, read back). Linked by rc_replay (the blit consumer)
# only: nothing of it is in the game or the oracle yet.
set(RC_BLIT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/render/blit")
add_library(rc_blit STATIC EXCLUDE_FROM_ALL "${RC_BLIT_DIR}/frame_blit.cpp")
target_compile_options(rc_blit PRIVATE -O2)
target_link_libraries(rc_blit PRIVATE rc_tex rc_record)
set(RC_BLIT_SHADER_HEADERS "")
foreach(stage vert frag)
    set(_src "${RC_BLIT_DIR}/blit.${stage}")
    set(_out "${CMAKE_CURRENT_BINARY_DIR}/generated/blit_${stage}.h")
    add_custom_command(OUTPUT "${_out}"
        COMMAND ${RC_GLSLANG} -V --target-env vulkan1.0 --vn spv_blit_${stage} -o "${_out}" "${_src}"
        DEPENDS "${_src}" COMMENT "glslangValidator blit.${stage}" VERBATIM)
    list(APPEND RC_BLIT_SHADER_HEADERS "${_out}")
endforeach()
add_library(rc_blit_vk STATIC EXCLUDE_FROM_ALL "${RC_BLIT_DIR}/blit_presenter.cpp" ${RC_BLIT_SHADER_HEADERS})
target_include_directories(rc_blit_vk PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_options(rc_blit_vk PRIVATE -O2)
target_link_libraries(rc_blit_vk PUBLIC rc_ico_rhi)
target_sources(rc_replay PRIVATE tools/rc_replay/blit.cpp tools/rc_replay/gif2d_survey.cpp)
target_link_libraries(rc_replay PRIVATE rc_blit rc_blit_vk rc_tex)
# rc_gs2d (render/gs2d; renderer plan P1 step 7, RENDERER_2D_DESIGN.md): the 2D packet's reader, draw list, plan and
# GIF re-encoder, on rc_tex (TexShadow, GifWalker, TextureCache). Linked by rc_replay (the gif2d consumer); not by the
# game or the oracle.
set(RC_GS2D_DIR "${CMAKE_CURRENT_SOURCE_DIR}/render/gs2d")
add_library(rc_gs2d STATIC EXCLUDE_FROM_ALL "${RC_GS2D_DIR}/gif2d_reader.cpp" "${RC_GS2D_DIR}/gs_plan.cpp" "${RC_GS2D_DIR}/gs2d_encode.cpp"
    "${RC_GS2D_DIR}/gs_model.cpp" "${RC_GS2D_DIR}/gs_cover.cpp")
# gs_model reproduces the software GS's float expressions operator by operator (no contraction), as the runtime is built.
target_compile_options(rc_gs2d PRIVATE -O2 -ffp-contract=off -fno-fast-math)
target_link_libraries(rc_gs2d PRIVATE rc_tex rc_record)
target_sources(rc_replay PRIVATE tools/rc_replay/gif2d.cpp)
target_link_libraries(rc_replay PRIVATE rc_gs2d rc_tex)
# rc_gs2d_vk (step 7 batch 2, RENDERER_2D_DESIGN.md sections 4-8): the draw list on the vendored RHI (Gs2dVk) and its
# shaders. Linked by rc_gs2d_test and (batch 3) rc_replay; not by the game or the oracle.
set(RC_GS2D_SHADER_HEADERS "")
foreach(_entry "gs2d.vert|gs2d_vert" "gs2d.vert|gs2d_points_vert|-DGS2D_POINTS" "gs2d.frag|gs2d_frag" "gs2d.frag|gs2d_probe_frag|-DGS2D_PROBE"
             "gs2d.frag|gs2d_read_frag|-DGS2D_DSTREAD"
             "gs2d_seed.vert|gs2d_seed_vert" "gs2d_seed.frag|gs2d_seed_frag"
             # (Vulkan R4) the enhanced picture's builds (GS2D_SCALED) and the picture blit
             "gs2d.vert|gs2d_scaled_vert|-DGS2D_SCALED" "gs2d.frag|gs2d_scaled_frag|-DGS2D_SCALED"
             "gs2d.frag|gs2d_scaled_read_frag|-DGS2D_SCALED|-DGS2D_DSTREAD"
             "gs2d_blit.vert|gs2d_blit_vert" "gs2d_blit.frag|gs2d_blit_frag")
    string(REPLACE "|" ";" spec "${_entry}")
    list(GET spec 0 _file)
    list(GET spec 1 _name)
    list(LENGTH spec _n)
    set(_def "")
    if(_n GREATER 2)
        list(SUBLIST spec 2 -1 _def)
    endif()
    set(_src "${RC_GS2D_DIR}/${_file}")
    set(_out "${CMAKE_CURRENT_BINARY_DIR}/generated/${_name}.h")
    add_custom_command(OUTPUT "${_out}"
        COMMAND ${RC_GLSLANG} -V --target-env vulkan1.0 ${_def} --vn spv_${_name} -o "${_out}" "${_src}"
        DEPENDS "${_src}" COMMENT "glslangValidator ${_name}" VERBATIM)
    list(APPEND RC_GS2D_SHADER_HEADERS "${_out}")
endforeach()
# (Way B, NATIVE_3D_DESIGN.md 6) The triangles' compute shader: Vulkan 1.1 SPIR-V with float controls (round toward zero).
set(_out "${CMAKE_CURRENT_BINARY_DIR}/generated/spv_shape_comp.h")
add_custom_command(OUTPUT "${_out}"
    COMMAND ${RC_GLSLANG} -V --target-env vulkan1.1 --vn spv_shape_comp -o "${_out}" "${RC_GS2D_DIR}/shape.comp"
    DEPENDS "${RC_GS2D_DIR}/shape.comp" COMMENT "glslangValidator shape.comp" VERBATIM)
list(APPEND RC_GS2D_SHADER_HEADERS "${_out}")
add_library(rc_gs2d_vk STATIC EXCLUDE_FROM_ALL "${RC_GS2D_DIR}/gs2d_vk.cpp" "${RC_GS2D_DIR}/shape_gpu.cpp" ${RC_GS2D_SHADER_HEADERS})
target_include_directories(rc_gs2d_vk PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" "$<TARGET_PROPERTY:rc_ico_rhi_vulkan,INCLUDE_DIRECTORIES>")
target_compile_options(rc_gs2d_vk PRIVATE -O2 -ffp-contract=off -fno-fast-math)
target_link_libraries(rc_gs2d_vk PUBLIC rc_ico_rhi PRIVATE rc_gs2d rc_tex)
# rc_gs2d_test (tools/rc_replay/gs2d_test.cpp, RENDERER_2D_DESIGN.md 9): the model's self-check and tests T1-T7 through
# the emulated GS (the runtime's software GS, alone), gs_model and Gs2dVk.
add_executable(rc_gs2d_test EXCLUDE_FROM_ALL tools/rc_replay/gs2d_test.cpp)
target_compile_options(rc_gs2d_test PRIVATE -O2 -ffp-contract=off -fno-fast-math)
target_link_libraries(rc_gs2d_test PRIVATE rc_gs2d_vk rc_gs2d rc_tex rc_record ps2_runtime ZLIB::ZLIB)
# (step 7 batch 3) rc_replay's gif2d --vk: check (c), the draw list through Gs2dVk over the emulated frame and Z buffers.
target_sources(rc_replay PRIVATE tools/rc_replay/gif2d_vk.cpp)
target_link_libraries(rc_replay PRIVATE rc_gs2d_vk rc_gs2d rc_tex)
# (step 8's design) rc_replay's vifstat consumer: measurement for RENDERER_3D_DESIGN.md. It repeats every emulated VU1
# run with the C++ references of decomp/vu1 (the shape programs only: not vu1_check.cpp or track_draw.cpp, which belong
# to the game), compiled as the game compiles them.
set(RC_VU1_REF_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1/vu_shape.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1/trdr_shape.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1/env_shape.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1/water_shape.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1/skin_shape.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1/terdr_shape.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1/rdr_shape.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1/vu1_io.cpp")
add_library(rc_vu1_ref STATIC EXCLUDE_FROM_ALL ${RC_VU1_REF_SOURCES})
target_compile_options(rc_vu1_ref PRIVATE -O2 -fwrapv -fno-strict-aliasing)
target_include_directories(rc_vu1_ref PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1")
# (step 9 batch 1, RENDERER_P2_DESIGN.md 4.1) rc_vu1_lean: the same sources built a second time with RC_VU1_LEAN=1
# (namespace rc::vu1l, vu_lean.h's arithmetic under RZ + FTZ + DAZ), the same flags; the strict build is untouched.
# Its run uses the strict build's program names and entries, hence the link to rc_vu1_ref.
add_library(rc_vu1_lean STATIC EXCLUDE_FROM_ALL ${RC_VU1_REF_SOURCES})
target_compile_options(rc_vu1_lean PRIVATE -O2 -fwrapv -fno-strict-aliasing)
target_compile_definitions(rc_vu1_lean PRIVATE RC_VU1_LEAN=1)
target_include_directories(rc_vu1_lean PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1")
target_link_libraries(rc_vu1_lean PUBLIC rc_vu1_ref)
# rc_vu1_test: check (s), the lean operations against the strict ones (tools/rc_replay/vu1_test.cpp).
add_executable(rc_vu1_test EXCLUDE_FROM_ALL tools/rc_replay/vu1_test.cpp)
target_compile_options(rc_vu1_test PRIVATE -O2 -fwrapv -fno-strict-aliasing)
target_link_libraries(rc_vu1_test PRIVATE rc_vu1_lean)
target_sources(rc_replay PRIVATE tools/rc_replay/vif_survey.cpp)
set_property(SOURCE tools/rc_replay/vif_survey.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${PS2RECOMP_DIR}/ps2xRuntime/src/lib/vu")
set_property(SOURCE tools/rc_replay/vif_survey.cpp APPEND PROPERTY COMPILE_OPTIONS "-O2")
target_link_libraries(rc_replay PRIVATE rc_vu1_ref)
# (step 8 batch 1, RENDERER_3D_DESIGN.md 2) rc_vif: the VIF1 chain reader and the VU1 program table, on the references;
# rc_frame: the frame reader (VIF1 reader + the GIF reader of step 7). Linked by rc_replay (the vif and gif2d
# consumers); not by the game or the oracle. Neither includes a runtime header.
# (P2 step 9 batch 3, RENDERER_P2_DESIGN.md 4.2) rc_shape: the fast paths (render/shape), on the lean references; the
# references' flags. No runtime header, no GIF reader (a path's output goes to a FastSink).
add_library(rc_shape STATIC EXCLUDE_FROM_ALL render/shape/fast_trdr.cpp render/shape/fast_env.cpp render/shape/fast_terdr.cpp
    render/shape/fast_skin.cpp render/shape/fast_water.cpp)
target_compile_options(rc_shape PRIVATE -O2 -fwrapv -fno-strict-aliasing)
target_link_libraries(rc_shape PUBLIC rc_vu1_lean)
add_library(rc_vif STATIC EXCLUDE_FROM_ALL render/vif/vif1_reader.cpp render/vif/vu1_programs.cpp render/vif/fast_pool.cpp)
target_compile_options(rc_vif PRIVATE -O2)
target_link_libraries(rc_vif PUBLIC rc_vu1_ref rc_vu1_lean rc_shape PRIVATE rc_record)
add_library(rc_frame STATIC EXCLUDE_FROM_ALL render/frame/frame_reader.cpp)
target_compile_options(rc_frame PRIVATE -O2)
target_link_libraries(rc_frame PUBLIC rc_vif rc_gs2d rc_tex rc_record)
target_sources(rc_replay PRIVATE tools/rc_replay/vif.cpp)
set_property(SOURCE tools/rc_replay/vif.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${PS2RECOMP_DIR}/ps2xRuntime/src/lib/vu")
set_property(SOURCE tools/rc_replay/vif.cpp APPEND PROPERTY COMPILE_OPTIONS "-O2")
target_link_libraries(rc_replay PRIVATE rc_frame rc_vif rc_gs2d rc_tex rc_vu1_ref)
# (step 9's design, RENDERER_P2_DESIGN.md 3) rc_replay's shapestat consumer: measurement. shape_lean.cpp includes the
# references' sources as text under another namespace (their arithmetic replaced), compiled as rc_vu1_ref compiles them.
target_sources(rc_replay PRIVATE tools/rc_replay/shape_survey.cpp tools/rc_replay/shape_lean.cpp)
set_property(SOURCE tools/rc_replay/shape_survey.cpp tools/rc_replay/shape_lean.cpp APPEND PROPERTY COMPILE_OPTIONS "-O2;-fwrapv;-fno-strict-aliasing")
set_property(SOURCE tools/rc_replay/shape_lean.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/decomp/vu1")
# (step 7 batch 5, RENDERER_2D_DESIGN.md 20) rc_live: live 2D under RC_RENDERER=vk RC_VK_PICTURE=native: the frame reader
# as a live consumer of the capture (EE thread), the draw list published at the cycle close, the presenter drawing it
# through Gs2dVk (render/live). The game links it (and through it rc_frame, rc_vif, rc_gs2d, rc_gs2d_vk, rc_blit, rc_tex)
# with no usage requirements reaching the game's other sources; platform/vk_host.cpp calls it only when RC_VK_PICTURE=native.
# The oracle links none of it. rc_replay's live2d consumer runs the same reader and presenter on a dump.
add_library(rc_live STATIC EXCLUDE_FROM_ALL render/live/live2d.cpp render/live/live_host.cpp render/live/kick_queue.cpp)
target_compile_options(rc_live PRIVATE -O2)
target_link_libraries(rc_live PRIVATE rc_frame rc_vif rc_blit rc_gs2d_vk rc_gs2d rc_tex rc_record rc_ico_rhi ZLIB::ZLIB)
target_include_directories(rc_live PRIVATE third_party/ps2recomp/ps2xRuntime/include) # runtime/ps2_check_log.h (header only)
target_link_libraries(rc_revenge_pro PRIVATE rc_live)
target_sources(rc_replay PRIVATE tools/rc_replay/live2d.cpp tools/rc_replay/dlst.cpp)
set_property(SOURCE tools/rc_replay/dlst.cpp APPEND PROPERTY COMPILE_OPTIONS "-O2")
target_link_libraries(rc_replay PRIVATE rc_live rc_frame rc_vif rc_blit rc_gs2d_vk rc_gs2d rc_tex rc_record)
# (step 8 batch 3, RENDERER_3D_DESIGN.md 11.5 and 19) rc_replay's vk consumer: the chained replay, the frame reader and
# Gs2dVk on a dump with no emulated machine.
target_sources(rc_replay PRIVATE tools/rc_replay/frame_vk.cpp)
set_property(SOURCE tools/rc_replay/frame_vk.cpp APPEND PROPERTY COMPILE_OPTIONS "-O2")
# (P2 step 9 batch 2, RENDERER_P2_DESIGN.md 9) rc_replay's lists consumer: check (e), the fast reader against the strict.
target_sources(rc_replay PRIVATE tools/rc_replay/lists.cpp)
set_property(SOURCE tools/rc_replay/lists.cpp APPEND PROPERTY COMPILE_OPTIONS "-O2")
add_executable(rc_tex_test EXCLUDE_FROM_ALL tools/rc_replay/tex_test.cpp)
target_compile_options(rc_tex_test PRIVATE -O2)
target_link_libraries(rc_tex_test PRIVATE rc_tex rc_record ZLIB::ZLIB)
add_executable(rc_record_test EXCLUDE_FROM_ALL tools/rc_replay/record_test.cpp)
target_include_directories(rc_record_test PRIVATE "${RC_RECORD_DIR}")
target_link_libraries(rc_record_test PRIVATE rc_record)
# rc_vumul_test: the VU multiply's operands (tools/vu_mul_test.cpp; NOTES.md "Speedometer bar flashed to full"), with
# the recompiled game code's options. ninja -C build-decomp rc_vumul_test && build-decomp/rc_vumul_test
add_executable(rc_vumul_test EXCLUDE_FROM_ALL tools/vu_mul_test.cpp)
target_compile_options(rc_vumul_test PRIVATE ${RC_GAME_OPT_LIST})
target_link_libraries(rc_vumul_test PRIVATE ps2_runtime)
foreach(t rc_record rc_record_emu)
    target_include_directories(${t} PRIVATE "${RC_RECORD_DIR}")
endforeach()
set_property(SOURCE "${RC_RECORD_DIR}/capture.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES "${RC_RECORD_DIR}")

# Profile-guided build. RC_PGO=generate builds an instrumented executable; running it (a scripted game run, for
# example tools/play.sh replay) writes a profile, and RC_PGO=use rebuilds with it in the same build folder.
# Only the runtime and VU1 code are instrumented: they hold the hot paths, and the game code
# then compiles once for all modes.
set(RC_PGO "off" CACHE STRING "off, generate or use")
set(RC_PGO_TARGETS ps2_runtime ps2_iop)
if(TARGET rc_vu1_code)
    list(APPEND RC_PGO_TARGETS rc_vu1_code)
endif()
if(RC_PGO STREQUAL "generate")
    foreach(t ${RC_PGO_TARGETS})
        target_compile_options(${t} PRIVATE -fprofile-generate -fprofile-update=prefer-atomic)
    endforeach()
    target_link_options(rc_revenge_pro PRIVATE -fprofile-generate)
    set_property(SOURCE ${OVERRIDE_SOURCES} APPEND PROPERTY COMPILE_DEFINITIONS RC_PGO_GEN=1)
elseif(RC_PGO STREQUAL "use")
    foreach(t ${RC_PGO_TARGETS})
        target_compile_options(${t} PRIVATE -fprofile-use -fprofile-correction
            -Wno-missing-profile -Wno-coverage-mismatch)
    endforeach()
endif()

if(NOT TARGET vu1_recomp)
    add_executable(vu1_recomp EXCLUDE_FROM_ALL "${PS2RECOMP_DIR}/ps2xTest/tools/vu1_recomp.cpp")
    target_link_libraries(vu1_recomp PRIVATE ps2_runtime)
    target_include_directories(vu1_recomp PRIVATE "${PS2RECOMP_DIR}/ps2xRuntime/src/lib/vu")
endif()

# The offline oracle (decomp/oracle/rc_oracle.cpp, tools/oracle.sh): the same recompiled, decompiled and override code as
# the game, run on RAM dumps without the window, game loop or threads. Built in its own folder so the game's build is
# left alone: cmake -S . -B build-oracle -G Ninja && ninja -C build-oracle rc_oracle
set(RC_ORACLE_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/decomp/oracle/rc_oracle.cpp")
add_executable(rc_oracle EXCLUDE_FROM_ALL ${GAME_SOURCES} ${OVERRIDE_SOURCES} ${DECOMP_SOURCES} "${RC_ORACLE_SOURCE}"
    third_party/port_engine/rc_backend.cpp)
target_include_directories(rc_oracle PRIVATE "${RC_OUTPUT_DIR}")
target_link_libraries(rc_oracle PRIVATE ps2_runtime rc_port_engine)
set_target_properties(rc_oracle PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 32)
target_compile_options(rc_oracle PRIVATE ${RC_GAME_OPT_LIST})
set_source_files_properties("${RC_ORACLE_SOURCE}" PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE
    COMPILE_OPTIONS "-O2;-fwrapv;-fno-strict-aliasing"
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/decomp;${RC_GENERATED_VERSION_DIR};${CMAKE_CURRENT_SOURCE_DIR}/decomp/generated;${CMAKE_CURRENT_SOURCE_DIR}/decomp/oracle")
if(TARGET rc_vu1_code)
    target_link_libraries(rc_oracle PRIVATE -Wl,--whole-archive rc_vu1_code -Wl,--no-whole-archive)
endif()

# rc_audio (audio/; AUDIO_DESIGN.md 3.3, native sound batch 2): Spu2Mixer, IopSpu2's SPU2 model driven by a queue of
# register writes and transfers. Not in the game yet (batch 5 wires it in). rc_audio_replay renders an RC_AUDIO_TRACE
# through it and compares the PCM with the emulated path's (NOTES.md "Native sound batch 2"); --ref also replays into
# IopSpu2 itself. rc_audio_replay_faults is the same tool on a build of the mixer with planted faults (--fault), which
# must make that comparison fail. cmake --build build-decomp --target rc_audio_replay rc_audio_replay_faults
#
# Batch 3 (NOTES.md "Native sound batch 3"): SdrdrvHost, the host sdrdrv (SID 0x80000701), and SdrdrvShadow, which
# the game runs beside the emulated path under RC_AUDIO_SHADOW (the only part of rc_audio the game links).
# rc_sdrdrv_replay drives SdrdrvHost with a trace's RPCs and compares its writes, transfers and replies with the
# trace's; rc_sdrdrv_replay_faults is the same on a host with planted faults (--fault).
# cmake --build build-decomp --target rc_sdrdrv_replay rc_sdrdrv_replay_faults
#
# Batch 4 (NOTES.md "Native sound batch 4"): MusicHost, the host MUSICIRX (SID 0x12345), with its disc reader
# (music_disc: the image file, the stream cache and its loader thread). rc_music_replay drives it with a trace's
# MUSICIRX RPCs and the disc image, lets its own voice positions trigger the refills, and compares the RPCs, the
# stream thread's work and voice 23's samples with the trace's; rc_music_replay_faults plants faults (--fault).
# cmake --build build-decomp --target rc_music_replay rc_music_replay_faults
#
# RC_AUDIO_SHADOW_FAULTS=ON (test builds only, never a release): the game's shadow uses the host with the planted
# faults, chosen by RC_AUDIO_SHADOW_FAULT=<name>, to show that the live comparison fails on them too.
option(RC_AUDIO_SHADOW_FAULTS "test only: the RC_AUDIO_SHADOW host can have planted faults" OFF)
set(RC_AUDIO_SOURCES audio/spu2_mixer.cpp audio/sdrdrv_host.cpp audio/sdrdrv_shadow.cpp audio/music_host.cpp audio/music_disc.cpp
    audio/music_shadow.cpp)
add_library(rc_audio STATIC EXCLUDE_FROM_ALL ${RC_AUDIO_SOURCES})
add_library(rc_audio_faults STATIC EXCLUDE_FROM_ALL ${RC_AUDIO_SOURCES})
# PRIVATE, and repeated on whatever includes its headers: PUBLIC would reach every source of the game when it links this.
target_compile_definitions(rc_audio_faults PRIVATE RC_AUDIO_FAULTS=1)
if(RC_AUDIO_SHADOW_FAULTS)
    target_link_libraries(rc_revenge_pro PRIVATE rc_audio_faults)
    set_property(SOURCE overrides/rc_audio_shadow.cpp APPEND PROPERTY COMPILE_DEFINITIONS RC_AUDIO_FAULTS=1)
else()
    target_link_libraries(rc_revenge_pro PRIVATE rc_audio)
endif()
target_link_libraries(rc_oracle PRIVATE rc_audio) # the overrides it shares with the game
# Batch 5 (NOTES.md "Native sound batch 5"): NativeSound, the native path live (the default; not with RC_AUDIO=emu, audio_engine=emu):
# SdrdrvHost and MusicHost in front of a Spu2Mixer pulled by an SDL3 audio stream. Its own library, as it needs SDL3
# and the replay tools do not; the game and the oracle (which share overrides/rc_audio_native.cpp) link it.
if(NOT TARGET SDL3::SDL3)
    find_package(SDL3 CONFIG REQUIRED COMPONENTS SDL3-shared)
endif()
add_library(rc_audio_native STATIC EXCLUDE_FROM_ALL audio/native_sound.cpp)
target_link_libraries(rc_audio_native PUBLIC SDL3::SDL3)
if(RC_AUDIO_SHADOW_FAULTS)
    # The hosts' layout has the fault member then: everything that holds one by value is built the same way.
    target_link_libraries(rc_audio_native PUBLIC rc_audio_faults)
    target_compile_definitions(rc_audio_native PRIVATE RC_AUDIO_FAULTS=1)
    set_property(SOURCE overrides/rc_audio_native.cpp APPEND PROPERTY COMPILE_DEFINITIONS RC_AUDIO_FAULTS=1)
else()
    target_link_libraries(rc_audio_native PUBLIC rc_audio)
endif()
target_link_libraries(rc_revenge_pro PRIVATE rc_audio_native)
target_link_libraries(rc_oracle PRIVATE rc_audio_native)
add_executable(rc_sdrdrv_replay EXCLUDE_FROM_ALL tools/rc_audio_replay/rc_sdrdrv_replay.cpp)
target_link_libraries(rc_sdrdrv_replay PRIVATE rc_audio)
add_executable(rc_sdrdrv_replay_faults EXCLUDE_FROM_ALL tools/rc_audio_replay/rc_sdrdrv_replay.cpp)
target_link_libraries(rc_sdrdrv_replay_faults PRIVATE rc_audio_faults)
target_compile_definitions(rc_sdrdrv_replay_faults PRIVATE RC_AUDIO_FAULTS=1)
add_executable(rc_music_replay EXCLUDE_FROM_ALL tools/rc_audio_replay/rc_music_replay.cpp)
target_link_libraries(rc_music_replay PRIVATE rc_audio)
add_executable(rc_music_replay_faults EXCLUDE_FROM_ALL tools/rc_audio_replay/rc_music_replay.cpp)
target_link_libraries(rc_music_replay_faults PRIVATE rc_audio_faults)
target_compile_definitions(rc_music_replay_faults PRIVATE RC_AUDIO_FAULTS=1)
foreach(t rc_audio_replay rc_audio_replay_faults)
    add_executable(${t} EXCLUDE_FROM_ALL tools/rc_audio_replay/rc_audio_replay.cpp)
    target_include_directories(${t} PRIVATE "${PS2RECOMP_DIR}/ps2xIOP/src")
    target_link_libraries(${t} PRIVATE ps2_iop)
endforeach()
target_link_libraries(rc_audio_replay PRIVATE rc_audio)
target_link_libraries(rc_audio_replay_faults PRIVATE rc_audio_faults)
target_compile_definitions(rc_audio_replay_faults PRIVATE RC_AUDIO_FAULTS=1)
# Batch 7 (NOTES.md "Native sound batch 7"): audio_latency, a WASAPI loopback recorder and the analysis of the game's
# RC_AUDIO_MARK marks in its recording (the latency up to the output device). It only listens: no device, volume or
# mode is changed. cmake --build build-decomp --target audio_latency
if(WIN32)
    add_executable(audio_latency EXCLUDE_FROM_ALL tools/audio_latency/audio_latency.cpp)
    target_link_libraries(audio_latency PRIVATE ole32)
    if(MINGW)
        target_link_options(audio_latency PRIVATE -static) # runs without the MinGW runtime DLLs on the path
    endif()
endif()
