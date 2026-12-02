extends VBoxContainer

const Catalog = preload("res://scripts/asset_catalog.gd")
const Previews = preload("res://scripts/asset_previews.gd")

signal asset_selected(id: String, details: Dictionary)
signal asset_activated(kind: String)
signal asset_details_changed(id: String, details: Dictionary)
signal message(text: String)
signal thumbnail_changed(id: String, texture: Texture2D)

var catalog := Catalog.new()
var previews: Node
var folders: Tree
var cards: ItemList
var search: LineEdit
var filter: OptionButton
var breadcrumbs: HBoxContainer
var empty: Label
var current_folder := ""
var project_directory := ""
var selected_id := ""
var icons: Dictionary = {}
var errors: Dictionary = {}
var refreshing := false
var refresh_pending := false
var placeholder: Texture2D

func _ready() -> void:
	custom_minimum_size.y = 170
	var bar := HFlowContainer.new()
	add_child(bar)
	var title := Label.new(); title.text = "ASSET LIBRARY"; bar.add_child(title)
	_button("New folder", func(): _name_dialog("New folder", "", func(value: String):
		var created := catalog.create_folder(value, current_folder)
		if not created.is_empty(): _navigate(created)), bar)
	_button("Remove folder", _remove, bar)
	_button("Show in file manager", func():
		if not project_directory.is_empty():
			DirAccess.make_dir_recursive_absolute(current_directory())
			OS.shell_show_in_file_manager(current_directory()), bar)
	_button("Retry preview", func():
		for id in selected_ids():
			errors.erase(id); previews.request(id, true), bar)
	_button("Refresh", refresh, bar)
	search = LineEdit.new(); search.custom_minimum_size.x = 160; search.placeholder_text = "Search all assets…"; search.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	search.text_changed.connect(func(_text: String): _schedule_refresh())
	bar.add_child(search)
	filter = OptionButton.new()
	for label in ["All", "Meshes", "Materials"]:
		filter.add_item(label)
	filter.item_selected.connect(func(_index: int): _schedule_refresh())
	bar.add_child(filter)
	var split := HSplitContainer.new(); split.size_flags_vertical = Control.SIZE_EXPAND_FILL; add_child(split)
	folders = Tree.new(); folders.custom_minimum_size.x = 160
	folders.item_selected.connect(_folder_selected)
	split.add_child(folders)
	var contents := VBoxContainer.new(); contents.size_flags_horizontal = Control.SIZE_EXPAND_FILL; split.add_child(contents)
	breadcrumbs = HBoxContainer.new(); contents.add_child(breadcrumbs)
	cards = ItemList.new(); cards.select_mode = ItemList.SELECT_MULTI
	cards.icon_mode = ItemList.ICON_MODE_TOP; cards.fixed_icon_size = Vector2i(72, 72)
	cards.fixed_column_width = 112; cards.max_columns = 0; cards.max_text_lines = 2
	cards.size_flags_vertical = Control.SIZE_EXPAND_FILL
	cards.multi_selected.connect(_asset_selected)
	cards.item_activated.connect(func(index: int):
		selected_id = cards.get_item_metadata(index)
		asset_activated.emit(catalog.entries[selected_id].get("kind", "unknown")))
	cards.get_v_scroll_bar().value_changed.connect(func(_value: float): _prioritize())
	contents.add_child(cards)
	empty = Label.new(); empty.text = "Drop model or image files here, or use Ingest asset."; contents.add_child(empty)
	var image := Image.create(96, 96, false, Image.FORMAT_RGBA8)
	image.fill(Color("304150"))
	placeholder = ImageTexture.create_from_image(image)
	previews = Previews.new(); add_child(previews)
	previews.preview_ready.connect(_preview_ready)
	previews.identified.connect(func(id: String, kind: String): catalog.set_kind(id, kind))
	previews.failed.connect(func(id: String, error: String): errors[id] = error; _schedule_refresh())
	catalog.changed.connect(_schedule_refresh)
	catalog.error.connect(func(text: String): message.emit(text))

func _button(text: String, callback: Callable, parent: Node) -> Button:
	var button := Button.new(); button.text = text; button.pressed.connect(callback); parent.add_child(button)
	return button

func open_project(directory: String) -> void:
	project_directory = directory
	current_folder = ""; selected_id = ""; icons.clear(); errors.clear()
	previews.open_project(directory)
	catalog.open_project(directory)

func refresh() -> void:
	errors.clear()
	catalog.discover()

func _schedule_refresh() -> void:
	if not refresh_pending:
		refresh_pending = true
		_refresh.call_deferred()

