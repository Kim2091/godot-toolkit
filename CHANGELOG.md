# Changelog

## Unreleased

Checked against Remix Plus (RemixProjGroup/dxvk-remix) `dev` at `1ee4a2c`, Remix API 1.12.

### Remix Plus materials

- Energy-conserving BSDF (OpenPBR): the per-material opt-in (`inputs:bsdf_model`), diffuse roughness, specular
  weight, colour (also the F82 metal tint) and IOR, the coat's colour, IOR, darkening, weight map and roughness ramp,
  fuzz (`inputs:fuzz_weight/_color/_roughness`) and the thin-film IOR. Names, USD types, ranges and defaults are the
  runtime's. The tooltips say they act only where the runtime's energy-conserving BSDF shades the material
  (`rtx.opaqueMaterial.energyConservingBsdf.mode`: 2, every opaque material, is the default; a project that sets 0
  keeps the legacy look).
- The viewport sends them as `remixapi_MaterialInfoOpenPbrEXT` (API 1.12) where the runtime reports the struct, all
  but the coat weight map, and sets the energy-conserving BSDF's mode to "All opaque materials" there, the runtime's
  default.
- Clear coat and pearlescent tint: Remix Plus reads them from a mod as well as from the API. An unset coat roughness
  is 0.05, as in the runtime.
- Dielectric specular and specular occlusion (`inputs:dielectric_specular`, `..._direct_only`,
  `inputs:specular_occlusion_constant/_strength`): in game only, behind the runtime options that gate them.
- Detail layers (a detail normal map and a masked layer on the second texture coordinate set, with vertex colour
  weights) on opaque materials, sent to the viewport as `remixapi_MaterialInfoOpaqueDetailLayersEXT` and its weights
  struct. The runtime does not read them from a mod yet: the inspector marks them "API only", and the USD names are a
  proposal.
- Sky-lit particles reach the viewport (`remixapi_MaterialInfoOpaqueSkyLitParticleEXT`).
- Animate Emission Only and the texture transform on glass and water too.
- The thin-walled transmission and SCCR world-unit displacement tooltips describe what the runtime does.

### Remix Plus on Linux

- The Linux editor shows Remix Plus in the viewport: it runs the Windows worker under Wine, and a Vulkan layer in
  that worker (`VK_LAYER_OPENTOOLKIT_frame_relay`) shares its frames with the editor. `bootstrap.py remix-plus`
  cross-builds the worker on Linux (README, "Remix Plus on Linux").
- The worker and the layer count the frames asked for and copied, so the editor waits for a shared frame only when
  its copy is submitted: the runtime presents on its own thread, after the worker's `Present` call has returned.
- In the embedded viewport the worker keeps the runtime's welcome guide and message boxes off, on Windows too.

### Remix Plus meshes and lights

- Meshes keep a second texture coordinate set (`primvars:st1`): model import writes a model's second UV channel, the
  scene JSON carries it as `uvs1`, and the worker sends it as `remixapi_MeshInfoSecondaryTexcoordEXT`.
- The viewport takes a mesh's texture coordinates as the game does: the first of `primvars:st`, `uv`, `st0`, `st1`,
  `st2` and `UVMap` (it read only `st`).
- Light gobos: the 24 `inputs:shaping:gobo:*` attributes on sphere lights (in game only).

### RTX Remix (stock and Remix Plus)

- Every one of the 25 Remix categories on a mesh, with a tooltip each saying what it does and whether OpenRemix acts
  on it.
- A material's Remix Flags (Ignore Material, Preload Textures), in game only.

### Hide texture repetition (hex tiling)

- "Hide Texture Repetition" on a material (under Filtering) or a mesh (under Remix Categories): Remix Plus then shows
  the tiled texture as random patches that fade into each other, which hides the repeating grid. Written as
  `remix_category:hex_tiling` on the meshes, where the runtime reads it. On a material it goes on every mesh of the
  project and its capture that uses the material, as one undo step. Needs Remix Plus with API 1.13.
- The viewport also takes the game's own list, `rtx.hexTilingTextures`.

### Lights in fog and haze

- Every light but dome lights has "Show in fog and haze" and "Fog and haze strength" (1 by default), to leave a light
  out of fog or change how strongly it shows there, without changing how it lights surfaces. Written as
  `inputs:volumetric_radiance_scale` only when changed, for RTX Remix and Remix Plus, and sent to the viewport.

### Remix Plus viewport

- The worker asks the runtime which material structs it reads (`remixapi_QueryStructSupport`, else the named version
  exports) and sends only those. Runtime options a runtime does not have are logged and skipped.
- The inspector dims fields the active renderer does not show and says why; they stay editable.
- Unset material inputs show with RTX Remix's defaults, not the MDL's.

### Remix Logic

- A Logic tab: edit RTX Remix logic graphs on mesh and light replacements, with undo and redo, a component search,
  inline values and a list of what the runtime would refuse.
- The catalogue is the runtime's from Remix Plus `dev` at `1ee4a2c`: 80 components (with Remix Plus's option write and
  game value components) and 1785 options. Option names and game value keys complete from it; the validator checks
  option writes and game value keys against it.

### Other

- Saving keeps a layer's CRLF line ends.
- Golden checks of the scene JSON and exported layers; `remix_plus_submission_tests` for what the worker sends.
- bootstrap: link NRD before compiling the Remix shaders, and import the Godot project before its first headless
  tests.
