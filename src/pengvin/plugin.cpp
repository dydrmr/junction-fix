#include <pengvin_mod.h>

#include <array>
#include <cstring>
#include <memory>

#include "mod.h"

namespace {
constexpr uint32_t kTitleBuild = 1794606036;  // Xbox Series 1.0.2.1

struct Instance {
    const pengvin_host_api_t* host;
    Mod mod;
    bool checked = false;
    bool disabled = false;
};

// The native wrappers are synchronous. Bind them only for the current callback.
thread_local const pengvin_host_api_t* host = nullptr;
struct Scope {
    const pengvin_host_api_t* previous = host;
    explicit Scope(const pengvin_host_api_t* api) { host = api; }
    ~Scope() { host = previous; }
};

struct Call {
    uint64_t id;
    std::array<uint64_t, 32> args;
    size_t count;
    std::array<uint64_t, 16> result;
};
thread_local Call call;

void tick(uintptr_t user, uint32_t, double, bool ready) noexcept {
    auto& instance = *reinterpret_cast<Instance*>(user);
    if (!ready || instance.disabled) return;
    Scope scope(instance.host);
    try {
        if (!instance.checked) {
            const auto missing = game::missingNatives();
            if (!missing.empty()) {
                instance.disabled = true;
                modLog(("Missing junction natives:" + missing).c_str());
                return;
            }
            instance.checked = true;
            modLog("Junction Fix active");
        }
        instance.mod.frame();
    } catch (...) {
        instance.disabled = true;
        modLog("Junction Fix stopped after a frame error");
    }
}

void shutdown(uintptr_t user) noexcept {
    std::unique_ptr<Instance> instance(reinterpret_cast<Instance*>(user));
    Scope scope(instance->host);
    // A shutdown off the script thread cannot call natives. Holds expire in game.
    if (instance->checked && host->natives.on_script_thread()) {
        try {
            instance->mod.unload();
        } catch (...) {
            modLog("Junction Fix could not release the light during shutdown");
        }
    }
}
}  // namespace

void modLog(const char* text) {
    host->log(host->ctx, PENGVIN_LOG_INFO, {reinterpret_cast<const uint8_t*>(text), std::strlen(text)});
}

bool nativeExists(uint64_t id) { return host->natives.exists(id); }

void nativeInit(uint64_t id) {
    call.id = id;
    call.count = 0;
}

void nativePush64(uint64_t value) {
    if (call.count < call.args.size()) call.args[call.count] = value;
    ++call.count;
}

uint64_t* nativeCall() {
    call.result.fill(0);
    if (call.count > call.args.size() ||
        !host->natives.invoke(call.id, call.args.data(), call.count, call.result.data(), call.result.size()))
        call.result.fill(0);
    return call.result.data();
}

extern "C" __attribute__((visibility("default")))
bool pengvin_mod_entry(const pengvin_host_api_t* api, pengvin_mod_callbacks_t* callbacks) noexcept {
    if (!api || !callbacks || api->abi_version != 1 || api->size < sizeof(*api) ||
        api->title_timestamp != kTitleBuild || !api->log || !api->natives.exists ||
        !api->natives.invoke || !api->natives.on_script_thread) return false;
    try {
        auto instance = std::make_unique<Instance>();
        instance->host = api;
        *callbacks = {};
        callbacks->size = sizeof(*callbacks);
        callbacks->user = reinterpret_cast<uintptr_t>(instance.release());
        callbacks->tick = tick;
        callbacks->shutdown = shutdown;
        return true;
    } catch (...) {
        return false;
    }
}
