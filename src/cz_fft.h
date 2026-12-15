/*
 * Cone Zone - real-input FFT for the partitioned convolution.
 *
 * A power-of-two real transform of size N built on a complex FFT of size
 * N/2 (the even samples are the real part, the odd samples the imaginary
 * part, then one post-twiddle pass), so half the spectrum is produced with
 * half the work and only N/2+1 complex bins have to be carried through the
 * convolution.
 *
 *   forward():  in[N] real            -> spec[2*(N/2+1)] (bins 0..N/2,
 *                                        interleaved re,im; Nyquist imag = 0)
 *   inverse():  spec[...]             -> out[N] real
 *
 * Both are exactly inverse to each other (no external scaling needed).
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cmath>
#include <cstddef>
#include <vector>

namespace cz {

class RealFFT
{
public:
    // n must be a power of two, >= 8
    void init(const int n)
    {
        fN = n;
        fM = n / 2;
        fBins = fM + 1;

        int bits = 0;
        while ((1 << bits) < fM)
            ++bits;
        fRev.resize(static_cast<size_t>(fM));
        for (int i = 0; i < fM; ++i) {
            int r = 0;
            for (int b = 0; b < bits; ++b)
                if (i & (1 << b))
                    r |= 1 << (bits - 1 - b);
            fRev[static_cast<size_t>(i)] = r;
        }

        // e^{-2*pi*i*k/M}, k < M/2 (the FFT butterfly table)
        fTw.resize(static_cast<size_t>(fM));
        for (int k = 0; k < fM / 2; ++k) {
            const double a = -2.0 * M_PI * k / double(fM);
            fTw[static_cast<size_t>(2 * k)]     = float(std::cos(a));
            fTw[static_cast<size_t>(2 * k + 1)] = float(std::sin(a));
        }

        // e^{-2*pi*i*k/N}, k = 0..M (the real-packing twiddles)
        fWN.resize(static_cast<size_t>(2 * (fM + 1)));
        for (int k = 0; k <= fM; ++k) {
            const double a = -2.0 * M_PI * k / double(fN);
            fWN[static_cast<size_t>(2 * k)]     = float(std::cos(a));
            fWN[static_cast<size_t>(2 * k + 1)] = float(std::sin(a));
        }

        fZ.resize(static_cast<size_t>(2 * fM));
    }

    int size() const noexcept { return fN; }
    int bins() const noexcept { return fBins; }

    void forward(const float* in, float* spec) noexcept
    {
        float* const z = fZ.data();
        for (int m = 0; m < fM; ++m) {
            z[2 * m]     = in[2 * m];
            z[2 * m + 1] = in[2 * m + 1];
        }
        complexFFT(false);

        for (int k = 0; k <= fM; ++k) {
            // a = Z[k], b = conj(Z[(M-k) % M])
            const int ak = (k == fM) ? 0 : k;
            const int bk = (fM - k) % fM;
            const float ar = z[2 * ak], ai = z[2 * ak + 1];
            const float br = z[2 * bk], bi = -z[2 * bk + 1];

            const float zer = 0.5f * (ar + br), zei = 0.5f * (ai + bi);
            const float dr = ar - br, di = ai - bi;
            const float zor = 0.5f * di, zoi = -0.5f * dr;   // (a-b)/(2i)

            const float c = fWN[2 * k], s = fWN[2 * k + 1];
            spec[2 * k]     = zer + (c * zor - s * zoi);
            spec[2 * k + 1] = zei + (c * zoi + s * zor);
        }
        // Nyquist: X[M] = Re(Z[0]) - Im(Z[0])
        spec[2 * fM]     = z[0] - z[1];
        spec[2 * fM + 1] = 0.0f;
    }

    void inverse(const float* spec, float* out) noexcept
    {
        float* const z = fZ.data();
        for (int k = 0; k < fM; ++k) {
            const float ar = spec[2 * k], ai = spec[2 * k + 1];
            const int bk = fM - k;                       // 1..M
            const float br = spec[2 * bk], bi = -spec[2 * bk + 1];

            const float zer = 0.5f * (ar + br), zei = 0.5f * (ai + bi);
            const float dr = ar - br, di = ai - bi;
            // Zo = (a-b)/2 * conj(W^k), W^k = (c, s)
            const float c = fWN[2 * k], s = fWN[2 * k + 1];
            const float zor = 0.5f * (dr * c + di * s);
            const float zoi = 0.5f * (di * c - dr * s);

            z[2 * k]     = zer - zoi;                    // Ze + i*Zo
            z[2 * k + 1] = zei + zor;
        }
        complexFFT(true);
        for (int m = 0; m < fM; ++m) {
            out[2 * m]     = z[2 * m];
            out[2 * m + 1] = z[2 * m + 1];
        }
    }

private:
    int fN = 0, fM = 0, fBins = 0;
    std::vector<float> fTw, fWN, fZ;
    std::vector<int> fRev;

    // In-place radix-2 complex FFT of fM points on fZ; the inverse conjugates
    // in and out and scales by 1/M.
    void complexFFT(const bool inverse) noexcept
    {
        float* const z = fZ.data();
        const int M = fM;
        for (int m = 0; m < M; ++m) {
            const int r = fRev[static_cast<size_t>(m)];
            if (r > m) {
                const float tr = z[2 * m], ti = z[2 * m + 1];
                z[2 * m]     = z[2 * r];
                z[2 * m + 1] = z[2 * r + 1];
                z[2 * r]     = tr;
                z[2 * r + 1] = ti;
            }
        }
        if (inverse) {
            for (int m = 0; m < M; ++m)
                z[2 * m + 1] = -z[2 * m + 1];
        }
        for (int len = 2; len <= M; len <<= 1) {
            const int half = len >> 1;
            const int step = M / len;
            for (int i = 0; i < M; i += len) {
                for (int j = 0; j < half; ++j) {
                    const float wr = fTw[static_cast<size_t>(2 * (j * step))];
                    const float wi = fTw[static_cast<size_t>(2 * (j * step) + 1)];
                    float* const a = z + 2 * (i + j);
                    float* const b = z + 2 * (i + j + half);
                    const float br = b[0], bi = b[1];
                    const float tr = wr * br - wi * bi;
                    const float ti = wr * bi + wi * br;
                    b[0] = a[0] - tr;
                    b[1] = a[1] - ti;
                    a[0] += tr;
                    a[1] += ti;
                }
            }
        }
        if (inverse) {
            const float s = 1.0f / float(M);
            for (int m = 0; m < 2 * M; ++m)
                z[m] = (m & 1) ? -z[m] * s : z[m] * s;
        }
    }
};

} // namespace cz
