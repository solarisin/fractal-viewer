#pragma once

#include "core/ViewState.h"
#include "fractals/FractalDef.h"

#include <array>
#include <vector>

namespace fv::cpu {

// Best Mandelbrot row kernel for this CPU (AVX-512 > AVX2 > scalar).
CpuRowFn mandelbrotRow();
const char* isaName();

class ThreadPool;

class CpuRenderer {
public:
    CpuRenderer();
    ~CpuRenderer();

    unsigned threads() const;

    // Renders w x h smooth iteration counts (bottom row first) into `out`.
    // Returns elapsed milliseconds. The fractal must have a cpuRow kernel.
    double render(const FractalDef& f, const ViewState& view, int w, int h, int maxIter,
                  double bailout2, const std::array<float, kMaxParams>& params,
                  std::vector<float>& out);

private:
    ThreadPool* pool_;
};

} // namespace fv::cpu
