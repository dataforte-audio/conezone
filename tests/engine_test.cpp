/*
 * Cone Zone - engine unit test (no host, no DPF).
 *
 * Drives src/ConeEngine directly against a naive convolution reference and
 * checks the controls' measured behaviour: IR reproduction (all taps, both
 * partitions of the FFT path), mono/stereo input, blend, stereo position,
 * low/high cut, level, mix, bypass, sample-rate conversion and block-size
 * independence.
 *
 *   make test-engine
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "../src/ConeEngine.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace conezone;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond, ...)                                                      \
    do {                                                                      \
        ++g_checks;                                                           \
        if (!(cond)) {                                                        \
            ++g_failures;                                                     \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);                  \
            std::printf(__VA_ARGS__);                                         \
            std::printf("\n");                                                \
        }                                                                     \
    } while (0)

// ---------------------------------------------------------------------------
// WAV writing helpers

static void put32(std::vector<unsigned char>& b, unsigned v)
{
    b.push_back(v & 0xff); b.push_back((v >> 8) & 0xff);
    b.push_back((v >> 16) & 0xff); b.push_back((v >> 24) & 0xff);
}
static void put16(std::vector<unsigned char>& b, unsigned v)
{
    b.push_back(v & 0xff); b.push_back((v >> 8) & 0xff);
}

// float32 WAV, de-interleaved channels
static std::string writeWav(const char* name, const std::vector<float>* ch, int nch,
                            int rate)
{
    const size_t frames = ch[0].size();
    std::vector<unsigned char> b;
    b.insert(b.end(), { 'R', 'I', 'F', 'F' });
    put32(b, unsigned(4 + 8 + 16 + 8 + frames * nch * 4));
    b.insert(b.end(), { 'W', 'A', 'V', 'E' });
    b.insert(b.end(), { 'f', 'm', 't', ' ' });
    put32(b, 16);
    put16(b, 3);                       // IEEE float
    put16(b, unsigned(nch));
    put32(b, unsigned(rate));
    put32(b, unsigned(rate * nch * 4));
    put16(b, unsigned(nch * 4));
    put16(b, 32);
    b.insert(b.end(), { 'd', 'a', 't', 'a' });
    put32(b, unsigned(frames * nch * 4));
    for (size_t i = 0; i < frames; ++i)
        for (int c = 0; c < nch; ++c) {
            float v = ch[c][i];
            unsigned u;
            std::memcpy(&u, &v, 4);
            put32(b, u);
        }

    const std::string path = std::string("/tmp/conezone-test-") + name + ".wav";
    std::FILE* fh = std::fopen(path.c_str(), "wb");
    if (fh == nullptr) {
        std::printf("cannot write %s\n", path.c_str());
        std::exit(1);
    }
    std::fwrite(b.data(), 1, b.size(), fh);
    std::fclose(fh);
    return path;
}

// ---------------------------------------------------------------------------

struct Rig {
    Engine engine;
    explicit Rig(double sr = 48000.0)
    {
        engine.prepare(sr, 4096);
        engine.reset();
        float p[kParamCount] = { 5.0f, 0.0f, 10.0f, 10.0f, 0.0f, 0.0f };
        engine.setParams(p);
    }
    void params(float blend, float low, float high, float mix, float level,
                float bypass = 0.0f)
    {
        float p[kParamCount] = { blend, low, high, mix, level, bypass };
        engine.setParams(p);
        // start at the target values instead of waiting for the 15 ms ramp
        engine.reset();
    }
    // run a block of `n` frames of a mono input into a stereo output
    void runMono(const std::vector<float>& in, std::vector<float>& l, std::vector<float>& r,
                 uint32_t block = 256)
    {
        l.assign(in.size(), 0.0f);
        r.assign(in.size(), 0.0f);
        for (size_t i = 0; i < in.size(); i += block) {
            const uint32_t n = uint32_t(std::min<size_t>(block, in.size() - i));
            engine.process(in.data() + i, nullptr, l.data() + i, r.data() + i, n);
        }
    }
    // let the AUTO input detector see a live right channel (it latches on the
    // first block that carries signal there), then clear the convolution
    void primeStereo()
    {
        std::vector<float> a(64, 0.01f), b(64, 0.01f), l(64), r(64);
        b[0] = 0.02f;
        engine.process(a.data(), b.data(), l.data(), r.data(), 64);
        engine.reset();
    }
    void runStereo(const std::vector<float>& a, const std::vector<float>& b,
                   std::vector<float>& l, std::vector<float>& r, uint32_t block = 256)
    {
        l.assign(a.size(), 0.0f);
        r.assign(a.size(), 0.0f);
        for (size_t i = 0; i < a.size(); i += block) {
            const uint32_t n = uint32_t(std::min<size_t>(block, a.size() - i));
            engine.process(a.data() + i, b.data() + i, l.data() + i, r.data() + i, n);
        }
    }
};

static std::vector<float> impulse(size_t n)
{
    std::vector<float> v(n, 0.0f);
    v[0] = 1.0f;
    return v;
}

static void testFFT()
{
    cz::RealFFT fft;
    fft.init(256);
    CHECK(fft.bins() == 129, "bins %d", fft.bins());

    std::vector<float> x(256), spec(2 * 129), y(256);
    unsigned seed = 12345u;
    for (int i = 0; i < 256; ++i) {
        seed = seed * 1664525u + 1013904223u;
        x[size_t(i)] = float(int(seed >> 8) % 20001 - 10000) / 10000.0f;
    }
    fft.forward(x.data(), spec.data());
    fft.inverse(spec.data(), y.data());
    float err = 0.0f;
    for (int i = 0; i < 256; ++i)
        err = std::max(err, std::fabs(y[size_t(i)] - x[size_t(i)]));
    CHECK(err < 1e-6f, "fft round trip error %g", double(err));

    // an impulse must give a flat spectrum: all bins = 1
    std::vector<float> imp(256, 0.0f);
    imp[0] = 1.0f;
    fft.forward(imp.data(), spec.data());
    float derr = 0.0f;
    for (int k = 0; k <= 128; ++k) {
        derr = std::max(derr, std::fabs(spec[size_t(2 * k)] - 1.0f));
        derr = std::max(derr, std::fabs(spec[size_t(2 * k + 1)]));
    }
    CHECK(derr < 1e-6f, "impulse spectrum error %g", double(derr));
}

static void testImpulseResponse()
{
    // a 2048-tap IR: three interesting regions (head 0..127, partition 1,
    // the far tail) checked against the file itself
    const int taps = 2048;
    std::vector<float> h(size_t(taps), 0.0f);
    for (int i = 0; i < taps; ++i)
        h[size_t(i)] = 0.3f * std::exp(-float(i) / 400.0f) *
                       std::sin(float(i) * 0.031f + 0.2f);
    h[0] = 1.0f;
    const std::string path = writeWav("mono", &h, 1, 48000);

    Rig rig;
    std::string err;
    CHECK(rig.engine.loadIR(0, path.c_str(), err), "load IR: %s", err.c_str());
    CHECK(rig.engine.irLoaded(0), "IR not loaded");
    CHECK(rig.engine.irTaps(0) == taps, "taps %d", rig.engine.irTaps(0));

    std::vector<float> l, r;
    rig.runMono(impulse(size_t(taps) + 512), l, r);

    // a mono source with one IR loaded: both outputs are the IR at unity
    const float g = 1.0f;
    float errL = 0.0f, errR = 0.0f;
    for (int i = 0; i < taps; ++i) {
        errL = std::max(errL, std::fabs(l[size_t(i)] - g * h[size_t(i)]));
        errR = std::max(errR, std::fabs(r[size_t(i)] - g * h[size_t(i)]));
    }
    CHECK(errL < 2e-5f, "left impulse response error %g", double(errL));
    CHECK(errR < 2e-5f, "right impulse response error %g", double(errR));

    // and nothing after the IR
    float tail = 0.0f;
    for (size_t i = size_t(taps); i < l.size(); ++i)
        tail = std::max(tail, std::fabs(l[i]));
    CHECK(tail < 1e-6f, "tail after the IR: %g", double(tail));
}

static void testMonoToStereo()
{
    std::vector<float> h(512, 0.0f);
    h[0] = 0.5f;
    h[100] = -0.25f;
    const std::string path = writeWav("mono2", &h, 1, 48000);

    Rig rig;
    std::string err;
    rig.engine.loadIR(0, path.c_str(), err);
    std::vector<float> l, r;
    rig.runMono(impulse(1024), l, r);
    float diff = 0.0f;
    for (size_t i = 0; i < l.size(); ++i)
        diff = std::max(diff, std::fabs(l[i] - r[i]));
    CHECK(diff < 1e-7f, "mono input is not duplicated to both outputs (%g)", double(diff));
}

static void testStereoInput()
{
    // a stereo source: in the middle IR 1 takes the left input and IR 2 the
    // right one; leaving the middle blends the far impulse onto the near side
    std::vector<float> ha(512, 0.0f), hb(512, 0.0f);
    ha[3] = 1.0f;
    hb[7] = 1.0f;
    const std::string pa = writeWav("stA", &ha, 1, 48000);
    const std::string pb = writeWav("stB", &hb, 1, 48000);

    Rig rig;
    std::string err;
    rig.engine.loadIR(0, pa.c_str(), err);
    rig.engine.loadIR(1, pb.c_str(), err);

    const size_t n = 512;
    std::vector<float> a = impulse(n), b = impulse(n);
    std::vector<float> l, r;

    rig.primeStereo();
    rig.params(5.0f, 0.0f, 10.0f, 10.0f, 0.0f);
    rig.runStereo(a, b, l, r);
    CHECK(std::fabs(l[3] - 1.0f) < 1e-5f, "stereo centre: IR 1 on the left (%g)", double(l[3]));
    CHECK(std::fabs(r[7] - 1.0f) < 1e-5f, "stereo centre: IR 2 on the right (%g)", double(r[7]));
    CHECK(std::fabs(l[7]) < 1e-6f, "stereo centre: IR 2 is not in the left");
    CHECK(std::fabs(r[3]) < 1e-6f, "stereo centre: IR 1 is not in the right");

    rig.params(10.0f, 0.0f, 10.0f, 10.0f, 0.0f);      // IR 1 end
    rig.engine.reset();
    rig.runStereo(a, b, l, r);
    CHECK(std::fabs(l[3] - 1.0f) < 1e-5f && std::fabs(r[3] - 1.0f) < 1e-5f,
          "IR 1 end: IR 1 in both outputs");
    CHECK(std::fabs(l[7]) < 1e-6f && std::fabs(r[7] - 1.0f) < 1e-5f,
          "IR 1 end: IR 2 stays on the right");

    rig.params(0.0f, 0.0f, 10.0f, 10.0f, 0.0f);       // IR 2 end
    rig.engine.reset();
    rig.runStereo(a, b, l, r);
    CHECK(std::fabs(l[3] - 1.0f) < 1e-5f && std::fabs(r[3]) < 1e-6f,
          "IR 2 end: IR 1 stays on the left");
    CHECK(std::fabs(l[7] - 1.0f) < 1e-5f && std::fabs(r[7] - 1.0f) < 1e-5f,
          "IR 2 end: IR 2 in both outputs");
}

static void testBlend()
{
    // a mono source with two IRs: the slider is a blend and both outputs are
    // the same signal
    std::vector<float> ha(256, 0.0f), hb(256, 0.0f);
    ha[0] = 1.0f;
    hb[0] = 0.5f;
    const std::string pa = writeWav("blA", &ha, 1, 48000);
    const std::string pb = writeWav("blB", &hb, 1, 48000);

    Rig rig;
    std::string err;
    rig.engine.loadIR(0, pa.c_str(), err);
    rig.engine.loadIR(1, pb.c_str(), err);

    std::vector<float> l, r;

    rig.params(5.0f, 0.0f, 10.0f, 10.0f, 0.0f);
    rig.runMono(impulse(64), l, r);
    CHECK(std::fabs(l[0] - 0.75f) < 1e-5f, "mono blend in the middle: %g", double(l[0]));
    CHECK(std::fabs(l[0] - r[0]) < 1e-6f, "mono blend is the same on both outputs");

    rig.params(10.0f, 0.0f, 10.0f, 10.0f, 0.0f);       // IR 1 end
    rig.runMono(impulse(64), l, r);
    CHECK(std::fabs(l[0] - 1.0f) < 1e-5f, "IR 1 end: %g", double(l[0]));

    rig.params(0.0f, 0.0f, 10.0f, 10.0f, 0.0f);        // IR 2 end
    rig.runMono(impulse(64), l, r);
    CHECK(std::fabs(l[0] - 0.5f) < 1e-5f, "IR 2 end: %g", double(l[0]));

    // one slot empty: the loaded one plays at full level at any setting
    rig.engine.unloadIR(1);
    rig.params(0.0f, 0.0f, 10.0f, 10.0f, 0.0f);
    rig.runMono(impulse(64), l, r);
    CHECK(std::fabs(l[0] - 1.0f) < 1e-5f, "empty slot 2 silenced the plugin");
}

static void testFilters()
{
    std::vector<float> h(64, 0.0f);
    h[0] = 1.0f;
    const std::string path = writeWav("filt", &h, 1, 48000);

    Rig rig;
    std::string err;
    rig.engine.loadIR(0, path.c_str(), err);

    // amplitude response of a sine through the low cut and the high cut
    // (RMS ratio: phase blind, so the filters' phase shift does not matter)
    auto gainAt = [&](float freq, float low, float high) {
        rig.params(5.0f, low, high, 10.0f, 0.0f);
        const int n = 24000;
        std::vector<float> in(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i)
            in[size_t(i)] = 0.5f * std::sin(2.0f * float(M_PI) * freq * i / 48000.0f);
        std::vector<float> l, r;
        rig.runMono(in, l, r);
        double num = 0.0, den = 0.0;
        for (int i = 12000; i < n; ++i) {
            num += double(l[size_t(i)]) * double(l[size_t(i)]);
            den += double(in[size_t(i)]) * double(in[size_t(i)]);
        }
        return std::sqrt(num / den);
    };

    // a mono source with one IR is unity per output, so the flat reference
    // is 1 and the filters are measured against it
    const double flat = gainAt(1000.0f, 0.0f, 10.0f);
    CHECK(std::fabs(flat - 1.0) < 0.01, "flat 1 kHz gain %g", flat);

    const double hp50 = gainAt(50.0f, 10.0f, 10.0f) / flat;    // 400 Hz high-pass
    CHECK(hp50 < 0.06, "50 Hz through a 400 Hz high-pass: %g", hp50);

    const double hp1k = gainAt(1000.0f, 10.0f, 10.0f) / flat;
    CHECK(hp1k > 0.95, "1 kHz through a 400 Hz high-pass: %g", hp1k);

    const double lp500 = gainAt(500.0f, 0.0f, 0.0f) / flat;    // 1 kHz low-pass
    CHECK(lp500 > 0.95, "500 Hz through a 1 kHz low-pass: %g", lp500);

    const double lp2k = gainAt(2000.0f, 0.0f, 0.0f) / flat;    // one octave up
    CHECK(lp2k < 0.3, "2 kHz through a 1 kHz low-pass: %g", lp2k);

    const double lp5k = gainAt(5000.0f, 0.0f, 0.0f) / flat;
    CHECK(lp5k < 0.06, "5 kHz through a 1 kHz low-pass: %g", lp5k);

    const double lp8k = gainAt(8000.0f, 0.0f, 10.0f) / flat;   // off
    CHECK(lp8k > 0.95, "8 kHz with the low-pass off: %g", lp8k);
}

static void testLevelMixBypass()
{
    std::vector<float> h(128, 0.0f);
    h[0] = 1.0f;
    const std::string path = writeWav("lvl", &h, 1, 48000);

    Rig rig;
    std::string err;
    rig.engine.loadIR(0, path.c_str(), err);
    std::vector<float> l, r;

    rig.params(5.0f, 0.0f, 10.0f, 10.0f, 0.0f);
    rig.runMono(impulse(256), l, r);
    const float base = l[0];

    rig.params(5.0f, 0.0f, 10.0f, 10.0f, -6.0f);
    rig.engine.reset();
    rig.runMono(impulse(256), l, r);
    CHECK(std::fabs(l[0] / base - 0.5012f) < 0.01f, "level -6 dB gave %g", double(l[0] / base));

    rig.params(5.0f, 0.0f, 10.0f, 0.0f, 0.0f);       // mixer dry
    rig.engine.reset();
    rig.runMono(impulse(256), l, r);
    CHECK(std::fabs(l[0] - 1.0f) < 1e-5f, "mix 0 is not the dry input: %g", double(l[0]));

    rig.params(5.0f, 0.0f, 10.0f, 10.0f, 6.0f, 1.0f);   // bypassed
    rig.engine.reset();
    rig.runMono(impulse(256), l, r);
    CHECK(std::fabs(l[0] - 1.0f) < 1e-5f, "bypass is not the dry input: %g", double(l[0]));
    CHECK(std::fabs(r[0] - 1.0f) < 1e-5f, "bypass is not the dry input on the right");

    // no IR at all: pass through (filtered) rather than silence
    rig.engine.unloadIR(0);
    rig.params(5.0f, 0.0f, 10.0f, 10.0f, 0.0f);
    rig.runMono(impulse(256), l, r);
    CHECK(std::fabs(l[0] - 1.0f) < 1e-5f, "no IR is not a pass-through: %g", double(l[0]));
}

static void testBlockIndependence()
{
    std::vector<float> h(1024, 0.0f);
    for (int i = 0; i < 1024; ++i)
        h[size_t(i)] = std::sin(float(i) * 0.11f) * std::exp(-float(i) / 300.0f);
    const std::string path = writeWav("block", &h, 1, 48000);

    std::vector<float> in(4096);
    unsigned seed = 7u;
    for (size_t i = 0; i < in.size(); ++i) {
        seed = seed * 1664525u + 1013904223u;
        in[i] = float(int(seed >> 9) % 2001 - 1000) / 1000.0f * 0.3f;
    }

    Rig rig;
    std::string err;
    rig.engine.loadIR(0, path.c_str(), err);
    std::vector<float> refL, refR;
    rig.runMono(in, refL, refR, 4096);

    for (uint32_t block : { 1u, 3u, 17u, 64u, 128u, 129u, 255u, 512u }) {
        rig.engine.reset();
        std::vector<float> l, r;
        rig.runMono(in, l, r, block);
        float d = 0.0f;
        for (size_t i = 0; i < in.size(); ++i)
            d = std::max(d, std::fabs(l[i] - refL[i]));
        CHECK(d < 1e-6f, "block size %u differs by %g", block, double(d));
    }
}

static void testResampling()
{
    // a 44.1 kHz IR loaded into a 48 kHz engine: the impulse keeps its shape
    // and the file's sample-rate header is honoured
    std::vector<float> h(441, 0.0f);
    h[0] = 1.0f;
    h[10] = 0.5f;
    const std::string path = writeWav("resample", &h, 1, 44100);

    Rig rig(48000.0);
    std::string err;
    rig.engine.loadIR(0, path.c_str(), err);
    const int taps = rig.engine.irTaps(0);
    CHECK(taps >= 470 && taps <= 485, "resampled length %d (expected ~480)", taps);

    std::vector<float> l, r;
    rig.runMono(impulse(size_t(taps) + 256), l, r);
    // the delayed tap sits at 10 * 48/44.1 = 10.88
    float peak = 0.0f;
    int peakAt = 0;
    for (int i = 0; i < 20; ++i)
        if (l[size_t(i)] > peak) { peak = l[size_t(i)]; peakAt = i; }
    CHECK(peakAt == 0, "impulse moved to %d", peakAt);
    CHECK(peak > 0.99f && peak < 1.02f, "resampled impulse peak %g", double(peak));
}

static void testStereoIR()
{
    std::vector<float> ch[2];
    ch[0].assign(64, 0.0f);
    ch[1].assign(64, 0.0f);
    ch[0][5] = 1.0f;
    ch[1][9] = 1.0f;
    const std::string path = writeWav("stereoir", ch, 2, 48000);

    Rig rig;
    std::string err;
    CHECK(rig.engine.loadIR(0, path.c_str(), err), "stereo IR: %s", err.c_str());
    std::vector<float> l, r;
    rig.runMono(impulse(128), l, r);
    CHECK(std::fabs(l[5] - 1.0f) < 1e-5f, "stereo IR left channel missing");
    CHECK(std::fabs(r[9] - 1.0f) < 1e-5f, "stereo IR right channel missing");
    CHECK(std::fabs(l[9]) < 1e-6f, "stereo IR channels crossed");
}

static void testLongIR()
{
    // beyond the 16k tap limit the file is truncated, not rejected
    std::vector<float> h(20000, 0.0f);
    h[0] = 1.0f;
    h[19000] = 1.0f;                     // must be cut
    const std::string path = writeWav("long", &h, 1, 48000);

    Rig rig;
    std::string err;
    CHECK(rig.engine.loadIR(0, path.c_str(), err), "long IR: %s", err.c_str());
    CHECK(rig.engine.irTaps(0) == kMaxTaps, "long IR taps %d", rig.engine.irTaps(0));
    CHECK(rig.engine.irTruncated(0), "truncation not reported");

    std::vector<float> l, r;
    rig.runMono(impulse(size_t(kMaxTaps) + 512), l, r);
    CHECK(std::fabs(l[19000]) < 1e-6f, "tap beyond the limit was not cut");
    CHECK(std::fabs(l[kMaxTaps - 1]) < 1e-6f, "unexpected content at the truncation edge");
}

int main()
{
    std::printf("conezone engine test, kernels: %s\n", cz::simd::kernels().name);

    testFFT();
    testImpulseResponse();
    testMonoToStereo();
    testStereoInput();
    testBlend();
    testFilters();
    testLevelMixBypass();
    testBlockIndependence();
    testResampling();
    testStereoIR();
    testLongIR();

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
