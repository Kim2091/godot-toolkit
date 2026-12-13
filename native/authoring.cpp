#include "document.h"
#include "usd_authoring.h"

#include <cmath>
#include <algorithm>
#include <set>
#include <tuple>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usdGeom/imageable.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdLux/lightAPI.h>
#include <pxr/usd/usdLux/shapingAPI.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>
#include <pxr/usd/usdUtils/dependencies.h>

PXR_NAMESPACE_USING_DIRECTIVE
namespace editor {
namespace {
UsdPrim shader_for(const UsdPrim& prim) {
  if (prim.IsA<UsdShadeShader>() && prim.GetParent().IsA<UsdShadeMaterial>()) return prim;
  if (auto material = UsdShadeMaterial(prim)) {
    auto connected = material.ComputeSurfaceSource(TfToken("mdl"));
    if (connected) return connected.GetPrim();
    for (auto child : prim.GetChildren()) if (child.IsA<UsdShadeShader>()) return child;
  }
  return {};
}
// Remix Plus's hex tiling (its documentation/HexTiling.md), Remix API 1.13.
constexpr const char* hex_tiling = "remix_category:hex_tiling";
constexpr const char* hex_tiling_tooltip =
  "Hides the repeating grid of a tiled texture: it shows as random patches, each from another place in the texture, that fade into"
  " each other. For ground, rock, dirt and plaster. Not for bricks, planks, tiles or text, whose lines would break. Does nothing on"
  " cutouts, see-through surfaces, decals, water, baked terrain and textures that do not repeat."
  " Needs Remix Plus with API 1.13 or newer; other runtimes ignore it.";
Json read_value(const UsdAttribute& attr, const Json& fallback) {
  VtValue value;
  if (!attr || !attr.Get(&value)) return fallback;
  if (value.IsHolding<float>()) return value.Get<float>();
  if (value.IsHolding<double>()) return value.Get<double>();
  if (value.IsHolding<int>()) return value.Get<int>();
  if (value.IsHolding<unsigned>()) return value.Get<unsigned>();
  if (value.IsHolding<bool>()) return value.Get<bool>();
  if (value.IsHolding<TfToken>()) return value.Get<TfToken>().GetString();
  if (value.IsHolding<SdfAssetPath>()) return value.Get<SdfAssetPath>().GetAssetPath();
  if (value.IsHolding<GfVec3f>()) { auto v = value.Get<GfVec3f>(); return {v[0], v[1], v[2]}; }
  if (value.IsHolding<GfVec2f>()) { auto v = value.Get<GfVec2f>(); return {v[0], v[1]}; }
  return fallback;
}
Json fields_for(const UsdPrim& selected) {
  Json fields = Json::array();
  auto owner = selected;
  auto add = [&](const char* name, const char* label, const char* group, const char* type, Json fallback,
                 double minimum = 0, double maximum = 1e12, const char* control = "number") -> Json& {
    const auto attr = owner.GetAttribute(TfToken(name));
    fields.push_back({{"property", name}, {"label", label}, {"group", group}, {"type", type},
      {"path", owner.GetPath().GetString()}, {"control", control}, {"default", fallback},
      {"value", read_value(attr, fallback)}, {"min", minimum}, {"max", maximum}});
    if (std::string(type) == "asset") fields.back()["resolved"] = resolved_texture_path(owner, name);
    return fields.back();
  };
  auto choices = [](Json& field, const Json& values, const Json& labels) {
    field["control"] = "choice"; field["choices"] = values; field["labels"] = labels;
  };
  // Which runtimes show a field ("remix", "remix_plus", "openremix"; absent: all),
  // for the inspector to dim what the viewport's renderer does not show. A Remix
  // Plus field may name the struct of the worker's support table
  // (remix_plus_materials.h) that carries it to the viewport. OpenRemix's own
  // fields say "openremix": true instead.
  auto remix_plus = [](Json& field, const char* carried_by = nullptr) -> Json& {
    field["runtimes"] = Json::array({"remix_plus"});
    if (carried_by) field["requires"] = carried_by;
    return field;
  };
  // Remix Plus inputs the game takes only from a plugin's Remix API call, not
  // from a mod's USD: Remix Plus dev @ 1ee4a2c (rtx_material_data.h) reads the
  // detail layers only from remixapi_MaterialInfoOpaqueDetailLayersEXT. The
  // viewport's Remix Plus worker shows them; a packaged mod with them does
  // nothing in game. The inspector dims them and says so for every renderer.
  auto api_only = [](Json& field) -> Json& {
    field["api_only"] = true;
    return field;
  };
  // The energy-conserving BSDF's OpenPBR inputs, as Remix Plus dev @ 1ee4a2c reads
  // them from a mod (rtx_material_data.h, LIST_OPAQUE_MATERIAL_CONSTANTS and
  // LIST_OPAQUE_MATERIAL_TEXTURES; documentation/EnergyConservingBsdfGuide.md):
  // names, USD types, ranges and defaults below are dev's. The runtime reads the
  // constants with UncheckedGet, so the types must match exactly. They act only
  // where that BSDF shades the material: its mode
  // (rtx.opaqueMaterial.energyConservingBsdf.mode) is 2, every opaque material,
  // by default; a project that sets 0 keeps the legacy look.
  // The viewport sends them through remixapi_MaterialInfoOpenPbrEXT (API 1.12),
  // all but the coat weight map.
  auto openpbr = [&](Json& field, const std::string& tooltip) -> Json& {
    remix_plus(field, "open_pbr");
    field["tooltip"] = tooltip + " Remix Plus: applies only where its energy-conserving BSDF shades the material (see BSDF Model).";
    return field;
  };
  if (UsdGeomImageable(selected)) {
    auto& visibility = add("visibility", "Visibility", "Object", "token", "inherited");
    choices(visibility, {"inherited", "invisible"}, {"Visible", "Hidden"});
  }
  if (UsdGeomMesh(selected)) {
    add("doubleSided", "Double-sided", "Object", "bool", false, 0, 1, "bool");
    // Every category RTX Remix reads from a mod's mesh (its remix_category_names.h),
    // in its order. The viewport composes them with the capture's (capture_categories.cpp)
    // for every renderer; OpenRemix acts on the ones marked. Remix Plus's own follows them.
    struct Category { const char* name; const char* label; const char* tooltip; bool openremix; };
    static constexpr Category categories[] = {
      {"world_ui", "World UI", "A UI element placed in the scene, moving in 3D space rather than on the screen.", false},
      {"world_matte", "World matte", "The background behind a changing world UI element: pushed back behind it.", false},
      {"sky", "Sky", "Part of the sky: drawn as far away at all times, with no parallax.", true},
      {"ignore", "Ignore", "Skipped: not drawn and not ray traced, for raster effects or geometry unsuited to ray tracing.", true},
      {"ignore_lights", "Ignore lights", "Lights drawn with this are not ray traced.", false},
      {"ignore_anti_culling", "Ignore anti-culling", "Kept alive by anti-culling where the game's culling differs from Remix's.", false},
      {"ignore_motion_blur", "Ignore motion blur", "No motion blur on this mesh.", false},
      {"ignore_opacity_micromap", "Ignore opacity micromap", "No opacity micromap is built for this mesh.", false},
      {"ignore_alpha_channel", "Ignore alpha channel", "Draw as opaque, ignoring the texture's alpha.", true},
      {"hidden", "Hidden", "Not drawn, but still captured: hides an object until it is replaced. Ignore is cheaper.", true},
      {"particle", "Particle", "A billboard-like blended particle, rendered with Remix's cheaper particle method.", false},
      {"beam", "Beam", "A particle or emissive sheet shaped like a beam (a laser), turned about its axis in reflections.", false},
      {"decal_Static", "Decal", "Blended over the surface beneath it, with a small offset against coplanar geometry.", true},
      {"decal_dynamic", "Dynamic decal", "Deprecated in Remix: use Decal. A spawned decal such as a bullet hole, offset per quad.", true},
      {"decal_single_offset", "Single offset decal", "Deprecated in Remix: use Decal. One shared offset for the whole draw.", true},
      {"decal_no_offset", "No offset decal", "Deprecated in Remix: use Decal. A decal the game already offsets from its surface.", true},
      {"alpha_blend_to_cutout", "Force cutout", "Render blended surfaces as cutouts using Remix's global cutout threshold.", false},
      {"terrain", "Terrain", "Baked with the other terrain textures into one terrain texture for ray tracing.", true},
      {"animated_water", "Animated water", "Animates its normals as basic water (with rtx.opaqueMaterial.layeredWaterNormalEnable).", false},
      {"third_person_player_model", "Third-person player model", "Part of the third-person player: in shadows and reflections, not in the camera's view.", true},
      {"third_person_player_body", "Third-person player body", "The third-person player's body, with Third-person player model: the anchor for nearby parts.", true},
      {"ignore_baked_lighting", "Ignore baked lighting", "Drops the game's texture factor and vertex colours, where they hold baked lighting.", false},
      {"particle_emitter", "Particle emitter", "Emits particles that take this mesh's material.", false},
      {"smooth_normals", "Smooth normals", "Smooth normals are made for this mesh on the GPU, for geometry that lacks them.", false},
      {"hair_cards", "Hair cards", "Alpha-tested hair cards: fine detail kept, drawn as cutouts, no backface culling.", false},
    };
    for (const auto& category : categories) {
      const auto name = std::string("remix_category:") + category.name;
      auto& field = add(name.c_str(), category.label, "Remix Categories", "bool", false, 0, 1, "bool");
      field["tooltip"] = std::string(category.tooltip) + (category.openremix ? " Remix, Remix Plus and OpenRemix." : " Remix and Remix Plus; OpenRemix ignores it.");
      if (!category.openremix) field["runtimes"] = Json::array({"remix", "remix_plus"});
    }
    remix_plus(add(hex_tiling, "Hide texture repetition", "Remix Categories", "bool", false, 0, 1, "bool"))["tooltip"] = hex_tiling_tooltip;
  }
  if (UsdLuxLightAPI(selected)) {
    // Captured lights keep their brightness in their colour (Remix captures author
    // values in the hundreds): an HDR colour, not 0..1.
    add("inputs:color", "Color", "Light", "color3f", {1, 1, 1}, 0, 65504, "color");
    add("inputs:intensity", "Radiance", "Light", "float", 1.f);
    add("inputs:exposure", "Exposure (stops)", "Light", "float", 0.f, -100, 100);
    add("inputs:enableColorTemperature", "Use color temperature", "Light", "bool", false, 0, 1, "bool");
    auto& temperature = add("inputs:colorTemperature", "Temperature (K)", "Light", "float", 6500.f, 1000, 10000);
    temperature["enabled_by"] = "inputs:enableColorTemperature";
    const auto type = selected.GetTypeName().GetString();
    if (type == "SphereLight" || type == "DiskLight" || type == "CylinderLight") add("inputs:radius", "Radius", "Shape", "float", 0.5f, 0.0001);
    if (type == "RectLight") {
      add("inputs:width", "Width", "Shape", "float", 1.f, 0.0001);
      add("inputs:height", "Height", "Shape", "float", 1.f, 0.0001);
    }
    if (type == "CylinderLight") add("inputs:length", "Length", "Shape", "float", 1.f, 0.0001);
    if (type == "DistantLight") add("inputs:angle", "Angular size (degrees)", "Shape", "float", 0.53f, 0, 180);
    if (type == "DomeLight") add("inputs:texture:file", "Environment texture", "Light", "asset", "", 0, 1, "texture");
    if (type == "SphereLight" || type == "RectLight" || type == "DiskLight") {
      add("inputs:shaping:cone:angle", "Cone angle (degrees)", "Cone", "float", 180.f, 0, 180);
      add("inputs:shaping:cone:softness", "Cone softness", "Cone", "float", 0.f, 0, 1);
      add("inputs:shaping:focus", "Focus", "Cone", "float", 0.f, 0, 100);
    }
    // How strongly a light shows in fog and haze: RTX Remix's volumetric radiance
    // scale (rtx_lights_data.h, LIST_LIGHT_CONSTANTS), in the stock runtime since
    // its 03/2025 update and in Remix Plus. The runtime clamps it to 0..65504 and
    // reads it on these five types; it does not read dome lights. "switch" adds a
    // checkbox above the number: off is 0.
    if (type == "SphereLight" || type == "RectLight" || type == "DiskLight" || type == "CylinderLight" || type == "DistantLight") {
      constexpr const char* runtimes = " Surfaces are lit the same either way. Remix and Remix Plus. OpenRemix shows it in the viewport's fog, but does not read it from a mod yet.";
      const std::string note = std::string(runtimes) + (type == "DistantLight" ? " Remix Plus's sky haze has its own sun, which this does not change." : "");
      auto& haze = add("inputs:volumetric_radiance_scale", "Fog and haze strength", "Light", "float", 1.f, 0, 65504);
      haze["tooltip"] = std::string("How strongly this light shows in fog and haze: 1 is normal, 2 twice as strong, 0 not at all.") + note;
      haze["switch"] = {{"label", "Show in fog and haze"},
        {"tooltip", std::string("Off: this light leaves no glow or shafts in fog and haze. On again: its last strength comes back.") + note}};
    }
    // UsdLuxShapingAPI's IES profile, and OpenRemix's light cookie (inputs
    // outside UsdLux; usd/capture_writer.cpp), which other runtimes ignore.
    if (type == "SphereLight" || type == "RectLight" || type == "DiskLight" || type == "CylinderLight") {
      auto& ies = add("inputs:shaping:ies:file", "IES profile", "Light profile", "asset", "", 0, 1, "file");
      ies["filters"] = {"*.ies ; IES photometric profiles"};
      ies["tooltip"] = "A measured fixture's light distribution (IESNA LM-63 file), aimed along the light's axis. OpenRemix only.";
      ies["openremix"] = true;
    }
    // Light gobos (Remix Plus, documentation/LightGobos.md, rtx_lights_data.cpp):
    // a texture a spot light projects. Read from a mod's SphereLight with shaping;
    // writing one applies the shaping (set_authoring_property). Dev's API struct
    // (remixapi_LightInfoGoboEXT, 1.8) names the texture by a hash the worker has no
    // upload for yet, so the viewport does not show them.
    if (type == "SphereLight") {
      constexpr const char* in_game = " Remix Plus, in game only: the viewport does not show gobos.";
      auto gobo = [&](const char* name, const char* label, const char* group, const char* gtype, Json fallback, double minimum, double maximum,
                      const std::string& tooltip, const char* control = "number") -> Json& {
        auto& field = add((std::string("inputs:shaping:gobo:") + name).c_str(), label, group, gtype, fallback, minimum, maximum, control);
        field["runtimes"] = Json::array({"remix_plus"});
        field["previewed"] = false;
        field["tooltip"] = tooltip + in_game;
        if (std::string(name) != "file") field["enabled_by"] = "inputs:shaping:gobo:file";
        return field;
      };
      auto token = [&](Json& field, const Json& values, const Json& labels) { choices(field, values, labels); };
      auto& file = gobo("file", "Gobo Texture", "Gobo", "asset", "", 0, 1,
        "A DDS texture the light projects like a slide projector; its colour multiplies the light, so coloured textures act as gels. "
        "Outside the image the light is blocked unless the wrap mode repeats it.", "texture");
      (void)file;
      token(gobo("color_space", "Color Space", "Gobo", "token", "auto", 0, 1, "auto trusts the texture's format; sRGB also decodes an image saved as sRGB in a linear format."),
            {"auto", "srgb"}, {"Auto", "sRGB"});
      gobo("use_alpha", "Use Alpha", "Gobo", "bool", false, 0, 1, "Multiply the colour by the alpha channel, for cutouts.", "bool");
      gobo("invert", "Invert", "Gobo", "bool", false, 0, 1, "Use one minus the colour. The area around a clamped image stays black.", "bool");
      gobo("strength", "Strength", "Gobo", "float", 1.f, 0, 1, "Blends from no gobo (0) to the full gobo (1), the area outside the image included.");
      gobo("fov", "Projection Angle (degrees)", "Gobo Projection", "float", 0.f, 0, 179,
        "The full angle the image's longer side spans. 0 uses twice the cone angle.");
      gobo("aspect", "Aspect", "Gobo Projection", "float", 0.f, 0, 100, "Width over height. 0 uses the texture's (one flipbook cell's) shape.");
      gobo("scale", "Scale", "Gobo Projection", "float2", {1, 1}, -100, 100,
        "Scales the texture coordinates around the image's centre: above 1 makes the image smaller; negative mirrors it.", "vector")["axes"] = {"U", "V"};
      gobo("offset", "Offset", "Gobo Projection", "float2", {0, 0}, -100, 100,
        "Shifts the image, in image widths and heights: positive moves it left and up, as seen from the light.", "vector")["axes"] = {"U", "V"};
      gobo("rotation", "Rotation (degrees)", "Gobo Projection", "float", 0.f, -36000, 36000,
        "Turns the image about the light's direction, counterclockwise as seen from the light.");
      token(gobo("wrap_mode", "Wrap Mode", "Gobo Projection", "token", "clamp", 0, 1, "What lies outside the image."),
            {"clamp", "repeat", "mirror", "extend"}, {"Clamp (black)", "Repeat", "Mirror", "Extend edge"});
      gobo("scroll_speed", "Scroll Speed", "Gobo Motion", "float2", {0, 0}, -100, 100,
        "Image widths and heights per second. Needs wrap mode Repeat or Mirror.", "vector")["axes"] = {"U", "V"};
      gobo("rotation_speed", "Rotation Speed (degrees/s)", "Gobo Motion", "float", 0.f, -36000, 36000, "Adds to the rotation each second.");
      gobo("shake_angle", "Shake Angle (degrees)", "Gobo Motion", "float", 0.f, 0, 180, "How far the image swings to each side.");
      gobo("shake_frequency", "Shake Frequency (Hz)", "Gobo Motion", "float", 0.f, 0, 100, "Swings back and forth per second.");
      gobo("time_offset", "Time Offset (s)", "Gobo Motion", "float", 0.f, -86400, 86400, "Added to the clock of the motion and the flipbook.");
      gobo("time_offset_random", "Random Time Offset (s)", "Gobo Motion", "float", 0.f, 0, 86400,
        "Up to this much random time per light, so copies do not move in lockstep.");
      gobo("sprite_sheet_rows", "Flipbook Rows", "Gobo Flipbook", "int", 1, 1, 255, "Rows of cells in the texture.");
      gobo("sprite_sheet_cols", "Flipbook Columns", "Gobo Flipbook", "int", 1, 1, 255, "Columns of cells in the texture.");
      gobo("sprite_sheet_fps", "Flipbook FPS", "Gobo Flipbook", "float", 0.f, -255, 255,
        "Frames per second. 0 holds the first frame; negative plays in reverse.");
      gobo("sprite_sheet_first_frame", "First Frame", "Gobo Flipbook", "int", 0, 0, 65025,
        "The first cell that plays, from 0. With 0 FPS it picks one gobo of the sheet, like a gobo wheel.");
      gobo("sprite_sheet_frame_count", "Frame Count", "Gobo Flipbook", "int", 0, 0, 65025, "How many cells play. 0 plays to the last cell.");
      gobo("sprite_sheet_blend", "Blend Frames", "Gobo Flipbook", "bool", false, 0, 1, "Fade between frames instead of switching.", "bool");
      token(gobo("sprite_sheet_loop_mode", "Loop Mode", "Gobo Flipbook", "token", "loop", 0, 1, "How the flipbook plays."),
            {"loop", "ping_pong", "random", "once"}, {"Loop", "Ping-pong", "Random", "Once"});
    }
    if (type == "SphereLight") {
      auto& cookie = add("inputs:remix:cookie:texture", "Cookie texture", "Light cookie", "asset", "", 0, 1, "texture");
      cookie["tooltip"] = "A texture projected from the light like a slide projector: its colour times alpha tints the light, and outside it the light is dark. OpenRemix only.";
      cookie["openremix"] = true;
      auto& fov = add("inputs:remix:cookie:fov", "Projection width (degrees)", "Light cookie", "float", 0.f, 0, 179.9);
      fov["tooltip"] = "How wide the cookie is projected. Zero turns the cookie off. OpenRemix only.";
      fov["openremix"] = true;
      auto& up = add("inputs:remix:cookie:up", "Cookie up (world)", "Light cookie", "float3", {0, 0, 1}, -1e6, 1e6, "vector");
      up["tooltip"] = "The world direction the top of the cookie faces. It must not point along the light. OpenRemix only.";
      up["nonzero"] = true;
      up["openremix"] = true;
    }
  }
  auto shader = shader_for(selected);
  if (!shader) return fields;
  owner = shader;
  // Grouped, named and ordered as AperturePBR's MDL annotations, which the RTX Remix
  // Toolkit's material properties panel follows. OpenRemix's extra controls sit in the
  // group they extend.
  const auto source = read_value(shader.GetAttribute(TfToken("info:mdl:sourceAsset")), "").get<std::string>();
  const bool glass = source.find("Translucent") != std::string::npos;
  auto texture = [&](const char* name, const char* label, const char* group) -> Json& {
    return add(name, label, group, "asset", "", 0, 1, "texture");
  };
  auto toggle = [&](const char* name, const char* label, const char* group, bool fallback = false) -> Json& {
    return add(name, label, group, "bool", fallback, 0, 1, "bool");
  };
  auto normal = [&](const char* group) {
    texture("inputs:normalmap_texture", "Normal Map", group);
    auto& encoding = add("inputs:encoding", "Normal Map Encoding", group, "int", 0);
    choices(encoding, {0, 1, 2}, {"Octahedral", "Tangent Space (OpenGL)", "Tangent Space (DirectX)"});
  };
  auto emission = [&](const char* mask_label) {
    toggle("inputs:enable_emission", "Enable Emission", "Emission");
    // Unset, RTX Remix uses (1, 0.1, 0.1) (rtx_material_data.h).
    add("inputs:emissive_color_constant", "Emissive Color", "Emission", "color3f", {1, 0.1, 0.1}, 0, 1, "color")["enabled_by"] = "inputs:enable_emission";
    texture("inputs:emissive_mask_texture", mask_label, "Emission")["enabled_by"] = "inputs:enable_emission";
    add("inputs:emissive_intensity", "Emissive Intensity", "Emission", "float", 40.f, 0, 65504)["enabled_by"] = "inputs:enable_emission";
  };
  auto iridescence = [&] {
    // AperturePBR's thin film, and OpenRemix's iridescence controls beyond it
    // (attributes outside the MDL inputs, which other runtimes ignore). On glass
    // and water the whole film is OpenRemix's: AperturePBR_Translucent has none.
    auto& film = toggle("inputs:enable_thin_film", "Enable Iridescence", "Iridescence");
    film["tooltip"] = glass ? "A thin-film coating whose interference colours the reflection, like a soap bubble, while the light passing through takes the complementary colour. OpenRemix only."
                          : "A thin-film coating whose interference colours the reflection, like a soap bubble or oil slick.";
    if (glass) film["openremix"] = true;
    if (!glass) {
      auto& from_alpha = toggle("inputs:thin_film_thickness_from_albedo_alpha", "Use Opacity as Thickness", "Iridescence");
      from_alpha["enabled_by"] = "inputs:enable_thin_film";
      from_alpha["tooltip"] = "Read the thickness from the albedo/opacity map's alpha (times 1500 nm). The material becomes fully opaque.";
    }
    auto& thickness = add("inputs:thin_film_thickness_constant", "Thickness", "Iridescence", "float", 200.f, 0.001, 1500);
    thickness["enabled_by"] = "inputs:enable_thin_film"; thickness["disabled_by"] = "inputs:thin_film_thickness_from_albedo_alpha";
    thickness["tooltip"] = "Film thickness in nanometres. 200–600 gives vivid colours; thicker films fade to pastel.";
    if (glass) thickness["openremix"] = true;
    if (!glass) {
      auto& ior = openpbr(add("inputs:thin_film_ior", "Film Index of Refraction (OpenPBR)", "Iridescence", "float", 1.5f, 1, 3),
        "The film's index of refraction. A film whose index matches the base's shows no colour: set it (2.0, say) for a visible film on a"
        " non-metal. OpenRemix's own film IOR is the row below.");
      ior["enabled_by"] = "inputs:enable_thin_film";
    }
    auto openremix = [&](const char* name, const char* label, const char* type, Json fallback,
                         double minimum, double maximum, const char* tooltip, const char* control = "number") {
      auto& field = add(name, label, "Iridescence", type, fallback, minimum, maximum, control);
      field["enabled_by"] = "inputs:enable_thin_film";
      field["tooltip"] = std::string(tooltip) + " OpenRemix only.";
      field["openremix"] = true;
    };
    openremix("openremix:iridescence:strength", "Strength", "float", 1.f, 0, 1,
      "How much of the reflection is the film's.");
    openremix("openremix:iridescence:filmIor", "Film Index of Refraction", "float", 1.5f, 1, 3,
      "Higher indices give stronger, more saturated colours (soap 1.33, oil 1.5, titanium oxide 2.4).");
    if (!glass)
      openremix("openremix:iridescence:structural", "Structural Colour", "float", 0.f, 0, 1,
        "Tints diffuse reflection with the film's colour too, like a beetle shell or butterfly wing, so rough surfaces shimmer.");
    openremix("openremix:iridescence:thicknessTexture", "Thickness Map", "asset", "", 0, 1,
      "A map whose red channel spans the thickness range below, replacing the constant thickness.", "texture");
    openremix("openremix:iridescence:thicknessMin", "Thickness Map Min (nm)", "float", 100.f, 0, 2000,
      "The thickness where the map is black.");
    openremix("openremix:iridescence:thicknessMax", "Thickness Map Max (nm)", "float", 800.f, 0, 2000,
      "The thickness where the map is white.");
    openremix("openremix:iridescence:flowAmplitude", "Flow Amplitude (nm)", "float", 0.f, 0, 2000,
      "Animated swirls added to the thickness, like oil on water. Zero keeps the film still.");
    openremix("openremix:iridescence:flowScale", "Flow Scale", "float", 1.f, 0.001, 1e6,
      "The swirls' size, in scene units.");
    openremix("openremix:iridescence:flowSpeed", "Flow Speed", "float", 0.1f, -100, 100,
      "How fast the swirls drift, per second.");
  };
  auto shared = [&] {
    add("inputs:sprite_sheet_fps", "Sprite Sheet FPS", "Animation", "int", 0, 0, 255)
      ["tooltip"] = "Frames per second of the sprite sheet across all textures. Zero turns animation off.";
    add("inputs:sprite_sheet_cols", "Sprite Sheet Columns", "Animation", "int", 1, 1, 255);
    add("inputs:sprite_sheet_rows", "Sprite Sheet Rows", "Animation", "int", 1, 1, 255);
    // AperturePBR_Opacity and AperturePBR_Translucent both have it. OpenRemix reads it on neither.
    remix_plus(toggle("inputs:enable_emission_animated_only", "Animate Emission Only", "Animation"), "sprite_sheet")
      ["tooltip"] = "Play the sprite sheet on the emissive map only; the other maps keep the whole texture. Remix Plus.";
  };
  auto filtering = [&] {
    auto& filter = add("inputs:filter_mode", "Texture Filtering Mode", "Filtering", "uint", 1);
    choices(filter, {0, 1}, {"Nearest", "Linear"});
    for (auto axis : {"u", "v"}) {
      const auto name = std::string("inputs:wrap_mode_") + axis;
      auto& wrap = add(name.c_str(), axis[0] == 'u' ? "Wrap Mode U" : "Wrap Mode V", "Filtering", "uint", 1);
      choices(wrap, {0, 1, 2, 3}, {"Clamp", "Repeat", "Mirrored Repeat", "Clip"});
    }
  };
  // AperturePBR's "Remix Flags", which RTX Remix reads from a mod when it loads the
  // material (rtx_mod_usd.cpp processMaterial). No API field carries them, and
  // OpenRemix reads neither, so the viewport does not show them.
  auto remix_flags = [&] {
    auto in_game_only = [](Json& field) { field["runtimes"] = Json::array({"remix", "remix_plus"}); field["previewed"] = false; };
    auto& ignore = toggle("inputs:ignore_material", "Ignore Material", "Remix Flags");
    ignore["tooltip"] = "The game skips every object and replacement drawn with this material. Remix and Remix Plus, in game only; OpenRemix ignores it.";
    in_game_only(ignore);
    auto& preload = toggle("inputs:preload_textures", "Preload Textures", "Remix Flags");
    preload["tooltip"] = "Load this material's textures at full quality at once, without streaming. Costs video memory: keep it for brief materials that matter, such as portals. Remix and Remix Plus, in game only; OpenRemix ignores it.";
    in_game_only(preload);
  };
  // Hex tiling from the material, to tag a texture rather than each mesh. The runtime
  // reads categories from a mod's meshes, so the field stands for every mesh that uses
  // the material ("on_meshes"): on when all of them have it, and an edit sets them all.
  auto hide_repetition = [&] {
    const auto meshes = material_meshes(shader.GetParent());
    if (meshes.empty()) return;
    auto& field = remix_plus(toggle(hex_tiling, "Hide Texture Repetition", "Filtering"));
    field["on_meshes"] = true;
    field["value"] = std::all_of(meshes.begin(), meshes.end(), [](const UsdPrim& mesh) {
      return read_value(mesh.GetAttribute(TfToken(hex_tiling)), false) == Json(true); });
    field["tooltip"] = std::string(hex_tiling_tooltip) + " Set here, it goes on every mesh of this project and its capture that uses the"
      " material (" + std::to_string(meshes.size()) + "). A mesh with several materials gets it as a whole.";
  };
  // OpenRemix's material extensions as openremix:* attributes (its
  // docs/features/usd-material-extensions.md); other runtimes ignore them.
  auto only = [&](Json& field, const char* tooltip) -> Json& {
    field["tooltip"] = std::string(tooltip) + " OpenRemix only.";
    field["openremix"] = true;
    return field;
  };
  // Texture transform (Remix Plus): applied to every map of the material. Remix
  // Plus reads it for opaque and translucent materials alike, from USD and
  // through remixapi_MaterialInfoTextureTransformEXT.
  auto texture_transform = [&] {
    auto& scale = add("inputs:texture_scale", "Scale", "Texture Transform", "float2", {1, 1}, -65504, 65504, "vector");
    scale["axes"] = {"U", "V"};
    scale["tooltip"] = "Per-axis texture scale, before rotation. Remix Plus.";
    remix_plus(scale, "texture_transform");
    auto& offset = add("inputs:texture_offset", "Offset", "Texture Transform", "float2", {0, 0}, -65504, 65504, "vector");
    offset["axes"] = {"U", "V"};
    offset["tooltip"] = "Added after scale and rotation, in UV units. Remix Plus.";
    remix_plus(offset, "texture_transform");
    remix_plus(add("inputs:texture_rotation", "Rotation (degrees)", "Texture Transform", "float", 0.f, -65504, 65504), "texture_transform")
      ["tooltip"] = "Around the UV origin, after scale and before offset. Remix Plus.";
    remix_plus(add("inputs:texture_scroll_rate", "Scroll Rate", "Texture Transform", "float", 0.f, -65504, 65504), "texture_transform")
      ["tooltip"] = "UV units per second. Zero keeps the texture still. Remix Plus.";
    remix_plus(add("inputs:texture_scroll_angle", "Scroll Direction (degrees)", "Texture Transform", "float", 0.f, -65504, 65504), "texture_transform")
      ["tooltip"] = "0 scrolls along U, 90 along V. Remix Plus.";
  };
  if (glass) {
    add("inputs:ior_constant", "Index of Refraction", "Specular", "float", 1.3f, 1, 3);
    toggle("inputs:thin_walled", "Thin-walled", "Specular")
      ["tooltip"] = "A sheet with no inside, like a window pane or bubble: light passes through without bending.";
    // Unset, RTX Remix uses 0.001 (rtx_material_data.h, and the API's default when
    // no thickness is given), though AperturePBR_Translucent.mdl says 1.0.
    auto& wall = add("inputs:thin_wall_thickness", "Thin-walled Material Thickness", "Specular", "float", 0.001f, 0.001, 65504);
    wall["enabled_by"] = "inputs:thin_walled";
    wall["tooltip"] = "How thick the sheet is, in scene units: light passing through is absorbed over this depth. Unset, the runtime uses 0.001 (almost no absorption), not the MDL's 1.0.";
    auto& diffuse_layer = toggle("inputs:use_diffuse_layer", "Use Diffuse Layer", "Volume");
    diffuse_layer["tooltip"] = "Scatters light passing through, like frosted plastic, using the transmittance texture as its color. Not shown by OpenRemix's path tracer yet.";
    diffuse_layer["runtimes"] = Json::array({"remix", "remix_plus"});
    // Only the stock runtime (the gmod pin) reads it; Remix Plus (dev @ 1ee4a2c) does not.
    auto& transmission_mask = toggle("inputs:enable_transmission_mask", "Enable Transmission Mask", "Volume");
    transmission_mask["tooltip"] = "Use the transmittance texture's alpha as a mask: where it is zero the surface is opaque. Remix (the stock runtime) only; Remix Plus and OpenRemix ignore it.";
    transmission_mask["runtimes"] = Json::array({"remix"});
    texture("inputs:transmittance_texture", "Transmittance Color/Diffuse Albedo Map", "Volume");
    add("inputs:transmittance_color", "Transmittance Color", "Volume", "color3f", {1, 1, 1}, 0, 1, "color");
    auto& distance = add("inputs:transmittance_measurement_distance", "Transmittance Measurement Distance", "Volume", "float", 1.f, 0.001, 65504);
    distance["disabled_by"] = "inputs:thin_walled";
    distance["tooltip"] = "The depth, in scene units, at which light passing through has the transmittance color. Shorter distances make thick glass or water darker.";
    iridescence();
    emission("Emissive Color Map");
    shared();
    texture_transform();
    filtering();
    normal("Normal");
    remix_flags();
    only(add("openremix:fog:start", "Fog Start", "Water Fog", "float", 0.f, 0, 1e6),
         "Depth inside the body, in world units, where what lies behind starts fading into its colour. Needs thin-walled off and a measurement distance.");
    only(add("openremix:fog:end", "Fog End", "Water Fog", "float", 0.f, 0, 1e6),
         "Depth, in world units, where what lies behind has faded wholly into the body's colour, as Source's water fog. Zero: no fog.");
    only(add("openremix:fog:refractTint", "Refraction Tint", "Water Fog", "color3f", {1, 1, 1}, 0, 1, "color"),
         "Multiplies what is seen through the surface.");
    auto& scroll = only(add("openremix:transmittance:scroll", "Transmittance Scroll", "Volume", "float2", {0, 0}, -65504, 65504, "vector"),
         "Scrolls the transmittance map, in UV units per second. Needs thin-walled on with a thickness.");
    scroll["axes"] = {"U", "V"};
    return fields;
  }
  // Unset, RTX Remix uses 0.2 (rtx_material_data.h), whatever the MDL says.
  add("inputs:diffuse_color_constant", "Albedo Color", "Base Material", "color3f", {0.2, 0.2, 0.2}, 0, 1, "color");
  add("inputs:opacity_constant", "Opacity Amount", "Base Material", "float", 1.f, 0, 1)
    ["tooltip"] = "Opacity used when no albedo/opacity map is assigned. Textured materials use the map's alpha channel.";
  texture("inputs:diffuse_texture", "Albedo/Opacity Map", "Base Material");
  add("inputs:reflection_roughness_constant", "Roughness Amount", "Base Material", "float", 0.5f, 0, 1);
  texture("inputs:reflectionroughness_texture", "Roughness Map", "Base Material");
  // The MDL names this anisotropy_constant (with an anisotropy_texture), but RTX
  // Remix's runtime reads inputs:anisotropy, from 0 to 1, and no map: author that.
  auto& anisotropy = add("inputs:anisotropy", "Anisotropy Amount", "Base Material", "float", 0.f, 0, 1);
  anisotropy["tooltip"] = "Stretches highlights along the surface, like brushed metal. Remix and Remix Plus only; OpenRemix does not render it yet.";
  anisotropy["runtimes"] = Json::array({"remix", "remix_plus"});
  auto& tangent = texture("inputs:tangent_texture", "Tangent Map", "Base Material");
  tangent["tooltip"] = "The direction anisotropic highlights stretch along, per pixel. Remix and Remix Plus.";
  tangent["runtimes"] = Json::array({"remix", "remix_plus"});
  add("inputs:metallic_constant", "Metallic Amount", "Base Material", "float", 0.f, 0, 1);
  texture("inputs:metallic_texture", "Metallic Map", "Base Material");
  normal("Base Material");
  auto& tint = add("inputs:albedo_tint", "Albedo Tint", "Base Material", "color3f", {1, 1, 1}, 0, 16, "vector");
  tint["axes"] = {"R", "G", "B"};
  tint["tooltip"] = "Multiplies the albedo map's colour (gamma space), up to 16. Remix Plus.";
  remix_plus(tint, "albedo_tint");
  auto& encoding = add("inputs:roughness_encoding", "Roughness Map Encoding", "Base Material", "int", 0);
  choices(encoding, {0, 2, 3}, {"Roughness", "Smoothness in red", "Smoothness in green"});
  encoding["tooltip"] = "How the roughness map stores its value: as roughness, or as smoothness (1 - roughness) in one channel. Remix Plus.";
  remix_plus(encoding, "spec_gloss");
  iridescence();
  emission("Emissive Mask Map");
  shared();
  texture_transform();
  // Clear coat and pearlescent tint (Remix Plus, documentation/ClearCoatMaterial.md).
  // Remix Plus dev @ 1ee4a2c reads all five from a mod (OpaqueMaterialLayers::deserialize,
  // casting any numeric type, clamped to these ranges; the coat roughness defaults
  // to 0.05) and from remixapi_MaterialInfoOpaqueClearCoatEXT, which the viewport
  // sends. The legacy BSDF and the energy-conserving one both use them.
  constexpr const char* coat_note = " Remix Plus.";
  remix_plus(add("inputs:clear_coat_weight", "Clear Coat Weight", "Clear Coat", "float", 0.f, 0, 1), "clear_coat")
    ["tooltip"] = std::string("A second, glossy layer over the material, like lacquer or varnish. 0 turns it off.") + coat_note;
  remix_plus(add("inputs:clear_coat_roughness", "Clear Coat Roughness", "Clear Coat", "float", 0.05f, 0, 1), "clear_coat")
    ["tooltip"] = std::string("The coat's roughness. Lacquer is about 0.02 to 0.1.") + coat_note;
  remix_plus(add("inputs:pearlescent_color", "Pearlescent Color", "Clear Coat", "color3f", {0, 0, 0}, 0, 1, "color"), "clear_coat")
    ["tooltip"] = std::string("The colour the albedo turns to at grazing angles.") + coat_note;
  remix_plus(add("inputs:pearlescent_weight", "Pearlescent Weight", "Clear Coat", "float", 0.f, 0, 1), "clear_coat")
    ["tooltip"] = std::string("How far the albedo turns to the pearlescent colour at grazing angles. 0 turns it off.") + coat_note;
  remix_plus(add("inputs:pearlescent_exponent", "Pearlescent Falloff", "Clear Coat", "float", 3.f, 0.1, 32), "clear_coat")
    ["tooltip"] = std::string("Higher keeps the tint nearer the silhouette.") + coat_note;
  // The energy-conserving BSDF's OpenPBR coat, for a material with a clear coat.
  // The legacy coat ignores these. Dev's defaults (1.5, 0) give the coat of the
  // clear coat inputs alone, not OpenPBR's (1.6, 1).
  {
    const auto coat = [&](Json& field, const std::string& tooltip) -> Json& {
      openpbr(field, tooltip + " Needs a clear coat (Clear Coat Weight above 0).");
      field["enabled_by"] = "inputs:clear_coat_weight";
      return field;
    };
    coat(add("inputs:clear_coat_color", "Clear Coat Color", "Clear Coat", "color3f", {1, 1, 1}, 0, 1, "color"),
      "Tints the light that passes through the coat, as a coloured varnish does.");
    coat(add("inputs:clear_coat_ior", "Clear Coat Index of Refraction", "Clear Coat", "float", 1.5f, 1, 3),
      "The coat's index of refraction: higher gives a stronger coat reflection. 1.5 is lacquer.");
    coat(add("inputs:clear_coat_darkening", "Clear Coat Darkening", "Clear Coat", "float", 0.f, 0, 1),
      "How much light bouncing inside the coat darkens and saturates the base, as on a wet or varnished surface. "
      "1 is physically based, 0 keeps the base colour.");
    // The API takes the map only as a texture made through CreateTexture, which
    // the worker does not do: in game only.
    coat(texture("inputs:clear_coat_weight_texture", "Clear Coat Weight Map", "Clear Coat"),
      "Multiplies the coat weight per pixel, from one channel of the map, for worn or partly coated surfaces. Read as linear data.")
      ["previewed"] = false;
    auto& coat_channel = add("inputs:clear_coat_weight_texture_channel", "Clear Coat Weight Map Channel", "Clear Coat", "int", 0);
    choices(coat_channel, {0, 1, 2, 3}, {"Red", "Green", "Blue", "Alpha"});
    coat(coat_channel, "The channel of the coat weight map to read.");
    coat(add("inputs:clear_coat_roughness_ramp_min", "Coat From Roughness: Full Below", "Clear Coat", "float", 0.f, 0, 1),
      "Removes the coat where the base is rough: the coat is full where the base is at most this rough and gone from the value below. "
      "Off while this is not below that (both 0 by default).");
    coat(add("inputs:clear_coat_roughness_ramp_max", "Coat From Roughness: None Above", "Clear Coat", "float", 0.f, 0, 1),
      "Where the coat from the base's roughness has faded out.");
  }
  // The energy-conserving BSDF: its per-material opt-in, its OpenPBR base inputs and fuzz.
  {
    auto& model = add("inputs:bsdf_model", "BSDF Model", "Energy-conserving BSDF", "int", 0);
    choices(model, {0, 1}, {"Runtime's choice", "Energy-conserving (opt in)"});
    remix_plus(model, "open_pbr");
    model["tooltip"] = "Opts the material in to Remix Plus's energy-conserving BSDF, which keeps rough materials from losing or gaining light "
                       "and adds the OpenPBR inputs of this group, the coat's extra inputs and fuzz. The runtime's "
                       "rtx.opaqueMaterial.energyConservingBsdf.mode decides: at 'All opaque materials' (2, the default) every opaque "
                       "material uses it, opted in or not; at 'Opt-in materials only' (1) only materials that opt in here; at 'Legacy' (0) "
                       "none. A project that sets mode 1 in its rtx.conf keeps the legacy look for every material that does not opt in, "
                       "and one that sets 0 keeps it for all. The viewport uses mode 2.";
    openpbr(add("inputs:base_diffuse_roughness", "Diffuse Roughness", "Energy-conserving BSDF", "float", 0.f, 0, 1),
      "The diffuse lobe's roughness: 0 is Lambert, higher flattens rough surfaces toward the light, like dry clay, concrete or dust.");
    openpbr(add("inputs:specular_weight", "Specular Weight", "Energy-conserving BSDF", "float", 1.f, 0, 1),
      "Scales the non-metal reflection: F0 = weight * color * ((IOR - 1) / (IOR + 1))^2, 0.04 with the defaults.");
    openpbr(add("inputs:specular_color", "Specular Color", "Energy-conserving BSDF", "color3f", {1, 1, 1}, 0, 1, "color"),
      "Tints the non-metal reflection. On a material that can be metal, a colour other than white also tints its metal reflection "
      "toward grazing angles (the F82 tint), as gold and copper do.");
    openpbr(add("inputs:specular_ior", "Specular Index of Refraction", "Energy-conserving BSDF", "float", 1.5f, 1, 3),
      "The non-metal's index of refraction: 1.5 gives F0 0.04, 1.33 water, 2.4 diamond.");
    openpbr(add("inputs:fuzz_weight", "Fuzz Weight", "Fuzz", "float", 0.f, 0, 1),
      "A sheen of fibres over the coat and base, for cloth, velvet, felt and dust. 0 turns it off.");
    openpbr(add("inputs:fuzz_color", "Fuzz Color", "Fuzz", "color3f", {1, 1, 1}, 0, 1, "color"),
      "The sheen's colour (linear).")["enabled_by"] = "inputs:fuzz_weight";
    openpbr(add("inputs:fuzz_roughness", "Fuzz Roughness", "Fuzz", "float", 0.5f, 0, 1),
      "Low keeps the sheen to a thin rim at grazing angles; high spreads it.")["enabled_by"] = "inputs:fuzz_weight";
  }
  // Dielectric F0 (API 1.10) and specular occlusion (API 1.11): Remix Plus dev
  // (f65f308e) reads all four from a mod's opaque material (LIST_OPAQUE_MATERIAL_CONSTANTS),
  // each only while a runtime option is on. The viewport does not send their API
  // structs (remixapi_MaterialInfoDielectricSpecularEXT, ...SpecularOcclusionEXT) yet.
  auto in_game = [&](Json& field, const std::string& tooltip) -> Json& {
    remix_plus(field);
    field["previewed"] = false;
    field["tooltip"] = tooltip + " Remix Plus, in game only: the viewport does not show it.";
    return field;
  };
  in_game(add("inputs:dielectric_specular", "Dielectric Specular (F0)", "Specular", "color3f", {0, 0, 0}, 0, 1, "color"),
    "The non-metal's reflectance at normal incidence, linear RGB, in place of the standard 0.04; black keeps 0.04. With a "
    "smoothness-in-green roughness map it is multiplied by the map's specular level (red). Needs the runtime's "
    "rtx.hostImport.enableMaterialDielectricSpecular (off by default).");
  in_game(toggle("inputs:dielectric_specular_direct_only", "Dielectric Specular Direct Only", "Specular"),
    "Use the F0 above for highlights from lights only; reflections of the surroundings use at most 0.04. Needs the runtime's "
    "rtx.hostImport.enableDielectricSpecularDirectOnly as well.");
  in_game(add("inputs:specular_occlusion_constant", "Specular Occlusion", "Specular", "float", 1.f, 0, 1),
    "The share of open directions above the surface: 1 is none occluded. Darkens reflections in gaps, pores and cracks the "
    "normal map stands for, more at grazing angles and on smooth surfaces. Needs the runtime's rtx.specularOcclusion.enable (off by default).");
  in_game(add("inputs:specular_occlusion_strength", "Specular Occlusion Strength", "Specular", "float", 1.f, 0, 1),
    "How strongly the specular occlusion applies.");
  // Detail layers on the second texture coordinate set (Remix Plus,
  // documentation/SecondaryTexcoordLayers.md). The runtime reads them from a
  // plugin's API call (remixapi_MaterialInfoOpaqueDetailLayersEXT and its
  // weights) and from no mod: its material tables have none of them, as of
  // dev @ 1ee4a2c. The inputs below are the
  // API's fields in USD spelling, so the viewport can show them now and the
  // runtime can read the same names later. The mesh's second set is
  // primvars:st1 (scene.cpp); without one the layers read the first.
  {
    constexpr const char* in_game =
      " Remix Plus. The viewport shows it. In game, Remix Plus does not read detail layers from a mod yet (only a plugin's API call sets them);"
      " these inputs are kept for when it does.";
    auto layer = [&](Json& field, const char* tooltip, const char* carried_by = "detail_layers") -> Json& {
      api_only(remix_plus(field, carried_by));
      field["tooltip"] = std::string(tooltip) + in_game;
      return field;
    };
    constexpr const char* group = "Detail Layers (second UV set)";
    layer(texture("inputs:detail_normal_texture", "Detail Normal Map", group),
      "A tangent-space normal map read with the mesh's second UV set (primvars:st1) and blended over the base normal, such as a tiled "
      "fine detail over a uniquely mapped surface. Encoded as the base normal map (octahedral, as ingested).");
    layer(add("inputs:detail_normal_strength", "Detail Normal Strength", group, "float", 0.f, 0, 1),
      "Blends the detail normal from flat to full. 0 turns the layer off.");
    auto& normal_scale = layer(add("inputs:detail_normal_texcoord_scale", "Detail Normal UV Scale", group, "float2", {1, 1}, -65504, 65504, "vector"),
      "Multiplies the second UV set for the detail normal map, to tile it.");
    normal_scale["axes"] = {"U", "V"};
    layer(texture("inputs:layer_mask_texture", "Layer Mask", group),
      "Where the masked layer shows, from one channel, read with the second UV set: wear on edges, grime in crevices. Without a mask, "
      "the layer shows everywhere at its strength.");
    auto& mask_channel = add("inputs:layer_mask_channel", "Layer Mask Channel", group, "int", 0);
    choices(mask_channel, {0, 1, 2, 3}, {"Red", "Green", "Blue", "Alpha"});
    layer(mask_channel, "The mask's channel.");
    layer(add("inputs:layer_mask_strength", "Layer Strength", group, "float", 0.f, 0, 1),
      "Multiplies the mask. 0 turns the masked layer off.");
    layer(add("inputs:layer_albedo", "Layer Albedo", group, "color3f", {0, 0, 0}, 0, 1, "color"),
      "The colour the albedo blends towards under the mask (gamma).");
    layer(add("inputs:layer_roughness", "Layer Roughness", group, "float", 0.5f, 0, 1),
      "The roughness the material blends towards under the mask.");
    layer(add("inputs:layer_metallic", "Layer Metallic", group, "float", 0.f, 0, 1),
      "The metalness the material blends towards under the mask: 1 for bare metal under worn paint.");
    auto& layer_scale = layer(add("inputs:layer_texcoord_scale", "Layer Mask UV Scale", group, "float2", {1, 1}, -65504, 65504, "vector"),
      "Multiplies the second UV set for the layer mask.");
    layer_scale["axes"] = {"U", "V"};
    // Vertex colour weights (remixapi_GetSecondaryTexcoordVersion 2).
    auto& by_vertex = layer(toggle("inputs:detail_normal_vertex_weight", "Detail Normal From Vertex Colour", group),
      "Scale the detail normal's strength by one channel of the mesh's vertex colour.", "detail_layer_weights");
    by_vertex["enabled_by"] = "inputs:detail_normal_strength";
    auto& by_vertex_channel = add("inputs:detail_normal_vertex_weight_channel", "Detail Normal Vertex Channel", group, "int", 0);
    choices(by_vertex_channel, {0, 1, 2, 3}, {"Red", "Green", "Blue", "Alpha"});
    layer(by_vertex_channel, "The vertex colour channel that weights the detail normal.", "detail_layer_weights")["enabled_by"] = "inputs:detail_normal_vertex_weight";
    auto& threshold = layer(toggle("inputs:layer_mask_vertex_threshold", "Layer Mask Threshold From Vertex Colour", group),
      "Reveal the mask from its brightest values down as one channel of the vertex colour rises: 0 shows none of the layer, 1 all of it.",
      "detail_layer_weights");
    threshold["enabled_by"] = "inputs:layer_mask_strength";
    auto& threshold_channel = add("inputs:layer_mask_vertex_threshold_channel", "Layer Mask Vertex Channel", group, "int", 0);
    choices(threshold_channel, {0, 1, 2, 3}, {"Red", "Green", "Blue", "Alpha"});
    layer(threshold_channel, "The vertex colour channel that thresholds the mask.", "detail_layer_weights")["enabled_by"] = "inputs:layer_mask_vertex_threshold";
    layer(add("inputs:layer_mask_edge_width", "Layer Mask Edge Width", group, "float", 0.f, 0, 1),
      "How soft the edge of the thresholded mask is. 0 is a hard step.", "detail_layer_weights")["enabled_by"] = "inputs:layer_mask_vertex_threshold";
  }
  // Metalness from a specular map (Remix Plus spec/gloss): with a smoothness-in-green roughness map, whose red holds the specular level.
  remix_plus(add("inputs:specular_metal_strength", "Metal From Specular", "Specular Map", "float", 0.f, 0, 1), "spec_gloss")
    ["tooltip"] = "Derive metalness from the specular level in the roughness map's red channel (needs Smoothness in green). 0 turns it off. Remix Plus.";
  auto& ramp = add("inputs:specular_metal_params", "Specular Low / High / Albedo Max", "Specular Map", "color3f", {0.35, 0.65, 1}, 0, 1, "vector");
  ramp["axes"] = {"Specular level where metalness starts", "Specular level where it is full", "Albedo luminance where it fades out (1: never)"};
  ramp["tooltip"] = "The ramp from specular level to metalness. Remix Plus.";
  remix_plus(ramp, "spec_gloss");
  remix_plus(add("inputs:specular_metal_tint", "Specular Tint", "Specular Map", "color3f", {0, 0, 0}, 0, 1, "color"), "spec_gloss")
    ["tooltip"] = "Weights the specular level by channel. Remix Plus.";
  // DLSS Ray Reconstruction guidance (Remix Plus).
  remix_plus(toggle("inputs:enable_dlss_control_mask", "DLSS Control Mask", "DLSS", true))
    ["tooltip"] = "Let Ray Reconstruction's control mask treat this surface. Remix Plus.";
  remix_plus(add("inputs:dlss_control_mask_intensity", "Mask Intensity", "DLSS", "float", 1.f, 0, 1))["enabled_by"] = "inputs:enable_dlss_control_mask";
  remix_plus(add("inputs:dlss_control_mask_tone_strength", "Tone Strength", "DLSS", "float", 0.3f, 0, 1))["enabled_by"] = "inputs:enable_dlss_control_mask";
  remix_plus(add("inputs:dlss_control_mask_structural_strength", "Structural Strength", "DLSS", "float", 0.7f, 0, 1))["enabled_by"] = "inputs:enable_dlss_control_mask";
  // sky_lit_particle: Remix Plus dev reads the input from a mod, and the shader
  // path that uses it is on (RESOLVE_SKY_LIT_PARTICLES, dev @ f65f308e). The viewport sends it through
  // remixapi_MaterialInfoOpaqueSkyLitParticleEXT where the runtime reads it.
  auto& sky_lit = remix_plus(toggle("inputs:sky_lit_particle", "Sky-lit Particle", "Particles"), "sky_lit_particle");
  sky_lit["tooltip"] = "A particle that also takes the sky's light (NUMOS, clouds included), scaled by rtx.particles.skyAmbientScale, "
                       "for rain, snow or outdoor dust. Only for particles that see open sky: indoor smoke with it glows in the sky's colour. "
                       "Acts only where the material is drawn as a particle. Remix Plus (older builds read it and do nothing).";
  // Read by Remix Plus from the mod's USD in game; the viewport does not submit it.
  auto& secondary = remix_plus(texture("inputs:secondary_texture", "Secondary Texture", "Particles"));
  secondary["tooltip"] = "The second texture blended in when Remix bakes terrain. Remix Plus.";
  secondary["previewed"] = false;
  only(add("openremix:metal:color", "Metal Color", "Base Material", "color3f", {1, 1, 1}, 0, 1, "color"),
       "The colour metal reflects, in place of the albedo, which its diffuse keeps: dark textures can read as chrome.");
  only(add("openremix:roughness:blurLod", "Roughness Blur", "Base Material", "float", 0.f, 0, 15),
       "Softens sharp edges in the roughness map over about 2^value texels.");
  for (const char* map : {"roughness", "metallic"}) {
    const std::string base = std::string("openremix:remap:") + map + ":";
    const std::string title = std::string(map) == "roughness" ? "Roughness" : "Metallic";
    auto& channel = add((base + "channel").c_str(), (title + " Channel").c_str(), "Map Remap", "int", 0);
    choices(channel, {0, 1, 2, 3}, {"Red", "Green", "Blue", "Alpha"});
    only(channel, ("The " + std::string(map) + " map channel to read, so a game's own masks serve unconverted.").c_str());
    only(add((base + "invert").c_str(), (title + " Invert").c_str(), "Map Remap", "bool", false, 0, 1, "bool"), "Use 1 - the channel.");
    auto& curve = add((base + "curve").c_str(), (title + " Curve").c_str(), "Map Remap", "int", 0);
    choices(curve, {0, 1}, {"Linear", "Blinn-Phong exponent"});
    only(curve, "Linear: bias + scale * x. Blinn-Phong: the value is a specular exponent, converted to roughness.");
    only(add((base + "exponent").c_str(), (title + " Exponent").c_str(), "Map Remap", "float", 1.f, 0, 15), "The channel is raised to this power first.");
    only(add((base + "bias").c_str(), (title + " Bias").c_str(), "Map Remap", "float", 0.f, -100, 100), "Added after scaling.");
    only(add((base + "scale").c_str(), (title + " Scale").c_str(), "Map Remap", "float", 1.f, -100, 100), "Multiplies the channel.");
  }
  only(add("openremix:paint:finish", "Paint Finish", "Paint & Highlights", "bool", false, 0, 1, "bool"),
       "As multiplicative paint (a decal), where it covers, its receiver takes this material's roughness and metalness, as under a wet film.");
  only(add("openremix:directSpecular", "Direct Highlights", "Paint & Highlights", "bool", true, 0, 1, "bool"),
       "Off: no highlights from direct lights in Forward+, keeping normal maps and reflections.");
  only(texture("openremix:blendModulation:mask", "Mask", "Blend Modulation"),
       "Breaks up a blended sheet's edge as the mask's red (width) and green (position) have it, as Source's blend modulation. Not with a thin film or a gradient map.");
  auto& u_row = only(add("openremix:blendModulation:uRow", "Mask U Row", "Blend Modulation", "float3", {1, 0, 0}, -65504, 65504, "vector"),
       "The mask's U coordinate from the mesh UVs: (u, v, 1) dot this row.");
  u_row["axes"] = {"u", "v", "offset"};
  auto& v_row = only(add("openremix:blendModulation:vRow", "Mask V Row", "Blend Modulation", "float3", {0, 1, 0}, -65504, 65504, "vector"),
       "The mask's V coordinate from the mesh UVs: (u, v, 1) dot this row.");
  v_row["axes"] = {"u", "v", "offset"};
  only(texture("openremix:gradient:texture", "Gradient", "Gradient Map"),
       "Colours the albedo from rows of this gradient by the albedo's alpha (luminance) and blue (skin or cloth), as Left 4 Dead 2's infected. Not with a thin film.");
  only(texture("openremix:gradient:detailTexture", "Grime Detail", "Gradient Map"), "Detail shown where the albedo's sprite masks grime.");
  only(texture("openremix:gradient:burnTexture", "Burn", "Gradient Map"), "A burnt look blended in by the burn strength.");
  only(add("openremix:gradient:skinRow", "Skin Row", "Gradient Map", "float", 0.25f, -65504, 65504), "The gradient row skin is coloured from.");
  only(add("openremix:gradient:clothRow", "Cloth Row", "Gradient Map", "float", 0.75f, -65504, 65504), "The gradient row cloth is coloured from.");
  for (auto [name, label, x, y] : {std::tuple{"spriteOffset", "Sprite Offset", 0.0, 0.0}, std::tuple{"detailU", "Detail U", 1.0, 0.0},
                                   std::tuple{"detailV", "Detail V", 0.0, 1.0}, std::tuple{"bloodRange", "Blood Range", 0.0, 1.0}}) {
    auto& pair = only(add((std::string("openremix:gradient:") + name).c_str(), label, "Gradient Map", "float2", {x, y}, -65504, 65504, "vector"),
                      std::string(name) == "bloodRange" ? "Where the blood mask fades in; must rise." : "Sprite and detail coordinates.");
    pair["axes"] = {"X", "Y"};
  }
  only(add("openremix:gradient:bloodColor", "Blood Color", "Gradient Map", "color3f", {0.5, 0, 0}, 0, 1, "color"), "The colour blood multiplies in.");
  only(add("openremix:gradient:burnStrength", "Burn Strength", "Gradient Map", "float", 0.f, 0, 1), "How much of the burn texture shows.");
  toggle("inputs:use_legacy_alpha_state", "Use Legacy Alpha State", "Alpha Blending", true)
    ["tooltip"] = "Use each captured instance's alpha test and blend settings. Disable to override them with this material.";
  toggle("inputs:blend_enabled", "Blend Enabled", "Alpha Blending")["disabled_by"] = "inputs:use_legacy_alpha_state";
  auto& blend = add("inputs:blend_type", "Blend Type", "Alpha Blending", "int", 0);
  choices(blend, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10},
    {"Alpha", "Alpha Emissive", "Reverse Alpha Emissive", "Color", "Color Emissive", "Reverse Color Emissive", "Emissive", "Multiplicative", "Double Multiplicative", "Reverse Alpha", "Reverse Color"});
  blend["enabled_by"] = "inputs:blend_enabled"; blend["disabled_by"] = "inputs:use_legacy_alpha_state";
  auto& inverted = toggle("inputs:inverted_blend", "Inverted Blend", "Alpha Blending");
  inverted["enabled_by"] = "inputs:blend_enabled"; inverted["disabled_by"] = "inputs:use_legacy_alpha_state";
  auto& cutout = add("inputs:alpha_test_type", "Alpha Test Type", "Alpha Blending", "int", 7);
  choices(cutout, {0, 1, 2, 3, 4, 5, 6, 7}, {"Never", "Less", "Equal", "Less Or Equal", "Greater", "Not Equal", "Greater Or Equal", "Always"});
  cutout["disabled_by"] = "inputs:use_legacy_alpha_state";
  add("inputs:alpha_test_reference_value", "Alpha Test Reference Value", "Alpha Blending", "float", 0.f, 0, 255)
    ["disabled_by"] = "inputs:use_legacy_alpha_state";
  filtering();
  remix_flags();
  hide_repetition();
  texture("inputs:height_texture", "Height Map", "Displacement")
    ["tooltip"] = "0 is the lowest point and 1 the highest. A value of inwards / (inwards + outwards) keeps the triangle's original height.";
  add("inputs:displace_in", "Inwards Displacement", "Displacement", "float", 0.05f, 0, 0.2)
    ["tooltip"] = "How far below the surface the lowest point of the height map is, in UV units. With Remix Plus's "
                  "rtx.displacement.enableWorldUnitDepth on (SCCR), the runtime scales it to world units by rtx.displacement.referenceWorldUnitsPerUv.";
  add("inputs:displace_out", "Outwards Displacement", "Displacement", "float", 0.f, 0, 0.2)
    ["tooltip"] = "How far above the surface the highest point of the height map is, in UV units (world units under Remix Plus's "
                  "rtx.displacement.enableWorldUnitDepth, as Inwards Displacement).";
  // RTX Remix's subsurface inputs, and OpenRemix's weight (an attribute outside
  // the MDL inputs, which other runtimes ignore). A material is a diffusion
  // profile, or thin opaque with a measurement distance.
  constexpr const char* use_profile = "inputs:subsurface_diffusion_profile";
  constexpr const char* use_distance = "inputs:subsurface_measurement_distance";
  const bool profile = read_value(shader.GetAttribute(TfToken(use_profile)), false).get<bool>();
  // Under a profile the unauthored colour leaves the albedo as it is (scene.cpp material_json).
  add("inputs:subsurface_transmittance_color", "Transmittance Color", "Subsurface", "color3f",
      profile ? Json{1, 1, 1} : Json{0.5, 0.5, 0.5}, 0, 1, "color")
    ["tooltip"] = "Profile: multiplies the albedo. Thin: the colour left after the measurement distance.";
  texture("inputs:subsurface_transmittance_texture", "Transmittance Map", "Subsurface")
    ["tooltip"] = "Replaces the transmittance color. Under a profile it is the surface's colour, in place of the albedo: bind the albedo, or leave it empty.";
  auto thin = [&](const char* name, const char* label, const char* type, Json fallback, double minimum, double maximum,
                  const char* tooltip, const char* control = "number") -> Json& {
    auto& field = add(name, label, "Subsurface", type, fallback, minimum, maximum, control);
    field["disabled_by"] = use_profile;
    field["tooltip"] = tooltip;
    if (std::string(name) != use_distance) field["enabled_by"] = use_distance;
    return field;
  };
  thin(use_distance, "Measurement Distance", "float", 0.f, 0, 16,
    "The layer's thickness, for leaves, paper and cloth: light from behind passes through. At or below 0.05 it is Lambert transmission; "
    "where Remix Plus's energy-conserving BSDF shades it, thin-walled transmission coloured by the single scattering albedo and its map "
    "(use the albedo map there to follow the leaf's colour). Zero turns it off.");
  thin("inputs:subsurface_thickness_texture", "Measurement Distance Map", "asset", "", 0, 1, "Replaces the measurement distance, per pixel.", "texture");
  thin("inputs:subsurface_single_scattering_albedo", "Single Scattering Albedo", "color3f", {0.5, 0.5, 0.5}, 0, 1,
    "How much of the light in the layer scatters.", "color");
  thin("inputs:subsurface_single_scattering_texture", "Single Scattering Map", "asset", "", 0, 1,
    "Replaces the single scattering albedo.", "texture");
  add("inputs:subsurface_volumetric_anisotropy", "Volumetric Anisotropy", "Subsurface", "float", 0.f, -0.99, 0.99)
    ["tooltip"] = "Positive: light scatters forward and travels further. Negative: it scatters back toward the surface.";
  toggle(use_profile, "Subsurface Scattering Diffusion Profile", "Subsurface")
    ["tooltip"] = "A volume, for skin, flesh and eyes: light enters the surface and leaves it nearby, softening and colouring shadows. Off, a measurement distance makes it a thin layer instead.";
  auto volume = [&](const char* name, const char* label, const char* type, Json fallback, double minimum, double maximum,
                    const char* tooltip, const char* control = "number") -> Json& {
    auto& field = add(name, label, "Subsurface", type, fallback, minimum, maximum, control);
    field["enabled_by"] = use_profile;
    field["tooltip"] = tooltip;
    return field;
  };
  // Above the MDL's range of 1: mods author it as a distance, not a colour.
  volume("inputs:subsurface_radius", "Subsurface Scattering Radius", "color3f", {0.5, 0.5, 0.5}, 0, 100,
    "How far red, green and blue travel. A distance, not a tint: (1, 0.4, 0.2) reads as skin, white as wax.", "vector")
    ["axes"] = {"R", "G", "B"};
  volume("inputs:subsurface_radius_texture", "Subsurface Scattering Radius Map", "asset", "", 0, 1, "Multiplies the radius, per pixel.", "texture");
  volume("inputs:subsurface_radius_scale", "Subsurface Scattering Scale", "float", 1.f, 0, 1000,
    "The radius's size: 1 is 0.1 mm in OpenRemix. Skin is about 22, wax and marble more.");
  volume("inputs:subsurface_max_sample_radius", "Subsurface Scattering Max Scale", "float", 16.f, 0, 65504,
    "The farthest a sample reaches, in metres, at most 1.");
  auto& weight = add("openremix:subsurface:weight", "Weight", "Subsurface", "float", 1.f, 0, 1);
  weight["tooltip"] = "The share of the diffuse light that scatters. OpenRemix only.";
  weight["openremix"] = true;
  return fields;
}
}

