#include "mod.h"

#include <iterator>

#include "overlay.h"

namespace {

constexpr char kVersion[] = "0.7.3";
constexpr Vec kCenter = {1748.6f, 1124.0f, 3.6f};  // Thompson Ave and D St
constexpr float kRange = 150;                      // the fix works this far from it
constexpr float kOurs = 40;                        // a node this near to it belongs to the junction to fix
constexpr float kArea = 45, kStep = 3;             // metres round the middle that are searched, and between two places
constexpr int kPlacesAFrame = 20;
constexpr float kForget = 150;                     // metres from the player at which a junction is dropped
constexpr int kReportEvery = 10000, kPropsEvery = 2000, kConfigEvery = 1000;
constexpr int kProbeReportEvery = 60000;
constexpr int kProbeCheckEvery = 2000;
constexpr int kHideFor = 1000;
constexpr int kSameCallEvery = 5000;               // the same script call again and again is logged this often
constexpr int kMenuKey = VK_PRIOR;                 // Page Up

struct MenuKey { DWORD vk; Menu::Key key; };
constexpr MenuKey kMenuKeys[] = {
    {VK_NUMPAD8, Menu::Key::Up},    {VK_NUMPAD2, Menu::Key::Down},   {VK_NUMPAD4, Menu::Key::Left},
    {VK_NUMPAD6, Menu::Key::Right}, {VK_NUMPAD5, Menu::Key::Select}, {VK_NUMPAD0, Menu::Key::Back},
};

game::Prop g_props[] = {  // the four traffic lights at the junction
    {"trafficlight_08a", 0xA1D170E5B4F1ACE5, {1770.8f, 1138.2f, 2.5f}, {}},
    {"trafficlight_01b", 0xC2617412A35CEF79, {1734.7f, 1125.9f, 2.5f}, {}},
    {"trafficlight_01a", 0x660483B33293A5B9, {1734.8f, 1102.4f, 2.5f}, {}},
    {"trafficlight_01b", 0xC2617412A35CEF79, {1767.5f, 1117.1f, 2.4f}, {}},
};

std::vector<Vec> makeGrid() {
    std::vector<Vec> grid;
    for (float x = -kArea; x <= kArea; x += kStep)
        for (float y = -kArea; y <= kArea; y += kStep)
            if (x * x + y * y <= kArea * kArea) grid.push_back({x, y, 0});
    return grid;
}

constexpr int kFacing[Probe::kLights] = {0, 6, 3, 5};  // a node each light faces

}  // namespace

void Mod::clear(int junction) { game::clearForcedLight(junction); }
bool Mod::holdGreen(int junction, const Vec& at, int ms) { return game::holdGreen(junction, at, ms); }
void Mod::log(const std::string& text) { modLog(text.c_str()); }
void Mod::say(const std::string& text) {
    log(text);
    if (debug_) showNotification(("junction-fix: " + text).c_str());
}

// ---- settings, keys and menu ------------------------------------------------------------------------------------

void Mod::start(HMODULE module) {
    module_ = module;
    numLock_ = (GetKeyState(VK_NUMLOCK) & 1) != 0;
    buildMenu();
    readConfig();
    log(std::string("junction-fix ") + kVersion + (debug_ ? " loaded, debug on" : " loaded"));
}

// junction-fix.ini beside the .asi, read again when it changes. No file: no debug.
void Mod::readConfig() {
    const bool on = configGetBool(nullptr, "debug", FALSE) || configGetBool("junction-fix", "debug", FALSE);
    if (on != debug_) setDebug(on);
}

void Mod::setDebug(bool on) {
    debug_ = on;
    if (on) {
        if (!claimed_) {
            const int key = kMenuKey;
            claimed_ = inputClaim(module_, "junction-fix", &key, 1, "Open the menu") > 0;
        }
        showNotification("junction-fix: debug on, Page Up opens the menu");
        return;
    }
    closeMenu();
    probe(false);
    showLight();
    if (fix_.forcing()) fix_.stopForcing(ours());
    if (!fix_.on()) fix_.turn(true, ours());  // without the menu nothing could turn it on again
}

