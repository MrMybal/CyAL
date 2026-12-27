---
id: voices
title: Voices and samples
description: Play overlapping notes, compare legato and polyphony, then supply an SFZ instrument.
section: Writing programs
order: 7
parent: language
previous: automation
next: controllers
revision: 1
---

## Start two notes {#synth}

Run the [full build](doc:setup#native) with the [CLI variable](doc:trim#inspect). Note 60 starts on frame 0, then note 67 joins it. The stop on frame 100 targets only the second note.

```powershell
& $cyalc render examples/Synth.cyal --entry Synth --frames 128 --midi 0:noteOn=60,1 --midi 1:noteOn=67,1 --midi 100:noteStop=67
```

In `examples/Synth.cyal` the `Synth` entry assigns up to 16 simultaneous voices to `Tone`. Try `--entry Lead` instead. With one voice in `legato` mode, an overlapping key glides to its pitch without restarting the envelope. Each voice can read its own `note.pitch`, `note.pressure` and `note.pan`.

A release starts the end of a sound. Call `note.end()` when the voice is actually finished. The host receives `CYAL_NOTE_ENDED` when the last voice of that note ends. Assign distinct note IDs to target overlapping presses of the same key.

## Supply a sample bank {#sampler}

Keep `Bell.sfz` and the five WAV files together. The example uses key and velocity zones. `sounds` is the published resource ID.

```powershell
& $cyalc render examples/Sampler.cyal --frames 64 --midi 0:noteOn=64,0.9 --resource sounds=examples/sounds/Bell.sfz
```

Change `64,0.9` to `48,0.3` to select a softer, lower zone. The CLI reports unsupported SFZ operations. It loads the files before processing. In a host, build an immutable `Resource::multisample` off the audio thread, then supply it with `give`. A held note can finish with the old content while a new note starts on the replacement.

For the C API, keep the old storage until `takeBack` returns `CYAL_OK`. Retry `CYAL_NOT_YET` after another block. Reusing the memory earlier can interrupt an active voice.
