#pragma once

#include "kex_dark.hpp"

#include <cstddef>
#include <span>
#include <type_traits>

namespace gamepad {

enum class Restore { Restored, NotOwned, Failed };

bool writable_memory(Address address, std::size_t size) noexcept;

class Slot {
  public:
    template <class F>
    static Slot for_callback(KexDark engine, DataRva<F*> slot, FunctionRva<F> original,
                             std::type_identity_t<F*> hook) noexcept {
        return for_callback(engine.address(slot), engine.function(original), hook);
    }

    template <class F>
    static Slot for_callback(KexDark engine, DataRva<F*> slot, std::nullptr_t,
                             std::type_identity_t<F*> hook) noexcept {
        return for_callback(engine.address(slot), static_cast<F*>(nullptr), hook);
    }

    template <class F>
    static Slot for_callback(KexDark engine, Rva vtable, std::size_t offset, FunctionRva<F> original,
                             std::type_identity_t<F*> hook) noexcept {
        return for_callback(engine.address(vtable) + offset, engine.function(original), hook);
    }

    template <class F>
        requires std::is_function_v<F>
    static Slot for_callback(Address slot, F* original, std::type_identity_t<F*> hook) noexcept {
        return {slot, original ? function_address(original) : 0, function_address(hook)};
    }

    Address address() const noexcept { return address_; }
    bool can_install() const noexcept;
    bool installed() const noexcept;
    bool install() const noexcept;
    Restore restore() const noexcept;
    static bool install_all(std::span<const Slot> slots) noexcept;
    static bool restore_all(std::span<const Slot> slots) noexcept;
    static bool mapped_in(KexDark engine, std::span<const Slot> slots) noexcept;

  private:
    Slot(Address address, Address original, Address hook) noexcept
        : address_{address}, original_{original}, hook_{hook} {}

    Address current() const noexcept;
    bool replace(Address expected, Address replacement) const noexcept;

    Address address_;
    Address original_;
    Address hook_;
};

}
