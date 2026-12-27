#include "save.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>

#include "generator.h"
#include "protocol.h"

namespace {
constexpr uint32_t kMagic = 0x31585856;  // "VXX1"
}

bool saveWorld(const std::string& path, const World& world, const Player& p) {
    std::vector<uint8_t> out;
    auto put = [&](auto v) {
        const auto* b = reinterpret_cast<const uint8_t*>(&v);
        out.insert(out.end(), b, b + sizeof v);
    };
    const auto chunks = world.editedChunks();
    put(kMagic);
    for (const double v : p.pos) put(v);
    put(p.yaw);
    put(p.pitch);
    put(uint32_t(chunks.size()));
    for (const auto& [pos, blocks] : chunks) {
        put(int32_t(pos.x));
        put(int32_t(pos.y));
        put(int32_t(pos.z));
        // Повторы подряд: длина и блок.
        for (int i = 0; i < kChunkVolume;) {
            int n = 1;
            while (i + n < kChunkVolume && blocks->blocks[size_t(i + n)] == blocks->blocks[size_t(i)]) ++n;
            put(uint16_t(n));
            put(blocks->blocks[size_t(i)]);
            i += n;
        }
    }
    // Сначала рядом, потом замена: сбой посреди записи не испортит старый файл.
    const std::string temp = path + ".new";
    {
        std::ofstream f(temp, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()));
        f.close();
        if (!f) return false;
    }
    return std::rename(temp.c_str(), path.c_str()) == 0;
}

bool loadWorld(const std::string& path, World& world, Player& player) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    const std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), {});
    Reader r(data);
    if (r.get<uint32_t>() != kMagic) return false;
    double pos[3];
    for (double& v : pos) v = r.get<double>();
    const float yaw = r.get<float>(), pitch = r.get<float>();
    const auto count = r.get<uint32_t>();
    std::vector<std::pair<ChunkPos, ChunkRef>> chunks;
    for (uint32_t c = 0; c < count && r.ok; ++c) {
        ChunkPos at;
        at.x = r.get<int32_t>();
        at.y = r.get<int32_t>();
        at.z = r.get<int32_t>();
        if (at.y < 0 || at.y >= kWorldChunksY) return false;
        auto chunk = std::make_shared<ChunkData>();
        for (int i = 0; i < kChunkVolume;) {
            const int n = r.get<uint16_t>();
            const Block b = r.get<Block>();
            if (!r.ok || n == 0 || i + n > kChunkVolume || b >= blocks::Count) return false;
            std::fill_n(chunk->blocks.begin() + i, n, b);
            i += n;
        }
        chunks.emplace_back(at, std::move(chunk));
    }
    if (!r.ok || !std::isfinite(yaw) || !std::isfinite(pitch)) return false;
    for (const double v : pos)
        if (!std::isfinite(v) || std::abs(v) > 1e7) return false;
    for (auto& [at, chunk] : chunks) world.restore(at, std::move(chunk));
    player.teleport(pos[0], pos[1], pos[2]);
    player.yaw = yaw;
    player.pitch = pitch;
    return true;
}
