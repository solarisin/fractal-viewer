#pragma once

#include "core/ViewState.h"
#include "perturb/BigFixed.h"

#include <cstdint>
#include <vector>

namespace fv {

// High-precision orbit of one reference point, stored as doubles for the GPU.
// Pixels iterate only their small difference (delta) from this orbit.
//
// The array always starts with a "base" orbit from Z_0 = 0 that pixels rebase
// onto (indices 0 .. baseEnd). For the Mandelbrot set that is the whole orbit.
// For a Julia set it is the critical orbit 0, k, k^2 + k, ..., and the orbit of
// the view center follows at mainStart, after zero padding that makes
// mainStart - 1 a power of two so BLA entries line up with it.
struct ReferenceOrbit {
    BigFixed cx, cy;        // reference point: c (Mandelbrot) or z_0 (Julia)
    std::vector<double> z;  // (re, im) pairs for every stored Z
    int baseEnd = 0;        // index of the base orbit's last Z
    int mainStart = 0;      // index of the reference point's first Z
    bool julia = false;
    double kx = 0, ky = 0;  // Julia constant
    bool escaped = false;   // every orbit escaped before the iteration limit
    double minLogD = 0;     // Julia: log2 of the smallest factor deltas shrink by (<= 0)
    int iterLimit = 0;      // iteration limit it was computed with
    double bailout2 = 0;
    double ms = 0;          // compute time

    int count() const { return static_cast<int>(z.size() / 2); }
    int mainLength() const { return count() - 1 - mainStart; }  // iterations stored for the reference point
};

// Bilinear approximation table: entry (level k, index j) advances a delta by
// 2^k iterations starting at reference index m = 1 + j*2^k, via
// delta' = A*delta + B*dc, valid while |delta| < R.
struct BlaTable {
    std::vector<double> data;  // 5 doubles per entry: A.re, A.im, B.re, B.im, R
    std::vector<int> levelOffset;
    std::vector<int> levelCount;
    double maxDc = 0;          // largest |dc| the radii were computed for
    double epsilon = 0;
    double ms = 0;

    int levels() const { return static_cast<int>(levelCount.size()); }
};

ReferenceOrbit computeMandelbrotReference(const BigFixed& cx, const BigFixed& cy, int maxIter, double bailout2);
// Julia set z' = z^2 + k: critical orbit, then the orbit of z_0 = (zx, zy).
// Deltas shrink wherever the orbit passes near the critical point 0, so the
// reference gets extra precision beyond what the pixel size alone needs.
ReferenceOrbit computeJuliaReference(const BigFixed& zx, const BigFixed& zy, double kx, double ky, int maxIter,
                                     double bailout2, double pixelSize, double extent);
// For Julia orbits the step has no dc term, so B = 0 and maxDc is ignored.
BlaTable buildBla(const ReferenceOrbit& ref, double maxDc, double epsilon);

// Which perturbation formula a fractal uses.
enum class PerturbKind { None, Mandelbrot, Julia };

// Keeps the reference orbit and BLA table across frames and rebuilds them only
// when the view moves or deepens enough to need it.
class PerturbationEngine {
public:
    struct Frame {
        const ReferenceOrbit* ref = nullptr;
        const BlaTable* bla = nullptr;
        uint64_t refVersion = 0;
        uint64_t blaVersion = 0;
        double offsetX = 0, offsetY = 0;  // view center minus reference point
        bool refRebuilt = false;
        bool blaRebuilt = false;
    };

    // kx, ky: Julia constant (ignored for the Mandelbrot set).
    Frame prepare(PerturbKind kind, const ViewState& view, int width, int height, int maxIter, double bailout2,
                  double epsilon, double kx = 0, double ky = 0);
    void invalidate() { hasRef_ = false; }

private:
    ReferenceOrbit ref_;
    BlaTable bla_;
    bool hasRef_ = false;
    uint64_t refVersion_ = 0;
    uint64_t blaVersion_ = 0;
};

} // namespace fv
