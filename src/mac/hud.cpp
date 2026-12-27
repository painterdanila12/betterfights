#include "hud.h"

#include <cmath>
#include <string>

#include "renderer_constants.h"

namespace {
using Clock = std::chrono::steady_clock;
using std::to_string;

constexpr simd_float4 kCream = {0.98f, 0.95f, 0.88f, 1}, kInk = {0.13f, 0.16f, 0.19f, 0.85f};
constexpr simd_float4 kDim = {0.98f, 0.95f, 0.88f, 0.55f}, kCoral = {0.93f, 0.50f, 0.40f, 1};
constexpr simd_float4 kTeamColors[kTeams] = {
    {0.95f, 0.70f, 0.28f, 1}, {0.35f, 0.58f, 0.82f, 1}, {0.45f, 0.70f, 0.42f, 1}, {0.80f, 0.36f, 0.48f, 1}};
constexpr simd_float4 kResourceColors[kResources] = {
    {0.80f, 0.50f, 0.36f, 1}, {0.88f, 0.76f, 0.42f, 1}, {0.72f, 0.88f, 0.86f, 1}, {0.84f, 0.27f, 0.34f, 1}};

simd_float4 fade(simd_float4 c, float a) { return c.w *= a, c; }
float since(Clock::time_point t) { return std::chrono::duration<float>(Clock::now() - t).count(); }

struct Projector {
    double eye[3];
    simd_float3 forward, right, up;
    float tx, ty, width, height;

