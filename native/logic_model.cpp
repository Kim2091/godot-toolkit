#include "logic_model.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace editor::logic {
namespace {
bool concrete(Kind kind) { return kind != Kind::NumberOrVector && kind != Kind::Any && kind != Kind::Unknown; }
int vector_size(Kind kind) {
  switch (kind) {
  case Kind::Float: return 1;
  case Kind::Float2: return 2;
  case Kind::Float3: return 3;
  case Kind::Float4: return 4;
  default: return 0;
  }
}
std::string joined(const Json& text) {
  if (text.is_string()) return text.get<std::string>();
  std::string result;
  if (text.is_array()) for (const auto& line : text) if (line.is_string()) result += line.get<std::string>();
  return result;
}
std::string prim_of(const std::string& property_path) {
  const auto dot = property_path.rfind('.');
  return dot == std::string::npos ? property_path : property_path.substr(0, dot);
}
std::string property_of(const std::string& property_path) {
  const auto dot = property_path.rfind('.');
  return dot == std::string::npos ? std::string() : property_path.substr(dot + 1);
}
bool has_prefix(const std::string& path, const std::string& prefix) {
  return !prefix.empty() && path.size() > prefix.size() && path.compare(0, prefix.size(), prefix) == 0 && path[prefix.size()] == '/';
}
std::string name_of(const std::string& path) {
  const auto slash = path.rfind('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}
bool valid_hash_text(const std::string& text) {
  if (text.size() < 3 || text[0] != '0' || (text[1] != 'x' && text[1] != 'X') || text.size() > 18) return false;
  return std::all_of(text.begin() + 2, text.end(), [](unsigned char c) { return std::isxdigit(c); });
}
}

const char* kind_name(Kind kind) {
  switch (kind) {
  case Kind::Bool: return "bool";
  case Kind::Float: return "float";
  case Kind::Float2: return "float2";
  case Kind::Float3: return "float3";
  case Kind::Float4: return "float4";
  case Kind::Enum: return "enum";
  case Kind::String: return "string";
  case Kind::AssetPath: return "asset";
  case Kind::Hash: return "hash";
  case Kind::Prim: return "prim";
  case Kind::NumberOrVector: return "number_or_vector";
  case Kind::Any: return "any";
  default: return "unknown";
  }
}

Kind kind_from_ogn(const std::string& type, const std::string& token_category, bool has_allowed_tokens) {
  if (type == "bool") return Kind::Bool;
  if (type == "float" || type == "double" || type == "half") return Kind::Float;
  if (type == "float[2]" || type == "double[2]") return Kind::Float2;
  if (type == "float[3]" || type == "double[3]" || type == "colorf[3]" || type == "colord[3]") return Kind::Float3;
  if (type == "float[4]" || type == "double[4]" || type == "colorf[4]" || type == "colord[4]") return Kind::Float4;
  if (type == "target") return Kind::Prim;
  if (type == "any") return Kind::Any;
  if (type == "numeric_array_elements") return Kind::NumberOrVector;
  if (type == "token") {
    if (token_category == "Enum" || (token_category.empty() && has_allowed_tokens)) return Kind::Enum;
    if (token_category == "AssetPath") return Kind::AssetPath;
    if (token_category == "Hash") return Kind::Hash;
    return Kind::String;
  }
  return Kind::Unknown;
}

const char* usd_type_for(Kind kind) {
  switch (kind) {
  case Kind::Bool: return "bool";
  case Kind::Float: return "float";
  case Kind::Float2: return "float2";
  case Kind::Float3: return "float3";
  case Kind::Float4: return "float4";
  case Kind::Prim: return "rel";
  default: return "token";
  }
}

bool usd_type_fits(Kind kind, const std::string& usd_type) {
  if (usd_type == "token") return true;
  switch (kind) {
  case Kind::Bool: return usd_type == "bool";
  case Kind::Float: return usd_type == "float";
  case Kind::Float2: return usd_type == "float2";
  case Kind::Float3: return usd_type == "float3" || usd_type == "color3f" || usd_type == "normal3f" || usd_type == "vector3f" || usd_type == "point3f";
  case Kind::Float4: return usd_type == "float4" || usd_type == "color4f";
  case Kind::Enum: return usd_type == "uint";
  case Kind::String: case Kind::AssetPath: return usd_type == "string";
  case Kind::Hash: return usd_type == "uint64";
  default: return false;
  }
}

Kind kind_from_usd_type(const std::string& t) {
  if (t == "bool") return Kind::Bool;
  if (t == "float" || t == "double") return Kind::Float;
  if (t == "float2" || t == "double2") return Kind::Float2;
  if (t == "float3" || t == "double3" || t == "normal3f" || t == "normal3d" || t == "color3f" || t == "color3d") return Kind::Float3;
  if (t == "float4" || t == "double4" || t == "color4f" || t == "color4d") return Kind::Float4;
  if (t == "uint") return Kind::Enum;
  if (t == "uint64") return Kind::Hash;
  return Kind::Unknown;
}

Kind kind_from_token_text(const std::string& text) {
  if (text.empty()) return Kind::String;
  if ((text.front() == '(' && text.back() == ')') || (text.front() == '[' && text.back() == ']')) {
    const auto dimension = std::count(text.begin(), text.end(), ',') + 1;
    if (dimension == 2) return Kind::Float2;
    if (dimension == 3) return Kind::Float3;
    if (dimension == 4) return Kind::Float4;
  }
  if (valid_hash_text(text)) return Kind::Hash;
  if (text.find_first_of(".eE") != std::string::npos) return Kind::Float;
  if (text == "true" || text == "false" || text == "True" || text == "False") return Kind::Bool;
  try { (void)std::stod(text); return Kind::Float; } catch (...) {}
  return Kind::String;
}

std::optional<std::string> hash_token(const Json& value) {
  unsigned long long number = 0;
  if (value.is_number_unsigned()) number = value.get<unsigned long long>();
  else if (value.is_number_integer() && value.get<long long>() >= 0) number = static_cast<unsigned long long>(value.get<long long>());
  else if (value.is_string()) {
    auto text = value.get<std::string>();
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text = text.substr(2);
    if (text.empty() || text.size() > 16 || !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isxdigit(c); })) return std::nullopt;
    number = std::stoull(text, nullptr, 16);
  } else return std::nullopt;
  char buffer[19];
  std::snprintf(buffer, sizeof(buffer), "0x%016llX", number);
  return std::string(buffer);
}

