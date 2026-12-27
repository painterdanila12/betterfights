// Сервер и настоящие подключения к нему через 127.0.0.1.
#include <cmath>
#include <cstdio>
#include <thread>

#include "../src/core/client.h"
#include "../src/server/server.h"

static int failures = 0;
#define CHECK(c) \
    do { \
        if (!(c)) ++failures, std::printf("ОШИБКА %s:%d: %s\n", __FILE__, __LINE__, #c); \
    } while (0)

struct Fixture {
    Server server;
    std::vector<std::unique_ptr<MatchClient>> clients;
    std::vector<GameInput> input;
    std::string password;
    explicit Fixture(int countdown = 5, int bots = 0, std::string password = "")
        : server({0, true, 2, countdown, bots, password}), password(password) {
        std::string error;
        CHECK(server.start(error));
    }
    MatchClient& join(const char* name) {
        std::string error;
        auto c = Connection::dial("127.0.0.1", server.port(), error);
        CHECK(c);
        clients.push_back(std::make_unique<MatchClient>(std::move(c), name, 5, password));
        input.emplace_back();
        for (int i = 0; i < 2000 && !clients.back()->ready(); ++i) {
            server.tick();
            clients.back()->update();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(clients.back()->ready());
        return *clients.back();
    }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            for (size_t k = 0; k < clients.size(); ++k) {
                clients[k]->update();
                clients[k]->tick(input[k]);
                input[k].attackClicks = input[k].useClicks = 0;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(300));
            server.tick();
            std::this_thread::sleep_for(std::chrono::microseconds(300));
        }
        for (auto& c : clients) c->update();
    }
    void click(size_t who) { input[who].attackClicks = 1; }
};

static void put(Fixture& f, MatchClient& c, double x, double y, double z) {
    f.server.debugTeleport(c.id(), x, y, z);
    f.run(3);
}

static void testMatch() {
    Fixture f;
    MatchClient& a = f.join("Аня");
    MatchClient& b = f.join("Боря\x01");
    f.run(15);
    CHECK(a.phase == Phase::Playing && b.phase == Phase::Playing);
    CHECK(a.team != b.team);
    CHECK(a.players.size() == 2 && a.players[b.id()].name == "Боря");
    CHECK(a.game().hotbar[0] == items::Sword1);
    CHECK(std::abs(a.game().player.pos[0] - teamSpawn(a.team).x - 0.5) < 0.1);
    f.run(20);
    CHECK(a.game().player.onGround);

    // Генератор и лавка.
    const GeneratorSpot* gen = nullptr;
    for (const auto& g : arenaGenerators())
        if (g.team == a.team && g.resource == Copper) gen = &g;
    put(f, a, gen->at.x + 0.5, gen->at.y, gen->at.z + 0.5);
    f.run(110);
    CHECK(a.resources[Copper] >= 5);
    a.buy(Offer::Felt);
    f.run(3);
    CHECK(a.game().count[1] == 0);  // далеко от лавки
    const Spot shop = teamShop(a.team);
    const double sx = shop.x > 0 ? -2.0 : 2.0;
    put(f, a, shop.x + 0.5 + sx, shop.y, shop.z + 0.5);
    CHECK(a.nearShop());
    const int copper = a.resources[Copper];
    a.buy(Offer::Felt);
    f.run(3);
    CHECK(a.game().hotbar[1] == blocks::TeamFelt + a.team && a.game().count[1] == 16);
    CHECK(a.resources[Copper] == copper - 5);
    a.buy(Offer::Sword3);
    f.run(3);
    CHECK(a.game().hotbar[0] == items::Sword1);  // рубинов нет
    f.server.debugGive(a.id(), Ruby, 10);
    a.buy(Offer::Sword3);
    a.buy(Offer::Sword3);
    f.run(3);
    CHECK(a.game().hotbar[0] == items::Sword3 && a.resources[Ruby] == 6);

    // Блок, поставленный одним, видит другой. Карту сломать нельзя.
    put(f, a, 0.5, kArenaGround, 0.5);
    a.game().slot = 1;
    a.game().player.yaw = 0;
    a.game().player.pitch = -0.7f;
    f.input[0].useClicks = 1;
    f.run(4);
    CHECK(b.world().blockAt(0, kArenaGround, -2) == blocks::TeamFelt + a.team);
    CHECK(a.game().count[1] == 15);
    f.input[0].attackHeld = true;
    f.run(40);
    f.input[0].attackHeld = false;
    CHECK(!isSolid(b.world().blockAt(0, kArenaGround, -2)));
    CHECK(isSolid(b.world().blockAt(0, kArenaGround - 1, -2)));

    // Удар: урон, отбрасывание, пауза неуязвимости.
    f.run(60);
    a.game().slot = 0;
    put(f, a, 0.5, kArenaGround, 0.5);
    put(f, b, 0.5, kArenaGround, -1.5);
    a.game().player.yaw = 0;
    a.game().player.pitch = -0.2f;
    f.click(0);
    f.run(2);
    const int hp = b.health;
    CHECK(hp == 15);  // 20 - 7 * 0,8
    f.click(0);
    f.run(3);
    CHECK(b.health == hp);
    f.run(20);
    CHECK(b.game().player.pos[2] < -2.2);

    // Падение в пустоту при целом маяке: возрождение через 5 секунд.
    put(f, b, 25.5, 5, 0.5);
    f.run(12);
    CHECK(b.life == Life::Dead);
    f.run(105);
    CHECK(b.life == Life::Alive && b.health == 20);

    // Гасим чужой маяк, свой не гаснет.
    auto breakBeacon = [&](int team) {
        const Spot s = teamBeacon(team);
        put(f, a, s.x + 0.5, s.y, s.z + 2.5);
        a.game().player.yaw = 0;
        a.game().player.pitch = -0.5f;
        f.input[0].attackHeld = true;
        f.run(14);
        f.input[0].attackHeld = false;
        f.run(3);
        return !isSolid(b.world().blockAt(s.x, s.y, s.z));
    };
    CHECK(!breakBeacon(a.team));
    CHECK(isBeacon(a.world().blockAt(teamBeacon(a.team).x, kArenaGround, teamBeacon(a.team).z)));
    CHECK(breakBeacon(b.team));
    CHECK(!a.teams[b.team].beacon && a.teams[a.team].beacon);

    // Без маяка смерть последняя, матч заканчивается, потом карта как новая.
    put(f, b, 25.5, 5, 0.5);
    f.run(12);
    CHECK(b.life == Life::Spectator);
    CHECK(a.phase == Phase::Ended && a.winner == a.team);
    f.run(204);
    CHECK(a.phase != Phase::Ended);
    const Spot s = teamBeacon(b.team);
    CHECK(isBeacon(a.world().blockAt(s.x, s.y, s.z)));
    f.run(10);
    CHECK(a.phase == Phase::Playing && a.game().hotbar[0] == items::Sword1);

    // Уход соперника завершает матч.
    f.clients.pop_back();
    f.input.pop_back();
    f.run(4);
    CHECK(a.phase == Phase::Ended && a.winner == a.team);
}

