/*
 * Cone Zone - pedal artwork, drawn with cairo.
 *
 * Shared by the scalable plugin UI (UIConeZone.cpp) and by the modgui
 * renderer (tools/render_modgui.cpp), so the desktop GUI and the modgui
 * look the same. Everything is drawn in a fixed design space of W x H
 * units; callers scale the cairo context.
 *
 * The face is a cabinet front, full bleed. A 2x12 baffle in black tolex:
 * salt-and-pepper grille cloth with the two cones showing through it, metal
 * corners, and a brass "CONE ZONE" badge at the top. The two impulse
 * responses live on riveted brass tags above the controls; the six knobs
 * and the three-way INPUT switch are mounted on a brushed-steel plate
 * bolted across the lower grille, with the pilot lamp as the jewel at its
 * left and the chrome stomp switch in the frame at the bottom. The
 * "dataforte" maker line is stencilled under the plate.
 *
 * Layers: the scene, plates, print, tags, lamp bezel and footswitch are the
 * body (the modgui's static pedal.png); knobs, the switch and the lamp are
 * film strips. The IR file names are drawn only by the desktop UI (the
 * modgui cannot know them).
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cairo.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <utility>

#include "BrandPath.hpp"
#include "MakerPath.hpp"

namespace cz_art {

constexpr double W = 320.0;
constexpr double H = 560.0;

// ---- palette ---------------------------------------------------------
struct RGB { double r, g, b; };
constexpr RGB kInk      { 0.06, 0.06, 0.07 };   // tolex / engraved text
constexpr RGB kCream    { 1.00, 0.96, 0.88 };   // stencil print
constexpr RGB kGold     { 0.83, 0.68, 0.36 };   // brass
constexpr RGB kGoldDark { 0.45, 0.34, 0.14 };
constexpr RGB kSteel    { 0.70, 0.71, 0.72 };
constexpr RGB kSteelTop { 0.86, 0.86, 0.85 };
constexpr RGB kSteelBot { 0.44, 0.45, 0.46 };
constexpr RGB kCloth    { 0.135, 0.130, 0.125 };
constexpr RGB kClothHi  { 0.235, 0.225, 0.205 };
constexpr RGB kClothLo  { 0.075, 0.072, 0.070 };
constexpr RGB kAmber    { 1.00, 0.70, 0.26 };

// ---- control layout --------------------------------------------------
enum Kind { kKnob, kSelector, kFootswitch };

struct Control {
    int    param;      // DPF parameter index
    Kind   kind;
    double x, y;       // centre
    double r;          // hit radius
    double w, h;       // hit box (selectors), centred on x, y
    double min, max;
};

// parameter indices (mirrors DistrhoPluginInfo.h / conezone::Param)
enum { P_BLEND, P_POSITION, P_LOWCUT, P_HIGHCUT, P_MIX, P_LEVEL, P_INPUT,
       P_BYPASS, P_COUNT };

// Positions are snapped so that every modgui element (centre minus half its
// film box) lands on a whole CSS pixel (1.25 design units): browsers place
// backgrounds at fractional offsets with sub-pixel blur otherwise.
// tools/render_modgui.cpp refuses to generate fractional positions.
constexpr double KNOB_R = 24.0;
// Two rows, the second offset by half a step: every label sits in the gap
// between the knobs of the other row, directly over its own knob.
constexpr double KX[6]   = {  50.0, 137.5, 225.0,      // BLEND / POSITION / MIX
                              93.75, 181.25, 268.75 }; // LOW CUT / HIGH CUT / LEVEL
constexpr double KROW[6] = { 378.75, 378.75, 378.75,
                             450.0, 450.0, 450.0 };
constexpr double ROW1_LABEL_Y = 347.5, ROW2_LABEL_Y = 418.75;

constexpr double IN_X = 262.5, IN_Y = 308.75;     // INPUT selector
constexpr double LED_X = 42.5, LED_Y = 308.75;    // pilot jewel
constexpr double FOOT_X = 160.0, FOOT_Y = 522.5;

// IR tags (not parameters: they open a file dialog)
struct Tag {
    const char* key;     // LV2 state key
    const char* label;
    double x, y, w, h;
};
constexpr Tag kTags[2] = {
    { "ir_a", "IR A",  88.0, 274.0, 104.0, 30.0 },
    { "ir_b", "IR B", 232.0, 274.0, 104.0, 30.0 },
};

constexpr Control kControls[] = {
    { P_BLEND,    kKnob,       KX[0], KROW[0], KNOB_R, 0, 0,   0, 10 },
    { P_POSITION, kKnob,       KX[1], KROW[1], KNOB_R, 0, 0,   0, 10 },
    { P_MIX,      kKnob,       KX[2], KROW[2], KNOB_R, 0, 0,   0, 10 },
    { P_LOWCUT,   kKnob,       KX[3], KROW[3], KNOB_R, 0, 0,   0, 10 },
    { P_HIGHCUT,  kKnob,       KX[4], KROW[4], KNOB_R, 0, 0,   0, 10 },
    { P_LEVEL,    kKnob,       KX[5], KROW[5], KNOB_R, 0, 0, -24, 12 },
    { P_INPUT,    kSelector,   IN_X, IN_Y,  12.0,  0, 0,   0, 2 },
    { P_BYPASS,   kFootswitch, FOOT_X, FOOT_Y, 18.0, 0, 0, 0, 1 },
};
constexpr int kNumControls = sizeof(kControls) / sizeof(kControls[0]);

struct State {
    float value[P_COUNT] = { 5.0f, 5.0f, 0.0f, 10.0f, 10.0f, 0.0f, 0.0f, 0.0f };
    // The desktop UI fills these with the loaded IR file names; the modgui
    // renderer leaves them null and the tags print only their labels.
    const char* fileName[2] = { nullptr, nullptr };
};

// ---- helpers ---------------------------------------------------------
inline void set(cairo_t* cr, const RGB& c, double a = 1.0)
{
    cairo_set_source_rgba(cr, c.r, c.g, c.b, a);
}

inline void rounded_rect(cairo_t* cr, double x, double y, double w, double h,
                         double rtl, double rtr, double rbr, double rbl)
{
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - rtr, y + rtr, rtr, -M_PI / 2, 0);
    cairo_arc(cr, x + w - rbr, y + h - rbr, rbr, 0, M_PI / 2);
    cairo_arc(cr, x + rbl, y + h - rbl, rbl, M_PI / 2, M_PI);
    cairo_arc(cr, x + rtl, y + rtl, rtl, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

inline void ellipse(cairo_t* cr, double x, double y, double rx, double ry)
{
    cairo_save(cr);
    cairo_translate(cr, x, y);
    cairo_scale(cr, rx, ry);
    cairo_arc(cr, 0, 0, 1, 0, 2 * M_PI);
    cairo_restore(cr);
}

inline void ellipse_fill(cairo_t* cr, double x, double y, double rx, double ry,
                         const RGB& c, double a = 1.0)
{
    ellipse(cr, x, y, rx, ry);
    set(cr, c, a);
    cairo_fill(cr);
}

inline void vgrad(cairo_t* cr, double y0, double y1,
                  std::initializer_list<std::pair<double, RGB>> stops)
{
    cairo_pattern_t* g = cairo_pattern_create_linear(0, y0, 0, y1);
    for (const auto& s : stops)
        cairo_pattern_add_color_stop_rgb(g, s.first, s.second.r, s.second.g, s.second.b);
    cairo_set_source(cr, g);
    cairo_fill(cr);
    cairo_pattern_destroy(g);
}

inline void radial_fill(cairo_t* cr, double x, double y, double r0, double r1,
                        const RGB& a, double a0, const RGB& b, double a1)
{
    cairo_pattern_t* g = cairo_pattern_create_radial(x, y, r0, x, y, r1);
    cairo_pattern_add_color_stop_rgba(g, 0, a.r, a.g, a.b, a0);
    cairo_pattern_add_color_stop_rgba(g, 1, b.r, b.g, b.b, a1);
    cairo_set_source(cr, g);
    cairo_fill(cr);
    cairo_pattern_destroy(g);
}

enum Align { kLeft, kCenter, kRight };

inline void text(cairo_t* cr, const char* s, double x, double y, double size,
                 const RGB& c, Align align = kCenter, bool bold = true,
                 const char* family = "DejaVu Sans Condensed",
                 double maxw = 0.0, cairo_font_slant_t slant = CAIRO_FONT_SLANT_NORMAL)
{
    cairo_save(cr);
    cairo_select_font_face(cr, family, slant,
                           bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, size);
    cairo_text_extents_t e;
    cairo_text_extents(cr, s, &e);
    double sx = 1.0;
    if (maxw > 0.0 && e.x_advance > maxw)
        sx = maxw / e.x_advance;
    const double w = e.x_advance * sx;
    double x0 = x;
    if (align == kCenter) x0 = x - w / 2;
    else if (align == kRight) x0 = x - w;
    cairo_translate(cr, x0, y);
    cairo_scale(cr, sx, 1.0);
    cairo_move_to(cr, 0, 0);
    set(cr, c);
    cairo_show_text(cr, s);
    cairo_restore(cr);
    cairo_new_path(cr);
}

// stencil lettering over a busy surface: a thin dark edge around the fill
inline void text_outlined(cairo_t* cr, const char* s, double x, double y,
                          double size, const RGB& fill, const RGB& edge,
                          const char* family = "DejaVu Sans Condensed",
                          cairo_font_slant_t slant = CAIRO_FONT_SLANT_NORMAL,
                          double maxw = 0.0)
{
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (dx || dy)
                text(cr, s, x + dx * 0.6, y + dy * 0.6, size, edge, kCenter, true,
                     family, maxw, slant);
    text(cr, s, x, y, size, fill, kCenter, true, family, maxw, slant);
}

// 0..1 -> angle (radians, cairo convention), 7 o'clock .. 5 o'clock
inline double knob_angle(double norm)
{
    const double deg = -150.0 + 300.0 * norm;
    return (deg - 90.0) * M_PI / 180.0;
}

inline void ticks(cairo_t* cr, double cx, double cy, double r, const RGB& c,
                  int n = 11, double a = 0.55)
{
    for (int i = 0; i < n; ++i) {
        const double t = knob_angle(double(i) / double(n - 1));
        const double long_tick = (i == 0 || i == n - 1 || i * 2 == n - 1);
        cairo_new_path(cr);
        cairo_move_to(cr, cx + std::cos(t) * (r + 2.5), cy + std::sin(t) * (r + 2.5));
        cairo_line_to(cr, cx + std::cos(t) * (r + (long_tick ? 7.0 : 5.0)),
                      cy + std::sin(t) * (r + (long_tick ? 7.0 : 5.0)));
        set(cr, c, a);
        cairo_set_line_width(cr, long_tick ? 1.1 : 0.8);
        cairo_stroke(cr);
    }
    cairo_new_path(cr);
}

// ---- the scene -------------------------------------------------------

// salt-and-pepper grille cloth with a woven relief
inline void cloth(cairo_t* cr, double x, double y, double w, double h)
{
    cairo_save(cr);
    cairo_new_path(cr);
    cairo_rectangle(cr, x, y, w, h);
    cairo_clip(cr);

    cairo_new_path(cr);
    cairo_rectangle(cr, x, y, w, h);
    vgrad(cr, y, y + h, { { 0.0, { 0.105, 0.100, 0.096 } },
                          { 0.5, kCloth },
                          { 1.0, { 0.115, 0.110, 0.105 } } });

    // the weave: a diagonal lattice of short light and dark strands
    const double step = 3.0;
    for (double yy = y - 2.0, row = 0; yy < y + h + 2.0; yy += step, ++row) {
        for (double xx = x - 2.0, col = 0; xx < x + w + 2.0; xx += step, ++col) {
            const int k = (int(row) * 3 + (int)col * 5) & 7;
            const double a = 0.05 + 0.045 * double(k);
            if (((int(row) + (int)col) & 1) == 0)
                set(cr, kClothHi, a * 0.9);
            else
                set(cr, kClothLo, a * 1.1);
            cairo_rectangle(cr, xx, yy, step * 0.8, step * 0.8);
            cairo_fill(cr);
        }
    }

    // a soft sheen from the top-left, as if lit from the room
    cairo_new_path(cr);
    cairo_rectangle(cr, x, y, w, h);
    radial_fill(cr, x + w * 0.30, y + h * 0.22, 10.0, w * 0.95,
                kClothHi, 0.10, kClothLo, 0.0);
    cairo_new_path(cr);
    cairo_restore(cr);
}

// a speaker behind the cloth: concentric relief, dust cap, faint sheen
inline void cone(cairo_t* cr, double cx, double cy, double r, double alpha)
{
    cairo_save(cr);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
    cairo_clip(cr);

    // the cone shows through the weave as a soft, dark relief
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
    radial_fill(cr, cx - r * 0.30, cy - r * 0.34, r * 0.10, r * 1.05,
                { 0.20, 0.19, 0.18 }, 0.22 * alpha, { 0.03, 0.03, 0.03 }, 0.34 * alpha);

    // corrugations, barely there
    for (int i = 1; i <= 4; ++i) {
        const double rr = r * (0.38 + 0.14 * i);
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, rr, 0, 2 * M_PI);
        set(cr, { 0.02, 0.02, 0.02 }, 0.16 * alpha);
        cairo_set_line_width(cr, 1.4);
        cairo_stroke(cr);
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, rr + 1.3, 0, 2 * M_PI);
        set(cr, kClothHi, 0.09 * alpha);
        cairo_set_line_width(cr, 0.9);
        cairo_stroke(cr);
    }

    // the mounting ring
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r * 0.95, 0, 2 * M_PI);
    set(cr, { 0.02, 0.02, 0.02 }, 0.45 * alpha);
    cairo_set_line_width(cr, 2.6);
    cairo_stroke(cr);

    // dust cap
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r * 0.26, 0, 2 * M_PI);
    radial_fill(cr, cx - r * 0.08, cy - r * 0.10, r * 0.03, r * 0.28,
                { 0.17, 0.16, 0.15 }, 0.30 * alpha, { 0.05, 0.05, 0.05 }, 0.40 * alpha);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r * 0.26, 0, 2 * M_PI);
    set(cr, { 0.02, 0.02, 0.02 }, 0.35 * alpha);
    cairo_set_line_width(cr, 0.9);
    cairo_stroke(cr);

    cairo_new_path(cr);
    cairo_restore(cr);
}

// a brushed-steel plate with bolts
inline void plate(cairo_t* cr, double x, double y, double w, double h, double r)
{
    rounded_rect(cr, x, y, w, h, r, r, r, r);
    vgrad(cr, y, y + h, { { 0.0, kSteelTop }, { 0.45, kSteel }, { 1.0, kSteelBot } });

    // brushing
    cairo_save(cr);
    rounded_rect(cr, x, y, w, h, r, r, r, r);
    cairo_clip(cr);
    for (double yy = y; yy < y + h; yy += 1.6) {
        cairo_new_path(cr);
        cairo_move_to(cr, x, yy);
        cairo_line_to(cr, x + w, yy);
        set(cr, { 1.0, 1.0, 1.0 }, 0.035);
        cairo_set_line_width(cr, 0.5);
        cairo_stroke(cr);
    }
    cairo_new_path(cr);
    rounded_rect(cr, x, y, w, h, r, r, r, r);
    set(cr, { 0.15, 0.15, 0.16 }, 0.55);
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);
    // inner highlight
    rounded_rect(cr, x + 1.2, y + 1.2, w - 2.4, h - 2.4, r - 1, r - 1, r - 1, r - 1);
    set(cr, { 1, 1, 1 }, 0.25);
    cairo_set_line_width(cr, 0.7);
    cairo_stroke(cr);
    cairo_new_path(cr);
    cairo_restore(cr);

    // bolts in the four corners
    const double bx[2] = { x + 8.0, x + w - 8.0 };
    const double by[2] = { y + 8.0, y + h - 8.0 };
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
            cairo_new_path(cr);
            cairo_arc(cr, bx[i], by[j], 3.4, 0, 2 * M_PI);
            radial_fill(cr, bx[i] - 1.0, by[j] - 1.2, 0.4, 3.6,
                        { 0.92, 0.92, 0.90 }, 1.0, { 0.30, 0.30, 0.31 }, 1.0);
            cairo_new_path(cr);
            cairo_arc(cr, bx[i], by[j], 1.6, 0.4, 0.4 + M_PI);
            set(cr, { 0.25, 0.25, 0.26 }, 0.8);
            cairo_set_line_width(cr, 0.6);
            cairo_stroke(cr);
        }
}

// The cabinet's logo plate, riveted to the grille cloth: brass frame, dark
// engraved field, the name in Anton and the maker line in Bitcount.
inline void logo(cairo_t* cr, double cx, double cy, double w, double h)
{
    rounded_rect(cr, cx - w / 2, cy - h / 2, w, h, 3, 3, 3, 3);
    vgrad(cr, cy - h / 2, cy + h / 2,
          { { 0.0, { 0.66, 0.55, 0.32 } }, { 0.35, { 0.82, 0.71, 0.44 } },
            { 1.0, { 0.52, 0.42, 0.22 } } });
    rounded_rect(cr, cx - w / 2 + 2.6, cy - h / 2 + 2.6, w - 5.2, h - 5.2, 1.8, 1.8, 1.8, 1.8);
    vgrad(cr, cy - h / 2 + 2.6, cy + h / 2 - 2.6,
          { { 0.0, { 0.20, 0.15, 0.08 } }, { 0.5, { 0.10, 0.075, 0.04 } },
            { 1.0, { 0.16, 0.115, 0.06 } } });

    // engraved name + maker, with a hairline rule between them (the wordmark
    // helpers fill with the current source, so set it first)
    set(cr, kCream, 0.92);
    cz_brand::draw(cr, cx, cy - 1.0, h * 0.40);
    set(cr, kGold, 0.45);
    cairo_new_path(cr);
    cairo_move_to(cr, cx - w * 0.28, cy + 5.0);
    cairo_line_to(cr, cx + w * 0.28, cy + 5.0);
    cairo_set_line_width(cr, 0.5);
    cairo_stroke(cr);
    set(cr, kGold, 0.72);
    cz_maker::draw(cr, cx, cy + h * 0.36, h * 0.17);

    // rivets
    for (int i = 0; i < 2; ++i) {
        const double rx = cx + (i == 0 ? -w / 2 + 7.0 : w / 2 - 7.0);
        for (int j = 0; j < 2; ++j) {
            const double ry = cy + (j == 0 ? -h / 2 + 7.0 : h / 2 - 7.0);
            cairo_new_path(cr);
            cairo_arc(cr, rx, ry, 2.4, 0, 2 * M_PI);
            radial_fill(cr, rx - 0.7, ry - 0.9, 0.2, 2.6,
                        { 0.96, 0.93, 0.82 }, 1.0, { 0.33, 0.25, 0.11 }, 1.0);
        }
    }
    cairo_new_path(cr);
}

// riveted brass tag for an impulse response slot
inline void tag(cairo_t* cr, double cx, double cy, double w, double h,
                const char* const label, const char* const fileName)
{
    rounded_rect(cr, cx - w / 2, cy - h / 2, w, h, 2.5, 2.5, 2.5, 2.5);
    vgrad(cr, cy - h / 2, cy + h / 2,
          { { 0.0, { 0.62, 0.52, 0.31 } }, { 0.35, { 0.78, 0.68, 0.44 } },
            { 1.0, { 0.55, 0.45, 0.25 } } });
    rounded_rect(cr, cx - w / 2 + 1.0, cy - h / 2 + 1.0, w - 2.0, h - 2.0, 2.0, 2.0, 2.0, 2.0);
    set(cr, { 0.32, 0.24, 0.10 }, 0.85);
    cairo_set_line_width(cr, 0.6);
    cairo_stroke(cr);
    cairo_new_path(cr);

    // rivets
    for (int i = 0; i < 2; ++i) {
        const double rx = cx + (i == 0 ? -w / 2 + 6.0 : w / 2 - 6.0);
        cairo_new_path(cr);
        cairo_arc(cr, rx, cy, 2.2, 0, 2 * M_PI);
        radial_fill(cr, rx - 0.6, cy - 0.8, 0.2, 2.4,
                    { 0.95, 0.92, 0.82 }, 1.0, { 0.34, 0.26, 0.12 }, 1.0);
    }

    // engraved label
    text(cr, label, cx - w / 2 + 13.0, cy + 3.0, 7.0, { 0.20, 0.14, 0.05 },
         kLeft, true, "DejaVu Sans");
    text(cr, label, cx - w / 2 + 13.0, cy + 2.2, 7.0, kCream, kLeft, true, "DejaVu Sans");

    // the loaded file name (desktop UI only; the modgui cannot know it)
    if (fileName != nullptr && fileName[0] != '\0') {
        text(cr, fileName, cx - w / 2 + 40.0, cy + 2.8, 5.8, { 0.16, 0.11, 0.04 },
             kLeft, false, "DejaVu Sans Mono", w - 46.0);
    } else {
        text(cr, "load", cx + w / 2 - 10.0, cy + 2.6, 6.0, { 0.24, 0.17, 0.06 },
             kRight, false, "DejaVu Sans", 18.0);
    }
}

// a metal corner cap of the cabinet
inline void corner(cairo_t* cr, double x, double y, int sx, int sy)
{
    cairo_save(cr);
    cairo_translate(cr, x, y);
    cairo_scale(cr, sx, sy);
    cairo_new_path(cr);
    cairo_move_to(cr, 0, 22);
    cairo_curve_to(cr, 0, 9, 9, 0, 22, 0);
    cairo_line_to(cr, 34, 0);
    cairo_line_to(cr, 34, 8);
    cairo_line_to(cr, 8, 8);
    cairo_line_to(cr, 8, 34);
    cairo_line_to(cr, 0, 34);
    cairo_close_path(cr);
    vgrad(cr, 0, 34, { { 0.0, { 0.80, 0.80, 0.79 } }, { 1.0, { 0.32, 0.33, 0.34 } } });
    cairo_set_line_width(cr, 0.8);
    set(cr, { 0.12, 0.12, 0.13 }, 0.9);
    cairo_stroke_preserve(cr);
    cairo_fill(cr);
    cairo_new_path(cr);
    for (int i = 0; i < 2; ++i) {
        cairo_new_path(cr);
        cairo_arc(cr, 15.0 + i * 11.0, 15.0, 1.6, 0, 2 * M_PI);
        set(cr, { 0.22, 0.22, 0.23 }, 0.9);
        cairo_fill(cr);
    }
    cairo_restore(cr);
    cairo_new_path(cr);
}

// ---- controls --------------------------------------------------------

// black bakelite knob with a chrome skirt and a cream pointer
inline void knob(cairo_t* cr, double cx, double cy, double r, double norm)
{
    // skirt
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r + 2.0, 0, 2 * M_PI);
    radial_fill(cr, cx - r * 0.3, cy - r * 0.35, r * 0.2, (r + 2.0) * 1.05,
                { 0.80, 0.80, 0.79 }, 1.0, { 0.26, 0.26, 0.27 }, 1.0);

    // body
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
    radial_fill(cr, cx - r * 0.35, cy - r * 0.40, r * 0.10, r * 1.15,
                { 0.24, 0.24, 0.25 }, 1.0, { 0.055, 0.055, 0.06 }, 1.0);

    // knurled rim
    for (int i = 0; i < 30; ++i) {
        const double a = i * 2 * M_PI / 30.0;
        cairo_new_path(cr);
        cairo_move_to(cr, cx + std::cos(a) * r * 0.93, cy + std::sin(a) * r * 0.93);
        cairo_line_to(cr, cx + std::cos(a) * r * 0.985, cy + std::sin(a) * r * 0.985);
        set(cr, { 1, 1, 1 }, 0.07);
        cairo_set_line_width(cr, 0.6);
        cairo_stroke(cr);
    }

    // pointer
    const double a = knob_angle(norm);
    cairo_new_path(cr);
    cairo_move_to(cr, cx + std::cos(a) * r * 0.34, cy + std::sin(a) * r * 0.34);
    cairo_line_to(cr, cx + std::cos(a) * r * 0.90, cy + std::sin(a) * r * 0.90);
    set(cr, kCream, 0.95);
    cairo_set_line_width(cr, 2.4);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_stroke(cr);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);

    // centre cap
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r * 0.20, 0, 2 * M_PI);
    set(cr, { 0.30, 0.30, 0.31 }, 1.0);
    cairo_fill_preserve(cr);
    set(cr, { 0.10, 0.10, 0.11 }, 0.8);
    cairo_set_line_width(cr, 0.6);
    cairo_stroke(cr);
    cairo_new_path(cr);
}

// three-position slide switch (A / M / S)
inline void slide_switch(cairo_t* cr, double cx, double cy, int pos)
{
    const double w = 34.0, h = 14.0;
    rounded_rect(cr, cx - w / 2, cy - h / 2, w, h, 2.0, 2.0, 2.0, 2.0);
    vgrad(cr, cy - h / 2, cy + h / 2,
          { { 0.0, { 0.20, 0.20, 0.21 } }, { 1.0, { 0.05, 0.05, 0.06 } } });
    rounded_rect(cr, cx - w / 2, cy - h / 2, w, h, 2.0, 2.0, 2.0, 2.0);
    set(cr, { 0.62, 0.62, 0.60 }, 0.6);
    cairo_set_line_width(cr, 0.8);
    cairo_stroke(cr);

    // track notches
    for (int i = 0; i < 3; ++i) {
        const double t = -1.0 + i;
        cairo_new_path(cr);
        cairo_arc(cr, cx + t * 10.0, cy, 1.0, 0, 2 * M_PI);
        set(cr, { 0.75, 0.75, 0.72 }, 0.5);
        cairo_fill(cr);
    }

    const double tx = cx + (pos - 1) * 10.0;
    const double tw = 11.0, th = 9.0;
    cairo_pattern_t* g = cairo_pattern_create_linear(tx - tw / 2, cy - th / 2,
                                                     tx + tw / 2, cy + th / 2);
    cairo_pattern_add_color_stop_rgb(g, 0, 0.95, 0.95, 0.93);
    cairo_pattern_add_color_stop_rgb(g, 1, 0.52, 0.52, 0.51);
    rounded_rect(cr, tx - tw / 2, cy - th / 2, tw, th, 2, 2, 2, 2);
    cairo_set_source(cr, g);
    cairo_fill(cr);
    cairo_pattern_destroy(g);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.45);
    cairo_set_line_width(cr, 0.8);
    for (int i = 0; i < 3; ++i) {
        const double lx = tx - tw / 2 + 3.5 + i * 2.5;
        cairo_move_to(cr, lx, cy - th / 2 + 2);
        cairo_line_to(cr, lx, cy + th / 2 - 2);
    }
    cairo_stroke(cr);
    cairo_new_path(cr);
}

inline void footswitch(cairo_t* cr, double cx, double cy)
{
    const double rn = 18.0;
    cairo_new_path(cr);
    for (int i = 0; i < 6; ++i) {
        const double t = M_PI / 6 + i * M_PI / 3;
        if (i == 0) cairo_move_to(cr, cx + rn * std::cos(t), cy + rn * std::sin(t));
        else        cairo_line_to(cr, cx + rn * std::cos(t), cy + rn * std::sin(t));
    }
    cairo_close_path(cr);
    cairo_pattern_t* g = cairo_pattern_create_linear(cx - rn, cy - rn, cx + rn, cy + rn);
    cairo_pattern_add_color_stop_rgb(g, 0, 0.92, 0.92, 0.90);
    cairo_pattern_add_color_stop_rgb(g, 1, 0.36, 0.36, 0.37);
    cairo_set_source(cr, g);
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(g);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.65);
    cairo_set_line_width(cr, 0.8);
    cairo_stroke(cr);

    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, 12.5, 0, 2 * M_PI);
    set(cr, { 0.52, 0.52, 0.53 });
    cairo_fill(cr);

    cairo_pattern_t* p = cairo_pattern_create_radial(cx - 3, cy - 4, 1, cx, cy, 9.5);
    cairo_pattern_add_color_stop_rgb(p, 0, 1.0, 1.0, 1.0);
    cairo_pattern_add_color_stop_rgb(p, 0.5, 0.80, 0.80, 0.79);
    cairo_pattern_add_color_stop_rgb(p, 1, 0.44, 0.44, 0.45);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, 9.0, 0, 2 * M_PI);
    cairo_set_source(cr, p);
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(p);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.5);
    cairo_set_line_width(cr, 0.8);
    cairo_stroke(cr);
    cairo_new_path(cr);
}

// amber jewel pilot lamp
inline void lamp(cairo_t* cr, double cx, double cy, bool lit)
{
    // chrome bezel
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, 8.4, 0, 2 * M_PI);
    radial_fill(cr, cx - 2.0, cy - 2.4, 1.0, 9.0,
                { 0.93, 0.93, 0.91 }, 1.0, { 0.28, 0.28, 0.29 }, 1.0);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, 6.2, 0, 2 * M_PI);
    set(cr, { 0.10, 0.10, 0.11 });
    cairo_fill(cr);

    if (lit) {
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, 16.0, 0, 2 * M_PI);
        radial_fill(cr, cx, cy, 3.0, 16.0, kAmber, 0.45, kAmber, 0.0);
        cairo_new_path(cr);
    }
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, 5.2, 0, 2 * M_PI);
    if (lit)
        radial_fill(cr, cx - 1.2, cy - 1.4, 0.5, 5.4,
                    { 1.0, 0.98, 0.88 }, 1.0, { 0.72, 0.30, 0.04 }, 1.0);
    else
        radial_fill(cr, cx - 1.2, cy - 1.4, 0.5, 5.4,
                    { 0.45, 0.34, 0.20 }, 1.0, { 0.16, 0.10, 0.05 }, 1.0);
    cairo_new_path(cr);
    cairo_arc(cr, cx - 1.6, cy - 1.8, 1.5, 0, 2 * M_PI);
    set(cr, { 1, 1, 1 }, lit ? 0.85 : 0.30);
    cairo_fill(cr);
    cairo_new_path(cr);
}

// ---- layers ----------------------------------------------------------
enum Layer {
    kLayerBody    = 1 << 0,   // cab, plates, print, tags, lamp bezel, footswitch
    kLayerKnobs   = 1 << 1,   // six knobs, all the same strip
    kLayerSwitch  = 1 << 2,
    kLayerLamp    = 1 << 3,
    kLayerNames   = 1 << 4,   // IR file names (desktop UI only)
    kLayerAll     = 0xff
};

inline double norm(const State& s, int p)
{
    for (const Control& c : kControls)
        if (c.param == p)
            return (s.value[p] - c.min) / (c.max - c.min);
    return 0.0;
}

inline void draw(cairo_t* cr, const State& s, unsigned layers = kLayerAll)
{
    if (layers & kLayerBody) {
        // enclosure + cabinet
        cairo_new_path(cr);
        rounded_rect(cr, 0, 0, W, H, 10, 10, 10, 10);
        set(cr, { 0.10, 0.10, 0.11 });
        cairo_fill(cr);
        cairo_save(cr);
        rounded_rect(cr, 1.5, 1.5, W - 3, H - 3, 9, 9, 9, 9);
        cairo_clip(cr);

        // tolex body
        cairo_new_path(cr);
        cairo_rectangle(cr, 0, 0, W, H);
        vgrad(cr, 0, H, { { 0.0, { 0.105, 0.105, 0.115 } },
                          { 0.55, { 0.075, 0.075, 0.082 } },
                          { 1.0, { 0.055, 0.055, 0.060 } } });

        // tolex grain
        for (int i = 0; i < 900; ++i) {
            const double x = double((i * 7919) % 3200) / 10.0;
            const double y = double((i * 104729) % 5600) / 10.0;
            const double a = 0.05 + 0.05 * double(i % 3);
            set(cr, i & 1 ? RGB{ 0.16, 0.16, 0.17 } : RGB{ 0.03, 0.03, 0.04 }, a);
            cairo_rectangle(cr, x, y, 1.6, 1.0);
            cairo_fill(cr);
        }

        // grille opening (the baffle), full height down to the control plate
        cairo_new_path(cr);
        rounded_rect(cr, 12, 46, W - 24, 256, 4, 4, 4, 4);
        cloth(cr, 12, 46, W - 24, 256);

        // the two cones, seen through the cloth
        cone(cr, 98.0, 178.0, 62.0, 1.0);
        cone(cr, 222.0, 178.0, 62.0, 1.0);

        // centre brace of the baffle
        cairo_new_path(cr);
        cairo_rectangle(cr, W / 2 - 5, 46, 10, 256);
        set(cr, { 0.02, 0.02, 0.02 }, 0.55);
        cairo_fill(cr);
        cairo_new_path(cr);
        cairo_rectangle(cr, W / 2 - 5, 46, 2, 256);
        set(cr, { 1, 1, 1 }, 0.06);
        cairo_fill(cr);

        // baffle frame shadow and piping
        cairo_new_path(cr);
        rounded_rect(cr, 12, 46, W - 24, 256, 4, 4, 4, 4);
        set(cr, { 0, 0, 0 }, 0.55);
        cairo_set_line_width(cr, 3.0);
        cairo_stroke(cr);
        rounded_rect(cr, 10.5, 44.5, W - 21, 259, 5, 5, 5, 5);
        set(cr, kGold, 0.28);
        cairo_set_line_width(cr, 1.0);
        cairo_stroke(cr);
        cairo_new_path(cr);

        // metal corners on the cabinet's own corners
        corner(cr, 6.0, 6.0, 1, 1);
        corner(cr, W - 6.0, 6.0, -1, 1);
        corner(cr, 6.0, H - 6.0, 1, -1);
        corner(cr, W - 6.0, H - 6.0, -1, -1);

        // the cabinet's logo plate, riveted to the cloth
        logo(cr, W / 2, 88.0, 166.0, 44.0);

        // IR tags
        for (const Tag& t : kTags)
            tag(cr, t.x, t.y, t.w, t.h, t.label, nullptr);

        // the control plate is bolted over the lower grille: cast its shadow
        // on the cloth first
        for (int i = 5; i >= 1; --i) {
            cairo_new_path(cr);
            rounded_rect(cr, 20.0 - i * 0.8, 290.0 - i * 0.6 + 2.0,
                         W - 40.0 + i * 1.6, 198.0 + i * 1.2, 6.0 + i, 6.0 + i, 6.0 + i, 6.0 + i);
            set(cr, { 0, 0, 0 }, 0.055);
            cairo_fill(cr);
        }
        plate(cr, 20.0, 290.0, W - 40.0, 198.0, 6.0);

        static const char* const labels[6] = { "BLEND", "POSITION", "MIX",
                                               "LOW CUT", "HIGH CUT", "LEVEL" };
        for (int i = 0; i < 6; ++i) {
            const Control& c = kControls[i];
            const double ly = (i < 3) ? ROW1_LABEL_Y : ROW2_LABEL_Y;
            text(cr, labels[i], c.x, ly + 2.0, 7.2, { 0.17, 0.17, 0.18 }, kCenter, true,
                 "DejaVu Sans Condensed", 72.0);
            ticks(cr, c.x, c.y, KNOB_R, { 0.16, 0.16, 0.17 }, 11, 0.75);
        }

        // INPUT captions and legends
        text(cr, "INPUT", IN_X - 24.0, IN_Y + 2.6, 6.4, { 0.17, 0.17, 0.18 }, kRight, true,
             "DejaVu Sans Condensed", 44.0);
        static const char* const in_leg[3] = { "A", "M", "S" };
        for (int i = 0; i < 3; ++i)
            text(cr, in_leg[i], IN_X + (i - 1) * 10.0, IN_Y + 13.0, 5.6,
                 { 0.20, 0.20, 0.21 }, kCenter, true, "DejaVu Sans", 10.0);

        // footswitch
        footswitch(cr, FOOT_X, FOOT_Y);

        // room light from above and a vignette at the edges
        cairo_new_path(cr);
        cairo_rectangle(cr, 0, 0, W, H);
        cairo_pattern_t* vg = cairo_pattern_create_radial(W * 0.5, H * 0.38, 40.0,
                                                          W * 0.5, H * 0.38, H * 0.78);
        cairo_pattern_add_color_stop_rgba(vg, 0.0, 1.0, 0.96, 0.90, 0.050);
        cairo_pattern_add_color_stop_rgba(vg, 1.0, 0.0, 0.0, 0.0, 0.30);
        cairo_set_source(cr, vg);
        cairo_fill(cr);
        cairo_pattern_destroy(vg);

        cairo_restore(cr);
        cairo_new_path(cr);
        rounded_rect(cr, 1.5, 1.5, W - 3, H - 3, 9, 9, 9, 9);
        set(cr, { 0.55, 0.55, 0.58 }, 0.30);
        cairo_set_line_width(cr, 0.8);
        cairo_stroke(cr);
    }

    if (layers & kLayerKnobs)
        for (int i = 0; i < 6; ++i) {
            const Control& c = kControls[i];
            knob(cr, c.x, c.y, c.r, norm(s, c.param));
        }

    if (layers & kLayerSwitch)
        slide_switch(cr, IN_X, IN_Y, int(s.value[P_INPUT] + 0.5f));

    if (layers & kLayerLamp)
        lamp(cr, LED_X, LED_Y, s.value[P_BYPASS] < 0.5f);

    if (layers & kLayerNames) {
        for (int i = 0; i < 2; ++i) {
            const Tag& t = kTags[i];
            if (s.fileName[i] == nullptr || s.fileName[i][0] == '\0')
                continue;
            // repaint the tag's text zone and print the file name
            cairo_save(cr);
            cairo_new_path(cr);
            cairo_rectangle(cr, t.x - t.w / 2 + 38.0, t.y - t.h / 2 + 1.5,
                            t.w - 42.0, t.h - 3.0);
            cairo_set_source_rgba(cr, 0.72, 0.62, 0.39, 0.98);
            cairo_fill(cr);
            cairo_restore(cr);
            text(cr, s.fileName[i], t.x - t.w / 2 + 40.0, t.y + 2.8, 5.8,
                 { 0.16, 0.11, 0.04 }, kLeft, false, "DejaVu Sans Mono", t.w - 46.0);
        }
    }
}

} // namespace cz_art
