extends PopupPanel
# Search over the Remix Logic catalogue: components by name, category and
# description. Opened from a wire dropped in empty space, it lists only the
# components with a port that takes that wire.

signal picked(component: Dictionary)

const LogicNode = preload("res://scripts/logic_node.gd")
var components: Array = []
var search: LineEdit
var list: ItemList
var wire_kind := ""      # kind of the dragged wire, or "" for every component
var wire_wants_input := true  # the new node must take the wire on an input

func _init() -> void:
	var box := VBoxContainer.new()
	box.custom_minimum_size = Vector2(340, 380)
	add_child(box)
	search = LineEdit.new()
	search.placeholder_text = "Search components"
	search.clear_button_enabled = true
	search.text_changed.connect(func(_t: String): refresh())
	search.text_submitted.connect(func(_t: String): _pick(0))
	box.add_child(search)
	list = ItemList.new()
	list.size_flags_vertical = Control.SIZE_EXPAND_FILL
	list.item_activated.connect(_pick)
	box.add_child(list)

func open(at: Vector2, kind := "", wants_input := true) -> void:
	wire_kind = kind
	wire_wants_input = wants_input
	search.text = ""
	refresh()
	popup(Rect2i(Vector2i(at), Vector2i(340, 380)))
	search.grab_focus.call_deferred()

# The port of a component a wire of `kind` connects to, or {} if none.
static func port_for(component: Dictionary, kind: String, wants_input: bool) -> Dictionary:
	for port in component.get("ports", []):
		var input: bool = port.io == "input" and not port.get("output_only", false)
		var output: bool = port.io == "output" or port.get("output_only", false)
		if (wants_input and not input) or (not wants_input and not output):
			continue
		var kinds: Array = port.get("kinds", [])
		if kind in kinds or "any" in kinds or kind == "any" or ("number_or_vector" in kinds and kind in LogicNode.NUMBERS) \
				or (kind == "number_or_vector" and kinds.any(func(k): return k in LogicNode.NUMBERS)):
			return port
	return {}

func matches() -> Array:
	var words := search.text.to_lower().split(" ", false)
	var result: Array = []
	for component in components:
		if not wire_kind.is_empty() and port_for(component, wire_kind, wire_wants_input).is_empty():
			continue
		var haystack := ("%s %s %s %s" % [component.label, component.category, component.description, component.type]).to_lower()
		if Array(words).all(func(w: String): return haystack.contains(w)):
			result.append(component)
	result.sort_custom(func(a, b): return [String(a.category), String(a.label)] < [String(b.category), String(b.label)])
	return result

func refresh() -> void:
	list.clear()
	for component in matches():
		var index := list.add_item("%s   ·  %s" % [component.label, component.category])
		list.set_item_metadata(index, component)
		list.set_item_tooltip(index, String(component.description))

func _pick(index: int) -> void:
	if index < 0 or index >= list.item_count:
		return
	var component: Dictionary = list.get_item_metadata(index)
	hide()
	picked.emit(component)
