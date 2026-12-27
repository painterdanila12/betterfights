#include "game.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr int kBreakDelay = 5;   // пауза после сломанного блока
constexpr int kPlaceDelay = 4;   // повтор установки при удержании
constexpr int kMissDelay = 10;   // пауза после удара по воздуху
constexpr double kAttackReach = 3;
}  // namespace

Game::Game(World& w) : world(w) {
    std::copy(kHotbar, kHotbar + kSlots, hotbar);
    std::fill(count, count + kSlots, 1);
}

// Идём по клеткам, которые пересекает луч.
std::optional<RayHit> raycast(const World& w, const double from[3], const double dir[3], double reach) {
    RayHit hit{};
    int step[3];
    double next[3], delta[3];
    for (int i = 0; i < 3; ++i) {
        hit.block[i] = int(std::floor(from[i]));
        step[i] = dir[i] > 0 ? 1 : -1;
        if (dir[i] == 0) {
            next[i] = delta[i] = std::numeric_limits<double>::infinity();
        } else {
            delta[i] = std::abs(1 / dir[i]);
            next[i] = (dir[i] > 0 ? hit.block[i] + 1 - from[i] : from[i] - hit.block[i]) * delta[i];
        }
    }
    for (;;) {
        if (isSolid(w.blockAt(hit.block[0], hit.block[1], hit.block[2]))) return hit;
        const int a = next[0] < next[1] ? (next[0] < next[2] ? 0 : 2) : (next[1] < next[2] ? 1 : 2);
        if (next[a] > reach) return std::nullopt;
        hit.distance = next[a];
        next[a] += delta[a];
        hit.block[a] += step[a];
        std::fill(hit.normal, hit.normal + 3, 0);
        hit.normal[a] = -step[a];
    }
}

std::optional<RayHit> Game::target(double alpha) const {
    double eye[3], dir[3];
    player.eye(alpha, eye);
    player.direction(dir);
    return raycast(world, eye, dir, reach());
}

void Game::setCreative(bool on) {
    creative_ = player.canFly = on;
    active_ = false;
}

double Game::breaking(const RayHit& hit) const {
    return active_ && std::equal(current_, current_ + 3, hit.block) ? std::min(progress_, 1.0) : 0;
}

double Game::progressPerTick(const RayHit& h) const {
    if (canBreak && !canBreak(h.block[0], h.block[1], h.block[2])) return 0;
    return breakPerTick(world.blockAt(h.block[0], h.block[1], h.block[2]), hotbar[slot], player.onGround);
}

void Game::destroy(const RayHit& h) {
    active_ = false;
    progress_ = 0;
    if (world.setBlock(h.block[0], h.block[1], h.block[2], blocks::Air))
        actions.push_back({Action::Break, h.block[0], h.block[1], h.block[2]});
}

void Game::hitBlock(const RayHit& hit, bool restart) {
    if (creative_) {
        destroy(hit);
        breakDelay_ = kBreakDelay;
        return;
    }
    if (restart || !active_ || !std::equal(current_, current_ + 3, hit.block)) {
        std::copy(hit.block, hit.block + 3, current_);
        active_ = true;
        progress_ = 0;
        actions.push_back({Action::StartBreak, hit.block[0], hit.block[1], hit.block[2]});
        if (progressPerTick(hit) >= 1) destroy(hit);
        return;
    }
    progress_ += progressPerTick(hit);
    if (progress_ >= 1 - 1e-5) {
        destroy(hit);
        breakDelay_ = kBreakDelay;
    }
}

double rayHitsBody(const double from[3], const double dir[3], const double pos[3], double height, double grow, double reach) {
    const double half = Player::kHalfWidth + grow;
    const double lo[3] = {pos[0] - half, pos[1] - grow, pos[2] - half};
    const double hi[3] = {pos[0] + half, pos[1] + height + grow, pos[2] + half};
    double enter = 0, leave = reach;
    for (int a = 0; a < 3; ++a) {
        if (std::abs(dir[a]) < 1e-9) {
            if (from[a] < lo[a] || from[a] > hi[a]) return -1;
            continue;
        }
        double t0 = (lo[a] - from[a]) / dir[a], t1 = (hi[a] - from[a]) / dir[a];
        if (t0 > t1) std::swap(t0, t1);
        enter = std::max(enter, t0);
        leave = std::min(leave, t1);
    }
    return enter <= leave ? enter : -1;
}

