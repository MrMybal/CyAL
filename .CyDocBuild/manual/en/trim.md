---
id: trim
title: Render a stereo gain
description: Inspect Trim, set a parameter on a specific frame and read the samples.
section: Getting started
order: 3
parent: overview
previous: setup
next: language
revision: 1
---

## Find the entry and parameter {#inspect}

Run these commands from the repository root after [building CyAL](doc:setup#native). Keep this PowerShell session for the remaining exercises. The variable `$cyalc` holds the executable path.

```powershell
$cyalc = "./build/windows-x64/Release/cyalc.exe"
& $cyalc check examples/Trim.cyal
& $cyalc inspect examples/Trim.cyal --format json
```

`check` reports source errors. In the JSON from `inspect`, locate the public entry `Trim`. It connects a stereo input to a `Level` node and exposes the node’s gain as `amount`. The ID is what the host sends, even if a display name changes.

## Read four frames {#render}

Feed constant values of 1 on the left and −0.5 on the right. Ask for unity gain on frame 2.

```powershell
& $cyalc render examples/Trim.cyal --entry Trim --frames 4 --input "1,-0.5" --event 2:amount=1
```

```text
0: 0.5 -0.25
1: 0.5 -0.25
2: 1 -0.5
3: 1 -0.5
```

Each row starts with a frame index, followed by the two output samples. Counting begins at zero. The initial setting halves both channels for exactly two frames. The event applies before the third frame is calculated.

## Change the experiment {#repeat}

Replace `2:amount=1` with `2:amount=0`. Both output channels now go silent at frame 2. Add `--block 2` to put the same event at the start of the next block. The numbers should stay the same. With the full build, add `--engine jit` to compare the native result.

Next, [follow the signal through the graph](doc:graph#path).
