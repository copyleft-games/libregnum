# Working on libregnum itself

Authoritative guide: `AGENTS.md` at the root of the checkout (read it before changing code), plus `docs/` (org-mode). This page is the short version and the traps that have actually bitten.

## Layout

| Path | What |
|------|------|
| `src/core/` | `LrgEngine` singleton, `LrgRegistry` (type names -> GTypes; engine types pre-registered at startup), data loader (YAML), asset manager/packs, `lrg-math3d` (shared Euler/quaternion/matrix math, TRS compose/decompose, look-at, projections; plain float-array functions) |
| `src/ecs/` | `LrgWorld`, `LrgGameObject`, `LrgComponent` and built-in components |
| `src/graphics/`, `src/scene/`, `src/shapes/`, `src/lighting/`, `src/postprocess/` | Rendering on graylib/raylib |
| `src/ui/` | Retained widgets (games); `src/gui/` immediate-mode GUI (tools; the editor is drawn with it) |
| `src/level/` | Runtime level module, always built (0.9.0+): `LrgLevel`, `LrgNode` (+ `lrg_node_get_world_matrix`), `LrgNodeVisual`, `LrgNodeTilemap`, `LrgTimeline`, `LrgComponentDesc`, `LrgScriptBinding`, `.rlevel`/`.rprefab` serializer, prefabs (`lrg_prefab_load_resolved`, `instantiate_linked`), `lrg_level_instantiate`. Works with `BUILD_EDITOR=0` |
| `src/editor/` | `BUILD_EDITOR=1` authoring layer: `LrgEditor` (commands, undo, selection), view math/picking (wraps `lrg-math3d`), gizmo, settings, external editor, IPC server, actions, validation, projects, asset database/`.meta`, scene import. The old `src/editor/lrg-level.h` etc. are forwarders to `src/level/` |
| `src/editor/ui/` | `LrgEditorApp`: the editor application (panels, viewport render, dialogs, play mode) |
| `src/editorctl/` | `lrgeditorctl` and the MCP tool table shared with `lrgeditor --mcp` |
| `src/mcp/` | In-game MCP server (`MCP=1`): input injection and `lrg_input_get_state`, ECS, save, debug (profiler, overlay, console, inspector) tools; `libregnum://engine/{info,config,registry}` resources |
| `src/launcher/` | `lrgldr` (game module runner), `lrgeditor` |
| `src/scripting/` | Lua, Python, GJS, crispy (C) backends |
| `src/audio/`, `src/music/` | Mixer, effects, Foley patches (`.rfoley`), encoder/decoder, loudness analysis (`src/audio/`); instruments, songs (`.rsong`), song player, MIDI files (`src/music/`, 0.10.0) |
| `src/template/` | Genre game templates (FPS, third person, racing, tycoon...) |
| `src/mmo/`, `src/net/` | Networking and MMO services |
| `editors/emacs/` | `libregnum.el` (+ ERT tests) |
| `deps/` | Submodules: graylib, yaml-glib, mcp-glib, crispy, cad-glib |
| `tests/` | GTest suites (`test-*.c`) and smoke scripts |

## Build and test

```bash
git submodule update --init --recursive
make -j"$(nproc)"                 # library, GIR, lrgldr, lrgeditor, lrgeditorctl
make test                         # all GTest suites
make SANITIZE=1 deps && make SANITIZE=1 lib && make -C tests SANITIZE=1 run-sanitize
make test-editorctl               # lrgeditorctl + MCP against a headless editor
make test-emacs                   # libregnum.el byte-compile (warnings = errors) + ERT
make test-editor-x11              # real window + real X input (Xvfb, xdotool, socat, yq)
make install-skills               # this skill into ~/.claude/skills (SKILLS_LINK=1 to symlink)
```

Options: `DEBUG=1`, `BUILD_GIR=0` (faster), `BUILD_EDITOR=0`, `BUILD_EDITOR_UI=0`, `EDITOR_MCP=0`, `MCP=1`, `CRISPY=0`, `STEAM=1`, `WINDOWS=1`.

## Conventions

- C `-std=gnu89`, gcc, `-Werror` with `-Wnull-dereference -Wformat=2 -Wmissing-prototypes -Wdeclaration-after-statement`: declarations at the top of blocks, prototypes for non-static functions, literal format strings. Fix warnings properly; never silence them.
- Tabs for indentation, GNU-style spacing `func (args)`, `/* */` comments only.
- GObject everywhere: `G_DECLARE_FINAL_TYPE`/`DERIVABLE`, `g_autoptr`, `g_steal_pointer`, properties in kebab-case, `LRG_AVAILABLE_IN_ALL` before public declarations.
- gtk-doc/GIR comment blocks in headers, once per identifier (duplicates make the GIR scanner warn, and the GIR build must be warning-free too).
- graylib boxed types (`GrlColor`, `GrlVector3`...) are freed, not unreffed.
- Docs in org-mode under `docs/`, updated in the same change; Conventional Commits; feature work in a git worktree under `./trees/`.

## Traps

