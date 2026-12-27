#include <metal_stdlib>
using namespace metal;

// Совпадает со структурой Frame в src/mac/renderer.mm.
struct Frame {
    float4x4 viewProj;  // камера в начале координат
    float4 right;       // уже умножены на размер экрана
    float4 up;
    float4 forward;
    float4 sun;         // xyz направление, w дальность тумана
};

// xyz: чанк относительно камеры. pattern: координаты чанка по модулю 256 блоков,
// чтобы рисунок блоков не терял точность вдали от начала мира.
struct ChunkInfo {
    float4 offset;
    float4 pattern;
};

constant float3 kPalette[] = {
    float3(1, 0, 1),            // воздух, не рисуется
    float3(0.16, 0.17, 0.20),   // основа
    float3(0.36, 0.42, 0.47),   // сланец
    float3(0.72, 0.52, 0.36),   // глина
    float3(0.27, 0.56, 0.50),   // мох
    float3(0.90, 0.55, 0.42),   // коралловый песок
};

static float3 skyColor(float3 dir, float3 sun) {
    float h = saturate(dir.y);
    float3 c = mix(float3(0.96, 0.87, 0.72), float3(0.33, 0.60, 0.78), pow(h, 0.45));
    float d = saturate(dot(dir, sun));
    return c + float3(1.0, 0.85, 0.6) * (smoothstep(0.9990, 0.9994, d) + 0.18 * pow(d, 24.0));
}

struct SkyOut {
    float4 pos [[position]];
    float3 dir;
};

vertex SkyOut skyVertex(uint id [[vertex_id]], constant Frame& f [[buffer(0)]]) {
    float2 p = float2((id << 1) & 2, id & 2) * 2.0 - 1.0;
    return {float4(p, 0, 1), f.forward.xyz + f.right.xyz * p.x + f.up.xyz * p.y};
}

fragment float4 skyFragment(SkyOut in [[stage_in]], constant Frame& f [[buffer(0)]]) {
    return float4(skyColor(normalize(in.dir), f.sun.xyz), 1);
}

struct BlockOut {
    float4 pos [[position]];
    float3 rel;                 // точка относительно камеры
    float3 cell;                // точка в координатах рисунка
    uint face [[flat]];
    uint block [[flat]];
};

vertex BlockOut blockVertex(uint id [[vertex_id]],
                            constant Frame& f [[buffer(0)]],
                            const device uint2* quads [[buffer(1)]],
                            constant ChunkInfo& chunk [[buffer(2)]]) {
    uint2 q = quads[id >> 2];
    uint corner = id & 3;
    uint face = (q.x >> 25) & 7;
    uint d = face >> 1, u = (d + 1) % 3, v = (d + 2) % 3;
    if (face & 1) corner = 3 - corner;  // обратный обход для граней, смотрящих в минус

    float3 p = float3(q.x & 31, (q.x >> 5) & 31, (q.x >> 10) & 31);
    if (!(face & 1)) p[d] += 1;
    if (corner == 1 || corner == 2) p[u] += float(((q.x >> 15) & 31) + 1);
    if (corner >= 2) p[v] += float(((q.x >> 20) & 31) + 1);

    BlockOut out;
    out.rel = p + chunk.offset.xyz;
    out.pos = f.viewProj * float4(out.rel, 1);
    out.cell = p + chunk.pattern.xyz;
    out.face = face;
    out.block = q.y;
    return out;
}

static float hash(float3 p) {
    p = fract(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

fragment float4 blockFragment(BlockOut in [[stage_in]], constant Frame& f [[buffer(0)]]) {
    uint d = in.face >> 1;
    float3 n = 0;
    n[d] = (in.face & 1) ? -1.0 : 1.0;

    // Рисунок считается на лету: оттенок каждого блока, косые штрихи и мягкий шов.
    float2 uv = float2(in.cell[(d + 1) % 3], in.cell[(d + 2) % 3]);
    float3 id = floor(in.cell - n * 0.5);
    id = id - 256.0 * floor(id / 256.0);
    float2 t = fract(uv);
    float px = max(fwidth(uv.x), fwidth(uv.y));     // сколько блоков в пикселе
    float detail = saturate(1.0 - px * 3.0);        // вдали рисунок гаснет и не рябит

    float shade = 1.0 + (hash(id) - 0.5) * 0.12 * detail;
    float stripes = sin((t.x + t.y) * 6.2831853 * 3.0);
    shade += stripes * 0.018 * saturate(1.0 - px * 10.0);
    float edge = min(min(t.x, 1.0 - t.x), min(t.y, 1.0 - t.y));
    shade *= 1.0 - 0.16 * detail * (1.0 - smoothstep(0.0, 0.05 + px, edge));

    float light = 0.52 + 0.12 * n.y + 0.50 * saturate(dot(n, f.sun.xyz));
    float3 color = kPalette[min(in.block, 5u)] * shade * light;

    float dist = length(in.rel);
    float fog = smoothstep(0.35, 1.0, dist / f.sun.w);
    float3 dir = in.rel / dist;
    color = mix(color, skyColor(normalize(float3(dir.x, max(dir.y, 0.0), dir.z)), f.sun.xyz), fog);
    return float4(color, 1);
}
