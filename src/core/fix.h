// Gets a stuck junction going again, and the tests that make one stick on purpose.
//
// Three ways, the mildest first: end a forced light once, end it every frame in case something forces it again and
// again, or give the red road green for a while and then let go. A way counts as working when the countdown or a color
// moves while it's tried. The way that worked goes first the next time, but when the lights stick again within a minute
// the next way gets its turn.
#pragma once
#include <string>

#include "junction.h"

struct Lights {  // what the game lets us do to a junction's lights
    virtual ~Lights() = default;
    virtual void clear(int junction) = 0;                                 // ends a forced light
    virtual bool holdGreen(int junction, const Vec& at, int ms) = 0;      // for the road of the node nearest AT
    virtual void log(const std::string& text) = 0;
    virtual void say(const std::string& text) = 0;                        // the log and, in debug mode, the screen
};

class Fix {
public:
    explicit Fix(Lights& lights) : lights_(lights) {}

    // Each frame, with the junction to fix or null
    void run(const junction::Junction* j, int now);
    // Lets go of everything: the player left, or the mod unloads
    void letGo(const junction::Junction* j);

    bool on() const { return on_; }
    void turn(bool on, const junction::Junction* j);
    std::string status() const { return on_ ? status_ : "fix off"; }

    // Forces a red road green for up to 90 seconds: once, or again every second as whatever causes the bug may do
    void force(const junction::Junction* j, bool again, int now);
    void stopForcing(const junction::Junction* j);
    bool forcing() const { return forced_; }

private:
    enum Way { None, Once, EveryFrame, GiveGreen };
    static const char* nameOf(Way way);
    void start(const junction::Junction& j, Way way, int now);
    void stop(const junction::Junction& j);
    void giveGreen(const junction::Junction& j, int now);
    bool moved(const junction::Junction& j) const;
    void keepForcing(int now);

    Lights& lights_;
    bool on_ = true, gaveUp_ = false, confirmed_ = false;
    Way way_ = None, worked_ = None;
    int startedAt_ = 0, workedAt_ = 0, changes_ = 0, greenUntil_ = 0;
    std::string status_ = "watching";

    bool forced_ = false, forcedAgain_ = false;
    int forcedId_ = 0, forcedUntil_ = 0, forceNext_ = 0;
    Vec forcedAt_;
};
