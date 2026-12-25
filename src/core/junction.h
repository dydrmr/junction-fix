// A junction as the game reports it, and how to tell that its lights are stuck. No game calls here, so tests can run it.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>

struct Vec { float x = 0, y = 0, z = 0; };
float distance(const Vec& a, const Vec& b);

using Log = std::function<void(const std::string&)>;
std::string format(const char* pattern, ...);

namespace junction {

constexpr int kStuck = 20000;     // ms a countdown gets nowhere before it's called stuck
constexpr int kNoChange = 90000;  // ms without any new color before a junction is called stuck, whatever its countdown does

enum Light { Green, Amber, Red, NoLight };
const char* nameOf(int light);

struct Reading {  // what the game says about one node
    Vec pos;
    float heading = 0;  // degrees, the way cars drive in
    int count = 0;      // goes up and down like a number of cars, not checked
    int light = NoLight;
    float seconds = -1;  // until the light changes
};

struct Node {
    Vec pos;
    float heading = 0;
    int number = 0, count = 0, light = NoLight;
    float seconds = -1;  // below 0: no countdown
    int since = 0;       // when it got this color
    bool first = true;   // it had this color before the mod first looked
    int restarts = 0;    // how often the countdown went up without a new color
    float mark = -1;     // the countdown when it last got somewhere, and when that was
    int markAt = 0;
    bool stuck = false;

    bool timed() const { return seconds >= 0; }
};

struct Junction {
    int id = 0, phases = 0, highest = -1;
    Vec at;
    std::map<int, Node> nodes;
    int changes = 0, changedAt = 0;  // new colors seen
    int stuckSince = -1;             // -1: not stuck

    // DETAIL gets the small things (each new color), may be empty
    void observe(int number, const Reading& reading, int now, const Log& detail);
    void lose(int number, const Log& detail);
    bool stuck(int now) const;
    std::string line() const;  // every node on one line

    // The last seconds of it, a line for the log
    void remember(int now);
    std::string history(int now) const;

private:
    std::deque<std::pair<int, std::string>> past_;
    int rememberAt_ = 0;
};

}  // namespace junction
