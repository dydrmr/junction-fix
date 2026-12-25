// Finds the place in the game's memory that says which lamp of a traffic light is lit. No native gives it, so this reads
// what a light's object leads to over and over, and compares it with what the player says the lamps look like. It only
// reads. A place is named by its way from the object, such as E>58>1A0+14: that is the same for each light.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "junction.h"

class Probe {
public:
    struct Memory {
        virtual ~Memory() = default;
        virtual bool read(uint64_t address, void* out, size_t size) = 0;  // FALSE when it can't be read
        virtual bool isCode(uint64_t address) = 0;                       // in the game's own file: nothing there changes
    };
    struct Root { std::string name; uint64_t address; size_t size; };

    explicit Probe(Memory& memory) : memory_(memory) {}

    void start(int light, const std::vector<Root>& roots);
    void stop();
    int light() const { return light_; }  // 0: off
    void step(int now);                   // each frame, reads a part

    // The player sees COLOR on the light now. Kept when another light is probed, so the lights can be compared.
    void mark(int color, int now);
    size_t blocks() const { return blocks_.size(); }
    size_t marks() const;  // of this light

    // A place whose bits were always the same for a color, and not the same for all colors
    struct Place {
        std::string path;
        size_t offset = 0;
        int bits = 0;
        std::array<int, 3> value = {-1, -1, -1};  // for each color, -1 when it wasn't seen
    };
    std::vector<Place> places(int light) const;
    static std::string describe(const Place& place);
    // The color that a place found on another light gave for this light at the last mark, -1 when it says none
    int colorAt(const Place& place, int* raw) const;
    // The places that change as rarely as a light does, with when they changed to what
    std::vector<std::string> slowChanges(int now) const;

private:
    static constexpr size_t kBlock = 0x200;
    struct Change { int at; uint8_t value; };
    struct Block {
        std::string path;
        uint64_t address;
        std::vector<uint8_t> bytes;
        std::vector<uint16_t> changes;                // how often each byte changed
        std::map<size_t, std::vector<Change>> last;   // of the bytes that changed only a few times
    };
    struct Mark { int light, color; std::map<std::string, std::vector<uint8_t>> bytes; };

    void look(Block& block, int now);

    Memory& memory_;
    int light_ = 0;
    std::vector<Block> blocks_;
    size_t next_ = 0;
    std::vector<Mark> marks_;
};
