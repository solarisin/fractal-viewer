#pragma once

namespace fv {

// Camera over the complex plane, independent of output resolution.
// For deep zoom (perturbation) the center will become an arbitrary-precision
// value; everything else already works in terms of `height`.
struct ViewState {
    double centerX = -0.5;
    double centerY = 0.0;
    double height = 3.0;  // visible vertical extent in complex-plane units

    double pixelSize(int targetHeight) const { return height / targetHeight; }
};

} // namespace fv
