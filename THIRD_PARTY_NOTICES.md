# Third-party notices

## Axon

Ported from [Axon](https://github.com/stevemurr/axon) (same author), commit `8feebb2`: the channel EQ with its Classic and
Broad voicings, the Program EQ, the IIR filter-bank renderer, and the neural Auto EQ's models and inference code
(`src/axon/`, `tests/axon/`, `resources/`). One addition to `iir_filterbank_eq.hpp` (`reset_state`) is marked in the file.

## ONNX Runtime 1.20.1

[ONNX Runtime](https://github.com/microsoft/onnxruntime), MIT License, Copyright (c) Microsoft Corporation. Fetched at build
time (SHA-256 pinned) and shipped in the bundle's `Contents/Frameworks`.

## nlohmann/json 3.11.3

[JSON for Modern C++](https://github.com/nlohmann/json), MIT License, Copyright (c) 2013-2022 Niels Lohmann. Vendored in
`third_party/json`.

## CLAP SDK 1.2.9

[CLAP](https://github.com/free-audio/clap), MIT License, Copyright (c) 2021 Alexandre BIQUE. Headers are vendored in
`third_party/clap/include`.
