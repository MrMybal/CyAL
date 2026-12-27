---
id: overview
title: CyAL in practice
description: Choose an example, run a processor or add the engine to an audio host.
section: Getting started
order: 1
previous:
next: setup
revision: 1
---

CyAL describes how an audio processor transforms samples and responds to events. A host supplies blocks of audio, notes and controls. The `cyalc` tool lets you try the same program in a terminal and read each output frame as numbers.

## Start with a task {#start}

| Goal | Start here | What to look for |
| --- | --- | --- |
| Run your first effect | [Build the tools](doc:setup#native) and [render Trim](doc:trim#render) | The gain changes on frame 2 |
| Connect two effects | [Edit a graph](doc:graph#insert) | Two half gains produce a quarter gain |
| Vary a setting over time | [Automate a compressor](doc:automation#ramps) | The control output follows the gain reduction |
| Play an instrument | [Load a sample bank](doc:voices#sampler) | Each note selects a zone by key and velocity |
| Connect a keyboard | [Route events](doc:controllers#split) | Middle C separates bass and lead |
| Embed CyAL | [Process a block in C++](doc:host#block) | A preallocated buffer receives the result |

## Choose an engine {#engines}

The evaluator runs the checked program immediately. Use the JIT to run machine code in memory, or [build a module](doc:modules#build) for a separate Windows x64 host. A [live editor](doc:live#publish) can start on the evaluator while the compiler works in the background.

The examples assume PowerShell at the repository root. The full build supports all paths in this guide. CyAL 0.8.0 provides a library and a console tool. The host supplies the graphical interface, device access and MIDI decoding.
