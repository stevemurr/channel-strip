# Controls

106 parameters, all automatable; everything except the switches and choices accepts CLAP modulation, and every value can be typed into its box in the units it shows (`1.5k`, `250 ms`, `-6 dB`, `vocals`, `8x`). Parameters are filed in modules a host shows as folders: Master, Gate, **EQ/Stereo**, **EQ/Mid**, **EQ/Side**, Program EQ, Auto EQ, OTT, Clipper. In Bitwig there are 17 remote-control pages. Everything starts off.

## The strip

```
in ─ Input ─ [Gate] [OTT] ─ EQ ─ Program EQ ─ Auto EQ ─ [Gate] [OTT] ─ Clipper ─ Auto Gain ─ Mix ─ Output ─ Bypass ─ out
              (if set to come before the EQs)               (if set to come after)
```

The **Gate** and **OTT** positions (*Before EQ* / *After EQ*) are separate: the defaults are the gate first and the OTT after the EQs, and the editor's stage chips reorder to show the path. Each stage has a light that switches it; switching fades over about 12 ms, and a stage that is off costs nothing. There is no latency anywhere in the strip.

- **Input** −24…+24 dB into the stages. The dry signal that Mix blends back in is not touched.
- **Mix** 0–100%: the strip against the dry. 0% is the dry, bit for bit. **Output** −24…+24 dB, the final level. **Bypass** takes the dry around everything, crossfaded.
- **Auto Gain** scales the strip's output to the loudness of the dry, so wet and dry compare at the same level. It measures both over 0.4 s, glides over 150 ms, learns only while the dry is audible (it holds its gain when the input stops), and is limited to ±24 dB. Measured on noise it brought a −24 dB clipper (−7.4 dB without) to +0.00 dB, the OTT at full depth to +0.02, a heavy program EQ (+6.2 dB) to −0.01, and every stage on (−3.1 dB) to +0.10.

## Gate

A linked-stereo gate: the louder channel decides and both get the same gain. The detector is a fast peak follower (3 ms release), optionally after a high-pass; the gate opens above **Threshold**, shuts below threshold minus **Hysteresis** after the **Hold**, and its gain glides in decibels, so a release is an even fade. A gate that has just started is shut until the signal says otherwise.

| Control | Range | Default |
| --- | --- | --- |
| Threshold | −80…0 dB | −45 |
| Range | 0…80 dB turned down when shut (0 is transparent) | 40 |
| Attack / Release | 0.01–50 ms / 5 ms–2 s | 0.5 ms / 150 ms |
| Hold | 0–500 ms | 40 |
| Hysteresis | 0–12 dB | 3 |
| Sidechain HPF | Off–1 kHz | Off |

## EQ

Axon's channel EQ: HPF, then LF (shelf or bell), LMF, HMF, HF (shelf or bell), LPF, as **three banks that all run**: **Stereo** (left and right), **Mid** (acts only on (L+R)/2) and **Side** (only on (L−R)/2). The bank picker chooses which one the controls edit. Measured: a +10 dB band on the Mid bank lifts a mid signal 10.0 dB and a side signal 0.0 dB, and the Side bank the reverse.

