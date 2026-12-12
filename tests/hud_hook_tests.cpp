#include "inventory.hpp"
#include "kex_dark_rvas.hpp"
#include "kex_preview.hpp"

#include <array>
#include <cassert>
#include <limits>
#include <new>
#include <string_view>

extern "C" std::int32_t WINAPI ScriptModuleInit(const char*, void*, void*, void*, void**) noexcept;
extern "C" void WINAPI ScriptModuleTerm(void*) noexcept;

namespace {

using namespace gamepad;

constexpr std::size_t transition_index = 0x10 / sizeof(Address);
constexpr std::size_t hud_index = 0x20 / sizeof(Address);
constexpr std::size_t event_index = 0x28 / sizeof(Address);
constexpr std::size_t commit_index = 0x40 / sizeof(Address);
std::array<Address, 9> wheel_vtable;
std::array<Address, 8> inventory_vtable;
std::array<Address, 2> gameplay_vtable;
std::array<Address, 27> context_vtable;
std::array<Address, 6> shader_vtable;
alignas(Address) std::array<std::byte, 0x1a70> context;
constexpr std::size_t preview_object_offset = 0x2c;
constexpr std::size_t preview_key_offset = 0x30;
constexpr std::size_t preview_record_size = 0x38;
std::array<std::byte, preview::count * preview_record_size> preview_records;
Address white_texture{1};
Address shader_vptr;
Address shader = address_of(&shader_vptr);
Address empty_pointer{};
std::uint32_t empty_count{};
std::uint8_t immediate_open{1};
void* inventory_receiver = &empty_pointer;
float sim_scale{1.0f};

struct NativeWheel {
    bool open{};
    std::array<std::byte, 0x270> fields{};
} wheel;

struct Manager {
    const Address* vtable{};
    ULONG references{1};
};

enum class RetireAt { Never, Setup, Tick } retire_at;
enum class Reload { None, Keep, Cancel } reload;
enum class InventoryState { Ready, Unavailable, Throws, Empty } inventory_state;
bool reload_on_release{};
Manager manager;
Manager next_manager;
void* module{};
void* next_module{};
bool hud_visible{true};
int stock_huds{};
int ticks{};
int stock_commits{};
int stock_events{};
int inventory_polls{};
int opening_snapshots{};

void attach(Manager& owner, void*& output) {
    assert(!output);
    assert(ScriptModuleInit("gamepad", &owner, nullptr, nullptr, &output) == 1 && output);
}

void detach(void*& loaded) {
    auto* interface = std::exchange(loaded, nullptr);
    assert(interface);
    ScriptModuleTerm(interface);
    using Release = ULONG(WINAPI*)(void*);
    assert(method<Release>(address_of(interface), 2 * sizeof(Address))(interface) == 0);
}

ULONG WINAPI manager_add_ref(void* object) {
    return ++static_cast<Manager*>(object)->references;
}

HRESULT WINAPI manager_query(void* object, const GUID* iid, void** output) {
    assert(IsEqualGUID(*iid, dark::IScriptMan::id));
    manager_add_ref(object);
    *output = object;
    return S_OK;
}

void stock_commit(void*, std::uint32_t, std::uint32_t) {
    ++stock_commits;
}

ULONG WINAPI manager_release(void* object) {
    const auto remaining = --static_cast<Manager*>(object)->references;
    if (object == &manager && std::exchange(reload_on_release, false)) {
        assert(wheel_vtable[commit_index] == function_address(stock_commit));
        attach(next_manager, next_module);
        assert(wheel_vtable[commit_index] == function_address(stock_commit));
    }
    return remaining;
}

dark::IUnknown* WINAPI get_service(dark::IScriptMan*, const GUID*) {
    return nullptr;
}

void stock_transition(void* receiver, std::uint32_t state, std::uint32_t) {
    static_cast<NativeWheel*>(receiver)->open = state != wheel_closed;
    if (state == wheel_closed) {
        function_at<decltype(&stock_commit)>(wheel_vtable[commit_index])(receiver, 0, 0);
    }
}

bool stock_event(void*, const std::uint8_t*) {
    ++stock_events;
    return true;
}

void stock_hud(void* receiver, void*) {
    ++stock_huds;
    if (!hud_visible && static_cast<NativeWheel*>(receiver)->open) {
        const std::uint32_t pad_release = 8;
        const auto* event = reinterpret_cast<const std::uint8_t*>(&pad_release);
        assert(function_at<decltype(&stock_event)>(wheel_vtable[event_index])(receiver, event));
        function_at<WheelAddresses::Transition*>(wheel_vtable[transition_index])(receiver, wheel_closed, 14);
    }
}

void retire_during_hud() {
    retire_at = RetireAt::Never;
    detach(module);
    assert(manager.references == 2);
    assert(wheel_vtable[commit_index] != function_address(stock_commit));
    hud_visible = false;
    if (reload != Reload::None) {
        attach(next_manager, next_module);
        assert(next_manager.references == 2);
    }
    if (reload == Reload::Cancel) {
        detach(next_module);
        assert(next_manager.references == 1);
    }
}

void tick(void*) {
    ++ticks;
    if (retire_at == RetireAt::Tick) {
        retire_during_hud();
    }
}

void set_ortho(void*, float, float, float, float) {
    if (retire_at == RetireAt::Setup) {
        retire_during_hud();
    }
}

RECT* get_rect(void*, RECT* rect) {
    *rect = {0, 0, 1920, 1080};
    return rect;
}

void no_op(void*) {
}
void bind_shader(Address, void*) {
}
void stock_cycle(void*, std::uint32_t, std::uint8_t, std::int32_t) {
}
std::int32_t inventory_current(void*, std::int32_t) {
    return 0;
}

Address preview_record_at(std::size_t index) {
    return address_of(preview_records.data() + index * preview_record_size);
}

Address prepare_preview(std::int32_t) {
    return 0;
}

void request_preview(std::int32_t object, std::int32_t key, std::uint8_t, float, float) {
    for (std::size_t i = 0; i < preview::count; ++i) {
        const auto address = preview_record_at(i);
        if (read<std::int32_t>(address + preview_object_offset) == 0) {
            write(address + preview_object_offset, object);
            write(address + preview_key_offset, key);
            return;
        }
    }
    assert(false);
}

Address image_base() {
    return address_of(GetModuleHandleW(nullptr));
}

template <class T> std::uint32_t image_offset(T* pointer) {
    Address address;
    if constexpr (std::is_function_v<T>) {
        address = function_address(pointer);
    } else {
        address = address_of(pointer);
    }
    const auto offset = address - image_base();
    assert(offset <= std::numeric_limits<std::uint32_t>::max());
    return static_cast<std::uint32_t>(offset);
}

KexDarkRvas fixture_rvas() {
    KexDarkRvas rvas{};
    rvas.wheel_vtable = Rva{image_offset(wheel_vtable.data())};
    rvas.stock_wheel_hud = {image_offset(stock_hud)};
    rvas.stock_wheel_transition = {image_offset(stock_transition)};
    rvas.hud_tick = {image_offset(tick)};
    rvas.wheel_cycle_binding = {image_offset(stock_cycle)};
    rvas.wheel_event = {image_offset(stock_event)};
    rvas.wheel_commit = {image_offset(stock_commit)};
    rvas.cycle_mode = {image_offset(&immediate_open)};
    rvas.inventory_vtable = Rva{image_offset(inventory_vtable.data())};
    rvas.inventory_current = {image_offset(inventory_current)};
    rvas.gameplay_input_vtable = Rva{image_offset(gameplay_vtable.data())};
    rvas.gamepad_update = {image_offset(no_op)};
    rvas.platform_input = Rva{image_offset(&empty_pointer)};
    rvas.inventory_command_cell = {image_offset(&inventory_receiver)};
    rvas.sim_time_scale = {image_offset(&sim_scale)};
    rvas.d3d11_context_vtable = Rva{image_offset(context_vtable.data())};
    rvas.white_texture = {image_offset(&white_texture)};
    rvas.ui_shader = {image_offset(&shader)};
    rvas.batch_vertex_count = rvas.batch_index_count = {image_offset(&empty_count)};
    rvas.batch_drawn_vertices = rvas.batch_drawn_indices = {image_offset(&empty_count)};
    rvas.set_ortho = {image_offset(set_ortho)};
    rvas.reset_raster_state = rvas.reset_draw_state = {image_offset(no_op)};
    rvas.preview_records = Rva{image_offset(preview_records.data())};
    rvas.current_dark_canvas = {image_offset(&white_texture)};
    rvas.prepare_preview_object = {image_offset(prepare_preview)};
    rvas.request_preview = {image_offset(request_preview)};
    return rvas;
}

void open_and_draw() {
    hud_visible = true;
    wheel.open = true;
    function_at<WheelAddresses::Hud*>(wheel_vtable[hud_index])(&wheel, context.data());
}

void test_preparation_falls_back_to_stock() {
    attach(manager, module);
    const int previous_stock_huds = stock_huds;
    const int previous_ticks = ticks;
    const int previous_polls = inventory_polls;
    const int previous_snapshots = opening_snapshots;

    white_texture = 0;
    open_and_draw();
    assert(stock_huds == previous_stock_huds + 1 && ticks == previous_ticks);
    assert(inventory_polls == previous_polls + 1 && opening_snapshots == previous_snapshots);
    white_texture = 1;

    inventory_state = InventoryState::Unavailable;
    open_and_draw();
    assert(stock_huds == previous_stock_huds + 2 && ticks == previous_ticks);

    inventory_state = InventoryState::Throws;
    open_and_draw();
    assert(stock_huds == previous_stock_huds + 3 && ticks == previous_ticks);
    assert(inventory_polls == previous_polls + 1 && opening_snapshots == previous_snapshots + 2);

    inventory_state = InventoryState::Empty;
    open_and_draw();
    assert(inventory_polls == previous_polls + 1 && opening_snapshots == previous_snapshots + 3);
    open_and_draw();
    assert(inventory_polls == previous_polls + 2 && opening_snapshots == previous_snapshots + 3);
    assert(stock_huds == previous_stock_huds + 5 && ticks == previous_ticks);

    inventory_state = InventoryState::Ready;
    detach(module);
    assert(manager.references == 1);
}

void test_forced_close(Reload requested) {
    const int previous_stock_huds = stock_huds;
    const int previous_stock_events = stock_events;
    attach(manager, module);
    retire_at = RetireAt::Setup;
    reload = requested;
    open_and_draw();
    assert(!wheel.open && stock_huds == previous_stock_huds + 1 && stock_events == previous_stock_events + 1);
    assert(stock_commits == 0 && ticks == 0 && manager.references == 1);
    if (requested == Reload::Keep) {
        assert(next_module && next_manager.references == 2);
        assert(wheel_vtable[hud_index] != function_address(stock_hud));
        detach(next_module);
    }
    assert(!next_module && next_manager.references == 1);
    assert(wheel_vtable[hud_index] == function_address(stock_hud));
    assert(wheel_vtable[commit_index] == function_address(stock_commit));
}

void test_preview_prefers_a_match_then_the_first_empty_record() {
    const auto engine = *KexDark::current();
    const auto original = *preview::Preview::make(1, 0, {0, 0, 32, 32}, false);
    auto replacement = original;
    replacement.object = 2;
    const auto first = preview_record_at(0) + preview_object_offset;
    const auto existing = preview_record_at(2);
    write(existing + preview_object_offset, original.object);
    write(existing + preview_key_offset, original.key);

    preview::Frame frame{engine};
    assert(frame.submit(original) == preview::NativePreview::Pending);
    assert(read<std::int32_t>(first) == 0);
    assert(read<std::int32_t>(existing + preview_object_offset) == original.object);
    assert(frame.submit(replacement) == preview::NativePreview::Pending);
    assert(read<std::int32_t>(first) == replacement.object);
    assert(read<std::int32_t>(existing + preview_object_offset) == 0);
}

}

