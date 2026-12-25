#include "probe.h"

#include <algorithm>
#include <cstring>

namespace {
constexpr size_t kBlock = 0x200;
constexpr size_t kOpen = 1500;       // blocks read at a time, per light; one that's ruled out makes room for the next
constexpr size_t kQueue = 40000;     // per light
constexpr size_t kHops = 5;
constexpr size_t kOpenAFrame = 16, kReadAFrame = 96;
constexpr size_t kPlaces = 60;       // per light
constexpr int kSettled = 1000;       // ms after a new color before it counts, in case the lamp is later than the node
constexpr int kVisits = 3;           // how often a place has to follow the node to green and to red
constexpr int kVoteEvery = 100;
constexpr int kStrange = 2;          // so often neither green nor red, and a place isn't a lamp after all
constexpr size_t kGreen = junction::Green, kAmber = junction::Amber, kRed = junction::Red;
}  // namespace

void Probe::start(const Roots& roots) {
    stop();
    on_ = true;
    roots_ = roots;
    for (int light = 0; light < kLights; ++light) {
        const auto& own = roots_[static_cast<size_t>(light)];
        for (size_t i = 0; i < own.size(); ++i) {
            if (owner_.emplace(own[i].address, light).second) open(light, {i, {}}, own[i].address, own[i].size);
        }
    }
}

void Probe::stop() {
    on_ = false;
    roots_ = {};
    blocks_.clear();
    for (auto& q : queue_) q.clear();
    open_ = {};
    ruledOut_ = {};
    owner_.clear();
    shared_.clear();
    seen_ = {};
    votes_ = {};
    next_ = 0;
}

// Watches a block, and lines up what it points to
void Probe::open(int light, Way way, uint64_t address, size_t size) {
    std::vector<uint8_t> bytes(size);
    if (!memory_.read(address, bytes.data(), size)) return;
    auto& queue = queue_[static_cast<size_t>(light)];
    for (size_t at = 0; way.hops.size() < kHops && at + 8 <= size && queue.size() < kQueue; at += 8) {
        uint64_t p;
        std::memcpy(&p, bytes.data() + at, 8);
        if (p < 0x10000 || p >= 1ull << 47 || p % 8 != 0 || memory_.isCode(p)) continue;
        Way next = way;
        next.hops.push_back(static_cast<uint16_t>(at));
        queue.push_back({std::move(next), p, address});
    }
    Block b;
    b.light = light;
    b.way = std::move(way);
    b.address = address;
    b.size = size;
    blocks_.push_back(std::move(b));
    ++open_[static_cast<size_t>(light)];
}

// The nearest first: all that the object points to, then all that those point to
void Probe::grow(int light) {
    const auto l = static_cast<size_t>(light);
    for (size_t i = 0; i < kOpenAFrame && open_[l] < kOpen && !queue_[l].empty(); ++i) {
        Pending p = std::move(queue_[l].front());
        queue_[l].pop_front();
        if (shared_.count(p.parent)) continue;
        const auto [known, isNew] = owner_.emplace(p.address, light);
        if (!isNew) {
            if (known->second != light) shared_.insert(p.address);
            continue;
        }
        open(light, std::move(p.way), p.address, kBlock);
    }
}

bool Probe::learn(Block& b, const Log& log) {
    const Seen& seen = seen_[static_cast<size_t>(b.light)];
    const auto color = static_cast<size_t>(seen.color);
    std::vector<uint8_t> bytes(b.size);
    if (!memory_.read(b.address, bytes.data(), b.size)) return false;
    if (b.first[color].empty()) {
        b.first[color] = bytes;
        b.steady[color].assign(b.size, 0xFF);
    }
    for (size_t i = 0; i < b.size; ++i) b.steady[color][i] &= static_cast<uint8_t>(~(b.first[color][i] ^ bytes[i]));
    if (b.lastVisit[color] != seen.visit) {
        b.lastVisit[color] = seen.visit;
        ++b.visits[color];
    }
    if (!b.visits[kGreen] || !b.visits[kRed]) return true;

    const bool sure = b.visits[kGreen] >= kVisits && b.visits[kRed] >= kVisits;
    bool possible = false;
    for (size_t i = 0; i < b.size; ++i) {
        const int bits = b.steady[kGreen][i] & b.steady[kRed][i] & (b.first[kGreen][i] ^ b.first[kRed][i]);
        if (!bits) continue;
        possible = true;
        if (!sure || b.found.count(i)) continue;
        b.found.insert(i);
        Place p;
        p.light = b.light;
        p.root = roots_[static_cast<size_t>(b.light)][b.way.root].name;
        p.way = b.way.hops;
        p.offset = i;
        p.shared = shared_.count(b.address) != 0;
        p.bits = bits;
        if (b.visits[kAmber]) {  // also the bits that only tell amber apart
            const int green = b.first[kGreen][i], amber = b.first[kAmber][i], red = b.first[kRed][i];
            const int all = b.steady[kGreen][i] & b.steady[kAmber][i] & b.steady[kRed][i] & ((green ^ red) | (green ^ amber));
            if (all & bits) {
                p.bits = all;
                p.value[kAmber] = amber & all;
            }
        }
        p.value[kGreen] = b.first[kGreen][i] & p.bits;
        p.value[kRed] = b.first[kRed][i] & p.bits;
        size_t count = 0;
        bool known = false;
        for (const Place& q : places_) {
            count += q.light == p.light;
            known |= q.light == p.light && q.root == p.root && q.way == p.way && q.offset == p.offset;
        }
        if (known || count >= kPlaces) continue;
        log(format("PROBE light %d follows its node at ", p.light + 1) + describe(p));
        places_.push_back(std::move(p));
    }
    return possible || !b.found.empty();
}

