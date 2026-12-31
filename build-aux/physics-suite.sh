#!/bin/bash
# physics-suite.sh - every number of the air and liquid modules that a formula or
# a paper knows, in one table
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
#   build-aux/physics-suite.sh BINDIR          print the table
#   build-aux/physics-suite.sh BINDIR --write  also put it into the documentation
#   build-aux/physics-suite.sh BINDIR --check  also say where the documentation is stale
#
# The checks are asserts of the ordinary tests (tests/lrg-physics-check.h), so
# the table cannot say something that is not tested.  It runs in tests/; "make
# physics" does that.  PHYSICS_JOBS tests run at a time (default 4).

set -u

usage () {
	cat <<'EOF'
Usage: physics-suite.sh BINDIR [--write|--check]
       physics-suite.sh -h|--help
       physics-suite.sh --license

Runs the tests in BINDIR whose results a formula or a paper knows, and prints
them in one table. To be started in tests/; "make physics", "make physics-write"
and "make physics-check" do that. PHYSICS_JOBS tests run at a time (default 4).

  --write    also put the table into docs/modules/air/physics.org
  --check    also say where that page is stale

Examples:
  cd tests && ../build-aux/physics-suite.sh build/release/tests
  cd tests && PHYSICS_JOBS=2 ../build-aux/physics-suite.sh build/release/tests --check
EOF
}

case ${1:-} in
-h|--help)
	usage
	exit 0
	;;
--license)
	echo 'AGPL-3.0-or-later'
	exit 0
	;;
''|-*)
	usage >&2
	exit 2
	;;
esac
case ${2:-} in
''|--write|--check) ;;
*)
	echo "physics-suite.sh: unknown mode ${2}" >&2
	usage >&2
	exit 2
	;;
esac

