# Cone Zone

<img src="screenshot.png" alt="Cone Zone" width="320" align="center">

**An impulse-response cabinet loader for Stom-Pi / MOD:** two IR slots that
are blended and placed in the stereo field, a 12 dB/octave low cut and high
cut, a dry/wet mix and an output trim — with a zero-latency, SIMD
partitioned convolution and no bundled impulses, so you load the cabinets
you actually own.

LV2 (with a modgui) · VST3 · CLAP · JACK standalone, built with DPF.
Audio DSP is C++ (no Faust): the engine is framework-neutral and lives in
[`src/`](src), the plugin wrapper in
[`plugins/ConeZone/`](plugins/ConeZone).

* * *

## What it does

| Control | Range | What it is |
| --- | --- | --- |
| **BLEND** | 0 – 10 | 0 = only IR A, 10 = only IR B, 5 = both at equal gain. With one slot empty the blend is normalised, so a single IR always plays at full level. |
| **POSITION** | 0 – 10 | Stereo placement of the pair: 5 centres both, 10 puts A hard left and B hard right, 0 swaps them. Constant-power panning, so a centred mono source sums to unity. |
| **LOW CUT** | 0 – 10 | 12 dB/octave Butterworth high-pass, 20 Hz (0.1) to 400 Hz (10). At 0 the filter is out of the circuit. |
| **HIGH CUT** | 0 – 10 | 12 dB/octave Butterworth low-pass, 1 kHz (0) to 20 kHz (9.85). At 10 the filter is out of the circuit. |
| **MIX** | 0 – 10 | 0 = the dry input, 10 = the cabinet only. |
| **LEVEL** | −24 – +12 dB | Output trim. IRs from different packs sit at different levels; this is what matches them. |
| **INPUT** | A / M / S | AUTO, MONO, STEREO. In AUTO the right input is checked for signal; if it has never carried anything the left input feeds both outputs (see below). |
| **IR A / IR B** | file | Two impulse responses. These are LV2 file parameters (`atom:Path`), so hosts list them as files: mod-ui shows the device's IR folder, the desktop UI opens a file dialog when you click the tag on the face. |
| footswitch | — | Hard bypass, exact dry (10 ms crossfade, the convolution keeps running so the tail is there when you come back). |

## Impulse responses

* **Formats**: RIFF/WAVE, PCM 8/16/24/32-bit and IEEE float 32/64-bit,
  including `WAVE_FORMAT_EXTENSIBLE`. Mono or stereo (a stereo IR keeps its
  own left/right channels; files with more than two channels use the first
  two).
* **Sample rate**: any rate from 8 kHz to 384 kHz. An IR recorded at another
  rate is converted to the host's rate when it is loaded (48-tap
  Blackman-windowed sinc, load-time only), and again if the host changes
  rate.
* **Length**: up to 16384 taps (341 ms at 48 kHz); longer files are
  truncated and the UI/host can see it. A typical 2048-tap cabinet IR uses
  16 partitions.
* **Where they come from**: nothing is bundled. In Stom-Pi, put your IRs in
  the "Speaker Cabinet IRs" folder so mod-ui lists them; elsewhere use the
  host's own file parameter dialog (Carla, Ardour) or click the tag on the
  plugin face.
* **Saving**: the file paths are LV2 state (two `atom:Path` parameters,
  `patch:writable`), so a pedalboard or a project saves and restores them
  with the board. A missing file is reported and the plugin keeps working
  with whatever is loaded.
* **No IR loaded**: the plugin passes the (filtered) input through instead of
  going silent, so a board never loses the signal because a slot is empty.

## Signal path

```
in L/R ──> mono detect ──> per channel:
                            Σ  [ wA·hA + wB·hB ]  (zero-latency head FIR,
                                                   128 taps, plus partitioned
                                                   FFT tail)
                                     │
                            low cut ─┴─ high cut        (12 dB/oct SVF)
                                     │
                     mix ────────────┴────────── dry
                                     │
                                   level ──> out L/R
```