// The meshes an edit reaches that are drawn with a material. Captured instances share
// the meshes under /RootNode/meshes; a material inside an instance (an added asset's)
// is looked up in that instance, as authored_path maps both to the same asset.
std::vector<UsdPrim> material_meshes(const UsdPrim& material) {
  std::vector<UsdPrim> result;
  const SdfPath scene("/RootNode"), instances("/RootNode/instances"), looks("/RootNode/Looks");
  auto root = scene;
  if (material.GetPath().HasPrefix(instances)) {
    root = material.GetPath();
    while (root.GetPathElementCount() > instances.GetPathElementCount() + 1) root = root.GetParentPath();
  }
  const auto start = material.GetStage()->GetPrimAtPath(root);
  if (!start) return result;
  const UsdPrimRange range(start);
  for (auto it = range.begin(); it != range.end(); ++it) {
    if (root == scene && (it->GetPath() == instances || it->GetPath() == looks)) { it.PruneChildren(); continue; }
    const auto mesh = UsdGeomMesh(*it);
    if (!mesh) continue;
    auto uses = [&](const UsdPrim& prim) {
      const auto bound = UsdShadeMaterialBindingAPI(prim).ComputeBoundMaterial();
      return bound && bound.GetPath() == material.GetPath();
    };
    bool used = uses(*it);
    if (!used) for (const auto& subset : UsdGeomSubset::GetGeomSubsets(mesh, UsdGeomTokens->face, TfToken("materialBind")))
      if (uses(subset.GetPrim())) { used = true; break; }
    if (used) result.push_back(*it);
  }
  return result;
}

