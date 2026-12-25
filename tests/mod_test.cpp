// The whole mod against a stand-in ViceHook and a small game: one junction whose lights can stick, cars, keys, the ini.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "mod.h"

static int g_failed = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++g_failed; } } while (0)

struct TestNode { float x, y, heading; int light; float seconds; };
struct Text { std::string text; float x, y, size; int align; };
struct Rect { float x, y, w, h; };
struct Car { float x, y; bool driven; };
struct World {
    int time = 100000;
    Vec player = {1750, 1120, 3.6f};
    TestNode nodes[4] = {{1748, 1100, 0, 2, 30}, {1770, 1124, 90, 0, 12}, {1748, 1150, 180, 2, 30}, {1725, 1124, 270, 3, -1}};
    bool gone = false, debug = false, sectioned = false;
    int hides = 0, shows = 0, clears = 0, holds = 0, reads = 0, highestAsked = -1, lastHoldMs = 0;
    int heldUntil = 0;       // the game's forced light
    bool holdSwitches = false;  // asking for green gives green
    std::vector<int> heldNodes;
    std::vector<std::string> log, notes;
    std::vector<Text> texts;
    std::vector<Rect> rects;
    int lines = 0;
    std::set<int> blocked;
    std::vector<int> owners;
    int nextOwner = 1;
    std::vector<Car> cars;
    bool numLock = true;
    int screenW = 1920, screenH = 1080;
};
static World g;
static std::unique_ptr<Mod> g_mod;

static uint64_t g_id, g_ret[16];
static std::vector<uint64_t> g_args;
static float realAt(uint64_t cell, int lane) { float f; std::memcpy(&f, reinterpret_cast<char*>(&cell) + lane * 4, 4); return f; }
static void put(int lane, float f) { std::memcpy(reinterpret_cast<char*>(g_ret) + lane * 4, &f, 4); }

HWND GetForegroundWindow() { return &g; }
DWORD GetWindowThreadProcessId(HWND, DWORD* process) { *process = 7; return 1; }
DWORD GetCurrentProcessId() { return 7; }
int GetClientRect(HWND, RECT* r) { *r = {0, 0, g.screenW, g.screenH}; return 1; }
SHORT GetKeyState(int) { return g.numLock; }

// The game's memory: a pool with other objects and light 1, whose part has the lamp's color among other things
static struct { uint64_t storage; uint32_t stride, capacity, used, reserved; uint64_t pages, freeHead, slots; uint32_t mask, pad; } g_pool;
alignas(16) static uint8_t g_objects[4][0x300], g_part[0x200], g_inner[0x200], g_other[0x200], g_otherInner[0x200], g_shared[0x200];
static uint32_t g_slots[4];
static uint64_t g_poolAt;
static void setLamp(uint8_t color, uint8_t noise) { g_inner[0x14] = uint8_t(color << 2 | (noise & 3)); g_inner[0x40] = noise; }
static void buildMemory() {
    std::memset(g_objects, 0, sizeof(g_objects)); std::memset(g_part, 0, sizeof(g_part)); std::memset(g_inner, 0, sizeof(g_inner));
    const auto place = [](int slot, float x, float y, float z) {
        g_slots[slot] = 0x80000000u; g_objects[slot][0x30] = 4;
        const int16_t cell[2] = {int16_t(std::floor(x / 32)), int16_t(std::floor(y / 32))};
        const float at[3] = {x - 32.0f * cell[0], y - 32.0f * cell[1], z};
        std::memcpy(g_objects[slot] + 0x70, at, 12); std::memcpy(g_objects[slot] + 0x7C, cell, 4);
    };
    place(0, 100, -200, 3); place(2, 1770.82f, 1138.18f, 2.5f);
    const uint64_t part = reinterpret_cast<uint64_t>(g_part), inner = reinterpret_cast<uint64_t>(g_inner), bad = 0x12345678;
    place(3, 1734.8f, 1102.4f, 2.5f);  // light 3, laid out the same
    const uint64_t other = reinterpret_cast<uint64_t>(g_other), otherInner = reinterpret_cast<uint64_t>(g_otherInner);
    std::memcpy(g_objects[3] + 0x58, &other, 8); std::memcpy(g_other + 0x1A0, &otherInner, 8);
    std::memcpy(g_objects[2] + 0x58, &part, 8); std::memcpy(g_objects[2] + 0x60, &bad, 8); std::memcpy(g_part + 0x1A0, &inner, 8);
    const uint64_t shared = reinterpret_cast<uint64_t>(g_shared);  // both lights lead to it
    std::memcpy(g_objects[2] + 0x90, &shared, 8); std::memcpy(g_objects[3] + 0x90, &shared, 8);
    g_pool = {reinterpret_cast<uint64_t>(g_objects), 0x300, 4, 2, 0, 0, 0, reinterpret_cast<uint64_t>(g_slots), 0x80000000u, 0};
    g_poolAt = reinterpret_cast<uint64_t>(&g_pool);
}

