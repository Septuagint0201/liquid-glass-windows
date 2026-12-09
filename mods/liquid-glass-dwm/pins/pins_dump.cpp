// Prints the DWM adapter's compiled-in pins as JSON (2026-12-04), from the adapter's own headers, so that
// check-reference.ps1 can compare what the pin tool reads from a module file with what ships.
#include <cstdio>
#include "../adapter/pins_table.hpp"

using namespace lg_dwm;

namespace {

void text(const wchar_t* s) { for (; *s; ++s) std::putchar(static_cast<char>(*s)); }   // the names are ASCII

void entry(const char* key, const DwmcoreEntry& e) {
    std::printf("\"%s\":{\"rva\":%u,\"check\":%u,\"bytes\":\"", key, e.rva, e.check);
    for (unsigned i = 0; i < e.check && i < sizeof e.bytes; ++i) std::printf("%02X", e.bytes[i]);
    std::printf("\"}");
}

} // namespace

int main() {
    std::printf("{\"identities\":[");
    bool first = true;
    for (auto const& p : k_pins) {
        std::printf("%s{\"module\":\"", first ? "" : ","); text(p.module);
        std::printf("\",\"version\":\""); text(p.build);
        std::printf("\",\"time_stamp\":%u,\"image_size\":%u,\"checksum\":%u,\"sha256\":\"%s\"}", p.time_stamp, p.image_size, p.checksum, p.sha256);
        first = false;
    }
    std::printf("],\"dwmcore\":[");
    first = true;
    for (auto const& p : k_dwmcore_pins) {
        std::printf("%s{\"time_stamp\":%u,\"entries\":{", first ? "" : ",", p.time_stamp);
        entry("render_content", p.render_content); std::putchar(',');
        entry("add_batch_command", p.add_batch_command); std::putchar(',');
        entry("set_effect_state", p.set_effect_state); std::putchar(',');
        entry("pixel_shader_create", p.pixel_shader_create); std::putchar(',');
        entry("effect_factory_create", p.effect_factory_create); std::putchar(',');
        entry("effect_delete", p.effect_delete); std::putchar(',');
        entry("visual_get_hwnd", p.visual_get_hwnd); std::putchar(',');
        entry("fill_rects_solid", p.fill_rects_solid); std::putchar(',');
        entry("execute_blur", p.execute_blur); std::putchar(',');
        entry("current_visual", p.current_visual);
        std::printf("},\"offsets\":{\"visual_parent_offset\":%u,\"visual_content_offset\":%u,\"visual_size_offset\":%u,"
                    "\"batch_context_device_context_offset\":%u,\"pixel_shader_object_offset\":%u,\"effect_brush_vtables\":[",
                    p.visual_parent_offset, p.visual_content_offset, p.visual_size_offset,
                    p.batch_context_device_context_offset, p.pixel_shader_object_offset);
        bool f2 = true;
        for (auto v : p.effect_brush_vtables) if (v) { std::printf("%s%u", f2 ? "" : ",", v); f2 = false; }
        std::printf("],\"brush_rendering_effect_vt\":%u,\"current_visual_direct\":%s,\"set_state_on_effect\":%s}}",
                    p.brush_rendering_effect_vt, p.current_visual_direct ? "true" : "false", p.set_state_on_effect ? "true" : "false");
        first = false;
    }
    std::printf("],\"udwm\":[");
    first = true;
    for (auto const& p : k_udwm_pins) {
        std::printf("%s{\"time_stamp\":%u,\"entries\":{", first ? "" : ",", p.time_stamp);
        entry("update_system_backdrop", p.update_system_backdrop); std::putchar(',');
        entry("backdrop_set_state", p.backdrop_set_state);
        std::printf("},\"offsets\":{\"window_data_offset\":%u,\"window_data_hwnd_offset\":%u}}", p.window_data_offset, p.window_data_hwnd_offset);
        first = false;
    }
    std::printf("],\"wuceffects\":[");
    first = true;
    for (auto const& p : k_wuceffects_pins) {
        std::printf("%s{\"time_stamp\":%u,\"image_size\":%u,\"checksum\":%u,\"entries\":{", first ? "" : ",", p.time_stamp, p.image_size, p.checksum);
        entry("get_blur_params", p.get_blur_params);
        std::printf("},\"offsets\":{}}");
        first = false;
    }
    std::printf("]}\n");
    return 0;
}
