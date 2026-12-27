// Боты: копят ресурсы, обкладывают свой маяк, строят мост к чужому и дерутся.
#include <algorithm>
#include <cmath>

#include "server.h"

namespace {
constexpr const char* kNames[] = {"Фитиль", "Искра", "Огарок", "Лампа", "Уголёк", "Лучина", "Факел"};
constexpr int kLane = 2;  // ходим сбоку от оси острова: на самой оси стоит маяк
constexpr int kFeltForRaid = 44;

struct Frame {  // положение в осях команды
    double along, side;
};
Frame frameOf(const double pos[3], int team) {
    const Spot a = teamPoint(team, 1, 0), s = teamPoint(team, 0, 1);
    const double x = pos[0] - 0.5, z = pos[2] - 0.5;
    return {x * a.x + z * a.z, x * s.x + z * s.z};
}
int armOf(const double pos[3]) {
    int best = 0;
    for (int t = 1; t < kTeams; ++t)
        if (frameOf(pos, t).along > frameOf(pos, best).along) best = t;
    return best;
}
}  // namespace

void Server::addBots() {
    for (int i = 0; i < std::clamp(config_.bots, 0, int(std::size(kNames))); ++i) {
        auto c = std::make_unique<Client>();
        c->conn = std::make_unique<Connection>(-1);  // сообщения боту никуда не уходят
        c->bot = std::make_unique<Bot>();
        c->joined = true;
        c->id = uint8_t(i);
        c->name = std::string("Бот ") + kNames[i];
        c->team = (i + 1) % kTeams;
        clients_.push_back(std::move(c));
    }
}

// Куда шагнуть, чтобы попасть в точку острова: всегда вдоль одной из осей и через центр.
void Server::botRoute(const Client& c, int team, double along, double side, double& mx, double& mz) const {
    const int arm = armOf(c.pos);
    const Frame here = frameOf(c.pos, arm);
    int axis = team;
    double da = 0, ds = 0;
    if (arm == team || here.along <= 9) {
        const Frame f = frameOf(c.pos, team);
        if (arm == team && f.along >= 42) {
            if (std::abs(along - f.along) > 0.4) da = along - f.along;
            else if (std::abs(side - f.side) > 0.4) ds = side - f.side;
        } else if (std::abs(f.side - kLane) > 0.4) {
            ds = kLane - f.side;
        } else if (std::abs(along - f.along) > 0.4) {
            da = along - f.along;
        }
    } else {
        axis = arm;
        if (std::abs(here.side - kLane) > 0.4) ds = kLane - here.side;
        else da = -1;
    }
    const Spot a = teamPoint(axis, 1, 0), s = teamPoint(axis, 0, 1);
    const double u = da ? std::copysign(1, da) : 0, v = ds ? std::copysign(1, ds) : 0;
    mx = a.x * u + s.x * v;
    mz = a.z * u + s.z * v;
}

bool Server::botDig(Client& c, int x, int y, int z) {
    Bot& b = *c.bot;
    if (!arenaCanBreak(x, y, z)) return false;
    if (b.dig[0] != x || b.dig[1] != y || b.dig[2] != z) {
        b.dig[0] = x, b.dig[1] = y, b.dig[2] = z;
        b.digProgress = 0;
    }
    b.digProgress += breakPerTick(world_->blockAt(x, y, z), c.items[c.slot], true);
    if (b.digProgress < 1) return true;
    b.dig[1] = -1;
    return breakBlock(c, x, y, z);
}

