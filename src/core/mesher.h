#pragma once
#include <cstdint>
#include <vector>

#include "chunk.h"

// Грани: 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z.
//
// Один прямоугольник занимает 8 байт, вершины из него строит вершинный шейдер.
//   shape: x:5 y:5 z:5 (w-1):5 (h-1):5 face:3
//   block: тип блока
struct Quad {
    uint32_t shape;
    uint32_t block;
};
static_assert(sizeof(Quad) == 8);

struct MeshInput {
    ChunkRef center;
    ChunkRef neighbours[6];  // в порядке граней
};

// Жадная сборка: соседние одинаковые грани сливаются в один прямоугольник.
void buildMesh(const MeshInput& in, std::vector<Quad>& out);
