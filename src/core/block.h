#pragma once
#include <cstdint>

// Блок занимает один байт. Цвета блоков лежат в shaders/world.metal (kPalette).
using Block = uint8_t;

namespace blocks {
constexpr Block Air = 0;
constexpr Block Core = 1;   // нижний слой мира
constexpr Block Slate = 2;  // сланец
constexpr Block Clay = 3;   // глина
constexpr Block Moss = 4;   // мох, основная поверхность
constexpr Block Coral = 5;  // коралловый песок, пятна на поверхности
}  // namespace blocks

constexpr bool isSolid(Block b) { return b != blocks::Air; }
