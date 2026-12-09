// Golden check of what OpenToolkit hands a runtime and a game: the scene JSON
// the viewport submits (Document::scene) and the exported replacement layer,
// for each capture fixture, unedited and with a fixed set of edits. A change to
// either output shows here first; work that must not change them (a new
// Remix Plus input that is not authored, anything OpenRemix receives) keeps
// this test passing.
//
//   golden_tests            compare with tests/fixtures/golden
//   golden_tests --record   rewrite tests/fixtures/golden (review the diff)
//
// Absolute paths are written as @ROOT@ (the test's project directory) and
// @FIXTURES@ (tests/fixtures), so goldens do not depend on the machine.
#include "document.h"
#include "scene_buffers.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <pxr/base/tf/errorMark.h>

using editor::Json;
namespace fs = std::filesystem;
namespace {
std::string text(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), {}};
}
void replace_all(std::string& value, const std::string& from, const std::string& to) {
  if (from.empty()) return;
  for (size_t at = value.find(from); at != std::string::npos; at = value.find(from, at + to.size())) value.replace(at, from.size(), to);
}
// Every spelling of a path an output may hold: native, generic, and JSON-escaped.
std::string normalized(std::string value, const fs::path& root) {
  for (const auto& [path, name] : {std::pair{fs::weakly_canonical(root), "@ROOT@"}, std::pair{fs::weakly_canonical(FIXTURE_DIR), "@FIXTURES@"},
                                   std::pair{fs::path(root), "@ROOT@"}, std::pair{fs::path(FIXTURE_DIR), "@FIXTURES@"}}) {
    for (const auto& spelling : {path.string(), path.generic_string()}) {
      const auto escaped = Json(spelling).dump();
      replace_all(value, escaped.substr(1, escaped.size() - 2), name);
      replace_all(value, spelling, name);
    }
  }
  return value;
}
// Every layer of a packaged mod, by its path in the package: mod.usda only
// sublayers the layers that hold the edits.
std::string package_layers(const fs::path& package) {
  std::vector<fs::path> layers;
  for (const auto& entry : fs::recursive_directory_iterator(package))
    if (entry.is_regular_file() && entry.path().extension() == ".usda") layers.push_back(entry.path());
  std::sort(layers.begin(), layers.end());
  std::string result;
  for (const auto& layer : layers) result += "### " + fs::relative(layer, package).generic_string() + "\n" + text(layer);
  return result;
}
struct Scenario {
  const char* name;
  const char* capture;
  std::function<void(editor::Document&)> edit;
  // Textures the capture names but the fixtures leave out (alpha.usda's
  // alpha.dds): packaging refuses a mod with missing dependencies, so the
  // capture is copied into the project directory beside empty stand-ins.
  std::vector<const char*> placeholders = {};
};
// Inputs of each runtime on the capture's material, and an added light.
void author(editor::Document& doc) {
  const std::string shader = "/RootNode/Looks/mat_0123456789ABCDEF/Shader";
  auto set = [&](const std::string& path, const std::string& property, Json value) {
    doc.dispatch({{"op", "set_authoring_property"}, {"path", path}, {"property", property}, {"value", value}});
  };
  // AperturePBR.
  set(shader, "inputs:metallic_constant", 0.8);
  set(shader, "inputs:sprite_sheet_rows", 4);
  set(shader, "inputs:sprite_sheet_cols", 2);
  set(shader, "inputs:sprite_sheet_fps", 12);
  set(shader, "inputs:displace_out", 0.1);
  // Remix Plus.
  set(shader, "inputs:albedo_tint", Json::array({1.5, 1.0, 0.5}));
  set(shader, "inputs:roughness_encoding", 3);
  set(shader, "inputs:enable_emission_animated_only", true);
  set(shader, "inputs:texture_scale", Json::array({2.0, 0.5}));
  set(shader, "inputs:texture_rotation", 30);
  set(shader, "inputs:clear_coat_weight", 0.75);
  set(shader, "inputs:pearlescent_weight", 0.5);
  set(shader, "inputs:specular_metal_strength", 0.4);
  set(shader, "inputs:dlss_control_mask_intensity", 0.5);
  // OpenRemix.
  set(shader, "openremix:metal:color", Json::array({0.9, 0.8, 0.5}));
  set(shader, "openremix:remap:roughness:channel", 3);
  set(shader, "openremix:directSpecular", false);
  set(shader, "inputs:enable_thin_film", true);
  set(shader, "inputs:thin_film_thickness_constant", 450);
  set(shader, "openremix:iridescence:filmIor", 2.4);
  // A light with a cone and OpenRemix's cookie.
  const auto light = doc.dispatch({{"op", "add_light"}, {"type", "SphereLight"}})["selection"].get<std::string>();
  set(light, "inputs:shaping:cone:angle", 40);
  set(light, "inputs:remix:cookie:fov", 30);
}
}

int main(int argc, char** argv) {
  const bool record = argc == 2 && std::string(argv[1]) == "--record";
  if (argc > 1 && !record) { std::cerr << "Usage: golden_tests [--record]\n"; return 2; }
  const fs::path golden = GOLDEN_DIR;
  const std::vector<Scenario> scenarios{
    {"capture", "capture.usda", {}},
    {"capture_authored", "capture.usda", author},
    {"alpha", "alpha.usda", {}, {"alpha.dds"}},
    {"skinned", "skinned/capture.usda", {}}};
  const auto base = fs::temp_directory_path() / ("remix-golden-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  int failures = 0;
  try {
    if (record) fs::create_directories(golden);
    for (const auto& scenario : scenarios) {
      pxr::TfErrorMark errors;
      const auto root = base / scenario.name;
      fs::create_directories(root);
      editor::Document doc;
      auto capture = fs::path(FIXTURE_DIR) / scenario.capture;
      if (!scenario.placeholders.empty()) {
        fs::create_directories(root / "capture");
        fs::copy_file(capture, root / "capture" / capture.filename());
        capture = root / "capture" / capture.filename();
        for (const auto* name : scenario.placeholders) std::ofstream(root / "capture" / name, std::ios::binary);
      }
      doc.create(capture, root / "project" / "project.usda");
      if (scenario.edit) scenario.edit(doc);
      doc.package(root / "package");
      const std::map<std::string, std::string> outputs{
        {std::string(scenario.name) + ".scene.json", normalized(editor::text_buffers(doc.scene()).dump(2), root) + "\n"},
        {std::string(scenario.name) + ".mod.usda", normalized(package_layers(root / "package"), root)}};
      for (const auto& [file, actual] : outputs) {
        if (record) { std::ofstream(golden / file, std::ios::binary) << actual; continue; }
        if (!fs::exists(golden / file)) {
          std::cerr << "Missing golden " << (golden / file).string() << ": run golden_tests --record on the base commit\n";
          ++failures; continue;
        }
        if (text(golden / file) != actual) {
          const auto saved = base / file;
          std::ofstream(saved, std::ios::binary) << actual;
          std::cerr << "Differs from its golden: " << file << " (actual output in " << saved.string() << ")\n";
          ++failures;
        }
      }
    }
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  if (!failures) fs::remove_all(base);
  if (failures) return 1;
  std::cout << (record ? "Goldens recorded in " + golden.string() : std::string("Scene JSON and exported layers equal their goldens")) << '\n';
  return 0;
}
