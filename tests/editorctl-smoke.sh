#!/bin/bash
# libregnum - lrgeditorctl smoke test
# Copyright (C) 2025  Zach Podbielniak
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Affero General Public License for more details.
#
# You should have received a copy of the GNU Affero General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# Starts a headless lrgeditor on a fresh project and drives it with
# lrgeditorctl: sessions, get/describe, create/set/rename/move/delete,
# apply -f, edit (scripted $VISUAL), select, run, undo/redo, save,
# validate, logs, call, events, the 0.8.1 verbs (meta, vcs, prefab, code,
# data, palette, preferences, hierarchy filter, notify --level), the
# 0.9.0 rendering verbs (material, shader, shadergraph, env, post, lod,
# view layers; skipped until the editor registers their methods), the
# 0.9.0 M3/M4 verbs (bake, seq, skel2d, anim, bonemap; likewise skipped),
# the 0.9.0 M5 physics verbs (physasset, physics layers, physics),
# the 0.9.0 M6/M7 verbs (asset new, nav, bt, fsm, ai, particles, weather,
# terrain, water, mixer, audio, tileset, sprite, tiles; likewise skipped),
# the 0.9.0 M8 verbs (debug, lsp, profiler, frame, script, vscript,
# memory, network; likewise skipped), the 0.10.0 music verbs (song,
# foley, audio formats: a loop composed and exported over the CLI), the
# studio verbs (job, mesh, groom, render, texture, backdrop, sprite bake,
# pixel, generate)
# and the MCP bridge (lrgeditorctl mcp)
# and in-process MCP (lrgeditor --mcp) when built in.

set -euo pipefail

usage () {
	echo 'editorctl-smoke.sh - exercise lrgeditorctl against a headless lrgeditor'
	echo ''
	echo 'Usage: editorctl-smoke.sh [-h|--help] [--license] [BUILD_DIR]'
	echo ''
	echo 'Examples:'
	echo '  tests/editorctl-smoke.sh build/release'
	echo '  make test-editorctl'
}

case "${1:-}" in
	-h|--help)
		usage
		exit 0
		;;
	--license)
		sed -n '2,15p' "${0}" | sed 's/^# \{0,1\}//'
		exit 0
		;;
esac

build="${1:-build/release}"
editor="${build}/lrgeditor"
ctl="${build}/lrgeditorctl"
for bin in "${editor}" "${ctl}"
do
	if [[ ! -x "${bin}" ]]
	then
		echo "editorctl-smoke: ${bin} is not built" >&2
		exit 1
	fi
done

# Short private runtime dir: sockets must fit sun_path, and the test must
# not see (or be seen by) editors the user is running.
work="$(mktemp -d "${XDG_RUNTIME_DIR:-/tmp}/lrg-ctl.XXXXXX")"
chmod 700 "${work}"
export XDG_RUNTIME_DIR="${work}"
unset LRG_EDITOR_SOCKET DISPLAY WAYLAND_DISPLAY
editor_pid=''
failures=0

cleanup () {
	[[ -n "${editor_pid}" ]] && kill "${editor_pid}" 2>/dev/null || true
	rm -rf -- "${work}"
}
trap cleanup EXIT

check () {
	local name="${1}"
	local actual="${2}"
	local expected="${3}"

	if [[ "${actual}" == *"${expected}"* ]]
	then
		echo "ok - ${name}"
	else
		echo "not ok - ${name}"
		echo "#   expected to contain: ${expected}"
		echo "#   got: ${actual}"
		failures=$((failures + 1))
	fi
}

ctl () {
	"${ctl}" "${@}" 2>&1 || true
}

"${editor}" --settings "${work}/editor.yaml" --new-project "${work}/game" --name Smoke --validate >/dev/null
"${editor}" --settings "${work}/editor.yaml" --headless "${work}/game" >"${work}/editor.log" 2>&1 &
editor_pid=$!
for _ in $(seq 1 50)
do
	compgen -G "${work}/libregnum/editor-*.sock" >/dev/null && break
	sleep 0.1
done

# Sessions and reads.
check 'sessions lists the editor' "$(ctl sessions)" "${work}/game"
check 'get nodes (table)' "$(ctl get nodes)" 'Ground   primitive'
check 'get nodes -o name' "$(ctl get nodes -o name)" 'node/Camera'
check 'get info -o json' "$(ctl get info -o json)" '"nodes" : 3'
# One that is busy for longer than a probe waits is still an editor that runs.
kill -STOP "${editor_pid}"
( sleep 3; kill -CONT "${editor_pid}" ) &
check 'a busy editor is found' "$(ctl get info -o json)" '"nodes" : 3'
check 'session by project substring' "$(ctl -s game get project)" 'name: Smoke'

# Writes.
check 'create node' "$(ctl create node Props)" 'node/Props created'
check 'create child with transform' \
	"$(ctl create node Crate --parent Props --primitive cube location=2,0.5,-3)" 'node/Props/Crate created'
check 'set node' "$(ctl set node Props/Crate rotation_degrees=0,45,0 scale=2,2,2)" 'configured'
check 'get node yaml' "$(ctl get node Props/Crate)" 'primitive: cube'
check 'rename node' "$(ctl rename node Props/Crate Box)" 'node/Props/Box renamed'
check 'move to top level' "$(ctl move node Props/Box)" 'node/Box moved'

printf 'node: Props/Barrel\nprimitive: cylinder\nlocation: [3, 0.5, 0]\n---\nnode: Box\nvisible: false\n' >"${work}/apply.yaml"
check 'apply creates and updates' "$(ctl apply -f "${work}/apply.yaml")" 'node/Props/Barrel created'
check 'apply creates missing parents' \
	"$(printf 'node: Keep/Hall/Table\nprimitive: cube\n' | "${ctl}" apply -f - 2>&1)" 'node/Keep/Hall created'
check 'apply from stdin (JSON)' "$(echo '{"node":"Lamp","kind":"light"}' | "${ctl}" apply -f - 2>&1)" 'node/Lamp created'
# shellcheck disable=SC2016  # the test name shows $VISUAL literally
check 'edit via $VISUAL' "$(VISUAL='sed -i s/name:\ Lamp/name:\ Sunlamp/' ctl edit node Lamp)" 'node/Sunlamp edited'
check 'edit without change' "$(VISUAL=true ctl edit node Sunlamp)" 'no changes made'

check 'select' "$(ctl select Box Sunlamp && ctl get selection)" 'Sunlamp'
ctl run edit.deselect >/dev/null
check 'run action' "$(ctl get selection -o json)" '[]'
check 'history' "$(ctl get history)" 'Add Props'
check 'undo' "$(ctl undo)" 'undone'
check 'redo' "$(ctl redo)" 'redone'
check 'delete' "$(ctl delete node Sunlamp)" 'node/Sunlamp deleted'
check 'call raw method' "$(ctl call node.find query=Barr -o name)" 'Barrel'
check 'notify' "$(ctl notify hello from the smoke test -o json)" 'true'
check 'view set/get' "$(ctl view set target=1,2,3 && ctl get view)" '- 1'

# Editor tools: tiles, timelines, thumbnails.
ctl create node Floor --kind tilemap >/dev/null
check 'tiles configure' "$(ctl tiles Floor configure width=4 height=2 -o json)" '"width" : 4'
check 'tiles paint stroke' "$(ctl tiles Floor paint tile=2 'points=[[0,0],[3,0]]')" 'changed: 4'
check 'tiles fill' "$(ctl tiles Floor fill x=0 y=1 tile=5)" 'changed: 4'
check 'tiles grid' "$(ctl tiles Floor)" '    2   2   2   2'
ctl create node Floor2 kind=tilemap >/dev/null
check 'create node kind=tilemap makes a tilemap' "$(ctl tiles Floor2 configure width=2 height=2 -o json)" '"width" : 2'
ctl delete node Floor2 >/dev/null
check 'timeline key' "$(ctl timeline key Spin Box time=1 channel=rotation.y value=3.14 easing=ease-in-out-sine)" 'keys: 1'
check 'timeline list' "$(ctl timeline)" 'name: Spin'
check 'timeline get' "$(ctl timeline get Spin)" 'ease-in-out-sine'
printf '\x89PNG\r\n' >"${work}/game/broken.png"
check 'thumbnail of a level' "$(ctl thumbnail "${work}/game/levels/main.rlevel")" '.cache/thumbnails/'
"${ctl}" thumbnail "${work}/game/broken.png" >/dev/null 2>&1 && status=0 || status=$?
check 'thumbnail failure exits 1' "status=${status}" 'status=1'

# 0.8.1 verbs: asset sidecars, git status, linked prefabs, code editor.
mkdir -p "${work}/game/assets" "${work}/game/prefabs" "${work}/game/scripts"
printf 'stone' >"${work}/game/assets/stone.png"
check 'meta get (in memory)' "$(ctl meta get "${work}/game/assets/stone.png")" 'exists: false'
check 'meta set' "$(ctl meta set "${work}/game/assets/stone.png" filter=point)" 'filter: point'
check 'meta sidecar written' "$(cat "${work}/game/assets/stone.png.meta")" 'point'
"${ctl}" meta set "${work}/game/assets/stone.png" filter=fuzzy >/dev/null 2>&1 && status=0 || status=$?
check 'meta set rejects a bad value' "status=${status}" 'status=1'
check 'vcs outside git' "$(ctl vcs)" 'not a git repository'
check 'vcs path outside git' "$(ctl vcs "${work}/game/assets/stone.png" -o json)" '"path"'
ctl call prefab.save node=Props/Barrel "path=${work}/game/prefabs/barrel.rprefab" >/dev/null
ctl call prefab.instantiate "path=${work}/game/prefabs/barrel.rprefab" parent=Keep >/dev/null
check 'prefab overrides' "$(ctl prefab overrides Keep/Barrel)" 'linked: true'
ctl set node Keep/Barrel scale=3,3,3 >/dev/null
check 'prefab override recorded' "$(ctl prefab overrides Keep/Barrel -o json)" 'transform'
check 'prefab revert' "$(ctl prefab revert Keep/Barrel -o json)" '"overrides" : []'
check 'prefab sync' "$(ctl prefab sync)" 'synced'
check 'prefab unlink' "$(ctl prefab unlink Keep/Barrel)" 'linked: false'
check 'prefab relink' "$(ctl prefab relink Keep/Barrel "path=${work}/game/prefabs/barrel.rprefab")" 'linked: true'
printf 'print("smoke")\nreturn 1\n' >"${work}/game/scripts/smoke.lua"
check 'code open' "$(ctl code open "${work}/game/scripts/smoke.lua:2")" 'smoke.lua:2'
check 'code list' "$(ctl code list)" 'smoke.lua'
check 'code save' "$(ctl code save -o json)" '"dirty" : false'
check 'methods include code.open' "$(ctl get methods -o json)" 'code.open'

