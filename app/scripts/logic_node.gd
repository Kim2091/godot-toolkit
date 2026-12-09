extends GraphNode
# One Remix Logic node (a describe() entry of native/logic_model.h): a row per
# port, typed and coloured sockets, and an inline editor for each input that no
# wire feeds. Edits leave as value_changed(port, value); the editor sends them to
# the document.

signal value_changed(port: String, value: Variant)
signal target_requested(port: String)

# Socket types, one per kind of the catalogue (logic_model.h Kind).
const KINDS := ["bool", "float", "float2", "float3", "float4", "enum", "string", "asset", "hash", "prim", "number_or_vector", "any", "unknown"]
const NUMBERS := ["float", "float2", "float3", "float4"]
const COLORS := {
	"bool": Color("e06c75"), "float": Color("61afef"), "float2": Color("56b6c2"), "float3": Color("98c379"),
	"float4": Color("c678dd"), "enum": Color("e5c07b"), "string": Color("d19a66"), "asset": Color("be8a5e"),
	"hash": Color("abb2bf"), "prim": Color("ff9e64"), "number_or_vector": Color("7aa2f7"), "any": Color("dcdcdc"),
	"unknown": Color("5c6370")}

var data: Dictionary = {}
var input_ports: Array[String] = []   # input port index -> property name
var output_ports: Array[String] = []  # output port index -> property name
var editors: Dictionary = {}          # property name -> its inline editor
# Names an input may take, from the runtime's catalogue (logic_editor.gd
# completions_for): property name -> [{"text": name, "detail": tooltip}]. Set
# before setup(); an RTX option name or a game value key completes from it.
var completions: Dictionary = {}
const COMPLETION_LIMIT := 12

static func kind_type(kind: String) -> int:
	var index := KINDS.find(kind)
	return index if index >= 0 else KINDS.size() - 1

# The socket type of a port: a flexible port takes several kinds, so it shows as
# number_or_vector or any; the document refuses wires the runtime would drop.
static func port_type(port: Dictionary) -> int:
	if not port.get("flexible", false):
		return kind_type(String(port.get("kind", "unknown")))
	var kinds: Array = port.get("kinds", [])
	return kind_type("number_or_vector" if kinds.all(func(k): return k in NUMBERS or k == "number_or_vector") else "any")

func setup(node: Dictionary) -> void:
	data = node
	name = String(node.name)
	title = String(node.get("label", node.name))
	if String(node.get("label", "")) != String(node.name):
		title += "  ·  " + String(node.name)
	tooltip_text = String(node.get("description", ""))
	if not node.get("known", true):
		title = String(node.name) + "  (unknown component)"
		tooltip_text = "%s is not in the catalogue: it is kept as it is but cannot be edited." % String(node.get("type", "A node without a type"))
	if not node.get("loaded", true):
		self_modulate = Color(1, 0.6, 0.6)
	var position: Variant = node.get("position")
	if position is Array and position.size() == 2:
		position_offset = Vector2(position[0], position[1])
	var row := 0
	for port in node.get("ports", []):
		var input: bool = port.io == "input" and not port.get("output_only", false)
		var output: bool = port.io == "output" or port.get("output_only", false)
		var line := HBoxContainer.new()
		line.custom_minimum_size.y = 24
		var label := Label.new()
		label.text = String(port.label if not String(port.get("label", "")).is_empty() else port.name)
		label.tooltip_text = "%s\n%s (%s)" % [String(port.get("description", "")), String(port.name), String(port.get("kind", ""))]
		label.mouse_filter = Control.MOUSE_FILTER_PASS
		label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		if output and not input:
			label.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		line.add_child(label)
		if port.io == "input" and port.get("connections", []).is_empty():
			var editor := _editor(port)
			if editor != null:
				line.add_child(editor)
				editors[String(port.name)] = editor
		add_child(line)
		var type := port_type(port)
		var color: Color = COLORS[KINDS[type]]
		set_slot(row, input, type, color, output, type, color)
		if input: input_ports.append(String(port.name))
		if output: output_ports.append(String(port.name))
		row += 1
	for extra in node.get("other_properties", []):
		var note := Label.new()
		note.text = String(extra.name)
		note.tooltip_text = "Not in this component's schema: kept as it is, and the runtime ignores it."
		note.modulate = Color(1, 1, 1, 0.5)
		add_child(note)

