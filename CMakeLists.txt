cmake_minimum_required(VERSION 3.20)

# ============================================================================
# SSX On Tour - Static Recompilation
#
# Copy this template to your game project root and customize:
#   1. Change the project name below
#   2. Set XBOXRECOMP_DIR to where you cloned xboxrecomp
#   3. Adjust source file lists as you add game-specific code
#   4. Add any game-specific compile definitions or link libraries
# ============================================================================

project(ssxot_recomp C)

# Static C runtime: the release runs without the Visual C++ Redistributable
# (a missing VCRUNTIME140.dll would stop launcher.exe before it opens).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Common definitions
add_compile_definitions(
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

# WebAssembly (emcmake cmake ..., see docs/WEB.md): every guest and host
# thread is a pthread, so the whole tree is built with shared memory.
if(EMSCRIPTEN)
    add_compile_options(-pthread)
    add_link_options(-pthread)
endif()

# ── xboxrecomp toolkit ──────────────────────────────────────────
#
# Option A: xboxrecomp as a subdirectory (simplest)
#   Place xboxrecomp/ next to your game project and use a relative path.
#
# Option B: find_package (if you install xboxrecomp system-wide)
#   find_package(xboxrecomp REQUIRED)
#
# Adjust this path to point to your xboxrecomp clone:
set(XBOXRECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../xboxrecomp-ssxot" CACHE PATH
    "Path to the xboxrecomp toolkit root directory")

# Add xboxrecomp as a subdirectory -- this builds all 6 runtime libraries
# and provides the 'xboxrecomp' umbrella target to link against.
add_subdirectory(${XBOXRECOMP_DIR} ${CMAKE_BINARY_DIR}/xboxrecomp)

# ── Recompiled game executable ──────────────────────────────────

# Collect generated recompiled code.
# The recomp pipeline outputs files into src/recomp/gen/.
# With --split 1000, you get gen_0000.c, gen_0001.c, etc.
# CONFIGURE_DEPENDS so re-running the recompiler picks up added/removed files
# without a manual re-configure. A plain GLOB is evaluated once at configure
# time, so a newly generated file (an extra chunk, recomp_stubs_unresolved.c)
# is silently left out of the build and shows up as unresolved externals.
file(GLOB RECOMP_GEN_SOURCES CONFIGURE_DEPENDS "src/recomp/gen/*.c")

# Core game sources
set(GAME_SOURCES
    src/main.c
    src/log.c
    src/journal.c
    src/mark.c
    src/perf.c
    src/recomp_manual.c
    src/ssxot_overrides.c
    src/game_hooks.c
    src/gfx_menu.c
    src/gfx_rows.c
    src/settings.c
    src/thread_dump.c
    src/mmio_posix.c
    src/web_platform.c
    # Add game-specific sources here, e.g.:
    # src/asset_loader.c
    # src/custom_renderer.c
)

# The recomp pipeline also generates a dispatch header and function declarations.
# These are included by the generated .c files:
#   src/recomp/gen/recomp_funcs.h    - extern declarations for all recompiled functions
#   src/recomp/recomp_dispatch.h     - binary search dispatch table
#   src/recomp/recomp_types.h        - register model, ICALL macros, MEM helpers

if(WIN32)
    add_executable(${PROJECT_NAME} WIN32 ${GAME_SOURCES} ${RECOMP_GEN_SOURCES})
else()
    add_executable(${PROJECT_NAME} ${GAME_SOURCES} ${RECOMP_GEN_SOURCES})
endif()

# The hand-written code writes addresses as VA(0x...) and names the build
# (src/build_id.h). Only the hand-written sources get it.
set(BUILD_ID_H ${CMAKE_CURRENT_SOURCE_DIR}/src/build_id.h)
set(BUILD_ID_SOURCES ${GAME_SOURCES} src/launcher/launcher.c src/launcher/launcher_sdl.c)
if(MSVC)
    set_source_files_properties(${BUILD_ID_SOURCES} PROPERTIES COMPILE_OPTIONS "/FI${BUILD_ID_H}")
else()
    set_source_files_properties(${BUILD_ID_SOURCES} PROPERTIES COMPILE_OPTIONS "-include;${BUILD_ID_H}")
endif()

# The build's version for the session log (src/journal.c)
add_custom_target(ssx3_build_info
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${CMAKE_BINARY_DIR}/build_info.h
            -P ${CMAKE_SOURCE_DIR}/cmake/build_info.cmake
    BYPRODUCTS ${CMAKE_BINARY_DIR}/build_info.h
    VERBATIM)
add_dependencies(${PROJECT_NAME} ssx3_build_info)
target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_BINARY_DIR})

