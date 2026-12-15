/*
 * Cone Zone - CPU measurement.
 *
 * Runs the engine for 60 s of audio at 48 kHz in 256-sample blocks with a
 * 2048-tap IR in both slots, the filters engaged and the pair spread across
 * the stereo field (the worst typical setting), and reports the fraction of
 * one CPU core it takes. Also reports the SIMD kernel selected.
 *
 *   make test-cpu
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "../src/ConeEngine.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace conezone;

static std::string writeWav(const char* const name, const std::vector<float>& h, const int rate)
{
    std::vector<unsigned char> b;
    auto put32 = [&](unsigned v) {
        b.push_back(v & 0xff); b.push_back((v >> 8) & 0xff);
        b.push_back((v >> 16) & 0xff); b.push_back((v >> 24) & 0xff);
    };
    auto put16 = [&](unsigned v) { b.push_back(v & 0xff); b.push_back((v >> 8) & 0xff); };
    b.insert(b.end(), { 'R', 'I', 'F', 'F' });
    put32(unsigned(4 + 8 + 16 + 8 + h.size() * 4));
    b.insert(b.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    put32(16); put16(3); put16(1);
    put32(unsigned(rate)); put32(unsigned(rate * 4)); put16(4); put16(32);
    b.insert(b.end(), { 'd', 'a', 't', 'a' });
    put32(unsigned(h.size() * 4));
    for (float v : h) {
        unsigned u;
        std::memcpy(&u, &v, 4);
        put32(u);
    }
    const std::string path = std::string("/tmp/conezone-cpu-") + name + ".wav";
    FILE* fh = std::fopen(path.c_str(), "wb");
    if (fh == nullptr) {
        std::printf("cannot write %s\n", path.c_str());
        std::exit(1);
    }
    std::fwrite(b.data(), 1, b.size(), fh);
    std::fclose(fh);
    return path;
}

int main()
{
    const double sr = 48000.0;
    const uint32_t block = 256;
    const int seconds = 60;
    const int taps = 2048;

    std::vector<float> ir(static_cast<size_t>(taps));
    for (int i = 0; i < taps; ++i)
        ir[static_cast<size_t>(i)] = 0.4f * std::exp(-float(i) / 500.0f) *
                                     std::sin(float(i) * 0.021f);
    ir[0] = 0.9f;
    const std::string pathA = writeWav("a", ir, 48000);
    for (int i = 0; i < taps; ++i)
        ir[static_cast<size_t>(i)] *= 0.85f;
    const std::string pathB = writeWav("b", ir, 48000);

    Engine engine;
    engine.prepare(sr, block);
    std::string err;
    if (!engine.loadIR(0, pathA.c_str(), err) || !engine.loadIR(1, pathB.c_str(), err)) {
        std::printf("cannot load the test IRs: %s\n", err.c_str());
        return 1;
    }
    float p[kParamCount] = { 5.0f, 10.0f, 4.0f, 7.0f, 10.0f, 0.0f, 1.0f, 0.0f };
    engine.setParams(p);
    engine.reset();

    std::vector<float> in(static_cast<size_t>(block));
    std::vector<float> ol(static_cast<size_t>(block)), orr(static_cast<size_t>(block));
    for (uint32_t i = 0; i < block; ++i)
        in[i] = 0.2f * std::sin(2.0f * float(M_PI) * 220.0f * float(i) / float(sr));

    const int blocks = seconds * int(sr) / int(block);
    const auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b)
        engine.process(in.data(), in.data(), ol.data(), orr.data(), block);
    const auto t1 = std::chrono::steady_clock::now();

    const double secs = std::chrono::duration<double>(t1 - t0).count();
    const double ratio = secs / double(seconds);
    std::printf("Cone Zone CPU: %.3f s for %d s of audio = %.2f %% of one core\n",
                secs, seconds, 100.0 * ratio);
    std::printf("kernels: %s; %.0f Msamples/s\n", cz::simd::kernels().name,
                double(seconds) * sr / secs / 1e6);
    std::printf("(2048 taps in both slots, 12 dB/oct low cut + high cut, "
                "pair spread hard L/R, 256-sample blocks, 48 kHz)\n");
    return 0;
}