# 0.8.1 data editors. lrgeditor --headless installs the data.* methods
# and runs the full document model (open, get/set/edit, undo, validate,
# save, close); only drawing the panels needs a window.
mkdir -p "${work}/game/data"
printf 'actions:\n  jump:\n    bindings:\n      - { type: keyboard, key: SPACE }\n' >"${work}/game/data/input.yaml"
check 'data open' "$(ctl data open "${work}/game/data/input.yaml")" 'format: input-map'
check 'data list' "$(ctl data list)" 'input-map'
check 'data get (focused editor)' "$(ctl data get /actions/jump/bindings/0/key)" 'value: SPACE'
check 'data set' "$(ctl data set /actions/jump/bindings/0/key ENTER)" 'dirty: true'
check 'data get by file' "$(ctl data get "${work}/game/data/input.yaml" /actions/jump/bindings/0/key -o json)" '"value" : "ENTER"'
check 'data edit add_key' "$(ctl data edit add_key /actions key=fire 'yaml={bindings: []}')" 'Add /actions/fire'
check 'data edit rename_key' "$(ctl data edit rename_key /actions old=fire new=shoot)" 'Rename /actions/shoot'
check 'data undo' "$(ctl data undo -o json)" '"ok" : true'
check 'data redo' "$(ctl data redo -o json)" '"ok" : true'
check 'data validate' "$(ctl data validate -o json)" '"errors" : 0'
check 'data reveal' "$(ctl data reveal /actions/jump)" 'format: input-map'
check 'data save' "$(ctl data save -o json)" '"dirty" : false'
check 'data saved file' "$(cat "${work}/game/data/input.yaml")" 'key: ENTER'
check 'data reload' "$(ctl data reload -o json)" '"ok" : true'
check 'data close' "$(ctl data close)" 'closed: true'
check 'data list empty' "$(ctl data list -o json)" '[]'
"${ctl}" data frobnicate >/dev/null 2>&1 && status=0 || status=$?
check 'data usage error exits 2' "status=${status}" 'status=2'

# notify --level takes a name or 0-3 (an error toast logs a warning).
ctl notify smoke error toast --level error >/dev/null
check 'notify --level error' "$(ctl logs --tail 1)" 'warning'
ctl notify smoke numeric toast --level 3 >/dev/null
check 'notify --level 3' "$(ctl logs --tail 1)" 'warning'
"${ctl}" notify nope --level loud >/dev/null 2>&1 && status=0 || status=$?
check 'notify bad level exits 2' "status=${status}" 'status=2'

# Hierarchy filter, palette and preferences (the dialogs open headless
# too; their state is in the view model).
check 'hierarchy filter' "matches=$(ctl hierarchy filter Box -o json);" 'matches=1;'
check 'hierarchy filter in state' "$(ctl hierarchy state -o json)" '"filter" : "Box"'
ctl hierarchy filter >/dev/null
check 'hierarchy filter clear' "$(ctl hierarchy state -o json)" '"filter" : null'
check 'palette' "$(ctl palette commands undo -o json)" '"open" : true'
check 'preferences' "$(ctl preferences keybindings)" 'preferences/keybindings opened'
"${ctl}" preferences nope >/dev/null 2>&1 && status=0 || status=$?
check 'preferences unknown page exits 1' "status=${status}" 'status=1'

# 0.9.0 rendering verbs: materials, shaders, shader graphs (ED1) and the
# level look, post stacks, LOD and render layers (ED2). A family whose
# methods this editor build does not register yet is skipped.
methods="$(ctl get methods -o json)"
has_method () {
	[[ "${methods}" == *"\"${1}\""* ]]
}
skip () {
	echo "ok - SKIP ${1} (methods not registered by this editor build)"
}
mkdir -p "${work}/game/materials" "${work}/game/shaders" "${work}/game/graphs" "${work}/game/looks"
"${ctl}" material frobnicate >/dev/null 2>&1 && status=0 || status=$?
check 'material usage error exits 2' "status=${status}" 'status=2'
"${ctl}" lod >/dev/null 2>&1 && status=0 || status=$?
check 'lod usage error exits 2' "status=${status}" 'status=2'
"${ctl}" view layers bogus >/dev/null 2>&1 && status=0 || status=$?
check 'view layers bad mask exits 2' "status=${status}" 'status=2'

if has_method material.create
then
	mat="${work}/game/materials/smoke.rmat"
	check 'material create' "$(ctl material create "${mat}")" 'smoke.rmat'
	check 'material set' "$(ctl material set "${mat}" metallic 1 -o json)" '"key" : "metallic"'
	check 'material get' "$(ctl material get "${mat}" -o json)" '"metallic" : 1'
	check 'material list' "$(ctl material list)" 'editors'
	check 'material save' "$(ctl material save "${mat}")" 'smoke.rmat'
	# material editors are data editors: close it so the MCP data_list
	# check below sees no open editors
	ctl data close "${mat}" --force >/dev/null
else
	skip 'material'
fi
if has_method shader.create
then
	check 'shader create' "$(ctl shader create "${work}/game/shaders/smoke.rshader")" 'smoke.rshader'
	check 'shader uniforms' "$(ctl shader uniforms "${work}/game/shaders/smoke.rshader")" 'uniforms'
else
	skip 'shader'
fi
if has_method shadergraph.create
then
	graph="${work}/game/graphs/smoke.rshadergraph"
	check 'shadergraph create' "$(ctl shadergraph create "${graph}")" 'smoke.rshadergraph'
	check 'shadergraph types' "$(ctl shadergraph types)" 'category'
	check 'shadergraph add' "$(ctl shadergraph add "${graph}" time -o json)" '"id"'
	check 'shadergraph validate' "$(ctl shadergraph validate "${graph}" -o json)" '"ok"'
	ctl data close "${graph}" --force >/dev/null
else
	skip 'shadergraph'
fi
if has_method environment.get
then
	check 'env set' "$(ctl env set fog.density 0.05 -o json)" '0.05'
	check 'env get' "$(ctl env -o json)" '"present" : true'
	check 'env set sky colour' "$(ctl env set sky.zenith 0.1,0.2,0.6 -o json)" '0.6'
	check 'env progress' "$(ctl env progress -o json)" '"baking"'
	check 'env reset' "$(ctl env reset -o json)" '"present" : false'
	check 'env reset undo' "$(ctl undo && ctl env -o json)" '"present" : true'
else
	skip 'environment'
fi
if has_method post.create
then
	look="${work}/game/looks/smoke.rpost"
	check 'post types' "$(ctl post types)" 'vignette'
	check 'post create' "$(ctl post create "${look}" preset=empty)" 'smoke.rpost'
	check 'post add' "$(ctl post add "${look}" vignette -o json)" '"index" : 0'
	check 'post set' "$(ctl post set "${look}" 0 enabled false -o json)" 'true'
	check 'post get' "$(ctl post get "${look}" -o json)" '"type" : "vignette"'
	check 'post save' "$(ctl post save "${look}")" 'smoke.rpost'
	check 'post file written' "$(cat "${look}")" 'vignette'
	if has_method environment.get
	then
		check 'post assign' "$(ctl post assign "${look}")" 'smoke.rpost'
	fi
	# the post stack editor is a data editor: close it so the MCP
	# data_list check below sees no open editors
	ctl data close "${look}" --force >/dev/null
else
	skip 'post'
fi
if has_method lod.get
then
	"${ctl}" lod get Ground >/dev/null 2>&1 && status=0 || status=$?
	# a primitive has no LOD levels: an editor error (1) or an empty
	# answer (0) are both fine, a usage error (2) is not
	check 'lod get reaches the editor' "$([[ "${status}" -ne 2 ]] && echo sent || echo usage)" 'sent'
else
	skip 'lod'
fi
if has_method view.layers
then
	check 'view layers mask' "$(ctl view layers 0x5 -o json)" '"mask" : 5'
	check 'view layers one layer off' "$(ctl view layers 0 off -o json)" '"mask" : 4'
	check 'view layers all' "$(ctl view layers all -o json)" '"mask" : 4294967295'
	check 'view mode overdraw' "$(ctl view mode overdraw)" 'mode: overdraw'
	ctl view mode lit >/dev/null
else
	skip 'view layers'
fi

# 0.9.0 M3/M4 editor wave: the lighting bake (EDBAKE), sequences (EDSEQ),
# 2D skeletons (EDRIG) and animation graphs / bone maps / clips (EDANIM).
"${ctl}" bake frobnicate >/dev/null 2>&1 && status=0 || status=$?
check 'bake usage error exits 2' "status=${status}" 'status=2'
"${ctl}" bake evaluate 1 2 >/dev/null 2>&1 && status=0 || status=$?
check 'bake evaluate needs three numbers' "status=${status}" 'status=2'
if has_method bake.get
then
	check 'bake set' "$(ctl bake set samples 8 -o json)" '"samples"'
	check 'bake set writes the level' "$(ctl bake -o json)" '"set_keys" : ['
	check 'bake set texels' "$(ctl bake set texels_per_unit 2 -o json)" '"texels_per_unit" : 2'
	# nothing static yet: the bake refuses, exit 1
	"${ctl}" bake start >/dev/null 2>&1 && status=0 || status=$?
	check 'bake without static geometry fails' "status=${status}" 'status=1'
	ctl call node.create name=BakeFloor kind=primitive primitive=cube >/dev/null
	ctl call node.set node=BakeFloor 'visual={"params":{"static_lighting":true}}' >/dev/null 2>&1 || \
		ctl call inspector.set node=BakeFloor section=visual name=param-static_lighting value=true >/dev/null 2>&1 || true
	check 'bake start --wait' "$(ctl bake start --wait -o json 2>&1)" '"entries" : 1'
	check 'bake progress' "$(ctl bake progress -o json)" '"phase" : "done"'
	check 'bake saved next to the level' "$(ls "${work}/game/levels")" 'main.rlightmap'
	check 'bake evaluate' "$(ctl bake evaluate 0 0.6 0 0 1 0 -o json)" '"luminance"'
	check 'bake preview off' "$(ctl bake preview off -o json)" '"show" : false'
	ctl bake preview on >/dev/null
	check 'bake clear' "$(ctl bake clear -o json)" '"cleared" : true'
	check 'bake clear undo' "$(ctl undo && ctl bake -o json)" 'main.rlightmap'
	check 'bake reset' "$(ctl bake reset -o json | tr -d ' \n')" '"set_keys":[]'
