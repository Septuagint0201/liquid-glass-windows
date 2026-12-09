set(
  LIQUID_GLASS_FXC_EXECUTABLE
  ""
  CACHE FILEPATH
  "Path to the reviewed Windows SDK fxc.exe used for offline SM5 compilation"
)

if(LIQUID_GLASS_FXC_EXECUTABLE)
  if(NOT EXISTS "${LIQUID_GLASS_FXC_EXECUTABLE}")
    message(FATAL_ERROR
      "LIQUID_GLASS_FXC_EXECUTABLE does not exist: ${LIQUID_GLASS_FXC_EXECUTABLE}")
  endif()
  set(FXC_EXECUTABLE "${LIQUID_GLASS_FXC_EXECUTABLE}")
else()
  set(windows_sdk_version_bins)
  set(windows_sdk_bin_roots
    "$ENV{WindowsSdkVerBinPath}"
    "$ENV{WindowsSdkBinPath}"
    "$ENV{ProgramFiles}/Windows Kits/10/bin"
    "$ENV{SystemDrive}/Program Files (x86)/Windows Kits/10/bin"
    "$ENV{SystemDrive}/Program Files*/Windows Kits/10/bin"
    "$ENV{SystemDrive}/Program Files*/Windows Kits/10/WindowsSDK/bin"
  )
  foreach(windows_sdk_bin_root IN LISTS windows_sdk_bin_roots)
    if(windows_sdk_bin_root)
      file(
        GLOB sdk_version_bins
        LIST_DIRECTORIES true
        "${windows_sdk_bin_root}/10.*"
      )
      list(APPEND windows_sdk_version_bins ${sdk_version_bins})
    endif()
  endforeach()
  list(REMOVE_DUPLICATES windows_sdk_version_bins)

  find_program(
    FXC_EXECUTABLE
    NAMES fxc fxc.exe
    HINTS ${windows_sdk_version_bins}
    PATH_SUFFIXES x64
  )
endif()

if(NOT FXC_EXECUTABLE)
  message(FATAL_ERROR "LIQUID_GLASS_VALIDATE_SHADERS requires fxc.exe from the Windows SDK")
endif()

get_filename_component(FXC_EXECUTABLE "${FXC_EXECUTABLE}" REALPATH)
message(STATUS "Liquid Glass shader compiler: ${FXC_EXECUTABLE}")

set(shader_output_dir "${CMAKE_CURRENT_BINARY_DIR}/compiled")

function(liquid_glass_compile_shader target_name source profile)
  set(output "${shader_output_dir}/${target_name}.cso")
  set(header "${shader_output_dir}/${target_name}.embedded.hpp")
  add_custom_command(
    OUTPUT "${output}" "${header}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_output_dir}"
    COMMAND
      "${FXC_EXECUTABLE}"
      /nologo
      /Ges
      /WX
      /T "${profile}"
      /E main
      /Fo "${output}"
      "${CMAKE_CURRENT_SOURCE_DIR}/${source}"
    COMMAND
      "${CMAKE_COMMAND}"
      "-DINPUT=${output}"
      "-DOUTPUT=${header}"
      "-DARRAY_NAME=${target_name}_cso"
      -P "${PROJECT_SOURCE_DIR}/cmake/embed_binary.cmake"
    DEPENDS
      "${CMAKE_CURRENT_SOURCE_DIR}/${source}"
      "${CMAKE_CURRENT_SOURCE_DIR}/liquid_glass_common.hlsli"
    VERBATIM
  )
  set_property(GLOBAL APPEND PROPERTY LIQUID_GLASS_SHADER_OUTPUTS "${output}" "${header}")
endfunction()

liquid_glass_compile_shader(fullscreen_vs fullscreen_vs.hlsl vs_5_0)
liquid_glass_compile_shader(blur_downsample_ps blur_downsample_ps.hlsl ps_5_0)
liquid_glass_compile_shader(blur_upsample_ps blur_upsample_ps.hlsl ps_5_0)
liquid_glass_compile_shader(liquid_glass_ps liquid_glass_ps.hlsl ps_5_0)

get_property(shader_outputs GLOBAL PROPERTY LIQUID_GLASS_SHADER_OUTPUTS)
add_custom_target(liquid_glass_shaders DEPENDS ${shader_outputs})

add_library(liquid_glass_shader_bytecode INTERFACE)
add_library(LiquidGlass::ShaderBytecode ALIAS liquid_glass_shader_bytecode)
target_include_directories(
  liquid_glass_shader_bytecode
  INTERFACE
    "${shader_output_dir}"
)
add_dependencies(liquid_glass_shader_bytecode liquid_glass_shaders)
