extends SceneTree
# The Remix Logic graph editor (scripts/logic_editor.gd) on a real document,
# without a GPU: a graph is built through the editor (palette, sockets, inline
# editors, frames, copy and paste, delete), saved, and compared with
# tests/fixtures/logic/written/ui_graph.usda; then undone and redone through its
# buttons. Run with -- --record to rewrite that file (review the diff).

const LogicEditor = preload("res://scripts/logic_editor.gd")
const ANCHOR := "/RootNode/meshes/mesh_0123456789ABCDEF"
const INSTANCE_MESH := "/RootNode/instances/inst_0123456789ABCDEF_0/mesh"
var failures := 0
var document: Object
var editor: LogicEditor
var mod_path := ""

func check(condition: bool, message: String) -> void:
	if not condition:
		push_error(message); failures += 1

func execute(data: Dictionary) -> Dictionary:
	var response: Dictionary = document.execute_data(JSON.stringify(data))
	if not response.get("ok", false):
		print("refused: ", data.op, ": ", response.get("error", ""))
		return {}
	return response.get("result", {})

func settle() -> void:
	for i in range(3):
		await process_frame

func text(path: String) -> String:
	return FileAccess.get_file_as_string(path)

func component(type: String) -> Dictionary:
	for item in editor.catalogue:
		if item.type == "lightspeed.trex.logic." + type:
			return item
	return {}

