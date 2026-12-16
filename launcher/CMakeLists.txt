# The Wu Shi Recomp launcher (docs/QOL.md, section 7), its own project: scripts\build.cmd builds it into
# ps2x-toolkit\out\build-launcher. It uses the libraries the game uses (raylib, Dear ImGui, rlImGui); the build passes the
# game build's copies (FETCHCONTENT_SOURCE_DIR_*) so nothing is downloaded twice.
cmake_minimum_required(VERSION 3.20)
project(WuShiLauncher CXX C RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()
# The launcher is a single file a player downloads: the C/C++ runtime is linked in (/MT), so it needs no Visual C++
# redistributable; raylib and ImGui, built here, get the same runtime.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(raylib GIT_REPOSITORY https://github.com/raysan5/raylib.git GIT_TAG 5.5 GIT_SHALLOW TRUE)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.92.7-docking GIT_SHALLOW TRUE)
FetchContent_Declare(rlimgui GIT_REPOSITORY https://github.com/raylib-extras/rlImGui.git GIT_TAG Raylib_5_5 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(raylib)
FetchContent_GetProperties(imgui)
if(NOT imgui_POPULATED)
    FetchContent_Populate(imgui)
endif()
FetchContent_GetProperties(rlimgui)
if(NOT rlimgui_POPULATED)
    FetchContent_Populate(rlimgui)
endif()

add_library(launcher_imgui STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp" "${imgui_SOURCE_DIR}/imgui_draw.cpp" "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp" "${rlimgui_SOURCE_DIR}/rlImGui.cpp")
target_include_directories(launcher_imgui PUBLIC "${imgui_SOURCE_DIR}" "${rlimgui_SOURCE_DIR}")
target_link_libraries(launcher_imgui PUBLIC raylib)

# bc7enc (third_party/bc7enc, MIT or public domain): the HD pack's cache is compressed to BC7 (src/hd_cache.cpp)
add_library(launcher_bc7enc STATIC third_party/bc7enc/bc7enc.cpp third_party/bc7enc/bc7decomp.cpp)
target_include_directories(launcher_bc7enc PUBLIC third_party/bc7enc)

# the model, without a window: shared by the launcher and its tests. The HD cache's format and the pack's names are the
# game runtime's (ps2x-toolkit's gs_texture_cache.h, gs_texture_pack_index.h: standard C++ only); PNGs are read with
# raylib's copy of stb_image.
add_library(launcher_core STATIC src/iso9660.cpp src/launcher_core.cpp src/saves.cpp src/steam_shortcuts.cpp src/updates.cpp
            src/hd_cache.cpp src/support_report.cpp)
target_include_directories(launcher_core PUBLIC src "${CMAKE_CURRENT_SOURCE_DIR}/../src"
                           "${CMAKE_CURRENT_SOURCE_DIR}/../ps2x-toolkit/ps2xRuntime/include" # runtime/ps2_settings_ini.h
                           "${CMAKE_CURRENT_SOURCE_DIR}/../ps2x-toolkit/ps2xRuntime/include/runtime/gs"
                           "${CMAKE_CURRENT_SOURCE_DIR}/../ps2x-toolkit/ps2xRuntime/include/runtime"
                           "${raylib_SOURCE_DIR}/src/external")
target_link_libraries(launcher_core PUBLIC launcher_bc7enc)

add_executable(WuShiLauncher WIN32 src/main.cpp src/win_dialogs.cpp src/steam_windows.cpp src/launcher.rc)
target_link_libraries(WuShiLauncher PRIVATE launcher_core launcher_imgui comdlg32 shell32 advapi32)
target_link_libraries(launcher_core PUBLIC winhttp cabinet)
if(MSVC)
    # a WIN32 program with main(): the C runtime's entry point
    target_link_options(WuShiLauncher PRIVATE /ENTRY:mainCRTStartup)
    target_compile_options(launcher_core PRIVATE /W4 /utf-8)
    target_compile_options(WuShiLauncher PRIVATE /W4 /utf-8)
endif()
set_source_files_properties(src/launcher.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../assets/icon.ico")

add_executable(launcher_tests tests/launcher_tests.cpp)
# the HD cache made from a pack folder, from a console (the launcher makes it when it installs the HD pack)
add_executable(hd_cache_tool tools/hd_cache_tool.cpp)
target_link_libraries(hd_cache_tool PRIVATE launcher_core)
target_link_libraries(launcher_tests PRIVATE launcher_core)
if(MSVC)
    target_compile_options(launcher_tests PRIVATE /utf-8)
endif()

# the logo and the lettering are built into the launcher (src/launcher.rc): it is one file
set_property(SOURCE src/launcher.rc APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../assets/logo-1024.png"
             "${CMAKE_CURRENT_SOURCE_DIR}/../assets/fonts/Cinzel.ttf")