func input_index(port: String) -> int:
	return input_ports.find(port)

func output_index(port: String) -> int:
	return output_ports.find(port)

func port(name_: String) -> Dictionary:
	for item in data.get("ports", []):
		if item.name == name_:
			return item
	return {}

func _value(port: Dictionary) -> Variant:
	var value: Variant = port.get("value")
	return port.get("default") if value == null else value

func _editor(port: Dictionary) -> Control:
	var name_ := String(port.name)
	var kind := String(port.get("kind", ""))
	var value: Variant = _value(port)
	if kind == "prim" and not port.get("flexible", false):
		var box := HBoxContainer.new()
		var path := LineEdit.new()
		var targets: Array = port.get("targets", [])
		path.text = String(targets[0]) if not targets.is_empty() else ""
		path.placeholder_text = "prim path"
		path.custom_minimum_size.x = 150
		path.tooltip_text = "A prim of this graph's replacement"
		path.text_submitted.connect(func(text: String): value_changed.emit(name_, null if text.strip_edges().is_empty() else text.strip_edges()))
		box.add_child(path)
		var pick := Button.new()
		pick.text = "Use selection"
		pick.tooltip_text = "Target the prim selected in the scene"
		pick.pressed.connect(func(): target_requested.emit(name_))
		box.add_child(pick)
		return box
	if port.get("flexible", false):
		# A flexible input reads the value typed here: a number, a vector as
		# "x, y, z", or (Any) true, false or text.
		var line := LineEdit.new()
		line.text = _text(value)
		line.placeholder_text = "number or x, y, z"
		line.custom_minimum_size.x = 110
		line.text_submitted.connect(func(text: String): value_changed.emit(name_, parse(text, "any" in port.get("kinds", []))))
		return line
	match kind:
		"bool":
			var check := CheckBox.new()
			check.button_pressed = bool(value) if value != null else false
			check.toggled.connect(func(on: bool): value_changed.emit(name_, on))
			return check
		"float":
			return _spin(port, float(value) if value != null else 0.0, func(v: float): value_changed.emit(name_, v))
		"float2", "float3", "float4":
			var size := int(kind.right(1))
			var box := HBoxContainer.new()
			var values: Array = value if value is Array and value.size() == size else []
			if values.is_empty():
				for i in range(size): values.append(0.0)
			var spins: Array[SpinBox] = []
			for i in range(size):
				var spin := _spin(port, float(values[i]), func(_v: float):
					value_changed.emit(name_, spins.map(func(s: SpinBox): return s.value)))
				spin.custom_minimum_size.x = 64
				spins.append(spin)
				box.add_child(spin)
			return box
		"enum":
			var choice := OptionButton.new()
			var tokens: Array = port.get("allowed_tokens", [])
			for token in tokens:
				choice.add_item(String(token))
			choice.select(maxi(tokens.find(value), 0) if not tokens.is_empty() else -1)
			choice.item_selected.connect(func(index: int): value_changed.emit(name_, String(tokens[index])))
			return choice
		"string", "asset", "hash":
			var line := LineEdit.new()
			line.text = String(value) if value != null else ""
			line.custom_minimum_size.x = 130
			line.placeholder_text = {"asset": "file path", "hash": "0x…"}.get(kind, "")
			line.text_submitted.connect(func(text: String): value_changed.emit(name_, text))
			if completions.has(name_):
				_completing(line, name_, completions[name_])
			return line
	return null

