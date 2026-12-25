// The mod itself: finds and reads the junction each frame, runs the fix, and in debug mode draws and has its menu.
#pragma once
#include <array>
#include <map>
#include <string>
#include <vector>

#include "core/fix.h"
#include "core/junction.h"
#include "core/menu.h"
#include "core/probe.h"
#include "vicehook/game.h"

class Mod : private Lights {
public:
    void start(HMODULE module);  // from the script, once
    void frame();                // from the script, every frame
    void onKey(DWORD key);       // a key went down. Only noted here: natives aren't for key handlers
    void unload();

private:
    void clear(int junction) override;
    bool holdGreen(int junction, const Vec& at, int ms) override;
    void log(const std::string& text) override;
    void say(const std::string& text) override;

    void readConfig();
    void setDebug(bool on);
    void buildMenu();
    void handleKeys();
    void closeMenu();
    void reset();

    void search(int now);
    void readAll(const Vec& player, int now);
    void watch(junction::Junction& j, int now);
    const junction::Junction* ours() const;  // the one the fix is for
    Log detail();
    void draw(const Vec& player, int now);
    void probe(bool on);
    void startProbe();
    void logCalls(int now);
    void logProbe(const char* when);
    void reloadLight();
    void showLight();
    void stepProbe(int now);
    void lampsLook(int color);
    Probe::Colors nodeColors() const;

    HMODULE module_ = nullptr;
    bool debug_ = false, showView_ = true, near_ = false, numLock_ = true, claimed_ = false;
    int configAt_ = 0, now_ = 0;
    std::vector<DWORD> keys_;
    int inputOwner_ = 0;
    Menu menu_;
    Fix fix_{*this};
    Probe probe_{game::memory()};
    std::array<uint64_t, Probe::kLights> probed_{};  // the lights' objects, 0 when not loaded
    bool probing_ = false;  // asked for; it pauses away from the junction
    int probeReportAt_ = 0, probeCheckAt_ = 0;
    struct Calls { int count = 0, loggedAt = 0; };
    std::map<game::ScriptCall, Calls> calls_;  // by the game's scripts
    bool watching_ = false;
    int showLightAt_ = 0;   // the northbound light is hidden until then, 0 when it isn't

    struct Watched {
        junction::Junction j;
        int historyAt = -1, reportAt = 0;
    };
    std::map<int, Watched> junctions_;
    Vec origin_;  // the middle of the search
    size_t cell_ = 0;
    int searchAt_ = 0, snapshotAt_ = 0, propsAt_ = 0;
    bool anyStuck_ = false;
};