Json describe_authoring(const UsdPrim& prim, const SdfLayerHandle& edit_layer) {
  auto shader = shader_for(prim);
  std::string kind = shader ? "material" : UsdLuxLightAPI(prim) ? "light" : UsdGeomMesh(prim) ? "mesh" : "object";
  Json result{{"kind", kind}, {"type", prim.GetTypeName().GetString()}, {"fields", fields_for(prim)}, {"materials", Json::array()}};
  if (kind == "light") {
    auto cone = read_value(prim.GetAttribute(TfToken("inputs:shaping:cone:angle")), 180.f).get<double>();
    result["light_type"] = prim.GetTypeName() == TfToken("SphereLight") && cone < 180 ? "SpotLight" : prim.GetTypeName().GetString();
  }
  if (shader) result["surface_model"] = compose_material(prim)["kind"];
  auto add_material = [&](const UsdPrim& mesh, const std::string& slot) {
    auto material = UsdShadeMaterialBindingAPI(mesh).ComputeBoundMaterial();
    if (!material) return;
    auto path = material.GetPath().GetString();
    result["materials"].push_back({{"path", path}, {"name", material.GetPrim().GetName().GetString()}, {"slot", slot}});
  };
  if (auto mesh = UsdGeomMesh(prim)) {
    add_material(prim, "Mesh");
    for (auto subset : UsdGeomSubset::GetGeomSubsets(mesh, UsdGeomTokens->face, TfToken("materialBind")))
      add_material(subset.GetPrim(), subset.GetPrim().GetName().GetString());
  } else if (!shader && !UsdLuxLightAPI(prim)) {
    for (auto child : prim.GetChildren()) if (child.IsA<UsdGeomMesh>()) add_material(child, child.GetName().GetString());
  }
  for (auto& field : result["fields"]) {
    auto spec = edit_layer->GetAttributeAtPath(SdfPath(field["path"].get<std::string>()).AppendProperty(TfToken(field["property"].get<std::string>())));
    field["overridden"] = bool(spec && spec->HasDefaultValue());
  }
  return result;
}