extern "C" {
void* gameFn(const char* name) { CHECK(std::string(name) == "world.pool.objects"); return &g_poolAt; }
// The game's function for a component of an object, and what it reads: 3 types, of which light 1's object has type 1
static uint8_t g_code[64];
static uint32_t g_width = 3; static uint16_t g_rows[9]; static uint64_t g_rowsAt, g_pools[6], g_poolsAt;
alignas(16) static uint8_t g_components[2][0x40];
void* patternFind(const char* pattern, int* count) {
    CHECK(std::strncmp(pattern, "89 C8 25 00 00 3E 00 3D 00 00 08 00", 35) == 0);
    const auto aim = [](int at, const void* global) {
        const int32_t offset = int32_t(static_cast<const uint8_t*>(global) - (g_code + at + 4)); std::memcpy(g_code + at, &offset, 4);
    };
    aim(23, &g_width); aim(30, &g_rowsAt); aim(52, &g_poolsAt);
    g_rowsAt = reinterpret_cast<uint64_t>(g_rows); g_poolsAt = reinterpret_cast<uint64_t>(g_pools);
    *count = 1; return g_code;
}
static NativeWatcher g_watcher; static std::set<uint64_t> g_watched;
BOOL nativeWatch(uint64_t id, NativeWatcher w) { g_watcher = w; g_watched.insert(id); return id != 0x376812AF05A97A81; }
void* getGameImage(size_t* size) { *size = 0; return nullptr; }
BOOL memRead(const void* address, void* out, size_t size) {
    const auto in = [&](const void* p, size_t n) {
        const uint64_t a = reinterpret_cast<uint64_t>(address), b = reinterpret_cast<uint64_t>(p);
        return a >= b && a + size <= b + n;
    };
    if (!in(&g_poolAt, 8) && !in(&g_pool, sizeof(g_pool)) && !in(g_objects, sizeof(g_objects)) && !in(g_slots, sizeof(g_slots)) &&
        !in(g_part, sizeof(g_part)) && !in(g_inner, sizeof(g_inner)) &&
        !in(g_other, sizeof(g_other)) && !in(g_otherInner, sizeof(g_otherInner)) &&
        !in(g_shared, sizeof(g_shared)) && !in(&g_width, 4) && !in(g_rows, sizeof(g_rows)) && !in(&g_rowsAt, 8) &&
        !in(g_pools, sizeof(g_pools)) && !in(&g_poolsAt, 8) && !in(g_components, sizeof(g_components))) return FALSE;
    std::memcpy(out, address, size);
    return TRUE;
}
BOOL nativeExists(uint64_t) { return TRUE; }
void nativeInit(uint64_t id) { g_id = id; g_args.clear(); }
void nativePush64(uint64_t c) { g_args.push_back(c); }
uint64_t* nativeCall() {
    std::memset(g_ret, 0, sizeof(g_ret));
    const auto aligned = [](uint64_t p) { CHECK(p % 16 == 0); return reinterpret_cast<char*>(p); };
    switch (g_id) {
        case 0x582C0998B0981713: g_ret[0] = uint32_t(g.time); break;  // GET_GAME_TIMER
        case 0x6471F11FF69D8A77: g_ret[0] = 1; g_ret[1] = 9; break;   // PLAYER_PED_ID
        case 0x6C660BB25792A0F9:                                      // GET_ENTITY_COORDS
            if (g_args[0] == 1) { put(0, g.player.x); put(1, g.player.y); put(2, g.player.z); }
            else { const Car& c = g.cars.at(g_args[0] - 100); put(0, c.x); put(1, c.y); put(2, 3); }
            break;
        case 0x9C8175D8D69C4A3E: g_ret[0] = g.cars.at(g_args[0] - 100).driven; break;  // GET_DRIVER_OF_VEHICLE
        case 0x59B3347D71B7FBF2: CHECK(g_args.size() == 3);
            if (g.gone) break;
            *reinterpret_cast<int*>(aligned(g_args[2])) = 41; g_ret[0] = 1; break;
        case 0x1BB5DAAD21AA23D1: g_ret[0] = 4; break;
        case 0x9504A68AF6E55DAB: {
            CHECK(g_args.size() == 3 && g_args[0] == 41);
            float best = 30; int found = -1;
            for (int n = 0; n < 4; ++n) {  // node 2 is never the nearest, so it has to be filled in from a higher number
                const float d = std::hypot(g.nodes[n].x - realAt(g_args[1], 0), g.nodes[n].y - realAt(g_args[1], 1));
                if (n != 2 && d < best) { best = d; found = n; }
            }
            g_ret[0] = uint32_t(found); break;
        }
        case 0xC20997AF2658F6AD: {
            CHECK(g_args.size() == 3 && g_args[0] == 41);
            ++g.reads;
            const int n = int(g_args[1]);
            g.highestAsked = std::max(g.highestAsked, n);
            if (g.gone || n > 3) break;
            char* out = aligned(g_args[2]);
            const float z = 3; const int count = 1;
            std::memcpy(out, &g.nodes[n].x, 4); std::memcpy(out + 4, &g.nodes[n].y, 4); std::memcpy(out + 8, &z, 4);
            std::memcpy(out + 16, &g.nodes[n].heading, 4); std::memcpy(out + 24, &count, 4);
            std::memcpy(out + 48, &g.nodes[n].light, 4); std::memcpy(out + 52, &g.nodes[n].seconds, 4);
            g_ret[0] = 1; break;
        }
        case 0xC49EC99CF953A24B: CHECK(g_args.size() == 1 && g_args[0] == 41); ++g.clears; g.heldUntil = 0; break;
        case 0xC8F712EF944356CC: {
            CHECK(g_args.size() == 4 && g_args[0] == 41);
            ++g.holds; g.lastHoldMs = int(g_args[3]); g.heldUntil = g.time + g.lastHoldMs;
            for (int n = 0; n < 3; ++n)
                if (g.nodes[n].x == realAt(g_args[1], 0) && g.nodes[n].y == realAt(g_args[1], 1)) {
                    g.heldNodes.push_back(n);
                    if (g.holdSwitches) for (int k = 0; k < 3; ++k) g.nodes[k].light = k % 2 == n % 2 ? 0 : 2;
                }
            g_ret[0] = 1; break;
        }
        case 0x6DEF2C9A2589560C: g_ret[0] = 0xA1D170E5B4F1ACE5; break;  // GET_ENTITY_MODEL
        case 0x91D0AAF83DCF226A: put(0, 1.5707964f); break;             // GET_ENTITY_HEADING
        case 0xD1F0E9882BD42914: g_ret[0] = 1; break;                   // DOES_ENTITY_EXIST
        case 0x04C3BBD9F967B74C: CHECK(g_args.size() == 6 && g_args[3] == 0xA1D170E5B4F1ACE5); ++g.hides; break;
        case 0x8909DEC5C0C7567A: CHECK(g_args.size() == 5 && g_args[3] == 0xA1D170E5B4F1ACE5); ++g.shows; break;
        default: break;
    }
    return g_ret;
}
BOOL configGetBool(const char* section, const char* key, BOOL def) {
    CHECK(std::string(key) == "debug");
    return g.debug && (section != nullptr) == g.sectioned ? TRUE : def;
}
BOOL modLog(const char* t) { g.log.push_back(t); return TRUE; }
void showNotification(const char* t) { g.notes.push_back(t); }
void drawRect(float x, float y, float w, float h, uint32_t) { g.rects.push_back({x, y, w, h}); }
void drawText(const char* t, float x, float y, float size, uint32_t, int align) { g.texts.push_back({t, x, y, size, align}); }
void drawLine(float, float, float, float, float, uint32_t) { ++g.lines; }
float getTextWidth(const char* t, float size) { return float(std::strlen(t)) * size * 0.5f * float(g.screenH) / float(g.screenW); }
BOOL worldToScreen(const Vector3*, float* x, float* y) { *x = *y = 0.7f; return TRUE; }
int worldGetNear(int kind, const Vector3* at, float, Entity* out, int) {
    if (kind == VH_WORLD_OBJECTS) { if (at->x < 1770) return 0; out[0].a = 50; return 1; }
    for (size_t i = 0; i < g.cars.size(); ++i) out[i].a = 100 + i;
    return int(g.cars.size());
}
int raycast(const Vector3*, const Vector3*, int, Entity, int, VhRayHit*) { return 0; }
int inputClaim(HMODULE, const char*, const int*, int, const char*) { return 1; }
int inputOwnerPush(HMODULE, const char*, uint32_t block) { CHECK(block == 0); g.owners.push_back(g.nextOwner); return g.nextOwner++; }
BOOL inputOwnerPop(int id) { CHECK(!g.owners.empty() && g.owners.back() == id); g.owners.pop_back(); return TRUE; }
void blockGameKey(int vk) { g.blocked.insert(vk); }
}

