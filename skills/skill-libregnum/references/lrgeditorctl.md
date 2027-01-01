# lrgeditorctl reference

`lrgeditorctl` controls running `lrgeditor` sessions the way kubectl controls a cluster: `lrgeditorctl [flags] VERB [RESOURCE] [NAME...] [key=value...]`. It talks to the editor's JSON-lines IPC socket (one connection per call, so editor restarts are harmless), starts instantly, and needs no display.

## Sessions

Editors listen on `$XDG_RUNTIME_DIR/libregnum/editor-PID.sock` (or `--socket` / `$LRG_EDITOR_SOCKET`). `lrgeditorctl sessions` lists live ones (stale sockets are skipped); the newest is used unless `-s` says otherwise.

| Flag | Meaning |
|------|---------|
| `-s, --session SESSION` | Socket path, PID, or any substring of the project or level path (`-s arena`) |
| `-o, --output FORMAT` | `yaml`, `json`, `table`, `wide` (extra columns, e.g. GUIDs), `name` (`node/PATH` lines) |
| `--timeout SEC` | Reply timeout (default 10) |
| `-h, --help`, `--license`, `-v, --version` | |

Exit status: 0 success, 1 the editor reported an error (unknown node, failed save, validation errors), 2 usage error.

## Reading

| Command | Shows |
|---------|-------|
| `get nodes` | Flat table: PATH KIND VISIBLE LOCKED CHILDREN (+GUID with `-o wide`); `-o yaml/json` gives the nested tree |
| `get node PATH [PATH...]` | Full node(s) as YAML: guid, name, path, location, rotation (radians), scale, visible, locked, is_2d, visual {kind, primitive, asset, color, roughness, metallic, params}, components, scripts, children |
| `describe node PATH` | Same, recursive (children included) |
| `get selection` | Selected nodes (PRIMARY marked) |
| `get info` | pid, project, level, name, dirty, nodes, undo, redo, tool, space, snap..., selection, clients |
| `get project` | Manifest: root, name, default_level, game_output, run_command, scripts_dir, asset_dirs |
| `get actions` | Every editor action: ID LABEL SHORTCUT ENABLED (+CATEGORY CHECKED wide) |
| `get problems` | Validation: SEVERITY CODE PATH MESSAGE |
| `get assets [--type TYPE]` | Project files with their asset type |
| `get history` | Undo steps (done) and redo steps |
| `get view` | Viewport camera |
| `get state` | UI state: open menu/dialog, nav mode, rects, last input |
| `get play` | Play-in-editor state |
| `get methods` | Every IPC method name |
| `logs [--tail N] [-w]` | Editor log (console); `-w` follows |
| `events [TYPE...]` | Stream events as JSON lines (`-o yaml` for YAML docs): changed, selection, level, saved, tool, log, play, run |

Resource aliases: `node`/`no` = nodes, `sel` = selection, `action`, `problem`, `asset`, `editor`/`level` = info, `ui` = state, `session`.

## Changing nodes

Node names are slash paths from the top of the level (`Props/Crate`) or GUIDs. Values: `1,2,3` is a vector, `true`/`false`, numbers, `null`, JSON (`'{"a":1}'`), otherwise a string.

| Command | Effect |
|---------|--------|
| `create node NAME [--parent P] [--kind K] [--primitive SHAPE] [--index N] [key=value...]` | New node; trailing assignments set its transform/flags in the same undo step |
| `set node PATH key=value...` | `name`, `location`, `rotation_degrees`, `rotation` (radians), `scale`, `visible`, `locked`, `visual='{...}'` |
| `rename node PATH NEW_NAME` | |
| `move node PATH [--parent P] [--index N] [--keep-world]` | No `--parent` moves to the top level |
| `duplicate node PATH` | Copy with children next to the original |
| `delete node PATH...` | With children (undoable) |
| `edit node PATH` | Opens the editable fields as YAML in `$VISUAL`, else `$EDITOR`, else `vi` (arguments allowed, e.g. `emacsclient -t`); applies on save; no change or an empty file cancels |
| `apply -f FILE` / `apply -f -` | YAML (multi-document with `---`) or JSON (object or array). Each document needs `node:`; existing nodes are updated, missing ones are created (with missing parents, like `mkdir -p`) using `kind:`/`primitive:` then updated |
| `select PATH... [--add]`, `select --clear` | Editor selection |

