# GTA2 on Android (docs/android.md), stage 0: libmain.so for the APK, the 2D
# game on win32hle's software Direct3D over SDL2. Included by the root
# CMakeLists.txt only when the NDK toolchain sets ANDROID, which then
# returns; the Mac build never reads this file. tools/android/build.sh
# configures it with the toolchain values.
#
# libmain.so is made of:
#   - the 46 C files of the Mac gta2 target (GTA2_ANDROID_HOST_SOURCES, in its
#     order; tools/android/check_sources.py keeps the two lists equal). Its 15
#     .m files are Metal: src/android/gta2_android_nogpu.c gives their 51
#     symbols the Mac's own no-GPU behaviour;
#   - win32hle's C, with the GTA2 copies of screen.c and ddraw.c
#     (cmake/Gta2Hle.cmake) and two Android copies of kernel32.c and gdidc.c
#     (src/android/hle-patches); no d3d_metal.m;
#   - the lift, recompiled with the guest's 4 GB at GTA2_ANDROID_MEM_BASE,
#     inside the tablet's 39-bit address space (the Mac's 0x100000000000 is
#     above it).
# SDL2 is built from source as libSDL2.so, which SDLActivity loads by name;
# SDL2_ttf (freetype vendored, no harfbuzz) is linked in statically.

if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "GTA2 on Android builds for arm64-v8a only (ANDROID_ABI is '${ANDROID_ABI}')")
endif()

set(GTA2_ANDROID_SRC "$ENV{HOME}/Android/src" CACHE PATH
    "Folder holding SDL2-2.32.10/ and SDL2_ttf-2.24.0/ (tools/android/fetch_deps.sh)")
set(GTA2_ANDROID_MEM_BASE "0x2000000000ull" CACHE STRING
    "The guest's 4 GB as a constant host address (empty: chosen at run time, g_mem_base)")