    Projector(const Canvas& c, const Player& p, double alpha) : width(c.width), height(c.height) {
        p.eye(alpha, eye);
        double d[3];
        p.direction(d);
        forward = simd_make_float3(float(d[0]), float(d[1]), float(d[2]));
        right = simd_make_float3(std::cos(p.yaw), 0, std::sin(p.yaw));
        up = simd_cross(right, forward);
        ty = std::tan(kFov * float(p.fovScale(alpha)) / 2);
        tx = ty * width / height;
    }
    // Возвращает расстояние или -1, если точка позади.
    float operator()(double x, double y, double z, float& sx, float& sy) const {
        const simd_float3 v = {float(x - eye[0]), float(y - eye[1]), float(z - eye[2])};
        const float w = simd_dot(v, forward);
        if (w < 0.1f) return -1;
        sx = (simd_dot(v, right) / (w * tx) + 1) / 2 * width;
        sy = (simd_dot(v, up) / (w * ty) + 1) / 2 * height;
        return simd_length(v);
    }
};

const char* shortName(Item i) {
    constexpr const char* names[] = {"Меч", "Меч", "Меч", "Кирка", "Кирка", "Топор", "Топор", "Ножн.", "Суп", "Лук", "Стр.", "Грем."};
    return i >= 64 && i < items::Count ? names[i - 64] : "";
}

void hotbar(Canvas& c, const Game& g) {
    constexpr float kStep = 44, kY = 40;
    const float mid = c.width / 2, first = mid - kStep * (kSlots - 1) / 2;
    c.rect(mid, kY, kStep * kSlots + 8, 52, 16, kInk);
    c.rect(first + float(g.slot) * kStep, kY, 42, 42, 12, kCream);
    for (int i = 0; i < kSlots; ++i) {
        const float x = first + float(i) * kStep;
        const Item item = g.hotbar[i];
        if (item == items::None) continue;
        if (isBlockItem(item)) {
            c.rect(x, kY, 30, 30, 8, kCream, item);
            if (!g.infinite) {
                c.rect(x + 9, kY - 11, 20, 14, 5, kInk);
                c.text(x + 9, kY - 15, 11, to_string(g.count[i]), kCream, 0.5f);
            }
        } else {
            const int level = item == items::Sword3 || item == items::Pick2 || item == items::Axe2 ? Ruby
                              : item == items::Sword2                                              ? Brass
                                                                                                   : Copper;
            c.rect(x, kY, 34, 30, 8, item == items::Stew || item == items::Bomb ? kCoral : item == items::Bow ? kResourceColors[Brass] : kResourceColors[level]);
            c.text(x, kY - 3.5f, 10, shortName(item), {0.10f, 0.12f, 0.15f, 1}, 0.5f);
            if (item == items::Stew || item == items::Bomb || item == items::Arrows) c.text(x + 11, kY - 13, 10, to_string(g.count[i]), kInk, 0.5f);
        }
    }
    const char* name = itemName(g.hotbar[g.slot]);
    if (*name) c.text(mid, g.infinite ? 76 : 112, 13, name, kCream, 0.5f);
}

void status(Canvas& c, const MatchClient& m) {
    const float left = c.width / 2 - 202, y = 84;
    // Здоровье: сплошная полоса с числом.
    c.rect(left + 90, y, 180, 18, 9, kInk);
    const float w = std::max(18.f, 180.f * float(m.health) / 20);
    if (m.health > 0) c.rect(left + w / 2, y, w, 18, 9, m.health > 6 ? simd_make_float4(0.45f, 0.70f, 0.42f, 1) : kCoral);
    c.text(left + 90, y - 4.5f, 12, to_string(m.health) + " / 20", kCream, 0.5f);
    float x = left + 196;
    for (int r = 0; r < kResources; ++r) {
        c.rect(x + 7, y, 12, 12, 3, kResourceColors[r]);
        c.text(x + 17, y - 4.5f, 13, to_string(m.resources[r]), kCream);
        x += 50;
    }
}

void scoreboard(Canvas& c, const MatchClient& m) {
    const float y = c.height - 52, mid = c.width / 2;
    for (int t = 0; t < kTeams; ++t) {
        const float x = mid + (float(t) - 1.5f) * 112;
        const auto& s = m.teams[t];
        const bool out = m.phase != Phase::Waiting && m.phase != Phase::Countdown && s.alive == 0;
        c.rect(x, y, 104, 40, 12, t == m.team ? kCream : kInk);
        const simd_float4 ink = t == m.team ? simd_make_float4(0.13f, 0.16f, 0.19f, 1) : kCream;
        c.rect(x - 36, y, 18, 18, 9, fade(kTeamColors[t], out ? 0.35f : 1));
        if (!s.beacon) c.rect(x - 36, y, 10, 10, 5, t == m.team ? kCream : kInk);
        c.text(x - 20, y + 3, 12, kTeamNames[t], fade(ink, out ? 0.45f : 1));
        c.text(x - 20, y - 12, 10,
               out ? std::string("выбыли") : (s.beacon ? "маяк, " : "без маяка, ") + to_string(s.alive), fade(ink, 0.7f));
    }
    if (m.phase == Phase::Playing) {
        const int s = m.secondsLeft;
        const std::string time = to_string(s / 60) + (s % 60 < 10 ? ":0" : ":") + to_string(s % 60);
        const bool beacons = m.teams[0].beacon || m.teams[1].beacon || m.teams[2].beacon || m.teams[3].beacon;
        c.text(mid, y - 38, 12, (beacons ? "маяки погаснут через " : "ничья через ") + time, kCream, 0.5f);
    }
}

void banner(Canvas& c, const std::string& title, const std::string& sub, simd_float4 color) {
    const float y = c.height * 0.66f, w = std::max(c.measure(title, 34), c.measure(sub, 15)) + 56;
    c.rect(c.width / 2, y, w, sub.empty() ? 64 : 88, 20, kInk);
    c.text(c.width / 2, sub.empty() ? y - 12 : y + 2, 34, title, color, 0.5f);
    c.text(c.width / 2, y - 26, 15, sub, kCream, 0.5f);
}

void messages(Canvas& c, const MatchClient& m) {
    switch (m.phase) {
        case Phase::Waiting:
            banner(c, "Ждём игроков", to_string(m.players.size()) + " из " + to_string(m.minPlayers) + m.hint, kCream);
            break;
        case Phase::Countdown: banner(c, "Начало через " + to_string(m.secondsLeft), "", kCream); break;
        case Phase::Ended:
            if (m.winner < 0) banner(c, "Ничья", "Новый матч скоро начнётся", kCream);
            else banner(c, std::string("Победа ") + kTeamPlural[m.winner],
                        m.winner == m.team ? "Ваша команда выстояла" : "Новый матч скоро начнётся", kTeamColors[m.winner]);
            break;
        case Phase::Playing:
            if (m.life == Life::Dead)
                banner(c, "Маяк ещё горит",
                       "Возвращение через " + to_string(std::max(1, int(std::ceil(5 - since(m.diedAt))))), kTeamColors[m.team]);
            else if (m.life == Life::Spectator)
                c.text(c.width / 2, 132, 14, "Вы зритель до конца матча", kCream, 0.5f);
            break;
    }
    float y = 150;
    for (auto it = m.notices.rbegin(); it != m.notices.rend(); ++it) {
        const float a = std::clamp(9 - since(it->at), 0.f, 1.f);
        if (a <= 0) break;
        const float w = c.measure(it->text, 13) + 20;
        c.rect(16 + w / 2, y, w, 24, 8, fade(kInk, a));
        c.text(26, y - 4.5f, 13, it->text, fade(kCream, a));
        y += 28;
    }
}

void shopWindow(Canvas& c, const MatchClient& m, const ShopState& shop) {
    constexpr float kRow = 22, kWidth = 380;
    constexpr int n = int(Offer::Count);
    const float h = kRow * n + 76, mid = c.width / 2, top = c.height / 2 + h / 2 + 24;
    c.rect(mid, top - h / 2, kWidth, h, 18, fade(kInk, 1.1f));
    c.text(mid - kWidth / 2 + 22, top - 32, 20, "Лавка", kCream);
    c.text(mid + kWidth / 2 - 22, top - 30, 11, "колесо, клик, B закрыть", kDim, 1);
    for (int i = 0; i < n; ++i) {
        const OfferInfo& o = kOffers[i];
        const float y = top - 60 - kRow * float(i);
        const bool enough = m.resources[o.resource] >= o.price, chosen = i == shop.selected;
        if (chosen) c.rect(mid, y, kWidth - 20, kRow, 8, kCream);
        const simd_float4 color = chosen ? simd_make_float4(0.13f, 0.16f, 0.19f, 1) : kCream;
        c.text(mid - kWidth / 2 + 22, y - 4.5f, 13, o.name, fade(color, enough ? 1 : 0.5f));
        const std::string price = to_string(o.price) + " " + kResourceNames[o.resource];
        c.text(mid + kWidth / 2 - 42, y - 4.5f, 13, price, fade(color, enough ? 1 : 0.5f), 1);
        c.rect(mid + kWidth / 2 - 28, y, 11, 11, 3, kResourceColors[o.resource]);
    }
}

void labels(Canvas& c, const Game& g, const MatchClient& m, double alpha) {
    const Projector project(c, g.player, alpha);
    float x, y;
    const double k = m.remoteAlpha();
    for (const auto& [id, p] : m.players) {
        if (id == m.id() || !p.seen || !p.visible()) continue;
        double at[3];
        for (int i = 0; i < 3; ++i) at[i] = p.from[i] + (p.to[i] - p.from[i]) * k;
        const float d = project(at[0], at[1] + 2.15, at[2], x, y);
        // Чужих крадущихся не выдаём.
        if (d < 0 || d > (p.flags & kSneaking && p.team != m.team ? 8 : 48)) continue;
        const float w = c.measure(p.name, 12) + 14;
        c.rect(x, y + 4, w, 18, 6, fade(kInk, 0.8f));
        c.text(x, y, 12, p.name, kTeamColors[p.team], 0.5f);
    }
    const auto& gens = arenaGenerators();
    for (size_t i = 0; i < gens.size() && i < m.stock.size(); ++i) {
        if (!m.stock[i]) continue;
        const float d = project(gens[i].at.x + 0.5, gens[i].at.y + 1.3, gens[i].at.z + 0.5, x, y);
        if (d < 0 || d > (gens[i].team < 0 ? 40 : 16)) continue;
        c.text(x, y, 13, std::string(kResourceNames[gens[i].resource]) + " ×" + to_string(m.stock[i]), kCream, 0.5f);
    }
    const Spot s = teamShop(m.team);
    const float d = project(s.x + 0.5, s.y + 2.5, s.z + 0.5, x, y);
    if (d > 0 && d < 30) {
        const std::string text = m.nearShop() ? "Лавка: нажмите B" : "Лавка";
        c.rect(x, y + 4, c.measure(text, 13) + 18, 22, 8, kInk);
        c.text(x, y, 13, text, kCream, 0.5f);
    }
}
}  // namespace

