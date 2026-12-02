extends VBoxContainer
# The properties panel, laid out as the RTX Remix Toolkit's: a section for the
# selected object and one for its material, each of collapsible groups whose rows
# read  [override dot] [⋯] Label | value.  The material's groups, names and order
# come from AperturePBR's MDL (native/authoring.cpp fields_for).

const PropertySlider = preload("res://scripts/property_slider.gd")

signal command_requested(request: Dictionary)
signal parent_pick_requested(path: String)

const OVERRIDDEN := Color("3fb6ff")
const INHERITED := Color("3a4652")
const HEADING := Color("8a9aab")
const OPENREMIX := Color("8fd3c1")
const MODELS := ["opaque", "translucent"]
const MODULES := ["AperturePBR_Opacity.mdl", "AperturePBR_Translucent.mdl"]
const LABEL_WIDTH := 160

var request: Callable
var project_directory := ""
var selected_material := ""
var schema_key := ""
var groups: Dictionary = {}
var controls: Dictionary = {}
var values: Dictionary = {}
var pending_spins: Dictionary = {}
var updating := false
var library_image: TextureRect
var parent_button: Button
var detach_button: Button
var revert_mesh_button: Button

func _ready() -> void:
	add_theme_constant_override("separation", 2)

func _label(text: String, parent: Node) -> Label:
	var label := Label.new(); label.text = text
	label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	parent.add_child(label)
	return label

func _note(text: String, parent: Node) -> Label:
	var label := _label(text, parent)
	label.add_theme_font_size_override("font_size", 11)
	label.add_theme_color_override("font_color", HEADING)
	return label

func _clear() -> void:
	updating = true
	controls.clear(); values.clear(); pending_spins.clear()
	library_image = null
	parent_button = null
	detach_button = null
	revert_mesh_button = null
	for child in get_children():
		remove_child(child); child.queue_free()
	updating = false

# A panel section, titled in capitals like the Toolkit's "MATERIAL PROPERTIES".
func _section(title: String) -> VBoxContainer:
	var header := VBoxContainer.new(); header.add_theme_constant_override("separation", 2)
	add_child(header)
	var spacer := Control.new(); spacer.custom_minimum_size.y = 6; header.add_child(spacer)
	var label := Label.new(); label.text = title
	label.add_theme_font_size_override("font_size", 12)
	label.add_theme_color_override("font_color", HEADING)
	header.add_child(label)
	header.add_child(HSeparator.new())
	var body := VBoxContainer.new(); body.add_theme_constant_override("separation", 2)
	add_child(body)
	return body

# A collapsible group, remembered across selections by name.
func _group(name: String, parent: Node, default_open := true) -> VBoxContainer:
	var open: bool = groups.get(name, default_open)
	var header := Button.new()
	header.flat = true; header.alignment = HORIZONTAL_ALIGNMENT_LEFT
	header.text = ("▾  " if open else "▸  ") + name
	header.add_theme_color_override("font_color", Color("deebf0"))
	parent.add_child(header)
	var body := VBoxContainer.new(); body.visible = open
	body.add_theme_constant_override("separation", 3)
	parent.add_child(body)
	header.pressed.connect(func():
		body.visible = not body.visible; groups[name] = body.visible
		header.text = ("▾  " if body.visible else "▸  ") + name)
	return body

# One property row. Returns the value column to put the widget into.
func _row(parent: Node, label_text: String, tooltip := "", gutter: Array = []) -> HBoxContainer:
	var row := HBoxContainer.new(); row.add_theme_constant_override("separation", 4)
	parent.add_child(row)
	var left := HBoxContainer.new(); left.custom_minimum_size.x = 34
	left.add_theme_constant_override("separation", 0)
	row.add_child(left)
	for control in gutter:
		left.add_child(control)
	var label := Label.new(); label.text = label_text
	# A fixed label column keeps every row's value aligned, as in the Toolkit.
	label.custom_minimum_size.x = LABEL_WIDTH
	label.clip_text = true; label.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	label.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	label.mouse_filter = Control.MOUSE_FILTER_PASS
	label.tooltip_text = label_text + ("\n" + tooltip if not tooltip.is_empty() else "")
	row.add_child(label)
	var value := HBoxContainer.new(); value.add_theme_constant_override("separation", 3)
	value.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	row.add_child(value)
	return value