bool Port::accepts(Kind kind) const {
  if (!flexible) return kinds.at(0) == kind;
  if (!concrete(kind)) return false;
  if (std::find(kinds.begin(), kinds.end(), Kind::Any) != kinds.end()) return true;
  if (std::find(kinds.begin(), kinds.end(), Kind::NumberOrVector) != kinds.end() && vector_size(kind)) return true;
  return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

Json Port::json() const {
  Json list = Json::array();
  for (auto kind : kinds) list.push_back(kind_name(kind));
  Json result{{"name", usd_name()}, {"label", ui_name}, {"io", output ? "output" : "input"}, {"kinds", list},
    {"flexible", flexible}, {"default", default_value}, {"optional", optional}, {"output_only", output_only},
    {"color", color}, {"description", description}, {"limits", limits}};
  if (!allowed_tokens.empty()) result["allowed_tokens"] = allowed_tokens;
  if (!prim_types.empty()) result["prim_types"] = prim_types;
  return result;
}

const Port* Component::find(const std::string& usd_name) const {
  for (const auto& port : ports) if (port.usd_name() == usd_name) return &port;
  return nullptr;
}

std::string Component::node_name() const {
  const auto dot = type.rfind('.');
  const auto name = dot == std::string::npos ? type : type.substr(dot + 1);
  std::string result;
  for (size_t i = 0; i < name.size(); ++i) {
    const unsigned char c = name[i];
    if (std::isupper(c)) {
      if (i && (std::islower(static_cast<unsigned char>(name[i - 1])) ||
                (i + 1 < name.size() && std::islower(static_cast<unsigned char>(name[i + 1])) && std::isupper(static_cast<unsigned char>(name[i - 1])))))
        result += '_';
      result += char(std::tolower(c));
    } else result += char(std::isalnum(c) ? c : '_');
  }
  if (result.empty() || std::isdigit(static_cast<unsigned char>(result[0]))) result = "node_" + result;
  return result;
}

Json Component::json() const {
  Json list = Json::array();
  for (const auto& port : ports) list.push_back(port.json());
  return {{"type", type}, {"label", ui_name}, {"description", description}, {"category", category},
    {"version", version}, {"ports", list}, {"node_name", node_name()}};
}

void Catalogue::add_ogn(const Json& document) {
  if (!document.is_object()) throw std::runtime_error("A component schema must be a JSON object");
  for (auto it = document.begin(); it != document.end(); ++it) {
    const auto& body = it.value();
    if (!body.is_object()) continue;
    Component component;
    component.type = it.key();
    component.ui_name = body.value("uiName", component.type);
    component.description = joined(body.value("description", Json()));
    const auto categories = body.value("categories", Json());
    if (categories.is_string()) component.category = categories.get<std::string>();
    else if (categories.is_array() && !categories.empty() && categories[0].is_string()) component.category = categories[0].get<std::string>();
    else if (categories.is_object() && !categories.empty()) component.category = categories.begin().key();
    component.version = body.value("version", 1);
    for (const auto* section : {"inputs", "outputs"}) {
      const auto ports = body.value(section, Json::object());
      for (auto p = ports.begin(); p != ports.end(); ++p) {
        const auto& spec = p.value();
        Port port;
        port.name = p.key();
        port.output = std::string(section) == "outputs";
        const auto metadata = spec.value("metadata", Json::object());
        port.token_category = metadata.value("tokenCategory", std::string());
        if (metadata.contains("allowedTokens") && metadata["allowedTokens"].is_array())
          for (const auto& token : metadata["allowedTokens"]) if (token.is_string()) port.allowed_tokens.push_back(token.get<std::string>());
        const auto type = spec.value("type", Json("unknown"));
        if (type.is_array()) {
          port.flexible = true;
          for (const auto& t : type) if (t.is_string()) port.kinds.push_back(kind_from_ogn(t.get<std::string>(), port.token_category, !port.allowed_tokens.empty()));
        } else {
          const auto kind = kind_from_ogn(type.is_string() ? type.get<std::string>() : std::string(), port.token_category, !port.allowed_tokens.empty());
          port.kinds.push_back(kind);
          port.flexible = kind == Kind::Any || kind == Kind::NumberOrVector;
        }
        if (port.kinds.empty()) port.kinds.push_back(Kind::Unknown);
        port.default_value = spec.value("default", Json());
        port.optional = spec.value("optional", false);
        port.output_only = metadata.value("outputOnly", std::string()) == "1";
        port.color = metadata.value("uiType", std::string()) == "color";
        port.ui_name = spec.value("uiName", port.name);
        port.description = joined(spec.value("description", Json()));
        for (const auto* key : {"hardMin", "hardMax", "softMin", "softMax", "uiStep"})
          if (metadata.contains(key)) port.limits[key] = metadata[key];
        if (metadata.contains("filterPrimTypes") && metadata["filterPrimTypes"].is_array())
          for (const auto& t : metadata["filterPrimTypes"]) if (t.is_string()) port.prim_types.push_back(t.get<std::string>());
        component.ports.push_back(std::move(port));
      }
    }
    components_[component.type] = std::move(component);
  }
}

Json OptionInfo::json() const {
  return {{"name", name}, {"type", type}, {"default", default_value}, {"write_class", write_class}, {"blends", blends},
    {"write_reason", write_reason}};
}

bool GameValueInfo::matches(const std::string& name) const {
  if (!key.empty() && key.back() == '*') return name.compare(0, key.size() - 1, key, 0, key.size() - 1) == 0;
  return name == key;
}

Json GameValueInfo::json() const {
  return {{"key", key}, {"type", type}, {"meaning", meaning}, {"reader", reader}, {"enabled_by", enabled_by}};
}

namespace {
std::string text_of(const Json& object, const char* key) {
  const auto found = object.find(key);
  return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}
}

// meta.features, options and gameValues of remix-logic-catalogue.json
// (rtx_graph_catalogue_writer.cpp).
void Catalogue::add_runtime_sections(const Json& document) {
  if (document.contains("meta")) {
    const auto& meta = document["meta"];
    if (!meta.is_object()) throw std::runtime_error("The catalogue's meta must be an object");
    if (meta.contains("features")) {
      if (!meta["features"].is_object()) throw std::runtime_error("The catalogue's meta.features must be an object");
      for (auto it = meta["features"].begin(); it != meta["features"].end(); ++it)
        if (it.value().is_boolean()) features_[it.key()] = it.value().get<bool>();
    }
  }
  if (document.contains("options")) {
    if (!document["options"].is_array()) throw std::runtime_error("The catalogue's options must be an array");
    for (const auto& entry : document["options"]) {
      if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string())
        throw std::runtime_error("Each option of the catalogue must be an object with a name");
      OptionInfo option;
      option.name = entry["name"].get<std::string>();
      option.type = text_of(entry, "type");
      option.default_value = text_of(entry, "default");
      option.write_class = text_of(entry, "writeClass");
      option.blends = entry.contains("blends") && entry["blends"].is_boolean() && entry["blends"].get<bool>();
      option.write_reason = text_of(entry, "writeReason");
      option.description = text_of(entry, "description");
      options_[option.name] = std::move(option);
    }
  }
  if (document.contains("gameValues")) {
    if (!document["gameValues"].is_array()) throw std::runtime_error("The catalogue's gameValues must be an array");
    for (const auto& entry : document["gameValues"]) {
      if (!entry.is_object() || !entry.contains("key") || !entry["key"].is_string())
        throw std::runtime_error("Each game value of the catalogue must be an object with a key");
      game_values_.push_back({entry["key"].get<std::string>(), text_of(entry, "type"), text_of(entry, "meaning"),
        text_of(entry, "reader"), text_of(entry, "enabledBy")});
    }
  }
}

