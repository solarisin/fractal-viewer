#pragma once

#include "core/ViewState.h"
#include "perturb/BigFixed.h"

#include <cstdint>
#include <vector>

namespace fv {

// High-precision orbit of one reference point, stored as doubles for the GPU.
// Pixels iterate only their small difference (delta) from this orbit.
struct ReferenceOrbit {
    BigFixed cx, cy;
    std::vector<double> z;  // (re, im) pairs for Z_0 .. Z_{count-1}
    bool escaped = false;
    int iterLimit = 0;      // iteration limit it was computed with
    double bailout2 = 0;
    double ms = 0;          // compute time

    int count() const { return static_cast<int>(z.size() / 2); }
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
BlaTable buildMandelbrotBla(const ReferenceOrbit& ref, double maxDc, double epsilon);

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

    Frame prepare(const ViewState& view, int width, int height, int maxIter, double bailout2, double epsilon);
    void invalidate() { hasRef_ = false; }

private:
    ReferenceOrbit ref_;
    BlaTable bla_;
    bool hasRef_ = false;
    uint64_t refVersion_ = 0;
    uint64_t blaVersion_ = 0;
};

} // namespace fv
