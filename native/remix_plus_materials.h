#pragma once
// Remix Plus's material extensions and runtime options, apart from the worker so
// they can be tested without a runtime or a GPU (tests/remix_plus_submission_tests.cpp).
// Built only against Remix Plus's API headers (REMIX_PLUS_API). Nothing here runs
// for OpenRemix: the worker calls it only for the Remix renderer.
#include <nlohmann/json.hpp>
#include <remix/remix_c.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace remix_plus {
using Json = nlohmann::json;

// remixapi_QueryStructSupport (API 1.1 on Remix Plus's newer lines), declared
// here so the worker builds against headers that predate it. A named export.
using QueryStructSupportFn = remixapi_ErrorCode(REMIXAPI_CALL*)(uint32_t function, remixapi_StructType sType, uint32_t* out_revision);
constexpr uint32_t function_create_material = 1;  // REMIXAPI_FUNCTION_CREATE_MATERIAL, a stable value
constexpr uint32_t function_create_mesh = 2;      // REMIXAPI_FUNCTION_CREATE_MESH
// Remix Plus's own material structs, laid out here as its dev line's remix_c.h
// declares them, so the worker builds against headers that lack them (the int
// line's, and older ones). A runtime that predates a struct ignores it.
// CMake defines REMIX_PLUS_HEADER_MATERIAL_EXTS when the headers declare them;
// then the layouts below are checked against the headers'.
// remixapi_MaterialInfoSpriteSheetEXT: without it the runtime animates every texture.
constexpr auto sprite_sheet_type = remixapi_StructType(0x4E56000C);
struct SpriteSheetExt { remixapi_StructType sType; void* pNext; remixapi_Bool emissionAnimatedOnly; };
// remixapi_MaterialInfoTextureTransformEXT, for opaque and translucent materials alike.
constexpr auto texture_transform_type = remixapi_StructType(0x4E560006);
struct TextureTransformExt {
  remixapi_StructType sType;
  void* pNext;
  float textureScrollRate;   // UV units per second
  float textureScrollAngle;  // degrees
  remixapi_Bool textureScale_hasvalue;
  remixapi_Float2D textureScale_value;
  remixapi_Float2D textureOffset;
  float textureRotation;     // degrees
};
// remixapi_MaterialInfoOpaqueClearCoatEXT, opaque only; its version export is
// remixapi_GetClearCoatMaterialVersion, looked up by name.
constexpr auto clear_coat_type = remixapi_StructType(0x4E56000A);
struct ClearCoatExt {
  remixapi_StructType sType;
  void* pNext;
  float clearCoatWeight;
  float clearCoatRoughness;
  remixapi_Float3D pearlescentColor;
  float pearlescentWeight;
  float pearlescentExponent;
};
// The second texture coordinate set and the detail layers that read it
// (documentation/SecondaryTexcoordLayers.md on the dev line). One named export,
// remixapi_GetSecondaryTexcoordVersion, covers all three: revision 1 has the
// set and the layers, revision 2 adds the vertex colour weights.
// remixapi_MeshInfoSecondaryTexcoordEXT, on remixapi_MeshInfo.
constexpr auto secondary_texcoord_type = remixapi_StructType(0x4E560008);
struct SurfaceSecondaryTexcoord { const remixapi_Float2D* texcoords_values; uint64_t texcoords_count; };
struct SecondaryTexcoordExt {
  remixapi_StructType sType;
  void* pNext;
  const SurfaceSecondaryTexcoord* surfaces_values;
  uint32_t surfaces_count;
};
// remixapi_MaterialInfoOpaqueDetailLayersEXT, opaque only.
constexpr auto detail_layers_type = remixapi_StructType(0x4E560009);
struct DetailLayersExt {
  remixapi_StructType sType;
  void* pNext;
  remixapi_Path detailNormalTexture;
  float detailNormalStrength;               // 0..1
  remixapi_Float2D detailNormalTexcoordScale;  // (0, 0) is read as (1, 1).
  remixapi_Path layerMaskTexture;
  uint32_t layerMaskChannel;                // 0 red, 1 green, 2 blue, 3 alpha
  float layerMaskStrength;                  // 0..1
  remixapi_Float3D layerAlbedo;             // gamma
  float layerRoughness;                     // perceptual
  float layerMetallic;
  remixapi_Float2D layerTexcoordScale;      // (0, 0) is read as (1, 1).
};
// remixapi_MaterialInfoOpaqueDetailLayerWeightsEXT, beside the detail layers.
constexpr auto detail_layer_weights_type = remixapi_StructType(0x4E56000B);
constexpr uint32_t detail_weight_detail_normal = 1u << 0;      // REMIXAPI_DETAIL_LAYER_WEIGHT_FLAG_DETAIL_NORMAL
constexpr uint32_t detail_weight_layer_threshold = 1u << 1;    // REMIXAPI_DETAIL_LAYER_WEIGHT_FLAG_LAYER_MASK_THRESHOLD
struct DetailLayerWeightsExt {
  remixapi_StructType sType;
  void* pNext;
  uint32_t flags;
  uint32_t detailNormalWeightChannel;
  uint32_t layerMaskWeightChannel;
  float layerMaskEdgeWidth;                 // 0..1
};
// remixapi_MaterialInfoOpaqueSkyLitParticleEXT (dev batch and int line alike),
// opaque only; its version export is remixapi_GetSkyLitParticleMaterialVersion.
constexpr auto sky_lit_particle_type = remixapi_StructType(0x4E56000D);
struct SkyLitParticleExt { remixapi_StructType sType; void* pNext; remixapi_Bool skyLitParticle; };
// remixapi_MaterialInfoOpenPbrEXT (Remix API 1.12 on Remix Plus dev), opaque
// only: the energy-conserving BSDF's per-material opt-in and its OpenPBR inputs.
// A flat struct: the runtime reads it when bodySize and revision are at least
// these. Detected only through QueryStructSupport. The coat weight map needs a
// texture made with CreateTexture (by hash); the worker sends none.
constexpr auto open_pbr_type = remixapi_StructType(0x4E56100A);
constexpr uint32_t open_pbr_use_new_bsdf = 1u;  // REMIXAPI_OPEN_PBR_FLAG_USE_NEW_BSDF
constexpr uint32_t open_pbr_specular = 2u;      // REMIXAPI_OPEN_PBR_FLAG_SPECULAR
constexpr uint32_t open_pbr_coat = 4u;          // REMIXAPI_OPEN_PBR_FLAG_COAT
constexpr uint32_t open_pbr_fuzz = 8u;          // REMIXAPI_OPEN_PBR_FLAG_FUZZ
struct OpenPbrExt {
  remixapi_StructType sType;
  void* pNext;
  uint32_t bodySize;                        // 104 for revision 1
  uint32_t revision;                        // 1
  uint32_t flags;
  float diffuseRoughness;                   // 0..1
  float specularWeight;                     // 0..1
  remixapi_Float3D specularColor;           // linear, 0..1; also the F82 metal tint
  float specularIor;                        // 1..3
  remixapi_Float3D coatColor;               // linear, 0..1
  float coatIor;                            // 1..3
  float coatDarkening;                      // 0..1
  uint64_t coatWeightTexture;               // a CreateTexture hash; 0: none
  uint32_t coatWeightTextureChannel;        // 0 red, 1 green, 2 blue, 3 alpha
  float coatRoughnessRampMin;               // 0..1
  float coatRoughnessRampMax;               // 0..1
  float fuzzWeight;                         // 0..1
  remixapi_Float3D fuzzColor;               // linear, 0..1
  float fuzzRoughness;                      // 0..1
  float thinFilmIor;                        // 1..3
  uint32_t reserved;
};
constexpr uint32_t open_pbr_body_size = uint32_t(sizeof(OpenPbrExt) - offsetof(OpenPbrExt, bodySize));
static_assert(open_pbr_body_size == 104, "remixapi_MaterialInfoOpenPbrEXT's body is 104 bytes on x86 and x64");
#define REMIX_PLUS_SAME_FIELD(local, header, field) \
  static_assert(offsetof(local, field) == offsetof(header, field) && sizeof(local::field) == sizeof(header::field), #header "::" #field)
#ifdef REMIX_PLUS_HEADER_MATERIAL_EXTS
static_assert(sizeof(SpriteSheetExt) == sizeof(remixapi_MaterialInfoSpriteSheetEXT) && sprite_sheet_type == REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_SPRITE_SHEET_EXT);
REMIX_PLUS_SAME_FIELD(SpriteSheetExt, remixapi_MaterialInfoSpriteSheetEXT, emissionAnimatedOnly);
static_assert(sizeof(TextureTransformExt) == sizeof(remixapi_MaterialInfoTextureTransformEXT) && texture_transform_type == REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_TEXTURE_TRANSFORM_EXT);
REMIX_PLUS_SAME_FIELD(TextureTransformExt, remixapi_MaterialInfoTextureTransformEXT, textureScrollRate);
REMIX_PLUS_SAME_FIELD(TextureTransformExt, remixapi_MaterialInfoTextureTransformEXT, textureScrollAngle);
REMIX_PLUS_SAME_FIELD(TextureTransformExt, remixapi_MaterialInfoTextureTransformEXT, textureScale_hasvalue);
REMIX_PLUS_SAME_FIELD(TextureTransformExt, remixapi_MaterialInfoTextureTransformEXT, textureScale_value);
REMIX_PLUS_SAME_FIELD(TextureTransformExt, remixapi_MaterialInfoTextureTransformEXT, textureOffset);
REMIX_PLUS_SAME_FIELD(TextureTransformExt, remixapi_MaterialInfoTextureTransformEXT, textureRotation);
static_assert(sizeof(ClearCoatExt) == sizeof(remixapi_MaterialInfoOpaqueClearCoatEXT) && clear_coat_type == REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_CLEAR_COAT_EXT);
REMIX_PLUS_SAME_FIELD(ClearCoatExt, remixapi_MaterialInfoOpaqueClearCoatEXT, clearCoatWeight);
REMIX_PLUS_SAME_FIELD(ClearCoatExt, remixapi_MaterialInfoOpaqueClearCoatEXT, clearCoatRoughness);
REMIX_PLUS_SAME_FIELD(ClearCoatExt, remixapi_MaterialInfoOpaqueClearCoatEXT, pearlescentColor);
REMIX_PLUS_SAME_FIELD(ClearCoatExt, remixapi_MaterialInfoOpaqueClearCoatEXT, pearlescentWeight);
REMIX_PLUS_SAME_FIELD(ClearCoatExt, remixapi_MaterialInfoOpaqueClearCoatEXT, pearlescentExponent);
// The dev line's headers that declare the three structs above also declare the
// second texture coordinate set and the detail layers.
static_assert(sizeof(SecondaryTexcoordExt) == sizeof(remixapi_MeshInfoSecondaryTexcoordEXT) && secondary_texcoord_type == REMIXAPI_STRUCT_TYPE_MESH_INFO_SECONDARY_TEXCOORD_EXT);
static_assert(sizeof(SurfaceSecondaryTexcoord) == sizeof(remixapi_MeshInfoSurfaceSecondaryTexcoord));
REMIX_PLUS_SAME_FIELD(SurfaceSecondaryTexcoord, remixapi_MeshInfoSurfaceSecondaryTexcoord, texcoords_count);
REMIX_PLUS_SAME_FIELD(SecondaryTexcoordExt, remixapi_MeshInfoSecondaryTexcoordEXT, surfaces_values);
REMIX_PLUS_SAME_FIELD(SecondaryTexcoordExt, remixapi_MeshInfoSecondaryTexcoordEXT, surfaces_count);
static_assert(sizeof(DetailLayersExt) == sizeof(remixapi_MaterialInfoOpaqueDetailLayersEXT) && detail_layers_type == REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_DETAIL_LAYERS_EXT);
REMIX_PLUS_SAME_FIELD(DetailLayersExt, remixapi_MaterialInfoOpaqueDetailLayersEXT, detailNormalTexture);
REMIX_PLUS_SAME_FIELD(DetailLayersExt, remixapi_MaterialInfoOpaqueDetailLayersEXT, detailNormalStrength);
REMIX_PLUS_SAME_FIELD(DetailLayersExt, remixapi_MaterialInfoOpaqueDetailLayersEXT, detailNormalTexcoordScale);
REMIX_PLUS_SAME_FIELD(DetailLayersExt, remixapi_MaterialInfoOpaqueDetailLayersEXT, layerMaskTexture);
REMIX_PLUS_SAME_FIELD(DetailLayersExt, remixapi_MaterialInfoOpaqueDetailLayersEXT, layerMaskChannel);
REMIX_PLUS_SAME_FIELD(DetailLayersExt, remixapi_MaterialInfoOpaqueDetailLayersEXT, layerMaskStrength);
REMIX_PLUS_SAME_FIELD(DetailLayersExt, remixapi_MaterialInfoOpaqueDetailLayersEXT, layerAlbedo);
REMIX_PLUS_SAME_FIELD(DetailLayersExt, remixapi_MaterialInfoOpaqueDetailLayersEXT, layerRoughness);
REMIX_PLUS_SAME_FIELD(DetailLayersExt, remixapi_MaterialInfoOpaqueDetailLayersEXT, layerMetallic);
REMIX_PLUS_SAME_FIELD(DetailLayersExt, remixapi_MaterialInfoOpaqueDetailLayersEXT, layerTexcoordScale);
static_assert(sizeof(DetailLayerWeightsExt) == sizeof(remixapi_MaterialInfoOpaqueDetailLayerWeightsEXT) && detail_layer_weights_type == REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_DETAIL_LAYER_WEIGHTS_EXT);
REMIX_PLUS_SAME_FIELD(DetailLayerWeightsExt, remixapi_MaterialInfoOpaqueDetailLayerWeightsEXT, flags);
REMIX_PLUS_SAME_FIELD(DetailLayerWeightsExt, remixapi_MaterialInfoOpaqueDetailLayerWeightsEXT, detailNormalWeightChannel);
REMIX_PLUS_SAME_FIELD(DetailLayerWeightsExt, remixapi_MaterialInfoOpaqueDetailLayerWeightsEXT, layerMaskWeightChannel);
REMIX_PLUS_SAME_FIELD(DetailLayerWeightsExt, remixapi_MaterialInfoOpaqueDetailLayerWeightsEXT, layerMaskEdgeWidth);
static_assert(detail_weight_detail_normal == REMIXAPI_DETAIL_LAYER_WEIGHT_FLAG_DETAIL_NORMAL && detail_weight_layer_threshold == REMIXAPI_DETAIL_LAYER_WEIGHT_FLAG_LAYER_MASK_THRESHOLD);
#endif
// Headers with the sky-lit particle struct (the dev batch's and the int line's).
#ifdef REMIX_PLUS_HEADER_SKY_LIT_PARTICLE
static_assert(sizeof(SkyLitParticleExt) == sizeof(remixapi_MaterialInfoOpaqueSkyLitParticleEXT) && sky_lit_particle_type == REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SKY_LIT_PARTICLE_EXT);
REMIX_PLUS_SAME_FIELD(SkyLitParticleExt, remixapi_MaterialInfoOpaqueSkyLitParticleEXT, skyLitParticle);
#endif
// Headers with the OpenPBR struct (Remix API 1.12).
#ifdef REMIX_PLUS_HEADER_OPEN_PBR
static_assert(sizeof(OpenPbrExt) == sizeof(remixapi_MaterialInfoOpenPbrEXT) && open_pbr_type == REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPEN_PBR_EXT);
static_assert(open_pbr_use_new_bsdf == REMIXAPI_OPEN_PBR_FLAG_USE_NEW_BSDF && open_pbr_specular == REMIXAPI_OPEN_PBR_FLAG_SPECULAR &&
              open_pbr_coat == REMIXAPI_OPEN_PBR_FLAG_COAT && open_pbr_fuzz == REMIXAPI_OPEN_PBR_FLAG_FUZZ);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, bodySize);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, revision);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, flags);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, diffuseRoughness);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, specularWeight);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, specularColor);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, specularIor);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, coatColor);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, coatIor);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, coatDarkening);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, coatWeightTexture);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, coatWeightTextureChannel);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, coatRoughnessRampMin);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, coatRoughnessRampMax);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, fuzzWeight);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, fuzzColor);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, fuzzRoughness);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, thinFilmIor);
