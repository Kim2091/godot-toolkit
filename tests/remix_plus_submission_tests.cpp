// What the renderer worker chains on CreateMaterial for Remix Plus
// (native/remix_plus_materials.h), without a runtime or a GPU. Built against
// Remix Plus's API headers (REMIX_PLUS_INCLUDE_DIR). Also the runtime options
// that a runtime may not have (remix_plus::OptionalOptions).
#include "remix_plus_materials.h"
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>

using remix_plus::Json;
namespace {
void check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
struct Link { remixapi_StructType sType; void* pNext; };
std::vector<remixapi_StructType> chain_of(const remixapi_MaterialInfo& info) {
  std::vector<remixapi_StructType> types;
  for (auto* link = static_cast<const Link*>(info.pNext); link; link = static_cast<const Link*>(link->pNext)) types.push_back(link->sType);
  return types;
}
const Link* find(const remixapi_MaterialInfo& info, remixapi_StructType type) {
  for (auto* link = static_cast<const Link*>(info.pNext); link; link = static_cast<const Link*>(link->pNext))
    if (link->sType == type) return link;
  return nullptr;
}
bool same(const remixapi_Float3D& a, const remixapi_Float3D& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
bool same(const remixapi_Float2D& a, const remixapi_Float2D& b) { return a.x == b.x && a.y == b.y; }

// The material structs the int line's headers lack: the headers' own where they
// declare them (the dev line), else the worker's layouts, which then are all the
// test can check against.
#ifdef REMIX_PLUS_HEADER_MATERIAL_EXTS
using TextureTransform = remixapi_MaterialInfoTextureTransformEXT;
using ClearCoat = remixapi_MaterialInfoOpaqueClearCoatEXT;
constexpr auto TEXTURE_TRANSFORM = REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_TEXTURE_TRANSFORM_EXT;
constexpr auto CLEAR_COAT = REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_CLEAR_COAT_EXT;
#else
using TextureTransform = remix_plus::TextureTransformExt;
using ClearCoat = remix_plus::ClearCoatExt;
constexpr auto TEXTURE_TRANSFORM = remix_plus::texture_transform_type;
constexpr auto CLEAR_COAT = remix_plus::clear_coat_type;
#endif

// The worker's Remix Plus block as of a077ade, kept verbatim (but for the
// names) to prove the refactor chains the same structs with the same values.
struct Legacy {
  struct SpriteSheetExt { remixapi_StructType sType; void* pNext; remixapi_Bool emissionAnimatedOnly; } sprite_sheet{};
  remixapi_MaterialInfoOpaqueAlbedoTintEXT albedo_tint{};
  TextureTransform texture_transform{};
  ClearCoat clear_coat{};
  remixapi_MaterialInfoOpaqueSpecGlossEXT spec_gloss{};
  void submit(const Json& data, remixapi_MaterialInfo& info, bool openremix_, const std::function<bool(const char*)>& available) {
    auto finite = [](float v, float fallback, float low, float high) { return std::isfinite(v) ? std::clamp(v, low, high) : fallback; };
    const auto plus = data.value("remix_plus", Json::object());
    if (!openremix_ && data.value("kind", std::string("opaque")) != "translucent") {
      const auto unit = [&](const Json& v, float fallback) { return finite(v.is_number() ? v.get<float>() : fallback, fallback, 0, 1); };
      const auto chain = [&](auto& ext, remixapi_StructType type) {
        ext.sType = type; ext.pNext = info.pNext; info.pNext = &ext;
      };
      if (plus.value("emission_animated_only", false)) {
        sprite_sheet.emissionAnimatedOnly = 1;
        chain(sprite_sheet, remixapi_StructType(0x4E56000C));
      }
      if (const auto tint = plus.find("albedo_tint"); tint != plus.end() && tint->size() == 3 && available("remixapi_GetMaterialAlbedoTintVersion")) {
        albedo_tint.albedoTint = {finite((*tint)[0], 1, 0, 16), finite((*tint)[1], 1, 0, 16), finite((*tint)[2], 1, 0, 16)};
        chain(albedo_tint, REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT);
      }
      if (const auto t = plus.find("texture_transform"); t != plus.end()) {
        const auto scale = t->value("scale", Json::array({1, 1})), offset = t->value("offset", Json::array({0, 0}));
        texture_transform.textureScale_hasvalue = true;
        texture_transform.textureScale_value = {finite(scale[0], 1, -65504, 65504), finite(scale[1], 1, -65504, 65504)};
        texture_transform.textureOffset = {finite(offset[0], 0, -65504, 65504), finite(offset[1], 0, -65504, 65504)};
        texture_transform.textureRotation = finite(t->value("rotation", 0.f), 0, -65504, 65504);
        texture_transform.textureScrollRate = finite(t->value("scroll_rate", 0.f), 0, -65504, 65504);
        texture_transform.textureScrollAngle = finite(t->value("scroll_angle", 0.f), 0, -65504, 65504);
        chain(texture_transform, TEXTURE_TRANSFORM);
      }
      if (const auto c = plus.find("clear_coat"); c != plus.end() && available("remixapi_GetClearCoatMaterialVersion")) {
        clear_coat.clearCoatWeight = unit(c->value("weight", Json(0.f)), 0);
        clear_coat.clearCoatRoughness = unit(c->value("roughness", Json(0.f)), 0);
        const auto pearl = c->value("pearlescent_color", Json::array({0, 0, 0}));
        clear_coat.pearlescentColor = {unit(pearl[0], 0), unit(pearl[1], 0), unit(pearl[2], 0)};
        clear_coat.pearlescentWeight = unit(c->value("pearlescent_weight", Json(0.f)), 0);
        clear_coat.pearlescentExponent = finite(c->value("pearlescent_exponent", 3.f), 3, .1f, 32);
        chain(clear_coat, CLEAR_COAT);
      }
      if (const auto g = plus.find("spec_gloss"); g != plus.end() && available("remixapi_GetSpecGlossMaterialVersion")) {
        spec_gloss.roughnessEncoding = uint32_t(std::clamp(g->value("roughness_encoding", 0), 0, 3));
        spec_gloss.metalStrength = unit(g->value("metal_strength", Json(0.f)), 0);
        const auto params = g->value("params", Json::array({.35, .65, 1})), tint = g->value("tint", Json::array({0, 0, 0}));
        spec_gloss.specularMetalLow = unit(params[0], .35f);
        spec_gloss.specularMetalHigh = unit(params[1], .65f);
        spec_gloss.metalAlbedoLuminanceMax = unit(params[2], 1);
        spec_gloss.specularTint = {unit(tint[0], 0), unit(tint[1], 0), unit(tint[2], 0)};
        chain(spec_gloss, REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT);
      }
    }
  }
};

// Compares, field by field, every struct the two chains hold.
void compare(const remixapi_MaterialInfo& a, const remixapi_MaterialInfo& b, const std::string& label) {
  check(chain_of(a) == chain_of(b), label + ": the same structs in the same order");
  if (auto x = find(a, remix_plus::sprite_sheet_type)) {
    auto y = find(b, remix_plus::sprite_sheet_type);
    check(reinterpret_cast<const remix_plus::SpriteSheetExt*>(x)->emissionAnimatedOnly ==
          reinterpret_cast<const Legacy::SpriteSheetExt*>(y)->emissionAnimatedOnly, label + ": sprite sheet");
  }
  if (auto x = find(a, REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT)) {
    auto y = find(b, REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT);
    check(same(reinterpret_cast<const remixapi_MaterialInfoOpaqueAlbedoTintEXT*>(x)->albedoTint,
               reinterpret_cast<const remixapi_MaterialInfoOpaqueAlbedoTintEXT*>(y)->albedoTint), label + ": albedo tint");
  }
  if (auto x = find(a, TEXTURE_TRANSFORM)) {
    auto& p = *reinterpret_cast<const TextureTransform*>(x);
    auto& q = *reinterpret_cast<const TextureTransform*>(find(b, TEXTURE_TRANSFORM));
    check(p.textureScale_hasvalue == q.textureScale_hasvalue && same(p.textureScale_value, q.textureScale_value) &&
          same(p.textureOffset, q.textureOffset) && p.textureRotation == q.textureRotation &&
          p.textureScrollRate == q.textureScrollRate && p.textureScrollAngle == q.textureScrollAngle, label + ": texture transform");
  }
  if (auto x = find(a, CLEAR_COAT)) {
    auto& p = *reinterpret_cast<const ClearCoat*>(x);
    auto& q = *reinterpret_cast<const ClearCoat*>(find(b, CLEAR_COAT));
    check(p.clearCoatWeight == q.clearCoatWeight && p.clearCoatRoughness == q.clearCoatRoughness && same(p.pearlescentColor, q.pearlescentColor) &&
          p.pearlescentWeight == q.pearlescentWeight && p.pearlescentExponent == q.pearlescentExponent, label + ": clear coat");
  }
  if (auto x = find(a, REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT)) {
    auto& p = *reinterpret_cast<const remixapi_MaterialInfoOpaqueSpecGlossEXT*>(x);
    auto& q = *reinterpret_cast<const remixapi_MaterialInfoOpaqueSpecGlossEXT*>(find(b, REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT));
    check(p.roughnessEncoding == q.roughnessEncoding && p.metalStrength == q.metalStrength && p.specularMetalLow == q.specularMetalLow &&
          p.specularMetalHigh == q.specularMetalHigh && p.metalAlbedoLuminanceMax == q.metalAlbedoLuminanceMax &&
          same(p.specularTint, q.specularTint), label + ": spec/gloss");
  }
}

// Fake runtimes: named version exports, and a QueryStructSupport.
std::map<std::string, uint32_t> exports;
std::map<uint32_t, uint32_t> answers;
bool query_fails = false;
std::map<uint32_t, uint32_t> queried;  // sType -> the function it was asked with
uint32_t version(const char* name) { const auto found = exports.find(name); return found == exports.end() ? 0 : found->second; }
remixapi_ErrorCode REMIXAPI_CALL query(uint32_t function, remixapi_StructType type, uint32_t* out) {
  if (query_fails || (function != remix_plus::function_create_material && function != remix_plus::function_create_mesh))
    return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
  queried[uint32_t(type)] = function;
  const auto found = answers.find(uint32_t(type));
  *out = found == answers.end() ? 0 : found->second;
  return REMIXAPI_ERROR_CODE_SUCCESS;
}
const std::map<std::string, uint32_t> dev_exports{
  {"remixapi_GetMaterialAlbedoTintVersion", 1}, {"remixapi_GetClearCoatMaterialVersion", 1}, {"remixapi_GetSpecGlossMaterialVersion", 1}};
}

int main() {
  try {
    // The material of tests/authoring_tests.cpp, as scene.cpp material_json gives
    // it, with every Remix Plus block authored.
    const Json material = {
      {"id", "/RootNode/Looks/mat_0123456789ABCDEF"}, {"kind", "opaque"},
      {"remix_plus", {
        {"albedo_tint", {1.5, 1.0, 0.5}},
        {"texture_transform", {{"scale", {2.0, 0.5}}, {"offset", {0.0, 0.0}}, {"rotation", 30.0}, {"scroll_rate", 0.0}, {"scroll_angle", 0.0}}},
        {"clear_coat", {{"weight", 0.75}, {"roughness", 0.0}, {"pearlescent_color", {0, 0, 0}}, {"pearlescent_weight", 0.5}, {"pearlescent_exponent", 3.0}}},
        {"spec_gloss", {{"roughness_encoding", 3}, {"metal_strength", 0.4}, {"params", {.35, .65, 1}}, {"tint", {0, 0, 0}}}},
        {"emission_animated_only", true},
        {"dlss_control_mask", {{"enabled", true}, {"intensity", 1.0}, {"tone", 0.3}, {"structural", 0.7}}}}}};
    Json extreme = material;
    extreme["remix_plus"]["albedo_tint"] = {40.0, -1.0, std::numeric_limits<double>::quiet_NaN()};
    extreme["remix_plus"]["clear_coat"]["weight"] = 3.0;
    extreme["remix_plus"]["clear_coat"]["pearlescent_exponent"] = 0.0;
    extreme["remix_plus"]["spec_gloss"]["roughness_encoding"] = 9;
    extreme["remix_plus"]["texture_transform"]["scale"] = {1e9, std::numeric_limits<double>::infinity()};
    Json unauthored = {{"id", "/m"}, {"kind", "opaque"}, {"remix_plus", {{"emission_animated_only", false}, {"dlss_control_mask", Json::object()}}}};
    Json glass = material; glass["kind"] = "translucent";
    Json still_glass = glass; still_glass["remix_plus"]["emission_animated_only"] = false;
    // What a077ade chained for glass (nothing): glass with no sprite sheet flag and no texture transform.
    Json still_untransformed_glass = still_glass; still_untransformed_glass["remix_plus"].erase("texture_transform");

    // Today's dev runtime: named exports, no QueryStructSupport. The refactor
    // chains what the a077ade worker chained, field by field.
    for (const auto& runtime : {dev_exports, std::map<std::string, uint32_t>{}, std::map<std::string, uint32_t>{{"remixapi_GetClearCoatMaterialVersion", 1}}}) {
      exports = runtime;
      const auto support = remix_plus::detect(nullptr, version);
      for (const auto& [label, data] : {std::pair{"authored", material}, std::pair{"clamped", extreme}, std::pair{"unauthored", unauthored}, std::pair{"still glass", still_untransformed_glass}}) {
        remixapi_MaterialInfo before{}, after{};
        Legacy legacy;
        legacy.submit(data, before, false, [](const char* name) { return version(name) >= 1; });
        remix_plus::MaterialChain chain;
        remix_plus::fill_material(data, support, chain);
        chain.link(after);
        compare(after, before, std::string(label) + " with " + std::to_string(runtime.size()) + " exports");
      }
      // Glass and water: the sprite sheet and texture transform structs, which
      // the runtime reads for translucent materials too (a077ade chained nothing
      // there), and none of the opaque-only ones. They go in front of the
      // translucent structs already on the chain.
      remixapi_MaterialInfo info{};
      Link translucent{REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_TRANSLUCENT_EXT, nullptr};
      info.pNext = &translucent;
      remix_plus::MaterialChain chain;
      remix_plus::fill_material(glass, support, chain);
      chain.link(info);
      check(chain_of(info) == std::vector<remixapi_StructType>{TEXTURE_TRANSFORM, remix_plus::sprite_sheet_type, REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_TRANSLUCENT_EXT},
            "Glass with " + std::to_string(runtime.size()) + " exports: the texture transform and sprite sheet structs, then the translucent struct");
      check(reinterpret_cast<const remix_plus::SpriteSheetExt*>(find(info, remix_plus::sprite_sheet_type))->emissionAnimatedOnly == 1,
            "Glass: emission animated only");
      const auto& transform = *reinterpret_cast<const TextureTransform*>(find(info, TEXTURE_TRANSFORM));
      check(transform.textureScale_hasvalue && transform.textureScale_value.x == 2.f && transform.textureScale_value.y == .5f &&
            transform.textureRotation == 30.f, "Glass: its texture transform");
      remix_plus::MaterialChain still;
      remixapi_MaterialInfo still_info{};
      remix_plus::fill_material(still_glass, support, still);
      still.link(still_info);
      check(chain_of(still_info) == std::vector<remixapi_StructType>{TEXTURE_TRANSFORM}, "Still glass: the texture transform alone");
    }
    {
      // An opaque material's sprite sheet struct is chained first, so it is the
      // last link, next to whatever was on the chain before.
      exports = dev_exports;
      remixapi_MaterialInfo info{};
      remix_plus::MaterialChain chain;
      remix_plus::fill_material(material, remix_plus::detect(nullptr, version), chain);
      chain.link(info);
      check(chain.order.front() == remix_plus::sprite_sheet_type && chain_of(info).back() == remix_plus::sprite_sheet_type,
            "The sprite sheet struct is chained first");
    }
    {
      exports = dev_exports;
      remixapi_MaterialInfo info{};
      remix_plus::MaterialChain chain;
      remix_plus::fill_material(material, remix_plus::detect(nullptr, version), chain);
      chain.link(info);
      check(chain_of(info).size() == 5, "A dev runtime takes all five structs of an authored material");
    }

    // G2: an empty support table (OpenRemix, or nothing detected) chains nothing.
    for (const auto& data : {material, extreme, unauthored, glass, still_glass}) {
      remixapi_MaterialInfo info{};
      int sentinel = 0;
      info.pNext = &sentinel;
      remix_plus::MaterialChain chain;
      remix_plus::fill_material(data, remix_plus::Support{}, chain);
      chain.link(info);
      check(chain.order.empty() && info.pNext == &sentinel, "An empty support table chains nothing");
    }
    // A table filled for OpenRemix's worker path stays empty: the worker never
    // fills it there, and the legacy block chained nothing for OpenRemix either.
    {
      remixapi_MaterialInfo info{};
      Legacy legacy;
      legacy.submit(material, info, true, [](const char*) { return true; });
      check(info.pNext == nullptr, "The a077ade worker chained nothing of Remix Plus for OpenRemix");
      Legacy glass_legacy;
      remixapi_MaterialInfo glass_info{};
      glass_legacy.submit(glass, glass_info, true, [](const char*) { return true; });
      check(glass_info.pNext == nullptr, "Nor for OpenRemix's glass");
    }

    // Detection: QueryStructSupport's answer is final where it exists; the named
    // exports only where it is missing or fails, and then the two structs that
    // were always sent stay sent.
    {
      exports = {};
      answers = {};
      auto support = remix_plus::detect(nullptr, version);
      check(support.revision(remix_plus::sprite_sheet_type) == 1 && support.revision(TEXTURE_TRANSFORM) == 1 &&
            support.structs.size() == 2, "No detection at all: only the structs that were always sent");
      check(support.json()["clear_coat"] == Json{{"revision", 0}, {"source", "none"}} &&
            support.json()["sprite_sheet"] == Json{{"revision", 1}, {"source", "unchecked"}}, "Support JSON");

      exports = dev_exports;
      support = remix_plus::detect(nullptr, version);
      check(support.json()["clear_coat"]["source"] == "export" && support.json()["spec_gloss"]["source"] == "export" &&
            support.json()["albedo_tint"]["source"] == "export", "Dev today: named exports");

      // The int line: its QueryStructSupport answers for spec/gloss and the
      // albedo tint, and 0 for the texture transform, the clear coat and the
      // sprite sheet, which it lacks. Its answer is final, even where an export
      // or the old unchecked default would say otherwise.
      answers = {{uint32_t(REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT), 1}, {uint32_t(REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT), 2}};
      support = remix_plus::detect(query, version);
      check(support.json()["spec_gloss"]["source"] == "query" && support.revision(REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT) == 2,
            "QueryStructSupport is asked first");
      check(support.json()["clear_coat"] == Json{{"revision", 0}, {"source", "query"}}, "A query's 0 is final, even with the export present");
      check(support.json()["texture_transform"] == Json{{"revision", 0}, {"source", "query"}} &&
            support.json()["sprite_sheet"] == Json{{"revision", 0}, {"source", "query"}}, "A query's 0 is final for the structs that were always sent");
      {
        remixapi_MaterialInfo info{};
        remix_plus::MaterialChain chain;
        remix_plus::fill_material(material, support, chain);
        chain.link(info);
        check(chain_of(info) == std::vector<remixapi_StructType>{REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_SPEC_GLOSS_EXT, REMIXAPI_STRUCT_TYPE_MATERIAL_INFO_OPAQUE_ALBEDO_TINT_EXT},
              "The int line gets only what its query reports");
      }
      exports = {};
      support = remix_plus::detect(query, version);
      check(!support.reads(CLEAR_COAT) && !support.reads(TEXTURE_TRANSFORM), "Neither the query nor an export: not chained");
      answers[uint32_t(remix_plus::sprite_sheet_type)] = 3;
      check(remix_plus::detect(query, version).json()["sprite_sheet"] == Json{{"revision", 3}, {"source", "query"}}, "The query's revision is kept");
      query_fails = true;
      exports = dev_exports;
      check(remix_plus::detect(query, version).json()["clear_coat"]["source"] == "export" &&
            remix_plus::detect(query, version).json()["texture_transform"]["source"] == "unchecked", "A failing query falls back to the exports");
      query_fails = false;
    }
    // The second texture coordinate set, the detail layers that read it and
    // sky-lit particles (the dev batch's structs), each only where detected.
    {
      Json layered = material;
      layered["remix_plus"]["detail_layers"] = {
        {"detail_normal_texture", "C:/mod/textures/detail_n.dds"}, {"detail_normal_strength", 1.5}, {"detail_normal_texcoord_scale", {4.0, 0.0}},
        {"layer_mask_texture", ""}, {"layer_mask_channel", 7}, {"layer_mask_strength", 0.8}, {"layer_albedo", {0.62, 0.62, 0.64}},
        {"layer_roughness", 0.35}, {"layer_metallic", 1.0}, {"layer_texcoord_scale", {1.0, 1.0}}};
      layered["remix_plus"]["detail_layer_weights"] = {{"detail_normal", false}, {"detail_normal_channel", 0}, {"layer_mask_threshold", true},
                                                       {"layer_mask_channel", 2}, {"edge_width", 0.1}};
      layered["remix_plus"]["sky_lit_particle"] = true;
      const auto chained = [&](const Json& data, const remix_plus::Support& support, remixapi_MaterialInfo& info, remix_plus::MaterialChain& chain) {
        remix_plus::fill_material(data, support, chain);
        chain.link(info);
        return chain_of(info);
      };
      // Revision 1 of the second set: the layers without their weights; no sky-lit particles.
      exports = dev_exports;
      exports["remixapi_GetSecondaryTexcoordVersion"] = 1;
      auto support = remix_plus::detect(nullptr, version);
      check(support.json()["detail_layers"] == Json{{"revision", 1}, {"source", "export"}} &&
              support.json()["detail_layer_weights"] == Json{{"revision", 0}, {"source", "none"}} &&
              support.json()["secondary_texcoord"]["revision"] == 1 && support.json()["sky_lit_particle"]["revision"] == 0,
            "Revision 1 of remixapi_GetSecondaryTexcoordVersion: the set and the layers, not the weights");
      {
        remixapi_MaterialInfo info{};
        remix_plus::MaterialChain chain;
        const auto types = chained(layered, support, info, chain);
        check(types.size() == 6 && types.front() == remix_plus::detail_layers_type, "The layers are chained last, after the five older structs");
        const auto& x = *reinterpret_cast<const remix_plus::DetailLayersExt*>(find(info, remix_plus::detail_layers_type));
        check(std::wstring(x.detailNormalTexture) == std::filesystem::u8path("C:/mod/textures/detail_n.dds").wstring() &&
                std::wstring(x.layerMaskTexture).empty(), "The layers' textures are paths, as the material's own");
        check(x.detailNormalStrength == 1.f && x.layerMaskChannel == 3 && x.layerMaskStrength == .8f && x.layerMetallic == 1.f &&
                x.layerRoughness == .35f && same(x.detailNormalTexcoordScale, remixapi_Float2D{4, 0}) && same(x.layerTexcoordScale, remixapi_Float2D{1, 1}) &&
                std::abs(x.layerAlbedo.z - .64f) < 1e-6f,
              "The layers' values, clamped to the runtime's ranges (a 0 scale stays 0: the runtime reads it as 1)");
      }
      // Revision 2 and the sky-lit export: the weights beside the layers, and the sky-lit struct.
      exports["remixapi_GetSecondaryTexcoordVersion"] = 2;
      exports["remixapi_GetSkyLitParticleMaterialVersion"] = 1;
      support = remix_plus::detect(nullptr, version);
      check(support.json()["detail_layer_weights"] == Json{{"revision", 1}, {"source", "export"}} && support.json()["detail_layers"]["revision"] == 2,
            "Revision 2: the weights too");
      {
        remixapi_MaterialInfo info{};
        remix_plus::MaterialChain chain;
        const auto types = chained(layered, support, info, chain);
        check(types.size() == 8 && types[0] == remix_plus::sky_lit_particle_type && types[1] == remix_plus::detail_layer_weights_type &&
                types[2] == remix_plus::detail_layers_type, "The weights follow the layers, then the sky-lit struct");
        const auto& w = *reinterpret_cast<const remix_plus::DetailLayerWeightsExt*>(find(info, remix_plus::detail_layer_weights_type));
        check(w.flags == remix_plus::detail_weight_layer_threshold && w.layerMaskWeightChannel == 2 && w.layerMaskEdgeWidth == .1f,
              "The weights' flags and channels");
        check(reinterpret_cast<const remix_plus::SkyLitParticleExt*>(find(info, remix_plus::sky_lit_particle_type))->skyLitParticle == 1, "Sky-lit");
      }
      {
        // Weights without a flag, or without layers, are not chained.
        Json unflagged = layered;
        unflagged["remix_plus"]["detail_layer_weights"]["layer_mask_threshold"] = false;
        remixapi_MaterialInfo info{};
        remix_plus::MaterialChain chain;
        const auto types = chained(unflagged, support, info, chain);
        check(std::find(types.begin(), types.end(), remix_plus::detail_layer_weights_type) == types.end(), "No flag: no weights struct");
        Json weights_only = material;
        weights_only["remix_plus"]["detail_layer_weights"] = layered["remix_plus"]["detail_layer_weights"];
        remixapi_MaterialInfo info2{};
        remix_plus::MaterialChain chain2;
        check(chained(weights_only, support, info2, chain2).size() == 5, "No layers: no weights struct");
        // Glass takes none of them.
        Json layered_glass = layered; layered_glass["kind"] = "translucent";
        remixapi_MaterialInfo info3{};
        remix_plus::MaterialChain chain3;
        check(chained(layered_glass, support, info3, chain3) == std::vector<remixapi_StructType>{TEXTURE_TRANSFORM, remix_plus::sprite_sheet_type},
              "Glass: no detail layers or sky-lit struct");
      }
      // The int line answers 0 for the dev line's structs; the mesh struct is asked with CREATE_MESH.
      queried.clear();
      answers = {{uint32_t(remix_plus::sky_lit_particle_type), 1}};
      support = remix_plus::detect(query, version);
      check(!support.reads(remix_plus::detail_layers_type) && !support.reads(remix_plus::secondary_texcoord_type) &&
              support.reads(remix_plus::sky_lit_particle_type), "The int line: sky-lit particles only");
      check(queried[uint32_t(remix_plus::secondary_texcoord_type)] == remix_plus::function_create_mesh &&
              queried[uint32_t(remix_plus::detail_layers_type)] == remix_plus::function_create_material,
            "The second set is asked for CreateMesh, the layers for CreateMaterial");
      answers = {};
      // The mesh's second set: per surface, V flipped as for the first set; a
      // surface without one, or with the wrong count, has none.
      exports["remixapi_GetSecondaryTexcoordVersion"] = 2;
      support = remix_plus::detect(nullptr, version);
      {
        remix_plus::MeshSecondaryTexcoords set;
        set.add({0.f, 0.f, 4.f, 0.25f, std::numeric_limits<float>::quiet_NaN(), 1.f}, 3);
        set.add({}, 3);
        set.add({1.f, 1.f}, 2);
        remixapi_MeshInfo info{};
        int sentinel = 0;
        info.pNext = &sentinel;
        check(set.link(info, support) && info.pNext == &set.ext && set.ext.pNext == &sentinel, "The set is chained in front of the mesh's chain");
        check(set.ext.sType == remix_plus::secondary_texcoord_type && set.ext.surfaces_count == 3, "One entry per surface");
        const auto& first = set.ext.surfaces_values[0];
        check(first.texcoords_count == 3 && same(first.texcoords_values[1], remixapi_Float2D{4.f, .75f}) &&
                same(first.texcoords_values[2], remixapi_Float2D{0.f, 0.f}),
              "V is flipped and a NaN becomes 0");
        check(set.ext.surfaces_values[1].texcoords_values == nullptr && set.ext.surfaces_values[2].texcoords_values == nullptr,
              "Surfaces without a matching set have none");
        remix_plus::MeshSecondaryTexcoords unsupported;
        unsupported.add({0.f, 0.f}, 1);
        remixapi_MeshInfo plain{};
        check(!unsupported.link(plain, remix_plus::Support{}) && plain.pNext == nullptr, "Not chained where the runtime does not read it");
        remix_plus::MeshSecondaryTexcoords none;
        none.add({}, 3);
        check(!none.link(plain, support) && plain.pNext == nullptr, "Not chained for a mesh without a second set");
      }
      exports = dev_exports;
    }
    // The energy-conserving BSDF's OpenPBR struct (Remix API 1.12): only where
    // QueryStructSupport reports it, opaque only, chained last, every field
    // group flagged, values clamped to the runtime's ranges.
    {
      Json openpbr = material;
      openpbr["remix_plus"]["open_pbr"] = {
        {"bsdf_model", 1}, {"diffuse_roughness", 0.4}, {"specular_weight", 0.8}, {"specular_color", {0.9, 0.8, 0.7}}, {"specular_ior", 9.0},
        {"coat_color", {0.5, 1.5, 0.25}}, {"coat_ior", 1.6}, {"coat_darkening", -1.0}, {"coat_weight_texture_channel", 7},
        {"coat_roughness_ramp_min", 0.2}, {"coat_roughness_ramp_max", 0.6}, {"fuzz_weight", std::numeric_limits<double>::quiet_NaN()},
        {"fuzz_color", {0.2, 0.3, 0.9}}, {"fuzz_roughness", 0.4}, {"thin_film_ior", 0.5}};
      const auto chained = [&](const Json& data, const remix_plus::Support& support, remixapi_MaterialInfo& info, remix_plus::MaterialChain& chain) {
        remix_plus::fill_material(data, support, chain);
        chain.link(info);
        return chain_of(info);
      };
      // Without QueryStructSupport (named exports only), or with it answering 0: not chained.
      exports = dev_exports;
      answers = {};
      for (const auto& support : {remix_plus::detect(nullptr, version), remix_plus::detect(query, version)}) {
        check(!support.reads(remix_plus::open_pbr_type), "The OpenPBR struct needs QueryStructSupport to report it");
        remixapi_MaterialInfo info{};
        remix_plus::MaterialChain chain;
        const auto types = chained(openpbr, support, info, chain);
        check(std::find(types.begin(), types.end(), remix_plus::open_pbr_type) == types.end(), "No OpenPBR struct where the runtime does not report it");
      }
      // Dev 1ee4a2c: QueryStructSupport reports revision 1.
      answers = {{uint32_t(remix_plus::clear_coat_type), 1}, {uint32_t(remix_plus::open_pbr_type), 1}};
      queried.clear();
      const auto support = remix_plus::detect(query, version);
      check(support.json()["open_pbr"] == Json{{"revision", 1}, {"source", "query"}} &&
              queried[uint32_t(remix_plus::open_pbr_type)] == remix_plus::function_create_material,
            "The OpenPBR struct is asked for CreateMaterial and reported");
      {
        remixapi_MaterialInfo info{};
        remix_plus::MaterialChain chain;
        const auto types = chained(openpbr, support, info, chain);
        check(types == std::vector<remixapi_StructType>{remix_plus::open_pbr_type, CLEAR_COAT}, "The OpenPBR struct is chained beside the clear coat");
        const auto& x = *reinterpret_cast<const remix_plus::OpenPbrExt*>(find(info, remix_plus::open_pbr_type));
        check(x.bodySize == 104 && x.revision == 1 && x.reserved == 0 && x.coatWeightTexture == 0, "Body size, revision, no coat weight map");
        check(x.flags == (remix_plus::open_pbr_use_new_bsdf | remix_plus::open_pbr_specular | remix_plus::open_pbr_coat | remix_plus::open_pbr_fuzz),
              "The opt-in and every field group are flagged");
        check(std::abs(x.diffuseRoughness - .4f) < 1e-6f && std::abs(x.specularWeight - .8f) < 1e-6f &&
                same(x.specularColor, remixapi_Float3D{.9f, .8f, .7f}) && x.specularIor == 3.f, "Specular inputs, the IOR clamped to 3");
        check(same(x.coatColor, remixapi_Float3D{.5f, 1.f, .25f}) && std::abs(x.coatIor - 1.6f) < 1e-6f && x.coatDarkening == 0.f &&
                x.coatWeightTextureChannel == 3 && std::abs(x.coatRoughnessRampMin - .2f) < 1e-6f && std::abs(x.coatRoughnessRampMax - .6f) < 1e-6f,
              "Coat inputs, clamped");
        check(x.fuzzWeight == 0.f && same(x.fuzzColor, remixapi_Float3D{.2f, .3f, .9f}) && std::abs(x.fuzzRoughness - .4f) < 1e-6f,
              "Fuzz inputs, a NaN weight at its default");
        check(x.thinFilmIor == 1.f, "The film IOR clamped to 1");
      }
      {
        // Unset fields take the runtime's defaults; bsdf_model 0 does not opt in.
        Json plain = material;
        plain["remix_plus"].erase("clear_coat");
        plain["remix_plus"]["open_pbr"] = {{"bsdf_model", 0}};
        remixapi_MaterialInfo info{};
        remix_plus::MaterialChain chain;
        check(chained(plain, support, info, chain) == std::vector<remixapi_StructType>{remix_plus::open_pbr_type}, "The OpenPBR struct alone");
        const auto& x = *reinterpret_cast<const remix_plus::OpenPbrExt*>(find(info, remix_plus::open_pbr_type));
        check((x.flags & remix_plus::open_pbr_use_new_bsdf) == 0 && x.diffuseRoughness == 0.f && x.specularWeight == 1.f &&
                same(x.specularColor, remixapi_Float3D{1, 1, 1}) && x.specularIor == 1.5f && same(x.coatColor, remixapi_Float3D{1, 1, 1}) &&
                x.coatIor == 1.5f && x.coatDarkening == 0.f && x.coatWeightTextureChannel == 0 && x.coatRoughnessRampMin == 0.f &&
                x.coatRoughnessRampMax == 0.f && x.fuzzWeight == 0.f && same(x.fuzzColor, remixapi_Float3D{1, 1, 1}) && x.fuzzRoughness == .5f &&
                x.thinFilmIor == 1.5f,
              "Unset fields take the runtime's defaults, and 0 does not opt in");
      }
      {
        Json glass_openpbr = openpbr; glass_openpbr["kind"] = "translucent";
        remixapi_MaterialInfo info{};
        remix_plus::MaterialChain chain;
        const auto types = chained(glass_openpbr, support, info, chain);
        check(std::find(types.begin(), types.end(), remix_plus::open_pbr_type) == types.end(), "Glass takes no OpenPBR struct");
      }
      answers = {};
      exports = dev_exports;
    }
    // Options a runtime does not have: recorded, the rest still set, nothing thrown.
    {
      std::map<std::string, std::string> runtime{{"rtx.known", ""}, {"rtx.later", ""}};
      bool broken = false;
      const auto set = [&](const char* key, const char* value) {
        if (broken) return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
        const auto found = runtime.find(key);
        if (found == runtime.end()) return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
        found->second = value;
        return REMIXAPI_ERROR_CODE_SUCCESS;
      };
      remix_plus::OptionalOptions options;
      const Json request = {{"rtx.unknown", "1"}, {"rtx.known", "2"}, {"rtx.later", "3"}};
      auto refused = options.apply(request, set);
      check(refused == std::vector<std::string>{"rtx.unknown"} && options.unsupported == refused, "An unknown option is recorded");
      check(runtime["rtx.known"] == "2" && runtime["rtx.later"] == "3", "The other options are still set");
      check(options.apply(request, set).empty() && options.unsupported.size() == 1, "A refusal is logged once");
      runtime["rtx.unknown"] = "";
      options.apply(request, set);
      check(options.unsupported.empty() && runtime["rtx.unknown"] == "1", "An option the runtime takes later leaves the list");
      broken = true;
      bool thrown = false;
      try { options.apply(request, set); } catch (const std::exception&) { thrown = true; }
      check(thrown, "Errors other than an unknown option still throw");
      thrown = false;
      try { options.apply(Json::array(), set); } catch (const std::exception&) { thrown = true; }
      check(thrown, "Optional settings are an object");
    }
    std::cout << "Remix Plus material submission matches the a077ade worker; detection trusts the query and falls back as planned\n";
    return 0;
  } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
