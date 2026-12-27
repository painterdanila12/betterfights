#pragma once
#include "world.h"

struct PlayerInput {
    float forward = 0, right = 0, up = 0;  // от -1 до 1
    bool jump = false;
    bool fast = false;
};

struct Player {
    static constexpr double kHalfWidth = 0.3, kHeight = 1.8, kEyeHeight = 1.62;

    double pos[3] = {0.5, 17, 0.5};  // середина ступней
    double vel[3] = {0, 0, 0};
    float yaw = 0, pitch = 0;  // yaw = 0 смотрит в сторону -Z
    bool flying = false;
    bool onGround = false;

    void look(float dx, float dy);
    void step(double dt, const PlayerInput& in, const World& world);

private:
    void moveAxis(int axis, double delta, const World& world);
    bool collides(const World& world) const;
};
