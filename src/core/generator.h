#pragma once
#include "chunk.h"

constexpr int kWorldChunksY = 2;  // высота мира в чанках
constexpr int kGroundY = 16;      // верх поверхности

// Плоский мир. Функция чистая, её можно вызывать из любого потока.
float valueNoise(float x, float z);  // от 0 до 1

ChunkRef generateChunk(ChunkPos pos);
