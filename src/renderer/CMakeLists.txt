add_library(
  liquid_glass_renderer
  STATIC
  backdrop.cpp
  compositor.cpp
  conformance.cpp
  conformance_executor.cpp
  dual_kawase.cpp
  harness.cpp
  surface_field.cpp
  timing.cpp
)

add_library(LiquidGlass::Renderer ALIAS liquid_glass_renderer)

target_include_directories(
  liquid_glass_renderer
  PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
)

target_link_libraries(liquid_glass_renderer PUBLIC LiquidGlass::Core)
target_compile_features(liquid_glass_renderer PUBLIC cxx_std_23)
set_target_properties(liquid_glass_renderer PROPERTIES CXX_EXTENSIONS OFF)

if(WIN32)
  add_subdirectory(platform/windows)
endif()
