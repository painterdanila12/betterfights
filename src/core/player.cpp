#include "player.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr double kGravity = 26, kJumpSpeed = 8.4, kWalk = 5, kRun = 8.5, kFly = 14, kFlyFast = 60;
constexpr double kEps = 1e-6;
int cell(double v) { return int(std::floor(v)); }
}  // namespace

void Player::look(float dx, float dy) {
    yaw = std::remainder(yaw + dx, 2 * float(M_PI));
    pitch = std::clamp(pitch - dy, -1.55f, 1.55f);
}

bool Player::collides(const World& w) const {
    const int x0 = cell(pos[0] - kHalfWidth), x1 = cell(pos[0] + kHalfWidth - kEps);
    const int y0 = cell(pos[1]), y1 = cell(pos[1] + kHeight - kEps);
    const int z0 = cell(pos[2] - kHalfWidth), z1 = cell(pos[2] + kHalfWidth - kEps);
    for (int y = y0; y <= y1; ++y)
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
                if (isSolid(w.blockAt(x, y, z))) return true;
    return false;
}

void Player::moveAxis(int a, double delta, const World& w) {
    const double lo = a == 1 ? 0 : kHalfWidth, hi = a == 1 ? kHeight : kHalfWidth;
    while (delta != 0) {
        // Шаг меньше блока, поэтому на большой скорости сквозь стены не пролетаем.
        const double s = std::clamp(delta, -0.5, 0.5);
        delta -= s;
        pos[a] += s;
        if (!collides(w)) continue;
        // Встаём вплотную к грани блока, в который упёрлись.
        if (s > 0) pos[a] = std::floor(pos[a] + hi - kEps) - hi;
        else pos[a] = std::floor(pos[a] - lo) + 1 + lo;
        if (a == 1 && s < 0) onGround = true;
        vel[a] = 0;
        return;
    }
}

void Player::step(double dt, const PlayerInput& in, const World& world) {
    // Пока земля под ногами не загружена, ждём, чтобы не провалиться.
    if (!world.isLoaded(cell(pos[0]), cell(pos[1]), cell(pos[2])) ||
        !world.isLoaded(cell(pos[0]), cell(pos[1]) - 1, cell(pos[2])))
        return;

    const double s = std::sin(yaw), c = std::cos(yaw);
    double wx = s * in.forward + c * in.right, wz = -c * in.forward + s * in.right;
    const double len = std::hypot(wx, wz);
    if (len > 1) wx /= len, wz /= len;

    const double speed = flying ? (in.fast ? kFlyFast : kFly) : (in.fast ? kRun : kWalk);
    const double grip = 1 - std::exp(-dt * (flying || onGround ? 14 : 4));
    vel[0] += (wx * speed - vel[0]) * grip;
    vel[2] += (wz * speed - vel[2]) * grip;

    if (flying) {
        vel[1] += (in.up * speed - vel[1]) * grip;
    } else {
        if (in.jump && onGround) vel[1] = kJumpSpeed;
        vel[1] = std::max(vel[1] - kGravity * dt, -60.0);
    }

    onGround = false;
    moveAxis(1, vel[1] * dt, world);
    moveAxis(0, vel[0] * dt, world);
    moveAxis(2, vel[2] * dt, world);
}