// Шаг в сторону (mx, mz): мостит пустоту, запрыгивает на блок, ломает стену.
bool Server::botWalk(Client& c, double mx, double mz, PlayerInput& in) {
    Bot& b = *c.bot;
    Player& me = b.body;
    if (mx == 0 && mz == 0) return true;
    me.yaw = std::atan2(float(mx), float(-mz));
    in.forward = 1;
    if (!me.onGround) return true;

    const int fy = int(std::lround(me.pos[1])) - 1;
    const int x = int(std::floor(me.pos[0] + mx * 0.8)), z = int(std::floor(me.pos[2] + mz * 0.8));
    if (isSolid(world_->blockAt(x, fy + 1, z)) || isSolid(world_->blockAt(x, fy + 2, z))) {
        const bool step = !isSolid(world_->blockAt(x, fy + 2, z)) && !isSolid(world_->blockAt(x, fy + 3, z));
        if (step) in.jump = true;
        else if (!botDig(c, x, isSolid(world_->blockAt(x, fy + 2, z)) ? fy + 2 : fy + 1, z)) ++b.still;
        return true;
    }
    // Есть ли куда ступить, с учётом спуска не больше трёх блоков.
    bool floor = false;
    for (int y = fy; y >= fy - 3; --y) floor |= isSolid(world_->blockAt(x, y, z));
    if (floor) return true;
    in.sneak = true;
    const Item felt = Item(blocks::TeamFelt + c.team);
    if (!countItem(c, felt)) {
        in.forward = 0;
        return false;
    }
    if (b.placeIn > 0) return true;
    // Блок должен опереться на соседний.
    const int cx = int(std::floor(me.pos[0])), cz = int(std::floor(me.pos[2]));
    const bool beside = std::abs(cx - x) + std::abs(cz - z) == 1;
    if (!beside || !isSolid(world_->blockAt(cx, fy, cz)) || !arenaCanPlace(x, fy, z)) return true;
    setBlock(x, fy, z, felt);
    sound(Sound::Place, x + 0.5, fy + 0.5, z + 0.5, c.id);
    take(c, felt, 1);
    b.placeIn = 5;
    return true;
}

