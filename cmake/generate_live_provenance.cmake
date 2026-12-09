if(NOT DEFINED SOURCE_ROOT OR NOT DEFINED OUTPUT_FILE)
  message(FATAL_ERROR "SOURCE_ROOT and OUTPUT_FILE are required")
endif()

file(REAL_PATH "${SOURCE_ROOT}" source_root)
set(source_revision "unknown")
set(source_dirty true)

find_program(git_executable NAMES git)
if(git_executable)
  execute_process(
    COMMAND "${git_executable}" -C "${source_root}" rev-parse --verify HEAD
    OUTPUT_VARIABLE revision_output
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE revision_result
  )
  execute_process(
    COMMAND "${git_executable}" -C "${source_root}" status --porcelain=v1
    OUTPUT_VARIABLE status_output
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE status_result
  )
  if(revision_result EQUAL 0)
    set(source_revision "${revision_output}")
  endif()
  if(revision_result EQUAL 0 AND status_result EQUAL 0 AND status_output STREQUAL "")
    set(source_dirty false)
  endif()
endif()

string(REPLACE "\\" "\\\\" source_root_escaped "${source_root}")
string(REPLACE "\"" "\\\"" source_root_escaped "${source_root_escaped}")
string(REPLACE "\\" "\\\\" source_revision_escaped "${source_revision}")
string(REPLACE "\"" "\\\"" source_revision_escaped "${source_revision_escaped}")

get_filename_component(output_directory "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${output_directory}")
set(temporary_file "${OUTPUT_FILE}.tmp")
file(WRITE "${temporary_file}"
"#pragma once\n\n"
"namespace liquid_glass::harness::live_provenance {\n"
"inline constexpr char source_revision[] = \"${source_revision_escaped}\";\n"
"inline constexpr bool source_dirty = ${source_dirty};\n"
"inline constexpr char source_root[] = \"${source_root_escaped}\";\n"
"}  // namespace liquid_glass::harness::live_provenance\n")

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${temporary_file}" "${OUTPUT_FILE}"
  RESULT_VARIABLE copy_result
)
file(REMOVE "${temporary_file}")
if(NOT copy_result EQUAL 0)
  message(FATAL_ERROR "Failed to publish build-time live provenance header")
endif()
