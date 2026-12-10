extends SceneTree

# Remix Plus in the embedded viewport: frames arrive as shared GPU images (on
# Linux from the Windows worker under Wine, through the frame relay layer), and
# an edit of an energy-conserving BSDF input changes the shaded image.
# Needs a desktop session, the Plus worker (build/remix-renderer-plus) and a
# Remix Plus runtime (REMIX_RUNTIME_PATH, or the one bootstrap.py registered).

const MATERIAL := "/RootNode/Looks/mat_0123456789ABCDEF/Shader"
const SAMPLE_MSEC := 1000
const STILL := 0.02

var app: Control
var presented := 0
var uncopied := 0
var deadline := 0
var test_directory := ""
var frame_times: PackedInt64Array = []
var samples: Array[Image] = []
var next_sample := 0
var next_heartbeat := 0
var sampling := false
var steady_from := -1
var control: Image
var noise := 0.0
var edited := false

func _initialize() -> void:
	_run.call_deferred()

func _fail(message: String) -> void:
	push_error(message)
	if app != null: app.renderer.stop_worker()
	quit(1)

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
	# A small light well above the surface, so the surface is lit but not burnt out.
	app._command({"op": "set_authoring_property", "path": app.selection, "property": "inputs:radius", "value": 0.3})
	app._select("/RootNode/instances/inst_0123456789ABCDEF_0")
	app.viewport.frame_selection()
	app.renderer.response_received.connect(_response)
	app.renderer.status_changed.connect(func(message: String): print(message))
	deadline = Time.get_ticks_msec() + 600000

func _response(response: Dictionary) -> void:
	if not response.get("ok", false):
		_fail(str(response))
		return
	if response.get("request_op") == "start":
		var result: Dictionary = response.get("result", {})
		if not result.get("capabilities", {}).has("remix_plus"):
			_fail("The Remix renderer did not start the Remix Plus worker")
		elif result.get("presentation") != "shared_vulkan":
			_fail("Remix Plus frames are not shared with the editor: " + str(result.get("frame_error", "no reason given")))
		return
	if response.get("request_op") != "frame":
		return
	presented += 1
	# A relayed worker reports presents that did not reach the shared frame; they should be rare.
	if not response.get("result", {}).get("shared_frame", true): uncopied += 1
	frame_times.append(Time.get_ticks_usec())
	_heartbeat()
	if next_sample == 0:
		next_sample = Time.get_ticks_msec() + SAMPLE_MSEC
	elif Time.get_ticks_msec() >= next_sample and not sampling:
		sampling = true
		await _sample()
		sampling = false
		next_sample = Time.get_ticks_msec() + SAMPLE_MSEC

# REMIX_STUDIO_TEST_HEARTBEAT names a file that gets the frame count about once a second while frames arrive,
# so a runner can stop a run whose editor no longer moves (a test cannot report that itself).
func _heartbeat() -> void:
	var path := OS.get_environment("REMIX_STUDIO_TEST_HEARTBEAT")
	if path.is_empty() or Time.get_ticks_msec() < next_heartbeat:
		return
	next_heartbeat = Time.get_ticks_msec() + 1000
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file != null: file.store_line("%d frames, %d not copied, %s" % [presented, uncopied, "edited" if edited else "not edited"])

# One image a second: wait until the scene stands still (shaders compiled, textures in,
# the denoiser settled), take that as the control, edit the material and compare.
func _sample() -> void:
	samples.append(await _capture("sample"))
	if samples.size() < 2:
		return
	var previous := samples[samples.size() - 2]
	var current := samples[samples.size() - 1]
	var change := _compare(previous, current)
	if edited:
		if samples.size() >= 3 and _compare(samples[samples.size() - 2], current).x < STILL:
			_finish(current)
	elif change.x < STILL and _lit(current) >= 200 and not _compiling_shaders():
		control = current
		control.save_png(test_directory.path_join("control.png"))
		noise = change.x
		steady_from = frame_times.size()
		app._command({"op": "set_authoring_property", "path": MATERIAL, "property": "inputs:fuzz_color", "value": [1, 0, 0]})
		app._command({"op": "set_authoring_property", "path": MATERIAL, "property": "inputs:fuzz_weight", "value": 1.0})
		edited = true
		samples.clear()

