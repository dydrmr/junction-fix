#include "vicehook/game.h"

#include <algorithm>
#include <cstring>
#include <mutex>

#include "natives.h"

// The junction natives have no names in ViceHook. What they do is from github.com/ragetools/vi-natives, and how a node's
// data is laid out is from the Wait Your Turn mod. All of them were seen working in the game.
namespace {
constexpr uint64_t kJunctionAt = 0x59B3347D71B7FBF2;     // (coords, int* id) -> bool
constexpr uint64_t kNodeAt = 0x9504A68AF6E55DAB;         // (id, coords) -> the node within 30 m, or -1
constexpr uint64_t kNodeInfo = 0xC20997AF2658F6AD;       // (id, node, 0x40 bytes*) -> bool
constexpr uint64_t kPhasesAt = 0x1BB5DAAD21AA23D1;       // (coords) -> int
constexpr uint64_t kClearOverride = 0xC49EC99CF953A24B;  // (id)
constexpr uint64_t kHoldGreen = 0xC8F712EF944356CC;      // (id, coords, ms) -> bool
constexpr uint64_t kHideModel = 0x04C3BBD9F967B74C;      // CREATE_MODEL_HIDE (coords, radius, model, bool, bool)
constexpr uint64_t kShowModel = 0x8909DEC5C0C7567A;      // REMOVE_MODEL_HIDE (coords, radius, model, bool)
constexpr uint64_t kEntityModel = 0x6DEF2C9A2589560C;    // GET_ENTITY_MODEL: the whole key, natives.h has half of it

// Everything a script can do to a junction's lights
constexpr std::pair<uint64_t, const char*> kLightCalls[] = {
    {kClearOverride, "clear"}, {kHoldGreen, "hold green"}, {0x257073C642C90323, "hold red"},
    {0x921B8B8F86AFFA74, "all red"}, {0x376812AF05A97A81, "stop all"},
};

Vector3 toGame(const Vec& v) { return {v.x, v.y, v.z}; }
Vec fromGame(const Vector3& v) { return {v.x, v.y, v.z}; }
constexpr float kDegrees = 57.29578f;
}  // namespace