# on the processor, and no window on anybody's desktop
unset DISPLAY WAYLAND_DISPLAY
bin=$1
mode=${2:-}
page=../docs/modules/air/physics.org
# the tests that have such checks, in the order of the table; the long ones run
# beside the others
tests="test-air-gas /air-gas/air
test-air-gas /air-gas/doorway
test-air-gas /air-gas/hatch
test-air-gas /air-gas/tank
test-air-gas /air-gas/ventilation
test-air-gas /air-gas/decompression
test-air-gas /air-gas/walls
test-air-gas /air-gas/flames
test-air-layers /air-layers/doorway
test-air-layers /air-layers/creep
test-air-layers /air-layers/breathing
test-air-layers /air-layers/plume
test-air-layers /air-layers/room-fires
test-air-tools /air-tools/vent
test-air-tools /air-tools/tank
test-air-tools /air-tools/source
test-air-tools /air-tools/report-more
test-air-wind /air-wind/profile
test-air-wind /air-wind/hill
test-air-wind /air-wind/cube
test-air-wind /air-wind/gap
test-air-wind /air-wind/gusts
test-air-forces /air-forces/coefficients
test-air-forces /air-forces/terminal
test-air-forces /air-forces/tipping
test-air-forces /air-forces/door
test-air-forces /air-forces/person
test-air-pane /air-pane/strength
test-air-pane /air-pane/person
test-air-smoke /air-smoke/kept
test-air-smoke /air-smoke/front
test-air-smoke /air-smoke/plume
test-air-wave /air-wave/box-modes
test-air-wave /air-wave/modes-off-lattice
test-air-wave /air-wave/open-space
test-air-wave /air-wave/wall
test-air-wave /air-wave/reverberation
test-air-wave /air-wave/aperture
test-air-sound /air-sound/air
test-air-sound /air-sound/mass-law
test-air-sound /air-sound/closed-door
test-air-sound /air-sound/way
test-air-sound /air-sound/rooms
test-air-sound /air-sound/room-response
test-air-sound /air-sound/pitch
test-air-sound /air-sound/far-ways
test-air-sound /air-sound/ears
test-air-join /air/join/wind-noise
test-air-shot /air/shot/muzzle-level
test-air-shot /air/shot/muzzle-direction
test-air-shot /air/shot/suppressor
test-air-shot /air/shot/crack-times
test-air-shot /air/shot/crack-shape
test-air-shot /air/impact/hertz
test-air-shot /air/impact/casings
test-air-shot /air/blast/table
test-air-shot /air/blast/shape
test-air-shot /air/blast/suction
test-air-shot /air/blast/rooms
test-air-shot /air/blast/corner
test-air-shot /air/blast/advances
test-air-shot /air/field/decay
test-air-shot /air/field/ground
test-air-shot /air/microphone/overload
test-liquid-flow /liquid/flow/dam-dry
test-liquid-flow /liquid/flow/dam-wet
test-liquid-flow /liquid/flow/seiche
test-liquid-flow /liquid/flow/weir
test-liquid-flow /liquid/flow/orifice
test-liquid-flow /liquid/flow/film
test-liquid-flow /liquid/flow/both-ways
test-liquid-body /liquid/laws
test-liquid-body /liquid/body/draft
test-liquid-body /liquid/body/terminal
test-liquid-body /liquid/body/added-mass
test-liquid-body /liquid/body/slam
test-liquid-sound /liquid/sound/bubble
test-liquid-sound /liquid/sound/pour
test-liquid-sound /liquid/bubbles/rising
test-liquid-particles /liquid/particles/column
test-liquid-particles /liquid/particles/cup
test-liquid-particles /liquid/particles/honey
test-liquid-particles /liquid/particles/drop
test-liquid-laws /liquid/laws/viscosity
test-liquid-laws /liquid/laws/heat
test-liquid-laws /liquid/laws/between
test-liquid-laws /liquid/laws/blend
test-liquid-laws /liquid/laws/matter
test-liquid-laws /liquid/laws/amber
test-liquid-thick /liquid/thick/film
test-liquid-thick /liquid/thick/drop
test-liquid-thick /liquid/thick/free
test-liquid-thick /liquid/thick/thrown
test-liquid-thick /liquid/thick/stands
test-liquid-tension /liquid/tension/pressure
test-liquid-tension /liquid/tension/swing
test-liquid-tension /liquid/tension/damping
test-liquid-tension /liquid/tension/thin
test-liquid-cling /liquid/cling/flat
test-liquid-cling /liquid/cling/sixty
test-liquid-cling /liquid/cling/round
test-liquid-cling /liquid/cling/puddle
test-liquid-cling /liquid/cling/climb
test-surface-drops /surface-drops/shape
test-surface-drops /surface-drops/angles
test-surface-drops /surface-drops/tilt
test-surface-drops /surface-drops/run
test-surface-drops /surface-drops/wind
test-surface-drops /surface-drops/drain
test-surface-drops /surface-drops/dew
test-surface-drops /surface-drops/dry
test-surface-drops-join /surface-drops/join/flood
test-surface-drops-level /surface-drops/level/weight
test-coat-law /coat-law/regain
test-coat-law /coat-law/time
test-coat-law /coat-law/feathers
test-coat-law /coat-law/air
test-coat-law /coat-law/locks
test-coat-law /coat-law/shake
test-groom-motion /groom-motion/swing
test-liquid-mix /liquid/mix/oil
test-liquid-mix /liquid/mix/petrol
test-liquid-mix /liquid/mix/mercury
test-liquid-mix /liquid/mix/alike
test-liquid-mix /liquid/mix/cream
test-liquid-mix /liquid/mix/blend
test-liquid-mix /liquid/mix/conduction
test-liquid-mix /liquid/mix/cooling
test-liquid-mix /liquid/mix/melting
test-liquid-mix /liquid/mix/settle
test-liquid-cargo /liquid/cargo/books
test-liquid-cargo /liquid/cargo/fay
test-liquid-cargo /liquid/cargo/warm
test-liquid-cargo /liquid/cargo/pool
test-circuit /circuit/lamp
test-circuit /circuit/battery
test-wiring /wiring/ampacity
test-wiring /wiring/short-heat
test-electric-heat /electric-heat/life
test-electric-heat /electric-heat/preece
test-electric-water /electric-water/electrode
test-electric-water /electric-water/liquids
test-shock /shock/body
test-shock /shock/zones
test-shock /shock/chance
test-appliance /appliance/filament-light
test-appliance /appliance/heat
test-drive-train /drive-train/data-sheet
test-footwear /footwear/sink
test-stride /stride/laws
test-stride /stride/flat
test-footstep /footstep/blow
test-footstep /footstep/wild
test-effort /effort/published
test-cartridge /cartridge/published
test-cartridge /cartridge/barrels
test-trajectory /trajectory/table
test-trajectory /trajectory/wind
test-action /action/pistol
test-action-belt /action-belt/burst
test-barrel /barrel/heat
test-aim /aim/recoil
test-tire /tire/published
test-tire-air /tire-air/warm
test-tire-air /tire-air/hole
test-car-electrics /car-electrics/rest
test-car-electrics /car-electrics/cold-amps
test-combustion /combustion/measured
test-car-brakes /car-brakes/distances
test-car-brakes /car-brakes/energy
test-hydraulics /hydraulics/oil
test-hydraulics /hydraulics/area
test-hydraulics /hydraulics/speed
test-hydraulics /hydraulics/hold
test-hydraulics /hydraulics/motor
test-hydraulics /hydraulics/accumulator
test-hydraulics /hydraulics/leak
test-hydraulics /hydraulics/air
test-hydraulics /hydraulics/warm
test-car-cabin /car-cabin/sun
test-car-cabin /car-cabin/draught
test-crumple /crumple/wall
test-ground /ground/soils
test-ground-tool /ground-tool/force
test-ground-blast /ground-blast/measured
test-ground-blast /ground-blast/soils
test-outdoors /outdoors/wind
test-outdoors /outdoors/clouds
test-scent /scent/plume
test-warm-body /warm-body/rest
test-warm-body /warm-body/critical
test-warm-body /warm-body/colder
test-bond /bond/vapour
test-bond /bond/drying
test-bond /bond/torricelli
test-bond /bond/pressed-tank
test-bond /bond/bell
test-bond /bond/swing
test-bond /bond/pipe
test-bond /bond/thick-pipe
test-bond /bond/siphon
test-bond /bond/siphon-breaks
test-bond /bond/tube
test-bond /bond/glug
test-bond /bond/pump
test-bond /bond/gas-pipe
test-bond /bond/door
test-bond /bond/kettle
test-bond /bond/pressure-cooker
test-bond /bond/humid
test-bond /bond/bubbles
test-bond /bond/muffled
test-bond /bond/pool-fire
test-bond /bond/smother
test-bond /bond/oil-on-water
test-bond /bond/full
test-bond-rooms /bond/rooms/cabin
test-bond-rooms /bond/rooms/push
test-bond-rooms /bond/rooms/vented
test-bond-level /bond/level/plays
test-bond-level /bond/level/bell
test-bond-full /bond/full/vent
test-bond-full /bond/full/trapped
test-liquid-displace /liquid/displace/floats
test-liquid-displace /liquid/displace/moved
test-liquid-displace /liquid/displace/placed
test-liquid-displace /liquid/displace/walls
test-liquid-displace /liquid/displace/bell
test-liquid-displace /liquid/displace/wave
test-liquid-displace /liquid/displace/basin
test-liquid-displace /liquid/displace/tank
test-liquid-displace /liquid/displace/particles
test-depth /depth/water
test-depth /depth/plates
test-depth /depth/cylinders
test-depth /depth/spheres
test-depth /depth/implosion
test-depth /depth/drain
test-depth /depth/leak
test-depth /depth/bell
test-depth /depth/pump
test-depth /depth/crush
test-depth /depth/books
test-depth /depth/squeeze
test-depth /depth/cracks
test-depth /depth/collapse-time
test-depth /depth/jet-breakup
test-depth /depth/loss
test-depth-level /depth-level/trim
test-depth-level /depth-level/drive
test-depth-level /depth-level/story
test-depth-level /depth-level/inside
test-depth-level /depth-level/sounds
test-depth-level /depth-level/harbour
test-depth-level /depth-level/lift
test-depth-level /depth-level/mounts
test-ocean-sea /ocean/sea/speed
test-ocean-sea /ocean/sea/decay
test-ocean-sea /ocean/sea/shape
test-ocean-sea /ocean/sea/drift
test-ocean-sea /ocean/sea/grown
test-ocean-sea /ocean/sea/growing
test-ocean-sea /ocean/sea/shallow
test-ocean-patch /ocean/patch/edges
test-ocean-patch /ocean/patch/energy
test-ocean-patch /ocean/patch/wake
test-ocean-patch /ocean/patch/resistance
test-ocean-patch /ocean/patch/current
test-ocean-surf /ocean/surf/rest
test-ocean-surf /ocean/surf/dam
test-ocean-surf /ocean/surf/run-up
test-ocean-surf /ocean/surf/volume
test-ocean-surf /ocean/surf/edge
test-ocean-bodies /ocean/bodies/circles
test-ocean-bodies /ocean/bodies/raft
test-ocean-bodies /ocean/bodies/rides
test-ocean-raft /ocean/raft/parts
test-ocean-raft /ocean/raft/deck-water
test-ocean-raft /ocean/raft/swamped
test-ocean-raft /ocean/raft/open-boat
test-ocean-sound /ocean/sound/below
test-ocean-swimmer /ocean/swimmer/floats
test-ocean-swimmer /ocean/swimmer/speeds
test-ocean-swimmer /ocean/swimmer/breath
test-ocean-swimmer /ocean/swimmer/cold
test-ocean-swimmer /ocean/swimmer/decompression
test-ballistics /ballistics/wood
test-ballistics /ballistics/hard
test-ballistics /ballistics/sheet
test-ballistics /ballistics/soft
test-ballistics /ballistics/rise
test-ballistics /ballistics/turned
test-ballistics /ballistics/stability
test-ballistics /ballistics/keyholes
test-ballistics /ballistics/through
test-substance-layers /substance/grain
test-substance-layers /substance/section
test-substance-layers /substance/laws
test-substance-layers /substance/laminate
test-substance-layers /substance/concrete
test-substance-layers /substance/mixture
test-substance-layers /substance/plate
test-substance-joints /substance/joints/bars
test-substance-joints /substance/joints/weld
test-substance-joints /substance/joints/bonds
test-substance-joints /substance/joints/shares
test-substance-joints /substance/joints/time
test-substance-joints /substance/joints/planks
test-substance-strap /substance/strap/pull
test-substance-strap /substance/strap/rest
test-substance-strap /substance/strap/note
test-substance-strap /substance/strap/strength
test-substance-strap /substance/strap/bundle
test-substance-strap /substance/strap/snap
test-soft-rods /soft-rods/cantilever
test-soft-rods /soft-rods/elastica
test-soft-rods /soft-rods/notes
test-soft-rods /soft-rods/twist
test-soft-rods /soft-rods/loads
test-soft-rods /soft-rods/fineness
test-soft-rods /soft-rods/coil
test-soft-rods /soft-rods/coil-buckles
test-soft-rods /soft-rods/flat
test-soft-rods /soft-rods/left-alone
test-soft-bodies /soft-bodies/cube
test-soft-bodies /soft-bodies/volume
test-soft-bodies /soft-bodies/board
test-soft-bodies /soft-bodies/hertz
test-soft-bodies /soft-bodies/bounce
test-soft-bodies /soft-bodies/alone
test-soft-bodies /soft-bodies/momentum
test-soft-bodies /soft-bodies/gas
test-soft-springs /soft-springs/coil
test-soft-springs /soft-springs/others
test-soft-springs /soft-springs/swing
test-soft-springs /soft-springs/torsion
test-soft-springs /soft-springs/wear
test-soft-springs /soft-springs/seen
test-soft-world /soft-world/slope
test-soft-world /soft-world/table
test-soft-world /soft-world/no-energy
test-soft-level /soft-level/rod
test-soft-level /soft-level/spring
test-soft-fillings /soft-fillings/down
test-soft-fillings /soft-fillings/foams
test-soft-fillings /soft-fillings/indentation
test-soft-fillings /soft-fillings/pillows
test-soft-cushions /soft-cushions/seat
test-soft-cushions /soft-cushions/mattress
test-soft-cushions /soft-cushions/ball
test-soft-cushions /soft-cushions/rip
test-soft-cushions /soft-cushions/shake
test-soft-cushions /soft-cushions/leak
test-soft-cushions /soft-cushions/balloon
test-soft-things /soft-things/pillow
test-substance-level /substance/level/crate-holds
test-substance-level /substance/level/shelf
test-substance-change /substance/change/heat
test-substance-change /substance/change/wet-bulb
test-substance-change /substance/change/kept
test-substance-change /substance/change/steel
test-substance-change /substance/change/concrete
test-substance-change /substance/change/bread
test-substance-change /substance/change/melts
test-substance-level /substance/level/air
test-substance-change /substance/change/loaf
test-substance-change /substance/change/frost
test-substance-join /substance/join/door
test-substance-join /substance/join/row
test-substance-join /substance/join/weather
test-substance-join /substance/join/pace
test-substance-join /substance/join/blow
test-substance-join /substance/join/round
test-substance-join /substance/join/handed-on
test-substance-heap /substance/heap/cone
test-substance-heap /substance/heap/cut
test-substance-heap /substance/heap/foot
test-weight /weight/shapes
test-weight /weight/meshes
test-weight /weight/sums
test-weight /weight/layers
test-weight /weight/condition
test-weight /weight/fillings
test-weight-bodies /weight-bodies/changes
test-weight-bodies /weight-bodies/bucket
test-weight-bodies /weight-bodies/slosh
test-weight-bodies /weight-bodies/leaning
test-weight-bodies /weight-bodies/tumble
test-weight-bodies /weight-bodies/bounce
test-weight-bodies /weight-bodies/slope
test-weight-bodies /weight-bodies/balls
test-weight-bodies /weight-bodies/depth
test-weight-bodies /weight-bodies/elsewhere
test-weight-level /weight-level/file
test-weight-level /weight-level/handling
test-weight-level /weight-level/shelf
test-weight-level /weight-level/others
test-weight-level /weight-level/condition
test-failure /failure/steel-rods
test-failure /failure/steel-bullets
test-failure /failure/wood
test-failure /failure/concrete
test-failure /failure/glass
test-failure /failure/cloth
test-failure /failure/blow
test-failure /failure/pressure
test-failure /failure/heat
test-failure-library /failure-library/wood
test-failure-library /failure-library/steel
test-failure-library /failure-library/concrete
test-failure-library /failure-library/cloth
test-failure-library /failure-library/bone
test-strike /strike/nail-force
test-strike /strike/dent
test-strike /strike/ice-balls
test-strike /strike/driven-home
test-weight-level /weight-level/library
test-weight-joined /weight-joined/flag
test-weight-joined /weight-joined/shelf
test-weight-joined /weight-joined/shelf-breaks
test-weight-joined /weight-joined/truck
test-weight-joined /weight-joined/pieces
test-weight-joined /weight-joined/wall
test-weight-joined /weight-joined/person
test-weight-joined /weight-joined/rope
test-weight-joined /weight-joined/splash
test-weight-faults /weight-faults/stacks
test-weight-faults /weight-faults/heap
test-weight-faults /weight-faults/slopes
test-weight-faults /weight-faults/pouring
test-weight-faults /weight-faults/pendulum
test-weight-faults /weight-faults/calming
test-weight-faults /weight-faults/plates
test-weight-faults /weight-faults/sinking
test-condition /condition/time/rust
test-ageing /ageing/air
test-ageing /ageing/water
test-ageing /ageing/patina
test-ageing /ageing/pairs
test-ageing /ageing/wood-wetness
test-ageing /ageing/rot
test-ageing /ageing/brittle
test-ageing /ageing/stone
test-ageing /ageing/rubbing
test-heating /heating/cooling
test-heating /heating/exact
test-heating /heating/glass
test-heating /heating/steel
test-heating /heating/tint
test-heating /heating/charring
test-heating /heating/burning
test-heating /heating/kinds
test-heating /heating/melting
test-heating /heating/steps
test-heating-join /heating-join/air
test-heating-join /heating-join/unburnt
test-heating-join /heating-join/pour
test-ageing-library /ageing-library/eurocodes
test-ageing-library /ageing-library/condition
test-ageing-library /ageing-library/creep
test-ageing-library /ageing-library/creep-elsewhere
test-ageing-library /ageing-library/places
test-ageing-library /ageing-library/pits
test-ageing-library /ageing-library/places-of-rot
test-ageing-level /ageing-level/weakens
test-ageing-level /ageing-level/heat-weakens
test-heating-cases /heating-cases/magnesium
test-heating-cases /heating-cases/splash
test-heating-cases /heating-cases/pool
test-heating-cases /heating-cases/water-in-things
test-heating-cases /heating-cases/boards
test-condition-water /condition-water/drying
test-condition-water /condition-water/soaking
test-condition-water /condition-water/running
test-condition-water /condition-water/film-all-over
test-made-of /made-of/sound-loss
test-made-of /made-of/damp
test-made-of /made-of/dries
test-made-of /made-of/bounce
test-made-of-fire /made-of-fire/creep
test-living /living/numbers/pushes
test-living /living/numbers/step
test-living /living/numbers/lean
test-living /living/numbers/landings
test-living /living/numbers/shots
test-flesh /flesh/numbers/swing
test-flesh /flesh/numbers/seat
test-flesh /flesh/numbers/belly
test-flesh /flesh/numbers/hip
test-flesh /flesh/numbers/landings
test-projectile /projectile/speeds
test-terminal /terminal/steel
test-terminal /terminal/gelatine
test-terminal /terminal/armour
test-flame-room /flame-room/burn
test-flame-room /flame-room/flashover
test-snuff /snuff/charge
test-explosives /explosives/casing
test-explosives /explosives/blowout
test-quench /quench/cribs
test-quench /quench/liquids
test-wound /wound/gelatine
test-wound /wound/before
test-blood /blood/drops
test-blood /blood/drying
test-blood /blood/small
test-wound-cloth /wound-cloth/drop
test-wound-cloth /wound-cloth/drying"
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT

