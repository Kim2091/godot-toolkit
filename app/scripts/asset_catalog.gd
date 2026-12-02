extends RefCounted
# The asset library is the project's assets folder on disk: folders are real
# directories and every USD file in them is an asset. Ingestion writes into
# whichever folder is chosen, so what the library shows is where files are.

signal changed
signal error(message: String)

const ROOT := "assets"
const USD_EXTENSIONS := ["usd", "usda", "usdc"]

var project_directory := ""
# Folder id (project-relative path, "" for the assets root) -> {name, parent}.
var folders: Dictionary = {}
# Asset id (project-relative path of the USD file) -> {name, folder, kind}.
var entries: Dictionary = {}
var kinds: Dictionary = {}
var last_error := ""

func open_project(directory: String) -> void:
	project_directory = directory
	folders = {}; entries = {}; kinds = {}; last_error = ""
	discover()

func root_path() -> String:
	return project_directory.path_join(ROOT)

func folder_directory(id: String) -> String:
	return project_directory.path_join(ROOT if id.is_empty() else id)

func folder_for_directory(path: String) -> String:
	# The folder id of an absolute directory inside the library, or "" for the root.
	var relative := _relative(path.simplify_path())
	return relative if folders.has(relative) else ""

func discover() -> void:
	folders = {}; entries = {}
	if project_directory.is_empty():
		changed.emit()
		return
	if DirAccess.dir_exists_absolute(root_path()):
		_scan(ROOT, "")
	changed.emit()

func _scan(directory: String, folder: String) -> void:
	var absolute := project_directory.path_join(directory)
	for name in DirAccess.get_directories_at(absolute):
		if name.begins_with("."):
			continue
		var id := directory + "/" + name
		folders[id] = {"name": name, "parent": folder}
		_scan(id, id)
	for file in DirAccess.get_files_at(absolute):
		if file.begins_with(".") or file.get_extension().to_lower() not in USD_EXTENSIONS:
			continue
		var id := directory + "/" + file
		# Assets from earlier versions sit alone in a folder as asset.usda: name them after it.
		var name := file.get_basename()
		if name == "asset" and not folder.is_empty():
			name = folders[folder].name
		entries[id] = {"name": name, "folder": folder, "kind": kinds.get(id, "unknown")}

func _relative(path: String) -> String:
	var base := project_directory.simplify_path().trim_suffix("/") + "/"
	return path.trim_prefix(base) if path.begins_with(base) else ""

func available(id: String) -> bool:
	return entries.has(id) and FileAccess.file_exists(project_directory.path_join(id))

func absolute_path(id: String) -> String:
	return project_directory.path_join(id) if entries.has(id) else ""

func id_for_path(path: String) -> String:
	return _relative(path.simplify_path())

func ingestion_info(id: String) -> Dictionary:
	# Where an ingested asset came from: recorded in its own layer data, or, for
	# assets from earlier versions, in an ingestion.json beside asset.usda.
	var path := absolute_path(id)
	if path.is_empty() or not FileAccess.file_exists(path):
		return {}
	var legacy := path.get_base_dir().path_join("ingestion.json")
	if path.get_file() == "asset.usda" and FileAccess.file_exists(legacy):
		var metadata = JSON.parse_string(FileAccess.get_file_as_string(legacy))
		return metadata if metadata is Dictionary else {}
	if path.get_extension().to_lower() != "usda":
		return {}
	var file := FileAccess.open(path, FileAccess.READ)
	if file == null:
		return {}
	var header := file.get_buffer(mini(file.get_length(), 16384)).get_string_from_utf8()
	var block := RegEx.create_from_string("dictionary remix_studio_ingestion = \\{([^}]*)\\}").search(header)
	if block == null:
		return {}
	var result := {"warnings": []}
	var source := RegEx.create_from_string("string source = \"((?:[^\"\\\\]|\\\\.)*)\"").search(block.get_string(1))
	if source != null:
		result["source"] = source.get_string(1).c_unescape()
	var warnings := RegEx.create_from_string("string\\[\\] warnings = \\[(.*)\\]").search(block.get_string(1))
	if warnings != null:
		for warning in RegEx.create_from_string("\"((?:[^\"\\\\]|\\\\.)*)\"").search_all(warnings.get_string(1)):
			result.warnings.append(warning.get_string(1).c_unescape())
	return result

func _valid_name(value: String) -> bool:
	return not value.strip_edges().is_empty() and value not in [".", ".."] and not value.begins_with(".") \
		and not value.contains("/") and not value.contains("\\") and value.is_valid_filename()

func _report(message: String) -> bool:
	last_error = message
	error.emit(message)
	return false

func create_folder(name: String, parent := "") -> String:
	name = name.strip_edges()
	if not _valid_name(name):
		_report("Choose a folder name without path separators or characters files cannot use.")
		return ""
	if not parent.is_empty() and not folders.has(parent):
		_report("The parent folder no longer exists.")
		return ""
	var path := folder_directory(parent).path_join(name)
	if DirAccess.dir_exists_absolute(path) or FileAccess.file_exists(path):
		_report("A folder or file with that name already exists here.")
		return ""
	if DirAccess.make_dir_recursive_absolute(path) != OK:
		_report("Could not create the folder.")
		return ""
	discover()
	return (ROOT if parent.is_empty() else parent) + "/" + name

func remove_folder(id: String) -> bool:
	if not folders.has(id):
		return false
	var path := folder_directory(id)
	if not DirAccess.get_files_at(path).is_empty() or not DirAccess.get_directories_at(path).is_empty():
		return _report("Only empty folders can be removed. Move or delete their files first.")
	if DirAccess.remove_absolute(path) != OK:
		return _report("Could not remove the folder.")
	discover()
	return true

func set_kind(id: String, kind: String) -> void:
	if kind not in ["mesh", "material"] or kinds.get(id) == kind:
		return
	kinds[id] = kind
	if entries.has(id):
		entries[id].kind = kind
		changed.emit()

func folder_path(id: String) -> String:
	var names := PackedStringArray(["Assets"])
	var parents: Array[String] = []
	while folders.has(id):
		parents.push_front(folders[id].name)
		id = folders[id].parent
	names.append_array(parents)
	return " / ".join(names)

func query(folder := "", search := "", kind := "all") -> Array:
	var result := []
	for id in entries:
		var entry: Dictionary = entries[id]
		if search.is_empty() and entry.folder != folder:
			continue
		if not search.is_empty() and not entry.name.to_lower().contains(search.to_lower()):
			continue
		if kind != "all" and entry.get("kind", "unknown") not in [kind, "unknown"]:
			continue
		result.append(id)
	result.sort_custom(func(a: String, b: String): return entries[a].name.naturalnocasecmp_to(entries[b].name) < 0)
	return result