# Entries whose text holds every word typed (case ignored), those that start
# with it first, at most limit of them.
static func matches(entries: Array, typed: String, limit := COMPLETION_LIMIT) -> Array:
	var words := typed.strip_edges().to_lower().split(" ", false)
	var first: Array = []
	var rest: Array = []
	for entry in entries:
		var text := String(entry.text).to_lower()
		if not Array(words).all(func(w: String): return text.contains(w)):
			continue
		if not words.is_empty() and text.begins_with(words[0]):
			first.append(entry)
		else:
			rest.append(entry)
		if first.size() >= limit:
			break
	return (first + rest).slice(0, limit)

# A list of the names that match what is typed, under the field; picking one
# sets the input. The list does not take the keyboard, so typing goes on.
func _completing(line: LineEdit, port_name: String, entries: Array) -> void:
	line.placeholder_text = "type to search %d names" % entries.size()
	line.custom_minimum_size.x = 220
	var popup := PopupMenu.new()
	popup.name = "Completions"
	popup.set_flag(Window.FLAG_NO_FOCUS, true)
	popup.max_size.y = 320
	line.add_child(popup)
	line.set_meta("completions", entries)
	line.text_changed.connect(func(typed: String): suggest(line, typed))
	popup.index_pressed.connect(func(index: int): pick(port_name, String(popup.get_item_metadata(index))))

# Fills the field's list for typed; shows it while the field is on screen.
func suggest(line: LineEdit, typed: String) -> PopupMenu:
	var popup: PopupMenu = line.get_node("Completions")
	popup.clear()
	if typed.strip_edges().is_empty():
		popup.hide()
		return popup
	for entry in matches(line.get_meta("completions", []), typed):
		popup.add_item(String(entry.text))
		popup.set_item_metadata(popup.item_count - 1, String(entry.text))
		popup.set_item_tooltip(popup.item_count - 1, String(entry.get("detail", "")))
	if popup.item_count > 0 and line.is_inside_tree() and line.is_visible_in_tree():
		popup.popup(Rect2i(Vector2i(line.get_screen_position() + Vector2(0, line.size.y)), Vector2i(int(line.size.x), 0)))
	else:
		popup.hide()
	return popup

# A completion was picked: the field shows it and the input takes it.
func pick(port_name: String, text: String) -> void:
	var line: LineEdit = editors.get(port_name)
	if line != null:
		line.text = text
		var popup: PopupMenu = line.get_node_or_null("Completions")
		if popup: popup.hide()
	value_changed.emit(port_name, text)

func _spin(port: Dictionary, value: float, changed: Callable) -> SpinBox:
	var spin := SpinBox.new()
	var limits: Dictionary = port.get("limits", {})
	spin.step = float(limits.get("uiStep", 0.01))
	spin.min_value = float(limits.get("hardMin", limits.get("softMin", -1e9)))
	spin.max_value = float(limits.get("hardMax", limits.get("softMax", 1e9)))
	spin.allow_lesser = not limits.has("hardMin")
	spin.allow_greater = not limits.has("hardMax")
	spin.value = value
	spin.custom_minimum_size.x = 80
	spin.value_changed.connect(changed)
	return spin

static func _text(value: Variant) -> String:
	if value is Array:
		return ", ".join(value.map(func(v): return str(v)))
	return "" if value == null else str(value)

# Text typed into a flexible input as the value it means.
static func parse(text: String, any := false) -> Variant:
	var trimmed := text.strip_edges().trim_prefix("(").trim_suffix(")")
	if trimmed.is_empty():
		return null
	if any and trimmed.to_lower() in ["true", "false"]:
		return trimmed.to_lower() == "true"
	var parts := trimmed.split(",")
	if parts.size() > 1 and parts.size() <= 4 and Array(parts).all(func(p: String): return p.strip_edges().is_valid_float()):
		return Array(parts).map(func(p: String): return p.strip_edges().to_float())
	if trimmed.is_valid_float():
		return trimmed.to_float()
	return trimmed
