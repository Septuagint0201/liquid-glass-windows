if(NOT DEFINED LIQUID_GLASS_SOURCE_DIR)
  message(FATAL_ERROR "LIQUID_GLASS_SOURCE_DIR is required")
endif()

file(
  READ
  "${LIQUID_GLASS_SOURCE_DIR}/include/liquid_glass/platform/windows/d3d11_graph.hpp"
  graph_header
)
file(
  READ
  "${LIQUID_GLASS_SOURCE_DIR}/src/renderer/platform/windows/d3d11_graph.cpp"
  graph_source
)

function(require_contains source pattern description)
  string(FIND "${source}" "${pattern}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "D3D11 graph execution contract missing: ${description}")
  endif()
endfunction()

function(require_not_contains source pattern description)
  string(FIND "${source}" "${pattern}" position)
  if(NOT position EQUAL -1)
    message(FATAL_ERROR "D3D11 graph execution contract violated: ${description}")
  endif()
endfunction()

string(FIND "${graph_source}" "struct D3D11TwoLayerGraph::Impl final {" impl_begin)
if(impl_begin EQUAL -1)
  message(FATAL_ERROR "D3D11TwoLayerGraph::Impl source boundary could not be located")
endif()
string(SUBSTRING "${graph_source}" ${impl_begin} -1 graph_impl_tail)
string(FIND "${graph_impl_tail}" "namespace {" helpers_relative)
if(helpers_relative EQUAL -1)
  message(FATAL_ERROR "D3D11TwoLayerGraph helper source boundary could not be located")
endif()
string(SUBSTRING "${graph_impl_tail}" 0 ${helpers_relative} graph_impl)

require_not_contains(
  "${graph_impl}"
  "frozen_base"
  "the graph implementation must not cache the caller-owned frozen-base SRV"
)
require_not_contains(
  "${graph_impl}"
  "transparent_target"
  "the graph implementation must not cache the caller-owned final RTV"
)
require_contains(
  "${graph_impl}"
  "last_execution_trace = {};"
  "every render attempt needs a typed trace invalidation path"
)
require_contains(
  "${graph_impl}"
  "physical_valid = trace.mode == renderer::LayerMode::physical_stack;"
  "Physical-only readbacks must be published from the executed mode"
)

string(FIND "${graph_source}" "bool D3D11TwoLayerGraph::render(" render_begin)
string(FIND "${graph_source}" "ID3D11ShaderResourceView* D3D11TwoLayerGraph::base_blurred()" getters_begin)
if(render_begin EQUAL -1 OR getters_begin EQUAL -1 OR NOT render_begin LESS getters_begin)
  message(FATAL_ERROR "D3D11TwoLayerGraph::render source boundary could not be located")
endif()
math(EXPR render_length "${getters_begin} - ${render_begin}")
string(SUBSTRING "${graph_source}" ${render_begin} ${render_length} render_source)

string(FIND "${render_source}" "impl_->invalidate_execution_evidence();" invalidate_position)
string(FIND "${render_source}" "ComPtr<ID3D11Resource> target_resource;" first_resource_position)
if(invalidate_position EQUAL -1 OR first_resource_position EQUAL -1 OR
    NOT invalidate_position LESS first_resource_position)
  message(FATAL_ERROR "render must invalidate old trace/readbacks before inspecting GPU resources")
endif()

string(REGEX MATCHALL
  "impl_->publish_execution_evidence\\(trace\\)"
  publish_sites
  "${render_source}"
)
list(LENGTH publish_sites publish_count)
if(NOT publish_count EQUAL 2)
  message(FATAL_ERROR "Shared and Physical success paths must each publish exactly once")
endif()

require_contains(
  "${render_source}"
  "trace.resource_roles = resource_roles;"
  "the runtime trace must retain pointer-free resource-role validation"
)
require_contains(
  "${render_source}"
  "if (transparent_target_non_aliasing) {"
  "failure clearing must be guarded until external/internal roles are non-aliasing"
)
string(FIND "${render_source}" "transparent_target_non_aliasing = true;" target_safe_position)
string(FIND "${render_source}" "trace.resource_roles = resource_roles;" trace_roles_position)
if(target_safe_position EQUAL -1 OR trace_roles_position EQUAL -1 OR
    NOT target_safe_position LESS trace_roles_position)
  message(FATAL_ERROR "the final target may become clearable only after role validation")
endif()
require_contains(
  "${render_source}"
  "trace.readbacks.base_blurred = D3D11TwoLayerReadbackState::available;"
  "the graph-owned base blur must become readable only after execution"
)
require_contains(
  "${render_source}"
  "trace.readbacks.physical_c1 = D3D11TwoLayerReadbackState::not_applicable;"
  "Shared mode must mark Physical C1 as not applicable"
)
require_contains(
  "${render_source}"
  "trace.readbacks.physical_stack_output = D3D11TwoLayerReadbackState::available;"
  "Physical mode must publish its internal opaque C2 readback"
)

require_not_contains(
  "${graph_header}"
  "frozen_base() const noexcept"
  "the caller-owned frozen input must not have a graph getter"
)
require_not_contains(
  "${graph_header}"
  "transparent_target() const noexcept"
  "the caller-owned final RTV must not be exposed as an internal readback"
)
require_not_contains(
  "${graph_header}"
  "D3D11TwoLayerReadbackState frozen_base"
  "the caller-owned frozen input must not be labeled as a graph readback"
)