REMIX_PLUS_SAME_FIELD(OpenPbrExt, remixapi_MaterialInfoOpenPbrEXT, reserved);
#endif
#undef REMIX_PLUS_SAME_FIELD

// How the worker learnt that the runtime reads a struct.
enum class Source { none, query, version_export, unchecked };
inline const char* source_name(Source source) {
  switch (source) {
  case Source::query: return "query";
  case Source::version_export: return "export";
  case Source::unchecked: return "unchecked";
  default: return "none";
  }
}

// The material structs the worker can chain, by the name the editor sees.
struct KnownStruct {
  const char* name;
  remixapi_StructType type;
  // The named remixapi_Get*Version export of runtimes without QueryStructSupport, or null.
  const char* version_export;
  // Chained before any detection existed and kept so: runtimes that predate the
  // struct ignore it. Such a struct is sent unless the runtime reports a revision.
  bool unchecked;
  // The QueryStructSupport function that takes it.
  uint32_t function = function_create_material;
  // The export's revision that brought the struct: the struct's own revision is
  // the export's minus this plus one (the detail layer weights came with
  // remixapi_GetSecondaryTexcoordVersion 2).
  uint32_t export_revision = 1;
};
inline const std::vector<KnownStruct>& material_structs() {
  static const std::vector<KnownStruct> structs{
    {"sprite_sheet", sprite_sheet_type, nullptr, true},
    {"albedo_tint", REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT, "remixapi_GetMaterialAlbedoTintVersion", false},
    {"texture_transform", texture_transform_type, nullptr, true},
    {"clear_coat", clear_coat_type, "remixapi_GetClearCoatMaterialVersion", false},
    {"spec_gloss", REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT, "remixapi_GetSpecGlossMaterialVersion", false},
    {"secondary_texcoord", secondary_texcoord_type, "remixapi_GetSecondaryTexcoordVersion", false, function_create_mesh},
    {"detail_layers", detail_layers_type, "remixapi_GetSecondaryTexcoordVersion", false},
    {"detail_layer_weights", detail_layer_weights_type, "remixapi_GetSecondaryTexcoordVersion", false, function_create_material, 2},
    {"sky_lit_particle", sky_lit_particle_type, "remixapi_GetSkyLitParticleMaterialVersion", false},
    {"open_pbr", open_pbr_type, nullptr, false}};
  return structs;
}

