# Design

## What is ported and what is new

From [Axon](https://github.com/stevemurr/axon) (commit `8feebb2`), copied into `src/axon/` so that they stay diffable: the channel EQ (`ssl_channel_eq.hpp`, the Classic and Broad voicings in `amek_eq*.hpp`), the Program EQ (`pultec_eq*.hpp`), the IIR filter-bank renderer (`iir_filterbank_eq.hpp`), the ONNX session wrapper, and the five Auto EQ models (`resources/`). Axon's own tests for the EQs (golden vectors against its fitting scripts and held-out measured curves) are ported too and run against the copies: with `assert` live, because Release's `NDEBUG` would otherwise make them pass by not testing.

Changes to the ported code: one method, `IirFilterbankEq::reset_state()` (marked in the file): `clear_history()` keeps the curve smoother, which is right for waking from sleep and wrong for a host reset, so a reset Auto EQ was not bit-identical to a new one. The EQ's **Colour** control was not carried over: in Axon it is wired to nothing (its issue #27).

New: the gate, the OTT compressor, the clipper, the chain, the parameter model, the plugin and the editor. Not brought over: Axon's **Auto Assist / Recalibrate** (fitting the EQ bands to the Auto EQ's curve), its deterministic Auto EQ engine, the STFT renderer, and the bus comp, limiter, reverb and widener.

## Signal flow and stages

`Chain` (`src/Chain.cpp`) runs 128-sample chunks. Each stage has a smoothed on/off weight: while it fades the stage runs on a copy and the two are crossfaded; fully on it runs in place; fully off it is skipped and reset. The order is built from the two position parameters (gate and OTT before or after the EQ section), and the chunk size is the Auto EQ's controller cadence. Auto Gain, Mix, Output and Bypass follow, written `(1−k)·a + k·b` so Mix 0% and Bypass are the dry bit for bit and a strip with everything off is transparent bit for bit.

Latency is zero everywhere: IIR EQs, a gate and compressor without lookahead, an ADAA clipper through an IIR half-band, and a controller whose answer simply applies from the next block.

## The Auto EQ, in detail

`AutoEq` wraps Axon's pipeline for streaming. Audio goes through two `IirFilterbankEq`s (one per channel) with whatever curve the last block produced; the input is also copied into a 128-sample staging buffer, and each time it fills the controller runs (peak-hold normalisation to 0.5, one batched ONNX call for both channels with the LSTM state carried, 64 band values in [0,1], handed to the filters). The output therefore does not depend on how the host chops the audio: bit-identical for blocks of 1, 7, 64, 100, 127, 129, 480, 1024 and 4096 samples, for the stage alone and for the whole strip.

**ONNX Runtime is not linked.** Linking it made the plugin load a 20 MB library when the host *scanned* (clap-validator measured 411 ms); instead `AutoEq::load` opens `Contents/Frameworks/libonnxruntime.dylib` with `dlopen` at activation and hands the API table to the C++ wrapper (`ORT_API_MANUAL_INIT`). Scanning is instant, the first activation takes about 200 ms (the five models themselves load in 10–20 ms), and if the library or the models are missing the stage reports why and passes the signal through. A failed attempt is not remembered, so a later try with the right path works.

**Real-time caveat, inherited from Axon:** ONNX Runtime allocates inside `Run` (Axon measured about 198 malloc/free pairs per controller call). The call runs on the audio thread once per 128 samples. Axon measured it at about 88 µs mean and 830 µs worst per call with no real-time deadline misses at any buffer size, and concluded that offloading it was disproportionate. This plugin follows that decision; the controller's answer is latency-tolerant, so moving it to a worker thread is possible if it ever matters (it would trade away bit-exact offline renders).

## Where the quality comes from