namespace game {

std::string missingNatives() {
    std::string missing;
    for (const uint64_t id : {kJunctionAt, kNodeAt, kNodeInfo, kPhasesAt, kClearOverride, kHoldGreen})
        if (!nativeExists(id)) missing += format(" 0x%016llX", static_cast<unsigned long long>(id));
    return missing;
}

int timeMs() { return MISC::GET_GAME_TIMER(); }

bool playerPosition(Vec* at) {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid()) return false;
    *at = fromGame(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    return true;
}

bool nodeAt(const Vec& at, int* junction, int* node) {
    alignas(16) int id[8] = {};  // more room than the game needs
    if (!vh::invoke<bool>(kJunctionAt, toGame(at), reinterpret_cast<Any>(id))) return false;
    const int number = vh::invoke<int>(kNodeAt, id[0], toGame(at));
    if (number < 0 || number >= 64) return false;
    *junction = id[0];
    *node = number;
    return true;
}

int phasesAt(const Vec& at) { return vh::invoke<int>(kPhasesAt, toGame(at)); }

bool readNode(int junction, int node, junction::Reading* out) {
    alignas(16) uint32_t info[64] = {};
    if (!vh::invoke<bool>(kNodeInfo, junction, node, reinterpret_cast<Any>(info))) return false;
    std::memcpy(&out->pos, info, 12);
    std::memcpy(&out->heading, info + 4, 4);
    std::memcpy(&out->count, info + 6, 4);
    std::memcpy(&out->light, info + 12, 4);
    std::memcpy(&out->seconds, info + 13, 4);
    return true;
}

void clearForcedLight(int junction) { vh::invoke<void>(kClearOverride, junction); }
bool holdGreen(int junction, const Vec& at, int ms) { return vh::invoke<bool>(kHoldGreen, junction, toGame(at), ms); }

void wakeCarAt(const Vec& at) { VEHICLE::GET_CLOSEST_VEHICLE(toGame(at), 3.0f, 0, 70); }

std::string standingCars(const junction::Junction& j, float radius) {
    Entity cars[64];
    const Vector3 middle = toGame(j.at);
    const int found = std::clamp(worldGetNear(VH_WORLD_VEHICLES, &middle, radius, cars, 64), 0, 64);
    std::string text;
    int standing = 0;
    for (int i = 0; i < found; ++i) {
        if (ENTITY::GET_ENTITY_SPEED(cars[i]) >= 0.5f) continue;
        const Vec at = fromGame(ENTITY::GET_ENTITY_COORDS(cars[i], TRUE));
        const junction::Node* nearest = nullptr;
        for (const auto& [number, n] : j.nodes)
            if (!nearest || distance(n.pos, at) < distance(nearest->pos, at)) nearest = &n;
        if (!nearest) continue;
        ++standing;
        text += format(" | %s at %.0f, %.0f, node %d %.0f m%s",
                       VEHICLE::GET_DRIVER_OF_VEHICLE(cars[i]).valid() ? "driven" : "EMPTY", at.x, at.y, nearest->number,
                       distance(nearest->pos, at),
                       VEHICLE::IS_VEHICLE_STOPPED_AT_TRAFFIC_LIGHTS(cars[i]) ? ", held at light" : "");
    }
    return format("%d stand still", standing) + text;
}

// A world object has no script handle until something asks for it, so a ray goes from the camera to the pole.
void findProp(Prop& prop) {
    if (prop.entity.valid() && ENTITY::DOES_ENTITY_EXIST(prop.entity)) return;
    prop.entity = {};
    const Vector3 from = CAM::GET_GAMEPLAY_CAM_COORD();
    const Vec pole = {prop.pos.x, prop.pos.y, prop.pos.z + 1.5f};
    const Vector3 past = {pole.x + (pole.x - from.x) * 0.1f, pole.y + (pole.y - from.y) * 0.1f,
                          pole.z + (pole.z - from.z) * 0.1f};
    VhRayHit hit{};
    raycast(&from, &past, VH_RAY_ALL, PLAYER::PLAYER_PED_ID(), VH_RAY_GLASS_STOPS, &hit);
    Entity objects[16];
    const Vector3 at = toGame(prop.pos);
    const int found = std::clamp(worldGetNear(VH_WORLD_OBJECTS, &at, 2, objects, 16), 0, 16);
    for (int i = 0; i < found; ++i) {
        if (vh::invoke<uint64_t>(kEntityModel, objects[i]) != prop.key) continue;
        prop.entity = objects[i];
        prop.heading = ENTITY::GET_ENTITY_HEADING(objects[i]) * kDegrees;
        return;
    }
}

namespace {

struct GameMemory : Probe::Memory {
    bool read(uint64_t address, void* out, size_t size) override {
        return memRead(reinterpret_cast<const void*>(address), out, size) != FALSE;  // doesn't crash on a bad address
    }
    bool isCode(uint64_t address) override {
        static size_t size = 0;
        static const uint64_t start = reinterpret_cast<uint64_t>(getGameImage(&size));
        return address >= start && address < start + size;
    }
};

// The game's list of all objects, laid out as ViceHook's worldGetAll reads it
struct Pool {
    uint64_t storage;
    uint32_t stride, capacity, used, reserved;
    uint64_t pages, freeHead, slots;
    uint32_t mask, pad;
};
constexpr size_t kTypeAt = 0x30, kPlaceAt = 0x70, kIdAt = 0x9C, kOverrideAt = 0xB0;
constexpr uint8_t kObjectType = 4;

Vec placeOf(const uint8_t* object) {
    struct { float x, y, z; int16_t cellX, cellY; } p;  // metres within a cell of 32 m
    std::memcpy(&p, object + kPlaceAt, sizeof(p));
    return {p.x + 32.0f * p.cellX, p.y + 32.0f * p.cellY, p.z};
}

struct Found { uint64_t address; float distance; };

// The objects within a meter of PLACE, the nearest first. A light can have more than one.
std::vector<Found> objectsAt(const Vec& place, size_t* size, const Log& log) {
    std::vector<Found> found;
    uint64_t header = 0;
    Pool pool{};
    void* const global = gameFn("world.pool.objects");
    if (!global || !memRead(global, &header, 8) || !header || !memRead(reinterpret_cast<void*>(header), &pool, sizeof(pool)) ||
        pool.stride < 0x100 || pool.stride > 0x4000 || !pool.capacity || pool.capacity > 65536 || !pool.mask) {
        log("PROBE the list of objects can't be read");
        return found;
    }
    std::vector<uint32_t> flags(pool.capacity);
    if (!memRead(reinterpret_cast<void*>(pool.slots), flags.data(), flags.size() * 4)) return found;
    constexpr uint32_t kAtOnce = 64;
    std::vector<uint8_t> part(static_cast<size_t>(pool.stride) * kAtOnce);
    for (uint32_t from = 0; from < pool.capacity; from += kAtOnce) {
        const uint32_t count = std::min(kAtOnce, pool.capacity - from);
        const uint64_t at = pool.storage + static_cast<uint64_t>(from) * pool.stride;
        if (!memRead(reinterpret_cast<void*>(at), part.data(), static_cast<size_t>(count) * pool.stride)) continue;
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* const object = part.data() + static_cast<size_t>(i) * pool.stride;
            if ((flags[from + i] & pool.mask) != pool.mask || object[kTypeAt] != kObjectType) continue;
            const Vec is = placeOf(object);
            const float d = distance(is, place);
            if (!(d < 1.0f)) continue;
            uint32_t flagsAt;
            std::memcpy(&flagsAt, object + kOverrideAt, 4);
            log(format("PROBE object at %.2f, %.2f, %.2f, %.2f m from the light, light override %u", is.x, is.y, is.z, d,
                       flagsAt >> 16 & 3));
            found.push_back({at + static_cast<uint64_t>(i) * pool.stride, d});
        }
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.distance < b.distance; });
    *size = std::min<size_t>(pool.stride, 0x1000);
    return found;
}