The two IR slots are **folded into one kernel per output channel** from the
BLEND/POSITION weights (`wA[c]`, `wB[c]`), so the steady-state cost is one
convolution per channel, not two. The folding is rebuilt per 32-sample chunk
while a knob moves and left alone otherwise.

## The convolution

* **Zero latency.** The first 128 taps run as a time-domain dot product on
  the current sample; the rest is a uniformly partitioned overlap-save FFT
  convolution whose 128-sample partitions only need input older than the
  partition itself, so they are computed a block ahead. An impulse comes out
  at sample 0, and `make test` proves the whole impulse response equals the
  loaded file to 1e-4 at 44.1 / 48 / 96 / 192 kHz.
* **SIMD.** Three kernels (the head dot product, the complex
  multiply-accumulate, and the IR folding) have a portable scalar version, an
  SSE2 version, an AVX+FMA version selected at run time (`__builtin_cpu_supports`),
  and a NEON version for ARM. No global `-mavx`, so one binary runs on old
  and new CPUs. `CZ_SIMD=scalar` forces the portable path for measurement.
* **The FFT is our own** (`src/cz_fft.h`): a real transform built on a
  half-size complex FFT, so only 129 complex bins per frame are multiplied
  instead of 257.
* **CPU**: 0.24 % of one x86-64 core at 48 kHz with a 2048-tap IR in *both*
  slots, filters engaged and the pair spread hard left/right; 0.53 % on the
  scalar path (`make test-cpu`). ARM NEON sits between the two.
* **Freewheel-safe**: no wall clock, no timers, no assumption about block
  sizes. `make test` renders the same impulse in blocks of 1, 3, 17, 64, 129,
  255, 512 and 4096 samples and requires a bit-identical result.

## Mono and stereo

The plugin has two inputs and two outputs. With **AUTO** (the default) the
right input is watched: until it has carried signal for three consecutive
blocks, the left input is treated as mono and copied to both output
channels, so a mono pedalboard works without setting anything. A truly
stereo source is detected within about 30 ms and then each channel keeps its
own input. **MONO** and **STEREO** force either behaviour, e.g. to keep a
hard-panned-left source from being copied to the right output.

A mono source is convolved with the per-channel folded kernel, so the two
impulses' placement is exactly what POSITION says even from a mono input.

## Presets

The presets shape whatever IRs are loaded — they cannot carry the files
themselves (those are host state). They are data:
[`presets/conezone.json`](presets/conezone.json) generates
[`plugins/ConeZone/Presets.hpp`](plugins/ConeZone/Presets.hpp) with
`make presets`, and DPF exports them to `presets.ttl`, VST3 and CLAP.

| # | Preset | What it is |
| --- | --- | --- |
| 1 | Cab, centred | the default: an even blend, no filtering |
| 2 | Mic A only | one impulse, dead centre |
| 3 | Mic B only | the second impulse |
| 4 | Two mics, hard left / right | A and B at opposite sides of the field |
| 5 | Tight bottom | 80 Hz low cut for a busy mix |
| 6 | Smooth top | 5 kHz low pass to take the fizz off a close capture |
| 7 | Parallel cab | 50/50 with the dry amp |
| 8 | Level match | the cab 4 dB down |

No artist settings are published for an IR loader, so none are invented here.

## The face

*The Cabinet*: one scene over the whole enclosure. A 2x12 baffle in
salt-and-pepper grille cloth, flush to the top of the case, with the two
cones showing through it as a separated pair (a real cabinet's centre brace
sits behind the cloth and is invisible, so it is not drawn). The name and
the maker sit on a brass logo plate riveted to the cloth, as a cabinet's
badge does. The
impulse responses live on two riveted brass tags above the controls (click
one on the desktop UI to open the file dialog); the six knobs are mounted on
a brushed-steel plate bolted across the lower grille — only as tall as the
two knob rows — and the case's bottom rail carries the amber jewel lamp, the
chrome stomp switch and the three-way INPUT selector.

