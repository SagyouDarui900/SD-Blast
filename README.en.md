# SD-Blast

[日本語](README.md) | [English](README.en.md)

A 64-bit VST3 effect plugin with saturation, hard clipping, a resonant low-pass filter, and a one-knob compressor. It is intended for use on single tracks and group buses (it contains no multiband maximization processing; use it in series with another plugin for that purpose).

- **Format**: VST3 (64-bit)
- **Supported OS**: Windows 10 / Windows 11 (x64)
- **Framework**: JUCE 8 (C++20)
- **Version**: 0.2.1
- **License**: GNU General Public License v3.0 (GPLv3)

## Features

- **Seven characters with Macro linking**
  - Selecting a character (`Warm` / `Punch` / `Bright` / `Hard` / `Bitcrush` / `Rectify` / `Wavefold`) and moving the `MACRO` knob moves the `WARM`, `HARD`, and `COMP` parameters toward the target values for that character.
  - Operating an individual knob releases the link for that item only; operating `MACRO` or `CHARACTER` again restores the link.
  - `Bitcrush` is a quantization distortion whose bit depth falls with drive, `Rectify` is full-wave rectification, and `Wavefold` is triangle folding. The Macro targets for the three new characters are provisional and need a listening check.
- **Two parallel distortion paths**
  - Asymmetric tanh saturation (`WARM`) and asymmetric hard clipping with drive-linked gain (`HARD`) are mixed in parallel.
  - While the summed drive amount is `100%` or less, the dry signal is blended additively; above `100%`, the ratio is normalized.
- **Sub Protect and Low Mono**
  - When `SUB` is on, the band below `SUB BYPASS` (`40–200 Hz`) is split with a Linkwitz-Riley 2nd-order crossover, and `HARD` clipping, the LPF, and the compressor are bypassed for that band. The `WARM` saturation amount for the low band is switched by `SubW` between `Off` and `50%` (effective only when `WARM` is above `0%`, default `50%`).
  - When `MONO` is on, the low band below `140 Hz` is made monaural.
- **Auto-Gain and Safety Ceiling**
  - `AG` (Auto-Gain) corrects the RMS difference between the input and the limiter output (a `400 ms` window, `100 ms` smoothing, a slew limit of `12 dB/s`) within a range of `±12 dB`.
  - `Ceil -0.2` limits the final output peak to `-0.2 dBFS`. It sits after the `Output` trim, so the output never exceeds `-0.2 dBFS` even with `Output +12 dB`.
- **Oversampling and Dry delay alignment**
  - The distortion and LPF stages use `1x / 2x / 4x / 8x` oversampling (default `2x`). The compressor and limiter run at the base rate.
  - The Dry path passes through a delay line of the integer Wet latency (`1x`: 0 samples, `2x`: 4 samples, `4x`: 6 samples, `8x`: 6 samples) and is mixed at the base rate, so the input and output match sample-for-sample at Mix `0%`. The distortion and LPF filters are minimum-phase IIR, so their phase response is not flat with frequency. Time alignment (latency) and phase response are different properties.
- **Visualizer and fixed Light / Orange palette**
  - It shows the input/output transfer curve (`SHAPER`), the frequency response curve (`TONE / LPF`), and the `IN` / `OUT` / `GR` meters.
  - Draw paths are regenerated only when a parameter changes, and no redraw occurs while silent with no parameter change. The palette is the fixed Light / Orange palette, with no theme switching. The embedded fonts are `Audiowide` and `Share Tech Mono`.
- **A/B slot comparison**
  - The `A` / `B` buttons above the visualizer switch between two setting snapshots for comparison. The snapshots are held by the processor, and switching sends no automation notification to the host. The A/B slots and the selected slot are included in the saved project data and kept after reload.

## Glossary

- **Saturation**: A nonlinear process that rounds the waveform as the input signal grows, adding harmonic components.
- **Hard Clipping**: A process that limits the amplitude of a signal above a fixed threshold, producing sharp harmonics and peak suppression.
- **Linkwitz-Riley crossover**: A filter configuration designed so that the recombined amplitude response is flat when an input signal is split into low and high bands.
- **Oversampling**: A method that temporarily raises the internal sampling frequency for nonlinear processing (such as distortion) to reduce aliasing.
- **Auto-Gain**: A function that compares the RMS level before and after processing and cancels the level change automatically, so the two states can be compared by ear.

## Usage

1. Select the base character from the preset menu at the top or the `Character` selector.
2. Adjust the overall amount of processing with the `MACRO` knob. Linked knobs show `[M]`.
3. Operating an individual `WARM`, `HARD`, or `COMP` knob releases its link, and the item leaves the knob `[M]` display and the `LINK` display at the bottom right.
4. To reduce distortion and stereo spread in the low band, turn on `SUB` and `MONO`.

### Screen operations

