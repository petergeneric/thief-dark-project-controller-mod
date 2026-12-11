#include "kex_dark_rvas.hpp"
#include "kex_hook.hpp"

#include <array>
#include <cassert>
#include <memory>
#include <type_traits>

namespace {

using namespace gamepad;

template <class R>
concept CanReadRva = requires(KexDark engine, R rva) { engine.get(rva); };

template <class R>
concept CanResolveFunction = requires(KexDark engine, R rva) { engine.function(rva); };

template <class R, class T>
concept CanWriteRva = requires(KexDark engine, R rva, T value) { engine.set(rva, value); };

template <class S, class F, class H>
concept CanMakeCallbackSlot = requires(KexDark engine, S slot, F original, H hook) {
    Slot::for_callback(engine, slot, original, hook);
};

template <class F, class H>
concept CanMakeVtableSlot = requires(KexDark engine, Rva vtable, F original, H hook) {
    Slot::for_callback(engine, vtable, 0, original, hook);
};

template <class F, class H>
concept CanMakeRuntimeSlot =
    requires(Address address, F original, H hook) { Slot::for_callback(address, original, hook); };

using CycleMode = decltype(KexDarkRvas::cycle_mode);
using Submit = decltype(KexDarkRvas::submit);
using SubmitSlot = decltype(KexDarkRvas::submit_slot);
using DrawQueuedModel = decltype(KexDarkRvas::draw_queued_model);
using Hud = decltype(KexDarkRvas::stock_wheel_hud);
using LegacyFilterSlot = decltype(KexDarkRvas::legacy_filter);

static_assert(CanReadRva<CycleMode> && CanReadRva<SubmitSlot>);
static_assert(!CanReadRva<Submit> && !CanReadRva<Rva>);
static_assert(CanResolveFunction<Submit>);
static_assert(!CanResolveFunction<SubmitSlot> && !CanResolveFunction<CycleMode> && !CanResolveFunction<Rva>);
static_assert(CanWriteRva<CycleMode, std::uint8_t> && !CanWriteRva<CycleMode, std::uint32_t>);

static_assert(CanMakeCallbackSlot<SubmitSlot, Submit, KexDarkRvas::SubmitModel*>);
static_assert(!CanMakeCallbackSlot<SubmitSlot, Submit, KexDarkRvas::DrawQueuedModel*>);
static_assert(!CanMakeCallbackSlot<SubmitSlot, DrawQueuedModel, KexDarkRvas::DrawQueuedModel*>);
static_assert(CanMakeCallbackSlot<LegacyFilterSlot, std::nullptr_t, bool (*)(const std::uint8_t*)>);
static_assert(!CanMakeCallbackSlot<LegacyFilterSlot, std::nullptr_t, WheelAddresses::Hud*>);
static_assert(CanMakeVtableSlot<Hud, WheelAddresses::Hud*>);
static_assert(!CanMakeVtableSlot<Hud, WheelAddresses::Transition*>);
static_assert(CanMakeRuntimeSlot<WheelAddresses::Hud*, WheelAddresses::Hud*>);
static_assert(!CanMakeRuntimeSlot<WheelAddresses::Hud*, WheelAddresses::Transition*>);
static_assert(!std::is_constructible_v<Slot, Address, Address, Address>);

void stock_callback() {
}
void replacement_callback() {
}
void other_callback() {
}

using Callback = void (*)();
constexpr Callback stock = stock_callback;
constexpr Callback replacement = replacement_callback;
constexpr Callback other = other_callback;

Slot callback_slot(Callback& value) {
    return Slot::for_callback(address_of(&value), stock, replacement);
}

void conflicting_callback_is_left_alone() {
    auto value = other;
    const auto slot = callback_slot(value);
    assert(!slot.can_install());
    assert(!slot.install());
    assert(slot.restore() == Restore::NotOwned);
    assert(value == other);
}

void rollback_restores_modified_slots_and_keeps_conflict() {
    std::array values{stock, other, stock};
    const std::array slots{callback_slot(values[0]), callback_slot(values[1]), callback_slot(values[2])};
    assert(!Slot::install_all(slots));
    assert((values == std::array{stock, other, stock}));
}

void restore_preserves_callback_replaced_by_another_owner() {
    std::array values{stock, stock};
    const std::array slots{callback_slot(values[0]), callback_slot(values[1])};
    assert(Slot::install_all(slots));
    assert((values == std::array{replacement, replacement}));

    values[1] = other;
    assert(Slot::restore_all(slots));
    assert((values == std::array{stock, other}));
}

void install_and_restore_keep_the_page_read_only() {
    const auto release = [](void* memory) { VirtualFree(memory, 0, MEM_RELEASE); };
    const std::unique_ptr<void, decltype(release)> memory{
        VirtualAlloc(nullptr, sizeof(Callback), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE), release};
    assert(memory);
    auto* value = std::construct_at(static_cast<Callback*>(memory.get()), stock);
    DWORD previous{};
    assert(VirtualProtect(value, sizeof *value, PAGE_READONLY, &previous));
    const auto read_only = [value] {
        MEMORY_BASIC_INFORMATION page{};
        return VirtualQuery(value, &page, sizeof page) && page.Protect == PAGE_READONLY;
    };

    const auto slot = callback_slot(*value);
    assert(slot.install());
    assert(slot.installed() && *value == replacement && read_only());
    assert(slot.restore() == Restore::Restored);
    assert(!slot.installed() && *value == stock && read_only());
}

}

int main() {
    conflicting_callback_is_left_alone();
    rollback_restores_modified_slots_and_keeps_conflict();
    restore_preserves_callback_replaced_by_another_owner();
    install_and_restore_keep_the_page_read_only();
}