static void load(bool debug) {
    g = World{};
    g.debug = debug;
    g_mod = std::make_unique<Mod>();
    g_mod->start(nullptr);
}
static void frame() {
    g.texts.clear(); g.rects.clear(); g.blocked.clear(); g.lines = 0;
    g_mod->frame();
}
static void pass(int ms) { for (int t = 0; t < ms; t += 16) { g.time += 16; frame(); } }
static void press(int vk) { g_mod->onKey(DWORD(vk)); frame(); }
static int logged(const std::string& t) { int n = 0; for (const auto& l : g.log) n += l.find(t) != l.npos; return n; }
static int noted(const std::string& t) { int n = 0; for (const auto& l : g.notes) n += l.find(t) != l.npos; return n; }
static const Text* drawn(const std::string& t) { for (const auto& d : g.texts) if (d.text.find(t) != d.text.npos) return &d; return nullptr; }

// The real bug: 11.5 to 11.4 and back, over and over
static void stick(int ms) {
    for (int t = 0; t < ms; t += 96) {
        for (int n = 0; n < 3; ++n) g.nodes[n].seconds = g.nodes[n].seconds < 11.45f ? 11.5f : 11.4f;
        pass(96);
    }
}
// A game with a working override: held at the full length, running when it's cleared
static void play(int ms) {
    for (int t = 0; t < ms; t += 96) {
        for (int n = 0; n < 3; ++n) {
            TestNode& d = g.nodes[n];
            if (g.heldUntil > g.time) d.seconds = d.seconds < 11.45f ? 11.5f : 11.4f;
            else if ((d.seconds -= 0.096f) <= 0) { d.seconds = 11.5f; d.light = d.light == 0 ? 2 : 0; }
        }
        pass(96);
    }
}
static void run(int item) {  // opens the menu, goes to ITEM, selects it, closes
    press(VK_PRIOR);
    for (int i = 0; i < item; ++i) press(VK_NUMPAD2);
    press(VK_NUMPAD5);
    for (int i = 0; i < item; ++i) press(VK_NUMPAD8);
    press(VK_NUMPAD0);
    CHECK(g.owners.empty());
}
enum { FIX, VIEW, FORCE, FORCE_AGAIN, STOP };

