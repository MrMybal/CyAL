---
id: modules
title: Native modules and C ABI
description: Build a Windows x64 DLL, inspect its manifest and identify the C entry point.
section: Host integration
order: 11
parent: host
previous: live
next: troubleshooting
revision: 1
---

## Build a DLL {#build}

Use the full Windows build. In the [PowerShell session](doc:trim#inspect), compile a voice into the build directory.

```powershell
& $cyalc build examples/ReferenceVoice.cyal --output build/ReferenceVoice.dll
```

`ReferenceVoice.dll` contains the executable and `ReferenceVoice.dll.json` describes the module, entries, ports, parameters, storage and compiler versions. Read the JSON to present a choice of entries before loading code. An output ending in `.obj` stops before linking.

## Load it in C++ {#load}

Only load modules from a trusted source. The module runs with the host’s permissions. Call `cyal::loadModule(path, error)` from `<cyal/Executable.h>` outside the audio callback. A null result leaves a reason in `error`. Pass a successful result to `Instance::create` with an entry from the manifest, then [prepare and process](doc:host#block). Playback needs no LLVM installation.

## Use the C contract {#abi}

Follow `tests/client/client.c` with `<cyal/Module.h>`. Resolve `cyal_module` as a `CyalModuleFunction`. Request `CYAL_MODULE_ABI` (5 in CyAL 0.8.0). Stop if it returns null. Check each description’s size before reading optional fields.

1. Select the entry. Allocate `memorySize` bytes aligned to `memoryAlignment` and initialize once.
2. Prepare for the host’s sample rate and block bounds. Read latency, tail and required storage.
3. Allocate storage aligned to `CYAL_STORAGE_ALIGNMENT`, start and process blocks. Prepare and start again if the rate changes.
4. Keep the module loaded until all instances and their callbacks have finished.
