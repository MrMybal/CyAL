---
id: controllers
title: MIDI and transport
description: Split a keyboard, control track volume and follow a simulated song clock.
section: Writing programs
order: 8
parent: language
previous: voices
next: host
revision: 1
---

## Split the keyboard {#split}

`StudioKeys` emits actions for the host. Run this in the [example session](doc:trim#inspect). The prefixes `keys/` and `surface/` choose two different MIDI inputs.

```powershell
& $cyalc render examples/StudioKeys.cyal --entry StudioKeys --frames 6 --midi 1:keys/noteOn=48,0.75 --midi 3:surface/control=21,0.25
```

```text
1 bass.noteOn(60, 0.75, 1)
3 track/selected/volume.set(0.25)
3 surface.consume, event 1
```

The split defaults to key 60. The bass receives key 48 transposed up by 12 semitones. Control 21 requests a volume change and consumes the original event. Try a key above 60 to see a lead action.

## Release the right note {#release}

Use `NoteRouter` in the host to remember the output that each input started. If transposition changes before release, stop the original pitch. `examples/SharedKeyboard.cpp` demonstrates the same rule with two keyboards, a control surface and an application, all simulated.

## Follow the song {#transport}

Run `& $cyalc render examples/StudioKeys.cyal --entry Metronome --frames 24001 --tempo 120 --rate 48000`. Playback starts on frame 0 in 4/4. The next beat falls 24,000 frames later. The program accents the first beat of the bar.

For block processing, send transport changes in `BlockEvents::song`. At the same frame the engine applies transport, parameters, controls, MIDI and single-note modulation in that order, then computes the sample.