int main() {
    {   // Without an ini: the fix works, nothing is drawn or said, no key does anything
        load(false);
        stick(15000); CHECK(g.clears == 0);
        press(VK_PRIOR); CHECK(g.owners.empty()); CHECK(g.blocked.empty());
        stick(7000); CHECK(g.clears == 1); CHECK(logged("FIX junction 41 is stuck") == 1);
        for (int n = 0; n < 3; ++n) g.nodes[n].seconds = 9;
        pass(200);
        CHECK(logged("Lights moved")); CHECK(g.holds == 0);
        CHECK(g.texts.empty() && g.rects.empty() && g.lines == 0); CHECK(g.notes.empty());
        CHECK(logged("STUCK junction 41 at") == 1); CHECK(logged("HISTORY junction 41") >= 1);
        pass(1200); CHECK(logged("RELEASED junction 41") == 1); CHECK(logged("HISTORY junction 41") == 2);
        CHECK(g.highestAsked == 3);  // never past the highest number the game gave
        g.player = {5000, 5000, 0}; pass(200);  // elsewhere nothing is read at all
        const int reads = g.reads; pass(3000); CHECK(g.reads == reads);
    }
    {   // debug=1: nodes, countdowns, props and the panel
        load(true); pass(3000);
        CHECK(noted("Page Up opens the menu") == 1);
        CHECK(drawn("0 red 30.0")); CHECK(drawn("1 green 12.0")); CHECK(drawn("3 no light")); CHECK(drawn("watching"));
        CHECK(drawn("light 1 trafficlight_08a")); CHECK(drawn("heading 90")); CHECK(g.lines > 50);
        CHECK(logged("junction 41 node 0 at")); CHECK(!drawn("Fix stuck lights"));
        for (int n = 0; n < 4; ++n) CHECK(logged("node " + std::to_string(n) + " at") == 1);
        // 12 pixel text against the left edge, centered from top to bottom
        for (const Text& t : g.texts) CHECK(std::fabs(t.size * 1080 - 12) < 0.01f);
        CHECK(!g.rects.empty() && g.rects[0].x == 0 && std::fabs(g.rects[0].y + g.rects[0].h / 2 - 0.5f) < 0.001f);
        CHECK(g.rects[0].w * 1920 < 260 && g.rects[0].h * 1080 < 120);
        g.screenW = 3840; g.screenH = 2160; frame();
        for (const Text& t : g.texts) CHECK(std::fabs(t.size * 2160 - 12) < 0.01f);
    }
    {   // debug=1 under [junction-fix], and switched while the game runs
        load(true); g.sectioned = true; pass(2000); CHECK(drawn("watching"));
        press(VK_PRIOR); CHECK(g.owners.size() == 1);
        g.debug = false; pass(1100); CHECK(g.texts.empty()); CHECK(g.owners.empty()); CHECK(g.blocked.empty());
        g.debug = true; pass(1100); CHECK(drawn("watching"));
    }
    {   // The menu's keys
        load(true); pass(2000);
        press(VK_NUMPAD5); CHECK(g.blocked.empty()); CHECK(logged("FIX turned") == 0);  // closed: no key works
        press(VK_PRIOR); CHECK(drawn("Fix stuck lights")); CHECK(drawn("on")); CHECK(g.blocked.size() == 6);
        CHECK(!g.blocked.count(VK_PRIOR)); CHECK(g.owners.size() == 1);
        press(VK_NUMPAD6); CHECK(logged("FIX turned") == 0);  // it's on already
        press(VK_NUMPAD4); CHECK(logged("FIX turned off") == 1); CHECK(drawn("fix off"));
        press(VK_NUMPAD6); CHECK(logged("FIX turned on") == 1);
        press(VK_NUMPAD5); CHECK(logged("FIX turned off") == 2); press(VK_NUMPAD5);
        for (int i = 0; i < 6; ++i) press(VK_NUMPAD8);  // up from the top is the last one
        press(VK_NUMPAD5); CHECK(noted("TEST stopped") == 1);
        for (int i = 0; i < 7; ++i) press(VK_NUMPAD2);
        press(VK_NUMPAD5); CHECK(!drawn("0 red")); CHECK(drawn("Debug view"));
        press(VK_NUMPAD0); CHECK(g.texts.empty()); CHECK(g.owners.empty()); CHECK(g.blocked.empty());
        press(VK_PRIOR); press(VK_PRIOR); CHECK(g.owners.empty());  // Page Up closes it too
        press(VK_PRIOR); CHECK(!drawn("NumLock")); press(VK_CLEAR); CHECK(drawn("NumLock is off"));
        press(VK_NUMLOCK); CHECK(!drawn("NumLock"));
        g_mod->unload(); CHECK(g.owners.empty());
    }
    {   // A countdown that runs is left alone
        load(false); play(120000); CHECK(g.clears == 0 && g.holds == 0);
    }
    {   // A new color, a countdown that starts again and one that's frozen are told apart
        load(true); pass(2000);
        g.nodes[0].seconds = 5; pass(400); g.nodes[0].seconds = 40; pass(400);
        CHECK(logged("node 0: still red, but the timer went from 5.0 up to 40.0") == 1);
        run(FIX); pass(21000); CHECK(drawn("0 red 40.0 stuck"));
        g.nodes[0].light = 0; pass(200); CHECK(logged("node 0: red -> green after at least") == 1);
    }
    {   // Clearing doesn't help: the red road gets green, then the mod lets go and starts there next time
        load(true); g.holdSwitches = true; stick(52500);
        CHECK(logged("no effect from: clear once") == 1); CHECK(logged("no effect from: clear every frame") == 1);
        CHECK(logged("after: green for the red road") == 1); CHECK(g.lastHoldMs == 15000);
        CHECK(g.heldNodes.size() == 1 && g.heldNodes[0] == 0);
        const int clears = g.clears; stick(16000); CHECK(g.clears > clears); CHECK(drawn("watching, last"));
        stick(22000); CHECK(g.heldNodes.size() >= 2 && g.heldNodes[1] == 1);
        const int before = g.clears; g_mod->unload(); CHECK(g.clears == before + 1);
    }
    {   // Nothing works: it gives up and stops calling
        load(true); stick(100000); CHECK(noted("None of the three ways") == 1); CHECK(drawn("gave up"));
        const int clears = g.clears, holds = g.holds; stick(30000); CHECK(g.clears == clears && g.holds == holds);
    }
    {   // Stuck again soon after one clear worked: straight to every frame
        load(false); stick(22000);
        for (int n = 0; n < 3; ++n) g.nodes[n].seconds = 9;
        pass(200); CHECK(logged("after: clear once") == 1);
        stick(23000); CHECK(logged("FIX trying clear every frame") == 1);
    }
    {   // Forced once: the fix frees it
        load(true); play(2000); run(FORCE);
        CHECK(noted("TEST: green forced for the road of node 0, the game took it") == 1); CHECK(g.lastHoldMs == 90000);
        play(25000); CHECK(g.clears >= 1); CHECK(logged("after: clear once") == 1); CHECK(logged("FIX trying clear every") == 0);
    }
    {   // Forced every second: the fix goes on to clearing every frame, and that keeps working
        load(true); play(2000); run(FORCE_AGAIN); play(75000);
        CHECK(logged("FIX trying clear every frame") == 1); CHECK(logged("after: clear every frame") == 1);
        CHECK(logged("FIX trying green") == 0); CHECK(g.lastHoldMs == 5000);
        play(20000); CHECK(logged("TEST over") == 1);
    }
    {   // Stopping a test, unloading during one, and tests away from the junction
        load(true); play(2000); run(FORCE_AGAIN); play(3000); run(STOP);
        CHECK(g.clears == 1); const int holds = g.holds; play(3000); CHECK(g.holds == holds);
        run(FORCE); if (g.holds == holds) { play(5000); run(FORCE); }
        const int clears = g.clears; g_mod->unload(); CHECK(g.clears == clears + 1);
        load(true); g.player = {9000, 5000, 0}; g.gone = true; pass(200); run(FORCE);
        CHECK(g.holds == 0); CHECK(noted("Go to Thompson") == 1); CHECK(g.texts.empty());
        press(VK_PRIOR); CHECK(drawn("not at Thompson")); CHECK(drawn("Fix stuck lights"));
    }
    {   // Driving away during a test lets go of the lights
        load(true); play(2000); run(FORCE); const int clears = g.clears;
        g.player = {9000, 5000, 0}; pass(100); CHECK(g.clears == clears + 1);
    }
    {   // Elsewhere, debug mode logs a stuck junction and leaves it alone
        load(true); g.player = {5000, 5000, 0};
        for (TestNode& n : g.nodes) { n.x += 3250; n.y += 3880; }
        stick(24000); CHECK(logged("STUCK junction 41 at") == 1); CHECK(noted("STUCK") == 1); CHECK(g.texts.empty());
        stick(60000); CHECK(g.clears == 0 && g.holds == 0);
    }
    {   // Switched off it only watches, and standing cars are logged
        load(true); g.cars = {{1769, 1124, false}, {1748, 1102, true}}; run(FIX); stick(60000);
        CHECK(g.clears == 0 && g.holds == 0); CHECK(logged("while stuck: 2 stand still | EMPTY at 1769, 1124, node 1 1 m"));
        CHECK(logged("driven at 1748, 1102, node 0 2 m"));
        g.debug = false; pass(1100); CHECK(logged("FIX turned on") == 1);  // debug mode ends: the fix is on again
    }
    {   // The junction unloads, and the game's clock starts again with another save
        load(true); pass(2000); g.gone = true; pass(1000); CHECK(logged("node 0 is gone") == 1); CHECK(drawn("no lights found"));
        g.gone = false; g.time = 1000; frame(); stick(15000); CHECK(g.clears == 0); stick(8000); CHECK(g.clears == 1);
    }
    {   // The lamp probe finds the bits that follow the node, and tells when they stop doing so
        load(true); buildMemory();
        const uint32_t id = 0x12480002;  // row 2 of the table
        std::memcpy(g_objects[2] + 0x9C, &id, 4); std::memset(g_rows, 0xFF, sizeof(g_rows)); g_rows[2 * 3 + 1] = 1;
        g_pools[2] = reinterpret_cast<uint64_t>(g_components); g_pools[3] = 0x40;
        pass(2000);
        press(VK_PRIOR); for (int i = 0; i < 6; ++i) press(VK_NUMPAD2);
        press(VK_NUMPAD5); CHECK(noted("Turn on the lamp probe") == 1);
        press(VK_NUMPAD8); press(VK_NUMPAD5);
        CHECK(logged("light 2 isn't loaded") == 1); CHECK(logged("light 1 isn't loaded") == 0); CHECK(logged("PROBE number 12480002, components of 3 types: 1 (0x40 bytes)") == 1);
        uint8_t noise = 0;
        const auto show = [&](int color, int lamp) {
            g.nodes[0].light = color; g.nodes[0].seconds = 9; g.nodes[3].light = color; g.nodes[3].seconds = 9;
            for (int t = 0; t < 4000; t += 200) {
                pass(200); if (t == 400) { setLamp(uint8_t(lamp), noise); g_components[1][0x21] = uint8_t(lamp + 5); g_otherInner[0x14] = uint8_t(color << 2); }
                g_inner[0x14] = uint8_t((g_inner[0x14] & 0x0C) | (++noise & 3)); g_inner[0x40] = noise; g_shared[0x20] = uint8_t(color);
            }
        };
        const auto cycle = [&](int lamp) { for (const int c : {2, 0, 1}) show(c, lamp < 0 ? c : lamp); };
        cycle(-1); cycle(-1); CHECK(logged("follows its node") == 0);
        cycle(-1); CHECK(logged("PROBE light 1 follows its node at E>58>1A0+14 bits 0C: green 00 amber 04 red 08") == 1);
        CHECK(logged("PROBE light 3 follows its node at E>58>1A0+14") == 1); CHECK(logged("PROBE light 1 follows") == 3); CHECK(logged("light 1 follows its node at C1+21 bits 03: green 01 amber 02 red 03") == 1); CHECK(logged("(shared by lights)") == 1);
        CHECK(logged("disagrees") == 0); show(2, 2); CHECK(drawn("light 1, node red")); CHECK(drawn("2 red"));
        show(2, 0);  // the lamp stays green
        CHECK(logged("PROBE light 1 disagrees: its node is red, its memory says 2 green") == 1); CHECK(logged("light 3 disagrees") == 0); CHECK(logged("2 green, 1 red") == 0);
        CHECK(drawn("2 green"));
        press(VK_NUMPAD2); press(VK_NUMPAD5);
        CHECK(noted("The northbound lamps look green, their node is red, memory says 2 green") == 1);
        CHECK(logged("PROBE light 1 reads") == 4);
        g_otherInner[0x14] = 3 << 2; const auto odd = [&](int c) {  // light 3's place gets values it never had
            g.nodes[3].light = c; pass(3000);
        };
        odd(0); odd(2); odd(0); CHECK(logged("light 3 dropped a place") == 1);
        press(VK_NUMPAD2); press(VK_NUMPAD2); press(VK_NUMPAD2); press(VK_NUMPAD5); CHECK(g.hides == 1 && g.shows == 0);
        CHECK(logged("PROBE before the reload: light 1, node red, memory says 2 green") == 1);
        g_objects[2][0x30] = 3; pass(2500); CHECK(g.hides == 1 && g.shows == 1);
        CHECK(logged("a light was loaded or unloaded") == 1); CHECK(logged("light 1 isn't loaded") == 1);
        g_objects[2][0x30] = 4; pass(2500); CHECK(logged("a light was loaded or unloaded") == 2); CHECK(drawn("2 green"));
        // Away and back: what was found is kept, and a lamp frozen by the trip is told apart at once
        g.player = {1750, 1700, 3.6f}; pass(1000); CHECK(logged("PROBE driving away: light 1, node red, memory says 2 green") == 1);
        const size_t quiet = logged("PROBE"); pass(5000); CHECK(logged("PROBE") == int(quiet));
        const int before = logged("PROBE light 1 disagrees"); g.player = {1750, 1120, 3.6f}; pass(6000);
        CHECK(logged("PROBE light 1 disagrees") == before + 1); CHECK(drawn("light 1, node red")); CHECK(drawn("2 green"));
        press(VK_NUMPAD5); g.player = {1750, 1700, 3.6f}; pass(100); CHECK(g.hides == 2 && g.shows == 2);
        g.player = {1750, 1120, 3.6f}; pass(1000);
        g.debug = false; pass(1100); const size_t lines = g.log.size(); pass(3000); CHECK(g.log.size() == lines);
    }
    {   // Calls by the game's scripts are logged, the same one only now and then
        load(false); pass(500); CHECK(logged("SCRIPT") == 0);
        load(true); pass(2000); CHECK(g_watched.size() == 5); CHECK(logged("SCRIPT watching the game's calls for lights, but not stop all") == 1);
        uint64_t args[4] = {41, 0, 0, 20000}; const float at[3] = {1748.5f, 1124.0f, 3.0f}; std::memcpy(&args[1], at, 12);
        for (int i = 0; i < 40; ++i) { g_watcher(0xC8F712EF944356CC, args, 4, nullptr); pass(100); }
        CHECK(logged("SCRIPT hold green junction 41 at 1748.5, 1124.0, 3.0 for 20000 ms (this junction), time 1") == 1); CHECK(logged("SCRIPT hold") == 1);
        pass(2000); g_watcher(0xC8F712EF944356CC, args, 4, nullptr); args[0] = 7; g_watcher(0xC49EC99CF953A24B, args, 1, nullptr); frame();
        CHECK(logged("this junction), time 41") == 1); CHECK(logged("SCRIPT clear junction 7, time 1") == 1);
    }
    std::printf("%d checks failed\n", g_failed);
    return g_failed != 0;
}