# A read-only row, like the Toolkit's "Material:" and "MDL file:" lines.
func _info(parent: Node, label_text: String, text: String, tooltip := "") -> LineEdit:
	var column := _row(parent, label_text)
	var field := LineEdit.new(); field.text = text; field.editable = false
	field.tooltip_text = tooltip if not tooltip.is_empty() else text
	field.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	column.add_child(field)
	return field

func _gutter(id: String, field: Dictionary) -> Array:
	# The dot is blue when the active layer overrides the value: pressing it reverts.
	var dot := Button.new(); dot.flat = true; dot.text = "●"
	dot.custom_minimum_size = Vector2(16, 0)
	dot.add_theme_font_size_override("font_size", 10)
	dot.add_theme_color_override("font_color", OVERRIDDEN)
	dot.add_theme_color_override("font_hover_color", Color("9fdcff"))
	dot.add_theme_color_override("font_disabled_color", INHERITED)
	dot.tooltip_text = "Overridden in the authoring layer. Press to revert."
	dot.pressed.connect(func(): command_requested.emit({"op": "reset_authoring_property", "path": field.path, "property": field.property}))
	var menu := MenuButton.new(); menu.text = "⋯"; menu.flat = true
	menu.custom_minimum_size = Vector2(18, 0)
	menu.tooltip_text = "Property options"
	var popup := menu.get_popup()
	popup.add_item("Revert to inherited value", 0)
	popup.add_item("Copy property name", 1)
	popup.add_item("Copy value", 2)
	popup.about_to_popup.connect(func(): popup.set_item_disabled(0, dot.disabled))
	popup.id_pressed.connect(func(item: int):
		if item == 0: dot.pressed.emit()
		elif item == 1: DisplayServer.clipboard_set(field.property)
		else: DisplayServer.clipboard_set(JSON.stringify(values.get(id, field.value))))
	return [dot, menu]

func show_selection(details: Dictionary) -> void:
	if details.is_empty():
		if schema_key != "empty":
			_finish_editing(); _clear(); schema_key = "empty"; _note("Select an object to edit its properties.", self)
		return
	var authoring: Dictionary = details.authoring
	var slots: Array = authoring.get("materials", [])
	if not slots.any(func(slot: Dictionary): return slot.path == selected_material):
		selected_material = slots[0].path if not slots.is_empty() else ""
	var material_details: Dictionary = request.call({"op": "inspect", "path": selected_material}) if not selected_material.is_empty() else {}
	var object_fields: Array = []
	var material_fields: Array = []
	var direct_material: bool = authoring.kind == "material"
	for field in authoring.fields:
		var copy: Dictionary = field.duplicate(true)
		copy["editable"] = authoring.get("editable", false)
		(material_fields if direct_material else object_fields).append(copy)
	if not material_details.is_empty():
		for field in material_details.authoring.fields:
			var copy: Dictionary = field.duplicate(true)
			copy["editable"] = material_details.authoring.get("editable", false)
			material_fields.append(copy)
	var fields: Array = object_fields + material_fields
	var key := JSON.stringify([details.path, details.get("attachment"), details.get("mesh_replacement"), authoring.kind, authoring.get("light_type"), authoring.get("references", []), selected_material,
		fields.map(func(field: Dictionary): return [field.path, field.property, field.type])])
	if schema_key != key:
		_finish_editing(); _clear(); schema_key = key
		_build(details, authoring, slots, material_details, object_fields, material_fields)
	updating = true
	for property in ["translation", "rotation", "scale"]:
		var id: String = details.path + "|" + property
		if controls.has(id):
			values[id] = details[property].duplicate()
			for i in range(3):
				var spin: SpinBox = controls[id].fields[i]
				if not spin.get_line_edit().has_focus():
					spin.set_value_no_signal(details[property][i])
	var field_values := {}
	for field in fields:
		field_values[field.path + "|" + field.property] = field.value
	for field in fields:
		_update_field(field, field_values)
	updating = false

