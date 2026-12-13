extends SceneTree
# The light inspector's "Show in fog and haze" checkbox and its strength, on a
# stand-in document: needs neither the native extension nor a display (--headless).
const Inspector = preload("res://scripts/authoring_inspector.gd")
const LIGHT := "/RootNode/lights/light_0123456789ABCDEF"
const PROPERTY := "inputs:volumetric_radiance_scale"
const ID := LIGHT + "|" + PROPERTY
var failures := 0
var inspector: Control
var commands: Array = []
var inherited := 1.0
var authored: Variant = null

func check(condition: bool, message: String) -> void:
	if not condition:
		push_error(message); failures += 1

func refresh() -> void:
	inspector.show_selection({"path": LIGHT, "authoring": {"kind": "light", "type": "SphereLight", "light_type": "SphereLight", "editable": true, "fields": [
		{"property": PROPERTY, "path": LIGHT, "label": "Fog and haze strength", "group": "Light", "type": "float", "control": "number",
			"default": 1.0, "value": inherited if authored == null else authored, "min": 0.0, "max": 65504.0, "overridden": authored != null,
			"switch": {"label": "Show in fog and haze", "tooltip": "Off: no glow in fog."}}]}})

# What the document does with the inspector's commands.
func apply(command: Dictionary) -> void:
	commands.append(command)
	authored = null if command.op == "reset_authoring_property" else command.value
	refresh()

func toggle(on: bool) -> void:
	inspector.controls[ID].switch.button_pressed = on

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	inspector = Inspector.new()
	root.add_child(inspector)
	inspector.command_requested.connect(apply)
	refresh()
	var box: CheckButton = inspector.controls[ID].switch
	var number: SpinBox = inspector.controls[ID].widget
	check(box.button_pressed and number.value == 1.0 and commands.is_empty(), "A light shows in fog by default, and showing it writes nothing")
	toggle(false)
	check(commands.size() == 1 and authored == 0.0 and number.value == 0.0 and not box.button_pressed, "Off writes strength 0, once")
	toggle(true)
	check(commands.size() == 2 and authored == null and number.value == 1.0 and box.button_pressed, "On again resets a strength that was never set")
	number.value = 2.5; inspector._commit_spin(ID)
	toggle(false); toggle(true)
	check(is_equal_approx(authored, 2.5) and is_equal_approx(number.value, 2.5), "On again restores the strength set before")
	number.value = 0.0; inspector._commit_spin(ID)
	check(not box.button_pressed, "A strength of 0 unchecks the box")
	number.value = 0.5; inspector._commit_spin(ID)
	check(box.button_pressed, "A strength above 0 checks it")
	# The last strength is kept while another object is selected.
	toggle(false)
	inspector.show_selection({})
	refresh()
	check(not inspector.controls[ID].switch.button_pressed, "The box follows the document after reselecting")
	toggle(true)
	check(is_equal_approx(authored, 0.5), "The last strength survives changing the selection")
	# Undo and redo change the document; the box follows without writing.
	var count := commands.size()
	authored = 0.0; refresh()
	check(not inspector.controls[ID].switch.button_pressed and commands.size() == count, "Undo moves the box without a new edit")
	# A light already off in a reopened project, and one a capture turned off.
	inspector.switch_memory.clear()
	toggle(true)
	check(authored == 1.0, "Without a known strength, on means 1")
	inspector.switch_memory.clear(); inherited = 0.0; authored = null; refresh()
	toggle(true)
	check(authored == 1.0, "A light turned off below the authoring layer can be turned on")
	print("Light haze switch: %d failures" % failures)
	quit(1 if failures else 0)