else
	skip 'bake'
fi
if has_method sequence.create
then
	seqf="${work}/game/smoke.rseq"
	check 'seq create' "$(ctl seq create "${seqf}" length=4)" 'smoke.rseq'
	check 'seq list' "$(ctl seq -o json)" 'smoke.rseq'
	check 'seq add-track' "$(ctl seq add-track event -o json)" '"index" : 0'
	check 'seq add-section' "$(ctl seq add-section 0 1 name=boom -o json)" '"index"'
	check 'seq get' "$(ctl seq get -o json)" '"kind" : "event"'
	check 'seq scrub' "$(ctl seq scrub 2 -o json)" 'boom'
	check 'seq save' "$(ctl seq save)" 'smoke.rseq'
else
	skip 'seq'
fi
if has_method skel2d.create
then
	rig="${work}/game/smoke.rskel2d"
	check 'skel2d create' "$(ctl skel2d create "${rig}")" 'smoke.rskel2d'
	check 'skel2d add-bone' "$(ctl skel2d add-bone "${rig}" arm length=40 -o json)" '"bone" : "arm"'
	check 'skel2d get' "$(ctl skel2d get "${rig}" -o json)" '"arm"'
	check 'skel2d save' "$(ctl skel2d save "${rig}")" 'smoke.rskel2d'
	ctl data close "${rig}" --force >/dev/null 2>&1 || true
else
	skip 'skel2d'
fi
if has_method anim.create
then
	graphf="${work}/game/smoke.ranim"
	check 'anim create' "$(ctl anim create "${graphf}")" 'smoke.ranim'
	check 'anim add-param' "$(ctl anim add-param "${graphf}" speed float -o json)" 'speed'
	check 'anim add-state' "$(ctl anim add-state "${graphf}" idle -o json)" 'idle'
	check 'anim get' "$(ctl anim get "${graphf}" -o json)" '"idle"'
	check 'anim validate' "$(ctl anim validate "${graphf}" -o json)" '"ok"'
	check 'anim save' "$(ctl anim save "${graphf}")" 'smoke.ranim'
	ctl data close "${graphf}" --force >/dev/null 2>&1 || true
else
	skip 'anim'
fi
if has_method bonemap.create
then
	mapf="${work}/game/smoke.rbonemap"
	check 'bonemap create' "$(ctl bonemap create "${mapf}")" 'smoke.rbonemap'
	check 'bonemap set' "$(ctl bonemap set "${mapf}" Hips hips -o json 2>&1)" 'Hips'
	check 'bonemap get' "$(ctl bonemap get "${mapf}" -o json)" '"pairs"'
	ctl data close "${mapf}" --force >/dev/null 2>&1 || true
else
	skip 'bonemap'
fi
# 0.9.0 M5 physics verbs (physasset, physics layers, physics; skipped
# until the editor registers their methods).
if has_method physasset.create
then
	paf="${work}/game/smoke.rphysasset"
	check 'physasset create' "$(ctl physasset create "${paf}")" 'smoke.rphysasset'
	check 'physasset set' "$(ctl physasset set "${paf}" name=Smoke -o json)" '"Smoke"'
	check 'physasset add-part' "$(ctl physasset add-part "${paf}" pelvis shape=sphere radius=0.2 -o json)" '"pelvis"'
	check 'physasset set-part' "$(ctl physasset set-part "${paf}" pelvis mass=12.5 -o json)" '12.5'
	check 'physasset get' "$(ctl physasset get "${paf}" -o json)" '"sphere"'
	check 'physasset save' "$(ctl physasset save "${paf}")" 'smoke.rphysasset'
	check 'physasset file' "$(cat "${paf}")" 'bone: pelvis'
	ctl data close "${paf}" --force >/dev/null 2>&1 || true
else
	skip 'physasset'
fi
if has_method physics.layers.get
then
	check 'physics layers' "$(ctl physics layers -o json)" '"ragdoll"'
	check 'physics layers name' "$(ctl physics layers name 9 water -o json)" '"water"'
	check 'physics layers collide' "$(ctl physics layers collide water debris off -o json | tr -d ' \n')" '["debris","water"]'
	check 'physics layers settings' "$(ctl physics layers settings gravity=0,-3.7,0 iterations=12 -o json)" '"iterations" : 12'
	check 'project.ryaml has the physics block' "$(cat "${work}/game/project.ryaml")" 'water'
else
	skip 'physics layers'
fi
if has_method physics.get
then
	check 'physics add-body' "$(ctl physics add-body dynamic --node Box -o json)" '"body"'
	check 'physics set-body' "$(ctl physics set-body mass=20 --node Box -o json)" '20'
	check 'physics get' "$(ctl physics get --node Box -o json)" '"shapes"'
	check 'physics overlay' "$(ctl physics overlay -o json)" '"flags"'
	ctl undo >/dev/null; ctl undo >/dev/null
else
	skip 'physics'
fi
# 0.9.0 M6/M7 verbs: one pass per area (navigation, AI, effects,
# terrain/water, audio, 2D) plus asset.new; each skipped until the editor
# registers its methods.
if has_method asset.new
then
	check 'asset new bt' "$(ctl asset new bt path=ai/smoke.rbt -o json)" 'smoke.rbt'
	check 'asset new file is a tree' "$(cat "${work}/game/ai/smoke.rbt")" 'type: sequence'
	check 'asset new terrain' "$(ctl asset new terrain path=terrain/smoke.rterrain -o json)" '"kind" : "terrain"'
	check 'asset new mixer (free name)' "$(ctl asset new mixer -o json)" '.rmixer'
	"${ctl}" asset new frobnicate path=x.txt >/dev/null 2>&1 && status=0 || status=$?
	check 'asset new unknown kind exits 1' "status=${status}" 'status=1'
else
	skip 'asset new'
fi
# The Navigation and Terrain panels are docked in the default window, so
# nav.* and terrain.* always exist (no skip).
check 'nav get' "$(ctl nav -o json)" '"bake"'
check 'nav set' "$(ctl nav set agent_radius=0.4 -o json)" '0.4'
check 'nav area-add' "$(ctl nav area-add water cost=4 -o json)" '"index"'
check 'nav area-box-add' "$(ctl nav area-box-add water min=-1,0,-1 max=1,1,1 -o json)" '"index"'
check 'nav link-add' "$(ctl nav link-add start=0,0,0 end=0,0,3 -o json)" '"index"'
check 'nav overlay' "$(ctl nav overlay 'on=["polygons"]' -o json)" 'polygons'
check 'nav bake' "$(ctl nav bake save=false -o json)" '"triangles"'
check 'nav agents (not playing)' "$(ctl nav agents -o json)" '"playing" : false'
if has_method bt.create
then
	btf="${work}/game/ai/guard.rbt"
	check 'bt create' "$(ctl bt create "${btf}")" 'guard.rbt'
	check 'bt palette' "$(ctl bt palette -o json)" '"sequence"'
	check 'bt get' "$(ctl bt get "${btf}" -o json)" '"nodes"'
	check 'bt validate' "$(ctl bt validate "${btf}" -o json)" '"ok"'
	check 'bt save' "$(ctl bt save "${btf}")" 'guard.rbt'
	ctl data close "${btf}" --force >/dev/null 2>&1 || true
else
	skip 'bt'
fi
if has_method fsm.create
then
	fsmf="${work}/game/ai/door.rfsm"
	check 'fsm create' "$(ctl fsm create "${fsmf}")" 'door.rfsm'
	check 'fsm add-state' "$(ctl fsm add-state "${fsmf}" open -o json)" 'open'
	check 'fsm add-transition' "$(ctl fsm add-transition "${fsmf}" idle open event=use -o json)" '"index"'
	check 'fsm get' "$(ctl fsm get "${fsmf}" -o json)" '"use"'
	check 'fsm save' "$(ctl fsm save "${fsmf}")" 'door.rfsm'
	check 'fsm file' "$(cat "${fsmf}")" 'open'
	ctl data close "${fsmf}" --force >/dev/null 2>&1 || true
else
	skip 'fsm'
fi
if has_method ai.entities
then
	check 'ai entities (not playing)' "$(ctl ai entities -o json)" '"playing" : false'
	check 'ai brains' "$(ctl ai brains -o json)" '"brains"'
else
	skip 'ai'
fi
if has_method particles.create
then
	pf="${work}/game/fx/sparks.rparticles"
	check 'particles create' "$(ctl particles create "${pf}" -o json)" 'sparks.rparticles'
	check 'particles kinds' "$(ctl particles kinds -o json)" '"stage"'
	check 'particles add-emitter' "$(ctl particles add-emitter "${pf}" name=embers -o json)" '"embers"'
	check 'particles seek' "$(ctl particles seek "${pf}" 0.5 -o json)" '"time"'
	check 'particles get' "$(ctl particles get "${pf}" -o json)" '"emitters"'
	check 'particles save' "$(ctl particles save "${pf}")" 'sparks.rparticles'
	check 'particles file' "$(cat "${pf}")" 'embers'
	ctl data close "${pf}" --force >/dev/null 2>&1 || true
else
	skip 'particles'
fi
if has_method weather.create
then
	wf="${work}/game/fx/sky.rweather"
	check 'weather create' "$(ctl weather create "${wf}" -o json)" 'sky.rweather'
	check 'weather kinds' "$(ctl weather kinds -o json)" '"kinds"'
	check 'weather add-preset' "$(ctl weather add-preset "${wf}" fog -o json)" '"index"'
	check 'weather get' "$(ctl weather get "${wf}" -o json)" '"fog"'
	check 'weather save' "$(ctl weather save "${wf}")" 'sky.rweather'
	ctl data close "${wf}" --force >/dev/null 2>&1 || true
else
	skip 'weather'