| Operation | Action |
| :--- | :--- |
| Drag / mouse wheel | Change a parameter value |
| `Shift` + drag | Fine parameter adjustment (0.133x sensitivity, 1800 px full sweep) |
| Double-click | Return a parameter to its default value |
| `Alt` + click / `Shift` + double-click | Keyboard entry of a numeric value |
| `A` / `B` buttons | Switch between two setting snapshots for comparison (no automation notification to the host) |
| `RND` button | Randomize the values of `WARM` / `HARD` / `LPF CUTOFF` / `COMP` |
| Drag the bottom-right corner of the window | Resize while keeping the aspect ratio (`720:500`) (`540×375` to `1440×1000`) |

## Parameters

All parameters support DAW automation and project saving.

| Parameter ID | Display name | Range / choices | Default | Description |
| :--- | :--- | :--- | :--- | :--- |
| `character` | Character | `Warm` / `Punch` / `Bright` / `Hard` / `Bitcrush` / `Rectify` / `Wavefold` | `Warm` | Switches the Macro targets, tone shelf, compressor, and distortion character |
| `macro` | Macro | `0.0 – 100.0 %` | `30.0 %` | Controls the linked `WARM`, `HARD`, and `COMP` values and the pre-drive |
| `input_drive` | Input Drive | `-24.0 – +24.0 dB` | `0.0 dB` | Input gain of the Wet path |
| `warm_drive` | Warm | `0.0 – 100.0 %` | `25.0 %` | Soft saturation amount |
| `hard_drive` | Hard | `0.0 – 100.0 %` | `0.0 %` | Asymmetric hard clipping amount (for `Bitcrush` / `Rectify` / `Wavefold`, the amount of each distortion) |
| `lpf_cutoff` | LPF Cutoff | `20 Hz – 20 kHz` | `20 kHz` | Cutoff frequency of the low-pass filter |
| `lpf_res` | LPF Res | `0.0 – 100.0 %` | `0.0 %` | Resonance (Q value) of the low-pass filter |
| `comp_amount` | Comp | `0.0 – 100.0 %` | `25.0 %` | Compressor amount that controls ratio, threshold, and attack together |
| `thick` | Thick | `Off` / `On` | `Off` | Multiplies the compressor ratio by 1.5, lowers the threshold by 6 dB, sets the release to 250 ms, and adds saturation |
| `sub_protect` | Sub Protect | `Off` / `On` | `On` | Bypasses distortion, the LPF, and the compressor for the band below `Sub Bypass` |
| `sub_bypass` | Sub Bypass | `40 – 200 Hz` | `90 Hz` | Split frequency of `Sub Protect` |
| `sub_warm` | Sub Warm | `Off` / `50%` | `50%` | `WARM` saturation amount for the protected low band (`0%` passes the low band clean). Presets do not change it |
| `low_mono` | Low Mono | `Off` / `On` | `Off` | Monaural output below 140 Hz |
| `oversampling` | Oversampling | `1x` / `2x` / `4x` / `8x` | `2x` | Oversampling factor of the distortion and LPF stages |
| `auto_gain` | Auto-Gain | `Off` / `On` | `On` | Automatic gain correction from the input/output RMS difference (`±12 dB`) |
| `safety_ceiling` | Safety Ceiling | `Off` / `-0.2 dB` | `-0.2 dB` | Peak limit setting for the final output (after the `Output` trim) |
| `mix` | Mix | `0.0 – 100.0 %` | `100.0 %` | Mix ratio of the Dry and Wet signals |
| `output` | Output | `-24.0 – +12.0 dB` | `0.0 dB` | Final output trim |
| `bypass` | Bypass | `Off` / `On` | `Off` | Bypass that keeps the latency compensation |

## Factory Presets

| # | Preset name | Character | Main settings |
| :---: | :--- | :---: | :--- |
| 1 | `Default` | `Warm` | Macro 30%, Warm 25%, Hard 0%, Comp 25%, Sub Protect On (90 Hz), Mix 100% |
| 2 | `Warm Glue` | `Warm` | Macro 35%, Warm 25%, Hard 0%, Comp 30%, Sub Protect On (90 Hz), Mix 100% |
| 3 | `Drum Punch` | `Punch` | Macro 40%, Warm 20%, Hard 10%, Comp 40%, LPF 18 kHz, Sub Protect On (90 Hz) |
| 4 | `Bass Hard` | `Hard` | Macro 35%, Warm 20%, Hard 30%, Comp 35%, LPF 12 kHz, Mix 80% |
| 5 | `Pluck Bright` | `Bright` | Macro 30%, Warm 10%, Hard 15%, Comp 25%, Sub Protect On (120 Hz) |
| 6 | `Gabber Kick` | `Hard` | Macro 90%, Warm 85%, Hard 95%, Comp 75%, In +14 dB, Thick On, AG Off, Sub Off |
| 7 | `Drum Smash` | `Punch` | Macro 65%, Warm 25%, Hard 20%, Comp 75%, Thick On, AG Off, Mix 45% |
| 8 | `Snare Snap` | `Punch` | Macro 50%, Warm 15%, Hard 25%, Comp 55%, LPF 18 kHz, Sub Protect On (110 Hz) |
| 9 | `808 Sub Safe` | `Warm` | Macro 45%, Warm 45%, Hard 10%, Comp 30%, LPF 10 kHz, Low Mono On, Sub 100 Hz |
| 10 | `Acid Reso` | `Hard` | Macro 60%, Warm 25%, Hard 55%, Comp 40%, LPF 3.2 kHz (Res 55%) |
| 11 | `Vocal Grit` | `Bright` | Macro 35%, Warm 20%, Hard 10%, Comp 35%, Sub Protect On (120 Hz), Mix 75% |
| 12 | `Lo-Fi Crush` | `Hard` | Macro 55%, Warm 30%, Hard 50%, Comp 50%, LPF 4.5 kHz (Res 25%), Thick On, Sub Off |

