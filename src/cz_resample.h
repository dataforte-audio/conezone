/*
 * Cone Zone - load-time sample-rate conversion for impulse responses.
 *
 * A Blackman-windowed sinc interpolator (48 taps, widened when downsampling
 * so the cutoff always sits at the lower of the two Nyquist frequencies).
 * It only runs when an IR is loaded, never in the audio callback.
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cmath>
#include <cstddef>
#include <vector>

namespace cz {

inline double sinc(const double x) noexcept
{
    if (std::fabs(x) < 1e-9)
        return 1.0;
    return std::sin(M_PI * x) / (M_PI * x);
}

// Blackman window on [-1, 1]
inline double blackman(const double x) noexcept
{
    if (x <= -1.0 || x >= 1.0)
        return 0.0;
    const double t = M_PI * x;
    return 0.42 + 0.5 * std::cos(t) + 0.08 * std::cos(2.0 * t);
}

// Resample `in` from srcRate to dstRate, keeping at most `maxOut` samples.
// Identical rates return the input unchanged (bit for bit).
inline std::vector<float> resample(const std::vector<float>& in, const double srcRate,
                                   const double dstRate, const size_t maxOut)
{
    if (in.empty() || srcRate <= 0.0 || dstRate <= 0.0)
        return std::vector<float>();

    if (std::fabs(srcRate - dstRate) < 1e-9) {
        if (in.size() <= maxOut)
            return in;
        return std::vector<float>(in.begin(), in.begin() + maxOut);
    }

    const double ratio = dstRate / srcRate;
    const double cutoff = ratio < 1.0 ? ratio : 1.0;      // relative to src Nyquist
    // 48 taps at the source rate, widened when the cutoff moves down
    const double halfWidth = 24.0 / cutoff;
    const long outLen = long(std::ceil(double(in.size()) * ratio));
    const long n = outLen < long(maxOut) ? outLen : long(maxOut);

    std::vector<float> out(static_cast<size_t>(n));
    for (long i = 0; i < n; ++i) {
        const double t = double(i) / ratio;
        const long first = long(std::ceil(t - halfWidth));
        const long last = long(std::floor(t + halfWidth));
        double acc = 0.0;
        for (long j = first; j <= last; ++j) {
            if (j < 0 || j >= long(in.size()))
                continue;   // the IR is zero outside its file
            const double d = t - double(j);
            acc += cutoff * sinc(cutoff * d) * blackman(d / halfWidth) *
                   double(in[static_cast<size_t>(j)]);
        }
        out[static_cast<size_t>(i)] = float(acc);
    }
    return out;
}

} // namespace cz
