#!/bin/bash
# test-examples-smoke.sh - run the headless examples small and check their output
# Copyright (C) 2026  Zach Podbielniak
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
# Usage: test-examples-smoke.sh <examples-build-dir>
#   e.g. tests/test-examples-smoke.sh examples/build/release/examples
#
# Each case runs one example that renders without a display into a fresh
# temp directory (small size, no video), then checks every file it must
# write exists and is not empty.  DISPLAY and WAYLAND_DISPLAY are unset, and
# XDG_RUNTIME_DIR is elsewhere (libwayland tries wayland-0 in it by itself),
# so nothing can open on the developer's desktop.  The examples that need a
# window get one on the private X server of build-aux/xrun.sh, and are
# skipped where it finds none.  Prints TAP.
#
# photoreal-game is not here: on a processor its first frame takes minutes.

set -o nounset
set -o pipefail

# name | arguments (OUT is replaced by the temp dir) | files that must exist | folder to run in
CASES=(
	'reel-captions-demo|--out OUT --scale 0.25 --no-video|reel-captions-demo-day.png reel-captions-demo-dissolve.png reel-captions-demo-night.png'
	'skeleton2d-talking-head|--out OUT --scale 0.25 --no-video|frames/frame_00000.png frames/frame_00050.png'
	'skeleton2d-shape-sheet|--out OUT --cell 64|shape-sheet.png'
	'cookbook|--out OUT --size 160x100 --pitfalls|cookbook-aa-shapes.png cookbook-sdf-character-bust.png cookbook-speech-bubble-layout.png cookbook-particles-glow.png'
	'image-quality-showcase|--out OUT --size 320x160|image-quality-showcase.png'
	'sdf-portrait|--out OUT --size 80x100 --samples 1|sdf-portrait.png'
	'path-tracer-showcase|--out OUT --size 64x36 --samples 1 --threads 2 --extra|path-tracer-showcase.png path-tracer-showcase-noisy.png path-tracer-showcase-albedo.png path-tracer-showcase-normal.png'
	'cinematic-render|--output OUT/frame.png --still 36 --path-traced 1 -m 1 -n 1 --size 64x36 --quiet|frame.png'
	'procedural-gallery|--out OUT --size 48|textures.png backdrops.png'
	'frame-layout-poster|--out OUT --size 480x270 --debug-boxes|frame-layout-poster.png frame-layout-poster-debug.png'
	'sprite-bake|--out OUT --size 32 --directions 4 --threads 2 --normals --emissive --zoom 2|dragon.png dragon.rsprite dragon-normal.png dragon-emissive.png dragon-preview.png'
	'studio-duck|--out OUT --still --sprites --glb --size 64x48 --samples 1 --detail 0.3|duck-still.png duck-sprites.png duck-sprites.rsprite duck.glb'
	'game-voxel-world|--self-test --out OUT|voxel-world-report.yaml regions/r.0.0.0.rvreg voxel-knight-report.yaml'
	'voxel-model-viewer|--self-test --out OUT|voxel-model-viewer-report.yaml knight.vox knight.qb knight.rvoxel knight.rvoxel.bin'
	'game-destruction|--self-test|'
	'destruction-2d|--self-test|'
	'destruction-builder|--self-test|'
	'vehicle-damage|--self-test|'
	'destruction-procgen|--self-test|'
	'destruction-replication|--self-test|'
	'destruction-fire|--self-test|'
	'destruction-ai|--self-test|'
	'binaural-demo|--self-test|'
	'power-house|--self-test|'
	'workshop-machines|--self-test|'
	'wild-valley|--self-test|'
	'village-day|--self-test|'
	'hrtf-fitting|--self-test|'
	'netcode-demo||'
	'relay-demo|--self-test|'
	'lag-compensation-demo||'
	'liquids|--license|'
	'liquid-mix|--license|'
	'ocean|--license|'
	'softspeed|--seconds 1 data/soft/first.rlevel||examples'
	'stumble|--scene 1||examples'
	'bedroom|--seconds 1||examples'
	'flesh|--scene 1||examples'
	'coat-water|--numbers|'
	'bed|--license|'
	'cushions|--license|'
	'springs|--license|'
	'corner-drift|--self-test||examples'
	'winter-start|--self-test||examples'
	'brake-failure|--self-test||examples'
	'crash-lab|--self-test||examples'
	'crash-dummies|--self-test||examples'
	'drag-race|--self-test||examples'
	'offroad-run|--self-test||examples'
	'hike|--self-test||examples'
	'brass|--self-test||examples'
	'dirty-gun|--self-test||examples'
	'gel-test|--self-test||examples'
	'hard-targets|--self-test||examples'
	'armor-test|--self-test||examples'
	'water-and-sand|--self-test||examples'
	'campfire|--self-test||examples'
	'house-fire|--self-test||examples'
	'smoke-screen|--self-test||examples'
	'oil-well|--self-test||examples'
	'night-patrol|--self-test||examples'
	'training-yard|--self-test||examples'
	'training-yard|--self-test --view third||examples'
	'winch-out|--self-test||examples'
	'convoy|--self-test||examples'
	'tuning|--self-test||examples'
	'bulldozer|--self-test||examples'
	'excavator|--self-test||examples'
	'tnt-craters|--self-test||examples'
)

