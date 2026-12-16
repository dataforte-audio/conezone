/*
 * Cone Zone - scalable cairo UI (DPF).
 *
 * The pedal is drawn by Artwork.hpp in a fixed design space and scaled to
 * the window, keeping the aspect ratio. Interaction is mapped through the
 * artwork's control table:
 *   knobs        drag up/down (Shift: fine), mouse wheel, double-click
 *                resets to the default
 *   BLEND slider click or drag horizontally (Shift: fine), mouse wheel
 *   IR tags      click opens the host's file dialog for that slot
 *   footswitch   click toggles bypass
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "DistrhoUI.hpp"
#include "Artwork.hpp"
#include "Presets.hpp"

#include <algorithm>
#include <cstring>
#include <string>

START_NAMESPACE_DISTRHO

using DGL_NAMESPACE::CairoGraphicsContext;

static_assert(static_cast<int>(cz_art::P_COUNT) == static_cast<int>(kParamCount),
              "artwork and plugin parameter lists differ");

class UIConeZone : public UI
{
public:
    UIConeZone()
        : UI(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT)
    {
        const double s = getScaleFactor();
        if (s != 1.0)
            setSize(static_cast<uint>(cz_art::W * s), static_cast<uint>(cz_art::H * s));
        setGeometryConstraints(static_cast<uint>(cz_art::W * 0.5 * s),
                               static_cast<uint>(cz_art::H * 0.5 * s), true, false);

        for (int i = 0; i < cz_art::P_COUNT; ++i)
            fDefaults[i] = fState.value[i];
    }

protected:
    // ---- host -> UI ------------------------------------------------
    void parameterChanged(const uint32_t index, const float value) override
    {
        if (index < static_cast<uint32_t>(cz_art::P_COUNT)) {
            fState.value[index] = value;
            repaint();
        }
    }

    // LV2 UI programs (and the VST3/CLAP equivalents): the host has already
    // loaded the program on the plugin side.
    void programLoaded(const uint32_t index) override
    {
        if (index >= preset_data::kCount)
            return;
        for (uint32_t i = 0; i < static_cast<uint32_t>(cz_art::P_COUNT); ++i)
            fState.value[i] = preset_data::kEntries[index].value[i];
        repaint();
    }

    // the host reports the IR file parameters (at startup, after a file
    // selection and after a pedalboard load)
    void stateChanged(const char* const key, const char* const value) override
    {
        int slot = -1;
        if (std::strcmp(key, "ir_a") == 0)
            slot = 0;
        else if (std::strcmp(key, "ir_b") == 0)
            slot = 1;
        if (slot < 0)
            return;

        if (value == nullptr || value[0] == '\0') {
            fName[slot].clear();
        } else {
            const char* slash = std::strrchr(value, '/');
#ifdef _WIN32
            const char* const bslash = std::strrchr(value, '\\');
            if (bslash != nullptr && (slash == nullptr || bslash > slash))
                slash = bslash;
#endif
            fName[slot] = slash != nullptr ? slash + 1 : value;
            // the tag is narrow: show the name without the extension
            const size_t dot = fName[slot].rfind('.');
            if (dot != std::string::npos && dot > 0)
                fName[slot].erase(dot);
        }
        fState.fileName[slot] = fName[slot].empty() ? nullptr : fName[slot].c_str();
        repaint();
    }

    // ---- drawing ---------------------------------------------------
    void onCairoDisplay(const CairoGraphicsContext& context) override
    {
        cairo_t* const cr = context.handle;
        updateTransform();

        cairo_set_source_rgb(cr, 0.12, 0.12, 0.13);
        cairo_paint(cr);

        cairo_save(cr);
        cairo_translate(cr, fOffX, fOffY);
        cairo_scale(cr, fScale, fScale);
        cz_art::draw(cr, fState);
        cairo_restore(cr);
    }

    // ---- interaction -----------------------------------------------
    bool onMouse(const MouseEvent& ev) override
    {
        if (ev.button != 1)
            return false;

        if (!ev.press) {
            if (fDragging >= 0) {
                editParameter(fDragging, false);
                fDragging = -1;
                return true;
            }
            return false;
        }

        // IR tags first: they are not parameters
        if (const cz_art::Tag* const t = tagAt(ev.pos.getX(), ev.pos.getY())) {
            requestStateFile(t->key);
            return true;
        }

        const cz_art::Control* c = hit(ev.pos.getX(), ev.pos.getY());
        if (c == nullptr)
            return false;

        if (c->kind == cz_art::kSlider) {
            fDragging = c->param;
            fDragY = 0.0;
            fDragValue = fState.value[c->param];
            editParameter(c->param, true);
            setSliderValue(*c, ev.pos.getX(), ev.mod & kModifierShift);
            return true;
        }

        if (c->kind == cz_art::kKnob) {
            const bool dbl = c->param == fLastClickParam && ev.time - fLastClickTime < 350;
            fLastClickParam = c->param;
            fLastClickTime = ev.time;
            if (dbl) {
                setValue(c->param, fDefaults[c->param], true);
                return true;
            }
            fDragging = c->param;
            fDragY = ev.pos.getY();
            fDragValue = fState.value[c->param];
            editParameter(c->param, true);
            return true;
        }

        // footswitch
        setValue(c->param, fState.value[c->param] > 0.5f ? 0.0f : 1.0f, true);
        return true;
    }

    bool onMotion(const MotionEvent& ev) override
    {
        if (fDragging < 0)
            return false;
        const cz_art::Control* c = control(fDragging);
        if (c->kind == cz_art::kSlider) {
            setSliderValue(*c, ev.pos.getX(), ev.mod & kModifierShift);
            return true;
        }
        const double span = c->max - c->min;
        double pixelsPerTravel = 200.0 * fScale;
        if (ev.mod & kModifierShift)
            pixelsPerTravel *= 10.0;
        const double dv = (fDragY - ev.pos.getY()) / pixelsPerTravel * span;
        setValue(fDragging, static_cast<float>(fDragValue + dv), false);
        return true;
    }

    bool onScroll(const ScrollEvent& ev) override
    {
        const cz_art::Control* c = hit(ev.pos.getX(), ev.pos.getY());
        if (c == nullptr || (c->kind != cz_art::kKnob && c->kind != cz_art::kSlider))
            return false;
        const double step = (c->max - c->min) / ((ev.mod & kModifierShift) ? 500.0 : 50.0);
        setValue(c->param, static_cast<float>(fState.value[c->param] + ev.delta.getY() * step), true);
        return true;
    }

private:
    cz_art::State fState;
    float fDefaults[cz_art::P_COUNT];
    std::string fName[2];
    double fScale = 1.0, fOffX = 0.0, fOffY = 0.0;
    int fDragging = -1;
    double fDragY = 0.0;
    double fDragValue = 0.0;
    int fLastClickParam = -1;
    uint fLastClickTime = 0;

    void updateTransform()
    {
        const double w = getWidth(), h = getHeight();
        fScale = std::min(w / cz_art::W, h / cz_art::H);
        fOffX = (w - cz_art::W * fScale) / 2.0;
        fOffY = (h - cz_art::H * fScale) / 2.0;
    }

    static const cz_art::Control* control(const int param)
    {
        for (const cz_art::Control& c : cz_art::kControls)
            if (c.param == param)
                return &c;
        return nullptr;
    }

    void toDesign(const double px, const double py, double& x, double& y)
    {
        updateTransform();
        x = (px - fOffX) / fScale;
        y = (py - fOffY) / fScale;
    }

    const cz_art::Control* hit(const double px, const double py)
    {
        double x, y;
        toDesign(px, py, x, y);
        for (const cz_art::Control& c : cz_art::kControls) {
            if (c.kind == cz_art::kSlider) {
                if (std::abs(x - c.x) <= c.w / 2 && std::abs(y - c.y) <= c.h / 2)
                    return &c;
            } else {
                const double dx = x - c.x, dy = y - c.y;
                if (dx * dx + dy * dy <= c.r * c.r)
                    return &c;
            }
        }
        return nullptr;
    }

    // the slider's value follows the pointer across its travel
    void setSliderValue(const cz_art::Control& c, const double px, const bool fine)
    {
        double x, y;
        toDesign(px, 0.0, x, y);
        double norm = (x - (c.x - cz_art::SLIDER_TRACK_W / 2)) / cz_art::SLIDER_TRACK_W;
        if (fine) {
            // Shift: nudge from the current value instead of jumping
            const double cur = (fState.value[c.param] - c.min) / (c.max - c.min);
            norm = cur + (norm - cur) * 0.2;
        }
        norm = std::max(0.0, std::min(1.0, norm));
        setValue(c.param, static_cast<float>(c.min + norm * (c.max - c.min)), true);
    }

    const cz_art::Tag* tagAt(const double px, const double py)
    {
        double x, y;
        toDesign(px, py, x, y);
        for (const cz_art::Tag& t : cz_art::kTags)
            if (std::abs(x - t.x) <= t.w / 2 && std::abs(y - t.y) <= t.h / 2)
                return &t;
        return nullptr;
    }

    // set locally, notify the host (wrapping in a gesture when needed)
    void setValue(const int param, float value, const bool gesture)
    {
        const cz_art::Control* c = control(param);
        value = std::max(static_cast<float>(c->min), std::min(static_cast<float>(c->max), value));
        if (c->kind != cz_art::kKnob && c->kind != cz_art::kSlider)
            value = value > 0.5f ? 1.0f : 0.0f;
        if (gesture)
            editParameter(param, true);
        fState.value[param] = value;
        setParameterValue(param, value);
        if (gesture)
            editParameter(param, false);
        repaint();
    }

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(UIConeZone)
};

UI* createUI()
{
    return new UIConeZone();
}

END_NAMESPACE_DISTRHO