// New commands go here. Menu::command runs something, Menu::onOff switches something, and an Item with options of its
// own picks one of several.
void Mod::buildMenu() {
    menu_.add(Menu::onOff("Fix stuck lights", [this] { return fix_.on(); }, [this](bool on) { fix_.turn(on, ours()); }));
    menu_.add(Menu::onOff("Debug view", [this] { return showView_; }, [this](bool on) { showView_ = on; }));
    menu_.add(Menu::command("Test: force a stuck light", [this] { fix_.force(ours(), false, now_); }));
    menu_.add(Menu::command("Test: force it every second", [this] { fix_.force(ours(), true, now_); }));
    menu_.add(Menu::command("Stop test, clear forced lights", [this] { fix_.stopForcing(ours()); }));
    menu_.add(Menu::onOff("Lamp probe", [this] { return probing_; }, [this](bool on) { probe(on); }));
    menu_.add(Menu::command("Northbound lamps look green now", [this] { lampsLook(junction::Green); }));
    menu_.add(Menu::command("Northbound lamps look amber now", [this] { lampsLook(junction::Amber); }));
    menu_.add(Menu::command("Northbound lamps look red now", [this] { lampsLook(junction::Red); }));
    menu_.add(Menu::command("Test: reload the northbound light", [this] { reloadLight(); }));
}

void Mod::onKey(DWORD key) {
    if (key == VK_NUMLOCK) numLock_ = !numLock_;
    else if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) numLock_ = true;
    else if (key == VK_CLEAR) numLock_ = false;  // Num 5 without NumLock
    if (debug_) keys_.push_back(key);
}

void Mod::closeMenu() {
    menu_.close();
    if (inputOwner_) inputOwnerPop(inputOwner_);
    inputOwner_ = 0;
}

void Mod::handleKeys() {
    const std::vector<DWORD> keys = std::move(keys_);
    keys_.clear();
    for (const DWORD key : keys) {
        if (key == kMenuKey) {
            if (menu_.isOpen()) {
                closeMenu();
            } else {
                menu_.open();
                // On top of any other open menu, so ViceMenu, which has the same keys, doesn't move along
                inputOwner_ = inputOwnerPush(module_, "junction-fix", 0);
            }
            continue;
        }
        for (const MenuKey& k : kMenuKeys)
            if (k.vk == key) menu_.press(k.key);
        if (!menu_.isOpen() && inputOwner_) closeMenu();
    }
    if (!menu_.isOpen()) return;
    for (const MenuKey& k : kMenuKeys) blockGameKey(static_cast<int>(k.vk));  // the rest still reaches the game
}

// ---- the lamp probe ---------------------------------------------------------------------------------------------

void Mod::probe(bool on) {
    probing_ = on;
    probe_.stop();
    if (on && near_) startProbe();
}

void Mod::startProbe() {
    probed_ = {};
    Probe::Roots roots;
    for (size_t i = 0; i < roots.size(); ++i) {
        log(format("PROBE light %zu %s", i + 1, g_props[i].model));
        roots[i] = game::probeRoots(g_props[i], [this](const std::string& text) { log(text); });
        if (!roots[i].empty()) probed_[i] = roots[i].front().address;
        else log(format("PROBE light %zu isn't loaded", i + 1));
    }
    probe_.start(roots);
    probeReportAt_ = now_ + kProbeReportEvery;
    probeCheckAt_ = now_ + kProbeCheckEvery;
}

Probe::Colors Mod::nodeColors() const {
    Probe::Colors colors;
    colors.fill(junction::NoLight);
    if (const junction::Junction* j = ours()) {
        for (size_t i = 0; i < colors.size(); ++i) {
            const auto node = j->nodes.find(kFacing[i]);
            if (node != j->nodes.end()) colors[i] = node->second.light;
        }
    }
    return colors;
}

void Mod::stepProbe(int now) {
    if (!probing_) return;
    if (!probe_.on()) startProbe();  // back from a drive
    if (now >= probeCheckAt_) {  // the game loads and drops the lights as it likes
        probeCheckAt_ = now + kProbeCheckEvery;
        bool same = true;
        for (size_t i = 0; i < probed_.size(); ++i)
            same &= probed_[i] ? game::isStillAt(probed_[i], g_props[i].pos) : !game::isLoaded(g_props[i]);
        if (!same) {
            log("PROBE a light was loaded or unloaded, starting again");
            startProbe();
        }
    }
    probe_.step(now, nodeColors(), [this](const std::string& text) { log(text); });
    if (now < probeReportAt_) return;
    probeReportAt_ = now + kProbeReportEvery;
    for (int i = 0; i < Probe::kLights; ++i) log(format("PROBE light %d: ", i + 1) + probe_.progress(i));
}

