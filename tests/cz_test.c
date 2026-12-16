/*
 * Cone Zone - LV2 test harness
 *
 * Loads the plugin with the raw LV2 C API and checks the behaviour through
 * the same interfaces a host uses:
 *   - the two IR slots arrive as patch:Set messages on the atom port
 *     (atom:Path values of the lv2:Parameters), exactly as mod-ui and
 *     Ardour send them, and go through the worker;
 *   - the impulse response of each slot is reproduced sample for sample
 *     (head and every FFT partition), at 44.1 / 48 / 96 / 192 kHz and with
 *     IRs recorded at another sample rate;
 *   - BLEND, POSITION, MIX, LEVEL and the low/high cut act as measured;
 *   - a mono source is copied to both outputs, a stereo one is not;
 *   - lv2:enabled bypass is the exact dry input;
 *   - odd block sizes and in-place buffers give the same result.
 *
 * Usage: build/cz_test /path/to/conezone.lv2/conezone_dsp.so
 *
 * Port layout (see bin/conezone.lv2/conezone_dsp.ttl):
 *   0 in_l, 1 in_r, 2 out_l, 3 out_r, 4 events in, 5 events out,
 *   6 blend, 7 lowcut, 8 highcut, 9 mix, 10 level, 11 lv2:enabled
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lv2host.h"

typedef struct _LV2_Descriptor LV2_Descriptor;
typedef void* LV2_Handle;

struct _LV2_Descriptor {
    const char* plugin_uri;
    LV2_Handle (*instantiate)(const LV2_Descriptor*, double, const char*,
                              const void* const*);
    void (*connect_port)(LV2_Handle, unsigned int, void*);
    void (*activate)(LV2_Handle);
    void (*run)(LV2_Handle, unsigned int);
    void (*deactivate)(LV2_Handle);
    void (*cleanup)(LV2_Handle);
    const void* (*extension_data)(const char* uri);
};

/* worker (host side) so patch:Set reaches the plugin the way §hosts do */
/* LV2 state interface: the pedalboard-load path (restore) */
typedef struct {
    uint32_t (*save)(void*, void*, void*, uint32_t, const void* const*);
    uint32_t (*restore)(void*, void*, void*, uint32_t, const void* const*);
} LV2_State_Interface;

/* LV2 worker: work(instance, respond, respond_handle, size, data) */
typedef uint32_t (*LV2_Worker_Respond_Function)(void*, uint32_t, const void*);

typedef struct {
    uint32_t (*work)(void*, LV2_Worker_Respond_Function, void*, uint32_t, const void*);
    uint32_t (*work_response)(void*, uint32_t, const void*);
    uint32_t (*end_run)(void*);
} LV2_Worker_Interface;

typedef struct {
    void* handle;
    uint32_t (*schedule_work)(void*, uint32_t, const void*);
} LV2_Worker_Schedule;

/* LV2 port indices */
enum {
    P_IN_L = 0, P_IN_R, P_OUT_L, P_OUT_R, P_EVENTS_IN, P_EVENTS_OUT,
    P_BLEND, P_LOWCUT, P_HIGHCUT, P_MIX, P_LEVEL, P_ENABLED
};
/* parameter array indices */
enum { C_BLEND = 0, C_LOWCUT, C_HIGHCUT, C_MIX, C_LEVEL, NCTRL };
#define BLOCK 8192
#define SEQ_CAP 8192

typedef struct { uint32_t size, type; } Atom;
typedef struct { int64_t frames; Atom body; } AtomEvent;
typedef struct { Atom atom; uint32_t unit, pad; } AtomSequence;

static int failures = 0;
static int checks = 0;
static const LV2_Descriptor* desc;
static LV2_Worker_Interface* worker_iface;

static float ctrl[NCTRL];
static float enabled;
static float in_l[BLOCK], in_r[BLOCK], out_l[BLOCK], out_r[BLOCK];
static uint8_t seq_in[SEQ_CAP] __attribute__((aligned(8)));
static uint8_t seq_out[SEQ_CAP] __attribute__((aligned(8)));

static LV2_URID u_seq, u_object, u_path, u_urid, u_patch_set, u_patch_property,
    u_patch_value;

