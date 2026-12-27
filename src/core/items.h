#pragma once
#include "block.h"

// Номера меньше 64 - это блоки, остальные - предметы.
using Item = uint8_t;

namespace items {
constexpr Item None = 0;
constexpr Item Sword1 = 64, Sword2 = 65, Sword3 = 66;
constexpr Item Pick1 = 67, Pick2 = 68;
constexpr Item Axe1 = 69, Axe2 = 70;
constexpr Item Shears = 71, Stew = 72;
constexpr Item Bow = 73, Arrows = 74, Bomb = 75;
constexpr Item Count = 76;
}  // namespace items

constexpr bool isBlockItem(Item i) { return i > 0 && i < 64; }

constexpr const char* itemName(Item i) {
    if (i < blocks::Count) return i ? kBlocks[i].name : "";
    constexpr const char* names[] = {"Деревянный меч", "Латунный меч", "Рубиновый меч", "Кирка",   "Крепкая кирка",
                                     "Топор",          "Крепкий топор", "Ножницы",       "Похлёбка",
                                     "Лук",            "Стрелы",       "Гремучка"};
    return i >= 64 && i < items::Count ? names[i - 64] : "";
}

constexpr float attackDamage(Item i) {
    switch (i) {
        case items::Sword1: return 4;
        case items::Sword2: return 6;
        case items::Sword3: return 7;
        case items::Axe1: case items::Axe2: return 3;
        case items::Pick1: case items::Pick2: return 2;
        default: return 1;
    }
}

// Какая доля блока ломается за тик.
constexpr double breakPerTick(Block b, Item held, bool onGround) {
    const BlockInfo& info = kBlocks[b];
    if (info.hardness < 0) return 0;
    Tool tool = Tool::None;
    double speed = 1;
    if (held == items::Pick1 || held == items::Pick2) tool = Tool::Pick, speed = held == items::Pick1 ? 4 : 8;
    if (held == items::Axe1 || held == items::Axe2) tool = Tool::Axe, speed = held == items::Axe1 ? 4 : 8;
    if (held == items::Shears) tool = Tool::Shears, speed = 5;
    const bool fits = tool != Tool::None && tool == info.tool;
    if (!fits) speed = 1;
    if (!onGround) speed /= 5;  // в воздухе впятеро медленнее
    return speed / double(info.hardness) / (info.needsTool && !fits ? 100 : 30);
}

enum Resource : uint8_t { Copper, Brass, Opal, Ruby, kResources };
constexpr const char* kResourceNames[kResources] = {"медь", "латунь", "опал", "рубин"};

enum class Offer : uint8_t {
    Felt, Amber, Slate, Brick, Sword2, Sword3, Shears, Pick1, Pick2, Axe1, Axe2, Armor1, Armor2, Stew,
    Bow, Arrows, Bomb, TeamSharp, TeamGuard, TeamForge, TeamTrap, Count
};

struct OfferInfo {
    const char* name;
    Resource resource;
    int price;
};

constexpr OfferInfo kOffers[int(Offer::Count)] = {
    {"Войлок ×16", Copper, 5},
    {"Янтарное дерево ×12", Brass, 4},
    {"Сланец ×8", Copper, 16},
    {"Кирпич ×4", Ruby, 2},
    {"Латунный меч", Brass, 8},
    {"Рубиновый меч", Ruby, 4},
    {"Ножницы", Copper, 18},
    {"Кирка", Copper, 12},
    {"Крепкая кирка", Brass, 6},
    {"Топор", Copper, 12},
    {"Крепкий топор", Brass, 6},
    {"Латунная броня", Brass, 14},
    {"Рубиновая броня", Ruby, 6},
    {"Похлёбка: +6 здоровья", Brass, 3},
    {"Лук", Brass, 12},
    {"Стрелы ×8", Brass, 2},
    {"Гремучка", Brass, 5},
    {"Команде: острые мечи", Opal, 5},
    {"Команде: прочная броня", Opal, 4},
    {"Команде: быстрый горн", Opal, 3},
    {"Команде: ловушка у маяка", Opal, 1},
};
