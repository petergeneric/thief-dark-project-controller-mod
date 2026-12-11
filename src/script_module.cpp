// IScriptModule derives from the kc-osm scaffold. See package/mods/gamepad/CREDITS.txt.

#include "osm.hpp"
#include "wheel_hook.hpp"

#include <atomic>
#include <memory>
#include <string>

namespace gamepad {
namespace {

constexpr GUID script_module_id = dark::iid(0xd40000d4, 0x7b54, 0x12a3);

class ScriptModule;
struct IScriptModule;
struct sScrClassDesc;
using tScrIter = void*;

struct IScriptModuleVtable {
    HRESULT(WINAPI* QueryInterface)(IScriptModule*, const GUID*, void**);
    ULONG(WINAPI* AddRef)(IScriptModule*);
    ULONG(WINAPI* Release)(IScriptModule*);
    const char*(WINAPI* GetName)(IScriptModule*);
    const sScrClassDesc*(WINAPI* GetFirstClass)(IScriptModule*, tScrIter*);
    const sScrClassDesc*(WINAPI* GetNextClass)(IScriptModule*, tScrIter*);
    void(WINAPI* EndClassIter)(IScriptModule*, tScrIter*);
};

// MSVC COM layout with an explicit vtable. The loader sees its interface prefix.
struct IScriptModule {
    const IScriptModuleVtable* vtable;
    ScriptModule* owner;
};
static_assert(offsetof(IScriptModule, vtable) == 0);
static_assert(offsetof(IScriptModuleVtable, GetName) == 3 * sizeof(Address));
static_assert(sizeof(IScriptModuleVtable) == 7 * sizeof(Address));

class ScriptModule {
  public:
    explicit ScriptModule(const char* name) : name_{name} {}
    ~ScriptModule() { stop(); }

    bool start(void* manager, void* allocator) {
        if (!attach_wheel_module(manager, allocator)) {
            return false;
        }
        active_.store(true, std::memory_order_release);
        return true;
    }

    void stop() noexcept {
        if (active_.exchange(false, std::memory_order_acq_rel)) {
            detach_wheel_module();
        }
    }

    IScriptModule* interface() noexcept { return &interface_; }

    static ScriptModule* owner(IScriptModule* interface) noexcept {
        return interface && interface->vtable == &vtable_ ? interface->owner : nullptr;
    }

  private:
    static HRESULT WINAPI query(IScriptModule* module, const GUID* id, void** result) noexcept {
        if (!result) {
            return E_POINTER;
        }
        *result = nullptr;
        if (!id) {
            return E_POINTER;
        }
        if (!IsEqualGUID(*id, script_module_id) && !IsEqualGUID(*id, dark::iid_unknown)) {
            return E_NOINTERFACE;
        }
        add_ref(module);
        *result = module;
        return S_OK;
    }

    static ULONG WINAPI add_ref(IScriptModule* module) noexcept {
        return module->owner->references_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    static ULONG WINAPI release(IScriptModule* module) noexcept {
        auto* owner = module->owner;
        const auto remaining = owner->references_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (remaining == 0) {
            delete owner;
        }
        return remaining;
    }

    static const char* WINAPI get_name(IScriptModule* module) noexcept {
        return module->owner->name_.c_str();
    }

    static const sScrClassDesc* WINAPI first_class(IScriptModule*, tScrIter* iterator) noexcept {
        if (iterator) {
            *iterator = nullptr;
        }
        return nullptr;
    }

    static const sScrClassDesc* WINAPI next_class(IScriptModule*, tScrIter*) noexcept { return nullptr; }
    static void WINAPI end_class_iter(IScriptModule*, tScrIter*) noexcept {}

    static constexpr IScriptModuleVtable vtable_{query,       add_ref,    release,       get_name,
                                                 first_class, next_class, end_class_iter};

    IScriptModule interface_{&vtable_, this};
    std::string name_;
    std::atomic<ULONG> references_{1};
    std::atomic<bool> active_{false};
};

}
}

// The Windows x64 loader passes five pointer arguments and expects a 32-bit status.
extern "C" __declspec(dllexport) std::int32_t WINAPI ScriptModuleInit(const char* basename,
                                                                      void* script_manager, void*,
                                                                      void* allocator,
                                                                      void** output) noexcept {
    if (!output) {
        return 0;
    }
    *output = nullptr;
    if (!basename) {
        return 0;
    }
    try {
        auto module = std::make_unique<gamepad::ScriptModule>(basename);
        if (!module->start(script_manager, allocator)) {
            return 0;
        }
        *output = module.release()->interface();
        gamepad::debug_log("[gamepad] Wheel script module initialised.");
        return 1;
    } catch (...) {
        gamepad::debug_log("[gamepad] Could not initialise the wheel script module.");
        return 0;
    }
}

// The loader retains its interface reference through Term and releases it later.
extern "C" __declspec(dllexport) void WINAPI ScriptModuleTerm(void* raw_module) noexcept {
    if (auto* module = gamepad::ScriptModule::owner(static_cast<gamepad::IScriptModule*>(raw_module))) {
        module->stop();
    }
}
