add_library(
  liquid_glass_windows
  STATIC
  d3d11_backend.cpp
  d3d11_graph.cpp
)

if(TARGET LiquidGlass::ShaderBytecode)
  target_sources(liquid_glass_windows PRIVATE embedded_shaders.cpp)
  target_compile_definitions(liquid_glass_windows PUBLIC LIQUID_GLASS_HAS_EMBEDDED_SHADERS=1)
endif()

add_library(LiquidGlass::Windows ALIAS liquid_glass_windows)

target_include_directories(
  liquid_glass_windows
  PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
)

target_link_libraries(
  liquid_glass_windows
  PUBLIC
    LiquidGlass::Renderer
    d3d11
    dxgi
    dcomp
)

if(TARGET LiquidGlass::ShaderBytecode)
  target_link_libraries(liquid_glass_windows PUBLIC LiquidGlass::ShaderBytecode)
endif()

target_compile_features(liquid_glass_windows PUBLIC cxx_std_23)
set_target_properties(liquid_glass_windows PROPERTIES CXX_EXTENSIONS OFF)
