---
id: setup
title: Build the tools
description: Prepare a Windows x64 build and choose between native code and the standalone evaluator.
section: Getting started
order: 2
parent: overview
previous: overview
next: trim
revision: 2
---

If you only have CyAL, start with the [standalone evaluator](doc:setup#evaluator). Check the version in the CyDSP CMakeLists.txt before choosing the full build. Version 0.4.7 is too old.

## Full Windows x64 build {#native}

Use Developer PowerShell for Visual Studio 2022 with the C++ desktop tools, a Windows SDK and CMake 3.24 or later. Put CyDSP 0.7.0 or newer next to CyAL. Install LLVM 18.1.8 with `clang++.exe`, `llvm-objcopy.exe`, `LLVM-C.dll` and `lld-link.exe` in its `bin` folder.

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64
ctest --preset windows-x64
./build/windows-x64/Release/cyalc.exe --version
```

The last line should print `cyalc 0.8.0`. CMake looks for LLVM under `Program Files/LLVM-18` and `Program Files/LLVM`. For other locations, add `-DCYAL_LLVM_ROOT="path/to/LLVM"` and `-DCYAL_CYDSP_SOURCE="path/to/CyDSP"` to the configure command. Use the installation root for LLVM and the source root for CyDSP.

## Evaluator only {#evaluator}

For a smaller build, use a separate directory. This configuration needs a C++20 compiler and CMake. It handles `Trim`, `cy.math` and imports of other CyAL files. Examples that import `cy.dsp` need the full build, as do the JIT and module compiler.

```powershell
cmake -S . -B build/evaluator -G "Visual Studio 17 2022" -A x64 -DCYAL_NATIVE=OFF
cmake --build build/evaluator --config Release
ctest --test-dir build/evaluator -C Release --output-on-failure
```

In the [first exercise](doc:trim#inspect), change `windows-x64` to `evaluator` in the path to `cyalc.exe`.