void Document::set_authoring_property(const Json& request, bool reset) {
  const auto path = authored_path(request.at("path").get<std::string>());
  auto prim = stage_->GetPrimAtPath(SdfPath(path));
  if (!prim) throw std::runtime_error("Selection no longer exists");
  const auto name = request.at("property").get<std::string>();
  auto fields = fields_for(prim);
  auto found = std::find_if(fields.begin(), fields.end(), [&](const Json& f) { return f["property"] == name; });
  if (found == fields.end()) throw std::runtime_error("This property is not an authoring control for the selection");
  const auto& field = *found;
  if (field.value("on_meshes", false)) {
    // A material's field that the runtime reads from its meshes.
    for (const auto& mesh : material_meshes(shader_for(prim).GetParent())) {
      Json each{{"path", mesh.GetPath().GetString()}, {"property", name}};
      if (!reset) each["value"] = request.at("value");
      set_authoring_property(each, reset);
    }
    return;
  }
  prim = stage_->GetPrimAtPath(SdfPath(field["path"].get<std::string>()));
  if (reset) {
    auto attr = prim.GetAttribute(TfToken(name));
    if (attr) attr.Clear();
    update_light_extent(prim);
    return;
  }
  auto value = request.at("value");
  const auto control = field["control"].get<std::string>();
  if (control == "number") {
    if (!value.is_number() || !std::isfinite(value.get<double>()) || value.get<double>() < field["min"].get<double>() || value.get<double>() > field["max"].get<double>())
      throw std::runtime_error("Value is outside the supported range");
  } else if (control == "choice") {
    const auto& choices = field.at("choices");
    if (std::find(choices.begin(), choices.end(), value) == choices.end()) throw std::runtime_error("Invalid choice");
  } else if (control == "color") {
    if (!value.is_array() || value.size() != 3) throw std::runtime_error("Expected RGB color");
    const double maximum = field["max"].get<double>();
    for (auto& component : value) if (!component.is_number() || !std::isfinite(component.get<double>()) || component.get<double>() < 0 || component.get<double>() > maximum)
      throw std::runtime_error(maximum == 1 ? "Color components must be between zero and one"
                                            : "Color components must be between zero and " + std::to_string(int(maximum)));
  } else if (control == "bool" && !value.is_boolean()) throw std::runtime_error("Expected a checkbox value");
  else if (control == "vector") {
    if (!value.is_array() || value.size() != field["default"].size()) throw std::runtime_error("Expected " + std::to_string(field["default"].size()) + " values");
    for (auto& component : value) if (!component.is_number() || !std::isfinite(component.get<double>()) ||
        component.get<double>() < field["min"].get<double>() || component.get<double>() > field["max"].get<double>())
      throw std::runtime_error("Vector components must be finite and within the supported range");
    if (field.value("nonzero", false) && value[0] == 0 && value[1] == 0 && value[2] == 0)
      throw std::runtime_error("The direction must not be zero");
  } else if (control == "texture" || control == "file") {
    if (!value.is_string()) throw std::runtime_error("Expected a file path");
    auto file = value.get<std::string>();
    if (!file.empty()) {
      auto absolute = fs::path(file);
      if (!absolute.is_absolute()) absolute = project_path_.parent_path() / absolute;
      if (!fs::is_regular_file(absolute)) throw std::runtime_error(control == "texture" ? "Texture file does not exist" : "File does not exist");
      value = fs::relative(absolute, fs::path(edit_layer_->GetRealPath()).parent_path()).generic_string();
    }
  }
  // UsdLuxShapingAPI's fallback cone is 90 degrees: keep an unshaped light
  // emitting everywhere when an IES profile, focus or softness first applies it.
  if (name.rfind("inputs:shaping:", 0) == 0 && !prim.HasAPI<UsdLuxShapingAPI>()) {
    auto shaping = UsdLuxShapingAPI::Apply(prim);
    if (name != "inputs:shaping:cone:angle" && !shaping.GetShapingConeAngleAttr().HasAuthoredValue())
      shaping.CreateShapingConeAngleAttr().Set(180.f);
  }
  if (!prim.GetAttribute(TfToken(name))) {
    const auto type = SdfSchema::GetInstance().FindType(TfToken(field["type"].get<std::string>()));
    if (!type || !prim.CreateAttribute(TfToken(name), type, false)) throw std::runtime_error("Could not create authoring attribute");
  }
  set_property({{"path", prim.GetPath().GetString()}, {"property", name}, {"value", value}});
  // A cookie shows only with a projection width: give a new one a usable width.
  if (name == "inputs:remix:cookie:texture" && !value.get<std::string>().empty() &&
      read_value(prim.GetAttribute(TfToken("inputs:remix:cookie:fov")), 0.f).get<double>() <= 0) {
    auto fov = prim.GetAttribute(TfToken("inputs:remix:cookie:fov"));
    if (!fov) fov = prim.CreateAttribute(TfToken("inputs:remix:cookie:fov"), SdfValueTypeNames->Float, false);
    fov.Set(60.f);
  }
}

