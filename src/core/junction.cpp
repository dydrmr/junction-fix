#include "junction.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>

float distance(const Vec& a, const Vec& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

std::string format(const char* pattern, ...) {
    char text[512];
    va_list args;
    va_start(args, pattern);
    std::vsnprintf(text, sizeof(text), pattern, args);
    va_end(args);
    return text;
}

namespace junction {
namespace {
constexpr int kHistoryEvery = 100;  // ms
constexpr size_t kHistoryKept = 50;

void tell(const Log& log, const std::string& text) {
    if (log) log(text);
}
}  // namespace

const char* nameOf(int light) {
    switch (light) {
        case Green: return "green";
        case Amber: return "amber";
        case Red: return "red";
        case NoLight: return "no light";
    }
    return "unknown";
}

void Junction::observe(int number, const Reading& r, int now, const Log& detail) {
    const bool timed = r.light >= Green && r.light <= Red && r.seconds >= 0 && r.seconds < 300;  // false for a NaN too
    const float seconds = timed ? r.seconds : -1;
    const auto [it, added] = nodes.try_emplace(number);
    Node& n = it->second;
    if (added) {
        n.number = number;
        n.light = r.light;
        n.since = n.markAt = now;
        n.mark = seconds;
        tell(detail, format("junction %d node %d at %.1f, %.1f, %.1f heading %.0f: %s, timer %.1f", id, number, r.pos.x,
                            r.pos.y, r.pos.z, r.heading, nameOf(r.light), seconds));
    }
    n.pos = r.pos;
    n.heading = r.heading;
    n.count = r.count;
    if (r.light != n.light) {
        tell(detail, format("junction %d node %d: %s -> %s after %s%.0f s", id, number, nameOf(n.light), nameOf(r.light),
                            n.first ? "at least " : "", (now - n.since) / 1000.0));
        n.light = r.light;
        n.since = n.markAt = now;
        n.mark = seconds;
        n.first = false;
        n.restarts = 0;
        ++changes;
        changedAt = now;
    } else if (timed && n.timed() && seconds > n.seconds + 1) {
        ++n.restarts;
        tell(detail, format("junction %d node %d: still %s, but the timer went from %.1f up to %.1f", id, number,
                            nameOf(n.light), n.seconds, seconds));
    }
    n.seconds = seconds;
    // A countdown gets somewhere when it moves by a whole second. Jumping between 11.5 and 11.4 doesn't count.
    if (!timed || n.mark < 0 || std::fabs(seconds - n.mark) >= 1) {
        n.mark = seconds;
        n.markAt = now;
    }
    n.stuck = timed && now - n.markAt >= kStuck;
}

void Junction::lose(int number, const Log& detail) {
    if (nodes.erase(number)) tell(detail, format("junction %d node %d is gone", id, number));
}

bool Junction::stuck(int now) const {
    int timers = 0, frozen = 0;
    for (const auto& [number, n] : nodes) {
        timers += n.timed();
        frozen += n.timed() && n.stuck;
    }
    return timers > 0 && (frozen == timers || now - changedAt >= kNoChange);
}

std::string Junction::line() const {
    std::string text;
    for (const auto& [number, n] : nodes)
        text += format("%s%d %s %.2f count %d", text.empty() ? "" : " | ", number, nameOf(n.light), n.seconds, n.count);
    return text;
}

void Junction::remember(int now) {
    if (now < rememberAt_) return;
    rememberAt_ = now + kHistoryEvery;
    std::string text;
    for (const auto& [number, n] : nodes)
        text += format("%s%c%.2f/%d", text.empty() ? "" : " ", nameOf(n.light)[0], n.seconds, n.count);
    past_.emplace_back(now, text);
    if (past_.size() > kHistoryKept) past_.pop_front();
}

std::string Junction::history(int now) const {
    std::string text = format("HISTORY junction %d, seconds ago, then color, timer and count of each node: ", id);
    for (const auto& [at, entry] : past_) text += format("%.1f ", (at - now) / 1000.0) + entry + " | ";
    return text;
}

}  // namespace junction