Kinds: `none`, `primitive`, `mesh-asset`, `sprite`, `tilemap`, `light`, `camera`, `audio-emitter`. Primitives: `cube`, `uv-sphere`, `ico-sphere`, `plane`, `cylinder`, `cone`, `torus`, `circle`, `grid`, `rectangle-2d`, `circle-2d` (unit-sized, 1 m). Visual fields: `kind`, `primitive`, `asset` (project-relative path), `color` `[r,g,b,a]` 0..1, `roughness`, `metallic`, `params {}`; `color`/`roughness`/`metallic` may be nested under `material`.

Apply file example:

```yaml
node: Props/Crate
primitive: cube
location: [2, 0.5, -3]
rotation_degrees: [0, 45, 0]
scale: [1, 1, 1]
visual:
  material:
    color: [0.6, 0.4, 0.2, 1]
---
node: Props/Lantern
kind: light
location: [2, 2, -3]
```

Round trip: `lrgeditorctl get node Props/Crate -o yaml > crate.yaml`, edit, `lrgeditorctl apply -f crate.yaml` (the `guid` key is ignored; `node:` is required, add it or use `edit`).

## Editor operations

| Command | Effect |
|---------|--------|
| `run ACTION` | Any editor action (`run` alone lists them): e.g. `view.frame-all`, `view.top`, `edit.select-all`, `node.group`, `tool.rotate`, `view.toggle-2d`, `file.save` |
| `undo`, `redo` | |
| `save [PATH]` | Write the level (PATH = save as) |
| `reload` | Re-read the level from disk |
| `open LEVEL [--force]`, `new [NAME] [--force]` | `--force` discards unsaved changes |
| `validate` | Problems; exit 1 if any are errors |
| `play [start\|pause\|step\|stop\|state]`, `stop` | Play-in-editor; stop restores the level exactly |
| `game start\|stop` | Run the game as a process with the project's run command (output in `logs`) |
| `view top\|front\|right\|bottom\|back\|left\|persp\|all` | Camera presets; `view focus PATH`; `view set position=x,y,z target=x,y,z orthographic=true ortho_height=10` |
| `screenshot FILE.png [--window]` | Viewport (or whole window) as PNG; needs a windowed editor |
| `tiles NODE [paint\|rect\|fill\|pick\|configure key=value...]` | Print a tilemap grid or paint it: `tiles Ground configure width=16 height=8`, `tiles Ground paint tile=3 'points=[[0,0],[7,0]]' brush=2`, `tiles Ground fill x=0 y=0 tile=1` |
| `timeline [list\|get NAME\|add NAME\|rm NAME\|key NAME NODE key=value...\|play [NAME]\|stop\|seek TIME [NAME]\|state]` | Keyframes: `timeline key Door Props/Door time=1 channel=rotation.y value=1.57 easing=ease-in-out-sine` |
| `thumbnail PATH` | Generate (if needed) and print an asset's cached thumbnail PNG |
| `notify MESSAGE [--level LEVEL]` | Toast in the editor; LEVEL is `info` (default), `success`, `warning` or `error` (`0`-`3` also work; anything else exits 2) |
| `meta get PATH`, `meta set PATH key=value... [guid=G]` | An asset's `.meta` sidecar (`asset.meta.*`): `meta set assets/crate.png filter=point max-size=512`; all or nothing, `null` resets a setting |
| `vcs [PATH]` (alias `git`) | Git branch and files that are not clean (`-o wide` adds the badge letter); with PATH, that file's or folder's status |
| `prefab overrides\|apply\|revert\|relink\|unlink NODE [keys=a,b] [path=P]`, `prefab sync [PATH]` | Linked prefab instances: `prefab apply Props/Crate keys=transform/scale` writes the override into the prefab and syncs the other instances |
| `view layout single\|split-h\|split-v\|quad`, `view render-mode MODE [viewport=N]`, `view overlay NAME on\|off [viewport=N]` | Viewport layout, render mode (lit, unlit, wireframe, normals, lighting-only) and overlays; without an argument they print the current state |
| `inspector list\|get\|set\|reset\|state\|apply-override\|revert-override [NODE] [NAME] [key=value...]` | The inspector: `inspector set Props/Crate scale section=transform value=2,2,2`; several nodes via `nodes='["A","B"]'` is one undo step |
| `hierarchy reveal\|rename NODE [NEW_NAME]`, `hierarchy filter TEXT`, `hierarchy state` | The hierarchy panel |
| `asset reveal\|duplicate\|trash PATH`, `asset rename PATH NAME`, `asset move PATH DEST`, `asset orphans [trash=true]` | Asset files with their `.meta` (GUIDs kept on rename and move) |
| `code open PATH[:LINE]`, `code list`, `code save [PATH]` | The built-in code editor panel |
| `profiler [frames=N] [enable=true\|false]` | Profiler sections as a table |
| `data list`, `data open PATH` | Data editors (input maps, locales, sound banks, themes, HUD/UI layouts, dialog trees, dungeons); `list` is a FORMAT/DIRTY/ISSUES/ERRORS/PATH table |
| `data get [PATH] [AT]`, `data set [PATH] AT VALUE`, `data edit [PATH] OP AT [key=value...]` | Read and change a document by YAML path (`/actions/jump/bindings/0/key`); PATH is optional (default: the focused data editor) and is recognised as the file when it does not start with `/` or is an existing file. `data set /title Gate`; `data edit add_key /actions key=fire 'yaml={bindings: []}'`; ops: insert (index, yaml), move (from, to), add_key (key, yaml, position), rename_key (old, new), remove |
| `data undo\|redo\|validate\|save\|reload\|close\|reveal [PATH] [AT] [key=value...]` | Per-file history; `validate` exits 1 on errors; `save save_as=FILE`; `close --force` discards unsaved edits; `reveal AT` shows the node like clicking an issue. All of them work against `lrgeditor --headless` |
| `palette [commands\|files] [QUERY]`, `preferences [PAGE]` | Open the command palette / quick-open, or the preferences dialog (e.g. `preferences keybindings`) for the human |
| `call METHOD [key=value...]` or `call METHOD '{json}'` | Any IPC method (see `get methods`) |
| `quit [--force]` | Close the editor |
| `mcp` | Serve MCP on stdio (see mcp.md) |
| `completion bash` | `source <(lrgeditorctl completion bash)`; installed to `share/bash-completion/completions` |