# On a first run the runtime compiles its shaders and shows a still progress screen meanwhile.
# Remix Plus logs when that starts and ends.
func _compiling_shaders() -> bool:
	var text := FileAccess.get_file_as_string(app.renderer.log_path)
	return text.contains("[ShaderPrewarm] startup prewarm:") and not text.contains("[ShaderPrewarm] startup prewarm finished")

func _capture(name: String) -> Image:
	await RenderingServer.frame_post_draw
	var image := root.get_texture().get_image()
	image.save_png(test_directory.path_join(name + ".png"))
	return image

# The mean difference per channel, and the mean shift of red over green, over the lit pixels of the rendered view.
func _compare(a: Image, b: Image) -> Vector2:
	var area: Rect2 = app.viewport._view_rect()
	area = root.get_final_transform() * app.viewport.get_global_transform_with_canvas() * area
	var difference := 0.0
	var red := 0.0
	var count := 0
	for y in range(int(area.position.y), int(area.end.y), 2):
		for x in range(int(area.position.x), int(area.end.x), 2):
			var p := a.get_pixel(x, y)
			var q := b.get_pixel(x, y)
			# Lit surface only: the background does not change.
			if maxf(maxf(p.r, p.g), maxf(p.b, maxf(q.r, maxf(q.g, q.b)))) < 0.05:
				continue
			difference += (absf(p.r - q.r) + absf(p.g - q.g) + absf(p.b - q.b)) / 3.0
			red += (q.r - q.g) - (p.r - p.g)
			count += 1
	return Vector2(difference, red) / maxf(count, 1)

func _lit(image: Image) -> int:
	var area: Rect2 = app.viewport._view_rect()
	area = root.get_final_transform() * app.viewport.get_global_transform_with_canvas() * area
	var lit := 0
	for y in range(int(area.position.y), int(area.end.y), 2):
		for x in range(int(area.position.x), int(area.end.x), 2):
			var pixel := image.get_pixel(x, y)
			if maxf(pixel.r, maxf(pixel.g, pixel.b)) > 0.15: lit += 1
	return lit

func _finish(fuzz: Image) -> void:
	deadline = 0
	if app.viewport.rendered_texture == null:
		_fail("The shared GPU frame was not attached to the viewport")
		return
	fuzz.save_png(test_directory.path_join("fuzz.png"))
	var change := _compare(control, fuzz)
	print("Image change without an edit: %.5f; with red fuzz: %.5f (red shift %.5f)" % [noise, change.x, change.y])
	if change.x < noise * 3.0 + 0.01 or change.y <= 0.0:
		_fail("Editing the fuzz of the energy-conserving BSDF did not change the shaded image")
		return
	# Steady frames only: the first ones compile shaders and load textures.
	var intervals: Array[float] = []
	for i in range(steady_from, frame_times.size() - 1):
		intervals.append((frame_times[i + 1] - frame_times[i]) / 1000.0)
	intervals.sort()
	var total := 0.0
	for value in intervals: total += value
	print("Frame interval over %d frames at %dx%d: mean %.2f ms, median %.2f ms (%.1f frames per second)" % [intervals.size(),
		app.renderer.output_size.x, app.renderer.output_size.y, total / intervals.size(), intervals[intervals.size() / 2], 1000.0 * intervals.size() / total])
	print("Presents that did not reach the shared frame: %d of %d" % [uncopied, presented])
	if uncopied * 10 > presented:
		_fail("Too many presents did not reach the shared frame")
		return
	print("Remix Plus viewport passed: " + test_directory)
	app.renderer.stop_worker()
	await process_frame
	await process_frame
	quit(0)

func _process(_delta: float) -> bool:
	# A cold shader compile can take a quarter of an hour (one large pipeline compiles on a single thread).
	if deadline > 0 and Time.get_ticks_msec() > deadline and Time.get_ticks_msec() < 2400000 and _compiling_shaders():
		deadline = Time.get_ticks_msec() + 120000
	if deadline > 0 and Time.get_ticks_msec() > deadline:
		_fail("Remix Plus viewport test timed out after %d frames%s" % [presented, ": the runtime was still compiling its shaders" if _compiling_shaders() else ""])
	return false