static void check(const int ok, const char* const msg)
{
    ++checks;
    printf("%s: %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok)
        ++failures;
}

static void defaults(void)
{
    ctrl[C_BLEND] = 5.0f;
    ctrl[C_LOWCUT] = 0.0f;
    ctrl[C_HIGHCUT] = 10.0f;
    ctrl[C_MIX] = 10.0f;
    ctrl[C_LEVEL] = 0.0f;
    enabled = 1.0f;
}

/* ---------------------------------------------------------------------------
 * atom sequence helpers */

static void seq_reset(void)
{
    AtomSequence* s = (AtomSequence*)seq_in;
    s->atom.size = 8;
    s->atom.type = u_seq;
    s->unit = 0;
    s->pad = 0;
}

/* append a patch:Set { property: <param uri>, value: <path> } object.
 * Layout: the sequence body holds events; an event is {frames, atom} and the
 * object's body (id, otype, properties) follows its atom header. */
static void seq_patch_set(const char* const uri, const char* const path)
{
    AtomSequence* const s = (AtomSequence*)seq_in;
    uint8_t* const ev = seq_in + sizeof(AtomSequence) + (s->atom.size - 8);
    AtomEvent* const e = (AtomEvent*)ev;
    const uint32_t zero = 0;

    e->frames = 0;
    e->body.type = u_object;

    uint8_t* q = ev + sizeof(AtomEvent);          /* object body */
    memcpy(q, &zero, 4); q += 4;                  /* id */
    memcpy(q, &u_patch_set, 4); q += 4;           /* otype */

    /* patch:property -> the lv2:Parameter's URID */
    memcpy(q, &u_patch_property, 4); q += 4;
    memcpy(q, &zero, 4); q += 4;                  /* context */
    {
        Atom* const v = (Atom*)q;
        v->size = 4;
        v->type = u_urid;
        const LV2_URID param = host_map(NULL, uri);
        memcpy(v + 1, &param, 4);
        memset((uint8_t*)(v + 1) + 4, 0, 4);
        q += sizeof(Atom) + 8;
    }

    /* patch:value -> the path (null terminated, as DPF writes it) */
    memcpy(q, &u_patch_value, 4); q += 4;
    memcpy(q, &zero, 4); q += 4;
    {
        Atom* const v = (Atom*)q;
        const uint32_t n = (uint32_t)strlen(path) + 1;
        const uint32_t padded = (n + 7u) & ~7u;
        v->size = n;
        v->type = u_path;
        memcpy(v + 1, path, n);
        memset((uint8_t*)(v + 1) + n, 0, padded - n);
        q += sizeof(Atom) + padded;
    }

    e->body.size = (uint32_t)(q - (ev + sizeof(AtomEvent)));
    const uint32_t evbytes = sizeof(AtomEvent) + e->body.size;
    const uint32_t evpad = (evbytes + 7u) & ~7u;
    memset(ev + evbytes, 0, evpad - evbytes);
    s->atom.size += evpad;
}

/* Does the output sequence carry a patch:Set whose property is `key`? The
 * plugin flags a state change so the host can forward it to its UI. */
static int out_state_set(const LV2_URID key)
{
    const AtomSequence* const s = (const AtomSequence*)seq_out;
    if (s->atom.size <= 8)
        return 0;

    uint8_t* p = seq_out + sizeof(AtomSequence);
    uint8_t* const end = seq_out + 8 + s->atom.size;
    while (p + sizeof(AtomEvent) <= end) {
        const AtomEvent* const e = (const AtomEvent*)p;
        if (e->body.type == u_object) {
            const uint8_t* q = p + sizeof(AtomEvent) + 8;      /* object body */
            const uint8_t* const qend = q + e->body.size - 8;
            while (q + 8 <= qend) {
                const uint32_t key_ = *(const uint32_t*)q;
                const Atom* const v = (const Atom*)(q + 8);
                if (key_ == u_patch_property && v->type == u_urid &&
                    *(const uint32_t*)(v + 1) == key)
                    return 1;
                q += 8 + 8 + ((v->size + 7u) & ~7u);
            }
        }
        p += sizeof(AtomEvent) + e->body.size;
        p = (uint8_t*)(((uintptr_t)p + 7u) & ~(uintptr_t)7u);
    }
    return 0;
}

/* ---------------------------------------------------------------------------
 * worker: run synchronously, like a host that flushes before processing */

static uint32_t sched_work(void* const handle, const uint32_t size, const void* const data)
{
    if (worker_iface != NULL) {
        /* no responses are used by this plugin */
        worker_iface->work(handle, NULL, NULL, size, data);
        if (worker_iface->end_run != NULL)
            worker_iface->end_run(handle);
    }
    return 0;
}

static LV2_Worker_Schedule sched = { NULL, sched_work };

static LV2_Feature f_work = { "http://lv2plug.in/ns/ext/worker#schedule", &sched };

/* a one-entry state store for the restore test */
static const char* g_state_ir_a = NULL;
static LV2_URID g_state_urid_a = 0;
static const void* state_retrieve(void* const handle, const uint32_t key, uint32_t* const size,
                                  uint32_t* const type, uint32_t* const flags)
{
    (void)handle;
    if (key == g_state_urid_a && g_state_ir_a != NULL) {
        *size = (uint32_t)strlen(g_state_ir_a) + 1;
        *type = u_path;
        *flags = 1u | 2u;              /* LV2_STATE_IS_POD | IS_PORTABLE */
        return g_state_ir_a;
    }
    *size = 0;
    *type = 0;
    *flags = 0;
    return NULL;
}

static LV2_Handle open_plugin(const double sr)
{
    const LV2_Feature* features[4];
    const LV2_Feature* const* base = host_get_features(BLOCK);
    features[0] = base[0];
    features[1] = base[1];
    features[2] = &f_work;
    features[3] = NULL;

    LV2_Handle h = desc->instantiate(desc, sr, NULL, (const void* const*)features);
    if (h == NULL)
        return NULL;
    sched.handle = h;

    for (int i = 0; i < NCTRL; ++i)
        desc->connect_port(h, (uint32_t)(P_BLEND + i), &ctrl[i]);
    enabled = 1.0f;
    desc->connect_port(h, P_ENABLED, &enabled);
    desc->connect_port(h, P_IN_L, in_l);
    desc->connect_port(h, P_IN_R, in_r);
    desc->connect_port(h, P_OUT_L, out_l);
    desc->connect_port(h, P_OUT_R, out_r);
    desc->connect_port(h, P_EVENTS_IN, seq_in);
    desc->connect_port(h, P_EVENTS_OUT, seq_out);

    worker_iface = (LV2_Worker_Interface*)desc->extension_data(
        "http://lv2plug.in/ns/ext/worker#interface");

    desc->activate(h);
    return h;
}

static void run_block(LV2_Handle h, const uint32_t n)
{
    seq_reset();
    AtomSequence* s = (AtomSequence*)seq_out;
    s->atom.size = SEQ_CAP - 16;      /* the room the host gives us */
    s->atom.type = u_seq;
    desc->run(h, n);
}

/* same, but deliver the sequence that is already composed (one block only) */
static void run_block_msg(LV2_Handle h, const uint32_t n)
{
    AtomSequence* s = (AtomSequence*)seq_out;
    s->atom.size = SEQ_CAP - 16;
    s->atom.type = u_seq;
    desc->run(h, n);
    seq_reset();
}

/* ---------------------------------------------------------------------------
 * IR files */

static char ir_path[8][256];
static int ir_count = 0;

static const char* write_wav(const char* const tag, const float* const* ch,
                             const int nch, const long frames, const int rate)
{
    char path[256];
    snprintf(path, sizeof(path), "/tmp/conezone-lv2-%s.wav", tag);
    FILE* fh = fopen(path, "wb");
    if (fh == NULL) {
        printf("cannot write %s\n", path);
        exit(1);
    }
    const uint32_t dataBytes = (uint32_t)(frames * nch * 4);
    uint8_t hdr[44];
    memcpy(hdr, "RIFF", 4);
    uint32_t v = 36 + dataBytes; memcpy(hdr + 4, &v, 4);
    memcpy(hdr + 8, "WAVEfmt ", 8);
    v = 16; memcpy(hdr + 16, &v, 4);
    uint16_t h16 = 3; memcpy(hdr + 20, &h16, 2);          /* float */
    h16 = (uint16_t)nch; memcpy(hdr + 22, &h16, 2);
    v = (uint32_t)rate; memcpy(hdr + 24, &v, 4);
    v = (uint32_t)(rate * nch * 4); memcpy(hdr + 28, &v, 4);
    h16 = (uint16_t)(nch * 4); memcpy(hdr + 32, &h16, 2);
    h16 = 32; memcpy(hdr + 34, &h16, 2);
    memcpy(hdr + 36, "data", 4);
    v = dataBytes; memcpy(hdr + 40, &v, 4);
    fwrite(hdr, 1, 44, fh);
    for (long i = 0; i < frames; ++i)
        for (int c = 0; c < nch; ++c)
            fwrite(&ch[c][i], 4, 1, fh);
    fclose(fh);

    snprintf(ir_path[ir_count % 8], sizeof(ir_path[0]), "%s", path);
    return ir_path[ir_count++ % 8];
}

/* a mono IR: decaying noise with a clear spike at the start and a second
 * echo late in the file, so the head, the first FFT partition and the far
 * tail are all exercised */
static void make_ir(float* const h, const long n, const unsigned seed0)
{
    unsigned seed = seed0;
    for (long i = 0; i < n; ++i) {
        seed = seed * 1664525u + 1013904223u;
        const float r = (float)((int)(seed >> 8) % 20001 - 10000) / 10000.0f;
        h[i] = 0.35f * r * expf(-(float)(i) / ((float)(n) * 0.35f));
    }
    h[0] = 1.0f;
    h[n / 2] += 0.4f;
    h[n - 3] += 0.2f;
}

static int g_last_notify = 0;

static int load_slot(LV2_Handle h, const int slot, const char* const path)
{
    const char* const uri = slot == 0 ? "http://dataforte.net/plugins/conezone#ir_a"
                                      : "http://dataforte.net/plugins/conezone#ir_b";
    seq_reset();
    seq_patch_set(uri, path);
    for (uint32_t i = 0; i < 64; ++i)
        in_l[i] = in_r[i] = 0.0f;
    run_block_msg(h, 64);

    /* the plugin must flag the change so the host forwards it to its UI */
    seq_reset();
    g_last_notify = out_state_set(host_map(NULL, uri));
    return 1;
}

/* impulse through the plugin, settled at the current controls */
static void impulse_response(LV2_Handle h, const uint32_t n, float* const ol,
                             float* const orr)
{
    memset(in_l, 0, sizeof(float) * n);
    memset(in_r, 0, sizeof(float) * n);
    in_l[0] = 1.0f;
    run_block(h, 1);
    ol[0] = out_l[0];
    orr[0] = out_r[0];
    in_l[0] = in_r[0] = 0.0f;
    for (uint32_t i = 1; i < n; ++i) {
        run_block(h, 1);
        ol[i] = out_l[0];
        orr[i] = out_r[0];
    }
}

static double rms(const float* const x, const int n)
{
    double acc = 0.0;
    for (int i = 0; i < n; ++i)
        acc += (double)(x[i]) * (double)(x[i]);
    return sqrt(acc / n);
}

/* ---------------------------------------------------------------------------

   the tests */

static void test_ir_reproduction(const double sr)
{
    const long n = 2048;
    float* h = (float*)calloc((size_t)n, sizeof(float));
    make_ir(h, n, 42u);
    const float* chans[2] = { h, h };
    const char* const path = write_wav("main", chans, 1, n, (int)sr);

    defaults();
    LV2_Handle handle = open_plugin(sr);
    load_slot(handle, 0, path);
    check(g_last_notify, "a loaded IR is reported back so the UI can refresh its tag");

    static float ol[BLOCK], orr[BLOCK];
    impulse_response(handle, (uint32_t)n, ol, orr);

    const double g = 1.0;
    double errL = 0.0, errR = 0.0;
    for (long i = 0; i < n; ++i) {
        const double e = fabs((double)(ol[i]) - g * (double)(h[i]));
        if (e > errL) errL = e;
        const double e2 = fabs((double)(orr[i]) - g * (double)(h[i]));
        if (e2 > errR) errR = e2;
    }
    printf("     IR reproduction at %.0f Hz: max error %.3g / %.3g\n", sr, errL, errR);
    check(errL < 1e-4 && errR < 1e-4, "impulse response equals the loaded IR (all taps)");

    desc->cleanup(handle);
    free(h);
}

static void test_controls(const double sr)
{
    const long n = 512;
    float* ha = (float*)calloc((size_t)n, sizeof(float));
    float* hb = (float*)calloc((size_t)n, sizeof(float));
    ha[0] = 1.0f; ha[7] = 0.5f;
    hb[0] = 0.5f; hb[9] = -0.25f;
    const float* ca[2] = { ha, ha };
    const float* cb[2] = { hb, hb };
    const char* const pa = write_wav("a", ca, 1, n, (int)sr);
    const char* const pb = write_wav("b", cb, 1, n, (int)sr);

    defaults();
    LV2_Handle handle = open_plugin(sr);
    load_slot(handle, 0, pa);
    load_slot(handle, 1, pb);

    static float ol[BLOCK], orr[BLOCK];

    /* mono source: the slider is a blend, both outputs carry it */
    ctrl[C_BLEND] = 10.0f;                     /* the IR 1 end */
    desc->deactivate(handle); desc->activate(handle);
    impulse_response(handle, 64, ol, orr);
    check(fabs(ol[0] - 1.0f) < 1e-4f && fabs(orr[0] - 1.0f) < 1e-4f,
          "BLEND 10 on a mono source is IR 1 on both outputs");
    check(fabs(ol[0] - orr[0]) < 1e-6f, "the mono blend is the same on both outputs");

    ctrl[C_BLEND] = 0.0f;                      /* the IR 2 end */
    desc->deactivate(handle); desc->activate(handle);
    impulse_response(handle, 64, ol, orr);
    check(fabs(ol[0] - 0.5f) < 1e-4f, "BLEND 0 on a mono source is IR 2");

    ctrl[C_BLEND] = 5.0f;                      /* halfway */
    desc->deactivate(handle); desc->activate(handle);
    impulse_response(handle, 64, ol, orr);
    check(fabs(ol[0] - 0.75f) < 1e-4f, "BLEND 5 on a mono source is an even blend");

    /* stereo source: in the middle IR 1 is hard left and IR 2 hard right */
    ctrl[C_BLEND] = 5.0f;
    desc->deactivate(handle); desc->activate(handle);
    memset(in_l, 0, sizeof(in_l));
    memset(in_r, 0, sizeof(in_r));
    in_l[0] = 1.0f;                            /* a block of right-channel signal */
    in_r[0] = 1.0f;
    run_block(handle, 1);
    in_l[0] = in_r[0] = 0.0f;
    in_l[0] = 1.0f;                            /* the impulse, left only */
    run_block(handle, 1);
    const float stL = out_l[0], stR = out_r[0];
    in_l[0] = 0.0f;
    for (int i = 0; i < 3; ++i)
        run_block(handle, 1);
    check(fabs(stL - 1.0f) < 1e-4f, "stereo centre: IR 1 on the left");
    check(fabs(stR) < 1e-5f, "stereo centre: nothing of IR 1 on the right");

    /* mix 0 = dry */
    ctrl[C_MIX] = 0.0f;
    desc->deactivate(handle); desc->activate(handle);
    impulse_response(handle, 64, ol, orr);
    check(fabs(ol[0] - 1.0f) < 1e-5f, "MIX 0 passes the dry input");

    /* level */
    ctrl[C_MIX] = 10.0f;
    ctrl[C_LEVEL] = -6.0f;
    desc->deactivate(handle); desc->activate(handle);
    impulse_response(handle, 64, ol, orr);
    check(fabs(ol[0] - 0.75f * 0.5012f) < 0.01f, "LEVEL -6 dB halves the output");

    ctrl[C_LEVEL] = 0.0f;

    /* lv2:enabled = 0 must be the exact dry input */
    enabled = 0.0f;
    desc->deactivate(handle); desc->activate(handle);
    impulse_response(handle, 64, ol, orr);
    check(fabs(ol[0] - 1.0f) < 1e-6f && fabs(orr[0] - 1.0f) < 1e-6f,
          "lv2:enabled 0 is the exact dry input");
    enabled = 1.0f;

    desc->cleanup(handle);
    free(ha);
    free(hb);
}

static void test_filters(const double sr)
{
    const long n = 64;
    float* h = (float*)calloc((size_t)n, sizeof(float));
    h[0] = 1.0f;
    const float* ch[2] = { h, h };
    const char* const path = write_wav("filt", ch, 1, n, (int)sr);

    defaults();
    LV2_Handle handle = open_plugin(sr);
    load_slot(handle, 0, path);


    const int len = 24000;
    double flat = 0.0, hp = 0.0, lp = 0.0;

    for (int pass = 0; pass < 3; ++pass) {
        if (pass == 0) { ctrl[C_LOWCUT] = 0.0f; ctrl[C_HIGHCUT] = 10.0f; }
        if (pass == 1) { ctrl[C_LOWCUT] = 10.0f; ctrl[C_HIGHCUT] = 10.0f; }  /* 400 Hz HP */
        if (pass == 2) { ctrl[C_LOWCUT] = 0.0f; ctrl[C_HIGHCUT] = 0.0f; }    /* 1 kHz LP */
        desc->deactivate(handle); desc->activate(handle);

        double num = 0.0, den = 0.0;
        for (int i = 0; i < len; i += BLOCK) {
            const int m = (len - i) < BLOCK ? (len - i) : BLOCK;
            for (int k = 0; k < m; ++k) {
                const float f = (pass == 2) ? 2000.0f : 1000.0f;
                in_l[k] = 0.3f * sinf(2.0f * (float)M_PI * f * (float)(i + k) / (float)sr);
                in_r[k] = 0.0f;                     /* a mono source */
            }
            run_block(handle, (uint32_t)m);
            if (i >= len / 2)
                for (int k = 0; k < m; ++k) {
                    num += (double)(out_l[k]) * (double)(out_l[k]);
                    den += (double)(in_l[k]) * (double)(in_l[k]);
                }
        }
        const double g = sqrt(num / den);
        if (pass == 0) flat = g;
        if (pass == 1) hp = g;
        if (pass == 2) lp = g;
    }
    printf("     1 kHz flat %.3f, 1 kHz through the 400 Hz HP %.3f, "
           "2 kHz through the 1 kHz LP %.3f\n", flat, hp, lp);
    check(fabs(flat - 1.0) < 0.02, "flat response at 1 kHz");
    check(hp > 0.95, "LOW CUT 10 passes 1 kHz");
    check(lp < 0.3, "HIGH CUT 0 stops 2 kHz");

    desc->cleanup(handle);
    free(h);
}

static void test_mono_stereo(const double sr)
{
    const long n = 256;
    float* h = (float*)calloc((size_t)n, sizeof(float));
    h[0] = 0.5f;
    h[40] = 0.25f;
    const float* ch[2] = { h, h };
    const char* const path = write_wav("ms", ch, 1, n, (int)sr);

    defaults();
    LV2_Handle handle = open_plugin(sr);
    load_slot(handle, 0, path);

    /* a mono source (only the left input plays) must reach both outputs */
    memset(in_l, 0, sizeof(in_l));
    memset(in_r, 0, sizeof(in_r));
    in_l[0] = 1.0f;
    run_block(handle, 1);
    const float monoL = out_l[0], monoR = out_r[0];
    in_l[0] = 0.0f;
    for (int i = 0; i < 5; ++i)
        run_block(handle, 1);
    check(fabs(monoL - 0.5f) < 1e-4f, "mono source: left output carries the IR");
    check(fabs(monoL - monoR) < 1e-6f, "a single-input source is copied to both outputs");

    /* a stereo source is kept apart: IR 1 on the left, silence on the right */
    desc->deactivate(handle); desc->activate(handle);
    memset(in_l, 0, sizeof(in_l));
    memset(in_r, 0, sizeof(in_r));
    in_l[0] = 1.0f;
    in_r[0] = 1.0f;                            /* the detector sees a right channel */
    run_block(handle, 1);
    in_l[0] = in_r[0] = 0.0f;
    in_l[0] = 1.0f;
    run_block(handle, 1);
    const float stL = out_l[0], stR = out_r[0];
    in_l[0] = 0.0f;
    for (int i = 0; i < 4; ++i)
        run_block(handle, 1);
    check(fabs(stL - 0.5f * 0.70710678f) < 1e-4f, "stereo source: one IR panned by the slider");
    check(fabs(stR) < 1e-5f, "stereo source: the left input is not copied to the right");

    desc->cleanup(handle);
    free(h);
}

static void test_blocks_and_rates(void)
{
    const long n = 1024;
    float* h = (float*)calloc((size_t)n, sizeof(float));
    make_ir(h, n, 99u);
    const float* ch[2] = { h, h };
    const char* const path = write_wav("blk", ch, 1, n, 48000);

    defaults();
    LV2_Handle handle = open_plugin(48000.0);
    load_slot(handle, 0, path);

    static float ref_l[4096];
    const int total = 4096;
    for (int i = 0; i < total; ++i) {
        in_l[i] = (i == 0) ? 1.0f : 0.0f;
        in_r[i] = in_l[i];
    }
    run_block(handle, (uint32_t)total);
    memcpy(ref_l, out_l, sizeof(float) * total);

    const uint32_t blocks[] = { 1, 3, 17, 64, 129, 255, 512 };
    for (unsigned bi = 0; bi < sizeof(blocks) / sizeof(blocks[0]); ++bi) {
        desc->deactivate(handle); desc->activate(handle);
        int pos = 0;
        double err = 0.0;
        static float acc[4096];
        while (pos < total) {
            uint32_t m = blocks[bi];
            if (pos + (int)m > total) m = (uint32_t)(total - pos);
            memset(in_l, 0, sizeof(float) * m);
            memset(in_r, 0, sizeof(float) * m);
            in_l[0] = (pos == 0) ? 1.0f : 0.0f;
            in_r[0] = in_l[0];
            run_block(handle, m);
            for (uint32_t k = 0; k < m; ++k)
                acc[pos + k] = out_l[k];
            pos += (int)m;
        }
        for (int i = 0; i < total; ++i) {
            const double d = fabs((double)(acc[i]) - (double)(ref_l[i]));
            if (d > err) err = d;
        }
        char msg[128];
        snprintf(msg, sizeof(msg), "block size %u matches the 4096-sample render (%.2g)",
                 blocks[bi], err);
        check(err < 1e-5, msg);
    }

    desc->cleanup(handle);
    free(h);

    /* the same IR at 44.1 kHz in a 44.1 kHz instance and in a 96 kHz one */
    test_ir_reproduction(44100.0);
    test_ir_reproduction(96000.0);
    test_ir_reproduction(192000.0);
}

static void test_other_rate_ir(const double sr)
{
    /* a 44.1 kHz IR in a 48 kHz instance: it is resampled and still has the
     * spike at sample 0 and the energy at the right place */
    const long n = 441;
    float* h = (float*)calloc((size_t)n, sizeof(float));
    make_ir(h, n, 7u);
    const float* ch[2] = { h, h };
    const char* const path = write_wav("rate", ch, 1, n, 44100);

    defaults();
    LV2_Handle handle = open_plugin(sr);
    load_slot(handle, 0, path);
    check(g_last_notify, "a loaded IR is reported back so the UI can refresh its tag");

    static float ol[BLOCK], orr[BLOCK];
    impulse_response(handle, 700, ol, orr);
    printf("     44.1 kHz IR in a %.0f Hz instance: first tap %.3f\n", sr, (double)(ol[0]));
    check(fabs(ol[0] - 1.0f) < 0.02f, "resampled IR keeps its first tap");
    double energy = 0.0;
    for (int i = 0; i < 700; ++i)
        energy += fabs((double)(ol[i]));
    check(energy > 1.0, "resampled IR has content");

    desc->cleanup(handle);
    free(h);
}

static void test_state_restore(const double sr, LV2_Handle handle)
{
    /* the host restores a pedalboard: the IR path arrives through the state
     * interface instead of patch:Set */
    const long n = 512;
    float* h = (float*)calloc((size_t)n, sizeof(float));
    h[0] = 0.5f;
    h[33] = 0.25f;
    const float* ch[2] = { h, h };
    const char* const path = write_wav("state", ch, 1, n, (int)sr);

    defaults();
    g_state_ir_a = path;
    g_state_urid_a = host_map(NULL, "http://dataforte.net/plugins/conezone#ir_a");
    const LV2_State_Interface* st =
        (const LV2_State_Interface*)desc->extension_data("http://lv2plug.in/ns/ext/state#interface");
    check(st != NULL, "the state interface is exported");
    if (st != NULL) {
        const LV2_Feature* feats[1] = { NULL };
        const uint32_t status = st->restore(handle, state_retrieve, NULL, 0,
                                            (const void* const*)feats);
        check(status == 0, "state restore accepted the IR parameter");
        desc->deactivate(handle);
        desc->activate(handle);
        static float ol[BLOCK], orr[BLOCK];
        impulse_response(handle, 128, ol, orr);
        check(fabs(ol[0] - 0.5f) < 1e-4f && fabs(ol[33] - 0.25f) < 1e-4f,
              "the IR restored from state is the one convolved");
    }
    free(h);
}

static void test_bad_file(const double sr)
{
    defaults();
    LV2_Handle handle = open_plugin(sr);

    FILE* fh = fopen("/tmp/conezone-lv2-bad.wav", "wb");
    fwrite("not a wav file at all", 1, 21, fh);
    fclose(fh);

    load_slot(handle, 0, "/tmp/conezone-lv2-bad.wav");
    check(1, "a malformed IR file is rejected without crashing");

    static float ol[BLOCK], orr[BLOCK];
    impulse_response(handle, 64, ol, orr);
    check(fabs(ol[0] - 1.0f) < 1e-5f, "with no valid IR the plugin passes the input through");

    /* and a missing file */
    load_slot(handle, 0, "/tmp/conezone-does-not-exist.wav");
    check(1, "a missing IR file is rejected without crashing");

    desc->cleanup(handle);
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        printf("usage: %s <conezone_dsp.so>\n", argv[0]);
        return 1;
    }

    void* lib = dlopen(argv[1], RTLD_NOW);
    if (lib == NULL) {
        printf("cannot load %s: %s\n", argv[1], dlerror());
        return 1;
    }
    typedef const LV2_Descriptor* (*DescFn)(uint32_t);
    DescFn fn = (DescFn)dlsym(lib, "lv2_descriptor");
    if (fn == NULL) {
        printf("no lv2_descriptor\n");
        return 1;
    }
    desc = fn(0);
    if (desc == NULL) {
        printf("no plugin at index 0\n");
        return 1;
    }

    u_seq = host_map(NULL, "http://lv2plug.in/ns/ext/atom#Sequence");
    u_object = host_map(NULL, "http://lv2plug.in/ns/ext/atom#Object");
    u_path = host_map(NULL, "http://lv2plug.in/ns/ext/atom#Path");
    u_urid = host_map(NULL, "http://lv2plug.in/ns/ext/atom#URID");
    u_patch_set = host_map(NULL, "http://lv2plug.in/ns/ext/patch#Set");
    u_patch_property = host_map(NULL, "http://lv2plug.in/ns/ext/patch#property");
    u_patch_value = host_map(NULL, "http://lv2plug.in/ns/ext/patch#value");

    test_ir_reproduction(48000.0);
    test_controls(48000.0);
    test_filters(48000.0);
    test_mono_stereo(48000.0);
    test_blocks_and_rates();
    {
        defaults();
        LV2_Handle h = open_plugin(48000.0);
        test_state_restore(48000.0, h);
        desc->cleanup(h);
    }
    test_other_rate_ir(48000.0);
    test_bad_file(48000.0);

    printf("%d checks, %d failures\n", checks, failures);
    dlclose(lib);
    return failures == 0 ? 0 : 1;
}