// AperturePBR's surface model: the shader's MDL module, keeping its inputs.
// The texture moves between the opaque base color and the transmission slot
// when the other is empty, so captured glass keeps its tint.
void Document::set_material_model(const Json& request) {
  auto prim = stage_->GetPrimAtPath(SdfPath(authored_path(request.at("path").get<std::string>())));
  auto shader = UsdShadeShader(shader_for(prim));
  if (!shader) throw std::runtime_error("Select a material");
  const auto model = request.at("model").get<std::string>();
  if (model != "opaque" && model != "translucent") throw std::runtime_error("Unsupported surface model");
  const bool translucent = model == "translucent";
  const std::string name = translucent ? "AperturePBR_Translucent" : "AperturePBR_Opacity";
  SdfAssetPath current;
  shader.GetSourceAsset(&current, TfToken("mdl"));
  auto module = current.GetAssetPath();
  const auto slash = module.find_last_of("/\\");
  module = (slash == std::string::npos ? std::string() : module.substr(0, slash + 1)) + name + ".mdl";
  shader.CreateImplementationSourceAttr().Set(TfToken("sourceAsset"));
  shader.SetSourceAsset(SdfAssetPath(module), TfToken("mdl"));
  shader.SetSourceAssetSubIdentifier(TfToken(name), TfToken("mdl"));
  const std::string from = translucent ? "diffuse_texture" : "transmittance_texture";
  const std::string to = translucent ? "transmittance_texture" : "diffuse_texture";
  const auto texture = resolved_texture_path(shader.GetPrim(), ("inputs:" + from).c_str());
  if (!texture.empty() && resolved_texture_path(shader.GetPrim(), ("inputs:" + to).c_str()).empty()) {
    const auto relative = fs::relative(fs::path(texture), fs::path(edit_layer_->GetRealPath()).parent_path()).generic_string();
    shader.CreateInput(TfToken(to), SdfValueTypeNames->Asset).Set(SdfAssetPath(relative));
  }
}

