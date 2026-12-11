#pragma once

#include "geometry.hpp"
#include "kex_dark.hpp"

#include <array>

namespace gamepad {

namespace kex {
struct FontStyle;
struct Sampler;
}

// Native bindings for the executables listed in kex_dark_builds.hpp.
// A pointer cell stores an address. An in-place object starts at the resolved address.
struct KexDarkRvas {
    using HudTick = void(void*);
    using InventoryMethod = std::int32_t(void*, std::int32_t);
    using LoadTexture = Address*(Address*, const char*, const kex::Sampler*);
    using SubmitModel = void(Address, Address, Address, std::uint32_t, float, std::uint32_t, Address,
                             Address);
    using DrawQueuedModel = void(Address, Address, std::uint32_t, std::uint32_t);

    // Wheel and HUD
    Rva wheel_vtable; // kexActionWheelThief vtable.
    // Slot +0x20. Handles HUD gating, forced closes, and stock drawing.
    FunctionRva<WheelAddresses::Hud> stock_wheel_hud;
    // Slot +0x10. Uses the shared transition to switch categories or close.
    FunctionRva<WheelAddresses::Transition> stock_wheel_transition;
    FunctionRva<HudTick> hud_tick; // Updates eligibility, fade, and the stick exit countdown before drawing.
    // Pointer cell for HUD flags. Bit 0x40 in the first byte enables the wheel HUD.
    DataRva<Address> hud_flags_pointer;
    DataRva<double>
        wheel_elapsed; // Elapsed seconds used to distinguish taps from holds on the cycle binding.

    // Stock wheel input
    // Slot +0x18. Routes previous/next bindings to cycling or wheel transitions.
    FunctionRva<void(void*, std::uint32_t, std::uint8_t, std::int32_t)> wheel_cycle_binding;
    // Slot +0x28. Handles Kex input events, including relative mouse motion.
    FunctionRva<bool(void*, const std::uint8_t*)> wheel_event;
    // Slot +0x40. Resolves a category and entry to an object and toggles its selection.
    FunctionRva<void(void*, std::uint32_t, std::uint32_t)> wheel_commit;
    DataRva<void*> live_wheel_address; // Pointer cell for the current kexActionWheelThief instance.
    DataRva<std::uint8_t> cycle_mode;  // Nonzero selects immediate cycling. Zero selects the hold path.

    // Dark inventory and item timing
    DataRva<void*> inventory_cell;         // Pointer cell for the IInventory receiver cached by the wheel.
    DataRva<void*> inventory_command_cell; // Pointer cell for the IInventory receiver used by Dark commands.
    Rva inventory_vtable;                  // Primary cInventory vtable used to validate either receiver.
    // Slot +0x18. Returns the object class used to determine inventory group.
    FunctionRva<InventoryMethod> inventory_class;
    // Slot +0x30. Selects a contained object. Returns 1 if already selected.
    FunctionRva<InventoryMethod> inventory_select;
    // Slot +0x38. Returns the selected object ID for a group, or zero.
    FunctionRva<InventoryMethod> inventory_current;
    FunctionRva<InventoryMethod> inventory_clear; // Slot +0x40. Clears the selected object for a group.
    // Slot +0x58. Changes the active inventory group and displayed selection.
    FunctionRva<InventoryMethod> inventory_set_active_group;
    // Native weapon cycling helper. Direction +1 advances to the next weapon.
    FunctionRva<void(std::int32_t)> weapon_cycle;
    // Native item cycling helper. Direction 0 refreshes the current selection.
    FunctionRva<void(std::int32_t)> item_cycle;
    DataRva<std::int32_t> item_use_start; // Item-use timestamp. -1 marks no item use in progress.
    DataRva<std::uint32_t> item_timeout;  // Item display timeout in milliseconds. Zero disables it.
    // Item display deadline in simulation time. UINT32_MAX marks no deadline.
    DataRva<std::uint32_t> item_deadline;
    DataRva<std::uint32_t> sim_time; // Current simulation clock in milliseconds.

    // Kex gameplay input and the Dark binding bridge
    Rva gameplay_input_vtable; // cDarkInputInstanceLocal vtable, used by the gameplay input dispatcher.
    // Slot +0x00. Dispatches a Kex input event to gameplay handlers.
    FunctionRva<bool(void*, const std::uint8_t*)> gameplay_event_dispatch;
    // Slot +0x08. Updates gameplay controller state after queued events.
    FunctionRva<void(void*)> gamepad_update;
    // A nonzero value blocks controller movement during the update.
    DataRva<std::uint32_t> gamepad_movement_flags;
    Rva joystick_button_dispatch;   // Gameplay button callback that updates Dark's shared joystick state.
    DataRva<Address> joystick_cell; // Pointer cell for the joystick state polled by Dark.
    Rva joystick_vtable;            // cJoystick vtable used to validate the joystick state.
    // Nullable function pointer cell for filtering raw Dark input before bindings.
    DataRva<bool (*)(const std::uint8_t*)> legacy_filter;
    DataRva<std::uint32_t> legacy_dispatch_depth; // Nesting count for Dark's legacy region dispatcher.
    DataRva<Address> input_binder_cell;           // Pointer cell for the live Dark IInputBinder.
    Rva input_binder_vtable; // cInputBinder vtable used to validate the binder before accessing its callback.
    // Binder fallback that forwards resolved command text to dark_execute.
    FunctionRva<const char*(const char*, const char*, std::int32_t)> stock_binding_command;
    Rva platform_input;        // In-place kexPlatformInputSDL instance holding the controller records.
    Rva platform_input_vtable; // kexPlatformInputSDL vtable used to validate the platform input instance.
    // Reads button state by Kex controller index and button code.
    FunctionRva<bool(void*, std::uint32_t, std::uint32_t)> platform_button_state;
    Rva rml_game;        // In-place game RmlUI object. Its active container supplies the open menu count.
    Rva rml_game_vtable; // kexRmlImpl vtable used to validate the game RmlUI object.
    // Instructions immediately after the transition calls in the weapon, tool, and item
    // action_wheel_toggle_* handlers. The close hook uses these sites to recognise a binding release.
    std::array<Rva, 3> wheel_binding_return_sites;

