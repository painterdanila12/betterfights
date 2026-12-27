#pragma once
#include "chunk.h"

constexpr int kWorldChunksY = 2;  // высота мира в чанках
constexpr int kGroundY = 16;      // верх поверхности

// Плоский мир. Функция чистая, её можно вызывать из любого потока.
ChunkRef generateChunk(ChunkPos pos);
