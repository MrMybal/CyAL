---
id: live
title: Edit during playback
description: Keep the last valid program running while a background process builds a replacement.
section: Host integration
order: 10
parent: host
previous: host
next: modules
revision: 1
---

## Watch a live edit {#demo}

With the full Windows build and tests enabled, run the simulated host.

```powershell
./build/windows-x64/tests/Release/CyALLiveEdit.exe ./build/windows-x64/Release/cyalc.exe ./build/live-cache
```

It sets a gain of 0.25, enters an incomplete expression, corrects the value to 0.75 and returns to 0.25. While the text is invalid, the previous gain stays audible in the simulated stream. Run it again to see the module cache in use.

## Publish a revision {#publish}

1. On the control thread, edit a `Document`. Read diagnostics and publish only when `isValid()` is true and the program has changed. A comment or card move can reuse the same program.
2. Call `Player::publish` with the program and revision. If accepted, submit the same pair and a document ID to `Builder::request`. Playback can already use the evaluator.
3. Poll `Builder::next` on the control thread. Publish the returned executable with its original revision. Keep playing the evaluator if compilation fails.
4. Call `collect()` periodically on the control thread. The audio thread calls `process` on preallocated blocks. Stop audio before destroying the player.

## Control the transition {#state}

Changing engines for the same program preserves the signal. A different program inherits compatible state by path and format and crossfades for 20 ms by default. Long delays may take several blocks to fill first. A changed audio port layout requires a new player and new connections. Check the returned `PublishStatus` before proceeding.

Use `Start::nextMark` with a marked frame for a beat-aligned transition. `goBack()` returns to the previous program or cancels an unstarted revision. The cache contains executable code. Choose a directory controlled by the host user.