// Игрок под прицелом, если он ближе блока и до него можно дотянуться.
const Rival* Game::aimedRival() const {
    double eye[3], dir[3], best = kAttackReach;
    player.eye(1, eye);
    player.direction(dir);
    if (const auto hit = target(1)) best = std::min(best, hit->distance);
    const Rival* found = nullptr;
    for (const Rival& r : rivals) {
        const double d = rayHitsBody(eye, dir, r.pos, r.height, 0.1, best);
        if (d >= 0) best = d, found = &r;
    }
    return found;
}

void Game::attack(const GameInput& in) {
    if (missDelay_ > 0) --missDelay_;
    for (int i = 0; i < in.attackClicks && missDelay_ == 0; ++i) {
        if (const Rival* rival = aimedRival()) {
            Action a{Action::Attack};
            a.id = rival->id;
            actions.push_back(a);
            if (player.sprinting) {  // удар с разбега гасит бег
                player.vel[0] *= 0.6;
                player.vel[2] *= 0.6;
                player.sprinting = false;
            }
        } else if (const auto hit = target(1)) {
            const bool same = active_ && std::equal(current_, current_ + 3, hit->block);
            if (!same) hitBlock(*hit, true);
        } else if (!creative_) {
            missDelay_ = kMissDelay;
        }
    }
    if (!in.attackHeld) {
        missDelay_ = 0;
        active_ = false;
        return;
    }
    if (missDelay_ > 0) return;
    if (breakDelay_ > 0) {
        --breakDelay_;
        return;
    }
    if (aimedRival()) {
        active_ = false;
        return;
    }
    if (const auto hit = target(1)) hitBlock(*hit, false);
    else active_ = false;
}

void Game::use(bool click) {
    placeDelay_ = kPlaceDelay;
    const Item item = hotbar[slot];
    if (count[slot] <= 0) return;
    if (!isBlockItem(item)) {
        Action a{Action::Use};
        a.slot = slot;
        if (click && (item == items::Stew || item == items::Bomb)) actions.push_back(a);
        return;
    }
    const auto hit = target(1);
    if (!hit) return;
    const int x = hit->block[0] + hit->normal[0], y = hit->block[1] + hit->normal[1],
              z = hit->block[2] + hit->normal[2];
    if (isSolid(world.blockAt(x, y, z)) || player.overlapsBlock(x, y, z)) return;
    if (canPlace && !canPlace(x, y, z)) return;
    for (const Rival& r : rivals)
        if (Player::boxOverlapsBlock(r.pos, r.height, x, y, z)) return;
    if (!world.setBlock(x, y, z, item)) return;
    actions.push_back({Action::Place, x, y, z, slot});
    if (!infinite && --count[slot] == 0) hotbar[slot] = items::None;
}

// Лук натягивается, пока держат кнопку, и стреляет, когда её отпустили.
bool Game::bow(const GameInput& in) {
    const bool ready = hotbar[slot] == items::Bow && std::find(hotbar, hotbar + kSlots, items::Arrows) != hotbar + kSlots;
    if (!ready || (draw_ > 0 && drawSlot_ != slot)) {
        draw_ = 0;
        return hotbar[slot] == items::Bow;
    }
    if (in.useHeld || in.useClicks > 0) {
        drawSlot_ = slot;
        draw_ = std::min(draw_ + 1, kFullDraw);
    } else if (draw_ > 0) {
        Action a{Action::Shoot};
        a.slot = slot;
        a.charge = draw_;
        if (draw_ >= 4) actions.push_back(a);
        draw_ = 0;
    }
    return true;
}

void Game::tick(const GameInput& in) {
    if (canAct && bow(in)) {
        attack(in);
        PlayerInput walk = in;
        if (draw_ > 0) walk.forward *= 0.3f, walk.right *= 0.3f, walk.sprint = false;
        return player.tick(walk, world);
    }
    if (canAct) {
        if (placeDelay_ > 0) --placeDelay_;
        for (int i = 0; i < in.useClicks; ++i) use(true);
        if (in.useHeld && placeDelay_ == 0 && !active_) use(false);
        attack(in);
    } else {
        active_ = false;
    }
    player.tick(in, world);
}