## Scripting patterns

```bash
# Every light, by path
lrgeditorctl get nodes -o json | yq -p json '.. | select(.kind? == "light") | .name'

# Raise everything under Props by 1 m (GUIDs stay valid while paths change)
for guid in $(lrgeditorctl get nodes -o wide | awk '$1 ~ /^Props\// { print $NF }')
do
	loc="$(lrgeditorctl get node "${guid}" -o json | yq -p json -o csv '.location')"
	IFS=, read -r x y z <<<"${loc}"
	lrgeditorctl set node "${guid}" "location=${x},$(awk "BEGIN{print ${y}+1}"),${z}"
done

# CI gate on a level, no window needed
lrgeditor --validate levels/arena.rlevel

# React to saves
lrgeditorctl events saved | while read -r line; do echo "saved: ${line}"; done
```

## 0.9.0 rendering verbs
Positionals fill named params in order; file args are sent absolute when they exist in cwd, else resolved against the project; VALUE/INDEX/FROM/TO/LEVEL/ENABLED parse like assignment values (JSON, numbers, true/false, null, a,b,c vectors, on/off); extra key=value pass through; output YAML (-o json). Bad sub-command: usage, exit 2.
- material open|create|get|save PATH; material create PATH [parent=P] [shading_model=lit|unlit|custom] [shader=S]; material variant PATH [DEST]; material set PATH KEY VALUE; material revert PATH KEY; material preview PATH [sphere|cube|plane] [rotate=BOOL]; material assign NODE PATH; material list (alias mat)
- shader create PATH [lit=BOOL] | shader compile|diagnostics|uniforms|reload PATH
- shadergraph open|create|get|validate|glsl|save PATH; shadergraph types; shadergraph add PATH TYPE [id= x= y=]; remove PATH ID; connect PATH FROM FROM_PORT TO TO_PORT; disconnect PATH TO TO_PORT; param PATH ID KEY VALUE; input PATH ID PORT VALUE|null (alias sg)
- env [get] | env set KEY VALUE | env reset | env bake [--wait] | env progress | env show
- post types | post open|get|save|assign PATH | post create PATH [preset=default|empty] | post add PATH TYPE [index=N] | post remove PATH INDEX | post move PATH FROM TO | post set PATH INDEX KEY VALUE | post preview [PATH] on|off | post look PATH [viewport=N]
- lod get NODE | lod force NODE LEVEL|auto
- view layers [MASK|all|none|0xHEX] | view layers LAYER on|off [viewport=N]; view render-mode|mode MODE (10 modes)
Examples: lrgeditorctl material set materials/steel.rmat metallic 1; lrgeditorctl env set fog.density 0.02 && lrgeditorctl env bake --wait; lrgeditorctl post add looks/night.rpost vignette; lrgeditorctl view mode light-complexity viewport=1

