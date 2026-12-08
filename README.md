> This project uses AI-generated code

# OpenToolkit

Alternative to [toolkit-remix](https://github.com/NVIDIAGameWorks/toolkit-remix), supports both [Remix Plus](https://github.com/RemixProjGroup/dxvk-remix) and [OpenRemix](https://github.com/OpenRenderCollective/OpenRemix). Focuses on ease of use, no bloat, and performance. 

## Remix Plus in the viewport

With a Remix Plus checkout (`REMIX_PLUS_INCLUDE_DIR`), the Remix renderer uses the `remix-renderer-plus` worker. After
startup it asks the runtime which material structs it reads (`remixapi_QueryStructSupport`, or the named
`remixapi_Get*Version` exports on runtimes without it) and sends only those: the sprite sheet struct (emission-only
animation) for opaque and translucent materials, the others for opaque materials only. Runtime options a runtime does not have
are logged and skipped instead of stopping the render settings. The inspector dims fields the active renderer does
not show, and says which fields (such as the Remix Flags) show in game only; they stay editable, since a mod is
authored for the game's runtime.

## Golden checks

`golden_tests` compares the scene JSON and the exported `mod.usda` of the test fixtures with `tests/fixtures/golden`.
Record them with `golden_tests --record` on a commit that does not change what the toolkit writes, then configure
again to register the test. `remix_plus_submission_tests` (built with `REMIX_PLUS_INCLUDE_DIR`) checks what the Plus
worker chains, without a GPU.