- **Render layers vs LrgRenderLayer.** `LRG_RENDER_LAYERS_*` / `lrg_render_layers_*` (graphics/lrg-camera.h) are the 32 visibility layers filtered by a camera's `cull-mask`; `LrgRenderLayer` (`LRG_RENDER_LAYER_UI`, lrg-enums.h) is LrgRenderer's draw order. Drawables (static batch chunks, billboard batches, terrain chunks, particle systems) test the *active mask*, which only `lrg_camera_begin()` / `lrg_shadow_renderer_begin_pass()` install: render code using raw `BeginMode3D()` must bracket with `lrg_render_layers_set_active_mask()`, and hand-drawn meshes must test `lrg_render_layers_is_visible()` themselves.
- **Debug draw needs a flush every frame.** Record into `lrg_debug_draw_get_default()` (or a world/viewport instance), call `lrg_debug_draw_tick (dd, delta)` in update and `lrg_debug_draw_flush (dd, camera)` (or `_flush_matrices`) in render; one-frame primitives otherwise pile up to a 262144 cap. Call `draw_3d()` at the top level of the 3D mode, never inside `rlPushMatrix()`. Use `set_thickness()`, not `rlSetLineWidth()` (GL 3.3 core only guarantees 1-px lines). Subsystems record on their `LrgDebugCategory` and test `lrg_debug_draw_is_category_enabled()` first.
- **raylib `bool` under gnu89.** `<raylib.h>` without `<stdbool.h>` makes `bool` an int-sized enum while raylib returns a one-byte `_Bool`, so callers read garbage (the editor's mouse buttons read as always held; `RayCollision.hit` read padding). The build force-includes `stdbool.h` and `libregnum.h` includes it first. If you see `typedef enum bool` in effect anywhere, that file is broken.
- **raylib `Matrix` layout.** Fields are named by column-major storage index but declared in row order: convert by field name, never `memcpy` a `float[16]`. `raymath.h` is not gnu89-clean; do not include it.
- **`g_ptr_array_copy (src, NULL, NULL)`** inherits `src`'s free function: freeing the copy unrefs live objects. Pass a ref-copy function.
- **Unix socket paths** over 107 bytes are rejected; keep test sockets in `$XDG_RUNTIME_DIR`.
- **Input bugs** do not show in headless GUI tests (they inject input below raylib/GLFW): use `make test-editor-x11`. Under Xvfb by hand, point `XDG_RUNTIME_DIR` at an empty short directory or GLFW opens the window on your Wayland session.
- **GPU tests, editor runs and screenshots: always `build-aux/xrun.sh`** (isolated Xvfb 1920x1200, `-noreset`, X11 forced, short `XDG_RUNTIME_DIR`, throwaway `XDG_CONFIG_HOME`/`DATA`/`CACHE` so runs never touch `~/.config/libregnum/editor.yaml`; `-k` keeps real dirs). Screenshots at **1920x1080**: `lrgeditor --width 1920 --height 1080`, `lrgeditorctl screenshot out.png --window`; theme via `$XDG_CONFIG_HOME/libregnum/editor.yaml` (`theme: catppuccin-latte`). Recipe: AGENTS.md > Testing > GPU tests, editor runs and screenshots. Without `-noreset` a second window in one process fails with "X11: Failed to open display".
- **Level types are not editor code any more.** Put runtime level/prefab/serializer changes in `src/level/` (never in the `src/editor/` forwarders, which are excluded from the GIR scan); `src/level/` must not include editor headers. `tests/check-level-noeditor.sh` builds `BUILD_EDITOR=0` into `build/noeditor` and proves the level API is exported and runnable without the editor.
- **Tests must never touch the desktop.** Every test binary links `tests/lrg-test-guard.c` (through `TEST_LDFLAGS`); its constructor sets `LRG_EXTERNAL_EDITOR=none` before `main()`, so `lrg_external_editor_open()` starts nothing (a connected Emacs IPC client may still take the file). Do not `g_setenv()` it in a test's `main()` (0.10.0 removed the 33 per-test calls); keep `$(TEST_LDFLAGS)` in any custom link rule; `/editor-tools/desktop-guard` checks the guard is linked. A test that must spawn a program unsets the variable around that one call. Tests using `GTestDBus` fork its watcher (a throwaway up/down) BEFORE creating the GL context (a watcher forked after Mesa's threads deadlocks in Mesa's atexit and leaves a stuck process), and notifications go to the private test bus only, never the session bus. `test-ui-file-browser` treats no display as a skip.
- **libdex is initialized by libregnum (0.9.2).** Classes that hand out `DexFuture`s (`LrgAssetManager`, `LrgDataLoader`, `LrgSaveManager`, `LrgNetClient`, `LrgNetServer`) call `lrg_dex_ensure_init()` (`src/lrg-dex-private.h`, a once-guarded `dex_init()`) from their `class_init`. A new class that returns futures must do the same, or the first future aborts with "cannot create new instance of invalid type" unless the application called `dex_init()` itself. Applications may still call `dex_init()`.
- **MCP over stdio owns stdout.** `lrgeditor --mcp` duplicates fd 1 for the protocol and points fd 1 at stderr; never `printf` to stdout in code paths that run under it.

## Registry built-ins

`lrg_registry_register_builtin()` (run by engine startup) maps the engine's concrete, headlessly constructible types to kebab-case names: the C prefix without `lrg_` (`rigid-body`, `point-light2d`, `particle-emitter`, `item-def`), components without `-component` (`transform`, `sprite`, `collider`, `animator`). YAML `type:` fields and `lrg_ecs_spawn_object` resolve them without app registration; app registrations of the same name win. To add a type, append a row to `builtin_catalog` in `src/core/lrg-registry.c` and to the table in `docs/modules/core/registry.org`; `tests/test-registry.c` builds every entry from YAML.

## Extending the editor

- New user-facing command: add an action in `src/editor/ui/lrg-editor-app-actions.c` (id, label, category, default shortcut, callbacks). It appears in menus via the palette, gets a rebindable shortcut, and is callable as `lrgeditorctl run ID` and the `run_action` MCP tool.
- New IPC method: `lrg_editor_server_register_method()` (document methods in `lrg-editor-server.c`, app methods in `lrg-editor-app-actions.c`); document it in `docs/editor/ipc-protocol.org`; if agents should use it directly, add a row to the tool table in `src/editorctl/lrgeditorctl-mcp.c`.
- Any edit to the document goes through `LrgEditor` (commands, or `lrg_editor_snapshot_node()` + `lrg_editor_commit_node_state()`), never by poking nodes directly, so it is undoable and emits `changed`.

## Debug and visibility

- `src/debug/lrg-debug-draw.*`: immediate-mode debug geometry (lines, boxes, spheres, capsules, cylinders, cones, frustums, grids, axes, labels, 2D shapes) with durations, depth-tested/on-top lists and 32 toggleable categories; headless-inspectable. Docs: docs/modules/debug/debug-draw.org. Render layers: docs/modules/graphics/render-layers.org.

- Composite YAML loader + format writers: see references/formats.md.

## 3D runtime (0.9.0): LrgWorld3D / LrgEntity3D

- LrgWorld3D owns a root LrgEntity3D; add top-level entities with `lrg_world3d_add_entity()`. Entities: guid (set once), name, tags, active/visible/static, layer 0..31, local TRS (quaternion x,y,z,w + authored Euler kept by `set_rotation_euler`), ordered children and components.
- Frame: `lrg_world3d_step (dt)` = fixed_update (fixed-step 1/60, max-substeps 8, excess dropped) -> update -> late_update; then per camera `lrg_world3d_collect_render (world, camera, list)` and hand the LrgRenderList to LrgWorld3DRenderer.
- Components work for both 2D and 3D. 3D hooks (former `LrgComponentClass._reserved[0..7]`): attached_entity, detached_entity, fixed_update, late_update, collect_render, get_bounds, world_entered, world_exited. 2D attached/detached fire only for LrgGameObject owners; update fires for both. `lrg_component_get_entity()` / `get_owner_object()` / `get_world3d()`.
- collect_render: `lrg_render_item_init_for_entity (&item, entity, self)`; set kind/handles/material/flags; `lrg_render_item_set_local_bounds()`; `if (lrg_render_list_accepts (list, &item)) lrg_render_list_add (list, &item)`. Handles are borrowed; user_data is owned by the list.
- Lights: fill LrgLight3DDesc and `lrg_world3d_register_light (world, G_OBJECT (component), &d)` in world_entered/late_update; unregister in world_exited. Cameras: `lrg_world3d_register_camera (world, cam, priority)`; `lrg_world3d_get_active_camera()`.
- Traps: remove_child/set_parent(NULL) drop the parent's ref; transform-changed is coalesced inside a world (emitted at phase flushes); call `lrg_world3d_invalidate_bounds()` when a component's bounds change without a move; never remove the root; LrgCamera3D frustum uses near 0.05 / far 10000. LrgComponentClass has no reserved slots left.
- 3D components (`src/world3d/components/`): add with `lrg_entity3d_add_component()`. Drawing components submit render items in `collect_render` and never draw directly. Lights, cameras and listeners register with the world on `world_entered` and follow the entity in `late_update`. Forward is local -Z. Every setting is a GObject property (colours as `color-r/g/b/a`), so `.rlevel` visual params map by name with `_` -> `-`. Assets resolve lazily through an optional `asset-manager`, or through the renderer when the handle is NULL. Triggers emit `entered`/`exited` from `fixed_update` (entity world positions, filtered by `filter-tag` / `filter-component`). Find spawn points with `lrg_spawn_component_find (world, tag, team)`. Cameras are chosen by `priority`; force one with `lrg_camera_component_make_current()`. Everything works headless. Docs: docs/modules/world3d/components.org.
- `LrgWorld3DRenderer` draws an LrgWorld3D: `lrg_world3d_renderer_render (r, world, NULL /* active camera */, NULL /* screen */, 0, 0)` inside BeginDrawing. Flags (SHADOWS|SKY|CLEAR|DEBUG_DRAW by default, plus POST and BATCH_STATIC) and render modes match the editor viewport. Call `lrg_world3d_renderer_release()` before CloseWindow(). The renderer never ends the debug-draw frame. Tests: set `headless` and read `get_pass_count` / `get_recorded_entity`. The editor viewport and play-in-editor draw through the same renderer, so what the viewport shows is what the game draws. Docs: docs/modules/world3d/renderer.org.
- 3D level runtime: `lrg_level_load_world3d (path, world, &err)` loads and instantiates (register component types first with `lrg_registry_register`). One LrgEntity3D per node with the same GUID (`lrg_world3d_find_by_guid`); the world matrix equals `lrg_node_get_world_matrix`. Visual -> component: primitive/mesh -> LrgMeshRendererComponent (no material = editor grey), light -> LrgLightComponent (`light_type`, `spot_angle` is the full cone, halved into `outer-angle`), camera -> LrgCameraComponent, audio emitter -> LrgAudioSourceComponent (`radius` -> `max-distance`), sprite -> LrgBillboardComponent (fixed facing, aspect kept), tilemap -> LrgTilemapComponent; other params map by name (`_` -> `-`). Spawn prefabs with `lrg_level_instantiate_node_3d (lrg_prefab_instantiate (p), parent, world, NULL, &err)`. Draw with `lrg_world3d_step` + `lrg_world3d_renderer_render (r, world, NULL, NULL, 0, 0)`. Custom nodes can override `LrgNodeClass.instantiate_3d`. Guide: docs/guides/load-a-level-in-your-game.org; example: examples/level-3d-runtime.c.

### Lit shader (0.9.0 PBR) traps
- One lit shader (LrgLightSet) for batches, terrain, skinned meshes, mesh renderers, editor viewport: GGX/Smith/Schlick metallic-roughness. Colours in the C API are display/sRGB (never pre-linearize); the shader linearizes with pow 2.2 and re-encodes. Intensity scales the display colour (2 ~ 4.6x linear energy), not lux.
- Uniforms persist per program: a material sets pbrParams (metallic, roughness, occlusion strength, normal scale) / mapFlags / emissionOwn; a draw without a material must restore (0, 0.5, 1, 1) / 0 / w=0 (LRG_LIGHT_SET_DEFAULT_*).
- mapFlags: 1 normal, 2 legacy metallic-gloss, 4 height, 8 ORM (unit 4, glTF R=AO G=rough B=metal), 16 emission map, 32 unlit. emissionMap (unit 5) is ALWAYS sampled: bind white for even glow, black for none. Never write emissionColor from a material (it is the light set's global tint); use emissionOwn=(rgb*strength,1).
- Texture units: 0 albedo, 1 metal-gloss, 2 normal, 4 ORM, 5 emission, 6 height, 11 spot shadows, 12 sun, 13 point, 14/15 light grid, 16+ ENV/SSAO/decal hooks (7..10 on a 16-unit driver).
- Nothing drawn + glGetError 0x502 = a samplerCube on the same unit as sampler2D texture0: hook binders must claim a unit even when inactive; user lit programs need lrg_light_set_bind_shader() after lrg_light_set_apply() every frame.
- User lit shaders: "#version 330" + varyings + "out vec4 finalColor;" + lrg_light_set_get_glsl_library() + main calling lrg_light_shade()/lrg_surface()/lrg_light_pbr(); vertex = lrg_light_set_get_vertex_source(). Don't redeclare texture0/colDiffuse.
- Spot lights are point lights with a cone (same id space): add_spot_light / set_spot_light(NULL -> point). A spot's shadow priority (set_point_light_shadow) needs lrg_shadow_renderer_set_spots(res, n>0, dist); spots never take cubes. Per-light shadow bias in world units (0 = renderer's).
- Light layers: set_light_layers(id, mask) + set_draw_layers(mask) per draw; the sun and ambient ignore layers.

### Post-processing (0.9.0)
- `LrgPostProcessor` is real: `begin_capture` binds an RGBA16F target (RGBA8 fallback; `is_hdr_active`), `end_capture` rebinds the previous target, `render (dt)` runs enabled effects (priority order, ping-pong, blending off) and composites over the bound target (alpha, scaled). Renderers owning a scene texture call `lrg_post_processor_process (p, tex, dt)` and draw the returned texture. `set_auto_resize`, `set_quality` (LrgPostQuality -> each effect's `quality-tier`), `release` before CloseWindow. Headless: state only.
- Effect contract: `apply` runs with the target FBO bound, blending disabled; draw the whole target (`lrg_post_effect_draw_fullscreen`), leave the FBO bound and blending off. Helpers `lrg_post_effect_compile_shader`, `lrg_post_effect_bind_framebuffer`. Never touch GL in `initialize` (effects are added before windows open); compile lazily + implement LrgPrewarmable.
- `LrgTonemap` (ACES default / filmic / Reinhard / none, exposure EV, white point, `linear-input`; CPU twin `lrg_tonemap_apply_rgb`). Base intensity (`lrg_post_effect_set_intensity`, a stack's weight) scales every built-in effect.

### Depth prepass, SSAO, decals (0.9.0)
- `LrgDepthPrepass` (depth + view normals from the main camera; `record (camera, func, data)` or `begin`/`end`; never inside another texture mode) feeds `LrgSsao` (`lrg_ssao_render (ssao, prepass)`, read in the lit shader by `lrg_ssao()`; it darkens indirect light only).
- `LrgDecal` boxes project along local -Y (U along +X, V along +Z, image top at -Z); `LrgDecalSet` selects and bins them per frame (`lrg_decal_set_select`) and is bound with `lrg_light_set_set_decals`. Decal edits after `select()` show next select. `LrgDecalComponent` registers with `lrg_decal_component_get_world_set (world)`; the renderer must call `lrg_decal_component_sync_world` + `select` each frame.
- Custom shaders paste `lrg_ssao_get_glsl()` / `lrg_decal_set_get_glsl()` (define `vec3 lrg_to_linear(vec3)` first) and bind with `lrg_ssao_bind` / `lrg_decal_set_bind (..., LRG_LIGHT_SET_HOOK_UNIT)`. Docs: docs/modules/graphics/{depth-prepass,ssao,decal}.org.

### LOD (0.9.0)
- `LrgMeshSimplify` is our own C QEM edge collapse: it never moves vertices (output indexes a subset of the input, attributes stay valid); seams slide as wedge pairs and never open; borders locked by default; stops at `target-ratio` or `target-error`, whichever first. Headless: `lrg_mesh_simplify_indices()`, `_raylib_mesh()`; `_mesh()` uploads a `GrlMesh`.
- `LrgLodGroup`: up to 8 levels with decreasing "smallest screen size still used" thresholds (a positive last threshold culls), hysteresis, group/instance/global bias (`lrg_lod_set_global_bias`), force-level. Generate with `lrg_lod_group_new_from_model[_with_meta]()`; skinned models are refused. Per-view `LrgLodState` runs a dithered cross-fade.
- `LrgLodComponent` (`group`, or `mesh-asset` + `asset-manager`) selects per render list and packs `lodFade` into `item.user_data`. Renderers call `lrg_lod_bind_fade (prog, lrg_lod_component_get_item_fade (item, NULL))`; shaders paste `lrg_lod_get_glsl()` and call `lrg_lod_fade_discard()`, and depth/shadow programs must too.
- Traps: flat-shaded or per-face-UV meshes barely simplify (every vertex locked); use one render list per view.

### LrgWorld3DRenderer frame (0.9.0 M2)
- Frame order: lights -> environment (bake if dirty; ambient/fog/IBL onto the light set) -> decals -> SHADOW -> PREPASS + SSAO (SSAO on, AO view, or volumetric) -> clear (RGBA16F scene image when POST runs) -> SKY (environment sky else dome) -> OPAQUE -> CUTOUT -> VOLUMETRIC -> TRANSPARENT -> overlays/debug -> POST (lrg_post_processor_process, one pass per enabled effect). Guide: docs/guides/rendering-pipeline.org.
- Look precedence: lrg_world3d_renderer_set_environment/set_post_stack (override, callers/editor previews) > lrg_world3d_get_environment/get_post_stack (world; render()/render_view() only) > lrg_world3d_renderer_set_fallback_look (editor feeds the level look here). render_list() has no world: use the override or fallback.
- Bake + probes on a loading screen: lrg_world3d_renderer_bake_environment (r, &err); lrg_world3d_renderer_capture_probes (r, world) (probes live on the environment; LrgReflectionProbeComponent adds itself); capture_probe() captures one from any list. Probes are picked per item (item bounds centre), not per camera.
- Switches: set_ssao_enabled (default off; tune via get_ssao), set_decals_enabled, set_ibl_enabled, set_volumetric_enabled (runs only if the environment enables it). Decals: world renders bind lrg_decal_component_get_world_set(world); render_list binds lrg_world3d_renderer_get_decal_set().
- Items: the item colour is final (no material multiply; 0.8 squared it). LrgMaterial items: apply/apply_state per draw, not static-batched; LrgMaterial3D items: pbrParams + emissionOwn only. lodFade is set per item from lrg_lod_component_get_item_fade. lrg_world3d_renderer_get_material(r, "x.rmat") is the .rmat cache.
- Debug modes (also LrgEditorRenderMode, same order): overdraw, uv, light-complexity, ao (always runs SSAO), reflections; they skip sky and post and clear to black.
- Profiling: lrg_world3d_renderer_set_timing(r, TRUE) then get_pass_time(r, LRG_WORLD3D_RENDER_PASS_*) (ms, GPU-synced per pass).
- Preview post processor = bloom, tonemap (filmic +1 EV), vignette, fxaa, color-grade.
- Editor: lrg_editor_scene_renderer_set_cull_mask(slot), get_lod_group(asset) (forced level previews), recapture_probes(); decal / reflection-probe nodes and material: refs draw while authoring.

### Animation import and retargeting (0.9.0 M4)
- `LrgGltfAnimation` (headless; raylib's compiled cgltf): `new_from_file/_bytes`, `create_skeleton(skin)`, `create_clip(s)`, `create_skinned_mesh(skin)`, `create_mesh(mesh)`. Shortcuts: `lrg_gltf_load_skeleton(path, skin, &err)`, `lrg_gltf_load_clips(path, &err)`.
- Bone i = skin joint i = skinned-mesh bone i. Bone, track and morph group names all come from `lrg_gltf_animation_get_node_name` (unique: "node_<i>" if unnamed, "<name>_<i>" if duplicated).
- Non-joint ancestors of root joints (the Armature) are folded into the root's bind pose and its channel keys: exact for uniform scale, non-uniform approximated with a warning; an animated Armature is not folded.
- Clip channels: `lrg_animation_clip_set_track_channel` (step/linear/cubic; cubic values in-tangent, value, out-tangent like glTF); channels win over keyframes; components without a channel come from `set_track_base_pose`. Morph weights: `add_weights_channel`/`sample_weights`, applied with `lrg_skinned_mesh_set_morph_group_weights`.
- Per frame: `lrg_skeleton_calculate_world_poses` then `lrg_skinned_mesh_apply_skeleton(mesh, skeleton)`. Inverse binds live on the skeleton. `LrgMorphTargets` (in lrg-skinned-mesh.h) blends lazily on the CPU; on the GPU path set_morph_targets makes vertex buffers dynamic.
- Retargeting: `LrgBoneMap` (`.rbonemap`; explicit pairs + name rules: prefix strip, case, separators/camel case, left/right -> `.l`/`.r`) and `LrgRetargeter` (skeleton-space rest alignment; translation NONE/ROOT/ALL; automatic scale from hip heights; `retarget_clip` bakes linear channels; `retarget_skeleton` is live). Skeletons need bone indices 0..n-1.
- Traps: graylib's raylib is built without `ImageDraw`. Cross-check new import paths against `lrg_gltf_geometry_pose` (pattern in test-gltf-animation).

### Sequences (0.9.0 M4)
- `LrgSequence` (`.rseq`) is played by `LrgSequencePlayer` into an `LrgWorld3D`, or by `LrgSequenceComponent` (registry `sequence`, props `sequence-path`, `autoplay`, `play-mode`, `rate`). Tracks bind entities by node GUID; a player binding override, or `"self"` on the component, retargets them.
- Call `lrg_sequence_player_advance(p, dt)` each frame. `scrub()` fires events (reverse order with `reverse=TRUE`) and starts no sounds; `set_time()` fires nothing.
- Traps: rotation channels are Euler radians (no slerp); unkeyed channels are untouched and `stop()` does not restore poses; bone tracks are bind-pose offsets and need `lrg_sequence_player_bind_skeleton()`; an animation clip is used if `animation-sample` is handled, else if registered with `add_clip`/`load_clips`; camera cuts need an `LrgCameraComponent` on the target and `stop()` hands the camera back (NULL); property tracks key numeric, boolean (switches at 0.5) and enum (rounded) properties only.
- Play a level timeline at runtime: `lrg_sequence_new_from_timeline(tl, fps)`.

### Baked lighting runtime (0.9.0 M3)
- `LrgLightmap3D` (`.rlightmap` + `.hdr` pages, entries keyed by entity/node GUID, uv2 scale/offset) and `LrgProbeGrid` (`.rprobes`, L2 SH, LrgEnvironment's convention) live on the world (`lrg_world3d_set_lightmap` / `add_probe_grid`). `LrgWorld3DRenderer` binds per item: lightmap entry, else `lrg_world3d_find_probe_grid(centre)`, else nothing. Values are linear irradiance/pi and replace only the indirect diffuse term.
- Light modes: realtime | mixed (bounce baked) | baked (direct+bounce in lightmaps; skipped on lightmapped draws only). `LrgLight3DDesc` has a `bake_mode` field.
- Traps: a mesh without texcoords2 reads uv2 (0,0) (one texel for the whole object); custom lit shaders must declare `in vec2 fragTexCoord2;` and call `lrg_baked_set_uv2(fragTexCoord2)`; duplicated nodes get new GUIDs and have no lightmap entry until the next bake; the sampler3D hook unit must never share a unit with a sampler2D (the baked binder claims it first); lightmapped items are not static-batched; on a 16-unit driver env/probes/lightmap/SSAO take 7..10 and decals get no unit.

### 2D skeletal animation (0.9.0)
- LrgSkeleton2D (bones/slots/skins/clips, .rskel2d), LrgSkinnedSprite (CPU-skinned 2D meshes, up to 4 weights, atlas region), LrgSkeleton2DClip, LrgSkeleton2DComponent for LrgGameObject (drawn by lrg_world_draw like sprite components).
- Frame: reset_pose -> clip_apply (A at 1, B at w to crossfade; unkeyed channels untouched) -> update_world -> draw (deforms). The component does this; properties skeleton-path, clip, speed, scale, flip-x/y, default-mix, show-bones; signals event(clip, event), finished(clip).
- Palette = world * inverse(bind), bind = setup-pose world without root; setup pose skins to identity. Auto weights: lrg_skeleton2d_compute_auto_weights (inverse distance to bone segments + neighbour smoothing).
- Traps: one skeleton per component; raylib culls back faces, so draw emits each triangle front-facing (keep that if you hand-draw); rotation keys are not wrapped; draw-order keys must name every slot.

### Lighting bake (0.9.0 M3)
- `LrgLightmapBaker` bakes `LrgLightmap3D` + `LrgProbeGrid`s on the CPU: `g_object_set (lrg_lightmap_baker_get_settings (b), "texels-per-unit", 8.0f, "samples", 256, NULL); lrg_lightmap_baker_add_world (b, world); lrg_lightmap_baker_bake_async (b, cancel, cb, data)`; in cb `bake_finish`, then `lrg_world3d_set_lightmap (world, lrg_lightmap_baker_get_lightmap (b))` + `lrg_world3d_add_probe_grid` for each of `get_probe_grids`. Sync: `lrg_lightmap_baker_bake (b, NULL, &err)`. `progress (phase, fraction)` arrives on the caller's main context, monotonic, ends with DONE/1.0; cancel gives `G_IO_ERROR_CANCELLED`.
- Traps: step the world once before `add_world` (lights register on world_entered); only mesh renderers with `static-lighting` take part and entries need an entity GUID (`lightmap-scale` 0 = probe-lit only); REALTIME lights are ignored, MIXED bounce only, BAKED direct+bounce (probes never hold direct light); soft shadows from `light-radius` / `sun-angle`; texels are linear irradiance/pi, albedo/emission given in sRGB; deterministic per `seed` on any thread count; sky sampled by paths only (use a directional light for the sun).
- Meshes without uv2 are unwrapped by `LrgUvUnwrap` (deterministic; resolution 64 / padding 2 / angle 50). raylib `GenMesh*` has no uv2: draw lightmapped primitives with `lrg_uv_unwrap_new_lightmap_primitive (prim, item->params)` (size in the vertices, world matrix only). `lrg_lightmap_baker_get_object_mesh (b, guid)` returns the baked mesh; `evaluate (p, n, rgb)` probes the light at a point; `G_MESSAGES_DEBUG=all` logs phase timings.

### Character animation (0.9.0 M4)
- LrgAnimGraph (.ranim) is both asset and runtime: layers of LrgAnimationStateMachine (states play a clip, a blend tree or a sub-machine; any-state transitions; exit_time crossing semantics, below 1 = once per loop; triggers consumed; interruption blends from a frozen pose), shared typed parameters, root motion (base layer, `xz`/`xyz`, stripped from the pose), and an IK post-pass (LrgIKGoal two_bone/ccd/fabrik/look_at/foot, world targets, raycast callback).
- Run it with LrgAnimatorComponent3D (registry `animator3d`) on an entity with an LrgSkinnedModelComponent; the animator pushes a palette with `set_palette`, which replaces clip playback (glTF models CPU-skinned, LrgSkinnedMesh GPU-skinned, drawn unlit as a CUSTOM item).
- Traps: one graph per character (`lrg_anim_graph_duplicate`); bones numbered 0..n-1; untracked bones take the bind pose; IK chains list the bones to turn plus an `effector`; bone axis +Y; LrgIKChain pole/target are model space, LrgIKGoal targets world space; additive layers measure against the bind pose; morph weights are not driven by the animator yet; the 2D LrgAnimatorComponent is unrelated.

### 3D physics: broadphase and layers (0.9.0 M5)
- `LrgBroadphase` is the dynamic AABB tree under `LrgDynamicsWorld`: proxies have a tight box, a fat box, a layer, a mask and a user id. Pass the step's displacement to `move_proxy`. Mark sleeping bodies SLEEPING and level geometry STATIC (only active proxies look for pairs). Call `rebuild()` after bulk-loading static geometry.
- Results use tight boxes (grow them for speculative contacts). Queries filter only by the `layer_mask` you pass, not the matrix: use `lrg_physics_layers_get_collide_mask (layers, my_layer)` for "what my layer hits". Ray callbacks return the new maximum distance (smaller clips, <= 0 stops). Never create/destroy/move proxies inside a callback.
- `LrgPhysicsLayers`: 32 slots, symmetric matrix; a pair collides when the matrix allows it AND each body's mask has the other's layer bit. Defaults 0-8: default, static, dynamic, kinematic, character, trigger, debris, ragdoll, projectile. Names can't be numbers or "all".
- `project.ryaml` root `physics:` block: `layers: [..]` (position = index, `''` = gap), `no_collide: [[a, b], ..]` (default everything collides). Games: `lrg_physics_layers_load_from_file (layers, "project.ryaml", &err)`; the editor: `lrg_project_get_physics_layers()`.

### 3D collision shapes and narrowphase (0.9.0 M5)
- `LrgPhysicsShape` (physics/lrg-physics-shape.h; LrgShape is the 2D drawing shape): immutable, shared by reference. Kinds: sphere, capsule(r, half_height of the SEGMENT, along Y), cylinder(r, half_h, Y), box(hx,hy,hz), convex hull (quickhull; `new_convex_hull(points, n_floats, radius, &error)`, keeps the input frame, read the COM from get_mass_properties), triangle mesh (`_full` takes per-triangle material/user ids and an active-edge angle; weld vertices or internal edges stay "active" and catch), heightfield (row-major z*n_x+x, grid from the local origin, LRG_PHYSICS_HEIGHTFIELD_HOLE), compound (add children before use), plane (solid where n.p < d). Mesh/heightfield/plane have no mass (static only).
- Transforms are rigid column-major 4x4 (lrg-math3d). NO scale: bake it into the shape. `get_mass_properties(shape, density, &mass, com[3], inertia[9])`: inertia about the COM, local axes; a hull's convex radius is not in its mass.
- Rays: `lrg_physics_shape_cast_ray` (local) / `lrg_collide_ray` (world); fraction in units of dir; starting inside a solid gives t=0.
- Contacts: `lrg_collide_shapes_all(a, xf_a, b, xf_b, spec, GArray<LrgContactManifold>)`: normal A->B, depth > 0 overlap, < 0 speculative, up to 4 points, feature_ids stable across steps. Use `_all` for compounds/meshes/heightfields. `lrg_collide_closest_points` (GJK/EPA, negative = depth), `lrg_collide_overlap`, `lrg_collide_cast(shape, xf_from, xf_to, target, xf_target, &toi, &hit)` (conservative advancement CCD with rotation).
- Debug/gizmos: `lrg_physics_shape_build_debug_mesh(shape, segments)` (local triangle soup, 9 floats per triangle). Docs: docs/modules/physics/physics-shape.org, collide.org.

### 3D physics: LrgDynamicsWorld solver (0.9.0 M5)
- `lrg_dynamics_world_add_body (world, shape, kind, mass, pos, rot|NULL, &id, &err)`; shapes are shared/immutable. Positions are the SHAPE ORIGIN; the solver works on the centre of mass (`get_center_of_mass`). Dynamic needs a volume shape (no mesh/heightfield/plane). Gravity defaults to ZERO.
- Ids: slot | generation<<24 (first ids 0,1,2...; removed ids never return). No body cap. Store your entity in `set_user_data` (guint64).
- Step: `lrg_dynamics_world_step (world, frame_dt, &n, &err)` runs fixed 1/60 substeps (cap 4); render with `get_interpolated_pose`. Per-substep logic: "pre-substep" signal.
- Move: forces/impulses/velocities for dynamic; `move_kinematic (pos, rot, dt)` every frame for kinematic (set_pose teleports and does not push). Fast+small => `set_ccd`.
- Layers: `set_layers (LrgPhysicsLayers)` + `set_body_layer (id, layer, mask)`; single pairs `set_collision_between`. Queries take a layer_mask and an ignore_body: `raycast`/`raycast_all`/`shape_cast`/`overlap_shape`/`overlap_aabb`; hit.body is the id, t in multiples of |dir| (use unit dirs).
- Events (queued, emitted after step, only computed while connected): contact-added (LrgDynamicsContact, A->B normal, relative_speed), contact-removed, sensor-entered/exited (`set_sensor`). Legacy `get_contact` keeps the "pushes A out" normal.
- Sleep is per island (default |v|^2+|w|^2 < 9e-4 for 30 substeps); contacts persist while asleep. Shape bodies default friction 0.5, damping 0.05; 0.8 primitives use the world material (friction 0).
- Joints: subclass LrgPhysicsConstraint (setup / warm_start / solve_velocity / solve_position / post_solve / reset_warm_start / debug_draw) on LrgSolverBody views (world frame = id G_MAXUINT, inv_mass 0, never NULL); `lrg_dynamics_world_add_constraint`. Never add/remove bodies or constraints inside a vfunc; disable instead.
- Tuning: `lrg_dynamics_world_get_contact_solver()` (velocity-iterations 10, position-iterations 2, slop 0.02, speculative 0.02, restitution-threshold 1 m/s). Debug: `lrg_dynamics_world_debug_draw (world, draw, LRG_DYNAMICS_DEBUG_ALL)`; env LRG_DYNAMICS_DEBUG=time|match. Single-threaded; ~80 bodies/ms on a 1000-box pile.

### 3D physics: joints and ragdolls (0.9.0 M5)
- `LrgJoint` (an `LrgPhysicsConstraint`) is the only joint type: kinds fixed / point / hinge / slider / distance / cone / swing-twist / six-dof. Every kind but distance is a 6-DOF preset, so any joint takes every axis call. Build with `lrg_joint_new_<kind> (world, a, b, anchor, axis, …, &err)` AFTER placing the bodies (frames are captured from the current poses), then `lrg_dynamics_world_add_constraint (world, LRG_PHYSICS_CONSTRAINT (j), NULL, &err)`. `b` may be `LRG_DYNAMICS_WORLD_BODY`. Files/editors use `lrg_joint_new (kind, a, b, pos_a, rot_a, pos_b, rot_b)` with local frames (anchors from the body ORIGIN, not the COM).
- The joint frame's X axis is the hinge / slider / twist / cone axis; rotation is split into twist (ROTATION_X) and swing (ROTATION_Y/Z). Measurements are body B relative to body A. `lrg_joint_set_limits (j, axis, min, max)` makes the axis limited (locked when min == max); cone swing limits are symmetric (use `LRG_JOINT_SWING_PYRAMID` for asymmetric ones).
- Motors: `lrg_joint_set_motor (j, axis, VELOCITY|POSITION, max_force)` + `set_motor_target_velocity/position` (rotation targets compose Rz*Ry*Rx; `set_target_orientation` takes a quaternion). Position motors are springs (`set_motor_spring`, default 2 Hz, damping 1) relative to the row's effective mass. Soft limits: `set_limit_spring` (translation axes; on a distance joint TRANSLATION_X, min == max = spring/damper). Friction: `set_friction`.
- Breakable: `set_break_force/torque`; the joint disables itself and emits `::broken (force, torque)` from inside the step: never add/remove bodies or constraints in that handler. `lrg_joint_repair()` re-enables. `lrg_joint_measure (j, world, t[3], angles[3], &err)` reads the current coordinates; `get_applied_force/torque` the last substep's load.
- Chains stretch under fast motion (≈1 % of link length at 2 position iterations): raise `lrg_contact_solver_set_position_iterations()`, not velocity iterations.
- Ragdolls: `LrgPhysicsAsset` (`.rphysasset`) + `LrgRagdoll`. `lrg_physics_asset_new_from_skeleton (skel, total_mass, radius_ratio)` generates a starting asset (stabilised masses); `lrg_ragdoll_new (asset, skel, &err)` → `set_root_transform (model→world)` → `add_to_world` (bodies from the skeleton's CURRENT world poses, layer `LRG_PHYSICS_LAYER_RAGDOLL`, parent/child collisions off) → per frame `lrg_ragdoll_write_pose()` after the world step. Joint limits are measured from the BIND pose. Powered: `set_mode (LRG_RAGDOLL_POWERED)` + `drive_to_pose (ragdoll, animated_skeleton)` each frame (pass the animated skeleton, not the one write_pose writes). Per-bone blend `set_bone_blend` (0 anim, 1 physics) blends with the skeleton's current local pose. Keep child/parent mass ratios near 1 (`lrg_physics_asset_stabilize`); powered motors need high damping (default 10 Hz, damping 8) because the spring sees one part but moves the whole chain.

### 3D physics on entities (0.9.0 M5)
- `lrg_world3d_ensure_physics (world)` attaches an `LrgDynamicsWorld` (gravity -9.81 Y, default layers); the world steps it inside its fixed updates; never step it yourself. `lrg_level_load_world3d()` attaches it for levels with physics blocks.
- Components: `LrgRigidBodyComponent` (registry `rigid-body3d`: kind, mass, friction, restitution, damping, gravity_factor, ccd, layer name, interpolate), `LrgColliderComponent3D` (`collider3d`: sphere / capsule (half_height = half the segment, along Y) / cylinder / box (half extents) / convex / mesh / plane, offset, rotation in degrees, trigger flag), `LrgJointComponent` (`joint3d`: LrgJointKind, target entity or `target_guid`, anchor/axis in entity space, limits, spring, motor, break_force). (`rigid-body`/`collider` are the 2D types.)
- Colliders + a rigid body make one body (a compound if several); colliders alone make a static body; each trigger gets its own sensor body. Bodies are built lazily in the next fixed update and rebuilt when colliders, settings or world scale change (scale is baked into the shape).
- Static/kinematic bodies follow their entity (kinematic pushes others); a dynamic body drives its entity, and writing that entity's position teleports the body. Rendering is interpolated (`LrgWorld3D:physics-interpolation`). Keep dynamic entities top-level (a moving parent reads as a teleport); mesh colliders on dynamic bodies become kinematic.
- Signals after the step: `trigger-entered`/`trigger-exited`, `collision-entered`/`collision-exited` (only tracked while connected), `broken`. `lrg_world3d_find_body_entity (world, hit.body)` maps a query hit to its entity; `lrg_world3d_debug_draw_physics (world, dd, LRG_DYNAMICS_DEBUG_SHAPES|...)` (2D: `lrg_physics_world_debug_draw()`). "No body" is `LRG_PHYSICS_NO_BODY` (= `LRG_DYNAMICS_WORLD_BODY`); body id 0 is valid.
- Character controller: `lrg_character_controller_set_physics (cc, physics, mask)` + `set_ignore_body (own_body)`; `move.ground_body` is the body stood on; it does not push dynamic bodies (give the character a kinematic body).

### Cloth and destruction (0.9.0 M5)
- **Cloth** (`physics/lrg-cloth.h`, `LrgClothComponent`, registry `cloth3d`): XPBD-style particles (Jolt soft-body port). Compliances are RELATIVE (a projection removes 1/(1+c) of a violation; 0 = rigid) so one default fits any resolution: stretch 0, shear 0.5, bend 1, bend-mode distance; keep shear > ~0.1 and `shear-edges` off on fine meshes (rigid over-constrained quads oscillate). Particles are WORLD space: set the transform, then `lrg_cloth_reset()`; draw `lrg_cloth_create_mesh()` with an identity matrix. Pins/bone attachments take `max_distance` (0 hard). Long-range attachments need >=1 hard pin. World collision (`lrg_cloth_set_dynamics_world`) is one way and skips plane bodies: add a plane collider for floors. The component grid hangs from the entity origin (top-left corner), local -Y down. No LrgSkinnedMesh output yet (renders through GrlMesh).
- **Fracture** (`physics/lrg-fracture.h`, `LrgDestructibleComponent`, registry `destructible3d`): Voronoi pre-fracture of CONVEX closed meshes (refuses others) into convex chunks; cut faces carry `interior-material`. Cache with `lrg_fracture_load_or_build (f, "x.rfracture")` (SHA-256 of input). `lrg_fracture_swap_in()` adds one dynamic convex-hull body per chunk (origin = chunk COM, layer DEBRIS); never call it inside a physics signal: the component queues hits from `contact-added` and breaks in its next fixed_update, disabling the mesh renderer and rigid body. Call `lrg_destructible_component_prepare()` at load time.

### Audio mixer and 3D audio (0.9.0 M7)
- `LrgAudioMixer` renders offline (`lrg_audio_mixer_render`) or via `lrg_audio_manager_set_mixer` (update() pumps it to the device once raylib's device is open; headless never opens one). Per bus: `get_bus_chain` effects, `set_bus_solo`, `ramp_bus_gain`/`ramp_send`/`ramp_effect_param`, `set_duck`, meters `get_bus_meter (m, bus, -1, &peak, &rms)`, `get_bus_duck_gain`. Voices: `set_voice_gain/pan/pitch/lowpass`. Effects expose every parameter as a GObject property (registry low-pass, high-pass, echo, reverb, chorus, pitch-shift).
- `LrgAudioSourceComponent` props `rolloff-mode` (linear|inverse|logarithmic|custom), `rolloff-curve-keys "0:1, 0.5:0.2, 1:0"`, `cone-inner-angle`/`cone-outer-angle`/`cone-outer-gain` (around -Z), `doppler-factor` (default 1; a teleport gives one frame of clamped extreme pitch), `occlusion` (+`occlusion-gain`, `-cutoff`, `-mask`; rays through the world's physics), `bus` (plays through the manager's mixer). Level AUDIO_EMITTER params map by snake name. `lrg_audio_source_component_evaluate` gives gain/pan/pitch headless; `debug_draw` is the attenuation gizmo. The listener component feeds pose + velocity. Pure helpers: `lrg_audio_rolloff_evaluate`, `lrg_audio_cone_gain`, `lrg_audio_doppler_pitch`.

### AI: behaviour trees (.rbt), logic state machines (.rfsm), decisions (0.9.0 M6)
- Bind behaviour by name: `lrg_bt_register_action (name, LrgBtBoundActionFunc (bb, dt, GVariant *params a{sv}, data), data, destroy)` / `lrg_bt_register_condition (...)` (one registry for .rbt and .rfsm; register BEFORE building/starting). Script functions bind via any LrgScripting, called `(blackboard, dt, param values in file order)`; actions return "success"/"failure"/"running", bool or nothing; conditions a truth value. Read params with `lrg_bt_params_get_double/int/bool/string`.
- Run a tree: `runner = lrg_bt_runner_new (lrg_bt_asset_new_from_file (...), scripting, bb, &err); lrg_bt_runner_tick (runner, dt)`; live view `get_node_visited/get_node_status (id)`, `dup_active_path`, `get_current_node`, `dup_debug_state`, signal `ticked`. Subtree node ids are `subtreeId/innerId`. `lrg_bt_asset_set_allow_unbound (TRUE)` previews trees without game code.
- .rfsm update order: timers, queued events (one transition each, outermost state first), event-less transitions (cap 8), update actions; events raised by actions wait one update. One LrgLogicMachine = one running instance (`lrg_logic_machine_duplicate` for more).
- Entities (3D or 2D GameObject): `LrgAiComponent` (registry `ai`) with `tree-path`/`machine-path`/`tick-interval`/`use-fixed-update`; owns the blackboard (owner pointer under "owner" = LRG_AI_COMPONENT_OWNER_KEY); the machine updates before the tree each step; `lrg_ai_component_send_event`, `dup_debug_state`.
- LLM decisions inspector: `lrg_decision_brain_dup_topics`, `get_request` (question JSON), `get_latency`, `get_pending_seconds`, `get_topic_counts`, `get_totals`, `dup_topic_state` (YAML), signal `asked`. Docs: docs/modules/ai/{bt-asset,logic-machine,ai-component}.org, docs/guides/ai.org.

### 2D tiles, sprites and shadows (0.9.0 M7)
- Cells are 32-bit: 1-based tile id + Tiled flip bits (LRG_TILE_FLIP_*); use lrg_tile_get_id()/lrg_tile_make(id, mirrored, quarter_turns)/lrg_tile_rotate(); the tileset API and .rtileset files use 0-based tile indices.
- .rtileset (lrg_tileset_new_from_asset_file/_data, save_to_file/_data): tile_size/columns/tile_count required; per-tile flags, collision polygons, data (text), animation (ms); rule_tiles. Unknown keys kept, errors carry /key/paths.
- Rule tiles: LrgRuleTile (new_edges16: tile first+mask N1 E2 S4 W8; new_blob47: first+rank, lrg_rule_tile_blob47_rank) with ordered LrgTileRule patterns ("#" this, "-" not, "." any, "@" centre), transforms rotated/mirror-*, weighted outputs (deterministic per cell+seed). Cell arrays: lrg_rule_tile_paint/erase/apply; maps: lrg_tilemap_paint_rule_tile/refresh_rule_tiles. Keep rule tiles' tile ranges apart (ownership is by id).
- LrgTilemap orientation: orthogonal/isometric/staggered/hexagonal (+ stagger axis/index, hex side, lrg_tilemap_set_cell_size for tall iso tiles); Tiled conventions. lrg_tilemap_world_to_cell is exact; get_cell_polygon; get_draw_order/get_cell_depth for y-sorting; lrg_tilemap_update drives animated tiles.
- 2D shadows: LrgShadowOccluder2D (add_rect/polygon, add_tilemap merges shared sides, add_image_outline for sprite frames; set_position to move) registered with lrg_lighting_manager_add_shadow_caster. Lights project back-facing edges (occluder stays lit unless self-shadow); shadow-softness + shadow-samples = soft (one light draw per sample). lrg_light2d_get_shadow_factor works headless after lrg_lighting_manager_render.
- Sprites: .rsprite (grid/frames/animations with fps, loop once|loop|ping-pong, events) -> LrgSpriteSheet with clips; LrgSpriteAnimationPlayer is a component that drives the owner's LrgSpriteComponent and emits event/finished (use play_if_different every frame). lrg_sprite_sheet_apply_to_animator feeds simple grid clips to LrgAnimatorComponent. LrgSpriteComponent has no pivot yet.

### Terrain, foliage and water (0.9.0 M7)
- `.rterrain` = LrgTerrainAsset (chunks sharing border samples; heights in a png16 or r32 sidecar; up to 8 splat layers by weights or per-cell ids; holes; LOD with skirts; foliage block). Edit with LrgTerrainBrush (raise/lower/flatten/smooth/noise/paint/hole/fill/foliage-paint/foliage-erase): `begin_stroke` -> `apply (brush, asset, local_x, local_z, amount)` -> `end_stroke()` returns an LrgTerrainEdit; undo = `lrg_terrain_edit_apply (edit, asset, FALSE)`.
- LrgTerrainComponent (registry `terrain3d`; asset or asset-path): chunks with a baked splat albedo plus instanced foliage; a static heightfield body when the world has physics; `lrg_terrain_component_raycast()` gives the local hit for brushes. Foliage layers (mesh `builtin:conifer|broadleaf|palm|dead|shrub` or a model, billboard, grass) scatter deterministically by density x painted map x per-surface-layer factor with slope/height rules (`foliage3d` for standalone layers).
- Water: `.rwater` = LrgWaterBody (plane, lake polygon, river spline) drawn by LrgWaterComponent (`water3d`; body or body-path, world space at the entity position).
- Gotchas: foliage casts no shadows and gets no SSAO; the bake is albedo only (layer .rmat kept, not bound); png16 heights are quantised; holes lose collision only where 2x2 or more; water ignores entity rotation/scale; chunk meshes need a window (headless items have no mesh).

### Particles and VFX (0.9.0 M7)
- Author `.rparticles` effects (LrgParticleAsset). An emitter is a module stack run by stage (spawn -> shape -> init -> force -> integrate -> collision -> over-life -> event) with a seeded PCG32 per system, so an effect is deterministic; `lrg_particle_effect_seek (fx, t, 1/60)` scrubs reproducibly.
- Renderers: LrgParticleBillboardRenderer, LrgParticleRibbonRenderer (per-particle trails or one connecting ribbon; width curve, colour gradient, UV modes), LrgParticleMeshRenderer (one instanced draw).
- LrgParticleComponent (registry `particles`, prop `asset-path`) on an LrgEntity3D follows the entity, uses physics raycasts for world collision and draws each emitter as a transparent CUSTOM render item in LrgWorld3DRenderer.
- Custom modules subclass LrgParticleModule and register with `lrg_particle_module_register_kind()`. LrgColorGradient (core, registry `color-gradient`) is the runtime gradient; modules expose gradients as LrgGradientStops properties for the property grid.
- Gotchas: the LrgParticle struct grew in 0.9.0 (ABI); play after pause resumes the module clock, play after stop restarts; colours and gradients in YAML must be quoted.

### GPU particles and weather assets (0.9.0 M7)
- GPU particles (`particles/lrg-gpu-particles.h`, registry `gpu-particles`): LrgGpuParticles is one emitter simulated by GL 3.3 transform feedback, with a bit-identical CPU twin used as fallback (no window, or `prefer-gpu` FALSE). `lrg_gpu_particles_new (capacity)`; parameters are properties (`lrg_gpu_particles_list_parameters()`). Call `update (dt)` on the GL thread and `draw()` inside BeginMode3D after opaque geometry; no sorting, so additive blending is the safe default. `count_alive`, `read_back` and `get_particle` stall: keep them out of the frame loop. For `.rparticles`, `lrg_gpu_particles_check_emitter()` or `new_from_asset()`; on UNSUPPORTED (message names the module) play the asset with `lrg_particle_asset_instantiate()` instead. Capacity >= rate x lifetime-max (the ring replaces the oldest).
- Weather assets (`.rweather`, `weather/lrg-weather-asset.h`): each preset becomes one LrgWeather; each layer has a kind, an id, an intensity (the effect's level) and `params`. `lrg_weather_asset_new_from_file`, then `lrg_weather_asset_apply (asset, manager)` and `lrg_weather_asset_transition (asset, manager, "storm")` (rule durations). Quote colours and `'*'` in YAML. A second layer of the same kind needs an `id`. Put wind in a `wind` layer, not params. `particles` layers are camera-following GPU emitters or play an `asset: x.rparticles`. After edits, `lrg_weather_asset_sync_weather()` updates a live weather in place; `lrg_weather_asset_list_kind_params (kind)` gives the inspector schema.
- Manager change: effects with a level crossfade from 0 to the level, not to 1; `lrg_weather_get_effective_wind()` includes wind layers.

### Navigation: bake, agents, crowds (0.9.0 M6)
- Bake with LrgNavBake (`.rnav`) into an LrgNavPolyMesh: `lrg_nav_bake_bake (settings, world, cache, &err)` collects enabled mesh renderers and non-trigger colliders of active entities, skipping dynamic/kinematic bodies; filters static_only, layer_mask, include/exclude tags, physics_layers, bounds. Closed convex shapes (box/sphere/capsule/cylinder/convex colliders; cube/sphere/cylinder/cone primitives) are filled via `lrg_nav_poly_mesh_add_solid`; models and mesh colliders are surfaces, so their insides become islands (use `regions.min_area`).
- Area costs are query settings (`lrg_nav_poly_mesh_set_tag_cost`), not saved: call `lrg_nav_bake_apply_costs` after `lrg_nav_poly_mesh_load`. Close doors with `set_tag_enabled (tag, FALSE)`. Links are only added to a mesh that has none: bake into a new mesh to change links.
- Agents: LrgNavAgentComponent (registry `nav-agent`; speed, acceleration, radius, height, avoidance-priority, avoidance-enabled, stopping-distance, base-offset, update-rotation, angular-speed) joins `lrg_world3d_get_nav_crowd (world)`, stepped every fixed substep after `fixed_update` and before physics. `lrg_nav_agent_component_set_destination()` waits for the world's mesh (`lrg_world3d_set_navigation`). Signals arrived, path-failed. Moving the entity yourself is a teleport; a dynamic body is steered by velocity.
- LrgNavCrowd: deterministic with fixed steps, ORCA (RVO2 port) against agents and walls, corner skipping every 0.1 s, replans on blocked corners and mesh serial changes. Never call `lrg_nav_agent_update` for crowd agents. Bake for the largest agent radius.
- Debug: `lrg_world3d_debug_draw_navigation (world, dd, LRG_NAV_DEBUG_DEFAULT | LRG_NAV_DEBUG_ORCA)`; `lrg_nav_crowd_set_debug_agent` limits ORCA detail to one agent.


### Ears: binaural sound, headphones, headset (0.41.0)
Docs: `docs/guides/headphones-and-vr.org` (step by step), `docs/modules/audio/{binaural,hrtf-profiles}.org`, `docs/modules/vr/index.org#vr-head`; demos `examples/binaural-demo.c`, `examples/hrtf-fitting.c`.
- **Level.** `ears: binaural` (and `head: ku100`) on `air3d`, or on `air-sound3d` without one. Sources need `air-level` (dB at 1 m), one channel, and notes over 4 kHz: a hum cannot be placed above or behind.
- **The player outranks the level.** `lrg_audio_settings_set_listening (audio, LRG_AUDIO_LISTENING_{GAME,SPEAKERS,HEADPHONES})`, `_set_head`, `_set_mono_audio`, then `lrg_settings_group_apply()`; without settings `lrg_audio_manager_set_listening()` / `_set_mono()`. Ask whether there are headphones: binaural over speakers is thin.
- **Headset.** `vr-head` + `audio-listener` on one entity, its parent the floor of the room; `lrg_vr_service_set_default (service)`; `lrg_audio_manager_set_mixer_thread (manager, TRUE)` (else a turn is heard 85 ms late).
- **Heads.** `LrgHrtf` (`.rhrtf`, or SOFA read slowly): `lrg_hrtf_list_names()`, `lrg_hrtf_new_named()`; `LRG_HRTF_PATH` adds folders (the source tree needs `LRG_HRTF_PATH=$PWD/data/hrtf`). Tool: `lrghrtf list|info|check|convert|picture`. `LrgHrtfFitting` is the listening test that finds the best head for a player.
- **Without a level.** `LrgBinaural` takes blocks of 256 samples and directions (world frame: x right, y up, -z ahead). One thread adds and renders; `lrg_binaural_turn()` may come from any.
- **Traps.** Default `full-scale` is 120 dB: a quiet level sounds like silence until it is lowered. While the mixer's thread runs nobody else renders the mixer, and effects are edited between `lrg_audio_mixer_lock()` and `_unlock()`.

### Electricity and machines (0.42.0)
Docs: `docs/guides/wiring-a-building.org` (step by step), `docs/guides/power-recipes.org` (13 pieces to paste), `docs/modules/electric/`, `docs/modules/machine/`; demos `examples/power-house.c`, `examples/workshop-machines.c`. Rules and traps: `electric.md`.

### Life (0.43, `src/life/`)

`life3d` (one a level) + `creature3d` (species), `place3d`, `region3d`, `door3d`, `gait3d`. Core: `LrgLife` on `LrgOutdoors` and `LrgWorldClock`, `LrgEcology` for counted animals, `LrgRoutine` for days, `LrgScentField`. Docs: `docs/modules/life/index.org`; from code: `docs/modules/life/scripting.org`. Rules and traps: `life.md`.
- **Read and switch.** `lrg_electric_part_component_read (part, &reading)`, `_set_closed()`, `_renew()`; the whole installation is `lrg_electric_component_get_wiring (lrg_electric_component_find (world))`, where parts of a box are `lrg_wiring_find (wiring, "Box/light")`. Signals: `opened` (part or box, with the name), `spark`, `harmed`.
- **Your own thing needs current.** Implement `LrgPowered` on the component; `appliance3d` on the same entity tells it in each fixed step.
- **Cut.** `lrg_wire_component_cut (wire, point)`; axes, bullets, blasts and beams do it without code while `breaks` is TRUE.
- **Turning things.** `lrg_shaft_component_read()`; a player's hand on a wheel is `load` of the `shaft3d`.
- **Without a level.** `LrgCircuit` (nodes and resistors), `LrgWiring` (parts by name, `.rcircuit`), `LrgControlNet` (logic), `LrgDriveTrain`, `LrgShock`: plain, savable, `LrgSimStateful`.

### Music, Foley patches and audio export (0.10.0)
Docs: `docs/modules/music/` (song, instruments, player), `docs/modules/audio/{foley,encoder,analysis,effects}.org`, `docs/editor/music.org`; demo `examples/synthwave-song.c` ("Neon Drive", every format).
- **Mixer.** `LrgAudioSource` is the pull interface (`lrg_audio_source_render (src, out, frames, channels, sample_rate)`, `_reset`); `lrg_audio_mixer_play_source (mixer, source, bus, gain)` plays one as a voice (returns a nonzero voice id; pitch and voice low-pass do not apply) beside WAV voices; `lrg_audio_mixer_set_clip()`. New effects (GObject properties and `.rmixer` types): `LrgCompressor`, `LrgLimiter` (lookahead brickwall), `LrgDistortion`, `LrgEqualizer`, `LrgStereoWidener`, `LrgFilter`, `LrgGate`.
- **Instruments** (`src/music/`): `LrgInstrument` (sample-accurate queue: `lrg_instrument_schedule`, `_note_on`, `_note_off`, `_set_param`; `lrg_music_key_from_name ("A2")`), `LrgSynth` (`lrg_synth_load_preset (synth, "synthwave-bass")`), `LrgDrumMachine` (`lrg_drum_machine_set_kit (dm, LRG_DRUM_KIT_808|909|LINN)`), `LrgSampler`, `LrgSoundFontInstrument` (`.sf2`), `LrgFoleyInstrument`.
- **Foley.** `LrgFoleyPatch` (`.rfoley`): `lrg_foley_patch_new_from_kind (LRG_FOLEY_FOOTSTEP_WOOD, variant, rate, &error)`, `_new_from_file`, `_add_layer (patch, LRG_FOLEY_LAYER_TONE)`, `_set_layer_param`, `_set_global`, `_render_wave`, `_save_to_file`. `lrg_foley_synthesize()` renders through patches and stays byte-identical to 0.9 (80 checksums pinned in tests: do not change its output).
- **Songs.** `LrgSong` (`.rsong`): `lrg_song_new_from_file` (`base-path` = the file's folder for clips, samples, SoundFonts, patches), `_save_to_file`, `_validate (song, &issues)`; edit API `lrg_song_add_pattern`, `_pattern_add_note`, `_pattern_set_lane`, `_add_track`, `_set_track`, `_add_clip`, `_set_clip`, `_set_automation`, `_set_mixer`. `lrg_song_render (song, opts, cancellable, progress, data, &error)` is offline and deterministic (any thread; render a `lrg_song_copy()` to keep editing); `LrgSongRenderOptions` from `lrg_song_render_options_new()` (`normalize` NONE|PEAK|LOUDNESS, `target`, `true_peak_ceiling`, `mute`, `solo`, `start_beat`/`end_beat`); `lrg_song_render_stems()` keeps the mix's gain so stems sum to the mix. MIDI: `lrg_song_save_midi`, `lrg_song_new_from_midi_file` (`lrg-midi-file.h`). Recordings (0.10.2, `lrg-song-import.h`): `lrg_song_import_audio (audio_path, out_dir, options, &report, &error)` decodes, resamples, detects tempo/downbeats, writes the aligned WAV under `out_dir` (`audio_dir`, default `audio`) on the audio track `original`, sections as markers, and with `transcribe` muted estimate tracks `drums bass melody chords` (bus `remake`); it does not save (call `lrg_song_save_to_file` in `out_dir`). `LrgSongImportOptions` (boxed, `lrg_song_import_options_new()`: `sample_rate` 48000, `bpm` 0 = detect, `min_bpm` 70, `max_bpm` 180, `beats_per_bar` 4, `sections` TRUE, `section_bars` 4, `transcribe` FALSE, `title`, `artist`, `audio_dir`); `LrgSongImportReport` (boxed: `bpm`, `bpm_detected`, `confidence` (< ~0.3: give the tempo), `alternative_bpm` (half/double time, else 0), `first_beat`, `lead_in`, `duration`, `source_rate`, `key`, `audio_file`, `sections`, `drum_hits`, `bass_notes`, `melody_notes`, `chords`). Also `lrg_music_detect_tempo (samples, n, channels, rate, min_bpm, max_bpm, &bpm, &first_beat, &confidence)` and `lrg_music_detect_key (...)` ("A minor"). Examples `song-import` and `song-render`.
- **Playback.** `LrgSongPlayer`: `lrg_song_player_new (song, &error)` renders headless with `lrg_song_player_render (p, out, frames)` until `_start_output()` opens the device (then call `_update()` once a frame). Transport `_play`, `_pause`, `_stop`, `_seek (beat)`, `_set_loop`; `_set_song` swaps an edited song in at the current beat (a song that does not compile is refused, the old one keeps playing). Adaptive music: `_queue_section (p, "Chorus", LRG_SONG_QUANTIZE_BAR)`, `_set_layer (p, track, gain_db, seconds)`, `_play_stinger (p, track, pattern, quantize)`, live `_note_on`/`_note_off`; `_get_meter`, `_get_underruns`.
- **Export and analysis.** `lrg_audio_encode_wave (wave, LRG_AUDIO_FILE_FORMAT_FLAC, opts, path, cancellable, &error)` writes WAV, AIFF, FLAC, MP3, OGG, OPUS, AAC, ALAC (`.m4a`), WAVPACK; `lrg_audio_encoder_get_backend (fmt)` says NATIVE, LIBAV (build with `FFMPEG=1`), FFMPEG (the program on `PATH`) or NONE; `lrg_audio_file_format_from_name|from_path`, `_get_extension`, `_is_lossless`; `lrg_audio_decode_file()` reads the same formats. `lrg_audio_analyze_wave (wave)` gives peak, true peak, RMS, BS.1770 integrated/short-term/momentary loudness, loudness range, clipped samples. AAC and ALAC share `.m4a`: pick by format, not by extension (0.10.0 export fix).
- **Traps.** Only `play` opens the audio device (render, export and the editor preview never do): never start an output in tests. Song edits in the editor are validated by a save-and-reload round trip; a duck whose target feeds its trigger is refused.

```c
/* Render a song at streaming loudness and write it as FLAC. */
static gboolean
export_song_flac (
	const gchar  *song_path,
	const gchar  *out_path,
	GError      **error
){
	g_autoptr(LrgSong)               song = NULL;
	g_autoptr(LrgSongRenderOptions)  ropts = NULL;
	g_autoptr(LrgAudioEncodeOptions) eopts = NULL;
	g_autoptr(LrgWaveData)           mix = NULL;
	g_autoptr(LrgAudioAnalysis)      a = NULL;

	song = lrg_song_new_from_file (song_path, error);
	if (song == NULL)
		return FALSE;

	/* -14 LUFS integrated, -1 dBTP ceiling */
	ropts = lrg_song_render_options_new ();
	ropts->normalize = LRG_SONG_NORMALIZE_LOUDNESS;
	ropts->target = -14.0;
	ropts->true_peak_ceiling = -1.0;
	mix = lrg_song_render (song, ropts, NULL, NULL, NULL, error);
	if (mix == NULL)
		return FALSE;

	/* measure before writing: an agent cannot listen */
	a = lrg_audio_analyze_wave (mix);
	g_message ("%.1f LUFS, %.2f dBTP", a->integrated_lufs, a->true_peak_db);

	eopts = lrg_audio_encode_options_new ();
	eopts->bit_depth = 24;
	return lrg_audio_encode_wave (mix, LRG_AUDIO_FILE_FORMAT_FLAC, eopts, out_path, NULL, error);
}
```
