/*
 * Renders the modgui images for Cone Zone from the same cairo artwork as the
 * plugin UI (plugins/ConeZone/Artwork.hpp).
 *
 *   render_modgui <outdir>            modgui images, icon.html, stylesheet.css
 *                                     and modgui.ttl (positions come from the
 *                                     artwork's control layout)
 *   render_modgui --preview <file> [scale [v0 v1 ...]]
 *                                     full pedal; optional parameter values
 *                                     in parameter order (default: defaults)
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "../plugins/ConeZone/Artwork.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

using namespace cz_art;

// modgui CSS size of the pedal = design size * CSS_SCALE; images are
// rendered at IMG_SCALE times that for high-DPI screens.
static constexpr double CSS_SCALE = 0.8;
static constexpr double IMG_SCALE = 2.0;
static constexpr int KNOB_FRAMES = 61;
static constexpr int SLIDER_FRAMES = 41;

// Film-strip boxes in design units, chosen so frames are whole pixels at
// both CSS scale (x0.8) and image scale (x1.6): mod-ui derives the frame
// count from the strip width.
static constexpr double KNOB_BOX = 70.0;
static constexpr double LED_BOX = 50.0;
static constexpr double FOOT_BOX = 50.0;

static bool g_fractional = false;

static std::string px(double design)
{
    const double v = design * CSS_SCALE;
    if (std::fabs(v - std::round(v)) > 1e-6) {
        std::fprintf(stderr, "error: CSS value %g px is not a whole pixel\n", v);
        g_fractional = true;
    }
    char b[32];
    std::snprintf(b, sizeof b, "%gpx", design * CSS_SCALE);
    return b;
}

static std::string place(double x, double y, double box)
{
    return "left: " + px(x - box / 2) + "; top: " + px(y - box / 2) +
           "; width: " + px(box) + "; height: " + px(box) + ";";
}

// A film strip: `frames` frames of boxW x boxH design units side by side.
// The height matters: the slider's box is not square, and a background-size
// height equal to the width would stretch every frame.
static std::string film(const char* img, int frames, double boxW, double boxH)
{
    return std::string("background-image: url(/resources/") + img +
           "{{{ns}}}); background-repeat: no-repeat; background-size: " +
           px(boxW * frames) + " " + px(boxH) + ";";
}

static bool write_text(const std::string& path, const std::string& body)
{
    std::ofstream f(path);
    f << body;
    std::printf("wrote %s\n", path.c_str());
    return bool(f);
}

// every port group gets a jack: audio in/out (stereo) and nothing else, but
// all six sections are declared so a future MIDI or CV port cannot hide
static const char* kJacks = R"(    <div class="mod-pedal-input">
        {{#effect.ports.audio.input}}
        <div class="mod-input mod-input-disconnected" title="{{name}}" mod-role="input-audio-port" mod-port-symbol="{{symbol}}">
            <div class="mod-pedal-input-image"></div>
        </div>
        {{/effect.ports.audio.input}}
        {{#effect.ports.midi.input}}
        <div class="mod-input mod-input-disconnected" title="{{name}}" mod-role="input-midi-port" mod-port-symbol="{{symbol}}">
            <div class="mod-pedal-input-image"></div>
        </div>
        {{/effect.ports.midi.input}}
        {{#effect.ports.cv.input}}
        <div class="mod-input mod-input-disconnected" title="{{name}}" mod-role="input-cv-port" mod-port-symbol="{{symbol}}">
            <div class="mod-pedal-input-image"></div>
        </div>
        {{/effect.ports.cv.input}}
    </div>
    <div class="mod-pedal-output">
        {{#effect.ports.audio.output}}
        <div class="mod-output mod-output-disconnected" title="{{name}}" mod-role="output-audio-port" mod-port-symbol="{{symbol}}">
            <div class="mod-pedal-output-image"></div>
        </div>
        {{/effect.ports.audio.output}}
        {{#effect.ports.midi.output}}
        <div class="mod-output mod-output-disconnected" title="{{name}}" mod-role="output-midi-port" mod-port-symbol="{{symbol}}">
            <div class="mod-pedal-output-image"></div>
        </div>
        {{/effect.ports.midi.output}}
        {{#effect.ports.cv.output}}
        <div class="mod-output mod-output-disconnected" title="{{name}}" mod-role="output-cv-port" mod-port-symbol="{{symbol}}">
            <div class="mod-pedal-output-image"></div>
        </div>
        {{/effect.ports.cv.output}}
    </div>
)";

static bool write_modgui_text(const std::string& dir)
{
    static const char* const sym[4] = { "lowcut", "highcut", "mix", "level" };
    std::string html =
        "<div class=\"mod-pedal cz-pedal\">\n"
        "    <div mod-role=\"drag-handle\" class=\"mod-drag-handle\"></div>\n";
    html +=
        "    <div class=\"cz-slider\" mod-role=\"input-control-port\" mod-port-symbol=\"blend\" mod-widget=\"film\"></div>\n";
    for (int i = 0; i < 4; ++i)
        html += std::string("    <div class=\"cz-knob cz-") + sym[i] +
                "\" mod-role=\"input-control-port\" mod-port-symbol=\"" + sym[i] +
                "\" mod-widget=\"film\"></div>\n";
    html +=
        "    <div class=\"cz-led mod-light\" mod-role=\"bypass-light\"></div>\n"
        "    <div class=\"cz-foot mod-footswitch\" mod-role=\"bypass\"></div>\n";
    html += kJacks;
    html += "</div>\n";

    std::string css = "/* generated by tools/render_modgui.cpp from Artwork.hpp -- do not edit */\n";
    css += ".cz-pedal { position: relative; width: " + px(W) + "; height: " + px(H) +
           "; background-image: url(/resources/pedal.png{{{ns}}}); background-size: " +
           px(W) + " " + px(H) + "; background-repeat: no-repeat; }\n";
    // z-index: mod-ui lays an invisible .mod-drag-handle over the whole pedal
    // with z-index 20 (html/css/pedals.css), so a control without a z-index
    // never receives clicks or wheel events.
    css += ".cz-pedal .cz-knob, .cz-pedal .cz-slider, .cz-pedal .cz-led, .cz-pedal .cz-foot"
           " { position: absolute; cursor: pointer; z-index: 30; }\n";
    for (int i = 0; i < 4; ++i) {
        const Control& c = kControls[i + 1];
        css += std::string(".cz-pedal .cz-") + sym[i] + " { " +
               place(c.x, c.y, KNOB_BOX) + " " + film("knob.png", KNOB_FRAMES, KNOB_BOX, KNOB_BOX) +
               " }\n";
    }
    css += ".cz-pedal .cz-slider { left: " + px(SLIDER_X - SLIDER_BOX_W / 2) +
           "; top: " + px(SLIDER_Y - SLIDER_BOX_H / 2) +
           "; width: " + px(SLIDER_BOX_W) + "; height: " + px(SLIDER_BOX_H) + "; " +
           film("slider.png", SLIDER_FRAMES, SLIDER_BOX_W, SLIDER_BOX_H) + " }\n";
    css += ".mod-pedal.cz-pedal .cz-led { " + place(LED_X, LED_Y, LED_BOX) + " " +
           film("led.png", 2, LED_BOX, LED_BOX) + " background-position: 0px 0px; }\n";
    // the bypass light: mod-ui styles every .mod-light.on/.off with its own
    // 32x32 red-light images, which would replace our 2-frame strip and
    // stretch/crop it. Out-specify it.
    css += ".mod-pedal.cz-pedal .cz-led.off { background-position: 0px 0px; }\n";
    css += ".mod-pedal.cz-pedal .cz-led.on { background-position: -" + px(LED_BOX) + " 0px; }\n";
    css += ".cz-pedal .cz-foot { " + place(FOOT_X, FOOT_Y, FOOT_BOX) + " border-radius: 50%; }\n";
    css += ".cz-pedal .mod-pedal-input, .cz-pedal .mod-pedal-output { top: " + px(150) + "; }\n";

    const std::string ttl =
        "@prefix modgui: <http://moddevices.com/ns/modgui#> .\n"
        "@prefix lv2:    <http://lv2plug.in/ns/lv2core#> .\n\n"
        "<http://dataforte.net/plugins/conezone>\n"
        "    modgui:gui [\n"
        "        modgui:resourcesDirectory <modgui> ;\n"
        "        modgui:iconTemplate <modgui/icon.html> ;\n"
        "        modgui:stylesheet <modgui/stylesheet.css> ;\n"
        "        modgui:screenshot <modgui/screenshot.png> ;\n"
        "        modgui:thumbnail <modgui/thumbnail.png> ;\n"
        "        modgui:brand \"Dataforte\" ;\n"
        "        modgui:label \"Cone Zone\" ;\n"
        "        modgui:model \"boxy\" ;\n"
        "        modgui:color \"black\" ;\n"
        "    ] .\n";

    return write_text(dir + "/icon.html", html) &&
           write_text(dir + "/stylesheet.css", css) &&
           write_text(dir + "/modgui.ttl", ttl);
}

