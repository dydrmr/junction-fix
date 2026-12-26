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

Vector3 toGame(const Vec& v) { return {v.x, v.y, v.z}; }
Vec fromGame(const Vector3& v) { return {v.x, v.y, v.z}; }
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

#ifndef JUNCTION_PENGVIN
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
    constexpr float kDegrees = 57.29578f;
    constexpr uint64_t kEntityModel = 0x6DEF2C9A2589560C;    // GET_ENTITY_MODEL: the whole key, natives.h has half of it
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

#endif

}  // namespace game
