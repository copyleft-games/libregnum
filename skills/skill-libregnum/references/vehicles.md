# Vehicles (0.46)

`motor-vehicle3d` makes a dynamic body a vehicle with engine, gearbox, tires and suspension of a `.vehicle.yaml`; `drive-surface3d` says how a ground grips. Reference: `docs/modules/automotive/index.org`, `component.org`, `systems.org`, `file-format.org`; the editor: `docs/editor/vehicles.org`.

## Put one into a level

```bash
lrgeditorctl vehicle list                                     # vehicles of the level, kinds to add, names of files
lrgeditorctl vehicle create vehicle-hatchback 'location=[0,0,0]'
lrgeditorctl vehicle create surface-ice 'location=[30,-0.03,0]'
lrgeditorctl vehicle problems                                 # what will not work
lrgeditorctl vehicle info hatchback                           # mass, axles, torque and power, gears, systems
```

In a level file:

```yaml
- name: Car
  components:
    - {type: rigid-body3d, props: {body-kind: dynamic}}
    - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.35, half-extent-z: 0.8, offset-y: 0.75}}
    - {type: motor-vehicle3d, props: {vehicle-path: hatchback}}
  children:
    - name: hub-front-left
      transform: {location: [1.3, 0.316, -0.77]}
      children: [{name: wheel-front-left}]
```

Trailers, ropes and winches (0.49): `coupling3d` (on the car, `target-guid` = trailer, both vehicle files say `tows`/`towed`), `tow-line3d`, `vehicle-winch3d`, `tow-anchor3d`; `vehicle problems` tells how far a hitch is off. Reference: `docs/modules/automotive/towing.org`. `vehicle create towing-winch|towing-strap|towing-rope|towing-coupling --parent VEHICLE` adds them on a vehicle, to whatever else is selected; `towing-tree|rock|pickets|log` are anchors.

Drivers (0.50): `drive-line3d` (points, or the nodes below it), `motor-driver3d` on the car (`line` = name or GUID, `job` = rest/follow/drift/reverse), `machine-operator3d` on a bulldozer or excavator (`job` = push/dig/fill, `from`, `to`); presets with `vehicle presets`, faults with `vehicle problems`. On the root of a linked prefab list them in `overrides`. Reference: `docs/modules/automotive/ai.org`.

Weather on hard roads (0.50): `drive-surface3d` has `friction`, `wetness` and `water` (m deep: tires float from about 94 km/h); `chains: driven|all` on `motor-vehicle3d` for ice and snow.

Over a network (0.50): `LrgVehicleNet`/`LrgVehicleReplica` (`docs/modules/automotive/net.org`), `LrgGroundNet` (`docs/modules/ground/net.org`).

## Drive it

```bash
lrgeditorctl run play.start
lrgeditorctl vehicle drive hatchback throttle=0.6 steer=0.1   # stays until it is set again
lrgeditorctl vehicle state hatchback                          # speed, revs, gear, load and slip of each wheel
lrgeditorctl vehicle drive hatchback throttle=0 brake=1
lrgeditorctl vehicle drive hatchback lights=low wipers=2 horn=on
lrgeditorctl vehicle fault hatchback                          # what is broken, and all that can break
lrgeditorctl vehicle fault hatchback brakes/front-left amount=0.6
lrgeditorctl vehicle fault hatchback repair=on
lrgeditorctl run play.stop
```

## Rules

- +X is ahead, +Y up, +Z right; the origin is on the ground midway between the axles.
- The mass is that of the file, not that of the `rigid-body3d`.
- Colliders go on the node of the vehicle itself, and end about as high as the floor of the car. One on a child is a wall inside of the car (`loose-collider`).
- `vehicle-path` is a name of a vehicle folder (`hatchback`), or a path with a dot or slash in it, beside the level or in the project.
- Wheels turn by name: `hub-front-left` steers and springs, `wheel-front-left` below it rolls. First axle `front`, last `rear`, or numbers: `hub-2-left`.
- What drives it is in the file: `engine:`, `motor:` (electric, one fixed gear by the `ratio` of the axle, leave `gearbox` out), or both (hybrid). `vehicle state` then has `charge`, `motor_torque` and `battery_power`; an electric car has no `fuel`. The charge changes only with the system `fuel`.
- `systems` is `unsaid`, `simple`, `standard` or `full`. A switch of the vehicle's own `material-parts3d` counts before it, the level and the project after it. `vehicle systems NODE SYSTEM on|off|unsaid` writes it.
- `aids`: empty as the file says, `all`, `none`, or a list of `anti-lock`, `traction`, `stability`, `launch`, `steer-help`.
- In a game set the controls as properties of the component (`throttle`, `brake`, `steer`, `clutch`, `hand-brake`, `mode`). `lrg_motor_vehicle_set_controls()` on its vehicle is overwritten before each step.
- Grip of surfaces, `friction` of `drive-surface3d`: asphalt 1, wet asphalt 0.7, gravel 0.6, packed snow 0.3, ice 0.1.
- It does not go although the engine runs: look at `mode` and `hand-brake`.

## Tuning (0.50)

- `setup-path` of `motor-vehicle3d`: a `*.setup.yaml` with only what differs from the vehicle file, or a name (`circuit` for the coupe). Reference: `docs/modules/automotive/tuning.org`.
- `lrgeditorctl vehicle setup NODE` lists all that can be set (name, unit, bounds, step, value). `vehicle setup NODE axle:1/bar=9 gearbox/final=3.9` writes it to the setup file (made in `setups/` when there is none) and gives it to a vehicle that plays; `reset=axle:1/bar` or `reset=true` puts back. Undo does not change the file.
- `lrgeditorctl vehicle bench NODE axle:1/bar=9 tests=skid-pad,brakes friction=0.6` tries it without writing: `file` against `setup`. Try there before you write. Trucks need `speed=60 turn_speed=60 cruise_speed=60`.
- More grip in a bend: softer bar on the axle that lets go first (`limit` above 0: the front), stiffer on the other one.
- From C: `LrgVehicleSetup`, `LrgVehicleBench`, `LrgVehicleTelemetry` (CSV), `LrgVehicleSetupView` (a screen for a game).

## Crashes (0.49)

- `material-parts3d: {parts: "crumple"}` on the car, or `materials: {crumple: on}` in the level: a frame that yields and stays bent. Without it the car is a stiff block. Reference: `docs/modules/automotive/crumple.org`.
- Needs a `collider3d` on the vehicle's node; forces follow from its mass. `crumple:` in the vehicle file changes depth, forces and what breaks where.
- What breaks are faults: `body/windscreen`, `body/door-left`, `cooling/radiator`, ... Signal `broke` of `motor-vehicle3d`; `vehicle fault NODE repair=on` mends it all.
- Doors by name (`door-left`, `door-right`, `bonnet`, `boot`): `lrg_motor_vehicle_component_open_door (car, "door-left", 1.0)` gives FALSE when it is jammed.
- Crash bench without a level that plays: `lrgeditorctl vehicle crash NODE speed=56 overlap=0.4 from=left into=wall|block|vehicle belted=off`; from C `LrgCrashTest` (`docs/modules/automotive/crash-test.org`).
- Slow motion: smaller fixed steps of the world (1/1440 s for a 24th), not a stretched film. Example: `examples/crash-lab.c`.

Off by default (0.50.1): `car-leaks3d` prop `burns: true` (fuel puddles catch fire from the level's `fire3d`), `motor-vehicle3d` props `injuries: true`, `luck: N` with the `occupants` system (signal `injured`; a `wound3d` on the person who sits there gets the wound).
