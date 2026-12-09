extends VBoxContainer
# The Remix Logic graph editor: a GraphEdit of one graph of the project. Every
# change is a logic_* operation of the document (native/logic.h), so it shares
# the project's undo history and saves with it; after each change the document
# is described again and the graph redrawn (document_changed).
#
# request(data) -> Dictionary runs a read-only document op; command(data) ->
# Dictionary runs an edit (the app routes it like its other edits and then calls
# document_changed). selection_provider() -> String names the prim selected in
# the scene, for new graphs and prim targets.

signal message(text: String)

const LogicNode = preload("res://scripts/logic_node.gd")
const LogicPalette = preload("res://scripts/logic_palette.gd")

var request: Callable
var command: Callable
var selection_provider: Callable = func(): return ""
var graph_path := ""
var described: Dictionary = {}
var catalogue: Array = []
# The runtime's RTX options and game value keys (remix-logic-catalogue.json),
# for completing option names and keys.
var options: Array = []
var game_values: Array = []
var clipboard: Dictionary = {}
var graphs: OptionButton
var graph: GraphEdit
var problems: ItemList
var palette: LogicPalette
var frame_text: LineEdit
var pending_wire: Dictionary = {}   # a wire dropped in empty space, waiting for the palette
var palette_position := Vector2.ZERO
var rebuilding := false
var undo_button: Button
var redo_button: Button

func _init() -> void:
	var tools := HFlowContainer.new()
	add_child(tools)
	graphs = OptionButton.new()
	graphs.custom_minimum_size.x = 220
	graphs.tooltip_text = "The logic graphs of the project"
	graphs.item_selected.connect(func(index: int): show_graph(String(graphs.get_item_metadata(index))))
	tools.add_child(graphs)
	_button("New graph", new_graph, tools, "Create a graph on the replacement of the prim selected in the scene")
	_button("Delete graph", func(): if not graph_path.is_empty(): _run({"op": "logic_delete", "graph": graph_path}), tools)
	_button("Add node", func(): open_palette(graph.size / 2), tools, "Search the components (or right-click the canvas)")
	_button("Frame", frame_selection, tools, "Put a frame around the selected nodes")
	frame_text = LineEdit.new()
	frame_text.placeholder_text = "frame text"
	frame_text.custom_minimum_size.x = 140
	frame_text.text_submitted.connect(_describe_frame)
	tools.add_child(frame_text)
	undo_button = _button("Undo", func(): _run({"op": "undo"}), tools)
	redo_button = _button("Redo", func(): _run({"op": "redo"}), tools)
	var split := VSplitContainer.new()
	split.size_flags_vertical = Control.SIZE_EXPAND_FILL
	add_child(split)
	graph = GraphEdit.new()
	graph.size_flags_vertical = Control.SIZE_EXPAND_FILL
	graph.right_disconnects = true
	graph.show_arrange_button = false
	for type in range(LogicNode.KINDS.size()):
		graph.add_valid_connection_type(type, LogicNode.kind_type("any"))
		graph.add_valid_connection_type(LogicNode.kind_type("any"), type)
	for kind in LogicNode.NUMBERS:
		graph.add_valid_connection_type(LogicNode.kind_type(kind), LogicNode.kind_type("number_or_vector"))
		graph.add_valid_connection_type(LogicNode.kind_type("number_or_vector"), LogicNode.kind_type(kind))
	graph.connection_request.connect(_connect_request)
	graph.disconnection_request.connect(_disconnect_request)
	graph.delete_nodes_request.connect(func(names: Array[StringName]): remove(names.map(func(n): return String(n))))
	graph.copy_nodes_request.connect(copy)
	graph.paste_nodes_request.connect(paste)
	graph.duplicate_nodes_request.connect(duplicate_selection)
	graph.end_node_move.connect(_moved)
	graph.popup_request.connect(func(at: Vector2): open_palette(at))
	graph.connection_to_empty.connect(func(node: StringName, port: int, at: Vector2): _wire_to_empty(String(node), port, true, at))
	graph.connection_from_empty.connect(func(node: StringName, port: int, at: Vector2): _wire_to_empty(String(node), port, false, at))
	split.add_child(graph)
	problems = ItemList.new()
	problems.custom_minimum_size.y = 70
	problems.item_activated.connect(func(index: int): focus_node(String(problems.get_item_metadata(index))))
	split.add_child(problems)
	palette = LogicPalette.new()
	palette.picked.connect(_add_picked)
	add_child(palette)