void Server::tickBot(Client& c) {
    Bot& b = *c.bot;
    if (c.life != Life::Alive) {
        b.raiding = false;
        b.goal = -1;
        return;
    }
    Player& me = b.body;
    if (b.strikeIn > 0) --b.strikeIn;
    if (b.placeIn > 0) --b.placeIn;
    c.slot = 0;  // меч
    PlayerInput in;
    me.pitch = 0;
    me.slowed = now_ < c.slowUntil;
    const Item felt = Item(blocks::TeamFelt + c.team);

    Client* foe = nullptr;
    double nearest = 1e9;
    for (auto& o : clients_) {
        if (!o->joined || !active(*o) || o->team == c.team) continue;
        const double d = std::hypot(o->pos[0] - c.pos[0], o->pos[1] - c.pos[1], o->pos[2] - c.pos[2]);
        if (d < nearest) nearest = d, foe = o.get();
    }

    double mx = 0, mz = 0;
    const Frame home = frameOf(c.pos, c.team);
    if (foe && nearest < 6 && std::abs(foe->pos[1] - c.pos[1]) < 2.5) {
        // Бой: подходим вплотную и бьём, иногда промахиваясь.
        const double dx = foe->pos[0] - c.pos[0], dz = foe->pos[2] - c.pos[2];
        if (std::hypot(dx, dz) > 2) (std::abs(dx) > std::abs(dz) ? mx : mz) = std::copysign(1, std::abs(dx) > std::abs(dz) ? dx : dz);
        botWalk(c, mx, mz, in);
        me.yaw = std::atan2(float(dx), float(-dz));
        if (mx || mz) in.forward = in.forward > 0 && !in.sneak ? 1 : in.forward;
        if (nearest < 3.2 && b.strikeIn == 0) {
            b.strikeIn = 12 + int(random() % 6);
            if (random() % 4) strike(c, *foe);
            if (phase_ != Phase::Playing) return;
        }
    } else if (!b.raiding) {
        const bool atHome = armOf(c.pos) == c.team && home.along >= 42;
        const bool rich = c.resources[Copper] >= 20 || (countItem(c, felt) >= 40 && c.resources[Copper] >= 5);
        if (countItem(c, felt) >= kFeltForRaid + (b.fenced ? 0 : 5)) {
            b.raiding = true;
        } else if (rich) {
            botRoute(c, c.team, 57, 2, mx, mz);
            if (atHome && std::hypot(c.pos[0] - teamShop(c.team).x - 0.5, c.pos[2] - teamShop(c.team).z - 0.5) < 6) {
                if (c.resources[Brass] >= 14 && c.armor < 1) buy(c, Offer::Armor1);
                if (c.resources[Brass] >= 8 && c.items[0] == items::Sword1) buy(c, Offer::Sword2);
                while (c.resources[Copper] >= 5 && countItem(c, felt) < 64) {
                    const int before = c.resources[Copper];
                    buy(c, Offer::Felt);
                    if (c.resources[Copper] == before) break;
                }
            }
        } else {
            // По очереди стоим у меди и у латуни.
            botRoute(c, c.team, 61, now_ / 100 % 4 == 3 ? 2 : -2, mx, mz);
        }
        if (!botWalk(c, mx, mz, in)) in = {};
    } else {
        const Spot own = teamBeacon(c.team);
        const Frame f = home;
        if (!b.fenced && teams_[c.team].beacon && armOf(c.pos) == c.team && std::abs(f.along - 47) < 1 && f.along > 42) {
            // Обкладываем свой маяк по пути.
            constexpr int around[5][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, 1, 0}};
            b.fenced = true;
            for (const auto& o : around) {
                const int x = own.x + o[0], y = own.y + o[1], z = own.z + o[2];
                if (isSolid(world_->blockAt(x, y, z)) || !countItem(c, felt)) continue;
                b.fenced = false;
                if (b.placeIn > 0) break;
                bool occupied = false;
                for (auto& p : clients_)
                    occupied |= p->joined && p->life == Life::Alive && Player::boxOverlapsBlock(p->pos, Player::kHeight, x, y, z);
                if (occupied) {
                    b.fenced = true;  // не ждём, пока отойдут
                    break;
                }
                setBlock(x, y, z, felt);
                sound(Sound::Place, x + 0.5, y + 0.5, z + 0.5, c.id);
                take(c, felt, 1);
                b.placeIn = 6;
                break;
            }
        } else {
            // Цель: горящий чужой маяк, а если таких нет, то ближайший соперник.
            if (b.goal < 0 || !teams_[b.goal].beacon) {
                b.goal = -1;
                const int start = int(random() % kTeams);
                for (int i = 0; i < kTeams; ++i) {
                    const int t = (start + i) % kTeams;
                    if (t != c.team && teams_[t].playing && teams_[t].beacon) b.goal = t;
                }
            }
            bool digging = false;
            if (b.goal >= 0) {
                const Spot s = teamBeacon(b.goal);
                double eye[3], dir[3] = {s.x + 0.5, s.y + 0.5, s.z + 0.5};
                me.eye(1, eye);
                double len = 0;
                for (int i = 0; i < 3; ++i) dir[i] -= eye[i], len += dir[i] * dir[i];
                len = std::sqrt(len);
                if (len < 4.3) {
                    for (double& v : dir) v /= len;
                    me.yaw = std::atan2(float(dir[0]), float(-dir[2]));
                    me.pitch = std::asin(float(dir[1]));
                    if (const auto hit = raycast(*world_, eye, dir, 4.5)) digging = botDig(c, hit->block[0], hit->block[1], hit->block[2]);
                }
                if (!digging) botRoute(c, b.goal, 45, kLane, mx, mz);
            } else if (foe) {
                const int arm = armOf(foe->pos);
                const Frame at = frameOf(foe->pos, arm);
                botRoute(c, arm, at.along, at.side, mx, mz);
            }
            if (!digging && !botWalk(c, mx, mz, in)) b.raiding = false;  // кончился войлок
        }
    }

    // Застрял: короткий шаг вбок.
    const bool wants = in.forward > 0;
    if (b.dodge > 0) {
        --b.dodge;
        in.right = float(b.side);
        in.forward = 0;
        in.sneak = true;
    } else if (b.still > 40) {
        b.still = 0;
        b.dodge = 15;
        b.side = random() % 2 ? 1 : -1;
    }

    const double before[3] = {me.pos[0], me.pos[1], me.pos[2]};
    me.tick(in, *world_);
    if (wants && std::hypot(me.pos[0] - before[0], me.pos[2] - before[2]) < 0.01) ++b.still;
    else if (!wants || me.onGround) b.still = std::max(0, b.still - 1);
    c.yaw = me.yaw;
    c.pitch = me.pitch;
    uint8_t flags = 0;
    if (me.onGround) flags |= kOnGround;
    if (me.sneaking) flags |= kSneaking;
    moved(c, me.pos, flags);
}
