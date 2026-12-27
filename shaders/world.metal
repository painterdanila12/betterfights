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
    float3(0.93, 0.90, 0.82),   // мел
    float3(0.86, 0.62, 0.24),   // янтарное дерево
    float3(0.27, 0.40, 0.60),   // войлок
    float3(0.68, 0.29, 0.32),   // кирпич
    float3(0.88, 0.80, 0.50),   // солома
    float3(0.93, 0.68, 0.30),   // войлок команд
    float3(0.33, 0.54, 0.76),
    float3(0.42, 0.66, 0.40),
    float3(0.76, 0.34, 0.45),
    float3(1.00, 0.78, 0.36),   // маяки команд
    float3(0.45, 0.72, 1.00),
    float3(0.56, 0.88, 0.50),
    float3(1.00, 0.46, 0.60),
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

    float light = 0.66 + 0.08 * n.y + 0.42 * saturate(dot(n, f.sun.xyz));
    float3 color = kPalette[min(in.block, 18u)] * shade * (in.block >= 15u ? 1.15 : light);

    float dist = length(in.rel);
    float fog = smoothstep(0.35, 1.0, dist / f.sun.w);
    float3 dir = in.rel / dist;
    color = mix(color, skyColor(normalize(float3(dir.x, max(dir.y, 0.0), dir.z)), f.sun.xyz), fog);
    return float4(color, 1);
}

// Рамка вокруг блока под прицелом и ход ломания.
struct Target {
    float4 offset;  // xyz: угол блока относительно камеры, w: прогресс от 0 до 1
};

struct TargetOut {
    float4 pos [[position]];
    float3 local;
    uint axis [[flat]];
};

vertex TargetOut targetVertex(uint id [[vertex_id]],
                              constant Frame& f [[buffer(0)]],
                              constant Target& t [[buffer(1)]]) {
    constexpr uint corners[6] = {0, 1, 2, 0, 2, 3};
    uint face = id / 6, corner = corners[id % 6];
    uint d = face >> 1;
    float3 p = 0;
    p[d] = (face & 1) ? 0.0 : 1.0;
    p[(d + 1) % 3] = (corner == 1 || corner == 2) ? 1.0 : 0.0;
    p[(d + 2) % 3] = corner >= 2 ? 1.0 : 0.0;
    TargetOut out;
    out.pos = f.viewProj * float4((p - 0.5) * 1.004 + 0.5 + t.offset.xyz, 1);
    out.local = p;
    out.axis = d;
    return out;
}

fragment float4 targetFragment(TargetOut in [[stage_in]], constant Target& t [[buffer(1)]]) {
    float2 uv = float2(in.local[(in.axis + 1) % 3], in.local[(in.axis + 2) % 3]);
    float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
    float px = max(fwidth(uv.x), fwidth(uv.y));
    float alpha = 0.65 * (1.0 - smoothstep(0.012, 0.012 + px, edge));

    // Ломание идёт десятью ступенями: ромбики растут, пока не закроют грань.
    if (t.offset.w > 0) {
        float stage = floor(t.offset.w * 10.0 + 1.0) / 10.0;
        float2 g = abs(fract(uv * 4.0) - 0.5);
        float size = g.x + g.y;
        float limit = stage * 0.75;
        alpha = max(alpha, 0.5 * (1.0 - smoothstep(limit - px * 4.0, limit, size)));
    }
    return float4(0.08, 0.09, 0.11, alpha);
}

// Прицел и панель: прямоугольники со скруглением, размеры в пикселях.
struct HudItem {
    float4 rect;    // центр и половина размера, y вверх
    float4 color;   // если block не ноль, цвет берётся из палитры
    float radius;
    uint block;
    float2 screen;
};

struct HudOut {
    float4 pos [[position]];
    float2 local;
    uint item [[flat]];
};

vertex HudOut hudVertex(uint id [[vertex_id]], uint item [[instance_id]],
                        constant HudItem* items [[buffer(0)]]) {
    constant HudItem& h = items[item];
    float2 c = float2(id & 1, id >> 1) * 2.0 - 1.0;
    float2 local = c * (h.rect.zw + 1.0);
    return {float4((h.rect.xy + local) / h.screen * 2.0 - 1.0, 0, 1), local, item};
}

fragment float4 hudFragment(HudOut in [[stage_in]], constant HudItem* items [[buffer(0)]]) {
    constant HudItem& h = items[in.item];
    float2 q = abs(in.local) - h.rect.zw + h.radius;
    float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - h.radius;
    float3 color = h.block ? kPalette[min(h.block, 18u)] : h.color.rgb;
    return float4(color, h.color.a * saturate(0.5 - dist));
}

// Коробки: части персонажей и парящие ресурсы.
struct BoxItem {
    float4 center;  // относительно камеры, w: поворот вокруг вертикали
    float4 half_;   // половина размера, w: собственное свечение
    float4 color;
};

struct BoxOut {
    float4 pos [[position]];
    float3 normal;
    float4 color;
};

vertex BoxOut boxVertex(uint id [[vertex_id]], uint item [[instance_id]],
                        constant Frame& f [[buffer(0)]], const device BoxItem* boxes [[buffer(1)]]) {
    constexpr uint corners[6] = {0, 1, 2, 0, 2, 3};
    uint face = id / 6, corner = corners[id % 6];
    uint d = face >> 1;
    float3 p = 0, n = 0;
    n[d] = (face & 1) ? -1.0 : 1.0;
    p[d] = n[d];
    p[(d + 1) % 3] = (corner == 1 || corner == 2) ? 1.0 : -1.0;
    p[(d + 2) % 3] = corner >= 2 ? 1.0 : -1.0;
    BoxItem b = boxes[item];
    p *= b.half_.xyz;
    float s = sin(b.center.w), c = cos(b.center.w);
    float3x3 turn = float3x3(float3(c, 0, s), float3(0, 1, 0), float3(-s, 0, c));
    BoxOut out;
    out.pos = f.viewProj * float4(turn * p + b.center.xyz, 1);
    out.normal = turn * n;
    out.color = float4(b.color.rgb, b.half_.w);
    return out;
}

fragment float4 boxFragment(BoxOut in [[stage_in]], constant Frame& f [[buffer(0)]]) {
    float light = 0.66 + 0.08 * in.normal.y + 0.42 * saturate(dot(in.normal, f.sun.xyz));
    return float4(in.color.rgb * mix(light, 1.1, in.color.a), 1);
}

struct GlyphItem {
    float4 rect;
    float4 uv;
    float4 color;
    float2 screen;
    float2 unused;
};

struct GlyphOut {
    float4 pos [[position]];
    float2 uv;
    float4 color [[flat]];
};

vertex GlyphOut textVertex(uint id [[vertex_id]], uint item [[instance_id]],
                           const device GlyphItem* glyphs [[buffer(0)]]) {
    GlyphItem g = glyphs[item];
    float2 c = float2(id & 1, id >> 1);
    float2 p = (g.rect.xy + c * g.rect.zw) / g.screen * 2.0 - 1.0;
    return {float4(p, 0, 1), float2(g.uv.x + c.x * g.uv.z, g.uv.y + (1.0 - c.y) * g.uv.w), g.color};
}

fragment float4 textFragment(GlyphOut in [[stage_in]], texture2d<float> atlas [[texture(0)]]) {
    constexpr sampler s(filter::linear);
    return float4(in.color.rgb, in.color.a * atlas.sample(s, in.uv).r);
}
