#include "perturb/Perturbation.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace fv {

namespace {
using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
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
    ref.z.push_back(0.0);
    ref.z.push_back(0.0);

    BigFixed zr(0.0, n), zi(0.0, n), zr2(0.0, n), zi2(0.0, n), t(0.0, n);
    std::vector<uint64_t> scratch;
    for (int i = 0; i < maxIter; ++i) {
        BigFixed::mul(zr, zr, zr2, scratch);
        BigFixed::mul(zi, zi, zi2, scratch);
        BigFixed::mul(zr, zi, t, scratch);
        t.mul2();
        BigFixed::sub(zr2, zi2, zr);
        BigFixed::add(zr, ref.cx, zr);
        BigFixed::add(t, ref.cy, zi);
        const double dr = zr.toDouble(), di = zi.toDouble();
        ref.z.push_back(dr);
        ref.z.push_back(di);
        if (dr * dr + di * di > bailout2) {
            ref.escaped = true;
            break;
        }
    }
    ref.ms = msSince(t0);
    return ref;
}

BlaTable buildMandelbrotBla(const ReferenceOrbit& ref, double maxDc, double epsilon) {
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

    // Level 0: delta' = 2 Z delta + dc, valid while delta^2 is negligible.
    t.levelOffset.push_back(0);
    t.levelCount.push_back(count0);
    for (int j = 0; j < count0; ++j) {
        const int m = 1 + j;
        const double ar = 2.0 * ref.z[2 * m], ai = 2.0 * ref.z[2 * m + 1];
        const double a = std::hypot(ar, ai);
        const double r = std::max(0.0, (epsilon * a - maxDc) / (a + 1.0));
        t.data.insert(t.data.end(), {ar, ai, 1.0, 0.0, r});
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
            double r = xr;
            if (xa > 0.0) r = std::min(xr, (yr - xb * maxDc) / xa);
            r = std::max(0.0, r);
            if (!std::isfinite(ar) || !std::isfinite(ai) || !std::isfinite(br) || !std::isfinite(bi)) r = 0.0;
            t.data.insert(t.data.end(), {ar, ai, br, bi, r});
        }
    }
    t.ms = msSince(t0);
    return t;
}

PerturbationEngine::Frame PerturbationEngine::prepare(const ViewState& view, int width, int height, int maxIter,
                                                      double bailout2, double epsilon) {
    Frame f;
    const double ps = view.pixelSize(height);
    const int needLimbs = BigFixed::limbsForPixelSize(ps);
    const double extent = std::max(width, height);

    double ox = 0, oy = 0;
    bool rebuild = !hasRef_ || ref_.cx.limbs() < needLimbs || ref_.bailout2 != bailout2 ||
                   (maxIter > ref_.iterLimit && !ref_.escaped);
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
        ref_ = computeMandelbrotReference(cx, cy, maxIter, bailout2);
        hasRef_ = true;
        ++refVersion_;
        ox = oy = 0;
        f.refRebuilt = true;
    }

    const double maxDc = std::hypot(ox, oy) + 0.5 * std::hypot(width, height) * ps;
    if (f.refRebuilt || maxDc > bla_.maxDc || maxDc < bla_.maxDc / 16 || epsilon != bla_.epsilon) {
        bla_ = buildMandelbrotBla(ref_, maxDc * 2.0, epsilon);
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