void Document::set_light_type(const Json& request) {
  auto prim = stage_->GetPrimAtPath(SdfPath(authored_path(request.at("path").get<std::string>())));
  if (!UsdLuxLightAPI(prim)) throw std::runtime_error("Select a light");
  const auto type = request.at("type").get<std::string>();
  const std::set<std::string> types{"SphereLight", "SpotLight", "RectLight", "DiskLight", "CylinderLight", "DistantLight", "DomeLight"};
  if (!types.count(type)) throw std::runtime_error("Unsupported light type");
  if (!prim.SetTypeName(TfToken(type == "SpotLight" ? "SphereLight" : type))) throw std::runtime_error("Could not change light type");
  // Clear a previous spotlight's shaping effect while keeping unrelated data.
  if (type == "SpotLight" || prim.HasAPI<UsdLuxShapingAPI>() || prim.GetAttribute(TfToken("inputs:shaping:cone:angle"))) {
    auto shaping = UsdLuxShapingAPI::Apply(prim);
    shaping.CreateShapingConeAngleAttr().Set(type == "SpotLight" ? 35.f : 180.f);
    shaping.CreateShapingConeSoftnessAttr().Set(0.f);
    shaping.CreateShapingFocusAttr().Set(0.f);
  }
  update_light_extent(prim);
}

