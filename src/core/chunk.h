#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "block.h"

constexpr int kChunkBits = 5;
constexpr int kChunkSize = 1 << kChunkBits;  // 32
constexpr int kChunkMask = kChunkSize - 1;
constexpr int kChunkVolume = kChunkSize * kChunkSize * kChunkSize;

struct ChunkPos {
    int x = 0, y = 0, z = 0;
    bool operator==(const ChunkPos&) const = default;
};

struct ChunkPosHash {
    size_t operator()(const ChunkPos& p) const {
        uint64_t h = uint64_t(uint32_t(p.x)) * 0x9E3779B97F4A7C15ull;
        h ^= uint64_t(uint32_t(p.z)) * 0xC2B2AE3D27D4EB4Full;
        h ^= uint64_t(uint32_t(p.y)) * 0x165667B19E3779F9ull;
        return size_t(h ^ (h >> 32));
    }
};

// Порядок в памяти: x, затем z, затем y.
constexpr int blockIndex(int x, int y, int z) {
    return x | (z << kChunkBits) | (y << (2 * kChunkBits));
}

struct ChunkData {
    std::array<Block, kChunkVolume> blocks{};
};

// Готовый чанк неизменяем, поэтому потоки читают его без блокировок.
// nullptr означает чанк целиком из воздуха.
using ChunkRef = std::shared_ptr<const ChunkData>;
