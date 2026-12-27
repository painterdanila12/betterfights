#include <chrono>
#include <cmath>
#include <cstdio>
#include <set>
#include <unistd.h>
#include <thread>

#include "../src/core/generator.h"
#include "../src/core/game.h"
#include "../src/core/save.h"
#include "../src/core/world.h"

static int failures = 0;
#define CHECK(c) \
    do { \
        if (!(c)) ++failures, std::printf("ОШИБКА %s:%d: %s\n", __FILE__, __LINE__, #c); \
    } while (0)

static std::vector<Quad> mesh(MeshInput in) {
    std::vector<Quad> q;
    buildMesh(in, q);
    return q;
}

static void testMesher() {
    auto one = std::make_shared<ChunkData>();
    one->blocks[size_t(blockIndex(3, 4, 5))] = blocks::Clay;
    auto q = mesh({one, {}});
    CHECK(q.size() == 6);
    std::set<uint32_t> faces;
    for (Quad i : q) {
        CHECK((i.shape & 0x7FFF) == (3u | 4u << 5 | 5u << 10));
        CHECK(((i.shape >> 15) & 0x3FF) == 0);
        faces.insert(i.shape >> 25);
    }
    CHECK(faces.size() == 6);

    auto full = std::make_shared<ChunkData>();
    full->blocks.fill(blocks::Slate);
    CHECK(mesh({full, {}}).size() == 6);  // целый чанк слился в шесть граней
    CHECK(mesh({full, {full, full, full, full, full, full}}).empty());
    for (int f = 0; f < 6; ++f) {  // сосед закрывает ровно свою сторону
        MeshInput in{full, {}};
        in.neighbours[f] = full;
        q = mesh(in);
        CHECK(q.size() == 5);
        for (Quad i : q) CHECK(int(i.shape >> 25) != f);
    }

    auto two = std::make_shared<ChunkData>();  // разные блоки не сливаются
    two->blocks[size_t(blockIndex(0, 0, 0))] = blocks::Clay;
    two->blocks[size_t(blockIndex(1, 0, 0))] = blocks::Moss;
    CHECK(mesh({two, {}}).size() == 10);
    CHECK(mesh({nullptr, {}}).empty());
}

static void load(World& w, double x, double z) {
    do {
        w.update(x, z);
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    } while (!w.idle());
}

static void testWorld() {
    World w(3);
    load(w, -100, 50);
    CHECK(w.takeMeshes().size() == 7 * 7);
    CHECK(w.blockAt(-100, 0, 50) == blocks::Core);
    CHECK(isSolid(w.blockAt(-100, kGroundY - 1, 50)));
    CHECK(!isSolid(w.blockAt(-100, kGroundY, 50)));
    CHECK(!w.isLoaded(5000, 0, 0));
    load(w, 5000, 0);
    CHECK(w.isLoaded(5000, 0, 0));
    CHECK(!w.isLoaded(-100, 0, 50));
    CHECK(!w.takeUnloaded().empty());
}

static bool near(double a, double b, double eps) { return std::abs(a - b) < eps; }

static void testPlayer() {
    World w(3);
    load(w, 0, 0);
    Player p;
    p.teleport(0.5, 20, 0.5);
    for (int i = 0; i < 60; ++i) p.tick({}, w);
    CHECK(p.onGround && near(p.pos[1], kGroundY, 1e-6));

    auto speed = [&](PlayerInput in) {  // блоков в секунду после разгона
        p.teleport(0.5, p.pos[1], 0.5);
        for (int i = 0; i < 100; ++i) p.tick(in, w);
        const double z = p.pos[2];
        p.tick(in, w);
        return (z - p.pos[2]) * 20;
    };
    PlayerInput in;
    in.forward = 1;
    CHECK(near(speed(in), 4.317, 0.01));
    in.sneak = true;
    CHECK(near(speed(in), 1.295, 0.01));
    in.sneak = false;
    in.sprint = true;
    CHECK(near(speed(in), 5.612, 0.01));
    for (int i = 0; i < 20; ++i) p.tick({}, w);

    PlayerInput jump;
    jump.jump = true;
    double top = 0;
    int air = 0;
    p.tick(jump, w);
    for (; !p.onGround && air < 100; ++air) p.tick({}, w), top = std::max(top, p.pos[1]);
    CHECK(near(top - kGroundY, 1.2522, 0.001));
    CHECK(air + 1 == 12);

    p.canFly = true;  // двойной прыжок включает полёт
    p.tick(jump, w), p.tick({}, w), p.tick(jump, w);
    CHECK(p.flying);
    for (int i = 0; i < 20; ++i) p.tick(jump, w);
    PlayerInput fly;
    fly.forward = 1;
    CHECK(near(speed(fly), 10.89, 0.02));
    PlayerInput down;
    down.sneak = true;
    for (int i = 0; i < 100; ++i) p.tick(down, w);
    CHECK(!p.flying && near(p.pos[1], kGroundY, 1e-6));

    // Крадучись с края не падаем, обычным шагом падаем.
    for (int x = -3; x <= 3; ++x)
        for (int z = -8; z <= -2; ++z)
            for (int y = kGroundY - 3; y < kGroundY; ++y) CHECK(w.setBlock(x, y, z, blocks::Air));
    p.canFly = false;
    p.teleport(0.5, kGroundY, 0.5);
    PlayerInput edge;
    edge.forward = 1;
    edge.sneak = true;
    for (int i = 0; i < 200; ++i) p.tick(edge, w);
    CHECK(near(p.pos[1], kGroundY, 1e-6) && p.pos[2] < -1);
    edge.sneak = false;
    for (int i = 0; i < 40; ++i) p.tick(edge, w);
    CHECK(near(p.pos[1], kGroundY - 3, 1e-6));
    // Упираемся в стену ямы и можем отойти обратно.
    for (int i = 0; i < 60; ++i) p.tick(edge, w);
    CHECK(near(p.pos[2], -8 + 0.3, 1e-6));
    edge.forward = -1;
    for (int i = 0; i < 5; ++i) p.tick(edge, w);
    CHECK(p.pos[2] > -7.4);
}

static void testBreaking() {
    World w(2);
    load(w, 0, 0);
    // Сколько тиков от нажатия до поломки блока под ногами.
    auto ticks = [&](Block b, bool creative) {
        const int y = kGroundY - 1;
        CHECK(w.setBlock(0, y, 0, b));
        Game g(w);
        g.setCreative(creative);
        g.player.teleport(0.5, kGroundY, 0.5);
        g.player.pitch = -1.55f;
        g.tick({});
        g.tick({});
        GameInput in;
        in.attackHeld = true;
        in.attackClicks = 1;
        int n = 0;
        for (; n < 400 && isSolid(w.blockAt(0, y, 0)); ++n) g.tick(in), in.attackClicks = 0;
        return n;
    };
    CHECK(ticks(blocks::Coral, false) == 15);   // 0,75 с
    CHECK(ticks(blocks::Moss, false) == 18);    // 0,9 с
    CHECK(ticks(blocks::Amber, false) == 60);   // 3 с
    CHECK(ticks(blocks::Slate, false) == 150);  // 7,5 с без инструмента
    CHECK(ticks(blocks::Slate, true) == 1);
    CHECK(!w.setBlock(0, 0, 0, blocks::Air));   // нижний слой

    // В творческом режиме при удержании блок ломается раз в 6 тиков.
    for (int y = kGroundY - 5; y < kGroundY; ++y) w.setBlock(0, y, 0, blocks::Clay);
    Game g(w);
    g.setCreative(true);
    g.player.teleport(0.5, kGroundY, 0.5);
    g.player.pitch = -1.55f;
    GameInput in;
    in.attackHeld = true;
    std::vector<int> when;
    bool was[5] = {true, true, true, true, true};
    for (int t = 0; t < 20; ++t) {
        g.tick(in);
        for (int k = 0; k < 5; ++k)
            if (was[k] && !isSolid(w.blockAt(0, kGroundY - 1 - k, 0))) was[k] = false, when.push_back(t);
    }
    CHECK(when.size() >= 3 && when[0] == 0 && when[1] == 6 && when[2] == 12);
}

static void testPlacing() {
    World w(2);
    load(w, 0, 0);
    Game g(w);
    g.slot = 3;
    g.player.teleport(0.5, kGroundY, 0.5);
    g.player.pitch = -1.55f;
    GameInput in;
    in.useClicks = 1;
    g.tick(in);
    CHECK(!isSolid(w.blockAt(0, kGroundY, 0)));  // в себя блок не поставить

    g.player.pitch = -0.7f;  // смотрим на землю впереди
    in.useClicks = 0;
    in.useHeld = true;
    std::vector<int> when;
    auto count = [&] {
        int n = 0;
        for (int z = -6; z < 0; ++z)
            for (int y = kGroundY; y < kGroundY + 4; ++y) n += isSolid(w.blockAt(0, y, z));
        return n;
    };
    g.tick({}), g.tick({}), g.tick({}), g.tick({});
    for (int t = 0, last = 0; t < 12; ++t) {
        g.tick(in);
        if (const int n = count(); n != last) when.push_back(t), last = n;
    }
    CHECK(when.size() >= 2 && when[0] == 0 && when[1] == 4);
    CHECK(w.blockAt(0, kGroundY, -2) == blocks::Slate);

    // Дальность 4,5 блока.
    const double from[3] = {0.5, kGroundY + 4.4, 5.5}, down[3] = {0, -1, 0};
    CHECK(raycast(w, from, down, 4.5));
    const double higher[3] = {0.5, kGroundY + 4.6, 5.5};
    CHECK(!raycast(w, higher, down, 4.5));

    // Правка на границе чанка пересобирает и соседа; постройка переживает выгрузку.
    w.takeMeshes();
    CHECK(w.setBlock(32, kGroundY - 1, 5, blocks::Air));
    CHECK(w.takeMeshes().size() == 2);
    load(w, 5000, 0);
    CHECK(!w.isLoaded(32, 0, 5));
    load(w, 0, 0);
    CHECK(!isSolid(w.blockAt(32, kGroundY - 1, 5)));
    CHECK(w.blockAt(0, kGroundY, -2) == blocks::Slate);
}

static void testSave() {
    const std::string path = "build/test.world";
    {
        World w(2);
        load(w, 0, 0);
        w.setBlock(3, kGroundY, -7, blocks::Amber);
        w.setBlock(100, kGroundY + 20, 0, blocks::Brick);  // не загружен
        Player p;
        p.teleport(4.5, 20, -3.5);
        CHECK(saveWorld(path, w, p));
    }
    World w(2);
    Player p;
    CHECK(loadWorld(path, w, p));
    CHECK(p.pos[0] == 4.5 && p.pos[2] == -3.5);
    load(w, 0, 0);
    CHECK(w.blockAt(3, kGroundY, -7) == blocks::Amber);
    CHECK(isSolid(w.blockAt(3, kGroundY - 1, -7)));
    // Обрезанный файл не загружается.
    std::FILE* f = std::fopen(path.c_str(), "r+");
    CHECK(f && ftruncate(fileno(f), 200) == 0);
    std::fclose(f);
    World broken(2);
    CHECK(!loadWorld(path, broken, p) && broken.editedChunks().empty());
}

int main() {
    testMesher();
    testWorld();
    testPlayer();
    testBreaking();
    testPlacing();
    testSave();

    MeshInput in{generateChunk({0, 0, 0}), {}};
    std::vector<Quad> q;
    const auto t = std::chrono::steady_clock::now();
    for (int i = 0; i < 500; ++i) buildMesh(in, q);
    const std::chrono::duration<double, std::micro> us = std::chrono::steady_clock::now() - t;
    std::printf("сборка меша: %.0f мкс на чанк\n", us.count() / 500);
    std::puts(failures ? "есть ошибки" : "все проверки прошли");
    return failures != 0;
}
