add_executable(liquid_glass_core_tests material_tests.cpp)
target_link_libraries(liquid_glass_core_tests PRIVATE LiquidGlass::Core)
set_target_properties(liquid_glass_core_tests PROPERTIES CXX_EXTENSIONS OFF)

add_test(NAME liquid_glass_core.material COMMAND liquid_glass_core_tests)

add_executable(liquid_glass_renderer_tests renderer_tests.cpp)
target_link_libraries(liquid_glass_renderer_tests PRIVATE LiquidGlass::Renderer)
set_target_properties(liquid_glass_renderer_tests PROPERTIES CXX_EXTENSIONS OFF)

add_test(NAME liquid_glass_renderer.reference COMMAND liquid_glass_renderer_tests)

add_executable(liquid_glass_marker_protocol_tests marker_protocol_tests.cpp)
target_include_directories(
  liquid_glass_marker_protocol_tests
  PRIVATE
    ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(liquid_glass_marker_protocol_tests PRIVATE liquid_glass_project_options)
set_target_properties(liquid_glass_marker_protocol_tests PROPERTIES CXX_EXTENSIONS OFF)

add_test(
  NAME liquid_glass_validation.marker_protocol
  COMMAND liquid_glass_marker_protocol_tests
)

add_executable(liquid_glass_conformance_tests conformance_tests.cpp)
target_link_libraries(liquid_glass_conformance_tests PRIVATE LiquidGlass::Renderer)
set_target_properties(liquid_glass_conformance_tests PROPERTIES CXX_EXTENSIONS OFF)

add_test(
  NAME liquid_glass_renderer.reference_calibration
  COMMAND liquid_glass_conformance_tests
)

add_executable(liquid_glass_conformance_executor_tests conformance_executor_tests.cpp)
target_link_libraries(liquid_glass_conformance_executor_tests PRIVATE LiquidGlass::Renderer)
set_target_properties(liquid_glass_conformance_executor_tests PROPERTIES CXX_EXTENSIONS OFF)

add_test(
  NAME liquid_glass_renderer.conformance_executor
  COMMAND liquid_glass_conformance_executor_tests
)

add_executable(liquid_glass_shared_backdrop_tests shared_backdrop_tests.cpp)
target_link_libraries(liquid_glass_shared_backdrop_tests PRIVATE LiquidGlass::Renderer)
set_target_properties(liquid_glass_shared_backdrop_tests PROPERTIES CXX_EXTENSIONS OFF)

add_test(
  NAME liquid_glass_renderer.reference_shared_backdrop
  COMMAND liquid_glass_shared_backdrop_tests
)

add_executable(liquid_glass_d3d11_routing_tests d3d11_layer_routing_tests.cpp)
if(WIN32)
  target_link_libraries(liquid_glass_d3d11_routing_tests PRIVATE LiquidGlass::Windows)
else()
  target_link_libraries(liquid_glass_d3d11_routing_tests PRIVATE LiquidGlass::Renderer)
endif()
set_target_properties(liquid_glass_d3d11_routing_tests PROPERTIES CXX_EXTENSIONS OFF)

add_test(
  NAME liquid_glass_renderer.d3d11_source_routing_plan
  COMMAND liquid_glass_d3d11_routing_tests
)

add_executable(liquid_glass_taskbar_tests taskbar_adapter_tests.cpp)
target_link_libraries(liquid_glass_taskbar_tests PRIVATE LiquidGlass::TaskbarModel)
set_target_properties(liquid_glass_taskbar_tests PROPERTIES CXX_EXTENSIONS OFF)

add_test(NAME liquid_glass_taskbar.model COMMAND liquid_glass_taskbar_tests)

add_executable(liquid_glass_runtime_ui_activation runtime_ui_activation_tests.cpp)
target_compile_features(liquid_glass_runtime_ui_activation PRIVATE cxx_std_20)
add_test(NAME liquid_glass_taskbar.ui_activation COMMAND liquid_glass_runtime_ui_activation)

foreach(mode IN ITEMS default high pending credit native_credit)
  add_executable(liquid_glass_runtime_rate_${mode} runtime_frame_rate_tests.cpp)
  target_compile_features(liquid_glass_runtime_rate_${mode} PRIVATE cxx_std_20)
  if(NOT mode STREQUAL "default")
    target_compile_definitions(liquid_glass_runtime_rate_${mode} PRIVATE LG_RUNTIME_HIGH_REFRESH)
  endif()
  if(mode STREQUAL "pending")
    target_compile_definitions(liquid_glass_runtime_rate_${mode} PRIVATE LG_RUNTIME_PENDING_FRAME)
  endif()
  if(mode STREQUAL "native_credit")
    target_compile_definitions(liquid_glass_runtime_rate_${mode} PRIVATE LG_RUNTIME_CREDIT_NATIVE)
  endif()
  if(mode STREQUAL "credit")
    target_compile_definitions(liquid_glass_runtime_rate_${mode} PRIVATE LG_RUNTIME_CREDIT_LIVE LG_RUNTIME_OWNED_TEST)
  endif()
  add_test(NAME liquid_glass_taskbar.rate_${mode} COMMAND liquid_glass_runtime_rate_${mode})
endforeach()

add_executable(liquid_glass_runtime_crash_record runtime_crash_record_tests.cpp)
target_compile_features(liquid_glass_runtime_crash_record PRIVATE cxx_std_20)
if(MINGW)
  target_link_options(liquid_glass_runtime_crash_record PRIVATE -municode)
endif()
add_test(NAME liquid_glass_taskbar.crash_record COMMAND liquid_glass_runtime_crash_record)

add_executable(liquid_glass_runtime_inventory_watch runtime_inventory_watch_tests.cpp)
target_compile_features(liquid_glass_runtime_inventory_watch PRIVATE cxx_std_20)
add_test(NAME liquid_glass_taskbar.inventory_watch COMMAND liquid_glass_runtime_inventory_watch)

add_executable(liquid_glass_runtime_capture_watch runtime_capture_watch_tests.cpp)
target_compile_features(liquid_glass_runtime_capture_watch PRIVATE cxx_std_20)
add_test(NAME liquid_glass_taskbar.capture_watch COMMAND liquid_glass_runtime_capture_watch)

add_executable(liquid_glass_dwm_exit dwm_exit_tests.cpp)
target_compile_features(liquid_glass_dwm_exit PRIVATE cxx_std_20)
add_test(NAME liquid_glass_dwm.exit_cause COMMAND liquid_glass_dwm_exit)

add_executable(liquid_glass_runtime_quality runtime_quality_tests.cpp)
target_compile_features(liquid_glass_runtime_quality PRIVATE cxx_std_20)
add_test(NAME liquid_glass_taskbar.quality COMMAND liquid_glass_runtime_quality)

add_executable(liquid_glass_runtime_schedule runtime_schedule_tests.cpp)
target_compile_features(liquid_glass_runtime_schedule PRIVATE cxx_std_20)
add_test(NAME liquid_glass_taskbar.schedule COMMAND liquid_glass_runtime_schedule)
add_executable(liquid_glass_runtime_schedule_pending runtime_schedule_tests.cpp)
target_compile_features(liquid_glass_runtime_schedule_pending PRIVATE cxx_std_20)
target_compile_definitions(liquid_glass_runtime_schedule_pending PRIVATE LG_RUNTIME_HIGH_REFRESH LG_RUNTIME_PENDING_FRAME)
add_test(NAME liquid_glass_taskbar.schedule_pending COMMAND liquid_glass_runtime_schedule_pending)

add_executable(liquid_glass_runtime_pacing_replay runtime_pacing_replay_tests.cpp)
target_link_libraries(liquid_glass_runtime_pacing_replay PRIVATE LiquidGlass::TaskbarModel)
add_test(NAME liquid_glass_taskbar.pacing_replay COMMAND liquid_glass_runtime_pacing_replay)

add_executable(liquid_glass_bounded_credit_pacer bounded_credit_pacer_tests.cpp)
target_link_libraries(liquid_glass_bounded_credit_pacer PRIVATE LiquidGlass::TaskbarModel)
add_test(NAME liquid_glass_taskbar.bounded_credit_pacer COMMAND liquid_glass_bounded_credit_pacer)

add_executable(liquid_glass_runtime_credit_shadow runtime_credit_shadow_tests.cpp)
target_link_libraries(liquid_glass_runtime_credit_shadow PRIVATE LiquidGlass::TaskbarModel)
target_compile_definitions(liquid_glass_runtime_credit_shadow PRIVATE LG_RUNTIME_CREDIT_SHADOW LG_RUNTIME_OWNED_TEST LG_RUNTIME_PROFILE LG_RUNTIME_HIGH_REFRESH)
add_test(NAME liquid_glass_taskbar.credit_shadow COMMAND liquid_glass_runtime_credit_shadow)

add_executable(liquid_glass_runtime_credit_live runtime_credit_live_tests.cpp)
target_link_libraries(liquid_glass_runtime_credit_live PRIVATE LiquidGlass::TaskbarModel)
target_compile_definitions(liquid_glass_runtime_credit_live PRIVATE LG_RUNTIME_CREDIT_LIVE LG_RUNTIME_CREDIT_SHADOW LG_RUNTIME_OWNED_TEST LG_RUNTIME_PROFILE LG_RUNTIME_HIGH_REFRESH)
add_test(NAME liquid_glass_taskbar.credit_live COMMAND liquid_glass_runtime_credit_live)

add_executable(liquid_glass_runtime_credit_profile runtime_credit_profile_tests.cpp)
target_link_libraries(liquid_glass_runtime_credit_profile PRIVATE LiquidGlass::TaskbarModel)
target_compile_definitions(liquid_glass_runtime_credit_profile PRIVATE LG_RUNTIME_CREDIT_NATIVE LG_RUNTIME_CREDIT_SHADOW LG_RUNTIME_PROFILE LG_RUNTIME_HIGH_REFRESH)
add_test(NAME liquid_glass_taskbar.credit_profile COMMAND liquid_glass_runtime_credit_profile)

add_test(
  NAME liquid_glass_taskbar.boundary
  COMMAND
    ${CMAKE_COMMAND}
    -DLIQUID_GLASS_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/taskbar_boundary_checks.cmake
)

if(WIN32)
  add_executable(liquid_glass_runtime_diagnostics_site runtime_diagnostics_site_tests.cpp)
  target_compile_features(liquid_glass_runtime_diagnostics_site PRIVATE cxx_std_20)
  target_link_libraries(liquid_glass_runtime_diagnostics_site PRIVATE ole32 uuid)
  add_test(NAME liquid_glass_taskbar.diagnostics_site COMMAND liquid_glass_runtime_diagnostics_site)

  add_executable(liquid_glass_windows_live_support_tests windows_live_support_tests.cpp)
  target_link_libraries(
    liquid_glass_windows_live_support_tests
    PRIVATE
      liquid_glass_windows_live_support
  )
  set_target_properties(
    liquid_glass_windows_live_support_tests
    PROPERTIES CXX_EXTENSIONS OFF
  )
  add_test(
    NAME liquid_glass_windows.live_support
    COMMAND liquid_glass_windows_live_support_tests
  )

  add_executable(liquid_glass_windows_backend_contract_tests windows_backend_contract_tests.cpp)
  target_link_libraries(
    liquid_glass_windows_backend_contract_tests
    PRIVATE
      LiquidGlass::Windows
  )
  set_target_properties(
    liquid_glass_windows_backend_contract_tests
    PROPERTIES CXX_EXTENSIONS OFF
  )
  add_test(
    NAME liquid_glass_windows.backend_contract
    COMMAND liquid_glass_windows_backend_contract_tests
  )

  add_test(
    NAME liquid_glass_windows.allocation_safety_boundary
    COMMAND
      ${CMAKE_COMMAND}
      -DLIQUID_GLASS_SOURCE_DIR=${PROJECT_SOURCE_DIR}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/windows_allocation_safety_checks.cmake
  )

  add_test(
    NAME liquid_glass_windows.d3d11_graph_execution_source_boundary
    COMMAND
      ${CMAKE_COMMAND}
      -DLIQUID_GLASS_SOURCE_DIR=${PROJECT_SOURCE_DIR}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/d3d11_graph_execution_checks.cmake
  )
endif()
