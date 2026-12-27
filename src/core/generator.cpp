#include "generator.h"

#include <cmath>

namespace {
float hash(int x, int z) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xFFFFFF) / float(0xFFFFFF);
}
}  // namespace

float valueNoise(float x, float z) {
    const float fx = std::floor(x), fz = std::floor(z);
    const int ix = int(fx), iz = int(fz);
    float tx = x - fx, tz = z - fz;
    tx = tx * tx * (3 - 2 * tx);
    tz = tz * tz * (3 - 2 * tz);
    const float a = std::lerp(hash(ix, iz), hash(ix + 1, iz), tx);
    const float b = std::lerp(hash(ix, iz + 1), hash(ix + 1, iz + 1), tx);
    return std::lerp(a, b, tz);
}

ChunkRef generateChunk(ChunkPos pos) {
    const int baseY = pos.y * kChunkSize;
    if (pos.y < 0 || baseY >= kGroundY) return nullptr;

    auto chunk = std::make_shared<ChunkData>();
    for (int z = 0; z < kChunkSize; ++z) {
        for (int x = 0; x < kChunkSize; ++x) {
            const float wx = float(pos.x * kChunkSize + x), wz = float(pos.z * kChunkSize + z);
            const float n = valueNoise(wx / 23.f, wz / 23.f) * 0.75f + valueNoise(wx / 7.f, wz / 7.f) * 0.25f;
            const Block top = n > 0.68f ? blocks::Coral : blocks::Moss;
            for (int y = 0; y < kChunkSize && baseY + y < kGroundY; ++y) {
                const int wy = baseY + y;
                Block b = blocks::Slate;
                if (wy == 0) b = blocks::Core;
                else if (wy == kGroundY - 1) b = top;
                else if (wy >= kGroundY - 5) b = blocks::Clay;
                chunk->blocks[size_t(blockIndex(x, y, z))] = b;
            }
        }
    }
    return chunk;
}
