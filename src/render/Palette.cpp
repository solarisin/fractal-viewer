#include "render/Palette.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fv {

std::span<const Palette> palettes() {
    static const std::vector<Palette> list = {
        {"Classic", {{0.0f, 0, 7, 100}, {0.16f, 32, 107, 203}, {0.42f, 237, 255, 255},
                     {0.6425f, 255, 170, 0}, {0.8575f, 0, 2, 0}}},
        {"Fire", {{0.0f, 0, 0, 0}, {0.25f, 140, 10, 0}, {0.5f, 255, 120, 0},
                  {0.75f, 255, 240, 140}, {0.9f, 120, 30, 0}}},
        {"Ocean", {{0.0f, 0, 12, 30}, {0.3f, 0, 80, 140}, {0.55f, 90, 200, 220},
                   {0.7f, 240, 250, 255}, {0.85f, 20, 60, 110}}},
        {"Grayscale", {{0.0f, 0, 0, 0}, {0.5f, 255, 255, 255}}},
        {"Rainbow", {{0.0f, 255, 0, 0}, {1 / 6.f, 255, 255, 0}, {2 / 6.f, 0, 255, 0},
                     {3 / 6.f, 0, 255, 255}, {4 / 6.f, 0, 0, 255}, {5 / 6.f, 255, 0, 255}}},
    };
    return list;
}

GLuint createPaletteTexture(const Palette& palette, int width) {
    const auto& s = palette.stops;
    std::vector<uint8_t> px(static_cast<size_t>(width) * 4);
    for (int i = 0; i < width; ++i) {
        float t = (i + 0.5f) / width;
        // Find the segment [a, b] containing t, wrapping from the last stop to the first.
        size_t b = 0;
        while (b < s.size() && s[b].pos <= t) ++b;
        size_t a = (b + s.size() - 1) % s.size();
        b %= s.size();
        float pa = s[a].pos, pb = s[b].pos;
        if (pb <= pa) pb += 1.0f;
        float tt = t < pa ? t + 1.0f : t;
        float f = pb > pa ? (tt - pa) / (pb - pa) : 0.0f;
        f = f * f * (3.0f - 2.0f * f);  // smoothstep for softer transitions
        auto lerp = [f](float x, float y) { return static_cast<uint8_t>(std::lround(x + (y - x) * f)); };
        px[i * 4 + 0] = lerp(s[a].r, s[b].r);
        px[i * 4 + 1] = lerp(s[a].g, s[b].g);
        px[i * 4 + 2] = lerp(s[a].b, s[b].b);
        px[i * 4 + 3] = 255;
    }
    GLuint tex = 0;
    glCreateTextures(GL_TEXTURE_1D, 1, &tex);
    glTextureStorage1D(tex, 1, GL_RGBA8, width);
    glTextureSubImage1D(tex, 0, 0, width, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_REPEAT);
    return tex;
}

} // namespace fv
