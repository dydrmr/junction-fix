#include "vicehook/game.h"

#include <algorithm>
#include <cstring>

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
constexpr uint64_t kEntityModel = 0x6DEF2C9A2589560C;    // GET_ENTITY_MODEL: the whole key, natives.h has half of it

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

uint64_t objectAt(const Vec& place, size_t* size, const Log& log) {
    uint64_t header = 0;
    Pool pool{};
    void* const global = gameFn("world.pool.objects");
    if (!global || !memRead(global, &header, 8) || !header || !memRead(reinterpret_cast<void*>(header), &pool, sizeof(pool)) ||
        pool.stride < 0x100 || pool.stride > 0x4000 || !pool.capacity || pool.capacity > 65536 || !pool.mask) {
        log("PROBE the list of objects can't be read");
        return 0;
    }
    std::vector<uint32_t> flags(pool.capacity);
    if (!memRead(reinterpret_cast<void*>(pool.slots), flags.data(), flags.size() * 4)) return 0;
    constexpr uint32_t kAtOnce = 64;
    std::vector<uint8_t> part(static_cast<size_t>(pool.stride) * kAtOnce);
    uint64_t best = 0;
    float bestDistance = 1.0f;
    for (uint32_t from = 0; from < pool.capacity; from += kAtOnce) {
        const uint32_t count = std::min(kAtOnce, pool.capacity - from);
        const uint64_t at = pool.storage + static_cast<uint64_t>(from) * pool.stride;
        if (!memRead(reinterpret_cast<void*>(at), part.data(), static_cast<size_t>(count) * pool.stride)) continue;
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* const object = part.data() + static_cast<size_t>(i) * pool.stride;
            if ((flags[from + i] & pool.mask) != pool.mask || object[kTypeAt] != kObjectType) continue;
            struct { float x, y, z; int16_t cellX, cellY; } p;  // metres within a cell of 32 m
            std::memcpy(&p, object + kPlaceAt, sizeof(p));
            const Vec is = {p.x + 32.0f * p.cellX, p.y + 32.0f * p.cellY, p.z};
            const float d = distance(is, place);
            if (!(d < 1.0f)) continue;
            const uint64_t address = at + static_cast<uint64_t>(i) * pool.stride;
            uint32_t flagsAt;
            std::memcpy(&flagsAt, object + kOverrideAt, 4);
            log(format("PROBE object at %.2f, %.2f, %.2f, %.2f m from the light, light override %u", is.x, is.y, is.z, d,
                       flagsAt >> 16 & 3));
            if (d < bestDistance) {
                best = address;
                bestDistance = d;
            }
        }
    }
    *size = std::min<size_t>(pool.stride, 0x800);
    return best;
}

// The record that lists an object's parts, by the object's number: what the game's own function for it calls first
// (ViceHook's pattern ecs_entity). It's only used when it points back at the object.
uint64_t partsOf(uint64_t object) {
    static const auto lookup = [] {
        int count = 0;
        auto* const f = static_cast<uint8_t*>(patternFind(
            "48 83 EC 28 E8 ? ? ? ? 48 85 C0 74 09 48 8B 40 30 48 83 C4 28 C3 31 C0 EB F7 CC CC CC CC CC B8 11 05 00 00", &count));
        int32_t jump = 0;
        if (f && count == 1) std::memcpy(&jump, f + 5, 4);
        return jump ? reinterpret_cast<uint64_t (*)(uint32_t)>(f + 9 + jump) : nullptr;
    }();
    uint32_t id = 0;
    if (!lookup || !memRead(reinterpret_cast<void*>(object + kIdAt), &id, 4) || !id) return 0;
    const uint64_t parts = lookup(id);
    uint64_t back = 0;
    return parts && memRead(reinterpret_cast<void*>(parts + 0x30), &back, 8) && back == object ? parts : 0;
}

}  // namespace

Probe::Memory& memory() {
    static GameMemory m;
    return m;
}

std::vector<Probe::Root> probeRoots(const Prop& prop, const Log& log) {
    size_t size = 0;
    const uint64_t object = objectAt(prop.pos, &size, log);
    if (!object) return {};
    std::vector<Probe::Root> roots = {{"E", object, size}};
    if (const uint64_t parts = partsOf(object)) roots.push_back({"P", parts, 0x400});
    else log("PROBE the object's parts weren't found");
    return roots;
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

}  // namespace game
