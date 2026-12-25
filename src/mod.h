// The mod itself: finds and reads the junction each frame, runs the fix, and in debug mode draws and has its menu.
#pragma once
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
    void probe(int light);
    void lampsLook(int color);
    void reportProbe(int now);

    HMODULE module_ = nullptr;
    bool debug_ = false, showView_ = true, near_ = false, numLock_ = true, claimed_ = false;
    int configAt_ = 0, now_ = 0;
    std::vector<DWORD> keys_;
    int inputOwner_ = 0;
    Menu menu_;
    Fix fix_{*this};
    Probe probe_{game::memory()};
    size_t candidates_ = 0;
    int probeReportAt_ = 0;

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
