#include "player.h"

#include <algorithm>
#include <cmath>

namespace {
// Скорости в блоках за тик.
constexpr double kGravity = 0.08, kFallDrag = 0.98, kJump = 0.42, kSprintJump = 0.2;
constexpr double kGroundAccel = 0.1, kAirAccel = 0.02, kFlyAccel = 0.05, kSprintFactor = 1.3;
constexpr double kGroundDrag = 0.6 * 0.91, kAirDrag = 0.91;
constexpr double kInputScale = 0.98, kSneakFactor = 0.3;
constexpr double kFlyVertical = 0.15, kFlyVerticalDrag = 0.6;
constexpr int kJumpDelay = 10, kDoubleTap = 7;  // тиков
constexpr double kEps = 1e-6;
int cell(double v) { return int(std::floor(v)); }
}  // namespace

void Player::look(float dx, float dy) {
    yaw = std::remainder(yaw + dx, 2 * float(M_PI));
    pitch = std::clamp(pitch - dy, -1.55f, 1.55f);
}

void Player::teleport(double x, double y, double z) {
    pos[0] = prev_[0] = x;
    pos[1] = prev_[1] = y;
    pos[2] = prev_[2] = z;
    std::fill(vel, vel + 3, 0.0);
}

void Player::direction(double out[3]) const {
    out[0] = std::sin(yaw) * std::cos(pitch);
    out[1] = std::sin(pitch);
    out[2] = -std::cos(yaw) * std::cos(pitch);
}

void Player::eye(double alpha, double out[3]) const {
    for (int i = 0; i < 3; ++i) out[i] = prev_[i] + (pos[i] - prev_[i]) * alpha;
    out[1] += prevEyeHeight_ + (eyeHeight_ - prevEyeHeight_) * alpha;
}

bool Player::boxOverlapsBlock(const double pos[3], double height, int x, int y, int z) {
    return pos[0] + kHalfWidth > x + kEps && pos[0] - kHalfWidth < x + 1 - kEps &&
           pos[1] + height > y + kEps && pos[1] < y + 1 - kEps &&
           pos[2] + kHalfWidth > z + kEps && pos[2] - kHalfWidth < z + 1 - kEps;
}

bool Player::fits(double px, double py, double pz, double h, const World& w) {
    const int x0 = cell(px - kHalfWidth + kEps), x1 = cell(px + kHalfWidth - kEps);
    const int y0 = cell(py + kEps), y1 = cell(py + h - kEps);
    const int z0 = cell(pz - kHalfWidth + kEps), z1 = cell(pz + kHalfWidth - kEps);
    for (int y = y0; y <= y1; ++y)
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
                if (isSolid(w.blockAt(x, y, z))) return false;
    return true;
}

// Возвращает true, если упёрлись.
bool Player::moveAxis(int a, double delta, const World& w) {
    const double lo = a == 1 ? 0 : kHalfWidth, hi = a == 1 ? height() : kHalfWidth;
    while (delta != 0) {
        // Шаг меньше блока, поэтому на большой скорости сквозь стены не пролетаем.
        const double s = std::clamp(delta, -0.5, 0.5);
        delta -= s;
        pos[a] += s;
        if (fits(pos[0], pos[1], pos[2], height(), w)) continue;
        // Встаём вплотную к грани блока, в который упёрлись.
        if (s > 0) pos[a] = std::floor(pos[a] + hi - kEps) - hi;
        else pos[a] = std::floor(pos[a] - lo + kEps) + 1 + lo;
        vel[a] = 0;
        return true;
    }
    return false;
}

// Крадучись нельзя сойти с края: укорачиваем шаг, пока под ногами не будет опоры.
void Player::holdEdge(double& dx, double& dz, const World& w) const {
    constexpr double kStep = 0.05, kDrop = 0.6;
    auto shrink = [](double v) { return std::abs(v) < kStep ? 0 : v - std::copysign(kStep, v); };
    auto noFloor = [&](double x, double z) {
        return fits(pos[0] + x, pos[1] - kDrop, pos[2] + z, kDrop, w);
    };
    while (dx != 0 && noFloor(dx, 0)) dx = shrink(dx);
    while (dz != 0 && noFloor(0, dz)) dz = shrink(dz);
    while (dx != 0 && dz != 0 && noFloor(dx, dz)) {
        dx = shrink(dx);
        dz = shrink(dz);
    }
}