fi
check 'terrain create' "$(ctl terrain create name=island -o json)" 'island'
check 'terrain brush' "$(ctl terrain brush tool=raise radius=4 -o json)" '"raise"'
check 'terrain get' "$(ctl terrain get --node island -o json)" '"chunks"'
check 'terrain stroke' "$(ctl terrain stroke 'points=[[0,0],[2,0]]' local=true --node island -o json)" '"changed"'
check 'terrain sample' "$(ctl terrain sample 1 1 local=true --node island -o json)" '"hit"'
check 'terrain add-layer' "$(ctl terrain add-layer name=sand --node island -o json)" '"index"'
check 'terrain save' "$(ctl terrain save --node island -o json)" 'island.rterrain'
check 'terrain create water' "$(ctl terrain create kind=water name=lake -o json)" 'lake'
# voxel.* (0.15.0): a world, shapes, brush, queries, model round-trip
check 'voxel create' "$(ctl voxel create name=blocks -o json)" 'voxels/blocks.rvworld'
check 'voxel info' "$(ctl voxel info --node blocks -o json)" '"voxel_size"'
check 'voxel box' "$(ctl voxel box 'from=[0,0,0]' 'to=[2,2,2]' block=brick --node blocks -o json)" '"changed" : 27'
check 'voxel line' "$(ctl voxel line 'from=[0,4,0]' 'to=[5,4,0]' block=gold --node blocks -o json)" '"changed" : 6'
check 'voxel sphere' "$(ctl voxel sphere 'center=[10,5,10]' radius=2 block=stone --node blocks -o json)" '"changed"'
check 'voxel carve' "$(ctl voxel carve 'center=[10,5,10]' radius=1 --node blocks -o json)" '"changed"'
check 'voxel set' "$(ctl voxel set 'cells=[[20,0,0],[21,0,0]]' block=lamp --node blocks -o json)" '"changed" : 2'
check 'voxel get' "$(ctl voxel get 'cell=[20,0,0]' --node blocks -o json)" '"lamp"'
check 'voxel pick' "$(ctl voxel pick 'cell=[0,4,0]' --node blocks -o json)" '"gold"'
check 'voxel brush' "$(ctl voxel brush tool=paint size=1 mirror=x -o json)" '"paint"'
check 'voxel apply' "$(ctl voxel apply 'points=[[1,2,1]]' face=pos-y --node blocks -o json)" '"changed"'
check 'voxel brush reset' "$(ctl voxel brush mirror= -o json)" '"mirror" : ""'
check 'voxel fill' "$(ctl voxel fill 'seed=[0,0,0]' block=planks --node blocks -o json)" '"changed"'
check 'voxel extrude' "$(ctl voxel extrude 'seed=[1,2,1]' face=pos-y --node blocks -o json)" '"changed"'
check 'voxel raycast' "$(ctl voxel raycast 'origin=[-20.5,30,-20.5]' 'direction=[0,-1,0]' --node blocks -o json)" '"pos-y"'
check 'voxel export' "$(ctl voxel export "${work}/game/voxels/cube.vox" 'from=[0,0,0]' 'to=[2,2,2]' --node blocks -o json)" '"voxels" : 27'
check 'voxel import' "$(ctl voxel import "${work}/game/voxels/cube.vox" 'at=[30,0,30]' --node blocks -o json)" '"changed" : 27'
check 'voxel save' "$(ctl voxel save -o json)" '"saved" : true'
check 'voxel show' "$(ctl voxel show tool=add -o json)" '"voxels"'
# destruction.* (0.16.0): a wall made destructible, previewed, blasted, baked
ctl create node Ruin --primitive cube location=0,1.5,0 >/dev/null
check 'destruction materials' "$(ctl destruction materials -o json)" '"brick"'
check 'destruction material-save' "$(ctl destruction material-save materials/mine.rdmat glass -o json)" '"glass"'
check 'destruction make' "$(ctl destruction make material=brick --node Ruin -o json)" '"added" : true'
check 'destruction preview' "$(ctl destruction preview --node Ruin -o json)" '"active" : true'
check 'destruction stats' "$(ctl destruction stats -o json)" '"bonds"'
check 'destruction view' "$(ctl destruction view exploded=0.5 stress=true -o json)" '"stress" : true'
check 'destruction detonate' "$(ctl destruction detonate 'position=[0,0.3,0]' radius=1.5 energy=3e7 -o json)" '"hit" : 1'
check 'destruction step' "$(ctl destruction step 30 -o json)" '"falling"'
check 'destruction restore' "$(ctl destruction restore -o json)" '"gone" : 0'
check 'destruction anchor' "$(ctl destruction anchor 'min=[-0.5,-0.5,-0.5]' 'max=[0.5,-0.4,0.5]' -o json)" '"active" : true'
check 'destruction bake' "$(ctl destruction bake fractures/ruin.rfracture -o json)" 'ruin.rfracture'
check 'destruction show' "$(ctl destruction show -o json)" '"previewing" : true'
check 'destruction stop' "$(ctl destruction stop -o json)" '"active" : false'
# pixel terrain images (0.16.0): a 16 x 8 PNG with ground in its lower half
printf '%s' 'iVBORw0KGgoAAAANSUhEUgAAABAAAAAICAYAAADwdn+XAAAAFUlEQVR4nGNgGAUMFQEa/ynBw8AAAK+Ke8G/ihAhAAAAAElFTkSuQmCC' \
	| base64 -d > "${work}/game/ground.png"
check 'destruction terrain2d-info' "$(ctl destruction terrain2d-info ground.png -o json)" '"solid" : 64'
check 'destruction terrain2d-carve' "$(ctl destruction terrain2d-carve ground.png 8 4 2 -o json)" '"changed"'
check 'destruction terrain2d-fill' "$(ctl destruction terrain2d-fill ground.png 3 1 1 'color=[90,90,100]' -o json)" '"width" : 16'
if has_method water.get
then
	check 'water set' "$(ctl water set level=1.5 --node lake -o json)" '1.5'
	check 'water get' "$(ctl water get --node lake -o json)" '"waves"'
	check 'water add-point' "$(ctl water add-point 4 0 width=3 --node lake -o json)" '"index"'
else
	skip 'water'
fi
if has_method mixer.create
then
	mf="${work}/game/audio/main.rmixer"
	check 'mixer create' "$(ctl mixer create "${mf}" 'buses=["music","sfx"]' -o json)" '"sfx"'
	check 'mixer add-bus' "$(ctl mixer add-bus steps parent=sfx path="${mf}" -o json)" '"steps"'
	check 'mixer set-bus' "$(ctl mixer set-bus music volume=-6 path="${mf}" -o json)" '-6'
	check 'mixer effect-types' "$(ctl mixer effect-types -o json)" '"types"'
	check 'mixer save' "$(ctl mixer save path="${mf}" -o json)" 'main.rmixer'
	check 'mixer file' "$(cat "${mf}")" 'steps'
	ctl data close "${mf}" --force >/dev/null 2>&1 || true
else
	skip 'mixer'
fi
if has_method audio.get
then
	ctl create node Speaker --kind audio-emitter >/dev/null
	check 'audio set' "$(ctl audio set Speaker max_distance=30 -o json)" '30'
	check 'audio get' "$(ctl audio get Speaker -o json)" '"min_distance"'
	check 'audio curve' "$(ctl audio curve Speaker samples=4 -o json)" '"points"'
	check 'audio buses' "$(ctl audio buses -o json)" '"buses"'
	ctl undo >/dev/null; ctl undo >/dev/null
else
	skip 'audio'
fi
if has_method tileset.create
then
	tsf="${work}/game/tiles/ground.rtileset"
	check 'tileset create' "$(ctl tileset create "${tsf}" tile_size=16,16 columns=4 tile_count=16 -o json)" 'ground.rtileset'
	check 'tileset tile' "$(ctl tileset tile 3 'flags=["solid"]' path="${tsf}" -o json)" 'solid'
	check 'tileset rule-tile' "$(ctl tileset rule-tile add grass path="${tsf}" -o json)" '"grass"'
	check 'tileset get' "$(ctl tileset get path="${tsf}" -o json)" '"rule_tiles"'
	check 'tileset save' "$(ctl tileset save path="${tsf}" -o json)" 'ground.rtileset'
	ctl data close "${tsf}" --force >/dev/null 2>&1 || true
else
	skip 'tileset'
fi
if has_method sprite.create
then
	spf="${work}/game/sprites/hero.rsprite"
	check 'sprite create' "$(ctl sprite create "${spf}" -o json)" 'hero.rsprite'
	check 'sprite frame add' "$(ctl sprite frame add rect=0,0,16,16 path="${spf}" -o json)" '16'
	check 'sprite clip add' "$(ctl sprite clip add idle 'frames=[0]' path="${spf}" -o json)" '"idle"'
	check 'sprite get' "$(ctl sprite get path="${spf}" -o json)" '"clips"'
	check 'sprite save' "$(ctl sprite save path="${spf}" -o json)" 'hero.rsprite'
	ctl data close "${spf}" --force >/dev/null 2>&1 || true
else
	skip 'sprite'
fi
if has_method tiles.get
then
	check 'tiles state' "$(ctl tiles state --node Floor -o json)" '"grid"'
	check 'tiles brush' "$(ctl tiles brush flip_x=true -o json)" '"mirrored"'
	check 'tiles cell-at' "$(ctl tiles cell-at local=8,8 --node Floor -o json)" '"cell"'
else
	skip 'tiles (rule tiles)'
fi

