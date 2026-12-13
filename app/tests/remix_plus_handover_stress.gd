extends SceneTree

# One editor session that leans on the hand-over of Remix Plus's shared frames:
# a material edit per frame, bursts of edits right after an edited (slow) frame,
# output size changes (each restarts the worker and shares a new image) and a
# worker restart. Frames must keep arriving throughout, and an edit must still
# show at the end. Needs what remix_plus_viewport_smoke.gd needs.

const MATERIAL := "/RootNode/Looks/mat_0123456789ABCDEF/Shader"

var app: Control
var presented := 0
var uncopied := 0
var edits := 0
var starts := 0
var failure := ""
var next_heartbeat := 0
var test_directory := ""

func _initialize() -> void:
	_run.call_deferred()

func _fail(message: String) -> void:
	push_error(message)
	if app != null: app.renderer.stop_worker()
	quit(1)

func _response(response: Dictionary) -> void:
	if not response.get("ok", false):
		failure = str(response)
	elif response.get("request_op") == "start":
		starts += 1
		var result: Dictionary = response.get("result", {})
		if result.get("presentation") != "shared_vulkan":
			failure = "Remix Plus frames are not shared with the editor: " + str(result.get("frame_error", "no reason given"))
	elif response.get("request_op") == "frame":
		presented += 1
		if not response.get("result", {}).get("shared_frame", true): uncopied += 1
		_heartbeat()

# As in remix_plus_viewport_smoke.gd: lets a runner stop a run whose editor no longer moves.
func _heartbeat() -> void:
	var path := OS.get_environment("REMIX_STUDIO_TEST_HEARTBEAT")
	if path.is_empty() or Time.get_ticks_msec() < next_heartbeat:
		return
	next_heartbeat = Time.get_ticks_msec() + 1000
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file != null: file.store_line("%d frames, %d not copied, %d edits, %d worker starts" % [presented, uncopied, edits, starts])

# Waits for a number of new frames; false (and the test fails) when they do not come.
func _frames(count: int, seconds := 30) -> bool:
	var target := presented + count
	var deadline := Time.get_ticks_msec() + seconds * 1000
	while presented < target:
		if not failure.is_empty() or Time.get_ticks_msec() > deadline:
			_fail(failure if not failure.is_empty() else "No %d new frames within %d s (%d frames, %d edits, %d worker starts so far)" % [count, seconds, presented, edits, starts])
			return false
		await process_frame
	return true

func _material(property: String, value: Variant) -> void:
	app._command({"op": "set_authoring_property", "path": MATERIAL, "property": property, "value": value})

# A different material each time, so every edit reaches the runtime.
func _edit() -> void:
	edits += 1
	match edits % 3:
		0: _material("inputs:fuzz_color", [fmod(edits * 0.37, 1.0), fmod(edits * 0.11, 1.0), fmod(edits * 0.73, 1.0)])
		1: _material("inputs:fuzz_weight", fmod(edits * 0.29, 1.0))
		2: _material("inputs:reflection_roughness_constant", 0.2 + fmod(edits * 0.17, 0.6))

func _edit_each_frame(count: int) -> bool:
	for i in count:
		_edit()
		if not await _frames(1): return false
	return true

func _resize(size: Vector2i) -> bool:
	var values: Dictionary = app.render_settings.values.duplicate(true)
	values.width = size.x
	values.height = size.y
	var before := starts
	app._apply_render_settings(values)
	if not await _frames(30, 120): return false
	if starts == before or app.renderer.output_size != size:
		_fail("Changing the output size to %dx%d did not restart the worker at that size" % [size.x, size.y])
		return false
	return await _edit_each_frame(20)

# The mean of red minus green over the lit pixels of the rendered view.
func _red_excess() -> float:
	await RenderingServer.frame_post_draw
	var image := root.get_texture().get_image()
	image.save_png(test_directory.path_join("stress-%d.png" % edits))
	var area: Rect2 = root.get_final_transform() * app.viewport.get_global_transform_with_canvas() * app.viewport._view_rect()
	var total := 0.0
	var count := 0
	for y in range(int(area.position.y), int(area.end.y), 2):
		for x in range(int(area.position.x), int(area.end.x), 2):
			var pixel := image.get_pixel(x, y)
			if maxf(pixel.r, maxf(pixel.g, pixel.b)) < 0.05: continue
			total += pixel.r - pixel.g
			count += 1
	return total / maxf(count, 1)

func _run() -> void:
	app = load("res://main.tscn").instantiate()
	root.add_child(app)
	test_directory = app.root_directory.path_join(".work/integration/" + str(Time.get_ticks_usec()))
	app._command({"op": "create", "capture": app.root_directory.path_join("tests/fixtures/capture.usda"), "path": test_directory.path_join("project.usda")})
	if app.renderer.process.is_empty():
		_fail("Loading a project did not start the Remix Plus worker")
		return
	app._command({"op": "add_light", "path": "/RootNode/instances/inst_0123456789ABCDEF_0", "type": "SphereLight", "intensity": 50})
	app._command({"op": "transform", "path": app.selection, "translation": [0, 3, 0]})
	app._command({"op": "set_authoring_property", "path": app.selection, "property": "inputs:radius", "value": 0.3})
	app._select("/RootNode/instances/inst_0123456789ABCDEF_0")
	app.viewport.frame_selection()
	app.renderer.response_received.connect(_response)
	app.renderer.failed.connect(func(message: String): failure = message)
	# The first frames may wait for a cold shader compile.
	if not await _frames(30, 1500): return
	if not await _edit_each_frame(80): return
	# An edited frame takes the runtime longer; a burst of edits right behind it is the worst case for the hand-over.
	for burst in 15:
		_edit()
		if not await _frames(1): return
		for i in 8: _edit()
		if not await _frames(2): return
	for size in [Vector2i(1280, 720), Vector2i(640, 360), Vector2i(960, 540)]:
		if not await _resize(size): return
	var before := starts
	app.renderer.stop_worker()
	app._sync_renderer()
	if not await _frames(30, 120): return
	if starts == before:
		_fail("The worker did not start again")
		return
	if not await _edit_each_frame(20): return
	# After all of that an edit still shows.
	_material("inputs:fuzz_weight", 0.0)
	if not await _frames(60): return
	var plain := await _red_excess()
	_material("inputs:fuzz_color", [1, 0, 0])
	_material("inputs:fuzz_weight", 1.0)
	if not await _frames(60): return
	var red := await _red_excess()
	print("Remix Plus hand-over: %d frames, %d edits, %d worker starts, %d presents did not reach the shared frame" % [presented, edits, starts, uncopied])
	print("Red over green without fuzz: %.4f, with red fuzz: %.4f" % [plain, red])
	if red - plain < 0.02:
		_fail("The last fuzz edit does not show in the viewport")
		return
	if uncopied * 10 > presented:
		_fail("Too many presents did not reach the shared frame")
		return
	print("Remix Plus hand-over stress passed: " + test_directory)
	app.renderer.stop_worker()
	await process_frame
	await process_frame
	quit(0)