file(GLOB GTA2_RECOMP_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/recomp/gen_gta2/*.c")
if(NOT GTA2_RECOMP_SOURCES)
    message(FATAL_ERROR
        "No lifted GTA2 in src/recomp/gen_gta2 (git-ignored, made from the owner's game). In a worktree, copy it:\n"
        "  rsync -a /Users/erik-martins/Desktop/recomp-new-worl/src/recomp/ src/recomp/")
endif()
foreach(dep SDL2-2.32.10 SDL2_ttf-2.24.0)
    if(NOT EXISTS "${GTA2_ANDROID_SRC}/${dep}/CMakeLists.txt")
        message(FATAL_ERROR "No ${dep} in ${GTA2_ANDROID_SRC}: run zsh tools/android/fetch_deps.sh")
    endif()
endforeach()

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# --- SDL2, shared: SDLActivity loads libSDL2.so and calls it by JNI name ---
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
add_subdirectory("${GTA2_ANDROID_SRC}/SDL2-2.32.10" sdl2 EXCLUDE_FROM_ALL)

# --- SDL2_ttf, static, freetype vendored, no harfbuzz ---
# A static SDL2_ttf asks for SDL2::SDL2-static by name (its CMakeLists.txt);
# here that name is the shared libSDL2.so above, which libmain.so links.
add_library(SDL2::SDL2-static ALIAS SDL2)
set(SDL2TTF_VENDORED ON CACHE BOOL "" FORCE)
set(SDL2TTF_HARFBUZZ OFF CACHE BOOL "" FORCE)
set(SDL2TTF_SAMPLES OFF CACHE BOOL "" FORCE)
set(SDL2TTF_INSTALL OFF CACHE BOOL "" FORCE)
set(_gta2_shared "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF)
# The vendored freetype asks for CMake 2.8.12, which CMake 4 no longer accepts: its 3.5 policies instead.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
add_subdirectory("${GTA2_ANDROID_SRC}/SDL2_ttf-2.24.0" sdl2_ttf EXCLUDE_FROM_ALL)
unset(CMAKE_POLICY_VERSION_MINIMUM)
set(BUILD_SHARED_LIBS "${_gta2_shared}")
# The sources include <SDL2/SDL_ttf.h>; SDL2_ttf's own folder has SDL_ttf.h at its top.
set(_gta2_ttf_include "${CMAKE_BINARY_DIR}/gta2-android-include")
configure_file("${GTA2_ANDROID_SRC}/SDL2_ttf-2.24.0/SDL_ttf.h" "${_gta2_ttf_include}/SDL2/SDL_ttf.h" COPYONLY)

# --- win32hle: the GTA2 copies of screen.c and ddraw.c, the Android copies of kernel32.c and gdidc.c ---
set(HLE "${PCRECOMP_HOME}/runtime/win32hle")
file(GLOB HLE_SOURCES CONFIGURE_DEPENDS "${HLE}/*.c")
list(FILTER HLE_SOURCES EXCLUDE REGEX "_selftest\\.c$|/[.]_[^/]*$")
include(cmake/Gta2Hle.cmake)

# gta2_stage_hle (cmake/Gta2Hle.cmake) for the Android patches: the audited
# pcrecomp file, by SHA-256, patched with no fuzz into the build folder.
set(_gta2_android_stage "${CMAKE_BINARY_DIR}/gta2-android-hle")
file(MAKE_DIRECTORY "${_gta2_android_stage}")
function(gta2_android_stage_hle name sha patch out)
    set(src "${HLE}/${name}")
    set(diff "${CMAKE_SOURCE_DIR}/src/android/hle-patches/${patch}")
    file(SHA256 "${src}" found)
    if(NOT found STREQUAL "${sha}")
        message(FATAL_ERROR
            "GTA2 on Android needs the audited pcrecomp ${name} "
            "(commit 1f2ec771184a0efee103cdc60a69d6eed1f970c1). "
            "Found SHA256 ${found}. Review the runtime before updating ${patch}.")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src}" "${diff}")
    configure_file("${src}" "${_gta2_android_stage}/${name}" COPYONLY)
    execute_process(COMMAND "${GTA2_PATCH_EXECUTABLE}" -s -F 0 -p1 -i "${diff}"
        WORKING_DIRECTORY "${_gta2_android_stage}" RESULT_VARIABLE result
        OUTPUT_VARIABLE out_text ERROR_VARIABLE err_text)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "GTA2 on Android: ${name} patch failed: ${out_text}${err_text}")
    endif()
    set(${out} "${_gta2_android_stage}/${name}" PARENT_SCOPE)
endfunction()
gta2_android_stage_hle(kernel32.c bb5c48036880568dfa5689b2db4bc06bdf5c0b9b753acec4d8b0b9f835fbfff1
    kernel32-exe-path.patch GTA2_ANDROID_HLE_KERNEL32)
gta2_android_stage_hle(gdidc.c b72716040fea00f4a15e0b637310a0e5d045dd42e9a142679a82f6098bd3e605
    gdidc-fonts.patch GTA2_ANDROID_HLE_GDIDC)
set(GTA2_ANDROID_HLE_SOURCES ${GTA2_HLE_SOURCES})
list(REMOVE_ITEM GTA2_ANDROID_HLE_SOURCES "${HLE}/kernel32.c" "${HLE}/gdidc.c")
list(APPEND GTA2_ANDROID_HLE_SOURCES "${GTA2_ANDROID_HLE_KERNEL32}" "${GTA2_ANDROID_HLE_GDIDC}")

# --- the lift: the same folders, globs and filters as the Mac ---
file(GLOB DMAVIDEO_RECOMP_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/recomp/gen_dmavideo/*.c")
file(GLOB D3DDLL_RECOMP_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/recomp/gen_d3ddll/*.c")
list(FILTER GTA2_RECOMP_SOURCES EXCLUDE REGEX "recomp_part\\.c$|recomp_dispatch\\.c$|/[.]_[^/]*$")
list(FILTER DMAVIDEO_RECOMP_SOURCES EXCLUDE REGEX "recomp_part\\.c$|recomp_dispatch\\.c$|/[.]_[^/]*$")
list(FILTER D3DDLL_RECOMP_SOURCES EXCLUDE REGEX "recomp_part\\.c$|recomp_dispatch\\.c$|/[.]_[^/]*$")

# --- the host: every C file of the Mac gta2 target, in its order ---
set(GTA2_ANDROID_HOST_SOURCES
    src/macos/gta2_main.c
    src/macos/gta2_dispatch.c
    src/macos/gta2_diagnostics.c
    src/macos/gta2_gamma.c
    src/macos/gta2_gamma_hle.c
    src/macos/gta2_cube.c
    src/macos/gta2_smaa_tex.c
    src/macos/gta2_widescreen.c
    src/macos/gta2_replay.c
    src/macos/gta2_controls3d_host.c
    src/macos/gta2_controls3d.c
    src/macos/gta2_fps.c
    src/macos/gta2_view3d_map.c
    src/macos/gta2_view3d_cam.c
    src/macos/gta2_view3d_spr.c
    src/macos/gta2_view3d_live.c
    src/macos/gta2_view3d_arrow.c
    src/macos/gta2_view3d_marks.c
    src/macos/gta2_view3d_radar.c
    src/macos/gta2_view3d_tiles.c
    src/macos/gta2_view3d_water.c
    src/macos/gta2_view3d_carfit.c
    src/macos/gta2_view3d_shadow.c
    src/macos/gta2_view3d_corona.c
    src/macos/gta2_view3d_carlight.c
    src/macos/gta2_sky.c
    src/macos/gta2_cars3d.c
    src/macos/gta2_marks3d.c
    src/macos/gta2_g3tex.c
    src/macos/gta2_peds3d.c
    src/macos/gta2_peds3d_arms.c
    src/macos/gta2_peds3d_car.c
    src/macos/gta2_peds3d_fall.c
    src/macos/gta2_props3d.c
    src/macos/gta2_fx3d.c
    src/macos/gta2_shots3d.c
    src/macos/gta2_saves.c
    src/macos/gta2_hd.c
    src/macos/gta2_lighting.c
    src/macos/gta_keys.c
    src/macos/gta_hooks.c
    src/macos/gta_menu.c
    src/macos/gta_mixer.c
    src/macos/gta_mss.c
    src/macos/gta_net.c
    src/macos/gta_pad.c)

add_library(gta2_android SHARED
    ${GTA2_ANDROID_HOST_SOURCES}
    src/android/gta2_android_nogpu.c
    src/android/android_vm_read.c
    src/android/android_sha256.c
    src/android/gta2_android_main.c
    src/android/gta2_android_log.c
    src/android/gta2_android_bink.c
    src/android/gta2_android_pad.c
    ${GTA2_ANDROID_HLE_SOURCES}
    ${GTA2_RECOMP_SOURCES}
    ${DMAVIDEO_RECOMP_SOURCES}
    ${D3DDLL_RECOMP_SOURCES})
set_target_properties(gta2_android PROPERTIES
    OUTPUT_NAME main
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
# libSDL2.so beside libmain.so, where tools/android/build.sh and the APK packer take both.
set_target_properties(SDL2 PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_include_directories(gta2_android PRIVATE src/android src/macos src/remaster ${HLE} "${_gta2_ttf_include}")
target_compile_definitions(gta2_android PRIVATE RECOMP_RETADDR=0u RECOMP_LOCAL_REGS RECOMP_TRACE)
if(GTA2_ANDROID_MEM_BASE)
    target_compile_definitions(gta2_android PRIVATE RECOMP_MEM_BASE=${GTA2_ANDROID_MEM_BASE})
endif()
# As the Mac target: every file with these two, the lift at -O2 and quiet (here all three folders, with no debug
# information), gamma and the 3D map at -O2.
target_compile_options(gta2_android PRIVATE -fno-strict-aliasing -fwrapv)
set_source_files_properties(${GTA2_RECOMP_SOURCES} ${DMAVIDEO_RECOMP_SOURCES} ${D3DDLL_RECOMP_SOURCES} PROPERTIES
    COMPILE_OPTIONS "-O2;-w;-fno-strict-aliasing;-fwrapv;-g0")
set_source_files_properties(src/macos/gta2_gamma.c src/macos/gta2_view3d_map.c PROPERTIES COMPILE_OPTIONS "-O2")
# gta2_main.c unchanged: its main() is gta2_host_main, which the app's SDL entry calls (Task 2).
set_source_files_properties(src/macos/gta2_main.c PROPERTIES
    COMPILE_DEFINITIONS "main=gta2_host_main;SDL_MAIN_HANDLED")
target_link_libraries(gta2_android PRIVATE SDL2::SDL2 SDL2_ttf log android m dl)
target_link_options(gta2_android PRIVATE "-Wl,--no-undefined" "-Wl,-z,max-page-size=16384")
