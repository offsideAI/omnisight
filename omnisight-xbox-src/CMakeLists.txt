cmake_minimum_required(VERSION 3.21)
project(omnisight_xbox VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 99)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Targets:
#   omnisight_core   portable application logic                 (every platform)
#   omnisight_soft   CPU reference renderer                     (hosts with tests)
#   omnisight_d3d12  Direct3D 12 renderer                       (Windows, Xbox)
#   omnisight        the title                                  (Windows, Xbox)
#   omnisight_tests / omnisight_e2e / omnisight_shot            (desktop hosts)
option(OMNISIGHT_BUILD_TESTS "Build the unit tests, end-to-end tests and the headless screenshot tool" ON)
option(OMNISIGHT_XBOX "Build for Xbox Series X|S with the Microsoft GDK (requires the GDK with Xbox extensions)" OFF)

if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8 /MP)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
else()
  add_compile_options(-Wall -Wextra -Wpedantic -Wshadow)
endif()

# ---- Third party ---------------------------------------------------------------------
add_library(omnisight_sgp4 STATIC third_party/sgp4/SGP4.c third_party/sgp4/omni_sgp4_shim.c)
target_include_directories(omnisight_sgp4 PUBLIC third_party/sgp4)
if(MSVC)
  target_compile_options(omnisight_sgp4 PRIVATE /W0)
else()
  target_compile_options(omnisight_sgp4 PRIVATE -w)
endif()

add_library(omnisight_stb INTERFACE)
target_include_directories(omnisight_stb SYSTEM INTERFACE third_party/stb)

# ---- Core ----------------------------------------------------------------------------
add_library(omnisight_core STATIC
  src/core/app.cpp
  src/core/app_ui.cpp
  src/core/atlas.cpp
  src/core/camera.cpp
  src/core/draw2d.cpp
  src/core/fileio.cpp
  src/core/geo.cpp
  src/core/globe.cpp
  src/core/input.cpp
  src/core/json.cpp
  src/core/layers.cpp
  src/core/menu.cpp
  src/core/orbit.cpp
  src/core/services.cpp
  src/core/settings.cpp
  src/core/strings.cpp
  src/core/timeutil.cpp
)
target_include_directories(omnisight_core PUBLIC src)
target_link_libraries(omnisight_core PUBLIC omnisight_sgp4 PRIVATE omnisight_stb)
find_package(Threads REQUIRED)
target_link_libraries(omnisight_core PUBLIC Threads::Threads)

# ---- Windows / Xbox title ------------------------------------------------------------
if(WIN32)
  add_subdirectory(src/render/d3d12)
  add_subdirectory(src/platform/win)
endif()

# ---- Desktop test hosts --------------------------------------------------------------
if(OMNISIGHT_BUILD_TESTS AND NOT OMNISIGHT_XBOX)
  add_library(omnisight_soft STATIC src/render/soft/soft_renderer.cpp)
  target_include_directories(omnisight_soft PUBLIC src)
  target_link_libraries(omnisight_soft PUBLIC omnisight_core PRIVATE omnisight_stb)

  add_library(omnisight_headless STATIC src/platform/headless/headless.cpp)
  target_link_libraries(omnisight_headless PUBLIC omnisight_core omnisight_soft PRIVATE omnisight_stb)

  enable_testing()
  add_subdirectory(tests)
endif()