# the same, with a window
WINDOW_CASES=(
	'strands|--numbers|'
	'cutscene-demo|--shots OUT/shots --frames 31 --every 30|shots/cutscene-0000.png shots/cutscene-0030.png'
	'realtime-showcase|--frames 2 --size 90 --out OUT|frame-0001.png frame-0002.png'
	'sculpt-head|--out OUT/head.png|head.png'
	'ground-look|--out OUT ruts-clay|ruts-clay.png'
	'procedural-gallery|--out OUT --size 48 --engine|engine.png'
)

XRUN="$(realpath -- "$(dirname -- "${BASH_SOURCE[0]}")/../build-aux/xrun.sh")"

run_case () {
	if [[ $# -lt 3 ]]
	then
		echo "run_case() requires 3 positional arguments"
		echo 'run_case <bin-dir> <index> <case> [wrapper...]'
		exit 1
	fi

	local bin_dir="${1}"
	local index="${2}"
	local spec="${3}"
	local -a wrapper=("${@:4}")
	local name
	local args
	local files
	local folder
	local out
	local file
	local log
	local -a argv

	IFS='|' read -r name args files folder <<< "${spec}"
	out="$(mktemp -d "${TMPDIR:-/tmp}/lrg-example-smoke-XXXXXX")"
	log="${out}/run.log"

	if [[ ! -x "${bin_dir}/${name}" ]]
	then
		echo "not ok ${index} ${name} - not built (${bin_dir}/${name})"
		rm -r -- "${out}"
		return 1
	fi

	read -r -a argv <<< "${args//OUT/${out}}"
	if ! env --chdir="${folder:-.}" -u DISPLAY -u WAYLAND_DISPLAY XDG_RUNTIME_DIR="${out}" LRG_EXTERNAL_EDITOR=none \
		"${wrapper[@]}" "${bin_dir}/${name}" "${argv[@]}" > "${log}" 2>&1
	then
		echo "not ok ${index} ${name} - exited non-zero"
		sed 's/^/# /' "${log}"
		rm -r -- "${out}"
		return 1
	fi

	for file in ${files}
	do
		if [[ ! -s "${out}/${file}" ]]
		then
			echo "not ok ${index} ${name} - missing or empty ${file}"
			rm -r -- "${out}"
			return 1
		fi
	done

	echo "ok ${index} ${name}"
	rm -r -- "${out}"
	return 0
}

main () {
	if [[ $# -ne 1 ]]
	then
		echo "main() requires 1 positional argument"
		echo 'test-examples-smoke.sh <examples-build-dir>'
		exit 1
	fi

	local bin_dir
	local failed=0
	local i
	local logs
	# side by side, but not on all processors: most of them use several threads
	local jobs="${LRG_SMOKE_JOBS:-$(( ($(nproc) + 3) / 4 ))}"

	bin_dir="$(realpath -- "${1}")"
	logs="$(mktemp -d "${TMPDIR:-/tmp}/lrg-example-logs-XXXXXX")"

	local n="${#CASES[@]}"
	local display=0

	if "${XRUN}" true > /dev/null 2>&1
	then
		display=1
	fi
	echo "1..$((n + ${#WINDOW_CASES[@]}))"
	for i in "${!CASES[@]}"
	do
		while [[ $(jobs -rp | wc -l) -ge ${jobs} ]]
		do
			wait -n
		done
		run_case "${bin_dir}" "$((i + 1))" "${CASES[${i}]}" > "${logs}/${i}" &
	done
	wait
	for i in "${!CASES[@]}"
	do
		cat -- "${logs}/${i}"
		grep -q '^ok ' "${logs}/${i}" || failed=1
	done
	rm -r -- "${logs}"
	for i in "${!WINDOW_CASES[@]}"
	do
		if [[ ${display} -eq 0 ]]
		then
			echo "ok $((n + i + 1)) ${WINDOW_CASES[${i}]%%|*} # SKIP no private X server"
			continue
		fi
		run_case "${bin_dir}" "$((n + i + 1))" "${WINDOW_CASES[${i}]}" "${XRUN}" || failed=1
	done
	exit "${failed}"
}

main "$@"