## 0.9.0 bake, sequence, 2D skeleton, animation and clip verbs
- bake [get] | bake set KEY VALUE | bake reset | bake start [--wait] [save=false] | bake progress | bake cancel | bake save [DIR] | bake clear | bake evaluate [X Y Z [NX NY NZ]] | bake preview on|off | bake page N | bake show
- seq list|open PATH|create PATH [length= fps= play_mode=]|get|set|add-track KIND [binding=]|add-key TRACK TIME [VALUE] [channel=]|set-key TRACK key=N|at=T ...|add-section TRACK START name=|remove ...|bind NODE|play|scrub TIME|save [save_as=]|undo [redo=true]|from-timeline TL PATH   (path=P for a sequence other than the open one)
- timeline tangent NODE TIME MODE [name=TL channel=C slope=S]  (MODE eased|auto|user|broken|linear|constant)
- skel2d create|open|get|save PATH; add-bone PATH NAME; set-bone|remove-bone PATH BONE; add-slot PATH NAME BONE; set-slot|remove-slot PATH SLOT; draw-order PATH '[..]'; attach|detach|mesh|auto-weights PATH SLOT NAME; paint-weights PATH SLOT NAME BONE X Y; skin|clip PATH NAME OP; key PATH TARGET CHANNEL TIME; play|mode PATH; pick PATH X Y
- anim open|create|get|enter|preview|validate|save PATH; add-layer|remove-layer|add-state|remove-state|set-state PATH NAME; add-transition|set-transition|remove-transition PATH FROM TO; add-param PATH NAME TYPE; remove-param PATH NAME; set-param PATH NAME VALUE; blend-tree PATH STATE
- bonemap open|create|get|auto-fill|rules|models|preview|save PATH; bonemap set PATH SOURCE TARGET|null
- clip list|info|preview MODEL [CLIP]; clip morph MODEL TARGET WEIGHT
Examples: lrgeditorctl bake set samples 256 && lrgeditorctl bake start --wait; lrgeditorctl bake evaluate 0 0.01 0 0 1 0