func _build(details: Dictionary, authoring: Dictionary, slots: Array, material_details: Dictionary, object_fields: Array, material_fields: Array) -> void:
	var title := _label(String(details.path).get_file(), self)
	title.add_theme_font_size_override("font_size", 16)
	title.tooltip_text = details.path
	title.mouse_filter = Control.MOUSE_FILTER_PASS
	_note(authoring.get("type", "Object") + " · " + String(details.path), self).tooltip_text = details.path
	var kind: String = authoring.kind
	if kind != "material":
		var titles := {"light": "LIGHT PROPERTIES", "mesh": "MESH PROPERTIES"}
		var body := _section(titles.get(kind, "OBJECT PROPERTIES"))
		for reference in authoring.get("references", []):
			_info(body, "Asset", str(reference))
		if details.get("anchor") != null:
			_note("Edits apply to this captured asset's instances.", body)
		if details.has("mesh_replacement"):
			revert_mesh_button = Button.new(); revert_mesh_button.text = "Revert mesh replacement"
			revert_mesh_button.tooltip_text = "Restore the captured mesh across its instances. Keeps added lights and meshes. Can be undone."
			revert_mesh_button.pressed.connect(func():
				_finish_editing()
				command_requested.emit({"op": "revert_mesh", "path": details.path, "label": "Revert mesh replacement"}))
			body.add_child(revert_mesh_button)
		if details.has("attachment"):
			var parent: String = details.attachment.parent
			var group := _group("Parent", body)
			_info(group, "Parent", "World (unattached)" if parent.is_empty() else parent, parent)
			var column := _row(group, "")
			parent_button = Button.new(); parent_button.text = "Pick parent in viewport"
			parent_button.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			parent_button.tooltip_text = "Pick a mesh in the viewport. Captured meshes share attachments across matching instances."
			parent_button.pressed.connect(func(): _finish_editing(); parent_pick_requested.emit(details.attachment.path))
			column.add_child(parent_button)
			detach_button = Button.new(); detach_button.text = "Detach"; detach_button.disabled = parent.is_empty()
			detach_button.pressed.connect(func():
				_finish_editing()
				command_requested.emit({"op": "set_parent", "path": details.attachment.path, "parent": ""}))
			column.add_child(detach_button)
		if details.has("translation") and authoring.get("editable", false):
			var group := _group("Transform", body, kind != "light")
			for property in ["translation", "rotation", "scale"]:
				_vector(details.path, property, details[property], group)
		elif details.has("translation"):
			_note("Select a mesh or light inside this instance to author changes.", body)
		var bodies := {}
		if kind == "light":
			var group := _group("Light", body)
			bodies["Light"] = group
			var types := ["SphereLight", "SpotLight", "RectLight", "DiskLight", "CylinderLight", "DistantLight", "DomeLight"]
			var choose := _choice()
			for type in types:
				choose.add_item(type.trim_suffix("Light"))
			choose.select(types.find(authoring.light_type))
			choose.item_selected.connect(func(index: int): command_requested.emit({"op": "set_light_type", "path": details.path, "type": types[index]}))
			_row(group, "Light Type").add_child(choose)
		_fields(object_fields, body, bodies)
	if kind == "material" or not material_details.is_empty():
		var body := _section("MATERIAL PROPERTIES")
		var material_authoring: Dictionary = authoring if material_details.is_empty() else material_details.authoring
		var material_path: String = details.path if material_details.is_empty() else selected_material
		if slots.size() > 1:
			var choose := _choice()
			for slot in slots:
				choose.add_item(slot.slot + " · " + slot.name)
				if slot.path == selected_material:
					choose.select(choose.item_count - 1)
			choose.item_selected.connect(func(index: int): selected_material = slots[index].path; show_selection(details))
			_row(body, "Material", "This mesh binds several materials.").add_child(choose)
			choose.tooltip_text = selected_material
		else:
			_info(body, "Material", _short_path(material_path), material_path)
		var model := _choice()
		model.add_item(MODULES[0] + "  (opaque)"); model.add_item(MODULES[1] + "  (glass, water)")
		model.select(MODELS.find(material_authoring.get("surface_model", "opaque")))
		model.disabled = not material_authoring.get("editable", false)
		model.tooltip_text = "AperturePBR's shader module. Translucent materials refract and tint the light passing through them. Switching keeps the material's texture."
		model.item_selected.connect(func(index: int):
			_finish_editing()
			command_requested.emit({"op": "set_material_model", "path": material_path, "model": MODELS[index], "label": "Change surface model"}))
		_row(body, "MDL File").add_child(model)
		_note("Changes affect every mesh using this material.", body)
		_fields(material_fields, body)

