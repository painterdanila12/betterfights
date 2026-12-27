#pragma once
#include <functional>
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
    uint64_t version = 0;
};

struct BlockEdit {
    int x, y, z;
    Block block;
};

struct WorldOptions {
    std::function<ChunkRef(ChunkPos)> generate;  // пусто: плоский мир
    bool openBottom = false;                     // внизу пустота, а не дно
    bool meshes = true;                          // серверу меши не нужны
};

// Бесконечный по горизонтали мир. Все публичные методы вызываются из главного
// потока; генерация и сборка мешей идут в пуле потоков.
class World {
public:
    explicit World(int viewRadius, unsigned threads = 0, WorldOptions options = {});

    // Загружает чанки вокруг точки, ближние первыми, и выгружает дальние.
    void update(double x, double z);

    // Забирают накопленное с прошлого вызова.
    std::vector<FinishedMesh> takeMeshes() { return std::exchange(ready_, {}); }
    std::vector<ChunkPos> takeUnloaded() { return std::exchange(unloaded_, {}); }

    // Чанки, которые менял игрок: для сохранения на диск и загрузки до первого update().
    std::vector<std::pair<ChunkPos, ChunkRef>> editedChunks() const;
    void restore(ChunkPos pos, ChunkRef blocks) { edited_[pos] = std::move(blocks); }

    bool isLoaded(int x, int y, int z) const;
    Block blockAt(int x, int y, int z) const;

    // Меняет блок и сразу пересобирает меши, которых это касается (около 0,1 мс на чанк).
    // Нижний слой и незагруженные чанки менять нельзя: вернёт false.
    bool setBlock(int x, int y, int z, Block block);
    // То же для многих блоков: каждый меш пересобирается один раз.
    void setBlocks(const std::vector<BlockEdit>& edits);

    bool idle() const { return inFlight_ == 0 && !dirty_; }
    int viewRadius() const { return radius_; }

private:
    struct Entry {
        ChunkRef blocks;
        bool generated = false;
        bool meshed = false;  // сборка меша запрошена или закончена
        bool edited = false;
        uint64_t version = 0;  // какой меш ждём; более старые отбрасываем
    };
    struct Generated {
        ChunkPos pos;
        ChunkRef blocks;
    };

    void collect();
    void unloadFar();
    void schedule();
    void tryMesh(ChunkPos pos, Entry& entry);
    bool gather(ChunkPos pos, const Entry& entry, MeshInput& in) const;
    void remesh(ChunkPos pos);
    bool edit(const BlockEdit& e, std::vector<ChunkPos>& touched);

    int radius_;
    WorldOptions options_;
    ChunkPos center_{};
    bool started_ = false;
    bool dirty_ = true;
    int inFlight_ = 0;
    std::vector<ChunkPos> order_;  // смещения от центра, ближние первыми
    std::unordered_map<ChunkPos, Entry, ChunkPosHash> chunks_;
    // Изменённые чанки, которые сейчас выгружены. Живут до выхода из игры.
    std::unordered_map<ChunkPos, ChunkRef, ChunkPosHash> edited_;
    uint64_t lastVersion_ = 0;
    std::vector<FinishedMesh> ready_;
    std::vector<ChunkPos> unloaded_;

    std::mutex mutex_;  // защищает два вектора ниже
    std::vector<Generated> doneGenerate_;
    std::vector<FinishedMesh> doneMesh_;

    ThreadPool pool_;  // последним: при удалении мира потоки завершаются первыми
};
