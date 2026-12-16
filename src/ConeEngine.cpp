/*
 * Cone Zone - engine implementation.
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ConeEngine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace conezone {

// ---------------------------------------------------------------------------
// Convolver

void Convolver::prepare()
{
    fFft.init(kFFT);
    fHist.assign(static_cast<size_t>(kMaxPart) * 2 * kBins, 0.0f);
    reset();
}

void Convolver::reset() noexcept
{
    std::fill(fHist.begin(), fHist.end(), 0.0f);
    std::memset(fWin, 0, sizeof(fWin));
    std::memset(fTail, 0, sizeof(fTail));
    std::memset(fYacc, 0, sizeof(fYacc));
    std::memset(fTmp, 0, sizeof(fTmp));
    std::memset(fXnew, 0, sizeof(fXnew));
    fHeadIdx = 0;
    fWpos = kPart;
    fTpos = 0;
}

void Convolver::process(const float* const in, float* const out, const uint32_t n) noexcept
{
    const float* const head = fHeadRev;
    if (head == nullptr || fSpec == nullptr) {
        std::memcpy(out, in, sizeof(float) * n);
        return;
    }

    for (uint32_t i = 0; i < n; ++i) {
        fWin[fWpos++] = in[i];
        const float y = cz::simd::dot(head, fWin + (fWpos - kPart), kPart) + fTail[fTpos++];
        if (fTpos == kPart) {
            fTpos = 0;
            frameBoundary();
        }
        out[i] = y;
    }
}

void Convolver::frameBoundary() noexcept
{
    // X_b for the window that just completed
    fFft.forward(fWin, fXnew);

    // push it; the newest is then (fHeadIdx - 1 + fNpart) % fNpart
    float* const dst = fHist.data() + static_cast<size_t>(fHeadIdx) * 2 * kBins;
    std::memcpy(dst, fXnew, sizeof(float) * 2 * kBins);
    fHeadIdx = (fHeadIdx + 1) % fNpart;

    // Y = sum_{i>=1} X_{b+1-i} * H_i   -- the tail partitions
    std::memset(fYacc, 0, sizeof(fYacc));
    for (int i = 1; i < fNpart; ++i) {
        const int idx = ((fHeadIdx - i) % fNpart + fNpart) % fNpart;
        cz::simd::cmac(fYacc, fHist.data() + static_cast<size_t>(idx) * 2 * kBins,
                       fSpec + static_cast<size_t>(i) * 2 * kBins, kBins);
    }
    fFft.inverse(fYacc, fTmp);

    // the second half of a 2P overlap-save frame is the valid output
    std::memcpy(fTail, fTmp + kPart, sizeof(float) * kPart);

    // slide the window: the last P samples become the first P
    std::memmove(fWin, fWin + kPart, sizeof(float) * kPart);
    fWpos = kPart;
}

// ---------------------------------------------------------------------------
// Engine

Engine::Engine() = default;

Engine::~Engine()
{
    delete fPending.exchange(nullptr);
    delete fActive;
    IRSet* r = fRetired.exchange(nullptr);
    while (r != nullptr) {
        IRSet* const next = r->next;
        delete r;
        r = next;
    }
}

static std::string basenameOf(const char* const path)
{
    const char* slash = std::strrchr(path, '/');
#ifdef _WIN32
    const char* const bslash = std::strrchr(path, '\\');
    if (bslash != nullptr && (slash == nullptr || bslash > slash))
        slash = bslash;
#endif
    return std::string(slash != nullptr ? slash + 1 : path);
}

void Engine::prepare(const double sampleRate, const uint32_t maxBlock)
{
    const bool rateChanged = (sampleRate != fSampleRate);
    fSampleRate = sampleRate;
    if (maxBlock != fMaxBlock) {
        fMaxBlock = maxBlock;
        for (int c = 0; c < 2; ++c) {
            fIn[c].assign(maxBlock, 0.0f);
            fWet[c].assign(maxBlock, 0.0f);
        }
    }
    fSmoothCoef = 1.0f - std::exp(-1.0f / float(0.015 * sampleRate));
    fBypassCoef = 1.0f - std::exp(-1.0f / float(0.010 * sampleRate));

    for (int c = 0; c < 2; ++c)
        fConv[c].prepare();

    if (rateChanged || fActive == nullptr)
        publish(build(sampleRate));
}

void Engine::reset()
{
    for (int c = 0; c < 2; ++c) {
        fConv[c].reset();
        fHp[c].reset();
        fLp[c].reset();
    }
    fPrimed = false;
}

void Engine::setParams(const float* const values) noexcept
{
    for (int p = 0; p < kParamCount; ++p)
        fParam[p] = values[p];
}

// ---------------------------------------------------------------------------

bool Engine::loadIR(const int slot, const char* const path, std::string& err)
{
    if (slot < 0 || slot > 1) {
        err = "bad slot";
        return false;
    }

    cz::AudioFile af;
    if (!cz::wav::load(path, af, err))
        return false;

    Source s;
    s.sampleRate = af.sampleRate;
    s.channels = af.channels;
    s.frames = af.frames;
    s.path = path;
    s.name = basenameOf(path);
    s.ch[0] = std::move(af.data[0]);
    s.ch[1] = std::move(af.data[1]);
    if (s.channels < 2)
        s.ch[1].clear();

    {
        std::lock_guard<std::mutex> lock(fSrcMutex);
        fSrc[slot] = std::move(s);
    }

    if (fSampleRate > 0.0)
        publish(build(fSampleRate));
    return true;
}

void Engine::unloadIR(const int slot)
{
    if (slot < 0 || slot > 1)
        return;
    {
        std::lock_guard<std::mutex> lock(fSrcMutex);
        fSrc[slot] = Source();
        fSrcTruncated[slot] = false;
        fSlotTaps[slot] = 0;
    }
    if (fSampleRate > 0.0)
        publish(build(fSampleRate));
}

bool Engine::irLoaded(const int slot) const
{
    if (slot < 0 || slot > 1)
        return false;
    std::lock_guard<std::mutex> lock(fSrcMutex);
    return fSrc[slot].loaded();
}

std::string Engine::irName(const int slot) const
{
    if (slot < 0 || slot > 1)
        return std::string();
    std::lock_guard<std::mutex> lock(fSrcMutex);
    return fSrc[slot].name;
}

std::string Engine::irPath(const int slot) const
{
    if (slot < 0 || slot > 1)
        return std::string();
    std::lock_guard<std::mutex> lock(fSrcMutex);
    return fSrc[slot].path;
}

int Engine::irTaps(const int slot) const
{
    if (slot < 0 || slot > 1)
        return 0;
    std::lock_guard<std::mutex> lock(fSrcMutex);
    return fSlotTaps[slot];
}

bool Engine::irTruncated(const int slot) const
{
    if (slot < 0 || slot > 1)
        return false;
    std::lock_guard<std::mutex> lock(fSrcMutex);
    return fSrcTruncated[slot];
}

// ---------------------------------------------------------------------------

void Engine::prepareSlot(const Source& src, const double sampleRate, IRSlot& out,
                         bool& truncated, int& tapsOut)
{
    out = IRSlot();
    truncated = false;
    tapsOut = 0;
    if (!src.loaded() || sampleRate <= 0.0)
        return;

    if (double(src.frames) * sampleRate / double(src.sampleRate) > double(kMaxTaps))
        truncated = true;

    std::vector<float> ch[2];
    for (int c = 0; c < 2; ++c) {
        const std::vector<float>& in = (src.channels > 1) ? src.ch[c] : src.ch[0];
        ch[c] = cz::resample(in, double(src.sampleRate), sampleRate, kMaxTaps);
    }

    long taps = long(std::min(ch[0].size(), ch[1].size()));
    if (taps <= 0)
        return;

    const int npart = int((taps + kPart - 1) / kPart);
    out.npart = npart;
    out.taps = int(taps);
    out.loaded = true;
    tapsOut = int(taps);

    cz::RealFFT fft;
    fft.init(kFFT);
    std::vector<float> seg(kFFT, 0.0f);
    std::vector<float> spec(2 * kBins);

    for (int c = 0; c < 2; ++c) {
        out.headRev[c].assign(kPart, 0.0f);
        const long count = std::min<long>(kPart, taps);
        for (long k = 0; k < count; ++k)
            out.headRev[c][static_cast<size_t>(kPart - 1 - k)] = ch[c][static_cast<size_t>(k)];

        out.spec[c].assign(static_cast<size_t>(npart) * 2 * kBins, 0.0f);
        for (int i = 1; i < npart; ++i) {
            std::fill(seg.begin(), seg.end(), 0.0f);
            const long start = long(i) * kPart;
            const long n = std::min<long>(kPart, taps - start);
            std::memcpy(seg.data(), ch[c].data() + start, sizeof(float) * size_t(n));
            fft.forward(seg.data(), spec.data());
            std::memcpy(out.spec[c].data() + static_cast<size_t>(i) * 2 * kBins,
                        spec.data(), sizeof(float) * 2 * kBins);
        }
    }
}

IRSet* Engine::build(const double sampleRate)
{
    IRSet* const set = new IRSet();
    set->sampleRate = sampleRate;

    Source src[2];
    {
        std::lock_guard<std::mutex> lock(fSrcMutex);
        for (int s = 0; s < 2; ++s)
            src[s] = fSrc[s];
    }

    bool truncated[2] = { false, false };
    int taps[2] = { 0, 0 };
    for (int s = 0; s < 2; ++s)
        prepareSlot(src[s], sampleRate, set->slot[s], truncated[s], taps[s]);

    int npart = 1;
    for (int s = 0; s < 2; ++s)
        npart = std::max(npart, set->slot[s].npart);
    set->npart = npart;

    for (int s = 0; s < 2; ++s) {
        set->slot[s].npart = npart;
        for (int c = 0; c < 2; ++c) {
            set->slot[s].spec[c].resize(static_cast<size_t>(npart) * 2 * kBins, 0.0f);
            if (set->slot[s].headRev[c].size() != size_t(kPart))
                set->slot[s].headRev[c].assign(kPart, 0.0f);
        }
    }
    for (int c = 0; c < 2; ++c) {
        set->foldedSpec[c].assign(static_cast<size_t>(npart) * 2 * kBins, 0.0f);
        set->foldedHeadRev[c].assign(kPart, 0.0f);
    }

    {
        std::lock_guard<std::mutex> lock(fSrcMutex);
        for (int s = 0; s < 2; ++s) {
            fSrcTruncated[s] = truncated[s];
            fSlotTaps[s] = taps[s];
        }
    }
    return set;
}

void Engine::publish(IRSet* const set)
{
    IRSet* const dropped = fPending.exchange(set, std::memory_order_acq_rel);
    delete dropped;
    collectRetired();
}

void Engine::collectRetired()
{
    IRSet* r = fRetired.exchange(nullptr, std::memory_order_acq_rel);
    while (r != nullptr) {
        IRSet* const next = r->next;
        delete r;
        r = next;
    }
}

// ---------------------------------------------------------------------------

float Engine::lowCutHz(const float value) noexcept
{
    if (value < 0.05f)
        return 0.0f;
    const float x = value > 10.0f ? 10.0f : value;
    return 20.0f * std::pow(20.0f, x * 0.1f);      // 20 Hz .. 400 Hz
}

float Engine::highCutHz(const float value) noexcept
{
    if (value > 9.85f)
        return 0.0f;                               // off
    const float x = value < 0.0f ? 0.0f : value;
    return 1000.0f * std::pow(20.0f, x * 0.1f);    // 1 kHz .. 20 kHz
}

void Engine::updateWeights(const IRSet& set) noexcept
{
    const bool hasA = set.slot[0].loaded;      // IR 1
    const bool hasB = set.slot[1].loaded;      // IR 2

    float s = fSmooth[kBlend] * 0.1f;          // 0 = IR 2 end, 1 = IR 1 end
    s = s < 0.0f ? 0.0f : (s > 1.0f ? 1.0f : s);

    if (!hasA && !hasB) {
        fWeight[0][0] = fWeight[0][1] = 0.0f;
        fWeight[1][0] = fWeight[1][1] = 0.0f;
    } else if (!fSawRight) {
        // mono out: the slider is a blend and both outputs carry it
        float gA, gB;
        if (hasA && hasB) {
            gA = s;
            gB = 1.0f - s;
        } else {
            gA = hasA ? 1.0f : 0.0f;
            gB = hasB ? 1.0f : 0.0f;
        }
        fWeight[0][0] = fWeight[0][1] = gA;
        fWeight[1][0] = fWeight[1][1] = gB;
    } else if (hasA && hasB) {
        // stereo: the pair is fully apart in the middle; leaving the centre
        // blends the far slot onto the near side (IR 2 into the left as the
        // slider goes left, IR 1 into the right as it goes right)
        const float kL = 2.0f * std::max(0.0f, 0.5f - s);
        const float kR = 2.0f * std::max(0.0f, s - 0.5f);
        fWeight[0][0] = 1.0f;   // IR 1 in the left
        fWeight[0][1] = kR;     // IR 1 into the right
        fWeight[1][0] = kL;     // IR 2 into the left
        fWeight[1][1] = 1.0f;   // IR 2 in the right
    } else {
        // a single IR in stereo: the slider pans it (constant power)
        const float p = 2.0f * s - 1.0f;
        const float k = float(M_PI) * 0.25f;
        const float gL = std::cos((p + 1.0f) * k), gR = std::sin((p + 1.0f) * k);
        const int slot = hasA ? 0 : 1;
        for (int sl = 0; sl < 2; ++sl) {
            fWeight[sl][0] = (sl == slot) ? gL : 0.0f;
            fWeight[sl][1] = (sl == slot) ? gR : 0.0f;
        }
    }

    bool changed = false;
    for (int s = 0; s < 2 && !changed; ++s)
        for (int c = 0; c < 2; ++c)
            if (std::fabs(fWeight[s][c] - fLastWeight[s][c]) > 1.0e-4f) {
                changed = true;
                break;
            }
    if (changed) {
        for (int s = 0; s < 2; ++s)
            for (int c = 0; c < 2; ++c)
                fLastWeight[s][c] = fWeight[s][c];
        fFoldDirty = true;
    }
}

void Engine::fold(IRSet& set) noexcept
{
    const int n = set.npart * 2 * kBins;
    for (int c = 0; c < 2; ++c) {
        const float wa = fWeight[0][c], wb = fWeight[1][c];
        cz::simd::combine2(set.foldedSpec[c].data(), set.slot[0].spec[c].data(), wa,
                           set.slot[1].spec[c].data(), wb, n);
        float* const dst = set.foldedHeadRev[c].data();
        const float* const ha = set.slot[0].headRev[c].data();
        const float* const hb = set.slot[1].headRev[c].data();
        for (int k = 0; k < kPart; ++k)
            dst[k] = wa * ha[k] + wb * hb[k];
        fConv[c].setKernel(dst, set.foldedSpec[c].data(), set.npart);
    }
    fFoldDirty = false;
}

void Engine::updateFilters()
{
    const float sr = float(fSampleRate);
    const float hp = lowCutHz(fSmooth[kLowCut]);
    const float lp = highCutHz(fSmooth[kHighCut]);
    fHpOn = hp > 0.0f;
    fLpOn = lp > 0.0f;
    for (int c = 0; c < 2; ++c) {
        if (fHpOn)
            fHp[c].set(hp, 0.70710678f, sr);
        if (fLpOn)
            fLp[c].set(lp, 0.70710678f, sr);
    }
}

// ---------------------------------------------------------------------------

void Engine::process(const float* const inL, const float* const inR,
                     float* const outL, float* const outR, const uint32_t frames) noexcept
{
    if (frames == 0 || outL == nullptr || outR == nullptr)
        return;
    const uint32_t nframes = frames > fMaxBlock ? fMaxBlock : frames;

    // adopt a freshly built IR set (loader thread -> audio thread)
    if (IRSet* const pending = fPending.exchange(nullptr, std::memory_order_acq_rel)) {
        IRSet* const old = fActive;
        fActive = pending;
        if (old != nullptr) {
            old->next = fRetired.load(std::memory_order_relaxed);
            while (!fRetired.compare_exchange_weak(old->next, old, std::memory_order_acq_rel,
                                                   std::memory_order_relaxed)) {
            }
        }
        fFoldDirty = true;
    }

    IRSet* const set = fActive;
    if (set == nullptr) {
        for (uint32_t i = 0; i < nframes; ++i) {
            const float l = inL != nullptr ? inL[i] : 0.0f;
            const float r = inR != nullptr ? inR[i] : l;
            outL[i] = l;
            outR[i] = r;
        }
        return;
    }

    // ---- input stage: always auto, a mono source feeds both outputs ------
    if (!fSawRight) {
        bool seen = false;
        if (inR != nullptr) {
            for (uint32_t i = 0; i < nframes; ++i) {
                if (std::fabs(inR[i]) > 1.0e-4f) {
                    seen = true;
                    break;
                }
            }
        }
        // one block of right-channel signal is enough: a mono source leaves
        // the right input silent, a stereo one does not
        if (seen)
            fSawRight = true;
    }
    const bool stereoIn = fSawRight;

    for (uint32_t i = 0; i < nframes; ++i) {
        const float l = inL != nullptr ? inL[i] : 0.0f;
        const float r = inR != nullptr ? inR[i] : l;
        fIn[0][i] = l;
        fIn[1][i] = stereoIn ? r : l;
    }

    if (!fPrimed) {
        for (int p = 0; p < kParamCount; ++p)
            fSmooth[p] = fParam[p];
        fMixAmt = fParam[kMix] * 0.1f;
        fLevelGain = std::pow(10.0f, fParam[kLevel] * 0.05f);
        fBypassAmt = fParam[kBypass] > 0.5f ? 1.0f : 0.0f;
        fPrimed = true;
        fFoldDirty = true;
    }

    const bool passThrough = !set->slot[0].loaded && !set->slot[1].loaded;
    const float levelTarget = std::pow(10.0f, fParam[kLevel] * 0.05f);
    const float bypassTarget = fParam[kBypass] > 0.5f ? 1.0f : 0.0f;
    const float mixTarget = fParam[kMix] * 0.1f;

    uint32_t pos = 0;
    while (pos < nframes) {
        const uint32_t n = std::min<uint32_t>(32, nframes - pos);

        for (uint32_t k = 0; k < n; ++k) {
            for (int p = kBlend; p <= kHighCut; ++p)
                fSmooth[p] += (fParam[p] - fSmooth[p]) * fSmoothCoef;
        }
        updateWeights(*set);
        if (fFoldDirty || passThrough)
            fold(*set);
        updateFilters();

        if (passThrough) {
            std::memcpy(fWet[0].data() + pos, fIn[0].data() + pos, sizeof(float) * n);
            std::memcpy(fWet[1].data() + pos, fIn[1].data() + pos, sizeof(float) * n);
        } else {
            fConv[0].process(fIn[0].data() + pos, fWet[0].data() + pos, n);
            fConv[1].process(fIn[1].data() + pos, fWet[1].data() + pos, n);
        }

        for (uint32_t k = 0; k < n; ++k) {
            const uint32_t i = pos + k;
            float wl = fWet[0][i], wr = fWet[1][i];
            if (fHpOn) {
                wl = fHp[0].highpass(wl);
                wr = fHp[1].highpass(wr);
            }
            if (fLpOn) {
                wl = fLp[0].lowpass(wl);
                wr = fLp[1].lowpass(wr);
            }
            const float dryL = fIn[0][i], dryR = fIn[1][i];

            fMixAmt += (mixTarget - fMixAmt) * fSmoothCoef;
            fLevelGain += (levelTarget - fLevelGain) * fSmoothCoef;
            fBypassAmt += (bypassTarget - fBypassAmt) * fBypassCoef;

            float ol = dryL + (wl - dryL) * fMixAmt;
            float orr = dryR + (wr - dryR) * fMixAmt;
            ol *= fLevelGain;
            orr *= fLevelGain;
            ol += (dryL - ol) * fBypassAmt;
            orr += (dryR - orr) * fBypassAmt;
            outL[i] = ol;
            outR[i] = orr;
        }
        pos += n;
    }
}

} // namespace conezone
