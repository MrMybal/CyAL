<table width="100%">
  <tr>
    <td width="300" align="left" valign="top">
      <a href="Documentation/Documentation.html#/en/overview">Manual</a><br>
      <a href="https://github.com/MrMybal/CyAL">GitHub</a><br><br>
      <a href="README.md">English</a> · <a href="README.fr.md">Français</a>
    </td>
    <td width="400" align="center" valign="middle">
      <strong>CyAL</strong><br><sub>CyAudioLanguage</sub><br><code>.cyal</code> · <code>C++20</code>
    </td>
    <td width="300" align="right" valign="top">
      <p><sub>License</sub><br><a href="LICENSE"><strong>MIT</strong></a></p>
      <p><sub>Version</sub><br><a href="VERSION.md"><strong>0.8.0</strong></a><br><sub>In development</sub></p>
    </td>
  </tr>
</table>

<h1 align="center">CyAL</h1>

**CyAL is a language for audio effects, instruments and MIDI controllers.** Write a processor in a `.cyal` file, connect it to other processors in a graph, then run it from the command line or inside a C++20 audio host.

> **In development** · Version [0.8.0](VERSION.md) adds polyphonic voices, per-note expression and sample banks that can change while notes are held. Native compilation targets Windows x64. See [current limits](VERSION.md#limits) and [issues](https://github.com/MrMybal/CyAL/issues).

## From one sample to a graph

The `Level` processor in [Trim.cyal](examples/Trim.cyal) multiplies both stereo channels by one gain. The enclosing effect wires its input and output and publishes `gain` as `amount` for the host.

```text
pub processor Level {
    in  audio<2> x;
    out audio<2> y;
    param float gain = 0.5
        range(0.0, 2.0) id("gain");
    sample { y = x * gain; }
}
```

Use the evaluator to try a change immediately. The JIT runs the same program in memory as machine code. A native module exposes a C interface so another application can play it without the compiler. During live editing, the host can keep the last valid program running while the next one builds.

| Try this | Example |
| --- | --- |
| Automate a sidechain compressor or align a 64-frame lookahead | [Compressor](examples/Compressor.cyal) · [Limiter](examples/Limiter.cyal) |
| Write a filter, delay or reverb | [StereoFilter](examples/StereoFilter.cyal) · [Echo](examples/Echo.cyal) · [Reverb](examples/Reverb.cyal) |
| Import functions from another module | [Chorus](examples/Chorus.cyal) · [Studio](examples/Studio.cyal) |
| Play a polyphonic synth or a multi-zone instrument | [Synth](examples/Synth.cyal) · [Sampler](examples/Sampler.cyal) · [Bell.sfz](examples/sounds/Bell.sfz) |
| Split a keyboard or follow the song clock | [StudioKeys](examples/StudioKeys.cyal) · [Sequencer](examples/Sequencer.cyal) |
| Replace a running program or route notes in a host | [LiveEdit](examples/LiveEdit.cpp) · [SharedKeyboard](examples/SharedKeyboard.cpp) |

---

## Installation

This repository includes the library sources, `cyalc`, examples and the complete offline manual. For the manual alone, open [Documentation.html](Documentation/Documentation.html#/en/overview) in a browser **from the local copy**, keeping the whole `Documentation` folder together. GitHub displays the HTML source. Reading locally requires no Node.js or server.

### Get the source

```powershell
git clone https://github.com/MrMybal/CyAL.git
cd CyAL
```

### Build the evaluator on Windows x64

Use Developer PowerShell for Visual Studio 2022 with the C++20 desktop tools, a Windows SDK and CMake 3.24 or newer. This configuration builds from CyAL sources alone. It supports `Trim`, `cy.math` and imports between source files.

```powershell
cmake -S . -B build/evaluator -G "Visual Studio 17 2022" -A x64 -DCYAL_NATIVE=OFF
cmake --build build/evaluator --config Release
ctest --test-dir build/evaluator -C Release --output-on-failure
```

### Try it

Run from the root of CyAL. The event sets the gain to 1 before frame 2. The CLI writes samples as text and leaves playback to the host.

```powershell
$cyalc = "./build/evaluator/Release/cyalc.exe"
& $cyalc check examples/Trim.cyal
& $cyalc inspect examples/Trim.cyal --format json
```

```powershell
& $cyalc render examples/Trim.cyal --entry Trim --frames 4 --input "1,-0.5" --event 2:amount=1
```

```text
0: 0.5 -0.25
1: 0.5 -0.25
2: 1 -0.5
3: 1 -0.5
```

### Enable the JIT, modules and CyDSP

The full build requires **LLVM 18.1.8** and **CyDSP 0.7.0 or newer** sources. Check the version in the CyDSP `CMakeLists.txt`. Version 0.4.7 on its `main` branch at the time of this CyAL 0.8.0 publication is too old. If you have the required version, place it in `../CyDSP`.

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64
ctest --preset windows-x64
$cyalc = "./build/windows-x64/Release/cyalc.exe"
& $cyalc --version
```

CMake looks in `Program Files/LLVM-18` and `Program Files/LLVM`. Override the defaults with `-DCYAL_LLVM_ROOT=...` and `-DCYAL_CYDSP_SOURCE=...` when configuring. Examples importing `cy.dsp` need this build.

Add `--engine jit` to compare the native result. Preview a graph change without writing to the original file, then compile a voice into a DLL and its JSON manifest.

```powershell
& $cyalc edit examples/Trim.cyal Trim --insert Level second main-level/y result
& $cyalc build examples/ReferenceVoice.cyal --output build/ReferenceVoice.dll
```

<details>
<summary>Compiler variants and optional CyAudioCore adapter</summary>

The other presets include `windows-x64-asan` for AddressSanitizer and `windows-x64-clang` for clang-cl and Ninja in a Visual Studio developer shell. For the adapter test, put CyAudioCore with multi-port support (commit `9a12bcb` or later) in `../CyAudioCore` or set `CYAL_CYAUDIOCORE_SOURCE`. Check the revision in your copy because different revisions share version 0.2.1.

```powershell
cmake --preset windows-x64-cyaudiocore
cmake --build --preset windows-x64-cyaudiocore
ctest --preset windows-x64-cyaudiocore
```

</details>

### Embed CyAL

```powershell
# Use build/windows-x64 for the full build.
cmake --install build/evaluator --config Release --prefix "$PWD/out"
```

Set `CMAKE_PREFIX_PATH` to that absolute installation prefix when configuring your C++ project. Link the target after defining it.

```cmake
find_package(CyAL 0.8 CONFIG REQUIRED)
target_link_libraries(host PRIVATE CyAL::CyAL)
```

Include `<cyal/CyAL.h>`. Use `compile` and `Instance::create`, prepare the instance, then process blocks. See the [complete C++ client](tests/consumer/main.cpp). For a DLL, see [Module.h](include/cyal/Module.h) and the [C host](tests/client/client.c). The installed package supports playback. The LLVM-dependent `CyALNative` target is available in the source build.

---

## License

CyAL uses the [MIT license](LICENSE). When distributing a compiled module, include the CyAL notice and the CyDSP notice if it uses CyDSP. The full installation puts both under `share/CyAL`.

| Component and source | License or text | Use |
| --- | --- | --- |
| [CyDSP](https://github.com/MrMybal/CyDSP) ≥ 0.7.0 | [MIT](https://github.com/MrMybal/CyDSP/blob/main/LICENSE) | DSP primitives in the full build and modules using them |
| [LLVM, Clang, LLD](https://github.com/llvm/llvm-project/tree/llvmorg-18.1.8) 18.1.8 | [Apache 2.0 with LLVM exceptions](https://github.com/llvm/llvm-project/blob/llvmorg-18.1.8/llvm/LICENSE.TXT) | Native code generation, JIT and linking |
| [CyAudioCore](https://github.com/MrMybal/CyAudioCore) | [MIT](https://github.com/MrMybal/CyAudioCore/blob/main/LICENSE) | Optional adapter and test |
| [SplitMix64](https://prng.di.unimi.it/splitmix64.c) · Sebastiano Vigna | Public domain | Mixing steps used by `noise` |
| [CyDoc](https://github.com/MrMybal/CyDoc/tree/v0.2.0) 0.2.0 | [MIT](Documentation/DocData/assets/LICENSE-CyDoc.txt) | Manual reader and interactive graph |
| [Marked](https://github.com/markedjs/marked) · [Prism](https://github.com/PrismJS/prism) · [esbuild](https://github.com/evanw/esbuild) | [MIT](https://github.com/markedjs/marked/blob/v17.0.6/LICENSE.md) · [MIT](https://github.com/PrismJS/prism/blob/master/LICENSE) · [MIT](https://github.com/evanw/esbuild/blob/main/LICENSE.md) | Documentation build via CyDoc |

## References

- [Manual](Documentation/Documentation.html#/en/overview) · [Stereo signal graph](Documentation/Documentation.html#/en/graph/path) · [C++ integration](Documentation/Documentation.html#/en/host/block)
- [Examples](examples) · [Public headers](include/cyal) · [Build the manual](.CyDocBuild/README.md)
- [Language specification](docs/Language.fr.md) · [Live editing](docs/Live.fr.md) · [Measurements](docs/Measurements.fr.md) · [Test guide](docs/Tests.fr.md) (French)
- [Version notes](VERSION.md) · [GitHub](https://github.com/MrMybal/CyAL) · [Issue tracker](https://github.com/MrMybal/CyAL/issues)