# Link against the xboxrecomp umbrella target (all 6 runtime libraries)
target_link_libraries(${PROJECT_NAME} PRIVATE xboxrecomp)

# Include paths for generated recomp headers
target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/recomp
    ${XBOXRECOMP_DIR}/include
)

# Windows SDK libraries needed at link time
if(WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE
        d3d11
        dxgi
        dxguid
        xinput
        winmm
        # Lets the fault handler resolve the host RIP back to the generated
        # function's symbol, i.e. to the guest function that faulted.
        dbghelp
    )
elseif(EMSCRIPTEN)
    # main() runs on a worker (PROXY_TO_PTHREAD): guest code blocks freely and
    # the browser thread stays free for input, audio and presenting. Guest
    # call chains are native call chains, so threads get deep stacks.
    # One fixed 2 GB memory: growing a shared memory is slow, and every
    # thread's view would have to follow. Guest memory is ~155 MB of it.
    set_target_properties(${PROJECT_NAME} PROPERTIES SUFFIX ".js")
    target_link_options(${PROJECT_NAME} PRIVATE
        --profiling-funcs
        -sPROXY_TO_PTHREAD=1
        -sINITIAL_MEMORY=2GB
        -sALLOW_MEMORY_GROWTH=0
        -sSTACK_SIZE=8MB
        -sDEFAULT_PTHREAD_STACK_SIZE=4MB
        -sPTHREAD_POOL_SIZE=40
        -sWASMFS=1
        -sENVIRONMENT=web,worker
        -sMODULARIZE=1
        -sEXPORT_NAME=SSX3
        -sEXIT_RUNTIME=0
        -sINVOKE_RUN=0
        -sEXPORTED_FUNCTIONS=_main,_web_key,_web_pad,_web_frame,_web_audio_ring,_malloc,_free
        -sEXPORTED_RUNTIME_METHODS=HEAPU8,ENV,callMain
    )
    # The page next to the module: build-web/ is what tools/serve_web.py serves.
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/web/index.html
            ${CMAKE_CURRENT_SOURCE_DIR}/web/main.js
            ${CMAKE_CURRENT_SOURCE_DIR}/web/audio-worklet.js
            ${CMAKE_CURRENT_SOURCE_DIR}/web/gpu.js
            ${CMAKE_CURRENT_SOURCE_DIR}/web/xbox.wgsl
            $<TARGET_FILE_DIR:${PROJECT_NAME}>)
else()
    target_link_libraries(${PROJECT_NAME} PRIVATE m pthread dl)
    # Symbol names (sub_XXXXXXXX) in the crash handler's backtrace.
    target_link_options(${PROJECT_NAME} PRIVATE -rdynamic)
endif()

# Vulkan renderer for the NV2A executor (RECOMP_GPU=vk), see docs/VULKAN.html.
# Both hosts; on Windows it needs the Vulkan SDK (tools\build.bat finds it).
if(EMSCRIPTEN)
    set(SSX3_VULKAN_DEFAULT OFF)
else()
    set(SSX3_VULKAN_DEFAULT ON)
endif()
option(SSX3_VULKAN "Build the Vulkan renderer" ${SSX3_VULKAN_DEFAULT})
if(EMSCRIPTEN)
    # The same renderer interface (src/vk/vkr.h, driven by vkr_backend.c) on
    # WebGPU: src/web/wgr.c records frames, web/gpu.js replays them on the
    # page thread. RECOMP_GPU=sw keeps the software rasteriser.
    target_sources(${PROJECT_NAME} PRIVATE src/vk/vkr_backend.c src/vk/vkr_hud.c src/web/wgr.c)
    target_include_directories(${PROJECT_NAME} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/vk ${XBOXRECOMP_DIR}/src/kernel)
    target_compile_definitions(${PROJECT_NAME} PRIVATE SSX3_VULKAN=1)
