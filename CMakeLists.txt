cmake_minimum_required(VERSION 3.28)

project(
  LiquidGlassWinUI
  VERSION 0.2.0
  DESCRIPTION "Modular D3D11 liquid-glass renderer for Windows system UI"
  LANGUAGES CXX
)

include(CTest)

# The project uses no C++ modules. With module scanning on, CMake 4.5 and GCC 16 build a synthetic `import std`
# target for the C++23 targets and fail on it ("does not provide a module interface unit"; seen 2026-12-09).
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

option(LIQUID_GLASS_BUILD_TESTS "Build unit tests" ${BUILD_TESTING})
option(LIQUID_GLASS_VALIDATE_SHADERS "Compile Shader Model 5 sources with fxc" OFF)

add_library(liquid_glass_project_options INTERFACE)
target_compile_features(liquid_glass_project_options INTERFACE cxx_std_23)

if(MSVC)
  target_compile_options(
    liquid_glass_project_options
    INTERFACE /W4 /permissive- /Zc:__cplusplus /utf-8
  )
else()
  target_compile_options(
    liquid_glass_project_options
    INTERFACE -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion
  )
endif()

if(LIQUID_GLASS_VALIDATE_SHADERS)
  add_subdirectory(shaders)
endif()

add_subdirectory(src/core)
add_subdirectory(src/renderer)
add_subdirectory(src/harness)
add_subdirectory(mods/liquid-glass-taskbar)

if(LIQUID_GLASS_BUILD_TESTS)
  add_subdirectory(tests)
endif()
