// Remix Logic without USD (native/logic_model.h): the catalogue read from the
// .ogn files, and the validator against the runtime parser's rules (gate L3 of
// the Remix Logic plan). Each case names the parser behaviour it predicts.
#include "logic_model.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace editor::logic;
namespace {
void check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
const std::string anchor = "/RootNode/meshes/mesh_0123456789ABCDEF";
const std::string graph_path = anchor + "/Graph";

struct Builder {
  Graph graph;
  Builder(const std::string& path = graph_path, const std::string& root = anchor) { graph.path = path; graph.anchor = root; }
  Node& node(const std::string& name, const std::string& type, std::optional<int> version = 1) {
    Node node;
    node.name = name; node.path = graph.path + "/" + name;
    node.has_type = true; node.type = "lightspeed.trex.logic." + type; node.version = version;
    graph.nodes.push_back(node);
    return graph.nodes.back();
  }
  static Property& value(Node& node, const std::string& name, const std::string& usd_type, Json value = Json()) {
    auto& property = node.properties[name];
    property.name = name; property.usd_type = usd_type;
    property.has_value = !value.is_null(); property.value = value;
    return property;
  }
  Property& wire(Node& node, const std::string& name, const std::string& usd_type, const std::string& source, bool exists = true) {
    auto& property = value(node, name, usd_type);
    property.connections.push_back({graph.path + "/" + source, exists, "OmniGraphNode"});
    return property;
  }
  static Property& target(Node& node, const std::string& name, std::vector<Connection> targets) {
    auto& property = node.properties[name];
    property.name = name; property.relationship = true; property.connections = std::move(targets);
    return property;
  }
};
std::vector<std::string> codes(const Analysis& analysis, const char* severity = nullptr) {
  std::vector<std::string> result;
  for (const auto& p : analysis.problems) if (!severity || p.severity == severity) result.push_back(p.code);
  std::sort(result.begin(), result.end());
  return result;
}
// Whether the validator reports nothing about a node.
bool clean(const Analysis& analysis, const std::string& node) {
  return std::none_of(analysis.problems.begin(), analysis.problems.end(), [&](const Problem& p) { return p.node == node; });
}
bool has(const Analysis& analysis, const std::string& code, const std::string& node = "") {
  return std::any_of(analysis.problems.begin(), analysis.problems.end(), [&](const Problem& p) { return p.code == code && (node.empty() || p.node == node); });
}
}

