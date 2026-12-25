// Everything the mod asks the game. Script thread only.
#pragma once
#include <string>
#include <vector>

#include "core/junction.h"
#include "core/probe.h"
#include "main.h"

namespace game {

std::string missingNatives();  // empty when this game build has all of them

int timeMs();
bool playerPosition(Vec* at);

// The junction nearest to AT and the number of its node nearest to AT. FALSE when there's none within 30 m.
bool nodeAt(const Vec& at, int* junction, int* node);
int phasesAt(const Vec& at);
// Only ask for numbers up to the highest one nodeAt gave: whether the game checks the number isn't known.
bool readNode(int junction, int node, junction::Reading* out);
void clearForcedLight(int junction);
bool holdGreen(int junction, const Vec& at, int ms);

void wakeCarAt(const Vec& at);  // gives the car there a handle, so standingCars lists it
std::string standingCars(const junction::Junction& j, float radius);  // for the log

struct Prop {
    const char* model;
    uint64_t key;
    Vec pos;
    Entity entity;
    float heading = -1;  // degrees, below 0 until the prop has a handle
};
void findProp(Prop& prop);

// What a probe of the prop starts from: its object (E) and the entity with the object's components (P), then those of any
// other object at the same spot. Empty when the prop isn't loaded.
std::vector<Probe::Root> probeRoots(const Prop& prop, const Log& log);
bool isLoaded(const Prop& prop);
void hideProp(const Prop& prop, bool hide);  // makes the game take the prop out of the world, or put it back
bool isStillAt(uint64_t object, const Vec& place);  // FALSE when the game has taken it away
Probe::Memory& memory();

// The place on the screen, 0 to 1. FALSE when it's off the screen.
bool toScreen(const Vec& at, float* x, float* y);
void screenSize(float* width, float* height);  // pixels

}  // namespace game