std::optional<bool> Catalogue::feature(const std::string& name) const {
  const auto found = features_.find(name);
  return found == features_.end() ? std::nullopt : std::optional<bool>(found->second);
}

const OptionInfo* Catalogue::option(const std::string& name) const {
  const auto found = options_.find(name);
  return found == options_.end() ? nullptr : &found->second;
}

const GameValueInfo* Catalogue::game_value(const std::string& key) const {
  for (const auto& value : game_values_) if (value.key == key) return &value;  // an exact key before a pattern
  for (const auto& value : game_values_) if (value.matches(key)) return &value;
  return nullptr;
}

Catalogue Catalogue::from_folder(const std::filesystem::path& folder) {
  if (!std::filesystem::is_directory(folder)) throw std::runtime_error("No logic catalogue folder: " + folder.string());
  Catalogue catalogue;
  const auto runtime_catalogue = folder / "remix-logic-catalogue.json";
  if (std::filesystem::is_regular_file(runtime_catalogue)) {
    std::ifstream stream(runtime_catalogue);
    try { catalogue = from_json(Json::parse(stream)); }
    catch (const std::exception& error) { throw std::runtime_error("Could not read " + runtime_catalogue.string() + ": " + error.what()); }
  }
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(folder))
    if (entry.is_regular_file() && entry.path().extension() == ".ogn") files.push_back(entry.path());
  std::sort(files.begin(), files.end());
  for (const auto& file : files) {
    std::ifstream stream(file);
    try { catalogue.add_ogn(Json::parse(stream)); }
    catch (const std::exception& error) { throw std::runtime_error("Could not read " + file.string() + ": " + error.what()); }
  }
  if (catalogue.empty()) throw std::runtime_error("No .ogn component schemas in " + folder.string());
  catalogue.source = folder.generic_string();
  return catalogue;
}

