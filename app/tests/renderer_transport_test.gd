extends SceneTree

const RendererClient = preload("res://scripts/renderer_client.gd")
var failures := 0
var responses: Array[Dictionary] = []

func check(condition: bool, message: String) -> void:
	if not condition:
		push_error(message)
		failures += 1

# How a Windows worker (Remix Plus's) is started on another system: under Wine, with the frame relay layer.
func check_wine_launch() -> void:
	if OS.get_name() == "Windows":
		check(not RendererClient.needs_wine("C:/build/remix-renderer-plus.exe"), "Windows runs its workers directly")
		return
	check(RendererClient.needs_wine("/build/remix-renderer-plus.exe") and not RendererClient.needs_wine("/build/remix-renderer"), "Only a Windows worker runs under Wine")
	var directory := OS.get_environment("REMIX_STUDIO_SETTINGS_DIR").path_join("wine-launch")
	if directory.begins_with("wine-launch"): directory = ProjectSettings.globalize_path("user://wine-launch-test")
	DirAccess.make_dir_recursive_absolute(directory.path_join("frame_relay"))
	var worker := directory.path_join("remix-renderer-plus.exe")
	var bare := RendererClient.wine_launch(worker, "/tmp/channel/frames", Vector2i(1280, 720))
	check(bare[bare.size() - 1] == worker and bare[bare.size() - 2] == ("wine" if OS.get_environment("REMIX_WINE").is_empty() else OS.get_environment("REMIX_WINE")), "The command ends with Wine and the worker")
	check(not "\n".join(bare).contains("OPENTOOLKIT_FRAME_CHANNEL"), "Without the layer beside the worker no relay is announced, so the worker shows its own window")
	FileAccess.open(directory.path_join("frame_relay/VkLayer_opentoolkit_frame_relay.json"), FileAccess.WRITE).store_string("{}")
	var relayed := RendererClient.wine_launch(worker, "/tmp/channel/frames", Vector2i(1280, 720))
	check("OPENTOOLKIT_FRAME_CHANNEL=/tmp/channel/frames" in relayed and "OPENTOOLKIT_FRAME_SIZE=1280x720" in relayed, "The layer gets the channel and the frame size")
	var layers := ""
	var folders := ""
	for argument in relayed:
		if argument.begins_with("VK_INSTANCE_LAYERS="): layers = argument.get_slice("=", 1)
		if argument.begins_with("VK_ADD_LAYER_PATH="): folders = argument.get_slice("=", 1)
	check(layers.split(":")[-1] == RendererClient.RELAY_LAYER and folders.split(":")[-1] == directory.path_join("frame_relay"), "The layer is enabled for the worker, after any the user enabled")
	check(not "\n".join(RendererClient.wine_launch(worker, "", Vector2i(1280, 720))).contains("VK_INSTANCE_LAYERS"), "Without a frame channel the layer stays off")
	DirAccess.remove_absolute(directory.path_join("frame_relay/VkLayer_opentoolkit_frame_relay.json"))
	DirAccess.remove_absolute(directory.path_join("frame_relay"))
	DirAccess.remove_absolute(directory)

# A relayed worker's present that did not reach the shared frame: the editor must not wait for the shared image
# (nothing will signal it), and asks for the next frame.
func check_uncopied_frame() -> void:
	var client := RendererClient.new()
	client.set_process(false)
	client.shared_frames = true
	client.frame_pending = true
	client._deliver({"ok": true, "request_op": "frame", "result": {"status": "presented", "shared_frame": false}}, client.generation)
	check(not client.frame_pending and client.copy_context.is_empty(), "A present that was not copied must not start a copy of the shared frame")
	client.free()

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	# Exercise the real client thread and worker framing without starting Vulkan.
	var client := RendererClient.new()
	root.add_child(client)
	client.set_process(false)
	var worker := ProjectSettings.globalize_path("res://../build/remix-renderer" + (".exe" if OS.get_name() == "Windows" else ""))
	client.process = OS.execute_with_pipe(worker, [], true)
	if client.process.is_empty():
		push_error("Could not start protocol worker")
		quit(1)
		return
	client.response_received.connect(func(response: Dictionary): responses.append(response))
	# Queue before starting the writer to deterministically exercise coalescing.
	client.send({"op": "scene", "scene": {"revision": 1}})
	client.send({"op": "lights", "revision": 2})
	client.send({"op": "preview_transform", "path": "/Light", "revision": 2})
	client.send({"op": "lights", "revision": 3})
	check(client.messages.map(func(m: Dictionary): return m.op) == ["scene", "preview_transform", "lights"], "Light snapshots must coalesce while retaining the base geometry")
	check(client.messages.back().revision == 3, "Coalescing must retain the latest complete light snapshot")
	client.send({"op": "scene", "scene": {"revision": 4}})
	check(client.messages.size() == 1 and client.messages[0].op == "scene", "Full scenes must supersede pending lights and previews")
	client.send({"op": "lights", "revision": 5})
	client.send({"op": "preview_transform", "path": "/Mesh", "revision": 4})
	client.send({"op": "lights", "revision": 6})
	check(client.messages[1].op == "preview_transform", "Light updates must retain a pending mesh preview cancellation")
	client.messages.clear(); client.next_id = 0
	client.writer = Thread.new()
	client.writer.start(client._exchange_loop.bind(client.generation))
	# Non-ASCII content crosses transport boundaries. The unknown operation is
	# returned as an error, so both request and response exceed the former limit.
	var operation := "材🌲".repeat(10 * 1024 * 1024)
	client.send({"op": operation})
	client.send({"op": "hello"})
	var deadline := Time.get_ticks_msec() + 60000
	while responses.size() < 2 and Time.get_ticks_msec() < deadline:
		await process_frame
	check(responses.size() == 2, "Large transfer and following command must complete")
	if responses.size() == 2:
		check(responses[0].get("id") == 1 and responses[0].get("request_op") == operation, "Large response must retain request identity")
		check(responses[0].get("error") == "Unknown renderer operation: " + operation, "Large UTF-8 payload must round-trip intact")
		check(responses[1].get("id") == 2 and responses[1].get("ok", false), "A command after the large transfer must remain aligned")
		check(responses[1].get("result", {}).get("protocol") == RendererClient.PROTOCOL_VERSION, "Client and worker protocol must match")
	client.stop_worker()
	check(client.process.is_empty() and client.writer == null, "Worker shutdown must complete after large transfers")
	check_wine_launch()
	check_uncopied_frame()
	print("Renderer transport: %d failures" % failures)
	quit(1 if failures else 0)
