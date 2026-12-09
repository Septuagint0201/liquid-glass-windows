add_executable(liquid_glass_harness main.cpp)
target_link_libraries(liquid_glass_harness PRIVATE LiquidGlass::Renderer)
set_target_properties(liquid_glass_harness PROPERTIES CXX_EXTENSIONS OFF)

if(WIN32)
  add_executable(liquid_glass_windows_probe windows_probe.cpp)
  target_link_libraries(liquid_glass_windows_probe PRIVATE LiquidGlass::Windows)
  set_target_properties(liquid_glass_windows_probe PROPERTIES CXX_EXTENSIONS OFF)

  add_library(liquid_glass_windows_live_support STATIC windows_live_support.cpp)
  target_include_directories(
    liquid_glass_windows_live_support
    PUBLIC
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${PROJECT_SOURCE_DIR}/include
  )
  target_link_libraries(liquid_glass_windows_live_support PUBLIC liquid_glass_project_options)
  set_target_properties(liquid_glass_windows_live_support PROPERTIES CXX_EXTENSIONS OFF)

  set(
    liquid_glass_live_provenance_header
    "${CMAKE_CURRENT_BINARY_DIR}/generated/liquid_glass_windows_live_provenance.hpp"
  )
  add_custom_target(
    liquid_glass_generate_live_provenance ALL
    COMMAND
      ${CMAKE_COMMAND}
      "-DSOURCE_ROOT:PATH=${PROJECT_SOURCE_DIR}"
      "-DOUTPUT_FILE:FILEPATH=${liquid_glass_live_provenance_header}"
      -P "${PROJECT_SOURCE_DIR}/cmake/generate_live_provenance.cmake"
    BYPRODUCTS "${liquid_glass_live_provenance_header}"
    VERBATIM
  )

  add_executable(liquid_glass_windows_live windows_live.cpp)
  set_source_files_properties(
    "${liquid_glass_live_provenance_header}"
    PROPERTIES GENERATED TRUE
  )
  target_sources(
    liquid_glass_windows_live
    PRIVATE
      "${liquid_glass_live_provenance_header}"
  )
  set_property(
    SOURCE windows_live.cpp
    APPEND
    PROPERTY OBJECT_DEPENDS "${liquid_glass_live_provenance_header}"
  )
  add_dependencies(liquid_glass_windows_live liquid_glass_generate_live_provenance)
  target_include_directories(
    liquid_glass_windows_live
    PRIVATE
      "${CMAKE_CURRENT_BINARY_DIR}/generated"
  )
  target_link_libraries(
    liquid_glass_windows_live
    PRIVATE
      LiquidGlass::Windows
      liquid_glass_windows_live_support
      bcrypt
      dwmapi
  )
  target_compile_definitions(
    liquid_glass_windows_live
    PRIVATE
      "LIQUID_GLASS_BUILD_TYPE=\"$<CONFIG>\""
  )
  set_target_properties(liquid_glass_windows_live PROPERTIES CXX_EXTENSIONS OFF)

  if(BUILD_TESTING)
    add_test(
      NAME liquid_glass_windows_live.help
      COMMAND liquid_glass_windows_live --help
    )
  endif()
endif()
