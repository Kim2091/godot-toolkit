#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include <pxr/usd/usd/stage.h>
#include "logic_model.h"

namespace editor {
using Json = nlohmann::json;
namespace fs = std::filesystem;

struct Edit {
  std::string label;
  pxr::SdfLayerHandle layer;
  std::string before;
  std::string after;
  bool lights_only = false;
  bool logic_only = false;  // a Remix Logic edit: nothing the viewport draws changes
};

class Document {
public:
  Json dispatch(const Json& request);
  Json describe() const;
  Json scene() const;
  Json inspect(const std::string& path) const;
  void open(const fs::path& path);
  void create(const fs::path& capture, const fs::path& project);
  void save();
  void package(const fs::path& directory);
  void edit(const std::string& label, const std::function<void()>& operation, bool lights_only = false, bool logic_only = false);
  void undo();
  void redo();
  Json ingest(const Json& request);
  pxr::UsdStageRefPtr stage() const { return stage_; }
  uint64_t revision() const { return revision_; }

private:
  Json game_link(const Json& request);
  void export_mod(const fs::path& directory, bool link_assets);
  void require_stage() const;
  void select_layer(const std::string& identifier);
  Json captures() const;
  fs::path capture_directory() const;
  void set_capture_directory(const fs::path& path);
  void select_capture(const fs::path& path, bool add);
  // Replacement sublayers of a mod layer (layers the mod.usda composes), as in the
  // RTX Remix Toolkit's layer panel. The files stay on disk when removed.
  void create_sublayer(const std::string& parent, const fs::path& path);
  void add_sublayer(const std::string& parent, const fs::path& path);
  void remove_sublayer(const std::string& identifier);
  void insert_sublayer(const pxr::SdfLayerHandle& parent, const pxr::SdfLayerHandle& child, const std::string& label);
  pxr::SdfLayerHandle stack_layer(const std::string& identifier) const;
  void keep_edit_target();
  std::string attach_at_origin(const std::string& path, const std::string& parent, bool keep_translation);
  void retain_layers();
  void edit_layer(const std::string& label, const pxr::SdfLayerHandle& layer, const std::function<void()>& operation, bool lights_only = false, bool logic_only = false);
  bool is_light_edit(const Json& request) const;
  void set_property(const Json& request);
  void set_authoring_property(const Json& request, bool reset = false);
  void set_light_type(const Json& request);
  void set_material_model(const Json& request);
  void set_transform(const Json& request);
  std::string anchor_for(const std::string& path) const;
  std::string authored_path(const std::string& path) const;
  std::string authored_asset(const std::string& path) const;
  std::string display_path(const std::string& path, const std::string& context) const;
  std::string parent_path(const std::string& path) const;
  Json parent_candidates(const std::string& path) const;
  std::string set_parent(const Json& request);
  std::string add_reference(const Json& request);
  Json mesh_replacement(const std::string& path) const;
  std::string revert_mesh(const std::string& path);
  std::string add_light(const Json& request);
  Json light_defaults(const std::string& type) const;
  void replace_material(const Json& request);
  void mutate(const Json& request, Json& result);
  // Remix Logic (native/logic.h). The catalogue loads on first use, from the
  // logic_catalogue op's path, else EDITOR_LOGIC_CATALOGUE (a folder of .ogn
  // files or a catalogue JSON file).
  const logic::Catalogue& logic_catalogue();
  Json logic_query(const Json& request);
  void logic_mutate(const Json& request, Json& result);
  // Points the wires and targets of graphs under `to` that named `from` at `to`,
  // after a subtree moved in the edit layer.
  void rewrite_logic_paths(const std::string& to, const std::string& from);
  bool dirty() const;
  pxr::UsdStageRefPtr stage_;
  pxr::SdfLayerHandle edit_layer_;
  fs::path project_path_;
  std::vector<Edit> undo_;
  std::vector<Edit> redo_;
  std::map<std::string, std::string> saved_layers_;
  uint64_t revision_ = 0;
  // Every layer the stage has composed, kept open while the project is: a layer
  // that leaves the stack (removed or undone) keeps its unsaved edits, and the
  // undo history's handles to it stay valid.
  std::set<pxr::SdfLayerRefPtr> retained_layers_;
  bool last_edit_lights_only_ = false;
  bool last_edit_logic_only_ = false;
  logic::Catalogue logic_catalogue_;
};

Json compose_scene(const pxr::UsdStageRefPtr& stage, uint64_t revision);
Json compose_lights(const pxr::UsdStageRefPtr& stage, uint64_t revision);
std::vector<pxr::UsdPrim> material_meshes(const pxr::UsdPrim& material);
Json describe_authoring(const pxr::UsdPrim& prim, const pxr::SdfLayerHandle& edit_layer);
Json compose_material(const pxr::UsdPrim& prim);
Json preview_asset(const fs::path& path);
std::string resolved_texture_path(const pxr::UsdPrim& prim, const char* name);
// Ingested assets record their source here (custom layer data), in place of a sidecar file.
constexpr const char* ingestion_metadata_key = "remix_studio_ingestion";
// AperturePBR modules ship with the RTX Remix runtime and are referenced by name, never copied.
inline bool runtime_mdl_module(const std::string& asset) {
  return asset.find_first_of("/\\") == std::string::npos && asset.rfind("AperturePBR_", 0) == 0 &&
    asset.size() > 4 && asset.compare(asset.size() - 4, 4, ".mdl") == 0;
}
using TextureConverter = std::function<void(const fs::path&, const fs::path&, const std::string&)>;
Json ingest_asset(const Json& request, const fs::path& project_directory,
                  const TextureConverter& convert = {}, const std::function<bool()>& canceled = {});
std::string layer_text(const pxr::SdfLayerHandle& layer);
// Whether the file at path is .usda text whose lines end with CRLF.
bool file_uses_crlf(const fs::path& path);
// Writes a layer to a file. A .usda layer is written with CRLF line ends when
// crlf is set (native/usda_text.h), so a file keeps the line ends it was read with.
void write_layer(const pxr::SdfLayerHandle& layer, const fs::path& path, bool crlf);
// Saves a layer over its file, keeping that file's line ends.
void atomic_save_layer(const pxr::SdfLayerHandle& layer);
}