// What the runtime reads, filled once after Startup. Empty for OpenRemix, and
// empty means nothing of Remix Plus is chained. An entry may have revision 0:
// the runtime's query said it skips the struct.
struct Support {
  struct Entry { uint32_t revision = 0; Source source = Source::none; };
  std::map<uint32_t, Entry> structs;  // by sType
  bool empty() const { return structs.empty(); }
  uint32_t revision(remixapi_StructType type) const {
    const auto found = structs.find(uint32_t(type));
    return found == structs.end() ? 0 : found->second.revision;
  }
  bool reads(remixapi_StructType type, uint32_t minimum = 1) const { return revision(type) >= minimum; }
  Json json() const {
    Json result = Json::object();
    for (const auto& known : material_structs()) {
      const auto found = structs.find(uint32_t(known.type));
      const auto entry = found == structs.end() ? Entry{} : found->second;
      result[known.name] = {{"revision", entry.revision}, {"source", source_name(entry.source)}};
    }
    return result;
  }
};

// Fills the support table. A runtime with remixapi_QueryStructSupport (the int
// line) answers for every struct, and its answer is final: 0 means the runtime
// skips the struct, so it is not chained, whatever else the runtime exports.
// Only where the query is missing (the dev line) or fails are the named version
// exports asked; a struct that was always chained unchecked stays so, with
// revision 1, when neither answers.
// query: the runtime's remixapi_QueryStructSupport, or null.
// version: the value of a named remixapi_Get*Version export, 0 when absent.
inline Support detect(QueryStructSupportFn query, const std::function<uint32_t(const char*)>& version) {
  Support support;
  for (const auto& known : material_structs()) {
    Support::Entry entry;
    uint32_t revision = 0;
    if (query && query(known.function, known.type, &revision) == REMIXAPI_ERROR_CODE_SUCCESS)
      entry = {revision, Source::query};
    else if (known.version_export && version && (revision = version(known.version_export)) >= known.export_revision)
      entry = {revision - known.export_revision + 1, Source::version_export};
    else if (known.unchecked)
      entry = {1, Source::unchecked};
    if (entry.source != Source::none) support.structs[uint32_t(known.type)] = entry;
  }
  return support;
}

