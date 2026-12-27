#pragma once
#include "world.h"

constexpr double kTick = 1.0 / 20;  // вся логика идёт тиками, картинка между ними сглаживается

struct PlayerInput {
    float forward = 0, right = 0;  // от -1 до 1
    bool jump = false, sneak = false, sprint = false;
};

struct Player {
    static constexpr double kHalfWidth = 0.3, kHeight = 1.8, kSneakHeight = 1.5;
    static constexpr double kEyeHeight = 1.62, kSneakEyeHeight = 1.27;

    double pos[3] = {0.5, 16, 0.5};  // середина ступней
    double vel[3] = {0, 0, 0};       // блоков за тик
    float yaw = 0, pitch = 0;        // yaw = 0 смотрит в сторону -Z
    bool canFly = false, flying = false;
    bool slowed = false;  // попал в ловушку
    bool onGround = false, sneaking = false, sprinting = false;

    void look(float dx, float dy);
    void tick(const PlayerInput& in, const World& world);
    void teleport(double x, double y, double z);

    void knock(double dx, double dz, bool strong);  // отбрасывание от удара

    double height() const { return sneaking ? kSneakHeight : kHeight; }
    bool overlapsBlock(int x, int y, int z) const { return boxOverlapsBlock(pos, height(), x, y, z); }
    static bool boxOverlapsBlock(const double pos[3], double height, int x, int y, int z);
    static bool fits(double x, double y, double z, double h, const World& world);
    void direction(double out[3]) const;
    // alpha от 0 до 1: доля пути между прошлым тиком и текущим.
    void eye(double alpha, double out[3]) const;
    double fovScale(double alpha) const { return prevFov_ + (fov_ - prevFov_) * alpha; }

private:
    bool moveAxis(int axis, double delta, const World& world);
    void holdEdge(double& dx, double& dz, const World& world) const;

    double prev_[3] = {0.5, 16, 0.5};
    double eyeHeight_ = kEyeHeight, prevEyeHeight_ = kEyeHeight;
    double fov_ = 1, prevFov_ = 1;
    int jumpDelay_ = 0, flyTap_ = 0, sprintTap_ = 0;
    bool wasJump_ = false, wasForward_ = false;
};
