extends SceneTree
# The layer panel: mod.usda and its sublayers as a tree, the selected one taking
# edits, and the Capture / Scene / Layers sections resizable.
const Sessions = preload("res://scripts/project_sessions.gd")
var app: Control
var failures := 0

func check(condition: bool, message: String) -> void:
	if not condition:
		push_error(message); failures += 1

func settle() -> void:
	for i in 3: await process_frame

func items(tree: Tree) -> Array:
	var result := []
	var stack: Array = [tree.get_root()]
	while not stack.is_empty():
		var item: TreeItem = stack.pop_back()
		if item == null: continue
		if item != tree.get_root(): result.append(item)
		for child in item.get_children(): stack.append(child)
	return result

func named(tree: Tree, text: String) -> TreeItem:
	for item in items(tree):
		if item.get_text(0) == text: return item
	return null

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	var directory := ProjectSettings.globalize_path("res://../.work/layer-panel/" + str(Time.get_ticks_usec())).simplify_path()
	app = load("res://main.tscn").instantiate()
	app.sessions = Sessions.new(directory.path_join("recent.json"))
	root.add_child(app)
	app.render_toggle.button_pressed = false
	check(app.layer_new_button.disabled and (app.layer_tree.get_root() == null or app.layer_tree.get_root().get_child_count() == 0), "Layer controls need an open project")
	var project := directory.path_join("project/project.usda")
	app._command({"op": "create", "capture": app.root_directory.path_join("tests/fixtures/capture.usda"), "path": project})
	await settle()
	var mod := named(app.layer_tree, "mod.usda")
	check(mod != null and items(app.layer_tree).size() == 1 and mod.is_selected(0), "The tree shows mod.usda alone, as the authoring layer")
	check(named(app.layer_tree, "project.usda") == null and named(app.layer_tree, "capture.usda") == null, "The project file and captures are not layers to author into")
	check(not app.layer_new_button.disabled and app.layer_remove_button.disabled, "mod.usda takes new layers but cannot be removed")
	var mod_id: String = mod.get_metadata(0)
	app._command({"op": "create_sublayer", "parent": mod_id, "path": directory.path_join("project/props.usda")})
	await settle()
	var props := named(app.layer_tree, "props.usda")
	check(props != null and props.get_parent() == named(app.layer_tree, "mod.usda") and props.is_selected(0), "A new layer sits under mod.usda and takes edits")
	check(not app.layer_remove_button.disabled, "A sublayer can be removed")
	# Selecting a layer in the tree makes it the authoring layer.
	var mod_item := named(app.layer_tree, "mod.usda")
	mod_item.select(0)
	await settle()
	check(app._selected_layer().get("name") == "mod.usda", "Selecting a layer in the tree authors into it")
	named(app.layer_tree, "props.usda").select(0)
	await settle()
	app._command({"op": "remove_sublayer", "layer": app._selected_layer().id})
	await settle()
	check(named(app.layer_tree, "props.usda") == null and named(app.layer_tree, "mod.usda").is_selected(0), "Removing a layer returns authoring to its parent")
	check(FileAccess.file_exists(directory.path_join("project/props.usda")), "Removing a layer keeps its file")
	app._command({"op": "undo"})
	await settle()
	check(named(app.layer_tree, "props.usda") != null, "Undo restores a removed layer")
	# Captures, Scene and Layers are split panes the user can resize.
	var splits := app.find_children("*", "VSplitContainer", true, false)
	check(splits.any(func(split: Node): return app.capture_list.get_parent().get_parent() == split), "The capture section is a resizable pane")
	check(splits.any(func(split: Node): return app.layer_tree.get_parent().get_parent() == split), "The layer section is a resizable pane")
	print("Layer panel: %d failures; artifacts: %s" % [failures, directory])
	quit(1 if failures else 0)