// Remix Plus's own material extensions for one material of the scene JSON
// (scene.cpp material_json, its remix_plus object), each where the runtime
// reads it. The sprite sheet and texture transform structs serve both surface
// models (the runtime reads them for its translucent materials too); the others
// are opaque only.
// Keep it at a stable address: link() chains pointers to its members.
struct MaterialChain {
  SpriteSheetExt sprite_sheet{};
  remixapi_MaterialInfoOpaqueAlbedoTintEXT albedo_tint{};
  TextureTransformExt texture_transform{};
  ClearCoatExt clear_coat{};
  remixapi_MaterialInfoOpaqueSpecGlossEXT spec_gloss{};
  DetailLayersExt detail_layers{};
  DetailLayerWeightsExt detail_layer_weights{};
  SkyLitParticleExt sky_lit_particle{};
  OpenPbrExt open_pbr{};
  // The detail layers' texture paths, which detail_layers points into.
  std::wstring detail_normal_path, layer_mask_path;
  // The structs in the order link() chains them, each in front of the previous.
  std::vector<remixapi_StructType> order;
  MaterialChain() = default;
  MaterialChain(const MaterialChain&) = delete;
  MaterialChain& operator=(const MaterialChain&) = delete;
  // Puts the structs in front of info's chain.
  template<typename Info> void link(Info& info) {
    const auto chain = [&](auto& ext) { ext.pNext = info.pNext; info.pNext = &ext; };
    for (const auto type : order) {
      if (type == sprite_sheet_type) chain(sprite_sheet);
      else if (type == REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT) chain(albedo_tint);
      else if (type == texture_transform_type) chain(texture_transform);
      else if (type == clear_coat_type) chain(clear_coat);
      else if (type == REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT) chain(spec_gloss);
      else if (type == detail_layers_type) chain(detail_layers);
      else if (type == detail_layer_weights_type) chain(detail_layer_weights);
      else if (type == sky_lit_particle_type) chain(sky_lit_particle);
      else if (type == open_pbr_type) chain(open_pbr);
    }
  }
};

