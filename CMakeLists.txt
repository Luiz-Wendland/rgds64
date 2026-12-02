cmake_minimum_required(VERSION 3.16)
project(rgds64 VERSION 0.1.0 LANGUAGES C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_library(rgds64 STATIC renderer/gles.c renderer/combiner.c)
target_include_directories(rgds64 PUBLIC include)
# A release-derived target environment uses the actual shipped DSOs and
# matching upstream headers; never resolve host graphics libs in that mode.
set(RG64_GRAPHICS_INCLUDE "" CACHE PATH "Explicit EGL/GLES include directory")
set(RG64_EGL_LIBRARY "" CACHE FILEPATH "Explicit EGL shared library")
set(RG64_GLES_LIBRARY "" CACHE FILEPATH "Explicit GLES shared library")
if(RG64_GRAPHICS_INCLUDE OR RG64_EGL_LIBRARY OR RG64_GLES_LIBRARY)
    if(NOT EXISTS "${RG64_GRAPHICS_INCLUDE}/EGL/egl.h" OR
       NOT EXISTS "${RG64_GRAPHICS_INCLUDE}/GLES3/gl3.h" OR
       NOT EXISTS "${RG64_EGL_LIBRARY}" OR NOT EXISTS "${RG64_GLES_LIBRARY}")
        message(FATAL_ERROR "Incomplete explicit EGL/GLES environment")
    endif()
    target_include_directories(rgds64 PRIVATE "${RG64_GRAPHICS_INCLUDE}")
    target_link_libraries(rgds64 PUBLIC "${RG64_EGL_LIBRARY}" "${RG64_GLES_LIBRARY}")
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(EGL REQUIRED IMPORTED_TARGET egl)
    pkg_check_modules(GLES REQUIRED IMPORTED_TARGET glesv2)
    target_link_libraries(rgds64 PUBLIC PkgConfig::EGL PkgConfig::GLES)
endif()
target_compile_options(rgds64 PRIVATE -Wall -Wextra -Wpedantic)
enable_testing()
add_executable(rgds64-smoke tests/smoke.c)
target_link_libraries(rgds64-smoke PRIVATE rgds64)
add_test(NAME gpu-smoke COMMAND rgds64-smoke)
set_tests_properties(gpu-smoke PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1")

add_executable(rgds64-combiner tests/combiner.c)
target_include_directories(rgds64-combiner PRIVATE renderer)
target_link_libraries(rgds64-combiner PRIVATE rgds64)
add_test(NAME n64-combiner COMMAND rgds64-combiner)
set_tests_properties(n64-combiner PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1")

add_executable(rgds64-tiles tests/tiles.c)
target_link_libraries(rgds64-tiles PRIVATE rgds64)
add_test(NAME n64-tiles COMMAND rgds64-tiles)
set_tests_properties(n64-tiles PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1")

add_executable(rgds64-targets tests/targets.c)
target_link_libraries(rgds64-targets PRIVATE rgds64)
if(RG64_GRAPHICS_INCLUDE)
    target_include_directories(rgds64-targets PRIVATE "${RG64_GRAPHICS_INCLUDE}")
endif()
add_test(NAME resident-targets COMMAND rgds64-targets)
set_tests_properties(resident-targets PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1")

# Shared handheld vertex boundary; no game checkout or private assets needed.
add_library(rgds64-miyoo64 STATIC adapters/miyoo64/vertices.c)
target_link_libraries(rgds64-miyoo64 PUBLIC rgds64)
target_compile_options(rgds64-miyoo64 PRIVATE -Wall -Wextra -Wpedantic -ffp-contract=off)
add_executable(rgds64-miyoo64-test tests/miyoo64.c)
target_link_libraries(rgds64-miyoo64-test PRIVATE rgds64-miyoo64 m)
add_test(NAME miyoo64-vertices COMMAND rgds64-miyoo64-test)
set_tests_properties(miyoo64-vertices PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1")

# Optional real Miyoo interpreter: use a local donor checkout. CI uses the
# public upstream, never the user's private runtime or game files.
set(RG64_OOT_SOURCE "" CACHE PATH "Path to a compatible OOT Miyoo checkout")
option(RG64_BUILD_SDL2 "Build the optional SDL2 presentation harness" OFF)
option(RG64_TEST_SDL2_WINDOW "Exercise SDL2 EGL window via Xvfb (native CI only)" OFF)
set(RG64_SDL_INCLUDE "" CACHE PATH "Explicit SDL2 header directory")
set(RG64_SDL_LIBRARY "" CACHE FILEPATH "Explicit target SDL2 shared library")
if(RG64_OOT_SOURCE)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(oot_gfx "${RG64_OOT_SOURCE}/port/gfx")
    set(oot_gen "${CMAKE_CURRENT_BINARY_DIR}/oot-generated")
    set(oot_patched gfx_rsp.c gfx_rdp.c gfx_tri.c gfx_hires.c)
    set(oot_outputs)
    set(oot_inputs)
    foreach(name IN LISTS oot_patched)
        list(APPEND oot_outputs "${oot_gen}/${name}")
        list(APPEND oot_inputs "${oot_gfx}/${name}")
    endforeach()
    add_custom_command(OUTPUT ${oot_outputs}
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/adapters/oot/prepare.py"
                "${oot_gfx}" "${oot_gen}"
        DEPENDS ${oot_inputs} adapters/oot/prepare.py VERBATIM)
    # Reusable interpreter/adapter library. The diagnostic CLI is only one
    # consumer; a native runtime can link the same boundary without main().
    add_library(rgds64-oot-adapter STATIC adapters/oot/oot_gpu.c adapters/oot/capture.c
        ${oot_outputs} "${oot_gfx}/gfx_dump.c" "${oot_gfx}/gfx_capture.c" "${oot_gfx}/gfx_ge.c")
    target_include_directories(rgds64-oot-adapter PUBLIC "${oot_gfx}" adapters/oot)
    target_compile_definitions(rgds64-oot-adapter PUBLIC _LANGUAGE_C F3DEX_GBI_2)
    add_executable(rgds64-oot-replay adapters/oot/replay.c adapters/oot/decal_test.c
        adapters/oot/sequence.c adapters/oot/replay_support.c)
    add_executable(rgds64-oot-bridge adapters/oot/bridge_worker.c adapters/oot/replay_support.c)
    target_link_libraries(rgds64-oot-bridge PRIVATE rgds64-oot-adapter)
    add_library(rgds64-oot-bridge-client STATIC adapters/oot/bridge_client.c)
    target_include_directories(rgds64-oot-bridge-client PUBLIC include)
    target_compile_options(rgds64-oot-bridge-client PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(rgds64-oot-bridge-test tests/bridge.c)
    target_link_libraries(rgds64-oot-bridge-test PRIVATE rgds64-oot-bridge-client)
    add_test(NAME oot-live-bridge COMMAND rgds64-oot-bridge-test $<TARGET_FILE:rgds64-oot-bridge>)
    set_tests_properties(oot-live-bridge PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1" TIMEOUT 45)
    set(oot_targets rgds64-oot-adapter rgds64-oot-replay rgds64-oot-bridge)
    if(RG64_BUILD_SDL2)
        add_executable(rgds64-oot-window adapters/oot/window.c adapters/oot/sequence.c
            adapters/oot/replay_support.c)
        target_link_libraries(rgds64-oot-window PRIVATE rgds64-oot-adapter)
        if(RG64_SDL_INCLUDE OR RG64_SDL_LIBRARY)
            if(NOT EXISTS "${RG64_SDL_INCLUDE}/SDL.h" OR NOT EXISTS "${RG64_SDL_LIBRARY}")
                message(FATAL_ERROR "Incomplete explicit SDL2 environment")
            endif()
            target_include_directories(rgds64-oot-window PRIVATE "${RG64_SDL_INCLUDE}")
            target_link_libraries(rgds64-oot-window PRIVATE "${RG64_SDL_LIBRARY}")
        elseif(CMAKE_CROSSCOMPILING)
            message(FATAL_ERROR "Cross SDL2 build requires explicit target library and headers")
        else()
            find_package(PkgConfig REQUIRED)
            pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
            target_link_libraries(rgds64-oot-window PRIVATE PkgConfig::SDL2)
        endif()
        list(APPEND oot_targets rgds64-oot-window)
        if(RG64_TEST_SDL2_WINDOW)
            find_program(XVFB_RUN xvfb-run)
            if(NOT XVFB_RUN OR CMAKE_CROSSCOMPILING)
                message(FATAL_ERROR "SDL2 window test requires native Xvfb")
            endif()
            add_test(NAME oot-sdl-window COMMAND "${XVFB_RUN}" -a "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/window.py"
                $<TARGET_FILE:rgds64-oot-replay> $<TARGET_FILE:rgds64-oot-window>)
            set_tests_properties(oot-sdl-window PROPERTIES
                ENVIRONMENT "SDL_VIDEODRIVER=x11;SDL_VIDEO_X11_FORCE_EGL=1;LIBGL_ALWAYS_SOFTWARE=1"
                TIMEOUT 120)
        endif()
    endif()
    foreach(target IN LISTS oot_targets)
        target_compile_options(${target} PRIVATE -ffp-contract=off -fno-strict-aliasing
            -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|i.86)$")
            target_compile_options(${target} PRIVATE -msse4.1)
        endif()
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
            # The unused software rasterizer includes ARMv7-only assembly.
            target_compile_options(${target} PRIVATE -U__ARM_NEON -U__ARM_NEON__)
        endif()
    endforeach()
    find_package(Threads REQUIRED)
    target_link_libraries(rgds64-oot-adapter PUBLIC rgds64 m rt Threads::Threads)
    target_link_libraries(rgds64-oot-replay PRIVATE rgds64-oot-adapter)
    add_test(NAME ootcap1-replay COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/adapters/oot/test_replay.py" $<TARGET_FILE:rgds64-oot-replay>)
    set_tests_properties(ootcap1-replay PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1")
    add_test(NAME oot-sequence COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/sequence.py" $<TARGET_FILE:rgds64-oot-replay>)
    set_tests_properties(oot-sequence PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1" TIMEOUT 120)
    add_test(NAME oot-diagnostic-suite COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/diagnostic-suite.py" $<TARGET_FILE:rgds64-oot-replay>)
    set_tests_properties(oot-diagnostic-suite PROPERTIES
        ENVIRONMENT "EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1"
        TIMEOUT 120)
endif()