func _choice() -> OptionButton:
	var choose := OptionButton.new()
	choose.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	choose.fit_to_longest_item = false; choose.clip_text = true
	return choose

func _short_path(path: String) -> String:
	var parts := path.split("/", false)
	return path if parts.size() <= 2 else ".../" + "/".join(parts.slice(parts.size() - 2))

func _fields(fields: Array, parent: Node, bodies := {}) -> void:
	for field in fields:
		var group: String = field.group
		if not bodies.has(group):
			bodies[group] = _group(group, parent, true)
		_field(field, bodies[group])

func set_parent_picking(active: bool) -> void:
	if is_instance_valid(parent_button):
		parent_button.text = "Cancel parent picking" if active else "Pick parent in viewport"

func _slider(minimum: float, maximum: float, step: float, tooltip := "") -> SpinBox:
	var spin: SpinBox = PropertySlider.new()
	spin.min_value = minimum; spin.max_value = maximum; spin.step = step
	spin.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	spin.custom_minimum_size.x = 30
	spin.tooltip_text = tooltip
	return spin

func _vector(path: String, property: String, value: Array, parent: Node) -> void:
	var labels := {"translation": "Translate", "rotation": "Rotate (degrees)", "scale": "Scale"}
	var column := _row(parent, labels[property])
	var id := path + "|" + property
	var spins: Array[SpinBox] = []
	for i in range(3):
		var spin := _slider(-1e12, 1e12, 0.01, ["X", "Y", "Z"][i])
		spin.allow_greater = true; spin.allow_lesser = true
		spin.value = value[i]
		column.add_child(spin); spins.append(spin)
		_wire_spin(spin, id)
	controls[id] = {"fields": spins, "request": {"op": "transform", "path": path}, "property": property}
	values[id] = value.duplicate()

func _wire_spin(spin: SpinBox, id: String) -> void:
	spin.value_changed.connect(func(_value: float):
		if not updating:
			pending_spins[id] = true)
	spin.get_line_edit().text_submitted.connect(func(_text: String): _commit_spin.call_deferred(id))
	spin.get_line_edit().focus_exited.connect(func():
		if not updating and controls.has(id):
			spin.apply(); _commit_spin(id))

func _finish_editing() -> void:
	# Finish the old selection's edit before its controls are removed.
	for id in controls:
		var entry: Dictionary = controls[id]
		var spins: Array = entry.fields if entry.has("fields") else [entry.widget] if entry.widget is SpinBox else []
		for spin: SpinBox in spins:
			if spin.get_line_edit().has_focus():
				spin.apply()
		if pending_spins.has(id):
			_commit_spin(id)
		if entry.has("widget") and entry.widget is LineEdit and entry.widget.has_focus():
			entry.widget.text_submitted.emit(entry.widget.text)

func _input(event: InputEvent) -> void:
	if event is InputEventMouseButton and not event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		for id in pending_spins.keys():
			_commit_spin.call_deferred(id)

