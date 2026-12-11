#include "kex_hook.hpp"
#include "native_mutex.hpp"

#include <algorithm>
#include <mutex>
#include <ranges>

namespace gamepad {
namespace {

NativeMutex protection_lock;

bool compare_exchange_pointer(Address address, Address expected, Address replacement) noexcept {
    const auto old = InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(address),
                                                       reinterpret_cast<void*>(replacement),
                                                       reinterpret_cast<void*>(expected));
    return address_of(old) == expected;
}

}

bool writable_memory(Address address, std::size_t size) noexcept {
    MEMORY_BASIC_INFORMATION region{};
    return VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof region) &&
           region.State == MEM_COMMIT && region.Protect == PAGE_READWRITE &&
           size <= region.RegionSize - (address - address_of(region.BaseAddress));
}

Address Slot::current() const noexcept {
    // An aligned x64 pointer load is atomic, including on a read-only vtable page.
    return *reinterpret_cast<const volatile Address*>(address_);
}

bool Slot::can_install() const noexcept {
    const auto value = current();
    return value == original_ || value == hook_;
}

bool Slot::installed() const noexcept {
    return current() == hook_;
}

bool Slot::replace(Address expected, Address replacement) const noexcept {
    const std::lock_guard lock{protection_lock};
    if (current() != expected) {
        return false;
    }
    if (writable_memory(address_, sizeof(Address))) {
        return compare_exchange_pointer(address_, expected, replacement);
    }
    auto* pointer = reinterpret_cast<void*>(address_);
    DWORD previous{};
    if (!VirtualProtect(pointer, sizeof(Address), PAGE_READWRITE, &previous)) {
        return false;
    }
    const bool replaced = compare_exchange_pointer(address_, expected, replacement);
    DWORD ignored{};
    if (!VirtualProtect(pointer, sizeof(Address), previous, &ignored)) {
        debug_log("[gamepad] Could not restore protection on a callback slot page.");
    }
    return replaced;
}

bool Slot::install() const noexcept {
    return installed() || replace(original_, hook_);
}

Restore Slot::restore() const noexcept {
    if (!installed()) {
        return Restore::NotOwned;
    }
    if (replace(hook_, original_)) {
        return Restore::Restored;
    }
    return installed() ? Restore::Failed : Restore::NotOwned;
}

bool Slot::install_all(std::span<const Slot> slots) noexcept {
    for (const auto& slot : slots) {
        if (!slot.install()) {
            if (!restore_all(slots)) {
                debug_log("[gamepad] Could not restore all callback slots after installation failed.");
            }
            return false;
        }
    }
    return true;
}

bool Slot::restore_all(std::span<const Slot> slots) noexcept {
    bool restored = true;
    for (const auto& slot : slots | std::views::reverse) {
        restored &= slot.restore() != Restore::Failed;
    }
    return restored;
}

bool Slot::mapped_in(KexDark engine, std::span<const Slot> slots) noexcept {
    return std::ranges::all_of(slots, [engine](const Slot& slot) {
        return slot.address_ % alignof(Address) == 0 && engine.readable(slot.address_, sizeof(Address));
    });
}

}
