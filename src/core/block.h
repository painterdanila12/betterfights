#pragma once
#include <cstdint>

// Блок занимает один байт. Цвета блоков лежат в shaders/world.metal (kPalette).
using Block = uint8_t;

namespace blocks {
constexpr Block Air = 0;
constexpr Block Core = 1;   // нижний слой плоского мира, не ломается
constexpr Block Slate = 2;  // сланец
constexpr Block Clay = 3;   // глина
constexpr Block Moss = 4;   // мох, основная поверхность
constexpr Block Coral = 5;  // коралловый песок, пятна на поверхности
constexpr Block Chalk = 6;
constexpr Block Amber = 7;
constexpr Block Felt = 8;
constexpr Block Brick = 9;
constexpr Block Straw = 10;
constexpr Block TeamFelt = 11;  // 11-14: войлок четырёх команд
constexpr Block Beacon = 15;    // 15-18: маяки четырёх команд
constexpr int Count = 19;
}  // namespace blocks

enum class Tool : uint8_t { None, Pick, Axe, Shears };

struct BlockInfo {
    const char* name;
    float hardness;  // меньше нуля: сломать нельзя
    bool needsTool;  // без инструмента ломается в 3,3 раза дольше
    Tool tool = Tool::None;
};

constexpr BlockInfo kBlocks[blocks::Count] = {
    {"Воздух", 0, false},
    {"Основа", -1, false},
    {"Сланец", 1.5f, true, Tool::Pick},
    {"Глина", 0.6f, false},
    {"Мох", 0.6f, false},
    {"Коралловый песок", 0.5f, false},
    {"Мел", 0.8f, true, Tool::Pick},
    {"Янтарное дерево", 2, false, Tool::Axe},
    {"Войлок", 0.8f, false, Tool::Shears},
    {"Кирпич", 2, true, Tool::Pick},
    {"Солома", 0.5f, false},
    {"Войлок", 0.8f, false, Tool::Shears},
    {"Войлок", 0.8f, false, Tool::Shears},
    {"Войлок", 0.8f, false, Tool::Shears},
    {"Войлок", 0.8f, false, Tool::Shears},
    {"Маяк", 0.2f, false},
    {"Маяк", 0.2f, false},
    {"Маяк", 0.2f, false},
    {"Маяк", 0.2f, false},
};

constexpr int kSlots = 9;
constexpr Block kHotbar[kSlots] = {blocks::Moss,  blocks::Coral, blocks::Clay,  blocks::Slate, blocks::Chalk,
                                   blocks::Amber, blocks::Felt,  blocks::Brick, blocks::Straw};

constexpr bool isSolid(Block b) { return b != blocks::Air; }
constexpr bool isBeacon(Block b) { return b >= blocks::Beacon && b < blocks::Beacon + 4; }
