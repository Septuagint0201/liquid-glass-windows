if(NOT DEFINED LIQUID_GLASS_SOURCE_DIR)
  message(FATAL_ERROR "LIQUID_GLASS_SOURCE_DIR is required")
endif()

set(probe "${LIQUID_GLASS_SOURCE_DIR}/mods/liquid-glass-taskbar/liquid-glass-taskbar-probe.wh.cpp")
file(READ "${probe}" probe_source)

foreach(forbidden IN ITEMS
    "Wh_SetFunctionHook"
    "Wh_RemoveFunctionHook"
    "Wh_ApplyHookOperations"
    "MH_CreateHook"
    "MH_EnableHook"
    "MinHook")
  string(FIND "${probe_source}" "${forbidden}" found)
  if(NOT found EQUAL -1)
    message(FATAL_ERROR "Probe-only source contains forbidden hook API: ${forbidden}")
  endif()
endforeach()

# The candidate may be imported only by the guarded experimental adapter headers.
# Replay owns the observer; TaskbarSurface owns the opt-in actual selector.
file(GLOB_RECURSE pacing_consumers
  "${LIQUID_GLASS_SOURCE_DIR}/mods/liquid-glass-taskbar/runtime/*.hpp"
  "${LIQUID_GLASS_SOURCE_DIR}/mods/liquid-glass-taskbar/runtime/*.cpp"
  "${LIQUID_GLASS_SOURCE_DIR}/include/*.hpp"
  "${LIQUID_GLASS_SOURCE_DIR}/src/*.cpp")
foreach(source IN LISTS pacing_consumers)
  file(READ "${source}" contents)
  string(FIND "${contents}" "bounded_credit_pacer.hpp" prototype_import)
  if(NOT prototype_import EQUAL -1 AND NOT source MATCHES "/runtime/credit_(shadow|live).hpp$")
    message(FATAL_ERROR "Credit candidate escaped experimental adapters: ${source}")
  endif()
  string(FIND "${contents}" "credit_live.hpp" live_import)
  if(NOT live_import EQUAL -1 AND NOT source MATCHES "/runtime/taskbar_surface.hpp$")
    message(FATAL_ERROR "Live credit escaped adapter surface: ${source}")
  endif()
  string(FIND "${contents}" "credit_shadow.hpp" shadow_import)
  if(NOT shadow_import EQUAL -1 AND NOT source MATCHES "/runtime/pacing_replay.hpp$")
    message(FATAL_ERROR "Credit shadow escaped replay: ${source}")
  endif()
endforeach()

string(FIND "${probe_source}" "constexpr bool kRendererGatePassed = false;" gate)
if(gate EQUAL -1)
  message(FATAL_ERROR "Probe-only source must retain the hard-disabled Renderer gate")
endif()

file(GLOB_RECURSE renderer_sources
  "${LIQUID_GLASS_SOURCE_DIR}/include/*.hpp"
  "${LIQUID_GLASS_SOURCE_DIR}/src/*.cpp"
  "${LIQUID_GLASS_SOURCE_DIR}/shaders/*.hlsl"
  "${LIQUID_GLASS_SOURCE_DIR}/shaders/*.hlsli")

foreach(source IN LISTS renderer_sources)
  file(READ "${source}" contents)
  foreach(forbidden IN ITEMS
      "Taskbar.View.dll"
      "twinui.pcshell.dll"
      "explorer.exe"
      "Wh_FindFirstSymbol"
      "Wh_SetFunctionHook"
      "CMultitaskingViewFrame")
    string(FIND "${contents}" "${forbidden}" found)
    if(NOT found EQUAL -1)
      message(FATAL_ERROR "Build-specific adapter detail leaked into ${source}: ${forbidden}")
    endif()
  endforeach()
endforeach()
