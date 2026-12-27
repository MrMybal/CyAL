---
id: automation
title: Ramps and modulation
description: Drive a compressor from the host and interpret its control output.
section: Writing programs
order: 6
parent: language
previous: graph
next: voices
revision: 1
---

## Set the base and the modulation {#ramps}

Use [the CLI](doc:trim#inspect) to set an instant attack and move the threshold over four frames. At frame 4, start a second ramp that subtracts 0.5 from the compression amount.

```powershell
& $cyalc render examples/Compressor.cyal --frames 9 --unconnected side --event 0:attack=0.0 --event 0:threshold=0.5,4 --modulation 4:amount=-0.5,4
```

| Frame | Left | Right | Reduction |
| --- | --- | --- | --- |
| 0 | 0.4375 | 0.4375 | 0.5625 |
| 4 | 0.625 | 0.625 | 0.375 |
| 8 | 0.875 | 0.875 | 0.125 |

With the default input of 1, each audio output plus the reduction equals 1. The last column is a control signal. Save the base setting in a preset. Modulation is added separately, and the result is limited to the declared range.

## Select the detector input {#side}

`--unconnected side` makes the compressor listen to its main input. Remove that option and pass `--input "1,1,0,0"`. The first pair carries the sound, the second is a connected, silent sidechain. The gain now stays at 1. Hosts report this distinction with `CYAL_UNCONNECTED` and `CYAL_SILENT`.

## Describe the controls {#metadata}

Use `unit`, `group`, `range` and `scale` to describe a setting to the host. A positive logarithmic range suits a frequency. `smooth` specifies a time in seconds. A `derived` coefficient follows its inputs as they change, including during a ramp. See `examples/StereoFilter.cyal` for per-channel filter state.
