/*
 * Cone Zone - impulse-response cabinet loader
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef DISTRHO_PLUGIN_INFO_H_INCLUDED
#define DISTRHO_PLUGIN_INFO_H_INCLUDED

#define DISTRHO_PLUGIN_BRAND   "Dataforte"
#define DISTRHO_PLUGIN_NAME    "Cone Zone"
#define DISTRHO_PLUGIN_URI     "http://dataforte.net/plugins/conezone"
#define DISTRHO_PLUGIN_CLAP_ID "net.dataforte.conezone"

#define DISTRHO_PLUGIN_BRAND_ID  Dfte
#define DISTRHO_PLUGIN_UNIQUE_ID CnZn

#define DISTRHO_PLUGIN_HAS_UI        1
#define DISTRHO_PLUGIN_IS_RT_SAFE    1
// Stereo in (a mono source is detected and copied to both outputs) and
// stereo out.
#define DISTRHO_PLUGIN_NUM_INPUTS    2
#define DISTRHO_PLUGIN_NUM_OUTPUTS   2
#define DISTRHO_PLUGIN_WANT_PROGRAMS 1
// Two IR slots are LV2 state keys with atom:Path values, so hosts show them
// as file parameters (mod-ui lists them under "IR"/"cabsim") and save the
// chosen files with the pedalboard.
#define DISTRHO_PLUGIN_WANT_STATE    1
#define DISTRHO_PLUGIN_WANT_FULL_STATE 1
// the two IR file slots (kStateIsFilenamePath); the UI opens a file dialog
#define DISTRHO_UI_FILE_BROWSER      1
// static modgui rendered from Artwork.hpp
#define DISTRHO_PLUGIN_USES_MODGUI        1
#define DISTRHO_PLUGIN_USES_CUSTOM_MODGUI 1

#define DISTRHO_PLUGIN_LV2_CATEGORY    "lv2:SimulatorPlugin"
#define DISTRHO_PLUGIN_VST3_CATEGORIES "Fx|Distortion|Stereo"
#define DISTRHO_PLUGIN_CLAP_FEATURES   "audio-effect", "filter", "stereo"

#define DISTRHO_UI_USE_CAIRO       1
#define DISTRHO_UI_USER_RESIZABLE  1
#define DISTRHO_UI_DEFAULT_WIDTH   320
#define DISTRHO_UI_DEFAULT_HEIGHT  560

// Parameter order matches conezone::Param in src/ConeEngine.h and the
// "parameters" array of presets/conezone.json; bypass is ours.
enum Parameters {
    kParamBlend = 0,
    kParamPosition,
    kParamLowCut,
    kParamHighCut,
    kParamMix,
    kParamLevel,
    kParamInput,
    kParamBypass,
    kParamCount
};

// State keys (the IR slots)
enum States {
    kStateIRA = 0,
    kStateIRB,
    kStateCount
};

#endif // DISTRHO_PLUGIN_INFO_H_INCLUDED