## Physics verbs (0.9.0)
- `physics [get] | add-body [KIND] [shape=auto|KIND|none] | remove-body | set-body K=V.. | add-shape [KIND] [fit=true] [K=V..] | remove-shape I | set-shape I K=V.. | move-shape I TO | add-joint [KIND] [--target N] [K=V..] | remove-joint I | set-joint I K=V.. | fit [I] [--kind K] | overlay [NAME..|+NAME|-NAME] [viewport=N] | state | show` (acts on `--node/-n NODE`, default the primary selection; K=V go into `values`)
- `physics layers [get] | name I NAME|- | collide A B on|off | settings [K=V..] | reset [empty=true] | open`
- `physasset open|get|stabilize|save PATH | create PATH [model= total_mass= radius_ratio=] | model PATH MODEL | add-part PATH BONE [K=V..] | set-part PATH PART K=V.. | remove-part|select PATH PART | generate PATH [total_mass= radius_ratio=] | exclude|unexclude PATH A B | set PATH [name= exclude_adjacent=] | simulate PATH [advance=S run=false reset=true]`
Examples: lrgeditorctl physics add-joint hinge --target Door/Frame axis=0,1,0 --node Door; lrgeditorctl physasset set-part chars/hero.rphysasset shin_l joint=hinge twist_degrees=0,140

## 0.9.0 navigation, AI, effects, terrain, audio, 2D, scripting, debugging and profiling verbs

