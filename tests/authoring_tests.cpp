#include "document.h"
#include <fstream>
#include <iostream>
#include <chrono>
#include <pxr/base/tf/errorMark.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/sdf/copyUtils.h>
#include <pxr/usd/usd/editContext.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>

using editor::Json;
namespace fs = std::filesystem;
PXR_NAMESPACE_USING_DIRECTIVE
namespace {
void check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
std::string text(const fs::path& path) { std::ifstream file(path); return {std::istreambuf_iterator<char>(file), {}}; }
Json field(editor::Document& doc, const std::string& path, const std::string& name) {
  const auto inspected = doc.inspect(path);
  for (const auto& field : inspected["authoring"]["fields"]) if (field["property"] == name) return field;
  return nullptr;
}
}
int main() {
  const auto root = fs::temp_directory_path() / ("remix-authoring-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(root);
  try {
    TfErrorMark errors;
    const auto capture = fs::path(FIXTURE_DIR) / "capture.usda";
    const auto original = text(capture);
    editor::Document doc;
    doc.create(capture, root / "project.usda");
    const std::string mesh = "/RootNode/instances/inst_0123456789ABCDEF_0/mesh";
    const std::string material = "/RootNode/Looks/mat_0123456789ABCDEF";
    const std::string shader = material + "/Shader";
    auto set = [&](const std::string& path, const std::string& property, Json value) {
      doc.dispatch({{"op", "set_authoring_property"}, {"path", path}, {"property", property}, {"value", value}});
    };
    check(doc.inspect(mesh)["authoring"]["kind"] == "mesh", "Mesh classification");
    check(field(doc, mesh, "points").is_null() && field(doc, mesh, "primvars:st").is_null(), "Raw geometry must stay out of authoring fields");
    check(doc.inspect(mesh)["authoring"]["materials"][0]["path"] == material, "Bound material resolution");
    set(mesh, "doubleSided", true);
    check(field(doc, mesh, "doubleSided")["overridden"], "Instance edits must identify the replacement-layer override");
    const auto shared = doc.scene();
    for (const auto& instance : shared["meshes"]) check(instance["double_sided"], "Shared capture edits affect all instances");
    doc.dispatch({{"op", "reset_authoring_property"}, {"path", mesh}, {"property", "doubleSided"}});
    check(field(doc, mesh, "doubleSided")["value"] == false, "Reset must reveal the inherited default");
    doc.undo(); check(field(doc, mesh, "doubleSided")["value"] == true, "Reset must be undoable");
    doc.redo(); check(field(doc, mesh, "doubleSided")["value"] == false, "Reset redo");
    // Every category RTX Remix reads from a mod's mesh is editable, and reaches the
    // instance flags the viewport submits.
    {
      size_t categories = 0;
      const auto inspected = doc.inspect(mesh);
      for (const auto& f : inspected["authoring"]["fields"])
        if (f["group"] == "Remix Categories") {
          ++categories;
          check(f["property"].get<std::string>().rfind("remix_category:", 0) == 0 && f["type"] == "bool" && f.contains("tooltip"),
                "Remix categories are tooltipped booleans");
        }
      check(categories == 26, "All 25 of RTX Remix's mesh categories and Remix Plus's hex tiling are offered, not " + std::to_string(categories));
      check(field(doc, mesh, "remix_category:hair_cards")["runtimes"] == Json::array({"remix", "remix_plus"}) &&
              !field(doc, mesh, "remix_category:sky").contains("runtimes"),
            "Categories OpenRemix ignores are dimmed under it; the others are not");
      const auto before = doc.scene()["meshes"][0]["surfaces"][0]["category_flags"];
      set(mesh, "remix_category:hair_cards", true);
      check(field(doc, mesh, "remix_category:hair_cards")["overridden"].get<bool>(), "A category edit lands in the edit layer");
      check(doc.scene()["meshes"][0]["surfaces"][0]["category_flags"] != before, "A category edit reaches the viewport's instance flags");
      doc.undo();
      check(doc.scene()["meshes"][0]["surfaces"][0]["category_flags"] == before, "A category edit is undoable");
    }
    // Hex tiling goes on the meshes, the only place the runtime reads it from a mod.
    // Set on a material, it reaches every mesh that uses the material, as one edit.
    {
      const std::string hex = "remix_category:hex_tiling";
      const std::string captured = "/RootNode/meshes/mesh_0123456789ABCDEF/mesh";
      auto tiled = [&](size_t index) { return (doc.scene()["meshes"][index]["surfaces"][0]["category_flags"].get<uint32_t>() & (1u << 30)) != 0; };
      check(field(doc, mesh, hex)["runtimes"] == Json::array({"remix_plus"}), "Hex tiling is dimmed outside Remix Plus");
      check(field(doc, material, hex)["value"] == false && field(doc, material, hex)["overridden"] == false && !tiled(0), "Nothing is tagged at first");
      set(material, hex, true);
      for (const auto& path : {material, shader, mesh, captured})
        check(field(doc, path, hex)["value"] == true && field(doc, path, hex)["overridden"] == true, "Tagging a material tags its mesh: " + path);
      check(tiled(0) && tiled(1), "Hex tiling reaches every instance the viewport submits");
      doc.undo(); check(field(doc, mesh, hex)["value"] == false && !tiled(0), "Tagging a material is one undo step");
      doc.redo(); check(tiled(1), "Tagging a material can be redone");
      doc.dispatch({{"op", "reset_authoring_property"}, {"path", material}, {"property", hex}});
      check(field(doc, mesh, hex)["overridden"] == false && !tiled(0), "Resetting the material's tag clears it from its meshes");
      set(mesh, hex, true);
      check(field(doc, material, hex)["value"] == true, "A material shows a tag set on its only mesh");
      doc.undo(); doc.undo(); doc.undo();
    }
    // A material shared by two meshes, one of them through a subset, beside a mesh with another material.
    {
      const std::string hex = "remix_category:hex_tiling", meshes = "/RootNode/meshes/mesh_0123456789ABCDEF/";
      const auto shared_root = root / "shared";
      fs::create_directories(shared_root);
      const auto shared_capture = shared_root / "capture.usda";
      fs::copy_file(capture, shared_capture);
      {
        auto stage = UsdStage::Open(shared_capture.string());
        const auto source = stage->GetPrimAtPath(SdfPath(meshes + "mesh"));
        const auto layer = stage->GetRootLayer();
        for (const char* name : {"subset", "other"}) SdfCopySpec(layer, source.GetPath(), layer, SdfPath(meshes + name));
        const auto other = UsdShadeMaterial::Define(stage, SdfPath("/RootNode/Looks/mat_00000000000000AA"));
        for (const char* name : {"subset", "other"}) UsdShadeMaterialBindingAPI(stage->GetPrimAtPath(SdfPath(meshes + name))).Bind(other);
        auto subset = UsdGeomSubset::CreateGeomSubset(UsdGeomMesh(stage->GetPrimAtPath(SdfPath(meshes + "subset"))), TfToken("part"),
          UsdGeomTokens->face, VtIntArray{0}, TfToken("materialBind"));
        UsdShadeMaterialBindingAPI::Apply(subset.GetPrim()).Bind(UsdShadeMaterial(stage->GetPrimAtPath(SdfPath(material))));
        layer->Save();
      }
      editor::Document two;
      two.create(shared_capture, shared_root / "project/work.usda");
      auto edit = [&](const std::string& path, bool value) {
        two.dispatch({{"op", "set_authoring_property"}, {"path", path}, {"property", hex}, {"value", value}});
      };
      edit(meshes + "mesh", true);
      check(field(two, material, hex)["value"] == false && field(two, material, hex)["overridden"] == true,
            "A material is tagged only when every mesh that uses it is");
      edit(material, true);
      check(field(two, meshes + "mesh", hex)["value"] == true && field(two, meshes + "subset", hex)["value"] == true && field(two, material, hex)["value"] == true,
            "A material's tag reaches meshes that use it through a subset");
      check(field(two, meshes + "other", hex)["value"] == false, "Meshes with another material stay untagged");
      edit(material, false);
      check(field(two, meshes + "mesh", hex)["value"] == false && field(two, meshes + "subset", hex)["value"] == false, "Untagging a material untags its meshes");
    }
    set(shader, "inputs:metallic_constant", 0.8);
    check(std::abs(doc.scene()["materials"][0]["metallic"].get<float>() - 0.8f) < 0.001, "Omitted shader inputs must be authorable");
    set(material, "inputs:wrap_mode_u", 2);
    check(doc.scene()["materials"][0]["wrap_mode_u"] == 2, "Material selection must target its shader, including uint attributes");
    // Remix Plus inputs: two-component texture transforms and the clear coat.
    set(shader, "inputs:texture_scale", Json::array({2.0, 0.5}));
    check(field(doc, shader, "inputs:texture_scale")["value"] == Json::array({2.0, 0.5}), "Texture scale authors as two values");
    {
      bool rejected = false;
      try { set(shader, "inputs:texture_scale", Json::array({1.0, 1.0, 1.0})); } catch (const std::exception&) { rejected = true; }
      check(rejected, "A two-value input rejects three");
    }
    // Remix Flags are read by the game's runtime from the mod only: authored, and
    // nothing in the material the viewport submits changes.
    {
      const auto before = doc.scene()["materials"][0];
      set(shader, "inputs:ignore_material", true);
      set(shader, "inputs:preload_textures", true);
      check(field(doc, shader, "inputs:ignore_material")["value"] == true && field(doc, shader, "inputs:ignore_material")["overridden"].get<bool>() &&
              field(doc, shader, "inputs:preload_textures")["group"] == "Remix Flags",
            "Remix Flags are authorable");
      check(field(doc, shader, "inputs:ignore_material")["previewed"] == false &&
              field(doc, shader, "inputs:preload_textures")["runtimes"] == Json::array({"remix", "remix_plus"}),
            "Remix Flags say they show in game only");
      check(doc.scene()["materials"][0] == before, "Remix Flags leave the viewport's material unchanged");
      doc.undo(); doc.undo();
      check(field(doc, shader, "inputs:ignore_material")["value"] == false, "Remix Flags are undoable");
    }
    set(shader, "inputs:clear_coat_weight", 0.75);
    check(std::abs(field(doc, shader, "inputs:clear_coat_weight")["value"].get<float>() - 0.75f) < 0.001, "Clear coat weight is authorable");
    check(field(doc, shader, "inputs:anisotropy")["property"] == "inputs:anisotropy", "Anisotropy authors the runtime's input name");
    // Captured lights keep their brightness in their colour: a light colour is HDR,
    // and a material colour is still 0..1.
    {
      const auto hdr = doc.dispatch({{"op", "add_light"}, {"type", "SphereLight"}})["selection"].get<std::string>();
      set(hdr, "inputs:color", Json::array({58.8, 27.0, 14.7}));
      check(std::abs(field(doc, hdr, "inputs:color")["value"][0].get<float>() - 58.8f) < 1e-3f, "A light colour above one is authored");
      bool rejected = false;
      try { set(shader, "inputs:diffuse_color_constant", Json::array({2.0, 0.5, 0.5})); } catch (const std::exception&) { rejected = true; }
      check(rejected, "A material colour above one is refused");
    }
    // Sprite sheets, displacement and Remix Plus inputs reach the material the viewport submits.
    set(shader, "inputs:sprite_sheet_rows", 4);
    set(shader, "inputs:sprite_sheet_cols", 2);
    set(shader, "inputs:sprite_sheet_fps", 12);
    set(shader, "inputs:displace_out", 0.1);
    {
      const auto submitted = doc.scene()["materials"][0];
      check(submitted["sprite_sheet"]["rows"] == 4 && submitted["sprite_sheet"]["columns"] == 2 && submitted["sprite_sheet"]["fps"] == 12,
            "The sprite sheet reaches the viewport");
      check(std::abs(submitted["displace_out"].get<float>() - 0.1f) < 1e-6f, "Displacement reaches the viewport");
      check(submitted["remix_plus"]["texture_transform"]["scale"] == Json::array({2.0, 0.5}) &&
              std::abs(submitted["remix_plus"]["clear_coat"]["weight"].get<float>() - 0.75f) < 1e-6f,
            "Remix Plus's texture transform and clear coat reach the viewport");
    }
    // OpenRemix's extensions as openremix:* attributes reach the material JSON the viewport submits.
    set(shader, "openremix:metal:color", Json::array({0.9, 0.8, 0.5}));
    set(shader, "openremix:remap:roughness:channel", 3);
    set(shader, "openremix:directSpecular", false);
    {
      const auto extensions = doc.scene()["materials"][0]["extensions"];
      check(extensions["metal_color"].size() == 3 && extensions["remap"]["roughness"]["channel"] == 3 && extensions["direct_specular"] == false,
            "OpenRemix extensions are composed for the viewport");
    }
    check(!doc.scene()["materials"][0].contains("iridescence"), "No thin film until enabled");
    check(field(doc, shader, "openremix:iridescence:filmIor")["enabled_by"] == "inputs:enable_thin_film", "Iridescence controls follow the thin-film switch");
    set(shader, "inputs:enable_thin_film", true);
    set(shader, "inputs:thin_film_thickness_constant", 450);
    set(shader, "openremix:iridescence:filmIor", 2.4);
    set(shader, "openremix:iridescence:flowAmplitude", 300);
    const auto film = doc.scene()["materials"][0]["iridescence"];
    check(film["thickness"] == 450 && std::abs(film["ior"].get<float>() - 2.4f) < 0.001 && film["flow_amplitude"] == 300 &&
          film["strength"] == 1, "OpenRemix iridescence attributes must be authorable beside the MDL inputs");
    check(field(doc, shader, "openremix:iridescence:filmIor")["overridden"], "Iridescence edits land in the edit layer");
    // Converting the surface model swaps AperturePBR's module and carries the
    // texture into the transmission slot.
    std::ofstream(root / "glass.dds") << "DDS ";
    set(shader, "inputs:diffuse_texture", (root / "glass.dds").string());
    check(field(doc, shader, "inputs:thin_walled").is_null(), "Opaque materials have no transmission controls");
    doc.dispatch({{"op", "set_material_model"}, {"path", material}, {"model", "translucent"}});
    auto glass = doc.scene()["materials"][0];
    check(glass["kind"] == "translucent" && doc.inspect(material)["authoring"]["surface_model"] == "translucent",
          "Materials convert to translucent");
    check(fs::path(glass["albedo_texture"].get<std::string>()).filename() == "glass.dds", "Conversion keeps the material's texture");
    // The film carries over: OpenRemix colours glass and water with it too.
    check(glass.contains("iridescence") && !field(doc, shader, "openremix:iridescence:filmIor").is_null(), "Glass keeps its film");
    check(field(doc, shader, "openremix:iridescence:structural").is_null() &&
          field(doc, shader, "inputs:thin_film_thickness_from_albedo_alpha").is_null(), "Glass has no structural colour or thickness from alpha");
    check(field(doc, shader, "openremix:subsurface:weight").is_null(), "Glass has no subsurface scattering");
    check(field(doc, shader, "inputs:transmittance_measurement_distance")["disabled_by"] == "inputs:thin_walled",
          "A thin wall has no measurement distance");
    set(shader, "inputs:thin_walled", true); set(shader, "inputs:transmittance_measurement_distance", 4);
    glass = doc.scene()["materials"][0];
    check(glass["thin_walled"] == true && glass["transmittance_distance"] == 4, "Translucent body controls reach the renderer snapshot");
    // AperturePBR_Translucent animates its emissive map alone too (Remix Plus).
    check(field(doc, shader, "inputs:enable_emission_animated_only")["group"] == "Animation" &&
            field(doc, shader, "inputs:enable_emission_animated_only")["requires"] == "sprite_sheet", "Glass offers emission-only animation");
    check(field(doc, shader, "inputs:ignore_material")["group"] == "Remix Flags" && field(doc, shader, "inputs:preload_textures")["group"] == "Remix Flags",
          "Glass has the Remix Flags");
    check(glass["remix_plus"]["emission_animated_only"] == false, "Emission-only animation is off on glass until authored");
    set(shader, "inputs:enable_emission_animated_only", true);
    check(doc.scene()["materials"][0]["remix_plus"]["emission_animated_only"] == true, "Emission-only animation on glass reaches the viewport");
    doc.undo();
    check(doc.scene()["materials"][0]["remix_plus"]["emission_animated_only"] == false, "Emission-only animation on glass is undoable");
    doc.dispatch({{"op", "set_material_model"}, {"path", material}, {"model", "opaque"}});
    check(doc.scene()["materials"][0]["kind"] == "opaque", "Materials convert back to opaque");
    doc.undo(); check(doc.scene()["materials"][0]["kind"] == "translucent", "Surface model undo");
    doc.redo();
    bool rejected = false;
    try { doc.dispatch({{"op", "set_material_model"}, {"path", material}, {"model", "portal"}}); } catch (const std::exception&) { rejected = true; }
    check(rejected, "Unsupported surface models are rejected");
    // Subsurface scattering: RTX Remix's inputs, and OpenRemix's weight.
    const std::string use_profile = "inputs:subsurface_diffusion_profile";
    const std::string use_distance = "inputs:subsurface_measurement_distance";
    check(field(doc, shader, use_profile)["value"] == false &&
          field(doc, shader, "openremix:subsurface:weight")["value"] == 1 &&
          field(doc, shader, "inputs:subsurface_radius")["control"] == "vector" &&
          field(doc, shader, "inputs:subsurface_radius")["enabled_by"] == use_profile &&
          field(doc, shader, use_distance)["disabled_by"] == use_profile &&
          field(doc, shader, "inputs:subsurface_single_scattering_albedo")["enabled_by"] == use_distance &&
          field(doc, shader, "inputs:subsurface_transmittance_color")["value"] == Json::array({0.5, 0.5, 0.5}),
          "Subsurface controls on opaque materials");
    check(!doc.scene()["materials"][0].contains("subsurface"), "No subsurface until a profile or a measurement distance");
    set(shader, use_profile, true);
    // A distance, not a colour: mods author it above 1.
    set(shader, "inputs:subsurface_radius", Json::array({3.5, 1.5, 0.5}));
    set(shader, "inputs:subsurface_radius_scale", 22);
    check(field(doc, shader, "inputs:subsurface_transmittance_color")["value"] == Json::array({1, 1, 1}),
          "A profile's unauthored transmittance leaves the albedo");
    auto sss = doc.scene()["materials"][0]["subsurface"];
    check(sss["diffusion_profile"] == true && sss["weight"] == 1 && sss["radius"] == Json::array({3.5, 1.5, 0.5}) &&
          sss["radius_scale"] == 22 && sss["max_sample_radius"] == 16 && sss["transmittance"] == Json::array({1, 1, 1}),
          "A diffusion profile reaches the renderer snapshot");
    rejected = false;
    try { set(shader, "inputs:subsurface_radius", Json::array({1, -1, 0})); } catch (const std::exception&) { rejected = true; }
    check(rejected, "A negative radius is rejected");
    set(shader, "inputs:subsurface_radius", Json::array({0, 0, 0}));
    check(doc.scene()["materials"][0]["subsurface"]["radius"] == Json::array({0, 0, 0}), "A zero radius is allowed (only directions must be nonzero)");
    set(shader, "openremix:subsurface:weight", 0);
    check(!doc.scene()["materials"][0].contains("subsurface"), "A weight of zero turns subsurface off");
    set(shader, "openremix:subsurface:weight", 0.5);
    set(shader, use_profile, false);
    check(!doc.scene()["materials"][0].contains("subsurface"), "No subsurface without a profile or a measurement distance");
    set(shader, use_distance, 0.5);
    set(shader, "inputs:subsurface_single_scattering_albedo", Json::array({0.75, 0.5, 0.25}));
    sss = doc.scene()["materials"][0]["subsurface"];
    check(sss["diffusion_profile"] == false && sss["weight"] == 0.5 && sss["measurement_distance"] == 0.5 &&
          sss["transmittance"] == Json::array({0.5, 0.5, 0.5}) && sss["single_scattering_albedo"] == Json::array({0.75, 0.5, 0.25}),
          "A thin opaque material reaches the renderer snapshot");
    const auto before = editor::layer_text(doc.stage()->GetEditTarget().GetLayer());
    for (auto invalid : Json::array({
      {{"op", "set_authoring_property"}, {"path", shader}, {"property", "inputs:metallic_constant"}, {"value", 2}},
      {{"op", "set_authoring_property"}, {"path", mesh}, {"property", "points"}, {"value", 0}}})) {
      bool rejected = false;
      try { doc.dispatch(invalid); } catch (const std::exception&) { rejected = true; }
      check(rejected && editor::layer_text(doc.stage()->GetEditTarget().GetLayer()) == before, "Invalid edits must roll back cleanly");
    }
    const auto light = doc.dispatch({{"op", "add_light"}, {"path", mesh}, {"type", "SphereLight"}, {"translation", {1, 2, 3}}})["selection"].get<std::string>();
    set(light, "inputs:intensity", 2); set(light, "inputs:exposure", 3);
    set(light, "inputs:enableColorTemperature", true); set(light, "inputs:colorTemperature", 2500);
    doc.dispatch({{"op", "set_light_type"}, {"path", light}, {"type", "RectLight"}});
    check(doc.inspect(light)["translation"] == Json::array({1, 2, 3}), "Type conversion must keep transforms");
    check(field(doc, light, "inputs:radius").is_null() && !field(doc, light, "inputs:width").is_null(), "Shape controls must follow the light type");
    set(light, "inputs:shaping:cone:softness", 0.4); set(light, "inputs:shaping:focus", 2);
    auto rendered = doc.scene()["lights"][0];
    check(rendered["intensity"] == 16, "Exposure must be applied once");
    check(rendered["color"][0] > rendered["color"][2], "Color temperature must affect rendered color");
    check(std::abs(rendered["cone_softness"].get<float>() - 0.4f) < 0.001 && rendered["focus"] == 2, "Cone parameters must reach the renderer snapshot");
    doc.dispatch({{"op", "set_light_type"}, {"path", light}, {"type", "SpotLight"}});
    check(doc.inspect(light)["authoring"]["light_type"] == "SpotLight", "Spot is a shaped sphere");
    doc.undo(); check(doc.inspect(light)["authoring"]["light_type"] == "RectLight", "Type conversion undo");
    doc.redo();
    doc.dispatch({{"op", "set_light_type"}, {"path", light}, {"type", "SphereLight"}});
    check(doc.scene()["lights"][0]["cone_angle"] == 180, "Sphere conversion must disable previous spotlight shaping");
    // An IES profile (UsdLuxShapingAPI) and OpenRemix's light cookie.
    std::ofstream(root / "fixture.ies") << "IESNA:LM-63-2002\nTILT=NONE\n1 1000 1 3 1 1 2 0 0 0\n1 1 100\n0 45 90\n0\n100 80 10\n";
    std::ofstream(root / "cookie.dds") << "DDS ";
    check(field(doc, light, "inputs:shaping:ies:file")["control"] == "file", "Sphere lights take an IES profile");
    set(light, "inputs:shaping:ies:file", (root / "fixture.ies").string());
    check(fs::path(doc.scene()["lights"][0]["ies"].get<std::string>()).filename() == "fixture.ies", "IES profile reaches the renderer snapshot");
    {
      const auto fresh = doc.dispatch({{"op", "add_light"}, {"type", "SphereLight"}})["selection"].get<std::string>();
      set(fresh, "inputs:shaping:ies:file", (root / "fixture.ies").string());
      const auto rendered_scene = doc.scene();
      for (const auto& rendered : rendered_scene["lights"]) if (rendered["id"] == fresh)
        check(rendered["cone_angle"] == 180, "An IES profile must not narrow a light to the shaping API's fallback cone");
      doc.undo(); doc.undo();
    }
    set(light, "inputs:remix:cookie:texture", (root / "cookie.dds").string());
    auto cookie = doc.scene()["lights"][0];
    check(cookie["cookie_fov"] == 60 && cookie["cookie_up"] == Json::array({0, 0, 1}), "A new cookie gets a projection width");
    set(light, "inputs:remix:cookie:up", Json::array({1, 0, 0}));
    check(doc.scene()["lights"][0]["cookie_up"] == Json::array({1, 0, 0}), "Cookie up is authorable");
    rejected = false;
    try { set(light, "inputs:remix:cookie:up", Json::array({0, 0, 0})); } catch (const std::exception&) { rejected = true; }
    check(rejected, "A zero cookie up is rejected");
    doc.dispatch({{"op", "set_light_type"}, {"path", light}, {"type", "RectLight"}});
    check(field(doc, light, "inputs:remix:cookie:texture").is_null() && !field(doc, light, "inputs:shaping:ies:file").is_null(),
          "Cookies are for sphere lights; IES profiles for area lights too");
    doc.dispatch({{"op", "set_light_type"}, {"path", light}, {"type", "SphereLight"}});
    // A light's strength in fog and haze, on every light type the runtime reads it on.
    {
      const std::string haze = "inputs:volumetric_radiance_scale";
      auto layer_has_it = [&](editor::Document& d) { return editor::layer_text(d.stage()->GetEditTarget().GetLayer()).find("volumetric_radiance_scale") != std::string::npos; };
      auto snapshot = [](editor::Document& d, const std::string& path) -> Json {
        const auto scene = d.scene();
        for (const auto& entry : scene["lights"]) if (entry["id"] == path) return entry;
        return nullptr;
      };
      for (const std::string type : {"SphereLight", "SpotLight", "RectLight", "DiskLight", "CylinderLight", "DistantLight"}) {
        const auto path = doc.dispatch({{"op", "add_light"}, {"type", type}})["selection"].get<std::string>();
        const auto fresh = field(doc, path, haze);
        check(fresh["value"] == 1 && fresh["default"] == 1 && fresh["overridden"] == false && fresh["switch"]["label"] == "Show in fog and haze",
              type + " offers its fog and haze strength, 1 by default");
        check(!layer_has_it(doc) && !snapshot(doc, path).contains("volumetric_radiance_scale"), "An untouched strength is not written: " + type);
        set(path, haze, 0);
        SdfValueTypeName written = doc.stage()->GetPrimAtPath(SdfPath(path)).GetAttribute(TfToken(haze)).GetTypeName();
        check(written == SdfValueTypeNames->Float, "The runtime reads the strength as a float: " + type);
        check(field(doc, path, haze)["value"] == 0 && snapshot(doc, path)["volumetric_radiance_scale"] == 0, "Zero reaches the document and the viewport: " + type);
        set(path, haze, 2.5);
        check(snapshot(doc, path)["volumetric_radiance_scale"] == 2.5, "Strengths above one are kept: " + type);
        doc.undo(); check(field(doc, path, haze)["value"] == 0, "Fog and haze strength undo: " + type);
        doc.redo(); check(field(doc, path, haze)["value"] == 2.5, "Fog and haze strength redo: " + type);
        doc.dispatch({{"op", "reset_authoring_property"}, {"path", path}, {"property", haze}});
        check(field(doc, path, haze)["value"] == 1 && field(doc, path, haze)["overridden"] == false && !snapshot(doc, path).contains("volumetric_radiance_scale"),
              "Reset brings the strength back to 1: " + type);
        doc.undo(); check(field(doc, path, haze)["value"] == 2.5, "The strength's reset is undoable: " + type);
        for (const Json& invalid : {Json(-0.5), Json(70000), Json("1"), Json(true)}) {
          rejected = false;
          try { set(path, haze, invalid); } catch (const std::exception&) { rejected = true; }
          check(rejected, "A strength outside the runtime's range is refused: " + invalid.dump());
        }
        for (int i = 0; i < 3; ++i) doc.undo(); // 2.5, 0 and the light
        check(!layer_has_it(doc), "Undo leaves no trace of the strength: " + type);
      }
      const auto dome = doc.dispatch({{"op", "add_light"}, {"type", "DomeLight"}})["selection"].get<std::string>();
      check(field(doc, dome, haze).is_null(), "The runtime does not read dome lights");
      doc.undo();
      // Captured lights, overridden in the mod: one that never had a strength, one with its own.
      const auto lit = root / "lit/capture.usda";
      fs::create_directories(lit.parent_path());
      std::ofstream(lit) << "#usda 1.0\n(\n    customLayerData = {\n        string lightspeed_layer_type = \"capture\"\n    }\n    defaultPrim = \"RootNode\"\n"
        "    metersPerUnit = 0.01\n    upAxis = \"Z\"\n)\ndef Xform \"RootNode\"\n{\n    def \"lights\"\n    {\n"
        "        def SphereLight \"light_0123456789ABCDEF\"\n        {\n            float inputs:intensity = 5\n        }\n"
        "        def DistantLight \"light_FEDCBA9876543210\"\n        {\n            float inputs:volumetric_radiance_scale = 0.5\n        }\n    }\n}\n";
      const auto lit_text = text(lit);
      const std::string plain = "/RootNode/lights/light_0123456789ABCDEF", scaled = "/RootNode/lights/light_FEDCBA9876543210";
      editor::Document captured;
      captured.create(lit, root / "lit/project.usda");
      auto set_haze = [&](const std::string& path, Json value) {
        captured.dispatch({{"op", "set_authoring_property"}, {"path", path}, {"property", haze}, {"value", value}});
      };
      check(field(captured, scaled, haze)["value"] == 0.5 && field(captured, scaled, haze)["overridden"] == false, "A captured strength shows, and is not an override");
      check(!layer_has_it(captured), "Looking at a captured light writes nothing");
      set_haze(plain, 0); set_haze(scaled, 0);
      check(field(captured, plain, haze)["overridden"] && snapshot(captured, plain)["volumetric_radiance_scale"] == 0, "A captured light is left out of fog");
      captured.save();
      const auto mod = text(root / "lit/mod.usda");
      check(mod.find("over \"light_0123456789ABCDEF\"") != std::string::npos && mod.find("float inputs:volumetric_radiance_scale = 0") != std::string::npos,
            "A captured light's strength is an override in the mod");
      check(text(lit) == lit_text, "Overriding a captured light must not modify the capture");
      editor::Document reopened;
      reopened.open(root / "lit/project.usda");
      check(field(reopened, plain, haze)["value"] == 0 && field(reopened, scaled, haze)["value"] == 0, "Strengths survive save and reopen");
      reopened.dispatch({{"op", "reset_authoring_property"}, {"path", scaled}, {"property", haze}});
      check(field(reopened, scaled, haze)["value"] == 0.5, "Reset brings back the captured strength");
    }
    auto second = UsdShadeMaterial::Define(doc.stage(), SdfPath("/RootNode/Looks/Second"));
    auto subset = UsdGeomSubset::Define(doc.stage(), SdfPath("/RootNode/meshes/mesh_0123456789ABCDEF/mesh/Subset"));
    subset.CreateElementTypeAttr().Set(UsdGeomTokens->face);
    subset.CreateFamilyNameAttr().Set(TfToken("materialBind"));
    subset.CreateIndicesAttr().Set(VtIntArray{0});
    UsdShadeMaterialBindingAPI::Apply(subset.GetPrim()).Bind(second);
    check(doc.inspect(mesh)["authoring"]["materials"].size() == 2, "Material subsets must appear as slots");
    doc.save();
    check(text(capture) == original, "Authoring must never modify the capture");
    auto imported = doc.ingest({{"source", (fs::path(FIXTURE_DIR) / "replacement.usda").string()}});
    auto preview = editor::preview_asset(imported["asset"].get<std::string>());
    check(preview["kind"] == "mesh" && !preview["scene"]["meshes"].empty() && !preview["dependencies"].empty(), "Preview extraction must include geometry and dependencies");
    editor::Document defaults;
    defaults.create(capture, root / "defaults/project.usda");
    for (double units : {1.0, 0.01}) {
      { UsdEditContext context(defaults.stage(), defaults.stage()->GetRootLayer()); UsdGeomSetStageMetersPerUnit(defaults.stage(), units); }
      for (const auto& entry : std::map<std::string, double>{{"SphereLight", 100}, {"SpotLight", 100}, {"RectLight", 400},
             {"DiskLight", 500}, {"CylinderLight", 140}, {"DistantLight", 25}, {"DomeLight", 1}}) {
        const auto created = defaults.dispatch({{"op", "add_light"}, {"type", entry.first}})["selection"].get<std::string>();
        check(field(defaults, created, "inputs:intensity")["value"] == entry.second, "New light intensity must match Toolkit's creator");
        if (entry.first == "SphereLight" || entry.first == "SpotLight" || entry.first == "DiskLight" || entry.first == "CylinderLight")
          check(field(defaults, created, "inputs:radius")["value"] == 5.0 / units, "Toolkit emitter radius must use the capture's units");
        if (entry.first == "RectLight") check(field(defaults, created, "inputs:width")["value"] == 10.0 / units &&
          field(defaults, created, "inputs:height")["value"] == 10.0 / units, "Toolkit rectangle dimensions");
        if (entry.first == "CylinderLight") check(field(defaults, created, "inputs:length")["value"] == 10.0 / units, "Toolkit cylinder length");
        if (entry.first == "DistantLight") check(field(defaults, created, "inputs:angle")["value"] == 1, "Toolkit distant light angle");
      }
    }
    check(errors.IsClean(), "Authoring emitted USD errors");
    fs::remove_all(root);
    std::cout << "Authoring tests passed\n";
    return 0;
  } catch (const std::exception& error) { std::cerr << error.what() << "\nFixtures: " << root << '\n'; return 1; }
}
