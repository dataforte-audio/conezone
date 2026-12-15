/*
 * Cone Zone - impulse-response cabinet loader
 * DPF plugin wrapper around the convolution engine.
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "DistrhoPlugin.hpp"
#include "DistrhoPluginInfo.h"

#include "../../src/ConeEngine.h"
// the engine is framework neutral and is built into this translation unit
#include "../../src/ConeEngine.cpp"

// Preset table and parameter defaults, generated from presets/conezone.json
#include "Presets.hpp"

#include <cstring>
#include <string>

START_NAMESPACE_DISTRHO

// The convolution's tail decays into denormals in silence; flush them (SSE
// FZ/DAZ, and the ARM cores run their default FTZ) before every block.
#if defined(__SSE__) || defined(__SSE2__)
# include <immintrin.h>
# ifndef _IMMINTRIN_H_INCLUDED
#  include <fxsrintrin.h>
# endif
static inline void avoidDenormals()
{
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
}
#else
static inline void avoidDenormals() {}
#endif

static_assert(preset_data::kParamCount == static_cast<unsigned>(kParamBypass),
              "presets/conezone.json parameter list does not match DistrhoPluginInfo.h");
static_assert(static_cast<int>(conezone::kParamCount) == static_cast<int>(kParamCount),
              "engine and plugin parameter lists differ");

class PluginConeZone : public Plugin
{
public:
    PluginConeZone()
        : Plugin(kParamCount, preset_data::kCount, kStateCount)
    {
        for (uint32_t i = 0; i < kParamBypass; ++i)
            fParams[i] = preset_data::kDefaults.value[i];
        fParams[kParamBypass] = 0.0f;

        fEngine.prepare(getSampleRate(), blockSize());
    }

protected:
    // ---- information ------------------------------------------------------
    const char* getLabel() const override { return "conezone"; }
    const char* getDescription() const override
    {
        return "Impulse-response cabinet loader: two IR slots blended and placed in "
               "the stereo field, with a 12 dB/octave low cut and high cut, a dry/wet "
               "mix and an output level. The convolution is zero latency and runs as "
               "a SIMD time-domain head plus a uniformly partitioned FFT tail.";
    }
    const char* getMaker() const override { return "Dataforte"; }
    const char* getHomePage() const override { return "https://github.com/dataforte-audio/conezone"; }
    const char* getLicense() const override { return "GPL-2.0-or-later"; }
    uint32_t getVersion() const override { return d_version(0, 1, 0); }
    int64_t getUniqueId() const override { return d_cconst('C', 'n', 'Z', 'n'); }

    // ---- ports ------------------------------------------------------------
    void initAudioPort(const bool input, const uint32_t index, AudioPort& port) override
    {
        port.groupId = kPortGroupStereo;
        Plugin::initAudioPort(input, index, port);
        if (input) {
            port.symbol = index == 0 ? "in_l" : "in_r";
            port.name   = index == 0 ? "In L" : "In R";
        } else {
            port.symbol = index == 0 ? "out_l" : "out_r";
            port.name   = index == 0 ? "Out L" : "Out R";
        }
    }

    void initParameter(const uint32_t index, Parameter& p) override
    {
        p.hints = kParameterIsAutomatable;
        p.ranges.min = 0.0f;
        p.ranges.max = 10.0f;

        switch (index)
        {
        case kParamBlend:
            p.name = "BLEND"; p.symbol = "blend"; p.shortName = "Blend";
            p.description = "0 = IR A only, 5 = both, 10 = IR B only.";
            break;
        case kParamPosition:
            p.name = "POSITION"; p.symbol = "position"; p.shortName = "Position";
            p.description = "Stereo placement: 5 centres both impulses, 10 puts A hard left and B hard right, 0 swaps them.";
            break;
        case kParamLowCut:
            p.name = "LOW CUT"; p.symbol = "lowcut"; p.shortName = "Low cut";
            p.description = "12 dB/octave high-pass, 20 Hz (0) to 400 Hz (10); 0 is off.";
            break;
        case kParamHighCut:
            p.name = "HIGH CUT"; p.symbol = "highcut"; p.shortName = "High cut";
            p.description = "12 dB/octave low-pass, 1 kHz (0) to 20 kHz (10); 10 is off.";
            break;
        case kParamMix:
            p.name = "MIX"; p.symbol = "mix"; p.shortName = "Mix";
            p.description = "Dry/cab balance: 0 = dry input, 10 = cabinet only.";
            break;
        case kParamLevel:
            p.name = "LEVEL"; p.symbol = "level"; p.shortName = "Level";
            p.ranges.min = conezone::kLevelMin;
            p.ranges.max = conezone::kLevelMax;
            p.unit = "db";
            p.description = "Output trim in dB.";
            break;
        case kParamInput:
            p.hints |= kParameterIsInteger;
            p.name = "INPUT"; p.symbol = "input"; p.shortName = "Input";
            p.ranges.max = 2.0f;
            p.description = "0 = auto (a silent right input is treated as mono and copied to both outputs), 1 = mono, 2 = stereo.";
            break;
        case kParamBypass:
            p.initDesignation(kParameterDesignationBypass);
            p.description = "Hard bypass (the input passes through untouched).";
            break;
        }
        p.ranges.def = index < kParamBypass ? preset_data::kDefaults.value[index] : 0.0f;
    }

    void initState(const uint32_t index, State& state) override
    {
        switch (index)
        {
        case kStateIRA:
            state.key = "ir_a";
            state.label = "IR A";
            state.description = "Impulse response of slot A (a WAV file: mono or stereo, any sample rate).";
            break;
        case kStateIRB:
            state.key = "ir_b";
            state.label = "IR B";
            state.description = "Impulse response of slot B (a WAV file: mono or stereo, any sample rate).";
            break;
        default:
            return;
        }
        state.hints = kStateIsFilenamePath | kStateIsHostReadable | kStateIsHostWritable;
       #ifdef __MOD_DEVICES__
        // mod-ui lists files of these types for this parameter
        state.fileTypes = "cabsim,ir";
       #endif
    }

    void setState(const char* const key, const char* const value) override
    {
        int slot = -1;
        if (std::strcmp(key, "ir_a") == 0)
            slot = 0;
        else if (std::strcmp(key, "ir_b") == 0)
            slot = 1;
        if (slot < 0)
            return;

        if (value == nullptr || value[0] == '\0') {
            fEngine.unloadIR(slot);
            return;
        }

        std::string err;
        if (!fEngine.loadIR(slot, value, err))
            d_stderr("Cone Zone: cannot load '%s' into slot %c: %s", value,
                     slot == 0 ? 'A' : 'B', err.c_str());
    }

    // ---- state ------------------------------------------------------------
    void activate() override
    {
        fEngine.prepare(getSampleRate(), blockSize());
        fEngine.reset();
    }

    void deactivate() override {}

    void sampleRateChanged(const double sampleRate) override
    {
        fEngine.prepare(sampleRate, blockSize());
    }

    // ---- parameters -------------------------------------------------------
    void setParameterValue(const uint32_t index, const float value) override
    {
        if (index < kParamCount)
            fParams[index] = value;
    }

    float getParameterValue(const uint32_t index) const override
    {
        return index < kParamCount ? fParams[index] : 0.0f;
    }

    void initProgramName(const uint32_t index, String& name) override
    {
        if (index < preset_data::kCount)
            name = preset_data::kEntries[index].name;
    }

    void loadProgram(const uint32_t index) override
    {
        if (index >= preset_data::kCount)
            return;
        for (uint32_t i = 0; i < kParamBypass; ++i)
            fParams[i] = preset_data::kEntries[index].value[i];
    }

    // ---- full state (DPF wants this alongside programs) --------------------
    String getState(const char* const key) const override
    {
        int slot = -1;
        if (std::strcmp(key, "ir_a") == 0)
            slot = 0;
        else if (std::strcmp(key, "ir_b") == 0)
            slot = 1;
        if (slot < 0)
            return String();
        return String(fEngine.irPath(slot).c_str());
    }

    // ---- processing -------------------------------------------------------
    void run(const float** const inputs, float** const outputs, const uint32_t frames) override
    {
        avoidDenormals();
        fEngine.setParams(fParams);
        fEngine.process(inputs[0], inputs[1], outputs[0], outputs[1], frames);
    }

    // -----------------------------------------------------------------------

private:
    conezone::Engine fEngine;
    float fParams[kParamCount] = {};

    uint32_t blockSize() const noexcept
    {
        const uint32_t size = getBufferSize();
        return size >= 16 ? size : 512;
    }

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginConeZone)
};

/* ------------------------------------------------------------------------------------------------------------
 * Plugin entry point, called by DPF to create a new plugin instance. */

Plugin* createPlugin()
{
    return new PluginConeZone();
}

// -----------------------------------------------------------------------------------------------------------

END_NAMESPACE_DISTRHO