inline float finite(float v, float fallback, float low, float high) { return std::isfinite(v) ? std::clamp(v, low, high) : fallback; }

// Fills chain from a material of the scene JSON. Values are clamped to the
// ranges the runtime accepts.
inline void fill_material(const Json& material, const Support& support, MaterialChain& out) {
  out.order.clear();
  if (support.empty()) return;
  const auto plus = material.value("remix_plus", Json::object());
  const auto unit = [](const Json& v, float fallback) { return finite(v.is_number() ? v.get<float>() : fallback, fallback, 0, 1); };
  const auto add = [&](auto& ext, remixapi_StructType type) { ext.sType = type; out.order.push_back(type); };
  // Chained first for every surface model, so an opaque material's chain keeps
  // the order the worker always sent.
  if (plus.value("emission_animated_only", false) && support.reads(sprite_sheet_type)) {
    out.sprite_sheet.emissionAnimatedOnly = 1;
    add(out.sprite_sheet, sprite_sheet_type);
  }
  const bool translucent = material.value("kind", std::string("opaque")) == "translucent";
  if (const auto tint = plus.find("albedo_tint"); !translucent && tint != plus.end() && tint->size() == 3 &&
      support.reads(REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT)) {
    out.albedo_tint.albedoTint = {finite((*tint)[0], 1, 0, 16), finite((*tint)[1], 1, 0, 16), finite((*tint)[2], 1, 0, 16)};
    add(out.albedo_tint, REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT);
  }
  if (const auto t = plus.find("texture_transform"); t != plus.end() && support.reads(texture_transform_type)) {
    auto& x = out.texture_transform;
    const auto scale = t->value("scale", Json::array({1, 1})), offset = t->value("offset", Json::array({0, 0}));
    x.textureScale_hasvalue = true;
    x.textureScale_value = {finite(scale[0], 1, -65504, 65504), finite(scale[1], 1, -65504, 65504)};
    x.textureOffset = {finite(offset[0], 0, -65504, 65504), finite(offset[1], 0, -65504, 65504)};
    x.textureRotation = finite(t->value("rotation", 0.f), 0, -65504, 65504);
    x.textureScrollRate = finite(t->value("scroll_rate", 0.f), 0, -65504, 65504);
    x.textureScrollAngle = finite(t->value("scroll_angle", 0.f), 0, -65504, 65504);
    add(x, texture_transform_type);
  }
  if (translucent) return;
  if (const auto c = plus.find("clear_coat"); c != plus.end() && support.reads(clear_coat_type)) {
    auto& x = out.clear_coat;
    x.clearCoatWeight = unit(c->value("weight", Json(0.f)), 0);
    x.clearCoatRoughness = unit(c->value("roughness", Json(.05f)), .05f);
    const auto pearl = c->value("pearlescent_color", Json::array({0, 0, 0}));
    x.pearlescentColor = {unit(pearl[0], 0), unit(pearl[1], 0), unit(pearl[2], 0)};
    x.pearlescentWeight = unit(c->value("pearlescent_weight", Json(0.f)), 0);
    x.pearlescentExponent = finite(c->value("pearlescent_exponent", 3.f), 3, .1f, 32);
    add(x, clear_coat_type);
  }
  if (const auto g = plus.find("spec_gloss"); g != plus.end() && support.reads(REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT)) {
    auto& x = out.spec_gloss;
    x.roughnessEncoding = uint32_t(std::clamp(g->value("roughness_encoding", 0), 0, 3));
    x.metalStrength = unit(g->value("metal_strength", Json(0.f)), 0);
    const auto params = g->value("params", Json::array({.35, .65, 1})), tint = g->value("tint", Json::array({0, 0, 0}));
    x.specularMetalLow = unit(params[0], .35f);
    x.specularMetalHigh = unit(params[1], .65f);
    x.metalAlbedoLuminanceMax = unit(params[2], 1);
    x.specularTint = {unit(tint[0], 0), unit(tint[1], 0), unit(tint[2], 0)};
    add(x, REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT);
  }
  // The detail layers read the mesh's second texture coordinate set (or its
  // first, without one). Their weights go only beside them.
  if (const auto d = plus.find("detail_layers"); d != plus.end() && support.reads(detail_layers_type)) {
    auto& x = out.detail_layers;
    const auto scale = [](const Json& v) {
      const auto pair = v.is_array() && v.size() == 2 ? v : Json::array({1, 1});
      return remixapi_Float2D{finite(pair[0].is_number() ? pair[0].get<float>() : 1.f, 1, -65504, 65504),
                              finite(pair[1].is_number() ? pair[1].get<float>() : 1.f, 1, -65504, 65504)};
    };
    out.detail_normal_path = std::filesystem::u8path(d->value("detail_normal_texture", std::string())).wstring();
    out.layer_mask_path = std::filesystem::u8path(d->value("layer_mask_texture", std::string())).wstring();
    x.detailNormalTexture = out.detail_normal_path.c_str();
    x.detailNormalStrength = unit(d->value("detail_normal_strength", Json(0.f)), 0);
    x.detailNormalTexcoordScale = scale(d->value("detail_normal_texcoord_scale", Json::array({1, 1})));
    x.layerMaskTexture = out.layer_mask_path.c_str();
    x.layerMaskChannel = uint32_t(std::clamp(d->value("layer_mask_channel", 0), 0, 3));
    x.layerMaskStrength = unit(d->value("layer_mask_strength", Json(0.f)), 0);
    const auto albedo = d->value("layer_albedo", Json::array({0, 0, 0}));
    x.layerAlbedo = albedo.size() == 3 ? remixapi_Float3D{unit(albedo[0], 0), unit(albedo[1], 0), unit(albedo[2], 0)} : remixapi_Float3D{0, 0, 0};
    x.layerRoughness = unit(d->value("layer_roughness", Json(.5f)), .5f);
    x.layerMetallic = unit(d->value("layer_metallic", Json(0.f)), 0);
    x.layerTexcoordScale = scale(d->value("layer_texcoord_scale", Json::array({1, 1})));
    add(x, detail_layers_type);
    if (const auto w = plus.find("detail_layer_weights"); w != plus.end() && support.reads(detail_layer_weights_type)) {
      auto& y = out.detail_layer_weights;
      y.flags = (w->value("detail_normal", false) ? detail_weight_detail_normal : 0u) |
                (w->value("layer_mask_threshold", false) ? detail_weight_layer_threshold : 0u);
      y.detailNormalWeightChannel = uint32_t(std::clamp(w->value("detail_normal_channel", 0), 0, 3));
      y.layerMaskWeightChannel = uint32_t(std::clamp(w->value("layer_mask_channel", 0), 0, 3));
      y.layerMaskEdgeWidth = unit(w->value("edge_width", Json(0.f)), 0);
      if (y.flags) add(y, detail_layer_weights_type);
    }
  }
  if (plus.value("sky_lit_particle", false) && support.reads(sky_lit_particle_type)) {
    out.sky_lit_particle.skyLitParticle = 1;
    add(out.sky_lit_particle, sky_lit_particle_type);
  }
  // The energy-conserving BSDF's opt-in and OpenPBR inputs. Every field group
  // is flagged: the scene JSON gives each field, at the runtime's default when
  // unauthored, so the runtime sees what it would read from the mod.
  if (const auto o = plus.find("open_pbr"); o != plus.end() && o->is_object() && support.reads(open_pbr_type)) {
    auto& x = out.open_pbr;
    const auto number = [&](const char* key, float fallback, float low, float high) {
      const auto v = o->value(key, Json(fallback));
      return finite(v.is_number() ? v.get<float>() : fallback, fallback, low, high);
    };
    const auto color = [&](const char* key) {
      const auto v = o->value(key, Json::array({1, 1, 1}));
      return v.is_array() && v.size() == 3 ? remixapi_Float3D{unit(v[0], 1), unit(v[1], 1), unit(v[2], 1)} : remixapi_Float3D{1, 1, 1};
    };
    x = OpenPbrExt{};
    x.bodySize = open_pbr_body_size;
    x.revision = 1;
    x.flags = open_pbr_specular | open_pbr_coat | open_pbr_fuzz | (o->value("bsdf_model", 0) == 1 ? open_pbr_use_new_bsdf : 0u);
    x.diffuseRoughness = number("diffuse_roughness", 0, 0, 1);
    x.specularWeight = number("specular_weight", 1, 0, 1);
    x.specularColor = color("specular_color");
    x.specularIor = number("specular_ior", 1.5f, 1, 3);
    x.coatColor = color("coat_color");
    x.coatIor = number("coat_ior", 1.5f, 1, 3);
    x.coatDarkening = number("coat_darkening", 0, 0, 1);
    x.coatWeightTexture = 0;
    const auto channel = o->value("coat_weight_texture_channel", Json(0));
    x.coatWeightTextureChannel = uint32_t(std::clamp(channel.is_number_integer() ? channel.get<int>() : 0, 0, 3));
    x.coatRoughnessRampMin = number("coat_roughness_ramp_min", 0, 0, 1);
    x.coatRoughnessRampMax = number("coat_roughness_ramp_max", 0, 0, 1);
    x.fuzzWeight = number("fuzz_weight", 0, 0, 1);
    x.fuzzColor = color("fuzz_color");
    x.fuzzRoughness = number("fuzz_roughness", .5f, 0, 1);
    x.thinFilmIor = number("thin_film_ior", 1.5f, 1, 3);
    add(x, open_pbr_type);
  }
}

