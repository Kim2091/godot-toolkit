extends SceneTree
const Catalog = preload("res://scripts/asset_catalog.gd")
var failures := 0

func check(condition: bool, message: String) -> void:
	if not condition:
		push_error(message); failures += 1

func write(path: String, contents: String) -> void:
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	var file := FileAccess.open(path, FileAccess.WRITE); file.store_string(contents)

func _initialize() -> void:
	var root := ProjectSettings.globalize_path("res://../.work/library_tests/" + str(Time.get_ticks_usec()))
	# Earlier versions gave every asset a folder of its own; those stay visible.
	var legacy := "assets/original/asset.usda"
	write(root.path_join(legacy), "unchanged asset")
	write(root.path_join("assets/Crate.usda"), "#usda 1.0\n(\n    customLayerData = {\n        dictionary remix_studio_ingestion = {\n            string source = \"C:/source/crate.fbx\"\n            string[] warnings = [\"first\", \"second\"]\n        }\n    }\n)\n")
	write(root.path_join("assets/Crate_0_albedo.dds"), "texture")
	write(root.path_join("assets/.thumbnails/cache.png"), "hidden")
	write(root.path_join("mod.usda"), "unchanged reference")
	var catalog := Catalog.new(); catalog.open_project(root)
	check(catalog.entries.has("assets/Crate.usda") and catalog.entries["assets/Crate.usda"].folder == "", "USD files at the root are assets")
	check(not catalog.entries.has("assets/Crate_0_albedo.dds"), "Textures are not assets")
	check(catalog.folders.has("assets/original") and catalog.entries[legacy].folder == "assets/original", "Folders are the directories on disk")
	check(catalog.entries[legacy].name == "original", "A legacy asset.usda is named after its folder")
	check(not catalog.folders.has("assets/.thumbnails"), "Hidden folders stay out of the library")
	var info := catalog.ingestion_info("assets/Crate.usda")
	check(info.get("source") == "C:/source/crate.fbx" and info.get("warnings") == ["first", "second"], "Ingestion details are read from the asset's layer data")
	var parent := catalog.create_folder("Nature")
	var child := catalog.create_folder("Trees", parent)
	check(parent == "assets/Nature" and child == "assets/Nature/Trees", "Folders are created on disk")
	check(DirAccess.dir_exists_absolute(root.path_join("assets/Nature/Trees")), "Nested folder exists on disk")
	check(catalog.create_folder("Nature").is_empty(), "An existing folder cannot be created again")
	check(catalog.create_folder("a/b").is_empty() and catalog.create_folder(".hidden").is_empty(), "Folder names cannot contain separators or hide themselves")
	check(catalog.folder_for_directory(root.path_join("assets/Nature/Trees")) == child, "Absolute directories map to their folder")
	check(catalog.folder_for_directory(root.path_join("assets")) == "", "The assets directory is the root folder")
	write(root.path_join("assets/Nature/Trees/Oak.usda"), "#usda 1.0\n")
	catalog.discover()
	check(catalog.query(child).size() == 1 and catalog.query("", "oak").size() == 1, "Assets are listed by folder and found by search")
	check(not catalog.remove_folder(parent), "A folder with contents cannot be removed")
	DirAccess.remove_absolute(root.path_join("assets/Nature/Trees/Oak.usda"))
	catalog.discover()
	check(catalog.remove_folder(child) and not DirAccess.dir_exists_absolute(root.path_join("assets/Nature/Trees")), "Empty folders can be removed")
	check(FileAccess.get_file_as_string(root.path_join(legacy)) == "unchanged asset" and FileAccess.get_file_as_string(root.path_join("mod.usda")) == "unchanged reference", "The library must not touch asset files or references")
	print("Asset catalog: %d failures" % failures)
	quit(1 if failures else 0)
