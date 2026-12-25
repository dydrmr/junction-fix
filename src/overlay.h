// What debug mode draws: the nodes and the light props in the world, and one small panel with the lights and the menu.
#pragma once
#include <string>
#include <vector>

#include "core/junction.h"
#include "core/menu.h"
#include "vicehook/game.h"

namespace overlay {

struct Row {
    std::string text, value;  // VALUE is set against the right edge
    uint32_t color;
    bool marked = false;
};

// The nodes of one road share a row while they show the same
void addJunction(std::vector<Row>& rows, const junction::Junction& j, int now);
void addMenu(std::vector<Row>& rows, const Menu& menu, bool numLock);

void drawNodes(const junction::Junction& j);
void drawProp(const game::Prop& prop, int number, const Vec& player);
// Against the left edge, halfway down, in 12 pixel text
void drawPanel(const std::vector<Row>& rows);

constexpr uint32_t kWhite = 0xFFFFFFFF;

}  // namespace overlay