// The second texture coordinate set of a mesh's surfaces
// (remixapi_MeshInfoSecondaryTexcoordEXT), for the detail layers. Keep it at a
// stable address while the mesh is created: link() chains pointers to it.
struct MeshSecondaryTexcoords {
  std::vector<std::vector<remixapi_Float2D>> texcoords;  // per surface; empty: none
  std::vector<SurfaceSecondaryTexcoord> surfaces;
  SecondaryTexcoordExt ext{};
  MeshSecondaryTexcoords() = default;
  MeshSecondaryTexcoords(const MeshSecondaryTexcoords&) = delete;
  MeshSecondaryTexcoords& operator=(const MeshSecondaryTexcoords&) = delete;
  // One call per surface, in the mesh's surface order. uvs: the surface's uvs1
  // buffer (two floats per vertex, V as USD stores it), or empty for none. A
  // count that does not match the surface's vertices gives the surface none, as
  // the runtime would read it.
  void add(const std::vector<float>& uvs, size_t vertex_count) {
    texcoords.emplace_back();
    if (uvs.size() != vertex_count * 2) return;
    auto& out = texcoords.back();
    out.reserve(vertex_count);
    for (size_t v = 0; v < vertex_count; ++v) {
      const float u = std::isfinite(uvs[v * 2]) ? uvs[v * 2] : 0.f, w = std::isfinite(uvs[v * 2 + 1]) ? uvs[v * 2 + 1] : 0.f;
      // V flipped as for the first set: USD's V runs the other way from the runtime's.
      out.push_back({u, 1.f - w});
    }
  }
  bool any() const { return std::any_of(texcoords.begin(), texcoords.end(), [](const auto& t) { return !t.empty(); }); }
  // Chains the set in front of info's chain when a surface has one and the
  // runtime reads it. Returns whether it did.
  template<typename Info> bool link(Info& info, const Support& support) {
    if (!any() || !support.reads(secondary_texcoord_type)) return false;
    surfaces.clear();
    for (const auto& t : texcoords) surfaces.push_back({t.empty() ? nullptr : t.data(), uint64_t(t.size())});
    ext.sType = secondary_texcoord_type;
    ext.surfaces_values = surfaces.data();
    ext.surfaces_count = uint32_t(surfaces.size());
    ext.pNext = info.pNext; info.pNext = &ext;
    return true;
  }
};

