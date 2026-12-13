#pragma once

#include <glad/gl.h>

#include <span>
#include <vector>

namespace fv {

struct GradientStop {
    float pos;      // 0..1, gradient wraps around
    float r, g, b;  // 0..255
};

struct Palette {
    const char* name;
    std::vector<GradientStop> stops;
};

std::span<const Palette> palettes();

// Creates a 1D RGBA8 texture (linear, repeat) sampling the cyclic gradient.
GLuint createPaletteTexture(const Palette& palette, int width = 1024);

} // namespace fv