elseif(SSX3_VULKAN)
    add_subdirectory(src/vk ${CMAKE_BINARY_DIR}/vk)
    target_sources(${PROJECT_NAME} PRIVATE src/vk/vkr_backend.c src/vk/vkr_hud.c src/vk/vkr_hdtex.c)
    target_include_directories(${PROJECT_NAME} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/vk ${XBOXRECOMP_DIR}/src/kernel)
    target_link_libraries(${PROJECT_NAME} PRIVATE vkr)
    target_compile_definitions(${PROJECT_NAME} PRIVATE SSX3_VULKAN=1)
endif()

# MSVC-specific: large address aware, increase section limit for big generated files
if(MSVC)
    target_link_options(${PROJECT_NAME} PRIVATE
        /LARGEADDRESSAWARE
        # build/ssx3_recomp.map: every generated function is a symbol in it, so
        # xboxrecomp/tools/symbolize.py turns a crash RIP into sub_XXXXXXXX.
        /MAP
    )
    # The generated code files can be very large. Increase object file section limit.
    target_compile_options(${PROJECT_NAME} PRIVATE /bigobj)
    # A few generated functions are thousands of lines of gotos (CRT/XAPI and
    # game code); MSVC's full /O2 on them is superlinear -- recomp_0064.c
    # alone took ~1000 s and was the whole build. This internal switch limits
    # optimization inside such huge functions only: that file now compiles in
    # ~70 s, everything else is optimized as before.
    target_compile_options(${PROJECT_NAME} PRIVATE /d2ReducedOptimizeHugeFunctions)
endif()

# ── launcher.exe ─────────────────────────────────────────────────
# Settings GUI that starts the game (src/launcher/launcher.c): game folder
# picker with a check of default.xbe, display options, controllers.
if(WIN32)
    add_executable(ssx3_launcher WIN32 src/launcher/launcher.c)
    set_target_properties(ssx3_launcher PROPERTIES OUTPUT_NAME launcher)
    target_link_libraries(ssx3_launcher PRIVATE comctl32 ole32 shell32 xinput)
