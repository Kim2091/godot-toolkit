# Changelog

## Unreleased

### Remix Plus

- The Remix Logic catalogue is the runtime's from `dev` at `f65f308e`: 80 components and 1676 options, with
  `rtx.particles.skyAmbientScale`, `rtx.hostImport.enableMaterialDielectricSpecular`,
  `rtx.hostImport.enableDielectricSpecularDirectOnly` and `rtx.specularOcclusion.*` new.
- Meshes keep a second texture coordinate set (`primvars:st1`): model import writes a model's second UV channel, the
  scene JSON carries it as `uvs1`, and the Remix Plus worker sends it as `remixapi_MeshInfoSecondaryTexcoordEXT`.
- Detail layers (a detail normal map and a masked layer on the second set, with vertex colour weights) on opaque
  materials, sent to the viewport as `remixapi_MaterialInfoOpaqueDetailLayersEXT` and its weights struct. The runtime
  does not read them from a mod yet; the USD names are a proposal.
- Sky-lit particles reach the viewport (`remixapi_MaterialInfoOpaqueSkyLitParticleEXT`); the tooltip no longer says they
  do nothing.
- Light gobos: the 24 `inputs:shaping:gobo:*` attributes on sphere lights (in game only).
- The integration line's material inputs, marked "Remix Plus (upcoming)": the energy-conserving BSDF and its OpenPBR
  inputs, the rest of the OpenPBR coat, fuzz, the film IOR, dielectric specular and specular occlusion.
- The viewport takes a mesh's texture coordinates as the game does: the first of `primvars:st`, `uv`, `st0`, `st1`,
  `st2` and `UVMap` (it read only `st`), and `primvars:st1` as the second set only when it is not the first.
- Inputs Remix Plus dev reads only from a plugin's API call (detail layers, clear coat, pearlescent tint) are marked
  `api_only`: the inspector dims them for every renderer and says "API only".
- Dielectric specular and specular occlusion are no longer "upcoming": Remix Plus dev reads them from a mod (API 1.10
  and 1.11, behind `rtx.hostImport.enableMaterialDielectricSpecular` and `rtx.specularOcclusion.enable`). In game only.
- The energy-conserving BSDF's opt-in (`inputs:bsdf_model`) and OpenPBR base inputs (`base_diffuse_roughness`,
  `specular_weight/_color/_ior`) follow its draft dev port (dxvk-remix 254ab22c): no longer "upcoming", labelled as
  needing a Remix Plus build with the energy-conserving BSDF. `bsdf_model` 0 reads "Runtime's choice" (it keeps the
  runtime's mode), and the Specular Color tooltip no longer promises the F82 metal tint (a later step).
- The displacement tooltips mention `rtx.displacement.enableWorldUnitDepth`.
- A field enabled by a texture or a number (a gobo by its texture, the weights by a layer's strength) no longer breaks
  the inspector.
- Remix Logic: option names of Rtx Option components and keys of Game Value components complete from the catalogue,
  filtered by the component's type; writes leave out options the runtime refuses to write.
- The measurement distance tooltip describes the integration line's thin-walled transmission at 0.05 and below.
