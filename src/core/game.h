#pragma once
#include <algorithm>
#include <functional>
#include <optional>
#include <vector>

#include "items.h"
#include "player.h"
#include "protocol.h"

struct RayHit {
    int block[3];
    int normal[3];  // грань, в которую попал луч
    double distance;
};

std::optional<RayHit> raycast(const World& world, const double from[3], const double dir[3], double reach);

// Расстояние, на котором луч входит в тело игрока, или -1.
double rayHitsBody(const double from[3], const double dir[3], const double pos[3], double height, double grow, double reach);

struct GameInput : PlayerInput {
    bool attackHeld = false, useHeld = false;
    int attackClicks = 0, useClicks = 0;  // нажатия с прошлого тика
};

// Другой игрок, которого можно ударить.
struct Rival {
    uint8_t id;
    double pos[3];
    double height;
};

// Что игрок сделал за тик. В сетевой игре это уходит на сервер.
struct Action {
    enum Kind : uint8_t { StartBreak, Break, Place, Attack, Use, Shoot } kind;
    int x = 0, y = 0, z = 0;
    int slot = 0;
    uint8_t id = 0;
    int charge = 0;
};

// Правила игры: ломание и установка блоков. Один вызов tick() = 1/20 секунды.
struct Game {
    explicit Game(World& w);

    World& world;
    Player player;
    int slot = 0;
    Item hotbar[kSlots];
    int count[kSlots];
    bool infinite = true;  // блоки не кончаются
    bool canAct = true;    // зритель только смотрит
    std::vector<Rival> rivals;
    std::vector<Action> actions;
    std::function<bool(int, int, int)> canBreak, canPlace;  // пусто: можно везде

    void setCreative(bool on);
    bool creative() const { return creative_; }
    double reach() const { return creative_ ? 5.0 : 4.5; }

    void tick(const GameInput& in);

    // Блок под прицелом для картинки, alpha как у Player::eye.
    std::optional<RayHit> target(double alpha) const;
    // Насколько сломан блок, который ломаем сейчас: от 0 до 1.
    double breaking(const RayHit& hit) const;
    // Натяжение лука от 0 до 1.
    double drawn() const { return std::min(1.0, double(draw_) / kFullDraw); }

private:
    void attack(const GameInput& in);
    const Rival* aimedRival() const;
    void hitBlock(const RayHit& hit, bool restart);
    void destroy(const RayHit& hit);
    void use(bool click);
    double progressPerTick(const RayHit& hit) const;
    bool bow(const GameInput& in);

    bool creative_ = false;
    int draw_ = 0, drawSlot_ = 0;
    bool active_ = false;
    int current_[3] = {0, 0, 0};
    double progress_ = 0;
    int breakDelay_ = 0, placeDelay_ = 0, missDelay_ = 0;
};
