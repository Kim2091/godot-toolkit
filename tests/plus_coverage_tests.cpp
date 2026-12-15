// Remix Plus features: the second texture coordinate set on meshes (imported,
// read from captures, kept through save and packaging), the detail layers that
// read it, sky-lit particles, light gobos and the energy-conserving BSDF's
// material inputs. Each is authorable, reaches the scene
// JSON the viewport submits only once authored, and survives save, reopen and
// packaging.
#include "document.h"
#include "scene_buffers.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <tuple>
#include <vector>
#include <pxr/base/tf/errorMark.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdLux/shapingAPI.h>

using editor::Json;
namespace fs = std::filesystem;
PXR_NAMESPACE_USING_DIRECTIVE
namespace {
void check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
std::string text(const fs::path& path) { std::ifstream file(path, std::ios::binary); return {std::istreambuf_iterator<char>(file), {}}; }
Json field(editor::Document& doc, const std::string& path, const std::string& name) {
  const auto inspected = doc.inspect(path);
  for (const auto& f : inspected["authoring"]["fields"]) if (f["property"] == name) return f;
  return nullptr;
}
// The capture's material in a scene JSON (an imported model adds its own).
Json captured_material(const Json& scene) {
  for (const auto& material : scene["materials"]) if (material["id"] == "/RootNode/Looks/mat_0123456789ABCDEF") return material;
  throw std::runtime_error("The capture's material is missing from the scene");
}
bool close(float a, float b) { return std::abs(a - b) < 1e-5f; }
// Every text file of a folder, concatenated: what a packaged mod holds.
std::string folder_text(const fs::path& folder) {
  std::string result;
  for (const auto& entry : fs::recursive_directory_iterator(folder))
    if (entry.is_regular_file() && entry.path().extension() == ".usda") result += text(entry.path());
  return result;
}
// The second texture coordinate sets of a scene's prototypes, surface by surface.
std::vector<std::vector<float>> second_sets(const Json& scene) {
  std::vector<std::vector<float>> result;
  for (const auto& prototype : scene["prototypes"])
    for (const auto& surface : prototype["surfaces"])
      result.push_back(surface.contains("uvs1") ? editor::read_buffer<float>(surface["uvs1"]) : std::vector<float>());
  return result;
}
}

