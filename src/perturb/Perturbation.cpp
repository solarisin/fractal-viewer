#include "perturb/Perturbation.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>

namespace fv {

namespace {
using Clock = std::chrono::steady_clock;
constexpr int kMaxJuliaLimbs = 40;  // 2496 fractional bits

// Limbs to resolve 2^log2Size, in log space because Julia scales underflow doubles.
int limbsForLog2Size(double log2Size) {
    const double bits = std::max(-log2Size, 0.0) + 64.0;  // same guard bits as limbsForPixelSize
    return std::min(1 + std::max(1, static_cast<int>(std::ceil(bits / 64.0))), kMaxJuliaLimbs);
}
double msSince(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

// Appends the orbit z' = z^2 + c from z_0 (stored first) to out, as doubles.
// Returns true if it escaped within maxIter iterations.
bool appendOrbit(BigFixed zr, BigFixed zi, const BigFixed& cr, const BigFixed& ci, int maxIter, double bailout2,
                 std::vector<double>& out) {
    const int n = zr.limbs();
    BigFixed zr2(0.0, n), zi2(0.0, n), t(0.0, n);
    std::vector<uint64_t> scratch;
    double dr = zr.toDouble(), di = zi.toDouble();
    out.push_back(dr);
    out.push_back(di);
    if (dr * dr + di * di > bailout2) return true;
    for (int i = 0; i < maxIter; ++i) {
        BigFixed::mul(zr, zr, zr2, scratch);
        BigFixed::mul(zi, zi, zi2, scratch);
        BigFixed::mul(zr, zi, t, scratch);
        t.mul2();
        BigFixed::sub(zr2, zi2, zr);
        BigFixed::add(zr, cr, zr);
        BigFixed::add(t, ci, zi);
        dr = zr.toDouble();
        di = zi.toDouble();
        out.push_back(dr);
        out.push_back(di);
        if (dr * dr + di * di > bailout2) return true;
    }
    return false;
}
} // namespace

ReferenceOrbit computeMandelbrotReference(const BigFixed& cx, const BigFixed& cy, int maxIter, double bailout2) {
    const auto t0 = Clock::now();
    ReferenceOrbit ref;
    const int n = std::max(cx.limbs(), cy.limbs());
    ref.cx = cx;
    ref.cy = cy;
    ref.cx.setLimbs(n);
    ref.cy.setLimbs(n);
    ref.iterLimit = maxIter;
    ref.bailout2 = bailout2;
    ref.z.reserve(static_cast<size_t>(std::min(maxIter, 1 << 22) + 1) * 2);
    ref.escaped = appendOrbit(BigFixed(0.0, n), BigFixed(0.0, n), ref.cx, ref.cy, maxIter, bailout2, ref.z);
    ref.baseEnd = ref.count() - 1;
    ref.mainStart = 0;
    ref.ms = msSince(t0);
    return ref;
}

static ReferenceOrbit computeJuliaReferenceAt(const BigFixed& zx, const BigFixed& zy, double kx, double ky,
                                              int maxIter, double bailout2, int n);

namespace {
// Smallest log2 factor by which pixel deltas shrink along the orbit stored from
// index start. A Julia delta starts at the pixel offset and is multiplied by
// about 2Z each step, so near the critical point it can fall far below the pixel
// size, and the reference must resolve it. A pixel's own factor is 2(Z + delta),
// so |delta| bounds the factor from below. Stops once deltas reach order one.
double minDeltaScale(const std::vector<double>& z, int start, double logSpread) {
    double logD = 0, minLogD = 0;
    const int count = static_cast<int>(z.size() / 2);
    for (int i = start; i + 1 < count; ++i) {
        const double a = 2.0 * std::hypot(z[2 * i], z[2 * i + 1]);
        const double la = std::max(a > 0 ? std::log2(a) : -1e9, logSpread + logD + 1.0);
        logD += la;
        minLogD = std::min(minLogD, logD);
        if (logSpread + logD > 0) break;
    }
    return minLogD;
}
} // namespace

ReferenceOrbit computeJuliaReference(const BigFixed& zx, const BigFixed& zy, double kx, double ky, int maxIter,
                                     double bailout2, double pixelSize, double extent) {
    const auto t0 = Clock::now();
    ReferenceOrbit ref;
    int n = std::max(zx.limbs(), zy.limbs());
    for (;;) {
        ref = computeJuliaReferenceAt(zx, zy, kx, ky, maxIter, bailout2, n);
        ref.minLogD = minDeltaScale(ref.z, ref.mainStart, std::log2(pixelSize * extent));
        const int need = limbsForLog2Size(std::log2(pixelSize) + ref.minLogD);
        if (need <= n || n >= kMaxJuliaLimbs) break;
        n = std::min(need, kMaxJuliaLimbs);
    }
    ref.ms = msSince(t0);
    return ref;
}

static ReferenceOrbit computeJuliaReferenceAt(const BigFixed& zx, const BigFixed& zy, double kx, double ky,
                                              int maxIter, double bailout2, int n) {
    const auto t0 = Clock::now();
    ReferenceOrbit ref;
    ref.cx = zx;
    ref.cy = zy;
    ref.cx.setLimbs(n);
    ref.cy.setLimbs(n);
    ref.julia = true;
    ref.kx = kx;
    ref.ky = ky;
    ref.iterLimit = maxIter;
    ref.bailout2 = bailout2;
    const BigFixed kr(kx, n), ki(ky, n);

    // Base: the critical orbit, which pixels rebase onto when |z| < |delta|.
    const bool baseEscaped = appendOrbit(BigFixed(0.0, n), BigFixed(0.0, n), kr, ki, maxIter, bailout2, ref.z);
    ref.baseEnd = ref.count() - 1;
    // Pad so mainStart - 1 is a power of two: BLA entries at level l start at
    // indices 1 + j*2^l, so the reference point's orbit then gets every level.
    const int pad = static_cast<int>(std::bit_ceil(static_cast<unsigned>(std::max(ref.baseEnd, 1))));
    ref.mainStart = pad + 1;
    ref.z.resize(static_cast<size_t>(ref.mainStart) * 2, 0.0);
    const bool mainEscaped = appendOrbit(ref.cx, ref.cy, kr, ki, maxIter, bailout2, ref.z);
    ref.escaped = baseEscaped && mainEscaped;
    ref.ms = msSince(t0);
    return ref;
}

BlaTable buildBla(const ReferenceOrbit& ref, double maxDc, double epsilon) {
    const auto t0 = Clock::now();
    BlaTable t;
    t.maxDc = maxDc;
    t.epsilon = epsilon;
    // Single steps from m = 1 .. count-2 (each lands on a stored Z).
    const int count0 = ref.count() - 2;
    if (count0 < 1) {
        t.ms = msSince(t0);
        return t;
    }
    t.data.reserve(static_cast<size_t>(count0) * 2 * 5);

    // Level 0: delta' = 2 Z delta + dc (Mandelbrot) or 2 Z delta (Julia), valid
    // while delta^2 is negligible. A step must stay within one orbit segment.
    t.levelOffset.push_back(0);
    t.levelCount.push_back(count0);
    for (int j = 0; j < count0; ++j) {
        const int m = 1 + j;
        const bool valid = m < ref.baseEnd || (ref.julia && m >= ref.mainStart);
        if (!valid) {
            t.data.insert(t.data.end(), {0.0, 0.0, 0.0, 0.0, 0.0});
            continue;
        }
        const double ar = 2.0 * ref.z[2 * m], ai = 2.0 * ref.z[2 * m + 1];
        const double a = std::hypot(ar, ai);
        if (ref.julia) {
            // |delta^2| < epsilon |2 Z delta|  <=>  |delta| < epsilon |A|
            t.data.insert(t.data.end(), {ar, ai, 0.0, 0.0, epsilon * a});
        } else {
            const double r = std::max(0.0, (epsilon * a - maxDc) / (a + 1.0));
            t.data.insert(t.data.end(), {ar, ai, 1.0, 0.0, r});
        }
    }

    // Level k merges pairs from level k-1: first x, then y.
    for (int k = 1;; ++k) {
        const int prevOff = t.levelOffset[k - 1], prevCount = t.levelCount[k - 1];
        const int count = prevCount / 2;
        if (count < 1) break;
        t.levelOffset.push_back(static_cast<int>(t.data.size() / 5));
        t.levelCount.push_back(count);
        for (int j = 0; j < count; ++j) {
            const double* x = &t.data[static_cast<size_t>(prevOff + 2 * j) * 5];
            const double* y = &t.data[static_cast<size_t>(prevOff + 2 * j + 1) * 5];
            const double xar = x[0], xai = x[1], xbr = x[2], xbi = x[3], xr = x[4];
            const double yar = y[0], yai = y[1], ybr = y[2], ybi = y[3], yr = y[4];
            const double ar = yar * xar - yai * xai, ai = yar * xai + yai * xar;
            const double br = yar * xbr - yai * xbi + ybr, bi = yar * xbi + yai * xbr + ybi;
            const double xa = std::hypot(xar, xai), xb = std::hypot(xbr, xbi);
            double r = std::min(xr, yr);
            if (xa > 0.0) r = std::min(xr, (yr - xb * maxDc) / xa);
            r = std::max(0.0, r);
            if (!std::isfinite(ar) || !std::isfinite(ai) || !std::isfinite(br) || !std::isfinite(bi)) r = 0.0;
            t.data.insert(t.data.end(), {ar, ai, br, bi, r});
        }
    }
    t.ms = msSince(t0);
    return t;
}

PerturbationEngine::Frame PerturbationEngine::prepare(PerturbKind kind, const ViewState& view, int width, int height,
                                                      int maxIter, double bailout2, double epsilon, double kx,
                                                      double ky) {
    Frame f;
    const bool julia = kind == PerturbKind::Julia;
    const double ps = view.pixelSize(height);
    const int needLimbs = BigFixed::limbsForPixelSize(ps);
    // Julia references also need to resolve deltas shrunk near the critical point.
    const int needRefLimbs = julia && hasRef_ && ref_.julia
                                 ? limbsForLog2Size(std::log2(ps) + ref_.minLogD)
                                 : needLimbs;
    const double extent = std::max(width, height);

    double ox = 0, oy = 0;
    bool rebuild = !hasRef_ || ref_.cx.limbs() < std::max(needLimbs, needRefLimbs) || ref_.bailout2 != bailout2 ||
                   (maxIter > ref_.iterLimit && !ref_.escaped) || ref_.julia != julia ||
                   (julia && (ref_.kx != kx || ref_.ky != ky));
    if (!rebuild) {
        ox = (view.centerX - ref_.cx).toDouble();
        oy = (view.centerY - ref_.cy).toDouble();
        // Keep pixel offsets well inside fp32 resolution of dc.
        rebuild = std::hypot(ox, oy) / ps > 4.0 * extent;
    }
    if (rebuild) {
        BigFixed cx = view.centerX, cy = view.centerY;
        cx.setLimbs(std::max(needLimbs, cx.limbs()));
        cy.setLimbs(std::max(needLimbs, cy.limbs()));
        ref_ = julia ? computeJuliaReference(cx, cy, kx, ky, maxIter, bailout2, ps, extent)
                     : computeMandelbrotReference(cx, cy, maxIter, bailout2);
        hasRef_ = true;
        ++refVersion_;
        ox = oy = 0;
        f.refRebuilt = true;
    }

    // For Julia sets the radii do not depend on the view size; only rebuild on
    // reference or epsilon changes.
    const double maxDc = julia ? 0.0 : std::hypot(ox, oy) + 0.5 * std::hypot(width, height) * ps;
    if (f.refRebuilt || maxDc > bla_.maxDc || maxDc < bla_.maxDc / 16 || epsilon != bla_.epsilon) {
        bla_ = buildBla(ref_, maxDc * 2.0, epsilon);
        ++blaVersion_;
        f.blaRebuilt = true;
    }

    f.ref = &ref_;
    f.bla = &bla_;
    f.refVersion = refVersion_;
    f.blaVersion = blaVersion_;
    f.offsetX = ox;
    f.offsetY = oy;
    return f;
}

} // namespace fv