namespace gamepad {

std::optional<KexDark> KexDark::current() noexcept {
    static const auto rvas = fixture_rvas();
    return KexDark{image_base(), rvas, {1, 1, 7314, 0}, ExeVariant::Gog};
}

bool KexDark::readable(Address start, std::size_t size) const noexcept {
    MEMORY_BASIC_INFORMATION region{};
    return start != base_ && VirtualQuery(reinterpret_cast<const void*>(start), &region, sizeof region) &&
           address_of(region.AllocationBase) == base_ && region.State == MEM_COMMIT &&
           size <= region.RegionSize - (start - address_of(region.BaseAddress));
}

void KexDark::execute(CommandEngine target, const char* command) const noexcept {
    assert(target == CommandEngine::Kex);
    sim_scale = std::string_view{command}.ends_with("0.5") ? 0.5f : 1.0f;
}

WheelAddresses WheelAddresses::resolve(KexDark engine) noexcept {
    const auto vtable = engine.address(engine.rvas().wheel_vtable);
    return {vtable + hud_index * sizeof(Address), engine.function(engine.rvas().stock_wheel_hud),
            vtable + transition_index * sizeof(Address),
            engine.function(engine.rvas().stock_wheel_transition)};
}

void debug_log(const char* message) noexcept {
    OutputDebugStringA(message);
}

namespace native_wheel {
bool is_open(const void* receiver) noexcept {
    return static_cast<const NativeWheel*>(receiver)->open;
}
bool hud_enabled(KexDark) noexcept {
    return hud_visible;
}
void enable_input(void*) noexcept {
}
bool uses_controller(const void*) noexcept {
    return false;
}
}

void InventoryService::poll_changes() {
    ++inventory_polls;
}

std::expected<WheelContents, const char*> InventoryService::opening_snapshot() {
    ++opening_snapshots;
    if (inventory_state == InventoryState::Empty) {
        return WheelContents{};
    }
    if (inventory_state == InventoryState::Unavailable) {
        return std::unexpected("Fixture inventory unavailable");
    }
    if (inventory_state == InventoryState::Throws) {
        throw std::bad_alloc{};
    }
    constexpr std::array<std::int32_t, 1> ids{1};
    assert(layout_.refresh(ids, InventoryReadMode::AllEntries, [](std::span<const std::int32_t>) {
        return std::vector<InventoryEntry>{{1, "Bow", {}, {}, InventoryKind::Weapon, {}, false}};
    }));
    return layout_.snapshot();
}

}