Json preview_asset(const fs::path& path) {
  auto stage = UsdStage::Open(fs::absolute(path).string());
  if (!stage || !stage->GetDefaultPrim()) throw std::runtime_error("Asset has no USD default prim");
  const auto root = stage->GetDefaultPrim();
  Json result{{"asset", fs::absolute(path).generic_string()}, {"kind", root.IsA<UsdShadeMaterial>() ? "material" : "mesh"}};
  if (root.IsA<UsdShadeMaterial>()) result["material"] = compose_material(root);
  else result["scene"] = compose_scene(stage, 0);
  std::vector<SdfLayerRefPtr> layers;
  std::vector<std::string> assets, missing;
  UsdUtilsComputeAllDependencies(SdfAssetPath(stage->GetRootLayer()->GetRealPath()), &layers, &assets, &missing);
  std::set<std::string> files;
  files.insert(fs::absolute(path).generic_string());
  for (const auto& layer : layers) files.insert(layer->GetRealPath());
  for (const auto& asset : assets) files.insert(asset);
  const auto materials = root.IsA<UsdShadeMaterial>() ? Json::array({result["material"]}) : result["scene"]["materials"];
  for (const auto& material : materials) for (auto it = material.begin(); it != material.end(); ++it)
    if (it.key().find("_texture") != std::string::npos && it.value().is_string()) files.insert(it.value().get<std::string>());
  result["dependencies"] = Json::array();
  for (const auto& file : files) if (!file.empty() && fs::is_regular_file(file))
    result["dependencies"].push_back({{"path", fs::absolute(file).generic_string()}, {"size", fs::file_size(file)},
      {"modified", fs::last_write_time(file).time_since_epoch().count()}});
  return result;
}
}
