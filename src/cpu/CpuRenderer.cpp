#include "cpu/CpuRenderer.h"

#include "cpu/ThreadPool.h"

#include <chrono>

namespace fv::cpu {

CpuRenderer::CpuRenderer() : pool_(new ThreadPool()) {}
CpuRenderer::~CpuRenderer() { delete pool_; }

unsigned CpuRenderer::threads() const { return pool_->size(); }

double CpuRenderer::render(const FractalDef& f, const ViewState& view, int w, int h, int maxIter,
                           double bailout2, const std::array<float, kMaxParams>& params,
                           std::vector<float>& out) {
    out.resize(static_cast<size_t>(w) * h);
    const double ps = view.pixelSize(h);
    // Same pixel-center mapping as escape_time.comp.
    const double x0 = view.centerX.toDouble() + (0.5 - w * 0.5) * ps;
    const auto t0 = std::chrono::steady_clock::now();
    pool_->parallelFor(h, [&](int row) {
        const double y = view.centerY.toDouble() + (row + 0.5 - h * 0.5) * ps;
        f.cpuRow(x0, ps, y, w, maxIter, bailout2, params.data(), out.data() + static_cast<size_t>(row) * w);
    });
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace fv::cpu