int main() {
    const auto sdl = LoadLibraryW(L".\\SDL3.dll");
    assert(sdl);

    std::array<Address, 13> manager_vtable{};
    manager_vtable[0] = function_address(manager_query);
    manager_vtable[1] = function_address(manager_add_ref);
    manager_vtable[2] = function_address(manager_release);
    manager_vtable[12] = function_address(get_service);
    manager.vtable = next_manager.vtable = manager_vtable.data();
    wheel_vtable[transition_index] = function_address(stock_transition);
    wheel_vtable[0x18 / sizeof(Address)] = function_address(stock_cycle);
    wheel_vtable[hud_index] = function_address(stock_hud);
    wheel_vtable[event_index] = function_address(stock_event);
    wheel_vtable[commit_index] = function_address(stock_commit);
    inventory_vtable[0x38 / sizeof(Address)] = function_address(inventory_current);
    gameplay_vtable[1] = function_address(no_op);
    context_vtable[0xd0 / sizeof(Address)] = function_address(get_rect);
    write(address_of(context.data()), address_of(context_vtable.data()));
    shader_vtable[0x28 / sizeof(Address)] = function_address(bind_shader);
    shader_vptr = address_of(shader_vtable.data());

    test_preparation_falls_back_to_stock();
    test_forced_close(Reload::Keep);
    test_forced_close(Reload::Cancel);

    attach(manager, module);
    retire_at = RetireAt::Tick;
    reload = Reload::None;
    reload_on_release = true;
    const auto previous_stock_huds = stock_huds;
    open_and_draw();
    assert(!module && next_module && manager.references == 1 && next_manager.references == 2);
    assert(ticks == 1 && stock_huds == previous_stock_huds && stock_commits == 0);
    assert(wheel_vtable[hud_index] != function_address(stock_hud));
    detach(next_module);
    assert(wheel_vtable[hud_index] == function_address(stock_hud));
    assert(wheel_vtable[commit_index] == function_address(stock_commit));
    assert(next_manager.references == 1);
    test_preview_prefers_a_match_then_the_first_empty_record();
    FreeLibrary(sdl);
}