func _commit_spin(id: String) -> void:
	if updating or not controls.has(id):
		return
	pending_spins.erase(id)
	var entry: Dictionary = controls[id]
	var next = entry.fields.map(func(spin: SpinBox): return spin.value) if entry.has("fields") else entry.widget.value
	if values.get(id) == next:
		return
	values[id] = next
	var command: Dictionary = entry.request.duplicate(true)
	command[entry.property if entry.has("fields") else "value"] = next
	command_requested.emit(command)

func _field(field: Dictionary, parent: Node) -> void:
	var id: String = field.path + "|" + field.property
	var gutter := _gutter(id, field)
	var reset: Button = gutter[0]
	var column := _row(parent, field.label, field.get("tooltip", ""), gutter)
	if field.get("openremix", false):
		var label: Label = column.get_parent().get_child(1)
		label.add_theme_color_override("font_color", OPENREMIX)
	var command := {"op": "set_authoring_property", "path": field.path, "property": field.property, "label": field.label}
	var commit := func(value: Variant):
		if not updating and values.get(id) != value:
			values[id] = value
			var change: Dictionary = command.duplicate(true); change["value"] = value
			command_requested.emit(change)
	var widget: Control
	match field.control:
		"bool":
			var toggle := CheckBox.new(); toggle.toggled.connect(commit); widget = toggle
		"choice":
			var choose := _choice()
			for label in field.labels:
				choose.add_item(label)
			choose.item_selected.connect(func(index: int): commit.call(field.choices[index])); widget = choose
		"color":
			# A swatch and its three channels, as the Toolkit shows colours.
			var swatch := ColorPickerButton.new(); swatch.edit_alpha = false
			swatch.custom_minimum_size = Vector2(30, 22); swatch.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			swatch.size_flags_stretch_ratio = 1.4
			column.add_child(swatch)
			var channels: Array[SpinBox] = []
			for i in range(3):
				var spin := _slider(0, 1, 0.01, ["R", "G", "B"][i])
				column.add_child(spin); channels.append(spin)
				_wire_spin(spin, id)
			swatch.popup_closed.connect(func():
				var color := [swatch.color.r, swatch.color.g, swatch.color.b]
				for i in range(3): channels[i].set_value_no_signal(color[i])
				commit.call(color))
			if field.has("tooltip"): swatch.tooltip_text = field.tooltip
			controls[id] = {"widget": swatch, "fields": channels, "reset": reset, "request": command, "property": "value"}
			return
		"texture", "file":
			var texture: bool = field.control == "texture"
			var text := LineEdit.new(); text.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			text.text_submitted.connect(func(value: String): commit.call(value)); column.add_child(text)
			text.focus_exited.connect(func():
				if controls.has(id): commit.call(text.text))
			var browse := Button.new(); browse.text = "…"; browse.tooltip_text = "Choose an ingested DDS texture" if texture else "Choose a file"
			browse.pressed.connect(func(): _choose_texture(commit, PackedStringArray(field.get("filters", ["*.dds ; DDS textures"])), texture)); column.add_child(browse)
			var clear := Button.new(); clear.text = "×"; clear.tooltip_text = "Clear texture" if texture else "Clear file"
			clear.pressed.connect(func(): commit.call("")); column.add_child(clear)
			widget = text
		"vector":
			var spins: Array[SpinBox] = []
			for i in range(3):
				var spin := _slider(field.min, field.max, 0.01, field.get("axes", ["X", "Y", "Z"])[i])
				column.add_child(spin); spins.append(spin)
				_wire_spin(spin, id)
			column.tooltip_text = field.get("tooltip", "")
			controls[id] = {"widget": column, "fields": spins, "reset": reset, "request": command, "property": "value"}
			return
		_:
			var integer: bool = field.type in ["int", "uint"]
			var number := _slider(field.min, field.max, 1.0 if integer else (0.001 if field.max - field.min <= 1.0 else 0.01))
			_wire_spin(number, id); widget = number
	if widget.get_parent() == null:
		column.add_child(widget)
	widget.size_flags_horizontal = Control.SIZE_SHRINK_BEGIN if widget is CheckBox else Control.SIZE_EXPAND_FILL
	if field.has("tooltip"): widget.tooltip_text = field.tooltip
	if field.property == "inputs:radius":
		widget.tooltip_text = "Physical emitter radius in scene units, not illumination range. Keep the emitter outside surrounding geometry."
	controls[id] = {"widget": widget, "reset": reset, "request": command}