# 0.9.0 M8 verbs: script debugger (debug), language servers (lsp),
# profiler captures (profiler), frame debugger (frame), tool scripts
# (script), ...;
# each skipped until the editor registers the area's methods.
if has_method debug.state
then
	smoke_lua="${work}/game/scripts/smoke.lua"
	check 'debug state (idle)' "$(ctl debug -o json)" '"state" : "idle"'
	check 'debug set-breakpoint' "$(ctl debug set-breakpoint "${smoke_lua}" 2 condition='1 == 1' -o json)" '"line" : 2'
	check 'debug breakpoints' "$(ctl debug breakpoints -o json)" 'smoke.lua'
	check 'debug toggle-breakpoint (off)' "$(ctl debug toggle-breakpoint 2 path="${smoke_lua}" -o json)" '"set" : false'
	check 'debug toggle-breakpoint (on)' "$(ctl debug toggle-breakpoint 1 path="${smoke_lua}" -o json)" '"set" : true'
	check 'debug add-watch' "$(ctl debug add-watch '1 + 1' -o json)" '"expression" : "1 + 1"'
	check 'debug remove-watch' "$(ctl debug remove-watch '1 + 1' -o json)" '[]'
	check 'debug clear-breakpoints' "$(ctl debug clear-breakpoints -o json)" '"removed" : 1'
	"${ctl}" debug stack >/dev/null 2>&1 && status=0 || status=$?
	check 'debug stack while idle exits 1' "status=${status}" 'status=1'
	check 'debug dap-start' "$(ctl debug dap-start port=0 -o json)" '"port"'
	check 'debug state shows the DAP port' "$(ctl debug state -o json)" '"listening" : true'
	check 'debug dap-stop' "$(ctl debug dap-stop -o json)" '{'
else
	skip 'debug'
fi
if has_method lsp.servers
then
	check 'lsp servers' "$(ctl lsp servers -o json)" '"language"'
	check 'lsp status' "$(ctl lsp status path="${work}/game/scripts/smoke.lua" -o json)" '"language"'
	check 'lsp diagnostics' "$(ctl lsp diagnostics path="${work}/game/scripts/smoke.lua" -o json)" '['
else
	skip 'lsp'
fi
if has_method profiler.set
then
	mkdir -p "${work}/game/captures"
	check 'profiler (bare = sample)' "$(ctl profiler frames=10 -o json)" '"sections"'
	check 'profiler sample' "$(ctl profiler sample -o json)" '"gpu"'
	check 'profiler set' "$(ctl profiler set enable=true ring=64 -o json)" '"ring" : 64'
	sleep 0.3
	check 'profiler capture' "$(ctl profiler capture frames=4 path="${work}/game/captures/smoke.rprof" -o json)" '"threads"'
	check 'profiler capture file' "$(test -s "${work}/game/captures/smoke.rprof" && echo written)" 'written'
	check 'profiler load' "$(ctl profiler load captures/smoke.rprof -o json)" '"frames"'
	check 'profiler frames' "$(ctl profiler frames count=2 -o json)" '"duration_ms"'
	check 'profiler frame' "$(ctl profiler frame -o json)" '"events"'
	check 'profiler view' "$(ctl profiler view mode=flame -o json)" '"mode" : "flame"'
	"${ctl}" profiler compare a=1 >/dev/null 2>&1 && status=0 || status=$?
	check 'profiler compare without b exits 1' "status=${status}" 'status=1'
	ctl profiler set enable=false >/dev/null
else
	skip 'profiler capture'
fi
if has_method frame.status
then
	check 'frame status' "$(ctl frame status -o json)" '"armed"'
	check 'frame capture arms' "$(ctl frame capture -o json)" '"armed" : true'
	"${ctl}" frame call 99999 >/dev/null 2>&1 && status=0 || status=$?
	check 'frame call out of range exits 1' "status=${status}" 'status=1'
else
	skip 'frame'
fi
if has_method script.run
then
	check 'script languages' "$(ctl script languages -o json)" '"id" : "lua"'
	if [[ "$(ctl script languages -o json)" == *'"lua"'*'"available" : true'* ]]
	then
		check 'script run (lua)' "$(ctl script run 'return 1 + 2' -o json)" '3'
		printf 'return 40 + 2\n' >"${work}/game/scripts/tool.lua"
		check 'script run path' "$(ctl script run path=scripts/tool.lua -o json)" '42'
		"${ctl}" script run 'this is not lua' >/dev/null 2>&1 && status=0 || status=$?
		check 'script error exits 1' "status=${status}" 'status=1'
	fi
	check 'script tools' "$(ctl script tools -o json)" '['
	check 'script reload' "$(ctl script reload -o json)" '"loaded"'
	check 'script editor-running' "$(ctl script editor-running -o json)" '['
else
	skip 'script'
fi
if has_method vscript.create
then
	check 'vscript create' "$(ctl vscript create scripts/smoke.rvscript -o json)" '"view" : "graph"'
	check 'vscript get' "$(ctl vscript get scripts/smoke.rvscript -o json)" '"nodes"'
	check 'vscript node-types' "$(ctl vscript node-types query=math.add -o json)" 'math.add'
	check 'vscript validate' "$(ctl vscript validate scripts/smoke.rvscript -o json)" '"ok" : true'
	check 'vscript run' "$(ctl vscript run path=scripts/smoke.rvscript -o json)" 'hello'
	"${ctl}" vscript create scripts/smoke.rvscript >/dev/null 2>&1 && status=0 || status=$?
	check 'vscript create overwrite exits 1' "status=${status}" 'status=1'
	ctl data close scripts/smoke.rvscript --force >/dev/null 2>&1 || true
else
	skip 'vscript'
