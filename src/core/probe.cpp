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

void Probe::stop() {
    light_ = 0;
    blocks_.clear();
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
    m.light = light_;
    m.color = color;
    for (Block& b : blocks_) {
        look(b, now);
        m.bytes[b.path] = b.bytes;
    }
    marks_.push_back(std::move(m));
    if (marks_.size() > kMarksKept) marks_.erase(marks_.begin());
}

size_t Probe::marks() const {
    size_t count = 0;
    for (const Mark& m : marks_) count += m.light == light_;
    return count;
}

std::vector<Probe::Place> Probe::places(int light) const {
    std::vector<Place> found;
    std::vector<const Mark*> marks;
    std::array<bool, 3> seen{};
    for (const Mark& m : marks_) {
        if (m.light != light) continue;
        marks.push_back(&m);
        seen[static_cast<size_t>(m.color)] = true;
    }
    if (seen[0] + seen[1] + seen[2] < 2) return found;
    for (const auto& [path, first] : marks.front()->bytes) {
        std::vector<const std::vector<uint8_t>*> each;
        for (const Mark* m : marks) {
            const auto it = m->bytes.find(path);
            if (it != m->bytes.end() && it->second.size() == first.size()) each.push_back(&it->second);
        }
        if (each.size() != marks.size()) continue;
        for (size_t i = 0; i < first.size(); ++i) {
            Place p;
            p.path = path;
            p.offset = i;
            p.bits = 0xFF;  // the bits that never differ within a color
            for (size_t k = 0; k < each.size(); ++k) {
                int& v = p.value[static_cast<size_t>(marks[k]->color)];
                const int now = (*each[k])[i];
                if (v < 0) v = now;
                p.bits &= ~(v ^ now);
            }
            int differs = 0;
            for (const int a : p.value)
                for (const int b : p.value)
                    if (a >= 0 && b >= 0) differs |= a ^ b;
            p.bits &= differs;
            if (p.bits) found.push_back(std::move(p));
        }
    }
    return found;
}

std::string Probe::describe(const Place& p) {
    std::string text = format("%s+%zX bits %02X:", p.path.c_str(), p.offset, p.bits);
    for (int c = 0; c < 3; ++c)
        if (p.value[static_cast<size_t>(c)] >= 0)
            text += format(" %s %02X", junction::nameOf(c), p.value[static_cast<size_t>(c)] & p.bits);
    return text;
}

int Probe::colorAt(const Place& p, int* raw) const {
    *raw = -1;
    if (marks_.empty() || marks_.back().light != light_) return -1;
    const auto it = marks_.back().bytes.find(p.path);
    if (it == marks_.back().bytes.end() || p.offset >= it->second.size()) return -1;
    *raw = it->second[p.offset];
    int color = -1;
    for (int c = 0; c < 3; ++c) {
        const int v = p.value[static_cast<size_t>(c)];
        if (v < 0 || ((v ^ *raw) & p.bits)) continue;
        if (color >= 0) return -1;  // the place doesn't tell these two apart
        color = c;
    }
    return color;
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