// Runtime options a runtime may not have (a newer Remix Plus option on an older
// runtime, or one a newer runtime dropped). SetConfigVariable answers
// GENERAL_FAILURE for an option it does not know: the key is recorded and the
// rest still applies, where checked() would stop "apply render settings" at the
// first one. Any other error still throws. Values are strings, as for
// SetConfigVariable.
struct OptionalOptions {
  // Keys the runtime refused, in the order first refused. A key it later takes leaves the list.
  std::vector<std::string> unsupported;
  // set: (key, value) -> remixapi_ErrorCode, the runtime's SetConfigVariable.
  // Returns the keys refused for the first time, to log once.
  template<typename Set> std::vector<std::string> apply(const Json& options, const Set& set) {
    if (!options.is_object()) throw std::runtime_error("Optional render settings must be an object");
    std::vector<std::string> refused;
    for (auto it = options.begin(); it != options.end(); ++it) {
      const auto& key = it.key();
      const auto value = it.value().get<std::string>();
      const remixapi_ErrorCode code = set(key.c_str(), value.c_str());
      const auto known = std::find(unsupported.begin(), unsupported.end(), key);
      if (code == REMIXAPI_ERROR_CODE_SUCCESS) {
        if (known != unsupported.end()) unsupported.erase(known);
        continue;
      }
      if (code != REMIXAPI_ERROR_CODE_GENERAL_FAILURE)
        throw std::runtime_error("Set render setting " + key + " failed (Remix code " + std::to_string(code) + ")");
      if (known == unsupported.end()) { unsupported.push_back(key); refused.push_back(key); }
    }
    return refused;
  }
};
}