// Мусор в сети не должен ронять сервер или мешать другим.
static void testGarbage() {
    Fixture f(100000);
    MatchClient& a = f.join("Аня");
    std::string error;
    uint32_t seed = 12345;
    auto rnd = [&] { return seed = seed * 1664525 + 1013904223, seed >> 16; };
    for (int i = 0; i < 400; ++i) {
        auto c = Connection::dial("127.0.0.1", f.server.port(), error);
        CHECK(c);
        if (!c) break;
        if (i % 2) c->send(Writer(Msg::Hello).put(kProtocolVersion).str("x").str(""));
        for (int m = 0; m < 5; ++m) {
            Writer w(Msg(rnd() % 28));
            for (unsigned n = rnd() % 40; n > 0; --n) w.put(uint8_t(rnd()));
            c->send(w);
        }
        c->pump();
        f.run(1);
    }
    f.run(5);
    CHECK(a.connected());
    CHECK(a.players.size() == 1);
}

static bool said(const MatchClient& c, const std::string& text) {
    for (const auto& n : c.notices)
        if (n.text.find(text) != std::string::npos) return true;
    return false;
}

// Лук, гремучка, ловушка, чат, пароль, полёт.
static void testExtras() {
    Fixture f(5, 0, "секрет");
    {
        std::string error;
        MatchClient wrong(Connection::dial("127.0.0.1", f.server.port(), error), "Чужой", 5, "нет");
        for (int i = 0; i < 50 && wrong.connected(); ++i) {
            wrong.update();
            f.server.tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(!wrong.connected() && wrong.refusal() == "Неверный пароль");
    }
    MatchClient& a = f.join("Аня");
    MatchClient& b = f.join("Боря");
    f.run(90);
    a.say("привет\n всем");
    f.run(3);
    CHECK(said(b, "Аня: привет всем"));
    for (int i = 0; i < 10; ++i) a.say("спам");
    f.run(3);
    CHECK(said(a, "Не так быстро"));

    const Spot shop = teamShop(a.team);
    auto shopping = [&] { put(f, a, shop.x + (shop.x > 0 ? -1.5 : 2.5), shop.y, shop.z + 0.5); };
    f.server.debugGive(a.id(), Brass, 60);
    shopping();
    for (const Offer o : {Offer::Bow, Offer::Arrows, Offer::Bomb, Offer::Bomb}) a.buy(o);
    f.run(3);
    CHECK(a.game().hotbar[1] == items::Bow && a.game().hotbar[2] == items::Arrows && a.game().count[3] == 2);

    // Полный выстрел через полцентра.
    put(f, a, 0.5, kArenaGround, 8.5);
    put(f, b, 0.5, kArenaGround, -5.5);
    f.run(25);
    a.game().slot = 1;
    a.game().player.yaw = 0;
    a.game().player.pitch = 0.02f;
    f.input[0].useHeld = true;
    f.run(22);
    f.input[0].useHeld = false;
    f.run(12);
    CHECK(b.health == 16);  // 20 - 6 * 0,8 = 15,2, показываем с округлением вверх
    CHECK(a.game().count[2] == 7);

    // Гремучка сносит войлок, но не карту, и отбрасывает.
    f.server.debugGive(a.id(), Copper, 5);
    shopping();
    a.buy(Offer::Felt);
    f.run(3);
    put(f, a, 0.5, kArenaGround, 3.5);
    int felt = 0;
    while (felt < kSlots - 1 && a.game().hotbar[felt] != blocks::TeamFelt + a.team) ++felt;
    a.game().slot = felt;
    a.game().player.yaw = 0;
    a.game().player.pitch = -0.7f;
    f.input[0].useClicks = 1;
    f.run(8);
    CHECK(isSolid(b.world().blockAt(0, kArenaGround, 1)));
    put(f, b, 2.5, kArenaGround, -0.5);
    a.game().slot = 3;
    a.game().player.pitch = -0.75f;
    const int hp = b.health;
    f.input[0].useClicks = 1;
    f.run(60);
    CHECK(!isSolid(b.world().blockAt(0, kArenaGround, 1)));
    CHECK(isSolid(b.world().blockAt(0, kArenaGround - 1, 1)));
    CHECK(b.health < hp);
    CHECK(a.game().count[3] == 1);
    CHECK(!b.blasts.empty());

    // Ловушка замедляет чужого и предупреждает своих.
    f.server.debugGive(a.id(), Opal, 1);
    shopping();
    a.buy(Offer::TeamTrap);
    f.run(3);
    const Spot s = teamBeacon(a.team);
    put(f, b, s.x + 0.5, s.y, s.z + 4.5);
    CHECK(b.game().player.slowed);
    CHECK(said(a, "Ловушка сработала"));
    f.run(170);
    CHECK(!b.game().player.slowed);

    // Кто завис в воздухе, того возвращают на землю.
    put(f, b, 0.5, kArenaGround, 0.5);
    f.run(3);
    b.game().player.canFly = b.game().player.flying = true;
    GameInput up;
    up.jump = true;
    f.input[1] = up;
    f.run(20);
    f.input[1] = {};
    CHECK(b.game().player.pos[1] > kArenaGround + 4);
    double lowest = 99;
    for (int i = 0; i < 40; ++i) f.run(1), lowest = std::min(lowest, b.game().player.pos[1]);
    CHECK(lowest < kArenaGround + 1.5);
}

// Человек стоит на месте, боты должны добраться до него и победить.
static void testBots() {
    Fixture f(5, 1);
    MatchClient& a = f.join("Аня");
    f.run(20);
    CHECK(a.phase == Phase::Playing);
    int beaconOut = 0, ticks = 0;
    for (; ticks < 9000 && a.phase == Phase::Playing; ++ticks) {
        a.update();
        a.tick({});
        f.server.tick();
        std::this_thread::sleep_for(std::chrono::microseconds(150));
        if (!beaconOut && !a.teams[a.team].beacon) beaconOut = ticks;
        if (ticks % 600 == 0)
            for (auto& [id, p] : a.players)
                if (id != a.id()) std::printf("  %3d с: бот %.0f %.0f %.0f\n", ticks / 20, p.to[0], p.to[1], p.to[2]);
    }
    std::printf("бот погасил маяк на %d с, матч закончился на %d с\n", beaconOut / 20, ticks / 20);
    CHECK(beaconOut > 0);
    CHECK(a.phase == Phase::Ended && a.winner >= 0 && a.winner != a.team);
}

// Карта: места не в стенах, стоят на земле.
static void testArena() {
    for (int t = 0; t < kTeams; ++t) {
        for (const Spot s : {teamSpawn(t), teamBeacon(t), teamShop(t)}) CHECK(isSolid(arenaBlock(s.x, s.y - 1, s.z)));
        CHECK(arenaBlock(teamBeacon(t).x, kArenaGround, teamBeacon(t).z) == blocks::Beacon + t);
        const float yaw = teamYaw(t);  // смотрим в сторону центра
        const Spot s = teamSpawn(t);
        CHECK(std::sin(yaw) * float(-s.x) - std::cos(yaw) * float(-s.z) > 50);
    }
    for (const auto& g : arenaGenerators()) {
        CHECK(isSolid(arenaBlock(g.at.x, g.at.y - 1, g.at.z)));
        CHECK(!isSolid(arenaBlock(g.at.x, g.at.y, g.at.z)));
    }
}

int main(int argc, char** argv) {
    const int which = argc > 1 ? std::atoi(argv[1]) : 0;
    if (!which || which == 1) testArena(), testMatch();
    if (!which || which == 2) testGarbage();
    if (!which || which == 3) testExtras();
    if (!which || which == 4) testBots();
    std::puts(failures ? "матч: есть ошибки" : "матч: все проверки прошли");
    return failures != 0;
}
