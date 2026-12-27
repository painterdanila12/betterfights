#pragma once
#include "../core/client.h"
#include "canvas.h"

struct ShopState {
    bool open = false;
    int selected = 0;
};

// Всё поверх мира. match равен nullptr в одиночном мире.
void drawHud(Canvas& canvas, const Game& game, const MatchClient* match, const ShopState& shop, double alpha);

// Игроки и генераторы матча.
std::vector<BoxItem> matchBoxes(const MatchClient& match, double alpha, double time);