func _refresh() -> void:
	refresh_pending = false
	if cards == null:
		return
	refreshing = true
	var old_selection := selected_ids()
	var scroll := cards.get_v_scroll_bar().value
	if not current_folder.is_empty() and not catalog.folders.has(current_folder):
		current_folder = ""
	folders.clear()
	var root := folders.create_item(); root.set_text(0, "Assets"); root.set_metadata(0, "")
	_build_folders(root, "")
	if current_folder.is_empty():
		root.select(0)
	for child in breadcrumbs.get_children():
		child.free()
	_button("Assets", func(): _navigate(""), breadcrumbs)
	var chain: Array[String] = []
	var parent := current_folder
	while catalog.folders.has(parent):
		chain.push_front(parent); parent = catalog.folders[parent].parent
	for id in chain:
		_button("/ " + catalog.folders[id].name, func(): _navigate(id), breadcrumbs)
	cards.clear()
	var ids: Array = catalog.query(current_folder, search.text, ["all", "mesh", "material"][filter.selected])
	for id in ids:
		var entry: Dictionary = catalog.entries[id]
		var available: bool = catalog.available(id)
		var caption: String = entry.name + (" (missing)" if not available else "")
		var index := cards.add_item(caption, icons.get(id, placeholder))
		cards.set_item_metadata(index, id)
		cards.set_item_tooltip(index, caption + "\n" + id +
			("\n" + str(errors[id]) if errors.has(id) else ""))
		if not available:
			cards.set_item_custom_fg_color(index, Color("cf8c80"))
		if id in old_selection:
			cards.select(index, false)
		if available and not errors.has(id):
			previews.request(id)
	cards.get_v_scroll_bar().set_deferred("value", scroll)
	empty.visible = ids.is_empty()
	empty.text = "No matching assets." if not search.text.is_empty() else "Drop model or image files here, or use Ingest asset."
	refreshing = false
	if catalog.entries.has(selected_id):
		asset_details_changed.emit(selected_id, _details(selected_id))
	_prioritize.call_deferred()

func _build_folders(parent: TreeItem, id: String) -> void:
	var children: Array = catalog.folders.keys().filter(func(key: String): return catalog.folders[key].parent == id)
	children.sort_custom(func(a: String, b: String): return catalog.folders[a].name.naturalnocasecmp_to(catalog.folders[b].name) < 0)
	for child in children:
		var item := folders.create_item(parent)
		item.set_text(0, catalog.folders[child].name); item.set_metadata(0, child)
		if current_folder == child:
			item.select(0)
		_build_folders(item, child)

func _navigate(id: String) -> void:
	current_folder = id
	selected_id = ""; cards.deselect_all()
	search.text = ""
	_schedule_refresh()

func _folder_selected() -> void:
	if not refreshing and folders.get_selected() != null:
		_navigate(str(folders.get_selected().get_metadata(0)))

func selected_ids() -> Array:
	var result := []
	if cards != null:
		for index in cards.get_selected_items():
			result.append(cards.get_item_metadata(index))
	return result

func _asset_selected(index: int, selected: bool) -> void:
	if refreshing or not selected:
		return
	selected_id = cards.get_item_metadata(index)
	asset_selected.emit(selected_id, _details(selected_id))

func _details(id: String) -> Dictionary:
	var details: Dictionary = catalog.entries[id].duplicate(true)
	details["asset"] = catalog.absolute_path(id)
	details["available"] = catalog.available(id)
	details["folder_path"] = catalog.folder_path(details.folder)
	details["texture"] = icons.get(id, placeholder)
	details["ingestion"] = catalog.ingestion_info(id)
	return details

func _preview_ready(id: String, texture: Texture2D, kind: String) -> void:
	icons[id] = texture
	catalog.set_kind(id, kind)
	for index in range(cards.item_count):
		if cards.get_item_metadata(index) == id:
			cards.set_item_icon(index, texture)
	thumbnail_changed.emit(id, texture)

func _prioritize() -> void:
	var ids := []
	for i in range(cards.item_count):
		var rect := cards.get_item_rect(i)
		rect.position.y -= cards.get_v_scroll_bar().value
		if rect.intersects(Rect2(Vector2.ZERO, cards.size)):
			ids.append(cards.get_item_metadata(i))
	previews.prioritize(ids)

func _name_dialog(title: String, initial: String, callback: Callable) -> void:
	if project_directory.is_empty():
		message.emit("Open a project first."); return
	var dialog := ConfirmationDialog.new(); dialog.title = title
	var field := LineEdit.new(); field.text = initial; field.custom_minimum_size.x = 300
	dialog.add_child(field); add_child(dialog)
	dialog.confirmed.connect(func(): callback.call(field.text); dialog.queue_free())
	dialog.canceled.connect(dialog.queue_free)
	field.text_submitted.connect(func(_value: String): dialog.confirmed.emit())
	dialog.popup_centered(); field.grab_focus(); field.select_all()

func _remove() -> void:
	if not catalog.folders.has(current_folder):
		message.emit("Select a folder to remove."); return
	var dialog := ConfirmationDialog.new(); dialog.title = "Remove folder"
	dialog.dialog_text = "Remove the empty folder %s from disk?" % catalog.folder_path(current_folder)
	add_child(dialog)
	var id := current_folder
	dialog.confirmed.connect(func():
		if catalog.remove_folder(id): _navigate(catalog.folders.get(id, {}).get("parent", ""))
		dialog.queue_free())
	dialog.canceled.connect(dialog.queue_free); dialog.popup_centered()

func current_directory() -> String:
	return catalog.folder_directory(current_folder)

# The folder an OS file drop is aimed at: the folder under the pointer, or the open one.
func drop_folder(global_position: Vector2) -> String:
	if is_visible_in_tree() and folders.get_global_rect().has_point(global_position):
		var item := folders.get_item_at_position(folders.get_local_mouse_position())
		if item != null:
			return str(item.get_metadata(0))
	return current_folder

func register_ingestion(_asset: String) -> void:
	catalog.discover()
