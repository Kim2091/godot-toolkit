# Upstream Remix Logic fixtures

`RemixLogicExamples/` is the logic sample mod of NVIDIA's RTX Remix Sample App, unchanged: `mod.usda` and its
`configs/*.conf`. It ships in the `sample/rtx-remix/mods` folder of NVIDIA's public runtime package
`rtx-remix-remix_runtime@remix-1.6.1` (the package RTX Remix Toolkit's `deps/target-deps.packman.xml` pulls, from the
packman CDN `d1oqksizpb0e3d.cloudfront.net`). `mod.usda` sha256:
`bc59b236403fab92c39fc467635cffc13a3b116180d724c58ea83ab79a8bfba6`. The package's licence (MIT) is
`RemixLogicExamples/LICENSE-rtx-remix-runtime.txt`; the sample folder carries no licence of its own.

It was saved by RTX Remix Toolkit (Kit's OmniGraph writer: `fileFormatVersion (1, 9)`, `NodeGraphNodeAPI`,
`ui:nodegraph:node:*`, `Backdrop` prims), so it is also the reference for the attributes OpenToolkit writes.

Kit wrote it on Windows: its lines end with CRLF, and its multi-line `ui:description` strings hold a raw CR before
each newline. `RemixLogicExamples-lf/mod.usda` is the same mod as USD 25.11 writes it (sha256
`f0ba2ef67000bc5fce692f69b65525717b959e7f98bea7da1ce2e1215ef8a840`): LF line ends, and those CRs spelled as the escape
`\r`. Both hold the same values.

`tests/logic_tests.cpp` opens each and checks the round trip (gate L1 of the Remix Logic plan): saving keeps the file's
line ends, so the layer is written back byte for byte, except that a raw CR inside a multi-line string comes back as
`\r`; saving it untouched does not rewrite it; after one edit, exactly that attribute's line differs.
