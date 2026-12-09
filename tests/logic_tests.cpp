// Remix Logic through the document: plan gate L1 (NVIDIA's sample mod round-trips
// byte for byte, and one scripted edit changes one line), every logic_* op undoes
// and redoes to identical layer text, edits the runtime could not read are
// refused, and each parser rule has a USD fixture (fixtures/logic/rules.usda)
// the validator reports as rules.json expects.
#include "document.h"
#include "logic.h"
#include "usda_text.h"
#include <algorithm>
#include <chrono>
#include <functional>
#include <fstream>
#include <iostream>
#include <sstream>
#include <pxr/base/gf/vec2f.h>
#include <pxr/usd/sdf/copyUtils.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/relationship.h>

using editor::Json;
namespace fs = std::filesystem;
namespace logic = editor::logic;
PXR_NAMESPACE_USING_DIRECTIVE
namespace {
void check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
template<class Function> void rejects(Function function, const std::string& label) {
  bool rejected = false;
  try { function(); } catch (const std::exception&) { rejected = true; }
  check(rejected, label);
}
std::string text(const fs::path& path) {
  std::ifstream input(path, std::ios::binary); return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
std::vector<std::string> lines(const std::string& text) {
  std::vector<std::string> result;
  std::istringstream input(text);
  for (std::string line; std::getline(input, line);) result.push_back(line);
  return result;
}
const std::string sample = "/RootNode/meshes/mesh_1D5BEF743BE54A65";
// Failures that let the rest of a section run; main reports them all.
std::vector<std::string> failures;
void expect(bool condition, const std::string& message) { if (!condition) failures.push_back(message); }
// Gate L1 on NVIDIA's sample mod, in the two forms a mod comes in: as RTX Remix
// Toolkit saved it on Windows (CRLF line ends), and as USD writes it (LF). Saving
// keeps a file's line ends, so a save is byte for byte the file, except for one
// documented spelling: a raw CR inside a multi-line string (Kit's) is written as
// the escape \r (USD's). usda_escaped_string_crs gives the file in that spelling.
void round_trip(const fs::path& root, const std::string& fixture, bool crlf) {
  const auto directory = root / ("l1-" + fixture);
  fs::create_directories(directory);
  fs::copy_file(fs::path(FIXTURE_DIR) / "logic/upstream" / fixture / "mod.usda", directory / "mod.usda");
  const auto file = directory / "mod.usda";
  const auto original = text(file);
  check(editor::usda_uses_crlf(original) == crlf, fixture + ": line ends of the fixture");
  const auto expected = editor::usda_escaped_string_crs(original);
  editor::Document document;
  document.open(file);
  document.dispatch({{"op", "logic_catalogue"}, {"path", CATALOGUE_DIR}});
  auto layer = document.stage()->GetEditTarget().GetLayer();
  const auto written = editor::usda_line_ends(editor::layer_text(layer), editor::file_uses_crlf(file));
  if (written != expected) {
    std::ofstream(directory / "usd-export.usda", std::ios::binary) << written;
    expect(false, fixture + ": USD must write the sample mod as RTX Remix Toolkit did (gate L1); USD's text: " + (directory / "usd-export.usda").string());
  }
  const auto graphs = document.describe()["logic_graphs"];
  check(graphs.size() == 4, "The sample mod has four graphs, not " + graphs.dump());
  for (const auto& graph : graphs) {
    const auto described = document.dispatch({{"op", "logic_describe"}, {"graph", graph}});
    check(!described["nodes"].empty(), "Describe " + graph.get<std::string>());
    // Opened alone, the mod has no capture: its prim targets name prims that are
    // missing here. Nothing else may be wrong.
    const auto validated = document.dispatch({{"op", "logic_validate"}, {"graph", graph}});
    for (const auto& problem : validated["problems"])
      check(problem["severity"] != "error" || problem["code"] == "prim_missing", "Sample problem: " + problem.dump());
  }
  // No-op edits: a node moved to where it is, a value set to what it is.
  const auto revision = document.revision();
  const auto graph = sample + "/Sample3_IsCameraLookingAtMesh";
  GfVec2f position;
  document.stage()->GetPrimAtPath(SdfPath(graph + "/remap")).GetAttribute(TfToken("ui:nodegraph:node:pos")).Get(&position);
  document.dispatch({{"op", "logic_move"}, {"graph", graph}, {"positions", {{"remap", {position[0], position[1]}}}}});
  document.dispatch({{"op", "logic_set_value"}, {"graph", graph}, {"node", "constant_float"}, {"port", "inputs:value"}, {"value", 1}});
  check(document.revision() == revision, "No-op logic edits leave the layer as it was");
  const auto modified = fs::last_write_time(file);
  document.save();
  check(text(file) == original && fs::last_write_time(file) == modified, "Saving an untouched mod does not rewrite it");
  // One scripted edit: exactly that attribute's line changes, with the file's line end.
  const auto result = document.dispatch({{"op", "logic_set_value"}, {"graph", graph}, {"node", "constant_float_01"}, {"port", "inputs:value"}, {"value", 0.5}});
  check(result["scene_update"] == "logic", "A logic edit does not redraw the viewport");
  document.save();
  const auto saved = text(file);
  check(editor::usda_uses_crlf(saved) == crlf, fixture + ": a save keeps the file's line ends");
  const auto before = lines(expected), after = lines(saved);
  std::vector<std::string> changed;
  if (before.size() == after.size())
    for (size_t i = 0; i < before.size(); ++i) if (before[i] != after[i]) changed.push_back(after[i]);
  const std::string edited = std::string("                    custom float inputs:value = 0.5") + (crlf ? "\r" : "");
  if (before.size() != after.size() || changed.size() != 1 || changed[0] != edited) {
    std::ofstream(directory / "saved.usda", std::ios::binary) << saved;
    expect(false, fixture + ": one edit changes exactly one line (gate L1): " + std::to_string(changed.size()) + " changed, " +
           std::to_string(before.size()) + " -> " + std::to_string(after.size()) + " lines; saved text: " + (directory / "saved.usda").string());
  }
}

// Every layer the toolkit saves keeps its file's line ends: a project's own mod
// layer in CRLF stays CRLF through a save and into a package; a new layer is LF.
void line_ends(const fs::path& root) {
  const auto directory = root / "line_ends";
  editor::Document created;
  created.create(fs::path(FIXTURE_DIR) / "capture.usda", directory / "project.usda");
  const auto mod = directory / "mod.usda";
  check(!editor::usda_uses_crlf(text(mod)), "A new mod layer is written as USD writes it (LF)");
  const auto crlf = editor::usda_line_ends(text(mod), true);  // read before the stream truncates the file
  { std::ofstream(mod, std::ios::binary) << crlf; }
  check(editor::usda_uses_crlf(text(mod)), "The mod layer was rewritten with CRLF for the test");
  editor::Document document;
  document.open(directory / "project.usda");
  document.dispatch({{"op", "set_authoring_property"}, {"path", "/RootNode/instances/inst_0123456789ABCDEF_0/mesh"}, {"property", "doubleSided"}, {"value", true}});
  document.save();
  const auto saved = text(mod);
  check(editor::usda_uses_crlf(saved) && saved.find("doubleSided") != std::string::npos, "A CRLF mod layer is saved as CRLF");
  for (size_t at = saved.find('\n'); at != std::string::npos; at = saved.find('\n', at + 1))
    check(at > 0 && saved[at - 1] == '\r', "Every line of the saved CRLF layer ends with CRLF");
  document.package(directory / "package");
  bool packaged = false;
  for (const auto& entry : fs::recursive_directory_iterator(directory / "package")) {
    if (entry.path().extension() != ".usda") continue;
    const auto layer = text(entry.path());
    if (layer.find("doubleSided") == std::string::npos) continue;
    packaged = true;
    check(editor::usda_uses_crlf(layer), "The packaged copy of a CRLF layer is CRLF: " + entry.path().string());
  }
  check(packaged, "The edit reaches the package");
}

// Every op on a project made from a capture: undo and redo give identical text.
void operations(const fs::path& root) {
  editor::Document document;
  document.create(fs::path(FIXTURE_DIR) / "capture.usda", root / "ops/project.usda");
  document.dispatch({{"op", "logic_catalogue"}, {"path", CATALOGUE_DIR}});
  auto layer = document.stage()->GetEditTarget().GetLayer();
  auto step = [&](const Json& request) {
    const auto before = editor::layer_text(layer);
    auto result = document.dispatch(request);
    const auto after = editor::layer_text(layer);
    const auto op = request["op"].get<std::string>();
    check(before != after, op + " must change the layer");
    check(result["scene_update"] == "logic", op + " must report a logic-only update, not " + result["scene_update"].dump());
    document.dispatch({{"op", "undo"}});
    check(editor::layer_text(layer) == before, op + " must undo to identical text");
    check(document.dispatch({{"op", "redo"}})["scene_update"] == "logic", op + " redo is logic-only too");
    check(editor::layer_text(layer) == after, op + " must redo to identical text");
    return result;
  };
  auto refused = [&](const Json& request, const std::string& label) {
    const auto before = editor::layer_text(layer);
    rejects([&] { document.dispatch(request); }, label);
    check(editor::layer_text(layer) == before, label + ": a refused edit leaves the layer as it was");
  };
  const std::string anchor = "/RootNode/meshes/mesh_0123456789ABCDEF";
  // Created from a selected capture instance: the graph goes under its draw call's root.
  const auto graph = step({{"op", "logic_create"}, {"parent", "/RootNode/instances/inst_0123456789ABCDEF_0"}})["graph"].get<std::string>();
  check(graph == anchor + "/LogicGraph", "Graph path " + graph);
  check(document.describe()["logic_graphs"] == Json::array({graph}), "A graph is listed once, not again under each instance");
  auto add = [&](const std::string& type, Json position = {0, 0}) {
    return step({{"op", "logic_add_node"}, {"graph", graph}, {"type", "lightspeed.trex.logic." + type}, {"position", position}})["node"].get<std::string>();
  };
  const auto camera = add("Camera");
  const auto proximity = add("MeshProximity", {300, 0});
  const auto action = add("RtxOptionLayerAction", {600, 0});
  check(camera == "camera" && proximity == "mesh_proximity" && action == "rtx_option_layer_action", "Node names follow the component");
  auto set = [&](const std::string& node, const std::string& port, const Json& value) {
    return step({{"op", "logic_set_value"}, {"graph", graph}, {"node", node}, {"port", port}, {"value", value}});
  };
  auto wire = [&](const std::string& node, const std::string& port, const std::string& source, const std::string& source_port) {
    return step({{"op", "logic_connect"}, {"graph", graph}, {"node", node}, {"port", port}, {"source", source}, {"source_port", source_port}});
  };
  set(proximity, "inputs:target", anchor + "/mesh");
  set(proximity, "inputs:easingType", "Cubic");
  set(action, "inputs:configPath", "configs/a.conf");
  wire(proximity, "inputs:worldPosition", camera, "outputs:position");
  wire(action, "inputs:blendStrength", proximity, "outputs:activationStrength");
  auto stage = document.stage();
  auto node = [&](const std::string& name) { return stage->GetPrimAtPath(SdfPath(graph + "/" + name)); };
  SdfPathVector sources;
  node(proximity).GetAttribute(TfToken("inputs:worldPosition")).GetConnections(&sources);
  check(sources == SdfPathVector{SdfPath(graph + "/camera.outputs:position")}, "A wire is an attribute connection");
  const auto validated = document.dispatch({{"op", "logic_validate"}, {"graph", graph}});
  for (const auto& problem : validated["problems"])
    check(problem["severity"] != "error", "The built graph loads: " + problem.dump());

  // Flexible inputs: numbers as token text, as RTX Remix Toolkit writes them; a
  // bool, which the runtime would read from text as a number, as a typed value.
  const auto sum = add("Add", {300, 200});
  set(sum, "inputs:a", 1.5);
  TfToken token;
  node(sum).GetAttribute(TfToken("inputs:a")).Get(&token);
  check(token == TfToken("1.5"), "A number on a flexible input is token text: " + token.GetString());
  refused({{"op", "logic_set_value"}, {"graph", graph}, {"node", sum}, {"port", "inputs:a"}, {"value", true}}, "Add takes no bool");
  const auto select = add("Select", {300, 400});
  set(select, "inputs:inputA", true);
  check(node(select).GetAttribute(TfToken("inputs:inputA")).GetTypeName() == SdfValueTypeNames->Bool, "A bool on Any is written as a bool");

  // Edits the runtime could not read.
  refused({{"op", "logic_set_value"}, {"graph", graph}, {"node", proximity}, {"port", "inputs:easingType"}, {"value", "Wobbly"}}, "Not a choice");
  refused({{"op", "logic_set_value"}, {"graph", graph}, {"node", proximity}, {"port", "inputs:target"}, {"value", "/RootNode/Looks"}}, "A target outside the replacement");
  refused({{"op", "logic_set_value"}, {"graph", graph}, {"node", camera}, {"port", "outputs:position"}, {"value", {1, 2, 3}}}, "Outputs are computed");
  refused({{"op", "logic_add_node"}, {"graph", graph}, {"type", "lightspeed.trex.logic.Wobble"}}, "Unknown component");
  const auto toggle = add("Toggle", {0, 400});
  refused({{"op", "logic_connect"}, {"graph", graph}, {"node", proximity}, {"port", "inputs:inactiveDistance"}, {"source", toggle}, {"source_port", "outputs:isOn"}},
          "A bool cannot feed a float");
  const auto second = add("Add", {600, 200});
  wire(second, "inputs:a", sum, "outputs:sum");
  refused({{"op", "logic_connect"}, {"graph", graph}, {"node", sum}, {"port", "inputs:b"}, {"source", second}, {"source_port", "outputs:sum"}}, "A loop");

  // Layout: moves and frames.
  step({{"op", "logic_move"}, {"graph", graph}, {"positions", {{camera, {10, 20}}}}});
  const auto frame = step({{"op", "logic_frame"}, {"graph", graph}, {"name", "Inputs"}, {"position", {-20, -20}}, {"size", {400, 300}},
    {"color", {0.2, 0.3, 0.4}}, {"description", "Where the camera is"}})["node"].get<std::string>();
  check(node(frame).GetTypeName() == TfToken("Backdrop"), "Frames are Backdrop prims");

  // Copies keep the wires between the copied nodes.
  const auto copies = step({{"op", "logic_duplicate"}, {"graph", graph}, {"nodes", {camera, proximity}}})["nodes"];
  check(copies == Json::array({"camera_01", "mesh_proximity_01"}), "Duplicates: " + copies.dump());
  sources.clear();
  node("mesh_proximity_01").GetAttribute(TfToken("inputs:worldPosition")).GetConnections(&sources);
  check(sources == SdfPathVector{SdfPath(graph + "/camera_01.outputs:position")}, "A duplicate reads the duplicated source");
  const auto clipboard = document.dispatch({{"op", "logic_copy"}, {"graph", graph}, {"nodes", {action, frame}}});
  step({{"op", "logic_paste"}, {"graph", graph}, {"clipboard", clipboard}, {"offset", {0, 500}}});

  step({{"op", "logic_disconnect"}, {"graph", graph}, {"node", action}, {"port", "inputs:blendStrength"}});
  step({{"op", "logic_remove_nodes"}, {"graph", graph}, {"nodes", {camera}}});
  sources.clear();
  node(proximity).GetAttribute(TfToken("inputs:worldPosition")).GetConnections(&sources);
  check(!node(camera) && sources.empty(), "Removing a node removes the wires from it");
  step({{"op", "logic_delete"}, {"graph", graph}});
  check(document.describe()["logic_graphs"].empty(), "The graph is gone");
}

// Wires and targets follow a subtree moved in a layer.
void path_rewrite() {
  auto layer = SdfLayer::CreateAnonymous(".usda");
  check(layer->ImportFromString(R"(#usda 1.0
def Xform "A"
{
    def OmniGraph "G"
    {
        def OmniGraphNode "n"
        {
            custom float outputs:x
            custom rel inputs:target = [</A/mesh>, </A/G/m.inputs:value>]
        }
        def OmniGraphNode "m"
        {
            custom float inputs:value
            prepend float inputs:value.connect = </A/G/n.outputs:x>
        }
    }
}
)"), "Rewrite fixture");
  check(SdfCopySpec(layer, SdfPath("/A"), layer, SdfPath("/B")), "Copy");
  logic::rewrite_paths(layer, "/B", "/A");
  const auto connections = layer->GetAttributeAtPath(SdfPath("/B/G/m.inputs:value"))->GetConnectionPathList().GetAddedOrExplicitItems();
  check(connections == SdfPathVector{SdfPath("/B/G/n.outputs:x")}, "Connections follow the copy");
  const auto targets = layer->GetRelationshipAtPath(SdfPath("/B/G/n.inputs:target"))->GetTargetPathList().GetAddedOrExplicitItems();
  check(targets == SdfPathVector{SdfPath("/B/mesh"), SdfPath("/B/G/m.inputs:value")}, "Targets follow the copy");
  const auto kept = layer->GetAttributeAtPath(SdfPath("/A/G/m.inputs:value"))->GetConnectionPathList().GetAddedOrExplicitItems();
  check(kept == SdfPathVector{SdfPath("/A/G/n.outputs:x")}, "The original keeps its own wires");
}

// Gate L3: each parser rule, read from USD, reports what the parser would log.
void rules() {
  const auto catalogue = logic::Catalogue::from_folder(CATALOGUE_DIR);
  auto stage = UsdStage::Open((fs::path(FIXTURE_DIR) / "logic/rules.usda").string());
  check(bool(stage), "Open rules.usda");
  std::ifstream input(fs::path(FIXTURE_DIR) / "logic/rules.json");
  const auto expected = Json::parse(input)["graphs"];
  const auto listed = logic::graph_paths(stage);
  check(listed.size() == expected.size(), "Every rules graph is found: " + std::to_string(listed.size()));
  for (auto it = expected.begin(); it != expected.end(); ++it) {
    const auto analysis = logic::analyze(logic::read_graph(stage->GetPrimAtPath(SdfPath(it.key()))), catalogue);
    if (it.value().empty()) {
      for (const auto& problem : analysis.problems)
        check(problem.severity == "note", it.key() + " must be clean: " + problem.json().dump());
      continue;
    }
    for (const auto& pair : it.value()) {
      const auto code = pair[0].get<std::string>(), node = pair[1].get<std::string>();
      check(std::any_of(analysis.problems.begin(), analysis.problems.end(), [&](const logic::Problem& p) { return p.code == code && (node.empty() || p.node == node); }),
            it.key() + " must report " + code + (node.empty() ? "" : " on " + node));
    }
  }
}
}

int main() {
  const auto root = fs::temp_directory_path() / ("remix-logic-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(root);
  int status = 0;
  for (const auto& [name, section] : std::vector<std::pair<const char*, std::function<void()>>>{
         {"round trip, CRLF", [&] { round_trip(root, "RemixLogicExamples", true); }},
         {"round trip, LF", [&] { round_trip(root, "RemixLogicExamples-lf", false); }},
         {"line ends", [&] { line_ends(root); }}, {"operations", [&] { operations(root); }},
         {"path rewrite", path_rewrite}, {"rules", rules}}) {
    try { section(); } catch (const std::exception& error) { failures.push_back(std::string(name) + ": " + error.what()); }
  }
  for (const auto& failure : failures) std::cerr << failure << "\n";
  if (failures.empty()) std::cout << "logic tests passed\n";
  else status = 1;
  std::error_code ignored;
  if (status == 0) fs::remove_all(root, ignored);
  return status;
}
