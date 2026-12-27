#include <chrono>
#include <cmath>
#include <cstdio>
#include <set>
#include <thread>

#include "../src/core/generator.h"
#include "../src/core/player.h"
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

static void testPlayer() {
    World w(2);
    load(w, 0, 0);
    Player p;
    p.pos[1] = 30;
    for (int i = 0; i < 300; ++i) p.step(1 / 60.0, {}, w);
    CHECK(p.onGround);
    CHECK(std::abs(p.pos[1] - kGroundY) < 1e-6);

    PlayerInput walk;
    walk.forward = 1;
    for (int i = 0; i < 60; ++i) p.step(1 / 60.0, walk, w);
    CHECK(p.pos[2] < -4 && p.pos[2] > -5.5);  // около 5 блоков в секунду вперёд
    CHECK(std::abs(p.pos[0] - 0.5) < 1e-6);

    PlayerInput jump;
    jump.jump = true;
    double top = 0;
    for (int i = 0; i < 30; ++i) p.step(1 / 60.0, jump, w), top = std::max(top, p.pos[1]);
    CHECK(top - kGroundY > 1.1 && top - kGroundY < 1.5);  // на один блок запрыгнуть можно

    p.flying = true;  // быстрый полёт вниз не пробивает землю
    p.pos[1] = 40;
    PlayerInput dive;
    dive.up = -1;
    dive.fast = true;
    for (int i = 0; i < 60; ++i) p.step(0.05, dive, w);
    CHECK(std::abs(p.pos[1] - kGroundY) < 1e-6);
}

int main() {
    testMesher();
    testWorld();
    testPlayer();

    MeshInput in{generateChunk({0, 0, 0}), {}};
    std::vector<Quad> q;
    const auto t = std::chrono::steady_clock::now();
    for (int i = 0; i < 500; ++i) buildMesh(in, q);
    const std::chrono::duration<double, std::micro> us = std::chrono::steady_clock::now() - t;
    std::printf("сборка меша: %.0f мкс на чанк\n", us.count() / 500);
    std::puts(failures ? "есть ошибки" : "все проверки прошли");
    return failures != 0;
}
