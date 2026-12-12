#include "kex_dark.hpp"

#include "kex_dark_builds.hpp"

#include <algorithm>
#include <array>
#include <span>

namespace gamepad {
namespace {

using Bytes = std::span<const std::uint8_t>;

template <class T> std::optional<T> value_at(Bytes bytes, std::size_t offset) noexcept {
    if (offset > bytes.size() || sizeof(T) > bytes.size() - offset) {
        return std::nullopt;
    }
    T result{};
    std::memcpy(&result, bytes.data() + offset, sizeof result);
    return result;
}

std::optional<FileVersion> read_file_version(HMODULE module) noexcept {
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16));
    if (!resource) {
        return std::nullopt;
    }
    const auto handle = LoadResource(module, resource);
    if (!handle) {
        return std::nullopt;
    }
    const auto* data = static_cast<const std::uint8_t*>(LockResource(handle));
    if (!data) {
        return std::nullopt;
    }
    const Bytes bytes{data, SizeofResource(module, resource)};
    constexpr char16_t root_key[] = u"VS_VERSION_INFO";
    constexpr auto key_start = 3 * sizeof(std::uint16_t);
    constexpr auto start = (key_start + sizeof(root_key) + 3) & ~std::size_t{3};
    const auto length = value_at<std::uint16_t>(bytes, 0).value_or(0);
    const auto size = value_at<std::uint16_t>(bytes, 2).value_or(0);
    const auto type = value_at<std::uint16_t>(bytes, 4);
    const auto key = value_at<std::array<char16_t, std::size(root_key)>>(bytes, key_start);
    if (length > bytes.size() || length < start || size < sizeof(VS_FIXEDFILEINFO) || size > length - start ||
        type != 0 || !key || !std::ranges::equal(*key, root_key)) {
        return std::nullopt;
    }
    const auto fixed = value_at<VS_FIXEDFILEINFO>(bytes, start);
    if (!fixed || fixed->dwSignature != 0xfeef04bd) {
        return std::nullopt;
    }
    return FileVersion{HIWORD(fixed->dwFileVersionMS), LOWORD(fixed->dwFileVersionMS),
                       HIWORD(fixed->dwFileVersionLS), LOWORD(fixed->dwFileVersionLS)};
}

// The loader supplies image layout for the running executable and for verifier fixtures.
Bytes mapped_bytes(Address base, Address start, std::size_t limit) noexcept {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void*>(start), &region, sizeof region) ||
        address_of(region.AllocationBase) != base || region.State != MEM_COMMIT ||
        (region.Protect & (PAGE_GUARD | PAGE_NOACCESS | PAGE_EXECUTE))) {
        return {};
    }
    const auto available = region.RegionSize - (start - address_of(region.BaseAddress));
    return {reinterpret_cast<const std::uint8_t*>(start), std::min(limit, available)};
}

std::optional<IMAGE_OPTIONAL_HEADER64> read_optional_header(Address base) noexcept {
    const auto headers = mapped_bytes(base, base, 4096);
    const auto dos = value_at<IMAGE_DOS_HEADER>(headers, 0);
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0) {
        return std::nullopt;
    }
    const auto nt_offset = static_cast<std::size_t>(dos->e_lfanew);
    const auto nt = value_at<IMAGE_NT_HEADERS64>(headers, nt_offset);
    if (!nt || nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt->FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER64) ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {
        return std::nullopt;
    }
    return nt->OptionalHeader;
}

