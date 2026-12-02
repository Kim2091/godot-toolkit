extends SpinBox
# A number field drawn like the RTX Remix Toolkit's: a bar filled to the value
# across its range, with the value centred on it. Drag sideways to scrub; click
# to type. It is still a SpinBox, so value, step and line editing work as usual.

const BAR := Color("11151a")
const FILL := Color("1f5f78")
const FILL_DISABLED := Color("2a3640")
const DRAG_THRESHOLD := 4.0
# Ranges wider than this are open-ended (scene units, intensities): no bar is drawn
# and dragging scrubs relative to the value instead of across the range.
const BOUNDED_SPAN := 70000.0

var pressed := false
var scrubbing := false
var press_x := 0.0
var press_value := 0.0

func _ready() -> void:
	var edit := get_line_edit()
	edit.alignment = HORIZONTAL_ALIGNMENT_CENTER
	edit.select_all_on_focus = true
	var clear := StyleBoxEmpty.new()
	clear.content_margin_left = 4; clear.content_margin_right = 4
	edit.add_theme_stylebox_override("normal", clear)
	edit.add_theme_stylebox_override("read_only", clear)
	var focus := StyleBoxFlat.new()
	focus.draw_center = false; focus.set_border_width_all(1); focus.border_color = Color("70d9c0")
	focus.set_corner_radius_all(3)
	edit.add_theme_stylebox_override("focus", focus)
	# No arrow buttons: the field is the whole bar.
	add_theme_constant_override("buttons_width", 0)
	add_theme_constant_override("field_and_buttons_separation", 0)
	var none := ImageTexture.create_from_image(Image.create(1, 1, false, Image.FORMAT_RGBA8))
	for icon in ["updown", "up", "up_hover", "up_pressed", "up_disabled", "down", "down_hover", "down_pressed", "down_disabled"]:
		add_theme_icon_override(icon, none)
	for box in ["up_background", "up_background_hovered", "up_background_pressed", "up_background_disabled",
			"down_background", "down_background_hovered", "down_background_pressed", "down_background_disabled"]:
		add_theme_stylebox_override(box, StyleBoxEmpty.new())
	edit.gui_input.connect(_edit_input)
	value_changed.connect(func(_value: float): queue_redraw())
	resized.connect(queue_redraw)

func bounded() -> bool:
	return max_value - min_value <= BOUNDED_SPAN and not allow_greater and not allow_lesser

func _draw() -> void:
	var rect := Rect2(Vector2.ZERO, size)
	var background := StyleBoxFlat.new()
	background.bg_color = BAR; background.set_corner_radius_all(3)
	draw_style_box(background, rect)
	if not bounded() or max_value <= min_value:
		return
	var ratio := clampf((value - min_value) / (max_value - min_value), 0.0, 1.0)
	if ratio <= 0.0:
		return
	var fill := StyleBoxFlat.new()
	fill.bg_color = FILL if editable else FILL_DISABLED
	fill.set_corner_radius_all(3)
	draw_style_box(fill, Rect2(Vector2.ZERO, Vector2(maxf(size.x * ratio, 6.0), size.y)))

func _edit_input(event: InputEvent) -> void:
	var edit := get_line_edit()
	if not editable or edit.has_focus():
		return
	if event is InputEventMouseButton and event.button_index == MOUSE_BUTTON_LEFT:
		if event.pressed:
			pressed = true; scrubbing = false
			press_x = event.position.x; press_value = value
		elif pressed:
			pressed = false
			if not scrubbing:
				# A click without a drag types into the field.
				edit.grab_focus(); edit.select_all()
			scrubbing = false
		edit.accept_event()
	elif event is InputEventMouseMotion and pressed:
		var offset: float = event.position.x - press_x
		if not scrubbing and absf(offset) < DRAG_THRESHOLD:
			edit.accept_event()
			return
		scrubbing = true
		if bounded():
			value = press_value + offset / maxf(size.x, 1.0) * (max_value - min_value)
		else:
			# Open ranges scrub by a share of the value, so small and large values both move usefully.
			var rate := maxf(absf(press_value) * 0.005, step if step > 0 else 0.01)
			value = press_value + offset * rate
		edit.accept_event()
