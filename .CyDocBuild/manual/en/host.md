---
id: host
title: Embed the C++ library
description: Install the CMake package, compile a source file and process a block in place.
section: Host integration
order: 9
previous: controllers
next: live
revision: 1
---

## Link your host {#install}

After the [Windows build](doc:setup#native), install to a local prefix.

```powershell
cmake --install build/windows-x64 --config Release --prefix "$PWD/out"
```

Pass that absolute `out` path as `CMAKE_PREFIX_PATH` when configuring your C++20 project. Add these lines after creating the `host` target.

```cmake
find_package(CyAL 0.8 CONFIG REQUIRED)
target_link_libraries(host PRIVATE CyAL::CyAL)
```

## Process a mono block {#block}

The complete example in `tests/consumer/main.cpp` defines a mono `Gain` with one parameter at index 0. This helper accepts that source and a four-sample array. Pass four ones to get `0.5, 0.5, 1, 1`.

```cpp
#include <cyal/CyAL.h>

bool renderGain(const cyal::SourceFile& source, float (&samples)[4]) {
    const auto result = cyal::compile(source);
    if (!result.program) return false;
    auto instance = cyal::Instance::create(result.program, "Gain");
    if (!instance || !instance->prepare({48000, 4, 1})) return false;

    const float* in[] = {samples};
    float* out[] = {samples};
    const cyal::ParameterEvent events[] = {{2, 0, 1.0}};
    return instance->process(in, out, 4, events).status == cyal::ProcessStatus::ok;
}
```

`compile` returns a program and diagnostics. If the program is null, show each diagnostic with `cyal::format`. The name passed to `create` must be a public entry. `prepare` sets the sample rate, maximum frames per block and event capacity per list. The event sets parameter 0 to unity at frame 2.

## Separate setup and audio {#threads}

For a running audio host, compile, create and prepare **once outside the audio callback**. Reuse the instance for successive blocks. Allocate one pointer per channel in port order. Process an instance on one thread at a time. Check `ProcessResult::status`, non-finite flags and the output action capacity. Sort events within each list. An offset equal to the block length belongs to the next block at offset zero.

Use `Library::finder()` to resolve imports. Use [Player](doc:live#publish) when edits must take effect during playback or [load a native module](doc:modules#load) to skip compilation in the host.