## Installation and Build

### Installation

#### Installer (recommended)

1. Download `SD-Blast-v0.2.1-win64-setup.exe` from the Releases page on GitHub and run it.
2. The installer places `SD-Blast.vst3` in the following directory.
   ```text
   C:\Program Files\Common Files\VST3\SD-Audio\SD-Blast.vst3
   ```
   If Windows SmartScreen shows a warning, select "More info" and then "Run anyway".
3. Start the DAW and rescan VST3 plugins.

#### ZIP (manual placement)

1. Download `SD-Blast-v0.2.1-win64-vst3.zip` from the Releases page on GitHub.
2. Extract the zip and place the `SD-Blast.vst3` folder in the following directory.
   ```text
   C:\Program Files\Common Files\VST3\SD-Blast.vst3
   ```
   Placing it in the `SD-Audio` subfolder (`C:\Program Files\Common Files\VST3\SD-Audio\SD-Blast.vst3`) is also acceptable.
3. Start the DAW and rescan VST3 plugins.

### Build

Requirements: CMake 3.22 or later, Visual Studio 2022 (Desktop development with C++ workload) or another C++20 compiler (JUCE 8.0.6 is fetched by CMake `FetchContent`).

#### Windows (Visual Studio 2022)

```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

#### Linux

```sh
cmake -B build
cmake --build build -j4
```

### Tests

```powershell
ctest --test-dir build -C Release --output-on-failure
```

- `BlastEngineTest`: DSP core unit tests (no JUCE dependency, 20 items)
- `ProcessorTest`: processor and editor integration tests (21 items)

## Notes on Specifications

### Directory Structure

```text
SD-Blast/
├── .github/
│   └── workflows/
│       └── build.yml        # Windows / Linux build and tests, ASan/UBSan, pluginval, Release attachment
├── CMakeLists.txt
├── installer/
│   └── SD-Blast.iss         # Windows installer (Inno Setup)
├── LICENSE
├── README.md                # Japanese
├── README.en.md             # English
├── Resources/
│   └── Fonts/               # Audiowide, Share Tech Mono (SIL OFL 1.1)
├── Source/
│   ├── BlastEngine.h        # DSP core
│   ├── PluginEditor.*       # GUI editor
│   ├── PluginProcessor.*    # Audio processor and APVTS
│   ├── StrictParse.h        # Strict locale-independent numeric parsing
│   └── ui/
│       ├── BlastVisualizer.h
│       ├── RetroLookAndFeel.h
│       └── SDCommonUI.h
└── Tests/
    ├── BlastEngineTest.cpp
    └── ProcessorTest.cpp
```

## Notes

- In v0.2.0, Safety Ceiling moved after the `Output` trim. In existing projects with `Output` above 0 and Ceiling enabled, the output peaks become smaller.
- In v0.2.0, oversampling now applies only to the distortion and LPF stages. Peak levels change by about -4.9% at 2x and about -7.6% at 4x.
- This plugin was created with the support of generative AI. Support for environment-specific issues and feature requests may not be available. Pull requests for bug fixes are welcome.
- The author is not responsible for any damage or problems arising from the use of this software.

## License

- **Source code**: [GNU General Public License v3.0](https://www.gnu.org/licenses/gpl-3.0.html) (Copyright (c) 2026 🈂️行, see `LICENSE`)
- **Embedded fonts** (`Audiowide`, `Share Tech Mono`): SIL Open Font License 1.1 (`Resources/Fonts/Audiowide-OFL.txt`, `Resources/Fonts/ShareTechMono-OFL.txt`)
- **JUCE 8**: under the [JUCE license terms](https://juce.com/juce-8-licence/). JUCE 8 is provided under AGPLv3 or a commercial license, and the AGPLv3 conditions apply to binaries of this plugin (VST3) linked with JUCE 8. When redistributing a binary, the AGPLv3 conditions (including providing the corresponding source code) must be met. This note is an organization of the license wording, not legal advice.
