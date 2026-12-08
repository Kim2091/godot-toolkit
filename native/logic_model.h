#pragma once
// Remix Logic without USD: the component catalogue, a graph as the runtime's
// parser sees it, type resolution and the validator. native/logic.h reads and
// writes the USD side. Kept free of USD so tests/logic_model_tests.cpp runs
// without it.
//
// The rules follow RTX Remix's graph parser (dxvk-remix dev @ e79177d6,
// src/dxvk/rtx_render/graph/rtx_graph_usd_parser.cpp and rtx_mod_usd.cpp
// processReplacementRecursive); each problem names the parser behaviour it
// predicts.
#include <nlohmann/json.hpp>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace editor::logic {
using Json = nlohmann::json;

// A property's type as the runtime resolves it (RtComponentPropertyType).
// NumberOrVector and Any are the flexible types; Unknown is an OGN type the
// toolkit does not know.
enum class Kind { Bool, Float, Float2, Float3, Float4, Enum, String, AssetPath, Hash, Prim, NumberOrVector, Any, Unknown };
const char* kind_name(Kind kind);
// The kind of one OGN type string ("float[3]", "token", "target"...). token_category
// is the property's metadata.tokenCategory ("Enum", "String", "AssetPath", "Hash").
Kind kind_from_ogn(const std::string& type, const std::string& token_category, bool has_allowed_tokens);
// The USD attribute type the toolkit writes for a concrete kind ("float3", "token"...),
// "rel" for a prim target. Flexible kinds are written as "token", as RTX Remix Toolkit does.
const char* usd_type_for(Kind kind);
// Whether the runtime's getPropertyValue reads an attribute of this USD type into
// the kind without "type mismatch". Every kind also takes a token holding text.
bool usd_type_fits(Kind kind, const std::string& usd_type);
// The parser's type for a flexible property from its attribute's USD type (and
// its token text when the type is "token"); Kind::Unknown when the parser would
// fall back with a warning.
Kind kind_from_usd_type(const std::string& usd_type);
// GraphUsdParser::inferTypeFromTokenString, kept as it is: "true" and "false"
// contain an 'e' and so read as numbers.
Kind kind_from_token_text(const std::string& text);

struct Port {
  std::string name;          // without the inputs:/outputs: prefix
  bool output = false;
  std::vector<Kind> kinds;   // one for a fixed type; several (or Any) for a flexible one
  bool flexible = false;
  Json default_value;        // null when the schema has none (targets, flexible types)
  std::string token_category;
  std::vector<std::string> allowed_tokens;
  bool output_only = false;  // an input other nodes may read, as a Const node's value
  bool optional = false;
  bool color = false;
  std::string ui_name, description;
  Json limits = Json::object();  // hardMin, hardMax, softMin, softMax, uiStep
  std::vector<std::string> prim_types;  // filterPrimTypes
  std::string usd_name() const { return (output ? "outputs:" : "inputs:") + name; }
  Kind kind() const { return flexible ? (kinds.size() == 1 ? kinds[0] : Kind::NumberOrVector) : kinds.at(0); }
  bool accepts(Kind kind) const;
  Json json() const;
};

struct Component {
  std::string type;  // lightspeed.trex.logic.<Class>
  std::string ui_name, description, category;
  int version = 1;
  std::vector<Port> ports;  // inputs, then outputs, in schema order
  const Port* find(const std::string& usd_name) const;
  // The default prim name for a new node: the class in snake case.
  std::string node_name() const;
  Json json() const;
};

// An RTX option as the runtime's catalogue lists it, with the class of write a
// graph may make to it (rtx_graph_option_write_policy.h classifyOptionWrite).
struct OptionInfo {
  std::string name;
  std::string type;           // "bool", "int", "float", "float2", "float3", "float4", "int2", "string", "hash set"...
  std::string default_value;  // in .conf syntax
  std::string write_class;    // "blend", "step", "costly" or "refused"
  bool blends = false;
  std::string write_reason, description;
  Json json() const;
};
// A game value key the runtime reads (rtx_graph_game_values.inl). A key ending
// in '*' is a pattern.
struct GameValueInfo {
  std::string key;
  std::string type;  // "number", "bool" or "text"
  std::string meaning, reader, enabled_by;
  bool matches(const std::string& name) const;
  Json json() const;
};

