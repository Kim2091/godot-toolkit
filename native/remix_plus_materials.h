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
#ifdef REMIX_PLUS_HEADER_MATERIAL_EXTS
#define REMIX_PLUS_SAME_FIELD(local, header, field) \
  static_assert(offsetof(local, field) == offsetof(header, field) && sizeof(local::field) == sizeof(header::field), #header "::" #field)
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
#undef REMIX_PLUS_SAME_FIELD
#endif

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
};
inline const std::vector<KnownStruct>& material_structs() {
  static const std::vector<KnownStruct> structs{
    {"sprite_sheet", sprite_sheet_type, nullptr, true},
    {"albedo_tint", REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT, "remixapi_GetMaterialAlbedoTintVersion", false},
    {"texture_transform", texture_transform_type, nullptr, true},
    {"clear_coat", clear_coat_type, "remixapi_GetClearCoatMaterialVersion", false},
    {"spec_gloss", REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT, "remixapi_GetSpecGlossMaterialVersion", false}};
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
    if (query && query(function_create_material, known.type, &revision) == REMIXAPI_ERROR_CODE_SUCCESS)
      entry = {revision, Source::query};
    else if (known.version_export && version && (revision = version(known.version_export)) >= 1)
      entry = {revision, Source::version_export};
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
    x.clearCoatRoughness = unit(c->value("roughness", Json(0.f)), 0);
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
}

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