Two **voicings** share the same knobs: **Classic** (a textbook RBJ cascade) and **Broad** (wide bells, knee'd shelves and 18 dB/octave filters fitted to measured console curves; its HF shelf at 8 kHz reaches about −3.5 dB at 18 kHz for a −6 dB setting, as the measured console does). In the editor the response graph is the DSP's own response (the gain measured with a sine equals the drawn curve to 0.01 dB), and you can drag a band's dot for frequency and gain, scroll over LMF/HMF for Q, and double-click to reset its gain. A white curve shows the total of the Stereo bank, the Program EQ and the Auto EQ.

| Band | Frequency | Gain | Other |
| --- | --- | --- | --- |
| HPF | 20–500 Hz (80) | on/off | 18 dB/oct (Broad) |
| LF | 30–600 Hz (100) | ±18 dB | Shelf / Bell |
| LMF | 60 Hz–3 kHz (500) | ±18 dB | Q 0.1–4 |
| HMF | 400 Hz–20 kHz (3 kHz) | ±18 dB | Q 0.1–4 |
| HF | 1.5–20 kHz (10 kHz) | ±18 dB | Shelf / Bell |
| LPF | 3–22 kHz (20 kHz) | on/off | |

With every band flat and the filters off the EQ is the input, bit for bit (both voicings). Axon's EQ also has a **Colour** control; in Axon it is wired to nothing (its issue #27), so it was not carried over.

## Program EQ

Axon's passive tube program EQ, modelled from measured transfer functions: detented frequencies and 0–10 dials. The low boost and attenuation **interact** as on the device: boosting 8 at 100 Hz gives +9.5 dB at 80 Hz, and adding an attenuation of 6 makes it +5.9, not a sum.

| Section | Controls |
| --- | --- |
| Low | **Low Freq** 20 / 30 / 60 / 100 / 200 / 300 / 600 Hz · **Low Boost** 0–10 · **Low Atten** 0–10 |
| High | **High Freq** 3 / 4 / 5 / 8 / 10 / 12 / 16 kHz · **High Boost** 0–10 · **Bandwidth** 0–10 (broader lowers the peak for the same dial) |
| Atten | **Atten Sel** 3 / 4 / 5 / 10 / 20 kHz · **High Atten** 0–10 |

With every dial at 0 it is exactly the input.

## Auto EQ

Axon's neural Auto EQ. Every 128 samples a small LSTM (one per **Class**: Bass, Drums, Vocals, Other, Full Mix) listens to a level-normalised copy of the signal (a half-second peak envelope) and says what 64 mel-spaced bands should do, within ±18 dB. A bank of 64 minimum-phase peaking filters applies it, **separately on each channel**; the curve is smoothed over about 25 ms. Audio streams straight through, so there is no latency: each finished block goes to the controller and its answer takes effect from the next block.

- **Amount** blends it in; **Range** scales how far it may go (at 0 every band is flat and the stage is the input, bit for bit). **Freeze** holds the curve it has and stops listening; thawing solves afresh. Changing **Class** starts the new model from a clean state and the filters glide to its curve.
- It follows the program. Measured with the five real models: the curves for dark and bright noise differ by 13 dB rms (Axon's own bar for "adaptive" is 3 dB), and with Freeze on a change of material moves the curve 0.00 dB.
- When Amount is 0 the controller and filters sleep and wake clean.
- If ONNX Runtime or the models cannot be loaded the chip says **UNAVAILABLE**, the panel says why, and the stage passes the signal through; the rest of the strip is unaffected.
- The models were trained at 44.1 kHz; the filters are built for the host's rate (44.1–96 kHz tested).

## OTT

An "over the top" three-band compressor: in each band, **downward** compression above a threshold *and* **upward** compression below another, so quiet detail comes forward and peaks come back. Bands come from a Linkwitz-Riley split that sums to exactly flat (measured 0.000 dB at every frequency; the bands cross at −6 dB), and the Mix blends against the sum of the unprocessed bands, so a partial mix never combs.

| Control | What it does | Range (default) |
| --- | --- | --- |
| Depth | the ratios: downward up to 8:1, upward up to 4:1, up to +30 dB of lift | 0–100% (70) |
| Time | a scale on every band's attack and release: 50% is the base (20/8/3 ms attack, 200/110/50 ms release, low/mid/high); 0% four times slower, 100% four times faster | 0–100% (50) |
| Upward / Downward | scale each side separately | 0–100% (100) |
| Floor | the level under which the upward gain fades out, so it does not lift the noise | −90…−30 dB (−60) |
| In / Out | drive into the detectors and wet; final level | ±24 dB |
| Low / Mid / High | each band's level after its dynamics | ±24 dB |
| Low/Mid, Mid/High | the crossovers | 40–600 Hz (120), 1–12 kHz (2.5 k) |
| Mix | wet against the (phase-aligned) dry | 0–100% (100) |

Thresholds are fixed per band (downward −20 / −24 / −30 dB, upward −34 / −38 / −44 dB, a 6 dB soft knee), a little lower up the spectrum. Measured at depth 100: tones at −55 / −35 / −11 dB come out at −44 / −35 / −23.5 dB, so a 44 dB spread becomes 20 dB; a −78 dB signal is lifted 29.8 dB with the floor at −90 and 0.0 dB with it at −60. At Depth 0 the level passes unchanged. The graph shows each band's static curve and the live gain of each band.

## Clipper

An anti-aliased clipper in the manner of Bitwig's Over. **Threshold** is where clipping starts and **Knee** how gently. **Multiband** blends clipping the whole signal (0%) with clipping three bands separately (100%), and **Tilt** moves where it bites: positive clips the highs harder and the lows less (the band thresholds move ±9 dB at full tilt). Clipped together, a loud bass chews the highs; clipped per band it does not (a 6 kHz component survives at 0.283 against 0.114).

| Control | Range (default) |
| --- | --- |
| Threshold | −24…0 dB (−6) |
| Knee | 0–100% of the threshold (25): a smooth knee rounds the corners, cutting the 7th and 9th harmonics by about 20 dB and leaving the 3rd |
| Multiband / Tilt | 0–100% (0) / −100…+100% (0) |
| Low/Mid, Mid/High | 50 Hz–1 kHz (200), 1–12 kHz (2.5 k) |
| Oversampling | Off, 2×, 4×, 8×, 16× (4×) |
| PCM Clip / PCM Ceiling | a final flat clip after everything / −12…0 dB (0) |
| Delta | hear only what the clipper removes |
| Wet Gain / Mix | ±24 dB / 0–100% (100) |

The split into bands, the clip, the delta and the mix all happen at the oversampled rate and are downsampled once, so they are always consistent with each other. Under the threshold the clipper is **exactly** the input with oversampling off, and level-exact (within 0.05 dB, 100 Hz–15 kHz) with it on; the delta is silent. The clipped waveform overshoots its ceiling by about 0.65 dB at 2× (band-limiting a flat top), which the PCM clip catches.

## Starting points

- **Vocal:** Gate −40 dB, EQ HPF at 90 Hz and HMF +3 dB at 3.5 kHz, Auto EQ class Vocals at 60%, OTT depth 40% mixed to 35%.
- **Drum bus:** OTT depth 70%, time 70%, mix 50%; Clipper −4 dB, knee 30%, Multiband 60%, Tilt +20%.
- **Master:** Program EQ low boost 3 and high boost 2, Auto EQ Full Mix at 50% with Range 60%, Clipper −2 dB at 8× with PCM clip, Auto Gain on to judge it at equal loudness.
- **Widen the top:** EQ Side bank, HF shelf +3 dB at 8 kHz, Mid bank untouched.