Catalogue Catalogue::from_json(const Json& document) {
  if (!document.is_object()) throw std::runtime_error("A Remix Logic catalogue must be a JSON object");
  Catalogue catalogue;
  if (document.contains("components")) {
    const auto& components = document["components"];
    if (components.is_object()) catalogue.add_ogn(components);
    else if (components.is_array()) {
      // The runtime's form: one single-key object per component.
      for (const auto& entry : components) {
        if (!entry.is_object() || entry.size() != 1 || !entry.begin().value().is_object())
          throw std::runtime_error("Each entry of the catalogue's components must be one {\"<type>\": {...}} object");
        catalogue.add_ogn(entry);
      }
    } else throw std::runtime_error("The catalogue's components must be an array or an object");
    catalogue.add_runtime_sections(document);
    return catalogue;
  }
  // A bare .ogn document: every key a dotted component type, every value its schema.
  const bool ogn = !document.empty() && std::all_of(document.items().begin(), document.items().end(), [](const auto& item) {
    const auto& body = item.value();
    return item.key().find('.') != std::string::npos && body.is_object() &&
           (body.contains("inputs") || body.contains("outputs") || body.contains("version") || body.contains("uiName"));
  });
  if (!ogn) {
    std::string found;
    for (auto it = document.begin(); it != document.end() && found.size() < 80; ++it) found += (found.empty() ? "" : ", ") + it.key();
    throw std::runtime_error("Not a Remix Logic catalogue: expected remix-logic-catalogue.json ({\"components\": [...]}) or a .ogn document "
                             "({\"lightspeed.trex.logic.<Name>\": {...}}), found the keys " + (found.empty() ? std::string("(none)") : found));
  }
  catalogue.add_ogn(document);
  return catalogue;
}

const Component* Catalogue::find(const std::string& type) const {
  const auto found = components_.find(type);
  return found == components_.end() ? nullptr : &found->second;
}

Json Catalogue::json() const {
  Json list = Json::array();
  for (const auto& [type, component] : components_) list.push_back(component.json());
  Json options = Json::array(), game_values = Json::array();
  for (const auto& [name, option] : options_) options.push_back(option.json());
  for (const auto& value : game_values_) game_values.push_back(value.json());
  return {{"source", source}, {"components", list}, {"features", features_}, {"options", options}, {"game_values", game_values}};
}

Json Problem::json() const {
  return {{"severity", severity}, {"code", code}, {"node", node}, {"port", port}, {"message", message}};
}

bool Analysis::has_errors() const {
  return std::any_of(problems.begin(), problems.end(), [](const Problem& p) { return p.severity == "error"; });
}

