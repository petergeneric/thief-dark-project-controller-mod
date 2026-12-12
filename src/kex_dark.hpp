#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <type_traits>
#include <utility>

namespace gamepad {

using Address = std::uintptr_t;

static_assert(sizeof(Address) == 8, "KexDark bindings require Windows x64");

// RVAs are byte offsets from the loaded executable's PE image base.
// Plain RVAs are used only for checks and address arithmetic.
enum class Rva : std::uint32_t {};

template <class T>
    requires std::is_trivially_copyable_v<T> && std::is_same_v<T, std::decay_t<T>>
struct DataRva {
    std::uint32_t offset;
};

template <class Signature>
    requires std::is_function_v<Signature>
struct FunctionRva {
    std::uint32_t offset;
};

struct KexDarkRvas;

enum class CommandEngine { Kex, Dark };
enum class ExeVariant { Gog, Steam };

struct FileVersion {
    std::uint16_t major;
    std::uint16_t minor;
    std::uint16_t build;
    std::uint16_t revision;
    bool operator==(const FileVersion&) const noexcept = default;
};

// Native fields below are accessed after validating the executable

inline Address address_of(const void* pointer) noexcept {
    return reinterpret_cast<Address>(pointer);
}

template <class T>
    requires std::is_trivially_copyable_v<T>
T read(Address address) noexcept {
    T value{};
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof value);
    return value;
}

template <class T>
    requires std::is_trivially_copyable_v<T>
void write(Address address, const T& value) noexcept {
    std::memcpy(reinterpret_cast<void*>(address), &value, sizeof value);
}

template <class Function> Function function_at(Address address) noexcept {
    return reinterpret_cast<Function>(address);
}

template <class Function> Address function_address(Function* function) noexcept {
    return reinterpret_cast<Address>(function);
}

template <class Function> Function method(Address receiver, std::size_t offset) noexcept {
    return function_at<Function>(read<Address>(read<Address>(receiver) + offset));
}

#ifndef NDEBUG
void debug_log(const char* message) noexcept;
#else
inline void debug_log(const char*) noexcept {
}
#endif

class KexDark {
  public:
    static std::optional<KexDark> current() noexcept;
    static std::optional<KexDark> identify(HMODULE module) noexcept;

    Address base() const noexcept { return base_; }
    const KexDarkRvas& rvas() const noexcept { return *rvas_; }
    FileVersion version() const noexcept { return version_; }
    ExeVariant store() const noexcept { return store_; }
    bool readable(Address start, std::size_t size) const noexcept;
    void execute(CommandEngine target, const char* command) const noexcept;
    Address address(Rva rva) const noexcept { return base_ + std::to_underlying(rva); }
    template <class T> Address address(DataRva<T> rva) const noexcept { return address(Rva{rva.offset}); }
    template <class F> Address address(FunctionRva<F> rva) const noexcept { return address(Rva{rva.offset}); }

    template <class T> T get(DataRva<T> rva) const noexcept { return read<T>(address(rva)); }
    template <class T> void set(DataRva<T> rva, const T& value) const noexcept { write(address(rva), value); }
    template <class F> F* function(FunctionRva<F> rva) const noexcept {
        return function_at<F*>(address(rva));
    }

  private:
    KexDark(Address base, const KexDarkRvas& rvas, FileVersion version, ExeVariant store) noexcept
        : base_{base}, rvas_{&rvas}, version_{version}, store_{store} {}
    Address base_;
    const KexDarkRvas* rvas_;
    FileVersion version_;
    ExeVariant store_;
};

struct WheelAddresses {
    using Hud = void(void*, void*);
    using Transition = void(void*, std::uint32_t, std::uint32_t);

    Address hud_slot;
    Hud* stock_hud;
    Address transition_slot;
    Transition* stock_transition;
    static WheelAddresses resolve(KexDark engine) noexcept;
};

inline constexpr std::uint32_t wheel_closed = 3;

namespace native_wheel {

bool is_open(const void* wheel) noexcept;
bool hud_enabled(KexDark engine) noexcept;
void enable_input(void* wheel) noexcept;
bool uses_controller(const void* wheel) noexcept;

}

}