fi
if has_method song.new
then
	# compose four bars over the CLI only, then measure and export
	check 'song new' "$(ctl song new music/smoke.rsong -o json)" 'smoke.rsong'
	check 'song set' "$(ctl song set bpm=96 title=Smoke -o json)" '"duration"'
	check 'song set-instrument' "$(ctl song set-instrument pad synth synthwave-pad -o json)" '"beat"'
	check 'song add-pattern' \
		"$(ctl song add-pattern chords 4 "notes=[[0,\"A3\",4,0.7],[0,\"C4\",4,0.7],[0,\"E4\",4,0.7]]" -o json)" '"beat"'
	check 'song add-track' "$(ctl song add-track pad pad volume=-8 -o json)" '"beat"'
	check 'song add-clip' "$(ctl song add-clip pad chords 0 16 -o json)" '"index"'
	check 'song apply' \
		"$(ctl song apply 'ops=[{"op":"set_marker","name":"A","beat":0},{"op":"set_bus","name":"verb"}]' -o json)" '"results"'
	check 'song get' "$(ctl song get section=tracks -o json)" '"pad"'
	check 'song validate' "$(ctl song validate -o json)" '"valid" : true'
	check 'song render' "$(ctl song render end=16 -o json)" '"integrated_lufs"'
	check 'song export' "$(ctl song export out/smoke.wav end=16 -o json)" '"bytes"'
	check 'song export file' "$(test -s "${work}/game/out/smoke.wav" && echo written)" 'written'
	check 'song import-audio' "$(ctl song import-audio out/smoke.wav music/smoke-imported.rsong bpm=96 -o json)" '"audio_file"'
	ctl data close music/smoke-imported.rsong --force >/dev/null 2>&1 || true
	check 'song instruments' "$(ctl song instruments -o json)" '"synthwave-bass"'
	check 'audio formats' "$(ctl audio formats -o json)" '"flac"'
	check 'asset new song' "$(ctl asset new song path=music/blank.rsong -o json)" 'blank.rsong'
	ctl data close music/smoke.rsong --force >/dev/null 2>&1 || true
else
	skip 'song'
fi
if has_method hair.make
then
	check 'hair list' "$(ctl hair list -o json)" '"two-braids"'
	check 'hair make' "$(ctl hair make 'Smoke bob' bob -o json)" 'smoke-bob'
	check 'hair set' "$(ctl hair set smoke-bob nape.length 0.005 -o json)" '"nape"'
	check 'hair get' "$(ctl hair get smoke-bob -o json)" '"own"'
else
	skip 'hair'
fi
if has_method substance.make
then
	check 'substance make' "$(ctl substance make 'Smoke glass' window-glass -o json)" 'smoke-glass.material.yaml'
	check 'substance set' "$(ctl substance set smoke-glass density '2.6 g/cm3' guess -o json)" '2.6 g/cm3'
	check 'substance get' "$(ctl substance get smoke-glass density -o json)" '2600'
	check 'substance test' "$(ctl substance test bend smoke-glass,oak thickness='4 mm' -o json)" '"results"'
	check 'substance guesses' "$(ctl substance guesses smoke-glass bend -o json)" '"guesses"'
	check 'substance guesses says whether it is all' "$(ctl substance guesses smoke-glass bend -o json)" '"complete"'
	check 'substance report' "$(ctl substance report smoke-glass -o json)" 'Smoke glass'
	check 'substance parts' "$(ctl substance parts -o json)" '"costs"'
	check 'substance switch' "$(ctl substance switch weight on -o json)" 'weight'
else
	skip 'substance'
fi
# the same without an editor: what is typed and not understood is said, with exit status 2
material="${build}/lrgmaterial"
if [[ -x "${material}" ]]
then
	check 'lrgmaterial --help has examples' "$("${material}" --help)" 'Examples:'
	check 'lrgmaterial --license' "$("${material}" --license)" 'AGPL-3.0-or-later'
	check 'lrgmaterial test' "$("${material}" test bend oak thickness=4mm)" 'holds'
	for typed in 'test bend oak --helt' 'list oak' 'guesses' 'guesses oak pine' "new Slab oak ${work}/slabs more" 'report oak thick'
	do
		read -ra words <<<"${typed}"
		out="$("${material}" "${words[@]}" 2>&1)" && status=0 || status=$?
		check "lrgmaterial ${typed}: exit status" "status=${status}" 'status=2'
		check "lrgmaterial ${typed}: says why" "${out}" 'lrgmaterial'
	done
	made="$("${material}" new 'Smoke slab' oak "${work}/slabs")"
	check 'lrgmaterial new' "${made}" 'smoke-slab.material.yaml'
	check 'lrgmaterial set title says nothing of a property' \
		"[$("${material}" set "${made}" title 'Old slab' 2>&1)]" '[]'
	check 'lrgmaterial set title' "$(cat "${made}")" 'title: Old slab'
else
	skip 'lrgmaterial'
fi

if has_method foley.new
then
	check 'foley new' "$(ctl foley new sfx/smoke.rfoley footstep-gravel -o json)" 'smoke.rfoley'
	check 'foley add-layer' "$(ctl foley add-layer tone -o json)" '"index"'
	check 'foley set-layer' "$(ctl foley set-layer 0 at=0.01 -o json)" '"layers"'
	check 'foley render' "$(ctl foley render -o json)" '"peak_db"'
	check 'foley layer-types' "$(ctl foley layer-types -o json)" '"grain"'
	ctl data close sfx/smoke.rfoley --force >/dev/null 2>&1 || true
else
	skip 'foley'
fi
if has_method memory.status
then
	check 'memory status' "$(ctl memory status -o json)" '"tracked"'
	check 'memory show' "$(ctl memory show -o json)" '"panel" : "memory"'
else
	skip 'memory'
fi
if has_method network.stats
then
	check 'network stats' "$(ctl network stats -o json)" '"enabled"'
	check 'network show' "$(ctl network show -o json)" '"panel" : "network"'
else
	skip 'network'
fi

# Studio: models, grooms, renders, textures, sprites, pixel art. The long
# ones are jobs; --wait prints what they made.
if has_method mesh.build
then
	cat >"${work}/game/egg.yaml" <<-'YAML'
		version: 1
		shape:
		  type: union
		  smooth: 0.1
		  color: [0.9, 0.7, 0.2]
		  children:
		    - { type: ellipsoid, radii: [0.5, 0.6, 0.7] }
		    - { type: sphere, radius: 0.3, location: [0, 0.7, 0.4] }
	YAML
	printf 'type: groom\nname: fur\nlayers:\n- name: coat\n  kind: fur\n  density: 60\n  length: 0.12\n' \
		>"${work}/game/fur.rgroom"
	check 'mesh build --wait' "$(ctl mesh build egg.yaml models/egg.glb resolution=24 --wait -o json)" '"triangles"'
	check 'mesh build file' "$(test -s "${work}/game/models/egg.glb" && echo written)" 'written'
	check 'mesh info' "$(ctl mesh info models/egg.glb -o json)" '"submeshes"'
	check 'mesh profile' \
		"$(ctl mesh profile lathe hat.glb 'points=[[0.8,0],[0.45,0.02],[0.45,0.8],[0,0.8]]' color='#202028' -o json)" 'hat.glb'
	check 'mesh export' "$(ctl mesh export models/egg.glb egg.obj -o json)" 'egg.obj'
	check 'mesh sculpt --wait' \
		"$(ctl mesh sculpt models/egg.glb horn.rmesh 'strokes=[{"brush":"clay","radius":0.2,"view":"front","points":[[0,0]]}]' --wait -o json)" \
		'"strokes" : 1'
	check 'mesh boolean --wait' \
		"$(ctl mesh boolean models/egg.glb models/egg.glb bite.glb operation=subtract 'location=[0.4,0,0]' --wait -o json)" 'bite.glb'
	check 'mesh remesh --wait' "$(ctl mesh remesh models/egg.glb even.glb size=0.1 --wait -o json)" 'even.glb'
	check 'mesh paint --wait' "$(ctl mesh paint models/egg.glb painted.glb size=64 --wait -o json)" '"coverage"'
	check 'mesh bake --wait' "$(ctl mesh bake painted.glb models/egg.glb maps size=32 --wait -o json)" 'painted-normal.png'
	check 'mesh rig (an egg)' "$(ctl mesh rig models/egg.glb egg-man.obj)" "output"
	ctl create node Clay --kind primitive >/dev/null
	check 'sculpt open' "$(ctl sculpt open --node Clay -o json)" 'sculpts/clay.rmesh'
	check 'sculpt brush' "$(ctl sculpt brush clay radius=0.2 symmetry=x -o json)" '"clay"'
	check 'sculpt stroke' "$(ctl sculpt stroke view=front 'points=[[0,0],[0.1,0.1]]' --node Clay -o json)" '"changed" : true'
	check 'sculpt mask' "$(ctl sculpt mask fill --node Clay -o json)" '"dirty" : true'
	check 'sculpt save' "$(ctl sculpt save -o json)" '"saved" : true'
	check 'sculpt file' "$(test -s "${work}/game/sculpts/clay.rmesh" && echo written)" 'written'
	check 'groom info' "$(ctl groom info fur.rgroom -o json)" '"coat"'
	check 'groom apply --wait' "$(ctl groom apply fur.rgroom furry.glb mesh=models/egg.glb --wait -o json)" '"strands"'
	check 'texture presets' "$(ctl texture presets -o json)" '"wood"'
	check 'texture bake --wait' "$(ctl texture bake wood textures name=oak size=32 --wait -o json)" 'oak.rmat'
	check 'backdrop bake --wait' "$(ctl backdrop bake sky.hdr sky=sunset width=64 --wait -o json)" '"sun_direction"'
	check 'sprite bake --wait' \
		"$(ctl sprite bake models/egg.glb sprites/egg.rsprite directions=2 frame_width=16 frame_height=16 --wait -o json)" \
		'"animations"'
	check 'render still (a job)' \
		"$(ctl render still shots/box.png 'position=[4,3,4]' width=32 height=24 samples=2 -o json)" '"state"'
	check 'job wait' "$(ctl job wait -o json)" '"samples" : 2'
	check 'job list' "$(ctl job list -o json)" '"render.still"'
	check 'render still file' "$(test -s "${work}/game/shots/box.png" && echo written)" 'written'
	ctl render still shots/long.png 'position=[4,3,4]' width=640 height=480 samples=60000 >/dev/null
	check 'job cancel' "$(ctl job cancel -o json)" '"render.still"'
	"${ctl}" job wait >/dev/null 2>&1 && status=0 || status=$?
	check 'waiting for a cancelled job exits 1' "status=${status}" 'status=1'
	check 'render sequence without a window explains itself' \
		"$(ctl seq create seq/pan.rseq length=1 >/dev/null; ctl seq save seq/pan.rseq >/dev/null; ctl render sequence seq/pan.rseq film)" 'path_traced'
	check 'generate status (off)' "$(ctl generate status -o json)" '"enabled" : false'
	check 'generate start (off)' "$(ctl generate start sprite 'a barrel' output=art)" 'asset-generator'

	check 'pixel new' "$(ctl pixel new art/gem.aseprite 8 -o json)" '"width" : 8'
	check 'pixel draw' "$(ctl pixel draw rows 'at=[2,2]' 'rows=["ab","ba"]' 'legend={"a":"#ff0000","b":"#0000ff"}' -o json)" \
		'"changed" : true'
	check 'pixel draw (shape)' "$(ctl pixel draw line 'from=[0,7]' 'to=[7,7]' color='#00ff00' -o json)" '"changed" : true'
	check 'pixel get' "$(ctl pixel get -o json)" '"..ab...."'
	check 'pixel undo' "$(ctl pixel undo -o json)" '"redo" : "Draw"'
	check 'pixel redo' "$(ctl pixel redo -o json)" '"undo" : "Draw"'
	check 'pixel select' "$(ctl pixel select rectangle 'at=[2,2]' 'size=[2,2]' -o json)" '"selected_pixels" : 4'
	check 'pixel transform' "$(ctl pixel transform move 'by=[1,0]' -o json)" '"changed" : true'
	ctl pixel select none >/dev/null
	check 'pixel layer' "$(ctl pixel layer add name=Shine -o json)" '"Shine"'
	check 'pixel frame' "$(ctl pixel frame duplicate -o json)" '"frame" : 1'
	check 'pixel tag' "$(ctl pixel tag add spin direction=ping-pong -o json)" '"ping-pong"'
	check 'pixel palette' "$(ctl pixel palette builtin gameboy -o json)" '"#0f380f"'
	ctl pixel layer select layer=0 >/dev/null
	check 'pixel fix' "$(ctl pixel fix outline color='#101010' -o json)" '"pixels"'
	check 'pixel resize' "$(ctl pixel resize 12 10 -o json)" '"height" : 10'
	check 'pixel tool' "$(ctl pixel tool ellipse filled=true -o json)" '"ellipse"'
	check 'pixel save' "$(ctl pixel save -o json)" '"dirty" : false'
	check 'pixel export' "$(ctl pixel export art/gem.gif scale=4 -o json)" 'gem.gif'
	check 'pixel show' "$(ctl pixel show art/gem.aseprite -o json)" '"panel" : "pixel:'
	check 'pixel list' "$(ctl pixel list -o json)" 'gem.aseprite'
	check 'pixel close' "$(ctl pixel close -o json)" '"closed"'
	check 'pixel convert' "$(ctl pixel convert art/gem.aseprite sprites/gem.rsprite -o json)" 'gem.png'
	check 'pixel cleanup --wait' "$(ctl pixel cleanup sprites/gem.png art/clean.png colors=4 --wait -o json)" '"colors"'
	check 'asset new pixel' "$(ctl asset new pixel path=art/blank.aseprite -o json)" 'blank.aseprite'
else
	skip 'studio'
fi

# 0.8.3: asset sources (none registered without a game module).
check 'source list empty' "$(ctl source list -o json)" '[]'
"${ctl}" source ls nope >/dev/null 2>&1 && status=0 || status=$?
check 'unknown source exits 1' "status=${status}" 'status=1'
"${ctl}" source frobnicate >/dev/null 2>&1 && status=0 || status=$?
check 'source usage error exits 2' "status=${status}" 'status=2'

# Persistence and validation.
check 'save' "$(ctl save)" 'saved'
check 'saved file has the nodes' "$(cat "${work}/game/levels/main.rlevel")" 'Barrel'
check 'validate passes' "$(ctl validate; echo "status=$?")" 'status=0'

# Errors and exit codes.
"${ctl}" get node nope >/dev/null 2>&1 && status=0 || status=$?
check 'missing node exits 1' "status=${status}" 'status=1'
"${ctl}" frobnicate >/dev/null 2>&1 && status=0 || status=$?
check 'usage error exits 2' "status=${status}" 'status=2'

# Air: the methods that work beside the editor answer once, when done.
check 'air info' "$(ctl air info -o json)" '"level_min"'
check 'air materials' "$(ctl air materials -o json)" '"said_by"'
check 'air breathe' "$(ctl air breathe low -o json)" '"materials"'
check 'air breathe is one undo step' "$(ctl undo && ctl get nodes -o name)" 'node/Ground'
check 'air sounds' "$(ctl air sounds -o json)" '"listener"'
check 'air sounds for a head' "$(ctl air sounds 'listener=[0,1,0]' 'forward=[1,0,0]' -o json)" '"listener"'
check 'air heads' "$(ctl air heads -o json)" '"ear_to_ear_us"'
check 'air show' "$(ctl air show rooms -o json)" '"page" : "rooms"'
check 'air bake' "$(ctl air bake air/smoke.rair level=0 seconds=0.1 -o json)" '"kind" : "air.bake"'

# Electricity and machines.
check 'power items' "$(ctl power items -o json)" '"power-mains"'
check 'power create' "$(ctl power create power-mains 'location=[-3,1.5,0]')" 'name: Mains'
ctl power create power-breaker 'location=[-2,1.5,0]' >/dev/null
ctl power create power-lamp 'location=[2,2,0]' >/dev/null
check 'power create brings electric3d' "$(ctl get nodes -o name)" 'node/Electricity'
ctl power connect Mains Breaker >/dev/null
check 'power connect' "$(ctl power connect Breaker Lamp area=1.5 name=Line)" 'name: Line'
check 'power info' "$(ctl power info 2 -o json)" '"taken_watts"'
check 'power read' "$(ctl power read Line)" 'bears_amps: '
check 'power switch' "$(ctl power switch Breaker off)" 'closed: false'
check 'power switch is an edit' "$(ctl power read Line)" 'watts: 0'
check 'power cable' "$(ctl power cable 16 15)" 'area: 1.5'
check 'power presets' "$(ctl power presets wire3d -o json)" 'wire3d'
check 'power show' "$(ctl power show check overlay=volts)" 'overlay: volts'
check 'power show with a switch' "$(ctl power show circuit draw_cable=on)" 'draw_cable: true'
check 'power show with a switch off' "$(ctl power show circuit draw_cable=off)" 'draw_cable: false'

# Firearms.
check 'firearm give' "$(ctl firearm give pistol-1911 --node Line)" 'firearm: pistol-1911'
check 'firearm list' "$(ctl firearm list -o json)" '"rifle-308"'
check 'firearm info' "$(ctl firearm info firearm=rifle-308 -o json)" '"high_cm"'
check 'firearm strike' "$(ctl firearm strike firearm=rifle-308 cartridge=7-62x51-ap -o json)" '"only_core"'
check 'firearm fire' "$(ctl firearm fire firearm=pistol-9mm shots=5 -o json)" '"group_cm"'
check 'firearm problems' "$(ctl firearm problems)" 'kind: no-muzzle'

# Fire.
check 'fire give' "$(ctl fire give log --node Line)" 'thing: log'
check 'fire list' "$(ctl fire list -o json)" '"oak"'
check 'fire info' "$(ctl fire info Line -o json)" '"flame_height"'
check 'fire info by material' "$(ctl fire info material=pine -o json)" '"critical_kw_m2"'
check 'fire run --wait' "$(ctl fire run Line seconds=5 --wait -o json)" '"no_flashover"'
check 'fire problems' "$(ctl fire problems)" 'kind: no-air'

# Explosives.
check 'blast give' "$(ctl blast give charge-10kg --node Line)" 'thing: charge-10kg'
check 'blast list' "$(ctl blast list -o json)" '"air-charge3d"'
check 'blast info' "$(ctl blast info Line -o json)" '"eardrums"'
check 'blast info by mass' "$(ctl blast info mass=14 explosive=comp-b casing=shell-105 -o json)" '"harms_to"'
check 'blast run --wait' "$(ctl blast run Line seconds=1 --wait -o json)" '"exploded"'
check 'blast give a grenade' "$(ctl blast give frag --node Line)" 'thing: frag'
check 'blast run throw' "$(ctl blast run Line 'throw=[10,6,0]' seconds=1 --wait -o json)" 'is thrown'
check 'blast problems' "$(ctl blast problems)" 'kind: flames'

# People with guns.
check 'fight give' "$(ctl fight give veteran --node Line team=red)" 'preset: veteran'
check 'fight list' "$(ctl fight list -o json)" '"presets"'
check 'fight info' "$(ctl fight info Line -o json)" '"does"'
check 'fight run --wait' "$(ctl fight run seconds=1 --wait -o json)" '"sides"'
check 'fight run with smoke' "$(ctl fight run seconds=1 'smoke=[3,0,0]' --wait -o json)" '"fighters"'
check 'fight problems' "$(ctl fight problems)" 'kind: sides'
check 'life show fighters' "$(ctl life show fighters overlay=fight)" 'page: fighters'
# the life that came with them would be somebody more for the checks of life below
check 'undo fight give' "$(ctl undo)" ''

# People on foot.
check 'foot wear' "$(ctl foot wear boot --node Line)" 'footwear: boot'
check 'foot list' "$(ctl foot list -o json)" '"snowshoe"'
check 'foot info' "$(ctl foot info footwear=tennis -o json)" '"walk_db"'
check 'foot problems' "$(ctl foot problems)" 'kind: nobody'

# Vehicles.
check 'vehicle list' "$(ctl vehicle list -o json)" '"vehicle-chassis"'
check 'vehicle create' "$(ctl vehicle create vehicle-chassis 'location=[40,0,40]')" 'name: Chassis'
check 'vehicle create surface' "$(ctl vehicle create surface-ice 'location=[40,-0.03,40]')" 'name: Ice'
check 'vehicle info' "$(ctl vehicle info Chassis -o json)" '"curve"'
check 'vehicle problems' "$(ctl vehicle problems)" 'vehicles: 1'
check 'vehicle systems' "$(ctl vehicle systems Chassis preset=full)" 'said_by: its preset'
check 'vehicle systems switch' "$(ctl vehicle systems Chassis fuel off)" 'said_by: the vehicle'
check 'vehicle systems switch by name' "$(ctl vehicle systems Chassis system=fuel state=on -o json)" '"own" : "on"'
check 'vehicle presets' "$(ctl vehicle presets)" 'Packed snow'
ctl vehicle preset 'Ready to drive' --node Chassis >/dev/null
"${ctl}" vehicle state Chassis >/dev/null 2>&1 && status=0 || status=$?
check 'vehicle crash' "$(ctl vehicle crash Chassis speed=40 overlap=0.4 from=right belted=off -o json)" '"hardest_g"'
check 'vehicle setup' "$(ctl vehicle setup Chassis axle:0/spring=30 gearbox/final=3.7)" 'n_set: 2'
check 'vehicle setup names its file' "$(ctl vehicle setup Chassis reset=gearbox/final -o json)" '"file" : "setups/chassis.setup.yaml"'
check 'vehicle bench' "$(ctl vehicle bench Chassis tests=brakes,skid-pad friction=0.6 axle:0/bar=20 -o json)" '"setup"'
check 'vehicle setup is as it was' "$(ctl vehicle setup Chassis)" 'n_set: 1'
check 'vehicle setup back' "$(ctl vehicle setup Chassis reset=true)" 'n_set: 0'
check 'vehicle state needs a level that plays' "status=${status}" 'status=1'
ctl run play.start >/dev/null
sleep 1
check 'vehicle drive' "$(ctl vehicle drive Chassis throttle=0.5 mode=drive)" 'throttle: 0.5'
check 'vehicle drive lights' "$(ctl vehicle drive Chassis lights=high wipers=2 horn=on -o json)" '"lights" : "high"'
check 'vehicle drive lights off' "$(ctl vehicle drive Chassis lights=off -o json)" '"lights" : "off"'
check 'vehicle fault' "$(ctl vehicle fault Chassis cooling/hose amount=0.5 -o json)" '"cooling/hose" : 0.5'
check 'vehicle fault repair' "$(ctl vehicle fault Chassis repair=on)" 'can_break'
check 'vehicle state' "$(ctl vehicle state Chassis -o json)" '"running"'
ctl run play.stop >/dev/null
check 'vehicle show' "$(ctl vehicle show engine lines=false)" 'lines: false'

# Ground that gives.
check 'ground items' "$(ctl ground items -o json)" '"ground-bed-mud"'
check 'ground create' "$(ctl ground create ground-yard 'location=[200,0,200]')" 'name: Ground'
check 'ground info' "$(ctl ground info -o json)" '"beds"'
check 'ground probe' "$(ctl ground probe '[200,205]' -o json)" '"wheel_sinks"'
check 'ground try' "$(ctl ground try '[200,205]' charge=1 buried=0.3)" 'deepest'
check 'ground drop' "$(ctl ground drop)" 'changed: true'
check 'ground try a wheel' "$(ctl ground try '[198,205]' 'to=[202,205]' load=400)" 'deepest'
check 'ground stroke' "$(ctl ground stroke dig '[[198,205],[202,205]]' radius=0.8 depth=0.2)" '.rground'
check 'ground problems' "$(ctl ground problems -o json | tr -d ' \n')" '"findings":[]'
check 'ground presets' "$(ctl ground presets)" 'Deep mud'
check 'ground show' "$(ctl ground show here lines=false)" 'lines: false'
check 'ground clear' "$(ctl ground clear)" 'changed: true'
"${ctl}" ground probe '[900,900]' >/dev/null 2>&1 && status=0 || status=$?
check 'ground probe beside the ground fails' "status=${status}" 'status=1'

# What lives.
check 'life items' "$(ctl life items -o json)" '"life-deer"'
check 'life create' "$(ctl life create life-deer 'location=[4,0,4]')" 'name: Deer'
check 'life create brings life3d' "$(ctl get nodes -o name)" 'node/Life'
check 'life info finds what is missing' "$(ctl life info -o json)" '"no-water"'
ctl life create life-water 'location=[12,0,4]' >/dev/null
ctl life create life-grass 'location=[4,0,16]' >/dev/null
check 'life info' "$(ctl life info 9 -o json)" '"species" : "deer"'
check 'life info finds nothing more' "$(ctl life info 9 -o json | tr -d ' \n')" '"findings":[]'
check 'life read' "$(ctl life read Deer -o json)" '"memories"'
check 'life time' "$(ctl life time 6.5 day_length=600)" 'hour: 6.5'
check 'life presets' "$(ctl life presets place3d -o json)" 'Meadow'
check 'life show' "$(ctl life show creatures overlay=wants creature=Deer)" 'overlay: wants'
# a meadow makes the level so wide that air.info takes seconds below
for node in Meadow Grass Pond Deer Life
do
	ctl delete node "${node}" >/dev/null 2>&1 || true
done

# Logs and events.
check 'logs' "$(ctl logs --tail 50)" 'editor'
( "${ctl}" events changed >"${work}/events.out" 2>&1 & echo $! >"${work}/events.pid" )
sleep 0.4
ctl set node Box visible=true >/dev/null
sleep 0.4
kill "$(cat "${work}/events.pid")" 2>/dev/null || true
check 'events stream' "$(cat "${work}/events.out")" '"event":"changed"'

# until_replies LAST FILE: waits until the replies with the ids 1 to LAST are in the file,
# in any order, 60 s at most. A loaded machine takes longer than any fixed wait.
until_replies () {
	local i
	local id=1

	for (( i = 0; i < 300; i++ ))
	do
		while (( id <= ${1} )) && grep -q "\"id\":${id}[,}]" "${2}" 2>/dev/null
		do
			id=$(( id + 1 ))
		done
		(( id > ${1} )) && return 0
		sleep 0.2
	done
	return 0
}

# MCP bridge (only when built with MCP).
if "${ctl}" mcp </dev/null 2>&1 | grep -q 'without MCP'
then
	echo 'ok - mcp skipped (built without MCP)'
else
	mcp_in='{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"smoke","version":"1"}}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","id":2,"method":"tools/list"}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"create_node","arguments":{"name":"AIBox","primitive":"torus","location":[0,1,0]}}}
{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"get_node","arguments":{"node":"nope"}}}
{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"data_list","arguments":{}}}
{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"air_info","arguments":{}}}'
	# Keep stdin open until all replies are there, as real MCP clients do.
	# shellcheck disable=SC2094 # the replies are read while they are written, on purpose
	{ printf '%s\n' "${mcp_in}"; until_replies 6 "${work}/mcp.out"; } | timeout 90 "${ctl}" mcp >"${work}/mcp.out" 2>&1
	out="$(<"${work}/mcp.out")"
	check 'mcp initialize' "${out}" '"name":"libregnum-editor"'
	check 'mcp tools/list' "${out}" '"name":"create_node"'
	check 'mcp power tools' "${out}" '"name":"power_connect"'
	check 'mcp vehicle tools' "${out}" '"name":"vehicle_drive"'
	check 'mcp vehicle crash' "${out}" '"name":"vehicle_crash"'
	check 'mcp vehicle setup' "${out}" '"name":"vehicle_setup"'
	check 'mcp vehicle bench' "${out}" '"name":"vehicle_bench"'
	check 'mcp ground tools' "${out}" '"name":"ground_stroke"'
	check 'mcp life tools' "${out}" '"name":"life_read"'
	check 'mcp tilemap tools' "${out}" '"name":"paint_tiles"'
	check 'mcp 0.8.1 tools' "${out}" '"name":"set_asset_meta"'
	check 'mcp code tools' "${out}" '"name":"code_open"'
	check 'mcp data tools' "${out}" '"name":"data_set"'
	check 'mcp palette and preferences tools' "${out}" '"name":"open_preferences"'
	check 'mcp hierarchy_filter' "${out}" '"name":"hierarchy_filter"'
	check 'mcp material tools' "${out}" '"name":"material_set"'
	check 'mcp shader graph tools' "${out}" '"name":"shadergraph_connect"'
	check 'mcp environment tools' "${out}" '"name":"environment_set"'
	check 'mcp post tools' "${out}" '"name":"post_save_look"'
	check 'mcp lod and layer tools' "${out}" '"name":"set_view_layers"'
	check 'mcp bake tools' "${out}" '"name":"bake_start"'
	check 'mcp sequence tools' "${out}" '"name":"sequence_add_key"'
	check 'mcp skel2d tools' "${out}" '"name":"skel2d_paint_weights"'
	check 'mcp anim tools' "${out}" '"name":"anim_add_transition"'
	check 'mcp bonemap and clip tools' "${out}" '"name":"clip_set_morph"'
	check 'mcp physics tools' "${out}" '"name":"physics_set_joint"'
	check 'mcp physics layer tools' "${out}" '"name":"physics_layers_set_collides"'
	check 'mcp physasset tools' "${out}" '"name":"physasset_simulate"'
	check 'mcp physics_layers_get is read-only and takes no params' \
		"$(grep -F '"id":2,' <<<"${out}" | tr -d '\n' | grep -o '"name":"physics_layers_get"[^]]*' | head -n 1)" \
		'"properties":{}},"annotations":{"readOnlyHint":true'
	check 'mcp bake_progress is read-only and takes no params' \
		"$(grep -F '"id":2,' <<<"${out}" | tr -d '\n' | grep -o '"name":"bake_progress"[^]]*' | head -n 1)" \
		'"properties":{}},"annotations":{"readOnlyHint":true'
	check 'mcp 0.8.3 source tools' "${out}" '"name":"source_import"'
	check 'mcp navigation tools' "${out}" '"name":"nav_area_box_add"'
	check 'mcp behaviour tree tools' "${out}" '"name":"bt_add_node"'
	check 'mcp state machine tools' "${out}" '"name":"fsm_add_transition"'
	check 'mcp ai tools' "${out}" '"name":"ai_set_key"'
	check 'mcp particle tools' "${out}" '"name":"particles_add_module"'
	check 'mcp weather tools' "${out}" '"name":"weather_set_param"'
	check 'mcp terrain tools' "${out}" '"name":"terrain_stroke"'
	check 'mcp voxel tools' "${out}" '"name":"voxel_extrude"'
	check 'mcp destruction tools' "${out}" '"name":"destruction_detonate"'
	check 'mcp water tools' "${out}" '"name":"water_add_point"'
	check 'mcp mixer tools' "${out}" '"name":"mixer_set_send"'
	check 'mcp song tools' "${out}" '"name":"song_apply"'
	check 'mcp song_import_audio' "${out}" '"name":"song_import_audio"'
	check 'mcp substance tools' "${out}" '"name":"substance_test"'
	check 'mcp hair tools' "${out}" '"name":"hair_set"'
	check 'mcp substance_compare' "${out}" '"name":"substance_compare"'
	check 'mcp substance_show' "${out}" '"name":"substance_show"'
	# it writes a file when wav is given; the hint is left out where it is false
	check 'mcp substance_test is not read-only' \
		"$(grep -F '"id":2,' <<<"${out}" | sed 's/{"name":/\n&/g' | grep -F '"name":"substance_test"' | grep -vc readOnlyHint) without" \
		'1 without'
	check 'mcp substance_compare is read-only' \
		"$(grep -F '"id":2,' <<<"${out}" | sed 's/{"name":/\n&/g' | grep -F '"name":"substance_compare"' | grep -c readOnlyHint) hints" \
		'1 hints'
	check 'mcp foley tools' "${out}" '"name":"foley_add_layer"'
	check 'mcp audio_formats' "${out}" '"name":"audio_formats"'
	check 'mcp audio tools' "${out}" '"name":"audio_curve"'
	check 'mcp tiles tools' "${out}" '"name":"tiles_refresh"'
	check 'mcp tileset tools' "${out}" '"name":"tileset_rule_tile"'
	check 'mcp sprite tools' "${out}" '"name":"sprite_clip_frame"'
	check 'mcp mesh and groom tools' "${out}" '"name":"groom_apply"'
	check 'mcp render tools' "${out}" '"name":"render_sequence"'
	check 'mcp job tools' "${out}" '"name":"job_status"'
	check 'mcp pixel tools' "${out}" '"name":"pixel_draw"'
	check 'mcp bake and generate tools' "${out}" '"name":"generate_start"'
	check 'mcp asset_new' "${out}" '"name":"asset_new"'
	check 'mcp debugger tools' "${out}" '"name":"debug_set_breakpoint"'
	check 'mcp language server tools' "${out}" '"name":"lsp_definition"'
	check 'mcp profiler tools' "${out}" '"name":"profiler_compare"'
	check 'mcp frame debugger tools' "${out}" '"name":"frame_scrub"'
	check 'mcp tool script tools' "${out}" '"name":"script_run_tool"'
	check 'mcp debug_state is read-only and takes no params' \
		"$(grep -F '"id":2,' <<<"${out}" | tr -d '\n' | grep -o '"name":"debug_state"[^]]*' | head -n 1)" \
		'"properties":{}},"annotations":{"readOnlyHint":true'
	check 'mcp nav_get is read-only and takes no params' \
		"$(grep -F '"id":2,' <<<"${out}" | tr -d '\n' | grep -o '"name":"nav_get"[^]]*' | head -n 1)" \
		'"properties":{}},"annotations":{"readOnlyHint":true'
	check 'mcp inspector_state is read-only and takes no params' \
		"$(grep -F '"id":2,' <<<"${out}" | tr -d '\n' | grep -o '"name":"inspector_state"[^]]*' | head -n 1)" \
		'"properties":{}},"annotations":{"readOnlyHint":true'
	check 'mcp data_list' "${out}" '"id":5,"result":{"content":[{"type":"text","text":"[]"}]}'
	check 'mcp create_node' "$(ctl get nodes -o name)" 'node/AIBox'
	check 'mcp air_info' "$(grep -F '"id":6,' <<<"${out}")" 'level_min'
	check 'mcp tool error' "${out}" '"isError":true'
