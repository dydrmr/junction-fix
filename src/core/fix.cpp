#include "fix.h"

using junction::Junction;
using junction::Node;

namespace {
constexpr int kTry = 15000;         // ms each way gets
constexpr int kGreen = 15000;       // ms of green for each road
constexpr int kAgain = 60000;       // ms: stuck again sooner than this after a way worked, and the next way gets its turn
constexpr int kForce = 90000;       // ms a test lasts at most
constexpr int kForceAgain = 1000;   // ms between two of the test that repeats
constexpr int kForceShort = 5000;   // ms each of those holds

const Node* redNode(const Junction& j) {
    for (const auto& [number, n] : j.nodes)
        if (n.timed() && n.light == junction::Red) return &n;
    return nullptr;
}
}  // namespace

const char* Fix::nameOf(Way way) {
    switch (way) {
        case Once: return "clear once";
        case EveryFrame: return "clear every frame";
        case GiveGreen: return "green for the red road";
        case None: break;
    }
    return "nothing";
}

bool Fix::moved(const Junction& j) const {
    if (j.changes > changes_) return true;
    if (way_ == GiveGreen) return false;  // a new countdown alone could come from the call itself
    for (const auto& [number, n] : j.nodes)
        if (n.timed() && n.markAt > startedAt_) return true;
    return false;
}

void Fix::giveGreen(const Junction& j, int now) {
    greenUntil_ = now + kGreen;
    const Node* red = redNode(j);
    if (!red) return lights_.log("FIX no road is red");
    lights_.clear(j.id);
    // The game picks the node nearest to the place it gets, so a node's own place names that node
    const bool taken = lights_.holdGreen(j.id, red->pos, kGreen);
    lights_.log(format("FIX green asked for the road of node %d, the game %s", red->number, taken ? "took it" : "refused"));
}

void Fix::start(const Junction& j, Way way, int now) {
    way_ = way;
    startedAt_ = now;
    changes_ = j.changes;
    confirmed_ = false;
    status_ = std::string("trying ") + nameOf(way);
    lights_.log("FIX " + status_);
    if (way == GiveGreen) giveGreen(j, now);
    else lights_.clear(j.id);
}

void Fix::stop(const Junction& j) {
    if (way_ != None) lights_.clear(j.id);
    way_ = None;
}

void Fix::run(const Junction* j, int now) {
    keepForcing(now);  // first, so that a clear in this frame comes after it
    if (!j || !on_) return;
    if (way_ == None) {
        if (gaveUp_ && j->changes > changes_) {
            gaveUp_ = false;
            status_ = "watching";
        }
        if (gaveUp_ || !j->stuck(now)) return;
        lights_.log(format("FIX junction %d is stuck", j->id));
        Way way = worked_ == None ? Once : worked_;
        if (worked_ != None && way != GiveGreen && now - workedAt_ < kAgain) way = static_cast<Way>(way + 1);
        return start(*j, way, now);
    }
    if (way_ == EveryFrame) lights_.clear(j->id);
    if (!confirmed_) {
        if (moved(*j)) {
            const std::string text = format("Lights moved %.1f s after: %s", (now - startedAt_) / 1000.0, nameOf(way_));
            if (worked_ == way_) lights_.log(text);  // on the screen only the first time
            else lights_.say(text);
            confirmed_ = true;
            worked_ = way_;
            workedAt_ = now;
            status_ = std::string("working: ") + nameOf(way_);
        } else if (now - startedAt_ >= kTry) {
            lights_.log(std::string("FIX no effect from: ") + nameOf(way_));
            if (way_ != GiveGreen) return start(*j, static_cast<Way>(way_ + 1), now);
            stop(*j);
            gaveUp_ = true;
            status_ = "gave up";
            lights_.say("None of the three ways moved the lights");
        }
    } else if (way_ == Once || (way_ == GiveGreen && now >= greenUntil_)) {  // done: let go and watch again
        stop(*j);
        status_ = std::string("watching, last: ") + nameOf(worked_);
    } else if (j->stuck(now)) {  // it worked and then stopped working
        lights_.log(std::string("FIX stuck again during: ") + nameOf(way_));
        start(*j, GiveGreen, now);
    }
}

void Fix::letGo(const Junction* j) {
    if (j && (way_ != None || forced_)) lights_.clear(j->id);
    if (way_ != None) status_ = "watching";
    way_ = None;
    forced_ = false;
}

void Fix::turn(bool on, const Junction* j) {
    if (j) stop(*j);
    way_ = worked_ = None;
    on_ = on;
    gaveUp_ = false;
    status_ = "watching";
    lights_.log(on ? "FIX turned on" : "FIX turned off");
}

void Fix::force(const Junction* j, bool again, int now) {
    if (!j) return lights_.say("Go to Thompson Ave and D St first");
    if (way_ != None) return lights_.say("The fix is busy, try again in a moment");
    const Node* red = redNode(*j);
    if (!red) return lights_.say("No road is red right now, try again");
    forced_ = true;
    forcedAgain_ = again;
    forcedId_ = j->id;
    forcedAt_ = red->pos;
    forcedUntil_ = now + kForce;
    forceNext_ = now + kForceAgain;
    const bool taken = lights_.holdGreen(forcedId_, forcedAt_, again ? kForceShort : kForce);
    lights_.say(format("TEST%s: green forced for the road of node %d, the game %s", again ? " every second" : "",
                       red->number, taken ? "took it" : "refused"));
}

void Fix::stopForcing(const Junction* j) {
    forced_ = false;
    if (!j) return lights_.say("Go to Thompson Ave and D St first");
    lights_.clear(j->id);
    lights_.say("TEST stopped, forced lights cleared");
}

void Fix::keepForcing(int now) {
    if (!forced_) return;
    if (now >= forcedUntil_) {
        forced_ = false;
        lights_.log("TEST over");
    } else if (forcedAgain_ && now >= forceNext_) {
        forceNext_ = now + kForceAgain;
        lights_.holdGreen(forcedId_, forcedAt_, kForceShort);
    }
}
