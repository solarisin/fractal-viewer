#include "fractals/FractalDef.h"

#include "cpu/CpuRenderer.h"

namespace fv {

std::span<const FractalDef> fractals() {
    static const std::vector<FractalDef> defs = {
        {
            .id = "mandelbrot",
            .name = "Mandelbrot",
            .shaderPath = "fractals/mandelbrot.glsl",
            .defaultView = {-0.6, 0.0, 2.6},
            .params = {},
            .cpuRow = cpu::mandelbrotRow(),
            .perturb = PerturbKind::Mandelbrot,
        },
        {
            .id = "julia",
            .name = "Julia",
            .shaderPath = "fractals/julia.glsl",
            .defaultView = {0.0, 0.0, 2.6},
            .params = {{"c real", -2.0f, 2.0f, -0.8f}, {"c imag", -2.0f, 2.0f, 0.156f}},
            .perturb = PerturbKind::Julia,
        },
        {
            .id = "burning_ship",
            .name = "Burning Ship",
            .shaderPath = "fractals/burning_ship.glsl",
            .defaultView = {-0.45, 0.5, 2.8},
            .params = {},
        },
        {
            .id = "apollonian",
            .name = "Apollonian Gasket",
            .shaderPath = "fractals/apollonian.glsl",
            .defaultView = {0.0, 0.0, 2.2},
            .params = {},
            .kernel = "apollonian.comp",
        },
    };
    return defs;
}

} // namespace fv
