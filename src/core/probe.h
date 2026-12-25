// Finds the place in the game's memory that says which lamp of a traffic light is lit. No native gives it, so this reads
// what each light's object leads to over and over, and keeps the bits that follow the light's node: one value whenever it's
// green, another whenever it's red. A lamp that later disagrees with its node then shows up. It only reads memory.
// A place is named by its way from the object, such as E>58>1A0+14.
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "junction.h"

class Probe {
public:
    static constexpr int kLights = 4;
    using Colors = std::array<int, kLights>;  // of the lights' nodes, junction::NoLight when not known

    struct Memory {
        virtual ~Memory() = default;
        virtual bool read(uint64_t address, void* out, size_t size) = 0;  // FALSE when it can't be read
        virtual bool isCode(uint64_t address) = 0;                       // in the game's own file: nothing there changes
    };
    struct Root { std::string name; uint64_t address; size_t size; };
    using Roots = std::array<std::vector<Root>, kLights>;

    explicit Probe(Memory& memory) : memory_(memory) {}

    void start(const Roots& roots);  // keeps the places found before
    void stop();
    bool on() const { return on_; }
    void step(int now, const Colors& nodes, const Log& log);  // each frame, reads a part

    struct Place {
        int light = 0;
        std::string root;
        std::vector<uint16_t> way;  // the pointers to follow
        size_t offset = 0;
        int bits = 0;
        int strange = 0;            // how often it had none of its values
        bool shared = false;        // more than one light leads there
        std::array<int, 3> value = {-1, -1, -1};  // for each color, -1 when it had no steady one
    };
    const std::vector<Place>& places() const { return places_; }
    static std::string describe(const Place& place);
    // The color PLACE has now at LIGHT, which may be another one than it was found at. -1 when it's none of the known ones.
    int colorAt(const Place& place, int light, int* raw) const;

    // How many of the light's places say each color; the last one counts those that say none
    using Votes = std::array<int, 4>;
    const Votes& votes(int light) const { return votes_[static_cast<size_t>(light)]; }
    static std::string describe(const Votes& votes);
    std::string progress(int light) const;

private:
    struct Way { size_t root = 0; std::vector<uint16_t> hops; };
    struct Pending { Way way; uint64_t address, parent; };
    struct Block {
        int light;
        Way way;
        uint64_t address;
        size_t size;
        std::array<std::vector<uint8_t>, 3> first, steady;  // per color: the first value, and the bits that never differed from it
        std::array<int, 3> visits = {0, 0, 0}, lastVisit = {0, 0, 0};
        std::unordered_set<size_t> found;
    };
    struct Seen { int color = junction::NoLight, since = 0, visit = 0; bool checked = false, told = false; };

    void grow(int light);
    void open(int light, Way way, uint64_t address, size_t size);
    bool learn(Block& block, const Log& log);  // FALSE when nothing in it can be a lamp
    void vote(int light, int now, const Log& log);

    Memory& memory_;
    bool on_ = false;
    Roots roots_;
    std::vector<Block> blocks_;
    std::array<std::deque<Pending>, kLights> queue_;
    std::array<size_t, kLights> open_{}, ruledOut_{};
    std::unordered_map<uint64_t, int> owner_;   // the light that reached an address first
    std::unordered_set<uint64_t> shared_;       // reached from more than one light: the engine's, not a light's own
    std::array<Seen, kLights> seen_;
    std::array<Votes, kLights> votes_{};
    std::vector<Place> places_;
    size_t next_ = 0;
    int voteAt_ = 0, voteLight_ = 0;
};
