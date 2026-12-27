# UltraChopper

A sampler that repeats a slice of a sample so fast that it becomes a note. It runs as a VST3 instrument (Windows, macOS and Linux), an Audio Unit (macOS) and a standalone program.

Downloads are on the [releases page](https://github.com/asojo66/ultrachopper/releases).

## How to use it

1. Drag an audio file onto the window, or use **Load sample...**. The audio is saved inside the DAW project (for files over 32 MB, only their path is saved). Samples can be up to 5 minutes long. **Default sample** brings back the exhaust sound that comes with the plugin.
2. Choose the window that repeats by dragging its edges or its middle on the waveform. Mouse wheel: zoom. Double click: switch between the window and the whole sample. The red part is what actually gets to sound.
3. Play notes.

| Section | Control | What it does |
|---|---|---|
| Repeat | Pitch from | **Note**: the note in the piano roll sets the frequency. **Manual**: the Freq knob sets it, and notes only trigger the sound. **Sync**: the tempo of the project sets it, and again notes only trigger. |
| | Repeats | **Cut**: each repeat cuts the previous one. **Overlap**: repeats sound on top of each other (up to 32). **Fit**: the whole window is squeezed into each repeat. |
| | Freq | From 0.5 to 5000 Hz. You can type a number (`220`, `1.5k`) or a note (`A2`, with A4 = 440 Hz). |
| | Every | In Sync, how often it repeats: from 8 bars to 1/2048. Very short divisions already sound like a note. |
| | Feel, Multiply | In Sync, triplet or dotted, and how many times faster (x1 to x16). For example, 1/4 with x5 gives quintuplets. |
| | BPM, Project BPM | In Sync, **Project BPM** follows the tempo of the project. Turn it off to set your own with the BPM knob (20 to 400). |
| | Lock to grid | In Sync, repeats follow the position in the song, wherever the note starts. |
| | Tune, Fine | Transposes the notes. |
| Window | Start, Length | The window, which can also be automated. |
| | Fade | Softens the edges of each repeat: low is harsh, high is round. |
| | Formant | Speed of the content: changes the colour without changing the note. It has no effect in Fit. |
| Play | Voices | **Poly** (16 voices), **Mono** or **Legato** (tied notes do not restart the envelope). |
| | Glide, Time | Portamento: off, only between overlapping notes, or always. |
| | Bend, MPE | Pitch bend range, and per-note expression. |
| Vibrato | Rate, Depth, Fade in | Constant vibrato, and how long it takes to come in. |
| | Wheel | Vibrato added by the modulation wheel or aftertouch. |
| Level | Attack, Decay, Sustain, Release | The volume envelope of each note. |
| | Velocity, Gain | How much the velocity of the notes matters, and the output volume. |

MIDI: pitch bend (and its range through RPN 0), aftertouch, MPE, and CCs 1 (modulation), 5, 65 and 84 (portamento), 7 (volume), 10 (pan), 11 (expression), 64 (sustain) and 74 (formant, in MPE).

**FL Studio:** the *slide* and *portamento* notes of its piano roll only work with FL's own instruments. To slide between notes here, set Voices = Legato and Glide = Legato, and overlap the notes.

**Sync:** normally the first repeat sounds with the note, and the rest follow the tempo from there, including its changes.

With **Lock to grid**, repeats run non-stop in time with the project and notes only let them be heard. If a note starts halfway through a repeat, you hear it from that point. It works while the project is playing, and meanwhile pitch bend and vibrato have no effect. With your own BPM, the grid is counted from the start of the song.

The standalone program has no project: with Project BPM on it uses 120, so turn it off to choose another tempo.

## Installing

Copy `UltraChopper.vst3` to:

- Windows: `C:\Program Files\Common Files\VST3`
- macOS: `~/Library/Audio/Plug-Ins/VST3` (and `UltraChopper.component` to `~/Library/Audio/Plug-Ins/Components`)
- Linux: `~/.vst3`

## Building

You need CMake 3.22 or later and Visual Studio 2022 (Windows), Xcode (macOS) or GCC (Linux). JUCE is downloaded automatically.

On Linux you need a compiler with C++20 (GCC 11 or later) and some libraries. On Ubuntu and Debian:

```
sudo apt install g++ git cmake libasound2-dev libjack-jackd2-dev libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxi-dev libxinerama-dev libxrandr-dev libxrender-dev
```

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --parallel 4
```

The results are in `build/UltraChopper_artefacts/Release`.

### Publishing a version

GitHub Actions (`.github/workflows/build.yml`) builds, tests and validates every push on Windows, macOS and Linux. To publish a version:

1. Change the number in the `project(UltraChopper VERSION ...)` line of `CMakeLists.txt` and push it.
2. Create a tag with that same number and push it:

```
git tag v1.0.0
git push origin v1.0.0
```

If everything passes on the three systems, a release appears with a zip for each one. A tag such as `v1.1.0-beta1` is published as a pre-release. The installation text is in `.github/release-notes.md`.

## Code

- `src/dsp`: the sound engine, with no dependencies. `ChopOscillator` makes the repeats, and `Engine` handles notes and MIDI.
- `src/Parameters`: the list of parameters. Their ids are saved in projects, so they must not change.
- `src/PluginProcessor`: connects the engine to the DAW, loads samples and saves the state.
- `src/Layout.h`: where everything is in the window. Both the interface and the artwork use it.
- `src/Theme`: colours, fonts and the drawing of the controls.
- `src/Decor`: the moving parts of the motorcycle: gauge, chain, eyes of the skull and fire from the exhausts.
- `src/WaveformView`, `src/PluginEditor`: the interface.

### Artwork

The motorcycle, the flag, the eagle and the controls are images in `assets/art`, made by `tools/ArtRenderer.cpp`, a small ray tracer. They only need to be rendered again if that file or `src/Layout.h` changes:

```
cmake -S . -B build -DULTRACHOPPER_BUILD_ART_RENDERER=ON
cmake --build build --config Release --target ArtRenderer
build/ArtRenderer_artefacts/Release/ArtRenderer assets/art 2 40
```

It takes several minutes. The numbers are the pixels per unit and the samples per pixel. For a quick try, 2 samples and another folder are enough.

## Use of AI

UltraChopper was made with generative AI. The idea, the features and the artistic direction come from the author, who guided the work through conversation. The source code, the tests, the build workflow and this documentation were written by Claude, Anthropic's AI model, using Claude Code.

- The artwork does not come from an image generator: it is rendered by `tools/ArtRenderer.cpp`, a program that was also written by Claude.
- The default sample is synthesised by the plugin's own code. It is not a recording, nor the output of an audio model.
- The plugin itself contains no AI. It does not connect to any AI service, and it does not send your audio or any other data anywhere.

## Licence

UltraChopper is distributed under the [GNU AGPLv3](LICENSE), like JUCE 9, which it is built with.

The fonts Barlow Condensed (used in the controls) and New Rocker (used in the logo, already drawn in the images) are in `assets/fonts` and use the SIL Open Font License.
