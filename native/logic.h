#pragma once
// Remix Logic graphs in USD: reading them into the model of logic_model.h, and
// the edits behind the document's logic_* operations. Edits go to the stage's
// edit target; the document snapshots the layer around each one, so undo and
// redo come from Document::edit.
//
// What is written follows what RTX Remix's parser reads (rtx_graph_usd_parser.cpp)
// and what RTX Remix Toolkit writes (tests/fixtures/logic/upstream): OmniGraph and
// OmniGraphNode prims with NodeGraphNodeAPI, `token node:type`, `int
// node:typeVersion`, every input and output declared as a custom attribute
// (flexible ones as tokens), prim targets as relationships, node positions in
// ui:nodegraph:node:pos, frames as Backdrop prims.
#include "logic_model.h"
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usd/stage.h>
#include <string>
#include <vector>

namespace editor::logic {
// The replacement root a graph path runs under (/RootNode/meshes/mesh_<hash> or
// /RootNode/lights/light_<hash>), or "" when the path is not strictly inside one.
std::string replacement_root(const std::string& path);
constexpr const char* global_root = "/RootNode/logic";

// Every active OmniGraph prim of the stage, also under prims that are only
// overrides (a mod opened on its own has no definitions of its mesh roots).
// Graphs that only compose through a reference (under capture instances) are
// left out: each is listed at the path it is authored at.
std::vector<std::string> graph_paths(const pxr::UsdStageRefPtr& stage);
Graph read_graph(const pxr::UsdPrim& graph);

// Edits. Names are node prim names inside the graph; ports are full property
// names (inputs:x, outputs:y). Each throws with a message for the editor when
// the edit would write something the runtime cannot read.
std::string create_graph(const pxr::UsdStageRefPtr& stage, const std::string& parent, const std::string& name);
void remove_prim(const pxr::UsdStageRefPtr& stage, const pxr::SdfLayerHandle& layer, const std::string& path);
std::string add_node(const pxr::UsdStageRefPtr& stage, const Catalogue& catalogue, const std::string& graph,
                     const std::string& type, const std::string& name, const Json& position);
void remove_nodes(const pxr::UsdStageRefPtr& stage, const pxr::SdfLayerHandle& layer, const std::string& graph, const Json& names);
void set_value(const pxr::UsdStageRefPtr& stage, const pxr::SdfLayerHandle& layer, const Catalogue& catalogue,
               const std::string& graph, const std::string& node, const std::string& port, const Json& value);
void connect(const pxr::UsdStageRefPtr& stage, const Catalogue& catalogue, const std::string& graph,
             const std::string& node, const std::string& port, const std::string& source_node, const std::string& source_port);
void disconnect(const pxr::UsdStageRefPtr& stage, const std::string& graph, const std::string& node, const std::string& port);
void move_nodes(const pxr::UsdStageRefPtr& stage, const std::string& graph, const Json& positions);
std::string set_frame(const pxr::UsdStageRefPtr& stage, const std::string& graph, const Json& request);
// A clipboard of nodes: their types, authored values, prim targets, positions,
// and wires (between the copied nodes by name, others by path).
Json copy_nodes(const pxr::UsdStageRefPtr& stage, const std::string& graph, const Json& names);
std::vector<std::string> paste_nodes(const pxr::UsdStageRefPtr& stage, const Catalogue& catalogue, const std::string& graph,
                                     const Json& clipboard, const Json& offset);
// After a subtree moved from `from` to `to` in `layer`: points the connections and
// relationship targets of the graphs under `to` that named `from` at `to`.
void rewrite_paths(const pxr::SdfLayerHandle& layer, const std::string& to, const std::string& from);
}
