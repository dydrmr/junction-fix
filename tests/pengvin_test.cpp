// Exercise the real shared library with a minimal host and no game data.
#include <pengvin_mod.h>
#include <cassert>
#include <string>

extern "C" bool pengvin_mod_entry(const pengvin_host_api_t*, pengvin_mod_callbacks_t*) noexcept;

namespace {
int calls = 0, checks = 0;
std::string lastLog;
bool available = false;
}  // namespace

int main() {
    pengvin_host_api_t host{};
    pengvin_mod_callbacks_t cb{};
    host.size = sizeof(host);
    host.abi_version = 1;
    host.log = [](uintptr_t, pengvin_log_level_t, pengvin_utf8_t text) {
        lastLog.assign(reinterpret_cast<const char*>(text.data), text.len);
    };
    host.natives.on_script_thread = [] { return true; };
    host.natives.exists = [](uint64_t) {
        ++checks;
        return available;
    };
    host.natives.invoke = [](uint64_t, const uint64_t*, size_t, uint64_t* result, size_t cap) {
        ++calls;
        assert(cap >= 2);
        result[0] = result[1] = 0;  // zero timer, no player
        return true;
    };

    assert(!pengvin_mod_entry(nullptr, &cb));
    assert(!pengvin_mod_entry(&host, &cb));  // unsupported title
    host.title_timestamp = 1794606036;
    host.size = 8;
    assert(!pengvin_mod_entry(&host, &cb));
    host.size = sizeof(host);
    assert(pengvin_mod_entry(&host, &cb));
    assert(cb.tick && cb.shutdown);
    cb.tick(cb.user, 0, 0.0, false);
    assert(checks == 0 && calls == 0);
    cb.tick(cb.user, 1, 0.0, true);
    assert(checks > 0 && lastLog.find("Missing junction natives") != std::string::npos);
    available = true;
    cb.tick(cb.user, 2, 0.0, true);
    assert(calls == 0);  // disabled until reload
    cb.shutdown(cb.user);

    assert(pengvin_mod_entry(&host, &cb));
    cb.tick(cb.user, 0, 0.0, true);
    assert(calls == 2 && lastLog == "Junction Fix active");
    cb.tick(cb.user, 1, 0.0, false);
    assert(calls == 2);
    cb.shutdown(cb.user);
}