The knobs are laid out in two rows the second of which is offset by half a
step, so each label sits in the gap between the knobs of the other row,
directly over its own knob — no guessing whether a label belongs to the row
above or below. The two filter knobs are labelled **LO** and **HI** and
print their range at the ends of their arc ("20 … 400 Hz" and "1k … 20 kHz");
the host parameter names stay "LOW CUT" / "HIGH CUT" because that is what a
host's parameter list should say.

The same code (`plugins/ConeZone/Artwork.hpp`) draws the desktop UI and the
modgui, so they cannot drift. The wordmarks are baked outlines (Anton for the
title, Bitcount Grid Double for "dataforte", both SIL OFL), so neither needs
the fonts installed. The desktop UI is `ui:X11UI`; on Wayland it runs through
XWayland (LV2 has no Wayland UI type). It is resizable from 0.5x, keeps the
aspect ratio and follows the display scale factor.

## Building

```bash
make                  # LV2 + modgui, VST3, CLAP and the JACK standalone in bin/
make NOUI=true        # DSP only (build hosts without cairo/X11)
make install INSTALL_DIR=~/.lv2
make install-all      # also VST3, CLAP and the JACK app
make test-all         # engine, LV2, CLAP, UI (Xvfb), modgui (Chrome) and CPU tests
make presets          # regenerate Presets.hpp from presets/conezone.json
make brand            # regenerate the baked wordmarks (needs fontTools)
make modgui           # re-render the modgui images from the artwork
make screenshot       # re-render screenshot.png
```

`make test-all` needs `xvfb-run` and XTest for the UI test and headless
Chrome plus PIL for the modgui test; `make test` and `make test-engine` need
nothing beyond a C/C++ compiler.

## Layout

```
src/                     the engine (framework neutral, SIMD, own FFT)
  ConeEngine.h/.cpp        parameters, IR sets, folding, filters, mixing
  cz_fft.h                 real FFT (half-size complex core)
  cz_simd.h                dot / complex MAC / fold kernels + dispatch
  cz_wav.h                 RIFF/WAVE reader
  cz_resample.h            load-time windowed-sinc rate conversion
plugins/ConeZone/        DPF wrapper, cairo UI, artwork, presets table
tests/                   engine unit test, LV2 harness, CLAP, UI, modgui, CPU
tools/                   render_modgui, gen_presets, gen_brand, gen_site
presets/conezone.json    preset source of truth
site/                    website fragment (data only)
```

## Deviations and limits

* The IR length limit is 16384 taps; a longer file is truncated (the first
  341 ms at 48 kHz), not an error.
* IRs with more than two channels use channels 1 and 2; true-stereo 4-channel
  IRs are not decoded as such.
* A stereo IR's left channel is convolved with the left input and its right
  channel with the right input; cross-channel (true-stereo) convolution is
  not implemented.
* The low cut and high cut are 12 dB/octave Butterworth sections applied to
  the cab signal only (not to the dry path in the MIX blend), which is what
  makes MIX usable as a parallel amp/cab blend.
* The AUTO input detection latches on the first ~30 ms of right-channel
  signal and stays in stereo until the plugin is re-activated; a source that
  is silent for its first seconds and then appears on the right only would
  briefly be treated as mono. Use INPUT = STEREO in that case.
* No IR deconvolution, no minimum-phase conversion, no automatic level
  matching of IRs: LEVEL is manual on purpose.
* CPU numbers above are x86-64 (AVX2/FMA). A Raspberry Pi 4 with NEON is
  expected to be several times higher but still a small fraction of a core at
  cabinet-IR lengths; measure on the target with `make test-cpu`.

## Licence

GPL-2.0-or-later. The wordmark fonts (Anton, Bitcount Grid Double) are SIL
Open Font License 1.1, see `plugins/ConeZone/fonts/`.