fi

ctl quit --force >/dev/null
wait "${editor_pid}" 2>/dev/null || true
editor_pid=''

# In-process MCP: lrgeditor --mcp, stdout must stay pure JSON-RPC.
if "${editor}" --help 2>/dev/null | grep -q -- '--mcp'
then
	# shellcheck disable=SC2094 # as above
	{ printf '%s\n' \
		'{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"smoke","version":"1"}}}' \
		'{"jsonrpc":"2.0","method":"notifications/initialized"}' \
		'{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"editor_info","arguments":{}}}' \
		'{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"air_info","arguments":{}}}' \
		'{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"air_show","arguments":{"page":"nowhere"}}}'; until_replies 4 "${work}/mcp-in.out"; } \
		| timeout 90 "${editor}" --mcp --settings "${work}/editor.yaml" "${work}/game" >"${work}/mcp-in.out" 2>/dev/null
	out="$(<"${work}/mcp-in.out")"
	check 'lrgeditor --mcp answers' "${out}" 'game/levels/main.rlevel'
	check 'lrgeditor --mcp air_info' "$(grep -F '"id":3,' <<<"${out}")" 'findings'
	check 'lrgeditor --mcp error of a long tool' "$(grep -F '"id":4,' <<<"${out}")" '"isError":true'
	check 'lrgeditor --mcp stdout is only JSON' "$(grep -cv '^{' <<<"${out}" || true)" '0'
fi

if [[ "${failures}" -gt 0 ]]
then
	echo "editorctl-smoke: ${failures} check(s) failed"
	exit 1
fi
echo 'editorctl-smoke: all checks passed'