<!-- m67e-generated: begin -->
- `nav get | set | new PATH | bake | cancel | save | clear | area-add NAME | area-remove AREA | area-set AREA | area-box-add AREA | area-box-remove AREA BOX | area-box-set AREA BOX | link-add | link-remove INDEX | link-set INDEX | select | overlay | agents | debug-agent | show` [key=value..]
- `bt open PATH | create PATH | get PATH | palette | add-node PATH TYPE | remove-node PATH ID | move-node PATH ID PARENT | set-node PATH ID | set-position PATH ID X Y | layout PATH | select PATH ID | show PATH SUBTREE | add-key PATH NAME TYPE | remove-key PATH NAME | set-subtree PATH NAME | remove-subtree PATH NAME | open-subtree PATH ID | validate PATH | save PATH | live PATH` [key=value..]
- `fsm open PATH | create PATH | get PATH | enter PATH STATE | up PATH | add-state PATH NAME | remove-state PATH STATE | rename-state PATH STATE NAME | set-initial PATH STATE | add-transition PATH FROM TO | set-transition PATH FROM INDEX | remove-transition PATH FROM INDEX | set-actions PATH STATE PHASE | set-position PATH STATE X Y | select PATH | add-key PATH NAME TYPE | remove-key PATH NAME | validate PATH | save PATH | live PATH | send-event PATH EVENT` [key=value..]
- `ai show | entities | select ENTITY | state | set-key KEY VALUE | send-event EVENT | brains | topic BRAIN TOPIC | log` [key=value..]
- `particles open PATH | create PATH | get PATH | kinds | set PATH KEY VALUE | add-emitter PATH | remove-emitter PATH EMITTER | move-emitter PATH FROM TO | duplicate-emitter PATH EMITTER | add-module PATH EMITTER KIND | remove-module PATH EMITTER MODULE | move-module PATH EMITTER FROM TO | select PATH EMITTER | solo PATH EMITTER | play PATH PLAYING | restart PATH | seek PATH TIME | preview PATH | stats PATH | save PATH | render PATH FILE` [key=value..]
- `weather open PATH | create PATH | get PATH | kinds | set PATH KEY VALUE | add-preset PATH ID | remove-preset PATH PRESET | set-preset PATH PRESET | add-layer PATH PRESET KIND | remove-layer PATH PRESET LAYER | move-layer PATH PRESET FROM TO | set-layer PATH PRESET LAYER | set-param PATH PRESET LAYER NAME VALUE | set-transition PATH FROM TO DURATION | remove-transition PATH FROM TO | select PATH PRESET | preview PATH | save PATH | render PATH FILE` [key=value..]
- `terrain get | brush | stroke | sample X Z | add-layer | remove-layer INDEX | set-layer INDEX | add-foliage | remove-foliage INDEX | set-foliage INDEX | rebake | save | create | show` [key=value..]
- `job list | status [ID] | cancel [ID] | wait [ID]`: long work of the editor. Verbs marked * below start a job; with `--wait` they wait and print the result (exit 1 on failure).
- `mesh build* SHAPE.yaml OUT.glb | profile lathe|extrude|sweep OUT.glb points=.. | export MODEL OUT.glb | info MODEL | sculpt* MODEL OUT strokes=.. | boolean* MODEL WITH OUT operation=.. | remesh* MODEL OUT size=.. | rig* MODEL OUT.glb | paint* MODEL OUT.glb strokes=.. | bake* LOW HIGH DIR maps=..`; `sculpt open|stroke|mask|refine [--node N] | brush|save|show`; `groom apply* FILE.rgroom OUT.glb mesh=MODEL [--node N] | info FILE`
- `air info | materials | breathe [QUALITY] | items | create KIND [location=[x,y,z]] | material M --node N | presets [TYPE] | preset NAME --node N | sounds [listener=[x,y,z]] [forward=[x,y,z]] | heads | bake* [OUT.rair] [level=0..2] [seconds=0.8] | show [PAGE] [overlay=["rooms"]] | slice QUANTITY [axis=y] [at=1.2] [low=] [high=]` (0.36, `references/air.md`)
- `power info [SECONDS] | items | create KIND [location=[x,y,z]] | connect FROM TO [area=2.5] [cores=3] [via=[[x,y,z]]] [name=N] | cable AMPS LENGTH [volts=230] [loss=0.05] | presets [TYPE] | preset NAME --node N | read NODE | switch NODE on|off | show [PAGE] [overlay=none|volts|amps|heat] [draw_cable=on]` (0.42, `references/electric.md`)
- `firearm list | info [NODE] [firearm=NAME] | fire [NODE] [firearm=NAME] [shots=N] [rate=N] [distance=M] | strike [NODE] [firearm=NAME] [cartridge=NAME] [grains=N] [speed=M/S] [distance=M] [target='mild-steel 10 mm'] | give NAME [--node NODE] | problems [NODE]`: guns and their bench (0.52), see `firearms.md`
- `fire list | info [NODE] [material=M] [kind=K] [watts=W] [moisture=K] [radius=M] [mass=KG] | give candle|torch|log|dustbin|armchair|sofa|car [--node NODE] | run* [NODE] [seconds=180] [every=5] | problems [NODE]`: what burns, and what happens when it is lit (0.54), see `fire.md`
- `fight list | info [NODE] | give guard|soldier|recruit|veteran [--node NODE] [team=NAME] | run* [seconds=30] [smoke=[X,Y,Z]] [throw=[X,Y,Z]] | problems [NODE]`: people with guns (0.56), see `life.md`
- `foot list | info [NODE] [footwear=KIND] | wear FOOTWEAR [--node NODE] | problems [NODE]`: people on planted feet (0.51), see `on-foot.md`
- `vehicle list | info [NODE] | create KIND [location=[x,y,z]] | problems [NODE] | systems [NODE [SYSTEM on|off|unsaid]] [preset=unsaid|simple|standard|full] | presets [TYPE] | preset NAME --node N | state [NODE] | drive [NODE] [throttle=0.6] [brake=0] [steer=0.1] [clutch=0] [hand_brake=0] [mode=drive] [ignition=true] [starter=false] | show [PAGE] [lines=false]` (0.46, `references/vehicles.md`)
- `ground info | probe [X,Z] | problems | items | create KIND [location=[x,y,z]] | presets [TYPE] | preset NAME --node N | stroke MODE [[X,Z],...] [radius=1] [strength=0.5] [depth=0.1] [soil=loam] [height=Y] [settle=false] | clear | try [X,Z] charge=KG [buried=0.3] | try [X,Z] to=[X,Z] load=KG [width=0.2] [pressure=2] [passes=1] | drop | show [PAGE] [tool=dig] [soil=sand] [lines=false]` (0.47; see `references/ground.md`)
- `life info [HOUR] [seconds=2] | items | create KIND [location=[x,y,z]] | presets [TYPE] | preset NAME --node N | read CREATURE | time [HOUR] [skip=H] [paused=on] [day_length=S] | send CREATURE [location=[x,y,z]] [pace=M/S] | need CREATURE food|water|sleep HOURS | show [PAGE] [overlay=none|wants|senses|scent|land|fight] [creature=C] [hour=H]` (0.43, `references/life.md`)
- `hair list | get STYLE | make TITLE FROM | set STYLE PROPERTY VALUE | use STYLE [--node N] | show [STYLE] [turn=true] [wind=true] [wet=true] [yaw=90]` (0.45): hair styles of the project; PROPERTY is `ends`, `sides.length` (one place of the head) or `tie.1.kind`; lengths in metres, colours linear
- `air info | materials | breathe [QUALITY] | items | create KIND [location=[x,y,z]] | material M --node N | presets [TYPE] | preset NAME --node N | sounds [listener=[x,y,z]] | bake* [OUT.rair] [level=0..2] [seconds=0.8] | show [PAGE] [overlay=["rooms"]] | slice QUANTITY [axis=y] [at=1.2] [low=] [high=]` (0.36, `references/air.md`)
- `render still* OUT.png [camera=NODE|viewport] [samples=N] | sequence* FILE.rseq OUT [path_traced=N] | show`; `texture presets | bake* PRESET|FILE DIR`; `backdrop bake* OUT.hdr`; `sprite bake* MODEL OUT.rsprite`
- `pixel new | open | show | info | list | get | draw | select | transform | layer | frame | tag | resize | palette | fix | cleanup* | undo | redo | tool | save | export | convert | close`; `generate status | start* KIND PROMPT output=DIR` (off unless the user configured it). Recipes: `references/studio.md`.
- `voxel info | brush | apply | set | box | line | sphere | carve | fill | extrude | get | pick | raycast | import PATH | export PATH | save | create | show` [key=value..] (0.15.0; cells as JSON: `'from=[0,0,0]'`; `--node` names the world)
- `water get | set | set-wave | add-point X Z | set-point INDEX | remove-point INDEX | save` [key=value..]
- `mixer show | open | create PATH | set-default PATH | get | effect-types | add-bus NAME | remove-bus NAME | set-bus NAME | set-send SOURCE TARGET LEVEL | remove-send SOURCE TARGET | add-effect BUS TYPE | remove-effect BUS ID | move-effect BUS ID INDEX | set-effect BUS ID | add-snapshot NAME | remove-snapshot NAME | set-snapshot NAME | capture-snapshot NAME | set-duck TRIGGER TARGET | remove-duck TRIGGER TARGET | preview | meters | save` [key=value..]
- `audio get NODE | set NODE | curve NODE | buses | formats` [key=value..]
- `tiles state | grid | brush | autopaint | refresh | cell-at | tile-info TILE` [key=value..]
- `tileset create PATH | open PATH | get | set | select | tile TILE | collision TILE OP | rule-tile OP NAME | rule RULE_TILE OP | preview RULE_TILE | save` [key=value..]
- `sprite create PATH | open PATH | get | slice MODE | frame OP | clip OP NAME | clip-frame CLIP OP | event CLIP OP FRAME | play | save` [key=value..]
- `debug state | show | breakpoints | set-breakpoint PATH LINE | remove-breakpoint PATH LINE | toggle-breakpoint LINE | clear-breakpoints | continue | pause | step-over | step-in | step-out | stop | stack | scopes | variables REFERENCE | evaluate EXPRESSION | watches | add-watch EXPRESSION | remove-watch EXPRESSION | dap-start | dap-stop` [key=value..]
- `lsp servers | status | diagnostics | complete | hover | definition | references | rename NEW_NAME | format | restart` [key=value..]
- `profiler set | capture | save PATH | load PATH | frames | frame | compare | view` [key=value..]
- `frame capture | status | calls | call INDEX | scrub INDEX | texture PATH | save PATH | load PATH | show` [key=value..]
- `script run CODE | languages | tools | run-tool ID | reload | run-in-editor NODE | editor-running` [key=value..]
- `vscript create PATH | open PATH | get PATH | node-types QUERY | gi-search QUERY | add-node TYPE | remove-node ID | set-node ID | connect FROM TO | disconnect FROM TO | set-variable NAME | add-subgraph NAME | remove-subgraph NAME | add-comment TEXT | remove-comment ID | set-program | select | frame | palette | validate PATH | run | live PATH | breakpoint NODE | continue | save PATH` [key=value..]
- `song new PATH | get | apply | validate | render | export FILE | export-midi FILE | import-midi FILE PATH | import-audio FILE PATH | play | stop | seek BEAT | select TRACK CLIP | state | instruments | set | set-tempo BPM | set-marker NAME BEAT | remove-marker NAME | set-instrument ID TYPE SOURCE | remove-instrument ID | add-pattern ID LENGTH | set-notes PATTERN | set-lanes PATTERN | remove-pattern ID | add-track ID INSTRUMENT | set-track ID | remove-track ID | move-track ID INDEX | add-clip TRACK SOURCE START LENGTH | set-clip TRACK INDEX | remove-clip TRACK INDEX | set-automation TARGET | set-bus NAME | remove-bus NAME | set-effect BUS ID TYPE | remove-effect BUS ID | set-send SOURCE TARGET LEVEL | set-duck TRIGGER TARGET` [key=value..] (see `music.md`)
- `foley new PATH KIND | get | set | add-layer TYPE | set-layer INDEX | remove-layer INDEX | move-layer FROM TO | from-kind KIND VARIANT | render | export FILE | play | layer-types` [key=value..] (`set` wraps key=value into settings, `set-layer` into params)
- `memory status | types | resources | snapshot | snapshots | diff FROM | clear-snapshots | history | show` [key=value..]
- `network stats | history METRIC | enable | reset | show` [key=value..]
<!-- m67e-generated: end -->

