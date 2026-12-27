#include "arena.h"

#include <cmath>
#include <cstdlib>

#include "generator.h"

namespace {
constexpr int kDirX[kTeams] = {1, 0, -1, 0}, kDirZ[kTeams] = {0, 1, 0, -1};
constexpr int kTop = kArenaGround - 1;

// Точка острова команды: along от центра карты, side вбок.
Spot onIsland(int team, int along, int side) {
    return {kDirX[team] * along - kDirZ[team] * side, kArenaGround, kDirZ[team] * along + kDirX[team] * side};
}

struct Island {
    int x, z;
    float radius;
};
constexpr Island kIslands[] = {{54, 0, 13},  {0, 54, 13},   {-54, 0, 13},  {0, -54, 13}, {0, 0, 13},
                               {32, 32, 6}, {-32, 32, 6}, {-32, -32, 6}, {32, -32, 6}};

bool same(Spot s, int x, int y, int z) { return s.x == x && s.y == y && s.z == z; }
}  // namespace

Spot teamBeacon(int t) { return onIsland(t, 47, 0); }
Spot teamSpawn(int t) { return onIsland(t, 56, 0); }
Spot teamShop(int t) { return onIsland(t, 55, 6); }
float teamYaw(int t) { return std::atan2(float(-kDirX[t]), float(kDirZ[t])); }

const std::vector<GeneratorSpot>& arenaGenerators() {
    static const std::vector<GeneratorSpot> list = [] {
        std::vector<GeneratorSpot> v;
        for (int t = 0; t < kTeams; ++t) {
            v.push_back({onIsland(t, 62, -2), Copper, t, 20, 48});
            v.push_back({onIsland(t, 62, 2), Brass, t, 120, 12});
        }
        for (int i = 5; i < 9; ++i) v.push_back({{kIslands[i].x, kArenaGround, kIslands[i].z}, Opal, -1, 600, 4});
        v.push_back({{5, kArenaGround, 5}, Ruby, -1, 1100, 3});
        v.push_back({{-5, kArenaGround, -5}, Ruby, -1, 1100, 3});
        return v;
    }();
    return list;
}

Block arenaBlock(int x, int y, int z) {
    if (y < 14 || y > kArenaGround + 1 || std::abs(x) > 75 || std::abs(z) > 75) return blocks::Air;
    if (y >= kArenaGround) {
        for (int t = 0; t < kTeams; ++t) {
            if (same(teamBeacon(t), x, y, z)) return Block(blocks::Beacon + t);
            const Spot shop = teamShop(t);
            if (same(shop, x, y, z)) return blocks::Straw;
            if (same(shop, x, y - 1, z)) return blocks::Chalk;
        }
        return blocks::Air;
    }
    for (int i = 0; i < 9; ++i) {
        const Island& island = kIslands[i];
        const float d = std::hypot(float(x - island.x), float(z - island.z));
        if (d > island.radius + 2) continue;
        const float r = island.radius + (valueNoise(float(x) / 5 + 40, float(z) / 5 + 40) - 0.5f) * 4;
        if (d >= r || float(kTop - y) > 1 + (1 - d / r) * island.radius) continue;
        if (y < kTop - 3) return blocks::Slate;
        if (y < kTop) return i == 4 ? blocks::Chalk : blocks::Clay;
        if (i == 4) return d < 3.5f || (d > 8 && d < 9.5f) ? blocks::Brick : blocks::Chalk;
        if (i > 4) return blocks::Coral;
        return d < 2.5f ? Block(blocks::TeamFelt + i) : blocks::Moss;
    }
    return blocks::Air;
}

ChunkRef generateArenaChunk(ChunkPos p) {
    if (p.y != 0 && p.y != 1) return nullptr;
    if (p.x < -3 || p.x > 2 || p.z < -3 || p.z > 2) return nullptr;
    auto chunk = std::make_shared<ChunkData>();
    bool any = false;
    for (int y = 0; y < kChunkSize; ++y)
        for (int z = 0; z < kChunkSize; ++z)
            for (int x = 0; x < kChunkSize; ++x) {
                const Block b = arenaBlock(p.x * kChunkSize + x, p.y * kChunkSize + y, p.z * kChunkSize + z);
                chunk->blocks[size_t(blockIndex(x, y, z))] = b;
                any |= isSolid(b);
            }
    if (!any) return nullptr;
    return chunk;
}

bool arenaCanBreak(int x, int y, int z) {
    const Block b = arenaBlock(x, y, z);
    return b == blocks::Air || isBeacon(b);
}

bool arenaCanPlace(int x, int y, int z) {
    if (y < 1 || y > kArenaMaxY || std::abs(x) > kArenaLimit || std::abs(z) > kArenaLimit) return false;
    if (y < kArenaGround || y > kArenaGround + 3) return true;
    auto close = [&](Spot s) { return std::abs(s.x - x) <= 1 && std::abs(s.z - z) <= 1; };
    for (int t = 0; t < kTeams; ++t)
        if (close(teamSpawn(t)) || close(teamShop(t))) return false;
    for (const GeneratorSpot& g : arenaGenerators())
        if (close(g.at)) return false;
    return true;
}
