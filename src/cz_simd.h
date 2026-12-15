/*
 * Cone Zone - SIMD kernels for the convolution engine.
 *
 * The engine's inner loops are three primitives:
 *
 *   dot()           a float dot product           (the zero-latency head FIR)
 *   cmac()          acc += x * h on interleaved complex bins (the partitioned
 *                   convolution's frequency-domain multiply-accumulate)
 *   combine2()      dst = wa*a + wb*b            (folding the two IR slots into
 *                   one kernel for each output channel)
 *
 * Each has a portable scalar implementation and an x86 (SSE2, plus AVX/FMA
 * when the compiler supports function target attributes and the CPU has it)
 * and an ARM NEON version, selected once at run time. No global -mavx/-mfma,
 * so the same binary runs on an old Atom and on a modern core.
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cmath>
#include <cstdlib>
#include <cstring>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
# include <emmintrin.h>
# define CZ_HAVE_SSE2 1
#endif
#if defined(CZ_HAVE_SSE2) && (defined(__GNUC__) || defined(__clang__))
# include <immintrin.h>
# define CZ_HAVE_X86_TARGET 1
#endif
#if defined(__ARM_NEON) || defined(__aarch64__)
# include <arm_neon.h>
# define CZ_HAVE_NEON 1
#endif

namespace cz {
namespace simd {

// ---------------------------------------------------------------------------
// scalar reference

inline float dot_scalar(const float* a, const float* b, int n) noexcept
{
    float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        s0 += a[i]     * b[i];
        s1 += a[i + 1] * b[i + 1];
        s2 += a[i + 2] * b[i + 2];
        s3 += a[i + 3] * b[i + 3];
    }
    for (; i < n; ++i)
        s0 += a[i] * b[i];
    return (s0 + s1) + (s2 + s3);
}

// acc[k] += x[k] * h[k], with k over interleaved (re, im) pairs.
inline void cmac_scalar(float* acc, const float* x, const float* h, int nbins) noexcept
{
    for (int k = 0; k < nbins; ++k) {
        const float xr = x[2 * k], xi = x[2 * k + 1];
        const float hr = h[2 * k], hi = h[2 * k + 1];
        acc[2 * k]     += xr * hr - xi * hi;
        acc[2 * k + 1] += xr * hi + xi * hr;
    }
}

inline void combine2_scalar(float* dst, const float* a, float wa,
                            const float* b, float wb, int n) noexcept
{
    for (int i = 0; i < n; ++i)
        dst[i] = wa * a[i] + wb * b[i];
}

// ---------------------------------------------------------------------------
// x86

#if defined(CZ_HAVE_SSE2)
inline float dot_sse2(const float* a, const float* b, int n) noexcept
{
    __m128 s0 = _mm_setzero_ps(), s1 = _mm_setzero_ps();
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        s0 = _mm_add_ps(s0, _mm_mul_ps(_mm_loadu_ps(a + i), _mm_loadu_ps(b + i)));
        s1 = _mm_add_ps(s1, _mm_mul_ps(_mm_loadu_ps(a + i + 4), _mm_loadu_ps(b + i + 4)));
    }
    for (; i + 4 <= n; i += 4)
        s0 = _mm_add_ps(s0, _mm_mul_ps(_mm_loadu_ps(a + i), _mm_loadu_ps(b + i)));
    __m128 s = _mm_add_ps(s0, s1);
    s = _mm_add_ps(s, _mm_shuffle_ps(s, s, _MM_SHUFFLE(1, 0, 3, 2)));
    s = _mm_add_ps(s, _mm_shuffle_ps(s, s, _MM_SHUFFLE(2, 3, 0, 1)));
    float r = _mm_cvtss_f32(s);
    for (; i < n; ++i)
        r += a[i] * b[i];
    return r;
}

inline void cmac_sse2(float* acc, const float* x, const float* h, int nbins) noexcept
{
    // (xr + i xi)(hr + i hi) = (xr hr - xi hi) + i (xr hi + xi hr)
    const __m128 sign = _mm_castsi128_ps(_mm_set_epi32(0, (int)0x80000000u, 0, (int)0x80000000u));
    int k = 0;
    for (; k + 2 <= nbins; k += 2) {
        const __m128 xv = _mm_loadu_ps(x + 2 * k);
        const __m128 hv = _mm_loadu_ps(h + 2 * k);
        const __m128 av = _mm_loadu_ps(acc + 2 * k);
        const __m128 xr = _mm_shuffle_ps(xv, xv, _MM_SHUFFLE(2, 2, 0, 0));
        const __m128 xi = _mm_shuffle_ps(xv, xv, _MM_SHUFFLE(3, 3, 1, 1));
        const __m128 hs = _mm_shuffle_ps(hv, hv, _MM_SHUFFLE(2, 3, 0, 1));
        const __m128 p1 = _mm_mul_ps(xr, hv);
        const __m128 p2 = _mm_xor_ps(_mm_mul_ps(xi, hs), sign);
        _mm_storeu_ps(acc + 2 * k, _mm_add_ps(av, _mm_add_ps(p1, p2)));
    }
    for (; k < nbins; ++k) {
        const float xr = x[2 * k], xi = x[2 * k + 1];
        const float hr = h[2 * k], hi = h[2 * k + 1];
        acc[2 * k]     += xr * hr - xi * hi;
        acc[2 * k + 1] += xr * hi + xi * hr;
    }
}

inline void combine2_sse2(float* dst, const float* a, float wa,
                          const float* b, float wb, int n) noexcept
{
    const __m128 va = _mm_set1_ps(wa), vb = _mm_set1_ps(wb);
    int i = 0;
    for (; i + 4 <= n; i += 4)
        _mm_storeu_ps(dst + i, _mm_add_ps(_mm_mul_ps(va, _mm_loadu_ps(a + i)),
                                          _mm_mul_ps(vb, _mm_loadu_ps(b + i))));
    for (; i < n; ++i)
        dst[i] = wa * a[i] + wb * b[i];
}

# if defined(CZ_HAVE_X86_TARGET)
__attribute__((target("avx,fma")))
inline float dot_avx(const float* a, const float* b, int n) noexcept
{
    __m256 s0 = _mm256_setzero_ps(), s1 = _mm256_setzero_ps();
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s0);
        s1 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8), s1);
    }
    for (; i + 8 <= n; i += 8)
        s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s0);
    __m256 s = _mm256_add_ps(s0, s1);
    __m128 r = _mm_add_ps(_mm256_castps256_ps128(s), _mm256_extractf128_ps(s, 1));
    r = _mm_add_ps(r, _mm_shuffle_ps(r, r, _MM_SHUFFLE(1, 0, 3, 2)));
    r = _mm_add_ps(r, _mm_shuffle_ps(r, r, _MM_SHUFFLE(2, 3, 0, 1)));
    float out = _mm_cvtss_f32(r);
    for (; i < n; ++i)
        out += a[i] * b[i];
    return out;
}

__attribute__((target("avx,fma")))
inline void cmac_avx(float* acc, const float* x, const float* h, int nbins) noexcept
{
    // Same algebra as cmac_sse2, 8 floats (four complex bins) at a time.
    const __m256 sign = _mm256_castsi256_ps(_mm256_set_epi32(
        0, (int)0x80000000u, 0, (int)0x80000000u, 0, (int)0x80000000u, 0, (int)0x80000000u));
    int k = 0;
    for (; k + 4 <= nbins; k += 4) {
        const __m256 xv = _mm256_loadu_ps(x + 2 * k);
        const __m256 hv = _mm256_loadu_ps(h + 2 * k);
        const __m256 av = _mm256_loadu_ps(acc + 2 * k);
        const __m256 xr = _mm256_shuffle_ps(xv, xv, _MM_SHUFFLE(2, 2, 0, 0));
        const __m256 xi = _mm256_shuffle_ps(xv, xv, _MM_SHUFFLE(3, 3, 1, 1));
        const __m256 hs = _mm256_shuffle_ps(hv, hv, _MM_SHUFFLE(2, 3, 0, 1));
        const __m256 p1 = _mm256_mul_ps(xr, hv);
        const __m256 p2 = _mm256_xor_ps(_mm256_mul_ps(xi, hs), sign);
        _mm256_storeu_ps(acc + 2 * k, _mm256_add_ps(av, _mm256_add_ps(p1, p2)));
    }
    for (; k < nbins; ++k) {
        const float xr = x[2 * k], xi = x[2 * k + 1];
        const float hr = h[2 * k], hi = h[2 * k + 1];
        acc[2 * k]     += xr * hr - xi * hi;
        acc[2 * k + 1] += xr * hi + xi * hr;
    }
}

__attribute__((target("avx,fma")))
inline void combine2_avx(float* dst, const float* a, float wa,
                         const float* b, float wb, int n) noexcept
{
    const __m256 va = _mm256_set1_ps(wa), vb = _mm256_set1_ps(wb);
    int i = 0;
    for (; i + 8 <= n; i += 8)
        _mm256_storeu_ps(dst + i, _mm256_fmadd_ps(vb, _mm256_loadu_ps(b + i),
                                                  _mm256_mul_ps(va, _mm256_loadu_ps(a + i))));
    for (; i < n; ++i)
        dst[i] = wa * a[i] + wb * b[i];
}
# endif // CZ_HAVE_X86_TARGET
#endif // CZ_HAVE_SSE2

// ---------------------------------------------------------------------------
// ARM NEON

#if defined(CZ_HAVE_NEON)
inline float dot_neon(const float* a, const float* b, int n) noexcept
{
    float32x4_t s0 = vdupq_n_f32(0.0f), s1 = vdupq_n_f32(0.0f);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
# if defined(__aarch64__)
        s0 = vfmaq_f32(s0, vld1q_f32(a + i), vld1q_f32(b + i));
        s1 = vfmaq_f32(s1, vld1q_f32(a + i + 4), vld1q_f32(b + i + 4));
# else
        s0 = vmlaq_f32(s0, vld1q_f32(a + i), vld1q_f32(b + i));
        s1 = vmlaq_f32(s1, vld1q_f32(a + i + 4), vld1q_f32(b + i + 4));
# endif
    }
    for (; i + 4 <= n; i += 4)
        s0 = vmlaq_f32(s0, vld1q_f32(a + i), vld1q_f32(b + i));
    const float32x4_t s = vaddq_f32(s0, s1);
# if defined(__aarch64__)
    float out = vaddvq_f32(s);
# else
    const float32x2_t r = vadd_f32(vget_low_f32(s), vget_high_f32(s));
    float out = vget_lane_f32(vpadd_f32(r, r), 0);
# endif
    for (; i < n; ++i)
        out += a[i] * b[i];
    return out;
}

inline void cmac_neon(float* acc, const float* x, const float* h, int nbins) noexcept
{
    // negate the imaginary products: multiply p2 by {-1, +1, -1, +1}
    const float signbuf[4] = { -1.0f, 1.0f, -1.0f, 1.0f };
    const float32x4_t sign = vld1q_f32(signbuf);
    int k = 0;
    for (; k + 2 <= nbins; k += 2) {
        const float32x4_t xv = vld1q_f32(x + 2 * k);
        const float32x4_t hv = vld1q_f32(h + 2 * k);
        const float32x4_t av = vld1q_f32(acc + 2 * k);
        // xr xr xr2 xr2 and xi xi xi2 xi2 without aarch64-only vtrn1q
        const float32x4_t xr = vcombine_f32(vdup_lane_f32(vget_low_f32(xv), 0),
                                            vdup_lane_f32(vget_high_f32(xv), 0));
        const float32x4_t xi = vcombine_f32(vdup_lane_f32(vget_low_f32(xv), 1),
                                            vdup_lane_f32(vget_high_f32(xv), 1));
        const float32x4_t hs = vrev64q_f32(hv);      // hi hr hi2 hr2
        const float32x4_t p1 = vmulq_f32(xr, hv);
        const float32x4_t p2 = vmulq_f32(vmulq_f32(xi, hs), sign);
        vst1q_f32(acc + 2 * k, vaddq_f32(av, vaddq_f32(p1, p2)));
    }
    for (; k < nbins; ++k) {
        const float xr = x[2 * k], xi = x[2 * k + 1];
        const float hr = h[2 * k], hi = h[2 * k + 1];
        acc[2 * k]     += xr * hr - xi * hi;
        acc[2 * k + 1] += xr * hi + xi * hr;
    }
}

inline void combine2_neon(float* dst, const float* a, float wa,
                          const float* b, float wb, int n) noexcept
{
    const float32x4_t va = vdupq_n_f32(wa), vb = vdupq_n_f32(wb);
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        const float32x4_t r = vaddq_f32(vmulq_f32(va, vld1q_f32(a + i)),
                                        vmulq_f32(vb, vld1q_f32(b + i)));
        vst1q_f32(dst + i, r);
    }
    for (; i < n; ++i)
        dst[i] = wa * a[i] + wb * b[i];
}
#endif // CZ_HAVE_NEON

// ---------------------------------------------------------------------------
// dispatch (one-time initialisation, thread-safe in C++11)

typedef float (*DotFn)(const float*, const float*, int);
typedef void (*CmacFn)(float*, const float*, const float*, int);
typedef void (*CombineFn)(float*, const float*, float, const float*, float, int);

struct Kernels {
    DotFn dot;
    CmacFn cmac;
    CombineFn combine2;
    const char* name;
};

inline bool haveAvxFma() noexcept
{
#if defined(CZ_HAVE_X86_TARGET)
# if defined(__x86_64__) || defined(__i386__)
    return __builtin_cpu_supports("avx") && __builtin_cpu_supports("fma");
# else
    return false;
# endif
#else
    return false;
#endif
}

inline const Kernels& kernels() noexcept
{
    static const Kernels k = [] {
        Kernels r { dot_scalar, cmac_scalar, combine2_scalar, "scalar" };
        // CZ_SIMD=scalar forces the portable path (used to measure the SIMD
        // gain; hosts never set it)
        const char* const forced = std::getenv("CZ_SIMD");
        if (forced != nullptr && std::strcmp(forced, "scalar") == 0)
            return r;
#if defined(CZ_HAVE_SSE2)
        r.dot = dot_sse2;
        r.cmac = cmac_sse2;
        r.combine2 = combine2_sse2;
        r.name = "sse2";
# if defined(CZ_HAVE_X86_TARGET)
        if (haveAvxFma()) {
            r.dot = dot_avx;
            r.cmac = cmac_avx;
            r.combine2 = combine2_avx;
            r.name = "avx+fma";
        }
# endif
#elif defined(CZ_HAVE_NEON)
        r.dot = dot_neon;
        r.cmac = cmac_neon;
        r.combine2 = combine2_neon;
        r.name = "neon";
#endif
        return r;
    }();
    return k;
}

inline float dot(const float* a, const float* b, int n) noexcept
{
    return kernels().dot(a, b, n);
}
inline void cmac(float* acc, const float* x, const float* h, int nbins) noexcept
{
    kernels().cmac(acc, x, h, nbins);
}
inline void combine2(float* dst, const float* a, float wa,
                     const float* b, float wb, int n) noexcept
{
    kernels().combine2(dst, a, wa, b, wb, n);
}

} // namespace simd
} // namespace cz
