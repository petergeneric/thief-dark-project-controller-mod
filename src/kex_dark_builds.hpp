#pragma once

#include "kex_dark_rvas.hpp"

namespace gamepad::kex_dark_builds {

enum class ExeVariant { Gog, Steam };

struct FileVersion {
    std::uint16_t major;
    std::uint16_t minor;
    std::uint16_t build;
    std::uint16_t revision;
    bool operator==(const FileVersion&) const noexcept = default;
};

struct ImageFingerprint {
    std::uint32_t image_size;
    Rva text_rva;
    std::uint32_t text_size;
    std::uint64_t text_hash;
};

struct SupportedBuild {
    FileVersion version;
    ExeVariant store;
    ImageFingerprint fingerprint;
    const char* name;
    KexDarkRvas rvas;
};

// Initial PC release
inline constexpr FileVersion version_1_1_7314_0{1, 1, 7314, 0};

inline constexpr SupportedBuild supported_builds[]{
    {
        .version = version_1_1_7314_0,
        .store = ExeVariant::Gog,
        .fingerprint =
            {
                .image_size = 0x0f853000,
                .text_rva = Rva{0x1000},
                .text_size = 0x00b86848,
                .text_hash = 0x50196579b900cfb0,
            },
        .name = "GOG 1.1.7314.0",
        .rvas =
            {
                // Wheel and HUD
                .wheel_vtable = Rva{0x00c5e110},
                .stock_wheel_hud = {0x00476820},
                .stock_wheel_transition = {0x004767c0},
                .hud_tick = {0x004711f0},
                .hud_flags_pointer = {0x00ea7ca8},
                .wheel_elapsed = {0x0f6db588},

                // Wheel input and inventory
                .wheel_cycle_binding = {0x00476d80},
                .wheel_event = {0x00476ca0},
                .wheel_commit = {0x00476880},
                .live_wheel_address = {0x019488b8},
                .cycle_mode = {0x0f6db598},
                .inventory_cell = {0x0f6db580},
                .inventory_command_cell = {0x0f6d95d8},
                .inventory_vtable = Rva{0x00c533e8},
                .inventory_class = {0x004444f0},
                .inventory_select = {0x004445a0},
                .inventory_current = {0x004446c0},
                .inventory_clear = {0x004446d0},
                .inventory_set_active_group = {0x00444ab0},
                .weapon_cycle = {0x004161e0},
                .item_cycle = {0x004163d0},
                .item_use_start = {0x00ecef60},
                .item_timeout = {0x0f6d95d4},
                .item_deadline = {0x00ecef74},
                .sim_time = {0x019528f0},
                .gameplay_input_vtable = Rva{0x00bf1eb0},
                .gameplay_event_dispatch = {0x00160670},
                .gamepad_update = {0x00160b60},
                .gamepad_movement_flags = {0x0f6db788},
                .joystick_button_dispatch = Rva{0x00964db0},
                .joystick_cell = {0x0f702a08},
                .joystick_vtable = Rva{0x00d187a8},
                .legacy_filter = {0x0f701c48},
                .legacy_dispatch_depth = {0x0f701c2c},
                .input_binder_cell = {0x014f1558},
                .input_binder_vtable = Rva{0x00d13988},
                .stock_binding_command = {0x0048fc30},
                .platform_input = Rva{0x01423a00},
                .platform_input_vtable = Rva{0x00bf71b8},
                .platform_button_state = {0x00183f90},
                .rml_game = Rva{0x0f733e80},
                .rml_game_vtable = Rva{0x00bff118},
                .wheel_binding_return_sites =
                    std::to_array<Rva>({Rva{0x0043e6e6}, Rva{0x0043e747}, Rva{0x0043e7a7}}),

                // Native console dispatch and simulation timing
                .kex_execute = {0x00140100},
                .dark_execute = {0x0047afc0},
                .sim_time_scale = {0x00ea7ef8},

                // HUD rendering and textures
                .d3d11_context_vtable = Rva{0x00c0af38},
                .white_texture = {0x0193b3a0},
                .ui_shader = {0x0f6d8be0},
                .batch_vertices = {0x0193b2b0},
                .batch_vertex_count = {0x0193b2c8},
                .batch_index_count = {0x0193b2cc},
                .batch_drawn_vertices = {0x0193b2d0},
                .batch_drawn_indices = {0x0193b2d4},
                .set_ortho = {0x00123f70},
                .reset_raster_state = {0x00036300},
                .reset_draw_state = {0x000667d0},
                .append_quad = {0x00119e40},
                .flush_batch = {0x0011a2f0},
                .draw_wheel_text = {0x00471fe0},
                .font_style_vtable = Rva{0x00bb1d88},
                .vk_context_vtable = Rva{0x00bb9b00},
                .vk_state_vtable = Rva{0x00bbdad0},
                .load_texture = {0x00124960},
                .rhi_state = {0x0f6d8be8},
                .rhi_backend = {0x0f6d8bd0},
                .d3d11_state_vtable = Rva{0x00c0b568},
                .vk_texture_vtable = Rva{0x00bbd6b8},
                .d3d11_texture_vtable = Rva{0x00c0c1b0},

                // Item previews
                .prepare_preview_object = {0x00552eb0},
                .request_preview = {0x0041ab50},
                .free_preview_state = {0x0045c4f0},
                .preview_records = Rva{0x01947cb0},
                .current_dark_canvas = {0x01812528},
                .vk_device = {0x0147fc08},
                .vk_framebuffer_vtable = Rva{0x00bbc9a0},
                .model_renderer = Rva{0x014274c0},
                .submit_slot = {0x00c20558},
                .draw_queued_model_slot = {0x00c20520},
                .submit = {0x003447c0},
                .draw_queued_model = {0x00345860},
                .apply_view = Rva{0x00354810},
            },
    },
    {
        .version = version_1_1_7314_0,
        .store = ExeVariant::Steam,
        .fingerprint =
            {
                .image_size = 0x0f8c8000,
                .text_rva = Rva{0x1000},
                .text_size = 0x00bf2aa8,
                .text_hash = 0x7f847160e718d714,
            },
        .name = "Steam 1.1.7314.0",
        .rvas =
            {
                // Wheel and HUD
                .wheel_vtable = Rva{0x00cc9d50},
                .stock_wheel_hud = {0x0047edb0},
                .stock_wheel_transition = {0x0047ed50},
                .hud_tick = {0x00479780},
                .hud_flags_pointer = {0x00f2cc48},
                .wheel_elapsed = {0x0f722738},

                // Wheel input and inventory
                .wheel_cycle_binding = {0x0047f310},
                .wheel_event = {0x0047f230},
                .wheel_commit = {0x0047ee10},
                .live_wheel_address = {0x019d0f18},
                .cycle_mode = {0x0f722748},
                .inventory_cell = {0x0f722730},
                .inventory_command_cell = {0x0f7207a8},
                .inventory_vtable = Rva{0x00cbefd0},
                .inventory_class = {0x0044ca80},
                .inventory_select = {0x0044cb30},
                .inventory_current = {0x0044cc50},
                .inventory_clear = {0x0044cc60},
                .inventory_set_active_group = {0x0044d040},
                .weapon_cycle = {0x0041e510},
                .item_cycle = {0x0041e700},
                .item_use_start = {0x00f53fe0},
                .item_timeout = {0x0f72078c},
                .item_deadline = {0x00f53fdc},
                .sim_time = {0x019daf50},
                .gameplay_input_vtable = Rva{0x00c5de30},
                .gameplay_event_dispatch = {0x00160500},
                .gamepad_update = {0x001609f0},
                .gamepad_movement_flags = {0x0f722930},
                .joystick_button_dispatch = Rva{0x009d2740},
                .joystick_cell = {0x0f74a2e8},
                .joystick_vtable = Rva{0x00d988a0},
                .legacy_filter = {0x0f749538},
                .legacy_dispatch_depth = {0x0f749528},
                .input_binder_cell = {0x01579b58},
                .input_binder_vtable = Rva{0x00d93a78},
                .stock_binding_command = {0x004981c0},
                .platform_input = Rva{0x014abdd0},
                .platform_input_vtable = Rva{0x00c63188},
                .platform_button_state = {0x00184260},
                .rml_game = Rva{0x0f77b760},
                .rml_game_vtable = Rva{0x00c6b088},
                .wheel_binding_return_sites =
                    std::to_array<Rva>({Rva{0x00446c76}, Rva{0x00446cd7}, Rva{0x00446d37}}),

                // Native console dispatch and simulation timing
                .kex_execute = {0x0013f6a0},
                .dark_execute = {0x00483550},
                .sim_time_scale = {0x00f2ce88},

                // HUD rendering and textures
                .d3d11_context_vtable = Rva{0x00c76e78},
                .white_texture = {0x019c3950},
                .ui_shader = {0x0f71fd90},
                .batch_vertices = {0x019c3860},
                .batch_vertex_count = {0x019c3878},
                .batch_index_count = {0x019c387c},
                .batch_drawn_vertices = {0x019c3880},
                .batch_drawn_indices = {0x019c3884},
                .set_ortho = {0x00123510},
                .reset_raster_state = {0x00036480},
                .reset_draw_state = {0x00066950},
                .append_quad = {0x001193e0},
                .flush_batch = {0x00119890},
                .draw_wheel_text = {0x0047a570},
                .font_style_vtable = Rva{0x00c1dd48},
                .vk_context_vtable = Rva{0x00c25a80},
                .vk_state_vtable = Rva{0x00c29a50},
                .load_texture = {0x00123f00},
                .rhi_state = {0x0f71fd98},
                .rhi_backend = {0x0f71fd80},
                .d3d11_state_vtable = Rva{0x00c77400},
                .vk_texture_vtable = Rva{0x00c29638},
                .d3d11_texture_vtable = Rva{0x00c780f0},

                // Item previews
                .prepare_preview_object = {0x0055c310},
                .request_preview = {0x00422e80},
                .free_preview_state = {0x00464a80},
                .preview_records = Rva{0x019d0310},
                .current_dark_canvas = {0x0189aae0},
                .vk_device = {0x01508208},
                .vk_framebuffer_vtable = Rva{0x00c28920},
                .model_renderer = Rva{0x014afaa0},
                .submit_slot = {0x00c8c198},
                .draw_queued_model_slot = {0x00c8c160},
                .submit = {0x0034cac0},
                .draw_queued_model = {0x0034db60},
                .apply_view = Rva{0x0035cb10},
            },
    },
};

}
