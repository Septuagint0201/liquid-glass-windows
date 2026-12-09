if(NOT DEFINED LIQUID_GLASS_SOURCE_DIR)
  message(FATAL_ERROR "LIQUID_GLASS_SOURCE_DIR is required")
endif()

file(
  READ
  "${LIQUID_GLASS_SOURCE_DIR}/src/renderer/platform/windows/d3d11_backend.cpp"
  backend_source
)
file(
  READ
  "${LIQUID_GLASS_SOURCE_DIR}/src/harness/windows_live.cpp"
  live_source
)
file(
  READ
  "${LIQUID_GLASS_SOURCE_DIR}/src/harness/windows_live_support.hpp"
  support_header
)
file(
  READ
  "${LIQUID_GLASS_SOURCE_DIR}/src/harness/windows_live_support.cpp"
  support_source
)

function(require_contains source pattern description)
  string(FIND "${source}" "${pattern}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "allocation-safety contract missing: ${description}")
  endif()
endfunction()

function(require_not_contains source pattern description)
  string(FIND "${source}" "${pattern}" position)
  if(NOT position EQUAL -1)
    message(FATAL_ERROR "allocation-safety contract violated: ${description}")
  endif()
endfunction()

function(require_in_order source first first_description second second_description)
  string(FIND "${source}" "${first}" first_position)
  string(FIND "${source}" "${second}" second_position)
  if(first_position EQUAL -1 OR second_position EQUAL -1 OR
      NOT first_position LESS second_position)
    message(FATAL_ERROR
      "allocation-safety contract violated: ${first_description} must precede ${second_description}"
    )
  endif()
endfunction()

function(extract_source_region source begin_marker end_marker output description)
  string(FIND "${source}" "${begin_marker}" begin_position)
  string(FIND "${source}" "${end_marker}" end_position)
  if(begin_position EQUAL -1 OR end_position EQUAL -1 OR
      NOT begin_position LESS end_position)
    message(FATAL_ERROR "allocation-safety contract missing: ${description}")
  endif()
  string(LENGTH "${begin_marker}" begin_length)
  math(EXPR region_start "${begin_position} + ${begin_length}")
  math(EXPR region_length "${end_position} - ${region_start}")
  string(SUBSTRING "${source}" ${region_start} ${region_length} region)
  set(${output} "${region}" PARENT_SCOPE)
endfunction()

foreach(class_name IN ITEMS
    D3D11Device
    DesktopDuplicationSession
    DirectCompositionPresenter
    GpuTimestampQueries)
  require_contains(
    "${backend_source}"
    "${class_name}::${class_name}() noexcept = default;"
    "${class_name} default construction must not allocate"
  )
  require_not_contains(
    "${backend_source}"
    "${class_name}::${class_name}() noexcept : impl_(std::make_unique<Impl>())"
    "${class_name} noexcept constructor must not call make_unique"
  )
endforeach()

require_contains(
  "${backend_source}"
  "auto replacement = std::make_unique<Impl>();"
  "backend initialization must build a candidate implementation"
)
require_contains(
  "${backend_source}"
  "} catch (...) {"
  "backend noexcept initialization must contain allocation exceptions"
)
require_contains(
  "${backend_source}"
  "impl_->resize_stage != PresenterResizeStage::ready"
  "present must reject an invalid resized presenter"
)

extract_source_region(
  "${backend_source}"
  "if (resource == nullptr) {"
  "++impl_->acquisition_sequence;"
  null_resource_acquisition_source
  "successful Desktop Duplication null-resource cleanup"
)
require_contains(
  "${null_resource_acquisition_source}"
  "impl_->duplication->ReleaseFrame();"
  "a successful null-resource acquisition must release the owned frame"
)
require_in_order(
  "${null_resource_acquisition_source}"
  "impl_->duplication->ReleaseFrame();"
  "null-resource frame release"
  "frame.result = DesktopDuplicationResult::failure;"
  "null-resource failure classification"
)

extract_source_region(
  "${live_source}"
  "class D3D11ReadbackRing final {"
  "[[nodiscard]] CaptureResult capture_texture("
  readback_ring_source
  "D3D11 readback ring implementation"
)
extract_source_region(
  "${live_source}"
  "[[nodiscard]] CaptureResult capture_texture("
  "[[nodiscard]] CaptureResult capture_render_target("
  capture_texture_source
  "D3D11 capture_texture implementation"
)

# The CPU result buffer must be fully allocated before any staging texture can
# be mapped.  Keep this scoped to capture_texture so an unrelated Map cannot
# make the contract pass.
require_contains(
  "${capture_texture_source}"
  "result.image.pixels.resize(static_cast<std::size_t>(pixel_count));"
  "CPU readback capacity allocation"
)
require_contains(
  "${capture_texture_source}"
  "context->Map(staging, 0U, D3D11_MAP_READ, 0U, &mapped)"
  "CPU readback must map the query-gated staging texture"
)
require_in_order(
  "${capture_texture_source}"
  "result.image.pixels.resize(static_cast<std::size_t>(pixel_count));"
  "CPU readback capacity allocation"
  "D3D11ReadbackRing readback_ring;"
  "readback-ring construction"
)
require_in_order(
  "${capture_texture_source}"
  "D3D11ReadbackRing readback_ring;"
  "readback-ring construction"
  "!readback_ring.submit(context, source)"
  "GPU copy/query submission"
)
require_in_order(
  "${capture_texture_source}"
  "!readback_ring.submit(context, source)"
  "GPU copy/query submission"
  "const auto poll_result = readback_ring.poll(context, ready_index);"
  "query polling"
)
require_in_order(
  "${capture_texture_source}"
  "const auto poll_result = readback_ring.poll(context, ready_index);"
  "query polling"
  "if (poll_result == D3D11ReadbackRing::PollResult::ready)"
  "ready-query branch"
)
require_in_order(
  "${capture_texture_source}"
  "if (poll_result == D3D11ReadbackRing::PollResult::ready)"
  "ready-query branch"
  "ID3D11Texture2D* staging = readback_ring.staging(ready_index);"
  "query-gated staging access"
)
require_in_order(
  "${capture_texture_source}"
  "ID3D11Texture2D* staging = readback_ring.staging(ready_index);"
  "query-gated staging access"
  "if (staging == nullptr)"
  "null staging rejection"
)
require_in_order(
  "${capture_texture_source}"
  "if (staging == nullptr)"
  "null staging rejection"
  "context->Map(staging, 0U, D3D11_MAP_READ, 0U, &mapped)"
  "D3D11 Map"
)
string(REGEX MATCHALL "context->Map\\(" capture_maps "${capture_texture_source}")
list(LENGTH capture_maps capture_map_count)
if(NOT capture_map_count EQUAL 1)
  message(FATAL_ERROR
    "allocation-safety contract violated: capture_texture must contain exactly one query-gated D3D11 Map"
  )
endif()

# A completed event query is the sole way a submitted slot becomes eligible for
# staging().  capture_texture rejects a null return before its sole Map above.
require_contains(
  "${readback_ring_source}"
  "query_description.Query = D3D11_QUERY_EVENT;"
  "readback completion must use D3D11_QUERY_EVENT"
)
require_not_contains(
  "${readback_ring_source}"
  "context->Map("
  "readback-ring submission and polling must not Map before query completion"
)
require_in_order(
  "${readback_ring_source}"
  "context->CopyResource(free_slot->staging.Get(), source);"
  "staging copy"
  "context->End(free_slot->completion.Get());"
  "completion-query submission"
)
require_in_order(
  "${readback_ring_source}"
  "context->End(free_slot->completion.Get());"
  "completion-query submission"
  "free_slot->state = ReadbackSlotState::submitted;"
  "submitted-slot state"
)
require_contains(
  "${readback_ring_source}"
  "D3D11_ASYNC_GETDATA_DONOTFLUSH"
  "completion polling must not flush or implicitly wait"
)
require_in_order(
  "${readback_ring_source}"
  "const HRESULT result = context->GetData("
  "completion-query read"
  "if (result == S_OK && complete != FALSE)"
  "completed-query check"
)
require_in_order(
  "${readback_ring_source}"
  "if (result == S_OK && complete != FALSE)"
  "completed-query check"
  "slot.state = ReadbackSlotState::gpu_complete;"
  "GPU-complete slot state"
)
require_in_order(
  "${readback_ring_source}"
  "slot.state = ReadbackSlotState::gpu_complete;"
  "GPU-complete slot state"
  "ready_index = index;"
  "ready slot index"
)
require_in_order(
  "${readback_ring_source}"
  "ready_index = index;"
  "ready slot index"
  "return PollResult::ready;"
  "ready result"
)
require_contains(
  "${readback_ring_source}"
  "slots_[index].state == ReadbackSlotState::gpu_complete"
  "staging access must be restricted to query-complete slots"
)
require_contains(
  "${live_source}"
  "struct ScopedUnmap final"
  "mapped staging textures require RAII Unmap"
)
require_contains(
  "${live_source}"
  "class ScopedPaint final"
  "WM_PAINT requires an allocation-free BeginPaint/EndPaint guard"
)
require_contains(
  "${live_source}"
  "~ScopedPaint() noexcept"
  "the WM_PAINT guard must end painting during exception unwinding"
)
require_contains(
  "${live_source}"
  "LRESULT CALLBACK background_window_proc("
  "background WndProc requires an exception fence"
)
require_contains(
  "${live_source}"
  "int main(int argc, char** argv) noexcept"
  "the executable entry point requires a no-throw exception fence"
)
require_contains(
  "${live_source}"
  "const auto aborted = package_guard.abort();"
  "post-arming executable exceptions require typed cleanup reporting"
)

require_not_contains(
  "${support_header}"
  "std::vector<std::string> residual_members"
  "cleanup residual reporting must not allocate"
)
require_not_contains(
  "${support_source}"
  "std::vector<Rgba8> expected"
  "full-ROI privacy validation must not allocate a second pixel buffer inside noexcept"
)
require_contains(
  "${support_header}"
  "std::array<RelativeMember, maximum_residual_members> residual_members"
  "cleanup residual reporting must use fixed capacity storage"
)
require_contains(
  "${support_source}"
  "return fail_after_creation(TgaWriteReason::unexpected_exception);"
  "TGA exceptions must become typed failure and cleanup"
)
require_contains(
  "${support_source}"
  "return rollback(EvidencePackageReason::unexpected_exception);"
  "package publication exceptions must roll back without a manifest"
)
