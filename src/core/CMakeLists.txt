add_library(
  liquid_glass_core
  STATIC
  material.cpp
)

add_library(LiquidGlass::Core ALIAS liquid_glass_core)

target_include_directories(
  liquid_glass_core
  PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
)

target_link_libraries(liquid_glass_core PUBLIC liquid_glass_project_options)

set_target_properties(
  liquid_glass_core
  PROPERTIES
    CXX_EXTENSIONS OFF
    OUTPUT_NAME liquid-glass-core
)