void Probe::step(int now, const Colors& nodes, const Log& log) {
    if (!on_) return;
    for (int light = 0; light < kLights; ++light) {
        const auto l = static_cast<size_t>(light);
        Seen& s = seen_[l];
        if (s.color != nodes[l]) s = {nodes[l], now, s.visit + 1, false, false};
        grow(light);
    }
    for (size_t i = 0; i < kReadAFrame && i < blocks_.size(); ++i) {
        if (next_ >= blocks_.size()) next_ = 0;
        Block& b = blocks_[next_];
        const Seen& s = seen_[static_cast<size_t>(b.light)];
        if (s.color >= junction::NoLight || now - s.since < kSettled || learn(b, log)) {
            ++next_;
            continue;
        }
        --open_[static_cast<size_t>(b.light)];
        ++ruledOut_[static_cast<size_t>(b.light)];
        if (next_ + 1 < blocks_.size()) b = std::move(blocks_.back());
        blocks_.pop_back();
    }
    if (now < voteAt_ && voteAt_ - now <= kVoteEvery) return;
    voteAt_ = now + kVoteEvery;
    vote(voteLight_, now, log);
    voteLight_ = (voteLight_ + 1) % kLights;
}

void Probe::vote(int light, int now, const Log& log) {
    const auto l = static_cast<size_t>(light);
    Seen& s = seen_[l];
    const bool settled = s.color < junction::NoLight && now - s.since >= kSettled;
    Votes votes{};
    std::string against;
    for (Place& p : places_) {
        if (p.light != light || p.shared || p.strange >= kStrange) continue;  // a shared place can't be this light's own lamp
        int raw = -1;
        const int says = colorAt(p, light, &raw);
        if (settled && !s.checked && says < 0 && raw >= 0 && s.color != junction::Amber && ++p.strange == kStrange) {
            log(format("PROBE light %d dropped a place that isn't a lamp, ", light + 1) + describe(p));
            continue;
        }
        ++votes[says < 0 ? 3 : static_cast<size_t>(says)];
        const int expected = s.color < junction::NoLight ? p.value[static_cast<size_t>(s.color)] : -1;
        if (expected >= 0 && expected != (raw < 0 ? raw : raw & p.bits))  // amber isn't known at each place
            against += format(" | %s has %02X, ", describe(p).c_str(), raw & 0xFF) + (says < 0 ? "none" : junction::nameOf(says));
    }
    votes_[l] = votes;
    if (!settled) return;
    s.checked = true;
    if (against.empty() || s.told) return;
    s.told = true;
    log(format("PROBE light %d disagrees: its node is %s, its memory says ", light + 1, junction::nameOf(s.color)) + describe(votes) + against);
}

int Probe::colorAt(const Place& p, int light, int* raw) const {
    *raw = -1;
    uint64_t at = 0;
    for (const Root& r : roots_[static_cast<size_t>(light)])
        if (r.name == p.root) at = r.address;
    for (const uint16_t hop : p.way) {
        uint64_t next = 0;
        if (!at || !memory_.read(at + hop, &next, 8)) return -1;
        at = next;
    }
    uint8_t byte = 0;
    if (!at || !memory_.read(at + p.offset, &byte, 1)) return -1;
    *raw = byte;
    for (const size_t c : {kGreen, kRed, kAmber})
        if (p.value[c] == (byte & p.bits)) return static_cast<int>(c);
    return -1;
}

std::string Probe::describe(const Place& p) {
    std::string text = p.root;
    for (const uint16_t hop : p.way) text += format(">%X", hop);
    text += format("+%zX bits %02X:", p.offset, p.bits);
    for (int c = 0; c < 3; ++c)
        if (p.value[static_cast<size_t>(c)] >= 0) text += format(" %s %02X", junction::nameOf(c), p.value[static_cast<size_t>(c)]);
    return p.shared ? text + " (shared by lights)" : text;
}

std::string Probe::describe(const Votes& votes) {
    std::string text;
    for (size_t c = 0; c < votes.size(); ++c)
        if (votes[c]) text += format("%s%d %s", text.empty() ? "" : ", ", votes[c], c < 3 ? junction::nameOf(static_cast<int>(c)) : "none");
    return text.empty() ? "nothing yet" : text;
}

std::string Probe::progress(int light) const {
    const auto l = static_cast<size_t>(light);
    const auto found = std::count_if(places_.begin(), places_.end(), [light](const Place& p) { return p.light == light; });
    return format("%zu blocks open, %zu waiting, %zu ruled out, %d places follow the node", open_[l], queue_[l].size(), ruledOut_[l],
                  static_cast<int>(found));
}
