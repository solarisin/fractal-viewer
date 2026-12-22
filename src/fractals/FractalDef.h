#pragma once

#include "core/ViewState.h"
#include "perturb/Perturbation.h"

#include <span>
#include <vector>

namespace fv {

inline constexpr int kMaxParams = 8;

struct ParamDesc {
    const char* name;
    float min;
    float max;
    float def;
};

// CPU kernel for one row of pixels. Pixel i is at (x0 + i*dx, y).
// Writes smooth iteration counts (or -1 for interior) to out[0..width).
using CpuRowFn = void (*)(double x0, double dx, double y, int width, int maxIter,
                          double bailout2, const float* params, float* out);

// Everything the app needs to know about one fractal type. Adding a fractal
// means adding a GLSL file under shaders/fractals and an entry in Fractals.cpp.
struct FractalDef {
    const char* id;
    const char* name;
    const char* shaderPath;   // embedded GLSL implementing fractal_init / fractal_step
    ViewState defaultView;
    std::vector<ParamDesc> params;
    CpuRowFn cpuRow = nullptr; // optional SIMD CPU implementation
    PerturbKind perturb = PerturbKind::None; // deep zoom via perturbation + BLA (GPU)
    const char* kernel = "escape_time.comp"; // compute kernel that shaderPath plugs into
};

std::span<const FractalDef> fractals();

} // namespace fv
