# Channel Strip

![The editor: the EQ panel](docs/editor.png)

A channel strip as a CLAP plugin for macOS: **Gate → EQ → Program EQ → neural Auto EQ → OTT → Clipper**, with zero latency. The EQs and the Auto EQ come from [Axon](https://github.com/stevemurr/axon); the gate, the OTT compressor and the anti-aliased multiband clipper are new.

| Stage | What it is |
| --- | --- |
| **Gate** | Linked-stereo gate: threshold, range, attack, hold, release, hysteresis, sidechain high-pass. |
| **EQ** | Axon's channel EQ: LF · LMF · HMF · HF with HPF and LPF, in two voicings (**Classic**, **Broad**: fitted to measured console curves), as three independent banks: **Stereo**, **Mid** and **Side**. |
| **Program EQ** | Axon's passive tube program EQ (EQP-1A style), modelled from measured curves: stepped frequencies, 0–10 dials, interacting low boost and cut. |
| **Auto EQ** | Axon's neural Auto EQ: a small LSTM per kind of material (bass, drums, vocals, other, full mix) decides what 64 bands should do; minimum-phase filters apply it. |
| **OTT** | Three-band compression from both sides at once (upward and downward), with depth, time, a noise floor, band gains and crossovers. |
| **Clipper** | An anti-aliased clipper in the manner of Bitwig's Over: threshold and knee, a blend between whole-signal and three-band clipping with a tilt, 2–16× oversampling, wet gain, mix, delta and a PCM ceiling. |

The gate and the OTT can each sit before or after the EQ section; the editor's stage chips reorder to show the signal path. Input, Output, a whole-chain Mix, Bypass and an **Auto Gain** that matches the loudness to the dry sit across the top.

## Build and install

macOS (Apple silicon), CMake 3.22+, Xcode's command-line tools.

```sh
cmake -S . -B build -G Ninja
cmake --build build            # fetches ONNX Runtime (SHA-256 pinned) on the first configure
ctest --test-dir build         # 11 suites
tools/install_macos.py         # to ~/Library/Audio/Plug-Ins/CLAP, then rescan in your host
```

`build/ChannelStrip.clap` is a self-contained, ad-hoc signed bundle: the ONNX Runtime library is in `Contents/Frameworks` and the five Auto EQ models in `Contents/Resources`. The library is opened at activation, not linked, so the plugin scans in a blink (the first activation loads the models in about 200 ms) and still loads, with the Auto EQ marked unavailable, if the library is ever missing.

Tools: `build/editor_snapshot out.png stage=ott "ott/depth=85" …` renders the editor without a host; `editor_snapshot --selftest` drives it with synthetic clicks and drags. `tools/gen_halfband.py` designs the oversampler. `-DSTRIP_SANITIZE=ON` builds everything with AddressSanitizer and UBSan.

## Layout

```
src/Parameters.h            the 106 parameters, choices, real-unit text in and out
src/Gate.cpp Ott.cpp Clipper.cpp   the new stages          src/Sections.cpp  Axon's EQs behind this plugin's parameters
src/AutoEq.cpp              the neural stage (ONNX Runtime opened lazily)   src/Chain.cpp  routing, auto gain, mix, bypass
src/Plugin.cpp              the CLAP plugin    src/Editor.mm + src/ui/   the Cocoa editor
src/axon/ tests/axon/ resources/   ported from Axon (see THIRD_PARTY_NOTICES.md), with Axon's own tests for them
```

Controls: [docs/controls.md](docs/controls.md). How it works and what was measured: [docs/design.md](docs/design.md).