func wired(target: String, port: String, source: String, source_port: String) -> bool:
	for item in editor.described.get("nodes", []):
		if item.name != target:
			continue
		for p in item.ports:
			if p.name == port:
				return p.get("connections", []).any(func(c): return c.get("node") == source and c.get("port") == source_port)
	return false

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	document = ClassDB.instantiate("RemixDocument")
	var directory := ProjectSettings.globalize_path("res://../.work/logic-ui/%d" % Time.get_ticks_usec()).simplify_path()
	mod_path = directory.path_join("mod.usda")
	var created := execute({"op": "create", "capture": ProjectSettings.globalize_path("res://../tests/fixtures/capture.usda"), "path": directory.path_join("project.usda")})
	check(created.has("document"), "Project from the capture fixture")
	editor = LogicEditor.new()
	editor.size = Vector2(1400, 900)
	editor.request = execute
	editor.command = func(data: Dictionary) -> Dictionary:
		var result := execute(data)
		if result.has("document"):
			editor.document_changed(result.document)
		return result
	editor.selection_provider = func(): return INSTANCE_MESH
	root.add_child(editor)
	editor.document_changed(execute({"op": "describe"}).get("document", {}))
	check(editor.catalogue.size() == 80, "The catalogue reaches the palette: %d components" % editor.catalogue.size())
	check(editor.graph_path.is_empty() and editor.graphs.item_count == 0, "No graphs yet")

	# A graph on the selected capture instance's replacement.
	editor.new_graph()
	check(editor.graph_path == ANCHOR + "/LogicGraph", "New graph on the replacement root: " + editor.graph_path)
	check(editor.graphs.item_count == 1, "The graph is listed once")

	# Nodes from the palette, searched by name.
	editor.palette.components = editor.catalogue
	editor.open_palette(Vector2(100, 100))
	editor.palette.search.text = "camera"
	editor.palette.refresh()
	var camera_index := -1
	for i in range(editor.palette.list.item_count):
		if editor.palette.list.get_item_metadata(i).type == "lightspeed.trex.logic.Camera":
			camera_index = i
	check(camera_index >= 0, "The palette finds Camera")
	editor.palette_position = Vector2(0, 0)
	editor.palette._pick(camera_index)
	check(editor.node("camera") != null, "Camera added from the palette")
	editor.add_component(component("MeshProximity"), Vector2(320, 0))
	var proximity := editor.node("mesh_proximity")
	check(proximity != null, "Mesh Proximity added")

	# A wire drawn between two sockets.
	var camera := editor.node("camera")
	editor.graph.connection_request.emit(&"camera", camera.output_index("outputs:position"), &"mesh_proximity", proximity.input_index("inputs:worldPosition"))
	check(wired("mesh_proximity", "inputs:worldPosition", "camera", "outputs:position"), "A socket wire becomes a connection")
	check(editor.graph.get_connection_list().size() == 1, "The wire is drawn")
	# A wire dropped in empty space opens the palette filtered to what takes it,
	# and connects the node picked there.
	proximity = editor.node("mesh_proximity")
	editor.graph.connection_to_empty.emit(&"mesh_proximity", proximity.output_index("outputs:activationStrength"), Vector2(500, 120))
	check(editor.palette.matches().all(func(c): return not LogicPalette_port(c).is_empty()), "The palette lists only components that take a float")
	editor.add_component(component("RtxOptionLayerAction"), Vector2(640, 0))
	check(wired("rtx_option_layer_action", "inputs:blendStrength", "mesh_proximity", "outputs:activationStrength"), "The dropped wire connects the new node")

	# Inline editors: a choice, a prim target from the scene selection, a file path.
	proximity = editor.node("mesh_proximity")
	var easing: OptionButton = proximity.editors["inputs:easingType"]
	var cubic := -1
	for i in range(easing.item_count):
		if easing.get_item_text(i) == "Cubic": cubic = i
	easing.item_selected.emit(cubic)
	proximity = editor.node("mesh_proximity")
	var target_button: Button = proximity.editors["inputs:target"].get_child(1)
	target_button.pressed.emit()
	var action := editor.node("rtx_option_layer_action")
	var config: LineEdit = action.editors["inputs:configPath"]
	config.text_submitted.emit("configs/paranoia.conf")
	var errors: Array = editor.described.problems.filter(func(p): return p.severity == "error")
	check(errors.is_empty(), "The built graph loads: " + str(errors))
	var target_ports: Array = editor.described.nodes.filter(func(n): return n.name == "mesh_proximity")[0].ports.filter(func(p): return p.name == "inputs:target")
	check(target_ports[0].targets == [ANCHOR + "/mesh"], "The selected instance's mesh is targeted as the replacement's: " + str(target_ports[0].targets))

	# Layout: a move, a frame around two nodes.
	camera = editor.node("camera")
	camera.position_offset = Vector2(10, 20)
	camera.selected = true
	editor.graph.end_node_move.emit()
	check(editor.node("camera").position_offset == Vector2(10, 20), "A move is kept")
	await settle()
	editor.node("camera").selected = true
	editor.node("mesh_proximity").selected = true
	editor.frame_text.text = "Where the camera is"
	editor.frame_selection()
	check(editor.described.frames.size() == 1 and editor.described.frames[0].description == "Where the camera is", "A frame around the selection")

	# Copy and paste, duplicate, delete.
	for child in editor.graph.get_children():
		if child is GraphElement and not child.is_queued_for_deletion(): child.selected = child.name == "rtx_option_layer_action"
	editor.graph.copy_nodes_request.emit()
	editor.graph.paste_nodes_request.emit()
	check(editor.node("rtx_option_layer_action_01") != null, "Paste")
	for child in editor.graph.get_children():
		if child is GraphElement and not child.is_queued_for_deletion(): child.selected = child.name == "camera"
	editor.graph.duplicate_nodes_request.emit()
	check(editor.node("camera_01") != null, "Duplicate")
	var doomed: Array[StringName] = [&"camera_01"]
	editor.graph.delete_nodes_request.emit(doomed)
	check(editor.node("camera_01") == null, "Delete")

	# Saved, the mod holds what the editor built.
	execute({"op": "save"})
	var saved := text(mod_path)
	var expected_path := ProjectSettings.globalize_path("res://../tests/fixtures/logic/written/ui_graph.usda")
	if "--record" in OS.get_cmdline_user_args():
		DirAccess.make_dir_recursive_absolute(expected_path.get_base_dir())
		FileAccess.open(expected_path, FileAccess.WRITE).store_string(saved)
		print("Recorded ", expected_path)
	else:
		check(FileAccess.file_exists(expected_path) and saved == text(expected_path), "The saved mod equals tests/fixtures/logic/written/ui_graph.usda (run with -- --record to rewrite it)")

	# Undo and redo through the editor's buttons.
	editor.undo_button.pressed.emit()
	check(editor.node("camera_01") != null, "Undo brings the deleted node back")
	editor.redo_button.pressed.emit()
	check(editor.node("camera_01") == null, "Redo deletes it again")
	execute({"op": "save"})
	check(text(mod_path) == saved, "Undo and redo give the same text")

	# Option names and game value keys complete from the runtime's catalogue.
	check(editor.options.size() == 1785 and editor.game_values.size() == 13, "The catalogue's options and game values reach the editor: %d, %d" % [editor.options.size(), editor.game_values.size()])
	editor.add_component(component("RtxOptionWriteNumber"), Vector2(0, 400))
	var writer := editor.node("rtx_option_write_number")
	check(writer != null and writer.completions.has("inputs:optionName"), "An option write completes its option name")
	var entries: Array = writer.completions.get("inputs:optionName", [])
	check(entries.any(func(e): return e.text == "rtx.particles.skyAmbientScale") and not entries.any(func(e): return e.text == "rtx.enableRayReconstruction"),
		"Number options only, without those the runtime refuses to write")
	var name_field: LineEdit = writer.editors["inputs:optionName"]
	var listed: PopupMenu = writer.suggest(name_field, "particles skyamb")
	check(listed.item_count == 1 and listed.get_item_text(0) == "rtx.particles.skyAmbientScale", "Typed words narrow the list")
	check(LogicNode_matches(entries, "rtx.").size() == 12, "The list is capped")
	writer.pick("inputs:optionName", "rtx.particles.skyAmbientScale")
	var written: Array = editor.described.nodes.filter(func(n): return n.name == "rtx_option_write_number")[0].ports.filter(func(p): return p.name == "inputs:optionName")
	check(written[0].get("value") == "rtx.particles.skyAmbientScale", "Picking a name sets the input: " + str(written[0].get("value")))
	editor.add_component(component("RtxOptionReadBool"), Vector2(0, 600))
	var reader_entries: Array = editor.node("rtx_option_read_bool").completions.get("inputs:optionName", [])
	check(reader_entries.any(func(e): return e.text == "rtx.enableRayReconstruction"), "A read lists every option of its type, refused writes included")
	editor.add_component(component("GameValueReadNumber"), Vector2(0, 800))
	var keys: Array = editor.node("game_value_read_number").completions.get("inputs:key", [])
	check(keys.any(func(e): return e.text == "__grade.saturation") and not keys.any(func(e): return e.text == "__sky.settings"),
		"Game value keys of the component's type")

	if failures == 0:
		print("logic editor test passed")
	quit(1 if failures else 0)

func LogicPalette_port(component: Dictionary) -> Dictionary:
	return editor.palette.port_for(component, "float", true)

func LogicNode_matches(entries: Array, typed: String) -> Array:
	return load("res://scripts/logic_node.gd").matches(entries, typed)
