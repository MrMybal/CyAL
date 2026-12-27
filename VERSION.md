# CyAL 0.8.0

**In development** · [Français](VERSION.fr.md) · [Build and run](README.md)

## Instruments and expression

- [Synth.cyal](examples/Synth.cyal) demonstrates polyphonic voices, unison, voice stealing and a legato lead. Per-note expression can change pitch, pressure, timbre, volume and pan independently.
- [Sampler.cyal](examples/Sampler.cyal) plays zones by key, velocity, sequence and release. A note can finish with the resource it started on after the host switches banks.
- `cyalc render` accepts `--voices` and `--resource`. Use the [Bell instrument](examples/sounds/Bell.sfz) with its five WAV files to try a multi-zone resource.

## Host compatibility

The CMake package accepts the same minor version. Request `CyAL 0.8`. The [C module contract](include/cyal/Module.h) uses ABI 5. Rebuild modules that do not match the host ABI. The full build uses LLVM 18.1.8 and CyDSP 0.7.0 or later.

<a id="limits"></a>

## Current limits

- Native compilation and the separate compiler process target Windows x64.
- The host provides device I/O, MIDI decoding and the user interface. The CLI renders numbers. The graph API edits source text and layout.
- Resources must fit in memory. The SFZ reader supports a subset of operations and reports ignored ones.
- MIDI cables between two internal nodes and control-rate connections between internal nodes are outside the 0.8.0 language.

[Instrument guide](Documentation/Documentation.html#/en/voices) · [Issue tracker](https://github.com/MrMybal/CyAL/issues)