// An object's components, by the object's number. The game has a small function per component type, all alike: from the number
// to a row in a table, from there to the component's place in its pool (ViceHook's patterns mover and veh_trans are such
// functions for peds and vehicles). Here one for objects gives the table and the pools, and the rest is read, not called.
struct Tables { uint64_t width = 0, rows = 0, pools = 0; };  // the addresses of the game's three globals

const Tables& tables(const Log& log) {
    static Tables t;
    static bool looked = false;
    if (looked) return t;
    looked = true;
    int count = 0;
    auto* const f = static_cast<uint8_t*>(patternFind(
        "89 C8 25 00 00 3E 00 3D 00 00 08 00 75 ? 81 E1 FF FF 01 00 0F AF 0D ? ? ? ? 48 8B 05 ? ? ? ? 83 C1 ? 0F B7 04 48 "
        "48 3D FF FF 00 00 74 ? 48 8B 0D ? ? ? ?", &count));
    log(format("PROBE %d functions for an object's components found", count));
    if (!f) return t;
    const auto global = [f](int at) {
        int32_t offset;
        std::memcpy(&offset, f + at, 4);
        return reinterpret_cast<uint64_t>(f) + static_cast<uint64_t>(at + 4) + static_cast<uint64_t>(static_cast<int64_t>(offset));
    };
    t = {global(23), global(30), global(52)};
    return t;
}

template <class T> bool readAt(uint64_t address, T* out) { return memRead(reinterpret_cast<void*>(address), out, sizeof(T)) != FALSE; }

void addComponents(uint64_t object, const std::string& number, std::vector<Probe::Root>& roots, const Log& log) {
    const Tables& t = tables(log);
    uint32_t id = 0, width = 0;
    uint64_t rows = 0, pools = 0;
    if (!t.width || !readAt(object + kIdAt, &id) || !readAt(t.width, &width) || !readAt(t.rows, &rows) || !readAt(t.pools, &pools)) return;
    if ((id & 0x3E0000) != 0x080000 || !width || width > 1024 || !rows || !pools)
        return log(format("PROBE no components: number %08X, %u types", id, width));
    std::string text;
    for (uint32_t type = 0; type < width; ++type) {
        uint16_t slot = 0xFFFF;
        struct { uint64_t start, stride; } pool{};
        if (!readAt(rows + 2 * (static_cast<uint64_t>(id & 0x1FFFF) * width + type), &slot) || slot == 0xFFFF) continue;
        if (!readAt(pools + 16ull * type, &pool) || !pool.start || pool.stride < 8 || pool.stride > 0x10000) continue;
        roots.push_back({format("C%X%s%s", type, number.empty() ? "" : ".", number.c_str()), pool.start + slot * pool.stride,
                         static_cast<size_t>(std::min<uint64_t>(pool.stride, 0x1000)) & ~size_t{7}});
        text += format(" %X (0x%llX bytes)", type, static_cast<unsigned long long>(pool.stride));
    }
    log(format("PROBE number %08X, components of %u types:", id, width) + text);
}

}  // namespace