Analysis analyze(const Graph& graph, const Catalogue& catalogue) {
  Analysis result;
  auto report = [&](const char* severity, const char* code, const std::string& node, const std::string& port, const std::string& message) {
    result.problems.push_back({severity, code, node, port, message});
  };
  // Where the runtime looks for graphs (rtx_mod_usd.cpp processReplacementRecursive).
  if (!graph.point_instancer.empty())
    report("error", "point_instancer", "", "", "Inside the PointInstancer " + graph.point_instancer + ": RTX Remix does not run graphs there. Move the graph out of it.");
  if (graph.anchor.empty()) {
    if (graph.global)
      report("note", "global_graph", "", "", catalogue.feature("globalGraphs") == std::optional<bool>(false) ?
             "An always-on graph (/RootNode/logic). This catalogue's runtime has no global graphs: it ignores it." :
             "An always-on graph (/RootNode/logic). Only a Remix Plus runtime with global graphs runs it, and only while rtx.graph.enableGlobalGraphs is on "
             "(off by default); others ignore it.");
    else
      report("error", "not_attached", "", "", "Not inside a mesh or light replacement (/RootNode/meshes/mesh_<hash> or /RootNode/lights/light_<hash>): the graph never runs. Create it on a mesh or light.");
  }

  // Which nodes load (GraphUsdParser::getDAGSortedNodes).
  std::map<std::string, const Node*> by_path;
  std::map<std::string, const Component*> component_of;
  for (const auto& node : graph.nodes) {
    by_path[node.path] = &node;
    if (!node.has_type) { report("error", "no_type", node.name, "", "Has no node:type: the runtime skips it."); continue; }
    if (node.type.empty()) { report("error", "no_type", node.name, "", "Its node:type is empty: the runtime skips it."); continue; }
    const auto* component = catalogue.find(node.type);
    if (!component) { report("error", "unknown_type", node.name, "", "Unknown component " + node.type + ": the runtime skips it, and inputs wired to it use their own values."); continue; }
    if (!node.version) { report("error", "no_version", node.name, "", "Has no node:typeVersion: the runtime skips it. Set it to " + std::to_string(component->version) + "."); continue; }
    if (*node.version > component->version) {
      report("error", "newer_version", node.name, "", "Version " + std::to_string(*node.version) + " is newer than this catalogue's " +
             std::to_string(component->version) + ": a runtime of that age skips it.");
      continue;
    }
    if (*node.version < component->version)
      report("warning", "older_version", node.name, "", "Version " + std::to_string(*node.version) + " is older than the catalogue's " +
             std::to_string(component->version) + ": it loads, with a warning.");
    component_of[node.path] = component;
    result.loaded.insert(node.name);
    for (const auto& [name, property] : node.properties) {
      if (component->find(name) || (name.rfind("inputs:", 0) && name.rfind("outputs:", 0))) continue;
      report("note", "unknown_property", node.name, name, "Not in " + component->ui_name + "'s schema (an old name, or another runtime's): this runtime ignores it. It is kept.");
    }
  }
  auto effective = [](const Property& property) -> const Connection* {
    for (auto it = property.connections.rbegin(); it != property.connections.rend(); ++it) if (it->prim_exists) return &*it;
    return nullptr;
  };
  auto property_of_node = [](const Node& node, const Port& port) -> const Property* {
    const auto found = node.properties.find(port.usd_name());
    return found == node.properties.end() ? nullptr : &found->second;
  };

  // Edges: from each node to the nodes it reads.
  std::map<std::string, std::set<std::string>> reads;
  for (const auto& [path, component] : component_of) {
    const auto& node = *by_path[path];
    for (const auto& port : component->ports) {
      const auto* property = property_of_node(node, port);
      if (!property) continue;
      std::string source;
      if (port.kinds[0] == Kind::Prim && !port.flexible) {
        if (property->relationship && property->connections.size() > 1) source = prim_of(property->connections.back().path);
      } else if (const auto* connection = effective(*property)) source = prim_of(connection->path);
      else if (!property->connections.empty())
        report("warning", "dangling_connection", node.name, property->name, "Wired to " + property->connections.back().path +
               ", which does not exist: the input uses its own value.");
      if (source.empty()) continue;
      if (!component_of.count(source)) {
        if (by_path.count(source))
          report("error", "source_not_loaded", node.name, property->name, "Wired to " + name_of(source) + ", which the runtime does not load (see its problem).");
        else
          report("error", "source_not_loaded", node.name, property->name, "Wired to " + source + ", which is not a node of this graph.");
        continue;
      }
      reads[path].insert(source);
    }
  }
  // Load order (GraphUsdParser::getDAGSortedNodes): nodes no one reads first,
  // then what they read, reversed so sources run first. Ties go by component
  // type, then path (the runtime sorts by a hash of the type name, so its order
  // among equals may differ). Nodes in a cycle, and every node a cycle reads,
  // are never reached and do not load.
  std::map<std::string, size_t> readers_left;
  for (const auto& [path, component] : component_of) readers_left[path];
  for (const auto& [path, sources] : reads) for (const auto& source : sources) ++readers_left[source];
  auto before = [&](const std::string& a, const std::string& b) {
    const auto& ta = by_path[a]->type; const auto& tb = by_path[b]->type;
    return ta == tb ? a < b : ta < tb;
  };
  std::vector<std::string> ready, sorted;
  for (const auto& [path, count] : readers_left) if (!count) ready.push_back(path);
  while (!ready.empty()) {
    std::sort(ready.begin(), ready.end(), before);
    std::vector<std::string> next;
    for (const auto& path : ready) {
      sorted.push_back(path);
      for (const auto& source : reads[path]) if (--readers_left[source] == 0) next.push_back(source);
    }
    ready = std::move(next);
  }
  const std::vector<std::string> order(sorted.rbegin(), sorted.rend());
  if (order.size() != component_of.size()) {
    std::string members;
    for (const auto& [path, count] : readers_left) if (count) members += (members.empty() ? "" : ", ") + name_of(path);
    for (const auto& [path, count] : readers_left) {
      if (!count) continue;
      report("error", "cycle", name_of(path), "", "In or feeding a cycle (" + members + "): the runtime drops these nodes. Break one wire of the loop.");
      result.loaded.erase(name_of(path));
    }
  }

  // Types and values (GraphUsdParser::parseGraph), in load order.
  std::map<std::string, Kind> property_kinds;  // "<node path>.<property>" -> kind
  for (const auto& path : order) {
    const auto& node = *by_path[path];
    const auto& component = *component_of[path];
    auto& kinds = result.kinds[node.name];
    std::map<std::string, Kind> flexible_inputs;
    for (const auto& port : component.ports) {
      if (port.output || !port.flexible) continue;
      const auto* property = property_of_node(node, port);
      Kind kind = Kind::Unknown;
      if (property) {
        if (const auto* connection = effective(*property)) {
          const auto found = property_kinds.find(connection->path);
          if (found != property_kinds.end()) kind = found->second;
        }
        if (kind == Kind::Unknown && !property->relationship) {
          if (property->usd_type == "token") {
            const auto text = property->has_value && property->value.is_string() ? property->value.get<std::string>() : std::string();
            if (!text.empty()) {
              kind = kind_from_token_text(text);
              if ((text == "true" || text == "false" || text == "True" || text == "False"))
                report("warning", "bool_token", node.name, port.usd_name(), "The text \"" + text + "\" reads as a number in the runtime (it has an 'e'), not as a bool. Use a bool value or a Constant Boolean node.");
            }
          } else kind = kind_from_usd_type(property->usd_type);
        }
      }
      if (kind == Kind::Unknown) {
        const bool numeric = std::find(port.kinds.begin(), port.kinds.end(), Kind::Any) == port.kinds.end();
        kind = property && property->usd_type == "token" && numeric ? Kind::Float3 : Kind::Float;
        report("warning", "unresolved_type", node.name, port.usd_name(), std::string("Neither wired nor set, so the runtime guesses its type (") +
               kind_name(kind) + "). Wire it or give it a value.");
      }
      if (!port.accepts(kind))
        report("error", "no_variant", node.name, port.usd_name(), component.ui_name + " has no form that takes " + kind_name(kind) +
               " here: the runtime falls back to its default types and drops mismatched wires.");
      flexible_inputs[port.usd_name()] = kind;
    }
    for (const auto& port : component.ports) {
      const auto* property = property_of_node(node, port);
      const auto full = path + "." + port.usd_name();
      Kind kind = port.flexible ? Kind::Unknown : port.kinds[0];
      if (!port.output && port.flexible) kind = flexible_inputs[port.usd_name()];
      if (port.output && port.flexible) {
        // Not in the .ogn files: which forms a component has. Taken to follow its
        // flexible inputs: one type, or a number widened to their one vector size.
        std::set<Kind> candidates;
        for (const auto& [name, input] : flexible_inputs) if (port.accepts(input)) candidates.insert(input);
        int width = 0; bool mixed = false;
        for (auto candidate : candidates) {
          const auto size = vector_size(candidate);
          if (!size) { mixed = candidates.size() > 1; continue; }
          if (size > 1) { if (width > 1 && width != size) mixed = true; width = std::max(width, size); }
          else width = std::max(width, 1);
        }
        if (candidates.empty()) kind = Kind::Float;
        else if (candidates.size() == 1) kind = *candidates.begin();
        else if (!mixed && width) kind = width == 1 ? Kind::Float : width == 2 ? Kind::Float2 : width == 3 ? Kind::Float3 : Kind::Float4;
        else {
          kind = *candidates.begin();
          std::string list;
          for (const auto& [name, input] : flexible_inputs) list += (list.empty() ? "" : ", ") + name.substr(7) + " " + kind_name(input);
          report("error", "type_conflict", node.name, port.usd_name(), "Its inputs have types no form of " + component.ui_name + " combines (" + list + ").");
        }
      }
      kinds[port.usd_name()] = kind;
      bool connected = false;
      if (property && port.kinds[0] == Kind::Prim && !port.flexible) {
        if (property->connections.size() > 1) {
          if (property->connections.size() != 2)
            report("error", "prim_targets", node.name, property->name, "Has " + std::to_string(property->connections.size()) + " targets: the runtime takes one constant target, or a constant and a wire.");
          const auto& source = property->connections.back().path;
          const auto found = property_kinds.find(source);
          if (found == property_kinds.end()) {
            if (result.loaded.count(name_of(prim_of(source))))
              report("error", "source_missing", node.name, property->name, "Wired to " + property_of(source) + ", which " + name_of(prim_of(source)) + " does not have.");
            else if (component_of.count(prim_of(source)))
              report("error", "source_not_loaded", node.name, property->name, "Wired to " + name_of(prim_of(source)) + ", which the runtime drops (see its problem).");
          } else if (found->second != Kind::Prim) {
            report("error", "type_mismatch", node.name, property->name, std::string("Wired to a ") + kind_name(found->second) + ": the runtime ignores the wire.");
          } else { connected = true; result.sources[node.name][property->name] = source; }
        } else if (property->connections.size() == 1) {
          const auto& target = property->connections[0];
          if (graph.anchor.empty())
            report("error", "prim_outside", node.name, property->name, graph.global ? "A global graph has no replacement to target prims in." :
                   "The graph is not in a replacement, so the target cannot be found.");
          else if (!has_prefix(target.path, graph.anchor) && target.path != graph.anchor)
            report("error", "prim_outside", node.name, property->name, target.path + " is outside " + name_of(graph.anchor) + ": the runtime only finds prims of the graph's own replacement.");
          else if (!target.prim_exists && target.path != graph.anchor)
            report("error", "prim_missing", node.name, property->name, target.path + " does not exist.");
          else if (!port.prim_types.empty() && !target.prim_type.empty()) {
            static const std::map<std::string, std::vector<std::string>> usd_names{
              {"UsdGeomMesh", {"Mesh"}}, {"UsdLuxSphereLight", {"SphereLight"}}, {"UsdLuxCylinderLight", {"CylinderLight"}},
              {"UsdLuxDiskLight", {"DiskLight"}}, {"UsdLuxDistantLight", {"DistantLight"}}, {"UsdLuxRectLight", {"RectLight"}},
              {"OmniGraph", {"OmniGraph"}}};
            bool fits = false;
            for (const auto& allowed : port.prim_types) {
              const auto names = usd_names.find(allowed);
              if (allowed == target.prim_type || (names != usd_names.end() &&
                  std::find(names->second.begin(), names->second.end(), target.prim_type) != names->second.end())) fits = true;
            }
            if (!fits) report("warning", "prim_type", node.name, property->name, "Targets a " + target.prim_type + "; " + component.ui_name + " expects a " + port.prim_types[0] + ".");
          }
        } else if (!port.output && !port.optional && !port.output_only) {
          report("warning", "no_target", node.name, port.usd_name(), "Has no target prim: " + component.ui_name + " has nothing to act on.");
        }
      } else if (property) {
        if (const auto* connection = effective(*property)) {
          const auto found = property_kinds.find(connection->path);
          if (found == property_kinds.end()) {
            if (result.loaded.count(name_of(prim_of(connection->path))))
              report("error", "source_missing", node.name, property->name, "Wired to " + property_of(connection->path) + ", which " +
                     name_of(prim_of(connection->path)) + " does not have: the runtime ignores the wire.");
            else if (component_of.count(prim_of(connection->path)))
              report("error", "source_not_loaded", node.name, property->name, "Wired to " + name_of(prim_of(connection->path)) +
                     ", which the runtime drops (see its problem): the input uses its own value.");
          } else if (found->second != kind) {
            report("error", "type_mismatch", node.name, property->name, std::string("A ") + kind_name(found->second) + " wired into a " + kind_name(kind) + ": the runtime ignores the wire.");
          } else {
            connected = true;
            result.sources[node.name][property->name] = connection->path;
            const auto source_component = component_of.find(prim_of(connection->path));
            const auto* source_port = source_component == component_of.end() ? nullptr : source_component->second->find(property_of(connection->path));
            if (source_port && !source_port->output && !source_port->output_only)
              report("warning", "source_is_input", node.name, property->name, "Reads the input " + source_port->name + " of " + name_of(prim_of(connection->path)) +
                     ", which RTX Remix Toolkit does not offer as a source. Wire an output or a Constant node.");
          }
        }
        if (!connected && property->has_value && !port.flexible) {
          if (!usd_type_fits(kind, property->usd_type))
            report("error", "value_type", node.name, property->name, "Stored as " + property->usd_type + ", which the runtime cannot read as " + kind_name(kind) + ": it uses the default.");
          else if (property->usd_type == "token" && property->value.is_string()) {
            const auto text = property->value.get<std::string>();
            if (kind == Kind::Enum && !port.allowed_tokens.empty() &&
                std::find(port.allowed_tokens.begin(), port.allowed_tokens.end(), text) == port.allowed_tokens.end())
              report("warning", "bad_enum", node.name, property->name, "\"" + text + "\" is not one of its choices: the runtime uses the default.");
            if (kind == Kind::Hash && !text.empty() && !valid_hash_text(text))
              report("warning", "bad_hash", node.name, property->name, "\"" + text + "\" is not a hash (0x and up to 16 hex digits): the runtime uses the default.");
          }
        }
      }
      if (!connected) property_kinds[full] = kind;
      else property_kinds[full] = property_kinds[result.sources[node.name][property->name]];
    }
    result.order.push_back(node.name);
  }

  // Option names and game value keys against the runtime's catalogue
  // (remix-logic-catalogue.json options and gameValues). Only a name typed in
  // is checked; a wired one is known only while the graph runs.
  static const std::string prefix = "lightspeed.trex.logic.";
  auto typed_text = [&](const Node& node, const char* name) -> std::optional<std::string> {
    const auto found = node.properties.find(name);
    if (found == node.properties.end()) return std::string();
    const auto& property = found->second;
    if (result.sources.count(node.name) && result.sources[node.name].count(name)) return std::nullopt;
    if (effective(property)) return std::nullopt;
    return property.has_value && property.value.is_string() ? property.value.get<std::string>() : std::string();
  };
  bool option_writes = false;
  for (const auto& path : order) {
    const auto& node = *by_path[path];
    if (node.type.rfind(prefix, 0)) continue;
    const auto cls = node.type.substr(prefix.size());
    const bool option_write = cls.rfind("RtxOptionWrite", 0) == 0, option_read = cls.rfind("RtxOptionRead", 0) == 0;
    const bool value_write = cls.rfind("GameValueWrite", 0) == 0, value_read = cls.rfind("GameValueRead", 0) == 0;
    option_writes = option_writes || option_write;
    if ((option_write || option_read) && !catalogue.options().empty()) {
      const auto name = typed_text(node, "inputs:optionName");
      if (!name) continue;
      if (name->empty()) {
        if (option_write) report("warning", "no_option_name", node.name, "inputs:optionName", "No option name: the runtime refuses the write.");
        continue;
      }
      const auto* option = catalogue.option(*name);
      if (!option) {
        report(option_write ? "error" : "warning", "unknown_option", node.name, "inputs:optionName", "\"" + *name + "\" is not an RTX option of this runtime" +
               std::string(option_write ? ": it refuses the write." : ": the component outputs 0 (or false) and logs a warning."));
        continue;
      }
      if (!option_write) continue;
      // Which option types each write component's socket takes (RemixLogic.md, Option Writes).
      static const std::map<std::string, std::set<std::string>> types{
        {"RtxOptionWriteBool", {"bool"}}, {"RtxOptionWriteNumber", {"float", "int"}}, {"RtxOptionWriteVector2", {"float2", "int2"}},
        {"RtxOptionWriteVector3", {"float3"}}, {"RtxOptionWriteColor3", {"float3"}}, {"RtxOptionWriteColor4", {"float4"}}};
      const auto socket = types.find(cls);
      if (option->write_class == "refused")
        report("error", "option_refused", node.name, "inputs:optionName", *name + " cannot be written by a graph" +
               (option->write_reason.empty() ? std::string(".") : ": " + option->write_reason) + " The runtime refuses the write.");
      else if (socket != types.end() && !socket->second.count(option->type))
        report("error", "option_type", node.name, "inputs:optionName", *name + " is a " + option->type + " option, which " +
               by_path[path]->name + " (" + cls + ") cannot write: the runtime refuses the write.");
      else if (option->write_class == "costly")
        report("warning", "option_costly", node.name, "inputs:optionName", *name + " is costly to change" +
               (option->write_reason.empty() ? std::string(".") : ": " + option->write_reason));
    }
    if ((value_write || value_read) && !catalogue.game_values().empty()) {
      const auto key = typed_text(node, "inputs:key");
      if (!key || key->empty()) continue;
      const auto* value = catalogue.game_value(*key);
      if (!value || value->key == "*") {
        // "*" is any key a RemixFx effect binds; it says nothing about this one.
        if (key->rfind("__", 0) == 0)
          report("warning", "unknown_game_value", node.name, "inputs:key", "\"" + *key + "\" is in a namespace the runtime reserves, but it reads no such key. Check the spelling.");
        else
          report("note", "unknown_game_value", node.name, "inputs:key", "The runtime itself does not read \"" + *key +
                 "\": only a game plugin, a RemixFx effect or another graph gives it meaning. Use the prefix logic. for values only graphs share.");
        continue;
      }
      if (value->key.back() == '*') continue;
      const std::string socket = cls.size() > 4 && cls.compare(cls.size() - 4, 4, "Bool") == 0 ? "bool" :
                                 cls.size() > 6 && cls.compare(cls.size() - 6, 6, "Number") == 0 ? "number" : "text";
      if (socket != value->type)
        report("warning", "game_value_type", node.name, "inputs:key", "\"" + *key + "\" holds " + (value->type == "text" ? std::string("text") : "a " + value->type) +
               " (" + value->meaning + ")" + (value_read ? std::string(" This component reads it as ") : std::string(" This component writes ")) +
               (socket == "text" ? "text." : "a " + socket + "."));
    }
  }
  if (option_writes)
    report("note", "option_writes_switch", "", "", "Rtx Option Write components write only while rtx.graph.enableOptionWrites is on, and it is off by default.");
  return result;
}

