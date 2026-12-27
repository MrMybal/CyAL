---
id: language
title: Write an effect
description: Define a public entry, process a stereo frame and keep state between calls.
section: Writing programs
order: 4
previous: trim
next: graph
revision: 1
---

## Make a small processor {#sample}

Save this as `build/Half.cyal` in UTF-8. Use the [PowerShell variable from the first exercise](doc:trim#inspect).

```text
module demo.half;

pub effect Half {
    in audio<2> x;
    out audio<2> y;
    param float gain = 0.5 range(0.0, 2.0) id("gain");
    sample { y = x * gain; }
}
```

```powershell
& $cyalc check build/Half.cyal
& $cyalc render build/Half.cyal --entry Half --frames 2 --input "0.8,0.2"
```

You should see `0.4 0.1` on both rows. A module names a set of declarations. The `pub` keyword makes `Half` available as an entry point. The `sample` block runs once per frame. Multiplying `audio<2>` by a scalar applies the gain to both channels.

## Carry a value across frames {#state}

To delay the result by one frame, replace the `sample` line with this declaration and block.

```text
state audio<2> previous = 0.0;
sample {
    y = previous;
    previous = x * gain;
}
```

Run the same render again. Frame 0 is silent. Frame 1 contains the scaled input from frame 0. Each instance has its own `state`. For a longer history, follow `examples/Echo.cyal` and size a `delay` from `sampleRate`. Write to it exactly once per frame on every execution path.

## Reuse a module {#imports}

`examples/Chorus.cyal` imports `swing` and `turned` from `studio.tools`, declared in `examples/Studio.cyal`. Run `& $cyalc check examples/Chorus.cyal`. The compiler scans nearby `.cyal` files by module name. Add `--library` once per additional directory. Keep dependencies acyclic and mark reusable declarations `pub`.