static bool save(cairo_surface_t* s, const std::string& path)
{
    if (cairo_surface_write_to_png(s, path.c_str()) != CAIRO_STATUS_SUCCESS) {
        std::fprintf(stderr, "cannot write %s\n", path.c_str());
        return false;
    }
    std::printf("wrote %s (%dx%d)\n", path.c_str(),
                cairo_image_surface_get_width(s), cairo_image_surface_get_height(s));
    return true;
}

static cairo_surface_t* surface(double w, double h, double scale, cairo_t** cr)
{
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                    (int)std::lround(w * scale),
                                                    (int)std::lround(h * scale));
    *cr = cairo_create(s);
    cairo_scale(*cr, scale, scale);
    return s;
}

static bool pedal(const std::string& path, unsigned layers, double scale, const State& st = State())
{
    cairo_t* cr;
    cairo_surface_t* s = surface(W, H, scale, &cr);
    draw(cr, st, layers);
    cairo_destroy(cr);
    const bool ok = save(s, path);
    cairo_surface_destroy(s);
    return ok;
}

// Horizontal film strip: frame i draws `fn(cr, i)` in a boxW x boxH cell.
// The cell is not always square (the slider's is 240x40).
template <typename F>
static bool strip(const std::string& path, int frames, double boxW, double boxH,
                  double scale, F fn)
{
    cairo_t* cr;
    cairo_surface_t* s = surface(boxW * frames, boxH, scale, &cr);
    for (int i = 0; i < frames; ++i) {
        cairo_save(cr);
        cairo_translate(cr, i * boxW + boxW / 2, boxH / 2);
        fn(cr, i);
        cairo_restore(cr);
    }
    cairo_destroy(cr);
    const bool ok = save(s, path);
    cairo_surface_destroy(s);
    return ok;
}

