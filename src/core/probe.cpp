#include "probe.h"

#include <cstring>
#include <set>

namespace {
constexpr size_t kBlocks = 300;        // per light
constexpr size_t kBlocksAFrame = 16;
constexpr size_t kRare = 24;           // a byte that changed more often than this isn't a light
constexpr size_t kMarksKept = 40;
}  // namespace

void Probe::start(int light, const std::vector<Root>& roots) {
    light_ = light;
    blocks_.clear();
    next_ = 0;
    std::set<uint64_t> known;
    const auto add = [&](std::string path, uint64_t address, size_t size) {
        if (blocks_.size() >= kBlocks || !known.insert(address).second) return;
        Block b;
        b.path = std::move(path);
        b.address = address;
        b.bytes.resize(size);
        if (!memory_.read(address, b.bytes.data(), size)) return;
        b.changes.resize(size);
        blocks_.push_back(std::move(b));
    };
    for (const Root& r : roots) add(r.name, r.address, r.size);
    // The nearest first: all that the roots point to, then all that those point to
    for (size_t i = 0; i < blocks_.size() && blocks_.size() < kBlocks; ++i) {
        for (size_t at = 0; at + 8 <= blocks_[i].bytes.size(); at += 8) {
            uint64_t p;
            std::memcpy(&p, blocks_[i].bytes.data() + at, 8);
            if (p < 0x10000 || p >= 1ull << 47 || p % 8 != 0 || memory_.isCode(p)) continue;
            add(blocks_[i].path + format(">%zX", at), p, kBlock);
        }
    }
}

void Probe::look(Block& b, int now) {
    std::vector<uint8_t> bytes(b.bytes.size());
    if (!memory_.read(b.address, bytes.data(), bytes.size())) return;
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (bytes[i] == b.bytes[i] || b.changes[i] > kRare) continue;
        if (++b.changes[i] > kRare) b.last.erase(i);
        else b.last[i].push_back({now, bytes[i]});
    }
    b.bytes = std::move(bytes);
}

void Probe::step(int now) {
    if (!light_ || blocks_.empty()) return;
    for (size_t i = 0; i < kBlocksAFrame && i < blocks_.size(); ++i) {
        look(blocks_[next_], now);
        next_ = (next_ + 1) % blocks_.size();
    }
}

void Probe::mark(int color, int now) {
    if (!light_) return;
    Mark m;
    m.color = color;
    for (Block& b : blocks_) {
        look(b, now);
        m.bytes[b.path] = b.bytes;
    }
    marks_.push_back(std::move(m));
    if (marks_.size() > kMarksKept) marks_.erase(marks_.begin());
}

std::vector<std::string> Probe::candidates() const {
    std::vector<std::string> found;
    std::array<bool, 3> seen{};
    for (const Mark& m : marks_) seen[static_cast<size_t>(m.color)] = true;
    if (seen[0] + seen[1] + seen[2] < 2) return found;
    for (const auto& [path, first] : marks_.front().bytes) {
        std::vector<const std::vector<uint8_t>*> each;
        for (const Mark& m : marks_) {
            const auto it = m.bytes.find(path);
            if (it != m.bytes.end() && it->second.size() == first.size()) each.push_back(&it->second);
        }
        if (each.size() != marks_.size()) continue;
        for (size_t i = 0; i < first.size(); ++i) {
            std::array<int, 3> value = {-1, -1, -1};
            int steady = 0xFF;  // the bits that never differ within a color
            for (size_t k = 0; k < each.size(); ++k) {
                int& v = value[static_cast<size_t>(marks_[k].color)];
                const int now = (*each[k])[i];
                if (v < 0) v = now;
                steady &= ~(v ^ now);
            }
            int differs = 0;
            for (const int a : value)
                for (const int b : value)
                    if (a >= 0 && b >= 0) differs |= a ^ b;
            if (const int bits = steady & differs) {
                std::string text = format("%s+%zX bits %02X:", path.c_str(), i, bits);
                for (int c = 0; c < 3; ++c)
                    if (value[static_cast<size_t>(c)] >= 0)
                        text += format(" %s %02X", junction::nameOf(c), value[static_cast<size_t>(c)] & bits);
                found.push_back(text);
            }
        }
    }
    return found;
}

std::vector<std::string> Probe::slowChanges(int now) const {
    std::vector<std::string> found;
    for (const Block& b : blocks_) {
        for (const auto& [i, changes] : b.last) {
            if (changes.size() < 2) continue;
            std::string text = format("%s+%zX", b.path.c_str(), i);
            for (const Change& c : changes) text += format(" %.1f:%02X", (c.at - now) / 1000.0, c.value);
            found.push_back(text);
        }
    }
    return found;
}
