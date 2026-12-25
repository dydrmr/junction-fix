#include "overlay.h"

#include <algorithm>
#include <cmath>

namespace overlay {
namespace {

constexpr float kTextPixels = 12, kRowPixels = 16, kPadPixels = 6;
constexpr uint32_t kProp = 0x4AA8FFFF, kGray = 0xB8BEC8FF, kBack = 0x101418B0, kSelected = 0x4AA8FF60, kWarning = 0xFFC020FF;
constexpr float kLine = 0.002f;

uint32_t colorOf(int light) {
    switch (light) {
        case junction::Green: return 0x30E060FF;
        case junction::Amber: return 0xFFC020FF;
        case junction::Red: return 0xFF5050FF;
        default: return kWhite;
    }
}

float textSize() {
    float width, height;
    game::screenSize(&width, &height);
    return kTextPixels / height;
}

// In short pieces, so that a line with one end off the screen still shows
void line(const Vec& a, const Vec& b, uint32_t color) {
    constexpr int kPieces = 4;
    float lastX = 0, lastY = 0;
    bool last = false;
    for (int i = 0; i <= kPieces; ++i) {
        const float t = static_cast<float>(i) / kPieces;
        float x, y;
        const bool seen = game::toScreen({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}, &x, &y);
        if (seen && last) drawLine(lastX, lastY, x, y, kLine, color);
        last = seen;
        lastX = x;
        lastY = y;
    }
}

void label(const Vec& at, const std::string& text, uint32_t color) {
    float x, y;
    if (game::toScreen(at, &x, &y)) drawText(text.c_str(), x, y, textSize(), color, 1);
}

Vec up(const Vec& v, float metres) { return {v.x, v.y, v.z + metres}; }

std::string countdown(const junction::Node& n) { return n.timed() ? format(" %.1f", n.seconds) : ""; }

void drawNode(const junction::Node& n) {
    const uint32_t color = colorOf(n.light);
    constexpr int kCorners = 12;
    Vec last;
    for (int i = 0; i <= kCorners; ++i) {
        const float a = static_cast<float>(i) * 6.2831853f / kCorners;
        const Vec p = {n.pos.x + std::cos(a) * 1.2f, n.pos.y + std::sin(a) * 1.2f, n.pos.z};
        float x1, y1, x2, y2;
        if (i && game::toScreen(last, &x1, &y1) && game::toScreen(p, &x2, &y2)) drawLine(x1, y1, x2, y2, kLine, color);
        last = p;
    }
    const Vec top = up(n.pos, 2.5f + 0.5f * static_cast<float>(n.number % 3));  // a road's nodes are close together
    line(n.pos, top, color);
    const float heading = n.heading / 57.29578f, dx = -std::sin(heading), dy = std::cos(heading);
    const Vec floor = up(n.pos, 0.3f), tip = {floor.x + dx * 4, floor.y + dy * 4, floor.z};
    line(floor, tip, color);
    for (const float side : {-0.7f, 0.7f}) line(tip, {tip.x - dx - dy * side, tip.y - dy + dx * side, tip.z}, color);
    label(up(top, 0.3f), format("%d %s%s%s", n.number, junction::nameOf(n.light), countdown(n).c_str(), n.stuck ? " stuck" : ""),
          color);
}

}  // namespace

void drawNodes(const junction::Junction& j) {
    for (const auto& [number, n] : j.nodes) drawNode(n);
}

void drawProp(const game::Prop& prop, int number, const Vec& player) {
    const float heading = prop.heading < 0 ? 0 : prop.heading / 57.29578f;
    const float cos = std::cos(heading) * 0.4f, sin = std::sin(heading) * 0.4f;
    const Vec corners[4] = {{cos - sin, sin + cos}, {-cos - sin, -sin + cos}, {-cos + sin, -sin - cos}, {cos + sin, sin - cos}};
    for (int i = 0; i < 4; ++i) {
        const Vec a = {prop.pos.x + corners[i].x, prop.pos.y + corners[i].y, prop.pos.z};
        const Vec b = {prop.pos.x + corners[(i + 1) % 4].x, prop.pos.y + corners[(i + 1) % 4].y, prop.pos.z};
        line(a, b, kProp);
        line(up(a, 6), up(b, 6), kProp);
        line(a, up(a, 6), kProp);
    }
    label(up(prop.pos, 2), format("light %d %s %.0f m%s", number, prop.model, distance(prop.pos, player),
                                  prop.heading < 0 ? "" : format(" heading %.0f", prop.heading).c_str()), kProp);
}

void addJunction(std::vector<Row>& rows, const junction::Junction& j, int now) {
    const auto same = [](const junction::Node& a, const junction::Node& b) {
        return a.light == b.light && a.stuck == b.stuck && a.timed() == b.timed() && std::fabs(a.seconds - b.seconds) < 0.2f &&
               std::abs(a.since - b.since) < 1000;
    };
    for (auto it = j.nodes.begin(); it != j.nodes.end();) {
        const junction::Node& n = it->second;
        int last = n.number;
        while (++it != j.nodes.end() && it->first == last + 1 && same(n, it->second)) last = it->first;
        const std::string numbers = last == n.number ? format("%d", last) : format("%d-%d", n.number, last);
        rows.push_back({numbers + " " + junction::nameOf(n.light) + countdown(n),
                        format("%s%d%s s", n.stuck ? "stuck " : "", (now - (n.stuck ? n.markAt : n.since)) / 1000,
                               n.first && !n.stuck ? "+" : ""),
                        colorOf(n.light)});
    }
}

void addMenu(std::vector<Row>& rows, const Menu& menu, bool numLock) {
    for (size_t i = 0; i < menu.size(); ++i)
        rows.push_back({menu.label(i), menu.value(i), i == menu.selected() ? kWhite : kGray, i == menu.selected()});
    if (!numLock) rows.push_back({"NumLock is off: turn it on", "", kWarning});
}

void drawPanel(const std::vector<Row>& rows) {
    if (rows.empty()) return;
    float width, height;
    game::screenSize(&width, &height);
    const float size = kTextPixels / height, row = kRowPixels / height;
    const float padX = kPadPixels / width, padY = kPadPixels / height;
    float widest = 0;
    for (const Row& r : rows) {
        const float value = r.value.empty() ? 0 : getTextWidth(r.value.c_str(), size) + 2 * padX;
        widest = std::max(widest, getTextWidth(r.text.c_str(), size) + value);
    }
    const float step = 20 / width;  // the countdowns would make the edge tremble otherwise
    const float w = std::ceil(widest / step) * step + 2 * padX, h = static_cast<float>(rows.size()) * row + 2 * padY;
    float y = 0.5f - h / 2;
    drawRect(0, y, w, h, kBack);
    y += padY;
    for (const Row& r : rows) {
        if (r.marked) drawRect(0, y, w, row, kSelected);
        drawText(r.text.c_str(), padX, y, size, r.color, 0);
        if (!r.value.empty()) drawText(r.value.c_str(), w - padX, y, size, r.color, 2);
        y += row;
    }
}

}  // namespace overlay
