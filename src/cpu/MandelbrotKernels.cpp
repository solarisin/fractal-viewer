// SIMD Mandelbrot row kernels in fp64. Each kernel processes K independent
// vectors per loop iteration so the FMA pipelines stay full despite the serial
// dependency inside one z-orbit. Escaped lanes are frozen with masks; the loop
// ends when every lane has escaped or hit maxIter.
#include "cpu/CpuRenderer.h"

#include <immintrin.h>

#include <cmath>

namespace fv::cpu {

namespace {

inline float smoothIter(double iter, double r2) {
    if (iter < 0.0) return -1.0f;
    double mu = iter + 1.0 - std::log2(0.5 * std::log(r2));
    return static_cast<float>(mu < 0.0 ? 0.0 : mu);
}

inline bool inMainCardioidOrBulb(double x, double y) {
    double xq = x - 0.25, y2 = y * y, q = xq * xq + y2;
    if (q * (q + xq) <= 0.25 * y2) return true;
    double xb = x + 1.0;
    return xb * xb + y2 <= 0.0625;
}

void rowScalar(double x0, double dx, double y, int width, int maxIter, double bailout2,
               const float*, float* out) {
    for (int px = 0; px < width; ++px) {
        const double cr = x0 + px * dx;
        if (inMainCardioidOrBulb(cr, y)) { out[px] = -1.0f; continue; }
        double zr = 0, zi = 0, r2 = 0;
        int i = 0;
        for (; i < maxIter; ++i) {
            const double nzr = zr * zr - zi * zi + cr;
            zi = 2.0 * zr * zi + y;
            zr = nzr;
            r2 = zr * zr + zi * zi;
            if (r2 > bailout2) break;
        }
        out[px] = i < maxIter ? smoothIter(i, r2) : -1.0f;
    }
}

// ---- AVX2 + FMA: 4 doubles per vector -----------------------------------------
__attribute__((target("avx2,fma")))
void rowAvx2(double x0, double dx, double y, int width, int maxIter, double bailout2,
             const float*, float* out) {
    constexpr int L = 4, K = 2;
    const __m256d vy = _mm256_set1_pd(y), vy2 = _mm256_set1_pd(y * y);
    const __m256d vb = _mm256_set1_pd(bailout2), vdx = _mm256_set1_pd(dx), vx0 = _mm256_set1_pd(x0);
    const __m256d lane = _mm256_set_pd(3, 2, 1, 0);
    const __m256d quarter = _mm256_set1_pd(0.25), one = _mm256_set1_pd(1.0), sixteenth = _mm256_set1_pd(0.0625);

    for (int base = 0; base < width; base += L * K) {
        __m256d cr[K], zr[K], zi[K], escIt[K], escR2[K], active[K];
        for (int k = 0; k < K; ++k) {
            const int b = base + k * L;
            cr[k] = _mm256_fmadd_pd(_mm256_add_pd(_mm256_set1_pd(b), lane), vdx, vx0);
            const __m256d valid = _mm256_cmp_pd(_mm256_add_pd(_mm256_set1_pd(b), lane),
                                                _mm256_set1_pd(width), _CMP_LT_OQ);
            const __m256d xq = _mm256_sub_pd(cr[k], quarter);
            const __m256d q = _mm256_fmadd_pd(xq, xq, vy2);
            const __m256d card = _mm256_cmp_pd(_mm256_mul_pd(q, _mm256_add_pd(q, xq)),
                                               _mm256_mul_pd(quarter, vy2), _CMP_LE_OQ);
            const __m256d xb = _mm256_add_pd(cr[k], one);
            const __m256d bulb = _mm256_cmp_pd(_mm256_fmadd_pd(xb, xb, vy2), sixteenth, _CMP_LE_OQ);
            active[k] = _mm256_andnot_pd(_mm256_or_pd(card, bulb), valid);
            zr[k] = zi[k] = _mm256_setzero_pd();
            escIt[k] = _mm256_set1_pd(-1.0);
            escR2[k] = _mm256_setzero_pd();
        }
        for (int i = 0; i < maxIter; ++i) {
            int any = 0;
            const __m256d vi = _mm256_set1_pd(i);
            for (int k = 0; k < K; ++k) {
                const __m256d zr2 = _mm256_mul_pd(zr[k], zr[k]);
                const __m256d nzr = _mm256_add_pd(_mm256_fnmadd_pd(zi[k], zi[k], zr2), cr[k]);
                const __m256d nzi = _mm256_fmadd_pd(_mm256_add_pd(zr[k], zr[k]), zi[k], vy);
                zr[k] = _mm256_blendv_pd(zr[k], nzr, active[k]);
                zi[k] = _mm256_blendv_pd(zi[k], nzi, active[k]);
                const __m256d r2 = _mm256_fmadd_pd(zr[k], zr[k], _mm256_mul_pd(zi[k], zi[k]));
                const __m256d esc = _mm256_and_pd(_mm256_cmp_pd(r2, vb, _CMP_GT_OQ), active[k]);
                escIt[k] = _mm256_blendv_pd(escIt[k], vi, esc);
                escR2[k] = _mm256_blendv_pd(escR2[k], r2, esc);
                active[k] = _mm256_andnot_pd(esc, active[k]);
                any |= _mm256_movemask_pd(active[k]);
            }
            if (!any) break;
        }
        alignas(32) double it[L], r2[L];
        for (int k = 0; k < K; ++k) {
            _mm256_store_pd(it, escIt[k]);
            _mm256_store_pd(r2, escR2[k]);
            for (int j = 0; j < L; ++j) {
                const int px = base + k * L + j;
                if (px < width) out[px] = smoothIter(it[j], r2[j]);
            }
        }
    }
}

// ---- AVX-512F: 8 doubles per vector, native mask registers --------------------
__attribute__((target("avx512f,fma")))
void rowAvx512(double x0, double dx, double y, int width, int maxIter, double bailout2,
               const float*, float* out) {
    constexpr int L = 8, K = 2;
    const __m512d vy = _mm512_set1_pd(y), vy2 = _mm512_set1_pd(y * y);
    const __m512d vb = _mm512_set1_pd(bailout2), vdx = _mm512_set1_pd(dx), vx0 = _mm512_set1_pd(x0);
    const __m512d lane = _mm512_set_pd(7, 6, 5, 4, 3, 2, 1, 0);
    const __m512d quarter = _mm512_set1_pd(0.25), one = _mm512_set1_pd(1.0), sixteenth = _mm512_set1_pd(0.0625);

    for (int base = 0; base < width; base += L * K) {
        __m512d cr[K], zr[K], zi[K], escIt[K], escR2[K];
        __mmask8 active[K];
        for (int k = 0; k < K; ++k) {
            const int b = base + k * L;
            const int n = width - b;
            const __mmask8 valid = n >= L ? __mmask8(0xFF) : n > 0 ? __mmask8((1u << n) - 1) : __mmask8(0);
            cr[k] = _mm512_fmadd_pd(_mm512_add_pd(_mm512_set1_pd(b), lane), vdx, vx0);
            const __m512d xq = _mm512_sub_pd(cr[k], quarter);
            const __m512d q = _mm512_fmadd_pd(xq, xq, vy2);
            const __mmask8 card = _mm512_cmp_pd_mask(_mm512_mul_pd(q, _mm512_add_pd(q, xq)),
                                                     _mm512_mul_pd(quarter, vy2), _CMP_LE_OQ);
            const __m512d xb = _mm512_add_pd(cr[k], one);
            const __mmask8 bulb = _mm512_cmp_pd_mask(_mm512_fmadd_pd(xb, xb, vy2), sixteenth, _CMP_LE_OQ);
            active[k] = valid & __mmask8(~(card | bulb));
            zr[k] = zi[k] = _mm512_setzero_pd();
            escIt[k] = _mm512_set1_pd(-1.0);
            escR2[k] = _mm512_setzero_pd();
        }
        for (int i = 0; i < maxIter; ++i) {
            unsigned any = 0;
            const __m512d vi = _mm512_set1_pd(i);
            for (int k = 0; k < K; ++k) {
                const __m512d zr2 = _mm512_mul_pd(zr[k], zr[k]);
                const __m512d nzr = _mm512_add_pd(_mm512_fnmadd_pd(zi[k], zi[k], zr2), cr[k]);
                const __m512d nzi = _mm512_fmadd_pd(_mm512_add_pd(zr[k], zr[k]), zi[k], vy);
                zr[k] = _mm512_mask_mov_pd(zr[k], active[k], nzr);
                zi[k] = _mm512_mask_mov_pd(zi[k], active[k], nzi);
                const __m512d r2 = _mm512_fmadd_pd(zr[k], zr[k], _mm512_mul_pd(zi[k], zi[k]));
                const __mmask8 esc = _mm512_mask_cmp_pd_mask(active[k], r2, vb, _CMP_GT_OQ);
                escIt[k] = _mm512_mask_mov_pd(escIt[k], esc, vi);
                escR2[k] = _mm512_mask_mov_pd(escR2[k], esc, r2);
                active[k] = active[k] & __mmask8(~esc);
                any |= active[k];
            }
            if (!any) break;
        }
        alignas(64) double it[L], r2[L];
        for (int k = 0; k < K; ++k) {
            _mm512_store_pd(it, escIt[k]);
            _mm512_store_pd(r2, escR2[k]);
            for (int j = 0; j < L; ++j) {
                const int px = base + k * L + j;
                if (px < width) out[px] = smoothIter(it[j], r2[j]);
            }
        }
    }
}

enum class Isa { Scalar, Avx2, Avx512 };

Isa detectIsa() {
    __builtin_cpu_init();
    if (__builtin_cpu_supports("avx512f")) return Isa::Avx512;
    if (__builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma")) return Isa::Avx2;
    return Isa::Scalar;
}

Isa isa() {
    static const Isa value = detectIsa();
    return value;
}

} // namespace

CpuRowFn mandelbrotRow() {
    switch (isa()) {
    case Isa::Avx512: return rowAvx512;
    case Isa::Avx2: return rowAvx2;
    case Isa::Scalar: break;
    }
    return rowScalar;
}

const char* isaName() {
    switch (isa()) {
    case Isa::Avx512: return "AVX-512";
    case Isa::Avx2: return "AVX2";
    case Isa::Scalar: break;
    }
    return "scalar";
}

} // namespace fv::cpu
