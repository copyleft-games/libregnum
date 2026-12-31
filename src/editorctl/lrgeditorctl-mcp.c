/* lrgeditorctl-mcp.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The editor's MCP tools. Most tools map one-to-one onto an IPC method
 * and pass their arguments straight through (the schemas below document
 * the method's parameters for the model); a few compose methods
 * (create_node with a transform), pick a method from an argument (play,
 * run_game) or post-process the result (screenshot returns the image).
 */

#include "lrgeditorctl-mcp.h"
#include <glib/gstdio.h>
#include <string.h>
#include "../lrg-portable-private.h"

#define NODE_ARG \
	"\"node\":{\"type\":\"string\",\"description\":\"Node GUID or slash-separated name path from the top of the level, e.g. \\\"House/Door\\\"\"}"
#define VEC3(desc) \
	"{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3,\"description\":\"" desc "\"}"

#define DATA_PATH_ARG \
	"\"path\":{\"type\":\"string\",\"description\":\"Data file, absolute or relative to the project; omit for the focused data editor\"}"
#define VOXEL_CELL(name, desc) \
	"\"" name "\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"},\"description\":\"" desc "\"}"
#define CELL_ORIGIN VOXEL_CELL ("origin", "Mirror origin [x,y,z] in voxels")
#define CELL_FROM VOXEL_CELL ("from", "First corner [x,y,z] in voxels")
#define CELL_TO VOXEL_CELL ("to", "Second corner [x,y,z] in voxels")
#define CELL_CENTER VOXEL_CELL ("center", "Centre [x,y,z] in voxels")
#define CELL_SEED VOXEL_CELL ("seed", "Start cell [x,y,z] in voxels")
#define CELL_CELL VOXEL_CELL ("cell", "A cell [x,y,z] in voxels")
#define VOXEL_BLOCK_ARG \
	"\"block\":{\"description\":\"A block id or name of the world's registry (0 or air clears)\"}"
#define MAT_PATH_ARG \
	"\"path\":{\"type\":\"string\",\"description\":\"File, absolute or relative to the project\"}"
#define DATA_AT_ARG \
	"\"at\":{\"type\":\"string\",\"description\":\"YAML path, e.g. /actions/jump/bindings/0/key (default the root)\"}"

typedef enum
{
	TOOL_PASS,        /* arguments -> method params */
	TOOL_CREATE,      /* node.create, then node.set for a transform */
	TOOL_PLAY,        /* command -> play.<command> */
	TOOL_RUN,         /* stop -> run.stop, else run.start */
	TOOL_SCREENSHOT,  /* view.screenshot to a temp file, returned as an image */
	TOOL_SESSIONS,    /* running editors on this machine */
	TOOL_RAW,         /* any method */
	TOOL_MERGE        /* spawn lrgeditor --merge; no editor session */
} ToolKind;

typedef struct
{
	const gchar *name;
	const gchar *method;
	ToolKind     kind;
	gboolean     read_only;
	gboolean     destructive;
	const gchar *description;
	const gchar *properties;   /* JSON object members of the input schema */
	const gchar *required;     /* JSON array, or NULL */
} ToolSpec;

static const ToolSpec tools[] = {
	{ "editor_info", "editor.info", TOOL_PASS, TRUE, FALSE,
	  "Summary of the running editor: project, level file, dirty flag, node count, undo/redo depth, active tool, snapping and selection. Call this first.",
	  "", NULL },
	{ "list_sessions", NULL, TOOL_SESSIONS, TRUE, FALSE,
	  "Running libregnum editors on this machine (socket, pid, project, level). The bridge talks to the newest unless started with --session.",
	  "", NULL },
	{ "get_tree", "node.tree", TOOL_PASS, TRUE, FALSE,
	  "The level's node hierarchy: nested {guid, name, kind, visible, locked, children, nodes}. Optionally only the subtree under one node.",
	  NODE_ARG, NULL },
	{ "get_node", "node.get", TOOL_PASS, TRUE, FALSE,
	  "Everything about one node: transform (location, rotation in radians, scale), visual (kind, primitive, asset, material), components, scripts, flags.",
	  NODE_ARG ",\"recursive\":{\"type\":\"boolean\",\"description\":\"Include children\"}", "[\"node\"]" },
	{ "find_nodes", "node.find", TOOL_PASS, TRUE, FALSE,
	  "Nodes whose name contains the query (case-insensitive), or whose GUID matches.",
	  "\"query\":{\"type\":\"string\"}", "[\"query\"]" },
	{ "create_node", "node.create", TOOL_CREATE, FALSE, FALSE,
	  "Create a node (undoable). kind: none, primitive, mesh-asset, sprite, tilemap, light, camera, audio-emitter. primitive: cube, uv-sphere, ico-sphere, plane, cylinder, cone, torus, circle, grid, rectangle-2d, circle-2d. Primitives are unit-sized (1 m). Returns the new node.",
	  "\"name\":{\"type\":\"string\"},\"parent\":{\"type\":\"string\",\"description\":\"Parent GUID or path; omit for top level\"},"
	  "\"kind\":{\"type\":\"string\"},\"primitive\":{\"type\":\"string\"},\"index\":{\"type\":\"integer\"},"
	  "\"location\":" VEC3 ("metres, local to the parent") ",\"rotation_degrees\":" VEC3 ("Euler XYZ degrees") ","
	  "\"scale\":" VEC3 ("per-axis scale"), "[\"name\"]" },
	{ "update_node", "node.set", TOOL_PASS, FALSE, FALSE,
	  "Change a node (one undo step): name, location, rotation_degrees (or rotation in radians), scale, visible, locked, visual {kind, primitive, asset, color [r,g,b,a] 0..1, roughness, metallic} (color/roughness/metallic may also be nested under material). Only given fields change.",
	  NODE_ARG ",\"name\":{\"type\":\"string\"},\"location\":" VEC3 ("metres") ",\"rotation_degrees\":" VEC3 ("degrees")
	  ",\"rotation\":" VEC3 ("radians") ",\"scale\":" VEC3 ("scale") ",\"visible\":{\"type\":\"boolean\"},"
	  "\"locked\":{\"type\":\"boolean\"},\"visual\":{\"type\":\"object\"}", "[\"node\"]" },
	{ "delete_node", "node.delete", TOOL_PASS, FALSE, TRUE,
	  "Delete a node and its children (undoable with undo).",
	  NODE_ARG, "[\"node\"]" },
	{ "duplicate_node", "node.duplicate", TOOL_PASS, FALSE, FALSE,
	  "Duplicate a node and its children next to it; returns the copy.",
	  NODE_ARG, "[\"node\"]" },
	{ "move_node", "node.move", TOOL_PASS, FALSE, FALSE,
	  "Reparent and/or reorder a node. keep_world keeps its world transform.",
	  NODE_ARG ",\"parent\":{\"type\":\"string\",\"description\":\"New parent; omit for top level\"},"
	  "\"index\":{\"type\":\"integer\"},\"keep_world\":{\"type\":\"boolean\"}", "[\"node\"]" },
	{ "add_component", "component.add", TOOL_PASS, FALSE, FALSE,
	  "Attach a component description (a registered component type name) with optional properties.",
	  NODE_ARG ",\"type\":{\"type\":\"string\"},\"props\":{\"type\":\"object\"}", "[\"node\",\"type\"]" },
	{ "set_component", "component.set", TOOL_PASS, FALSE, FALSE,
	  "Set one property of the node's component at index.",
	  NODE_ARG ",\"index\":{\"type\":\"integer\"},\"key\":{\"type\":\"string\"},\"value\":{}", "[\"node\",\"index\",\"key\",\"value\"]" },
	{ "remove_component", "component.remove", TOOL_PASS, FALSE, TRUE,
	  "Remove the node's component at index.",
	  NODE_ARG ",\"index\":{\"type\":\"integer\"}", "[\"node\",\"index\"]" },
	{ "add_script", "script.add", TOOL_PASS, FALSE, FALSE,
	  "Attach a script file (path relative to the project) to a node. language: lua, python, gjs, crispy, elisp.",
	  NODE_ARG ",\"script\":{\"type\":\"string\"},\"language\":{\"type\":\"string\"},\"enabled\":{\"type\":\"boolean\"}", "[\"node\",\"script\"]" },
	{ "remove_script", "script.remove", TOOL_PASS, FALSE, TRUE,
	  "Detach the node's script at index (the file is kept).",
	  NODE_ARG ",\"index\":{\"type\":\"integer\"}", "[\"node\",\"index\"]" },
	{ "get_selection", "selection.get", TOOL_PASS, TRUE, FALSE,
	  "GUIDs of the selected nodes and the primary one.", "", NULL },
	{ "set_selection", "selection.set", TOOL_PASS, FALSE, FALSE,
	  "Select nodes (GUIDs or paths) in the editor; additive adds to the selection.",
	  "\"nodes\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},\"additive\":{\"type\":\"boolean\"}", "[\"nodes\"]" },
	{ "undo", "edit.undo", TOOL_PASS, FALSE, FALSE, "Undo the last edit.", "", NULL },
	{ "redo", "edit.redo", TOOL_PASS, FALSE, FALSE, "Redo the last undone edit.", "", NULL },
	{ "get_history", "edit.history", TOOL_PASS, TRUE, FALSE, "Undo and redo step labels.", "", NULL },
	{ "save_level", "level.save", TOOL_PASS, FALSE, FALSE,
	  "Save the level (optionally to a new path, which becomes the document's path).",
	  "\"path\":{\"type\":\"string\"}", NULL },
	{ "open_level", "level.open", TOOL_PASS, FALSE, TRUE,
	  "Open a level file. Fails if there are unsaved changes unless force is true (which discards them).",
	  "\"path\":{\"type\":\"string\"},\"force\":{\"type\":\"boolean\"}", "[\"path\"]" },
	{ "new_level", "level.new", TOOL_PASS, FALSE, TRUE,
	  "Start a new empty level (unsaved).", "\"name\":{\"type\":\"string\"}", NULL },
	{ "get_level_yaml", "level.serialize", TOOL_PASS, TRUE, FALSE,
	  "The whole level as .rlevel YAML text, exactly as it would be saved.", "", NULL },
	{ "validate_level", "level.validate", TOOL_PASS, TRUE, FALSE,
	  "Problems in the level: [{severity, code, node, path, message, file}]. Empty means clean.", "", NULL },
	{ "list_actions", "action.list", TOOL_PASS, TRUE, FALSE,
	  "Every editor action (menu command): {id, label, category, shortcut, enabled, checked}.", "", NULL },
	{ "run_action", "action.run", TOOL_PASS, FALSE, FALSE,
	  "Run an editor action by id, e.g. view.frame-all, view.top, edit.select-all, node.group, tool.rotate.",
	  "\"id\":{\"type\":\"string\"}", "[\"id\"]" },
	{ "play", NULL, TOOL_PLAY, FALSE, FALSE,
	  "Play-in-editor: start, pause (toggle), step one frame, stop (restores the level exactly), or state.",
	  "\"command\":{\"type\":\"string\",\"enum\":[\"start\",\"pause\",\"step\",\"stop\",\"state\"]}", "[\"command\"]" },
	{ "run_game", NULL, TOOL_RUN, FALSE, FALSE,
	  "Run the game as its own process with the project's run command (saves first), or stop it. Output goes to the editor log.",
	  "\"stop\":{\"type\":\"boolean\"}", NULL },
	{ "get_view", "view.get", TOOL_PASS, TRUE, FALSE,
	  "Viewport camera: position, target, fovy, orthographic, ortho_height, mode_2d.", "", NULL },
	{ "set_view", "view.set", TOOL_PASS, FALSE, FALSE,
	  "Move the viewport camera.",
	  "\"position\":" VEC3 ("camera position") ",\"target\":" VEC3 ("look-at point") ","
	  "\"orthographic\":{\"type\":\"boolean\"},\"ortho_height\":{\"type\":\"number\"},\"mode_2d\":{\"type\":\"boolean\"}", NULL },
	{ "focus_view", "view.focus", TOOL_PASS, FALSE, FALSE,
	  "Frame a node in the viewport (or the selection, or everything).", NODE_ARG, NULL },
	{ "screenshot", NULL, TOOL_SCREENSHOT, TRUE, FALSE,
	  "Look at the editor: returns a PNG of the 3D viewport, or of the whole window with window=true. Needs a windowed editor (not --headless).",
	  "\"window\":{\"type\":\"boolean\"}", NULL },
	{ "get_log", "log.tail", TOOL_PASS, TRUE, FALSE,
	  "Recent editor log records (console), including game output and errors.",
	  "\"count\":{\"type\":\"integer\"}", NULL },
	{ "list_assets", "asset.list", TOOL_PASS, TRUE, FALSE,
	  "Project assets {path, type}; type filters: level, prefab, texture, model, audio, script, font...",
	  "\"type\":{\"type\":\"string\"}", NULL },
	{ "project_info", "project.info", TOOL_PASS, TRUE, FALSE,
	  "Project manifest: root, name, default level, game module, run command, scripts dir, asset dirs.", "", NULL },
	{ "ui_state", "ui.state", TOOL_PASS, TRUE, FALSE,
	  "What the editor UI is doing: open menu, dialog, navigation mode, panel rects, last input seen.", "", NULL },
	{ "notify", "ui.notify", TOOL_PASS, FALSE, FALSE,
	  "Show a toast to the person using the editor. level: info (default), success, warning or error.",
	  "\"message\":{\"type\":\"string\"},\"level\":{\"type\":\"string\",\"enum\":[\"info\",\"success\",\"warning\",\"error\"]}",
	  "[\"message\"]" },
	{ "get_tilemap", "tilemap.get", TOOL_PASS, TRUE, FALSE,
	  "A tilemap node's grid: width, height, tile_width/height (tileset px), tile_size (world units), tileset, layers [{index, name, visible, count, rows}]. Tile ids are 1-based into the tileset; 0 is empty. Row 0 is the top row; cells grow right/down from the node origin.",
	  NODE_ARG ",\"layer\":{\"description\":\"Layer index or name (only that layer)\"},\"cells\":{\"type\":\"boolean\",\"description\":\"false omits the rows\"}",
	  "[\"node\"]" },
	{ "configure_tilemap", "tilemap.configure", TOOL_PASS, FALSE, FALSE,
	  "Set up a tilemap node's grid (one undo step): width/height in cells, tile_width/tile_height (tileset slicing in px), tile_size (world units per cell), tileset (image path), add_layer (name), remove_layer, layer + rename/visible.",
	  NODE_ARG ",\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"},\"tile_width\":{\"type\":\"integer\"},"
	  "\"tile_height\":{\"type\":\"integer\"},\"tile_size\":{\"type\":\"number\"},\"tileset\":{\"type\":\"string\"},"
	  "\"add_layer\":{\"type\":\"string\"},\"remove_layer\":{},\"layer\":{},\"rename\":{\"type\":\"string\"},"
	  "\"visible\":{\"type\":\"boolean\"}", "[\"node\"]" },
	{ "paint_tiles", "tilemap.paint", TOOL_PASS, FALSE, FALSE,
	  "Paint tiles (one undo step): cells [[x,y],...] sets exactly those cells; points [[x,y],...] draws a brush stroke through them with brush size. tile 0 or erase=true erases.",
	  NODE_ARG ",\"tile\":{\"type\":\"integer\"},\"erase\":{\"type\":\"boolean\"},\"layer\":{},\"brush\":{\"type\":\"integer\"},"
	  "\"cells\":{\"type\":\"array\",\"items\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"}}},"
	  "\"points\":{\"type\":\"array\",\"items\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"}}}", "[\"node\"]" },
	{ "fill_tiles", "tilemap.fill", TOOL_PASS, FALSE, FALSE,
	  "Flood-fill the 4-connected region holding the seed cell's tile id (one undo step).",
	  NODE_ARG ",\"x\":{\"type\":\"integer\"},\"y\":{\"type\":\"integer\"},\"tile\":{\"type\":\"integer\"},"
	  "\"erase\":{\"type\":\"boolean\"},\"layer\":{}", "[\"node\",\"x\",\"y\"]" },
	{ "paint_tile_rect", "tilemap.rect", TOOL_PASS, FALSE, FALSE,
	  "Fill a rectangle of cells, corners inclusive (one undo step).",
	  NODE_ARG ",\"x0\":{\"type\":\"integer\"},\"y0\":{\"type\":\"integer\"},\"x1\":{\"type\":\"integer\"},"
	  "\"y1\":{\"type\":\"integer\"},\"tile\":{\"type\":\"integer\"},\"erase\":{\"type\":\"boolean\"},\"layer\":{}",
	  "[\"node\",\"x0\",\"y0\",\"x1\",\"y1\"]" },
	{ "list_timelines", "timeline.list", TOOL_PASS, TRUE, FALSE,
	  "The level's animation timelines: [{name, length, loop, autoplay, tracks}].", "", NULL },
	{ "get_timeline", "timeline.get", TOOL_PASS, TRUE, FALSE,
	  "One timeline with its tracks [{node, node_name, channel, keys [{time, value, easing}]}].",
	  "\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "set_keyframe", "timeline.key", TOOL_PASS, FALSE, FALSE,
	  "Insert keyframes (undoable; creates the timeline if missing). With channel (location.x|y|z, rotation.x|y|z radians, scale.x|y|z, color.r|g|b|a, roughness, metallic, param.NAME) and optional value keys one channel; otherwise keys the node's current values of channels (default the 9 transform channels). easing: linear, ease-in-quad, ease-out-cubic, ease-in-out-sine, ease-out-bounce, ...",
	  "\"name\":{\"type\":\"string\"}," NODE_ARG ",\"time\":{\"type\":\"number\"},\"channel\":{\"type\":\"string\"},"
	  "\"value\":{\"type\":\"number\"},\"channels\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},\"easing\":{\"type\":\"string\"}",
	  "[\"name\",\"node\",\"time\"]" },
	{ "remove_keyframe", "timeline.unkey", TOOL_PASS, FALSE, TRUE,
	  "Remove the keys at time (1 ms tolerance) of one channel or every track of the node.",
	  "\"name\":{\"type\":\"string\"}," NODE_ARG ",\"time\":{\"type\":\"number\"},\"channel\":{\"type\":\"string\"}",
	  "[\"name\",\"node\",\"time\"]" },
	{ "configure_timeline", "timeline.set", TOOL_PASS, FALSE, FALSE,
	  "Change a timeline: rename, length (s), loop, autoplay (plays during play-in-editor).",
	  "\"name\":{\"type\":\"string\"},\"rename\":{\"type\":\"string\"},\"length\":{\"type\":\"number\"},"
	  "\"loop\":{\"type\":\"boolean\"},\"autoplay\":{\"type\":\"boolean\"}", "[\"name\"]" },
	{ "preview_timeline", "timeline.seek", TOOL_PASS, FALSE, FALSE,
	  "Show a timeline at a time in the editor (preview only; not saved, timeline.stop restores).",
	  "\"name\":{\"type\":\"string\"},\"time\":{\"type\":\"number\"}", "[\"time\"]" },
	{ "get_thumbnail", "asset.thumbnail", TOOL_PASS, TRUE, FALSE,
	  "Path of an asset's cached thumbnail PNG (textures, levels, prefabs; models need a windowed editor). wait=true generates it now.",
	  "\"path\":{\"type\":\"string\"},\"wait\":{\"type\":\"boolean\"}", "[\"path\"]" },
	/* 0.8.1: asset sidecars, git, linked prefabs */
	{ "get_asset_meta", "asset.meta.get", TOOL_PASS, TRUE, FALSE,
	  "An asset's .meta sidecar: stable guid, importer and its settings at their effective values (defaults included), plus exists. Without a sidecar, the one the editor would create (nothing is written).",
	  "\"path\":{\"type\":\"string\",\"description\":\"Asset path, absolute or relative to the project\"}", "[\"path\"]" },
	{ "set_asset_meta", "asset.meta.set", TOOL_PASS, FALSE, FALSE,
	  "Change importer settings (all or nothing; a null value resets a setting) and/or the guid of an asset's .meta sidecar. Texture settings include filter (point|bilinear|trilinear), mipmaps, max-size.",
	  "\"path\":{\"type\":\"string\"},\"settings\":{\"type\":\"object\"},\"guid\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "vcs_status", "vcs.status", TOOL_PASS, TRUE, FALSE,
	  "Git status of the project: repository, branch and files [{path, status, letter}] that are not clean; with path, that file or folder's badge.",
	  "\"path\":{\"type\":\"string\"}", NULL },
	{ "prefab_overrides", "prefab.overrides", TOOL_PASS, TRUE, FALSE,
	  "A linked prefab instance: source prefab, linked flag and the override keys that differ from the prefab.",
	  NODE_ARG, "[\"node\"]" },
	{ "prefab_apply", "prefab.apply", TOOL_PASS, FALSE, TRUE,
	  "Write an instance's overrides (all, or keys) into its prefab file and sync every other instance (one undo group; overwrites the prefab).",
	  NODE_ARG ",\"keys\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}", "[\"node\"]" },
	{ "prefab_revert", "prefab.revert", TOOL_PASS, FALSE, TRUE,
	  "Discard an instance's overrides (all, or keys) so it matches its prefab again (undoable).",
	  NODE_ARG ",\"keys\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}", "[\"node\"]" },
	{ "prefab_sync", "prefab.sync", TOOL_PASS, FALSE, FALSE,
	  "Bring linked instances up to date with their prefab files (one prefab with path, else every prefab used in the level).",
	  "\"path\":{\"type\":\"string\"}", NULL },
	{ "prefab_relink", "prefab.relink", TOOL_PASS, FALSE, FALSE,
	  "Link an unlinked (0.8.0) instance to a prefab again (default: the prefab it was made from).",
	  NODE_ARG ",\"path\":{\"type\":\"string\"}", "[\"node\"]" },
	{ "prefab_unlink", "prefab.unlink", TOOL_PASS, FALSE, TRUE,
	  "Break an instance's prefab link (it becomes ordinary nodes; undoable).",
	  NODE_ARG, "[\"node\"]" },
	/* 0.8.1: viewports */
	{ "set_viewport_layout", "view.layout", TOOL_PASS, FALSE, FALSE,
	  "Viewport layout: single, split-h, split-v or quad; without layout, returns the current one.",
	  "\"layout\":{\"type\":\"string\",\"enum\":[\"single\",\"split-h\",\"split-v\",\"quad\"]}", NULL },
	{ "set_render_mode", "view.render_mode", TOOL_PASS, FALSE, FALSE,
	  "A viewport's render mode (lit, unlit, wireframe, normals, lighting-only, and the 0.9.0 debug views overdraw, uv, light-complexity, ao, reflections); without mode, returns it.",
	  "\"viewport\":{\"type\":\"integer\"},\"mode\":{\"type\":\"string\"}", NULL },
	{ "set_overlay", "view.overlay", TOOL_PASS, FALSE, FALSE,
	  "Toggle a viewport overlay (grid, gizmos, icons, bounds, stats, scene-lighting, shadows, sky, post); without name, lists them.",
	  "\"viewport\":{\"type\":\"integer\"},\"name\":{\"type\":\"string\"},\"enabled\":{\"type\":\"boolean\"}", NULL },
	/* 0.8.1: panels */
	{ "inspector_list", "inspector.list", TOOL_PASS, TRUE, FALSE,
	  "The inspector's sections for a node (or the selection): header, transform, visual, components, scripts; with section, its rows {name, label, group, hint, value, state}.",
	  NODE_ARG ",\"nodes\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},\"section\":{\"type\":\"string\"},\"component\":{\"type\":\"integer\"}", NULL },
	{ "inspector_get", "inspector.get", TOOL_PASS, TRUE, FALSE,
	  "One inspector property value (as the inspector shows it; mixed for multi-selection).",
	  NODE_ARG ",\"nodes\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},\"section\":{\"type\":\"string\"},\"component\":{\"type\":\"integer\"},\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "inspector_set", "inspector.set", TOOL_PASS, FALSE, FALSE,
	  "Set an inspector property on a node or several (one undo step), exactly as editing the row would.",
	  NODE_ARG ",\"nodes\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},\"section\":{\"type\":\"string\"},\"component\":{\"type\":\"integer\"},\"name\":{\"type\":\"string\"},\"value\":{}", "[\"name\",\"value\"]" },
	{ "inspector_reset", "inspector.reset", TOOL_PASS, FALSE, FALSE,
	  "Reset an inspector property to its default (undoable).",
	  NODE_ARG ",\"section\":{\"type\":\"string\"},\"component\":{\"type\":\"integer\"},\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "inspector_apply_override", "inspector.apply_override", TOOL_PASS, FALSE, TRUE,
	  "Apply one prefab override row of the inspector to the prefab file.",
	  NODE_ARG ",\"section\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "inspector_revert_override", "inspector.revert_override", TOOL_PASS, FALSE, TRUE,
	  "Revert one prefab override row of the inspector to the prefab's value.",
	  NODE_ARG ",\"section\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "inspector_state", "inspector.state", TOOL_PASS, TRUE, FALSE,
	  "The inspector panel's state: the nodes it shows, whether it is locked to them (and the lock mode), live play-mode inspection, component count and prefab link. Read-only; lock or unlock it with run_action id=inspector.toggle-lock.",
	  "", NULL },
	{ "hierarchy_reveal", "hierarchy.reveal", TOOL_PASS, FALSE, FALSE,
	  "Expand the hierarchy down to a node, scroll it into view and (select, default true) select it.",
	  NODE_ARG ",\"select\":{\"type\":\"boolean\"}", "[\"node\"]" },
	{ "hierarchy_rename", "hierarchy.rename", TOOL_PASS, FALSE, FALSE,
	  "Start inline rename of a node in the hierarchy, or with name rename it (undoable).",
	  NODE_ARG ",\"name\":{\"type\":\"string\"}", "[\"node\"]" },
	{ "hierarchy_filter", "hierarchy.filter", TOOL_PASS, FALSE, FALSE,
	  "Filter the hierarchy panel to nodes whose name matches text (ancestors stay visible); empty or absent text clears the filter. Returns the number of matching nodes.",
	  "\"text\":{\"type\":\"string\"}", NULL },
	{ "hierarchy_state", "hierarchy.state", TOOL_PASS, TRUE, FALSE,
	  "The hierarchy panel: page (scene/live), filter, matches, inline editing and the visible rows.", "", NULL },
	{ "asset_reveal", "asset.reveal", TOOL_PASS, FALSE, FALSE,
	  "Show and select an asset in the asset browser.", "\"path\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "asset_rename", "asset.rename", TOOL_PASS, FALSE, FALSE,
	  "Rename an asset file (its .meta goes along, so the guid is kept).",
	  "\"path\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"}", "[\"path\",\"name\"]" },
	{ "asset_move", "asset.move", TOOL_PASS, FALSE, FALSE,
	  "Move an asset into another project folder (with its .meta).",
	  "\"path\":{\"type\":\"string\"},\"dest\":{\"type\":\"string\"}", "[\"path\",\"dest\"]" },
	{ "asset_duplicate", "asset.duplicate", TOOL_PASS, FALSE, FALSE,
	  "Copy an asset next to itself (the copy gets a new guid).", "\"path\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "asset_trash", "asset.trash", TOOL_PASS, FALSE, TRUE,
	  "Move an asset and its .meta to the trash.", "\"path\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "asset_orphans", "asset.orphans", TOOL_PASS, FALSE, TRUE,
	  "List .meta sidecars whose asset is gone; trash=true moves them to the trash.",
	  "\"trash\":{\"type\":\"boolean\"}", NULL },
	{ "profiler_sample", "profiler.sample", TOOL_PASS, FALSE, FALSE,
	  "Editor profiler sections over the last frames: {name, last_ms, avg_ms, min_ms, max_ms, count}; enable switches profiling on or off.",
	  "\"frames\":{\"type\":\"integer\"},\"enable\":{\"type\":\"boolean\"}", NULL },
	/* 0.8.1: code editor */
	{ "code_open", "code.open", TOOL_PASS, FALSE, FALSE,
	  "Open a file in the editor's built-in code editor (a tab), optionally at a 1-based line; returns the tab {path, tab, dirty, line, lines, language}.",
	  "\"path\":{\"type\":\"string\"},\"line\":{\"type\":\"integer\"}", "[\"path\"]" },
	{ "code_list", "code.list", TOOL_PASS, TRUE, FALSE,
	  "The code editor's open tabs: [{path, tab, active, dirty, line, column, lines, language}].", "", NULL },
	{ "code_save", "code.save", TOOL_PASS, FALSE, FALSE,
	  "Save a code editor tab to its file (the active tab without path).", "\"path\":{\"type\":\"string\"}", NULL },
	{ "open_palette", "palette.open", TOOL_PASS, FALSE, FALSE,
	  "Open the command palette (mode commands, the default) or the quick-open file finder (mode files) for the person, optionally pre-filled with query; returns {open, results, scanning} (open is false while a dialog is up).",
	  "\"mode\":{\"type\":\"string\",\"enum\":[\"commands\",\"files\"]},\"query\":{\"type\":\"string\"}", NULL },
	{ "open_preferences", "preferences.open", TOOL_PASS, FALSE, FALSE,
	  "Open the preferences dialog, optionally on a page (e.g. keybindings); returns the page id.",
	  "\"page\":{\"type\":\"string\"}", NULL },
	/* 0.8.1: data editors (input maps, locales, sound banks, themes, HUD
	 * and UI layouts, dialog trees, dungeons). path defaults to the
	 * focused data editor; at is a YAML path such as /actions/jump. */
	{ "data_open", "data.open", TOOL_PASS, FALSE, FALSE,
	  "Open a data file (.yaml: input map, locale, sound bank, theme, HUD layout, UI layout, dialog tree, dungeon) in its data editor. Returns the editor status {path, panel, format, editor, dirty, read_only, focused, changed_on_disk, issues, errors, undo_label, redo_label, state}.",
	  DATA_PATH_ARG, "[\"path\"]" },
	{ "data_list", "data.list", TOOL_PASS, TRUE, FALSE,
	  "The open data editors, as an array of editor statuses (path, format, dirty, issues, errors, undo/redo labels).", "", NULL },
	{ "data_get", "data.get", TOOL_PASS, TRUE, FALSE,
	  "Read a node of a data document: {at, kind, value, keys, length, yaml, line} (value for scalars, keys for mappings, length for sequences, yaml for collections or with as=yaml).",
	  DATA_PATH_ARG "," DATA_AT_ARG ",\"as\":{\"type\":\"string\",\"enum\":[\"yaml\"]}", NULL },
	{ "data_set", "data.set", TOOL_PASS, FALSE, FALSE,
	  "Set a node of a data document (one undo step) to value (any JSON) or to yaml text; edits with the same gesture string merge into one undo step. Returns the status plus ok.",
	  DATA_PATH_ARG "," DATA_AT_ARG ",\"value\":{},\"yaml\":{\"type\":\"string\"},\"gesture\":{\"type\":\"string\"}", "[\"at\"]" },
	{ "data_edit", "data.edit", TOOL_PASS, FALSE, FALSE,
	  "Structural edit of a data document (one undo step) at a YAML path: op insert (index?, yaml) into a sequence, move (from, to) within a sequence, add_key (key, yaml, position?) to a mapping, rename_key (old, new), remove (the node at).",
	  DATA_PATH_ARG "," DATA_AT_ARG ",\"op\":{\"type\":\"string\",\"enum\":[\"insert\",\"move\",\"add_key\",\"rename_key\",\"remove\"]},"
	  "\"index\":{\"type\":\"integer\"},\"yaml\":{\"type\":\"string\"},\"from\":{\"type\":\"integer\"},\"to\":{\"type\":\"integer\"},"
	  "\"key\":{\"type\":\"string\"},\"position\":{\"type\":\"integer\"},\"old\":{\"type\":\"string\"},\"new\":{\"type\":\"string\"}",
	  "[\"op\",\"at\"]" },
	{ "data_undo", "data.undo", TOOL_PASS, FALSE, FALSE,
	  "Undo the last edit of a data document (each file has its own history); ok says whether anything changed.", DATA_PATH_ARG, NULL },
	{ "data_redo", "data.redo", TOOL_PASS, FALSE, FALSE,
	  "Redo the last undone edit of a data document.", DATA_PATH_ARG, NULL },
	{ "data_validate", "data.validate", TOOL_PASS, TRUE, FALSE,
	  "Validate a data document with the engine's own loader: {ok, errors, issues [{severity, path, line, column, message}]}.",
	  DATA_PATH_ARG, NULL },
	{ "data_save", "data.save", TOOL_PASS, FALSE, FALSE,
	  "Save a data document (keeps key order and comments); save_as writes it to a new file, which becomes its path.",
	  DATA_PATH_ARG ",\"save_as\":{\"type\":\"string\"}", NULL },
	{ "data_reload", "data.reload", TOOL_PASS, FALSE, TRUE,
	  "Reload a data document from disk, discarding unsaved edits.", DATA_PATH_ARG, NULL },
	{ "data_close", "data.close", TOOL_PASS, FALSE, TRUE,
	  "Close a data editor. With unsaved changes the person is asked (closed is false while the prompt is up) unless force=true, which discards them.",
	  DATA_PATH_ARG ",\"force\":{\"type\":\"boolean\"}", NULL },
	{ "data_reveal", "data.reveal", TOOL_PASS, FALSE, FALSE,
	  "Show a YAML path (or a line) in a data editor, exactly as clicking a validation issue does.",
	  DATA_PATH_ARG "," DATA_AT_ARG ",\"line\":{\"type\":\"integer\"}", NULL },
	/* 0.9.0: materials (.rmat), user shaders (.rshader) and shader graphs
	 * (.rshadergraph). path is absolute or relative to the project. */
	{ "material_open", "material.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rmat material in the material editor (live lit preview); returns {path, panel}.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "material_create", "material.create", TOOL_PASS, FALSE, FALSE,
	  "Create a .rmat material file (optionally an instance of parent, a material path or guid:). shading_model: lit (default), unlit or custom (then shader names a .rshader). Returns {path}.",
	  MAT_PATH_ARG ",\"parent\":{\"type\":\"string\"},\"shading_model\":{\"type\":\"string\",\"enum\":[\"lit\",\"unlit\",\"custom\"]},"
	  "\"shader\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "material_create_variant", "material.create_variant", TOOL_PASS, FALSE, FALSE,
	  "Create a material instance whose parent is path (unset parameters fall through to it), at dest or next to it. Returns {path}.",
	  MAT_PATH_ARG ",\"dest\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "material_get", "material.get", TOOL_PASS, TRUE, FALSE,
	  "Everything about a material: name, parent, shading_model, shader, base_color [r,g,b,a], metallic, roughness, occlusion_strength, normal_scale, emission_color, emission_strength, alpha_cutoff, height_scale, translucency, translucency_color [r,g,b], blend_mode, cull_mode, depth_test, depth_write, double_sided, render_queue, textures {albedo, normal, orm, emission, height, metallic_gloss}, uniforms, overrides (keys set on an instance).",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "material_set", "material.set", TOOL_PASS, FALSE, FALSE,
	  "Set one .rmat key (undoable in the material editor): e.g. metallic, roughness, base_color [r,g,b,a], blend_mode, textures.albedo (a texture path or guid:), uniforms.tint. Returns {path, key, dirty}; call material_save to write the file.",
	  MAT_PATH_ARG ",\"key\":{\"type\":\"string\"},\"value\":{}", "[\"path\",\"key\",\"value\"]" },
	{ "material_revert", "material.revert", TOOL_PASS, FALSE, TRUE,
	  "Drop an instance's override of key so it falls through to the parent again. Returns {path, key, reverted}.",
	  MAT_PATH_ARG ",\"key\":{\"type\":\"string\"}", "[\"path\",\"key\"]" },
	{ "material_save", "material.save", TOOL_PASS, FALSE, FALSE,
	  "Write an open material to its .rmat file.", MAT_PATH_ARG, "[\"path\"]" },
	{ "material_preview", "material.preview", TOOL_PASS, FALSE, FALSE,
	  "Configure the material editor's live preview: shape sphere, cube or plane; rotate on/off.",
	  MAT_PATH_ARG ",\"shape\":{\"type\":\"string\",\"enum\":[\"sphere\",\"cube\",\"plane\"]},\"rotate\":{\"type\":\"boolean\"}",
	  "[\"path\"]" },
	{ "material_assign", "material.assign", TOOL_PASS, FALSE, FALSE,
	  "Assign a material to a mesh or primitive node (undoable; the same as dropping it on the node in the viewport), optionally to one submesh. Returns {node, material}.",
	  NODE_ARG "," MAT_PATH_ARG ",\"submesh\":{\"type\":\"integer\"}", "[\"node\",\"path\"]" },
	{ "material_list", "material.list", TOOL_PASS, TRUE, FALSE,
	  "The open material editors: {editors: [{path, dirty}]}.", "", NULL },
	{ "shader_create", "shader.create", TOOL_PASS, FALSE, FALSE,
	  "Create a .rshader user shader with a fragment stub; lit (default true) prepends the engine light library so lrg_light_pbr() is available. Returns {path, fragment}.",
	  MAT_PATH_ARG ",\"lit\":{\"type\":\"boolean\"}", "[\"path\"]" },
	{ "shader_compile", "shader.compile", TOOL_PASS, FALSE, FALSE,
	  "Compile a .rshader (needs a windowed editor for GL): {ok, diagnostics [{stage, source, line, column, error, message}]} with lines mapped to the user's files.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "shader_diagnostics", "shader.diagnostics", TOOL_PASS, TRUE, FALSE,
	  "The diagnostics of the last compile of a .rshader (same shape as shader_compile).", MAT_PATH_ARG, "[\"path\"]" },
	{ "shader_uniforms", "shader.uniforms", TOOL_PASS, TRUE, FALSE,
	  "The uniforms a .rshader declares: {uniforms [{name, type, default, min, max, hint}]} (what the uniform inspector shows).",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "shader_reload", "shader.reload", TOOL_PASS, FALSE, FALSE,
	  "Reload a .rshader from disk and recompile (keeps the last good program on failure): {ok, diagnostics}.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "shadergraph_open", "shadergraph.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rshadergraph in the shader graph editor; returns {path, panel}.", MAT_PATH_ARG, "[\"path\"]" },
	{ "shadergraph_create", "shadergraph.create", TOOL_PASS, FALSE, FALSE,
	  "Create a .rshadergraph with a master output node (master pbr, the default, or unlit). Returns {path}.",
	  MAT_PATH_ARG ",\"master\":{\"type\":\"string\",\"enum\":[\"pbr\",\"unlit\"]}", "[\"path\"]" },
	{ "shadergraph_node_types", "shadergraph.node_types", TOOL_PASS, TRUE, FALSE,
	  "The node library: {types [{type, label, category, inputs, outputs}]} (ports with their types).", "", NULL },
	{ "shadergraph_get", "shadergraph.get", TOOL_PASS, TRUE, FALSE,
	  "A graph: {name, nodes [{id, type, x, y, params}], links [{from, from_port, to, to_port}]}.", MAT_PATH_ARG, "[\"path\"]" },
	{ "shadergraph_add_node", "shadergraph.add_node", TOOL_PASS, FALSE, FALSE,
	  "Add a node of type (see shadergraph_node_types) at x, y; id is generated unless given. Returns {id}.",
	  MAT_PATH_ARG ",\"type\":{\"type\":\"string\"},\"id\":{\"type\":\"string\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"}",
	  "[\"path\",\"type\"]" },
	{ "shadergraph_remove_node", "shadergraph.remove_node", TOOL_PASS, FALSE, TRUE,
	  "Remove a node and its links. Returns {removed}.", MAT_PATH_ARG ",\"id\":{\"type\":\"string\"}", "[\"path\",\"id\"]" },
	{ "shadergraph_connect", "shadergraph.connect", TOOL_PASS, FALSE, FALSE,
	  "Link output from_port of node from to input to_port of node to (replaces the input's old link). Returns {ok}.",
	  MAT_PATH_ARG ",\"from\":{\"type\":\"string\"},\"from_port\":{\"type\":\"string\"},\"to\":{\"type\":\"string\"},\"to_port\":{\"type\":\"string\"}",
	  "[\"path\",\"from\",\"from_port\",\"to\",\"to_port\"]" },
	{ "shadergraph_disconnect", "shadergraph.disconnect", TOOL_PASS, FALSE, TRUE,
	  "Remove the link into input to_port of node to. Returns {removed}.",
	  MAT_PATH_ARG ",\"to\":{\"type\":\"string\"},\"to_port\":{\"type\":\"string\"}", "[\"path\",\"to\",\"to_port\"]" },
	{ "shadergraph_set_param", "shadergraph.set_param", TOOL_PASS, FALSE, FALSE,
	  "Set a node parameter (e.g. a parameter node's name or default, a swizzle mask). Returns {ok}.",
	  MAT_PATH_ARG ",\"id\":{\"type\":\"string\"},\"key\":{\"type\":\"string\"},\"value\":{}", "[\"path\",\"id\",\"key\",\"value\"]" },
	{ "shadergraph_set_input", "shadergraph.set_input", TOOL_PASS, FALSE, FALSE,
	  "Set the constant of an unlinked input port (number or vector), or null to clear it. Returns {ok}.",
	  MAT_PATH_ARG ",\"id\":{\"type\":\"string\"},\"port\":{\"type\":\"string\"},\"value\":{}", "[\"path\",\"id\",\"port\"]" },
	{ "shadergraph_validate", "shadergraph.validate", TOOL_PASS, TRUE, FALSE,
	  "Validate a graph: {ok, problems [{code, node, port, message}]} (cycles, type mismatches, missing inputs).",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "shadergraph_glsl", "shadergraph.glsl", TOOL_PASS, TRUE, FALSE,
	  "The GLSL fragment source generated from a graph: {fragment}.", MAT_PATH_ARG, "[\"path\"]" },
	{ "shadergraph_save", "shadergraph.save", TOOL_PASS, FALSE, FALSE,
	  "Save a graph to its .rshadergraph and write the generated .rshader next to it. Returns {path}.",
	  MAT_PATH_ARG, "[\"path\"]" },
	/* 0.9.0: the level look (environment block, .rpost post stacks),
	 * LOD preview and per-viewport render layers. */
	{ "environment_get", "environment.get", TOOL_PASS, TRUE, FALSE,
	  "The level's environment block: {present, environment {sky {source, color, zenith, horizon, ground, path, faces, exposure, rotation}, ibl {enabled, diffuse_intensity, specular_intensity, resolution}, ambient {color, intensity}, fog {enabled, type, color, density, start, end, height_base, height_falloff}, volumetric {enabled, density, anisotropy, steps, max_distance, intensity}, post_stack}, baked, needs_bake}. Colours are sRGB 0..1.",
	  "", NULL },
	{ "environment_set", "environment.set", TOOL_PASS, FALSE, FALSE,
	  "Change the environment block (one undo step; creates the block when the level has none): key is a dotted path such as fog.density, sky.source (color, gradient, dome, cubemap, equirect), sky.zenith ([r,g,b]), ibl.enabled, volumetric.enabled or post_stack; or values {key: value, ...} for several at once. Returns the same as environment_get.",
	  "\"key\":{\"type\":\"string\"},\"value\":{},\"values\":{\"type\":\"object\"}", NULL },
	{ "environment_reset", "environment.reset", TOOL_PASS, FALSE, TRUE,
	  "Remove the level's environment block (undoable); the level falls back to the default look. Returns {present: false}.",
	  "", NULL },
	{ "environment_bake", "environment.bake", TOOL_PASS, FALSE, FALSE,
	  "Bake the environment's image based lighting and capture the reflection probes (windowed editors; runs over the next frames). Returns {started}; poll environment_progress.",
	  "", NULL },
	{ "environment_progress", "environment.progress", TOOL_PASS, TRUE, FALSE,
	  "State of the environment bake: {baking, phase, progress 0..1, error, baked}.", "", NULL },
	{ "environment_show", "environment.show", TOOL_PASS, FALSE, FALSE,
	  "Bring the Environment panel to the front for the person. Returns {panel}.", "", NULL },
	{ "post_effect_types", "post.effect_types", TOOL_PASS, TRUE, FALSE,
	  "The post effects a .rpost can use: {types [{type, params [{name, type, default, min, max}]}]}.", "", NULL },
	{ "post_open", "post.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rpost post stack in the post stack editor (live viewport preview). Returns {path, panel}.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "post_create", "post.create", TOOL_PASS, FALSE, FALSE,
	  "Create a .rpost file: preset default (bloom, tonemap, vignette) or empty. Returns {path}.",
	  MAT_PATH_ARG ",\"preset\":{\"type\":\"string\",\"enum\":[\"default\",\"empty\"]}", "[\"path\"]" },
	{ "post_get", "post.get", TOOL_PASS, TRUE, FALSE,
	  "A post stack: {path, name, quality, hdr, dirty, effects [{index, type, enabled, weight, params}]} in run order.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "post_add", "post.add", TOOL_PASS, FALSE, FALSE,
	  "Add an effect of type (see post_effect_types) at index (default the end). Undoable. Returns {index}.",
	  MAT_PATH_ARG ",\"type\":{\"type\":\"string\"},\"index\":{\"type\":\"integer\"}", "[\"path\",\"type\"]" },
	{ "post_remove", "post.remove", TOOL_PASS, FALSE, TRUE,
	  "Remove the effect at index. Undoable. Returns {removed}.",
	  MAT_PATH_ARG ",\"index\":{\"type\":\"integer\"}", "[\"path\",\"index\"]" },
	{ "post_move", "post.move", TOOL_PASS, FALSE, FALSE,
	  "Move the effect at from to index to (changes the run order). Returns {index}.",
	  MAT_PATH_ARG ",\"from\":{\"type\":\"integer\"},\"to\":{\"type\":\"integer\"}", "[\"path\",\"from\",\"to\"]" },
	{ "post_set", "post.set", TOOL_PASS, FALSE, FALSE,
	  "Set enabled, weight (0..1) or a parameter of the effect at index (e.g. intensity, threshold, exposure). Undoable. Returns {ok}.",
	  MAT_PATH_ARG ",\"index\":{\"type\":\"integer\"},\"key\":{\"type\":\"string\"},\"value\":{}", "[\"path\",\"index\",\"key\",\"value\"]" },
	{ "post_save", "post.save", TOOL_PASS, FALSE, FALSE,
	  "Write an open post stack to its .rpost file. Returns {path}.", MAT_PATH_ARG, "[\"path\"]" },
	{ "post_preview", "post.preview", TOOL_PASS, FALSE, FALSE,
	  "Preview a post stack live in the viewports (enabled true) or go back to the level's own look (enabled false). Returns {preview: path or null}.",
	  "\"path\":{\"type\":\"string\"},\"enabled\":{\"type\":\"boolean\"}", "[\"enabled\"]" },
	{ "post_save_look", "post.save_look", TOOL_PASS, FALSE, FALSE,
	  "Save what a viewport's post chain currently does as a .rpost at path (\"save current look\"). Returns {path, effects}.",
	  MAT_PATH_ARG ",\"viewport\":{\"type\":\"integer\"}", "[\"path\"]" },
	{ "post_assign", "post.assign", TOOL_PASS, FALSE, FALSE,
	  "Make a .rpost the level's post stack (environment.post_stack; undoable). Returns {post_stack}.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "lod_get", "lod.get", TOOL_PASS, TRUE, FALSE,
	  "LOD preview of a mesh node whose model has LOD levels: {node, asset, levels [{level, triangles, screen_size, error}], current, forced}.",
	  NODE_ARG, "[\"node\"]" },
	{ "lod_force", "lod.force", TOOL_PASS, FALSE, FALSE,
	  "Force the viewport to draw one LOD level of a node's model (preview only, not saved); level -1 goes back to automatic. Returns {node, forced}.",
	  NODE_ARG ",\"level\":{\"type\":\"integer\"}", "[\"node\",\"level\"]" },
	{ "set_view_layers", "view.layers", TOOL_PASS, FALSE, FALSE,
	  "A viewport's render-layer cull mask (bit N = layer N; 0 default, 1 ui, 2 editor-only, 3 ignore-raycast, 4 transparent-fx, 5 water, 6 sky): set mask, or one layer (index or name) with enabled; without arguments returns {viewport, mask, layers [{index, name, enabled}]}.",
	  "\"viewport\":{\"type\":\"integer\"},\"mask\":{\"type\":\"integer\"},\"layer\":{},\"enabled\":{\"type\":\"boolean\"}", NULL },
	/* 0.9.0 M3/M4 editor wave: the lighting bake (bake.*), sequences
	 * (sequence.*), 2D skeletons (skel2d.*), animation graphs (anim.*),
	 * bone maps (bonemap.*) and glTF clips (clip.*) */
	{ "bake_get", "bake.get", TOOL_PASS, TRUE, FALSE,
	  "The level's lighting bake: settings (every LrgLightmapBakeSettings key with its value: texels_per_unit, samples, bounces, max_lightmap_size, padding, denoise, probe_spacing, probe_samples, auto_probe_volume, seed, threads, light_radius, sun_angle), set_keys (those written in lighting: settings:), lightmap and probes (the level's references), baking, phase, progress, auto_save, preview, result {present, unsaved, objects, lights, texels, entries, pages, grids, probes, seconds}.",
	  "", NULL },
	{ "bake_set", "bake.set", TOOL_PASS, FALSE, FALSE,
	  "Write lighting: settings: keys (undoable): key + value, or values {key: value} as one undo step; reset=true drops every key; auto_save=false keeps finished bakes in memory until bake_save. Booleans may be given as true/false. Returns the same as bake_get.",
	  "\"key\":{\"type\":\"string\",\"description\":\"A bake setting, e.g. samples\"},\"value\":{\"description\":\"Number or boolean\"},\"values\":{\"type\":\"object\",\"description\":\"Several settings at once\"},\"reset\":{\"type\":\"boolean\"},\"auto_save\":{\"type\":\"boolean\"}", NULL },
	{ "bake_start", "bake.start", TOOL_PASS, FALSE, FALSE,
	  "Bake the open level's lighting on the CPU (worker threads; works without a window): static_lighting meshes get lightmaps, probe-volume nodes probe grids, from lights whose bake_mode is mixed or baked plus the sky. Returns {started, objects, lights}; poll bake_progress. With auto save (default) and a saved level the .rlightmap / .rprobes are written next to the level and its lighting: references set (one undo step). save=false keeps the result unsaved.",
	  "\"save\":{\"type\":\"boolean\",\"description\":\"Save when done (default true)\"}", NULL },
	{ "bake_progress", "bake.progress", TOOL_PASS, TRUE, FALSE,
	  "State of the lighting bake: {baking, phase (idle, prepare, lightmaps, postprocess, probes, done, cancelled, failed), progress 0..1, error, unsaved}.",
	  "", NULL },
	{ "bake_cancel", "bake.cancel", TOOL_PASS, FALSE, FALSE,
	  "Cancel the running lighting bake (the level keeps its previous lighting). Returns {cancelled}.",
	  "", NULL },
	{ "bake_save", "bake.save", TOOL_PASS, FALSE, FALSE,
	  "Write the last bake: <level>.rlightmap with its .hdr pages and <level>-<n>.rprobes, into dir (default the level's directory; required for a level never saved), and point lighting: lightmap / probes at them (one undo step). Returns the same as bake_get.",
	  "\"dir\":{\"type\":\"string\",\"description\":\"Directory to write into\"}", NULL },
	{ "bake_clear", "bake.clear", TOOL_PASS, FALSE, TRUE,
	  "Drop the level's lightmap and probe references and the unsaved result (undoable; settings and files stay). Returns {cleared}.",
	  "", NULL },
	{ "bake_evaluate", "bake.evaluate", TOOL_PASS, TRUE, FALSE,
	  "Probe the baked light (linear irradiance / pi, as a lightmap texel holds it) at a world point on a surface with its normal; without position, the surface under the active viewport's centre. Returns {position, normal, rgb, luminance}. Uses the last bake's scene (or collects one; it does not bake).",
	  "\"position\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3,\"description\":\"World point on a surface\"},\"normal\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3,\"description\":\"Surface normal (default up)\"}", NULL },
	{ "bake_preview", "bake.preview", TOOL_PASS, FALSE, FALSE,
	  "Whether the authoring viewport applies the baked lighting (show), and which lightmap atlas page the bake panel shows (page). Returns {show, page, pages}.",
	  "\"show\":{\"type\":\"boolean\"},\"page\":{\"type\":\"integer\"}", NULL },
	{ "bake_show", "bake.show", TOOL_PASS, FALSE, FALSE,
	  "Show the Lighting (bake) panel. Returns {panel, shown}.",
	  "", NULL },
	{ "sequence_list", "sequence.list", TOOL_PASS, TRUE, FALSE,
	  "The sequence open in the sequencer panel: {open (path or null), dirty}.",
	  "", NULL },
	{ "sequence_open", "sequence.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rseq in the sequencer panel. Returns {path, panel}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project\"}", "[\"path\"]" },
	{ "sequence_create", "sequence.create", TOOL_PASS, FALSE, FALSE,
	  "Create a .rseq (fails if it exists) and open it. play_mode once, loop or ping-pong. Returns {path}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"New .rseq path\"},\"name\":{\"type\":\"string\"},\"length\":{\"type\":\"number\",\"description\":\"Seconds (default 5)\"},\"fps\":{\"type\":\"number\",\"description\":\"Default 30\"},\"play_mode\":{\"type\":\"string\",\"enum\":[\"once\",\"loop\",\"ping-pong\"]}", "[\"path\"]" },
	{ "sequence_get", "sequence.get", TOOL_PASS, TRUE, FALSE,
	  "Everything about a sequence: name, length, fps, play_mode, dirty, time, playing, bindings [{guid, name}], tracks [{index, kind, name, binding, binding_name, muted, bone, component, property, channels {\"location.x\": [key]}, keys, sections [{index, start, duration, end, name, offset, rate, loop, weight, payload}]}]; key = {index, time, value, tangent, in, out}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"}", NULL },
	{ "sequence_set", "sequence.set", TOOL_PASS, FALSE, FALSE,
	  "Change a sequence's name, length, fps or play_mode (one undo step). Returns the same as sequence_get.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"},\"name\":{\"type\":\"string\"},\"length\":{\"type\":\"number\"},\"fps\":{\"type\":\"number\"},\"play_mode\":{\"type\":\"string\",\"enum\":[\"once\",\"loop\",\"ping-pong\"]}", NULL },
	{ "sequence_add_track", "sequence.add_track", TOOL_PASS, FALSE, FALSE,
	  "Add a track: kind transform, property, camera-cut, audio, event, animation or subsequence; binding is a node GUID, node path or binding override name; bone / component / property for bone and property tracks. Returns {index}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"},\"kind\":{\"type\":\"string\",\"enum\":[\"transform\",\"property\",\"camera-cut\",\"audio\",\"event\",\"animation\",\"subsequence\"]},\"name\":{\"type\":\"string\"},\"binding\":{\"type\":\"string\"},\"bone\":{\"type\":\"string\"},\"component\":{\"type\":\"string\"},\"property\":{\"type\":\"string\"}", "[\"kind\"]" },
	{ "sequence_add_key", "sequence.add_key", TOOL_PASS, FALSE, FALSE,
	  "Add a key to a track (channel such as location.x for transform tracks). tangent auto, user, broken, linear or constant; in / out tangent slopes. Returns {index}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"},\"track\":{\"type\":\"integer\",\"description\":\"Track index\"},\"channel\":{\"type\":\"string\"},\"time\":{\"type\":\"number\",\"description\":\"Seconds\"},\"value\":{},\"tangent\":{\"type\":\"string\",\"enum\":[\"auto\",\"user\",\"broken\",\"linear\",\"constant\"]},\"in\":{\"type\":\"number\"},\"out\":{\"type\":\"number\"}", "[\"track\",\"time\"]" },
	{ "sequence_set_key", "sequence.set_key", TOOL_PASS, FALSE, FALSE,
	  "Change a key, picked by key (index) or at (time): move it (time), value, tangent, in, out. Returns {index}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"},\"track\":{\"type\":\"integer\"},\"channel\":{\"type\":\"string\"},\"key\":{\"type\":\"integer\"},\"at\":{\"type\":\"number\"},\"time\":{\"type\":\"number\"},\"value\":{},\"tangent\":{\"type\":\"string\"},\"in\":{\"type\":\"number\"},\"out\":{\"type\":\"number\"}", "[\"track\"]" },
	{ "sequence_add_section", "sequence.add_section", TOOL_PASS, FALSE, FALSE,
	  "Add a section to a camera-cut, audio, animation or subsequence track: start, duration, name (camera / clip / sound / sequence), payload, offset, rate, loop, weight. Returns {index}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"},\"track\":{\"type\":\"integer\"},\"start\":{\"type\":\"number\"},\"duration\":{\"type\":\"number\"},\"name\":{\"type\":\"string\"},\"payload\":{\"type\":\"string\"},\"offset\":{\"type\":\"number\"},\"rate\":{\"type\":\"number\"},\"loop\":{\"type\":\"boolean\"},\"weight\":{\"type\":\"number\"}", "[\"track\",\"start\",\"name\"]" },
	{ "sequence_remove", "sequence.remove", TOOL_PASS, FALSE, TRUE,
	  "Remove a track (track), a key (track + channel + key or at), a section (track + section) or a binding (binding). Returns {removed}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"},\"track\":{\"type\":\"integer\"},\"channel\":{\"type\":\"string\"},\"key\":{\"type\":\"integer\"},\"at\":{\"type\":\"number\"},\"section\":{\"type\":\"integer\"},\"binding\":{\"type\":\"string\"}", NULL },
	{ "sequence_bind", "sequence.bind", TOOL_PASS, FALSE, FALSE,
	  "Bind a level node (GUID or name path) to the sequence, optionally under a name and onto a track. Returns {guid, name}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"},\"node\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"},\"track\":{\"type\":\"integer\"}", "[\"node\"]" },
	{ "sequence_play", "sequence.play", TOOL_PASS, FALSE, FALSE,
	  "Preview playback: playing (false pauses), stop (stop and rewind), mode once / loop / ping-pong. While play mode runs a 3D level it plays live, as a cutscene in the running game. Returns {time, playing, live, mode}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"},\"playing\":{\"type\":\"boolean\"},\"stop\":{\"type\":\"boolean\"},\"mode\":{\"type\":\"string\"}", NULL },
	{ "sequence_scrub", "sequence.scrub", TOOL_PASS, FALSE, FALSE,
	  "Scrub the preview to time (seconds) or frame. Returns {time, frame, events [{name, payload, time}]} (the events crossed).",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"},\"time\":{\"type\":\"number\"},\"frame\":{\"type\":\"integer\"}", NULL },
	{ "sequence_save", "sequence.save", TOOL_PASS, FALSE, FALSE,
	  "Write a sequence to its file, or to save_as. Returns {path}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq, absolute or relative to the project; omit for the sequence open in the sequencer\"},\"save_as\":{\"type\":\"string\"}", NULL },
	{ "sequence_undo", "sequence.undo", TOOL_PASS, FALSE, FALSE,
	  "Undo (or with redo=true redo) the last edit of a sequence in the sequencer. Returns {ok, dirty}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rseq; omit for the open one\"},\"redo\":{\"type\":\"boolean\"}", NULL },
	{ "timeline_tangent", "timeline.tangent", TOOL_PASS, FALSE, FALSE,
	  "Set the tangent mode of a level timeline key (node and time, optional channel): eased, auto, user, broken, linear or constant; slope (or in / out) for user and broken. Returns {changed}.",
	  "\"name\":{\"type\":\"string\",\"description\":\"Timeline name (default the open one)\"}," NODE_ARG ",\"time\":{\"type\":\"number\"},\"channel\":{\"type\":\"string\"},\"tangent\":{\"type\":\"string\",\"enum\":[\"eased\",\"auto\",\"user\",\"broken\",\"linear\",\"constant\"]},\"slope\":{\"type\":\"number\"},\"in\":{\"type\":\"number\"},\"out\":{\"type\":\"number\"}",
	  "[\"node\",\"time\",\"tangent\"]" },
	{ "sequence_from_timeline", "sequence.from_timeline", TOOL_PASS, FALSE, FALSE,
	  "Convert a level timeline (name) into a new .rseq. Returns {path}.",
	  "\"timeline\":{\"type\":\"string\",\"description\":\"Level timeline name\"},\"path\":{\"type\":\"string\",\"description\":\"New .rseq\"},\"fps\":{\"type\":\"number\",\"description\":\"Default 30\"}", "[\"timeline\",\"path\"]" },
	{ "skel2d_create", "skel2d.create", TOOL_PASS, FALSE, FALSE,
	  "Create a .rskel2d 2D skeleton (fails if it exists) and open it. Returns {path}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "skel2d_open", "skel2d.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rskel2d in the 2D skeleton editor. Returns {path, panel}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "skel2d_get", "skel2d.get", TOOL_PASS, TRUE, FALSE,
	  "Everything about a 2D skeleton: name, dirty, mode, tool, skin, clip, time, playing, loop, selected {bone, slot, attachment}, bones [{name, parent, x, y, rotation, scale, length}], slots [{name, bone, attachment, color}], draw_order, skins [{name, attachments [{slot, name, image, vertices, triangles, weighted}]}], clips [{name, duration, loop, bones, slots}].",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "skel2d_add_bone", "skel2d.add_bone", TOOL_PASS, FALSE, FALSE,
	  "Add a bone (setup pose; parent by name). Returns {bone, index}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"},\"parent\":{\"type\":\"string\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"},\"rotation\":{\"type\":\"number\",\"description\":\"Degrees\"},\"length\":{\"type\":\"number\"}", "[\"path\",\"name\"]" },
	{ "skel2d_set_bone", "skel2d.set_bone", TOOL_PASS, FALSE, FALSE,
	  "Change a bone's setup pose or name. Returns {bone, x, y, rotation, scale, length}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"bone\":{\"type\":\"string\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"},\"rotation\":{\"type\":\"number\"},\"scale_x\":{\"type\":\"number\"},\"scale_y\":{\"type\":\"number\"},\"length\":{\"type\":\"number\"},\"name\":{\"type\":\"string\"}", "[\"path\",\"bone\"]" },
	{ "skel2d_remove_bone", "skel2d.remove_bone", TOOL_PASS, FALSE, TRUE,
	  "Remove a bone and its children. Returns {removed [names]}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"bone\":{\"type\":\"string\"}", "[\"path\",\"bone\"]" },
	{ "skel2d_add_slot", "skel2d.add_slot", TOOL_PASS, FALSE, FALSE,
	  "Add a slot on a bone. Returns {slot, index}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"},\"bone\":{\"type\":\"string\"},\"attachment\":{\"type\":\"string\"}", "[\"path\",\"name\",\"bone\"]" },
	{ "skel2d_set_slot", "skel2d.set_slot", TOOL_PASS, FALSE, FALSE,
	  "Change a slot's attachment (null clears), colour [r,g,b,a] or name. Returns {slot, attachment, color}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"slot\":{\"type\":\"string\"},\"attachment\":{\"description\":\"Name or null\"},\"color\":{\"type\":\"array\"},\"name\":{\"type\":\"string\"}", "[\"path\",\"slot\"]" },
	{ "skel2d_remove_slot", "skel2d.remove_slot", TOOL_PASS, FALSE, TRUE,
	  "Remove a slot. Returns {removed}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"slot\":{\"type\":\"string\"}", "[\"path\",\"slot\"]" },
	{ "skel2d_draw_order", "skel2d.draw_order", TOOL_PASS, FALSE, FALSE,
	  "Set the draw order (every slot name, back to front). Returns {order}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"order\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}", "[\"path\",\"order\"]" },
	{ "skel2d_attach", "skel2d.attach", TOOL_PASS, FALSE, FALSE,
	  "Add an image attachment to a slot (a region or a columns x rows grid mesh). Returns {slot, name, vertices, triangles}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"skin\":{\"type\":\"string\",\"description\":\"Skin name (default the active skin)\"},\"slot\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"},\"image\":{\"type\":\"string\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"},\"width\":{\"type\":\"number\"},\"height\":{\"type\":\"number\"},\"columns\":{\"type\":\"integer\"},\"rows\":{\"type\":\"integer\"}", "[\"path\",\"slot\",\"name\"]" },
	{ "skel2d_detach", "skel2d.detach", TOOL_PASS, FALSE, TRUE,
	  "Remove an attachment from a slot. Returns {removed}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"skin\":{\"type\":\"string\",\"description\":\"Skin name (default the active skin)\"},\"slot\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"}", "[\"path\",\"slot\",\"name\"]" },
	{ "skel2d_mesh", "skel2d.mesh", TOOL_PASS, FALSE, FALSE,
	  "Edit an attachment's mesh: add [[x,y],...], move {index, x, y}, remove index, triangulate. Returns {vertices, triangles}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"skin\":{\"type\":\"string\",\"description\":\"Skin name (default the active skin)\"},\"slot\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"},\"add\":{\"type\":\"array\"},\"move\":{\"type\":\"object\"},\"remove\":{\"type\":\"integer\"},\"triangulate\":{\"type\":\"boolean\"}", "[\"path\",\"slot\",\"name\"]" },
	{ "skel2d_auto_weights", "skel2d.auto_weights", TOOL_PASS, FALSE, FALSE,
	  "Compute a mesh's bone weights automatically (bones limits them). Returns {vertices, weighted}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"skin\":{\"type\":\"string\",\"description\":\"Skin name (default the active skin)\"},\"slot\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"},\"bones\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},\"falloff\":{\"type\":\"number\"},\"max_influences\":{\"type\":\"integer\"},\"smooth\":{\"type\":\"integer\"}", "[\"path\",\"slot\",\"name\"]" },
	{ "skel2d_paint_weights", "skel2d.paint_weights", TOOL_PASS, FALSE, FALSE,
	  "One weight-brush dab for a bone at x, y (radius, strength, erase). Returns {changed}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"skin\":{\"type\":\"string\",\"description\":\"Skin name (default the active skin)\"},\"slot\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"},\"bone\":{\"type\":\"string\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"},\"radius\":{\"type\":\"number\"},\"strength\":{\"type\":\"number\"},\"erase\":{\"type\":\"boolean\"}", "[\"path\",\"slot\",\"name\",\"bone\",\"x\",\"y\"]" },
	{ "skel2d_skin", "skel2d.skin", TOOL_PASS, FALSE, FALSE,
	  "Add, remove or activate a skin. Returns {skins, active}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"},\"op\":{\"type\":\"string\",\"enum\":[\"add\",\"remove\",\"activate\"]}", "[\"path\",\"name\",\"op\"]" },
	{ "skel2d_clip", "skel2d.clip", TOOL_PASS, FALSE, FALSE,
	  "Add, remove, select or set (duration, loop) an animation clip. Returns {clips, clip}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"},\"op\":{\"type\":\"string\",\"enum\":[\"add\",\"remove\",\"select\",\"set\"]},\"duration\":{\"type\":\"number\"},\"loop\":{\"type\":\"boolean\"}", "[\"path\",\"name\",\"op\"]" },
	{ "skel2d_key", "skel2d.key", TOOL_PASS, FALSE, FALSE,
	  "Key a bone or slot (target) channel translate, rotate, scale, color or attachment at time (values, attachment, curve linear / stepped / [x1,y1,x2,y2]); remove=true deletes the key. Returns {target, channel, keys}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"clip\":{\"type\":\"string\"},\"target\":{\"type\":\"string\"},\"channel\":{\"type\":\"string\",\"enum\":[\"translate\",\"rotate\",\"scale\",\"color\",\"attachment\"]},\"time\":{\"type\":\"number\"},\"values\":{\"type\":\"array\"},\"attachment\":{\"type\":\"string\"},\"curve\":{},\"remove\":{\"type\":\"boolean\"}", "[\"path\",\"target\",\"channel\",\"time\"]" },
	{ "skel2d_play", "skel2d.play", TOOL_PASS, FALSE, FALSE,
	  "Preview a clip: playing, loop, time. Returns {clip, time, playing, loop}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"clip\":{\"type\":\"string\"},\"playing\":{\"type\":\"boolean\"},\"loop\":{\"type\":\"boolean\"},\"time\":{\"type\":\"number\"}", "[\"path\"]" },
	{ "skel2d_mode", "skel2d.mode", TOOL_PASS, FALSE, FALSE,
	  "Switch setup / animate mode, the tool (select, bone, mesh, weights) and the selection. Returns {mode, tool, selected}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"mode\":{\"type\":\"string\",\"enum\":[\"setup\",\"animate\"]},\"tool\":{\"type\":\"string\",\"enum\":[\"select\",\"bone\",\"mesh\",\"weights\"]},\"bone\":{\"type\":\"string\"},\"slot\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "skel2d_pick", "skel2d.pick", TOOL_PASS, TRUE, FALSE,
	  "The bone at a skeleton-space point (radius). Returns {bone or null}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"},\"radius\":{\"type\":\"number\"}", "[\"path\",\"x\",\"y\"]" },
	{ "skel2d_save", "skel2d.save", TOOL_PASS, FALSE, FALSE,
	  "Write a 2D skeleton to its file. Returns {path}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rskel2d, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "anim_open", "anim.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .ranim animation graph in its editor. Returns {path, panel}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "anim_create", "anim.create", TOOL_PASS, FALSE, FALSE,
	  "Create a .ranim (optionally previewing a model). Returns {path}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"model\":{\"type\":\"string\",\"description\":\"Preview .glb / .gltf\"}", "[\"path\"]" },
	{ "anim_get", "anim.get", TOOL_PASS, TRUE, FALSE,
	  "An animation graph: name, machine, breadcrumbs, layers [{name, weight, blend, enabled}], states [{name, kind, clip, default, x, y, active}], transitions [{from, to, duration, exit_time, offset, priority, interruption, conditions}], parameters [{name, type, default, value}], clips [{name, source, animation, missing}], preview {model, playing, time, states}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"machine\":{\"type\":\"string\",\"description\":\"YAML path of the state machine, e.g. /layers/0 or /layers/0/states/2/machine (default the one on the canvas)\"}", "[\"path\"]" },
	{ "anim_enter", "anim.enter", TOOL_PASS, FALSE, FALSE,
	  "Show another machine on the canvas: a layer, a state's sub-machine, or up. Returns {machine, breadcrumbs}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"layer\":{\"description\":\"Layer name or index\"},\"state\":{\"type\":\"string\"},\"up\":{\"type\":\"boolean\"}", "[\"path\"]" },
	{ "anim_add_layer", "anim.add_layer", TOOL_PASS, FALSE, FALSE,
	  "Add a layer.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"}", "[\"path\",\"name\"]" },
	{ "anim_remove_layer", "anim.remove_layer", TOOL_PASS, FALSE, TRUE,
	  "Remove a layer.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"}", "[\"path\",\"name\"]" },
	{ "anim_add_state", "anim.add_state", TOOL_PASS, FALSE, FALSE,
	  "Add a state (kind clip, blend-tree or machine) at x, y.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"machine\":{\"type\":\"string\",\"description\":\"YAML path of the state machine, e.g. /layers/0 or /layers/0/states/2/machine (default the one on the canvas)\"},\"name\":{\"type\":\"string\"},\"kind\":{\"type\":\"string\"},\"clip\":{\"type\":\"string\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"}", "[\"path\",\"name\"]" },
	{ "anim_remove_state", "anim.remove_state", TOOL_PASS, FALSE, TRUE,
	  "Remove a state and its transitions.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"machine\":{\"type\":\"string\",\"description\":\"YAML path of the state machine, e.g. /layers/0 or /layers/0/states/2/machine (default the one on the canvas)\"},\"name\":{\"type\":\"string\"}", "[\"path\",\"name\"]" },
	{ "anim_set_state", "anim.set_state", TOOL_PASS, FALSE, FALSE,
	  "Change a state: rename, clip, speed, speed_parameter, mirror, default, x, y.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"machine\":{\"type\":\"string\",\"description\":\"YAML path of the state machine, e.g. /layers/0 or /layers/0/states/2/machine (default the one on the canvas)\"},\"name\":{\"type\":\"string\"},\"rename\":{\"type\":\"string\"},\"clip\":{\"type\":\"string\"},\"speed\":{\"type\":\"number\"},\"speed_parameter\":{\"type\":\"string\"},\"mirror\":{\"type\":\"boolean\"},\"default\":{\"type\":\"boolean\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"}", "[\"path\",\"name\"]" },
	{ "anim_add_transition", "anim.add_transition", TOOL_PASS, FALSE, FALSE,
	  "Add a transition (from \"*\" = any state): duration, exit_time, offset, priority, interruption, conditions [{parameter, op, value}].",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"machine\":{\"type\":\"string\",\"description\":\"YAML path of the state machine, e.g. /layers/0 or /layers/0/states/2/machine (default the one on the canvas)\"},\"from\":{\"type\":\"string\"},\"to\":{\"type\":\"string\"},\"duration\":{\"type\":\"number\"},\"exit_time\":{\"type\":\"number\"},\"offset\":{\"type\":\"number\"},\"priority\":{\"type\":\"integer\"},\"interruption\":{\"type\":\"string\"},\"conditions\":{\"type\":\"array\"}", "[\"path\",\"from\",\"to\"]" },
	{ "anim_set_transition", "anim.set_transition", TOOL_PASS, FALSE, FALSE,
	  "Change a transition (exit_time null clears it; conditions replaces the list).",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"machine\":{\"type\":\"string\",\"description\":\"YAML path of the state machine, e.g. /layers/0 or /layers/0/states/2/machine (default the one on the canvas)\"},\"from\":{\"type\":\"string\"},\"to\":{\"type\":\"string\"},\"duration\":{\"type\":\"number\"},\"exit_time\":{},\"offset\":{\"type\":\"number\"},\"priority\":{\"type\":\"integer\"},\"interruption\":{\"type\":\"string\"},\"conditions\":{\"type\":\"array\"}", "[\"path\",\"from\",\"to\"]" },
	{ "anim_remove_transition", "anim.remove_transition", TOOL_PASS, FALSE, TRUE,
	  "Remove a transition.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"machine\":{\"type\":\"string\",\"description\":\"YAML path of the state machine, e.g. /layers/0 or /layers/0/states/2/machine (default the one on the canvas)\"},\"from\":{\"type\":\"string\"},\"to\":{\"type\":\"string\"}", "[\"path\",\"from\",\"to\"]" },
	{ "anim_add_parameter", "anim.add_parameter", TOOL_PASS, FALSE, FALSE,
	  "Add a parameter: type float, int, bool or trigger, with a default.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"},\"type\":{\"type\":\"string\",\"enum\":[\"float\",\"int\",\"bool\",\"trigger\"]},\"default\":{}", "[\"path\",\"name\",\"type\"]" },
	{ "anim_remove_parameter", "anim.remove_parameter", TOOL_PASS, FALSE, TRUE,
	  "Remove a parameter.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"}", "[\"path\",\"name\"]" },
	{ "anim_set_parameter", "anim.set_parameter", TOOL_PASS, FALSE, FALSE,
	  "Set a parameter's live value in the preview (not saved).",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"},\"value\":{}", "[\"path\",\"name\",\"value\"]" },
	{ "anim_set_blend_tree", "anim.set_blend_tree", TOOL_PASS, FALSE, FALSE,
	  "Configure a blend-tree state: type, parameter, parameter_y, sync, children [{clip, threshold or position or parameter or weight, speed}].",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"machine\":{\"type\":\"string\",\"description\":\"YAML path of the state machine, e.g. /layers/0 or /layers/0/states/2/machine (default the one on the canvas)\"},\"state\":{\"type\":\"string\"},\"type\":{\"type\":\"string\"},\"parameter\":{\"type\":\"string\"},\"parameter_y\":{\"type\":\"string\"},\"sync\":{\"type\":\"boolean\"},\"children\":{\"type\":\"array\"}", "[\"path\",\"state\"]" },
	{ "anim_preview", "anim.preview", TOOL_PASS, FALSE, FALSE,
	  "Preview the graph on a model: model, restart, play, advance (seconds stepped now, also while paused), scrub (0..1 through the base layer's state; pauses). Returns {model, playing, time, states, transition}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"},\"model\":{\"type\":\"string\"},\"restart\":{\"type\":\"boolean\"},\"play\":{\"type\":\"boolean\"},\"advance\":{\"type\":\"number\"},\"scrub\":{\"type\":\"number\"}", "[\"path\"]" },
	{ "anim_validate", "anim.validate", TOOL_PASS, TRUE, FALSE,
	  "Validate a graph. Returns {ok, issues [{severity, path, line, message}]}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "anim_save", "anim.save", TOOL_PASS, FALSE, FALSE,
	  "Write a graph to its file.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .ranim, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "bonemap_open", "bonemap.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rbonemap in the bone map editor.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rbonemap, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "bonemap_create", "bonemap.create", TOOL_PASS, FALSE, FALSE,
	  "Create a .rbonemap from a source and target model (auto_fill pairs bones by the name rules). Returns {path, added}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rbonemap, absolute or relative to the project (opens its editor tab)\"},\"source\":{\"type\":\"string\",\"description\":\"Source model\"},\"target\":{\"type\":\"string\",\"description\":\"Target model\"},\"auto_fill\":{\"type\":\"boolean\"}", "[\"path\"]" },
	{ "bonemap_get", "bonemap.get", TOOL_PASS, TRUE, FALSE,
	  "A bone map: rules, pairs, source_model, target_model, mapping, unmapped_source, unmapped_target.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rbonemap, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "bonemap_set", "bonemap.set", TOOL_PASS, FALSE, FALSE,
	  "Map a source bone to a target bone (null removes the pair).",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rbonemap, absolute or relative to the project (opens its editor tab)\"},\"source\":{\"type\":\"string\"},\"target\":{\"description\":\"Bone name or null\"}", "[\"path\",\"source\",\"target\"]" },
	{ "bonemap_auto_fill", "bonemap.auto_fill", TOOL_PASS, FALSE, FALSE,
	  "Pair the unmapped bones by the name rules. Returns {added}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rbonemap, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "bonemap_set_rules", "bonemap.set_rules", TOOL_PASS, FALSE, FALSE,
	  "Name rules: ignore_case, normalize_separators, normalize_sides, strip_prefixes.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rbonemap, absolute or relative to the project (opens its editor tab)\"},\"ignore_case\":{\"type\":\"boolean\"},\"normalize_separators\":{\"type\":\"boolean\"},\"normalize_sides\":{\"type\":\"boolean\"},\"strip_prefixes\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}", "[\"path\"]" },
	{ "bonemap_set_models", "bonemap.set_models", TOOL_PASS, FALSE, FALSE,
	  "The preview's source and target models and clip.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rbonemap, absolute or relative to the project (opens its editor tab)\"},\"source\":{\"type\":\"string\"},\"target\":{\"type\":\"string\"},\"clip\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "bonemap_preview", "bonemap.preview", TOOL_PASS, FALSE, FALSE,
	  "The live retarget preview: clip, time, play.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rbonemap, absolute or relative to the project (opens its editor tab)\"},\"clip\":{\"type\":\"string\"},\"time\":{\"type\":\"number\"},\"play\":{\"type\":\"boolean\"}", "[\"path\"]" },
	{ "bonemap_save", "bonemap.save", TOOL_PASS, FALSE, FALSE,
	  "Write a bone map to its file.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rbonemap, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "clip_list", "clip.list", TOOL_PASS, TRUE, FALSE,
	  "A glTF model's clips [{name, duration, tracks, loop}], bones and morph_targets [{name, group, weight}].",
	  "\"model\":{\"type\":\"string\",\"description\":\"A .glb / .gltf model, absolute or relative to the project\"}", "[\"model\"]" },
	{ "clip_info", "clip.info", TOOL_PASS, TRUE, FALSE,
	  "One clip of a model: {name, duration, loop, tracks, events}.",
	  "\"model\":{\"type\":\"string\",\"description\":\"A .glb / .gltf model, absolute or relative to the project\"},\"clip\":{\"type\":\"string\"}", "[\"model\",\"clip\"]" },
	{ "clip_preview", "clip.preview", TOOL_PASS, FALSE, FALSE,
	  "Preview a clip on the model's turntable thumbnail: clip, time, play.",
	  "\"model\":{\"type\":\"string\",\"description\":\"A .glb / .gltf model, absolute or relative to the project\"},\"clip\":{\"type\":\"string\"},\"time\":{\"type\":\"number\"},\"play\":{\"type\":\"boolean\"}", "[\"model\"]" },
	{ "clip_set_morph", "clip.set_morph", TOOL_PASS, FALSE, FALSE,
	  "Set a morph target weight on the preview.",
	  "\"model\":{\"type\":\"string\",\"description\":\"A .glb / .gltf model, absolute or relative to the project\"},\"target\":{\"type\":\"string\"},\"weight\":{\"type\":\"number\"}", "[\"model\",\"target\",\"weight\"]" },
	/* 0.9.0 M5 physics: node physics blocks (physics.*), project collision
	 * layers and world settings (physics.layers.*), ragdoll assets
	 * (physasset.*) */
	{ "physics_get", "physics.get", TOOL_PASS, TRUE, FALSE,
	  "A node's physics: block: {node, name, body: null or {body-kind, mass, layer, friction, restitution, linear-damping, angular-damping, gravity-factor, ccd}, shapes [{index, kind, half-extents, radius, half-height, offset, rotation, trigger, friction, restitution, layer, mesh}], joints [{index, kind, target, target-name, anchor, axis, limits-enabled, limit-min, limit-max, spring-frequency, spring-damping, motor-velocity, motor-max-force, break-force}], layers (the project layer names)}. node defaults to the primary selection.",
	  NODE_ARG, NULL },
	{ "physics_add_body", "physics.add_body", TOOL_PASS, FALSE, FALSE,
	  "Give a node a rigid body (one undo step): kind dynamic (default), static or kinematic; shape auto (fit to the mesh, default), a shape kind, or none. Returns the same as physics_get.",
	  NODE_ARG ",\"kind\":{\"type\":\"string\",\"enum\":[\"dynamic\",\"static\",\"kinematic\"]},\"shape\":{\"type\":\"string\",\"description\":\"auto, none, box, sphere, capsule, cylinder, convex, mesh\"}", NULL },
	{ "physics_remove_body", "physics.remove_body", TOOL_PASS, FALSE, TRUE,
	  "Remove a node's whole physics: block (body, shapes, joints; undoable). Returns the same as physics_get.",
	  NODE_ARG, NULL },
	{ "physics_set_body", "physics.set_body", TOOL_PASS, FALSE, FALSE,
	  "Set body fields in one undo step, e.g. values {body-kind: dynamic, mass: 20, layer: debris, friction: 0.6, ccd: true}. Returns the same as physics_get.",
	  NODE_ARG ",\"values\":{\"type\":\"object\",\"description\":\"field: value, names as in physics_get (kebab-case or snake_case); vectors [x,y,z]; enums by nick\"}", "[\"values\"]" },
	{ "physics_add_shape", "physics.add_shape", TOOL_PASS, FALSE, FALSE,
	  "Add a collision shape (kind box default, sphere, capsule, cylinder, convex, mesh) with optional values {half-extents, radius, half-height, offset, rotation, trigger, layer}; fit true sizes it to the node's mesh. Returns physics_get plus index.",
	  NODE_ARG ",\"kind\":{\"type\":\"string\"},\"fit\":{\"type\":\"boolean\"},\"values\":{\"type\":\"object\",\"description\":\"field: value, names as in physics_get (kebab-case or snake_case); vectors [x,y,z]; enums by nick\"}", NULL },
	{ "physics_remove_shape", "physics.remove_shape", TOOL_PASS, FALSE, TRUE,
	  "Remove the shape at index (undoable). Returns the same as physics_get.",
	  NODE_ARG ",\"index\":{\"type\":\"integer\"}", "[\"index\"]" },
	{ "physics_set_shape", "physics.set_shape", TOOL_PASS, FALSE, FALSE,
	  "Set fields of the shape at index in one undo step, e.g. values {kind: capsule, radius: 0.3, half-height: 0.6, offset: [0,0.9,0], trigger: true}. Returns the same as physics_get.",
	  NODE_ARG ",\"index\":{\"type\":\"integer\"},\"values\":{\"type\":\"object\",\"description\":\"field: value, names as in physics_get (kebab-case or snake_case); vectors [x,y,z]; enums by nick\"}", "[\"index\",\"values\"]" },
	{ "physics_move_shape", "physics.move_shape", TOOL_PASS, FALSE, FALSE,
	  "Reorder a shape: from index to position to. Returns the same as physics_get.",
	  NODE_ARG ",\"index\":{\"type\":\"integer\"},\"to\":{\"type\":\"integer\"}", "[\"index\",\"to\"]" },
	{ "physics_add_joint", "physics.add_joint", TOOL_PASS, FALSE, FALSE,
	  "Add a joint (kind fixed default, point, hinge, slider, distance, cone, swing-twist, six-dof) to target (a node GUID or path; omit for the world) with optional values {anchor, axis, limits-enabled, limit-min, limit-max, spring-frequency, spring-damping, motor-velocity, motor-max-force, break-force}. Returns physics_get plus index.",
	  NODE_ARG ",\"kind\":{\"type\":\"string\"},\"target\":{\"type\":\"string\"},\"values\":{\"type\":\"object\",\"description\":\"field: value, names as in physics_get (kebab-case or snake_case); vectors [x,y,z]; enums by nick\"}", NULL },
	{ "physics_remove_joint", "physics.remove_joint", TOOL_PASS, FALSE, TRUE,
	  "Remove the joint at index (undoable). Returns the same as physics_get.",
	  NODE_ARG ",\"index\":{\"type\":\"integer\"}", "[\"index\"]" },
	{ "physics_set_joint", "physics.set_joint", TOOL_PASS, FALSE, FALSE,
	  "Set fields of the joint at index in one undo step; values.target is a node GUID or path, \"\" for the world. Returns the same as physics_get.",
	  NODE_ARG ",\"index\":{\"type\":\"integer\"},\"values\":{\"type\":\"object\",\"description\":\"field: value, names as in physics_get (kebab-case or snake_case); vectors [x,y,z]; enums by nick\"}", "[\"index\",\"values\"]" },
	{ "physics_fit", "physics.fit", TOOL_PASS, FALSE, FALSE,
	  "Fit the shape at index (default 0) to the node's model bounds or points, optionally changing its kind (box, sphere, capsule, cylinder, convex). One undo step. Returns the same as physics_get.",
	  NODE_ARG ",\"index\":{\"type\":\"integer\"},\"kind\":{\"type\":\"string\"}", NULL },
	{ "physics_overlay", "physics.overlay", TOOL_PASS, FALSE, FALSE,
	  "A viewport's physics debug overlay: flags (the full set), enable or disable (names: shapes, aabbs, contacts, joints, sleeping, com, velocity, broadphase, all, none). Without arguments returns {flags}.",
	  "\"viewport\":{\"type\":\"integer\"},\"flags\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},\"enable\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},\"disable\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}", NULL },
	{ "physics_state", "physics.state", TOOL_PASS, TRUE, FALSE,
	  "Live body state while playing: {playing, has_body, body: null or {body-id, position, velocity, angular-velocity, sleeping, mass, contacts}}.",
	  NODE_ARG, NULL },
	{ "physics_show", "physics.show", TOOL_PASS, FALSE, FALSE,
	  "Bring the Physics panel (the selected node's body, shapes and joints) to the front. Returns {panel, shown}.",
	  "", NULL },
	{ "physics_layers_get", "physics.layers.get", TOOL_PASS, TRUE, FALSE,
	  "The project's collision layers: {layers (32 slot names or null), count, matrix (32 row masks), no_collide (pairs of layers that never collide), settings {gravity, fixed_dt, max_substeps, iterations, sleep_threshold, sleep_substeps}}.",
	  "", NULL },
	{ "physics_layers_set_name", "physics.layers.set_name", TOOL_PASS, FALSE, FALSE,
	  "Name collision layer slot index (0-31); null or \"\" unnames it. Names are unique. Saves project.ryaml. Returns the same as physics_layers_get.",
	  "\"index\":{\"type\":\"integer\"},\"name\":{\"type\":[\"string\",\"null\"]}", "[\"index\",\"name\"]" },
	{ "physics_layers_set_collides", "physics.layers.set_collides", TOOL_PASS, FALSE, FALSE,
	  "Set whether layers a and b collide (names or indices; the matrix stays symmetric). Saves project.ryaml. Returns the same as physics_layers_get.",
	  "\"a\":{\"description\":\"Layer name or index\"},\"b\":{\"description\":\"Layer name or index\"},\"collides\":{\"type\":\"boolean\"}", "[\"a\",\"b\",\"collides\"]" },
	{ "physics_layers_settings", "physics.layers.settings", TOOL_PASS, FALSE, FALSE,
	  "Read or write the world settings of project.ryaml's physics: block: gravity [x,y,z], fixed_dt (s, <= 0.1), max_substeps (1-8), iterations (1-32), sleep_threshold, sleep_substeps; reset true restores the defaults. Returns the settings.",
	  "\"gravity\":" VEC3 ("m/s^2") ",\"fixed_dt\":{\"type\":\"number\"},\"max_substeps\":{\"type\":\"integer\"},\"iterations\":{\"type\":\"integer\"},\"sleep_threshold\":{\"type\":\"number\"},\"sleep_substeps\":{\"type\":\"integer\"},\"reset\":{\"type\":\"boolean\"}", NULL },
	{ "physics_layers_reset", "physics.layers.reset", TOOL_PASS, FALSE, TRUE,
	  "Replace the layer table with the default layers (or an empty table with empty true). Saves project.ryaml. Returns the same as physics_layers_get.",
	  "\"empty\":{\"type\":\"boolean\"}", NULL },
	{ "physics_layers_open", "physics.layers.open", TOOL_PASS, FALSE, FALSE,
	  "Open Project Settings on its Physics page (layer names, collide matrix, world settings) in the editor UI.",
	  "", NULL },
	{ "physasset_open", "physasset.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rphysasset in the physics asset (ragdoll) editor. Returns {path, panel}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "physasset_create", "physasset.create", TOOL_PASS, FALSE, FALSE,
	  "Create a .rphysasset (fails if it exists): empty, or with model (a skinned .glb) one part per bone generated from its skeleton (total_mass kg, default 70; radius_ratio of the bone length, default 0.2) and the model remembered as the preview. Returns {path, parts}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"},\"model\":{\"type\":\"string\"},\"total_mass\":{\"type\":\"number\"},\"radius_ratio\":{\"type\":\"number\"}", "[\"path\"]" },
	{ "physasset_get", "physasset.get", TOOL_PASS, TRUE, FALSE,
	  "A physics asset: {path, name, exclude_adjacent, total_mass, model, parts [{index, bone, shape, radius, half_height, half_extents, offset, rotation, mass, parent, joint {kind, position, rotation, twist [min,max], swing [y,z], friction, motor_max_torque, motor_frequency, motor_damping}}], exclusions (bone pairs), bones, free_bones (bones without a part), selected, simulating, load_error}. Angles are radians.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "physasset_set_model", "physasset.set_model", TOOL_PASS, FALSE, FALSE,
	  "Pick the preview model (a skinned .glb / .gltf) whose skeleton the parts sit on; kept in the asset's .meta sidecar. Returns the same as physasset_get.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"},\"model\":{\"type\":\"string\"}", "[\"path\",\"model\"]" },
	{ "physasset_add_part", "physasset.add_part", TOOL_PASS, FALSE, FALSE,
	  "Add a part on a bone that has none (sized along the bone when a preview model is set), with optional values. One undo step. Returns physasset_get plus index.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"},\"bone\":{\"type\":\"string\"},\"values\":{\"type\":\"object\",\"description\":\"shape (capsule, box, sphere), radius, half_height, half_extents [x,y,z], offset [x,y,z], rotation [x,y,z,w] or rotation_degrees [x,y,z], mass, joint (swing-twist, cone, hinge, point, fixed), joint_position, joint_rotation or joint_rotation_degrees, twist [min,max] or twist_degrees, swing [y,z] or swing_degrees, friction, motor_max_torque, motor_frequency, motor_damping, bone\"}", "[\"path\",\"bone\"]" },
	{ "physasset_remove_part", "physasset.remove_part", TOOL_PASS, FALSE, TRUE,
	  "Remove a part (index or bone name) and the exclusions naming its bone. One undo step. Returns the same as physasset_get.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"},\"part\":{\"description\":\"Part index or bone name\"}", "[\"path\",\"part\"]" },
	{ "physasset_set_part", "physasset.set_part", TOOL_PASS, FALSE, FALSE,
	  "Change a part (index or bone name) in one undo step; invalid values (non-positive mass or size, twist min > max) are refused. Returns the part.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"},\"part\":{\"description\":\"Part index or bone name\"},\"values\":{\"type\":\"object\",\"description\":\"shape (capsule, box, sphere), radius, half_height, half_extents [x,y,z], offset [x,y,z], rotation [x,y,z,w] or rotation_degrees [x,y,z], mass, joint (swing-twist, cone, hinge, point, fixed), joint_position, joint_rotation or joint_rotation_degrees, twist [min,max] or twist_degrees, swing [y,z] or swing_degrees, friction, motor_max_torque, motor_frequency, motor_damping, bone\"}", "[\"path\",\"part\",\"values\"]" },
	{ "physasset_generate", "physasset.generate", TOOL_PASS, FALSE, TRUE,
	  "Replace every part with ones generated from the preview model's skeleton (total_mass kg, default 70; radius_ratio, default 0.2). One undo step. Returns the same as physasset_get.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"},\"total_mass\":{\"type\":\"number\"},\"radius_ratio\":{\"type\":\"number\"}", "[\"path\"]" },
	{ "physasset_stabilize", "physasset.stabilize", TOOL_PASS, FALSE, FALSE,
	  "Even out masses along each chain (a child weighs 0.8-1.2x its parent, total kept). One undo step. Returns the same as physasset_get.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	{ "physasset_exclude", "physasset.exclude", TOOL_PASS, FALSE, FALSE,
	  "Stop two parts (bone names) colliding, or with remove true let them collide again. One undo step. Returns the same as physasset_get.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"},\"a\":{\"type\":\"string\"},\"b\":{\"type\":\"string\"},\"remove\":{\"type\":\"boolean\"}", "[\"path\",\"a\",\"b\"]" },
	{ "physasset_set", "physasset.set", TOOL_PASS, FALSE, FALSE,
	  "Set the asset's name and exclude_adjacent (jointed parts never collide). One undo step. Returns the same as physasset_get.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"},\"name\":{\"type\":\"string\"},\"exclude_adjacent\":{\"type\":\"boolean\"}", "[\"path\"]" },
	{ "physasset_select", "physasset.select", TOOL_PASS, FALSE, FALSE,
	  "Select a part (index or bone name) in the editor: the grid shows it and the preview draws its joint limits. Returns {selected, bone}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"},\"part\":{\"description\":\"Part index or bone name\"}", "[\"path\",\"part\"]" },
	{ "physasset_simulate", "physasset.simulate", TOOL_PASS, FALSE, FALSE,
	  "Drop the preview model as a passive ragdoll (project gravity) or stop: run (default true), reset (back to the bind pose first), advance (seconds stepped now). Returns {simulating, time, parts [{bone, position}]}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"},\"run\":{\"type\":\"boolean\"},\"reset\":{\"type\":\"boolean\"},\"advance\":{\"type\":\"number\"}", "[\"path\"]" },
	{ "physasset_save", "physasset.save", TOOL_PASS, FALSE, FALSE,
	  "Write a physics asset to its file. Returns {path}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rphysasset, absolute or relative to the project (opens its editor tab)\"}", "[\"path\"]" },
	/* 0.8.3: asset sources (virtual asset trees registered by game modules) */
	{ "source_list", "source.list", TOOL_PASS, TRUE, FALSE,
	  "The asset sources registered in the editor (by game modules): [{id, title, search}]. Sources hold assets that are not project files (e.g. models in game archives).",
	  "", NULL },
	{ "source_ls", "source.ls", TOOL_PASS, TRUE, FALSE,
	  "List one virtual folder of an asset source (\"\" or omitted = root): {entries: [{path, name, folder, type, size, description}]}; type is what the entry exports to (model, texture...).",
	  "\"source\":{\"type\":\"string\"},\"folder\":{\"type\":\"string\"}", "[\"source\"]" },
	{ "source_search", "source.search", TOOL_PASS, TRUE, FALSE,
	  "Find entries anywhere in an asset source by a case-insensitive name pattern (limit defaults to 200).",
	  "\"source\":{\"type\":\"string\"},\"pattern\":{\"type\":\"string\"},\"limit\":{\"type\":\"integer\"}",
	  "[\"source\",\"pattern\"]" },
	{ "source_export", "source.export", TOOL_PASS, FALSE, FALSE,
	  "Convert an asset source entry into real files (cached; the first export can take seconds) and return the main file; with dest also copy the files into that folder.",
	  "\"source\":{\"type\":\"string\"},\"path\":{\"type\":\"string\"},\"dest\":{\"type\":\"string\"}",
	  "[\"source\",\"path\"]" },
	{ "source_import", "source.import", TOOL_PASS, FALSE, FALSE,
	  "Import an asset source entry into the open project (assets/<source>/<folder>/); returns the project-relative asset path to use in nodes.",
	  "\"source\":{\"type\":\"string\"},\"path\":{\"type\":\"string\"}", "[\"source\",\"path\"]" },
	{ "source_place", "source.place", TOOL_PASS, FALSE, FALSE,
	  "Import an asset source entry and place it in the level at the camera target (model: mesh node, texture: sprite), selected and undoable; returns {asset, node, name}.",
	  "\"source\":{\"type\":\"string\"},\"path\":{\"type\":\"string\"}", "[\"source\",\"path\"]" },
	/* m67e-generated: begin */
	/* 0.9.0 M6/M7 nav: navigation methods */
	{ "nav_get", "nav.get", TOOL_PASS, TRUE, FALSE,
	  "The level's navigation: the navigation: block refs (settings .rnav, baked data, bake_on_load), the LrgNavBake settings (agent, voxel, regions, sources, output), area types with their boxes, off-mesh links, the baked mesh summary, overlay flags and the selection.",
	  "", NULL },
	{ "nav_set", "nav.set", TOOL_PASS, FALSE, FALSE,
	  "Change bake settings or the navigation: block in one undo step: {key, value} or {values: {key: value}}. Keys: name, agent_radius, agent_height, max_slope, max_step, max_drop, cell_size, cell_height, min_region_area, corner_margin, include_meshes, include_colliders, static_only, layer_mask, include_tags, exclude_tags, physics_layers, bounds ({min,max} or null), output, settings (an existing .rnav to load), data, bake_on_load. - and _ are the same. Returns nav_get.",
	  "\"key\":{\"type\":\"string\"}" "," "\"value\":{}" "," "\"values\":{\"type\":\"object\"}", NULL },
	{ "nav_new", "nav.new", TOOL_PASS, FALSE, FALSE,
	  "Write a default .rnav (default <level-stem>.rnav next to the level) and make it the level's navigation settings. Returns nav_get.",
	  MAT_PATH_ARG, NULL },
	{ "nav_bake", "nav.bake", TOOL_PASS, FALSE, FALSE,
	  "Bake the level's navigation mesh with the current settings (save defaults to true when the level has a file: writes the .rnavmesh and sets data:). async: start in the background and return {started}.",
	  "\"async\":{\"type\":\"boolean\"}" "," "\"save\":{\"type\":\"boolean\"}", NULL },
	{ "nav_cancel", "nav.cancel", TOOL_PASS, FALSE, FALSE,
	  "Cancel a running async bake.",
	  "", NULL },
	{ "nav_save", "nav.save", TOOL_PASS, FALSE, FALSE,
	  "Write the .rnav settings and the baked .rnavmesh (output, else <level-stem>.rnavmesh) and set the settings/data refs in one undo step. Returns nav_get.",
	  "", NULL },
	{ "nav_clear", "nav.clear", TOOL_PASS, FALSE, TRUE,
	  "Drop the baked mesh and the data: ref (undoable).",
	  "", NULL },
	{ "nav_area_add", "nav.area.add", TOOL_PASS, FALSE, FALSE,
	  "Add an area type (name, tag (auto when omitted), cost multiplier, default 1). Returns {index}.",
	  "\"name\":{\"type\":\"string\"}" "," "\"tag\":{\"type\":\"integer\"}" "," "\"cost\":{\"type\":\"number\"}", "[\"name\"]" },
	{ "nav_area_remove", "nav.area.remove", TOOL_PASS, FALSE, TRUE,
	  "Remove an area type (index or name) and its boxes; links naming it lose their area.",
	  "\"area\":{}", "[\"area\"]" },
	{ "nav_area_set", "nav.area.set", TOOL_PASS, FALSE, FALSE,
	  "Change an area type: name, tag, cost.",
	  "\"area\":{}" "," "\"name\":{\"type\":\"string\"}" "," "\"tag\":{\"type\":\"integer\"}" "," "\"cost\":{\"type\":\"number\"}", "[\"area\"]" },
	{ "nav_area_box_add", "nav.area.box.add", TOOL_PASS, FALSE, FALSE,
	  "Add a box volume [min, max] (world [x,y,z]) that marks polygons inside it with the area.",
	  "\"area\":{}" "," "\"min\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"max\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}", "[\"area\",\"min\",\"max\"]" },
	{ "nav_area_box_remove", "nav.area.box.remove", TOOL_PASS, FALSE, TRUE,
	  "Remove box index box of an area.",
	  "\"area\":{}" "," "\"box\":{\"type\":\"integer\"}", "[\"area\",\"box\"]" },
	{ "nav_area_box_set", "nav.area.box.set", TOOL_PASS, FALSE, FALSE,
	  "Move or resize box index box of an area: min, max [x,y,z].",
	  "\"area\":{}" "," "\"box\":{\"type\":\"integer\"}" "," "\"min\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"max\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}", "[\"area\",\"box\"]" },
	{ "nav_link_add", "nav.link.add", TOOL_PASS, FALSE, FALSE,
	  "Add an off-mesh link from start to end ([x,y,z]); bidirectional (default true), cost (default 0), area name.",
	  "\"start\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"end\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"bidirectional\":{\"type\":\"boolean\"}" "," "\"cost\":{\"type\":\"number\"}" "," "\"area\":{\"type\":\"string\"}", "[\"start\",\"end\"]" },
	{ "nav_link_remove", "nav.link.remove", TOOL_PASS, FALSE, TRUE,
	  "Remove the off-mesh link at index.",
	  "\"index\":{\"type\":\"integer\"}", "[\"index\"]" },
	{ "nav_link_set", "nav.link.set", TOOL_PASS, FALSE, FALSE,
	  "Change the off-mesh link at index: start, end, bidirectional, cost, area (a name, or null to clear).",
	  "\"index\":{\"type\":\"integer\"}" "," "\"start\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"end\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"bidirectional\":{\"type\":\"boolean\"}" "," "\"cost\":{\"type\":\"number\"}" "," "\"area\":{}", "[\"index\"]" },
	{ "nav_select", "nav.select", TOOL_PASS, FALSE, FALSE,
	  "Select an area, area box or link for the viewport handles (-1 clears). Not undoable.",
	  "\"area\":{}" "," "\"box\":{\"type\":\"integer\"}" "," "\"link\":{\"type\":\"integer\"}", NULL },
	{ "nav_overlay", "nav.overlay", TOOL_PASS, FALSE, FALSE,
	  "Navigation overlay flags in the viewport: flags replaces, on/off toggle. Nicks: polygons, polygon-edges, boundaries, portals, links, areas, agents, paths, velocities, orca, neighbours, handles, all, default. No arguments reads them.",
	  "\"flags\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}" "," "\"on\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}" "," "\"off\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}", NULL },
	{ "nav_agents", "nav.agents", TOOL_PASS, TRUE, FALSE,
	  "While playing: the play world's crowd agents (state idle/moving/on-link/arrived/failed, position, velocity, remaining distance, destination, path corners), the crowd step time and the debug agent.",
	  "", NULL },
	{ "nav_debug_agent", "nav.debug_agent", TOOL_PASS, FALSE, FALSE,
	  "Pick the crowd's debug agent (its path and ORCA are drawn) by index, node guid or node path; clear: true clears.",
	  "\"index\":{\"type\":\"integer\"}" "," "\"guid\":{\"type\":\"string\"}" "," NODE_ARG "," "\"clear\":{\"type\":\"boolean\"}", NULL },
	{ "nav_show", "nav.show", TOOL_PASS, FALSE, FALSE,
	  "Show and raise the Navigation panel.",
	  "", NULL },
	/* 0.9.0 M6/M7 bt: behaviour tree methods */
	{ "bt_open", "bt.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rbt in the behaviour tree editor.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "bt_create", "bt.create", TOOL_PASS, FALSE, FALSE,
	  "Write a starter behaviour tree (a selector root) and open it; fails if the file exists.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "bt_get", "bt.get", TOOL_PASS, TRUE, FALSE,
	  "A behaviour tree: nodes (id, type, kind composite/decorator/leaf/subtree, parent, index, props, params, graph position), the blackboard schema, subtrees, the shown root (\"\" = main) and the selection.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "bt_palette", "bt.palette", TOOL_PASS, TRUE, FALSE,
	  "The node palette: built-in and registered node types with their kind, plus the registered action and condition bindings.",
	  "", NULL },
	{ "bt_add_node", "bt.add_node", TOOL_PASS, FALSE, FALSE,
	  "Add a node of type under parent (an id; omitted = the new root of an empty tree) at index (-1 appends) with optional id, name, props, params and graph position.",
	  MAT_PATH_ARG "," "\"type\":{\"type\":\"string\"}" "," "\"parent\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}" "," "\"id\":{\"type\":\"string\"}" "," "\"name\":{\"type\":\"string\"}" "," "\"props\":{\"type\":\"object\"}" "," "\"params\":{\"type\":\"object\"}" "," "\"x\":{\"type\":\"number\"}" "," "\"y\":{\"type\":\"number\"}", "[\"path\",\"type\"]" },
	{ "bt_remove_node", "bt.remove_node", TOOL_PASS, FALSE, TRUE,
	  "Remove a node and the subtree under it.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}", "[\"path\",\"id\"]" },
	{ "bt_move_node", "bt.move_node", TOOL_PASS, FALSE, FALSE,
	  "Re-parent or reorder a node: new parent id and index.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}" "," "\"parent\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}", "[\"path\",\"id\",\"parent\"]" },
	{ "bt_set_node", "bt.set_node", TOOL_PASS, FALSE, FALSE,
	  "Change a node: new_id, name (null clears), type, props / params ({key: value}, null removes a key).",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}" "," "\"new_id\":{\"type\":\"string\"}" "," "\"name\":{}" "," "\"type\":{\"type\":\"string\"}" "," "\"props\":{\"type\":\"object\"}" "," "\"params\":{\"type\":\"object\"}", "[\"path\",\"id\"]" },
	{ "bt_set_position", "bt.set_position", TOOL_PASS, FALSE, FALSE,
	  "Move a node in the graph (kept in the file's editor: positions block).",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}" "," "\"x\":{\"type\":\"number\"}" "," "\"y\":{\"type\":\"number\"}", "[\"path\",\"id\",\"x\",\"y\"]" },
	{ "bt_layout", "bt.layout", TOOL_PASS, FALSE, FALSE,
	  "Auto-layout the tree; positions are saved in the editor: block.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "bt_select", "bt.select", TOOL_PASS, FALSE, FALSE,
	  "Select a node (null clears).",
	  MAT_PATH_ARG "," "\"id\":{}", "[\"path\"]" },
	{ "bt_show", "bt.show", TOOL_PASS, FALSE, FALSE,
	  "Show an inline subtree's root in the graph (null: the main root).",
	  MAT_PATH_ARG "," "\"subtree\":{}", "[\"path\"]" },
	{ "bt_add_key", "bt.add_key", TOOL_PASS, FALSE, FALSE,
	  "Add a blackboard schema key: type int, float, bool, string or object, optional default.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"type\":{\"type\":\"string\"}" "," "\"default\":{}", "[\"path\",\"name\",\"type\"]" },
	{ "bt_remove_key", "bt.remove_key", TOOL_PASS, FALSE, TRUE,
	  "Remove a blackboard schema key.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"path\",\"name\"]" },
	{ "bt_set_subtree", "bt.set_subtree", TOOL_PASS, FALSE, FALSE,
	  "Define a subtree: with file a file subtree, else an inline one (an empty selector root).",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"file\":{\"type\":\"string\"}", "[\"path\",\"name\"]" },
	{ "bt_remove_subtree", "bt.remove_subtree", TOOL_PASS, FALSE, TRUE,
	  "Remove a subtree definition.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"path\",\"name\"]" },
	{ "bt_open_subtree", "bt.open_subtree", TOOL_PASS, FALSE, FALSE,
	  "Open the subtree a subtree node refers to: a file subtree opens in its own tab, an inline one is shown.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}", "[\"path\",\"id\"]" },
	{ "bt_validate", "bt.validate", TOOL_PASS, TRUE, FALSE,
	  "Validate the tree (types, bindings, subtrees, schema); issues name node ids.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "bt_save", "bt.save", TOOL_PASS, FALSE, FALSE,
	  "Save the .rbt.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "bt_live", "bt.live", TOOL_PASS, TRUE, FALSE,
	  "While playing: the runner of the selected entity's LrgAiComponent for this tree: per-node status, the active path and tick counts.",
	  MAT_PATH_ARG, "[\"path\"]" },
	/* 0.9.0 M6/M7 fsm: state machine methods */
	{ "fsm_open", "fsm.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rfsm in the state machine editor.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "fsm_create", "fsm.create", TOOL_PASS, FALSE, FALSE,
	  "Write a starter state machine (an idle state) and open it; fails if the file exists.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "fsm_get", "fsm.get", TOOL_PASS, TRUE, FALSE,
	  "A state machine as shown (machine: a state path whose sub-machine to list, default the shown one): states with enter/update/exit actions, transitions with event/after/when/do, blackboard schema, selection.",
	  MAT_PATH_ARG "," "\"machine\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "fsm_enter", "fsm.enter", TOOL_PASS, FALSE, FALSE,
	  "Show a state's sub-machine (\"\" = the top level).",
	  MAT_PATH_ARG "," "\"state\":{\"type\":\"string\"}", "[\"path\",\"state\"]" },
	{ "fsm_up", "fsm.up", TOOL_PASS, FALSE, FALSE,
	  "Show the parent machine (the breadcrumb's previous step).",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "fsm_add_state", "fsm.add_state", TOOL_PASS, FALSE, FALSE,
	  "Add a state under parent (a state path, \"\" = top level) at an optional graph position.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"parent\":{\"type\":\"string\"}" "," "\"x\":{\"type\":\"number\"}" "," "\"y\":{\"type\":\"number\"}", "[\"path\",\"name\"]" },
	{ "fsm_remove_state", "fsm.remove_state", TOOL_PASS, FALSE, TRUE,
	  "Remove a state; transitions targeting it go too.",
	  MAT_PATH_ARG "," "\"state\":{\"type\":\"string\"}", "[\"path\",\"state\"]" },
	{ "fsm_rename_state", "fsm.rename_state", TOOL_PASS, FALSE, FALSE,
	  "Rename a state; to: and initial: references follow.",
	  MAT_PATH_ARG "," "\"state\":{\"type\":\"string\"}" "," "\"name\":{\"type\":\"string\"}", "[\"path\",\"state\",\"name\"]" },
	{ "fsm_set_initial", "fsm.set_initial", TOOL_PASS, FALSE, FALSE,
	  "Make a state the initial state of its machine.",
	  MAT_PATH_ARG "," "\"state\":{\"type\":\"string\"}", "[\"path\",\"state\"]" },
	{ "fsm_add_transition", "fsm.add_transition", TOOL_PASS, FALSE, FALSE,
	  "Add a transition from a state (\"\" = any state) to a state, fired by event and/or after seconds, guarded by when conditions, running do actions.",
	  MAT_PATH_ARG "," "\"from\":{\"type\":\"string\"}" "," "\"to\":{\"type\":\"string\"}" "," "\"event\":{\"type\":\"string\"}" "," "\"after\":{\"type\":\"number\"}" "," "\"when\":{\"type\":\"array\"}" "," "\"do\":{\"type\":\"array\"}", "[\"path\",\"from\",\"to\"]" },
	{ "fsm_set_transition", "fsm.set_transition", TOOL_PASS, FALSE, FALSE,
	  "Change transition index of from: to, event (null clears), after (null clears), when, do.",
	  MAT_PATH_ARG "," "\"from\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}" "," "\"to\":{\"type\":\"string\"}" "," "\"event\":{}" "," "\"after\":{}" "," "\"when\":{\"type\":\"array\"}" "," "\"do\":{\"type\":\"array\"}", "[\"path\",\"from\",\"index\"]" },
	{ "fsm_remove_transition", "fsm.remove_transition", TOOL_PASS, FALSE, TRUE,
	  "Remove transition index of from.",
	  MAT_PATH_ARG "," "\"from\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}", "[\"path\",\"from\",\"index\"]" },
	{ "fsm_set_actions", "fsm.set_actions", TOOL_PASS, FALSE, FALSE,
	  "Replace a state's enter, update or exit action list.",
	  MAT_PATH_ARG "," "\"state\":{\"type\":\"string\"}" "," "\"phase\":{\"type\":\"string\"}" "," "\"actions\":{\"type\":\"array\"}", "[\"path\",\"state\",\"phase\",\"actions\"]" },
	{ "fsm_set_position", "fsm.set_position", TOOL_PASS, FALSE, FALSE,
	  "Move a state in the graph.",
	  MAT_PATH_ARG "," "\"state\":{\"type\":\"string\"}" "," "\"x\":{\"type\":\"number\"}" "," "\"y\":{\"type\":\"number\"}", "[\"path\",\"state\",\"x\",\"y\"]" },
	{ "fsm_select", "fsm.select", TOOL_PASS, FALSE, FALSE,
	  "Select a state ({state}) or a transition ({from, index}).",
	  MAT_PATH_ARG "," "\"state\":{\"type\":\"string\"}" "," "\"from\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}", "[\"path\"]" },
	{ "fsm_add_key", "fsm.add_key", TOOL_PASS, FALSE, FALSE,
	  "Add a blackboard schema key (int, float, bool, string, object).",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"type\":{\"type\":\"string\"}" "," "\"default\":{}", "[\"path\",\"name\",\"type\"]" },
	{ "fsm_remove_key", "fsm.remove_key", TOOL_PASS, FALSE, TRUE,
	  "Remove a blackboard schema key.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"path\",\"name\"]" },
	{ "fsm_validate", "fsm.validate", TOOL_PASS, TRUE, FALSE,
	  "Validate the machine: states, initial names, transition targets, bindings.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "fsm_save", "fsm.save", TOOL_PASS, FALSE, FALSE,
	  "Save the .rfsm.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "fsm_live", "fsm.live", TOOL_PASS, TRUE, FALSE,
	  "While playing: the selected entity's running machine for this file: active states with times, the last transition, queued events and transition fire counts.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "fsm_send_event", "fsm.send_event", TOOL_PASS, FALSE, FALSE,
	  "Queue an event on the attached live machine.",
	  MAT_PATH_ARG "," "\"event\":{\"type\":\"string\"}", "[\"path\",\"event\"]" },
	/* 0.9.0 M6/M7 ai: ai debug methods */
	{ "ai_show", "ai.show", TOOL_PASS, FALSE, FALSE,
	  "Show and raise the AI panel.",
	  "", NULL },
	{ "ai_entities", "ai.entities", TOOL_PASS, TRUE, FALSE,
	  "While playing: entities with an LrgAiComponent, their tree/machine, current node/state and blackboard key count.",
	  "", NULL },
	{ "ai_select", "ai.select", TOOL_PASS, FALSE, FALSE,
	  "Select an entity in the AI panel by id or name (null follows the editor selection again).",
	  "\"entity\":{}", NULL },
	{ "ai_state", "ai.state", TOOL_PASS, TRUE, FALSE,
	  "An entity's AI debug state (YAML text of lrg_ai_component_dup_debug_state) and its live blackboard.",
	  "\"entity\":{\"type\":\"string\"}", NULL },
	{ "ai_set_key", "ai.set_key", TOOL_PASS, FALSE, FALSE,
	  "Set a live blackboard key (type int, float, bool or string; default the key's current type, else from the JSON value).",
	  "\"entity\":{\"type\":\"string\"}" "," "\"key\":{\"type\":\"string\"}" "," "\"value\":{}" "," "\"type\":{\"type\":\"string\"}", "[\"key\",\"value\"]" },
	{ "ai_send_event", "ai.send_event", TOOL_PASS, FALSE, FALSE,
	  "Send an event to an entity's state machine.",
	  "\"entity\":{\"type\":\"string\"}" "," "\"event\":{\"type\":\"string\"}", "[\"event\"]" },
	{ "ai_brains", "ai.brains", TOOL_PASS, TRUE, FALSE,
	  "The watched LLM decision brains (LrgDecisionBrain): counters, token totals, latency and per-topic state.",
	  "", NULL },
	{ "ai_topic", "ai.topic", TOOL_PASS, TRUE, FALSE,
	  "One brain topic: its state (YAML text) and the last request JSON.",
	  "\"brain\":{\"type\":\"string\"}" "," "\"topic\":{\"type\":\"string\"}", "[\"brain\",\"topic\"]" },
	{ "ai_log", "ai.log", TOOL_PASS, TRUE, FALSE,
	  "The decision log (asked / answered / failed), newest last; limit default 50.",
	  "\"brain\":{\"type\":\"string\"}" "," "\"limit\":{\"type\":\"integer\"}", NULL },
	/* 0.9.0 M6/M7 particles: particle effect methods */
	{ "particles_open", "particles.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rparticles in the particle editor.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "particles_create", "particles.create", TOOL_PASS, FALSE, FALSE,
	  "Write a new effect: template default (one emitter: spawn-rate, shape, velocity, lifetime, color-over-life) or empty; opens it. Refuses an existing file.",
	  MAT_PATH_ARG "," "\"template\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "particles_get", "particles.get", TOOL_PASS, TRUE, FALSE,
	  "An effect: asset settings, emitters with their renderer block and module stack (values in file syntax), unknown keys, the selection.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "particles_kinds", "particles.kinds", TOOL_PASS, TRUE, FALSE,
	  "The module kinds in stage order (lrg_particle_module_list_kinds).",
	  "", NULL },
	{ "particles_set", "particles.set", TOOL_PASS, FALSE, FALSE,
	  "Set one key in file syntax: an asset key (no emitter), an emitter key (emitter), a renderer key (emitter + renderer: true) or a module key (emitter + module). null resets it.",
	  MAT_PATH_ARG "," "\"key\":{\"type\":\"string\"}" "," "\"value\":{}" "," "\"emitter\":{}" "," "\"module\":{\"type\":\"integer\"}" "," "\"renderer\":{\"type\":\"boolean\"}", "[\"path\",\"key\",\"value\"]" },
	{ "particles_add_emitter", "particles.add_emitter", TOOL_PASS, FALSE, FALSE,
	  "Add an emitter (name default \"emitter\", numbered when taken) at index.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}", "[\"path\"]" },
	{ "particles_remove_emitter", "particles.remove_emitter", TOOL_PASS, FALSE, TRUE,
	  "Remove an emitter.",
	  MAT_PATH_ARG "," "\"emitter\":{}", "[\"path\",\"emitter\"]" },
	{ "particles_move_emitter", "particles.move_emitter", TOOL_PASS, FALSE, FALSE,
	  "Reorder emitters.",
	  MAT_PATH_ARG "," "\"from\":{\"type\":\"integer\"}" "," "\"to\":{\"type\":\"integer\"}", "[\"path\",\"from\",\"to\"]" },
	{ "particles_duplicate_emitter", "particles.duplicate_emitter", TOOL_PASS, FALSE, FALSE,
	  "Duplicate an emitter.",
	  MAT_PATH_ARG "," "\"emitter\":{}", "[\"path\",\"emitter\"]" },
	{ "particles_add_module", "particles.add_module", TOOL_PASS, FALSE, FALSE,
	  "Add a module of kind (see particles_kinds) to an emitter's stack at index (-1 appends).",
	  MAT_PATH_ARG "," "\"emitter\":{}" "," "\"kind\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}", "[\"path\",\"emitter\",\"kind\"]" },
	{ "particles_remove_module", "particles.remove_module", TOOL_PASS, FALSE, TRUE,
	  "Remove a module from an emitter.",
	  MAT_PATH_ARG "," "\"emitter\":{}" "," "\"module\":{\"type\":\"integer\"}", "[\"path\",\"emitter\",\"module\"]" },
	{ "particles_move_module", "particles.move_module", TOOL_PASS, FALSE, FALSE,
	  "Reorder an emitter's modules.",
	  MAT_PATH_ARG "," "\"emitter\":{}" "," "\"from\":{\"type\":\"integer\"}" "," "\"to\":{\"type\":\"integer\"}", "[\"path\",\"emitter\",\"from\",\"to\"]" },
	{ "particles_select", "particles.select", TOOL_PASS, FALSE, FALSE,
	  "Select an emitter and module (-1 none) for the property grid.",
	  MAT_PATH_ARG "," "\"emitter\":{}" "," "\"module\":{\"type\":\"integer\"}", "[\"path\",\"emitter\"]" },
	{ "particles_solo", "particles.solo", TOOL_PASS, FALSE, FALSE,
	  "Preview only that emitter (and its sub-emitter targets); null clears. Not saved.",
	  MAT_PATH_ARG "," "\"emitter\":{}", "[\"path\",\"emitter\"]" },
	{ "particles_play", "particles.play", TOOL_PASS, FALSE, FALSE,
	  "Play or pause the preview.",
	  MAT_PATH_ARG "," "\"playing\":{\"type\":\"boolean\"}", "[\"path\",\"playing\"]" },
	{ "particles_restart", "particles.restart", TOOL_PASS, FALSE, FALSE,
	  "Restart the preview from time 0.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "particles_seek", "particles.seek", TOOL_PASS, FALSE, FALSE,
	  "Seek the preview to time seconds (deterministic: restart and fixed 1/60 steps).",
	  MAT_PATH_ARG "," "\"time\":{\"type\":\"number\"}", "[\"path\",\"time\"]" },
	{ "particles_preview", "particles.preview", TOOL_PASS, FALSE, FALSE,
	  "Preview settings: speed (0.05..4), seed (null = the asset's), ground plane, background colour, GPU simulation.",
	  MAT_PATH_ARG "," "\"speed\":{\"type\":\"number\"}" "," "\"seed\":{}" "," "\"ground\":{\"type\":\"boolean\"}" "," "\"background\":{\"type\":\"string\"}" "," "\"gpu\":{\"type\":\"boolean\"}", "[\"path\"]" },
	{ "particles_stats", "particles.stats", TOOL_PASS, TRUE, FALSE,
	  "Preview statistics: active particle counts and bounds per emitter, GPU capability.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "particles_save", "particles.save", TOOL_PASS, FALSE, FALSE,
	  "Save the .rparticles.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "particles_render", "particles.render", TOOL_PASS, FALSE, FALSE,
	  "Render the preview to a PNG file (size default 512).",
	  MAT_PATH_ARG "," "\"file\":{\"type\":\"string\"}" "," "\"size\":{\"type\":\"integer\"}", "[\"path\",\"file\"]" },
	/* 0.9.0 M6/M7 weather: weather methods */
	{ "weather_open", "weather.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rweather in the weather editor.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "weather_create", "weather.create", TOOL_PASS, FALSE, FALSE,
	  "Write a new weather asset: template default (clear and storm presets, a transition) or empty; opens it.",
	  MAT_PATH_ARG "," "\"template\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "weather_get", "weather.get", TOOL_PASS, TRUE, FALSE,
	  "A weather asset: presets with their layers (kind, intensity, params in file syntax), transitions, selection.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "weather_kinds", "weather.kinds", TOOL_PASS, TRUE, FALSE,
	  "The layer kinds and their parameters (lrg_weather_asset_list_kind_params); kind narrows to one.",
	  "\"kind\":{\"type\":\"string\"}", NULL },
	{ "weather_set", "weather.set", TOOL_PASS, FALSE, FALSE,
	  "Set an asset key: name, default-preset or default-transition.",
	  MAT_PATH_ARG "," "\"key\":{\"type\":\"string\"}" "," "\"value\":{}", "[\"path\",\"key\",\"value\"]" },
	{ "weather_add_preset", "weather.add_preset", TOOL_PASS, FALSE, FALSE,
	  "Add a preset.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}" "," "\"name\":{\"type\":\"string\"}", "[\"path\",\"id\"]" },
	{ "weather_remove_preset", "weather.remove_preset", TOOL_PASS, FALSE, TRUE,
	  "Remove a preset.",
	  MAT_PATH_ARG "," "\"preset\":{}", "[\"path\",\"preset\"]" },
	{ "weather_set_preset", "weather.set_preset", TOOL_PASS, FALSE, FALSE,
	  "Change a preset: name, ambient_color (\"#rrggbb\"), ambient_brightness.",
	  MAT_PATH_ARG "," "\"preset\":{}" "," "\"name\":{\"type\":\"string\"}" "," "\"ambient_color\":{\"type\":\"string\"}" "," "\"ambient_brightness\":{\"type\":\"number\"}", "[\"path\",\"preset\"]" },
	{ "weather_add_layer", "weather.add_layer", TOOL_PASS, FALSE, FALSE,
	  "Add a layer of kind (see weather_kinds) to a preset.",
	  MAT_PATH_ARG "," "\"preset\":{}" "," "\"kind\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}", "[\"path\",\"preset\",\"kind\"]" },
	{ "weather_remove_layer", "weather.remove_layer", TOOL_PASS, FALSE, TRUE,
	  "Remove a layer from a preset.",
	  MAT_PATH_ARG "," "\"preset\":{}" "," "\"layer\":{}", "[\"path\",\"preset\",\"layer\"]" },
	{ "weather_move_layer", "weather.move_layer", TOOL_PASS, FALSE, FALSE,
	  "Reorder a preset's layers.",
	  MAT_PATH_ARG "," "\"preset\":{}" "," "\"from\":{\"type\":\"integer\"}" "," "\"to\":{\"type\":\"integer\"}", "[\"path\",\"preset\",\"from\",\"to\"]" },
	{ "weather_set_layer", "weather.set_layer", TOOL_PASS, FALSE, FALSE,
	  "Change a layer's intensity or enabled flag.",
	  MAT_PATH_ARG "," "\"preset\":{}" "," "\"layer\":{}" "," "\"intensity\":{\"type\":\"number\"}" "," "\"enabled\":{\"type\":\"boolean\"}", "[\"path\",\"preset\",\"layer\"]" },
	{ "weather_set_param", "weather.set_param", TOOL_PASS, FALSE, FALSE,
	  "Set a layer parameter in file syntax (null unsets).",
	  MAT_PATH_ARG "," "\"preset\":{}" "," "\"layer\":{}" "," "\"name\":{\"type\":\"string\"}" "," "\"value\":{}", "[\"path\",\"preset\",\"layer\",\"name\",\"value\"]" },
	{ "weather_set_transition", "weather.set_transition", TOOL_PASS, FALSE, FALSE,
	  "Set the crossfade duration between two presets.",
	  MAT_PATH_ARG "," "\"from\":{\"type\":\"string\"}" "," "\"to\":{\"type\":\"string\"}" "," "\"duration\":{\"type\":\"number\"}", "[\"path\",\"from\",\"to\",\"duration\"]" },
	{ "weather_remove_transition", "weather.remove_transition", TOOL_PASS, FALSE, TRUE,
	  "Remove a transition rule.",
	  MAT_PATH_ARG "," "\"from\":{\"type\":\"string\"}" "," "\"to\":{\"type\":\"string\"}", "[\"path\",\"from\",\"to\"]" },
	{ "weather_select", "weather.select", TOOL_PASS, FALSE, FALSE,
	  "Select a preset and layer.",
	  MAT_PATH_ARG "," "\"preset\":{}" "," "\"layer\":{}", "[\"path\",\"preset\"]" },
	{ "weather_preview", "weather.preview", TOOL_PASS, FALSE, FALSE,
	  "Preview: switch to preset instantly (\"none\" clears), crossfade to transition_to with the resolved duration (\"none\" clears), and/or advance seconds.",
	  MAT_PATH_ARG "," "\"preset\":{}" "," "\"transition_to\":{\"type\":\"string\"}" "," "\"advance\":{\"type\":\"number\"}", "[\"path\"]" },
	{ "weather_save", "weather.save", TOOL_PASS, FALSE, FALSE,
	  "Save the .rweather.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "weather_render", "weather.render", TOOL_PASS, FALSE, FALSE,
	  "Render the preview scene to a PNG file (width 640, height 360).",
	  MAT_PATH_ARG "," "\"file\":{\"type\":\"string\"}" "," "\"width\":{\"type\":\"integer\"}" "," "\"height\":{\"type\":\"integer\"}", "[\"path\",\"file\"]" },
	/* 0.9.0 M6/M7 terrain: terrain methods */
	{ "terrain_get", "terrain.get", TOOL_PASS, TRUE, FALSE,
	  "A terrain node: asset path and grid, height range, paint layers, foliage layers and the panel brush.",
	  NODE_ARG, NULL },
	{ "terrain_brush", "terrain.brush", TOOL_PASS, FALSE, FALSE,
	  "Read or change the panel brush (not undoable): tool, radius, strength, falloff, target_height, sample_target, noise_scale, seed, layer (surface layer painted), foliage_layer.",
	  "\"tool\":{\"type\":\"string\"}" "," "\"radius\":{\"type\":\"number\"}" "," "\"strength\":{\"type\":\"number\"}" "," "\"falloff\":{\"type\":\"string\"}" "," "\"target_height\":{\"type\":\"number\"}" "," "\"sample_target\":{\"type\":\"boolean\"}" "," "\"noise_scale\":{\"type\":\"number\"}" "," "\"seed\":{\"type\":\"integer\"}" "," "\"layer\":{\"type\":\"integer\"}" "," "\"foliage_layer\":{\"type\":\"integer\"}", NULL },
	{ "terrain_stroke", "terrain.stroke", TOOL_PASS, FALSE, FALSE,
	  "A scripted brush stroke along points [[x,z],...] (world x,z dropped onto the terrain, or local with local: true; off-terrain points are skipped) as ONE undo step \"Terrain: <Op> stroke\". tool defaults to the picked one (not select); amount per dab (1); invert = Ctrl (raise/lower, hole/fill, paint/erase), smooth = Shift; any brush field overrides for this stroke.",
	  NODE_ARG "," "\"points\":{\"type\":\"array\"}" "," "\"local\":{\"type\":\"boolean\"}" "," "\"tool\":{\"type\":\"string\"}" "," "\"amount\":{\"type\":\"number\"}" "," "\"invert\":{\"type\":\"boolean\"}" "," "\"smooth\":{\"type\":\"boolean\"}" "," "\"radius\":{\"type\":\"number\"}" "," "\"strength\":{\"type\":\"number\"}" "," "\"falloff\":{\"type\":\"string\"}" "," "\"target_height\":{\"type\":\"number\"}" "," "\"noise_scale\":{\"type\":\"number\"}" "," "\"seed\":{\"type\":\"integer\"}" "," "\"layer\":{\"type\":\"integer\"}" "," "\"foliage_layer\":{\"type\":\"integer\"}", "[\"points\"]" },
	{ "terrain_sample", "terrain.sample", TOOL_PASS, TRUE, FALSE,
	  "Sample the terrain at x, z: height, normal, layer weights, hole, foliage densities.",
	  NODE_ARG "," "\"x\":{\"type\":\"number\"}" "," "\"z\":{\"type\":\"number\"}" "," "\"local\":{\"type\":\"boolean\"}", "[\"x\",\"z\"]" },
	{ "terrain_add_layer", "terrain.add_layer", TOOL_PASS, FALSE, FALSE,
	  "Add a paint layer (name, texture, material, tiling, color [r,g,b(,a)]).",
	  NODE_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"texture\":{\"type\":\"string\"}" "," "\"material\":{\"type\":\"string\"}" "," "\"tiling\":{\"type\":\"number\"}" "," "\"color\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}", NULL },
	{ "terrain_remove_layer", "terrain.remove_layer", TOOL_PASS, FALSE, TRUE,
	  "Remove a paint layer (undo restores its weights).",
	  NODE_ARG "," "\"index\":{\"type\":\"integer\"}", "[\"index\"]" },
	{ "terrain_set_layer", "terrain.set_layer", TOOL_PASS, FALSE, FALSE,
	  "Change a paint layer.",
	  NODE_ARG "," "\"index\":{\"type\":\"integer\"}" "," "\"name\":{\"type\":\"string\"}" "," "\"texture\":{\"type\":\"string\"}" "," "\"material\":{\"type\":\"string\"}" "," "\"tiling\":{\"type\":\"number\"}" "," "\"color\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}", "[\"index\"]" },
	{ "terrain_add_foliage", "terrain.add_foliage", TOOL_PASS, FALSE, FALSE,
	  "Add a foliage layer: kind mesh (default), billboard or grass, plus any set_foliage field.",
	  NODE_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"kind\":{\"type\":\"string\"}" "," "\"mesh\":{\"type\":\"string\"}" "," "\"lod_mesh\":{\"type\":\"string\"}" "," "\"lod_distance\":{\"type\":\"number\"}" "," "\"texture\":{\"type\":\"string\"}" "," "\"color\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"density\":{\"type\":\"number\"}" "," "\"scale\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"slope\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"height\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"align\":{}" "," "\"size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"fade\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"seed\":{\"type\":\"integer\"}", NULL },
	{ "terrain_remove_foliage", "terrain.remove_foliage", TOOL_PASS, FALSE, TRUE,
	  "Remove a foliage layer.",
	  NODE_ARG "," "\"index\":{\"type\":\"integer\"}", "[\"index\"]" },
	{ "terrain_set_foliage", "terrain.set_foliage", TOOL_PASS, FALSE, FALSE,
	  "Change a foliage layer's rules: meshes, LOD distance, texture, colour, density, scale/slope (degrees)/height ranges, align, size, fade distances, seed.",
	  NODE_ARG "," "\"index\":{\"type\":\"integer\"}" "," "\"mesh\":{\"type\":\"string\"}" "," "\"lod_mesh\":{\"type\":\"string\"}" "," "\"lod_distance\":{\"type\":\"number\"}" "," "\"texture\":{\"type\":\"string\"}" "," "\"color\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"density\":{\"type\":\"number\"}" "," "\"scale\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"slope\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"height\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"align\":{}" "," "\"size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"fade\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"seed\":{\"type\":\"integer\"}", "[\"index\"]" },
	{ "terrain_rebake", "terrain.rebake", TOOL_PASS, FALSE, FALSE,
	  "Re-scatter foliage and drop chunk meshes and splat bakes (not undoable).",
	  NODE_ARG, NULL },
	{ "terrain_save", "terrain.save", TOOL_PASS, FALSE, FALSE,
	  "Write the .rterrain and its sidecars (also done on level save for dirty terrains).",
	  NODE_ARG, NULL },
	{ "terrain_create", "terrain.create", TOOL_PASS, FALSE, FALSE,
	  "Create a terrain (kind terrain: <project>/terrain/<name>.rterrain, 4x4 chunks of 32 one-metre cells, grass and rock layers) or a water body (kind water: a 4-point lake .rwater) and add its node near the camera target, one undo step.",
	  "\"kind\":{\"type\":\"string\"}" "," "\"name\":{\"type\":\"string\"}", NULL },
	{ "terrain_show", "terrain.show", TOOL_PASS, FALSE, FALSE,
	  "Show and raise the Terrain panel.",
	  "", NULL },
	/* 0.16.0 destruction: the editor's destruction sandbox */
	{ "destruction_materials", "destruction.materials", TOOL_PASS, TRUE, FALSE,
	  "The built-in destruction material presets with their density, tensile / compressive / shear strength (Pa), toughness (J/m3), hardness (J), blast resistance and fracture pattern.",
	  "", NULL },
	{ "destruction_material_save", "destruction.material.save", TOOL_PASS, FALSE, FALSE,
	  "Write a material preset (default concrete) as a .rdmat file at path (project relative) to start a custom material from.",
	  "\"preset\":{\"type\":\"string\"}" "," "\"path\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "destruction_make", "destruction.make", TOOL_PASS, FALSE, FALSE,
	  "Give a node a destructible-mesh3d component (one undo step) with material (a preset name, default concrete); returns its component index and whether it was added.",
	  NODE_ARG "," "\"material\":{\"type\":\"string\"}", "[\"node\"]" },
	{ "destruction_preview", "destruction.preview", TOOL_PASS, FALSE, FALSE,
	  "Fracture a destructible cube node in the editor's sandbox as the game would (its material, pattern, chunk count, seed, anchors) WITHOUT touching the level; the viewport draws the chunks. Returns the sandbox stats.",
	  NODE_ARG, "[\"node\"]" },
	{ "destruction_stop", "destruction.stop", TOOL_PASS, FALSE, FALSE,
	  "End the destruction preview.",
	  "", NULL },
	{ "destruction_stats", "destruction.stats", TOOL_PASS, TRUE, FALSE,
	  "The sandbox: active, node, chunks (attached / falling / gone), clusters, shards, bonds, broken bonds, max_load (1 = breaking), playing, exploded, stress.",
	  "", NULL },
	{ "destruction_detonate", "destruction.detonate", TOOL_PASS, FALSE, FALSE,
	  "Fire an event at the preview: kind explosion (default), impact or slice; position [x,y,z] world; direction [x,y,z] (impact direction / slice normal); radius m (default 2); energy J (default 5e6). Step to watch it fall.",
	  "\"kind\":{\"type\":\"string\"}" "," "\"position\":{\"type\":\"array\"}" "," "\"direction\":{\"type\":\"array\"}" "," "\"radius\":{\"type\":\"number\"}" "," "\"energy\":{\"type\":\"number\"}", "[\"position\"]" },
	{ "destruction_step", "destruction.step", TOOL_PASS, FALSE, FALSE,
	  "Run the sandbox steps fixed 1/60 s steps (default 60); returns the stats.",
	  "\"steps\":{\"type\":\"integer\"}", NULL },
	{ "destruction_restore", "destruction.restore", TOOL_PASS, FALSE, FALSE,
	  "Put the preview back to intact.",
	  "", NULL },
	{ "destruction_view", "destruction.view", TOOL_PASS, FALSE, FALSE,
	  "Read or change the preview's view: playing (step every frame), exploded (0..1 exploded view), stress (bond overlay coloured by load).",
	  "\"playing\":{\"type\":\"boolean\"}" "," "\"exploded\":{\"type\":\"number\"}" "," "\"stress\":{\"type\":\"boolean\"}", NULL },
	{ "destruction_anchor", "destruction.anchor", TOOL_PASS, FALSE, FALSE,
	  "Add an anchor box min [x,y,z] .. max [x,y,z] in the previewed node's frame (metres, before scale) to its component, or clear: true to remove them (one undo step each); the preview rebuilds.",
	  "\"min\":{\"type\":\"array\"}" "," "\"max\":{\"type\":\"array\"}" "," "\"clear\":{\"type\":\"boolean\"}", NULL },
	{ "destruction_bake", "destruction.bake", TOOL_PASS, FALSE, FALSE,
	  "Write the preview's fracture (with its hierarchy) to path (.rfracture, project relative) and point the node's component at it (one undo step).",
	  "\"path\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "destruction_show", "destruction.show", TOOL_PASS, FALSE, FALSE,
	  "Show the Destruction panel; detonate true / false turns the viewport Detonate tool on or off (it needs a preview).",
	  "\"detonate\":{\"type\":\"boolean\"}", NULL },
	{ "destruction_terrain2d_info", "destruction.terrain2d.info", TOOL_PASS, FALSE, FALSE,
	  "Read a pixel-terrain image (PNG, project relative: transparent = empty, each opaque colour a material): width, height, solid pixels.",
	  "\"path\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "destruction_terrain2d_carve", "destruction.terrain2d.carve", TOOL_PASS, FALSE, FALSE,
	  "Carve a round hole (the game's LrgDestructibleTerrain2D carve) into a pixel-terrain image at pixel x, y with radius in pixels; writes the image back.",
	  "\"path\":{\"type\":\"string\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"},\"radius\":{\"type\":\"number\"}",
	  "[\"path\",\"x\",\"y\",\"radius\"]" },
	{ "destruction_terrain2d_fill", "destruction.terrain2d.fill", TOOL_PASS, FALSE, FALSE,
	  "Fill a round patch of ground of color [r, g, b] (the material) into a pixel-terrain image at pixel x, y with radius in pixels.",
	  "\"path\":{\"type\":\"string\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"},\"radius\":{\"type\":\"number\"},\"color\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}",
	  "[\"path\",\"x\",\"y\",\"radius\",\"color\"]" },
	/* 0.15.0 voxel worlds: voxel methods */
	{ "voxel_info", "voxel.info", TOOL_PASS, TRUE, FALSE,
	  "A voxel-world node: voxel size, chunk / modified chunk / edit counts, streamed, dirty, meshed chunks and triangles, its blocks (id, name, colour) and the shared brush.",
	  NODE_ARG, "[\"node\"]" },
	{ "voxel_brush", "voxel.brush", TOOL_PASS, FALSE, FALSE,
	  "Read or change the shared voxel brush (not undoable): tool (add remove paint replace raise lower box line fill extrude pick), block, size (radius in voxels, 0 = one voxel), mirror (a string of x, y, z) about origin [x,y,z]. A node is needed to name blocks.",
	  NODE_ARG "," "\"tool\":{\"type\":\"string\"}" "," VOXEL_BLOCK_ARG "," "\"size\":{\"type\":\"integer\"}" "," "\"mirror\":{\"type\":\"string\"}" "," CELL_ORIGIN, NULL },
	{ "voxel_apply", "voxel.apply", TOOL_PASS, FALSE, FALSE,
	  "The brush's current tool at hits points [[x,y,z],...] (the voxels a ray hit) on face (pos-x .. neg-z) as ONE stroke and ONE undo step; returns changed.",
	  NODE_ARG "," "\"points\":{\"type\":\"array\"}" "," "\"face\":{\"type\":\"string\"}" "," VOXEL_BLOCK_ARG, "[\"node\",\"points\"]" },
	{ "voxel_set", "voxel.set", TOOL_PASS, FALSE, FALSE,
	  "Set cells [[x,y,z],...] to block (the brush's block when absent), one undo step.",
	  NODE_ARG "," "\"cells\":{\"type\":\"array\"}" "," VOXEL_BLOCK_ARG, "[\"node\",\"cells\"]" },
	{ "voxel_box", "voxel.box", TOOL_PASS, FALSE, FALSE,
	  "Fill the box between cells from and to (inclusive) with block (air clears), one undo step, mirrored like the brush.",
	  NODE_ARG "," CELL_FROM "," CELL_TO "," VOXEL_BLOCK_ARG, "[\"node\",\"from\",\"to\"]" },
	{ "voxel_line", "voxel.line", TOOL_PASS, FALSE, FALSE,
	  "A one-voxel line from cell from to cell to with block, one undo step.",
	  NODE_ARG "," CELL_FROM "," CELL_TO "," VOXEL_BLOCK_ARG, "[\"node\",\"from\",\"to\"]" },
	{ "voxel_sphere", "voxel.sphere", TOOL_PASS, FALSE, FALSE,
	  "A ball of radius voxels around cell center with block, one undo step.",
	  NODE_ARG "," CELL_CENTER "," "\"radius\":{\"type\":\"number\"}" "," VOXEL_BLOCK_ARG, "[\"node\",\"center\",\"radius\"]" },
	{ "voxel_carve", "voxel.carve", TOOL_PASS, FALSE, TRUE,
	  "Clear a ball of radius voxels around cell center, one undo step.",
	  NODE_ARG "," CELL_CENTER "," "\"radius\":{\"type\":\"number\"}", "[\"node\",\"center\",\"radius\"]" },
	{ "voxel_fill", "voxel.fill", TOOL_PASS, FALSE, FALSE,
	  "Flood fill: the face-connected voxels of seed's block become block (at most max, default 65536), one undo step.",
	  NODE_ARG "," CELL_SEED "," VOXEL_BLOCK_ARG "," "\"max\":{\"type\":\"integer\"}", "[\"node\",\"seed\"]" },
	{ "voxel_extrude", "voxel.extrude", TOOL_PASS, FALSE, FALSE,
	  "Extrude the connected face region at seed one voxel along face (pos-x .. neg-z), one undo step.",
	  NODE_ARG "," CELL_SEED "," "\"face\":{\"type\":\"string\"}" "," "\"max\":{\"type\":\"integer\"}", "[\"node\",\"seed\",\"face\"]" },
	{ "voxel_get", "voxel.get", TOOL_PASS, TRUE, FALSE,
	  "The block at cell [x,y,z]: id, name, density.",
	  NODE_ARG "," CELL_CELL, "[\"node\",\"cell\"]" },
	{ "voxel_pick", "voxel.pick", TOOL_PASS, FALSE, FALSE,
	  "voxel_get that also makes the block the brush's block.",
	  NODE_ARG "," CELL_CELL, "[\"node\",\"cell\"]" },
	{ "voxel_raycast", "voxel.raycast", TOOL_PASS, TRUE, FALSE,
	  "Cast a ray (origin, direction in world units) into the world: hit, cell, previous (the cell in front, where add builds), face, block, distance.",
	  NODE_ARG "," "\"origin\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"direction\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"max\":{\"type\":\"number\"}", "[\"node\",\"origin\",\"direction\"]" },
	{ "voxel_import", "voxel.import", TOOL_PASS, FALSE, FALSE,
	  "Stamp a voxel model file (.rvoxel, .vox, .qb) into the world with its minimum corner at cell at; each palette colour becomes the nearest block. One undo step.",
	  NODE_ARG "," MAT_PATH_ARG "," "\"at\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"}}", "[\"node\",\"path\",\"at\"]" },
	{ "voxel_export", "voxel.export", TOOL_PASS, FALSE, FALSE,
	  "Write the box between cells from and to as a voxel model (.rvoxel, .vox or .qb by extension); block colours become the palette.",
	  NODE_ARG "," MAT_PATH_ARG "," CELL_FROM "," CELL_TO, "[\"node\",\"path\",\"from\",\"to\"]" },
	{ "voxel_save", "voxel.save", TOOL_PASS, FALSE, FALSE,
	  "Write every edited voxel world's region files (also done on level save).",
	  "", NULL },
	{ "voxel_create", "voxel.create", TOOL_PASS, FALSE, FALSE,
	  "Create a voxel-world node (writes <project>/voxels/blocks.yaml if missing and voxels/<name>.rvworld with a 64x64 stone and grass floor), or with model a voxel-model node on that model file.",
	  "\"name\":{\"type\":\"string\"}" "," "\"model\":{\"type\":\"string\"}", NULL },
	{ "voxel_show", "voxel.show", TOOL_PASS, FALSE, FALSE,
	  "Show the Voxels panel; tool (select add remove paint replace raise lower box line fill extrude pick) picks the viewport tool.",
	  "\"tool\":{\"type\":\"string\"}", NULL },
	/* 0.9.0 M6/M7 water: water methods */
	{ "water_get", "water.get", TOOL_PASS, TRUE, FALSE,
	  "A water body: shape (plane, lake, river), level, size, points, waves, colours, optics, foam.",
	  MAT_PATH_ARG "," NODE_ARG, NULL },
	{ "water_set", "water.set", TOOL_PASS, FALSE, FALSE,
	  "Change a water body: name, shape, level, size [w,l], cell_size, wave_scale, foam [band,depth], transparency, reflection, refraction, reflect_distance, colors {shallow, deep, foam: [r,g,b(,a)]}.",
	  MAT_PATH_ARG "," NODE_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"shape\":{\"type\":\"string\"}" "," "\"level\":{\"type\":\"number\"}" "," "\"size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"cell_size\":{\"type\":\"number\"}" "," "\"wave_scale\":{\"type\":\"number\"}" "," "\"foam\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"transparency\":{\"type\":\"number\"}" "," "\"reflection\":{\"type\":\"number\"}" "," "\"refraction\":{\"type\":\"number\"}" "," "\"reflect_distance\":{\"type\":\"number\"}" "," "\"colors\":{\"type\":\"object\"}", NULL },
	{ "water_set_wave", "water.set_wave", TOOL_PASS, FALSE, FALSE,
	  "Set the wave count (0..4) and/or change wave index (direction [x,z], amplitude, wavelength, speed, steepness); needs index or count.",
	  MAT_PATH_ARG "," NODE_ARG "," "\"count\":{\"type\":\"integer\"}" "," "\"index\":{\"type\":\"integer\"}" "," "\"direction\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"amplitude\":{\"type\":\"number\"}" "," "\"wavelength\":{\"type\":\"number\"}" "," "\"speed\":{\"type\":\"number\"}" "," "\"steepness\":{\"type\":\"number\"}", NULL },
	{ "water_add_point", "water.add_point", TOOL_PASS, FALSE, FALSE,
	  "Add a lake/river point (x, z, y 0, width 4) before index (default append).",
	  MAT_PATH_ARG "," NODE_ARG "," "\"x\":{\"type\":\"number\"}" "," "\"z\":{\"type\":\"number\"}" "," "\"y\":{\"type\":\"number\"}" "," "\"width\":{\"type\":\"number\"}" "," "\"index\":{\"type\":\"integer\"}", "[\"x\",\"z\"]" },
	{ "water_set_point", "water.set_point", TOOL_PASS, FALSE, FALSE,
	  "Move a lake/river point or change its width.",
	  MAT_PATH_ARG "," NODE_ARG "," "\"index\":{\"type\":\"integer\"}" "," "\"x\":{\"type\":\"number\"}" "," "\"y\":{\"type\":\"number\"}" "," "\"z\":{\"type\":\"number\"}" "," "\"width\":{\"type\":\"number\"}", "[\"index\"]" },
	{ "water_remove_point", "water.remove_point", TOOL_PASS, FALSE, TRUE,
	  "Remove a lake/river point.",
	  MAT_PATH_ARG "," NODE_ARG "," "\"index\":{\"type\":\"integer\"}", "[\"index\"]" },
	{ "water_save", "water.save", TOOL_PASS, FALSE, FALSE,
	  "Save the .rwater.",
	  MAT_PATH_ARG "," NODE_ARG, NULL },
	/* 0.9.0 M6/M7 mixer: mixer methods */
	{ "mixer_show", "mixer.show", TOOL_PASS, FALSE, FALSE,
	  "Show and raise the Mixer panel.",
	  "", NULL },
	{ "mixer_open", "mixer.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rmixer (default the project's mixer) in the mixer editor.",
	  MAT_PATH_ARG, NULL },
	{ "mixer_create", "mixer.create", TOOL_PASS, FALSE, FALSE,
	  "Write a new .rmixer: master plus the named buses; set_default makes it the project's mixer (project.ryaml audio.mixer).",
	  MAT_PATH_ARG "," "\"buses\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}" "," "\"set_default\":{\"type\":\"boolean\"}", "[\"path\"]" },
	{ "mixer_set_default", "mixer.set_default", TOOL_PASS, FALSE, TRUE,
	  "Set (or with null clear) the project's default mixer; project.ryaml is saved.",
	  "\"path\":{}", "[\"path\"]" },
	{ "mixer_get", "mixer.get", TOOL_PASS, TRUE, FALSE,
	  "A mixer: buses (parent, volume dB, mute, solo, sends, effect chain), snapshots, ducking rules.",
	  MAT_PATH_ARG, NULL },
	{ "mixer_effect_types", "mixer.effect_types", TOOL_PASS, TRUE, FALSE,
	  "The bus effect types and their parameters.",
	  "", NULL },
	{ "mixer_add_bus", "mixer.add_bus", TOOL_PASS, FALSE, FALSE,
	  "Add a bus under parent (default master).",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"parent\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "mixer_remove_bus", "mixer.remove_bus", TOOL_PASS, FALSE, TRUE,
	  "Remove a bus.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "mixer_set_bus", "mixer.set_bus", TOOL_PASS, FALSE, FALSE,
	  "Change a bus: volume (dB), mute, solo, parent (re-route).",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"volume\":{\"type\":\"number\"}" "," "\"mute\":{\"type\":\"boolean\"}" "," "\"solo\":{\"type\":\"boolean\"}" "," "\"parent\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "mixer_set_send", "mixer.set_send", TOOL_PASS, FALSE, FALSE,
	  "Add or change a send from source to target at level dB.",
	  MAT_PATH_ARG "," "\"source\":{\"type\":\"string\"}" "," "\"target\":{\"type\":\"string\"}" "," "\"level\":{\"type\":\"number\"}", "[\"source\",\"target\",\"level\"]" },
	{ "mixer_remove_send", "mixer.remove_send", TOOL_PASS, FALSE, TRUE,
	  "Remove a send.",
	  MAT_PATH_ARG "," "\"source\":{\"type\":\"string\"}" "," "\"target\":{\"type\":\"string\"}", "[\"source\",\"target\"]" },
	{ "mixer_add_effect", "mixer.add_effect", TOOL_PASS, FALSE, FALSE,
	  "Append an effect of type (see mixer_effect_types) to a bus.",
	  MAT_PATH_ARG "," "\"bus\":{\"type\":\"string\"}" "," "\"type\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}", "[\"bus\",\"type\"]" },
	{ "mixer_remove_effect", "mixer.remove_effect", TOOL_PASS, FALSE, TRUE,
	  "Remove an effect.",
	  MAT_PATH_ARG "," "\"bus\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}", "[\"bus\",\"id\"]" },
	{ "mixer_move_effect", "mixer.move_effect", TOOL_PASS, FALSE, FALSE,
	  "Move an effect in its bus chain.",
	  MAT_PATH_ARG "," "\"bus\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}", "[\"bus\",\"id\",\"index\"]" },
	{ "mixer_set_effect", "mixer.set_effect", TOOL_PASS, FALSE, FALSE,
	  "Enable/disable an effect or set its params ({name: value}, null unsets).",
	  MAT_PATH_ARG "," "\"bus\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}" "," "\"enabled\":{\"type\":\"boolean\"}" "," "\"params\":{\"type\":\"object\"}", "[\"bus\",\"id\"]" },
	{ "mixer_add_snapshot", "mixer.add_snapshot", TOOL_PASS, FALSE, FALSE,
	  "Add a snapshot (blend seconds); capture copies the current bus volumes and send levels into it.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"blend\":{\"type\":\"number\"}" "," "\"capture\":{\"type\":\"boolean\"}", "[\"name\"]" },
	{ "mixer_remove_snapshot", "mixer.remove_snapshot", TOOL_PASS, FALSE, TRUE,
	  "Remove a snapshot.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "mixer_set_snapshot", "mixer.set_snapshot", TOOL_PASS, FALSE, FALSE,
	  "Change a snapshot: blend, default, volumes {bus: dB|null}, sends [{source, target, level|null}], params {\"bus/effect/param\": n|null}.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"blend\":{\"type\":\"number\"}" "," "\"default\":{\"type\":\"boolean\"}" "," "\"volumes\":{\"type\":\"object\"}" "," "\"sends\":{\"type\":\"array\"}" "," "\"params\":{\"type\":\"object\"}", "[\"name\"]" },
	{ "mixer_capture_snapshot", "mixer.capture_snapshot", TOOL_PASS, FALSE, FALSE,
	  "Overwrite a snapshot's volumes and sends with the current faders.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "mixer_set_duck", "mixer.set_duck", TOOL_PASS, FALSE, FALSE,
	  "Add or change a ducking rule: trigger bus ducks target bus (threshold, depth dB, attack, release seconds).",
	  MAT_PATH_ARG "," "\"trigger\":{\"type\":\"string\"}" "," "\"target\":{\"type\":\"string\"}" "," "\"threshold\":{\"type\":\"number\"}" "," "\"depth\":{\"type\":\"number\"}" "," "\"attack\":{\"type\":\"number\"}" "," "\"release\":{\"type\":\"number\"}", "[\"trigger\",\"target\"]" },
	{ "mixer_remove_duck", "mixer.remove_duck", TOOL_PASS, FALSE, TRUE,
	  "Remove a ducking rule.",
	  MAT_PATH_ARG "," "\"trigger\":{\"type\":\"string\"}" "," "\"target\":{\"type\":\"string\"}", "[\"trigger\",\"target\"]" },
	{ "mixer_preview", "mixer.preview", TOOL_PASS, FALSE, FALSE,
	  "Offline preview with a test signal on every leaf bus: play/stop, switch to a snapshot, or blend several with weights.",
	  MAT_PATH_ARG "," "\"playing\":{\"type\":\"boolean\"}" "," "\"snapshot\":{}" "," "\"snapshots\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}" "," "\"weights\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"blend\":{\"type\":\"number\"}", NULL },
	{ "mixer_meters", "mixer.meters", TOOL_PASS, TRUE, FALSE,
	  "Peak/RMS meters per bus from the play session or the preview; path optional (without it the project mixer's open editor supplies the bus list).",
	  MAT_PATH_ARG, NULL },
	{ "mixer_save", "mixer.save", TOOL_PASS, FALSE, FALSE,
	  "Save the .rmixer.",
	  MAT_PATH_ARG, NULL },
	/* 0.9.0 M6/M7 audio: audio emitter methods */
	{ "audio_get", "audio.get", TOOL_PASS, TRUE, FALSE,
	  "An audio emitter's source parameters (attenuation, cone, doppler, occlusion, bus, volume).",
	  NODE_ARG, "[\"node\"]" },
	{ "audio_set", "audio.set", TOOL_PASS, FALSE, FALSE,
	  "Change an audio emitter's source parameters in one undo step.",
	  NODE_ARG "," "\"params\":{\"type\":\"object\"}", "[\"node\",\"params\"]" },
	{ "audio_curve", "audio.curve", TOOL_PASS, TRUE, FALSE,
	  "The emitter's distance attenuation curve sampled (2..256 points, default 32).",
	  NODE_ARG "," "\"samples\":{\"type\":\"integer\"}", "[\"node\"]" },
	{ "audio_buses", "audio.buses", TOOL_PASS, TRUE, FALSE,
	  "The bus picker's list: the project mixer's buses.",
	  "", NULL },
	/* 0.10.0 music: song editor, Foley designer, audio formats */
	{ "song_new", "song.new", TOOL_PASS, FALSE, FALSE,
	  "Create a .rsong song and open it in the song editor: a starter loop (drums and a bass line) or empty=true.",
	  MAT_PATH_ARG "," "\"empty\":{\"type\":\"boolean\"}", "[\"path\"]" },
	{ "song_get", "song.get", TOOL_PASS, TRUE, FALSE,
	  "The whole song as JSON (settings, tempo, markers, instruments with parameter overrides, patterns with notes and lanes, tracks with clips and automation, mixer), or one section.",
	  MAT_PATH_ARG "," "\"section\":{\"type\":\"string\",\"enum\":[\"settings\",\"instruments\",\"patterns\",\"tracks\",\"mixer\",\"automation\"]}", NULL },
	{ "song_apply", "song.apply", TOOL_PASS, FALSE, FALSE,
	  "Run a list of song edits as ONE undo step; nothing changes when one fails. Each op is {\"op\": name, ...the arguments of song_<name>} (set, set_tempo, set_marker, set_instrument, add_pattern, set_notes, set_lanes, add_track, add_clip, set_clip, set_automation, set_bus, set_effect, set_send, set_duck, remove_*). The best way to compose a whole section at once.",
	  MAT_PATH_ARG "," "\"ops\":{\"type\":\"array\",\"items\":{\"type\":\"object\"}}" "," "\"label\":{\"type\":\"string\"}", "[\"ops\"]" },
	{ "song_validate", "song.validate", TOOL_PASS, TRUE, FALSE,
	  "Check every reference of the song (instruments, patterns, files, buses, automation targets, overlapping clips).",
	  MAT_PATH_ARG, NULL },
	{ "song_render", "song.render", TOOL_PASS, TRUE, FALSE,
	  "Render offline and measure: peak, true peak, RMS, integrated LUFS, loudness range, a coarse envelope; tracks=true adds the numbers of every track alone. Use it to mix without ears (balance levels, spot clipping or silence).",
	  MAT_PATH_ARG "," "\"start\":{\"type\":\"number\"}" "," "\"end\":{\"type\":\"number\"}" "," "\"normalize\":{\"type\":\"string\",\"enum\":[\"none\",\"peak\",\"loudness\"]}" "," "\"target\":{\"type\":\"number\"}" "," "\"tracks\":{\"type\":\"boolean\"}" "," "\"bins\":{\"type\":\"number\"}" "," "\"mute\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}" "," "\"solo\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}", NULL },
	{ "song_export", "song.export", TOOL_PASS, FALSE, FALSE,
	  "Render the mixdown and write it: file's extension picks the format (wav, flac, mp3, ogg, opus, m4a, aiff, wv), or formats=[...] writes several; stems=true adds one WAV per track. Default -14 LUFS, -1 dBTP.",
	  MAT_PATH_ARG "," "\"file\":{\"type\":\"string\"}" "," "\"formats\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}" "," "\"stems\":{\"type\":\"boolean\"}" "," "\"start\":{\"type\":\"number\"}" "," "\"end\":{\"type\":\"number\"}" "," "\"normalize\":{\"type\":\"string\",\"enum\":[\"none\",\"peak\",\"loudness\"]}" "," "\"target\":{\"type\":\"number\"}" "," "\"ceiling\":{\"type\":\"number\"}" "," "\"sample_rate\":{\"type\":\"number\"}" "," "\"bitrate\":{\"type\":\"number\"}" "," "\"bit_depth\":{\"type\":\"number\"}", "[\"file\"]" },
	{ "song_export_midi", "song.export_midi", TOOL_PASS, FALSE, FALSE,
	  "Write the notes as a type-1 Standard MIDI file.",
	  MAT_PATH_ARG "," "\"file\":{\"type\":\"string\"}", "[\"file\"]" },
	{ "song_import_midi", "song.import_midi", TOOL_PASS, FALSE, FALSE,
	  "Turn a .mid file into a new .rsong (drums on channel 10) and open it.",
	  "\"file\":{\"type\":\"string\"}" "," "\"path\":{\"type\":\"string\"}", "[\"file\",\"path\"]" },
	{ "song_import_audio", "song.import_audio", TOOL_PASS, FALSE, FALSE,
	  "Turn a recording (wav, flac, mp3, ogg, opus, m4a) into a new .rsong and open it: the audio resampled and aligned to its detected tempo and bars on the 'original' track, sections as markers, the key; transcribe=true adds estimated drums, bass, melody and chords on muted tracks. Returns tempo, confidence, alternative_bpm (half/double time), key and counts; give bpm when the tempo is wrong.",
	  "\"file\":{\"type\":\"string\"}" "," "\"path\":{\"type\":\"string\"}" "," "\"bpm\":{\"type\":\"number\"}" "," "\"min_bpm\":{\"type\":\"number\"}" "," "\"max_bpm\":{\"type\":\"number\"}" "," "\"beats_per_bar\":{\"type\":\"number\"}" "," "\"sample_rate\":{\"type\":\"number\"}" "," "\"sections\":{\"type\":\"boolean\"}" "," "\"section_bars\":{\"type\":\"number\"}" "," "\"transcribe\":{\"type\":\"boolean\"}" "," "\"title\":{\"type\":\"string\"}" "," "\"artist\":{\"type\":\"string\"}" "," "\"audio_dir\":{\"type\":\"string\"}", "[\"file\",\"path\"]" },
	{ "song_play", "song.play", TOOL_PASS, FALSE, FALSE,
	  "Play the song on the audio device from the playhead, a beat or a marker; edits are heard at once.",
	  MAT_PATH_ARG "," "\"beat\":{\"type\":\"number\"}" "," "\"marker\":{\"type\":\"string\"}", NULL },
	{ "song_stop", "song.stop", TOOL_PASS, FALSE, FALSE,
	  "Stop playback (the playhead stays).",
	  MAT_PATH_ARG, NULL },
	{ "song_seek", "song.seek", TOOL_PASS, FALSE, FALSE,
	  "Move the playhead to a beat or a marker.",
	  MAT_PATH_ARG "," "\"beat\":{\"type\":\"number\"}" "," "\"marker\":{\"type\":\"string\"}", NULL },
	{ "song_select", "song.select", TOOL_PASS, FALSE, FALSE,
	  "Select a track (and a clip index) in the song editor; the pattern editor shows that clip.",
	  MAT_PATH_ARG "," "\"track\":{\"type\":\"string\"}" "," "\"clip\":{\"type\":\"number\"}", NULL },
	{ "song_state", "song.state", TOOL_PASS, TRUE, FALSE,
	  "Playhead, playing flag, selection, length and master meters.",
	  MAT_PATH_ARG, NULL },
	{ "song_instruments", "song.instruments", TOOL_PASS, TRUE, FALSE,
	  "Discovery: instrument types with presets, kits, drum pieces and every parameter with its range; effect types with parameters; foley kinds; the step and note syntax; automation targets; the op names. Call before composing.",
	  "", NULL },
	{ "song_set", "song.set", TOOL_PASS, FALSE, FALSE,
	  "Song settings: title, artist, bpm, time_signature (\"4/4\"), beats_per_bar, length (beats, 0 = to the last clip), loop_start, loop_end, sample_rate, seed.",
	  MAT_PATH_ARG "," "\"title\":{\"type\":\"string\"}" "," "\"artist\":{\"type\":\"string\"}" "," "\"bpm\":{\"type\":\"number\"}" "," "\"time_signature\":{\"type\":\"string\"}" "," "\"length\":{\"type\":\"number\"}" "," "\"loop_start\":{\"type\":\"number\"}" "," "\"loop_end\":{\"type\":\"number\"}" "," "\"sample_rate\":{\"type\":\"number\"}" "," "\"seed\":{\"type\":\"number\"}", NULL },
	{ "song_set_tempo", "song.set_tempo", TOOL_PASS, FALSE, FALSE,
	  "The tempo at beat 0 and the tempo changes after it ({beat, bpm, ramp}).",
	  MAT_PATH_ARG "," "\"bpm\":{\"type\":\"number\"}" "," "\"changes\":{\"type\":\"array\",\"items\":{\"type\":\"object\"}}", NULL },
	{ "song_set_marker", "song.set_marker", TOOL_PASS, FALSE, FALSE,
	  "Add or move a named marker (a section: Intro, Verse, Chorus).",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"beat\":{\"type\":\"number\"}", "[\"name\",\"beat\"]" },
	{ "song_remove_marker", "song.remove_marker", TOOL_PASS, FALSE, TRUE,
	  "Remove a marker.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "song_set_instrument", "song.set_instrument", TOOL_PASS, FALSE, FALSE,
	  "Add or change an instrument: type synth (source a preset), drums (808, 909, linn), sampler (a file), soundfont (.sf2), foley (.rfoley); params overrides {name: value, null unsets}.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}" "," "\"type\":{\"type\":\"string\",\"enum\":[\"synth\",\"drums\",\"sampler\",\"soundfont\",\"foley\"]}" "," "\"source\":{\"type\":\"string\"}" "," "\"params\":{\"type\":\"object\"}", "[\"id\"]" },
	{ "song_remove_instrument", "song.remove_instrument", TOOL_PASS, FALSE, TRUE,
	  "Remove an instrument.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}", "[\"id\"]" },
	{ "song_add_pattern", "song.add_pattern", TOOL_PASS, FALSE, FALSE,
	  "Add a pattern (a loopable phrase) of length beats with notes and/or drum step lanes.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}" "," "\"length\":{\"type\":\"number\"}" "," "\"steps\":{\"type\":\"number\"}" "," "\"notes\":{\"type\":\"array\",\"description\":\"Notes: [beat, key, length, velocity] (key a note name such as \\\"A2\\\" or a MIDI number) or \\\"beat key length velocity\\\" strings\"}" "," "\"lanes\":{\"type\":\"object\",\"description\":\"Step lanes {piece-or-note: \\\"x... x... ..x. X...\\\"}: . rest, g 0.3, o 0.5, x 0.8, X 1.0; null removes a lane\"}", "[\"id\"]" },
	{ "song_set_notes", "song.set_notes", TOOL_PASS, FALSE, FALSE,
	  "Replace a pattern's notes (replace=false adds them).",
	  MAT_PATH_ARG "," "\"pattern\":{\"type\":\"string\"}" "," "\"notes\":{\"type\":\"array\",\"description\":\"Notes: [beat, key, length, velocity] (key a note name such as \\\"A2\\\" or a MIDI number) or \\\"beat key length velocity\\\" strings\"}" "," "\"replace\":{\"type\":\"boolean\"}" "," "\"length\":{\"type\":\"number\"}", "[\"pattern\",\"notes\"]" },
	{ "song_set_lanes", "song.set_lanes", TOOL_PASS, FALSE, FALSE,
	  "Set a pattern's drum step lanes.",
	  MAT_PATH_ARG "," "\"pattern\":{\"type\":\"string\"}" "," "\"lanes\":{\"type\":\"object\",\"description\":\"Step lanes {piece-or-note: \\\"x... x... ..x. X...\\\"}: . rest, g 0.3, o 0.5, x 0.8, X 1.0; null removes a lane\"}" "," "\"steps\":{\"type\":\"number\"}", "[\"pattern\",\"lanes\"]" },
	{ "song_remove_pattern", "song.remove_pattern", TOOL_PASS, FALSE, TRUE,
	  "Remove a pattern.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}", "[\"id\"]" },
	{ "song_add_track", "song.add_track", TOOL_PASS, FALSE, FALSE,
	  "Add a track: kind instrument (plays an instrument's patterns) or audio (plays files); volume dB, pan, bus.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}" "," "\"kind\":{\"type\":\"string\",\"enum\":[\"instrument\",\"audio\"]}" "," "\"instrument\":{\"type\":\"string\"}" "," "\"name\":{\"type\":\"string\"}" "," "\"volume\":{\"type\":\"number\"}" "," "\"pan\":{\"type\":\"number\"}" "," "\"bus\":{\"type\":\"string\"}", "[\"id\"]" },
	{ "song_set_track", "song.set_track", TOOL_PASS, FALSE, FALSE,
	  "Change a track: name, instrument, bus, volume (dB), pan, mute, solo.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}" "," "\"name\":{\"type\":\"string\"}" "," "\"instrument\":{\"type\":\"string\"}" "," "\"bus\":{\"type\":\"string\"}" "," "\"volume\":{\"type\":\"number\"}" "," "\"pan\":{\"type\":\"number\"}" "," "\"mute\":{\"type\":\"boolean\"}" "," "\"solo\":{\"type\":\"boolean\"}", "[\"id\"]" },
	{ "song_remove_track", "song.remove_track", TOOL_PASS, FALSE, TRUE,
	  "Remove a track and its clips.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}", "[\"id\"]" },
	{ "song_move_track", "song.move_track", TOOL_PASS, FALSE, FALSE,
	  "Move a track to another row.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"number\"}", "[\"id\",\"index\"]" },
	{ "song_add_clip", "song.add_clip", TOOL_PASS, FALSE, FALSE,
	  "Place a clip: a pattern (looped over length beats) on an instrument track, or an audio file on an audio track; offset, transpose, gain dB, fade_in, fade_out.",
	  MAT_PATH_ARG "," "\"track\":{\"type\":\"string\"}" "," "\"source\":{\"type\":\"string\"}" "," "\"start\":{\"type\":\"number\"}" "," "\"length\":{\"type\":\"number\"}" "," "\"offset\":{\"type\":\"number\"}" "," "\"transpose\":{\"type\":\"number\"}" "," "\"gain\":{\"type\":\"number\"}" "," "\"fade_in\":{\"type\":\"number\"}" "," "\"fade_out\":{\"type\":\"number\"}", "[\"track\",\"source\",\"start\"]" },
	{ "song_set_clip", "song.set_clip", TOOL_PASS, FALSE, FALSE,
	  "Change a clip by its index on the track (start, length, source, offset, transpose, gain, fades, mute).",
	  MAT_PATH_ARG "," "\"track\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"number\"}" "," "\"source\":{\"type\":\"string\"}" "," "\"start\":{\"type\":\"number\"}" "," "\"length\":{\"type\":\"number\"}" "," "\"offset\":{\"type\":\"number\"}" "," "\"transpose\":{\"type\":\"number\"}" "," "\"gain\":{\"type\":\"number\"}" "," "\"fade_in\":{\"type\":\"number\"}" "," "\"fade_out\":{\"type\":\"number\"}" "," "\"mute\":{\"type\":\"boolean\"}", "[\"track\",\"index\"]" },
	{ "song_remove_clip", "song.remove_clip", TOOL_PASS, FALSE, TRUE,
	  "Remove a clip.",
	  MAT_PATH_ARG "," "\"track\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"number\"}", "[\"track\",\"index\"]" },
	{ "song_set_automation", "song.set_automation", TOOL_PASS, FALSE, FALSE,
	  "Automation points [[beat, value], ...] (empty removes): on a track volume, pan, param.<instrument parameter>; on the song bus.<bus>.volume, effect.<bus>.<id>.<property>. step=true holds values instead of ramping.",
	  MAT_PATH_ARG "," "\"track\":{\"type\":\"string\"}" "," "\"target\":{\"type\":\"string\"}" "," "\"points\":{\"type\":\"array\",\"items\":{\"type\":\"array\"}}" "," "\"step\":{\"type\":\"boolean\"}", "[\"target\"]" },
	{ "song_set_bus", "song.set_bus", TOOL_PASS, FALSE, FALSE,
	  "Add or change a mixer bus (parent, volume dB, mute, solo).",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"parent\":{\"type\":\"string\"}" "," "\"volume\":{\"type\":\"number\"}" "," "\"mute\":{\"type\":\"boolean\"}" "," "\"solo\":{\"type\":\"boolean\"}", "[\"name\"]" },
	{ "song_remove_bus", "song.remove_bus", TOOL_PASS, FALSE, TRUE,
	  "Remove a mixer bus.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "song_set_effect", "song.set_effect", TOOL_PASS, FALSE, FALSE,
	  "Add (with type) or change an effect on a bus: compressor, limiter, equalizer, reverb, echo, chorus, distortion, filter, stereo-widener, gate, ...; params {property: value}.",
	  MAT_PATH_ARG "," "\"bus\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}" "," "\"type\":{\"type\":\"string\"}" "," "\"enabled\":{\"type\":\"boolean\"}" "," "\"params\":{\"type\":\"object\"}", "[\"bus\"]" },
	{ "song_remove_effect", "song.remove_effect", TOOL_PASS, FALSE, TRUE,
	  "Remove an effect from a bus.",
	  MAT_PATH_ARG "," "\"bus\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}", "[\"bus\",\"id\"]" },
	{ "song_set_send", "song.set_send", TOOL_PASS, FALSE, FALSE,
	  "Send a bus to another (an aux reverb) at level dB; level null removes it.",
	  MAT_PATH_ARG "," "\"source\":{\"type\":\"string\"}" "," "\"target\":{\"type\":\"string\"}" "," "\"level\":{}", "[\"source\",\"target\"]" },
	{ "song_set_duck", "song.set_duck", TOOL_PASS, FALSE, FALSE,
	  "Sidechain ducking: the trigger bus pumps the target bus down by depth dB (the synthwave kick pump); depth null removes it.",
	  MAT_PATH_ARG "," "\"trigger\":{\"type\":\"string\"}" "," "\"target\":{\"type\":\"string\"}" "," "\"threshold\":{\"type\":\"number\"}" "," "\"depth\":{}" "," "\"attack\":{\"type\":\"number\"}" "," "\"release\":{\"type\":\"number\"}", "[\"trigger\",\"target\"]" },
	{ "foley_new", "foley.new", TOOL_PASS, FALSE, FALSE,
	  "Create a .rfoley sound-effect patch (from a built-in kind, or a short tone) and open the Foley designer.",
	  "\"path\":{\"type\":\"string\"}" "," "\"kind\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "foley_get", "foley.get", TOOL_PASS, TRUE, FALSE,
	  "The patch: settings and every layer with all its parameters.",
	  MAT_PATH_ARG, NULL },
	{ "foley_set", "foley.set", TOOL_PASS, FALSE, FALSE,
	  "Patch settings {name, duration, sample-rate, seed, variation, loop, loop-tail, fade, peak, normalize} in one undo step.",
	  MAT_PATH_ARG "," "\"settings\":{\"type\":\"object\"}", "[\"settings\"]" },
	{ "foley_add_layer", "foley.add_layer", TOOL_PASS, FALSE, FALSE,
	  "Add a layer: body (a resonant thump), grain (crackles), wash (filtered noise), bed (a whole-clip noise bed), tone (a swept oscillator), noise (a swept filter); params {name: value}.",
	  MAT_PATH_ARG "," "\"type\":{\"type\":\"string\",\"enum\":[\"body\",\"grain\",\"wash\",\"bed\",\"tone\",\"noise\"]}" "," "\"params\":{\"type\":\"object\"}", "[\"type\"]" },
	{ "foley_set_layer", "foley.set_layer", TOOL_PASS, FALSE, FALSE,
	  "Change a layer's parameters (foley_layer_types lists them with ranges).",
	  MAT_PATH_ARG "," "\"index\":{\"type\":\"number\"}" "," "\"params\":{\"type\":\"object\"}", "[\"index\",\"params\"]" },
	{ "foley_remove_layer", "foley.remove_layer", TOOL_PASS, FALSE, TRUE,
	  "Remove a layer.",
	  MAT_PATH_ARG "," "\"index\":{\"type\":\"number\"}", "[\"index\"]" },
	{ "foley_move_layer", "foley.move_layer", TOOL_PASS, FALSE, FALSE,
	  "Reorder a layer.",
	  MAT_PATH_ARG "," "\"from\":{\"type\":\"number\"}" "," "\"to\":{\"type\":\"number\"}", "[\"from\",\"to\"]" },
	{ "foley_from_kind", "foley.from_kind", TOOL_PASS, FALSE, FALSE,
	  "Replace the patch with a built-in kind's recipe (footstep-stone, rain-loop, ...) to start from.",
	  MAT_PATH_ARG "," "\"kind\":{\"type\":\"string\"}" "," "\"variant\":{\"type\":\"number\"}", "[\"kind\"]" },
	{ "foley_render", "foley.render", TOOL_PASS, TRUE, FALSE,
	  "Render and measure the sound: peak, true peak, loudness, a coarse envelope.",
	  MAT_PATH_ARG "," "\"bins\":{\"type\":\"number\"}", NULL },
	{ "foley_export", "foley.export", TOOL_PASS, FALSE, FALSE,
	  "Write the sound to a file; the extension picks the format.",
	  MAT_PATH_ARG "," "\"file\":{\"type\":\"string\"}", "[\"file\"]" },
	{ "foley_play", "foley.play", TOOL_PASS, FALSE, FALSE,
	  "Play the sound on the audio device.",
	  MAT_PATH_ARG, NULL },
	{ "foley_layer_types", "foley.layer_types", TOOL_PASS, TRUE, FALSE,
	  "Every layer type with its parameters (range, default, meaning) and the built-in kinds.",
	  "", NULL },
	{ "audio_formats", "audio.formats", TOOL_PASS, TRUE, FALSE,
	  "Every audio file format, its extension, whether it is lossless and what writes it here (native, libav, the ffmpeg program, or none).",
	  "", NULL },
	/* 0.9.0 M6/M7 tiles: tile painting methods */
	{ "tiles_get", "tiles.get", TOOL_PASS, TRUE, FALSE,
	  "The tile target: tileset, grid (orthogonal/isometric/staggered/hexagonal), the brush and the rule tiles.",
	  NODE_ARG, NULL },
	{ "tiles_grid", "tiles.grid", TOOL_PASS, FALSE, FALSE,
	  "Change the tilemap grid: orientation, stagger_axis, stagger_index, hex_side, cell_size [w,h].",
	  NODE_ARG "," "\"orientation\":{\"type\":\"string\"}" "," "\"stagger_axis\":{\"type\":\"string\"}" "," "\"stagger_index\":{\"type\":\"string\"}" "," "\"hex_side\":{\"type\":\"number\"}" "," "\"cell_size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}", NULL },
	{ "tiles_brush", "tiles.brush", TOOL_PASS, FALSE, FALSE,
	  "The brush (not undoable): tile, rule_tile (name or null), flip/rotate bits (the X / Y / Z keys: flip_x, flip_y, rotate quarter turns).",
	  "\"tile\":{\"type\":\"integer\"}" "," "\"rule_tile\":{}" "," "\"mirrored\":{\"type\":\"boolean\"}" "," "\"rotation\":{\"type\":\"integer\"}" "," "\"rotate\":{\"type\":\"integer\"}" "," "\"flip_x\":{\"type\":\"boolean\"}" "," "\"flip_y\":{\"type\":\"boolean\"}", NULL },
	{ "tiles_paint", "tiles.paint", TOOL_PASS, FALSE, FALSE,
	  "Paint cells [x,y,...]: with a rule tile (param or brush) autotiles them and their neighbours, else the brush value with its flip bits. One undo step.",
	  NODE_ARG "," "\"cells\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"rule_tile\":{\"type\":\"string\"}" "," "\"layer\":{\"type\":\"integer\"}" "," "\"erase\":{\"type\":\"boolean\"}", "[\"cells\"]" },
	{ "tiles_refresh", "tiles.refresh", TOOL_PASS, FALSE, FALSE,
	  "Re-resolve every rule-tiled cell (layer index, default all; Refresh all). One undo step; needs an .rtileset.",
	  NODE_ARG "," "\"layer\":{\"type\":\"integer\"}", NULL },
	{ "tiles_cell_at", "tiles.cell_at", TOOL_PASS, TRUE, FALSE,
	  "The cell under a local point (iso/hex aware picking, what the viewport uses).",
	  NODE_ARG "," "\"local\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}", "[\"local\"]" },
	{ "tiles_tile_info", "tiles.tile_info", TOOL_PASS, TRUE, FALSE,
	  "A tile's flags, collision polygons, custom data and animation.",
	  NODE_ARG "," "\"tile\":{\"type\":\"integer\"}", "[\"tile\"]" },
	/* 0.9.0 M6/M7 tileset: tileset methods */
	{ "tileset_create", "tileset.create", TOOL_PASS, FALSE, FALSE,
	  "Write a new .rtileset (tile_size default [16,16]; columns and tile count from the image size, 8x8 without one); refuses to overwrite.",
	  MAT_PATH_ARG "," "\"image\":{\"type\":\"string\"}" "," "\"tile_size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"name\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "tileset_open", "tileset.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rtileset in the tileset editor.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "tileset_get", "tileset.get", TOOL_PASS, TRUE, FALSE,
	  "A tileset: grid, tiles with something set, rule tiles with their rules, selection.",
	  MAT_PATH_ARG, NULL },
	{ "tileset_set", "tileset.set", TOOL_PASS, FALSE, FALSE,
	  "Change the tileset: name, image, tile_size, columns, tile_count, margin, spacing, offset.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"image\":{\"type\":\"string\"}" "," "\"tile_size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"columns\":{\"type\":\"integer\"}" "," "\"tile_count\":{\"type\":\"integer\"}" "," "\"margin\":{\"type\":\"integer\"}" "," "\"spacing\":{\"type\":\"integer\"}" "," "\"offset\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}", NULL },
	{ "tileset_select", "tileset.select", TOOL_PASS, FALSE, FALSE,
	  "Select a tile, rule tile or rule, and the page (tile or rules). Not an edit.",
	  MAT_PATH_ARG "," "\"tile\":{\"type\":\"integer\"}" "," "\"rule_tile\":{\"type\":\"string\"}" "," "\"rule\":{\"type\":\"integer\"}" "," "\"page\":{\"type\":\"string\"}", NULL },
	{ "tileset_tile", "tileset.tile", TOOL_PASS, FALSE, FALSE,
	  "Set a tile's flags (solid, animated, hazard), custom data ({key: value|null}) or animation frames [{tile, duration}].",
	  MAT_PATH_ARG "," "\"tile\":{\"type\":\"integer\"}" "," "\"flags\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}" "," "\"data\":{\"type\":\"object\"}" "," "\"animation\":{\"type\":\"array\"}", "[\"tile\"]" },
	{ "tileset_collision", "tileset.collision", TOOL_PASS, FALSE, FALSE,
	  "Edit a tile's collision polygons: op add (polygon [x0,y0,...]), clear, remove (index), move_point / insert_point / remove_point (index, point, x, y).",
	  MAT_PATH_ARG "," "\"tile\":{\"type\":\"integer\"}" "," "\"op\":{\"type\":\"string\"}" "," "\"polygon\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"index\":{\"type\":\"integer\"}" "," "\"point\":{\"type\":\"integer\"}" "," "\"x\":{\"type\":\"number\"}" "," "\"y\":{\"type\":\"number\"}", "[\"tile\",\"op\"]" },
	{ "tileset_rule_tile", "tileset.rule_tile", TOOL_PASS, FALSE, FALSE,
	  "Rule tiles: op add, preset (edges16 / blob47 starting at tile first), remove, rename (new_name) or set (default: index, {tile, rotate, flip} or null; seed; border_is_this).",
	  MAT_PATH_ARG "," "\"op\":{\"type\":\"string\"}" "," "\"name\":{\"type\":\"string\"}" "," "\"new_name\":{\"type\":\"string\"}" "," "\"preset\":{\"type\":\"string\"}" "," "\"first\":{\"type\":\"integer\"}" "," "\"default\":{}" "," "\"seed\":{\"type\":\"integer\"}" "," "\"border_is_this\":{\"type\":\"boolean\"}", "[\"op\",\"name\"]" },
	{ "tileset_rule", "tileset.rule", TOOL_PASS, FALSE, FALSE,
	  "A rule tile's rules: op add, remove, move (index, to) or set: pattern [3 rows of '#','-','.','@'] or neighbor n..nw / all with match any/this/not-this, transform fixed/rotated/mirror-x/mirror-y/mirror-xy, tiles [index or {tile, weight, rotate, flip}].",
	  MAT_PATH_ARG "," "\"rule_tile\":{\"type\":\"string\"}" "," "\"op\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}" "," "\"to\":{\"type\":\"integer\"}" "," "\"pattern\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}" "," "\"neighbor\":{\"type\":\"string\"}" "," "\"match\":{\"type\":\"string\"}" "," "\"transform\":{\"type\":\"string\"}" "," "\"tiles\":{\"type\":\"array\"}", "[\"rule_tile\",\"op\"]" },
	{ "tileset_preview", "tileset.preview", TOOL_PASS, TRUE, FALSE,
	  "Resolve a scratch map painted with the rule tile at cells [x,y,...] (size default [8,8]); no edit.",
	  MAT_PATH_ARG "," "\"rule_tile\":{\"type\":\"string\"}" "," "\"cells\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}", "[\"rule_tile\",\"cells\"]" },
	{ "tileset_save", "tileset.save", TOOL_PASS, FALSE, FALSE,
	  "Save the .rtileset.",
	  MAT_PATH_ARG, NULL },
	/* 0.9.0 M6/M7 sprite: sprite sheet methods */
	{ "sprite_create", "sprite.create", TOOL_PASS, FALSE, FALSE,
	  "Write a new .rsprite for image; with frame_size grid-sliced.",
	  MAT_PATH_ARG "," "\"image\":{\"type\":\"string\"}" "," "\"name\":{\"type\":\"string\"}" "," "\"frame_size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}", "[\"path\"]" },
	{ "sprite_open", "sprite.open", TOOL_PASS, FALSE, FALSE,
	  "Open a .rsprite in the sprite editor.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "sprite_get", "sprite.get", TOOL_PASS, TRUE, FALSE,
	  "A sprite sheet: image, grid, frames (rect, pivot), clips (fps, loop, frames, events) and the preview state.",
	  MAT_PATH_ARG, NULL },
	{ "sprite_slice", "sprite.slice", TOOL_PASS, FALSE, FALSE,
	  "Re-slice the sheet: mode grid (frame_size, columns, rows, count, margin [x,y], spacing [x,y], pivot [x,y]) or alpha (opaque islands: threshold 0, min_size 2, pivot fractions [0.5,1]).",
	  MAT_PATH_ARG "," "\"mode\":{\"type\":\"string\"}" "," "\"frame_size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"columns\":{\"type\":\"integer\"}" "," "\"rows\":{\"type\":\"integer\"}" "," "\"count\":{\"type\":\"integer\"}" "," "\"margin\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"spacing\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"pivot\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"threshold\":{\"type\":\"integer\"}" "," "\"min_size\":{\"type\":\"integer\"}", "[\"mode\"]" },
	{ "sprite_frame", "sprite.frame", TOOL_PASS, FALSE, FALSE,
	  "Frames: op add (rect [x,y,w,h]), set, remove or select (index); name, pivot [x,y]. Grid frames only take name and pivot.",
	  MAT_PATH_ARG "," "\"op\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}" "," "\"rect\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}" "," "\"name\":{\"type\":\"string\"}" "," "\"pivot\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}", "[\"op\"]" },
	{ "sprite_clip", "sprite.clip", TOOL_PASS, FALSE, FALSE,
	  "Clips: op add, remove, set or select (new_name, fps, loop once/loop/ping-pong, frames [index|name|{frame, duration}]; set replaces the list).",
	  MAT_PATH_ARG "," "\"op\":{\"type\":\"string\"}" "," "\"name\":{\"type\":\"string\"}" "," "\"new_name\":{\"type\":\"string\"}" "," "\"fps\":{\"type\":\"number\"}" "," "\"loop\":{\"type\":\"string\"}" "," "\"frames\":{\"type\":\"array\"}", "[\"op\",\"name\"]" },
	{ "sprite_clip_frame", "sprite.clip_frame", TOOL_PASS, FALSE, FALSE,
	  "A clip's frames: op add, insert, remove, move (index, to) or set (frame, duration).",
	  MAT_PATH_ARG "," "\"clip\":{\"type\":\"string\"}" "," "\"op\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}" "," "\"to\":{\"type\":\"integer\"}" "," "\"frame\":{}" "," "\"duration\":{\"type\":\"number\"}", "[\"clip\",\"op\"]" },
	{ "sprite_event", "sprite.event", TOOL_PASS, FALSE, FALSE,
	  "Clip events: op add (frame = clip position, name) or remove.",
	  MAT_PATH_ARG "," "\"clip\":{\"type\":\"string\"}" "," "\"op\":{\"type\":\"string\"}" "," "\"frame\":{\"type\":\"integer\"}" "," "\"name\":{\"type\":\"string\"}", "[\"clip\",\"op\",\"frame\"]" },
	{ "sprite_play", "sprite.play", TOOL_PASS, FALSE, FALSE,
	  "The preview player (not an edit): clip, play/pause, time.",
	  MAT_PATH_ARG "," "\"clip\":{\"type\":\"string\"}" "," "\"playing\":{\"type\":\"boolean\"}" "," "\"time\":{\"type\":\"number\"}", NULL },
	{ "sprite_save", "sprite.save", TOOL_PASS, FALSE, FALSE,
	  "Save the .rsprite.",
	  MAT_PATH_ARG, NULL },
	/* studio: jobs, meshes, grooms, renders, textures, sprites, pixel art, generation */
	{ "job_list", "job.list", TOOL_PASS, TRUE, FALSE,
	  "Long work of the editor (renders, bakes, builds, generations): the running and the latest finished jobs.",
	  "", NULL },
	{ "job_status", "job.status", TOOL_PASS, TRUE, FALSE,
	  "One job (default the newest): state (running, done, failed, cancelled), progress 0..1, stage, elapsed seconds, error, and result once done. Poll it after a tool that starts a job.",
	  "\"job\":{\"type\":\"integer\"}", NULL },
	{ "job_cancel", "job.cancel", TOOL_PASS, FALSE, TRUE,
	  "Stop a running job (default the newest).",
	  "\"job\":{\"type\":\"integer\"}", NULL },
	{ "mesh_build", "mesh.build", TOOL_PASS, FALSE, FALSE,
	  "Build a model from a shape YAML (version: 1, shape: {type: union, smooth, children: [{type: sphere|ellipsoid|box|capsule|round-cone|cylinder|cone|torus|..., location, rotation, scale, color}]}). Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The shape .yaml\"}"
	  ",\"resolution\":{\"type\":\"integer\",\"description\":\"Cells along the longest side, 4..1024 (96)\"}"
	  ",\"cell_size\":{\"type\":\"number\"},\"sharp\":{\"type\":\"boolean\",\"description\":\"Keep hard edges\"}"
	  ",\"crease_angle\":{\"type\":\"number\"},\"capped\":{\"type\":\"boolean\"}"
	  ",\"smooth\":{\"type\":\"integer\",\"description\":\"Taubin smoothing passes\"},\"subdivide\":{\"type\":\"integer\"}"
	  ",\"unwrap\":{\"type\":\"boolean\",\"description\":\"Make uvs for texture maps\"}"
	  ",\"color\":{\"description\":\"#rrggbb, #rrggbbaa or [r,g,b,a] 0..255\"}"
	  ",\"texture\":{\"type\":\"string\",\"description\":\"Preset or graph file painted onto the vertex colours\"}"
	  ",\"parameters\":{\"type\":\"object\",\"description\":\"Values for the parameters of texture\"}"
	  ",\"material\":{\"type\":\"string\",\"description\":\".rmat for slot 0\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Model file to write: .glb, .gltf, .obj or .rmesh, project-relative or absolute\"}", "[\"path\",\"output\"]" },
	{ "mesh_profile", "mesh.profile", TOOL_PASS, FALSE, FALSE,
	  "Make a model from an outline: lathe turns it around Y (x is the radius), extrude gives it depth along Z, sweep moves it along path. The outline is points [[x,y] or [x,y,smooth],...] or outline circle|rectangle|polygon.",
	  "\"kind\":{\"type\":\"string\",\"enum\":[\"lathe\",\"extrude\",\"sweep\"]},\"points\":{\"type\":\"array\"}"
	  ",\"outline\":{\"type\":\"string\",\"enum\":[\"circle\",\"rectangle\",\"polygon\"]},\"radius\":{\"type\":\"number\"}"
	  ",\"inner_radius\":{\"type\":\"number\"},\"sides\":{\"type\":\"integer\"}"
	  ",\"size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2},\"closed\":{\"type\":\"boolean\"}"
	  ",\"segments\":{\"type\":\"integer\",\"description\":\"Pieces per curved line\"},\"holes\":{\"type\":\"array\"}"
	  ",\"around\":{\"type\":\"integer\",\"description\":\"Lathe: steps around\"}"
	  ",\"turn\":{\"type\":\"number\",\"description\":\"Lathe: degrees\"},\"depth\":{\"type\":\"number\"},\"bevel\":{\"type\":\"number\"}"
	  ",\"bevel_segments\":{\"type\":\"integer\"}"
	  ",\"path\":{\"type\":\"array\",\"description\":\"Sweep: [x,y,z(,smooth,scale,roll degrees)] points\"}"
	  ",\"path_closed\":{\"type\":\"boolean\"},\"capped\":{\"type\":\"boolean\"}"
	  ",\"smooth\":{\"type\":\"integer\",\"description\":\"Taubin smoothing passes\"},\"subdivide\":{\"type\":\"integer\"}"
	  ",\"unwrap\":{\"type\":\"boolean\",\"description\":\"Make uvs for texture maps\"}"
	  ",\"color\":{\"description\":\"#rrggbb, #rrggbbaa or [r,g,b,a] 0..255\"}"
	  ",\"texture\":{\"type\":\"string\",\"description\":\"Preset or graph file painted onto the vertex colours\"}"
	  ",\"parameters\":{\"type\":\"object\",\"description\":\"Values for the parameters of texture\"}"
	  ",\"material\":{\"type\":\"string\",\"description\":\".rmat for slot 0\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Model file to write: .glb, .gltf, .obj or .rmesh, project-relative or absolute\"}", "[\"kind\",\"output\"]" },
	{ "mesh_export", "mesh.export", TOOL_PASS, FALSE, FALSE,
	  "Convert a model file (.glb, .gltf, .obj, .rmesh, .mesh.yaml or a shape .yaml), or the one a mesh-asset node shows, to .glb, .gltf, .obj or .rmesh with its materials and textures.",
	  "\"path\":{\"type\":\"string\"},\"node\":{\"type\":\"string\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Model file to write: .glb, .gltf, .obj or .rmesh, project-relative or absolute\"}"
	  ",\"material\":{\"type\":\"string\",\"description\":\"Use this .rmat instead\"}"
	  ",\"nearest\":{\"type\":\"boolean\",\"description\":\"Unfiltered textures, for pixel art\"}", "[\"output\"]" },
	{ "mesh_info", "mesh.info", TOOL_PASS, TRUE, FALSE,
	  "What a model file holds: vertices, triangles, submeshes, bounds, uvs, colours, materials.",
	  "\"path\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "mesh_sculpt", "mesh.sculpt", TOOL_PASS, FALSE, FALSE,
	  "Sculpt a model file with a list of strokes and write the result. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"path\":{\"type\":\"string\",\"description\":\"Model: .glb, .gltf, .obj, .rmesh, .mesh.yaml or a shape .yaml\"}"
	  ",\"strokes\":{\"type\":\"array\",\"description\":\"[{brush, radius, strength, falloff, symmetry (x, x+z ...), detail (edge length, adds triangles), points: [[x,y,z],...] or with view front|back|left|right|top|bottom [[a,b],...], by: [x,y,z] (drags the last point further, for grab), ...}]\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Model file to write: .glb, .gltf, .obj or .rmesh, project-relative or absolute\"}", "[\"path\",\"strokes\",\"output\"]" },
	{ "mesh_boolean", "mesh.boolean", TOOL_PASS, FALSE, FALSE,
	  "Join two models, cut one out of the other, or keep what both have. Exact: untouched triangles, uvs and materials stay, thin parts too; both must be closed. exact=false works on a grid of cell_size and can blend the seam with smooth. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"path\":{\"type\":\"string\",\"description\":\"Model: .glb, .gltf, .obj, .rmesh, .mesh.yaml or a shape .yaml\"}"
	  ",\"with\":{\"type\":\"string\",\"description\":\"The second model\"}"
	  ",\"operation\":{\"type\":\"string\",\"enum\":[\"union\",\"subtract\",\"intersect\"]}"
	  ",\"location\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"description\":\"Where the second one goes\"}"
	  ",\"rotation\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"description\":\"Degrees\"}"
	  ",\"scale\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}}"
	  ",\"exact\":{\"type\":\"boolean\"},\"cell_size\":{\"type\":\"number\"},\"smooth\":{\"type\":\"number\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Model file to write: .glb, .gltf, .obj or .rmesh, project-relative or absolute\"}", "[\"path\",\"with\",\"output\"]" },
	{ "mesh_remesh", "mesh.remesh", TOOL_PASS, FALSE, FALSE,
	  "New triangles for a model: mode even keeps the surface and makes edges about size long (sharp edges above crease_angle stay), voxel makes one closed skin of cells of size. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"path\":{\"type\":\"string\",\"description\":\"Model: .glb, .gltf, .obj, .rmesh, .mesh.yaml or a shape .yaml\"}"
	  ",\"mode\":{\"type\":\"string\",\"enum\":[\"even\",\"voxel\"]},\"size\":{\"type\":\"number\",\"description\":\"Edge or cell length, 0 = chosen\"},\"crease_angle\":{\"type\":\"number\"},\"iterations\":{\"type\":\"integer\"},\"sharp\":{\"type\":\"boolean\",\"description\":\"voxel: keep hard edges\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Model file to write: .glb, .gltf, .obj or .rmesh, project-relative or absolute\"}", "[\"path\",\"output\"]" },
	{ "mesh_rig", "mesh.rig", TOOL_PASS, FALSE, FALSE,
	  "Fit a skeleton into a standing model that looks along +Z and bind it, ready for animations. markers put joints by name where the guess is wrong. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"path\":{\"type\":\"string\",\"description\":\"Model: .glb, .gltf, .obj, .rmesh, .mesh.yaml or a shape .yaml\"}"
	  ",\"skeleton\":{\"type\":\"string\",\"enum\":[\"biped\",\"quadruped\",\"bird\"]},\"symmetric\":{\"type\":\"boolean\"},\"resolution\":{\"type\":\"integer\"},\"markers\":{\"type\":\"object\",\"description\":\"{name: [x,y,z]}\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Model file to write: .glb or .gltf, project-relative or absolute\"}", "[\"path\",\"output\"]" },
	{ "mesh_paint", "mesh.paint", TOOL_PASS, FALSE, FALSE,
	  "Give a model a texture: its vertex colours or a procedural texture as the ground, then strokes with radius, strength and color_r/g/b on top. Makes uvs when there are none. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"path\":{\"type\":\"string\",\"description\":\"Model: .glb, .gltf, .obj, .rmesh, .mesh.yaml or a shape .yaml\"}"
	  ",\"texture\":{\"type\":\"string\",\"description\":\"A procedural texture .yaml\"},\"colors\":{\"type\":\"boolean\",\"description\":\"Start from the vertex colours (true)\"},\"size\":{\"type\":\"integer\",\"description\":\"Pixels (1024)\"},\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"}"
	  ",\"strokes\":{\"type\":\"array\",\"description\":\"[{brush, radius, strength, falloff, symmetry (x, x+z ...), detail (edge length, adds triangles), points: [[x,y,z],...] or with view front|back|left|right|top|bottom [[a,b],...], by: [x,y,z] (drags the last point further, for grab), ...}]\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Model file to write: .glb or .gltf, project-relative or absolute\"}", "[\"path\",\"output\"]" },
	{ "mesh_bake", "mesh.bake", TOOL_PASS, FALSE, FALSE,
	  "Bake the detail of a fine model onto the uvs of a simple one as images. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The simple model, with uvs\"},\"from\":{\"type\":\"string\",\"description\":\"The detailed model\"}"
	  ",\"maps\":{\"type\":\"array\",\"items\":{\"type\":\"string\",\"enum\":[\"normal\",\"occlusion\",\"color\",\"curvature\",\"height\"]},\"description\":\"Default normal and occlusion\"},\"size\":{\"type\":\"integer\"},\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"},\"samples\":{\"type\":\"integer\"},\"distance\":{\"type\":\"number\",\"description\":\"How far apart the two may be\"},\"name\":{\"type\":\"string\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Directory\"}", "[\"path\",\"from\",\"output\"]" },
	{ "sculpt_open", "sculpt.open", TOOL_PASS, FALSE, FALSE,
	  "Make a node with a primitive or mesh ready to sculpt: its mesh becomes sculpts/NAME.rmesh (undoable). Returns size, bounds and the brush. The other sculpt tools do this by themselves.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Default: the selected one\"}", NULL },
	{ "sculpt_brush", "sculpt.brush", TOOL_PASS, FALSE, FALSE,
	  "Read or change the brush shared with the Sculpt panel. save writes it as a preset .yaml.",
	  "\"brush\":{\"type\":\"string\",\"enum\":[\"draw\",\"inflate\",\"smooth\",\"flatten\",\"crease\",\"grab\",\"mask\",\"clay\",\"clay-strips\",\"layer\",\"blob\",\"pinch\",\"elastic-grab\",\"snake-hook\",\"thumb\",\"twist\",\"scrape\",\"fill\",\"surface-smooth\",\"face-set\",\"paint\"]},\"preset\":{\"type\":\"string\",\"description\":\"A brush .yaml\"},\"radius\":{\"type\":\"number\"},\"strength\":{\"type\":\"number\",\"description\":\"-1..1, below 0 the other way\"},\"falloff\":{\"type\":\"string\"},\"symmetry\":{\"type\":\"string\",\"description\":\"none, x, x+z ...\"},\"radial_count\":{\"type\":\"integer\"},\"auto_smooth\":{\"type\":\"number\"},\"spacing\":{\"type\":\"number\"},\"detail\":{\"type\":\"number\",\"description\":\"Edge length the brush adds or takes away triangles for, 0 = off\"},\"front_only\":{\"type\":\"boolean\"},\"color_r\":{\"type\":\"number\"},\"color_g\":{\"type\":\"number\"},\"color_b\":{\"type\":\"number\"},\"alpha\":{\"type\":\"string\",\"description\":\"A .png\"}"
	  ",\"save\":{\"type\":\"string\"}", NULL },
	{ "sculpt_stroke", "sculpt.stroke", TOOL_PASS, FALSE, FALSE,
	  "One stroke on a node's mesh, one undo step. points are in the space of the mesh: [[x,y,z(,pressure)],...], or [[a,b],...] on what is seen with view. Settings given here count for this stroke only.",
	  "\"node\":{\"type\":\"string\"}"
	  ",\"points\":{\"type\":\"array\"},\"view\":{\"type\":\"string\",\"enum\":[\"front\",\"back\",\"left\",\"right\",\"top\",\"bottom\"]},\"by\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"description\":\"Drag the last point by this, for grab\"}"
	  ",\"brush\":{\"type\":\"string\",\"enum\":[\"draw\",\"inflate\",\"smooth\",\"flatten\",\"crease\",\"grab\",\"mask\",\"clay\",\"clay-strips\",\"layer\",\"blob\",\"pinch\",\"elastic-grab\",\"snake-hook\",\"thumb\",\"twist\",\"scrape\",\"fill\",\"surface-smooth\",\"face-set\",\"paint\"]},\"preset\":{\"type\":\"string\",\"description\":\"A brush .yaml\"},\"radius\":{\"type\":\"number\"},\"strength\":{\"type\":\"number\",\"description\":\"-1..1, below 0 the other way\"},\"falloff\":{\"type\":\"string\"},\"symmetry\":{\"type\":\"string\",\"description\":\"none, x, x+z ...\"},\"radial_count\":{\"type\":\"integer\"},\"auto_smooth\":{\"type\":\"number\"},\"spacing\":{\"type\":\"number\"},\"detail\":{\"type\":\"number\",\"description\":\"Edge length the brush adds or takes away triangles for, 0 = off\"},\"front_only\":{\"type\":\"boolean\"},\"color_r\":{\"type\":\"number\"},\"color_g\":{\"type\":\"number\"},\"color_b\":{\"type\":\"number\"},\"alpha\":{\"type\":\"string\",\"description\":\"A .png\"}", "[\"points\"]" },
	{ "sculpt_mask", "sculpt.mask", TOOL_PASS, FALSE, FALSE,
	  "The mask protects from brushes. op fill (value), clear, invert, blur and grow and shrink (steps), from-face-set and to-face-set (face_set), extract (the masked part as a model of its own: output, thickness).",
	  "\"node\":{\"type\":\"string\"}"
	  ",\"op\":{\"type\":\"string\",\"enum\":[\"fill\",\"clear\",\"invert\",\"blur\",\"grow\",\"shrink\",\"from-face-set\",\"to-face-set\",\"extract\"]}"
	  ",\"value\":{\"type\":\"number\"},\"steps\":{\"type\":\"integer\"},\"face_set\":{\"type\":\"integer\"},\"output\":{\"type\":\"string\"},\"thickness\":{\"type\":\"number\"}", "[\"op\"]" },
	{ "sculpt_refine", "sculpt.refine", TOOL_PASS, FALSE, FALSE,
	  "Bring all edges of a node's mesh to about the length detail (one undo step): mode refine, coarsen or both.",
	  "\"node\":{\"type\":\"string\"}"
	  ",\"detail\":{\"type\":\"number\"},\"mode\":{\"type\":\"string\",\"enum\":[\"both\",\"refine\",\"coarsen\"]}", "[\"detail\"]" },
	{ "sculpt_save", "sculpt.save", TOOL_PASS, FALSE, FALSE,
	  "Write the changed sculpts to their files (saving the level does it too).",
	  "", NULL },
	{ "sculpt_show", "sculpt.show", TOOL_PASS, FALSE, FALSE,
	  "Show the Sculpt panel; active true hands the left button of the viewport to the brush.",
	  "\"active\":{\"type\":\"boolean\"}", NULL },
	{ "groom_apply", "groom.apply", TOOL_PASS, FALSE, FALSE,
	  "Grow the hair, fur or feathers of a .rgroom on a model and write both as one GLB. With node, the node's model is used and then replaced by the result (undoable). Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"path\":{\"type\":\"string\",\"description\":\"The .rgroom\"},\"mesh\":{\"type\":\"string\",\"description\":\"The bare model\"}"
	  ",\"node\":{\"type\":\"string\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Model file to write: .glb or .gltf, project-relative or absolute\"}"
	  ",\"detail\":{\"type\":\"string\",\"enum\":[\"card\",\"full\",\"simple\"]}"
	  ",\"scale\":{\"type\":\"number\",\"description\":\"Size of the body the groom's lengths are for, 1 = about 1 unit in radius\"}"
	  ",\"body\":{\"type\":\"boolean\",\"description\":\"Include the bare model (true)\"}"
	  ",\"tint\":{\"type\":\"boolean\",\"description\":\"Colour the skin like the coat (true)\"}", "[\"path\",\"output\"]" },
	{ "groom_info", "groom.info", TOOL_PASS, TRUE, FALSE,
	  "The layers of a .rgroom file.",
	  "\"path\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "substance_list", "substance.list", TOOL_PASS, TRUE, FALSE,
	  "All materials things can be made of (what they are, not how they look), with class and whether they belong to the engine; and what is wrong in material files right now.",
	  "\"search\":{\"type\":\"string\"}", NULL },
	{ "substance_get", "substance.get", TOOL_PASS, TRUE, FALSE,
	  "Every property of a material with value, unit, where it comes from (given, taken-over, worked-out, guessed) and its source; and the text of its file.",
	  "\"material\":{\"type\":\"string\",\"description\":\"A name from substance_list, such as oak\"},\"property\":{\"type\":\"string\",\"description\":\"Only this one\"}", "[\"material\"]" },
	{ "substance_make", "substance.make", TOOL_PASS, FALSE, FALSE,
	  "Make a new material: writes a file of three lines into the project's materials/, based on an existing one. Then change what differs with substance_set. Undoable.",
	  "\"title\":{\"type\":\"string\",\"description\":\"Sea glass; its name is then sea-glass\"},\"like\":{\"type\":\"string\",\"description\":\"A name from substance_list\"}", "[\"title\",\"like\"]" },
	{ "substance_set", "substance.set", TOOL_PASS, FALSE, FALSE,
	  "Change one property in the file of a material of the project; comments and other lines stay, and a value that is what it would be anyway takes the line out. The engine's own materials are not changed: make one like them. Undoable.",
	  "\"material\":{\"type\":\"string\",\"description\":\"A name from substance_list, such as oak\"},\"property\":{\"type\":\"string\"},\"value\":{\"type\":[\"string\",\"number\",\"null\"],\"description\":\"As in a file: 2.4 g/cm3, 60 GPa, = 0.6 * hardness; null takes the line out\"}"
	  ",\"source\":{\"type\":\"string\",\"description\":\"Where the number is from; guess for a guess\"}", "[\"material\",\"property\",\"value\"]" },
	{ "substance_tests", "substance.tests", TOOL_PASS, TRUE, FALSE,
	  "The tests of the test bench (pull, press, bend, drop, strike, shoot, soak, scratch and those of the game; in the group soft: cushion, hang, bed, shove, wet, swing) with their options, units and usual values, and presets to begin with.", "", NULL },
	{ "substance_test", "substance.test", TOOL_PASS, FALSE, FALSE,
	  "Test one or more materials with the engine's own physics: a sentence that says what happened and why, whether the piece stayed whole, numbers in SI units, curves, and how far they are from measured ones. Options of substance_tests go beside, such as \"thickness\": \"4 mm\". A thick piece in a fire takes long: the editor goes on meanwhile, and job_list and job_cancel show and stop it.",
	  "\"test\":{\"type\":\"string\"},\"material\":{\"type\":\"string\",\"description\":\"One name, or up to 16 with commas\"},\"points\":{\"type\":\"integer\",\"description\":\"Most points of a curve, 60; 0 for none\"}"
	  ",\"wav\":{\"type\":\"string\",\"description\":\"File for the sound of strike\"},\"thickness\":{\"type\":\"string\"},\"preset\":{\"type\":\"string\",\"description\":\"One of the test's presets, in place of a material: Pillow of down, 600 g\"}", "[\"test\"]" },
	{ "substance_report", "substance.report", TOOL_PASS, FALSE, FALSE,
	  "All there is to say about a material as an org text: every test, measured curves, guesses that matter, all numbers with sources. Into a file when output is given.",
	  "\"material\":{\"type\":\"string\",\"description\":\"A name from substance_list, such as oak\"},\"output\":{\"type\":\"string\",\"description\":\".org, .txt or .md\"}", "[\"material\"]" },
	{ "substance_guesses", "substance.guesses", TOOL_PASS, TRUE, FALSE,
	  "What matters most about a material and is only guessed: which test changes by how much when the guess is a fifth larger or smaller, the worst first. Takes a second or two, much longer for a thick piece in a fire; job_list and job_cancel show and stop it. When complete is false the search was stopped and others may matter too.",
	  "\"material\":{\"type\":\"string\",\"description\":\"A name from substance_list, such as oak\"},\"test\":{\"type\":\"string\",\"description\":\"Only for this test\"}", "[\"material\"]" },
	{ "substance_users", "substance.users", TOOL_PASS, TRUE, FALSE,
	  "Which things of the open level are made of a material, and which materials are based on it.", "\"material\":{\"type\":\"string\",\"description\":\"A name from substance_list, such as oak\"}", "[\"material\"]" },
	{ "substance_give", "substance.give", TOOL_PASS, FALSE, FALSE,
	  "Make a thing of the open level of a material (the given node, else the selected one). It weighs and breaks by it once the parts weight and breaking are on: substance_switch. Undoable.",
	  "\"material\":{\"type\":\"string\",\"description\":\"A name from substance_list, such as oak\"},\"node\":{\"type\":\"string\"}", "[\"material\"]" },
	{ "substance_compare", "substance.compare", TOOL_PASS, TRUE, FALSE,
	  "Two properties of all materials that have both, as points of a chart: to find one that is light and stiff, say.",
	  "\"x\":{\"type\":\"string\",\"description\":\"A property that is a number, such as density\"},\"y\":{\"type\":\"string\",\"description\":\"Another one, such as stiffness\"}", "[\"x\",\"y\"]" },
	{ "substance_show", "substance.show", TOOL_PASS, FALSE, FALSE,
	  "Raise the Test Bench panel (windowed editor) at a page, with materials, a test and a property chosen. Options of substance_tests go beside, such as \"thickness\": \"4 mm\".",
	  "\"page\":{\"type\":\"string\",\"enum\":[\"tests\",\"soft\",\"values\",\"chart\",\"switches\"]},\"material\":{\"type\":\"string\",\"description\":\"One name, or up to four with commas\"}"
	  ",\"test\":{\"type\":\"string\"},\"preset\":{\"type\":\"string\"},\"property\":{\"type\":\"string\"},\"thickness\":{\"type\":\"string\"}", NULL },
	{ "substance_parts", "substance.parts", TOOL_PASS, TRUE, FALSE,
	  "The parts of the material system (weight, friction, breaking, soaking, ...), what each does and costs, its settings, and what project, level and the selected or given thing say. All are off until switched on.",
	  "\"node\":{\"type\":\"string\"}", NULL },
	{ "substance_switch", "substance.switch", TOOL_PASS, FALSE, FALSE,
	  "Switch a part of the material system on or off for the project, the open level (when nothing is said) or a thing (node). Undoable.",
	  "\"part\":{\"type\":\"string\",\"description\":\"From substance_parts, or all\"},\"state\":{\"type\":\"string\",\"enum\":[\"on\",\"off\",\"unsaid\"]},\"factor\":{\"type\":\"number\",\"description\":\"How strong or fast, 1 as in life\"}"
	  ",\"whose\":{\"type\":\"string\",\"enum\":[\"project\",\"level\",\"thing\"]},\"node\":{\"type\":\"string\"}", "[\"part\"]" },
	{ "hair_list", "hair.list", TOOL_PASS, TRUE, FALSE,
	  "The hair styles there are, beards and brows among them: those of the project, then the presets of the engine; and the file of the project they are in.", "", NULL },
	{ "hair_get", "hair.get", TOOL_PASS, TRUE, FALSE,
	  "All a hair style says: each property with its value, meaning, range and whether the style says it itself; its places (regions) and ties; and its YAML.",
	  "\"style\":{\"type\":\"string\",\"description\":\"From hair_list\"}", "[\"style\"]" },
	{ "hair_make", "hair.make", TOOL_PASS, FALSE, FALSE,
	  "A new hair style in the project, built on another one: it says only what is different from it. Undoable.",
	  "\"title\":{\"type\":\"string\",\"description\":\"Mara's bob; its name is then mara-s-bob\"},\"from\":{\"type\":\"string\",\"description\":\"From hair_list, such as bob\"}", "[\"title\",\"from\"]" },
	{ "hair_set", "hair.set", TOOL_PASS, FALSE, FALSE,
	  "Change one thing in a hair style of the project. property is one of hair_get (ends, part, wave, root-color), PLACE.WHAT for one place of the head (sides.length, front.color; all front top crown sides left right back nape upper left-half right-half; length volume lift turn color color-amount soft) or tie.N.WHAT (takes kind height side length width). Lengths are metres, colours three linear numbers. A place or tie that is not there yet is made; value null for a whole one (sides, tie.1) takes it away. Undoable.",
	  "\"style\":{\"type\":\"string\"},\"property\":{\"type\":\"string\"},\"value\":{\"type\":[\"string\",\"number\",\"null\"]}", "[\"style\",\"property\",\"value\"]" },
	{ "hair_use", "hair.use", TOOL_PASS, FALSE, FALSE,
	  "Give a hair style to a person of the level (a node with a person3d; the selected one when none is given): changes the hair, beard or brows in their .person.yaml, which must be in the project. Undoable.",
	  "\"style\":{\"type\":\"string\"},\"node\":{\"type\":\"string\"}", "[\"style\"]" },
	{ "hair_show", "hair.show", TOOL_PASS, FALSE, FALSE,
	  "Raise the Hair panel (windowed editor) with a style on a head, and wait until it has grown; then take a screenshot to see it.",
	  "\"style\":{\"type\":\"string\"},\"turn\":{\"type\":\"boolean\"},\"wind\":{\"type\":\"boolean\"},\"wet\":{\"type\":\"boolean\"},\"yaw\":{\"type\":\"number\",\"description\":\"Degrees round the head, 0 from the front, 90 from their right\"}"
	  ",\"place\":{\"type\":\"string\",\"description\":\"Whose sliders to show\"},\"scroll\":{\"type\":\"number\"}", NULL },
	{ "air_info", "air.info", TOOL_PASS, TRUE, FALSE,
	  "The air of the open level as the game would have it: the box around the level, rooms with volume (m3), surface (m2) and how long they ring (seconds at 125 Hz, 1 and 4 kHz), openings with area, and findings: what is wrong, serious ones first (a sound inside a wall, a room without anything soft, a pane that parts nothing, no air3d). Call it before and after changing a level that has air.",
	  "", NULL },
	{ "air_materials", "air.materials", TOOL_PASS, TRUE, FALSE,
	  "What each thing in the level is made of for sound and heat, and what says so (said: an air-surface3d; material or name: a word in a name; nothing: it counts as plaster), and the presets with their absorption in eight octaves from 63 Hz.",
	  "", NULL },
	{ "air_material", "air.material", TOOL_PASS, FALSE, FALSE,
	  "Give a node a material for sound and heat (one of the presets of air_materials): sets or adds its air-surface3d. Undoable.",
	  NODE_ARG ",\"material\":{\"type\":\"string\"}", "[\"node\",\"material\"]" },
	{ "air_breathe", "air.breathe", TOOL_PASS, FALSE, FALSE,
	  "Give a level air in one undo step: an air3d around all of it, unless there is one, and an air-surface3d with the material its names say on each thing. unknown counts the things nothing is known of: look at air_materials and set those with air_material.",
	  "\"quality\":{\"type\":\"string\",\"enum\":[\"low\",\"medium\",\"high\",\"ultra\"],\"description\":\"medium when not given\"}", NULL },
	{ "air_items", "air.items", TOOL_PASS, TRUE, FALSE,
	  "The things air_create can add: guns, charges, fans, vents, tanks, leaks, heaters, smoke, panes, liquid, taps.", "", NULL },
	{ "air_create", "air.create", TOOL_PASS, FALSE, FALSE,
	  "Add a part of the air with defaults that work, as a new node, and select it. Guns and vents work along the node's -Z. Undoable.",
	  "\"kind\":{\"type\":\"string\",\"description\":\"From air_items, such as air-gun\"},\"location\":" VEC3 ("metres")
	  ",\"parent\":{\"type\":\"string\"}", "[\"kind\"]" },
	{ "air_presets", "air.presets", TOOL_PASS, TRUE, FALSE,
	  "Names of presets by component type, such as \"Bathroom fan\" for air-vent3d.",
	  "\"type\":{\"type\":\"string\"}", NULL },
	{ "air_preset", "air.preset", TOOL_PASS, FALSE, FALSE,
	  "Apply a preset of air_presets to a node's component. Undoable.",
	  NODE_ARG ",\"name\":{\"type\":\"string\"},\"component\":{\"type\":\"integer\",\"description\":\"Index, when several have it\"}",
	  "[\"node\",\"name\"]" },
	{ "air_sounds", "air.sounds", TOOL_PASS, TRUE, FALSE,
	  "How each sound, gun and charge reaches the listener: metres of its shortest way, corners, where it comes from for the head (right: degrees from the front, below 0 to the left; above: degrees over the ears), delay, and the decibels it loses at 250 Hz and 4 kHz by distance, corners and air (without echoes).",
	  "\"listener\":" VEC3 ("Where to listen; the level's listener when not given")
	  ",\"forward\":" VEC3 ("Where the head looks; as the level's listener does when not given"), NULL },
	{ "air_heads", "air.heads", TOOL_PASS, TRUE, FALSE,
	  "The measured heads there are for sound with headphones that is also above, below and behind: names for the head property of air3d and air-sound3d (with ears binaural), whose they are, microseconds from ear to ear; and what the player listens with (game, speakers, headphones), which counts more than the level.",
	  "", NULL },
	{ "air_bake", "air.bake", TOOL_PASS, FALSE, FALSE,
	  "Work out ahead what the rooms do to sound, into a .rair file beside the level (name it in air3d's responses-path). A bake that was stopped goes on. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"output\":{\"type\":\"string\"},\"level\":{\"type\":\"integer\",\"description\":\"0: cells of the level, slow; 1: twice as large (default); 2: four times\"}"
	  ",\"seconds\":{\"type\":\"number\",\"description\":\"Length of the responses, 0.8\"}", NULL },
	{ "air_show", "air.show", TOOL_PASS, FALSE, FALSE,
	  "Raise the Air panel (windowed editor) at a page, and choose what the viewport shows of the air.",
	  "\"page\":{\"type\":\"string\",\"enum\":[\"level\",\"rooms\",\"materials\",\"sounds\",\"slice\",\"bake\",\"check\"]}"
	  ",\"overlay\":{\"type\":\"array\",\"items\":{\"type\":\"string\",\"enum\":[\"parts\",\"rooms\",\"openings\",\"walls\",\"ways\",\"slice\"]}}", NULL },
	{ "air_slice", "air.slice", TOOL_PASS, FALSE, FALSE,
	  "Show a cut through the air while the level plays (windowed editor): pressure over the outside, wind, temperature, smoke or the share of a gas; low and high fix the colours. Answers with the range it found.",
	  "\"quantity\":{\"type\":\"string\",\"enum\":[\"pressure\",\"wind\",\"temperature\",\"smoke\",\"gas\"]},\"gas\":{\"type\":\"string\"}"
	  ",\"axis\":{\"type\":\"string\",\"enum\":[\"x\",\"y\",\"z\"],\"description\":\"The axis it stands across: y is a floor plan\"}"
	  ",\"at\":{\"type\":\"number\",\"description\":\"Where on that axis, m\"},\"low\":{\"type\":\"number\"},\"high\":{\"type\":\"number\"}"
	  ",\"arrows\":{\"type\":\"boolean\"}", NULL },
	{ "power_info", "power.info", TOOL_PASS, TRUE, FALSE,
	  "The electricity and machines of the open level some seconds after it begins, worked out in a copy: every part with volts, amperes, watts and the amperes a cable bears, control blocks and sensors, shafts with turns a minute, what is taken and lost, and findings: what is wrong, worst first (cables that are too thin or unguarded, breakers that open, names that nothing has, too few volts, no electric3d). Call it after changing anything electric.",
	  "\"seconds\":{\"type\":\"number\",\"minimum\":0,\"maximum\":60,\"description\":\"How long to wait before reading, 1; more shows breakers that open late\"}", NULL },
	{ "power_items", "power.items", TOOL_PASS, TRUE, FALSE,
	  "The things power_create can add: mains, batteries, breakers, switches, sockets, lamps, heaters, transformers, buttons, sensors, timers, motors, generators, shafts, winches.", "", NULL },
	{ "power_create", "power.create", TOOL_PASS, FALSE, FALSE,
	  "Add a part of the electricity or a machine with defaults that work, as a new node, and select it. Adds the electric3d or machine3d of the level when it is missing. Join it with power_connect. Undoable.",
	  "\"kind\":{\"type\":\"string\",\"description\":\"From power_items, such as power-battery\"},\"location\":" VEC3 ("metres")
	  ",\"parent\":{\"type\":\"string\"}", "[\"kind\"]" },
	{ "power_connect", "power.connect", TOOL_PASS, FALSE, FALSE,
	  "Lay a cable from one part of a circuit to another, as a new node with a wire3d, and select it. Ask power_cable for the area first. Undoable.",
	  "\"from\":{\"type\":\"string\",\"description\":\"Node that feeds it\"},\"to\":{\"type\":\"string\",\"description\":\"Node that is fed\"}"
	  ",\"area\":{\"type\":\"number\",\"description\":\"mm2 of copper, 2.5\"},\"cores\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":3,\"description\":\"3: line, neutral and earth\"}"
	  ",\"via\":{\"type\":\"array\",\"items\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}},\"description\":\"Points it goes by, in the level\"},\"name\":{\"type\":\"string\"}",
	  "[\"from\",\"to\"]" },
	{ "power_cable", "power.cable", TOOL_PASS, TRUE, FALSE,
	  "The thinnest usual copper cable for a load: it bears the amperes for ever and loses no more than the given share of the volts. Says what it bears and loses.",
	  "\"amps\":{\"type\":\"number\"},\"length\":{\"type\":\"number\",\"description\":\"m, one way\"},\"volts\":{\"type\":\"number\",\"description\":\"230\"}"
	  ",\"loss\":{\"type\":\"number\",\"description\":\"Share of the volts, 0.05\"},\"cooling\":{\"type\":\"number\",\"description\":\"1 on a wall; less in insulation\"}",
	  "[\"amps\",\"length\"]" },
	{ "power_presets", "power.presets", TOOL_PASS, TRUE, FALSE,
	  "Names of presets by component type, for parts of the electricity and machines.",
	  "\"type\":{\"type\":\"string\"}", NULL },
	{ "power_preset", "air.preset", TOOL_PASS, FALSE, FALSE,
	  "Apply a preset of power_presets to a node's component. Undoable.",
	  NODE_ARG ",\"name\":{\"type\":\"string\"},\"component\":{\"type\":\"integer\",\"description\":\"Index, when several have it\"}",
	  "[\"node\",\"name\"]" },
	{ "power_read", "power.read", TOOL_PASS, TRUE, FALSE,
	  "Hold a meter to one part (windowed or headless editor): in the level that plays, or a second after its beginning.",
	  NODE_ARG, "[\"node\"]" },
	{ "power_switch", "power.switch", TOOL_PASS, FALSE, FALSE,
	  "Close or open a switch, a breaker, an appliance or a button (control3d input): in the level that plays, else as an edit of the level that can be undone.",
	  NODE_ARG ",\"closed\":{\"type\":\"boolean\"}", "[\"node\",\"closed\"]" },
	{ "power_show", "power.show", TOOL_PASS, FALSE, FALSE,
	  "Raise the Power panel at a page, choose what colours cables and parts in the viewport (amps: red is all a cable bears), and turn the cable tool on or off.",
	  "\"page\":{\"type\":\"string\",\"enum\":[\"level\",\"circuit\",\"logic\",\"machines\",\"check\"]}"
	  ",\"overlay\":{\"type\":\"string\",\"enum\":[\"none\",\"volts\",\"amps\",\"heat\"]},\"draw_cable\":{\"type\":\"boolean\"}", NULL },
	{ "firearm_list", "firearm.list", TOOL_PASS, TRUE, FALSE,
	  "The nodes of the open level that are firearms (firearm3d) and the firearms that can be named.", "", NULL },
	{ "firearm_info", "firearm.info", TOOL_PASS, TRUE, FALSE,
	  "What a firearm does on paper: action, capacity, barrel, pressure, muzzle speed and energy, recoil, and by distance the time, speed, energy, height against the line of sight and drift in a wind of 5 m/s. Of a node, or of a firearm by name.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only gun when absent\"},\"firearm\":{\"type\":\"string\",\"description\":\"A name such as pistol-1911 or a *.firearm.yaml, instead of a node\"},\"cartridge\":{\"type\":\"string\",\"description\":\"Another cartridge of its size, such as 9x19-jhp-147\"},\"grains\":{\"type\":\"number\",\"description\":\"Weight of the bullet in grains (64.8 mg); its speed follows from it\"},\"speed\":{\"type\":\"number\",\"description\":\"m/s out of a test barrel, instead of what follows\"}", NULL },
	{ "firearm_fire", "firearm.fire", TOOL_PASS, TRUE, FALSE,
	  "Fire a series on the bench, without changing the level: group, speeds, heat of the barrel, jams by kind, and each hit. Heat and dirt are worked out.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only gun when absent\"},\"firearm\":{\"type\":\"string\",\"description\":\"A name such as pistol-1911 or a *.firearm.yaml, instead of a node\"},\"cartridge\":{\"type\":\"string\",\"description\":\"Another cartridge of its size, such as 9x19-jhp-147\"},\"grains\":{\"type\":\"number\",\"description\":\"Weight of the bullet in grains (64.8 mg); its speed follows from it\"},\"speed\":{\"type\":\"number\",\"description\":\"m/s out of a test barrel, instead of what follows\"},\"shots\":{\"type\":\"number\",\"description\":\"1 to 300; 10 when absent\"},\"rate\":{\"type\":\"number\",\"description\":\"shots a minute, 1 to 1200; 30 when absent\"},\"distance\":{\"type\":\"number\",\"description\":\"metres to the target; 25 when absent\"}", NULL },
	{ "firearm_strike", "firearm.strike", TOOL_PASS, TRUE, FALSE,
	  "What the bullet of a firearm goes through at a distance, without changing the level: armour, steel, glass, wood, brick, concrete, sand, gelatine and water, or one target of your own. Hard cores, hollow noses and jackets count, as with the switch projectiles.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only gun when absent\"},\"firearm\":{\"type\":\"string\",\"description\":\"A name such as rifle-308 or a *.firearm.yaml, instead of a node\"},\"cartridge\":{\"type\":\"string\",\"description\":\"Another cartridge of its size, such as 9x19-jhp-147\"},\"grains\":{\"type\":\"number\",\"description\":\"Weight of the bullet in grains (64.8 mg); its speed follows from it\"},\"speed\":{\"type\":\"number\",\"description\":\"m/s out of a test barrel, instead of what follows\"},\"distance\":{\"type\":\"number\",\"description\":\"metres, 0 to 2000; 25 when absent\"},\"target\":{\"type\":\"string\",\"description\":\"Layers, the front first: boron-carbide 8 mm, aramid-cloth 17 mm\"}", NULL },
	{ "firearm_give", "firearm.give", TOOL_PASS, FALSE, FALSE,
	  "Make a node a firearm: one without a firearm3d gets it. Its model and an air-gun3d at the muzzle come with the prefabs in data/firearms. One undo step.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only gun when absent\"},\"firearm\":{\"type\":\"string\",\"description\":\"A name such as pistol-1911 or a *.firearm.yaml\"}", "[\"firearm\"]" },
	{ "firearm_problems", "firearm.problems", TOOL_PASS, TRUE, FALSE,
	  "What will not work, in plain words, of one firearm or of all in the level: a file that cannot be read, no muzzle, parts that the model has not, nothing to hold it by.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only gun when absent\"}", NULL },
	{ "fire_list", "fire.list", TOOL_PASS, TRUE, FALSE,
	  "What burns or shimmers in the open level (flame3d, fire3d, shimmer3d) with what it is made of, its watts, whether it is lit and whether it catches fire, and the things that fire_give can make.", "", NULL },
	{ "fire_info", "fire.info", TOOL_PASS, TRUE, FALSE,
	  "What a fire does on paper: heat and soot of its fuel, how high its flames stand, from what heat flux on it catches fire and after how long at 10, 20, 35, 50 and 75 kW/m2, what it shines on things 0.5 to 8 m away, and how long its mass lasts. Of a node, or of a material by name.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only fire when absent\"},\"material\":{\"type\":\"string\",\"description\":\"Such as pine, soft-foam or rubber, instead of a node\"},\"kind\":{\"type\":\"string\",\"enum\":[\"wood\",\"damp-wood\",\"gas\",\"methane\",\"alcohol\",\"petrol\",\"oil\",\"rubber\",\"plastic\"],\"description\":\"Instead of a material\"},\"watts\":{\"type\":\"number\",\"description\":\"When all of it burns: 80 a candle, 700000 an armchair\"},\"moisture\":{\"type\":\"number\",\"description\":\"kg of water by kg, 0 to 3\"},\"radius\":{\"type\":\"number\",\"description\":\"metres\"},\"mass\":{\"type\":\"number\",\"description\":\"kg that can burn, 0 for without end\"}", NULL },
	{ "fire_give", "fire.give", TOOL_PASS, FALSE, FALSE,
	  "Make a node burn like a thing: a flame3d with the heat, size, material, growth and mass of it. Candle, torch and log are lit; the others wait until something lights them. One undo step.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only fire when absent\"},\"thing\":{\"type\":\"string\",\"enum\":[\"candle\",\"torch\",\"log\",\"dustbin\",\"armchair\",\"sofa\",\"car\"]}", "[\"thing\"]" },
	{ "fire_run", "fire.run", TOOL_PASS, TRUE, FALSE,
	  "Work out what happens when a fire of the level is lit, in a copy of it: when each thing catches fire, starves or is burnt out and its peak watts, when panes break, heat and the temperatures and oxygen of each room over time, and when the room flashes over, or why not. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"light\":{\"type\":\"string\",\"description\":\"The node that is lit: name, path or GUID; absent for what burns already\"},\"seconds\":{\"type\":\"number\",\"description\":\"1 to 1800; 180 when absent\"},\"every\":{\"type\":\"number\",\"description\":\"seconds between two samples, 1 to 60; 5 when absent\"}", NULL },
	{ "fire_problems", "fire.problems", TOOL_PASS, TRUE, FALSE,
	  "What will not work, in plain words, of one fire or of all in the level, the worst first: a material that does not burn, no air-flow3d, layers or the switch flames off, no mass or growth, a size that does not fit the watts, too many kinds of fuel, panes that fire goes through.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only fire when absent\"}", NULL },
	{ "blast_list", "blast.list", TOOL_PASS, TRUE, FALSE,
	  "What explodes, smokes or gushes in the open level (air-charge3d, grenade3d, smoke3d, blowout3d): what each is, what it is worth in TNT, its fuse, and the things that blast_give can make.", "", NULL },
	{ "blast_info", "blast.info", TOOL_PASS, TRUE, FALSE,
	  "What one does on paper. A charge or grenade: its worth in TNT, metres to which windows, eardrums and lungs are harmed, its ball of fire, pieces of its casing with their speed and reach, and which fires of the level it blows out from where it stands and how much TNT it lacks or has to spare. A well: kg/s, height, flames, megawatts, seconds of fire after which its steel lights it again, and the TNT that puts it out from 3 m. Walls are left out.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only one when absent\"},\"mass\":{\"type\":\"number\",\"description\":\"kg of the explosive, instead of what the node says, or without a node\"},\"explosive\":{\"type\":\"string\",\"enum\":[\"tnt\",\"c4\",\"petn\",\"comp-b\",\"anfo\",\"black-powder\"]},\"casing\":{\"type\":\"string\",\"enum\":[\"none\",\"hand-grenade\",\"shell-105\"]},\"on_ground\":{\"type\":\"boolean\"}", NULL },
	{ "blast_give", "blast.give", TOOL_PASS, FALSE, FALSE,
	  "Make a node a grenade, a charge or a well that burns. What is thrown gets a rigid-body3d and a collider3d when it has none; charges wait until something sets them off. One undo step.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only one when absent\"},\"thing\":{\"type\":\"string\",\"enum\":[\"frag\",\"smoke\",\"smoke-red\",\"smoke-green\",\"flash\",\"thermite\",\"incendiary\",\"charge-1kg\",\"charge-10kg\",\"charge-100kg\",\"well\"]}", "[\"thing\"]" },
	{ "blast_run", "blast.run", TOOL_PASS, TRUE, FALSE,
	  "Work out what happens when one is set off, in a copy of the level: when it explodes, which panes break, which panels are struck and how often, which fires go out and which burn again, and which bodies are thrown and how fast. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only one when absent\"},\"throw\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3,\"description\":\"m/s that a grenade is thrown with; without it it falls where it is\"},\"burns\":{\"type\":\"number\",\"description\":\"seconds for which all fires and wells of the level are lit before, 0 to 900; 0 when absent: the level as it is\"},\"seconds\":{\"type\":\"number\",\"description\":\"0.1 to 300; 10 when absent, or 6 more than a fuse\"}", NULL },
	{ "blast_problems", "blast.problems", TOOL_PASS, TRUE, FALSE,
	  "What will not work, in plain words, of one or of all in the level, the worst first: a floor without shapes, a grenade without a body or collider, a casing with fragments off, the switch flames off, a well under a roof or without a liquid3d, a charge between walls with walls 0.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only one when absent\"}", NULL },
	{ "fight_list", "fight.list", TOOL_PASS, TRUE, FALSE,
	  "Who fights in the open level (fighter3d): team, foes, gun, reaction in s, courage 0 to 1, patience in s and range in m of each; the presets of fight_give; and whether the switches tracking and smoke-hides are on.", "", NULL },
	{ "fight_info", "fight.info", TOOL_PASS, TRUE, FALSE,
	  "What somebody does and why, in words: whom they see, what they hear and fear, and their nearest cover: what it is made of, how thick it is there and how thick stops a bullet of a rifle, or what near by is too thin. In a level that plays it is about now; else about two seconds after the level begins, in a copy without guns.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only fighter when absent\"}", NULL },
	{ "fight_give", "fight.give", TOOL_PASS, FALSE, FALSE,
	  "Make a node somebody who fights: creature3d (species soldier) and fighter3d with the numbers of a preset, and a life3d for a level without one. It gives no gun. One undo step.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only fighter when absent\"},\"preset\":{\"type\":\"string\",\"enum\":[\"guard\",\"soldier\",\"recruit\",\"veteran\"]},\"team\":{\"type\":\"string\",\"description\":\"Whom they belong to; other teams are foes. What they have when absent\"}", "[\"preset\"]" },
	{ "fight_run", "fight.run", TOOL_PASS, TRUE, FALSE,
	  "Let a copy of the level go on and tell what its fighters do, with times: who sees whom, hides, fires how often, reloads, clears a jam, is hurt or dies, follows footprints, flees; and shots, reloads, health and way of each. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"seconds\":{\"type\":\"number\",\"description\":\"0.1 to 300; 30 when absent\"},\"smoke\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3,\"description\":\"a place where a smoke grenade smokes from the start\"},\"throw\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3,\"description\":\"a place where a frag grenade lies from the start, whose fuse burns for 4 s\"}", NULL },
	{ "fight_problems", "fight.problems", TOOL_PASS, TRUE, FALSE,
	  "What will not work, in plain words, of one fighter or of all in the level, the worst first: no creature3d, no gun, a gun without air-gun3d, a shooter3d without person3d, no life3d, only one team, tracking off where somebody walks, smoke-hides off where something smokes.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; all fighters when absent\"}", NULL },
	{ "foot_list", "foot.list", TOOL_PASS, TRUE, FALSE,
	  "The nodes of the open level that walk on planted feet (walker3d) with what is on them, and the kinds of footwear that the engine knows.", "", NULL },
	{ "foot_info", "foot.info", TOOL_PASS, TRUE, FALSE,
	  "What footwear does: size, tread and hardness of the sole and, for asphalt dry and wet, ice, gravel, sand, loam, mud and snow, how deep it sinks, what it holds by the weight, how loud a walk and a sneaking step are and what walking there costs. Of a node, or of footwear by name.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only one who walks when absent\"},\"footwear\":{\"type\":\"string\",\"description\":\"A kind such as boot or tennis, a name or a *.footwear.yaml, instead of a node\"}", NULL },
	{ "foot_wear", "foot.wear", TOOL_PASS, FALSE, FALSE,
	  "Put footwear on a node; one without a walker3d gets one, so that its feet are planted, slip, sink, leave prints and are heard. One undo step.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only one who walks when absent\"},\"footwear\":{\"type\":\"string\",\"description\":\"bare, tennis, boot, dress, rubber, snowshoe, crampon, a name or a file\"}", "[\"footwear\"]" },
	{ "foot_problems", "foot.problems", TOOL_PASS, TRUE, FALSE,
	  "What will not work, in plain words, of one who walks or of all in the level: footwear that cannot be read, a load that nobody carries, no person or no living body beside the feet.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID; the selected or only one who walks when absent\"}", NULL },
	{ "vehicle_list", "vehicle.list", TOOL_PASS, TRUE, FALSE,
	  "The vehicles of the open level (nodes with a motor-vehicle3d), the things vehicle_create can add (cars with models, an empty chassis, road surfaces, towing parts) and the names vehicle-path can have.", "", NULL },
	{ "vehicle_info", "vehicle.info", TOOL_PASS, TRUE, FALSE,
	  "What the file of one vehicle says: mass, axles, which wheels are driven, what drives it (engine, electric motor and battery, or both) with torque and power over revs, gearbox; which systems are simulated and who says so; and findings: what will not work, worst first.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID of the vehicle or of a part of it; the selected or only one when absent\"}", NULL },
	{ "vehicle_create", "vehicle.create", TOOL_PASS, FALSE, FALSE,
	  "Add a vehicle, a road surface or a towing part as a new node, and select it. Ropes, winches and couplings go on the parent (or the active node) and lead to what else is selected. A car with a model brings its files along into the vehicles folder of the project; undo takes the node away and leaves the files.",
	  "\"kind\":{\"type\":\"string\",\"description\":\"From the items of vehicle_list, such as vehicle-hatchback or surface-ice\"},\"location\":" VEC3 ("metres; the ground, for a vehicle")
	  ",\"parent\":{\"type\":\"string\"}", "[\"kind\"]" },
	{ "vehicle_problems", "vehicle.problems", TOOL_PASS, TRUE, FALSE,
	  "What will not work, in plain words, of one vehicle or of all in the level: no dynamic body, no collider or one that reaches the road, a missing or wrong file, wheels whose names match nothing. Call it after building or changing a vehicle.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID of the vehicle or of a part of it; the selected or only one when absent\"}", NULL },
	{ "vehicle_systems", "vehicle.systems", TOOL_PASS, FALSE, FALSE,
	  "Read which systems of a vehicle are simulated, or change it: one switch (system with state), the preset, or both as one undo step. A switch of the vehicle counts before its preset, and that before the level.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID of the vehicle or of a part of it; the selected or only one when absent\"},\"system\":{\"type\":\"string\",\"description\":\"A name from the answer without it\"}"
	  ",\"state\":{\"type\":\"string\",\"enum\":[\"on\",\"off\",\"unsaid\"]},\"preset\":{\"type\":\"string\",\"enum\":[\"unsaid\",\"simple\",\"standard\",\"full\"]}", NULL },
	{ "vehicle_state", "vehicle.state", TOOL_PASS, TRUE, FALSE,
	  "What a vehicle does in the level that plays (windowed or headless editor, after play): speed, revs, gear, fuel, charge, motor torque and battery power (W) of an electric car or hybrid, its controls, and load, slip and grip of each wheel.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID of the vehicle or of a part of it; the selected or only one when absent\"}", NULL },
	{ "vehicle_drive", "vehicle.drive", TOOL_PASS, FALSE, FALSE,
	  "Set the controls of a vehicle in the level that plays; they stay until they are set again, and what is not named stays as it is. Answers like vehicle_state. The level itself does not change.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID of the vehicle or of a part of it; the selected or only one when absent\"},\"throttle\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1},\"brake\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1},\"steer\":{\"type\":\"number\",\"minimum\":-1,\"maximum\":1},\"clutch\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1},\"hand_brake\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1}"
	  ",\"mode\":{\"type\":\"string\",\"enum\":[\"park\",\"reverse\",\"neutral\",\"drive\",\"manual\"]},\"ignition\":{\"type\":\"boolean\"},\"starter\":{\"type\":\"boolean\"}"
	  ",\"lights\":{\"type\":\"string\",\"enum\":[\"off\",\"side\",\"low\",\"high\"]},\"indicator\":{\"type\":\"integer\",\"minimum\":-1,\"maximum\":1,\"description\":\"-1 left, 1 right\"},\"hazard\":{\"type\":\"boolean\"},\"horn\":{\"type\":\"boolean\"},\"wipers\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3},\"washer\":{\"type\":\"boolean\"}"
	  ",\"blower\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1},\"warmth\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1},\"screen\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1,\"description\":\"Share of the air that goes on the windscreen\"},\"recirculate\":{\"type\":\"boolean\"},\"cooler\":{\"type\":\"boolean\"},\"rear_heater\":{\"type\":\"boolean\"}", NULL },
	{ "vehicle_fault", "vehicle.fault", TOOL_PASS, FALSE, FALSE,
	  "Break or mend a part of a vehicle in the level that plays, such as cooling/hose, brakes/front-left, tires/rear-right or electric/fuse:horn. Without a name it only answers: broken (name and how badly, 0 to 1) and can_break (all names; only systems that are on have any, see vehicle_systems). The level itself does not change.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID of the vehicle or of a part of it; the selected or only one when absent\"},\"name\":{\"type\":\"string\",\"description\":\"One of can_break\"},\"amount\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1,\"description\":\"0 puts in a new one, 1 breaks it all; 1 when absent\"},\"repair\":{\"type\":\"boolean\",\"description\":\"Mend and refill everything first\"}", NULL },
	{ "vehicle_crash", "vehicle.crash", TOOL_PASS, TRUE, FALSE,
	  "Crash test of a vehicle of the level, in a hall of its own; the level does not change and need not play. Answers what slowed it down (g; a curve with a value each 10 ms), how much shorter each side is (m), what broke, and the loads on belted or unbelted dummies with the risk of a serious injury (0 to 1).",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID of the vehicle or of a part of it; the selected or only one when absent\"},\"speed\":{\"type\":\"number\",\"minimum\":9,\"maximum\":216,\"description\":\"km/h, 56\"},\"side\":{\"type\":\"string\",\"enum\":[\"front\",\"rear\",\"left\",\"right\"]}"
	  ",\"overlap\":{\"type\":\"number\",\"minimum\":0.1,\"maximum\":1,\"description\":\"How much of that side is hit, 1\"},\"from\":{\"type\":\"string\",\"enum\":[\"left\",\"right\"],\"description\":\"Which part of it, with overlap\"},\"into\":{\"type\":\"string\",\"enum\":[\"wall\",\"block\",\"vehicle\"],\"description\":\"vehicle: the same one, coming as fast\"}"
	  ",\"mass\":{\"type\":\"number\",\"description\":\"kg of a block, 1500\"},\"yields\":{\"type\":\"boolean\",\"description\":\"With a frame that crumples, true\"},\"belted\":{\"type\":\"boolean\",\"description\":\"true\"},\"seconds\":{\"type\":\"number\",\"minimum\":0.1,\"maximum\":5}", NULL },
	{ "vehicle_setup", "vehicle.setup", TOOL_PASS, FALSE, FALSE,
	  "What can be tuned on a vehicle (gears, springs, bars, tire pressure, differentials, engine, brakes, aids): each item with its group, unit, bounds, step, usual value and value now. set and reset change it: they write the *.setup.yaml of the vehicle, make one in setups/ when it has none, and a vehicle that plays has it at once. Undo does not bring back what was in the file.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID of the vehicle or of a part of it; the selected or only one when absent\"},\"set\":{\"type\":\"object\",\"description\":\"Names and values, as {\\\"axle:1/bar\\\":9,\\\"gearbox/final\\\":3.9}; a word for one with choices\"},\"reset\":{\"type\":[\"string\",\"boolean\"],\"description\":\"A name, or true for all; comes before set\"},\"file\":{\"type\":\"string\",\"description\":\"Write to this *.setup.yaml of the project instead, and use that from now on\"}", NULL },
	{ "vehicle_bench", "vehicle.bench", TOOL_PASS, TRUE, FALSE,
	  "Test bench for a vehicle of the level, without the level: sprint, quarter mile, top speed, braking, skid pad (g), step steer, consumption. Answers file (as the vehicle was built) and setup (with its setup and what set adds, which is not written). Takes about a second.",
	  "\"node\":{\"type\":\"string\",\"description\":\"Name, path or GUID of the vehicle or of a part of it; the selected or only one when absent\"},\"set\":{\"type\":\"object\",\"description\":\"Names and values, as {\\\"axle:1/bar\\\":9,\\\"gearbox/final\\\":3.9}; a word for one with choices\"},\"reset\":{\"type\":[\"string\",\"boolean\"],\"description\":\"A name, or true for all; comes before set\"}"
	  ",\"tests\":{\"type\":\"array\",\"items\":{\"type\":\"string\",\"enum\":[\"sprint\",\"top-speed\",\"brakes\",\"skid-pad\",\"step-steer\",\"cruise\",\"all\"]}},\"speed\":{\"type\":\"number\",\"description\":\"km/h to sprint to and brake from, 100\"},\"turn_speed\":{\"type\":\"number\",\"description\":\"km/h in the bend, 80\"},\"cruise_speed\":{\"type\":\"number\",\"description\":\"km/h, 100\"}"
	  ",\"friction\":{\"type\":\"number\",\"minimum\":0.05,\"maximum\":1.5,\"description\":\"Of the road: 1 dry, 0.6 wet\"},\"curves\":{\"type\":\"boolean\",\"description\":\"The pull and the power at the wheels for each gear too\"}", NULL },
	{ "vehicle_presets", "vehicle.presets", TOOL_PASS, TRUE, FALSE,
	  "Names of presets for motor-vehicle3d, drive-surface3d what hangs on vehicles (tow-anchor3d, tow-line3d, vehicle-winch3d, coupling3d), and who drives them (drive-line3d, motor-driver3d, machine-operator3d).",
	  "\"type\":{\"type\":\"string\",\"enum\":[\"motor-vehicle3d\",\"drive-surface3d\",\"tow-anchor3d\",\"tow-line3d\",\"vehicle-winch3d\",\"coupling3d\",\"drive-line3d\",\"motor-driver3d\",\"machine-operator3d\"]}", NULL },
	{ "vehicle_preset", "air.preset", TOOL_PASS, FALSE, FALSE,
	  "Apply a preset of vehicle_presets to a node's component. Undoable.",
	  NODE_ARG ",\"name\":{\"type\":\"string\"},\"component\":{\"type\":\"integer\",\"description\":\"Index, when several have it\"}",
	  "[\"node\",\"name\"]" },
	{ "vehicle_show", "vehicle.show", TOOL_PASS, FALSE, FALSE,
	  "Raise the Vehicle panel at a page, and show or hide the axles, wheels and centre of mass of the selected vehicle as lines in the viewport.",
	  "\"page\":{\"type\":\"string\",\"enum\":[\"file\",\"systems\",\"engine\",\"drive\",\"check\",\"faults\",\"crash\",\"tune\"]},\"lines\":{\"type\":\"boolean\"}", NULL },
	{ "ground_info", "ground.info", TOOL_PASS, TRUE, FALSE,
	  "The ground that gives of the open level (ground3d): area, width of its columns, soil and depth, beds (ground-patch3d), what it costs in memory, the file that holds what was shaped, kg of each soil before and now, a dry run that is shown, and findings: what will not work.",
	  "", NULL },
	{ "ground_probe", "ground.probe", TOOL_PASS, TRUE, FALSE,
	  "What lies at a place: height, layers from the top with soil, thickness and density, the hard floor, whether it was shaped, Pa at which it gives way, and how far a foot and the wheel of a car sink (m, estimates).",
	  "\"at\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2,\"description\":\"x and z in the world, metres\"}", "[\"at\"]" },
	{ "ground_problems", "ground.problems", TOOL_PASS, TRUE, FALSE,
	  "What will not work, in plain words: a second ground, beds without ground or beside it, a terrain that is missing, a shape that cannot be read or was made for other columns, too many columns. Call it after building or changing ground.",
	  "", NULL },
	{ "ground_items", "ground.items", TOOL_PASS, TRUE, FALSE,
	  "What ground_create can add: grounds and beds of each soil.",
	  "", NULL },
	{ "ground_create", "ground.create", TOOL_PASS, FALSE, FALSE,
	  "Add ground that gives, or a bed of another soil in it, as a new node, and select it. A bed brings a ground along when there is none.",
	  "\"kind\":{\"type\":\"string\",\"description\":\"From ground_items, such as ground-yard or ground-bed-mud\"},\"location\":" VEC3 ("metres; the surface") ",\"parent\":{\"type\":\"string\"}", "[\"kind\"]" },
	{ "ground_stroke", "ground.stroke", TOOL_PASS, FALSE, FALSE,
	  "Shape the ground with one stroke of a brush, as one undo step. What is shaped is the nature of the ground in a game (a reset goes back to it) and is written into a .rground file beside the level when that is saved; the level must have been saved once.",
	  "\"mode\":{\"type\":\"string\",\"enum\":[\"raise\",\"pour\",\"dig\",\"flatten\",\"smooth\",\"paint\",\"restore\"]},\"points\":{\"type\":\"array\",\"items\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2},\"description\":\"[[x,z],...] in the world\"}"
	  ",\"radius\":{\"type\":\"number\",\"description\":\"m\"},\"strength\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1},\"depth\":{\"type\":\"number\",\"description\":\"m that a dab adds or takes at full strength; for paint how thick\"}"
	  ",\"soil\":{\"type\":\"string\",\"enum\":[\"sand\",\"gravel\",\"loam\",\"clay\",\"mud\",\"snow\"]},\"height\":{\"type\":\"number\",\"description\":\"flatten: y; that of the first point when absent\"},\"settle\":{\"type\":\"boolean\",\"description\":\"Let steep places slide to rest, true\"}", "[\"mode\",\"points\"]" },
	{ "ground_clear", "ground.clear", TOOL_PASS, FALSE, TRUE,
	  "Forget all that was shaped: the ground is as its component and beds say. Undoable.",
	  "", NULL },
	{ "ground_try", "ground.try", TOOL_PASS, FALSE, FALSE,
	  "Dry run: fire a charge (charge, buried) or roll a wheel (to, load) and get the size of the crater or rut. The viewport shows it until ground_drop or the next stroke; the level does not change.",
	  "\"at\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2,\"description\":\"x and z in the world\"},\"charge\":{\"type\":\"number\",\"description\":\"kg of TNT\"},\"buried\":{\"type\":\"number\",\"description\":\"m under the surface\"},\"to\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2},\"load\":{\"type\":\"number\",\"description\":\"kg on the wheel\"}"
	  ",\"width\":{\"type\":\"number\",\"description\":\"m\"},\"pressure\":{\"type\":\"number\",\"description\":\"bar\"},\"passes\":{\"type\":\"integer\",\"minimum\":1}", "[\"at\"]" },
	{ "ground_drop", "ground.drop", TOOL_PASS, FALSE, FALSE,
	  "Drop what ground_try left.",
	  "", NULL },
	{ "ground_presets", "ground.presets", TOOL_PASS, TRUE, FALSE,
	  "Names of presets for ground3d and ground-patch3d.",
	  "\"type\":{\"type\":\"string\",\"enum\":[\"ground3d\",\"ground-patch3d\"]}", NULL },
	{ "ground_preset", "air.preset", TOOL_PASS, FALSE, FALSE,
	  "Apply a preset of ground_presets to a node's component. Undoable.",
	  NODE_ARG ",\"name\":{\"type\":\"string\"},\"component\":{\"type\":\"integer\",\"description\":\"Index, when several have it\"}", "[\"node\",\"name\"]" },
	{ "ground_show", "ground.show", TOOL_PASS, FALSE, FALSE,
	  "Raise the Ground panel at a page, pick a tool and set the brush, and show or hide where the ground and its beds end.",
	  "\"page\":{\"type\":\"string\",\"enum\":[\"brush\",\"here\",\"try\",\"ground\",\"check\"]},\"tool\":{\"type\":\"string\",\"enum\":[\"select\",\"raise\",\"pour\",\"dig\",\"flatten\",\"smooth\",\"paint\",\"restore\",\"charge\",\"wheel\"]}"
	  ",\"soil\":{\"type\":\"string\",\"enum\":[\"sand\",\"gravel\",\"loam\",\"clay\",\"mud\",\"snow\"]},\"radius\":{\"type\":\"number\"},\"strength\":{\"type\":\"number\"},\"depth\":{\"type\":\"number\"},\"lines\":{\"type\":\"boolean\"}", NULL },
	{ "life_info", "life.info", TOOL_PASS, TRUE, FALSE,
	  "What lives in the open level some seconds after it begins, worked out in a copy: the date and weather, every creature with its needs from 0 to 1, what it does and why in words, places with who uses them, regions with their counted animals, and findings: what is wrong, worst first (no life3d, unknown species or routines, nothing to eat or drink, places a routine names and nobody has). Call it after changing anything that lives.",
	  "\"hour\":{\"type\":\"number\",\"minimum\":0,\"maximum\":24,\"description\":\"Look at this hour instead of the level's own\"}"
	  ",\"seconds\":{\"type\":\"number\",\"minimum\":0,\"maximum\":60,\"description\":\"How long to wait before reading, 2\"}", NULL },
	{ "life_items", "life.items", TOOL_PASS, TRUE, FALSE,
	  "The things life_create can add: the life3d of the level, people, deer, wolves, dogs, regions, grass, water, food, beds, workplaces, shelters, doors.", "", NULL },
	{ "life_create", "life.create", TOOL_PASS, FALSE, FALSE,
	  "Add a creature or a place with defaults that work, as a new node, and select it. Adds the life3d of the level when it is missing. Undoable.",
	  "\"kind\":{\"type\":\"string\",\"description\":\"From life_items, such as life-deer\"},\"location\":" VEC3 ("metres; the ground, for a creature")
	  ",\"parent\":{\"type\":\"string\"}", "[\"kind\"]" },
	{ "life_presets", "life.presets", TOOL_PASS, TRUE, FALSE,
	  "Names of presets by component type, for parts of the living world.",
	  "\"type\":{\"type\":\"string\"}", NULL },
	{ "life_preset", "air.preset", TOOL_PASS, FALSE, FALSE,
	  "Apply a preset of life_presets to a node's component. Undoable.",
	  NODE_ARG ",\"name\":{\"type\":\"string\"},\"component\":{\"type\":\"integer\",\"description\":\"Index, when several have it\"}",
	  "[\"node\",\"name\"]" },
	{ "life_read", "life.read", TOOL_PASS, TRUE, FALSE,
	  "Read the mind of one creature (windowed or headless editor): its needs, what it does and why, what it has noticed and by which sense, what it remembers, whom it likes; in the level that plays, or two seconds after its beginning.",
	  "\"creature\":{\"type\":\"string\",\"description\":\"Name, node GUID, or #ID from life_info\"}", "[\"creature\"]" },
	{ "life_time", "life.time", TOOL_PASS, FALSE, FALSE,
	  "The time of day. While the level plays: go on to an hour (time only runs forward), skip hours, stop the clock, change how long a day takes. Else hour and day_length are an edit of the level that can be undone.",
	  "\"hour\":{\"type\":\"number\",\"minimum\":0,\"maximum\":23.99},\"skip\":{\"type\":\"number\",\"minimum\":0,\"description\":\"Hours\"}"
	  ",\"paused\":{\"type\":\"boolean\"},\"day_length\":{\"type\":\"number\",\"minimum\":1,\"description\":\"Seconds that a day takes\"}", NULL },
	{ "life_send", "life.send", TOOL_PASS, FALSE, FALSE,
	  "In the level that plays, send a creature somewhere whatever it wants; without a location it does what it wants again.",
	  "\"creature\":{\"type\":\"string\"},\"location\":" VEC3 ("metres") ",\"pace\":{\"type\":\"number\",\"description\":\"m/s; walks when not given\"}", "[\"creature\"]" },
	{ "life_need", "life.need", TOOL_PASS, FALSE, FALSE,
	  "In the level that plays, make a creature need something as if that many hours had passed since it had enough: hours 48 of food makes it starve, 0 fills it.",
	  "\"creature\":{\"type\":\"string\"},\"need\":{\"type\":\"string\",\"enum\":[\"food\",\"water\",\"sleep\"]},\"hours\":{\"type\":\"number\",\"minimum\":0}",
	  "[\"creature\",\"need\",\"hours\"]" },
	{ "life_show", "life.show", TOOL_PASS, FALSE, FALSE,
	  "Raise the Life panel at a page, choose the creature it is about, and what the viewport shows: wants (what each does and where it goes), senses, scent, land (places, herds, homes, regions) or fight (who fights, their prints, smoke; range, cover and foe of the selected one). Take a screenshot afterwards.",
	  "\"page\":{\"type\":\"string\",\"enum\":[\"level\",\"creatures\",\"places\",\"land\",\"check\"]}"
	  ",\"overlay\":{\"type\":\"string\",\"enum\":[\"none\",\"wants\",\"senses\",\"scent\",\"land\",\"fight\"]},\"creature\":{\"type\":\"string\"}"
	  ",\"hour\":{\"type\":\"number\",\"minimum\":0,\"maximum\":24,\"description\":\"Look at this hour; not while it plays\"}", NULL },
	{ "render_still", "render.still", TOOL_PASS, FALSE, FALSE,
	  "Path trace a photoreal picture of the open level (or of level) to a .png or .hdr, from a camera node, \"viewport\" (windowed editor), or position and target. Default: the level's active camera. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"output\":{\"type\":\"string\"},\"camera\":{\"type\":\"string\"}"
	  ",\"position\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3}"
	  ",\"target\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3}"
	  ",\"up\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3}"
	  ",\"fov\":{\"type\":\"number\",\"description\":\"Vertical degrees\"},\"ortho_height\":{\"type\":\"number\"}"
	  ",\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"}"
	  ",\"samples\":{\"type\":\"integer\",\"description\":\"Paths per pixel (64); 4 times as many halve the noise\"}"
	  ",\"time_limit\":{\"type\":\"number\",\"description\":\"Seconds\"},\"f_number\":{\"type\":\"number\"}"
	  ",\"focus_distance\":{\"type\":\"number\"},\"exposure\":{\"type\":\"number\",\"description\":\"Stops\"}"
	  ",\"tonemap\":{\"type\":\"string\",\"enum\":[\"none\",\"reinhard\",\"filmic\",\"aces\"]},\"denoise\":{\"type\":\"boolean\"}"
	  ",\"transparent\":{\"type\":\"boolean\"},\"max_bounces\":{\"type\":\"integer\"},\"seed\":{\"type\":\"integer\"}"
	  ",\"level\":{\"type\":\"string\",\"description\":\"Another .rlevel\"}", "[\"output\"]" },
	{ "render_sequence", "render.sequence", TOOL_PASS, FALSE, FALSE,
	  "Film a .rseq sequence in the open level to .mp4, .webm, .mov (ffmpeg), .gif, or a directory of PNGs (a name without extension). path_traced N uses the path tracer with N paths per pixel (needed without a window); otherwise the GPU draws it. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"sequence\":{\"type\":\"string\"},\"output\":{\"type\":\"string\"},\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"}"
	  ",\"fps\":{\"type\":\"number\"},\"from\":{\"type\":\"number\",\"description\":\"Seconds\"}"
	  ",\"to\":{\"type\":\"number\",\"description\":\"Seconds\"}"
	  ",\"motion_samples\":{\"type\":\"integer\",\"description\":\"Moments per frame, motion blur\"}"
	  ",\"lens_samples\":{\"type\":\"integer\",\"description\":\"Pictures per moment, depth of field\"}"
	  ",\"path_traced\":{\"type\":\"integer\"},\"supersampling\":{\"type\":\"integer\"}"
	  ",\"look\":{\"type\":\"string\",\"description\":\"Photo preset such as noir\"}"
	  ",\"letterbox\":{\"type\":\"number\",\"description\":\"Aspect such as 2.39\"},\"safe_areas\":{\"type\":\"boolean\"}"
	  ",\"post\":{\"type\":\"boolean\",\"description\":\"Run the level's post stack\"}"
	  ",\"resume\":{\"type\":\"boolean\",\"description\":\"Path traced images: keep finished frames\"}"
	  ",\"level\":{\"type\":\"string\"}", "[\"sequence\",\"output\"]" },
	{ "render_show", "render.show", TOOL_PASS, FALSE, FALSE,
	  "Show the Render panel.",
	  "\"mode\":{\"type\":\"string\",\"enum\":[\"still\",\"film\"]}", NULL },
	{ "texture_presets", "texture.presets", TOOL_PASS, TRUE, FALSE,
	  "The procedural texture presets (felt, ribbon, bill, feather, skin, metal, stone, wood) and their parameters.",
	  "", NULL },
	{ "texture_bake", "texture.bake", TOOL_PASS, FALSE, FALSE,
	  "Bake a procedural texture (a preset or a graph .yaml) to material maps and a .rmat in the directory output; with mesh onto that model's uvs. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"texture\":{\"type\":\"string\"},\"output\":{\"type\":\"string\",\"description\":\"Directory\"},\"name\":{\"type\":\"string\"}"
	  ",\"size\":{\"type\":\"integer\"},\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"}"
	  ",\"parameters\":{\"type\":\"object\",\"description\":\"Preset parameters by name: numbers, or colours\"}"
	  ",\"seed\":{\"type\":\"integer\"},\"samples\":{\"type\":\"integer\"},\"tileable\":{\"type\":\"boolean\"}"
	  ",\"mesh\":{\"type\":\"string\",\"description\":\"Model with uvs\"}", "[\"texture\",\"output\"]" },
	{ "backdrop_bake", "backdrop.bake", TOOL_PASS, FALSE, FALSE,
	  "Draw a sky with scenery as an equirectangular .hdr for the environment; the result gives the direction and colour of its sun. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"output\":{\"type\":\"string\",\"description\":\".hdr\"},\"preview\":{\"type\":\"string\",\"description\":\"Also this .png\"}"
	  ",\"sky\":{\"type\":\"string\",\"enum\":[\"clear\",\"cloudy\",\"overcast\",\"sunset\"]}"
	  ",\"scenery\":{\"type\":\"string\",\"enum\":[\"none\",\"forest\",\"meadow\",\"mountains\",\"city\",\"waterside\",\"studio\"]}"
	  ",\"width\":{\"type\":\"integer\"},\"time_of_day\":{\"type\":\"number\"},\"seed\":{\"type\":\"integer\"}"
	  ",\"latitude\":{\"type\":\"number\"},\"sun_heading\":{\"type\":\"number\"},\"cloud_cover\":{\"type\":\"number\"}"
	  ",\"haze\":{\"type\":\"number\"},\"snow\":{\"type\":\"number\"},\"exposure\":{\"type\":\"number\"},\"auto_exposure\":{\"type\":\"boolean\"}"
	  ",\"include_sun\":{\"type\":\"boolean\"},\"samples\":{\"type\":\"integer\"}", "[\"output\"]" },
	{ "sprite_bake", "sprite.bake", TOOL_PASS, FALSE, FALSE,
	  "Render a 3D model (.glb, .gltf, .obj, .vox, .qb, .rvoxel) and its animations as a pixel art sprite sheet (.rsprite and .png) from several directions. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"path\":{\"type\":\"string\"},\"output\":{\"type\":\"string\",\"description\":\".rsprite\"},\"directions\":{\"type\":\"integer\"}"
	  ",\"angles\":{\"type\":\"array\"},\"frame_width\":{\"type\":\"integer\"},\"frame_height\":{\"type\":\"integer\"}"
	  ",\"view\":{\"type\":\"string\",\"enum\":[\"side\",\"three-quarter\",\"isometric\",\"top-down\",\"custom\"]}"
	  ",\"pitch\":{\"type\":\"number\"},\"front\":{\"type\":\"number\"}"
	  ",\"clips\":{\"type\":\"array\",\"description\":\"Names, or {name, source, frames, fps, loop}; default every clip with 8 frames\"}"
	  ",\"palette\":{\"type\":\"string\",\"description\":\"Built-in name or file\"},\"palette_size\":{\"type\":\"integer\"}"
	  ",\"bands\":{\"type\":\"integer\"},\"dither\":{\"type\":\"number\"},\"shadows\":{\"type\":\"boolean\"}"
	  ",\"outline\":{\"type\":\"string\",\"enum\":[\"none\",\"outer\",\"inner\",\"selective-outer\",\"selective-inner\"]}"
	  ",\"outline_color\":{\"description\":\"#rrggbb, #rrggbbaa or [r,g,b,a] 0..255\"},\"pixels_per_unit\":{\"type\":\"number\"}"
	  ",\"light\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3}"
	  ",\"pivot\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3},\"normal_map\":{\"type\":\"boolean\"}"
	  ",\"emissive_map\":{\"type\":\"boolean\"}", "[\"path\",\"output\"]" },
	{ "generate_status", "generate.status", TOOL_PASS, TRUE, FALSE,
	  "Whether asset generation is on, with which generator, and what it makes. The user turns it on in the editor's preferences (asset-generator); it is off by default.",
	  "", NULL },
	{ "generate_start", "generate.start", TOOL_PASS, FALSE, FALSE,
	  "Generate a sprite, tile, texture, concept image or 3D model from a prompt with the configured generator, and save it with a provenance record in the directory output. Fails when generation is off. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"kind\":{\"type\":\"string\",\"enum\":[\"sprite\",\"tile\",\"texture\",\"concept\",\"model\"]},\"prompt\":{\"type\":\"string\"}"
	  ",\"output\":{\"type\":\"string\",\"description\":\"Directory\"},\"name\":{\"type\":\"string\"}"
	  ",\"negative_prompt\":{\"type\":\"string\"},\"style\":{\"type\":\"string\"},\"width\":{\"type\":\"integer\"}"
	  ",\"height\":{\"type\":\"integer\"},\"source_width\":{\"type\":\"integer\"},\"source_height\":{\"type\":\"integer\"}"
	  ",\"seed\":{\"type\":\"integer\"},\"model\":{\"type\":\"string\"},\"reference\":{\"type\":\"string\",\"description\":\"Image file\"}"
	  ",\"pixel_art\":{\"type\":\"boolean\"},\"pixel_colors\":{\"type\":\"integer\"},\"palette\":{\"type\":\"string\"}"
	  ",\"seamless\":{\"type\":\"boolean\"},\"trim\":{\"type\":\"boolean\"},\"licence\":{\"type\":\"string\"}", "[\"output\"]" },
	{ "pixel_new", "pixel.new", TOOL_PASS, FALSE, FALSE,
	  "Make a new pixel art file (.aseprite or .png) and open it. Refuses an existing file.",
	  "\"path\":{\"type\":\"string\"},\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"}"
	  ",\"palette\":{\"type\":\"string\",\"description\":\"Built-in palette name\"}", "[\"path\"]" },
	{ "pixel_open", "pixel.open", TOOL_PASS, FALSE, FALSE,
	  "Open pixel art (.aseprite, .ase, .png); returns size, frames, layers, tags.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file\"}", "[\"path\"]" },
	{ "pixel_show", "pixel.show", TOOL_PASS, FALSE, FALSE,
	  "Show the drawing tab of a picture.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"zoom\":{\"type\":\"number\",\"description\":\"Screen pixels per pixel, 0 fits\"},\"grid\":{\"type\":\"boolean\"}"
	  ",\"play\":{\"type\":\"boolean\"}", NULL },
	{ "pixel_info", "pixel.info", TOOL_PASS, TRUE, FALSE,
	  "A picture's size, frame durations, layers, tags, unsaved state and undo step.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}", NULL },
	{ "pixel_list", "pixel.list", TOOL_PASS, TRUE, FALSE,
	  "The open pictures.",
	  "", NULL },
	{ "pixel_get", "pixel.get", TOOL_PASS, TRUE, FALSE,
	  "Read pixels as text: rows of characters and a legend from character to colour ('.' is transparent). At most 128 x 128 at a time.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"at\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2}"
	  ",\"size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2},\"frame\":{\"type\":\"integer\"}"
	  ",\"layer\":{\"type\":\"integer\",\"description\":\"Only this layer\"}", NULL },
	{ "pixel_draw", "pixel.draw", TOOL_PASS, FALSE, FALSE,
	  "Draw on the active layer in one undo step: one operation, or several in ops. op rows {at, rows: ['..ab'], legend: {a: '#f00000'}} paints text ('.' leaves, '_' clears) and is the quickest way to draw a sprite; pixels {points}, stroke {points}, line {from, to}, rectangle and ellipse {at, size, filled}, fill {at, tolerance, contiguous}, gradient {from, to, color, color2, dither, radial}, image {image, at}. color 'none' erases.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"ops\":{\"type\":\"array\"},\"op\":{\"type\":\"string\"}"
	  ",\"color\":{\"description\":\"#rrggbb, #rrggbbaa or [r,g,b,a] 0..255\"}"
	  ",\"color2\":{\"description\":\"#rrggbb, #rrggbbaa or [r,g,b,a] 0..255\"}"
	  ",\"brush\":{\"type\":\"integer\",\"description\":\"Width in pixels\"}"
	  ",\"brush_shape\":{\"type\":\"string\",\"enum\":[\"square\",\"round\"]}"
	  ",\"pixel_perfect\":{\"type\":\"boolean\",\"description\":\"No corners in one pixel wide strokes\"}"
	  ",\"mirror\":{\"type\":\"string\",\"description\":\"x, y or xy\"},\"points\":{\"type\":\"array\"}"
	  ",\"from\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2}"
	  ",\"to\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2}"
	  ",\"at\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2}"
	  ",\"size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2},\"filled\":{\"type\":\"boolean\"}"
	  ",\"rows\":{\"type\":\"array\"},\"legend\":{\"type\":\"object\"},\"image\":{\"type\":\"string\"},\"tolerance\":{\"type\":\"number\"}"
	  ",\"contiguous\":{\"type\":\"boolean\"},\"dither\":{\"type\":\"string\"},\"radial\":{\"type\":\"boolean\"}", NULL },
	{ "pixel_select", "pixel.select", TOOL_PASS, FALSE, FALSE,
	  "Limit drawing and transforms to a selection: op all, none, invert, opaque, rectangle {at, size} or wand {at}; mode replace, add, subtract, intersect.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"op\":{\"type\":\"string\"},\"at\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2}"
	  ",\"size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2},\"mode\":{\"type\":\"string\"}"
	  ",\"tolerance\":{\"type\":\"number\"},\"contiguous\":{\"type\":\"boolean\"}", "[\"op\"]" },
	{ "pixel_transform", "pixel.transform", TOOL_PASS, FALSE, FALSE,
	  "Move {by: [dx,dy], copy}, flip-x, flip-y, rotate {degrees} or delete the selected pixels, or the whole layer without a selection.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"op\":{\"type\":\"string\"},\"by\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2}"
	  ",\"degrees\":{\"type\":\"number\"},\"copy\":{\"type\":\"boolean\"}", "[\"op\"]" },
	{ "pixel_layer", "pixel.layer", TOOL_PASS, FALSE, FALSE,
	  "Layers (0 is the bottom, default the active one): op add {name}, remove, duplicate, move {to}, select, or set {name, visible, locked, opacity, blend}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"op\":{\"type\":\"string\"},\"layer\":{\"type\":\"integer\"},\"to\":{\"type\":\"integer\"},\"name\":{\"type\":\"string\"}"
	  ",\"visible\":{\"type\":\"boolean\"},\"locked\":{\"type\":\"boolean\"},\"opacity\":{\"type\":\"number\"}"
	  ",\"blend\":{\"type\":\"string\"}", "[\"op\"]" },
	{ "pixel_frame", "pixel.frame", TOOL_PASS, FALSE, FALSE,
	  "Frames (from 0, default the current one): op add, duplicate, remove, move {to}, select, or set {duration in ms}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"op\":{\"type\":\"string\"},\"frame\":{\"type\":\"integer\"},\"to\":{\"type\":\"integer\"},\"duration\":{\"type\":\"integer\"}", "[\"op\"]" },
	{ "pixel_tag", "pixel.tag", TOOL_PASS, FALSE, FALSE,
	  "Name a run of frames, which becomes a clip of the sprite sheet: op add {name, from, to, direction forward|reverse|ping-pong|ping-pong-reverse, repeat} or remove.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"op\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"},\"from\":{\"type\":\"integer\"},\"to\":{\"type\":\"integer\"}"
	  ",\"direction\":{\"type\":\"string\"},\"repeat\":{\"type\":\"integer\"}", "[\"op\",\"name\"]" },
	{ "pixel_resize", "pixel.resize", TOOL_PASS, FALSE, FALSE,
	  "Change the canvas size of every frame without scaling; offset moves the contents.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"}"
	  ",\"offset\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2}", NULL },
	{ "pixel_palette", "pixel.palette", TOOL_PASS, FALSE, FALSE,
	  "The palette: op get, builtin {name; none lists them}, load {file}, extract {colors}, ramp {color, colors}, add {color}, set {index, color}, remove {index}, sort {sort}, remap {dither, strength} (the picture to the palette) or save {file}. remap true with a new palette also recolours the picture.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"op\":{\"type\":\"string\"},\"name\":{\"type\":\"string\"},\"file\":{\"type\":\"string\"},\"colors\":{\"type\":\"integer\"}"
	  ",\"color\":{\"description\":\"#rrggbb, #rrggbbaa or [r,g,b,a] 0..255\"},\"index\":{\"type\":\"integer\"}"
	  ",\"sort\":{\"type\":\"string\"},\"dither\":{\"type\":\"string\"},\"strength\":{\"type\":\"number\"},\"contrast\":{\"type\":\"number\"}"
	  ",\"hue_shift\":{\"type\":\"number\"},\"remap\":{\"type\":\"boolean\"}", NULL },
	{ "pixel_fix", "pixel.fix", TOOL_PASS, FALSE, FALSE,
	  "Repair the active layer in the current frame: op orphans, jaggies, alpha, background, thin-lines, or outline {kind outer|inner|selective-outer|selective-inner, color, corners}.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"op\":{\"type\":\"string\"},\"kind\":{\"type\":\"string\"}"
	  ",\"color\":{\"description\":\"#rrggbb, #rrggbbaa or [r,g,b,a] 0..255\"},\"corners\":{\"type\":\"boolean\"}"
	  ",\"size\":{\"type\":\"integer\"},\"width\":{\"type\":\"integer\"},\"tolerance\":{\"type\":\"number\"}", "[\"op\"]" },
	{ "pixel_cleanup", "pixel.cleanup", TOOL_PASS, FALSE, FALSE,
	  "Turn a generated or enlarged picture of pixel art into real pixels: finds the grid, takes one colour per cell, removes the background, reduces the colours. Starts a job: ask job_status with the returned job until state is done, then read result.",
	  "\"path\":{\"type\":\"string\"},\"output\":{\"type\":\"string\",\"description\":\".aseprite or .png\"}"
	  ",\"colors\":{\"type\":\"integer\"},\"palette\":{\"type\":\"string\"}"
	  ",\"grid\":{\"type\":\"number\",\"description\":\"Size of a pixel, 0 finds it\"}"
	  ",\"vote\":{\"type\":\"string\",\"enum\":[\"majority\",\"median\",\"center\"]},\"background\":{\"type\":\"boolean\"}"
	  ",\"alpha\":{\"type\":\"boolean\"},\"orphans\":{\"type\":\"boolean\"},\"jaggies\":{\"type\":\"boolean\"}"
	  ",\"outline\":{\"type\":\"string\"},\"outline_color\":{\"description\":\"#rrggbb, #rrggbbaa or [r,g,b,a] 0..255\"}"
	  ",\"dither\":{\"type\":\"string\"}", "[\"path\",\"output\"]" },
	{ "pixel_undo", "pixel.undo", TOOL_PASS, FALSE, FALSE,
	  "Undo the last change of a picture (not the level's undo).",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}", NULL },
	{ "pixel_redo", "pixel.redo", TOOL_PASS, FALSE, FALSE,
	  "Redo a picture's undone change.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}", NULL },
	{ "pixel_tool", "pixel.tool", TOOL_PASS, FALSE, FALSE,
	  "Read or set the drawing tab's tool and its options (not an edit).",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"tool\":{\"type\":\"string\"},\"color\":{\"description\":\"#rrggbb, #rrggbbaa or [r,g,b,a] 0..255\"}"
	  ",\"color2\":{\"description\":\"#rrggbb, #rrggbbaa or [r,g,b,a] 0..255\"},\"brush_size\":{\"type\":\"integer\"}"
	  ",\"brush_shape\":{\"type\":\"string\"},\"mirror\":{\"type\":\"string\"},\"filled\":{\"type\":\"boolean\"}"
	  ",\"contiguous\":{\"type\":\"boolean\"},\"pixel_perfect\":{\"type\":\"boolean\"},\"tile_x\":{\"type\":\"boolean\"}"
	  ",\"tile_y\":{\"type\":\"boolean\"},\"tolerance\":{\"type\":\"number\"},\"onion_before\":{\"type\":\"integer\"}"
	  ",\"onion_after\":{\"type\":\"integer\"}", NULL },
	{ "pixel_save", "pixel.save", TOOL_PASS, FALSE, FALSE,
	  "Save a picture, or save it as another .aseprite or .png. A PNG holds one layer and one frame.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"as\":{\"type\":\"string\"}", NULL },
	{ "pixel_export", "pixel.export", TOOL_PASS, FALSE, FALSE,
	  "Write a copy: the frame as .png, the animation as .gif, a sprite sheet with a clip per tag as .rsprite (and .png), or .aseprite.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"output\":{\"type\":\"string\"},\"scale\":{\"type\":\"integer\"}", "[\"output\"]" },
	{ "pixel_convert", "pixel.convert", TOOL_PASS, FALSE, FALSE,
	  "Convert between files without opening them: .aseprite to .rsprite, .gif or .png, or a sprite sheet .png with frame_size [w,h] to an animated .aseprite.",
	  "\"path\":{\"type\":\"string\"},\"output\":{\"type\":\"string\"}"
	  ",\"frame_size\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":2,\"maxItems\":2},\"scale\":{\"type\":\"integer\"}", "[\"path\",\"output\"]" },
	{ "pixel_close", "pixel.close", TOOL_PASS, FALSE, FALSE,
	  "Close a picture; force discards unsaved changes.",
	  "\"path\":{\"type\":\"string\",\"description\":\"An .aseprite, .ase or .png file (opened when needed); omit for the picture used last\"}"
	  ",\"force\":{\"type\":\"boolean\"}", NULL },
	/* 0.9.0 M6/M7 assetnew: asset creation */
	{ "asset_new", "asset.new", TOOL_PASS, FALSE, FALSE,
	  "Create a new asset file: kind is a document format nick (bt, fsm, particles, weather, mixer, tileset, sprite, water, nav-settings, material, ...) or terrain. path (project relative or absolute) or, without it, a free <name>.<ext> in the assets panel's folder. kind sprite with image writes an auto-sliced .rsprite of that image.",
	  "\"kind\":{\"type\":\"string\"}" "," MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"image\":{\"type\":\"string\"}", "[\"kind\"]" },
	/* 0.9.0 M8 debug: script debugger methods */
	{ "debug_state", "debug.state", TOOL_PASS, TRUE, FALSE,
	  "The script debugger's state: idle/running/paused, why it stopped (breakpoint, step, pause, exception, entry), where (path, line, language), the stop message and the DAP server (listening, port, clients).",
	  "", NULL },
	{ "debug_show", "debug.show", TOOL_PASS, FALSE, FALSE,
	  "Show and raise the Debug panel.",
	  "", NULL },
	{ "debug_breakpoints", "debug.breakpoints", TOOL_PASS, TRUE, FALSE,
	  "The breakpoints (of one file with path): id, path, line, condition, hit condition, log message, enabled, verified, hit count.",
	  MAT_PATH_ARG, NULL },
	{ "debug_set_breakpoint", "debug.set_breakpoint", TOOL_PASS, FALSE, FALSE,
	  "Set a breakpoint at path:line (replacing one there): condition (an expression in the script language), hit_condition (e.g. \">= 3\"), log_message (a log point: logs instead of stopping, {expr} interpolated), enabled. Returns the breakpoint.",
	  MAT_PATH_ARG "," "\"line\":{\"type\":\"integer\"}" "," "\"condition\":{\"type\":\"string\"}" "," "\"hit_condition\":{\"type\":\"string\"}" "," "\"log_message\":{\"type\":\"string\"}" "," "\"enabled\":{\"type\":\"boolean\"}", "[\"path\",\"line\"]" },
	{ "debug_remove_breakpoint", "debug.remove_breakpoint", TOOL_PASS, FALSE, TRUE,
	  "Remove the breakpoint at path:line.",
	  MAT_PATH_ARG "," "\"line\":{\"type\":\"integer\"}", "[\"path\",\"line\"]" },
	{ "debug_toggle_breakpoint", "debug.toggle_breakpoint", TOOL_PASS, FALSE, FALSE,
	  "Toggle a breakpoint at line of path (default the active tab), as a gutter click does.",
	  MAT_PATH_ARG "," "\"line\":{\"type\":\"integer\"}", "[\"line\"]" },
	{ "debug_clear_breakpoints", "debug.clear_breakpoints", TOOL_PASS, FALSE, TRUE,
	  "Remove every breakpoint (of one file with path).",
	  MAT_PATH_ARG, NULL },
	{ "debug_continue", "debug.continue", TOOL_PASS, FALSE, FALSE,
	  "Resume a paused script.",
	  "", NULL },
	{ "debug_pause", "debug.pause", TOOL_PASS, FALSE, FALSE,
	  "Pause the running script at its next line.",
	  "", NULL },
	{ "debug_step_over", "debug.step_over", TOOL_PASS, FALSE, FALSE,
	  "Step to the next line in the same frame.",
	  "", NULL },
	{ "debug_step_in", "debug.step_in", TOOL_PASS, FALSE, FALSE,
	  "Step into the call on the current line.",
	  "", NULL },
	{ "debug_step_out", "debug.step_out", TOOL_PASS, FALSE, FALSE,
	  "Run until the current frame returns.",
	  "", NULL },
	{ "debug_stop", "debug.stop", TOOL_PASS, FALSE, TRUE,
	  "End the debug session: clears the stop and detaches; play keeps running.",
	  "", NULL },
	{ "debug_stack", "debug.stack", TOOL_PASS, TRUE, FALSE,
	  "The paused call stack, innermost first: frame id, function name, path, line, column, language.",
	  "", NULL },
	{ "debug_scopes", "debug.scopes", TOOL_PASS, TRUE, FALSE,
	  "The scopes (locals, upvalues/closure, globals) of a frame (default the top): name and a variables reference.",
	  "\"frame\":{\"type\":\"integer\"}", NULL },
	{ "debug_variables", "debug.variables", TOOL_PASS, TRUE, FALSE,
	  "The variables under a reference from debug.scopes or a parent variable (tables, dicts, GObjects expand lazily; reference 0 = leaf).",
	  "\"reference\":{\"type\":\"integer\"}", "[\"reference\"]" },
	{ "debug_evaluate", "debug.evaluate", TOOL_PASS, FALSE, FALSE,
	  "Evaluate an expression in a paused frame (default the top) in the script's language; reference > 0 can be expanded with debug.variables.",
	  "\"expression\":{\"type\":\"string\"}" "," "\"frame\":{\"type\":\"integer\"}", "[\"expression\"]" },
	{ "debug_watches", "debug.watches", TOOL_PASS, TRUE, FALSE,
	  "The watch expressions with their current values (or errors).",
	  "", NULL },
	{ "debug_add_watch", "debug.add_watch", TOOL_PASS, FALSE, FALSE,
	  "Add a watch expression. Returns the watches.",
	  "\"expression\":{\"type\":\"string\"}", "[\"expression\"]" },
	{ "debug_remove_watch", "debug.remove_watch", TOOL_PASS, FALSE, FALSE,
	  "Remove a watch expression. Returns the watches.",
	  "\"expression\":{\"type\":\"string\"}", "[\"expression\"]" },
	{ "debug_dap_start", "debug.dap_start", TOOL_PASS, FALSE, FALSE,
	  "Start the Debug Adapter Protocol server for external debuggers (Emacs dape, VS Code): port 0 picks a free one, default the debug.dap-port setting (4711); host default 127.0.0.1. Returns {port}.",
	  "\"port\":{\"type\":\"integer\"}" "," "\"host\":{\"type\":\"string\"}", NULL },
	{ "debug_dap_stop", "debug.dap_stop", TOOL_PASS, FALSE, FALSE,
	  "Stop the DAP server (disconnects its clients).",
	  "", NULL },
	/* 0.9.0 M8 lsp: language server methods */
	{ "lsp_servers", "lsp.servers", TOOL_PASS, TRUE, FALSE,
	  "The configured language servers: language, command, whether the binary is installed (available, binary path), running and initialized.",
	  "", NULL },
	{ "lsp_status", "lsp.status", TOOL_PASS, TRUE, FALSE,
	  "The language server state of a file: its language, server, document version and diagnostic count.",
	  MAT_PATH_ARG, NULL },
	{ "lsp_diagnostics", "lsp.diagnostics", TOOL_PASS, TRUE, FALSE,
	  "The diagnostics the server published for a file: range, severity (error, warning, info, hint), message, source, code.",
	  MAT_PATH_ARG, NULL },
	{ "lsp_complete", "lsp.complete", TOOL_PASS, TRUE, FALSE,
	  "Completion items at a position (default the caret): label, LSP kind, detail, insert text.",
	  MAT_PATH_ARG "," "\"line\":{\"type\":\"integer\"}" "," "\"column\":{\"type\":\"integer\"}", NULL },
	{ "lsp_hover", "lsp.hover", TOOL_PASS, TRUE, FALSE,
	  "Hover text at a position (default the caret); contents null when there is none.",
	  MAT_PATH_ARG "," "\"line\":{\"type\":\"integer\"}" "," "\"column\":{\"type\":\"integer\"}", NULL },
	{ "lsp_definition", "lsp.definition", TOOL_PASS, FALSE, FALSE,
	  "Where the symbol at a position is defined; jump: true opens the first location in the code panel.",
	  MAT_PATH_ARG "," "\"line\":{\"type\":\"integer\"}" "," "\"column\":{\"type\":\"integer\"}" "," "\"jump\":{\"type\":\"boolean\"}", NULL },
	{ "lsp_references", "lsp.references", TOOL_PASS, TRUE, FALSE,
	  "Every reference to the symbol at a position.",
	  MAT_PATH_ARG "," "\"line\":{\"type\":\"integer\"}" "," "\"column\":{\"type\":\"integer\"}", NULL },
	{ "lsp_rename", "lsp.rename", TOOL_PASS, FALSE, FALSE,
	  "Rename the symbol at a position across the project: edits open files' buffers (one undo step per buffer). Returns {files, edits}.",
	  MAT_PATH_ARG "," "\"line\":{\"type\":\"integer\"}" "," "\"column\":{\"type\":\"integer\"}" "," "\"new_name\":{\"type\":\"string\"}", "[\"new_name\"]" },
	{ "lsp_format", "lsp.format", TOOL_PASS, FALSE, FALSE,
	  "Format a file with its language server (one undo step).",
	  MAT_PATH_ARG, NULL },
	{ "lsp_restart", "lsp.restart", TOOL_PASS, FALSE, FALSE,
	  "Restart the language server of a language (default every running one). Returns lsp_servers.",
	  "\"language\":{\"type\":\"string\"}", NULL },
	/* 0.9.0 M8 profiler: profiler capture methods */
	{ "profiler_set", "profiler.set", TOOL_PASS, FALSE, FALSE,
	  "Switch the profiler: enable, gpu (the GPU timer-query lane, when supported), paused, ring (frames kept, 8..4096).",
	  "\"enable\":{\"type\":\"boolean\"}" "," "\"gpu\":{\"type\":\"boolean\"}" "," "\"paused\":{\"type\":\"boolean\"}" "," "\"ring\":{\"type\":\"integer\"}", NULL },
	{ "profiler_capture", "profiler.capture", TOOL_PASS, FALSE, FALSE,
	  "Snapshot the last frames (default 120) of the ring into the panel's capture; with path also save it as .rprof.",
	  "\"frames\":{\"type\":\"integer\"}" "," MAT_PATH_ARG, NULL },
	{ "profiler_save", "profiler.save", TOOL_PASS, FALSE, FALSE,
	  "Save the panel's capture as a .rprof file (not-found without a capture).",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "profiler_load", "profiler.load", TOOL_PASS, FALSE, FALSE,
	  "Load a .rprof capture; it becomes the panel's capture and the panel shows it.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "profiler_frames", "profiler.frames", TOOL_PASS, TRUE, FALSE,
	  "Frame summaries (newest last) from the live ring or the capture: index, start, CPU and GPU time, event and counter counts.",
	  "\"source\":{\"type\":\"string\"}" "," "\"count\":{\"type\":\"integer\"}", NULL },
	{ "profiler_frame", "profiler.frame", TOOL_PASS, TRUE, FALSE,
	  "One frame in full (default the newest): threads, nested CPU section events (parent -1 = root), GPU lane events and counters.",
	  "\"source\":{\"type\":\"string\"}" "," "\"index\":{\"type\":\"integer\"}", NULL },
	{ "profiler_compare", "profiler.compare", TOOL_PASS, TRUE, FALSE,
	  "Compare two frames: per section name the inclusive time and calls in each, sorted by the largest difference.",
	  "\"source\":{\"type\":\"string\"}" "," "\"a\":{\"type\":\"integer\"}" "," "\"b\":{\"type\":\"integer\"}", "[\"a\",\"b\"]" },
	{ "profiler_view", "profiler.view", TOOL_PASS, FALSE, FALSE,
	  "Drive the profiler panel: mode timeline, flame, table or compare; the frame (and the compare frame) it shows; show presents the panel.",
	  "\"mode\":{\"type\":\"string\"}" "," "\"frame\":{\"type\":\"integer\"}" "," "\"compare\":{\"type\":\"integer\"}" "," "\"show\":{\"type\":\"boolean\"}", NULL },
	/* 0.9.0 M8 frame: frame debugger methods */
	{ "frame_capture", "frame.capture", TOOL_PASS, FALSE, FALSE,
	  "Arm a capture: the next viewport render records its draw calls (poll frame_status).",
	  "", NULL },
	{ "frame_status", "frame.status", TOOL_PASS, TRUE, FALSE,
	  "The capture state: armed, captured, call count, size, scrub position (-1 = full frame) and calls per pass.",
	  "", NULL },
	{ "frame_calls", "frame.calls", TOOL_PASS, TRUE, FALSE,
	  "The captured draw calls (of one pass), paged by offset and limit (default 200).",
	  "\"pass\":{\"type\":\"string\"}" "," "\"offset\":{\"type\":\"integer\"}" "," "\"limit\":{\"type\":\"integer\"}", NULL },
	{ "frame_call", "frame.call", TOOL_PASS, TRUE, FALSE,
	  "One draw call in full: what drew it (entity, node guid, mesh, material, shader), counts, colour, transform and the render state.",
	  "\"index\":{\"type\":\"integer\"}", "[\"index\"]" },
	{ "frame_scrub", "frame.scrub", TOOL_PASS, FALSE, FALSE,
	  "Show the frame up to call index (-1 = the full frame) in the viewport and the replay image.",
	  "\"index\":{\"type\":\"integer\"}", "[\"index\"]" },
	{ "frame_texture", "frame.texture", TOOL_PASS, FALSE, FALSE,
	  "Save a texture (GL id) or render target (target replay, shadow, depth, normal or ssao; replay = the partial frame at the scrub) as a PNG.",
	  MAT_PATH_ARG "," "\"id\":{\"type\":\"integer\"}" "," "\"target\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "frame_save", "frame.save", TOOL_PASS, FALSE, FALSE,
	  "Save the capture as a .rframe YAML file.",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "frame_load", "frame.load", TOOL_PASS, FALSE, FALSE,
	  "Load a .rframe capture to browse offline (scrub and replay need the live renderer).",
	  MAT_PATH_ARG, "[\"path\"]" },
	{ "frame_show", "frame.show", TOOL_PASS, FALSE, FALSE,
	  "Show and raise the Frame Debugger panel.",
	  "", NULL },
	/* 0.9.0 M8 script: tool script methods */
	{ "script_run", "script.run", TOOL_PASS, FALSE, FALSE,
	  "Run a tool script as one undo step (label names it): code in the language's persistent console context, or the file at path in a fresh one; language default from the file extension, else lua. Returns the result value, captured output and language.",
	  "\"code\":{\"type\":\"string\"}" "," MAT_PATH_ARG "," "\"language\":{\"type\":\"string\"}" "," "\"label\":{\"type\":\"string\"}", NULL },
	{ "script_languages", "script.languages", TOOL_PASS, TRUE, FALSE,
	  "The tool script languages and whether each is built in.",
	  "", NULL },
	{ "script_tools", "script.tools", TOOL_PASS, TRUE, FALSE,
	  "The tools registered by editor_scripts/ files: action id (script.tool.<name>), label, menu path, script, language, callback, shortcut.",
	  "", NULL },
	{ "script_run_tool", "script.run_tool", TOOL_PASS, FALSE, FALSE,
	  "Run a registered tool by its action id (script.tool.<name>).",
	  "\"id\":{\"type\":\"string\"}", "[\"id\"]" },
	{ "script_reload", "script.reload", TOOL_PASS, FALSE, FALSE,
	  "Re-run every <project>/editor_scripts/ file (re-registering their tools).",
	  "", NULL },
	{ "script_run_in_editor", "script.run_in_editor", TOOL_PASS, FALSE, FALSE,
	  "Make a node's script binding (index, default 0) tick while authoring (the run-in-editor property, like Godot's @tool); one undo step.",
	  NODE_ARG "," "\"index\":{\"type\":\"integer\"}" "," "\"enabled\":{\"type\":\"boolean\"}", "[\"node\",\"enabled\"]" },
	{ "script_editor_running", "script.editor_running", TOOL_PASS, TRUE, FALSE,
	  "The script bindings ticking in the editor (run-in-editor), with their last error.",
	  "", NULL },
	/* 0.9.0 M8 vscript: visual script methods */
	{ "vscript_create", "vscript.create", TOOL_PASS, FALSE, FALSE,
	  "Write a starter .rvscript (event.start wired to debug.log \"hello\") and refuse to overwrite. view is graph (default) or blocks. name, when set, is stored on the program. Does not open a tab.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"view\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "vscript_open", "vscript.open", TOOL_PASS, FALSE, FALSE,
	  "Open the file. view, when set, switches the program view key (one undo step) and shows that editor.",
	  MAT_PATH_ARG "," "\"view\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "vscript_get", "vscript.get", TOOL_PASS, TRUE, FALSE,
	  "The program snapshot. graph selects which graph's nodes, links and comments are listed and does not change the graph the canvas shows.",
	  MAT_PATH_ARG "," "\"graph\":{\"type\":\"string\"}", NULL },
	{ "vscript_node_types", "vscript.node_types", TOOL_PASS, TRUE, FALSE,
	  "The node catalogue. query is a case-sensitive substring of the type, title or description. category is an exact category name.",
	  "\"query\":{\"type\":\"string\"}" "," "\"category\":{\"type\":\"string\"}", NULL },
	{ "vscript_gi_search", "vscript.gi_search", TOOL_PASS, TRUE, FALSE,
	  "Search loaded typelibs (GLib, GObject, Gio, Libregnum, Graylib) for functions and methods. limit defaults to 50. available is false when this build has no GI repository.",
	  "\"query\":{\"type\":\"string\"}" "," "\"limit\":{\"type\":\"integer\"}", "[\"query\"]" },
	{ "vscript_add_node", "vscript.add_node", TOOL_PASS, FALSE, FALSE,
	  "Add a catalogue node. id is optional (a free id is chosen). params and inputs are applied before the undo step is recorded.",
	  MAT_PATH_ARG "," "\"graph\":{\"type\":\"string\"}" "," "\"type\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}" "," "\"x\":{\"type\":\"number\"}" "," "\"y\":{\"type\":\"number\"}" "," "\"params\":{\"type\":\"object\"}" "," "\"inputs\":{\"type\":\"object\"}", "[\"type\"]" },
	{ "vscript_remove_node", "vscript.remove_node", TOOL_PASS, FALSE, TRUE,
	  "Remove a node and the links that touch it.",
	  MAT_PATH_ARG "," "\"graph\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}", "[\"id\"]" },
	{ "vscript_set_node", "vscript.set_node", TOOL_PASS, FALSE, FALSE,
	  "Move a node, set parameters or literal inputs (null removes a key) and optionally rename it. Pins are recomputed.",
	  MAT_PATH_ARG "," "\"graph\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}" "," "\"x\":{\"type\":\"number\"}" "," "\"y\":{\"type\":\"number\"}" "," "\"params\":{\"type\":\"object\"}" "," "\"inputs\":{\"type\":\"object\"}" "," "\"rename\":{\"type\":\"string\"}", "[\"id\"]" },
	{ "vscript_connect", "vscript.connect", TOOL_PASS, FALSE, FALSE,
	  "Link node.pin to node.pin. Type-checked. Replaces the link into a data input or out of an exec output.",
	  MAT_PATH_ARG "," "\"graph\":{\"type\":\"string\"}" "," "\"from\":{\"type\":\"string\"}" "," "\"to\":{\"type\":\"string\"}", "[\"from\",\"to\"]" },
	{ "vscript_disconnect", "vscript.disconnect", TOOL_PASS, FALSE, FALSE,
	  "Remove that link. removed is false when it was not there, and nothing is recorded.",
	  MAT_PATH_ARG "," "\"graph\":{\"type\":\"string\"}" "," "\"from\":{\"type\":\"string\"}" "," "\"to\":{\"type\":\"string\"}", "[\"from\",\"to\"]" },
	{ "vscript_set_variable", "vscript.set_variable", TOOL_PASS, FALSE, FALSE,
	  "Create or replace a graph variable (type bool, int, float, string, object, list or any; default is the zero of that type when omitted). remove: true deletes it.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"type\":{\"type\":\"string\"}" "," "\"default\":{}" "," "\"remove\":{\"type\":\"boolean\"}", "[\"name\"]" },
	{ "vscript_add_subgraph", "vscript.add_subgraph", TOOL_PASS, FALSE, FALSE,
	  "Add a subgraph with subgraph.input and subgraph.output nodes. inputs and outputs are [{name, type}] interface pins.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"inputs\":{\"type\":\"array\"}" "," "\"outputs\":{\"type\":\"array\"}", "[\"name\"]" },
	{ "vscript_remove_subgraph", "vscript.remove_subgraph", TOOL_PASS, FALSE, TRUE,
	  "Remove a named subgraph. The main graph cannot be removed this way.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}", "[\"name\"]" },
	{ "vscript_add_comment", "vscript.add_comment", TOOL_PASS, FALSE, FALSE,
	  "Add a comment frame. width defaults to 240 and height to 120 when omitted.",
	  MAT_PATH_ARG "," "\"graph\":{\"type\":\"string\"}" "," "\"text\":{\"type\":\"string\"}" "," "\"x\":{\"type\":\"number\"}" "," "\"y\":{\"type\":\"number\"}" "," "\"width\":{\"type\":\"number\"}" "," "\"height\":{\"type\":\"number\"}" "," "\"color\":{\"type\":\"string\"}", "[\"text\"]" },
	{ "vscript_remove_comment", "vscript.remove_comment", TOOL_PASS, FALSE, TRUE,
	  "Remove a comment frame.",
	  MAT_PATH_ARG "," "\"graph\":{\"type\":\"string\"}" "," "\"id\":{\"type\":\"string\"}", "[\"id\"]" },
	{ "vscript_set_program", "vscript.set_program", TOOL_PASS, FALSE, FALSE,
	  "Set program fields that were given (one undo step) and return the snapshot.",
	  MAT_PATH_ARG "," "\"name\":{\"type\":\"string\"}" "," "\"description\":{\"type\":\"string\"}" "," "\"seed\":{\"type\":\"integer\"}" "," "\"step_budget\":{\"type\":\"integer\"}" "," "\"fixed_step\":{\"type\":\"number\"}", NULL },
	{ "vscript_select", "vscript.select", TOOL_PASS, FALSE, FALSE,
	  "Select those node ids on the canvas. An empty array clears the selection. Not an undo step. An unknown id is not-found.",
	  MAT_PATH_ARG "," "\"nodes\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}", "[\"nodes\"]" },
	{ "vscript_frame", "vscript.frame", TOOL_PASS, FALSE, FALSE,
	  "Fit the shown graph in the canvas (Home), or only the selected nodes (F) when selection is true. Returns the target view {zoom, x, y}. Not an undo step.",
	  MAT_PATH_ARG "," "\"selection\":{\"type\":\"boolean\"}" "," "\"animate\":{\"type\":\"boolean\"}", NULL },
	{ "vscript_palette", "vscript.palette", TOOL_PASS, FALSE, FALSE,
	  "Open the Add Node picker under the toolbar chip, as clicking Add Node does, or close it when open is false. category opens that top-level row's submenu (such as Math). Returns {open, entries}. Not an undo step.",
	  MAT_PATH_ARG "," "\"open\":{\"type\":\"boolean\"}" "," "\"category\":{\"type\":\"string\"}", NULL },
	{ "vscript_validate", "vscript.validate", TOOL_PASS, TRUE, FALSE,
	  "Validate the program. ok is false when any issue has error severity. Read-only.",
	  MAT_PATH_ARG, NULL },
	{ "vscript_run", "vscript.run", TOOL_PASS, TRUE, FALSE,
	  "Run a copy of the unsaved program headless: event.start, then frames updates (default 1, dt default 1/60), then the named custom event with args. variables overlay the copy and are not saved. steps is the sum of each dispatch. time is completed frames times dt. ok false is still a successful IPC reply.",
	  MAT_PATH_ARG "," "\"frames\":{\"type\":\"integer\"}" "," "\"dt\":{\"type\":\"number\"}" "," "\"event\":{\"type\":\"string\"}" "," "\"args\":{\"type\":\"array\"}" "," "\"variables\":{\"type\":\"object\"}", NULL },
	{ "vscript_live", "vscript.live", TOOL_PASS, TRUE, FALSE,
	  "Running LrgScriptingGraph instances whose path is this file. hits counts executions of main-graph nodes. paused_at is omitted when nothing is paused.",
	  MAT_PATH_ARG, NULL },
	{ "vscript_breakpoint", "vscript.breakpoint", TOOL_PASS, FALSE, FALSE,
	  "Set a node breakpoint for this file's path, including instances already running. graph is accepted and ignored (breakpoints are by node id and path).",
	  MAT_PATH_ARG "," "\"graph\":{\"type\":\"string\"}" "," NODE_ARG "," "\"enabled\":{\"type\":\"boolean\"}", "[\"node\",\"enabled\"]" },
	{ "vscript_continue", "vscript.continue", TOOL_PASS, FALSE, FALSE,
	  "Resume paused instances of this file. resumed is how many were paused.",
	  MAT_PATH_ARG, NULL },
	{ "vscript_save", "vscript.save", TOOL_PASS, FALSE, FALSE,
	  "Save the open document.",
	  MAT_PATH_ARG, NULL },
	/* 0.9.0 M8 memory: memory profiler methods */
	{ "memory_status", "memory.status", TOOL_PASS, TRUE, FALSE,
	  "Whether instance counts are on, how many types are tracked, whether an asset manager is attached, and a hint.",
	  "", NULL },
	{ "memory_types", "memory.types", TOOL_PASS, TRUE, FALSE,
	  "Live type rows. sort is count (default, descending), bytes or name. filter is a case-sensitive substring and does not change totals. limit defaults to 200.",
	  "\"filter\":{\"type\":\"string\"}" "," "\"limit\":{\"type\":\"integer\"}" "," "\"sort\":{\"type\":\"string\"}", NULL },
	{ "memory_resources", "memory.resources", TOOL_PASS, TRUE, FALSE,
	  "Cached asset resources. kind filters to one known kind; an unknown kind is invalid-params.",
	  "\"kind\":{\"type\":\"string\"}", NULL },
	{ "memory_snapshot", "memory.snapshot", TOOL_PASS, FALSE, FALSE,
	  "Store a snapshot in the panel. id is m1, m2, ... time is microseconds.",
	  "\"label\":{\"type\":\"string\"}", NULL },
	{ "memory_snapshots", "memory.snapshots", TOOL_PASS, TRUE, FALSE,
	  "The stored snapshots.",
	  "", NULL },
	{ "memory_diff", "memory.diff", TOOL_PASS, TRUE, FALSE,
	  "Diff snapshot from against to (default a fresh live snapshot that is not stored; result to is \"live\"). Zero deltas are omitted. limit defaults to 200.",
	  "\"from\":{\"type\":\"string\"}" "," "\"to\":{\"type\":\"string\"}" "," "\"limit\":{\"type\":\"integer\"}", "[\"from\"]" },
	{ "memory_clear_snapshots", "memory.clear_snapshots", TOOL_PASS, FALSE, TRUE,
	  "Drop every stored snapshot. removed is the count.",
	  "", NULL },
	{ "memory_history", "memory.history", TOOL_PASS, TRUE, FALSE,
	  "Sample ring, oldest first. interval is 1. samples 0 returns empty arrays.",
	  "\"type\":{\"type\":\"string\"}" "," "\"samples\":{\"type\":\"integer\"}", NULL },
	{ "memory_show", "memory.show", TOOL_PASS, FALSE, FALSE,
	  "Show and raise the Memory panel. shown is false when the panel was never docked.",
	  "", NULL },
	/* 0.9.0 M8 network: network stats methods */
	{ "network_stats", "network.stats", TOOL_PASS, TRUE, FALSE,
	  "Totals, per-second rates over window (default 10) and per-peer and per-message rows. An unknown peer is not-found.",
	  "\"peer\":{\"type\":\"string\"}" "," "\"window\":{\"type\":\"integer\"}", NULL },
	{ "network_history", "network.history", TOOL_PASS, TRUE, FALSE,
	  "One series, oldest first. metric is bytes_in, bytes_out, packets_in, packets_out, rtt or lost (dashes or underscores). interval is 1.",
	  "\"peer\":{\"type\":\"string\"}" "," "\"type\":{\"type\":\"string\"}" "," "\"metric\":{\"type\":\"string\"}" "," "\"seconds\":{\"type\":\"integer\"}", "[\"metric\"]" },
	{ "network_enable", "network.enable", TOOL_PASS, FALSE, FALSE,
	  "Turn the collector on or off and pin that choice.",
	  "\"enabled\":{\"type\":\"boolean\"}", "[\"enabled\"]" },
	{ "network_reset", "network.reset", TOOL_PASS, FALSE, TRUE,
	  "Clear the collector's counters.",
	  "", NULL },
	{ "network_show", "network.show", TOOL_PASS, FALSE, FALSE,
	  "Show and raise the Network panel.",
	  "", NULL },
	/* 0.9.0 M10: PO, gizmo, letterbox, merge, collab, scenes, VCS */
	{ "po_extract", "po.extract", TOOL_PASS, TRUE, FALSE,
	  "Extract @key, tr() and _() translation keys from source text.",
	  "\"text\":{\"type\":\"string\"}", "[\"text\"]" },
	{ "po_pseudo", "po.pseudo", TOOL_PASS, TRUE, FALSE,
	  "Wrap text in a qps-ploc pseudolocale string.",
	  "\"text\":{\"type\":\"string\"}", "[\"text\"]" },
	{ "po_import", "po.import", TOOL_PASS, TRUE, FALSE,
	  "Import a gettext .po file and return one id's translation.",
	  "\"path\":{\"type\":\"string\"},\"id\":{\"type\":\"string\"}", "[\"path\",\"id\"]" },
	{ "po_export", "po.export", TOOL_PASS, FALSE, FALSE,
	  "Write one string into a gettext .po file.",
	  "\"path\":{\"type\":\"string\"},\"id\":{\"type\":\"string\"},\"text\":{\"type\":\"string\"}", "[\"path\",\"id\",\"text\"]" },
	{ "gizmo_apply", "gizmo.apply", TOOL_PASS, FALSE, FALSE,
	  "Snap, drop, align, distribute or surface-snap the selection.",
	  "\"op\":{\"type\":\"string\"},\"axis\":{\"type\":\"number\"},\"value\":{\"type\":\"number\"}", "[\"op\"]" },
	{ "gizmo_pivot", "gizmo.pivot", TOOL_PASS, FALSE, FALSE,
	  "Set the transform pivot to active, median, bounds or cursor.",
	  "\"mode\":{\"type\":\"string\"}", "[\"mode\"]" },
	{ "gizmo_cursor", "gizmo.cursor", TOOL_PASS, FALSE, FALSE,
	  "Set the cursor pivot point.",
	  "\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"},\"z\":{\"type\":\"number\"}", "[\"x\",\"y\",\"z\"]" },
	{ "gizmo_origin", "gizmo.origin", TOOL_PASS, TRUE, FALSE,
	  "The current gizmo origin.",
	  "", NULL },
	{ "view_letterbox", "view.letterbox", TOOL_PASS, TRUE, FALSE,
	  "Fit a game-view preset inside a panel, preserving aspect.",
	  "\"preset\":{\"type\":\"string\"},\"w\":{\"type\":\"number\"},\"h\":{\"type\":\"number\"}", "[\"preset\",\"w\",\"h\"]" },
	{ "merge_level", NULL, TOOL_MERGE, FALSE, FALSE,
	  "Three-way merge a .rlevel by GUID. Writes the result into ours. Conflicts keep ours and are listed. Does not need a running editor.",
	  "\"base\":{\"type\":\"string\"},\"ours\":{\"type\":\"string\"},\"theirs\":{\"type\":\"string\"}", "[\"base\",\"ours\",\"theirs\"]" },
	{ "collab_apply", "collab.apply", TOOL_PASS, FALSE, FALSE,
	  "Apply one multi-user edit. Last writer wins. Older revisions are stale. A lock held by someone else is rejected.",
	  "\"user\":{\"type\":\"string\"},\"guid\":{\"type\":\"string\"},\"revision\":{\"type\":\"integer\"},\"prop\":{\"type\":\"string\"},\"value\":{\"type\":\"string\"}", "[\"user\",\"guid\",\"revision\",\"prop\",\"value\"]" },
	{ "collab_get", "collab.get", TOOL_PASS, TRUE, FALSE,
	  "Read one property from the shared op log.",
	  "\"guid\":{\"type\":\"string\"},\"prop\":{\"type\":\"string\"}", "[\"guid\",\"prop\"]" },
	{ "collab_lock", "collab.lock", TOOL_PASS, FALSE, FALSE,
	  "Lock a node for one user.",
	  "\"user\":{\"type\":\"string\"},\"guid\":{\"type\":\"string\"}", "[\"user\",\"guid\"]" },
	{ "collab_unlock", "collab.unlock", TOOL_PASS, FALSE, FALSE,
	  "Release a node lock.",
	  "\"user\":{\"type\":\"string\"},\"guid\":{\"type\":\"string\"}", "[\"user\",\"guid\"]" },
	{ "collab_cursor", "collab.cursor", TOOL_PASS, FALSE, FALSE,
	  "Record a user's presence cursor.",
	  "\"user\":{\"type\":\"string\"},\"x\":{\"type\":\"number\"},\"y\":{\"type\":\"number\"},\"z\":{\"type\":\"number\"}", "[\"user\",\"x\",\"y\",\"z\"]" },
	{ "collab_presence", "collab.presence", TOOL_PASS, TRUE, FALSE,
	  "Users who have a cursor in this session.",
	  "", NULL },
	{ "scenes_list", "scenes.list", TOOL_PASS, TRUE, FALSE,
	  "Open scenes and which one is active.",
	  "", NULL },
	{ "scenes_open", "scenes.open", TOOL_PASS, FALSE, FALSE,
	  "Open a level and make it the active scene.",
	  "\"path\":{\"type\":\"string\"}", "[\"path\"]" },
	{ "scenes_active", "scenes.active", TOOL_PASS, FALSE, FALSE,
	  "Switch the active scene by index and load it.",
	  "\"index\":{\"type\":\"integer\"}", "[\"index\"]" },
	{ "vcs_diff", "vcs.diff", TOOL_PASS, TRUE, FALSE,
	  "git diff HEAD of the project.",
	  "", NULL },
	{ "vcs_log", "vcs.log", TOOL_PASS, TRUE, FALSE,
	  "The last 20 commits.",
	  "", NULL },
	{ "vcs_commit", "vcs.commit", TOOL_PASS, FALSE, FALSE,
	  "Stage everything and commit. The author is libregnum.",
	  "\"message\":{\"type\":\"string\"}", "[\"message\"]" },
	{ "vcs_locks", "vcs.locks", TOOL_PASS, TRUE, FALSE,
	  "git lfs locks. A missing git-lfs is not an error; available is false.",
	  "", NULL },
	{ "vcs_magit", "vcs.magit", TOOL_PASS, TRUE, FALSE,
	  "The Emacs form that opens Magit. Libregnum does not start Emacs.",
	  "", NULL },
	/* m67e-generated: end */
	{ "call_method", NULL, TOOL_RAW, FALSE, TRUE,
	  "Escape hatch: call any editor IPC method (see docs/editor/ipc-protocol.org or the methods list) with raw params.",
	  "\"method\":{\"type\":\"string\"},\"params\":{\"type\":\"object\"}", "[\"method\"]" },
};

static const gchar *instructions =
	"Tools for the libregnum level/scene/world editor. Start with editor_info and get_tree. "
	"Nodes are addressed by GUID or by slash path from the top of the level (\"House/Door\"). "
	"Every edit is undoable (undo/redo) and marks the level dirty; call save_level to write it. "
	"Transforms: location in metres, rotation_degrees as Euler XYZ degrees, scale per axis; primitives "
	"are 1 m unit shapes. Use validate_level after bulk edits, screenshot to look at the result (windowed "
	"editors only), play to test in the editor (stop restores the level), and run_action for any menu "
	"command (list_actions). Lighting: mark geometry static_lighting, set lights' bake_mode, add probe-volume "
	"nodes, then bake_start and poll bake_progress.";

typedef struct
{
	const ToolSpec *spec;
	LrgCtlCallFunc  call;
	LrgCtlLaterFunc later;       /* NULL for a bridge, which may wait */
	gpointer        call_data;
} ToolContext;

guint
lrg_ctl_mcp_n_tools (void)
{
	return G_N_ELEMENTS (tools);
}

const gchar *
lrg_ctl_mcp_tool_name (guint index)
{
	return (index < G_N_ELEMENTS (tools)) ? tools[index].name : NULL;
}

const gchar *
lrg_ctl_mcp_tool_description (guint index)
{
	return (index < G_N_ELEMENTS (tools)) ? tools[index].description : NULL;
}

/* ==========================================================================
 * Results
 * ========================================================================== */

static McpToolResult *
error_result (const gchar *message)
{
	McpToolResult *r = mcp_tool_result_new (TRUE);

	mcp_tool_result_add_text (r, message);
	return r;
}

static McpToolResult *
json_result (JsonNode *node)
{
	g_autoptr(JsonGenerator) gen = json_generator_new ();
	g_autofree gchar        *text = NULL;
	McpToolResult           *r = mcp_tool_result_new (FALSE);

	/* level.serialize returns YAML text: hand it over as-is. */
	if (node != NULL && JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_STRING)
	{
		mcp_tool_result_add_text (r, json_node_get_string (node));
		return r;
	}

	json_generator_set_root (gen, node);
	json_generator_set_pretty (gen, TRUE);
	text = json_generator_to_data (gen, NULL);
	mcp_tool_result_add_text (r, text);
	return r;
}

static JsonObject *
copy_object (JsonObject *src)
{
	JsonObject *out = json_object_new ();
	GList      *members, *l;

	if (src == NULL)
		return out;
	members = json_object_get_members (src);
	for (l = members; l != NULL; l = l->next)
		json_object_set_member (out, l->data, json_node_copy (json_object_get_member (src, l->data)));
	g_list_free (members);
	return out;
}

/* ==========================================================================
 * Special tools
 * ========================================================================== */

static McpToolResult *
tool_create (ToolContext *ctx,
             JsonObject  *args)
{
	static const gchar *transform[] = { "location", "rotation_degrees", "rotation", "scale" };
	g_autoptr(JsonObject) create = copy_object (args);
	g_autoptr(JsonObject) set = json_object_new ();
	g_autoptr(JsonNode)   created = NULL;
	g_autoptr(GError)     error = NULL;
	gsize                 i;

	/* node.create takes name/parent/kind/primitive; the transform follows. */
	for (i = 0; i < G_N_ELEMENTS (transform); i++)
		if (json_object_has_member (create, transform[i]))
		{
			json_object_set_member (set, transform[i], json_node_copy (json_object_get_member (create, transform[i])));
			json_object_remove_member (create, transform[i]);
		}

	created = ctx->call ("node.create", create, ctx->call_data, &error);
	if (created == NULL)
		return error_result (error->message);
	if (json_object_get_size (set) == 0 || !JSON_NODE_HOLDS_OBJECT (created))
		return json_result (created);

	json_object_set_string_member (set, "node", json_object_get_string_member (json_node_get_object (created), "guid"));
	json_object_set_boolean_member (set, "merge", TRUE);
	{
		g_autoptr(JsonNode) updated = ctx->call ("node.set", set, ctx->call_data, &error);

		if (updated == NULL)
			return error_result (error->message);
		return json_result (updated);
	}
}

/* screenshot is a deferred tool: when the MCP server runs inside the
 * editor, its handler runs on the editor's main loop, and a window
 * capture is only written after the next frame. Blocking here would
 * stop that frame from ever being drawn, so the reply is sent from a
 * timeout once the file exists. */
typedef struct
{
	McpToolCall *call;
	gchar       *dir;
	gchar       *path;
	gint         tries;
	goffset      last_size;
} ShotWait;

static void
shot_wait_free (ShotWait *w)
{
	g_clear_object (&w->call);
	if (w->path != NULL)
		g_unlink (w->path);
	if (w->dir != NULL)
		g_rmdir (w->dir);
	g_free (w->path);
	g_free (w->dir);
	g_free (w);
}

static void
shot_reply (ShotWait      *w,
            McpToolResult *r)
{
	if (!mcp_tool_call_is_completed (w->call) && !mcp_tool_call_is_cancelled (w->call))
		mcp_tool_call_return_result (w->call, r);
	mcp_tool_result_unref (r);
}

static gboolean
shot_poll (gpointer user_data)
{
	ShotWait          *w = user_data;
	GStatBuf           st;
	g_autofree gchar  *data = NULL;
	g_autofree gchar  *b64 = NULL;
	g_autoptr(GError)  error = NULL;
	gsize              len = 0;
	McpToolResult     *r;

	/* Wait for the file, then for its size to settle. */
	if (g_stat (w->path, &st) != 0 || st.st_size == 0 || st.st_size != w->last_size)
	{
		w->last_size = (g_stat (w->path, &st) == 0) ? st.st_size : -1;
		if (++w->tries < 80)
			return G_SOURCE_CONTINUE;
		shot_reply (w, error_result ("The screenshot was not written (is the editor windowed and drawing?)"));
		shot_wait_free (w);
		return G_SOURCE_REMOVE;
	}

	if (!g_file_get_contents (w->path, &data, &len, &error))
		r = error_result (error->message);
	else
	{
		b64 = g_base64_encode ((const guchar *) data, len);
		r = mcp_tool_result_new (FALSE);
		mcp_tool_result_add_image (r, b64, "image/png");
	}
	shot_reply (w, r);
	shot_wait_free (w);
	return G_SOURCE_REMOVE;
}

static void
handle_screenshot (McpServer   *server,
                   McpToolCall *call,
                   gpointer     user_data)
{
	ToolContext          *ctx = user_data;
	JsonObject           *args = mcp_tool_call_get_arguments (call);
	g_autoptr(JsonObject) params = json_object_new ();
	g_autoptr(JsonNode)   res = NULL;
	g_autoptr(GError)     error = NULL;
	ShotWait             *w = g_new0 (ShotWait, 1);

	w->call = g_object_ref (call);
	w->last_size = -1;
	w->dir = g_dir_make_tmp ("lrgeditor-shot-XXXXXX", NULL);
	if (w->dir == NULL)
	{
		shot_reply (w, error_result ("Cannot create a temporary directory"));
		shot_wait_free (w);
		return;
	}
	w->path = g_build_filename (w->dir, "shot.png", NULL);
	json_object_set_string_member (params, "path", w->path);
	json_object_set_boolean_member (params, "window",
	                                args != NULL && json_object_has_member (args, "window") &&
	                                json_object_get_boolean_member (args, "window"));

	res = ctx->call ("view.screenshot", params, ctx->call_data, &error);
	if (res == NULL)
	{
		shot_reply (w, error_result (error->message));
		shot_wait_free (w);
		return;
	}
	g_timeout_add (25, shot_poll, w);
}

static McpToolResult *
tool_sessions (void)
{
	g_autoptr(GPtrArray) sessions = lrg_ctl_list_sessions ();
	g_autoptr(JsonNode)  node = json_node_new (JSON_NODE_ARRAY);
	JsonArray           *arr = json_array_new ();
	guint                i;

	for (i = 0; i < sessions->len; i++)
	{
		LrgCtlSession *s = g_ptr_array_index (sessions, i);
		JsonObject    *o = json_object_new ();

		json_object_set_string_member (o, "socket", s->socket);
		json_object_set_int_member (o, "pid", s->pid);
		json_object_set_string_member (o, "project", s->project != NULL ? s->project : "");
		json_object_set_string_member (o, "level", s->level != NULL ? s->level : "");
		json_array_add_object_element (arr, o);
	}
	json_node_take_array (node, arr);
	return json_result (node);
}

/* lrgeditor beside this process, else the one on PATH. */
static gchar *
mcp_find_lrgeditor (void)
{
	g_autofree gchar *exe = lrg_portable_exe_path ();
	g_autofree gchar *dir = NULL;
	gchar            *beside;

	if (exe != NULL)
	{
		dir = g_path_get_dirname (exe);
		beside = g_build_filename (dir, "lrgeditor", NULL);
		if (g_file_test (beside, G_FILE_TEST_IS_EXECUTABLE))
			return beside;
		g_free (beside);
	}
	return g_find_program_in_path ("lrgeditor");
}

static const gchar *
mcp_arg (JsonObject  *arguments,
         const gchar *key)
{
	if (arguments == NULL || !json_object_has_member (arguments, key))
		return NULL;
	if (!JSON_NODE_HOLDS_VALUE (json_object_get_member (arguments, key)))
		return NULL;
	if (json_node_get_value_type (json_object_get_member (arguments, key)) != G_TYPE_STRING)
		return NULL;
	return json_object_get_string_member (arguments, key);
}

/* Three-way merge without an editor session. */
static McpToolResult *
tool_merge (JsonObject *arguments)
{
	const gchar          *base = mcp_arg (arguments, "base");
	const gchar          *ours = mcp_arg (arguments, "ours");
	const gchar          *theirs = mcp_arg (arguments, "theirs");
	g_autofree gchar     *bin = NULL;
	g_autofree gchar     *err_text = NULL;
	g_autoptr(GError)     error = NULL;
	g_autoptr(JsonNode)   node = NULL;
	gchar                *argv[6];
	gint                  status = 0;
	JsonObject           *o;
	JsonArray            *conflicts;
	gchar               **lines = NULL;
	guint                 i;

	if (base == NULL || ours == NULL || theirs == NULL)
		return error_result ("base, ours and theirs are required");
	bin = mcp_find_lrgeditor ();
	if (bin == NULL)
		return error_result ("lrgeditor is not installed");
	argv[0] = bin;
	argv[1] = (gchar *) "--merge";
	argv[2] = (gchar *) base;
	argv[3] = (gchar *) ours;
	argv[4] = (gchar *) theirs;
	argv[5] = NULL;
	if (!g_spawn_sync (NULL, argv, NULL, 0, NULL, NULL, NULL, &err_text, &status, &error))
		return error_result (error->message);
	if (!g_spawn_check_wait_status (status, &error))
		return error_result (error != NULL ? error->message : "merge failed");

	o = json_object_new ();
	conflicts = json_array_new ();
	if (err_text != NULL)
		lines = g_strsplit (err_text, "\n", -1);
	for (i = 0; lines != NULL && lines[i] != NULL; i++)
		if (g_str_has_prefix (lines[i], "conflict: "))
			json_array_add_string_element (conflicts, lines[i] + strlen ("conflict: "));
	g_strfreev (lines);
	json_object_set_boolean_member (o, "ok", TRUE);
	json_object_set_array_member (o, "conflicts", conflicts);
	node = json_node_new (JSON_NODE_OBJECT);
	json_node_take_object (node, o);
	return json_result (node);
}

/* ==========================================================================
 * Dispatch
 * ========================================================================== */

/* What a tool asks of the editor: FALSE with @out_result when it needs nothing, or
 * is asked in the wrong way. */
static gboolean
plan_tool (ToolContext    *ctx,
           JsonObject     *arguments,
           gchar         **method,
           JsonObject    **params,
           McpToolResult **out_result)
{
	const ToolSpec *spec = ctx->spec;

	switch (spec->kind)
	{
	case TOOL_CREATE:
		*out_result = tool_create (ctx, arguments);
		return FALSE;
	case TOOL_SESSIONS:
		*out_result = tool_sessions ();
		return FALSE;
	case TOOL_PLAY:
		{
			const gchar *cmd = (arguments != NULL && json_object_has_member (arguments, "command"))
			                   ? json_object_get_string_member (arguments, "command") : "state";

			if (g_strcmp0 (cmd, "start") != 0 && g_strcmp0 (cmd, "stop") != 0 && g_strcmp0 (cmd, "pause") != 0 &&
			    g_strcmp0 (cmd, "step") != 0 && g_strcmp0 (cmd, "state") != 0)
			{
				*out_result = error_result ("command must be start, pause, step, stop or state");
				return FALSE;
			}
			*method = g_strconcat ("play.", cmd, NULL);
			*params = json_object_new ();
		}
		break;
	case TOOL_RUN:
		*method = g_strdup ((arguments != NULL && json_object_has_member (arguments, "stop") &&
		                     json_object_get_boolean_member (arguments, "stop")) ? "run.stop" : "run.start");
		*params = json_object_new ();
		break;
	case TOOL_MERGE:
		*out_result = tool_merge (arguments);
		return FALSE;
	case TOOL_RAW:
		if (arguments == NULL || !json_object_has_member (arguments, "method"))
		{
			*out_result = error_result ("method is required");
			return FALSE;
		}
		*method = g_strdup (json_object_get_string_member (arguments, "method"));
		*params = (json_object_has_member (arguments, "params") &&
		           JSON_NODE_HOLDS_OBJECT (json_object_get_member (arguments, "params")))
		          ? copy_object (json_object_get_object_member (arguments, "params")) : json_object_new ();
		break;
	default:
		*method = g_strdup (spec->method);
		*params = copy_object (arguments);
		break;
	}
	return TRUE;
}

static McpToolResult *
handle_tool (McpServer   *server,
             const gchar *name,
             JsonObject  *arguments,
             gpointer     user_data)
{
	ToolContext          *ctx = user_data;
	g_autoptr(GError)     error = NULL;
	g_autoptr(JsonNode)   result = NULL;
	g_autoptr(JsonObject) params = NULL;
	g_autofree gchar     *method = NULL;
	McpToolResult        *done = NULL;

	if (!plan_tool (ctx, arguments, &method, &params, &done))
		return done;
	result = ctx->call (method, params, ctx->call_data, &error);
	if (result == NULL)
		return error_result (error != NULL ? error->message : "the call failed");
	return json_result (result);
}

/* The answer to a deferred tool; takes the call. */
static void
on_later (JsonNode     *result,
          const GError *error,
          gpointer      user_data)
{
	g_autoptr(McpToolCall)   call = user_data;
	McpToolResult           *done = result != NULL ? json_result (result)
	                                               : error_result (error != NULL ? error->message : "the call failed");

	if (!mcp_tool_call_is_completed (call) && !mcp_tool_call_is_cancelled (call))
		mcp_tool_call_return_result (call, done);
	mcp_tool_result_unref (done);
}

/* A tool whose method may take long, inside the editor: its handler runs on the
 * editor's main loop, which goes on until the answer is there. */
static void
handle_tool_later (McpServer   *server,
                   McpToolCall *call,
                   gpointer     user_data)
{
	ToolContext              *ctx = user_data;
	g_autoptr(JsonObject)     params = NULL;
	g_autofree gchar         *method = NULL;
	McpToolResult            *done = NULL;

	if (!plan_tool (ctx, mcp_tool_call_get_arguments (call), &method, &params, &done))
	{
		mcp_tool_call_return_result (call, done);
		mcp_tool_result_unref (done);
		return;
	}
	ctx->later (method, params, ctx->call_data, on_later, g_object_ref (call));
}

static JsonNode *
build_schema (const ToolSpec *spec)
{
	g_autofree gchar     *text = g_strdup_printf ("{\"type\":\"object\",\"properties\":{%s}%s%s}",
	                                              spec->properties,
	                                              spec->required != NULL ? ",\"required\":" : "",
	                                              spec->required != NULL ? spec->required : "");
	g_autoptr(JsonParser) parser = json_parser_new ();
	g_autoptr(GError)     error = NULL;

	if (!json_parser_load_from_data (parser, text, -1, &error))
		g_error ("bad schema for %s: %s", spec->name, error->message);
	return json_node_copy (json_parser_get_root (parser));
}

McpServer *
lrg_ctl_mcp_server_new (LrgCtlCallFunc  call,
                        LrgCtlLaterFunc later,
                        gpointer        call_data)
{
	McpServer *server = mcp_server_new (LRG_CTL_MCP_SERVER_NAME, LRG_EDITORCTL_VERSION);
	gsize      i;

	mcp_server_set_instructions (server, instructions);
	for (i = 0; i < G_N_ELEMENTS (tools); i++)
	{
		g_autoptr(JsonNode) schema = build_schema (&tools[i]);
		g_autoptr(McpTool)  tool = mcp_tool_new (tools[i].name, tools[i].description);
		ToolContext        *ctx = g_new0 (ToolContext, 1);

		mcp_tool_set_input_schema (tool, schema);
		mcp_tool_set_read_only_hint (tool, tools[i].read_only);
		mcp_tool_set_destructive_hint (tool, tools[i].destructive);
		mcp_tool_set_open_world_hint (tool, FALSE);
		ctx->spec = &tools[i];
		ctx->call = call;
		ctx->later = later;
		ctx->call_data = call_data;
		if (tools[i].kind == TOOL_SCREENSHOT)
			mcp_server_add_deferred_tool (server, tool, handle_screenshot, ctx, g_free);
		else if (later != NULL && (tools[i].kind == TOOL_RAW || lrg_ctl_takes_long (tools[i].method)))
			mcp_server_add_deferred_tool (server, tool, handle_tool_later, ctx, g_free);
		else
			mcp_server_add_tool (server, tool, handle_tool, ctx, g_free);
	}
	return server;
}
