# Building the CyAL manual

Open [Documentation.html](../Documentation/Documentation.html) to read the checked-in manual. Keep the whole `Documentation` directory together. Reading it requires only a browser.

Use Node.js 22 or newer and a built [CyDoc v0.2.0](https://github.com/MrMybal/CyDoc/tree/v0.2.0) checkout. In CyDoc, run `npm ci` and `npm run build`. The script looks for CyDoc next to the CyAL repository. Set `CYDOC_ROOT` to the absolute path of a different built checkout if needed.

From the CyAL root, run both commands. Each validates the manual and writes the export.

```sh
node .CyDocBuild/build.mjs build
node .CyDocBuild/build.mjs check
```

Edit English pages under `manual/en`, increment their `revision` and update `manual/fr` with matching `sourceRevision`, IDs, anchors and graph IDs. Keep the CyDoc license under `assets`. Verify both languages, navigation, search and the Trim graph directly in the offline reader before committing the inputs and the complete export.
