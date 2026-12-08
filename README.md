> This project uses AI-generated code

# OpenToolkit

Alternative to [toolkit-remix](https://github.com/NVIDIAGameWorks/toolkit-remix), supports both [Remix Plus](https://github.com/RemixProjGroup/dxvk-remix) and [OpenRemix](https://github.com/OpenRenderCollective/OpenRemix). Focuses on ease of use, no bloat, and performance. 

## Remix Plus in the viewport

With a Remix Plus checkout (`REMIX_PLUS_INCLUDE_DIR`), the Remix renderer uses the `remix-renderer-plus` worker. After
startup it asks the runtime which material structs it reads and sends only those. A runtime with
`remixapi_QueryStructSupport` (the int line) has the final word: a struct it answers 0 for is never sent. Runtimes
without it (the dev line) are asked through the named `remixapi_Get*Version` exports, and there the sprite sheet and
texture transform structs, which have none, are sent unchecked. What is sent: the sprite sheet struct (emission-only
animation) and the texture transform for opaque and translucent materials, the others for opaque materials only. The
inspector offers the texture transform on glass and water too. Runtime options a runtime does not have
are logged and skipped instead of stopping the render settings. The inspector dims fields the active renderer does
not show, and says which fields (such as the Remix Flags) show in game only; they stay editable, since a mod is
authored for the game's runtime. Material inputs a mod leaves unset show with RTX Remix's defaults
(`rtx_material_data.h`, the same on the stock runtime and both Remix Plus lines), not the MDL's: albedo 0.2, emissive
colour (1, 0.1, 0.1) and a thin-wall thickness of 0.001, which the runtime uses although `AperturePBR_Translucent.mdl`
says 1.0.

The worker builds against the headers of either Remix Plus line. Its texture transform, clear coat and sprite sheet
structs (and the clear coat's version export, looked up by name) are laid out in `native/remix_plus_materials.h`, so
headers that lack them (the int line's, for now) still build; when the headers declare them, CMake defines
`REMIX_PLUS_HEADER_MATERIAL_EXTS` and the layouts are checked against the headers' at compile time.

Remix Plus's API headers include `windows.h`, so `remix-renderer-plus` and `remix_plus_submission_tests` are Windows
programs: on other systems CMake warns and skips them. On Linux they cross-build with clang-cl and an
[xwin](https://github.com/Jake-Shadle/xwin) Windows SDK, as the runtime's own Linux builds do (its
`scripts-common/xwin/clang-cl` wrapper sets the SDK paths from `DXVK_XWIN_ROOT`), and the tests run under Wine:

```sh
CL=<dxvk-remix>/scripts-common/xwin/clang-cl
$CL /std:c++17 /EHsc /O2 /MD /clang:-fuse-ld=lld /DREMIX_PLUS_API=1 /DNOMINMAX \
  /Inative /Ibuild/generated /Ibuild/_deps/json-src/single_include /I<dxvk-remix>/public/include \
  native/renderer_main.cpp native/channel.cpp /Feremix-renderer-plus.exe user32.lib
$CL /std:c++17 /EHsc /O2 /MD /clang:-fuse-ld=lld /DREMIX_PLUS_API=1 /DNOMINMAX \
  /Inative /Ibuild/_deps/json-src/single_include /I<dxvk-remix>/public/include \
  tests/remix_plus_submission_tests.cpp /Feremix_plus_submission_tests.exe
wine remix_plus_submission_tests.exe
```

Add `/DREMIX_PLUS_HEADER_MATERIAL_EXTS=1` with headers that declare the three structs. The Linux editor cannot use
such a worker: its frames reach Godot as Vulkan opaque file descriptors over a Unix socket (SCM_RIGHTS), which a Windows worker under Wine cannot send.

## Remix Logic

Remix Logic graphs (OmniGraph prims under a mesh or light replacement) are edited in the Logic tab beside the
viewport. Pick a graph, or select a captured mesh or light and press New graph. Right-click the canvas (or drag a
wire into empty space) to search the components; a dropped wire connects the node picked for it. Inputs no wire
feeds are edited on the node; a prim target can take the prim selected in the scene. Frame puts a box around the
selected nodes; copy, paste, duplicate and delete use the usual shortcuts. The list under the graph shows what the
runtime would refuse or ignore; activate an entry to go to its node. The document ops (`logic_list`, `logic_describe`, `logic_validate`, `logic_create`, `logic_delete`,
`logic_add_node`, `logic_remove_nodes`, `logic_set_value`, `logic_connect`, `logic_disconnect`, `logic_move`,
`logic_frame`, `logic_copy`, `logic_paste`, `logic_duplicate`) share the project's undo history and report
`scene_update: "logic"`, so the viewport is not redrawn. They write what RTX Remix Toolkit writes and refuse what
the runtime's parser would drop: type mismatches, loops, prim targets outside the graph's replacement, bools as
token text. The validator predicts the parser's errors (missing types, cycles, dangling wires, bad enum values and
more). Moving or duplicating an asset repoints its graphs' wires.

The component catalogue is `app/logic/catalogue`: the 80 `.ogn` schemas of the Remix Plus runtime and its
`remix-logic-catalogue.json`, whose options and game values let the validator flag option writes the runtime refuses
(wrong type, start-up only, `rtx.graph.*`, user settings), costly ones and unknown names, and game value keys it does not
read. Rtx Option Write components need `rtx.graph.enableOptionWrites` and global graphs (`/RootNode/logic`) need
`rtx.graph.enableGlobalGraphs`; both are off by default and the validator says so. `logic_catalogue {path}` loads
another `.ogn` folder or a catalogue JSON file (the runtime's `remix-logic-catalogue.json`, with `components` as an
array or an object); any other JSON is refused. `logic_tests` checks NVIDIA's sample mod
(`tests/fixtures/logic/upstream`) round-trips byte for byte, that every op undoes and redoes to identical text, and
that each parser rule in `tests/fixtures/logic/rules.usda` is reported; `logic_model_tests` checks the validator
without USD.

## Line ends

USD writes `.usda` text with LF line ends. A layer read from a file with CRLF line ends (RTX Remix Toolkit on Windows
writes those) is saved with CRLF again, and so is its copy in a packaged mod, so a save changes only what was
edited. New layers are written with LF. Newlines inside strings are values and are never changed; the one
difference a save may show beyond the edit is USD's spelling of a carriage return inside a multi-line string: a raw
CR in the file comes back as the escape `\r`, which reads as the same value.

## Golden checks

`golden_tests` compares the scene JSON and the exported `mod.usda` of the test fixtures with `tests/fixtures/golden`.
Record them with `golden_tests --record` on a commit that does not change what the toolkit writes, then configure
again to register the test. `remix_plus_submission_tests` (built with `REMIX_PLUS_INCLUDE_DIR`) checks what the Plus
worker chains, without a GPU.
