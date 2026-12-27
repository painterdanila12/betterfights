#include "world.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "generator.h"

namespace {
constexpr int kMaxInFlight = 64;  // очередь короткая, чтобы ближние чанки не ждали дальних
constexpr int kOffset[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

unsigned defaultThreads() {
    const unsigned n = std::thread::hardware_concurrency();
    return n > 3 ? n - 2 : 1;
}

// Под миром считаем всё сплошным, чтобы не рисовать его дно.
const ChunkRef& solidChunk() {
    static const ChunkRef chunk = [] {
        auto c = std::make_shared<ChunkData>();
        c->blocks.fill(blocks::Core);
        return c;
    }();
    return chunk;
}
}  // namespace

World::World(int viewRadius, unsigned threads)
    : radius_(viewRadius), pool_(threads ? threads : defaultThreads()) {
    // Данные нужны на чанк дальше, чем меши: для граней на стыках.
    const int r = radius_ + 1;
    for (int z = -r; z <= r; ++z)
        for (int x = -r; x <= r; ++x)
            for (int y = 0; y < kWorldChunksY; ++y) order_.push_back({x, y, z});
    std::stable_sort(order_.begin(), order_.end(), [](ChunkPos a, ChunkPos b) {
        return a.x * a.x + a.z * a.z < b.x * b.x + b.z * b.z;
    });
}

void World::update(double x, double z) {
    const ChunkPos c{int(std::floor(x)) >> kChunkBits, 0, int(std::floor(z)) >> kChunkBits};
    if (!started_ || !(c == center_)) {
        started_ = true;
        center_ = c;
        dirty_ = true;
        unloadFar();
    }
    collect();
    if (dirty_) schedule();
}

void World::collect() {
    std::vector<Generated> generated;
    std::vector<FinishedMesh> meshes;
    {
        std::lock_guard lock(mutex_);
        generated.swap(doneGenerate_);
        meshes.swap(doneMesh_);
    }
    if (generated.empty() && meshes.empty()) return;
    inFlight_ -= int(generated.size() + meshes.size());
    dirty_ = true;

    for (auto& g : generated) {
        auto it = chunks_.find(g.pos);
        if (it == chunks_.end()) continue;  // успели уйти далеко
        it->second.blocks = std::move(g.blocks);
        it->second.generated = true;
    }
    for (auto& m : meshes)
        if (chunks_.contains(m.pos)) ready_.push_back(std::move(m));
}

void World::unloadFar() {
    const int limit = radius_ + 3;
    std::erase_if(chunks_, [&](const auto& item) {
        const ChunkPos p = item.first;
        if (std::abs(p.x - center_.x) <= limit && std::abs(p.z - center_.z) <= limit) return false;
        unloaded_.push_back(p);
        return true;
    });
}

void World::schedule() {
    for (const ChunkPos o : order_) {
        if (inFlight_ >= kMaxInFlight) return;  // продолжим, когда вернутся результаты
        const ChunkPos pos{center_.x + o.x, o.y, center_.z + o.z};
        auto [it, added] = chunks_.try_emplace(pos);
        if (added) {
            ++inFlight_;
            pool_.submit([this, pos] {
                Generated g{pos, generateChunk(pos)};
                std::lock_guard lock(mutex_);
                doneGenerate_.push_back(std::move(g));
            });
        } else if (std::abs(o.x) <= radius_ && std::abs(o.z) <= radius_) {
            tryMesh(pos, it->second);
        }
    }
    dirty_ = false;
}

bool World::tryMesh(ChunkPos pos, Entry& entry) {
    if (!entry.generated || entry.meshed) return false;
    if (!entry.blocks) {  // воздух рисовать не нужно
        entry.meshed = true;
        return false;
    }
    MeshInput in;
    in.center = entry.blocks;
    for (int f = 0; f < 6; ++f) {
        const ChunkPos n{pos.x + kOffset[f][0], pos.y + kOffset[f][1], pos.z + kOffset[f][2]};
        if (n.y < 0) {
            in.neighbours[f] = solidChunk();
        } else if (n.y < kWorldChunksY) {
            const auto it = chunks_.find(n);
            if (it == chunks_.end() || !it->second.generated) return false;
            in.neighbours[f] = it->second.blocks;
        }
    }
    entry.meshed = true;
    ++inFlight_;
    pool_.submit([this, pos, in = std::move(in)] {
        FinishedMesh mesh{pos, {}};
        buildMesh(in, mesh.quads);
        std::lock_guard lock(mutex_);
        doneMesh_.push_back(std::move(mesh));
    });
    return true;
}

bool World::isLoaded(int x, int y, int z) const {
    const int cy = y >> kChunkBits;
    if (cy < 0 || cy >= kWorldChunksY) return true;
    const auto it = chunks_.find({x >> kChunkBits, cy, z >> kChunkBits});
    return it != chunks_.end() && it->second.generated;
}

Block World::blockAt(int x, int y, int z) const {
    if (y < 0) return blocks::Core;
    const auto it = chunks_.find({x >> kChunkBits, y >> kChunkBits, z >> kChunkBits});
    if (it == chunks_.end() || !it->second.blocks) return blocks::Air;
    return it->second.blocks->blocks[size_t(blockIndex(x & kChunkMask, y & kChunkMask, z & kChunkMask))];
}
