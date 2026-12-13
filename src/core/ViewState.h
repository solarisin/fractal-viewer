#pragma once

#include "perturb/BigFixed.h"

#include <algorithm>

namespace fv {

// Camera over the complex plane, independent of output resolution. The center
// is arbitrary precision so it stays exact at any zoom depth; `height` (visible
// vertical extent) is a double, which limits zoom to roughly 1e-290.
struct ViewState {
    BigFixed centerX;
    BigFixed centerY{0.0};
    double height = 3.0;

    static constexpr double kMinHeight = 1e-290;
    static constexpr double kMaxHeight = 64.0;

    ViewState() : centerX(-0.5) {}
    ViewState(double cx, double cy, double h) : centerX(cx), centerY(cy), height(h) {}
    ViewState(BigFixed cx, BigFixed cy, double h) : centerX(std::move(cx)), centerY(std::move(cy)), height(h) {}

    double pixelSize(int targetHeight) const { return height / targetHeight; }

    // Moves the center by (dx, dy) complex-plane units, growing precision as needed.
    void pan(double dx, double dy) {
        ensurePrecision();
        centerX.addDouble(dx);
        centerY.addDouble(dy);
    }

    // Enough limbs to place the center to well below a pixel at 16k resolution.
    void ensurePrecision() {
        const int n = BigFixed::limbsForPixelSize(height / 16384.0);
        if (centerX.limbs() < n) centerX.setLimbs(n);
        if (centerY.limbs() < n) centerY.setLimbs(n);
    }
};

} // namespace fv