// Which of the game's scripts' calls force or free lights, anywhere on the map
void Mod::logCalls(int now) {
    if (!watching_) {
        watching_ = true;
        const std::string failed = game::watchScripts();
        log("SCRIPT watching the game's calls for lights" + (failed.empty() ? "" : ", but not" + failed));
    }
    for (const game::ScriptCall& c : game::takeCalls()) {
        if (calls_.size() > 500) calls_.clear();
        Calls& same = calls_[c];
        ++same.count;
        if (same.count > 1 && now - same.loggedAt < kSameCallEvery) continue;
        same.loggedAt = now;
        const junction::Junction* j = ours();
        log("SCRIPT " + game::describe(c) + (j && j->id == c.junction() ? " (this junction)" : "") + format(", time %d", same.count));
    }
}

void Mod::logProbe(const char* when) {
    const Probe::Colors nodes = nodeColors();
    for (int i = 0; i < Probe::kLights; ++i)
        log(format("PROBE %s: light %d, node %s, memory says ", when, i + 1, junction::nameOf(nodes[static_cast<size_t>(i)])) +
            Probe::describe(probe_.votes(i)));
}

// Takes the northbound light out of the world for a second, in case its lamps work again when the game loads it anew
void Mod::reloadLight() {
    if (!near_) return say("Go to Thompson Ave and D St first");
    if (showLightAt_) return;
    if (probe_.on()) logProbe("before the reload");
    game::hideProp(g_props[0], true);
    showLightAt_ = now_ + kHideFor;
    say("TEST reloading the northbound light");
}

void Mod::showLight() {
    if (!showLightAt_) return;
    showLightAt_ = 0;
    game::hideProp(g_props[0], false);
    log("TEST the northbound light is back");
}

// What the player sees at light 1, beside all that the probe reads there, also at the places it found at other lights
void Mod::lampsLook(int color) {
    if (!probe_.on()) return say("Turn on the lamp probe first");
    const int node = nodeColors()[0];
    say(format("The northbound lamps look %s, their node is %s, memory says ", junction::nameOf(color), junction::nameOf(node)) +
        Probe::describe(probe_.votes(0)));
    for (const Probe::Place& p : probe_.places()) {
        int raw = -1;
        const int says = probe_.colorAt(p, 0, &raw);
        log(format("PROBE light 1 reads %02X, %s, at light %d's place ", raw & 0xFF, says < 0 ? "none" : junction::nameOf(says), p.light + 1) +
            Probe::describe(p));
    }
}

// ---- the junctions ----------------------------------------------------------------------------------------------

// Small things are only logged in debug mode and at our junction, or the log would fill up
Log Mod::detail() {
    if (!debug_ || !near_) return {};
    return [this](const std::string& text) { log(text); };
}

const junction::Junction* Mod::ours() const {
    for (const auto& [id, w] : junctions_) {
        if (w.j.phases <= 0) continue;
        for (const auto& [number, n] : w.j.nodes)
            if (distance(n.pos, kCenter) < kOurs) return &w.j;
    }
    return nullptr;
}

// The game says which node is nearest to a place, so asking all over the intersection finds them. Numbers below the
// highest one found exist too.
void Mod::search(int now) {
    static const std::vector<Vec> grid = makeGrid();
    if (now < searchAt_) return;
    for (int i = 0; i < kPlacesAFrame; ++i) {
        if (cell_ == grid.size()) {
            cell_ = 0;
            searchAt_ = now + (near_ ? 5000 : 1000);
            return;
        }
        const Vec at = {origin_.x + grid[cell_].x, origin_.y + grid[cell_].y, origin_.z};
        ++cell_;
        if (debug_ || anyStuck_) game::wakeCarAt(at);
        int id, number;
        if (!game::nodeAt(at, &id, &number)) continue;
        const auto [it, added] = junctions_.try_emplace(id);
        junction::Junction& j = it->second.j;
        if (added) {
            j.id = id;
            j.phases = game::phasesAt(at);
            j.changedAt = now;
            j.at = at;
            if (const Log log = detail()) log(format("junction %d found, %d light phases", id, j.phases));
        }
        if (number > j.highest) j.highest = number;
    }
}

void Mod::readAll(const Vec& player, int now) {
    const Log log = detail();
    anyStuck_ = false;
    for (auto it = junctions_.begin(); it != junctions_.end();) {
        junction::Junction& j = it->second.j;
        for (int n = 0; n <= j.highest; ++n) {
            junction::Reading r;
            if (game::readNode(j.id, n, &r)) j.observe(n, r, now, log);
            else j.lose(n, log);
        }
        if (j.nodes.empty() || distance(j.at, player) > kForget) {
            it = junctions_.erase(it);  // unloaded or far: the search finds it again, maybe by another id
            continue;
        }
        if (j.phases > 0) watch(j, now);
        ++it;
    }
}