Json describe(const Graph& graph, const Catalogue& catalogue) {
  const auto analysis = analyze(graph, catalogue);
  Json nodes = Json::array();
  std::map<std::string, std::string> name_by_path;
  for (const auto& node : graph.nodes) name_by_path[node.path] = node.name;
  auto connection_json = [&](const std::string& path) -> Json {
    const auto prim = prim_of(path);
    const auto found = name_by_path.find(prim);
    return {{"path", path}, {"node", found == name_by_path.end() ? Json() : Json(found->second)}, {"port", property_of(path)}};
  };
  for (const auto& node : graph.nodes) {
    const auto* component = node.has_type ? catalogue.find(node.type) : nullptr;
    const auto kinds = analysis.kinds.find(node.name);
    const auto sources = analysis.sources.find(node.name);
    Json ports = Json::array();
    std::set<std::string> described;
    if (component) {
      for (const auto& port : component->ports) {
        auto json = port.json();
        const auto property = node.properties.find(port.usd_name());
        json["kind"] = kinds != analysis.kinds.end() && kinds->second.count(port.usd_name()) ? kind_name(kinds->second.at(port.usd_name())) : kind_name(port.kind());
        json["declared"] = property != node.properties.end();
        json["authored"] = property != node.properties.end() && property->second.has_value;
        json["value"] = property != node.properties.end() && property->second.has_value ? property->second.value : Json();
        json["usd_type"] = property != node.properties.end() ? property->second.usd_type : std::string();
        Json wires = Json::array(), targets = Json::array();
        if (property != node.properties.end()) {
          if (property->second.relationship) {
            const auto& list = property->second.connections;
            if (list.size() == 1) targets.push_back(list[0].path);
            else if (list.size() > 1) { targets.push_back(list[0].path); wires.push_back(connection_json(list.back().path)); }
          } else for (const auto& c : property->second.connections) wires.push_back(connection_json(c.path));
        }
        json["connections"] = wires;
        if (port.kinds[0] == Kind::Prim) json["targets"] = targets;
        json["source"] = Json();
        if (sources != analysis.sources.end())
          if (const auto source = sources->second.find(port.usd_name()); source != sources->second.end()) json["source"] = connection_json(source->second);
        ports.push_back(json);
        described.insert(port.usd_name());
      }
    }
    Json extra = Json::array();
    for (const auto& [name, property] : node.properties) {
      if (described.count(name)) continue;
      Json wires = Json::array();
      for (const auto& c : property.connections) wires.push_back(connection_json(c.path));
      extra.push_back({{"name", name}, {"usd_type", property.relationship ? "rel" : property.usd_type},
        {"value", property.has_value ? property.value : Json()}, {"connections", wires}});
    }
    Json item{{"name", node.name}, {"path", node.path}, {"type", node.type}, {"known", component != nullptr},
      {"loaded", analysis.loaded.count(node.name) > 0}, {"version", node.version ? Json(*node.version) : Json()},
      {"ports", ports}, {"other_properties", extra},
      {"position", node.position ? Json::array({node.position->first, node.position->second}) : Json()}};
    if (component) {
      item["label"] = component->ui_name; item["category"] = component->category;
      item["description"] = component->description; item["catalogue_version"] = component->version;
    } else item["label"] = node.name;
    nodes.push_back(item);
  }
  Json frames = Json::array();
  for (const auto& frame : graph.frames)
    frames.push_back({{"name", frame.name}, {"path", frame.path}, {"description", frame.description}, {"color", frame.color},
      {"position", frame.position ? Json::array({frame.position->first, frame.position->second}) : Json()},
      {"size", frame.size ? Json::array({frame.size->first, frame.size->second}) : Json()}});
  Json problems = Json::array();
  for (const auto& problem : analysis.problems) problems.push_back(problem.json());
  return {{"path", graph.path}, {"name", name_of(graph.path)}, {"anchor", graph.anchor}, {"global", graph.global},
    {"nodes", nodes}, {"frames", frames}, {"problems", problems}, {"order", analysis.order},
    {"valid", !analysis.has_errors()}};
}
}