else()
    # The same launcher on SDL2 (src/launcher/launcher_sdl.c): text through
    # SDL2_ttf in the desktop's font (fontconfig). Optional: without them
    # the game builds as before.
    find_package(SDL2 QUIET)
    find_package(SDL2_ttf QUIET)
    find_package(Fontconfig QUIET)
    if(TARGET SDL2::SDL2 AND TARGET SDL2_ttf::SDL2_ttf AND TARGET Fontconfig::Fontconfig)
        add_executable(ssx3_launcher src/launcher/launcher_sdl.c src/launcher/mods_list.c src/launcher/setup_proto.c
                       src/launcher/monitor_aspect.c src/settings.c)
        set_target_properties(ssx3_launcher PROPERTIES OUTPUT_NAME launcher)
        target_link_libraries(ssx3_launcher PRIVATE SDL2::SDL2 SDL2_ttf::SDL2_ttf
                              Fontconfig::Fontconfig)
    else()
        message(STATUS "launcher: SDL2_ttf or fontconfig not found, not built")
    endif()
    # ctest --test-dir build-linux: the launcher's mod list (tests/mods_list_test.c).
    enable_testing()
    add_executable(mods_list_test tests/mods_list_test.c src/launcher/mods_list.c)
    add_test(NAME mods_list_test COMMAND mods_list_test)
    # The launcher's setup page reads the setup driver's lines (tests/setup_proto_test.c).
    add_executable(setup_proto_test tests/setup_proto_test.c src/launcher/setup_proto.c)
    add_test(NAME setup_proto_test COMMAND setup_proto_test)
    # The launcher's "Auto" aspect ratio from the monitor's size (tests/monitor_aspect_test.c).
    add_executable(monitor_aspect_test tests/monitor_aspect_test.c src/launcher/monitor_aspect.c)
    add_test(NAME monitor_aspect_test COMMAND monitor_aspect_test)
    # The settings shared by the launcher and the game, and launcher.ini (tests/settings_test.c).
    add_executable(settings_test tests/settings_test.c src/settings.c)
    add_test(NAME settings_test COMMAND settings_test)
    # The rows of the in-game graphics pages (tests/gfx_menu_test.c).
    add_executable(gfx_menu_test tests/gfx_menu_test.c src/gfx_rows.c src/settings.c src/log.c)
    target_compile_definitions(gfx_menu_test PRIVATE SSX3_VULKAN=1)
    add_test(NAME gfx_menu_test COMMAND gfx_menu_test)
    # The texture dump skips surfaces redrawn every frame (tests/hdtex_dump_test.c).
    add_executable(hdtex_dump_test tests/hdtex_dump_test.c src/vk/vkr_hdtex.c)
    add_test(NAME hdtex_dump_test COMMAND hdtex_dump_test)
    # "In game" and widescreen follow the race camera (tests/ingame_hooks_test.c).
    add_executable(ingame_hooks_test tests/ingame_hooks_test.c src/game_hooks.c)
    add_test(NAME ingame_hooks_test COMMAND ingame_hooks_test)
    # The disk thread sees a stream's end marker although the loader waits (tests/stream_end_test.c).
    add_executable(stream_end_test tests/stream_end_test.c src/ssxot_overrides.c)
    target_include_directories(stream_end_test PRIVATE src ${XBOXRECOMP_DIR}/src)
    target_link_libraries(stream_end_test PRIVATE m)
    add_test(NAME stream_end_test COMMAND stream_end_test)
    # Which HUD pieces move to the screen edges in widescreen (tests/hud_layout_test.c).
    add_executable(hud_layout_test tests/hud_layout_test.c src/vk/vkr_hud.c)
    add_test(NAME hud_layout_test COMMAND hud_layout_test)
    # Offscreen GPU targets make room for new ones (tests/vkr_offscreen_test.c; needs a GPU).
    if(SSX3_VULKAN)
        add_executable(vkr_offscreen_test tests/vkr_offscreen_test.c src/log.c)
        target_link_libraries(vkr_offscreen_test PRIVATE vkr)
        add_test(NAME vkr_offscreen_test COMMAND vkr_offscreen_test)
        set_tests_properties(vkr_offscreen_test PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    # The shop-preview mod maker (tools/shop_preview_mod.py; the shop screens are checked when game/ has them).
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME shop_preview_mod_test
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/shop_preview_mod_test.py)
        # Reading and editing menu movies (tools/apt.py).
        add_test(NAME apt_test COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/apt_test.py)
        # Reading Xbox disc images without extra tools (tools/xiso_extract.py).
        add_test(NAME xiso_extract_test COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/xiso_extract_test.py)
        # The setup driver (tools/release/setup_in_container.sh), with a stub podman.
        add_test(NAME setup_driver_test COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/setup_driver_test.py)
        # The in-game graphics pages, made from the game's Options screen.
        add_test(NAME graphics_menu_mod_test
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/graphics_menu_mod_test.py)
    endif()
    # The release tree check: no game code or data in the AppImage (tools/release/check_release_tree.sh).
    add_test(NAME release_tree_test COMMAND bash ${CMAKE_SOURCE_DIR}/tests/release_tree_test.sh)
    # Which install the setup AppImage opens (tools/release/AppRun).
    add_test(NAME apprun_test COMMAND bash ${CMAKE_SOURCE_DIR}/tests/apprun_test.sh)
    # The desktop setup script's Vulkan headers check (scripts/linux-setup.sh).
    add_test(NAME linux_setup_test COMMAND bash ${CMAKE_SOURCE_DIR}/tests/linux_setup_test.sh)
endif()

# ── Game-specific additions ─────────────────────────────────────
#
# Add any game-specific libraries, loaders, or custom renderers below.
# Examples:
#
# # Custom texture loader for your game's format
# target_sources(${PROJECT_NAME} PRIVATE src/texture_loader.c)
#
# # If your game uses RenderWare, you may need a RW bridge layer
# target_sources(${PROJECT_NAME} PRIVATE src/rw_bridge.c)
#
# # Additional compile definitions for debugging
# target_compile_definitions(${PROJECT_NAME} PRIVATE
#     ENABLE_ICALL_TRACE=1
#     VERBOSE_KERNEL_LOG=1
# )