int main() {
  const auto root = fs::temp_directory_path() / ("remix-plus-coverage-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(root);
  try {
    TfErrorMark errors;
    const std::string material = "/RootNode/Looks/mat_0123456789ABCDEF";
    const std::string shader = material + "/Shader";
    auto set = [](editor::Document& doc, const std::string& path, const std::string& property, Json value) {
      doc.dispatch({{"op", "set_authoring_property"}, {"path", path}, {"property", property}, {"value", value}});
    };
    auto refused = [](const std::function<void()>& action) {
      try { action(); } catch (const std::exception&) { return true; }
      return false;
    };

    // 1. A capture whose mesh has a second set (primvars:st1, face-varying): the
    // scene JSON carries it as uvs1, as many as uvs, split where corners differ.
    {
      auto capture = text(fs::path(FIXTURE_DIR) / "capture.usda");
      const std::string normals = "float3[] normals = [(0, 1, 0)] (interpolation = \"constant\")";
      const auto at = capture.find(normals);
      check(at != std::string::npos, "The capture fixture has the expected mesh");
      capture.insert(at + normals.size(),
        "\n                texCoord2f[] primvars:st = [(0, 0), (0, 1), (1, 1), (1, 0)] (interpolation = \"vertex\")"
        "\n                texCoord2f[] primvars:st1 = [(0, 0), (4, 0), (4, 4), (0, 4)] (interpolation = \"faceVarying\")");
      const auto path = root / "uv1_capture" / "capture.usda";
      fs::create_directories(path.parent_path());
      std::ofstream(path, std::ios::binary) << capture;
      editor::Document doc;
      doc.create(path, root / "uv1_capture" / "project" / "project.usda");
      const auto scene = doc.scene();
      const auto sets = second_sets(scene);
      check(sets.size() == 1 && !sets[0].empty(), "A captured mesh's second texture coordinate set reaches the scene JSON");
      const auto uvs = editor::read_buffer<float>(scene["prototypes"][0]["surfaces"][0]["uvs"]);
      check(sets[0].size() == uvs.size(), "uvs1 has one pair per vertex, as uvs");
      // Corner (u, v) of the first set (0..1) maps to (4u, 4v) in the second: the quad
      // is authored so, whatever order the vertices come out in.
      for (size_t i = 0; i < uvs.size(); i += 2)
        check(close(sets[0][i], uvs[i] * 4) && close(sets[0][i + 1], uvs[i + 1] * 4), "uvs1 holds the face-varying second set per corner");
      // A capture without one keeps its scene JSON (no uvs1 key).
      editor::Document plain;
      plain.create(fs::path(FIXTURE_DIR) / "capture.usda", root / "plain" / "project.usda");
      check(second_sets(plain.scene())[0].empty(), "A mesh without primvars:st1 has no uvs1");
      // The game takes a mesh's first set as the first of st, uv, st0, st1, st2 and
      // UVMap (usd_mesh_importer.cpp): the viewport does the same, so a mesh whose
      // only set is st1, or whose st1 comes before its UVMap, shows st1 as its
      // first set and has no second one.
      for (const char* others : {"", "\n                texCoord2f[] primvars:UVMap = [(0, 0), (0, 1), (1, 1), (1, 0)] (interpolation = \"vertex\")"}) {
        auto only_st1 = text(fs::path(FIXTURE_DIR) / "capture.usda");
        only_st1.insert(only_st1.find(normals) + normals.size(),
          std::string("\n                texCoord2f[] primvars:st1 = [(0, 0), (4, 0), (4, 4), (0, 4)] (interpolation = \"faceVarying\")") + others);
        const auto only_path = root / (std::string("st1_first") + (*others ? "_uvmap" : "")) / "capture.usda";
        fs::create_directories(only_path.parent_path());
        std::ofstream(only_path, std::ios::binary) << only_st1;
        editor::Document only;
        only.create(only_path, only_path.parent_path() / "project" / "project.usda");
        const auto only_scene = only.scene();
        const auto first = editor::read_buffer<float>(only_scene["prototypes"][0]["surfaces"][0]["uvs"]);
        bool fours = !first.empty();
        for (float value : first) fours = fours && (close(value, 0) || close(value, 4));
        check(fours && second_sets(only_scene)[0].empty(), "primvars:st1 is the first set when the game reads it as the first set");
      }
      // Without st, uv is the first set and st1 the second.
      {
        auto with_uv = text(fs::path(FIXTURE_DIR) / "capture.usda");
        with_uv.insert(with_uv.find(normals) + normals.size(),
          "\n                texCoord2f[] primvars:uv = [(0, 0), (0, 1), (1, 1), (1, 0)] (interpolation = \"vertex\")"
          "\n                texCoord2f[] primvars:st1 = [(0, 0), (4, 0), (4, 4), (0, 4)] (interpolation = \"faceVarying\")");
        const auto uv_path = root / "uv_first" / "capture.usda";
        fs::create_directories(uv_path.parent_path());
        std::ofstream(uv_path, std::ios::binary) << with_uv;
        editor::Document uv_doc;
        uv_doc.create(uv_path, uv_path.parent_path() / "project" / "project.usda");
        const auto uv_scene = uv_doc.scene();
        const auto first = editor::read_buffer<float>(uv_scene["prototypes"][0]["surfaces"][0]["uvs"]);
        const auto second = second_sets(uv_scene)[0];
        bool matches = !first.empty() && first.size() == second.size();
        for (size_t i = 0; matches && i < first.size(); ++i) matches = close(second[i], first[i] * 4);
        check(matches, "primvars:uv is the first set when st is missing, primvars:st1 the second");
      }
    }

    // 2. A model with two UV sets: import writes primvars:st1; placed in a project,
    // the viewport gets it; save, reopen and packaging keep it.
    editor::Document doc;
    doc.create(fs::path(FIXTURE_DIR) / "capture.usda", root / "project" / "project.usda");
    fs::create_directories(root / "mdl");
    std::ofstream(root / "mdl" / "AperturePBR_Opacity.mdl") << "mdl 1.6;";
    const auto imported = doc.ingest({{"source", (fs::path(FIXTURE_DIR) / "two_uv_sets.gltf").string()}, {"name", "two_uv"},
                                      {"mdl_directory", (root / "mdl").string()}});
    const auto asset = imported["asset"].get<std::string>();
    {
      auto stage = UsdStage::Open(asset);
      UsdGeomMesh mesh;
      for (auto prim : stage->Traverse()) if (prim.IsA<UsdGeomMesh>()) { mesh = UsdGeomMesh(prim); break; }
      check(bool(mesh), "The imported model has a mesh");
      auto st1 = UsdGeomPrimvarsAPI(mesh).GetPrimvar(TfToken("st1"));
      VtVec2fArray values;
      check(st1 && st1.Get(&values) && values.size() == 3 && st1.GetTypeName() == SdfValueTypeNames->TexCoord2fArray,
            "Import writes the model's second UV set as primvars:st1 (texCoord2f[])");
      check(std::count_if(values.begin(), values.end(), [](const GfVec2f& v) { return GfIsClose(v, GfVec2f(2.25f, 0.5f), 1e-5); }) == 1,
            "primvars:st1 keeps the model's values");
    }
    const auto placed = doc.dispatch({{"op", "add_mesh"}, {"asset", asset}, {"translation", {0, 0, 0}}})["selection"].get<std::string>();
    auto has_second_set = [](const Json& scene) {
      for (const auto& set : second_sets(scene))
        if (set.size() == 6) {
          std::vector<std::pair<float, float>> pairs{{set[0], set[1]}, {set[2], set[3]}, {set[4], set[5]}};
          return std::count(pairs.begin(), pairs.end(), std::pair<float, float>(2.25f, 0.5f)) == 1;
        }
      return false;
    };
    check(has_second_set(doc.scene()), "A placed model's second UV set reaches the viewport");
    check(!placed.empty(), "The model is placed");

    // 3. Detail layers: authorable, in the scene JSON only once authored, the
    // weights only with a flag on, and none of it on glass.
    check(!captured_material(doc.scene())["remix_plus"].contains("detail_layers"), "No detail layers until authored");
    const auto strength = field(doc, shader, "inputs:detail_normal_strength");
    check(strength["requires"] == "detail_layers" && strength["runtimes"] == Json::array({"remix_plus"}) &&
            strength["group"] == "Detail Layers (second UV set)" && strength["default"] == 0.f,
          "Detail normal strength is a Remix Plus field carried by the detail layers struct");
    check(field(doc, shader, "inputs:layer_mask_vertex_threshold")["requires"] == "detail_layer_weights", "The weights need revision 2");
    check(field(doc, shader, "inputs:layer_mask_channel")["choices"] == Json::array({0, 1, 2, 3}), "The mask channel is a choice");
    // Remix Plus dev reads none of these from a mod's USD: only a plugin's API
    // call sets them.
    for (const char* name : {"inputs:detail_normal_texture", "inputs:detail_normal_strength", "inputs:detail_normal_texcoord_scale",
                             "inputs:layer_mask_texture", "inputs:layer_mask_channel", "inputs:layer_mask_strength", "inputs:layer_albedo",
                             "inputs:layer_roughness", "inputs:layer_metallic", "inputs:layer_texcoord_scale",
                             "inputs:detail_normal_vertex_weight", "inputs:detail_normal_vertex_weight_channel",
                             "inputs:layer_mask_vertex_threshold", "inputs:layer_mask_vertex_threshold_channel", "inputs:layer_mask_edge_width"})
      check(field(doc, shader, name)["api_only"] == true, std::string(name) + " is marked API only");
    // Dev 1ee4a2c reads the clear coat and pearlescent inputs from a mod too.
    for (const char* name : {"inputs:albedo_tint", "inputs:texture_scale", "inputs:sky_lit_particle", "inputs:dielectric_specular",
                             "inputs:specular_occlusion_constant", "inputs:bsdf_model", "inputs:clear_coat_weight", "inputs:clear_coat_roughness",
                             "inputs:pearlescent_color", "inputs:pearlescent_weight", "inputs:pearlescent_exponent"})
      check(!field(doc, shader, name).contains("api_only"), std::string(name) + " is read from a mod");
    check(field(doc, shader, "inputs:clear_coat_roughness")["default"] == 0.05f && field(doc, shader, "inputs:clear_coat_weight")["requires"] == "clear_coat" &&
            field(doc, shader, "inputs:pearlescent_exponent")["min"] == 0.1 && field(doc, shader, "inputs:pearlescent_exponent")["default"] == 3.f,
          "The clear coat and pearlescent inputs take dev's ranges and defaults");
    const auto texture = root / "project" / "detail_normal.dds";
    std::ofstream(texture, std::ios::binary) << "DDS ";
    set(doc, shader, "inputs:detail_normal_texture", texture.string());
    set(doc, shader, "inputs:detail_normal_strength", 0.7);
    set(doc, shader, "inputs:detail_normal_texcoord_scale", Json::array({4.0, 8.0}));
    set(doc, shader, "inputs:layer_mask_strength", 1.0);
    set(doc, shader, "inputs:layer_mask_channel", 3);
    set(doc, shader, "inputs:layer_albedo", Json::array({0.62, 0.62, 0.64}));
    set(doc, shader, "inputs:layer_metallic", 1.0);
    check(refused([&] { set(doc, shader, "inputs:layer_mask_channel", 4); }), "A fifth mask channel is refused");
    check(refused([&] { set(doc, shader, "inputs:detail_normal_strength", 1.5); }), "A strength above 1 is refused");
    check(refused([&] { set(doc, shader, "inputs:detail_normal_texcoord_scale", Json::array({1.0, 1.0, 1.0})); }), "A UV scale takes two values");
    {
      const auto plus = captured_material(doc.scene())["remix_plus"];
      const auto& d = plus["detail_layers"];
      check(d["detail_normal_texture"].get<std::string>().find("detail_normal.dds") != std::string::npos, "The detail normal map resolves");
      check(close(d["detail_normal_strength"], 0.7f) && d["detail_normal_texcoord_scale"] == Json::array({4.0, 8.0}) &&
              d["layer_mask_channel"] == 3 && close(d["layer_mask_strength"], 1.f) && close(d["layer_metallic"], 1.f) &&
              close(d["layer_roughness"], 0.5f) && d["layer_mask_texture"] == "",
            "The detail layers reach the viewport with the runtime's defaults for what is unset");
      check(!plus.contains("detail_layer_weights"), "No weights without a flag");
    }
    set(doc, shader, "inputs:layer_mask_vertex_threshold", true);
    set(doc, shader, "inputs:layer_mask_vertex_threshold_channel", 0);
    set(doc, shader, "inputs:layer_mask_edge_width", 0.1);
    {
      const auto w = captured_material(doc.scene())["remix_plus"]["detail_layer_weights"];
      check(w["layer_mask_threshold"] == true && w["detail_normal"] == false && w["layer_mask_channel"] == 0 && close(w["edge_width"], 0.1f),
            "The vertex colour weights reach the viewport");
    }
    doc.undo(); doc.undo(); doc.undo();
    check(!captured_material(doc.scene())["remix_plus"].contains("detail_layer_weights"), "The weights are undoable");
    set(doc, shader, "inputs:detail_normal_vertex_weight", true);

    // 4. Sky-lit particles: in the JSON only when on.
    check(!captured_material(doc.scene())["remix_plus"].contains("sky_lit_particle"), "No sky-lit key until authored");
    check(field(doc, shader, "inputs:sky_lit_particle")["requires"] == "sky_lit_particle" &&
            !field(doc, shader, "inputs:sky_lit_particle").contains("previewed"),
          "Sky-lit particles are carried by their struct and shown in the viewport");
    set(doc, shader, "inputs:sky_lit_particle", true);
    check(captured_material(doc.scene())["remix_plus"]["sky_lit_particle"] == true, "Sky-lit particles reach the viewport");

    // 5. The energy-conserving BSDF's opt-in and OpenPBR inputs, and dielectric
    // specular and specular occlusion, all as Remix Plus dev @ 1ee4a2c reads
    // them: authorable and labelled. The OpenPBR inputs reach the viewport's
    // material once authored; the others leave it unchanged.
    {
      const auto before = captured_material(doc.scene());
      const char* openpbr_inputs[] = {"inputs:bsdf_model", "inputs:base_diffuse_roughness", "inputs:specular_weight", "inputs:specular_color",
                                      "inputs:specular_ior", "inputs:clear_coat_color", "inputs:clear_coat_ior", "inputs:clear_coat_darkening",
                                      "inputs:clear_coat_weight_texture", "inputs:clear_coat_weight_texture_channel",
                                      "inputs:clear_coat_roughness_ramp_min", "inputs:clear_coat_roughness_ramp_max", "inputs:fuzz_weight",
                                      "inputs:fuzz_color", "inputs:fuzz_roughness", "inputs:thin_film_ior"};
      for (const char* name : openpbr_inputs) {
        const auto f = field(doc, shader, name);
        check(!f.is_null() && !f.contains("upcoming") && !f.contains("needs_bsdf") && !f.contains("api_only") &&
                f["runtimes"] == Json::array({"remix_plus"}) && f["tooltip"].get<std::string>().find("energy-conserving BSDF") != std::string::npos,
              std::string(name) + " is a Remix Plus input of the energy-conserving BSDF");
        // The viewport sends all but the coat weight map through the OpenPBR struct.
        const bool map = std::string(name) == "inputs:clear_coat_weight_texture";
        check(map ? f["previewed"] == false : (f["requires"] == "open_pbr" && !f.contains("previewed")),
              std::string(name) + (map ? " shows in game only" : " is carried by the OpenPBR struct"));
      }
      // Dev's LIST_OPAQUE_MATERIAL_CONSTANTS: types, ranges and defaults.
      for (const auto& [name, type, minimum, maximum, fallback] : std::vector<std::tuple<const char*, const char*, double, double, Json>>{
             {"inputs:bsdf_model", "int", 0, 1, 0}, {"inputs:specular_weight", "float", 0, 1, 1.f},
             {"inputs:specular_color", "color3f", 0, 1, Json::array({1, 1, 1})}, {"inputs:specular_ior", "float", 1, 3, 1.5f},
             {"inputs:base_diffuse_roughness", "float", 0, 1, 0.f}, {"inputs:clear_coat_color", "color3f", 0, 1, Json::array({1, 1, 1})},
             {"inputs:clear_coat_ior", "float", 1, 3, 1.5f}, {"inputs:clear_coat_darkening", "float", 0, 1, 0.f},
             {"inputs:clear_coat_weight_texture_channel", "int", 0, 3, 0}, {"inputs:clear_coat_roughness_ramp_min", "float", 0, 1, 0.f},
             {"inputs:clear_coat_roughness_ramp_max", "float", 0, 1, 0.f}, {"inputs:fuzz_weight", "float", 0, 1, 0.f},
             {"inputs:fuzz_color", "color3f", 0, 1, Json::array({1, 1, 1})}, {"inputs:fuzz_roughness", "float", 0, 1, 0.5f},
             {"inputs:thin_film_ior", "float", 1, 3, 1.5f}}) {
        const auto f = field(doc, shader, name);
        check(f["type"] == type && f["default"] == fallback && (f["control"] == "choice" || (f["min"] == minimum && f["max"] == maximum)),
              std::string(name) + " has the runtime's type, range and default");
      }
      check(field(doc, shader, "inputs:clear_coat_weight_texture")["type"] == "asset", "The coat weight map is a texture");
      check(field(doc, shader, "inputs:clear_coat_weight_texture_channel")["choices"] == Json::array({0, 1, 2, 3}) &&
              field(doc, shader, "inputs:bsdf_model")["choices"] == Json::array({0, 1}), "Channel and opt-in are choices");
      check(field(doc, shader, "inputs:specular_color")["tooltip"].get<std::string>().find("F82") != std::string::npos,
            "Specular Color describes the metal tint");
      // Dev reads dielectric specular and specular occlusion from a mod (behind
      // runtime options); the viewport does not show them.
      for (const char* name : {"inputs:dielectric_specular", "inputs:dielectric_specular_direct_only", "inputs:specular_occlusion_constant",
                               "inputs:specular_occlusion_strength", "inputs:specular_occlusion_texture"}) {
        const auto f = field(doc, shader, name);
        check(!f.is_null() && !f.contains("upcoming") && f["previewed"] == false && f["runtimes"] == Json::array({"remix_plus"}) &&
                f["tooltip"].get<std::string>().find("in game only") != std::string::npos,
              std::string(name) + " is a Remix Plus input shown in game only");
      }
      check(field(doc, shader, "inputs:specular_occlusion_texture")["type"] == "asset",
            "The specular occlusion map is a texture");
      check(field(doc, shader, "inputs:dielectric_specular")["default"] == Json::array({0, 0, 0}) &&
              field(doc, shader, "inputs:specular_occlusion_constant")["default"] == 1.f && field(doc, shader, "inputs:specular_occlusion_strength")["max"] == 1,
            "Dielectric specular and specular occlusion take dev's ranges and defaults");
      set(doc, shader, "inputs:bsdf_model", 1);
      set(doc, shader, "inputs:fuzz_weight", 0.6);
      set(doc, shader, "inputs:fuzz_color", Json::array({0.2, 0.3, 0.9}));
      set(doc, shader, "inputs:specular_occlusion_constant", 0.4);
      set(doc, shader, "inputs:dielectric_specular", Json::array({0.08, 0.08, 0.08}));
      set(doc, shader, "inputs:specular_ior", 1.33);
      set(doc, shader, "inputs:specular_color", Json::array({0.9, 0.8, 0.7}));
      set(doc, shader, "inputs:dielectric_specular_direct_only", true);
      check(refused([&] { set(doc, shader, "inputs:bsdf_model", 2); }), "bsdf_model takes 0 or 1");
      auto after = captured_material(doc.scene());
      const auto open_pbr = after["remix_plus"]["open_pbr"];
      check(open_pbr["bsdf_model"] == 1 && std::abs(open_pbr["fuzz_weight"].get<float>() - .6f) < 1e-6f &&
              std::abs(open_pbr["specular_ior"].get<float>() - 1.33f) < 1e-6f && std::abs(open_pbr["fuzz_color"][2].get<float>() - .9f) < 1e-6f &&
              open_pbr["coat_ior"] == 1.5f && open_pbr["coat_darkening"] == 0.f && open_pbr["fuzz_roughness"] == .5f &&
              open_pbr["thin_film_ior"] == 1.5f && open_pbr["coat_weight_texture_channel"] == 0,
            "The OpenPBR inputs reach the viewport's material, unset ones at the runtime's defaults");
      after["remix_plus"].erase("open_pbr");
      check(after == before, "Inputs the viewport does not send leave the rest of its material unchanged");
      check(field(doc, shader, "inputs:bsdf_model")["value"] == 1 && field(doc, shader, "inputs:bsdf_model")["overridden"] == true,
            "bsdf_model lands in the edit layer");
    }

    // 6. Light gobos on a sphere light: written under inputs:shaping:gobo:, which
    // applies the shaping without narrowing the light.
    const auto light = doc.dispatch({{"op", "add_light"}, {"type", "SphereLight"}})["selection"].get<std::string>();
    {
      const auto file = field(doc, light, "inputs:shaping:gobo:file");
      check(file["group"] == "Gobo" && file["previewed"] == false && file["runtimes"] == Json::array({"remix_plus"}), "A sphere light offers a gobo");
      check(field(doc, light, "inputs:shaping:gobo:wrap_mode")["choices"] == Json::array({"clamp", "repeat", "mirror", "extend"}) &&
              field(doc, light, "inputs:shaping:gobo:sprite_sheet_loop_mode")["choices"] == Json::array({"loop", "ping_pong", "random", "once"}) &&
              field(doc, light, "inputs:shaping:gobo:color_space")["choices"] == Json::array({"auto", "srgb"}),
            "Gobo tokens are choices");
      size_t count = 0;
      const auto inspected = doc.inspect(light);
      for (const auto& f : inspected["authoring"]["fields"])
        if (f["property"].get<std::string>().rfind("inputs:shaping:gobo:", 0) == 0) ++count;
      check(count == 24, "All 24 gobo attributes are offered, not " + std::to_string(count));
      const auto before = doc.scene()["lights"];
      const auto gobo = root / "project" / "window.dds";
      std::ofstream(gobo, std::ios::binary) << "DDS ";
      set(doc, light, "inputs:shaping:gobo:file", gobo.string());
      set(doc, light, "inputs:shaping:gobo:wrap_mode", "repeat");
      set(doc, light, "inputs:shaping:gobo:scroll_speed", Json::array({0.5, 0.0}));
      set(doc, light, "inputs:shaping:gobo:sprite_sheet_fps", -12.0);
      check(refused([&] { set(doc, light, "inputs:shaping:gobo:wrap_mode", "tile"); }), "An unknown wrap mode is refused");
      auto prim = doc.stage()->GetPrimAtPath(SdfPath(light));
      check(prim.HasAPI<UsdLuxShapingAPI>(), "A gobo applies the shaping the runtime needs");
      float cone = 0;
      prim.GetAttribute(TfToken("inputs:shaping:cone:angle")).Get(&cone);
      check(cone == 180.f, "The shaping it applies keeps the light emitting everywhere");
      TfToken wrap;
      check(prim.GetAttribute(TfToken("inputs:shaping:gobo:wrap_mode")).Get(&wrap) && wrap == TfToken("repeat"), "The wrap mode is a token");
      check(doc.scene()["lights"] == before, "The viewport's light is unchanged: gobos show in game only");
      check(field(doc, light, "inputs:shaping:gobo:file")["value"] == "window.dds", "The gobo texture is relative to its layer");
    }

    // 7. Save, reopen and packaging keep it all.
    doc.save();
    {
      editor::Document reopened;
      reopened.open(root / "project" / "project.usda");
      const auto plus = captured_material(reopened.scene())["remix_plus"];
      check(close(plus["detail_layers"]["detail_normal_strength"], 0.7f) && plus["detail_layer_weights"]["detail_normal"] == true &&
              plus["sky_lit_particle"] == true,
            "Detail layers and sky-lit particles survive save and reopen");
      check(field(reopened, shader, "inputs:bsdf_model")["value"] == 1 && close(field(reopened, shader, "inputs:fuzz_weight")["value"], 0.6f),
            "Upcoming inputs survive save and reopen");
      check(field(reopened, light, "inputs:shaping:gobo:wrap_mode")["value"] == "repeat", "Gobos survive save and reopen");
      check(has_second_set(reopened.scene()), "The placed model's second UV set survives save and reopen");
    }
    doc.package(root / "package");
    const auto packaged = folder_text(root / "package");
    for (const char* text : {"inputs:detail_normal_strength = 0.7", "inputs:layer_mask_channel = 3", "inputs:detail_normal_vertex_weight = 1",
                             "inputs:sky_lit_particle = 1", "int inputs:bsdf_model = 1", "float inputs:specular_ior = 1.33",
                             "color3f inputs:specular_color = (0.9", "color3f inputs:dielectric_specular = (0.08", "bool inputs:dielectric_specular_direct_only = 1",
                             "float inputs:specular_occlusion_constant = 0.4", "inputs:fuzz_weight = 0.6", "inputs:shaping:gobo:wrap_mode = \"repeat\"",
                             "primvars:st1"})
      check(packaged.find(text) != std::string::npos, std::string("The packaged mod keeps ") + text);
    check(errors.IsClean(), "USD reported errors");
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  fs::remove_all(root);
  std::cout << "Remix Plus feature coverage: second UV set, detail layers, sky-lit particles, gobos and energy-conserving BSDF inputs\n";
  return 0;
}
