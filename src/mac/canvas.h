#pragma once
#include <simd/simd.h>

#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "../core/block.h"

// Совпадают со структурами в shaders/world.metal.
struct HudItem {
    simd_float4 rect, color;  // центр и половина размера
    float radius;
    uint32_t block;
    simd_float2 screen;
};
static_assert(sizeof(HudItem) == 48);

struct GlyphItem {
    simd_float4 rect, uv, color;  // левый нижний угол и размер
    simd_float2 screen, unused;
};
static_assert(sizeof(GlyphItem) == 64);

struct BoxItem {
    simd_float4 center;  // относительно камеры, w: поворот
    simd_float4 half;    // половина размера, w: собственное свечение
    simd_float4 color;
};
static_assert(sizeof(BoxItem) == 48);

struct GlyphInfo {
    simd_float4 uv;
    float advance;  // в долях размера шрифта
};

struct Font {
    // Клетка атласа в долях размера шрифта и место буквы в ней.
    static constexpr float kCell = 64.f / 40, kLeft = 8.f / 40, kBottom = 18.f / 40;
    std::unordered_map<char32_t, GlyphInfo> glyphs;
};

// Плоская графика поверх мира. Координаты в точках, начало слева внизу.
class Canvas {
public:
    Canvas(const Font& font, float width, float height, float scale)
        : width(width), height(height), font_(font), scale_(scale) {}

    void rect(float cx, float cy, float w, float h, float radius, simd_float4 color, Block block = 0) {
        const float s = scale_;
        rects.push_back({simd_make_float4(cx * s, cy * s, w * s / 2, h * s / 2), color, radius * s, block,
                         {width * s, height * s}});
    }

    float measure(std::string_view text, float size) const {
        float w = 0;
        each(text, [&](const GlyphInfo& g) { w += g.advance * size; });
        return w;
    }

    // align: 0 от левого края, 0.5 по центру, 1 к правому краю. y: линия букв.
    void text(float x, float y, float size, std::string_view text, simd_float4 color, float align = 0) {
        const float s = scale_;
        x -= measure(text, size) * align;
        each(text, [&](const GlyphInfo& g) {
            glyphs.push_back({simd_make_float4((x - Font::kLeft * size) * s, (y - Font::kBottom * size) * s,
                                               Font::kCell * size * s, Font::kCell * size * s),
                              g.uv, color, {width * s, height * s}, {}});
            x += g.advance * size;
        });
    }

    const float width, height;
    std::vector<HudItem> rects;
    std::vector<GlyphItem> glyphs;

private:
    template <class F>
    void each(std::string_view s, F f) const {
        for (size_t i = 0; i < s.size();) {
            const auto c = uint8_t(s[i]);
            const int n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            char32_t code = n == 1 ? c : c & (0xFF >> (n + 1));
            for (int k = 1; k < n && i + size_t(k) < s.size(); ++k) code = code << 6 | (uint8_t(s[i + size_t(k)]) & 0x3F);
            i += size_t(n);
            auto it = font_.glyphs.find(code);
            if (it == font_.glyphs.end()) it = font_.glyphs.find(U'?');
            if (it != font_.glyphs.end()) f(it->second);
        }
    }

    const Font& font_;
    float scale_;
};