int main(int argc, char** argv)
{
    if (argc >= 3 && std::string(argv[1]) == "--preview") {
        const double scale = argc >= 4 ? std::atof(argv[3]) : 1.0;
        State st;
        for (int i = 4; i < argc && i - 4 < P_COUNT; ++i)
            st.value[i - 4] = static_cast<float>(std::atof(argv[i]));
        return pedal(argv[2], kLayerAll & ~kLayerNames, scale, st) ? 0 : 1;
    }
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <outdir> | --preview <file.png> [scale [values...]]\n", argv[0]);
        return 1;
    }
    const std::string dir = argv[1];
    const double sc = CSS_SCALE * IMG_SCALE;
    bool ok = true;

    ok &= pedal(dir + "/pedal.png", kLayerBody, sc);

    ok &= strip(dir + "/knob.png", KNOB_FRAMES, KNOB_BOX, KNOB_BOX, sc, [](cairo_t* cr, int i) {
        knob(cr, 0, 0, KNOB_R, i / double(KNOB_FRAMES - 1));
    });
    // the slider's frames are the whole bezel + track + handle at each position
    ok &= strip(dir + "/slider.png", SLIDER_FRAMES, SLIDER_BOX_W, SLIDER_BOX_H, sc, [](cairo_t* cr, int i) {
        slider(cr, 0, 0, i / double(SLIDER_FRAMES - 1));
    });
    ok &= strip(dir + "/led.png", 2, LED_BOX, LED_BOX, sc, [](cairo_t* cr, int i) {
        lamp(cr, 0, 0, i == 1);
    });

    ok &= pedal(dir + "/screenshot.png", kLayerAll & ~kLayerNames, CSS_SCALE);
    ok &= pedal(dir + "/thumbnail.png", kLayerAll & ~kLayerNames, CSS_SCALE * 0.3);

    ok &= write_modgui_text(dir);
    if (g_fractional) {
        std::fprintf(stderr, "error: fix the layout in Artwork.hpp (positions must snap to "
                             "1.25 design units)\n");
        return 1;
    }
    return ok ? 0 : 1;
}