func _button(text: String, action: Callable, parent: Node, tooltip := "") -> Button:
	var button := Button.new()
	button.text = text
	button.tooltip_text = tooltip
	button.pressed.connect(action)
	parent.add_child(button)
	return button

func _run(data: Dictionary) -> Dictionary:
	if not command.is_valid():
		return {}
	return command.call(data)

func _query(data: Dictionary) -> Dictionary:
	return request.call(data) if request.is_valid() else {}

# The document changed (an edit here or elsewhere, undo, a project opened): list
# its graphs again and redraw the shown one.
func document_changed(state: Dictionary) -> void:
	var paths: Array = state.get("logic_graphs", [])
	if catalogue.is_empty() and state.get("open", false):
		var loaded := _query({"op": "logic_catalogue"})
		catalogue = loaded.get("components", [])
		options = loaded.get("options", [])
		game_values = loaded.get("game_values", [])
		palette.components = catalogue
	rebuilding = true
	graphs.clear()
	for path in paths:
		graphs.add_item(String(path).get_file() + "   " + String(path).get_base_dir().get_file())
		graphs.set_item_metadata(graphs.item_count - 1, path)
		graphs.set_item_tooltip(graphs.item_count - 1, path)
	rebuilding = false
	if not graph_path in paths:
		graph_path = String(paths[0]) if not paths.is_empty() else ""
	show_graph(graph_path)

func show_graph(path: String) -> void:
	graph_path = path
	for index in range(graphs.item_count):
		if graphs.get_item_metadata(index) == path:
			graphs.select(index)
	described = _query({"op": "logic_describe", "graph": path}) if not path.is_empty() else {}
	_rebuild()

func node(name_: String) -> LogicNode:
	var found := graph.get_node_or_null(NodePath(name_))
	return found as LogicNode

func _rebuild() -> void:
	rebuilding = true
	var selected: Array = selected_names()
	graph.clear_connections()
	# Old elements leave at the end of the frame: GraphEdit may still raise one it
	# selected, so they stay children until then, renamed and hidden.
	for child in elements():
		child.name = "_gone_%d" % child.get_instance_id()
		child.visible = false
		child.queue_free()
	for frame_data in described.get("frames", []):
		var frame := GraphFrame.new()
		frame.name = String(frame_data.name)
		frame.title = String(frame_data.get("description", "")) if not String(frame_data.get("description", "")).is_empty() else String(frame_data.name)
		var position: Variant = frame_data.get("position")
		var size_: Variant = frame_data.get("size")
		if position is Array: frame.position_offset = Vector2(position[0], position[1])
		if size_ is Array: frame.size = Vector2(size_[0], size_[1])
		var color: Variant = frame_data.get("color")
		if color is Array and color.size() == 3:
			frame.tint_color_enabled = true
			frame.tint_color = Color(color[0], color[1], color[2], 0.6)
		frame.resizable = true
		frame.resize_end.connect(func(new_size: Vector2):
			_run({"op": "logic_frame", "graph": graph_path, "frame": frame.name, "size": [new_size.x, new_size.y]}))
		graph.add_child(frame)
	for item in described.get("nodes", []):
		var element := LogicNode.new()
		element.completions = completions_for(item)
		element.setup(item)
		element.value_changed.connect(func(port: String, value: Variant):
			_run({"op": "logic_set_value", "graph": graph_path, "node": element.name, "port": port, "value": value}))
		element.target_requested.connect(func(port: String):
			var target: String = selection_provider.call()
			if target.is_empty(): message.emit("Select a prim of this replacement in the scene first.")
			else: _run({"op": "logic_set_value", "graph": graph_path, "node": element.name, "port": port, "value": target}))
		graph.add_child(element)
	for item in described.get("nodes", []):
		var target := node(String(item.name))
		for port in item.get("ports", []):
			if port.io != "input":
				continue
			var source: Variant = port.get("source")
			var wires: Array = port.get("connections", [])
			var wire: Variant = source if source is Dictionary else (wires.back() if not wires.is_empty() else null)
			if not wire is Dictionary or wire.get("node") == null:
				continue
			var from := node(String(wire.node))
			if from == null or target == null:
				continue
			var out := from.output_index(String(wire.port))
			var into := target.input_index(String(port.name))
			if out >= 0 and into >= 0:
				graph.connect_node(from.name, out, target.name, into)
	for name_ in selected:
		var element := graph.get_node_or_null(NodePath(name_))
		if element is GraphElement:
			element.selected = true
	problems.clear()
	for problem in described.get("problems", []):
		var where := String(problem.node) + ("." + String(problem.port).get_slice(":", 1) if not String(problem.get("port", "")).is_empty() else "")
		var index := problems.add_item("%s  %s  %s" % [String(problem.severity).to_upper(), where if not where.is_empty() else "graph", problem.message])
		problems.set_item_metadata(index, String(problem.node))
		problems.set_item_custom_fg_color(index, {"error": Color("e06c75"), "warning": Color("e5c07b")}.get(String(problem.severity), Color("abb2bf")))
	rebuilding = false

