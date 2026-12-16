/*
 * Cone Zone - the impulse-response cabinet engine.
 *
 * Two IR slots, each convolved with its own partitioned FFT convolution,
 * folded into one kernel per output channel by the BLEND and POSITION
 * controls, then a 12 dB/octave low cut and high cut, a dry/wet MIX and an
 * output LEVEL.
 *
 * The convolution is zero latency: the first partition (128 taps) runs as a
 * time-domain SIMD FIR on the current sample, the remainder as a uniformly
 * partitioned overlap-save FFT convolution whose partitions are available
 * one block ahead (they only need input older than the partition itself).
 *
 *   y[n] = sum_{k<128} h[k] x[n-k]  +  sum_{i>=1} block_i
 *
 * Threading: loadIR()/prepare() run on a non-realtime thread and publish a
 * finished IR set through an atomic pointer; process() (audio thread) never
 * allocates, locks or frees. Retired sets are handed back for the loader
 * thread to delete.
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "cz_fft.h"
#include "cz_resample.h"
#include "cz_simd.h"
#include "cz_wav.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace conezone {

// Partition size in samples (also the zero-latency time-domain head).
constexpr int kPart = 128;
constexpr int kFFT = 2 * kPart;
constexpr int kBins = kPart + 1;          // complex bins of a real 256-point FFT
constexpr int kMaxTaps = 16384;           // 341 ms at 48 kHz
constexpr int kMaxPart = kMaxTaps / kPart;
constexpr int kMaxIRFrames = 1 << 22;     // 4M samples: file size guard

// Parameter list: the order must equal the Parameters enum in
// DistrhoPluginInfo.h and the "parameters" array of presets/conezone.json.
enum Param {
    // One control for the two slots. 0 = the IR 2 end, 10 = the IR 1 end.
    // A mono input is blended and comes out the same on both outputs; a
    // stereo input keeps the pair fully apart in the middle and the far
    // slot is blended onto the near side as the slider leaves the centre.
    kBlend = 0,
    kLowCut,         // 0 = off, else 20..400 Hz high-pass
    kHighCut,        // 10 = off, else 1..20 kHz low-pass
    kMix,            // 0 = dry, 10 = full cab
    kLevel,          // output trim, dB
    kBypass,
    kParamCount
};

// Range of the LEVEL parameter, dB
constexpr float kLevelMin = -24.0f;
constexpr float kLevelMax = 12.0f;

// ---------------------------------------------------------------------------
// A loaded IR file, at its own sample rate (not yet resampled).

struct Source {
    std::vector<float> ch[2];
    long frames = 0;
    int channels = 0;
    int sampleRate = 0;
    std::string path;
    std::string name;

    bool loaded() const noexcept { return frames > 0 && channels > 0; }
};

// ---------------------------------------------------------------------------
// One slot prepared for the engine's sample rate: the head taps (reversed,
// for the dot product) plus the FFT of every tail partition.

struct IRSlot {
    std::vector<float> headRev[2];   // kPart taps per channel, h[P-1-k]
    std::vector<float> spec[2];      // npart * kBins * 2 floats per channel,
                                     // partition 0 unused
    int npart = 0;                   // partitions including the head partition
    int taps = 0;
    bool loaded = false;
};

// A complete, immutable convolution kernel set for both channels.
struct IRSet {
    double sampleRate = 0.0;
    int npart = 1;
    IRSlot slot[2];
    std::vector<float> foldedSpec[2];   // per output channel, npart*kBins*2
    std::vector<float> foldedHeadRev[2];
    IRSet* next = nullptr;              // retired-list link (loader thread)
    float version = 0.0f;
};

// ---------------------------------------------------------------------------
// Real SVF (topology-preserving) biquad, 12 dB/octave.

struct Svf {
    float ic1 = 0.0f, ic2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, k = 1.41421356f;

    void set(const float freq, const float q, const float sampleRate) noexcept
    {
        const float g = std::tan(float(M_PI) * freq / sampleRate);
        k = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    void reset() noexcept { ic1 = ic2 = 0.0f; }

    inline float lowpass(const float x) noexcept
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return v2;
    }
    inline float highpass(const float x) noexcept
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return x - k * v1 - v2;
    }
};

// ---------------------------------------------------------------------------
// One zero-latency partitioned convolver (one output channel).

class Convolver
{
public:
    void prepare();

    // New kernel: head taps (already reversed) and partition spectra.
    void setKernel(const float* headRev, const float* spec, const int npart) noexcept
    {
        fHeadRev = headRev;
        fSpec = spec;
        if (npart != fNpart) {
            fNpart = npart;
            reset();
        }
    }

    void reset() noexcept;

    void process(const float* in, float* out, const uint32_t n) noexcept;

private:
    cz::RealFFT fFft;
    std::vector<float> fHist;          // ring of input spectra, kMaxPart * 2 * kBins
    int fNpart = 1;
    int fHeadIdx = 0;
    const float* fHeadRev = nullptr;
    const float* fSpec = nullptr;
    float fWin[kFFT] = {};
    int fWpos = kPart;
    float fTail[kPart] = {};
    int fTpos = 0;
    float fYacc[2 * kBins] = {};
    float fTmp[kFFT] = {};
    float fXnew[2 * kBins] = {};

    void frameBoundary() noexcept;
};

// ---------------------------------------------------------------------------
// The engine.

class Engine
{
public:
    Engine();
    ~Engine();

    // Non-realtime: allocate for this sample rate and block size, and
    // rebuild the working IR set when the rate changed.
    void prepare(double sampleRate, uint32_t maxBlock);
    void reset();                                  // cleared by activate()
    // Forget the mono/stereo detection (activate() does this; reset() keeps
    // it so a parameter change cannot re-decide the input mode)
    void resetInputDetection() noexcept { fSawRight = false; fRightRun = 0; }

    void setParams(const float* values) noexcept;  // kParamCount values
    void process(const float* inL, const float* inR,
                 float* outL, float* outR, uint32_t frames) noexcept;

    // Non-realtime. Returns false and fills `err` when the file cannot be used.
    bool loadIR(int slot, const char* path, std::string& err);
    void unloadIR(int slot);
    bool irLoaded(int slot) const;
    std::string irName(int slot) const;
    std::string irPath(int slot) const;
    int irTaps(int slot) const;
    bool irTruncated(int slot) const;
    double sampleRate() const noexcept { return fSampleRate; }

private:
    mutable std::mutex fSrcMutex;
    Source fSrc[2];
    bool fSrcTruncated[2] = { false, false };

    std::atomic<IRSet*> fPending { nullptr };
    std::atomic<IRSet*> fRetired { nullptr };
    IRSet* fActive = nullptr;          // audio thread only

    Convolver fConv[2];
    Svf fHp[2], fLp[2];

    double fSampleRate = 0.0;
    uint32_t fMaxBlock = 0;
    std::vector<float> fIn[2], fWet[2];

    float fParam[kParamCount] = {};
    float fSmooth[kParamCount] = {};
    float fSmoothCoef = 0.0f;
    float fBypassCoef = 0.0f;
    bool fHpOn = false, fLpOn = false;

    float fWeight[2][2] = {};          // [slot][channel]
    float fLastWeight[2][2] = {{ -1.0f, -1.0f }, { -1.0f, -1.0f }};
    bool fFoldDirty = true;

    float fBypassAmt = 0.0f;
    float fLevelGain = 1.0f;
    float fMixAmt = 1.0f;

    bool fSawRight = false;            // AUTO input: has the right input ever played?
    int fRightRun = 0;
    bool fPrimed = false;              // smoothing initialised on the first block
    int fSlotTaps[2] = { 0, 0 };

    static void prepareSlot(const Source& src, double sampleRate, IRSlot& out,
                            bool& truncated, int& tapsOut);
    IRSet* build(double sampleRate);
    void publish(IRSet* set);
    void collectRetired();
    void updateWeights(const IRSet& set) noexcept;
    void fold(IRSet& set) noexcept;
    void updateFilters();
    static float lowCutHz(float value) noexcept;
    static float highCutHz(float value) noexcept;
};

} // namespace conezone