## Workflow verbs (0.9.0) and asset sources (0.8.3)
Positional arguments map to the method's keys; extra `key=value` pairs pass through (see `ipc-protocol.md`, "Workflow methods").
- `scenes [list]`, `scenes open PATH`, `scenes active INDEX`
- `gizmo apply OP [axis=N] [value=V]` (OP `snap drop align-min align-center align-max distribute surface`), `gizmo pivot active|median|bounds|cursor`, `gizmo cursor X Y Z`, `gizmo origin`
- `po extract TEXT`, `po pseudo TEXT`, `po import PATH ID`, `po export PATH ID TEXT`
- `vcs [PATH]` (status), `vcs diff`, `vcs log`, `vcs locks`, `vcs magit`, `vcs commit MESSAGE...` (words joined; stages everything)
- `collab apply USER GUID REVISION PROP VALUE`, `collab get GUID PROP`, `collab lock|unlock USER GUID`, `collab cursor USER X Y Z`, `collab presence`
- `merge BASE OURS THEIRS` (three-way `.rlevel` merge by GUID, runs `lrgeditor --merge`; no session needed), `merge install [DIR]` (git merge driver + `.gitattributes`)
- `source list`, `source ls SOURCE [FOLDER]`, `source search SOURCE PATTERN [limit=N]`, `source export SOURCE PATH [DEST]`, `source import|place SOURCE PATH` (alias `sources`)
- `asset new KIND [path=P] [name=N] [image=I]`: KIND `bt fsm particles weather mixer song foley tileset sprite water nav-settings terrain vscript`
- `view.letterbox` has no verb: `lrgeditorctl call view.letterbox preset=NAME w=W h=H`