# The option types each Rtx Option component reads or writes, by its type's suffix.
const OPTION_TYPES := {"Bool": ["bool"], "Number": ["float", "int"], "Vector2": ["float2"], "Vector3": ["float3"],
	"Color3": ["float3"], "Color4": ["float4"]}
# Game value key types by a Game Value component's suffix ("*" and "logic.*" are
# patterns the runtime reads any key under).
const GAME_VALUE_TYPES := {"Bool": ["bool"], "Number": ["number"], "String": ["text"]}

# What an input of a node completes from: an Rtx Option component's optionName
# from the options of its type (a write leaves out those the runtime refuses to
# write), a Game Value component's key from the keys of its type.
func completions_for(item: Dictionary) -> Dictionary:
	var type := String(item.get("type", "")).trim_prefix("lightspeed.trex.logic.")
	var result := {}
	for prefix in ["RtxOptionRead", "RtxOptionWrite"]:
		if type.begins_with(prefix) and OPTION_TYPES.has(type.trim_prefix(prefix)):
			var wanted: Array = OPTION_TYPES[type.trim_prefix(prefix)]
			var entries: Array = []
			for option in options:
				if not String(option.get("type", "")) in wanted:
					continue
				if prefix == "RtxOptionWrite" and String(option.get("write_class", "")) == "refused":
					continue
				entries.append({"text": String(option.name), "detail": "%s (%s, default %s; %s)\n%s" % [option.name, option.type,
					str(option.get("default", "")), String(option.get("write_class", "")), String(option.get("description", ""))]})
			result["inputs:optionName"] = entries
	for prefix in ["GameValueRead", "GameValueWrite"]:
		if type.begins_with(prefix) and GAME_VALUE_TYPES.has(type.trim_prefix(prefix)):
			var wanted: Array = GAME_VALUE_TYPES[type.trim_prefix(prefix)]
			var entries: Array = []
			for value in game_values:
				if String(value.get("type", "")) in wanted and not String(value.key).ends_with("*"):
					entries.append({"text": String(value.key), "detail": "%s (%s)\n%s" % [value.key, value.type, String(value.get("meaning", ""))]})
			result["inputs:key"] = entries
	return result

# The graph's live nodes and frames.
func elements() -> Array:
	return graph.get_children().filter(func(child): return child is GraphElement and not child.is_queued_for_deletion())

func selected_names() -> Array:
	return elements().filter(func(child): return child.selected).map(func(child): return String(child.name))

func focus_node(name_: String) -> void:
	var element := graph.get_node_or_null(NodePath(name_))
	if not element is GraphElement:
		return
	for child in elements():
		child.selected = child == element
	graph.scroll_offset = element.position_offset * graph.zoom - graph.size / 2

func new_graph() -> void:
	var parent: String = selection_provider.call()
	if parent.is_empty():
		message.emit("Select a mesh or light of the capture (or one of its replacement's prims) to attach a graph to.")
		return
	var result := _run({"op": "logic_create", "parent": parent})
	if result.has("graph"):
		show_graph(String(result.graph))

func open_palette(at: Vector2, kind := "", wants_input := true) -> void:
	if graph_path.is_empty():
		message.emit("Create or choose a graph first.")
		return
	palette_position = (graph.scroll_offset + at) / graph.zoom
	palette.open(graph.get_screen_position() + at, kind, wants_input)