void Player::tick(const PlayerInput& in, const World& world) {
    std::copy(pos, pos + 3, prev_);
    prevEyeHeight_ = eyeHeight_;
    prevFov_ = fov_;

    // Пока земля под ногами не загружена, ждём, чтобы не провалиться.
    if (!world.isLoaded(cell(pos[0]), cell(pos[1]), cell(pos[2])) ||
        !world.isLoaded(cell(pos[0]), cell(pos[1]) - 1, cell(pos[2])))
        return;

    // Двойное нажатие прыжка включает и выключает полёт.
    if (!canFly) flying = false;
    if (flyTap_ > 0) --flyTap_;
    if (canFly && in.jump && !wasJump_) {
        if (flyTap_ > 0) {
            flying = !flying;
            flyTap_ = 0;
        } else {
            flyTap_ = kDoubleTap;
        }
    }
    wasJump_ = in.jump;

    // Под низким потолком остаёмся пригнувшимися.
    sneaking = !flying && (in.sneak || (sneaking && !fits(pos[0], pos[1], pos[2], kHeight, world)));

    // Бег: отдельной клавишей или двойным нажатием вперёд.
    const bool forward = in.forward > 0;
    if (sprintTap_ > 0) --sprintTap_;
    if (forward && !wasForward_) {
        if (sprintTap_ > 0) sprinting = true;
        else if (onGround || flying) sprintTap_ = kDoubleTap;
    }
    wasForward_ = forward;
    if (in.sprint) sprinting = true;
    if (!forward || sneaking) sprinting = false;

    if (jumpDelay_ > 0) --jumpDelay_;
    if (!in.jump) jumpDelay_ = 0;
    const double s = std::sin(yaw), c = std::cos(yaw);
    if (in.jump && onGround && !flying && jumpDelay_ == 0) {
        vel[1] = kJump;
        if (sprinting) {
            vel[0] += s * kSprintJump;
            vel[2] -= c * kSprintJump;
        }
        jumpDelay_ = kJumpDelay;
    }

    double f = in.forward * kInputScale, r = in.right * kInputScale;
    if (sneaking) f *= kSneakFactor, r *= kSneakFactor;
    if (slowed) f *= 0.5, r *= 0.5;
    const double len = std::hypot(f, r);
    if (len > 1) f /= len, r /= len;
    double accel;
    if (flying) accel = kFlyAccel * (sprinting ? 2 : 1);
    else accel = (onGround ? kGroundAccel : kAirAccel) * (sprinting ? kSprintFactor : 1);
    vel[0] += (s * f + c * r) * accel;
    vel[2] += (-c * f + s * r) * accel;
    if (flying) vel[1] += (double(in.jump) - double(in.sneak)) * kFlyVertical;

    double dx = vel[0], dz = vel[2];
    if (sneaking && onGround && vel[1] <= 0) holdEdge(dx, dz, world);

    const double drag = onGround && !flying ? kGroundDrag : kAirDrag;
    const bool falling = vel[1] < 0;
    onGround = moveAxis(1, vel[1], world) && falling;
    const bool zFirst = std::abs(dx) < std::abs(dz);
    bool wall = moveAxis(zFirst ? 2 : 0, zFirst ? dz : dx, world);
    wall |= moveAxis(zFirst ? 0 : 2, zFirst ? dx : dz, world);
    if (wall) sprinting = false;
    if (onGround) flying = false;

    vel[0] *= drag;
    vel[2] *= drag;
    vel[1] = flying ? vel[1] * kFlyVerticalDrag : (vel[1] - kGravity) * kFallDrag;
    for (double& v : vel)
        if (std::abs(v) < 0.003) v = 0;

    eyeHeight_ += ((sneaking ? kSneakEyeHeight : kEyeHeight) - eyeHeight_) * 0.5;
    const double fov = (flying ? 1.1 : 1.0) * (sprinting ? 1.15 : 1.0);
    fov_ += (fov - fov_) * 0.5;
}

void Player::knock(double dx, double dz, bool strong) {
    const double push = strong ? 0.9 : 0.4;
    vel[0] = vel[0] / 2 + dx * push;
    vel[2] = vel[2] / 2 + dz * push;
    vel[1] = std::min(vel[1] / 2 + 0.4, 0.4) + (strong ? 0.1 : 0);
}
