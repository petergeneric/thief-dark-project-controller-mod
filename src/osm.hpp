#pragma once

// Subset that I need of the Dark COM ABI.
// Remaster uses the Windows x64 ABI (64-bit pointers and vtable entries)
// IContainSys changed to move slots for StackCountProp, IterStart, IterNext, and IterEnd

#include "kex_dark.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace gamepad::dark {

inline constexpr GUID iid_unknown{0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

constexpr GUID iid(std::uint32_t first, std::uint16_t second, std::uint16_t third) noexcept {
    return {first, second, third, {0x83, 0x48, 0, 0xaa, 0, 0xa8, 0x2b, 0x51}};
}

struct IUnknown {
    static constexpr GUID id = iid_unknown;
};
struct IScriptMan {
    static constexpr GUID id = iid(0xcf0000cf, 0x7b4f, 0x129e);
};
struct IDebugService {
    static constexpr GUID id = iid(0xd70000d7, 0x7b57, 0x12a6);
    static constexpr std::size_t log_slot = 8;
};
struct IObjectService {
    static constexpr GUID id = iid(0xdf0000df, 0x7b5f, 0x12ae);
};
struct IObjectSystem {
    static constexpr GUID id = iid(0x90000090, 0x7b10, 0x125f);
};
struct IDataService {
    static constexpr GUID id = iid(0xa10001a0, 0x7c20, 0x136f);
};
struct IContainSys {
    static constexpr GUID id = iid(0x49000148, 0x7bc8, 0x1317);
};
struct IIntProperty {
    static constexpr GUID id = iid(0x7b00007b, 0x7afb, 0x124a);
};
struct IPropertyManager {
    static constexpr GUID id = iid(0x78000078, 0x7af8, 0x1247);
};
struct ILootProperty {
    static constexpr GUID id = iid(0x7f00017e, 0x7bfe, 0x134d);
};
struct ILabelProperty {
    static constexpr GUID id = iid(0x7c00007c, 0x7afc, 0x124b);
};
struct IMalloc;
struct ITraitManager {
    static constexpr GUID id = iid(0x8f00008f, 0x7b0f, 0x125e);
};

template <class Interface> class ComRef {
  public:
    ComRef() = default;
    static ComRef adopt(Interface* owned) noexcept { return ComRef{owned}; }
    static ComRef retain(Interface* borrowed) noexcept {
        if (borrowed) {
            method<RefCount>(address_of(borrowed), 1 * sizeof(Address))(borrowed);
        }
        return adopt(borrowed);
    }

    ~ComRef() { release(); }
    ComRef(const ComRef&) = delete;
    ComRef& operator=(const ComRef&) = delete;
    ComRef(ComRef&& other) noexcept : pointer_{std::exchange(other.pointer_, nullptr)} {}
    ComRef& operator=(ComRef&& other) noexcept {
        if (this != &other) {
            release();
            pointer_ = std::exchange(other.pointer_, nullptr);
        }
        return *this;
    }

    explicit operator bool() const noexcept { return pointer_ != nullptr; }
    Interface* get() const noexcept { return pointer_; }

    static ComRef query(void* receiver) noexcept {
        using QueryInterface = HRESULT(WINAPI*)(void*, const GUID*, void**);
        void* result{};
        if (!receiver ||
            method<QueryInterface>(address_of(receiver), 0)(receiver, &Interface::id, &result) < 0) {
            return {};
        }
        return adopt(static_cast<Interface*>(result));
    }

    template <class Other> ComRef<Other> query() const noexcept { return ComRef<Other>::query(pointer_); }

  private:
    using RefCount = ULONG(WINAPI*)(void*);

    explicit ComRef(Interface* owned) noexcept : pointer_{owned} {}
    void release() noexcept {
        if (pointer_) {
            method<RefCount>(address_of(pointer_), 2 * sizeof(Address))(pointer_);
        }
    }

    Interface* pointer_{};
};

using ObjectId = std::int32_t;

// (Wider but we only care about the first 4 fields)
struct ContainIter {
    std::int32_t done;
    std::int32_t contain_type;
    std::int32_t link;
    ObjectId object;
};
static_assert(sizeof(ContainIter) == 16 && offsetof(ContainIter, object) == 12);

using LootValues = std::array<std::int32_t, 4>;

namespace detail {

struct cScrStr {
    const char* buffer;
};
static_assert(sizeof(cScrStr) == 8 && alignof(cScrStr) == 8);

// The explicit function type fixes the native signature, including the receiver.
template <class Function, class Interface> Function slot(Interface* receiver, std::size_t index) noexcept {
    return method<Function>(address_of(receiver), index * sizeof(Address));
}

}

template <class Service> ComRef<Service> script_service(const ComRef<IScriptMan>& manager) noexcept {
    using GetService = IUnknown*(WINAPI*)(IScriptMan*, const GUID*);
    auto* self = manager.get();
    // GetService transfers one reference, including for its fallback object.
    const ComRef<IUnknown> unknown =
        ComRef<IUnknown>::adopt(detail::slot<GetService>(self, 12)(self, &Service::id));
    return unknown.query<Service>();
}

inline bool script_log(const ComRef<IDebugService>& service, const char* message) noexcept {
    if (!service) {
        return false;
    }
    using Text = const detail::cScrStr*;
    using Log = HRESULT(WINAPI*)(IDebugService*, Text, Text, Text, Text, Text, Text, Text, Text);
    const detail::cScrStr text{message};
    const detail::cScrStr empty{""};
    auto* self = service.get();
    return SUCCEEDED(detail::slot<Log>(self, IDebugService::log_slot)(self, &text, &empty, &empty, &empty,
                                                                      &empty, &empty, &empty, &empty));
}

template <class Property>
ComRef<Property> named_property(const ComRef<IPropertyManager>& manager, const char* name) noexcept {
    using GetPropertyNamed = IUnknown*(WINAPI*)(IPropertyManager*, const char*);
    auto* self = manager.get();
    // GetPropertyNamed transfers a reference to the caller.
    const ComRef<IUnknown> unknown =
        ComRef<IUnknown>::adopt(detail::slot<GetPropertyNamed>(self, 4)(self, name));
    return unknown.query<Property>();
}

inline ObjectId named_object(const ComRef<IObjectService>& service, const char* name) noexcept {
    using Named = ObjectId*(WINAPI*)(IObjectService*, ObjectId*, const char*);
    auto* self = service.get();
    ObjectId result{};
    detail::slot<Named>(self, 12)(self, &result, name);
    return result;
}

// Engine-owned name. Copy it before retaining the result.
inline const char* object_name(const ComRef<IObjectSystem>& objects, ObjectId object) noexcept {
    using GetName = const char*(WINAPI*)(IObjectSystem*, ObjectId);
    auto* self = objects.get();
    return self ? detail::slot<GetName>(self, 11)(self, object) : nullptr;
}

inline ObjectId archetype(const ComRef<ITraitManager>& traits, ObjectId object) noexcept {
    using GetArchetype = ObjectId(WINAPI*)(ITraitManager*, ObjectId);
    auto* self = traits.get();
    return self ? detail::slot<GetArchetype>(self, 6)(self, object) : 0;
}

inline bool has_donor(const ComRef<ITraitManager>& traits, ObjectId object, ObjectId donor) noexcept {
    using ObjHasDonor = std::int32_t(WINAPI*)(ITraitManager*, ObjectId, ObjectId);
    auto* self = traits.get();
    return self && detail::slot<ObjHasDonor>(self, 16)(self, object, donor) != 0;
}

inline ComRef<IIntProperty> stack_count_property(const ComRef<IContainSys>& contents) noexcept {
    using StackCountProp = IIntProperty*(WINAPI*)(IContainSys*);
    auto* self = contents.get();
    return ComRef<IIntProperty>::adopt(detail::slot<StackCountProp>(self, 23)(self));
}

inline ContainIter* begin_contents(const ComRef<IContainSys>& contents, ObjectId object) noexcept {
    using IterStart = ContainIter*(WINAPI*)(IContainSys*, ObjectId);
    auto* self = contents.get();
    return detail::slot<IterStart>(self, 24)(self, object);
}

inline bool next_content(const ComRef<IContainSys>& contents, ContainIter* iter) noexcept {
    using IterNext = std::int32_t(WINAPI*)(IContainSys*, ContainIter*);
    auto* self = contents.get();
    return detail::slot<IterNext>(self, 28)(self, iter) != 0;
}

inline void end_contents(const ComRef<IContainSys>& contents, ContainIter* iter) noexcept {
    using IterEnd = void(WINAPI*)(IContainSys*, ContainIter*);
    auto* self = contents.get();
    detail::slot<IterEnd>(self, 29)(self, iter);
}

inline std::optional<std::int32_t> integer(const ComRef<IIntProperty>& property, ObjectId object) noexcept {
    using Get = std::int32_t(WINAPI*)(IIntProperty*, ObjectId, std::int32_t*);
    auto* self = property.get();
    std::int32_t value{};
    if (self && detail::slot<Get>(self, 20)(self, object, &value)) {
        return value;
    }
    return std::nullopt;
}

// These lookups borrow their results from the engine.
inline const char* label(const ComRef<ILabelProperty>& property, ObjectId object) noexcept {
    using Get = std::int32_t(WINAPI*)(ILabelProperty*, ObjectId, const char**);
    auto* self = property.get();
    const char* value{};
    return self && detail::slot<Get>(self, 20)(self, object, &value) ? value : nullptr;
}

inline const LootValues* loot_values(const ComRef<ILootProperty>& property, ObjectId object) noexcept {
    using Get = std::int32_t(WINAPI*)(ILootProperty*, ObjectId, const LootValues**);
    auto* self = property.get();
    const LootValues* value{};
    return self && detail::slot<Get>(self, 20)(self, object, &value) ? value : nullptr;
}

class DataService {
  public:
    DataService(const ComRef<IScriptMan>& manager, const ComRef<IMalloc>& allocator) noexcept
        : allocator_{ComRef<IMalloc>::retain(allocator.get())},
          service_{manager && allocator_ ? script_service<IDataService>(manager) : ComRef<IDataService>{}} {}

    std::string object_string(ObjectId object, const char* table) const {
        if (!service_) {
            return {};
        }
        using detail::cScrStr;
        using GetObjString = cScrStr*(WINAPI*)(IDataService*, cScrStr * result, ObjectId, const char*);
        auto* self = service_.get();
        cScrStr result{};
        detail::slot<GetObjString>(self, 6)(self, &result, object, table);

        const auto free = [this](const char* buffer) noexcept {
            using Free = void(WINAPI*)(IMalloc*, void*);
            auto* allocator = allocator_.get();
            detail::slot<Free>(allocator, 5)(allocator, const_cast<char*>(buffer));
        };
        const std::unique_ptr<const char, decltype(free)> owned{result.buffer, free};
        return owned ? std::string{owned.get()} : std::string{};
    }

  private:
    ComRef<IMalloc> allocator_;
    ComRef<IDataService> service_;
};

}