Probe::Memory& memory() {
    static GameMemory m;
    return m;
}

std::vector<Probe::Root> probeRoots(const Prop& prop, const Log& log) {
    size_t size = 0;
    std::vector<Probe::Root> roots;
    int objects = 0;
    for (const Found& f : objectsAt(prop.pos, &size, log)) {
        const std::string number = objects ? std::to_string(objects) : "";
        ++objects;
        roots.push_back({"E" + number, f.address, size});
        addComponents(f.address, number, roots, log);
    }
    return roots;
}

bool isLoaded(const Prop& prop) {
    size_t size = 0;
    return !objectsAt(prop.pos, &size, [](const std::string&) {}).empty();
}

// Never run before 0.7.2. What the flags at the end do in this game isn't known.
void hideProp(const Prop& prop, bool hide) {
    if (hide) vh::invoke<void>(kHideModel, toGame(prop.pos), 1.5f, prop.key, FALSE, FALSE);
    else vh::invoke<void>(kShowModel, toGame(prop.pos), 1.5f, prop.key, FALSE);
}

bool isStillAt(uint64_t object, const Vec& place) {
    uint8_t head[kPlaceAt + 0x10];
    return memRead(reinterpret_cast<void*>(object), head, sizeof(head)) && head[kTypeAt] == kObjectType &&
           distance(placeOf(head), place) < 1.0f;
}

bool toScreen(const Vec& at, float* x, float* y) {
    const Vector3 place = toGame(at);
    return worldToScreen(&place, x, y) != FALSE;
}

void screenSize(float* width, float* height) {
    static float lastWidth = 1920, lastHeight = 1080;  // kept while another program is in front
    const HWND window = GetForegroundWindow();
    DWORD process = 0;
    RECT r{};
    if (window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId() &&
        GetClientRect(window, &r) && r.right > 0 && r.bottom > 0) {
        lastWidth = static_cast<float>(r.right);
        lastHeight = static_cast<float>(r.bottom);
    }
    *width = lastWidth;
    *height = lastHeight;
}

// ---- what the game's scripts do to junctions --------------------------------------------------------------------

namespace {
std::mutex g_callsLock;  // only held for a copy: the game runs scripts on several threads
std::vector<ScriptCall> g_calls;
constexpr size_t kCallsKept = 512;

void onCall(uint64_t native, const uint64_t* args, int argc, const uint64_t*) {
    ScriptCall c;
    c.native = native;
    c.count = std::clamp(argc, 0, static_cast<int>(c.args.size()));
    std::copy_n(args, c.count, c.args.begin());
    const std::lock_guard<std::mutex> lock(g_callsLock);
    if (g_calls.size() < kCallsKept) g_calls.push_back(c);
}
}  // namespace

std::string watchScripts() {
    std::string failed;
    for (const auto& [native, name] : kLightCalls)
        if (!nativeWatch(native, onCall)) failed += std::string(" ") + name;
    return failed;
}

std::vector<ScriptCall> takeCalls() {
    std::vector<ScriptCall> calls;
    const std::lock_guard<std::mutex> lock(g_callsLock);
    calls.swap(g_calls);
    return calls;
}

std::string describe(const ScriptCall& c) {
    std::string text = "?";
    for (const auto& [native, name] : kLightCalls)
        if (native == c.native) text = name;
    text += format(" junction %d", c.junction());
    if (c.count == 4) {  // coords take two cells
        float at[3];
        std::memcpy(at, &c.args[1], 12);
        text += format(" at %.1f, %.1f, %.1f", at[0], at[1], at[2]);
    }
    if (c.count == 2 || c.count == 4) text += format(" for %d ms", static_cast<int>(c.args[static_cast<size_t>(c.count - 1)]));
    return text;
}

}  // namespace game