# The node a component becomes, at the palette's position; a pending wire is
# connected to its matching port.
func add_component(component: Dictionary, at := palette_position) -> String:
	var result := _run({"op": "logic_add_node", "graph": graph_path, "type": component.type, "position": [at.x, at.y]})
	var added := String(result.get("node", ""))
	if not added.is_empty() and not pending_wire.is_empty():
		var port := LogicPalette.port_for(component, pending_wire.kind, pending_wire.from_output)
		if not port.is_empty():
			if pending_wire.from_output:
				_run({"op": "logic_connect", "graph": graph_path, "node": added, "port": port.name, "source": pending_wire.node, "source_port": pending_wire.port})
			else:
				_run({"op": "logic_connect", "graph": graph_path, "node": pending_wire.node, "port": pending_wire.port, "source": added, "source_port": port.name})
	pending_wire = {}
	return added

func _add_picked(component: Dictionary) -> void:
	add_component(component)

func _wire_to_empty(name_: String, port: int, from_output: bool, at: Vector2) -> void:
	var element := node(name_)
	if element == null:
		return
	var property: String = element.output_ports[port] if from_output else element.input_ports[port]
	var kind := String(element.port(property).get("kind", "any"))
	pending_wire = {"node": name_, "port": property, "kind": kind, "from_output": from_output}
	open_palette(at, kind, from_output)

func connect_ports(source: String, source_port: String, target: String, target_port: String) -> Dictionary:
	return _run({"op": "logic_connect", "graph": graph_path, "node": target, "port": target_port, "source": source, "source_port": source_port})

func _connect_request(from_node: StringName, from_port: int, to_node: StringName, to_port: int) -> void:
	var from := node(String(from_node))
	var to := node(String(to_node))
	if from != null and to != null:
		connect_ports(from.name, from.output_ports[from_port], to.name, to.input_ports[to_port])

func _disconnect_request(_from_node: StringName, _from_port: int, to_node: StringName, to_port: int) -> void:
	var to := node(String(to_node))
	if to != null:
		_run({"op": "logic_disconnect", "graph": graph_path, "node": to.name, "port": to.input_ports[to_port]})

func _moved() -> void:
	var positions := {}
	for child in elements():
		if child.selected:
			positions[String(child.name)] = [child.position_offset.x, child.position_offset.y]
	if not positions.is_empty():
		_run({"op": "logic_move", "graph": graph_path, "positions": positions})

func remove(names: Array) -> void:
	if not names.is_empty():
		_run({"op": "logic_remove_nodes", "graph": graph_path, "nodes": names})

func copy() -> void:
	var names := selected_names()
	if names.is_empty():
		return
	clipboard = _query({"op": "logic_copy", "graph": graph_path, "nodes": names})
	if not clipboard.is_empty() and DisplayServer.has_feature(DisplayServer.FEATURE_CLIPBOARD):
		DisplayServer.clipboard_set(JSON.stringify(clipboard))

func paste() -> void:
	var text := DisplayServer.clipboard_get() if DisplayServer.has_feature(DisplayServer.FEATURE_CLIPBOARD) else ""
	var data: Variant = JSON.parse_string(text) if text.begins_with("{") else null
	var source: Dictionary = data if data is Dictionary and data.has("remix_logic_clipboard") else clipboard
	if not source.is_empty():
		_run({"op": "logic_paste", "graph": graph_path, "clipboard": source, "offset": [40, 40]})

func duplicate_selection() -> void:
	var names := selected_names()
	if not names.is_empty():
		_run({"op": "logic_duplicate", "graph": graph_path, "nodes": names})

func frame_selection() -> void:
	var box := Rect2()
	var first := true
	for child in elements():
		if child is GraphNode and child.selected:
			var rect := Rect2(child.position_offset, child.size)
			box = rect if first else box.merge(rect)
			first = false
	if first:
		message.emit("Select the nodes to frame.")
		return
	box = box.grow(30)
	_run({"op": "logic_frame", "graph": graph_path, "name": "Frame", "description": frame_text.text,
		"position": [box.position.x, box.position.y], "size": [box.size.x, box.size.y]})

func _describe_frame(text: String) -> void:
	for name_ in selected_names():
		if graph.get_node_or_null(NodePath(name_)) is GraphFrame:
			_run({"op": "logic_frame", "graph": graph_path, "frame": name_, "description": text})