# shellcheck disable=SC2329  # xargs calls it
one () {
	LRG_PHYSICS_TABLE="$tmp/$1.tsv" G_MESSAGES_DEBUG='' "$bin/$2" -p "$3" >"$tmp/$1.log" 2>&1 || echo "$1 $2 $3" >>"$tmp/failed"
	# a test that makes no number is one that was renamed
	[ -s "$tmp/$1.tsv" ] || echo "$1 $2 $3" >>"$tmp/failed"
}
export -f one
export bin tmp
echo "$tests" | awk '{ printf "%03d %s %s\n", NR, $1, $2 }' | xargs -P "${PHYSICS_JOBS:-4}" -L1 bash -c 'one "$@"' _
cat "$tmp"/*.tsv >"$tmp/all"

LC_ALL=C.UTF-8 awk -F'\t' '
{
	wrong += ($8 != "ok" && $8 != "known")
	known += ($8 == "known")
	if (length ($2) > w) w = length ($2)
	if (length ($3) > s) s = length ($3)
	line[NR] = $0
}
END {
	form = "%-9s %-" w "s  %-" s "s  %12s %12s %10s %10s  %s\n"
	printf form, "", "what", "source", "expected", "measured", "error", "allowed", "unit"
	for (i = 1; i <= NR; i++) {
		split (line[i], f, "\t")
		printf form, f[1], f[2], f[3], sprintf ("%.4g", f[5]), sprintf ("%.4g", f[6]), sprintf ("%+.2g", f[6] - f[5]), sprintf ("%.2g", f[7]), f[4] (f[8] == "ok" ? "" : f[8] == "known" ? "  OFF, known" : "  WRONG")
	}
	printf "%d checks, %d wrong, %d known to be off\n", NR, wrong, known
}' "$tmp/all"

status=0
if [ -s "$tmp/failed" ]; then
	while read -r n t path; do
		echo "FAILED: $t -p $path"
		grep -m 3 -E "^not ok|ERROR" "$tmp/$n.log"
	done <"$tmp/failed"
	status=1
fi

# the table for the page: one heading for each area, in the order they come
org () {
	LC_ALL=C.UTF-8 awk -F'\t' '
	!($1 in rows) { area[++n] = $1 }
	# to a thousandth, and no experiment: the engine has this very rule
	function same() { d = $6 - $5; if (d < 0) d = -d; e = $5 < 0 ? -$5 : $5; return d <= 1e-3 * e && $7 <= 0.02 * e && $3 !~ /measured|fitted/ }
	{ rows[$1] = rows[$1] sprintf ("| %s | " (same() ? "= " : "") "%s | %.4g | %.4g | %+.2g | %.2g | %s |\n", $2, $3, $5, $6, $6 - $5, $7, $4 ($8 == "known" ? " (off, known)" : "")) }
	END {
		for (i = 1; i <= n; i++) {
			id = area[i]; gsub (/ /, "-", id)
			printf "** %s%s\n:PROPERTIES:\n:CUSTOM_ID: checks-%s\n:END:\n\n", toupper (substr (area[i], 1, 1)), substr (area[i], 2), id
			printf "| What | Source | Expected | Measured | Error | Allowed | Unit |\n|-+-+-+-+-+-+-|\n%s\n", rows[area[i]]
		}
	}' "$tmp/all"
}

case $mode in
--write)
	[ $status = 0 ] || exit 1
	org >"$tmp/org"
	sed -i -e "/^# BEGIN physics/r $tmp/org" -e '/^# BEGIN physics/,/^# END physics/{/^# \(BEGIN\|END\) physics/!d}' "$page" || exit 1
	echo "wrote $page"
	;;
--check)
	org >"$tmp/org"
	# the last digits differ between compilers and machines: a measured number
	# may be off the page by a tenth of what is allowed
	LC_ALL=C.UTF-8 awk -F' *[|] *' '
	/^[|]/ && $2 != "What" && NF >= 8 {
		sub (/^= /, "", $3)
		key = $2 "|" $3 "|" $4 "|" $7 "|" $8
		if (FNR == NR) { page[key] = page[key] " " $5; next }
		count[key]++
		split (page[key], was, " ")
		k = count[key]
		if (!(key in page) || !(k in was)) { print "not on the page: " $2; bad++ }
		else {
			d = was[k] - $5; if (d < 0) d = -d
			if (d > 0.1 * $7 + 0.0006 * ($5 < 0 ? -$5 : $5)) { print "stale: " $2 ": the page has " was[k] ", now " $5; bad++ }
		}
		seen++
	}
	FNR == NR { next }
	END {
		for (key in page) { have = split (page[key], was, " "); if (have > count[key]) { split (key, f, "|"); print "no longer checked: " f[1]; bad++ } }
		printf "%d numbers compared with the page, %d differ\n", seen, bad
		exit bad > 0
	}' <(sed -n '/^# BEGIN physics/,/^# END physics/p' "$page") "$tmp/org" || status=1
	;;
esac
exit $status
