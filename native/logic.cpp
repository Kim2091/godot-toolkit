#include "logic.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec2i.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/vt/array.h>
#include <pxr/usd/sdf/attributeSpec.h>
#include <pxr/usd/sdf/namespaceEdit.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/relationshipSpec.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/pointInstancer.h>

PXR_NAMESPACE_USING_DIRECTIVE
namespace editor::logic {
namespace {
const TfToken node_type_name("node:type"), node_version_name("node:typeVersion"), position_name("ui:nodegraph:node:pos"),
  expansion_name("ui:nodegraph:node:expansionState"), size_name("ui:nodegraph:node:size"),
  color_name("ui:nodegraph:node:displayColor"), description_name("ui:description"), graph_type("OmniGraph"),
  node_type("OmniGraphNode"), backdrop_type("Backdrop"), node_api("NodeGraphNodeAPI");

Json value_json(const VtValue& v) {
  if (v.IsHolding<bool>()) return v.Get<bool>();
  if (v.IsHolding<int>()) return v.Get<int>();
  if (v.IsHolding<unsigned int>()) return v.Get<unsigned int>();
  if (v.IsHolding<uint64_t>()) return v.Get<uint64_t>();
  if (v.IsHolding<float>()) return v.Get<float>();
  if (v.IsHolding<double>()) return v.Get<double>();
  if (v.IsHolding<TfToken>()) return v.Get<TfToken>().GetString();
  if (v.IsHolding<std::string>()) return v.Get<std::string>();
  if (v.IsHolding<SdfAssetPath>()) return v.Get<SdfAssetPath>().GetAssetPath();
  if (v.IsHolding<GfVec2f>()) { auto x = v.Get<GfVec2f>(); return {x[0], x[1]}; }
  if (v.IsHolding<GfVec3f>()) { auto x = v.Get<GfVec3f>(); return {x[0], x[1], x[2]}; }
  if (v.IsHolding<GfVec4f>()) { auto x = v.Get<GfVec4f>(); return {x[0], x[1], x[2], x[3]}; }
  if (v.IsHolding<GfVec2d>()) { auto x = v.Get<GfVec2d>(); return {x[0], x[1]}; }
  if (v.IsHolding<GfVec3d>()) { auto x = v.Get<GfVec3d>(); return {x[0], x[1], x[2]}; }
  if (v.IsHolding<GfVec4d>()) { auto x = v.Get<GfVec4d>(); return {x[0], x[1], x[2], x[3]}; }
  if (v.IsHolding<GfVec2i>()) { auto x = v.Get<GfVec2i>(); return {x[0], x[1]}; }
  return nullptr;
}
std::optional<std::pair<double, double>> pair_of(const UsdAttribute& attr) {
  VtValue value;
  if (!attr || !attr.Get(&value)) return std::nullopt;
  const auto json = value_json(value);
  if (!json.is_array() || json.size() != 2) return std::nullopt;
  return std::pair{json[0].get<double>(), json[1].get<double>()};
}
SdfValueTypeName value_type(const std::string& name) {
  const auto type = SdfSchema::GetInstance().FindType(name);
  if (!type) throw std::runtime_error("Unknown USD value type " + name);
  return type;
}
SdfLayerHandle edit_layer(const UsdStageRefPtr& stage) { return stage->GetEditTarget().GetLayer(); }
// A def prim spec of a type, under overrides of its ancestors: unlike
// UsdStage::DefinePrim, it does not turn a mod's `over "mesh_<hash>"` into a def.
UsdPrim define(const UsdStageRefPtr& stage, const SdfPath& path, const TfToken& type) {
  auto spec = SdfCreatePrimInLayer(edit_layer(stage), path);
  if (!spec) throw std::runtime_error("Could not create " + path.GetString());
  spec->SetSpecifier(SdfSpecifierDef);
  spec->SetTypeName(type.GetString());
  return stage->GetPrimAtPath(path);
}
std::string unique_name(const UsdStageRefPtr& stage, const SdfPath& parent, const std::string& stem) {
  auto base = TfMakeValidIdentifier(stem.empty() ? std::string("node") : stem);
  if (!stage->GetPrimAtPath(parent.AppendChild(TfToken(base)))) return base;
  for (int i = 1;; ++i) {
    std::ostringstream name;
    name << base << '_' << std::setw(2) << std::setfill('0') << i;
    if (!stage->GetPrimAtPath(parent.AppendChild(TfToken(name.str())))) return name.str();
  }
}
UsdPrim graph_prim(const UsdStageRefPtr& stage, const std::string& path) {
  if (path.empty() || !SdfPath::IsValidPathString(path)) throw std::runtime_error("Choose a logic graph");
  auto prim = stage->GetPrimAtPath(SdfPath(path));
  if (!prim || !prim.IsActive() || prim.GetTypeName() != graph_type) throw std::runtime_error("No logic graph at " + path);
  return prim;
}
UsdPrim child_prim(const UsdPrim& graph, const std::string& name, const TfToken& type) {
  if (name.empty() || !SdfPath::IsValidIdentifier(name)) throw std::runtime_error("Not a node name: " + name);
  auto prim = graph.GetChild(TfToken(name));
  if (!prim || !prim.IsActive() || prim.GetTypeName() != type) throw std::runtime_error("No " + std::string(type == node_type ? "node" : "frame") + " " + name + " in " + graph.GetName().GetString());
  return prim;
}
std::string type_of(const UsdPrim& node) {
  TfToken type;
  if (auto attr = node.GetAttribute(node_type_name)) attr.Get(&type);
  return type.GetString();
}
const Component& component_of(const Catalogue& catalogue, const UsdPrim& node) {
  const auto type = type_of(node);
  const auto* component = catalogue.find(type);
  if (!component) throw std::runtime_error(node.GetName().GetString() + " is a " + (type.empty() ? std::string("node without a type") : type) +
                                           ", which the catalogue does not describe: it is kept as it is but cannot be edited.");
  return *component;
}
const Port& port_of(const Component& component, const std::string& name) {
  const auto* port = component.find(name);
  if (!port) throw std::runtime_error(component.ui_name + " has no " + name);
  return *port;
}
bool prim_port(const Port& port) { return !port.flexible && port.kinds[0] == Kind::Prim; }
// Declares a port as RTX Remix Toolkit does: a custom attribute without a value
// (flexible ones as tokens), enum choices as allowedTokens, prim targets as a
// relationship marked as a target.
void declare(const UsdPrim& node, const Port& port) {
  const TfToken name(port.usd_name());
  if (prim_port(port)) {
    if (node.GetRelationship(name)) return;
    auto rel = node.CreateRelationship(name, true);
    rel.SetCustomDataByKey(TfToken("omni:graph:relType"), VtValue(std::string("target")));
    return;
  }
  if (node.GetAttribute(name)) return;
  auto attr = node.CreateAttribute(name, value_type(port.flexible ? "token" : usd_type_for(port.kind())), true);
  if (!port.allowed_tokens.empty()) {
    VtTokenArray tokens;
    for (const auto& token : port.allowed_tokens) tokens.push_back(TfToken(token));
    attr.SetMetadata(SdfFieldKeys->AllowedTokens, tokens);
  }
}
// A value as a USD value of a type name.
VtValue usd_value(const std::string& type, const Json& value) {
  auto numbers = [&](size_t count) {
    if (!value.is_array() || value.size() != count) throw std::runtime_error("Expected " + std::to_string(count) + " numbers");
    std::vector<float> result;
    for (const auto& v : value) result.push_back(v.get<float>());
    return result;
  };
  if (type == "bool") return VtValue(value.is_boolean() ? value.get<bool>() : value.get<double>() != 0);
  if (type == "float") return VtValue(value.get<float>());
  if (type == "double") return VtValue(value.get<double>());
  if (type == "int") return VtValue(value.get<int>());
  if (type == "uint") return VtValue(value.get<unsigned int>());
  if (type == "uint64") return VtValue(value.get<uint64_t>());
  if (type == "float2") { auto v = numbers(2); return VtValue(GfVec2f(v[0], v[1])); }
  if (type == "float3" || type == "color3f" || type == "normal3f" || type == "vector3f" || type == "point3f") { auto v = numbers(3); return VtValue(GfVec3f(v[0], v[1], v[2])); }
  if (type == "float4" || type == "color4f") { auto v = numbers(4); return VtValue(GfVec4f(v[0], v[1], v[2], v[3])); }
  if (type == "double2") { auto v = numbers(2); return VtValue(GfVec2d(v[0], v[1])); }
  if (type == "double3") { auto v = numbers(3); return VtValue(GfVec3d(v[0], v[1], v[2])); }
  if (type == "int2") { auto v = numbers(2); return VtValue(GfVec2i(int(v[0]), int(v[1]))); }
  if (type == "token") return VtValue(TfToken(value.get<std::string>()));
  if (type == "string") return VtValue(value.get<std::string>());
  if (type == "asset") return VtValue(SdfAssetPath(value.get<std::string>()));
  throw std::runtime_error("Cannot write a " + type + " value");
}
std::string number_text(double v) {
  std::ostringstream text;
  text << std::setprecision(9) << v;
  return text.str();
}
// A literal as the token text the parser reads (GraphUsdParser::inferTypeFromTokenString).
std::string token_text(const Json& value) {
  if (value.is_string()) return value.get<std::string>();
  if (value.is_number()) return number_text(value.get<double>());
  if (value.is_array()) {
    std::string text = "(";
    for (size_t i = 0; i < value.size(); ++i) text += (i ? ", " : "") + number_text(value[i].get<double>());
    return text + ")";
  }
  throw std::runtime_error("A bool cannot be stored as token text: the runtime would read \"true\" as a number");
}
// The kind a literal gives a flexible input.
Kind literal_kind(const Port& port, const Json& value) {
  Kind kind = Kind::Unknown;
  if (value.is_boolean()) kind = Kind::Bool;
  else if (value.is_number()) kind = Kind::Float;
  else if (value.is_array() && value.size() >= 2 && value.size() <= 4 && std::all_of(value.begin(), value.end(), [](const Json& v) { return v.is_number(); }))
    kind = value.size() == 2 ? Kind::Float2 : value.size() == 3 ? Kind::Float3 : Kind::Float4;
  else if (value.is_string()) kind = Kind::String;
  if (kind == Kind::Unknown || !port.accepts(kind)) throw std::runtime_error(port.ui_name + " does not take this value");
  return kind;
}
// Checks a literal against a kind and the port's limits; returns it as written.
Json checked_value(const Port& port, Kind kind, const Json& value, const SdfLayerHandle& layer) {
  auto finite_number = [&](const Json& v) {
    if (!v.is_number() || !std::isfinite(v.get<double>())) throw std::runtime_error(port.ui_name + " takes numbers");
    const auto x = v.get<double>();
    if (port.limits.contains("hardMin") && x < port.limits["hardMin"].get<double>())
      throw std::runtime_error(port.ui_name + " is at least " + number_text(port.limits["hardMin"].get<double>()));
    if (port.limits.contains("hardMax") && x > port.limits["hardMax"].get<double>())
      throw std::runtime_error(port.ui_name + " is at most " + number_text(port.limits["hardMax"].get<double>()));
  };
  switch (kind) {
  case Kind::Bool:
    if (!value.is_boolean()) throw std::runtime_error(port.ui_name + " is on or off");
    return value;
  case Kind::Float: finite_number(value); return value;
  case Kind::Float2: case Kind::Float3: case Kind::Float4: {
    const size_t size = kind == Kind::Float2 ? 2 : kind == Kind::Float3 ? 3 : 4;
    if (!value.is_array() || value.size() != size) throw std::runtime_error(port.ui_name + " takes " + std::to_string(size) + " numbers");
    for (const auto& v : value) finite_number(v);
    return value;
  }
  case Kind::Enum: {
    if (!value.is_string()) throw std::runtime_error(port.ui_name + " takes one of its choices");
    if (!port.allowed_tokens.empty() && std::find(port.allowed_tokens.begin(), port.allowed_tokens.end(), value.get<std::string>()) == port.allowed_tokens.end())
      throw std::runtime_error("\"" + value.get<std::string>() + "\" is not a choice of " + port.ui_name);
    return value;
  }
  case Kind::String:
    if (!value.is_string()) throw std::runtime_error(port.ui_name + " takes text");
    return value;
  case Kind::AssetPath: {
    if (!value.is_string()) throw std::runtime_error(port.ui_name + " takes a file path");
    // Asset paths resolve against the layer that holds them (GraphUsdParser
    // resolveAssetPath): store a file chosen on disk relative to it.
    std::filesystem::path path(value.get<std::string>());
    if (path.is_absolute() && layer && !layer->GetRealPath().empty())
      return std::filesystem::path(path).lexically_relative(std::filesystem::path(layer->GetRealPath()).parent_path()).generic_string();
    return path.generic_string();
  }
  case Kind::Hash: {
    const auto token = hash_token(value);
    if (!token) throw std::runtime_error(port.ui_name + " takes a hash: 0x and up to 16 hex digits");
    return *token;
  }
  default: throw std::runtime_error(port.ui_name + " cannot be set here");
  }
}
bool only_in(const UsdAttribute& attr, const SdfLayerHandle& layer) {
  for (const auto& spec : attr.GetPropertyStack()) if (spec->GetLayer() != layer) return false;
  return true;
}
// The node names the graph's nodes read, by node.
std::map<std::string, std::set<std::string>> reads_of(const Graph& graph) {
  std::map<std::string, std::set<std::string>> reads;
  for (const auto& node : graph.nodes)
    for (const auto& [name, property] : node.properties) {
      std::string source;
      if (property.relationship) { if (property.connections.size() > 1) source = property.connections.back().path; }
      else for (auto it = property.connections.rbegin(); it != property.connections.rend(); ++it) if (it->prim_exists) { source = it->path; break; }
      if (source.empty()) continue;
      const SdfPath path(source);
      if (path.GetPrimPath().GetParentPath() == SdfPath(graph.path)) reads[node.name].insert(path.GetPrimPath().GetName());
    }
  return reads;
}
}

std::string replacement_root(const std::string& path) {
  for (const auto& prefix : {std::string("/RootNode/meshes/mesh_"), std::string("/RootNode/lights/light_")}) {
    if (path.rfind(prefix, 0) != 0) continue;
    const auto end = path.find('/', prefix.size());
    if (end == std::string::npos || end + 1 >= path.size()) return {};  // the root itself is no place for a graph
    return path.substr(0, end);
  }
  return {};
}

std::vector<std::string> graph_paths(const UsdStageRefPtr& stage) {
  std::vector<std::string> paths;
  for (auto prim : UsdPrimRange::Stage(stage, UsdPrimIsActive)) {
    if (prim.GetTypeName() != graph_type) continue;
    // Capture instances reference their mesh root, so its graphs also compose
    // under every instance: list each graph once, where it is authored.
    const auto stack = prim.GetPrimStack();
    if (std::any_of(stack.begin(), stack.end(), [&](const SdfPrimSpecHandle& spec) { return spec->GetPath() == prim.GetPath(); }))
      paths.push_back(prim.GetPath().GetString());
  }
  return paths;
}

Graph read_graph(const UsdPrim& prim) {
  Graph graph;
  graph.path = prim.GetPath().GetString();
  graph.anchor = replacement_root(graph.path);
  graph.global = SdfPath(graph.path).HasPrefix(SdfPath(global_root)) && SdfPath(graph.path) != SdfPath(global_root);
  for (auto parent = prim.GetParent(); parent && !parent.IsPseudoRoot(); parent = parent.GetParent())
    if (parent.IsA<UsdGeomPointInstancer>()) { graph.point_instancer = parent.GetPath().GetString(); break; }
  auto stage = prim.GetStage();
  auto connection = [&](const SdfPath& path) {
    auto target = stage->GetPrimAtPath(path.GetPrimPath());
    return Connection{path.GetString(), bool(target), target ? target.GetTypeName().GetString() : std::string()};
  };
  for (auto child : prim.GetFilteredChildren(UsdPrimIsActive)) {
    if (child.GetTypeName() == backdrop_type) {
      Frame frame;
      frame.name = child.GetName().GetString(); frame.path = child.GetPath().GetString();
      frame.position = pair_of(child.GetAttribute(position_name));
      frame.size = pair_of(child.GetAttribute(size_name));
      VtValue value;
      if (auto attr = child.GetAttribute(description_name); attr && attr.Get(&value)) frame.description = value_json(value).is_string() ? value_json(value).get<std::string>() : "";
      if (auto attr = child.GetAttribute(color_name); attr && attr.Get(&value)) frame.color = value_json(value);
      graph.frames.push_back(frame);
      continue;
    }
    if (child.GetTypeName() != node_type) continue;
    Node node;
    node.name = child.GetName().GetString(); node.path = child.GetPath().GetString();
    if (auto attr = child.GetAttribute(node_type_name)) {
      node.has_type = true;
      VtValue value;
      if (attr.Get(&value)) { const auto json = value_json(value); if (json.is_string()) node.type = json.get<std::string>(); }
    }
    if (auto attr = child.GetAttribute(node_version_name)) {
      VtValue value;
      if (attr.Get(&value) && value.IsHolding<int>()) node.version = value.Get<int>();
    }
    node.position = pair_of(child.GetAttribute(position_name));
    for (const auto& property : child.GetProperties()) {
      const auto name = property.GetName().GetString();
      if (name.rfind("inputs:", 0) != 0 && name.rfind("outputs:", 0) != 0) continue;
      Property item;
      item.name = name;
      if (auto rel = property.As<UsdRelationship>()) {
        item.relationship = true;
        SdfPathVector targets;
        rel.GetTargets(&targets);
        for (const auto& target : targets) item.connections.push_back(connection(target));
      } else if (auto attr = property.As<UsdAttribute>()) {
        item.usd_type = attr.GetTypeName().GetAsToken().GetString();
        VtValue value;
        if (attr.HasAuthoredValue() && attr.Get(&value) && !value.IsEmpty()) { item.has_value = true; item.value = value_json(value); }
        SdfPathVector sources;
        attr.GetConnections(&sources);
        for (const auto& source : sources) item.connections.push_back(connection(source));
      } else continue;
      node.properties[name] = item;
    }
    graph.nodes.push_back(node);
  }
  return graph;
}

std::string create_graph(const UsdStageRefPtr& stage, const std::string& parent, const std::string& name) {
  const SdfPath path = SdfPath(parent).AppendChild(TfToken(unique_name(stage, SdfPath(parent), name.empty() ? "LogicGraph" : name)));
  auto graph = define(stage, path, graph_type);
  // The graph attributes RTX Remix Toolkit writes (tests/fixtures/logic/upstream).
  graph.CreateAttribute(TfToken("evaluationMode"), SdfValueTypeNames->Token, false).Set(TfToken("Automatic"));
  graph.CreateAttribute(TfToken("evaluator:type"), SdfValueTypeNames->Token, false).Set(TfToken("component"));
  graph.CreateAttribute(TfToken("fabricCacheBacking"), SdfValueTypeNames->Token, false).Set(TfToken("Shared"));
  graph.CreateAttribute(TfToken("fileFormatVersion"), SdfValueTypeNames->Int2, false).Set(GfVec2i(1, 9));
  graph.CreateAttribute(TfToken("pipelineStage"), SdfValueTypeNames->Token, false).Set(TfToken("pipelineStageSimulation"));
  return path.GetString();
}

void remove_prim(const UsdStageRefPtr& stage, const SdfLayerHandle& layer, const std::string& path) {
  auto prim = stage->GetPrimAtPath(SdfPath(path));
  if (!prim) throw std::runtime_error("Nothing at " + path);
  auto spec = layer->GetPrimAtPath(SdfPath(path));
  const auto stack = prim.GetPrimStack();
  // Made in this layer only: remove it. Defined elsewhere too: deactivate it here.
  if (spec && spec->GetSpecifier() == SdfSpecifierDef && std::all_of(stack.begin(), stack.end(), [&](const SdfPrimSpecHandle& s) { return s->GetLayer() == layer; })) {
    SdfBatchNamespaceEdit removal;
    removal.Add(SdfNamespaceEdit::Remove(SdfPath(path)));
    if (!layer->Apply(removal)) throw std::runtime_error("Could not remove " + path);
  } else prim.SetActive(false);
}

std::string add_node(const UsdStageRefPtr& stage, const Catalogue& catalogue, const std::string& graph_path,
                     const std::string& type, const std::string& name, const Json& position) {
  auto graph = graph_prim(stage, graph_path);
  const auto* component = catalogue.find(type);
  if (!component) throw std::runtime_error("Unknown component " + type);
  const auto node_name = unique_name(stage, graph.GetPath(), name.empty() ? component->node_name() : name);
  auto node = define(stage, graph.GetPath().AppendChild(TfToken(node_name)), node_type);
  node.AddAppliedSchema(node_api);
  node.CreateAttribute(node_type_name, SdfValueTypeNames->Token, false).Set(TfToken(component->type));
  node.CreateAttribute(node_version_name, SdfValueTypeNames->Int, false).Set(component->version);
  for (const auto& port : component->ports) declare(node, port);
  node.CreateAttribute(expansion_name, SdfValueTypeNames->Token, false, SdfVariabilityUniform).Set(TfToken("open"));
  if (position.is_array() && position.size() == 2)
    node.CreateAttribute(position_name, SdfValueTypeNames->Float2, false, SdfVariabilityUniform).Set(GfVec2f(position[0].get<float>(), position[1].get<float>()));
  return node_name;
}

void disconnect(const UsdStageRefPtr& stage, const std::string& graph_path, const std::string& node_name, const std::string& port) {
  auto node = child_prim(graph_prim(stage, graph_path), node_name, node_type);
  const TfToken name(port);
  if (auto rel = node.GetRelationship(name)) {
    SdfPathVector targets;
    rel.GetTargets(&targets);
    if (targets.size() > 1) rel.SetTargets({targets.front()});
    return;
  }
  auto attr = node.GetAttribute(name);
  if (!attr) return;
  attr.ClearConnections();
  SdfPathVector sources;
  if (attr.GetConnections(&sources) && !sources.empty()) attr.SetConnections({});
}

void remove_nodes(const UsdStageRefPtr& stage, const SdfLayerHandle& layer, const std::string& graph_path, const Json& names) {
  auto graph = graph_prim(stage, graph_path);
  if (!names.is_array() || names.empty()) throw std::runtime_error("Choose nodes to remove");
  std::set<SdfPath> removed;
  for (const auto& name : names) {
    auto prim = graph.GetChild(TfToken(name.get<std::string>()));
    if (!prim || !prim.IsActive() || (prim.GetTypeName() != node_type && prim.GetTypeName() != backdrop_type))
      throw std::runtime_error("No node " + name.get<std::string>() + " in " + graph.GetName().GetString());
    removed.insert(prim.GetPath());
  }
  // Wires into the nodes that stay, from the nodes that go.
  for (auto child : graph.GetFilteredChildren(UsdPrimIsActive)) {
    if (removed.count(child.GetPath()) || child.GetTypeName() != node_type) continue;
    for (const auto& property : child.GetProperties()) {
      if (auto rel = property.As<UsdRelationship>()) {
        SdfPathVector targets;
        rel.GetTargets(&targets);
        if (targets.size() > 1 && removed.count(targets.back().GetPrimPath())) rel.SetTargets({targets.front()});
      } else if (auto attr = property.As<UsdAttribute>()) {
        SdfPathVector sources, kept;
        if (!attr.GetConnections(&sources) || sources.empty()) continue;
        for (const auto& source : sources) if (!removed.count(source.GetPrimPath())) kept.push_back(source);
        if (kept.size() == sources.size()) continue;
        attr.ClearConnections();
        SdfPathVector now;
        attr.GetConnections(&now);
        if (now != kept) attr.SetConnections(kept);
      }
    }
  }
  for (const auto& path : removed) remove_prim(stage, layer, path.GetString());
}

void set_value(const UsdStageRefPtr& stage, const SdfLayerHandle& layer, const Catalogue& catalogue,
               const std::string& graph_path, const std::string& node_name, const std::string& port_name, const Json& value) {
  auto graph = graph_prim(stage, graph_path);
  auto node = child_prim(graph, node_name, node_type);
  const auto& component = component_of(catalogue, node);
  const auto& port = port_of(component, port_name);
  if (port.output) throw std::runtime_error(component.ui_name + " computes " + port.ui_name + "; set an input");
  const TfToken name(port_name);
  if (prim_port(port)) {
    // A prim target: one prim of the graph's own replacement. With a wire, the
    // relationship holds the constant first and the wire last.
    declare(node, port);
    auto rel = node.GetRelationship(name);
    SdfPathVector targets;
    rel.GetTargets(&targets);
    if (value.is_null()) {
      if (targets.size() > 1) throw std::runtime_error("Disconnect " + port.ui_name + " first");
      rel.ClearTargets(false);
      rel.GetTargets(&targets);
      if (!targets.empty()) rel.SetTargets({});
      return;
    }
    if (!value.is_string() || !SdfPath::IsValidPathString(value.get<std::string>()))
      throw std::runtime_error(port.ui_name + " takes a prim path");
    SdfPath target(value.get<std::string>());
    const auto anchor = replacement_root(graph_path);
    if (anchor.empty()) throw std::runtime_error("This graph is not in a mesh or light replacement, so it cannot target prims");
    // A prim chosen in the scene is often a capture instance's (under
    // /RootNode/instances), which composes the replacement's own prim: target that.
    if (!target.HasPrefix(SdfPath(anchor)))
      if (auto chosen = stage->GetPrimAtPath(target))
        for (const auto& spec : chosen.GetPrimStack())
          if (spec->GetPath().HasPrefix(SdfPath(anchor))) { target = spec->GetPath(); break; }
    if (target != SdfPath(anchor) && !target.HasPrefix(SdfPath(anchor)))
      throw std::runtime_error(target.GetString() + " is outside " + SdfPath(anchor).GetName() + ": a graph can only target prims of its own replacement");
    if (!stage->GetPrimAtPath(target)) throw std::runtime_error(target.GetString() + " does not exist");
    if (targets.size() > 1) rel.SetTargets({target, targets.back()});
    else rel.SetTargets({target});
    return;
  }
  auto attr = node.GetAttribute(name);
  if (value.is_null()) {
    if (attr) attr.ClearDefault();
    return;
  }
  const auto kind = port.flexible ? literal_kind(port, value) : port.kind();
  const auto written = checked_value(port, kind, value, layer);
  const std::string wanted = usd_type_for(kind);
  if (!attr) {
    declare(node, port);
    attr = node.GetAttribute(name);
  }
  const auto declared = attr.GetTypeName().GetAsToken().GetString();
  if (declared == wanted || (declared != "token" && usd_type_fits(kind, declared))) {
    if (!attr.Set(usd_value(declared, written))) throw std::runtime_error("USD refused the value");
    return;
  }
  // Declared as a token (as flexible inputs are): the runtime reads text there.
  if (declared == "token" && kind != Kind::Bool) {
    attr.Set(TfToken(token_text(written)));
    return;
  }
  // A type the runtime cannot read the value from: retype it, when this layer
  // alone declares it.
  if (!only_in(attr, layer))
    throw std::runtime_error(port.ui_name + " is declared as " + declared + " in another layer, which cannot hold a " + kind_name(kind) +
                             ": connect a Constant node instead");
  SdfPathVector sources;
  attr.GetConnections(&sources);
  auto spec = layer->GetPrimAtPath(node.GetPath());
  spec->RemoveProperty(layer->GetPropertyAtPath(attr.GetPath()));
  attr = node.CreateAttribute(name, value_type(wanted), true);
  if (!sources.empty()) attr.SetConnections(sources);
  if (!attr.Set(usd_value(wanted, written))) throw std::runtime_error("USD refused the value");
}

void connect(const UsdStageRefPtr& stage, const Catalogue& catalogue, const std::string& graph_path,
             const std::string& node_name, const std::string& port_name, const std::string& source_name, const std::string& source_port_name) {
  auto graph = graph_prim(stage, graph_path);
  auto node = child_prim(graph, node_name, node_type);
  auto source = child_prim(graph, source_name, node_type);
  if (node_name == source_name) throw std::runtime_error("A node cannot read itself");
  const auto& component = component_of(catalogue, node);
  const auto& source_component = component_of(catalogue, source);
  const auto& port = port_of(component, port_name);
  const auto& source_port = port_of(source_component, source_port_name);
  if (port.output) throw std::runtime_error("Wire into an input");
  if (!source_port.output && !source_port.output_only) throw std::runtime_error("Wire from an output, or from a Constant's value");
  // Types: equal, or one the flexible side takes (GraphUsdParser drops mismatched wires).
  const auto model = read_graph(graph);
  const auto analysis = analyze(model, catalogue);
  auto resolved = [&](const std::string& node_name, const Port& p) {
    const auto kinds = analysis.kinds.find(node_name);
    if (kinds != analysis.kinds.end()) if (const auto found = kinds->second.find(p.usd_name()); found != kinds->second.end()) return found->second;
    return p.kind();
  };
  bool fits = false;
  const auto source_kind = resolved(source_name, source_port);
  if (!source_port.flexible) fits = port.flexible ? port.accepts(source_kind) : port.kinds[0] == source_kind;
  else if (!port.flexible) fits = source_port.accepts(port.kinds[0]);
  else for (auto kind : {Kind::Bool, Kind::Float, Kind::Float2, Kind::Float3, Kind::Float4, Kind::Enum, Kind::String, Kind::AssetPath, Kind::Hash, Kind::Prim})
    if (port.accepts(kind) && source_port.accepts(kind)) { fits = true; break; }
  if (!fits) throw std::runtime_error(source_port.ui_name + " (" + kind_name(source_port.flexible ? source_kind : source_port.kinds[0]) + ") cannot feed " +
                                      port.ui_name + " (" + kind_name(port.flexible ? resolved(node_name, port) : port.kinds[0]) + ")");
  // Loops: the runtime drops every node of a cycle.
  const auto reads = reads_of(model);
  std::deque<std::string> queue{source_name};
  std::set<std::string> seen;
  while (!queue.empty()) {
    const auto current = queue.front(); queue.pop_front();
    if (current == node_name) throw std::runtime_error("This wire would close a loop, and the runtime drops every node of a loop");
    if (!seen.insert(current).second) continue;
    if (const auto found = reads.find(current); found != reads.end()) for (const auto& next : found->second) queue.push_back(next);
  }
  const auto source_path = source.GetPath().AppendProperty(TfToken(source_port_name));
  declare(node, port);
  if (prim_port(port)) {
    // The parser takes two targets as "wired" and reads the last; the first is a
    // constant that stays when the wire goes.
    auto rel = node.GetRelationship(TfToken(port_name));
    SdfPathVector targets, source_targets;
    rel.GetTargets(&targets);
    SdfPath constant;
    if (!targets.empty() && targets.front().IsPrimPath()) constant = targets.front();
    else if (auto source_rel = source.GetRelationship(TfToken(source_port_name)); source_rel && source_rel.GetTargets(&source_targets) && !source_targets.empty())
      constant = source_targets.front();
    else {
      const auto anchor = replacement_root(graph_path);
      constant = anchor.empty() ? graph.GetPath() : SdfPath(anchor);
    }
    rel.SetTargets({constant, source_path});
    return;
  }
  node.GetAttribute(TfToken(port_name)).SetConnections({source_path});
}

void move_nodes(const UsdStageRefPtr& stage, const std::string& graph_path, const Json& positions) {
  auto graph = graph_prim(stage, graph_path);
  if (!positions.is_object() || positions.empty()) throw std::runtime_error("Give positions by node name");
  for (auto it = positions.begin(); it != positions.end(); ++it) {
    auto prim = graph.GetChild(TfToken(it.key()));
    if (!prim || (prim.GetTypeName() != node_type && prim.GetTypeName() != backdrop_type)) throw std::runtime_error("No node " + it.key());
    const auto& p = it.value();
    if (!p.is_array() || p.size() != 2 || !p[0].is_number() || !p[1].is_number()) throw std::runtime_error("A position is two numbers");
    prim.CreateAttribute(position_name, SdfValueTypeNames->Float2, false, SdfVariabilityUniform).Set(GfVec2f(p[0].get<float>(), p[1].get<float>()));
  }
}

std::string set_frame(const UsdStageRefPtr& stage, const std::string& graph_path, const Json& request) {
  auto graph = graph_prim(stage, graph_path);
  UsdPrim frame;
  const auto existing = request.value("frame", std::string());
  if (!existing.empty()) frame = child_prim(graph, existing, backdrop_type);
  else {
    frame = define(stage, graph.GetPath().AppendChild(TfToken(unique_name(stage, graph.GetPath(), request.value("name", std::string("Frame"))))), backdrop_type);
    frame.AddAppliedSchema(node_api);
  }
  auto pair = [&](const char* key, const TfToken& attribute) {
    if (!request.contains(key)) return;
    const auto& v = request[key];
    if (!v.is_array() || v.size() != 2) throw std::runtime_error(std::string(key) + " is two numbers");
    frame.CreateAttribute(attribute, SdfValueTypeNames->Float2, false, SdfVariabilityUniform).Set(GfVec2f(v[0].get<float>(), v[1].get<float>()));
  };
  pair("position", position_name);
  pair("size", size_name);
  if (request.contains("color")) {
    const auto& c = request["color"];
    if (!c.is_array() || c.size() != 3) throw std::runtime_error("A colour is three numbers");
    frame.CreateAttribute(color_name, SdfValueTypeNames->Color3f, false, SdfVariabilityUniform).Set(GfVec3f(c[0].get<float>(), c[1].get<float>(), c[2].get<float>()));
  }
  if (request.contains("description"))
    frame.CreateAttribute(description_name, SdfValueTypeNames->Token, false, SdfVariabilityUniform).Set(TfToken(request["description"].get<std::string>()));
  return frame.GetName().GetString();
}

Json copy_nodes(const UsdStageRefPtr& stage, const std::string& graph_path, const Json& names) {
  auto graph = graph_prim(stage, graph_path);
  const auto model = read_graph(graph);
  std::set<std::string> chosen;
  for (const auto& name : names) chosen.insert(name.get<std::string>());
  Json nodes = Json::array(), frames = Json::array();
  for (const auto& node : model.nodes) {
    if (!chosen.count(node.name)) continue;
    Json values = Json::object(), targets = Json::object(), wires = Json::object();
    for (const auto& [name, property] : node.properties) {
      auto wire = [&](const std::string& path) -> Json {
        const SdfPath source(path);
        if (source.GetPrimPath().GetParentPath() == SdfPath(model.path) && chosen.count(source.GetPrimPath().GetName()))
          return {{"node", source.GetPrimPath().GetName()}, {"port", source.GetName()}};
        return {{"path", path}};
      };
      if (property.relationship) {
        if (!property.connections.empty()) targets[name] = Json::array({property.connections.front().path});
        if (property.connections.size() > 1) wires[name] = wire(property.connections.back().path);
        if (property.connections.empty()) targets[name] = Json::array();
        continue;
      }
      values[name] = {{"usd_type", property.usd_type}, {"value", property.has_value ? property.value : Json()}};
      if (!property.connections.empty()) wires[name] = wire(property.connections.back().path);
    }
    nodes.push_back({{"name", node.name}, {"type", node.type}, {"version", node.version ? Json(*node.version) : Json()},
      {"position", node.position ? Json::array({node.position->first, node.position->second}) : Json()},
      {"values", values}, {"targets", targets}, {"wires", wires}});
  }
  for (const auto& frame : model.frames) {
    if (!chosen.count(frame.name)) continue;
    frames.push_back({{"name", frame.name}, {"description", frame.description}, {"color", frame.color},
      {"position", frame.position ? Json::array({frame.position->first, frame.position->second}) : Json()},
      {"size", frame.size ? Json::array({frame.size->first, frame.size->second}) : Json()}});
  }
  if (nodes.empty() && frames.empty()) throw std::runtime_error("Choose nodes to copy");
  return {{"remix_logic_clipboard", 1}, {"graph", graph_path}, {"nodes", nodes}, {"frames", frames}};
}

std::vector<std::string> paste_nodes(const UsdStageRefPtr& stage, const Catalogue& catalogue, const std::string& graph_path,
                                     const Json& clipboard, const Json& offset) {
  auto graph = graph_prim(stage, graph_path);
  if (!clipboard.is_object() || clipboard.value("remix_logic_clipboard", 0) != 1) throw std::runtime_error("Nothing to paste");
  const double dx = offset.is_array() && offset.size() == 2 ? offset[0].get<double>() : 0;
  const double dy = offset.is_array() && offset.size() == 2 ? offset[1].get<double>() : 0;
  auto moved = [&](const Json& position) {
    return position.is_array() && position.size() == 2 ? Json::array({position[0].get<double>() + dx, position[1].get<double>() + dy}) : Json();
  };
  std::map<std::string, std::string> renamed;
  std::vector<std::string> created;
  for (const auto& item : clipboard.value("nodes", Json::array())) {
    const auto type = item.value("type", std::string());
    std::string name;
    if (catalogue.find(type)) name = add_node(stage, catalogue, graph_path, type, item.value("name", std::string()), moved(item["position"]));
    else {
      // Kept as copied: a node the catalogue does not describe.
      name = unique_name(stage, graph.GetPath(), item.value("name", std::string("node")));
      auto node = define(stage, graph.GetPath().AppendChild(TfToken(name)), node_type);
      node.AddAppliedSchema(node_api);
      if (!type.empty()) node.CreateAttribute(node_type_name, SdfValueTypeNames->Token, false).Set(TfToken(type));
      if (item["version"].is_number_integer()) node.CreateAttribute(node_version_name, SdfValueTypeNames->Int, false).Set(item["version"].get<int>());
      if (const auto position = moved(item["position"]); position.is_array())
        node.CreateAttribute(position_name, SdfValueTypeNames->Float2, false, SdfVariabilityUniform).Set(GfVec2f(position[0].get<float>(), position[1].get<float>()));
    }
    renamed[item.value("name", std::string())] = name;
    created.push_back(name);
    auto node = graph.GetChild(TfToken(name));
    const auto values = item.value("values", Json::object());
    for (auto it = values.begin(); it != values.end(); ++it) {
      const auto usd_type = it.value().value("usd_type", std::string("token"));
      auto attr = node.GetAttribute(TfToken(it.key()));
      if (!attr || attr.GetTypeName().GetAsToken().GetString() != usd_type) {
        if (attr) node.RemoveProperty(TfToken(it.key()));
        attr = node.CreateAttribute(TfToken(it.key()), value_type(usd_type), true);
      }
      if (!it.value()["value"].is_null()) attr.Set(usd_value(usd_type, it.value()["value"]));
    }
    const auto targets = item.value("targets", Json::object());
    for (auto it = targets.begin(); it != targets.end(); ++it) {
      auto rel = node.GetRelationship(TfToken(it.key()));
      if (!rel) rel = node.CreateRelationship(TfToken(it.key()), true);
      SdfPathVector targets;
      for (const auto& path : it.value()) targets.push_back(SdfPath(path.get<std::string>()));
      rel.SetTargets(targets);
    }
  }
  for (const auto& item : clipboard.value("nodes", Json::array())) {
    auto node = graph.GetChild(TfToken(renamed[item.value("name", std::string())]));
    const auto wires = item.value("wires", Json::object());
    for (auto it = wires.begin(); it != wires.end(); ++it) {
      SdfPath source;
      if (it.value().contains("node")) {
        const auto found = renamed.find(it.value()["node"].get<std::string>());
        if (found == renamed.end()) continue;
        source = graph.GetPath().AppendChild(TfToken(found->second)).AppendProperty(TfToken(it.value()["port"].get<std::string>()));
      } else {
        // A wire from outside the copy: kept when its node is in this graph.
        source = SdfPath(it.value()["path"].get<std::string>());
        if (source.GetPrimPath().GetParentPath() != graph.GetPath() || !stage->GetPrimAtPath(source.GetPrimPath())) continue;
      }
      if (auto rel = node.GetRelationship(TfToken(it.key()))) {
        SdfPathVector targets;
        rel.GetTargets(&targets);
        const auto anchor = replacement_root(graph_path);
        rel.SetTargets({targets.empty() ? (anchor.empty() ? graph.GetPath() : SdfPath(anchor)) : targets.front(), source});
      } else if (auto attr = node.GetAttribute(TfToken(it.key()))) attr.SetConnections({source});
      else node.CreateAttribute(TfToken(it.key()), SdfValueTypeNames->Token, true).SetConnections({source});
    }
  }
  for (const auto& item : clipboard.value("frames", Json::array())) {
    Json frame{{"name", item.value("name", std::string("Frame"))}};
    if (const auto position = moved(item["position"]); position.is_array()) frame["position"] = position;
    if (item["size"].is_array()) frame["size"] = item["size"];
    if (item["color"].is_array()) frame["color"] = item["color"];
    if (item["description"].is_string() && !item["description"].get<std::string>().empty()) frame["description"] = item["description"];
    created.push_back(set_frame(stage, graph_path, frame));
  }
  return created;
}

void rewrite_paths(const SdfLayerHandle& layer, const std::string& to, const std::string& from) {
  const SdfPath old_root(from), new_root(to);
  if (old_root == new_root || !layer->GetPrimAtPath(new_root)) return;
  std::vector<SdfPath> properties;
  layer->Traverse(new_root, [&](const SdfPath& path) { if (path.IsPropertyPath()) properties.push_back(path); });
  const auto remap = [&](const SdfPath& path) -> std::optional<SdfPath> {
    return path.HasPrefix(old_root) ? path.ReplacePrefix(old_root, new_root) : path;
  };
  for (const auto& path : properties) {
    if (auto attr = layer->GetAttributeAtPath(path)) attr->GetConnectionPathList().ModifyItemEdits(remap);
    else if (auto rel = layer->GetRelationshipAtPath(path)) rel->GetTargetPathList().ModifyItemEdits(remap);
  }
}
}
