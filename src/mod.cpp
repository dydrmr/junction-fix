#include "mod.h"

#include <iterator>

#include "overlay.h"

namespace {

constexpr char kVersion[] = "0.7.1";
constexpr Vec kCenter = {1748.6f, 1124.0f, 3.6f};  // Thompson Ave and D St
constexpr float kRange = 150;                      // the fix works this far from it
constexpr float kOurs = 40;                        // a node this near to it belongs to the junction to fix
constexpr float kArea = 45, kStep = 3;             // metres round the middle that are searched, and between two places
constexpr int kPlacesAFrame = 20;
constexpr float kForget = 150;                     // metres from the player at which a junction is dropped
constexpr int kReportEvery = 10000, kPropsEvery = 2000, kConfigEvery = 1000;
constexpr int kProbeReportEvery = 60000;
constexpr size_t kProbeLines = 80;              // of each list in the log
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
    probe_.stop();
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
    menu_.add({"Lamp probe", [this](int light) { probe(light); }, {"off", "light 1", "light 2", "light 3", "light 4"},
               [this] { return probe_.light(); }});
    menu_.add(Menu::command("Its lamps look green now", [this] { lampsLook(junction::Green); }));
    menu_.add(Menu::command("Its lamps look amber now", [this] { lampsLook(junction::Amber); }));
    menu_.add(Menu::command("Its lamps look red now", [this] { lampsLook(junction::Red); }));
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

void Mod::probe(int light) {
    if (probe_.light()) reportProbe(now_);
    probe_.stop();
    if (!light) return;
    if (!near_) return say("Go to Thompson Ave and D St first");
    const game::Prop& prop = g_props[light - 1];
    const std::vector<Probe::Root> roots = game::probeRoots(prop, [this](const std::string& text) { log(text); });
    probe_.start(light, roots);  // also without any, so that the menu can go on to the next light
    if (roots.empty()) return say(format("Light %d wasn't found in memory", light));
    candidates_ = probe_.places(light).size();
    probeReportAt_ = now_ + kProbeReportEvery;
    log(format("PROBE light %d %s, %zu blocks", light, prop.model, probe_.blocks()));
}

void Mod::lampsLook(int color) {
    if (!probe_.blocks()) return say("Pick a light at Lamp probe first");
    probe_.mark(color, now_);
    const int light = probe_.light();
    const std::vector<Probe::Place> found = probe_.places(light);
    candidates_ = found.size();
    say(format("PROBE light %d looks %s, %zu marks, %zu places fit", light, junction::nameOf(color), probe_.marks(), found.size()));
    if (const junction::Junction* j = ours()) log("PROBE nodes: " + j->line());
    for (size_t i = 0; i < found.size() && i < kProbeLines; ++i) log("PROBE fits " + Probe::describe(found[i]));
    // What the places that fit another light say about this one: does it know the color it should have?
    for (int other = 1; other <= static_cast<int>(std::size(g_props)); ++other) {
        if (other == light) continue;
        const std::vector<Probe::Place> places = probe_.places(other);
        for (size_t i = 0; i < places.size() && i < kProbeLines; ++i) {
            int raw = -1;
            const int says = probe_.colorAt(places[i], &raw);
            log(format("PROBE compare light %d says %s (%02X) at light %d's place ", light, says < 0 ? "nothing" : junction::nameOf(says),
                       raw & 0xFF, other) + Probe::describe(places[i]));
        }
    }
}

void Mod::reportProbe(int now) {
    probeReportAt_ = now + kProbeReportEvery;
    const std::vector<std::string> slow = probe_.slowChanges(now);
    log(format("PROBE light %d, %zu places change slowly. Seconds ago and the new value of each:", probe_.light(), slow.size()));
    for (size_t i = 0; i < slow.size() && i < kProbeLines; ++i) log("PROBE slow " + slow[i]);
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
    junctions_.clear();
    cell_ = 0;
    searchAt_ = snapshotAt_ = propsAt_ = 0;
}

void Mod::unload() {
    fix_.letGo(ours());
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
    if (debug_) handleKeys();
    else keys_.clear();

    Vec player;
    if (!game::playerPosition(&player)) return;
    const bool close = distance(player, kCenter) <= kRange;
    if (close != near_) {
        if (!close) {
            fix_.letGo(ours());
            probe_.stop();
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
    probe_.step(now);
    if (probe_.light() && now >= probeReportAt_) reportProbe(now);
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
    if (probe_.light())
        rows.push_back({format("probe light %d, %zu marks", probe_.light(), probe_.marks()), format("%zu fit", candidates_),
                        overlay::kWhite});
    if (menu_.isOpen()) overlay::addMenu(rows, menu_, numLock_);
    overlay::drawPanel(rows);
}