void drawHud(Canvas& c, const Game& game, const MatchClient* m, const ShopState& shop, double alpha) {
    if (m) {
        const float hurt = 0.35f * std::clamp(1 - since(m->hurtAt) / 0.4f, 0.f, 1.f);
        if (hurt > 0) c.rect(c.width / 2, c.height / 2, c.width, c.height, 0, fade(kCoral, hurt));
        labels(c, game, *m, alpha);
    }
    if (!shop.open) {
        c.rect(c.width / 2, c.height / 2, 16, 2, 1, fade(kCream, 0.9f));
        c.rect(c.width / 2, c.height / 2, 2, 16, 1, fade(kCream, 0.9f));
    }
    if (game.drawn() > 0) {  // натяжение лука
        c.rect(c.width / 2, c.height / 2 - 24, 48, 6, 3, kInk);
        const float w = std::max(6.f, 48 * float(game.drawn()));
        c.rect(c.width / 2 - 24 + w / 2, c.height / 2 - 24, w, 6, 3, game.drawn() >= 1 ? kCoral : kCream);
    }
    hotbar(c, game);
    if (!m) return;
    status(c, *m);
    scoreboard(c, *m);
    messages(c, *m);
    if (shop.open) shopWindow(c, *m, shop);
}

std::vector<BoxItem> matchBoxes(const MatchClient& m, double alpha, double time) {
    std::vector<BoxItem> out;
    double eye[3];
    m.game().player.eye(alpha, eye);
    const double k = m.remoteAlpha();

    for (const auto& [id, p] : m.players) {
        if (id == m.id() || !p.seen || !p.visible()) continue;
        double at[3];
        for (int i = 0; i < 3; ++i) at[i] = p.from[i] + (p.to[i] - p.from[i]) * k - eye[i];
        const float yaw = p.yawFrom + std::remainder(p.yawTo - p.yawFrom, 2 * float(M_PI)) * float(k);
        const float s = std::sin(yaw), co = std::cos(yaw);
        const float squash = p.flags & kSneaking ? 0.83f : 1;
        const simd_float4 team = kTeamColors[p.team];
        // Части тела: вправо, вверх, вперёд от середины ступней.
        auto part = [&](float r, float u, float f, float w, float h, float d, simd_float4 color, float glow) {
            if (p.flags & kHurt) color = simd_mix(color, kCoral, simd_make_float4(0.6f, 0.6f, 0.6f, 0));
            out.push_back({simd_make_float4(float(at[0]) + co * r + s * f, float(at[1]) + u * squash,
                                            float(at[2]) + s * r - co * f, yaw),
                           simd_make_float4(w / 2, h / 2 * squash, d / 2, glow), color});
        };
        const simd_float4 coat = simd_make_float4(team.xyz * 0.75f, 1), dark = {0.17f, 0.20f, 0.24f, 1};
        const float swing = std::sin(float(p.walked) * 3.2f) * 0.16f;
        // Человечек-фонарщик: плащ клином, вместо головы светящийся фонарь с крышкой.
        part(-0.12f, 0.2f, swing, 0.16f, 0.4f, 0.2f, dark, 0);
        part(0.12f, 0.2f, -swing, 0.16f, 0.4f, 0.2f, dark, 0);
        part(0, 0.56f, 0, 0.58f, 0.4f, 0.44f, coat, 0);
        part(0, 0.92f, 0, 0.44f, 0.36f, 0.34f, coat, 0);
        part(0, 1.14f, 0, 0.36f, 0.08f, 0.36f, dark, 0);
        part(0, 1.38f, 0, 0.3f, 0.4f, 0.3f, simd_mix(team, simd_make_float4(1, 0.96f, 0.85f, 1), simd_make_float4(0.35f, 0.35f, 0.35f, 0)), 0.8f);
        for (const float r : {-0.17f, 0.17f})
            for (const float f : {-0.17f, 0.17f}) part(r, 1.38f, f, 0.05f, 0.4f, 0.05f, dark, 0);
        part(0, 1.61f, 0, 0.44f, 0.07f, 0.44f, dark, 0);
        part(0, 1.70f, 0, 0.16f, 0.12f, 0.16f, dark, 0);
        if (isBlockItem(p.held)) part(0.38f, 0.78f, 0.2f, 0.22f, 0.22f, 0.22f, p.held == blocks::Amber ? kTeamColors[0] : coat, 0);
        else if (p.held) part(0.36f, 0.86f, 0.34f, 0.06f, 0.1f, p.held <= items::Sword3 ? 0.8f : 0.45f, kResourceColors[p.held == items::Sword3 ? Ruby : Brass], 0);
    }

    const auto& gens = arenaGenerators();
    for (size_t i = 0; i < gens.size() && i < m.stock.size(); ++i) {
        if (!m.stock[i]) continue;
        const GeneratorSpot& g = gens[i];
        const float size = 0.16f + 0.02f * float(std::min(m.stock[i], 8));
        out.push_back({simd_make_float4(float(g.at.x + 0.5 - eye[0]), float(g.at.y + 0.6 + 0.1 * std::sin(time * 2) - eye[1]),
                                        float(g.at.z + 0.5 - eye[2]), float(std::fmod(time * 1.5, 2 * M_PI))),
                       simd_make_float4(size, size, size, 0.5f), kResourceColors[g.resource]});
    }

    auto cube = [&](double x, double y, double z, float size, float yaw, simd_float4 color, float glow) {
        out.push_back({simd_make_float4(float(x - eye[0]), float(y - eye[1]), float(z - eye[2]), yaw),
                       simd_make_float4(size, size, size, glow), color});
    };
    for (const auto& e : m.entities) {
        double p[3];
        for (int i = 0; i < 3; ++i) p[i] = e.pos[i] - e.vel[i] * (1 - k);  // сглаживаем между тиками
        if (e.kind == EntityKind::Bomb) {
            const bool blink = std::fmod(time * 5, 1) < 0.5;
            cube(p[0], p[1] + 0.12, p[2], 0.17f, float(time * 4), blink ? kCream : kCoral, blink ? 1 : 0.2f);
            cube(p[0], p[1] + 0.33, p[2], 0.05f, float(time * 4), simd_make_float4(0.17f, 0.20f, 0.24f, 1), 0);
            continue;
        }
        const double len = std::max(std::sqrt(double(e.vel[0]) * e.vel[0] + e.vel[1] * e.vel[1] + e.vel[2] * e.vel[2]), 1e-9);
        for (int i = 0; i < 9; ++i) {
            const double back = i * 0.075 / len;
            cube(p[0] - e.vel[0] * back, p[1] - e.vel[1] * back, p[2] - e.vel[2] * back, i == 0 ? 0.045f : 0.028f, 0,
                 i == 0 ? simd_make_float4(0.17f, 0.20f, 0.24f, 1) : i > 6 ? kCoral : kResourceColors[Brass], 0);
        }
    }
    // Взрыв и гаснущий маяк: разлетающиеся искры, которые быстро уменьшаются.
    for (const auto& b : m.blasts) {
        const float t = since(b.at), life = b.beacon ? 1.4f : 0.6f;
        if (t > life) continue;
        const float grow = 1 - std::pow(1 - t / life, 3.f);
        for (int i = 0; i < 40; ++i) {
            const float h = 1 - 2 * (float(i) + 0.5f) / 40, a = float(i) * 2.39996f, r = std::sqrt(1 - h * h);
            const float reach = (b.beacon ? 2.f : 3.2f) * grow * (0.7f + 0.3f * float(i % 3));
            cube(b.pos[0] + r * std::cos(a) * reach, b.pos[1] + h * reach + (b.beacon ? 3 * grow : 0),
                 b.pos[2] + r * std::sin(a) * reach, 0.2f * (1 - t / life), a, i % 2 ? kCream : kTeamColors[0], 0.9f);
        }
    }
    return out;
}