void Mod::watch(junction::Junction& j, int now) {
    Watched& w = junctions_.at(j.id);
    j.remember(now);
    if (w.historyAt >= 0 && now >= w.historyAt) {
        w.historyAt = -1;
        log(j.history(now));
    }
    const bool stuck = j.stuck(now);
    anyStuck_ = anyStuck_ || stuck;
    if (stuck && j.stuckSince < 0) {
        j.stuckSince = now - junction::kStuck;
        const std::string text = format("STUCK junction %d at %.1f, %.1f, %.1f", j.id, j.at.x, j.at.y, j.at.z);
        if (near_) log(text);
        else say(text);
        log(j.history(now));
    } else if (!stuck && j.stuckSince >= 0) {
        log(format("RELEASED junction %d after about %.0f s", j.id, (now - j.stuckSince) / 1000.0));
        j.stuckSince = -1;
        w.historyAt = now + 1000;  // a second more, so the line has both sides of it
        log(format("CARS junction %d when released: ", j.id) + game::standingCars(j, kArea));
    } else if (stuck && now >= w.reportAt) {
        w.reportAt = now + kReportEvery;
        log(format("CARS junction %d while stuck: ", j.id) + game::standingCars(j, kArea));
        log(format("junction %d now: ", j.id) + j.line());
    }
}

void Mod::reset() {
    fix_.letGo(ours());
    probe_.stop();
    showLight();
    calls_.clear();
    junctions_.clear();
    cell_ = 0;
    searchAt_ = snapshotAt_ = propsAt_ = 0;
}

void Mod::unload() {
    fix_.letGo(ours());
    showLight();
    if (inputOwner_) inputOwnerPop(inputOwner_);
}

// ---- every frame ------------------------------------------------------------------------------------------------

void Mod::frame() {
    const int now = game::timeMs();
    if (now < now_) {  // the game's clock started again, as with another save
        reset();
        configAt_ = 0;
    }
    now_ = now;
    if (now >= configAt_) {
        configAt_ = now + kConfigEvery;
        readConfig();
    }
    if (debug_) {
        handleKeys();
        logCalls(now);
    } else {
        keys_.clear();
        game::takeCalls();
    }

    Vec player;
    if (!game::playerPosition(&player)) return;
    const bool close = distance(player, kCenter) <= kRange;
    if (close != near_) {
        if (!close) {
            fix_.letGo(ours());
            if (probe_.on()) logProbe("driving away");
            probe_.stop();
            showLight();
        }
        near_ = close;
        cell_ = 0;
        searchAt_ = 0;
    }
    if (close || debug_) {  // elsewhere it only watches, and only in debug mode
        if (cell_ == 0) origin_ = close ? kCenter : player;
        search(now);
        readAll(player, now);
    } else {
        junctions_.clear();
        anyStuck_ = false;
    }
    if (close) fix_.run(ours(), now);
    if (close) stepProbe(now);
    if (showLightAt_ && now >= showLightAt_) showLight();
    if (debug_) draw(player, now);
}

void Mod::draw(const Vec& player, int now) {
    if (near_ && now >= snapshotAt_) {
        snapshotAt_ = now + kReportEvery;
        for (const auto& [id, w] : junctions_)
            if (w.j.phases > 0) log(format("junction %d now: ", id) + w.j.line());
    }
    const bool view = showView_ && near_;
    if (view && now >= propsAt_) {
        propsAt_ = now + kPropsEvery;
        for (game::Prop& prop : g_props) game::findProp(prop);
    }
    std::vector<overlay::Row> rows;
    if (view || menu_.isOpen()) rows.push_back({near_ ? fix_.status() : "not at Thompson / D St", "", overlay::kWhite});
    if (view) {
        const junction::Junction* j = ours();
        if (j) {
            overlay::drawNodes(*j);
            overlay::addJunction(rows, *j, now);
        } else {
            rows.push_back({"no lights found yet", "", overlay::kWhite});
        }
        int number = 0;
        for (const game::Prop& prop : g_props) overlay::drawProp(prop, ++number, player);
    }
    if (probe_.on()) {
        const Probe::Colors nodes = nodeColors();
        for (int i = 0; i < Probe::kLights; ++i)
            rows.push_back({format("light %d, node %s", i + 1, junction::nameOf(nodes[static_cast<size_t>(i)])),
                            Probe::describe(probe_.votes(i)), overlay::kWhite});
    }
    if (menu_.isOpen()) overlay::addMenu(rows, menu_, numLock_);
    overlay::drawPanel(rows);
}
