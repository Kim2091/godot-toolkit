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

## Remix Plus features

What the toolkit authors for Remix Plus, and where each shows. "Dev" is Remix Plus's dev line
(RemixProjGroup/dxvk-remix `dev` and the batch being prepared for it), "int" its integration line, whose features
follow to dev later. The inspector puts every row below in the material, mesh or light inspector, and the tooltips say
the same. Inputs the game takes only from a plugin's Remix API call, not from a mod (the detail layers, the clear coat
and the pearlescent tint), are dimmed with the note "API only" whatever the renderer: a packaged mod with them does
nothing in game until Remix Plus reads them from USD.

| Feature | What the toolkit writes | Viewport (Remix Plus worker) | In game |
| --- | --- | --- | --- |
| Albedo tint, spec/gloss, texture transform, emission-only sprite sheets, clear coat and pearlescent tint, DLSS control mask | `inputs:albedo_tint`, `inputs:roughness_encoding`, `inputs:specular_metal_*`, `inputs:texture_*`, `inputs:enable_emission_animated_only`, `inputs:clear_coat_weight/_roughness`, `inputs:pearlescent_*`, `inputs:*dlss_control_mask*` | Shown | Dev reads all but the clear coat and pearlescent inputs from a mod; int reads the coat as its OpenPBR coat |
| Second texture coordinate set | `primvars:st1` (`texCoord2f[]`) on a mesh. Model import (FBX, glTF, OBJ) writes a model's second UV channel there; captured and ingested USD meshes keep theirs, through save and packaging | Sent as `remixapi_MeshInfoSecondaryTexcoordEXT` where `remixapi_GetSecondaryTexcoordVersion` is 1 or more | Not yet: the game reads one set per mesh, the first of `primvars:st`, `uv`, `st0`, `st1`, `st2`, `UVMap` (`usd_mesh_importer.cpp`); `st1` beside `st` is ignored. The viewport picks the first set the same way, so a mesh whose first set is `st1` shows no second set |
| Detail layers: a detail normal map and a masked layer on the second set, with vertex colour weights | `inputs:detail_normal_texture`, `_strength`, `_texcoord_scale`; `inputs:layer_mask_texture`, `_channel`, `_strength`; `inputs:layer_albedo`, `_roughness`, `_metallic`, `_texcoord_scale`; `inputs:detail_normal_vertex_weight` (+ `_channel`), `inputs:layer_mask_vertex_threshold` (+ `_channel`), `inputs:layer_mask_edge_width` (opaque materials) | Sent as `remixapi_MaterialInfoOpaqueDetailLayersEXT` (revision 1) and its weights struct (revision 2) | Not yet: the runtime takes detail layers from a plugin's API call only. The inputs are the API's fields in USD spelling, proposed for when it reads them |
| Sky-lit particles | `inputs:sky_lit_particle` | Sent as `remixapi_MaterialInfoOpaqueSkyLitParticleEXT` where the runtime has it | Dev and int batches; released builds before them read it and do nothing |
| Light gobos | `inputs:shaping:gobo:*` (all 24 attributes of the runtime's `LightGobos.md`) on a sphere light; the first one applies the light's shaping without narrowing it | Not shown: dev's `remixapi_LightInfoGoboEXT` (API 1.8) takes the texture as a hash, which the worker does not upload yet | Dev |
| SCCR displacement in world units | Nothing new: `inputs:displace_in/_out` | As before | Dev batch: under `rtx.displacement.enableWorldUnitDepth` the runtime reads them as world units (scaled by `rtx.displacement.referenceWorldUnitsPerUv`); the tooltips say so |
| Energy-conserving BSDF: per-material opt-in and OpenPBR base | `inputs:bsdf_model` (`int`, 0 or 1), `inputs:base_diffuse_roughness`, `inputs:specular_weight`, `inputs:specular_ior` (`float`), `inputs:specular_color` (`color3f`), opaque materials | Not shown | Only Remix Plus builds with the energy-conserving BSDF, which is in review (RemixProjGroup/dxvk-remix #70), not on dev yet. Labelled so in the inspector. Names, types, ranges and defaults are that change's. `bsdf_model` 1 acts when the runtime's `rtx.opaqueMaterial.energyConservingBsdf.mode` is 1 (opt-in materials only) |
| OpenPBR coat extras, fuzz, film IOR (upcoming) | `inputs:clear_coat_color/_ior/_darkening/_weight_texture/_weight_texture_channel/_roughness_ramp_min/_max`, `inputs:fuzz_weight/_color/_roughness`, `inputs:thin_film_ior` | Not shown | Int only; later steps of the BSDF port bring them to dev, and their names are not final. Marked "Remix Plus (upcoming)" and dimmed; some defaults (`clear_coat_ior` 1.6, `clear_coat_darkening` 1) may still change |
| Dielectric specular and specular occlusion | `inputs:dielectric_specular`, `inputs:dielectric_specular_direct_only`, `inputs:specular_occlusion_constant/_strength` (opaque materials) | Not shown (the worker does not send their API structs yet) | Dev, while `rtx.hostImport.enableMaterialDielectricSpecular` (and `...DirectOnly`) or `rtx.specularOcclusion.enable` is on |

The Remix Logic catalogue (`app/logic/catalogue`) is the dev line's (`f65f308e`), with all 1676 options. In the Logic tab, an
Rtx Option component's option name completes from the options of its type (a write leaves out those the runtime
refuses to write), and a Game Value component's key from the keys of its type: type words of the name, pick from the
list. Runtime options that are not on the dev line yet (the energy-conserving BSDF's mode, wetness) are not in it.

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

Add `/DREMIX_PLUS_HEADER_MATERIAL_EXTS=1` with headers that declare the three structs (the dev line's, which also
declare the second texture coordinate set and the detail layers, checked the same way), and
`/DREMIX_PLUS_HEADER_SKY_LIT_PARTICLE=1` with headers that declare `remixapi_MaterialInfoOpaqueSkyLitParticleEXT`
(the dev and int batches'). CMake detects both. The Linux editor cannot use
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
