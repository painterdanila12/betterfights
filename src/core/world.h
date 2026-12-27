#pragma once
#include <mutex>
#include <utility>
#include <unordered_map>
#include <vector>

#include "chunk.h"
#include "mesher.h"
#include "thread_pool.h"

struct FinishedMesh {
    ChunkPos pos;
    std::vector<Quad> quads;
};

// Бесконечный по горизонтали мир. Все публичные методы вызываются из главного
// потока; генерация и сборка мешей идут в пуле потоков.
class World {
public:
    explicit World(int viewRadius, unsigned threads = 0);

    // Загружает чанки вокруг точки, ближние первыми, и выгружает дальние.
    void update(double x, double z);

    // Забирают накопленное с прошлого вызова.
    std::vector<FinishedMesh> takeMeshes() { return std::exchange(ready_, {}); }
    std::vector<ChunkPos> takeUnloaded() { return std::exchange(unloaded_, {}); }

    bool isLoaded(int x, int y, int z) const;
    Block blockAt(int x, int y, int z) const;

    bool idle() const { return inFlight_ == 0 && !dirty_; }
    int viewRadius() const { return radius_; }

private:
    struct Entry {
        ChunkRef blocks;
        bool generated = false;
        bool meshed = false;  // сборка меша запрошена или закончена
    };
    struct Generated {
        ChunkPos pos;
        ChunkRef blocks;
    };

    void collect();
    void unloadFar();
    void schedule();
    bool tryMesh(ChunkPos pos, Entry& entry);

    int radius_;
    ChunkPos center_{};
    bool started_ = false;
    bool dirty_ = true;
    int inFlight_ = 0;
    std::vector<ChunkPos> order_;  // смещения от центра, ближние первыми
    std::unordered_map<ChunkPos, Entry, ChunkPosHash> chunks_;
    std::vector<FinishedMesh> ready_;
    std::vector<ChunkPos> unloaded_;

    std::mutex mutex_;  // защищает два вектора ниже
    std::vector<Generated> doneGenerate_;
    std::vector<FinishedMesh> doneMesh_;

    ThreadPool pool_;  // последним: при удалении мира потоки завершаются первыми
};
