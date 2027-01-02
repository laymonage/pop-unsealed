cmake_minimum_required(VERSION 3.20)
project(unsealed CXX)

# 32-bit PC loader for the Epilogue port. Built as dinput8.dll (proxy) so it can be dropped
# into the game folder of either the Steam or the GOG build without touching game files.
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "src must be built for x86 (use tools/build_pc.bat)")
endif()

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_library(dinput8 SHARED
  core/main.cpp core/log.cpp core/patch.cpp core/engine.cpp core/diag.cpp core/config.cpp core/shadercache.cpp core/testinput.cpp core/routelog.cpp core/routeplay.cpp core/routehands.cpp
  dlc/classes.cpp dlc/classes_ser.cpp dlc/forgeread.cpp dlc/dlcworld.cpp dlc/streams.cpp dlc/graphs.cpp dlc/shaders.cpp
  world/effects.cpp world/traps.cpp world/energize.cpp
  fight/duel.cpp fight/struggle.cpp fight/clash.cpp fight/shapeshift.cpp fight/duelevents.cpp fight/walls.cpp fight/settings.cpp fight/actions.cpp
  ui/loc.cpp ui/font.cpp ui/credits.cpp ui/hints.cpp ui/bonus.cpp
  graphics/display.cpp graphics/framelimit.cpp graphics/texfilter.cpp graphics/posteffects.cpp graphics/fov.cpp graphics/drawdistance.cpp graphics/shadows.cpp graphics/pageshape.cpp
  input/buttons.cpp input/controllerview.cpp input/hotplug.cpp input/lastdevice.cpp
  extras/enginecfg.cpp extras/menuclock.cpp extras/savenotice.cpp extras/cutscene.cpp extras/gog.cpp extras/steam.cpp extras/steamlinux.cpp extras/menuspeed.cpp extras/gametitle.cpp extras/framesteps.cpp extras/pendulum.cpp extras/cloth.cpp extras/physics.cpp
  trainer/trainer.cpp trainer/onehitkill.cpp trainer/fightcheats.cpp trainer/noclip.cpp trainer/freecam.cpp trainer/controls.cpp
  core/dinput8.def)
target_include_directories(dinput8 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})  # includes name the folder: "core/log.h"
set(UNSEALED_VERSION "dev" CACHE STRING "Version in unsealed.log")  # build_pc.bat passes the environment variable
set_source_files_properties(core/log.cpp PROPERTIES COMPILE_DEFINITIONS "UNSEALED_VERSION=\"${UNSEALED_VERSION}\"")
target_compile_features(dinput8 PRIVATE cxx_std_20)
target_compile_options(dinput8 PRIVATE /W3 /GS- /utf-8 /Zi)
target_link_options(dinput8 PRIVATE /DEBUG /OPT:REF /SAFESEH:NO /PDBALTPATH:%_PDB%)
target_compile_definitions(dinput8 PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_link_libraries(dinput8 PRIVATE gdiplus)

# Skips the Ubisoft launcher; goes into the game's Launcher folder.
add_library(launcher_d3d9 SHARED launcher/d3d9.cpp launcher/d3d9.def)
set_target_properties(launcher_d3d9 PROPERTIES OUTPUT_NAME d3d9 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/launcher)
target_compile_features(launcher_d3d9 PRIVATE cxx_std_20)
target_compile_options(launcher_d3d9 PRIVATE /W3 /GS- /utf-8)
target_compile_definitions(launcher_d3d9 PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_link_options(launcher_d3d9 PRIVATE /PDBALTPATH:%_PDB%)  # no local path in the file
target_link_libraries(launcher_d3d9 PRIVATE user32)

# Window of the release's installer; the work is done by tools/setup.py.
add_executable(setup WIN32 setup/setup.cpp setup/setup.manifest)
set_target_properties(setup PROPERTIES OUTPUT_NAME Setup RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/setup)
target_compile_features(setup PRIVATE cxx_std_20)
target_compile_options(setup PRIVATE /W3 /utf-8)
target_compile_definitions(setup PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
target_link_options(setup PRIVATE /PDBALTPATH:%_PDB% /MANIFESTUAC:NO)
target_link_libraries(setup PRIVATE user32 gdi32 comctl32 ole32 shell32)
