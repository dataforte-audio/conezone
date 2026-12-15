## What it does

Cone Zone loads impulse responses and does what a cabinet does to a guitar
signal, with the controls a two-microphone capture needs: **BLEND** crosses
between the two slots, **POSITION** places them in the stereo field (constant
power, so a centred mono source sums to unity), **LOW CUT** and **HIGH CUT**
are 12 dB/octave filters at 20-400 Hz and 1-20 kHz, **MIX** blends the cab
with the dry input and **LEVEL** trims the output by up to ±24 dB.

The two slots are LV2 file parameters: mod-ui lists the device's "Speaker
Cabinet IRs" folder, and the file paths are saved with the pedalboard. The
desktop UI opens a file dialog when you click one of the two brass tags on
the cabinet front.

Nothing is bundled. With a slot empty the plugin passes the (filtered) input
through instead of going silent, so a board never loses its signal.

## Mono and stereo

Two inputs, two outputs. In **AUTO** the right input is watched: until it has
carried signal the left input is copied to both outputs, so a mono board
works with no setting. A stereo source is detected in about 30 ms, and
**MONO** / **STEREO** force either behaviour.

## The convolver

The first 128 taps run as a time-domain SIMD dot product on the current
sample; the rest is a uniformly partitioned overlap-save FFT convolution
whose partitions only need input older than themselves, so they are computed
a block ahead. The result is **zero latency**: an impulse comes out at sample
0, and the test suite checks the whole impulse response against the loaded
file to 1e-4 at 44.1, 48, 96 and 192 kHz.

The two slots are folded into one kernel per output channel from the blend
and position weights, so the steady-state cost is one convolution per
channel. Vectors - the head dot product, the complex multiply-accumulate and
the folding - have scalar, SSE2, AVX+FMA (selected at run time) and NEON
paths. Two 2048-tap IRs with the filters engaged cost 0.24 % of one x86-64
core at 48 kHz (`make test-cpu`).

IRs of any sample rate from 8 kHz to 384 kHz are converted to the host rate
when loaded; up to 16384 taps (341 ms at 48 kHz) are used.

## Limits

* Longer IRs are truncated at 16384 taps, not rejected.
* IRs with more than two channels use the first two; true-stereo 4-channel
  IRs are not decoded as such, and there is no cross-channel convolution.
* The filters shape the cab signal only, so MIX works as a parallel
  amp/cab blend.
