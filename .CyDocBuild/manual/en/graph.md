---
id: graph
title: Edit a signal graph
description: Follow the stereo path, insert a node and verify the resulting gain.
section: Writing programs
order: 5
parent: language
previous: language
next: automation
revision: 1
---

## Follow one frame {#path}

In `examples/Trim.cyal` the first cable carries both channels from `source` to `level.x`. The second takes `level.y` to `result`. Select the middle node for a link to the sample values. The text view lists every connection.

```graph
{
  "id": "trim-flow",
  "title": "Trim · stereo signal path",
  "nodes": [
    {
      "id": "source", "title": "Input · source", "x": 0, "y": 0,
      "description": "The host supplies the left and right channels.",
      "outputs": [{"id":"source","label":"source","type":"audio"}]
    },
    {
      "id": "main-level", "title": "Level · main-level", "x": 300, "y": 0,
      "description": "The amount parameter scales both samples in the frame.",
      "inputs": [{"id":"x","label":"x","type":"audio"}],
      "outputs": [{"id":"y","label":"y","type":"audio"}],
      "link": "doc:trim#render"
    },
    {
      "id": "result", "title": "Output · result", "x": 600, "y": 0,
      "description": "The processed signal returns to the host.",
      "inputs": [{"id":"result","label":"result","type":"audio"}]
    }
  ],
  "links": [
    {"from":["source","source"],"to":["main-level","x"]},
    {"from":["main-level","y"],"to":["result","result"]}
  ]
}
```

The source calls the node `level`. Its stable ID is `main-level`. Use the ID for editing, and `amount` for automation. A cable must connect ports with matching channel counts.

## Insert a second gain {#insert}

Preview the change in the [same PowerShell session](doc:trim#inspect).

```powershell
& $cyalc edit examples/Trim.cyal Trim --insert Level second main-level/y result
```

The printed program now connects `level.y` to `second.x` and `second.y` to `result`. The original file stays intact. To hear the effect numerically, save the edit on a fresh copy.

```powershell
Copy-Item examples/Trim.cyal build/TwoGains.cyal
& $cyalc edit build/TwoGains.cyal Trim --insert Level second main-level/y result --write
& $cyalc render build/TwoGains.cyal --entry Trim --frames 1 --input "1,-0.5"
```

Expect `0: 0.25 -0.125`. Each gain starts at 0.5, so a signal passes through two halvings. Only the original gain is exposed as `amount`.

## Keep an edit reversible {#undo}

`cyalc edit` applies its operations as a group. With `--write` it saves a valid result and uses a separate `.layout` file for card positions. In an editor use `Document` to undo a group, keep comments and continue playing the [last valid program](doc:live#publish) during a correction.
