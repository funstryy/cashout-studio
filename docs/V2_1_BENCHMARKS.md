# Cashout Studio 2.1 native benchmarks

Measured 2026-12-09 with `engine_bench.exe` (Release, clang 23 / llvm-mingw,
`-O3`), on the development machine - **not** the low-end target.

## Hardware

| | |
|---|---|
| CPU | AMD64 Family 23 Model 113 Stepping 0 (AuthenticAMD) |
| Logical processors | 12 |
| OS | Windows 10/11 x64 |
| Audio | offline render, no audio device involved |
| Sample rate / block | 48 000 Hz / 256 frames (5.33 ms) |
| Build | Release, `-O3`, clang 23.1.5 (llvm-mingw) |

## Results (one run, 10 s of audio each, after a 20-block warm-up)

| Scenario | Audio | Wall | RTF | Speed | Peak instrument voices |
|---|---:|---:|---:|---:|---:|
| 16 sampler tracks | 10.00 s | 44.8 ms | 0.0045 | 223.4× real time | 0 |
| 16 tracks × 4 native effects (EQ, compressor, reverb, delay) | 10.00 s | 506.4 ms | 0.0506 | 19.7× real time | 0 |
| 32-voice polysynth | 10.00 s | 114.2 ms | 0.0114 | 87.6× real time | 32 |

RTF = wall time / audio time (lower is better); speed is its inverse.
"Voices" counts instrument voices only: audio clips are not voices.

## What the numbers say

- Plain mixing is cheap: sixteen tracks run more than two hundred times
  faster than real time.
- Effects dominate, as they should: the same sixteen tracks with four
  effects each drop to ~20× real time. The reverb's comb/all-pass network is
  the largest cost in that chain.
- Thirty-two simultaneous synth voices stay comfortably real time at ~88×.

## Honest limits

- One run on one machine; expect a few percent of variance between runs.
- The target low-end hardware (i3-7100U, 8 GB, HD 620) was not available, so
  no claim is made about it. The margin here is large, but it is not that
  machine.
- No plugin, no audio device and no disk streaming are measured here; those
  belong to separate benchmarks.

## Reproducing

```powershell
cmake --build engine/build-core --target engine_bench
engine\build-core\engine_bench.exe
```