std::optional<ExeVariant> store_from_imports(Address base, const IMAGE_OPTIONAL_HEADER64& header) noexcept {
    const auto image_size = header.SizeOfImage;
    const auto imports = header.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress || imports.VirtualAddress >= image_size ||
        imports.Size > image_size - imports.VirtualAddress) {
        return std::nullopt;
    }
    const auto table = mapped_bytes(base, base + imports.VirtualAddress, imports.Size);
    bool gog = false;
    bool steam = false;
    for (std::size_t offset = 0; const auto entry = value_at<IMAGE_IMPORT_DESCRIPTOR>(table, offset);
         offset += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        if (!entry->Name) {
            if (gog != steam) {
                return gog ? ExeVariant::Gog : ExeVariant::Steam;
            }
            break;
        }
        if (entry->Name >= image_size) {
            break;
        }
        const auto name = mapped_bytes(base, base + entry->Name, image_size - entry->Name);
        if (name.empty() || !std::memchr(name.data(), 0, name.size())) {
            break;
        }
        const auto* dll = reinterpret_cast<const char*>(name.data());
        gog |= _stricmp(dll, "Galaxy64.dll") == 0;
        steam |= _stricmp(dll, "steam_api64.dll") == 0;
    }
    return std::nullopt;
}

constexpr std::size_t hud_slot_offset = 0x20;
constexpr std::size_t transition_slot_offset = 0x10;
constexpr std::size_t input_enabled_offset = 0x08;
constexpr std::size_t state_offset = 0x238;
constexpr std::size_t controller_mode_offset = 0x268;
constexpr std::uint8_t hud_enabled_bit = 0x40;

}

#ifndef NDEBUG
void debug_log(const char* message) noexcept {
    OutputDebugStringA(message);
    OutputDebugStringA("\n");
}
#endif

std::optional<KexDark> KexDark::current() noexcept {
    if (const auto engine = identify(GetModuleHandleW(nullptr))) {
        return engine;
    }
    debug_log("[gamepad] Unsupported executable. Bailing.");
    return std::nullopt;
}

std::optional<KexDark> KexDark::identify(HMODULE module) noexcept {
    const auto version = module ? read_file_version(module) : std::nullopt;
    if (!version) {
        return std::nullopt;
    }
    // LOAD_LIBRARY_AS_IMAGE_RESOURCE tags the handle with bit 1.
    const auto base = address_of(module) & ~Address{2};
    const auto header = read_optional_header(base);
    if (!header) {
        return std::nullopt;
    }
    const auto store = store_from_imports(base, *header);
    if (!store) {
        return std::nullopt;
    }
    for (const auto& build : kex_dark_builds::supported_builds) {
        if (build.version == *version && build.store == *store) {
            return KexDark{base, build.rvas, *version, *store};
        }
    }
    return std::nullopt;
}

bool KexDark::readable(Address start, std::size_t size) const noexcept {
    return mapped_bytes(base_, start, size).size() == size;
}

void KexDark::execute(CommandEngine target, const char* command) const noexcept {
    if (target == CommandEngine::Dark) {
        function(rvas().dark_execute)(command);
        return;
    }
    // The RmlUI binding executes synchronously with flags zero and no output sink.
    // This function uses the global command system and ignores RCX and R9.
    function(rvas().kex_execute)(nullptr, command, 0, nullptr, nullptr);
}

WheelAddresses WheelAddresses::resolve(KexDark engine) noexcept {
    const auto& rvas = engine.rvas();
    const auto vtable = engine.address(rvas.wheel_vtable);
    return {vtable + hud_slot_offset, engine.function(rvas.stock_wheel_hud), vtable + transition_slot_offset,
            engine.function(rvas.stock_wheel_transition)};
}

namespace native_wheel {

bool is_open(const void* wheel) noexcept {
    return wheel && read<std::uint32_t>(address_of(wheel) + state_offset) != wheel_closed;
}

bool hud_enabled(KexDark engine) noexcept {
    const auto flags = engine.get(engine.rvas().hud_flags_pointer);
    return flags && (read<std::uint8_t>(flags) & hud_enabled_bit);
}

void enable_input(void* wheel) noexcept {
    write(address_of(wheel) + input_enabled_offset, std::uint8_t{1});
}

bool uses_controller(const void* wheel) noexcept {
    return wheel && read<std::uint8_t>(address_of(wheel) + controller_mode_offset) != 0;
}

}

}
