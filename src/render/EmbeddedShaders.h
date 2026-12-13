#pragma once

#include <span>
#include <string_view>

namespace fv::shaders {

struct EmbeddedShader {
    std::string_view path;    // relative to shaders/, e.g. "fractals/mandelbrot.glsl"
    std::string_view source;
};

std::span<const EmbeddedShader> all();  // generated at build time
std::string_view get(std::string_view path);  // throws std::runtime_error if missing

} // namespace fv::shaders