int main() {
  try {
    const auto catalogue = Catalogue::from_folder(CATALOGUE_DIR);
    check(catalogue.size() == 80, "The Remix Plus catalogue has 80 components, not " + std::to_string(catalogue.size()));
    {
      const auto* constant = catalogue.find("lightspeed.trex.logic.ConstFloat");
      check(constant && constant->find("inputs:value") && constant->find("inputs:value")->output_only &&
            constant->find("inputs:value")->kind() == Kind::Float, "A Constant's value is an input other nodes read");
      const auto* proximity = catalogue.find("lightspeed.trex.logic.MeshProximity");
      const auto* target = proximity->find("inputs:target");
      check(target->kind() == Kind::Prim && target->prim_types == std::vector<std::string>{"UsdGeomMesh"}, "Prim targets and their filter");
      check(proximity->find("inputs:easingType")->kind() == Kind::Enum && proximity->find("inputs:easingType")->allowed_tokens.size() == 9, "Enum tokens");
      const auto* add = catalogue.find("lightspeed.trex.logic.Add");
      check(add->find("inputs:a")->flexible && add->find("inputs:a")->accepts(Kind::Float3) && !add->find("inputs:a")->accepts(Kind::Bool), "Flexible numbers");
      check(catalogue.find("lightspeed.trex.logic.Select")->find("inputs:inputA")->accepts(Kind::Bool), "Any takes every concrete type");
      check(catalogue.find("lightspeed.trex.logic.RtxOptionLayerAction")->find("inputs:configPath")->kind() == Kind::AssetPath, "Asset path tokens");
      check(catalogue.find("lightspeed.trex.logic.ConstHash")->find("inputs:value")->kind() == Kind::Hash, "Hash tokens");
      check(catalogue.find("lightspeed.trex.logic.RtxOptionLayerAction")->node_name() == "rtx_option_layer_action" &&
            catalogue.find("lightspeed.trex.logic.ConstFloat2")->node_name() == "const_float2", "Node names in snake case");
      check(catalogue.find("lightspeed.trex.logic.GameValueReadNumber") != nullptr, "Remix Plus's game value reads are in dev's catalogue");
      for (const auto* type : {"RtxOptionWriteBool", "RtxOptionWriteNumber", "RtxOptionWriteVector2", "RtxOptionWriteVector3", "RtxOptionWriteColor3",
                               "RtxOptionWriteColor4", "GameValueReadString", "GameValueWriteBool", "GameValueWriteNumber", "GameValueWriteString"})
        check(catalogue.find(std::string("lightspeed.trex.logic.") + type) != nullptr, std::string("Remix Plus's ") + type + " is in the catalogue");
      check(catalogue.feature("optionWrites") == std::optional<bool>(true) && catalogue.options().size() > 1000 && catalogue.game_values().size() > 10,
            "The folder's remix-logic-catalogue.json adds features, options and game values");
      const auto json = catalogue.json();
      check(json["components"].size() == 80 && json["components"][0].contains("ports"), "Catalogue JSON");
      // A catalogue document in the planned remix-logic-catalogue.json shape.
      Json document{{"components", {{"lightspeed.trex.logic.Test", {{"version", 2}, {"uiName", "Test"}, {"categories", "Sense"},
        {"inputs", {{"x", {{"type", "float"}, {"default", 1.0}}}}}}}}}};
      const auto small = Catalogue::from_json(document);
      check(small.size() == 1 && small.find("lightspeed.trex.logic.Test")->version == 2, "Catalogue documents");
      check(Catalogue::from_json(document["components"]).size() == 1, "A bare .ogn document");
    }
    // The runtime's remix-logic-catalogue.json (trimmed from dxvk-remix dev-batch
    // src/ogn/remix-logic-catalogue.json): components as an array of
    // single-key objects, then meta.features, options and gameValues.
    {
      std::ifstream input(std::string(FIXTURE_DIR) + "/logic/remix-logic-catalogue-trimmed.json");
      const auto document = Json::parse(input);
      const auto runtime = Catalogue::from_json(document);
      check(runtime.size() == 7 && runtime.find("lightspeed.trex.logic.RtxOptionWriteNumber") &&
            !runtime.find("meta") && !runtime.find("lightspeed.trex.logic.meta"), "The array form gives one component per entry, and no bogus meta");
      check(runtime.find("lightspeed.trex.logic.Add")->find("inputs:a")->flexible, "Components of the array form are read in full");
      check(runtime.feature("optionWrites") == std::optional<bool>(true) && runtime.feature("globalGraphs") == std::optional<bool>(true) &&
            !runtime.feature("noSuchFeature"), "meta.features");
      check(runtime.options().size() == 8, "Options");
      const auto* writes = runtime.option("rtx.graph.enableOptionWrites");
      check(writes && writes->type == "bool" && writes->write_class == "refused" && !writes->write_reason.empty() && writes->default_value == "False",
            "An option's type, default, write class and reason");
      check(runtime.option("rtx.advanceTime")->write_class == "costly" && runtime.option("rtx.accel.tlasRefitMovedFraction")->blends, "Costly and blending options");
      check(!runtime.option("rtx.tonemap.tonemapOperator"), "Unknown options");
      check(runtime.game_values().size() == 13 && runtime.game_value("__sky.exposureBias")->type == "number" &&
            runtime.game_value("logic.door")->key == "logic.*" && runtime.game_value("anything")->key == "*", "Game values and their patterns");
      const auto json = runtime.json();
      check(json["features"]["gameValueWrites"] == true && json["options"].size() == 8 && json["options"][0].contains("write_class") &&
            json["game_values"].size() == 13, "The catalogue JSON the editor reads");
      // The object form of components with the runtime's other sections.
      Json object_form = document;
      object_form["components"] = Json::object();
      for (const auto& entry : document["components"]) object_form["components"].update(entry);
      const auto from_object = Catalogue::from_json(object_form);
      check(from_object.size() == 7 && from_object.options().size() == 8, "The object form of components");
      // Unknown shapes fail loudly instead of reading as one .ogn.
      auto throws = [](const Json& bad) { try { Catalogue::from_json(bad); } catch (const std::exception&) { return true; } return false; };
      check(throws(Json{{"meta", document["meta"]}, {"options", document["options"]}}), "A catalogue without components");
      check(throws(Json{{"components", "Add"}}) && throws(Json{{"components", Json::array({1})}}) &&
            throws(Json{{"components", Json::array({Json{{"a.B", Json::object()}, {"a.C", Json::object()}}})}}), "Malformed components");
      check(throws(Json{{"components", Json::array()}, {"options", Json::object()}}), "Malformed options");
      check(throws(Json::array()) && throws(Json{{"Add", {{"inputs", Json::object()}}}}) && throws(Json{{"lightspeed.trex.logic.X", 1}}), "Not a catalogue");
    }
    check(kind_from_token_text("(1, 2, 3)") == Kind::Float3 && kind_from_token_text("0x7EE8A758D19681A5") == Kind::Hash &&
          kind_from_token_text("0.5") == Kind::Float && kind_from_token_text("3") == Kind::Float && kind_from_token_text("ALT, F") == Kind::String,
          "Token text types as the parser infers them");
    check(kind_from_token_text("true") == Kind::Float, "The parser reads \"true\" as a number (it has an 'e')");
    check(hash_token(Json("7ee8a758d19681a5")) == std::optional<std::string>("0x7EE8A758D19681A5") && hash_token(Json(255)) == std::optional<std::string>("0x00000000000000FF") &&
          !hash_token(Json("0xZZ")) && !hash_token(Json("0x12345678901234567")), "Hash tokens");

    // Sample 1 of NVIDIA's RemixLogicExamples, as read from USD: loads clean.
    {
      Builder b;
      auto& camera = b.node("camera", "Camera");
      for (const auto* output : {"outputs:position", "outputs:forward"}) Builder::value(camera, output, "float3");
      auto& proximity = b.node("mesh_proximity", "MeshProximity");
      Builder::value(proximity, "inputs:easingType", "token", "Linear");
      Builder::value(proximity, "inputs:inactiveDistance", "float", 32.0);
      Builder::value(proximity, "inputs:fullActivationDistance", "float");
      Builder::target(proximity, "inputs:target", {{anchor + "/mesh", true, "Mesh"}});
      b.wire(proximity, "inputs:worldPosition", "float3", "camera.outputs:position");
      auto& action = b.node("rtx_option_layer_action", "RtxOptionLayerAction");
      Builder::value(action, "inputs:blendStrength", "float", 1.0).connections.push_back({graph_path + "/mesh_proximity.outputs:activationStrength", true, "OmniGraphNode"});
      Builder::value(action, "inputs:configPath", "token", "configs/white_mode.conf");
      Builder::value(action, "inputs:enabled", "bool", true);
      const auto analysis = analyze(b.graph, catalogue);
      check(codes(analysis).empty(), "Sample 1 has no problems");
      check(analysis.order.front() == "camera" && analysis.order.back() == "rtx_option_layer_action", "Sources run first");
      check(analysis.sources.at("rtx_option_layer_action").at("inputs:blendStrength") == graph_path + "/mesh_proximity.outputs:activationStrength",
            "A wire wins over the value under it");
      const auto json = describe(b.graph, catalogue);
      check(json["valid"] == true && json["nodes"].size() == 3 && json["nodes"][1]["label"] == "Mesh Proximity", "Describe");
    }
    // Flexible inputs: a wire from a Constant's value, token text, USD type.
    {
      Builder b;
      auto& one = b.node("constant_float", "ConstFloat");
      Builder::value(one, "inputs:value", "float", 1.0);
      auto& remap = b.node("remap", "Remap");
      b.wire(remap, "inputs:outputMax", "token", "constant_float.inputs:value");
      Builder::value(remap, "inputs:outputMin", "token", "0.0");
      Builder::value(remap, "inputs:value", "float", 0.5);
      auto& add = b.node("add", "Add");
      Builder::value(add, "inputs:a", "float3", Json::array({1, 2, 3}));
      b.wire(add, "inputs:b", "token", "remap.outputs:output");
      auto analysis = analyze(b.graph, catalogue);
      check(codes(analysis).empty(), "Wires from Constants, token text and typed values resolve");
      check(analysis.kinds["remap"]["outputs:output"] == Kind::Float && analysis.kinds["add"]["outputs:sum"] == Kind::Float3,
            "Flexible outputs follow their inputs, a number widened to the vector");
      Builder::value(b.graph.nodes[1], "inputs:outputMin", "token", "true");
      check(has(analyze(b.graph, catalogue), "bool_token", "remap"), "\"true\" on a flexible input is a number to the runtime");
      Builder::value(b.graph.nodes[1], "inputs:outputMin", "token");
      b.graph.nodes[1].properties.erase("inputs:outputMax");
      analysis = analyze(b.graph, catalogue);
      check(has(analysis, "unresolved_type", "remap") && analysis.kinds["remap"]["inputs:outputMin"] == Kind::Float3,
            "An empty token input: the runtime guesses float3");
      auto& vector2 = b.node("v2", "ConstFloat2");
      Builder::value(vector2, "inputs:value", "float2", Json::array({1, 2}));
      b.wire(b.graph.nodes[2], "inputs:a", "token", "v2.inputs:value");
      check(has(analyze(b.graph, catalogue), "type_conflict", "add"), "A float2 plus a float3: no form of Add");
    }
    // Load rules: type, version, unknown components, cycles.
    {
      Builder b;
      auto& untyped = b.node("untyped", "ConstFloat"); untyped.has_type = false;
      b.node("unknown", "NotAComponent");
      b.node("unversioned", "ConstFloat", std::nullopt);
      b.node("newer", "ConstFloat", 2);
      b.node("older", "ConstFloat", 0);
      auto& reader = b.node("reader", "Floor");
      b.wire(reader, "inputs:input", "float", "unknown.outputs:value");
      const auto analysis = analyze(b.graph, catalogue);
      check(has(analysis, "no_type", "untyped") && has(analysis, "unknown_type", "unknown") && has(analysis, "no_version", "unversioned") &&
            has(analysis, "newer_version", "newer") && has(analysis, "older_version", "older"), "Nodes the runtime skips, or warns about");
      check(analysis.loaded == std::set<std::string>{"older", "reader"}, "Only valid nodes load");
      check(has(analysis, "source_not_loaded", "reader"), "A wire from a skipped node");
    }
    {
      Builder b;
      for (const auto* name : {"a", "b", "c"}) b.node(name, "Floor");
      b.wire(b.graph.nodes[0], "inputs:input", "float", "c.outputs:result");
      b.wire(b.graph.nodes[1], "inputs:input", "float", "a.outputs:result");
      b.wire(b.graph.nodes[2], "inputs:input", "float", "b.outputs:result");
      auto& d = b.node("d", "Floor");
      b.wire(d, "inputs:input", "float", "c.outputs:result");
      const auto analysis = analyze(b.graph, catalogue);
      check(codes(analysis, "error") == std::vector<std::string>{"cycle", "cycle", "cycle", "source_not_loaded"}, "A cycle drops its nodes");
      check(!analysis.loaded.count("a") && analysis.loaded.count("d") && has(analysis, "source_not_loaded", "d"),
            "A node reading the cycle still loads, without that wire");
      auto& e = b.node("e", "ConstFloat");
      b.wire(b.graph.nodes[0], "inputs:input", "float", "e.inputs:value");  // a now reads e instead of c: no cycle
      check(codes(analyze(b.graph, catalogue), "error").empty(), "Breaking one wire loads every node");
      (void)e;
      Builder loop;
      auto& source = loop.node("source", "ConstFloat"); Builder::value(source, "inputs:value", "float", 1.0);
      auto& x = loop.node("x", "Add");
      loop.wire(x, "inputs:a", "token", "source.inputs:value");
      loop.wire(x, "inputs:b", "token", "y.outputs:sum");
      auto& y = loop.node("y", "Add");
      loop.wire(y, "inputs:a", "token", "x.outputs:sum");
      const auto fed = analyze(loop.graph, catalogue);
      check(!fed.loaded.count("source") && has(fed, "cycle", "source"), "A node a cycle reads is dropped with it");
    }
    // Wires: last existing connection wins, mismatched types are dropped.
    {
      Builder b;
      auto& on = b.node("on", "ConstBool"); Builder::value(on, "inputs:value", "bool", true);
      auto& number = b.node("number", "ConstFloat"); Builder::value(number, "inputs:value", "float", 2.0);
      auto& floor = b.node("floor", "Floor");
      auto& value = b.wire(floor, "inputs:input", "float", "number.inputs:value");
      value.connections.push_back({graph_path + "/gone.outputs:x", false, ""});
      auto analysis = analyze(b.graph, catalogue);
      check(codes(analysis).empty() && analysis.sources["floor"]["inputs:input"] == graph_path + "/number.inputs:value",
            "The last connection whose prim exists wins");
      value.connections = {{graph_path + "/gone.outputs:x", false, ""}};
      check(has(analyze(b.graph, catalogue), "dangling_connection", "floor"), "A wire to nothing: the input's value is used");
      value.connections = {{graph_path + "/on.inputs:value", true, "OmniGraphNode"}};
      check(has(analyze(b.graph, catalogue), "type_mismatch", "floor"), "A bool into a float: the runtime ignores the wire");
      value.connections = {{graph_path + "/number.outputs:nothing", true, "OmniGraphNode"}};
      check(has(analyze(b.graph, catalogue), "source_missing", "floor"), "A wire to a property the node does not have");
      auto& camera = b.node("camera", "Camera");
      Builder::value(camera, "inputs:unused", "float", 1.0);
      check(has(analyze(b.graph, catalogue), "unknown_property", "camera"), "Properties outside the schema are noted and kept");
    }
    // Values the runtime cannot read.
    {
      Builder b;
      auto& proximity = b.node("p", "MeshProximity");
      Builder::target(proximity, "inputs:target", {{anchor + "/mesh", true, "Mesh"}});
      Builder::value(proximity, "inputs:inactiveDistance", "double", 3.0);
      Builder::value(proximity, "inputs:easingType", "token", "Wobbly");
      auto& hash = b.node("h", "ConstHash"); Builder::value(hash, "inputs:value", "token", "123");
      const auto analysis = analyze(b.graph, catalogue);
      check(has(analysis, "value_type", "p") && has(analysis, "bad_enum", "p") && has(analysis, "bad_hash", "h"), "Unreadable values");
    }
    // Prim targets: inside the replacement, two targets mean a wire.
    {
      Builder b;
      auto& outside = b.node("outside", "ReadTransform");
      Builder::target(outside, "inputs:target", {{"/RootNode/meshes/mesh_FFFFFFFFFFFFFFFF/mesh", true, "Mesh"}});
      auto& empty = b.node("empty", "ReadTransform");
      Builder::target(empty, "inputs:target", {});
      auto& light = b.node("light", "MeshProximity");
      Builder::target(light, "inputs:target", {{anchor + "/SphereLight", true, "SphereLight"}});
      auto& prim = b.node("prim", "ConstPrim");
      Builder::target(prim, "inputs:value", {{anchor + "/mesh", true, "Mesh"}});
      auto& wired = b.node("wired", "ReadTransform");
      Builder::target(wired, "inputs:target", {{anchor + "/mesh", true, "Mesh"}, {graph_path + "/prim.inputs:value", true, "OmniGraphNode"}});
      auto& three = b.node("three", "ReadTransform");
      Builder::target(three, "inputs:target", {{anchor, true, "Xform"}, {anchor + "/mesh", true, "Mesh"}, {graph_path + "/prim.inputs:value", true, ""}});
      const auto analysis = analyze(b.graph, catalogue);
      check(has(analysis, "prim_outside", "outside") && has(analysis, "no_target", "empty") && has(analysis, "prim_type", "light") &&
            has(analysis, "prim_targets", "three"), "Prim target rules");
      check(!has(analysis, "", "prim") && analysis.sources.at("wired").at("inputs:target") == graph_path + "/prim.inputs:value", "A wired prim target");
    }
    // Where a graph sits.
    {
      Builder loose("/RootNode/StudioAssets/Graph", "");
      check(has(analyze(loose.graph, catalogue), "not_attached"), "A graph outside a replacement never runs");
      Builder global("/RootNode/logic/DayNight", "");
      global.graph.global = true;
      auto& transform = global.node("t", "ReadTransform");
      Builder::target(transform, "inputs:target", {{"/RootNode/meshes/mesh_0123456789ABCDEF/mesh", true, "Mesh"}});
      const auto analysis = analyze(global.graph, catalogue);
      check(has(analysis, "global_graph") && has(analysis, "prim_outside", "t") && !has(analysis, "not_attached"), "Global graphs: no prim targets");
      Builder instanced;
      instanced.graph.point_instancer = anchor + "/instancer";
      check(has(analyze(instanced.graph, catalogue), "point_instancer"), "No graphs in a PointInstancer");
    }
    // Option writes and game values against the catalogue's options and keys.
    {
      Builder b;
      auto option_write = [&](const std::string& name, const std::string& type, const std::string& option) -> Node& {
        auto& node = b.node(name, type);
        Builder::value(node, "inputs:optionName", "token", option);
        return node;
      };
      option_write("refused", "RtxOptionWriteBool", "rtx.graph.enableOptionWrites");
      option_write("wrong_type", "RtxOptionWriteNumber", "rtx.advanceTime");
      option_write("costly", "RtxOptionWriteBool", "rtx.advanceTime");
      option_write("unknown", "RtxOptionWriteNumber", "rtx.tonemap.tonemapOperator");
      option_write("fine", "RtxOptionWriteNumber", "rtx.accel.tlasRefitMovedFraction");
      option_write("fine_int", "RtxOptionWriteNumber", "rtx.accel.clusterYoungFrames");
      option_write("unnamed", "RtxOptionWriteColor3", "");
      option_write("read_unknown", "RtxOptionReadNumber", "rtx.noSuchOption");
      auto& name = b.node("name", "ConstString");
      Builder::value(name, "inputs:value", "token", "rtx.graph.enableGlobalGraphs");
      b.wire(option_write("wired", "RtxOptionWriteBool", ""), "inputs:optionName", "token", "name.inputs:value");
      auto game_value = [&](const std::string& node_name, const std::string& type, const std::string& key) {
        Builder::value(b.node(node_name, type), "inputs:key", "token", key);
      };
      game_value("sky_text", "GameValueReadNumber", "__sky.settings");
      game_value("sky_bias", "GameValueReadNumber", "__sky.exposureBias");
      game_value("sky_typo", "GameValueReadNumber", "__sky.exposureBais");
      game_value("plugin_key", "GameValueReadBool", "door.open");
      game_value("shared", "GameValueWriteString", "logic.door");
      const auto analysis = analyze(b.graph, catalogue);
      check(has(analysis, "option_refused", "refused") && has(analysis, "option_type", "wrong_type") && has(analysis, "option_costly", "costly") &&
            has(analysis, "unknown_option", "unknown") && has(analysis, "no_option_name", "unnamed") && has(analysis, "unknown_option", "read_unknown"),
            "Refused, mistyped, costly, unknown and unnamed option writes");
      check(clean(analysis, "fine") && clean(analysis, "fine_int") && clean(analysis, "wired"), "Writable options, and wired names, pass");
      check(has(analysis, "option_writes_switch"), "A graph that writes options notes rtx.graph.enableOptionWrites");
      check(has(analysis, "game_value_type", "sky_text") && clean(analysis, "sky_bias") && has(analysis, "unknown_game_value", "sky_typo") &&
            has(analysis, "unknown_game_value", "plugin_key") && clean(analysis, "shared"), "Game value keys and their types");
      for (const auto& p : analysis.problems) {
        if (p.node == "sky_typo") check(p.severity == "warning", "A misspelt runtime key is a warning");
        if (p.node == "plugin_key") check(p.severity == "note", "A key only a plugin knows is a note");
        if (p.node == "refused" || p.node == "unknown") check(p.severity == "error", "A refused write is an error");
      }
      // A catalogue of .ogn files alone has no options: nothing to check against.
      Catalogue bare;
      Json bare_schema;
      bare_schema["lightspeed.trex.logic.RtxOptionWriteBool"] = {{"version", 1}, {"inputs", {{"optionName", {{"type", "token"}}}}}};
      bare.add_ogn(bare_schema);
      Builder c;
      Builder::value(c.node("x", "RtxOptionWriteBool"), "inputs:optionName", "token", "rtx.noSuchOption");
      check(!has(analyze(c.graph, bare), "unknown_option", "x"), "No options, no option checks");
    }
    {
      Builder global("/RootNode/logic/Day", "");
      global.graph.global = true;
      for (const auto& p : analyze(global.graph, catalogue).problems)
        if (p.code == "global_graph") check(p.message.find("rtx.graph.enableGlobalGraphs") != std::string::npos, "The global graph note names its switch");
    }
    std::cout << "Remix Logic catalogue and validator agree with the runtime parser's rules\n";
    return 0;
  } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
