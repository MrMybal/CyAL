---
id: troubleshooting
title: Read diagnostics
description: Locate a bad port, fix an import, or diagnose an empty output or refused block.
section: Reference
order: 12
previous: modules
next:
revision: 1
---

## Find the failing declaration {#diagnostics}

Run `& $cyalc check examples/Trim.cyal --format json` with [the CLI](doc:trim#inspect), substituting your file. Exit code 0 means success, 1 means source errors, and 2 means a bad command or unreadable file. `describe` lists the words, functions, types and diagnostic codes for the current compiler.

Read the file and location before editing. `line`, `column` and `length` count characters. `begin` and `end` are byte offsets from zero. Read the related notes, apply all parts of one proposed correction together, then check again.

| Code | Check | Remedy |
| --- | --- | --- |
| CY0305 | Unknown name or module | Match the module declaration and add the [library directory](doc:language#imports) |
| CY0402 | Channel count mismatch | Match the ports or explicitly convert the signal |
| CY0501 | Feedback without a delay | Keep the feedback inside one processor with [state](doc:language#state) |
| CY0502 | An input already has a cable | Disconnect the old source before adding another |
| CY0551 | Unused or unconnected endpoint | Check the graph and resource IDs. This is a warning |

## Check the signal {#silence}

If an instrument gives silence, confirm that a note arrives, that `--entry` selects the right instrument and that the [resource ID](doc:voices#sampler) matches. The CLI writes samples to the terminal. Route buffers through your host to listen on an audio device.

If `process` refuses a block, inspect `status`. Compare the frame and event counts against `prepare`, count channels rather than ports and check for events at the block end. If JIT alone fails, confirm that the full build can find LLVM 18.1.8 and `LLVM-C.dll`.
