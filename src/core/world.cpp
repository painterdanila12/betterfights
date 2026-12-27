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

World::World(int viewRadius, unsigned threads, WorldOptions options)
    : radius_(viewRadius), options_(std::move(options)), pool_(threads ? threads : defaultThreads()) {
    if (!options_.generate) options_.generate = generateChunk;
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
        // Успели уйти далеко, или чанк уже загружен и мог измениться.
        if (it == chunks_.end() || it->second.generated) continue;
        it->second.blocks = std::move(g.blocks);
        it->second.generated = true;
    }
    for (auto& m : meshes) {
        const auto it = chunks_.find(m.pos);
        if (it != chunks_.end() && it->second.version == m.version) ready_.push_back(std::move(m));
    }
}

void World::unloadFar() {
    const int limit = radius_ + 3;
    std::erase_if(chunks_, [&](const auto& item) {
        const ChunkPos p = item.first;
        if (std::abs(p.x - center_.x) <= limit && std::abs(p.z - center_.z) <= limit) return false;
        if (item.second.edited) edited_[p] = item.second.blocks;
        unloaded_.push_back(p);
        return true;
    });
}

void World::schedule() {
    bool again = false;
    for (const ChunkPos o : order_) {
        if (inFlight_ >= kMaxInFlight) return;  // продолжим, когда вернутся результаты
        const ChunkPos pos{center_.x + o.x, o.y, center_.z + o.z};
        auto [it, added] = chunks_.try_emplace(pos);
        const auto saved = added ? edited_.find(pos) : edited_.end();
        if (saved != edited_.end()) {
            it->second.blocks = std::move(saved->second);
            it->second.generated = it->second.edited = true;
            edited_.erase(saved);
            again = true;  // соседи, которые ждали этот чанк, могли быть раньше в списке
        } else if (added) {
            ++inFlight_;
            pool_.submit([this, pos] {
                Generated g{pos, options_.generate(pos)};
                std::lock_guard lock(mutex_);
                doneGenerate_.push_back(std::move(g));
            });
        } else if (options_.meshes && std::abs(o.x) <= radius_ && std::abs(o.z) <= radius_) {
            tryMesh(pos, it->second);
        }
    }
    dirty_ = again;
}

bool World::gather(ChunkPos pos, const Entry& entry, MeshInput& in) const {
    in.center = entry.blocks;
    for (int f = 0; f < 6; ++f) {
        const ChunkPos n{pos.x + kOffset[f][0], pos.y + kOffset[f][1], pos.z + kOffset[f][2]};
        if (n.y < 0) {
            if (!options_.openBottom) in.neighbours[f] = solidChunk();
        } else if (n.y < kWorldChunksY) {
            const auto it = chunks_.find(n);
            if (it == chunks_.end() || !it->second.generated) return false;
            in.neighbours[f] = it->second.blocks;
        }
    }
    return true;
}

void World::tryMesh(ChunkPos pos, Entry& entry) {
    if (!entry.generated || entry.meshed) return;
    if (!entry.blocks) {  // воздух рисовать не нужно
        entry.meshed = true;
        return;
    }
    MeshInput in;
    if (!gather(pos, entry, in)) return;
    entry.meshed = true;
    entry.version = ++lastVersion_;
    ++inFlight_;
    pool_.submit([this, pos, version = entry.version, in = std::move(in)] {
        FinishedMesh mesh{pos, {}, version};
        buildMesh(in, mesh.quads);
        std::lock_guard lock(mutex_);
        doneMesh_.push_back(std::move(mesh));
    });
}

void World::remesh(ChunkPos pos) {
    const auto it = chunks_.find(pos);
    if (it == chunks_.end() || !it->second.meshed) return;  // соберётся позже обычным путём
    MeshInput in;
    if (!gather(pos, it->second, in)) {
        it->second.meshed = false;
        dirty_ = true;
        return;
    }
    it->second.version = ++lastVersion_;
    FinishedMesh mesh{pos, {}, it->second.version};
    buildMesh(in, mesh.quads);
    ready_.push_back(std::move(mesh));
}

bool World::edit(const BlockEdit& e, std::vector<ChunkPos>& touched) {
    if (e.y < (options_.openBottom ? 0 : 1) || e.y >= kWorldChunksY * kChunkSize) return false;
    const ChunkPos pos{e.x >> kChunkBits, e.y >> kChunkBits, e.z >> kChunkBits};
    const auto it = chunks_.find(pos);
    if (it == chunks_.end() || !it->second.generated) return false;

    // Старые данные могут читать фоновые потоки, поэтому меняем копию.
    auto copy = it->second.blocks ? std::make_shared<ChunkData>(*it->second.blocks)
                                  : std::make_shared<ChunkData>();
    const int local[3] = {e.x & kChunkMask, e.y & kChunkMask, e.z & kChunkMask};
    copy->blocks[size_t(blockIndex(local[0], local[1], local[2]))] = e.block;
    it->second.blocks = std::move(copy);
    it->second.edited = true;

    auto touch = [&](ChunkPos p) {
        if (std::find(touched.begin(), touched.end(), p) == touched.end()) touched.push_back(p);
    };
    touch(pos);
    for (int f = 0; f < 6; ++f)  // на границе меняются и грани соседа
        if (local[f >> 1] == ((f & 1) ? 0 : kChunkMask))
            touch({pos.x + kOffset[f][0], pos.y + kOffset[f][1], pos.z + kOffset[f][2]});
    return true;
}

bool World::setBlock(int x, int y, int z, Block block) {
    std::vector<ChunkPos> touched;
    if (!edit({x, y, z, block}, touched)) return false;
    for (const ChunkPos p : touched) remesh(p);
    return true;
}

void World::setBlocks(const std::vector<BlockEdit>& edits) {
    std::vector<ChunkPos> touched;
    for (const BlockEdit& e : edits) edit(e, touched);
    for (const ChunkPos p : touched) remesh(p);
}

bool World::isLoaded(int x, int y, int z) const {
    const int cy = y >> kChunkBits;
    if (cy < 0 || cy >= kWorldChunksY) return true;
    const auto it = chunks_.find({x >> kChunkBits, cy, z >> kChunkBits});
    return it != chunks_.end() && it->second.generated;
}

Block World::blockAt(int x, int y, int z) const {
    if (y < 0) return options_.openBottom ? blocks::Air : blocks::Core;
    const auto it = chunks_.find({x >> kChunkBits, y >> kChunkBits, z >> kChunkBits});
    if (it == chunks_.end() || !it->second.blocks) return blocks::Air;
    return it->second.blocks->blocks[size_t(blockIndex(x & kChunkMask, y & kChunkMask, z & kChunkMask))];
}

std::vector<std::pair<ChunkPos, ChunkRef>> World::editedChunks() const {
    std::vector<std::pair<ChunkPos, ChunkRef>> out(edited_.begin(), edited_.end());
    for (const auto& [pos, entry] : chunks_)
        if (entry.edited) out.emplace_back(pos, entry.blocks);
    return out;
}
