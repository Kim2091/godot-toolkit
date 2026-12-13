> This project uses AI-generated code

# OpenToolkit

Alternative to [toolkit-remix](https://github.com/NVIDIAGameWorks/toolkit-remix), supports both [Remix Plus](https://github.com/RemixProjGroup/dxvk-remix) and [OpenRemix](https://github.com/OpenRenderCollective/OpenRemix). Focuses on ease of use, no bloat, and performance. 

## Remix Plus in the viewport

With Remix Plus's API headers (`REMIX_PLUS_INCLUDE_DIR`, the `public/include` folder of a
[Remix Plus](https://github.com/RemixProjGroup/dxvk-remix) checkout), the Remix renderer uses the `remix-renderer-plus`
worker. After startup it asks the runtime which of Remix Plus's material structs it reads and sends only those.
`remixapi_QueryStructSupport` has the final word where the runtime has it: a struct it answers 0 for is never sent.
Older Remix Plus builds without it are asked through the named `remixapi_Get*Version` exports, and there the sprite
sheet and texture transform structs, which have none, are sent unchecked. The sprite sheet struct (emission-only
animation) and the texture transform go with opaque and translucent materials, the others with opaque materials only.
The inspector offers the texture transform on glass and water too. Runtime options a runtime does not have are logged
and skipped instead of stopping the render settings.

Where the runtime reads the OpenPBR struct, the worker sets `rtx.opaqueMaterial.energyConservingBsdf.mode` to 2
("All opaque materials"), the runtime's default: every opaque material is shaded by the energy-conserving BSDF and
shows its OpenPBR inputs, as in a game that leaves the mode alone. The worker sets it because Remix Plus builds from
before that default start at Legacy. A project whose `rtx.conf` sets the mode to 0 (Legacy) or 1 (only materials
with BSDF Model "Energy-conserving") looks different in game for the materials that stay on the legacy BSDF.

The inspector dims fields the active renderer does not show, and says which fields (such as the Remix Flags) show in
game only; they stay editable, since a mod is authored for the game's runtime. Material inputs a mod leaves unset
show with RTX Remix's defaults (`rtx_material_data.h`, the same on the stock runtime and on Remix Plus), not the
MDL's: albedo 0.2, emissive colour (1, 0.1, 0.1), a thin-wall thickness of 0.001 (which the runtime uses although
`AperturePBR_Translucent.mdl` says 1.0) and a clear coat roughness of 0.05.

## Remix Plus features

What the toolkit authors for Remix Plus, and where each shows, checked against Remix Plus `dev` at `1ee4a2c` (Remix
API 1.12). Every row is in the material, mesh or light inspector, and the tooltips say the same. Inputs the game takes
only from a plugin's Remix API call, not from a mod (the detail layers), are dimmed with the note "API only" whatever
the renderer: a packaged mod with them does nothing in game until Remix Plus reads them from USD.

| Feature | What the toolkit writes | Viewport (Remix Plus worker) | In game |
| --- | --- | --- | --- |
| Albedo tint, spec/gloss, texture transform, emission-only sprite sheets, DLSS control mask | `inputs:albedo_tint`, `inputs:roughness_encoding`, `inputs:specular_metal_*`, `inputs:texture_*`, `inputs:enable_emission_animated_only`, `inputs:*dlss_control_mask*` | Shown | Yes |
| Clear coat and pearlescent tint | `inputs:clear_coat_weight/_roughness`, `inputs:pearlescent_color/_weight/_exponent` (opaque materials) | Sent as `remixapi_MaterialInfoOpaqueClearCoatEXT` | Yes, with the legacy BSDF and the energy-conserving one. An unset coat roughness is 0.05 |
| Energy-conserving BSDF: per-material opt-in and OpenPBR inputs | `inputs:bsdf_model` (`int`, 0 or 1); `inputs:base_diffuse_roughness`, `inputs:specular_weight`, `inputs:specular_ior` (`float`), `inputs:specular_color` (`color3f`, also the F82 metal tint); the coat's `inputs:clear_coat_color` (`color3f`), `_ior`, `_darkening`, `_roughness_ramp_min/_max` (`float`), `_weight_texture` (asset) and `_weight_texture_channel` (`int`); `inputs:fuzz_weight`, `_roughness` (`float`), `inputs:fuzz_color` (`color3f`); `inputs:thin_film_ior` (`float`). Opaque materials | Sent as `remixapi_MaterialInfoOpenPbrEXT` (API 1.12) where the runtime reports it, all but the coat weight map (the API takes it only as a texture made through `CreateTexture`) | Where the energy-conserving BSDF shades the material: the runtime's `rtx.opaqueMaterial.energyConservingBsdf.mode` is 2 by default, every opaque material; at 1 only materials with `bsdf_model` 1 use it, and a project that sets 0 (Legacy) keeps the legacy look. Names, USD types, ranges and defaults are the runtime's |
| Thin-walled transmission | Nothing new: `inputs:subsurface_measurement_distance` at 0.05 or less, with the single scattering albedo and its map | As before | Where the energy-conserving BSDF shades the material (every opaque material by default), it replaces the legacy thin-opaque model; the tooltip says so |
| Dielectric specular and specular occlusion | `inputs:dielectric_specular`, `inputs:dielectric_specular_direct_only`, `inputs:specular_occlusion_constant/_strength` (opaque materials) | Not shown (the worker does not send their API structs yet) | While `rtx.hostImport.enableMaterialDielectricSpecular` (and `...DirectOnly`) or `rtx.specularOcclusion.enable` is on |
| Second texture coordinate set | `primvars:st1` (`texCoord2f[]`) on a mesh. Model import (FBX, glTF, OBJ) writes a model's second UV channel there; captured and ingested USD meshes keep theirs, through save and packaging | Sent as `remixapi_MeshInfoSecondaryTexcoordEXT` where `remixapi_GetSecondaryTexcoordVersion` is 1 or more | Not yet: the game reads one set per mesh, the first of `primvars:st`, `uv`, `st0`, `st1`, `st2`, `UVMap` (`usd_mesh_importer.cpp`); `st1` beside `st` is ignored. The viewport picks the first set the same way, so a mesh whose first set is `st1` shows no second set |
| Detail layers: a detail normal map and a masked layer on the second set, with vertex colour weights | `inputs:detail_normal_texture`, `_strength`, `_texcoord_scale`; `inputs:layer_mask_texture`, `_channel`, `_strength`; `inputs:layer_albedo`, `_roughness`, `_metallic`, `_texcoord_scale`; `inputs:detail_normal_vertex_weight` (+ `_channel`), `inputs:layer_mask_vertex_threshold` (+ `_channel`), `inputs:layer_mask_edge_width` (opaque materials) | Sent as `remixapi_MaterialInfoOpaqueDetailLayersEXT` (revision 1) and its weights struct (revision 2) | Not yet: the runtime takes detail layers from a plugin's API call only. The inputs are the API's fields in USD spelling, proposed for when it reads them |
| Hide texture repetition (hex tiling) | `remix_category:hex_tiling` (`bool`) on a mesh. The same checkbox on a material writes it on every mesh of the project and its capture that uses the material; meshes only other captures have are not tagged. To tag a texture wherever it appears, add it to `rtx.hexTilingTextures` in the runtime's own menu | Sent as instance category bit 30. The game's `rtx.hexTilingTextures` list is applied too | With Remix Plus API 1.13 or newer; older builds ignore it |
| Sky-lit particles | `inputs:sky_lit_particle` | Sent as `remixapi_MaterialInfoOpaqueSkyLitParticleEXT` where the runtime has it | Yes; older builds read it and do nothing |
| Light gobos | `inputs:shaping:gobo:*` (all 24 attributes of the runtime's `LightGobos.md`) on a sphere light; the first one applies the light's shaping without narrowing it | Not shown: `remixapi_LightInfoGoboEXT` (API 1.8) takes the texture as a hash, which the worker does not upload yet | Yes |
| SCCR displacement in world units | Nothing new: `inputs:displace_in/_out` | As before | Under `rtx.displacement.enableWorldUnitDepth` the runtime reads them as world units (scaled by `rtx.displacement.referenceWorldUnitsPerUv`); the tooltips say so |

The Remix Logic catalogue (`app/logic/catalogue`) is the runtime's from Remix Plus `dev` at `1ee4a2c`, with all 1785
options. In the Logic tab, an Rtx Option component's option name completes from the options of its type (a write
leaves out those the runtime refuses to write), and a Game Value component's key from the keys of its type: type
words of the name, pick from the list.

The worker builds against the headers of any Remix Plus build. Remix Plus's own material structs are laid out in
`native/remix_plus_materials.h` (and the version exports are looked up by name), so headers that lack them still
build. When the headers declare them, CMake defines `REMIX_PLUS_HEADER_MATERIAL_EXTS` (texture transform, clear coat,
sprite sheet, second texture coordinate set, detail layers), `REMIX_PLUS_HEADER_SKY_LIT_PARTICLE` and
`REMIX_PLUS_HEADER_OPEN_PBR`, and the layouts are checked against the headers' at compile time.

Remix Plus's API headers include `windows.h`, so `remix-renderer-plus` and `remix_plus_submission_tests` are Windows
programs: on other systems CMake warns and skips them. On Linux they cross-build with clang-cl and an
[xwin](https://github.com/Jake-Shadle/xwin) Windows SDK, as the runtime's own Linux builds do (its
`scripts-common/xwin/clang-cl` wrapper sets the SDK paths from `DXVK_XWIN_ROOT`), and the tests run under Wine.
`python scripts/bootstrap.py remix-plus --remix-plus-source <dxvk-remix>` does this on Linux (next section); by hand:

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

Add `/DREMIX_PLUS_HEADER_MATERIAL_EXTS=1`, `/DREMIX_PLUS_HEADER_SKY_LIT_PARTICLE=1` and
`/DREMIX_PLUS_HEADER_OPEN_PBR=1` with headers that declare those structs (current Remix Plus `dev` declares all of
them); CMake and `bootstrap.py` detect them.

## Remix Plus on Linux

Remix Plus's runtime is a Windows `d3d9.dll`, so the Linux editor runs the Windows worker under Wine and shows its
frames in the viewport like any other renderer's:

```sh
export DXVK_XWIN_ROOT=<xwin Windows SDK>     # as for the runtime's own Linux build
python scripts/bootstrap.py remix-plus --remix-plus-source <built Remix Plus checkout>
python scripts/bootstrap.py run
```

`remix-plus` builds the editor, cross-builds `build/remix-renderer-plus.exe` and registers the checkout's
`_output/d3d9.dll` as the Remix renderer's runtime. When the Remix renderer's runtime is a `.dll`, the editor starts
that worker with Wine (`wine` on the `PATH`, or `REMIX_WINE`). Without `WINEPREFIX` the worker gets a Wine prefix of
its own in the editor's data folder, created on first use (which takes about a minute); with it, that prefix is
used. Wine needs a working Vulkan driver; nothing has to be installed into the prefix.

How the frames get to the editor. The native Linux worker hands Godot a Vulkan image and two semaphores as file
descriptors over a Unix socket (`native/shared_frame.h`). A Windows program under Wine cannot: Wine gives it Windows
handles, and the file descriptors behind a Vulkan image exist only on the Linux side of the process. So the editor
loads a small Vulkan layer into the worker, `VK_LAYER_OPENTOOLKIT_frame_relay` (`native/frame_relay_layer.cpp`, built
as `build/frame_relay/`). The Vulkan loader Wine uses puts it below Wine's own Vulkan translation, where it sees the
real device. When the runtime creates its device, the layer creates the shared image and the semaphores there, as
the native runtime does, and sends them to the editor's socket. For each frame the editor asks for, it copies the
presented image into the shared image on the GPU, waits until the copy is done, and lets the present go on to the
worker's hidden window. The editor side is unchanged: it imports the same descriptor and copies the image when
"ready" is signaled.

The runtime presents on a thread of its own, after the worker's `Present` call has returned, and may present more
or fewer images than the editor asked for. The editor may wait on "ready" only for a copy that was really
submitted, so the worker and the layer count: a small file beside the socket (`<socket>.frames`) holds the number
of frames the worker asked for and the number the layer copied. The layer copies a present only when one is asked
for, and the worker answers a frame request only when the copy is there (`shared_frame` in the answer says whether
it is; the editor waits for the shared image only then). If the layer has to stop, the worker reports its reason.

The layer is enabled only for the worker the editor starts, through `VK_INSTANCE_LAYERS` and `VK_ADD_LAYER_PATH` in
that process's environment, and does nothing without `OPENTOOLKIT_FRAME_CHANNEL`. It writes `ok` or the reason it
could not share frames beside the socket; if it could not (or the layer is missing), the worker shows its preview in
its own window and the status line says why. `OPENTOOLKIT_FRAME_RELAY_LOG=1` makes it report the cost of its copies
in the renderer log.

The copy takes 0.02 to 0.06 ms of the worker's time a frame to record and submit (960x540, RTX 5080, measured with
`OPENTOOLKIT_FRAME_RELAY_LOG=1`). The layer then waits until the GPU has finished it: 0.04 to 0.1 ms after a cheap
frame (the runtime's progress screen), 1 to 4 ms with a path-traced scene, because the copy is queued behind the
frame's own rendering.

On a first run the runtime compiles its shaders and shows its progress screen in the viewport until they are ready.
That can take 10 minutes or more (one pipeline, `composite_sky_provider`, took most of it on the test machine); later
runs start from the caches in well under a second.

`bootstrap.py gpu-test` runs two tests of this when the worker is built. `app/tests/remix_plus_viewport_smoke.gd`
checks that the viewport shows the shared frames and that an edit of an energy-conserving BSDF input (fuzz) changes
the image. `app/tests/remix_plus_handover_stress.gd` keeps one session busy: a material edit per frame, bursts of
edits right behind an edited frame, output size changes and a worker restart, with frames arriving throughout.

Limits: DLSS needs NVIDIA's NGX libraries in the Wine prefix (Proton ships them; plain Wine does not), otherwise the
runtime falls back to its other upscalers. A runtime that presents in an sRGB swapchain format other than
`R8G8B8A8_SRGB` shows darker than it is (the layer logs it); Remix Plus presents in `R8G8B8A8_UNORM`, which is
copied as it is. The portable package does not include the Plus worker.

## Lights in fog and haze

A light's "Show in fog and haze" checkbox leaves it out of fog and haze while it still lights surfaces, and "Fog and
haze strength" sets how strongly it shows there (1 is normal). Both are one attribute, `inputs:volumetric_radiance_scale`
(`float`, 0 to 65504, default 1): unchecked is 0, and checking it again brings back the last strength, or 1 when the
project was reopened since. It is written only once changed, and works on lights you add and on captured lights a mod
overrides. The stock RTX Remix runtime (since its 03/2025 update) and Remix Plus read it on sphere, rect, disk, cylinder
and distant lights, not on dome lights. Remix Plus's sky haze (NUMOS) uses it for every one of those but distant lights,
as it has its own sun. The viewport sends it to each runtime. OpenRemix applies it there, but does not read it from a
mod yet.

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
