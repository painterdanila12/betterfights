#pragma once
#include <string>

#include "player.h"

// Плоский мир на диске: только изменённые чанки и место игрока.
bool saveWorld(const std::string& path, const World& world, const Player& player);
// Вызывать до первого world.update(). Испорченный файл не читает и вернёт false.
bool loadWorld(const std::string& path, World& world, Player& player);
