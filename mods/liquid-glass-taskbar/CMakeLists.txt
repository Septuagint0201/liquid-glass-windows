add_library(
  liquid_glass_taskbar_model
  STATIC
  src/adapter.cpp
  src/build_profiles.cpp
  src/settings.cpp
  src/snapshot_queue.cpp
  src/surface_model.cpp
)

add_library(LiquidGlass::TaskbarModel ALIAS liquid_glass_taskbar_model)

target_include_directories(
  liquid_glass_taskbar_model
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(
  liquid_glass_taskbar_model
  PUBLIC
    liquid_glass_project_options
)

set_target_properties(
  liquid_glass_taskbar_model
  PROPERTIES
    CXX_EXTENSIONS OFF
    OUTPUT_NAME liquid-glass-taskbar-model
)