- **A crossover that sums flat.** A three-band Linkwitz-Riley split (two 2nd-order Butterworth sections per half) with the low band passed through the same allpass the upper split's low and high add up to: the bands sum to 0.000 dB at every frequency and cross at −6 dB. The OTT and the clipper share it.
- **A clipper that is exactly transparent below its threshold.** First-order antiderivative anti-aliasing applied to the whole curve averages adjacent samples even where nothing is clipped, which is a gentle low-pass and a half-sample delay (−2 dB at 20 kHz at 2×), and would show residue in Delta mode. Here it is applied only to the *removed part* r(u) = u − f(u), which is zero until the knee starts, so under the threshold the output is the input. The knee is a quadratic blend, chosen because the integral of its residual is closed form (verified numerically before use); a first version of the algebra had a wrong linear term, which the check caught.
- **Everything nonlinear at one rate.** The oversampler is a zero-latency IIR half-band (two allpass branches, `tools/gen_halfband.py`: 80 dB down above 0.58 of the base rate, flat to 19.8 kHz) cascaded for 4/8/16×. The band split, both clips, the delta and the mix all run at the high rate and are downsampled once, so the whole decision is made on one consistent signal. The whole-signal path sees the split's own sum, so a partial blend does not comb against the bands.
- **Measured aliasing,** a tone driven 24 dB over a hard-clip threshold, strongest inharmonic component below 16 kHz: at 4× −77 dBc (1 kHz), −77 (2.5 kHz), −71 (5 kHz); 8× −75 (5 kHz); with oversampling off −36 (5 kHz).
- **Smoothing and states.** The gate's gain moves in decibels; the OTT detectors are mean-square followers with separate attack and release and its gain is applied directly; every stage fades on and off; the Auto EQ's filters smooth their curve over 25 ms.

## Parameters and state

IDs are persistent (append, never reorder): master, gate, EQ (two switches, then three banks of 16), program EQ, Auto EQ, OTT, clipper. State is `"CSTR"`, a version, a count and `(id, f64)` pairs; parameters missing from a session take their defaults, ids from a newer version are skipped, values are clamped, NaN and duplicates refused. The Auto EQ's models are not part of the state.

## Tests

Eleven suites in `ctest`:

- **Parameters** — layout, ranges, unique module/name for a host, text conversion exact for choices and within display rounding for knobs, strict parsing.
- **Dynamics** — gate (open/close, hold, hysteresis, link, sidechain filter), OTT (narrowing, depth 0 transparent, noise floor, band gains, time, stability at extremes), clipper (curve, transparency under the threshold, ceiling, knee harmonics, aliasing at three pitches and four oversampling settings, multiband and tilt, delta, stability).
- **Sections** — the wrappers around Axon's EQs: flat is bit-exact in both voicings; gain heard equals gain drawn for every band; Mid and Side banks act only on their component; program EQ dials.
- **Chain** — transparency, gain/mix/bypass, the stage order (a gate before the EQ shuts on a tone the EQ would lift 18 dB, after it opens; the OTT likewise), click-free toggling of every stage, auto gain across stage types, block-size independence of the whole strip with the neural Auto EQ running, reset determinism, stability from 44.1 to 192 kHz, speed.
- **Auto EQ** — loading, failure when the runtime or the models are missing, pass-through at Amount 0 and Range 0, following the program, block-size independence, class change, freeze, mono, 44.1–96 kHz.
- **Plugin** and **Bundle** — the CLAP interface through its entry point, and the built `.clap` opened with `dlopen` from outside: models and ONNX Runtime found inside it, the Auto EQ running.
- **Axon's four EQ suites**, ported.

`editor_snapshot --selftest` drives the editor with synthetic mouse events (chips, knobs, graph handles, bank retargeting, menus, pickers, toggles); `clap-validator` passes with no warnings; the suites pass under AddressSanitizer and UBSan.

Speed on the development machine: all six stages on is about 14× real time at 48 kHz stereo (the neural controller is about 44 ms of the 72 ms per second of audio); everything off is under 1 ms.

## Not done

- **Auto Assist / Recalibrate** (Axon's EQ-to-Auto-EQ coupling).
- A **real Colour** for the EQ (Axon's is inert; a proper anti-aliased one could reuse the clipper's machinery).
- **Wet-only effects slot** in the clipper (Bitwig's Over has a device chain on the wet signal).
- **External sidechain** for the gate and **tempo-synced** anything.
- **Not auditioned in a DAW**: the tests and the validator say it is correct to the spec and the measurements, not that it sounds the way you want.
- **Linux and Windows**: the editor is Cocoa and ONNX Runtime is pinned for macOS arm64.