class Catalogue {
public:
  // One .ogn document: {"lightspeed.trex.logic.X": {...}}.
  void add_ogn(const Json& document);
  // Every *.ogn file in a folder, searched recursively. A remix-logic-catalogue.json
  // in the folder adds its features, options and game values.
  static Catalogue from_folder(const std::filesystem::path& folder);
  // The runtime's remix-logic-catalogue.json: {"meta": {...}, "components":
  // [{"<type>": <ogn body>}, ...], "options": [...], "gameValues": [...]}.
  // "components" may also be one object of every type. A bare .ogn document
  // ({"lightspeed.trex.logic.X": {...}}) is read as one component; any other
  // shape throws.
  static Catalogue from_json(const Json& document);
  const Component* find(const std::string& type) const;
  bool empty() const { return components_.empty(); }
  size_t size() const { return components_.size(); }
  // meta.features of the catalogue JSON; empty when the catalogue came from .ogn files alone.
  const std::map<std::string, bool>& features() const { return features_; }
  // A feature's state, or nullopt when the catalogue does not say.
  std::optional<bool> feature(const std::string& name) const;
  // Empty when the catalogue came from .ogn files alone: then option names and
  // game value keys are not checked.
  const std::map<std::string, OptionInfo>& options() const { return options_; }
  const OptionInfo* option(const std::string& name) const;
  const std::vector<GameValueInfo>& game_values() const { return game_values_; }
  const GameValueInfo* game_value(const std::string& key) const;
  Json json() const;
  std::string source;
private:
  void add_runtime_sections(const Json& document);
  std::map<std::string, Component> components_;
  std::map<std::string, bool> features_;
  std::map<std::string, OptionInfo> options_;
  std::vector<GameValueInfo> game_values_;
};

// A graph as read from USD. Paths are absolute USD paths.
struct Connection {
  std::string path;          // <node>.<property>, or a prim path for a constant target
  bool prim_exists = true;   // the prim it names exists on the stage
  std::string prim_type;     // that prim's type name
};
struct Property {
  std::string name;          // full USD name, inputs:x
  bool relationship = false;
  std::string usd_type;      // attribute type name ("float", "token"...); empty for a relationship
  bool has_value = false;    // a default value is authored
  Json value;                // that value (tokens and asset paths as strings)
  std::vector<Connection> connections;  // attribute connections, or relationship targets, in order
};
struct Node {
  std::string name, path;
  std::string prim_type = "OmniGraphNode";
  bool has_type = false;      // node:type exists
  std::string type;           // its value
  std::optional<int> version; // node:typeVersion
  std::map<std::string, Property> properties;  // inputs:* and outputs:*
  std::optional<std::pair<double, double>> position;  // ui:nodegraph:node:pos
};
struct Frame {  // a Backdrop prim
  std::string name, path, description;
  std::optional<std::pair<double, double>> position, size;
  Json color;  // [r, g, b] or null
};
struct Graph {
  std::string path;
  std::string anchor;        // the replacement root (/RootNode/meshes/mesh_<hash> or lights), or empty
  bool global = false;       // under /RootNode/logic (Remix Plus global graphs, plan RL 4)
  std::string point_instancer;  // an ancestor PointInstancer, if any
  std::vector<Node> nodes;   // active OmniGraphNode children, in prim order
  std::vector<Frame> frames;
};

struct Problem {
  std::string severity;  // "error": the runtime drops or ignores something; "warning": it loads, maybe not as meant; "note"
  std::string code;
  std::string node;      // node name, or empty for the graph
  std::string port;      // full property name, or empty
  std::string message;
  Json json() const;
};

// Resolved types and the parser's load order.
struct Analysis {
  std::vector<Problem> problems;
  std::vector<std::string> order;  // loaded nodes, in the order the runtime runs them
  std::set<std::string> loaded;    // nodes the runtime loads
  std::map<std::string, std::map<std::string, Kind>> kinds;  // node -> property -> resolved kind
  std::map<std::string, std::map<std::string, std::string>> sources;  // node -> input -> source "<node>.<property>" the runtime uses
  bool has_errors() const;
};
Analysis analyze(const Graph& graph, const Catalogue& catalogue);

// The graph as the editor shows it: nodes with their schema ports, values,
// resolved kinds and wires, frames, problems.
Json describe(const Graph& graph, const Catalogue& catalogue);

// Formats a hash value as RTX Remix writes it: 0x and 16 upper-case hex digits.
// Accepts a number or a string of 1 to 16 hex digits with or without 0x.
std::optional<std::string> hash_token(const Json& value);
}
