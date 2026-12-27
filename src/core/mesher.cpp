#include "mesher.h"

#include <cstring>

void buildMesh(const MeshInput& in, std::vector<Quad>& out) {
    out.clear();
    if (!in.center) return;

    constexpr int N = kChunkSize;
    constexpr int stride[3] = {1, N * N, N};  // шаг по x, y, z
    const Block* center = in.center->blocks.data();
    Block mask[N * N];

    for (int face = 0; face < 6; ++face) {
        const int d = face >> 1, u = (d + 1) % 3, v = (d + 2) % 3;
        const bool positive = (face & 1) == 0;
        const int sd = stride[d], su = stride[u], sv = stride[v];
        const Block* side = in.neighbours[face] ? in.neighbours[face]->blocks.data() : nullptr;

        for (int slice = 0; slice < N; ++slice) {
            const bool border = slice == (positive ? N - 1 : 0);
            // Откуда читать соседний слой: из этого чанка или из соседнего.
            const Block* other = border ? side : center;
            const int otherSlice = border ? (positive ? 0 : N - 1) : slice + (positive ? 1 : -1);

            Block any = 0;
            for (int j = 0; j < N; ++j) {
                const Block* a = center + slice * sd + j * sv;
                const Block* b = other ? other + otherSlice * sd + j * sv : nullptr;
                for (int i = 0; i < N; ++i) {
                    const Block own = a[i * su];
                    const bool hidden = b && isSolid(b[i * su]);
                    const Block m = hidden ? blocks::Air : own;
                    mask[j * N + i] = m;
                    any |= m;
                }
            }
            if (!any) continue;

            for (int j = 0; j < N; ++j) {
                for (int i = 0; i < N;) {
                    const Block type = mask[j * N + i];
                    if (!type) {
                        ++i;
                        continue;
                    }
                    int w = 1;
                    while (i + w < N && mask[j * N + i + w] == type) ++w;
                    int h = 1;
                    for (; j + h < N; ++h) {
                        const Block* row = mask + (j + h) * N + i;
                        int k = 0;
                        while (k < w && row[k] == type) ++k;
                        if (k < w) break;
                    }
                    for (int r = 0; r < h; ++r) std::memset(mask + (j + r) * N + i, 0, size_t(w));

                    uint32_t p[3];
                    p[d] = uint32_t(slice);
                    p[u] = uint32_t(i);
                    p[v] = uint32_t(j);
                    out.push_back({p[0] | p[1] << 5 | p[2] << 10 | uint32_t(w - 1) << 15 |
                                       uint32_t(h - 1) << 20 | uint32_t(face) << 25,
                                   type});
                    i += w;
                }
            }
        }
    }
}