func _update_field(field: Dictionary, field_values: Dictionary) -> void:
	var id: String = field.path + "|" + field.property
	if not controls.has(id):
		return
	values[id] = field.value
	var widget: Control = controls[id].widget
	var overridden: bool = field.get("overridden", false) and field.get("editable", true)
	controls[id].reset.disabled = not overridden
	controls[id].reset.tooltip_text = "Overridden in the authoring layer. Press to revert." if overridden else "Not overridden in the authoring layer."
	var enabled: bool = field.get("editable", true) and (not field.has("enabled_by") or bool(field_values.get(field.path + "|" + field.enabled_by, false)))
	enabled = enabled and (not field.has("disabled_by") or not bool(field_values.get(field.path + "|" + field.disabled_by, false)))
	if controls[id].has("fields"):
		for i in range(3):
			var spin: SpinBox = controls[id].fields[i]
			spin.editable = enabled
			spin.queue_redraw()
			if not spin.get_line_edit().has_focus():
				spin.set_value_no_signal(field.value[i])
		if widget is ColorPickerButton:
			widget.color = Color(field.value[0], field.value[1], field.value[2]); widget.disabled = not enabled
		return
	widget.set_block_signals(true)
	if widget is SpinBox:
		widget.editable = enabled
		widget.queue_redraw()
		if not widget.get_line_edit().has_focus():
			widget.set_value_no_signal(field.value)
	elif widget is CheckBox:
		widget.button_pressed = field.value; widget.disabled = not enabled
	elif widget is OptionButton:
		widget.select(field.choices.find(field.value)); widget.disabled = not enabled
	elif widget is LineEdit:
		widget.editable = enabled
		if not widget.has_focus():
			widget.text = field.value
		widget.tooltip_text = field.get("resolved", "")
		for child in widget.get_parent().get_children():
			if child is Button:
				child.disabled = not enabled
	widget.set_block_signals(false)

func _choose_texture(commit: Callable, filters := PackedStringArray(["*.dds ; DDS textures"]), texture := true) -> void:
	var dialog := FileDialog.new(); dialog.access = FileDialog.ACCESS_FILESYSTEM
	dialog.file_mode = FileDialog.FILE_MODE_OPEN_FILE; dialog.title = "Assign ingested texture" if texture else "Assign file"
	dialog.filters = filters
	if not project_directory.is_empty():
		dialog.current_dir = project_directory.path_join("assets") if texture else project_directory
	add_child(dialog)
	dialog.file_selected.connect(func(path: String): commit.call(path); dialog.queue_free())
	dialog.canceled.connect(dialog.queue_free); dialog.popup_centered_ratio(0.65)

func show_asset(id: String, details: Dictionary) -> void:
	_finish_editing(); _clear(); schema_key = "library:" + id
	_label(details.name, self).add_theme_font_size_override("font_size", 16)
	_note(String(details.get("kind", "Asset")).capitalize() + " · Library asset", self)
	var body := _section("ASSET PROPERTIES")
	library_image = TextureRect.new(); library_image.texture = details.get("texture")
	library_image.custom_minimum_size = Vector2(160, 160)
	library_image.expand_mode = TextureRect.EXPAND_IGNORE_SIZE; library_image.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	body.add_child(library_image)
	_info(body, "Folder", details.get("folder_path", "Assets"))
	_info(body, "File", id, details.get("asset", id))
	var metadata: Dictionary = details.get("ingestion", {})
	if not metadata.is_empty():
		_info(body, "Source", str(metadata.get("source", "Unknown")))
		for warning in metadata.get("warnings", []):
			_note(str(warning), body)
	if not details.get("available", true):
		_note("This asset's files are missing.", body)
	_note("Select a scene object to author changes. Add or replace uses the last selected scene object.", body)