    // Native console dispatch and simulation timing
    // Synchronous Kex command executor called by RmlUI's kex.execute binding.
    FunctionRva<void(void*, const char*, std::uint32_t, void*, void*)> kex_execute;
    // Dark command parser and dispatcher used by the native input binder.
    FunctionRva<const char*(const char*)> dark_execute;
    DataRva<float> sim_time_scale; // Multiplier set by scale_sim_time for simulation frame time.

    // Kex HUD rendering and textures
    Rva d3d11_context_vtable;       // kexRHICommandContextD3D11 vtable for the borrowed HUD context.
    DataRva<Address> white_texture; // Pointer cell for Kex's white texture, checked for HUD readiness.
    DataRva<Address> ui_shader;     // Pointer cell for the Kex UI shader bound before drawing HUD quads.
    // Pointer cell for the shared array of 24-byte vertices, which can move on append.
    DataRva<Address> batch_vertices;
    // The HUD borrows the batch when both counts match their submitted counterparts.
    DataRva<std::uint32_t> batch_vertex_count;   // Vertices in the shared batch.
    DataRva<std::uint32_t> batch_index_count;    // Indices in the shared batch.
    DataRva<std::uint32_t> batch_drawn_vertices; // Vertices already submitted.
    DataRva<std::uint32_t> batch_drawn_indices;  // Indices already submitted.
    // Sets the screen-space orthographic projection from the HUD rectangle.
    FunctionRva<void(void*, float, float, float, float)> set_ortho;
    // Clears packed raster-state bits as part of stock HUD setup.
    FunctionRva<void(void*)> reset_raster_state;
    // Applies the remaining stock HUD draw-state defaults to the context.
    FunctionRva<void(void*)> reset_draw_state;
    // Appends four vertices and six indices using position, size, UVs, and colour.
    FunctionRva<void(void* context, float x, float y, float z, float width, float height, float u0, float v0,
                     float u1, float v1, const std::uint8_t* colour)>
        append_quad;
    // Submits pending batch geometry using the current texture and draw state.
    FunctionRva<void(void*, void*)> flush_batch;
    // Draws stock wheel text centred at x with its top at y. Consumes the temporary font reference.
    FunctionRva<void(void*, kex::FontStyle*, void*, const char*, const Point*, Address, Address,
                     std::uint32_t)>
        draw_wheel_text;
    Rva font_style_vtable; // Vtable for the kexFTFontRefCountHandle<kexFTFontSet> passed to draw_wheel_text.
    Rva vk_context_vtable; // kexRHICommandContextVK vtable for the borrowed HUD context.
    Rva vk_state_vtable;   // kexRHIStateVK vtable used to validate Vulkan renderer state.
    // Loads a mounted KPF path with a sampler and writes a Kex texture reference.
    FunctionRva<LoadTexture> load_texture;
    DataRva<Address> rhi_state; // Pointer cell for the current Kex renderer state, identified by its vtable.
    DataRva<Address> rhi_backend; // Pointer cell for the backend object used to find the live D3D11 device.
    Rva d3d11_state_vtable;       // kexRHIStateD3D11 vtable used to validate D3D11 renderer state.
    Rva vk_texture_vtable;        // kexRHITextureVK vtable used to validate Vulkan textures.
    Rva d3d11_texture_vtable;     // kexRHITextureD3D11 vtable used to validate D3D11 textures.

    // Dark preview requests
    // Looks up an object's ModelName before the preview request.
    FunctionRva<Address(std::int32_t)> prepare_preview_object;
    // Queues or updates a request by object ID, key, availability, and screen position.
    FunctionRva<void(std::int32_t, std::int32_t, std::uint8_t, float, float)> request_preview;
    // Releases native preview state, deferring cleanup when it is still queued.
    FunctionRva<void(Address)> free_preview_state;
    Rva preview_records; // In-place pool of 30 request records, each 0x38 bytes.
    // Pointer cell for the active Dark canvas, used to recognise a wheel preview.
    DataRva<Address> current_dark_canvas;

    // Kex model capture
    // Pointer cell for the Vulkan state used to find the default framebuffer and factories.
    DataRva<Address> vk_device;
    Rva vk_framebuffer_vtable;         // kexRHIRenderTargetVK vtable used to validate preview framebuffers.
    Rva model_renderer;                // In-place renderer instance that queues and draws Dark model events.
    DataRva<SubmitModel*> submit_slot; // Renderer vtable slot +0x40 for model event submission.
    DataRva<DrawQueuedModel*> draw_queued_model_slot; // Renderer vtable slot +0x08 for drawing queued models.
    // Stock submit method. Appends a deferred model event to the renderer's event array.
    FunctionRva<SubmitModel> submit;
    // Draws a queued model event by index in the requested pass.
    FunctionRva<DrawQueuedModel> draw_queued_model;
    Rva apply_view; // Scene vtable slot +0x48 target that applies a model event's view rectangles.
};

}
