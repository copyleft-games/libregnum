# Libregnum Roadmap

Last updated: 2026-12-31

## Recently Shipped

The Living World epic is complete: ears (0.41), power (0.42), life (0.43), net (0.44). `docs/epics/living-world.org` has its plan, its state and what it leaves open.

### v0.56.0: minds and net

Sixth and last track of the epic "Boots, Bullets and Fire" (`docs/epics/boots-bullets-fire.org`).

- **Fighters** (`src/fight/`): `fighter3d` and `LrgFighterMind`: cover by what stops a bullet, fear by near misses, reloading, jams, grenades, search and tracking. Species `soldier`.
- **Trails and steps** (`tracking`): `LrgTrail`, `lrg_footstep_get_loudness()`.
- **Smoke that hides** (`smoke-hides`): `LrgSmokeVeil`, deterministic, in rollback and over the net.
- **Net**: `LrgAirNet:things`, late joiners, `LrgWorldTime`, `lrg_lag_compensator_fly()`.
- **Editor**: page Fighters of the Life panel, overlay, `fight.*` over IPC, CLI and MCP.
- **Templates**: players of the FPS and third person templates in a level. Examples `night-patrol`, `training-yard`.
- **Remaining**: fighters do not act together, throw nothing and use no doors; weather does not cover prints; walls do not hold back the smoke that hides; guests do not predict.

### v0.55.0: explosives and fire fighting

Fifth track of the epic "Boots, Bullets and Fire" (`docs/epics/boots-bullets-fire.org`).

- **Blasts** (`src/explosive/`): they blow fires out by the wind behind the front, or fail to (`LrgSnuffFire`); balls of burning gas; smoke that is torn apart.
- **Grenades**: `grenade3d` of five kinds, casings by Gurney and Mott whose pieces are projectiles; `smoke3d`; threads of bullets in smoke.
- **Wells**: `blowout3d`, a two-phase jet that burns, rains, and lights again by hot steel. Examples `smoke-screen`, `oil-well`.
- **Fire fighting**: `sprayer3d` and `LrgQuenchState`: water, powder, foam, carbon dioxide, sand and lids, held against wood crib tests and extinguisher ratings.
- **Editor**: panel Explosives, `blast.*` over IPC, CLI and MCP, a run in a copy of the level.
- **Machine gun**: `machine-gun-762`, belt-fed from an open bolt (`open-bolt`, `belt` of `LrgActionSpec`), with links, tracers and a tripod.
- **Remaining**: smoke does not hide anybody from an AI yet, and nothing of this goes over the net but the blast (0.56).

### v0.54.0: fire and smoke

- **Flames** (`src/flame/`): `LrgFlame` burns gas in a flow with changing density on the GPU, by kind or by material; `flame3d` with light, smoke, embers and sound; `fire3d` burns with it while `flames` is on.
- **Burning**: ignition by radiation, growth, starving and burning down, deterministic and saved; brands.
- **Rooms**: oxygen, flashover, backdraft, panes that crack, flames outside of windows; `LrgOpenAir` outdoors.
- **Shimmer** over flames, hot barrels and `shimmer3d`. Examples `campfire`, `house-fire`.
- **Editor**: the panel Fire with a timeline of what happens when something is lit, `fire.*` over IPC, CLI and MCP.
- **Remaining**: blasts and fire fighting (0.55); flame tips are longer than Heskestad's; walls and ceilings burn with `fire3d` only.

### v0.53.0: what a bullet does

Third track of the epic "Boots, Bullets and Fire" (`docs/epics/boots-bullets-fire.org`).

- **Bullets with parts**: hard cores, hollow noses, incendiaries and explosives, by the switch `projectiles`; ceramic that breaks cores and is broken by them; three sets of armour; water that breaks rifle bullets, sand that flies.
- **Gelatine**: `gelatin3d`. Examples `gel-test`, `hard-targets`, `armor-test`, `water-and-sand`.
- **Remaining**: fragments of explosive bullets (0.55); jacketed pistol bullets stop 10 to 20 cm short in gelatine; a .308 jacket always breaks when it turns.

### v0.52.0: firearms

Second track of the epic "Boots, Bullets and Fire" (`docs/epics/boots-bullets-fire.org`).

- **Guns** (`src/firearm/`): cartridges by published numbers, actions as masses on springs that jam for reasons, barrels that get hot and wear, dirt, bullets in time with drag and wind, projectiles from files. `firearm3d` with seven unbranded guns, whole and cut open; `shooter3d` holds, aims, kicks and reloads.
- **Editor**: the panel Firearms with a bench, `firearm.*` over IPC, CLI and MCP. Examples `brass` and `dirty-gun`, guides `build-a-firearm.org` and `shooting-range.org`.
- **Remaining**: what a bullet is made of does not count yet (0.53), a magazine shows its top cartridge only.

### v0.51.0: on foot

First track of the epic "Boots, Bullets and Fire" (`docs/epics/boots-bullets-fire.org`).

- **Feet** (`src/foot/`): `walker3d` with planted feet, slips and falls; seven kinds of footwear and files for more; footprints with their tread; synthesized footsteps; effort by terrain and load.
- **Editor**: the panel On Foot, `foot.*` over IPC, CLI and MCP. Example `hike`, guide `footwear.org`.
- **Remaining**: cold and wet feet, feet of four-legged animals in soft ground, prints that rain fills.

### v0.50.1: the rest of Wheels and Ground

- Soft ground under a vehicle costs half; all budgets of the epic are measured and met.
- Fuel on the ground can burn, a crash can wound who sits in the car, towing parts are in the editor's Create menu.
- **Remaining**: a tank does not explode, a broken neck is only told.

### v0.50.0: drivers and net

Fifth and last track of the epic; all of it is released.

- **Drivers** (`src/automotive/lrg-motor-driver*`): lines, drift, convoy, off-road, reversing with a trailer, digging and pushing jobs, all with wheel and pedals. Setup files, a test bench, telemetry as CSV.
- **Net**: `LrgVehicleNet`, `LrgVehicleReplica`, `LrgGroundNet`; vehicles in rollback matches.
- **Roads in bad weather**: aquaplaning, snow chains, lamps that dirt dims. The showcase `convoy`.
- **Remaining**: traffic does not turn round, trailers are shown in the past over the net, weather is not sent.

### v0.49.0: breaking and recovery

Fourth track of the epic.

- **Crashes** (`src/automotive/lrg-crumple*`, `-occupant*`, `-crash-test*`): a frame that yields, what a crash breaks and jams, people with belts and airbags whose loads are measured, a crash hall for vehicle files.
- **Towing** (`lrg-tow-*`, `-winch*`, `-coupling*`): ropes, straps, winches, anchors, trailers with brakes and legs; trucks with 6 wheels, two trailers, cargo.
- **Remaining**: an airbag that is pressed flat lets somebody without a belt through, no belt chime.

### v0.48.0: inside

Third track of the epic.

- **Car systems**: 12 V, brakes with fluid, tire air, engine heat and oil, wear and repair, cabin climate, glass that fogs and freezes, gauges on the dash and on the screen; each is a switch of its own.
- **Remaining**: one weather for a whole ground field.

### v0.47.0: ground that gives

Second track of the epic.

- **Ground** (`src/ground/`): soil in layers that wheels sink into and tools dig, craters, rain, frost and snow, tracks, hydraulics, a bulldozer and an excavator that work and are heard, four demos.
- **Remaining**: no overhangs, craters on slopes are not tilted, clods meet no drag, many constants of the soils are guesses (each page names them).

### v0.46.0: vehicles that are worked out

First track of the epic Wheels and Ground (`docs/epics/wheels-and-ground.org`). The arcade `LrgVehicle` is as it was, to the last bit.

- **Drive** (`src/automotive/`): tires, suspensions, engines, electric motors, gearboxes, drivelines with 1 to 8 axles, driver aids, `motor-vehicle3d`, `*.vehicle.yaml`, sound, tire marks and smoke, people who drive.
- **Systems by choice**: `fuel`, `tire-wear`, `tire-heat` now; what comes later gets a switch and a stand-in too.
- **Remaining**: no creeping or holding on hills by the clutch, no engine brake for trucks, one electric motor for a vehicle; how it feels with a pad and how it sounds has to be judged by people.

### v0.45.0: soft things, living bodies, hair

Everything is a part of the material system and off until a project, level or thing says so; off is the same as 0.44 to the last bit.

- **Soft** (`src/soft/`): one solver for rods, soft bodies and springs; pillows, mattresses, balls and air beds; jelly that tears.
- **Living bodies** (`src/physics/lrg-living-*`): people with muscles of limited strength who keep their balance, step, fall, hold on and get up.
- **Flesh, hair, coats, hats** (`src/person/`, `src/groom/`, `src/substance/lrg-coat-*`): soft parts of people, hair that swings and touches, hair styles, water in fur, headwear.
- **Tools**: the Hair page, soft things on the test bench, nine examples.
- **Remaining**: contact memory and warmth by places are not saved; no animals with living bodies; hands do not hold ropes, meshes or people; pushed aside with 0.55 to 0.70 N s/kg about half stay up, where all people do; costs have to be measured again on a quiet machine.

### v0.44.2: a level at rest is left at rest

- A building of 561 electric parts takes 0.12 ms a step at rest (was 0.4) and 0.42 ms while a lamp is switched in each (was 0.95); its wiring alone 0.05 and 0.21 ms, which is what the epic had planned. The results are the same to the bit.
- The equations take up only the parts that were touched, and factorise only what a change reaches.
- Every level gains: a phase goes through the entities without holding each of them, and entities without anything to call cost next to nothing.
- `lrg-bench -s wiring-idle` and `-s wiring-switch` measure the electricity without its level.
- **Fixed**: `make test` could read a dependency file that was still being written (`tests/test-build-config.sh`).

### v0.44.1: a level with electricity costs less

- A building of 561 parts takes 0.4 ms a step at rest (was 0.6) and 0.95 ms while a lamp is switched in each (was 1.1), with the same results to the bit.
- `tests/test-electric-golden.c`: the states of a house and a workshop by their check sums.

### v0.44.0: reaching each other

The fourth and last track of the Living World epic.

- **Forward secrecy** (`src/net/lrg-secure-link.c`): every link of `LrgUdpTransport` makes keys of its own (X25519); a key is needed unless a game says otherwise; `LrgSealedTransport` does the same for any other carrier. Wire version 2.
- **Through home routers** (`src/net/lrg-nat-traversal.*`): matches begin through a relay and move to a direct way; `LrgVirtualInternet` simulates routers of every kind.
- **A relay to host oneself** (`lrgrelay`, `src/net/lrg-relay-server.*`): tickets from the lobby, limits, a container and a quadlet; it cannot read what it carries.
- **Viewers in numbers** (`src/net/lrg-match-{broadcast,viewer}.*`): a match is sent once, whoever watches.
- **Net rules** for electricity (`LrgElectricNet`) and creatures (`LrgLifeReplicator`), which tell players nothing that cannot be seen.
- **Remaining**: not tried between real home networks; no guessing of ports, no UPnP or PCP; one relay at a time; no prediction for switches; zones of several servers do not hand creatures over by themselves.

### v0.43.0: life

The third track of the Living World epic.

- **Life** (`src/life/`): `LrgLife` with species, needs, senses, scent, herds, routines, memory and places; `LrgWorldClock` and `LrgOutdoors`, one time and one weather for all; `LrgEcology`, animals of a whole land as numbers that become creatures near a player.
- **Bodies** (`src/animation/lrg-gait.*`): four legs with feet on slopes and steps; deer, wolf and dog with coats.
- **Saved now**: navigation crowds, behaviour trees, logic machines, blackboards.
- **Tools**: the Life panel, `lrgeditorctl life`, two guides and ten recipes, two examples.
- **Fixed**: the Air panel brought back the materials of a project that was closed while its level stayed open.
- **Remaining**: nothing flies or swims, no breeding with genetics, no canter or jump; feet hang on slopes above 40°; the numbers of the stride are unconfirmed; ordinary crowds still jam at narrow doors unless `right-of-way` is on; levels with a `landscape3d` are not the same to the bit between processors.

### v0.42.0: power

The second track of the Living World epic.

- **Electricity** (`src/electric/`): `LrgCircuit` (exact, factorised only on change), `LrgWiring` (parts by name, cables that heat, `.rcircuit`), protection by its standards, faults, water that conducts, people who are shocked, control logic and sensors.
- **Machines** (`src/machine/`): `LrgDriveTrain` with shafts, gears, belts, clutches and winches; motors and generators as one equation.
- **Tools**: the Power panel, the cable tool, `lrgeditorctl power`, two guides, two examples, and `make physics` for ampacities, melting wires, electrodes and drives.
- **Remaining**: alternating current has no phase (no resonance, no three phases); an `appliance3d` motor does not feel its load (`motor3d` does); devices never refuse to start or break below their volts; curve c2 of the shock zones is unconfirmed from 2 s on.

### v0.41.0: ears

The first track of the Living World epic.

- **Binaural sound** (`src/audio/lrg-binaural.*`, `lrg-hrtf.*`): measured heads for headphones, in levels (`ears: binaural`), mixer voices and alone; six heads, SOFA files, `lrghrtf`, a listening test.
- **The player's say**: headphones or speakers, whose ears, mono, the output device.
- **VR**: `vr-head`, and a mixer thread that keeps a turn of the head from being heard late.
- **Remaining**: no correction for the headphones themselves, no near field, no person has tested the listening test yet, and the template's settings menu does not offer headphones.

### v0.40.0: netcode that ships

- **Rollback sessions** (`src/replay/lrg-rollback-session.*`, protocol 2): disconnect detection with an agreed last frame, leaving and kicking, late join and reconnecting by state transfer, spectators, time synchronisation.
- **Secure UDP** (`LrgUdpTransport`): match keys, a salted handshake, ChaCha20-Poly1305, a replay window.
- **Lag compensation** (`src/net/lrg-lag-compensator.*`): a server judges shots by what the shooter saw.
- **Remaining**: players of a rollback match trust each other unless they have keys by pair. (Relay, forward secrecy and viewers in numbers came with 0.44.)

### v0.38.0: the Materials epic

One description of what a thing is made of, read by every module, and what the world remembers of each thing. `docs/epics/materials.org` has the plan, its state and what is guessed or missing. Every part has a switch of its own, and all of them are off until a project, a level or a thing asks for them.

- **Materials** (`src/substance/`, `data/materials/`): 142 materials as small text files, each number with its source or marked as a guess, with curves by temperature, wetness and rate, pairs, classes and properties of your own.
- **What follows from it**: weight, friction and bounce; bullets, blows, blasts and pressure on panels and any shape; hammers, nails and stakes; soaking, drops, rust, rot, heat and fire; layers, joints, straps, heaps, and one material that becomes another; wounds and blood.
- **Tools**: the Materials, Weight and Test Bench panels of the editor, `lrgmaterial`, `lrgeditorctl substance`, laws and tests from scripts, and `make physics` with the numbers of papers and handbooks.
- **Remaining**: procedural generation, 2D and cloth that gets holes do not read it yet; conditions need a network rule of the game's own; chisels, wedges and axes, and a component for thrown things; some constants are estimates and say so.

### v0.36.0: the Air epic

Air and liquids over one shared grid of solid and open space: the same hole in a wall lets sound, wind, smoke, gas and water through. `docs/epics/air.org` has the plan, its state and what is not joined yet. Everything is off until a level asks for it.

- **Air** (`src/air/`): sound through rooms, doors and walls, shots and blasts, gas and heat in layers, wind, smoke, panes, multiplayer.
- **Liquids** (`src/liquid/`, `src/bond/`): floods, 3D liquid on the card or the processor, mixing, floating, and one ledger for all that passes between air and liquid.
- **Depth and open water** (`src/depth/`, `src/ocean/`): hulls that creak, leak and implode, seas by measured spectra, surf, rafts and swimmers.
- **Tools**: the Air panel of the editor, `lrgeditorctl air`, `make physics` with over 550 checks against formulas and papers.
- **Remaining**: tried on one Intel Arc and a software renderer only, not on NVIDIA, AMD, Asahi or a real GLES device, nor over a real network; rooms of hulls have no fire, evaporation or layers; 3D liquid and the ocean do not meet; some constants are estimates and say so.

### v0.34.0: the Studio epic

Finished art made inside libregnum; `docs/epics/studio.org` lists every promised item, its state and how it was checked.

- **Models**: `LrgMeshData`, distance fields, exact booleans and sculpting (`src/modelling/`), hair, fur and feathers (`src/groom/`), people (`src/person/`), landscapes (`src/landscape/`), glTF and OBJ writers.
- **Pictures**: `LrgPathTracer`, `LrgRenderQuality` from low to photoreal with reflections, glass and wet surfaces in real time, procedural textures and skies.
- **Films and cutscenes**: physical cameras, `LrgCutsceneDirector` in a running game with saves and network sync, sequences to video.
- **Pixel art**: drawing tools, palettes, cleanup, sprite sheets baked from 3D models.
- **Remaining**: speed on graphics cards other than one Intel Arc and on drivers with 16 texture units is not measured; `lrg_backdrop_render()` and the first build of very large landscapes block their caller; exact booleans with thousands of holes are slow and cannot be cancelled; no moon in skies.

### v0.25.1: destruction replication, the limits of 0.24.1

Everything here is opt-in: with default properties a 0.25.1 server writes, byte for byte, what 0.24.1 wrote, and 0.25.1 reads everything 0.18.0 to 0.24.1 wrote.

- **Negotiation**: `lrg_mmo_destruction_replicator_set_viewer_protocol()` (from the client's hello: `lrg_mmo_destruction_replica_get_protocol_version()` and the replica's `max-open-transfers`); only declared viewers are sent part pages, every other viewer is served as with `split-snapshots` off, so the property can be on with mixed clients. With no declared viewer a split-on server builds a split-off server's bytes. Changed from 0.24.1: parts are no longer sent to undeclared viewers, so a host that turned `split-snapshots` on must declare its viewers.
- **Resume**: `lrg_mmo_destruction_replica_reset_keeping_transfers()` + `get_transfer_info()` on the client, `lrg_mmo_destruction_replicator_resume_transfer()` on the server: a transfer goes on at the offset the client holds when the server still holds that snapshot (unchanged revision, same size and checksum, a tick it was started at); otherwise it restarts at 0. A wrong claim costs a refused page, never a wrong state.
- **Several transfers**: `max-open-transfers` on both ends (default 1, up to 32); transfers live in slots (the part header's former flags field), pages with several parts or a slot other than 0 are protocol version 4, a page with one part in slot 0 stays version 3 byte for byte. Transfers share one stop-and-wait line and do not finish sooner.
- **Snapshots of different ticks**: with `LrgDebrisManager:cross-owner-order` set on the server (off by default; needs every client at 0.25.1 or later) debris owner records are block version 3: version 2 plus, for every other owner, its pieces' records, their bodies (stored pose, velocities, rest) and the dynamics contact state of those bodies. A client that loads owner A's snapshot, steps, and loads owner B's of a later tick is the server's copy from the last load on: manager state byte for byte, the same removals, freezes and evictions in the same order, every piece's body to the bit (`tests/test-debris-order.c` `staggered/*`; through the replicator, `cross-owner-staggered`). The replicator then re-measures a snapshot at most once per tick and change instead of once per revision. Costs about 450 to 600 bytes per piece of another owner in every snapshot.
- **Voxel exact snapshots**: `LrgVoxelDestructible:exact-snapshots` (off by default). On, a snapshot carries the solver order whenever the dynamics world holds anything besides the destructible's pieces, also with nothing in flight (version 3 without a pose), so a late joiner at rest stays the server through later blasts and bodies dropped on the rubble. With an `LrgVoxelCollider` in the default mode the save rebuilds what waits, the collider keeps unchanged bodies from then on, and the block is version 4 (the version 3 layout behind a `"LRVQ"` mark, that collider's chunk bodies listed); loading version 4 does the same to the receiver's collider, so two default-mode hosts are equal after one load with nothing done by hand. Only a version 4 load touches a collider; versions 1 to 3 load exactly as in 0.24.1.
- **Compatibility of the opt-ins**: clients older than 0.25.1 refuse version 3 owner records (`cross-owner-order`) and version 4 voxel blocks; clients of 0.18.1 to 0.24.0 also refuse the version 3 voxel block that `exact-snapshots` writes at rest. Neither property can be set per viewer: turn them on when every client is at 0.25.1.
- **Remaining**: resume only across a reconnect and only while the server still holds the pinned bytes, with no agreed offset (a wrong `received` restarts from zero); a transfer in parts with `cross-owner-order` set loads foreign records as old as the transfer; with `cross-owner-order`, an earlier mesh's own checksum differs on the step of the load and, after budget evictions between the loads, until it compacts, an owner that differed in kind needs its own snapshot again, and voxel destructibles' debris is not followed; with `exact-snapshots`, a default-mode server with a budget that saves while chunks wait and another client is already in step rebuilds ahead of that client (update without a budget, or use immediate mode), mixed collider modes start cold, pieces alone in a dynamics world carry no order, and bodies the snapshot does not list keep the receiver's rank.

### v0.24.1: the last destruction replication gaps

- **Voxel rubble in contact**: `LrgVoxelDestructible` snapshots carry the dynamics world's contact state of their pieces in flight (inner version 3, written only when there is one to carry; versions 1 and 2 still load, and a snapshot with nothing in flight is byte for byte the 0.24.0 block). New `LrgVoxelCollider:immediate` (default off): chunk bodies are rebuilt inside the world's change notification and replaced only when their triangles changed. With it set on both ends a late joiner that loads one snapshot equals the server on every step while pieces fall, land, sleep and settle back, including on chunks that got their first geometry late.
- **Debris order**: debris owner records carry each piece's id and the manager's id counter (block version 2; version 1 still loads as before): a late joiner that loads every owner's snapshot of a tick, in any order, holds the server's pieces under the server's ids, so removals, freezing and budget evictions happen in the server's order (`tests/test-debris-order.c`). Piece ids are not stable across `lrg_debris_manager_load_owner()`.
- **Snapshots in parts**: with `LrgMmoDestructionReplicator:split-snapshots` (off by default; needs every client at 0.24.1 or later) a snapshot that fits no page, or exceeds `max-snapshot-bytes`, travels as parts on consecutive pages within the budget (up to `max-split-snapshot-bytes`, 64 MiB) and is applied whole with its last part; `lrg_mmo_destruction_replica_get_transfer()` reports progress. Off, every page is byte for byte what 0.24.0 built.
- **Compatibility**: 0.24.1 reads everything 0.18.0 to 0.24.0 wrote; no state layout, golden or protocol number changed. The other way round does not hold: a 0.24.0 client refuses a 0.24.1 server's mesh and vehicle snapshots (debris records version 2), voxel snapshots with pieces in contact (version 3) and part pages.
- **Remaining**: closed, as opt-ins, in v0.25.1 (see that entry for what remains).

### v0.18.1: snapshots that stay exact, smaller voxel snapshots

- **Contact state**: mesh and vehicle snapshots carry the dynamics world's contact memory (manifolds and impulses, pair order, allocator state, sleep groups) through internal `lrg_dyn_save/check/load_contact_state()`; a late joiner equals the server on every step from the snapshot tick on while rubble is still moving. `LrgVehicleDamage` gained `save_snapshot` / `load_snapshot`.
- **Voxel snapshots**: only the chunks the destructible edited, as rows of runs (a shelled 4x4x4-chunk fortress: about 92 KB; the demo bunker: 194 bytes against 45 KB); `lrg_voxel_destructible_get_edited_chunks()`, `restore_voxels()`; levels built with `set_voxel()` no longer need their modified marks cleared.
- **Stress solver**: `lrg_stress_solver_restore_node()`, `reset_bond()`, `mend_bond()`; `lrg_destructible_mesh_restore_part()` uses them (about 3x faster, same bytes as 0.18.0).
- **Level structures**: the `destructible-mesh3d` component updates its structure each fixed step and emits `member-state-changed` per member.
- Every 0.18.0 snapshot block still loads; no state layout, golden or protocol number changed.

### v0.18.0: the 0.17.0 gaps closed

- **Occupancy**: optional `LrgDestructible` vfunc implemented by all nine destructible types, `lrg_destructible_get_occupancy()`, `segment_matter()`, `segment_blocked()`; fire fuel, AI sight lines, cover and the breach planner follow real matter (a hole unblocks a line; voxel worlds no longer read as solid everywhere); the planner costs fractured meshes chunk by chunk.
- **Snapshots**: optional `save_snapshot` / `load_snapshot` vfuncs; voxel destructibles carry their voxels, meshes carry their debris records (`lrg_debris_manager_save_owner()` / `load_owner()`) and exact body poses; replication protocol 2; a late joiner matches the server on the tick its snapshots apply.
- **Restore in place**: `lrg_destructible_mesh_restore_part()`, `lrg_destructible_structure_restore_member()`, `member-state-changed`, member integrity; building repair no longer adds a mesh part; `lrg_placement_system_set_placement_check()` and `lrg_building_destruction_bind_placement()` refuse unsupported pieces. A part joining beside a downed chunk now records a broken bond for that pair: structure states saved by 0.17.0 from a run with such a join are refused.
- **Docs**: a page per 0.17 example, the 0.17 systems in the agent skill.

### v0.17.0: systems on top of destruction

- **Fire and heat** (`src/destruction/lrg-fire-*`): `LrgFireSystem`, a sparse heat grid over a destruction world; fuel from `LrgFireProfile` presets per material; burning cells queue thermal damage through the normal damage path; wind, extinguishing, budgets, `LrgSimStateful`; flame and smoke drawing. Example `destruction-fire`.
- **Build and destroy** (`src/building/lrg-building-destruction.*`): placed buildings become load-bearing members of one `LrgDestructibleStructure`; join queue, integrity, repair, support rule, save/load. Example `destruction-builder`. Fixed in passing: `lrg_placement_system_confirm()` was annotated (transfer none) while it returns a caller-owned reference (now transfer full, as its test always assumed), `lrg_placement_system_demolish_at()` could return a freed pointer, `lrg_build_grid_clear()` emitted no `building-removed`.
- **AI** (`src/ai/lrg-destruction-sense.*`, `lrg-breach-planner.*`, `lrg-bt-destruction.*`): blackboard facts from a destruction world (heard blasts, lost cover, unsafe structures, changed paths), a breach planner that prices obstacles by material, four behaviour-tree leaves (`.rbt` types `heard_blast`, `cover_intact`, `is_unsafe`, `breach`). Example `destruction-ai`.
- **Vehicles** (`src/vehicle/lrg-vehicle-damage.*`): `LrgVehicleDamage`, an `LrgDestructible` with a denting shell, parts with health that detach as debris, fuel tank explosion, handling derived from part health, exact repair. Example `vehicle-damage`.
- **MMO** (`src/mmo/lrg-mmo-destruction-replica*`): `LrgMmoDestructionReplicator` / `LrgMmoDestructionReplica`, per-viewer pages of damage events or state snapshots under a byte budget, validated as untrusted input on the client. Example `destruction-replication`.
- **Procgen and templates** (`src/procgen/lrg-procgen-structure.*`, `src/template/lrg-weapon-damage.*`): grids and seeded multi-storey buildings as standing destructible meshes; `LrgWeaponDamage` presets and a `destruction-world` property on the FPS, third-person and 2D shooter templates. Example `destruction-procgen`.
- **Known gaps**: closed in v0.24.1 (see that entry for what remains).

### v0.16.0: destructible environments (`src/destruction/`)

- One damage model for every environment: `LrgDestructionMaterial` (nine presets, `.rdmat`), `LrgDamageEvent` (explosion, impact, projectile, crush, slice; 128-byte records), the `LrgDestructible` interface and `LrgDestructionWorld` (routing, queueing, contact damage, event log, rollback state), debris budgets and default effects (dust, shards, decals, synthesized sound, shake).
- Fracture of any closed mesh (Voronoi, brick, radial glass, splinter, slice patterns; hierarchies; worker builds; `.rfracture` v2); `LrgDestructibleMesh` buildings on `LrgStressSolver` (conjugate gradients, the kern rule), clusters that fall and fold, anchors, collision and nav updates, static-batch items; `destructible-mesh3d` components.
- `LrgDeformableMesh` metal dents, `LrgDestructibleTerrain` craters; 2D: polygon and chain shapes with an opt-in contact solver, `LrgDestructibleTerrain2D` pixel terrain with falling islands, `LrgDestructibleTilemap` with stages and tile stress, `LrgSpriteShatter`.
- Voxel: `LrgVoxelDestructible` (block materials, damage map and cracks, blasts by ray with blast resistance, brick stress, debris that settles back).
- Determinism: the event stream reproduces every result; a golden test mirrors a server on a client over `LrgNetMessage`.
- Editor: the Destruction panel and sandbox (preview, Detonate tool, exploded view, stress overlay, anchors, bake), `destruction.*` IPC, `lrgeditorctl destruction`, MCP tools, Emacs commands; examples `game-destruction`, `destruction-2d`, `game-voxel-world --view demolition`; the destruction guide and recipes; six `lrg-bench` scenarios.

### v0.15.0: voxel worlds and voxel assets (`src/voxel/`)

- Chunked, palette-compressed storage; unbounded worlds with edit batches, revisions and region-file saves of modified chunks only.
- Greedy meshing with ambient occlusion and surface nets for smooth blocks; a renderer with budgets, LOD rings, the light set's shader and shadows.
- Noise generation from `.rvgen` recipes (biomes, caves, ores, stamps) and a libdex streamer; flood-fill sky and block light with point-light promotion.
- Models from `.vox`, `.qb`, `.rvoxel` and voxelized meshes; rigs onto `LrgSkinnedMesh` so clips, IK, retargeting and ragdolls drive voxel characters; flipbooks.
- Collision, block-game movement, voxel A* and nav-mesh input, destruction with falling debris, save/rollback/network edits, world3d components, level kinds, a mod block provider.
- Editor: Voxels panel and viewport brush, `voxel.*` IPC, `lrgeditorctl voxel`, MCP tools and Emacs commands; examples `game-voxel-world` (playable knight, `--tour`) and `voxel-model-viewer`; the "Making a voxel game" guide.

### v0.10.1: sidecars and more songs

- **Asset sidecars**: a folder opened without `project.ryaml` gets nothing written; nested repositories (submodules) are not scanned; documents and build files get no `.meta`.
- **Music examples**: eight more songs in `examples/data/music/` (synthwave, chillwave, ambient, outrun, heavy metal, hard rock, doom; 2:30 to 6:00) with `00_index.org`, rendered by the new `examples/song-render`.
- **Skill**: the libregnum agent skill brought up to date with 0.9.x and 0.10.0.

### v0.10.0: music and sound creation

Mixer source voices and dynamics effects, Foley patches (`.rfoley`), synthesized instruments, songs (`.rsong`) with offline rendering, stems and MIDI, `LrgSongPlayer` with adaptive music, export to every common audio format with loudness analysis, the Foley designer and the song editor in `lrgeditor`, `song.*` / `foley.*` / `audio.formats` over IPC, `lrgeditorctl` and MCP, and the "Neon Drive" demo. See `docs/CHANGELOG.org`.

### v0.9.0: closing the gap analysis

One release that closed every engine and editor row of `docs/editor/gap-analysis.org`, built milestone by milestone on `feat/v0.9.0`.

- **Done, M0 foundations**: runtime level module `src/level/` (levels load with `BUILD_EDITOR=0`), core `lrg-math3d`, composite YAML loader (sub-objects, lists, children, `{ref:}`, strict mode) with writers for locales, dialog trees, sound banks and input maps, `LrgDebugDraw`, render-layer cull masks.
- **Done, M1 3D runtime**: `LrgEntity3D` + `LrgWorld3D`, 3D `LrgComponent` hooks, mesh/light/camera/audio/sprite/tilemap/spawn/trigger/skinned components, `LrgWorld3DRenderer` shared by editor and game, `lrg_level_instantiate_3d()`, 3D play-in-editor, runtime prefab references and variants, `guid:` resolution and runtime import settings.
- **Done, M2 rendering**: `.rmat` materials with instances, `.rshader` user shaders and `.rshadergraph` graphs, GGX metallic-roughness PBR, spot lights and spot shadows, `LrgEnvironment` (HDR/cubemap sky, SH irradiance, prefiltered specular, BRDF LUT), reflection probes, volumetric fog, depth prepass + SSAO, clustered decals, our own QEM simplifier + LOD groups, real post-processing with tonemapping and `.rpost` stacks, one `LrgWorld3DRenderer` frame for games and the editor with five new debug views; editor material, shader graph, environment and post-stack editors, volume gizmos, layer picker; `examples/pbr-showcase`.
- **Done, M3 lighting bake**: `LrgLightmapBaker` (multithreaded CPU path tracer with our own BVH and UV2 unwrapper, async with progress and cancellation), `LrgLightmap3D` + `LrgProbeGrid` applied in the lit shader, light bake modes, the level `lighting:` block; the editor Lighting panel and probe volumes.
- **Done, M4 animation**: glTF skins/clips/morph targets, retargeting with `.rbonemap`, `.ranim` graphs with layers, blend trees, IK and root motion run by `LrgAnimatorComponent3D`, `.rseq` sequences with Bézier keys, 2D skeletal animation (`.rskel2d`); editor animation graph, bone map, sequencer and 2D rig editors, clip preview.
- **Done, M5 physics**: `LrgDynamicsWorld` rewritten after Jolt (GJK/EPA, box/convex/mesh/heightfield shapes, BVH broadphase, persistent manifolds, CCD, sequential impulses with warm starting, islands and sleeping, collision layers), fixed/hinge/slider/distance/cone/6-DOF joints, `.rphysasset` ragdolls, PBD cloth, Voronoi destruction, rigid-body/collider/joint/cloth/destructible components, the node `physics:` block and project physics settings; editor physics panel, collider and joint gizmos, Physics overlay, ragdoll editor and the layer matrix; `examples/physics-sandbox`.
- **Done, M6/M7 engine**: `.rnav` bakes from worlds with ORCA crowds and `LrgNavAgentComponent`; `.rbt` behaviour trees and `.rfsm` logic machines on `LrgAiComponent`; `.rparticles` module stacks with ribbons, mesh particles and transform-feedback GPU particles; `.rweather`; `.rterrain` with brushes, foliage and `.rwater`; `.rmixer` with snapshots, ducking and attenuation curves; rule tiles, `.rtileset`, iso/hex grids, 2D shadows and `.rsprite` animations.
- **Done, M6/M7 editor**: Navigation panel with navmesh overlay, handles and agent debugging; behaviour tree and state-machine editors with live state and the AI panel (decisions inspector); particle and weather editors with live preview; Terrain panel with viewport sculpt/paint/foliage brushes and the water editor; mixer editor and Mixer panel with meters, the attenuation gizmo; rule-tile autotiling, iso/hex painting, tileset and sprite editors; engine-backed asset documents with `lrgeditorctl` verbs and MCP tools for all of it.
- **Done, M8 scripting and profiling**: `.rvscript` visual scripts (`LrgVscriptProgram`, `LrgScriptingGraph`, graph and blocks editor, `vscript.*`), script hot reload, Lua/Python debugger with a DAP server and Emacs `libregnum-dape`, LSP client in the code panel, editor tool scripts (`editor` global, `editor_scripts/`, run-in-editor), hierarchical profiler with a GPU timer lane and `.rprof`, frame debugger (`.rframe`), memory and network panels; `examples/visual-script`.
- **Done, M9 assets and export**: `LrgPackWriter` (rres, content-addressed VFS, gzip ustar, store-only zip, Flatpak manifest, AppDir, Windows zip), `lrgpack`, File > Export, DXT1 and import-settings cooking, `LrgAssetRefs` rename/delete, reimport stamps, `LrgAssetImporter` (`copy`, and `fbx` through vendored ufbx writing OBJ), `.ply` is not a model, host autoloads, per-platform settings, Steam settings page, `empty` and `mod` templates, plugin panels docked with a menu, an action and an inspector. Flatpak does not run flatpak-builder. AppImage runs `appimagetool` only when it is on `PATH`.
- **Done, M10 workflows**: scene bar, `tag:` filter, one gizmo (`gizmo.apply` / `gizmo.pivot`), game-view letterbox, nested inspector and `inspector-2`, UI drag-to-place and UI animation sample, PO import/export/extract/pseudolocale over IPC, VCS panel, `lrgeditorctl merge` and the git merge driver, `collab.*`. `magit_handoff` returns `(magit-status)` and does not start Emacs. Every new editor operation is an `lrgeditorctl` verb and an MCP tool.
- **Done, M11 notes**: `docs/CHANGELOG.org`, migration additions, `examples/game-showcase-3d` (`--self-test` is headless). The M9 and M10 gap rows say `have (0.9.0)`. graylib 0.9.0 lockstep is the landing commit, not before. Confirm before push.

### v0.8.3: asset sources and the game module editor hook (`src/editor/`, `src/editor/ui/`, `src/gamemodule/`)

A tool release for game modules whose assets are not project files (librewow's WoW client archives).

- **`LrgAssetSource`**: a GObject interface for virtual asset trees (`get_id`, `get_title`, `list`, optional `search`, `export_entry`) with `LrgAssetSourceEntry` (path, name, folder flag, the asset type the export produces, size, description); path normalisation, a fallback search that walks `list`, and an export cache (`lrg_asset_source_export_cached()`: one folder per entry under `$XDG_CACHE_HOME/libregnum/editor/sources/<id>/`, a marker file, reused across runs, `invalidate_cache`).
- **Editor registry and Sources panel**: `lrg_editor_app_add_asset_source()` / `remove` / `get` / `lookup`, cached export (optionally to a folder), import into `<project>/assets/<id>/<folder>/` and place in the scene (the Assets panel's "Place in Scene" factored into a shared helper); `LrgEditorSourcesPanel` (dock id `sources`): source chooser, Up and path, folder filter or whole-source search, list with type and size, preview through the thumbnail cache, Import, Place, Export to.
- **Game module editor hook**: `LRG_DEFINE_GAME_MODULE_EDITOR (func)` exports `lrg_game_module_editor_init` in module builds; `lrg_loaded_game_lookup_symbol()`; `lrg_editor_app_init_module()`, which `lrgeditor --module` calls after loading the preferences (a failing hook exits 1).
- **Automation**: six IPC methods (`source.list`, `source.ls`, `source.search`, `source.export`, `source.import`, `source.place`), the `lrgeditorctl source` verb and six MCP tools. See `docs/editor/asset-sources.org`.

### v0.8.2: texture panels and new 3D modes (`src/term/`)

A runtime release for hosts that composite their own windows in 3D (gsurf's `--lrg=3d`, cmacs lrgterm).

- **Texture panels**: `lrg_3d_surface_sync_texture_panel()` shows a host-owned `GrlTexture` on a live window panel by reference (no read-back, crop or upload) while it keeps layout, focus, pins and picking; `panel_texture_updated()` refreshes mipmaps; `set_capture_enabled (FALSE)` drops the flat-frame read-back for hosts with only texture panels.
- **Slots and brightness** on `LrgScenePanel` (`set_slot`, `compare_slot`, `set_brightness`) so arrangements can order and fade panels without knowing the host.
- **Arrangements**: `carousel` (a ring around the viewer, ordinal 0 in front), `grid` (curved wall, one band per group) and `stack` (a Rolodex for history and revisions).
- **Environments**: `sky` (sky dome following the time of day) and `studio` (neutral grey, ringed floor), through a new optional `draw_sky` hook on `LrgPanelEnvironment`.
- **Host hooks**: a desktop HUD callback (`set_overlay_func`), panel coverage for refresh throttling, and named camera bookmarks with `lrg_pose_to_string()` / `lrg_pose_from_string()` for persistence.

### v0.8.1: lrgeditor on the retained UI toolkit (`src/editor/`, `src/editor/ui/`, `src/ui/`)

A tool release: the engine runtime is unchanged and `src/gui/` stays untouched.

- **Editor rebuilt on `src/ui`**: `LrgEditorWindow` (menu bar, toolbar, `LrgDockArea`, status bar, toasts) and one widget per panel (hierarchy, inspector, viewport, assets, console, history, problems, tiles, timeline, profiler, code, palette, preferences, dialogs); menus and shortcuts are GIO actions with GTK accelerators; 0.8.0 `editor.yaml` files are migrated with a backup; `lrg_editor_app_frame()` / `get_gui()` are deprecated but still work. See `docs/editor/overview.org` and `docs/guides/editor-migration-0-8-1.org`.
- **Toolkit additions**: drag and drop (`LrgDragPayload`, `LrgDragSource`, `LrgDropTarget`, canvas sessions), the reflected `LrgPropertyGrid` over `LrgPropertySource` (hints, multi-edit with mixed values, one undo step per drag), `LrgVectorEdit`, `LrgCurveEdit`, `LrgGradientEdit`, tree view multi-select / reveal / inline rename, view drop positions, menu geometry hooks and loader source paths.
- **Headless view model**: `LrgEditorViewState`, `LrgEditorViewportNav` and `LrgEditorPlaySession`, so `view.*`, `play.*`, `timeline.*` and `tilemap.tool` work `--headless`.
- **Viewport**: single, split and quad layouts with per-viewport cameras, render modes (lit, unlit, wireframe, normals, lighting only) and overlays; engine lighting (`LrgLightSet`, cascaded shadows, sky dome, preview post stack); camera picture-in-picture; live inspection and a profiler panel while playing.
- **Inspector and prefabs**: property-grid inspector with multi-node editing, lock and add-component picker; linked prefab instances with override paths, Apply / Revert, sync on save as one undo group, and Relink for 0.8.0 levels.
- **Assets and code**: `.meta` sidecars with stable GUIDs (0.8.0 GUIDs kept) and importer settings, git status badges and branch (`LrgEditorVcs`), audio waveform, font and script thumbnails, and a built-in code panel (`script-editor: internal|external|emacs`).
- **Data editors**: `LrgEditorDocument` (YAML-path edits with undo, unknown keys kept, validation through the engine loaders) behind editors for input maps, locales, sound banks, themes, HUD layouts, UI layouts, dialog trees and procgen dungeons.
- **Automation**: 130 IPC methods (47 new: `view.layout`, `inspector.*`, `hierarchy.*`, `asset.*`, `asset.meta.*`, `vcs.status`, `prefab.*`, `code.*`, `data.*`, `profiler.sample`, ...), matching `lrgeditorctl` verbs and 32 new MCP tools; the protocol version and every 0.8.0 reply are unchanged.
- **Gap analysis**: `docs/editor/gap-analysis.org` compares the editor and engine with Godot 4, Unity 6 and Unreal 5 area by area; its engine roadmap is summarised under [Next: engine gaps](#next-engine-gaps).

### v0.8.0: UI framework overhaul (`src/paint/`, `src/ui/`, `src/gui/`)

Concepts from the Raven UI library (Apache-2.0; reimplemented, no code
copied) brought to both UI stacks:

- **SDF paint core** (`src/paint/`): `LrgPaintList` records rounded
  rectangles with per-corner radii, borders, linear/radial gradients, soft
  shadows, lines, triangles, images and text glyphs as GPU instances;
  `LrgPaintRenderer` draws them with one instanced signed-distance-field
  shader (analytic anti-aliasing), usually one draw call per frame.
- **Springs** (`LrgSpring`, `LrgMotion`): closed-form, frame-rate independent
  motion with snappy/smooth/bouncy/wobbly presets, global speed and reduced
  motion tied to accessibility settings.
- **Themes**: 27 colour roles, 18 metrics, accent derivation, five presets
  (midnight, daylight, catppuccin-mocha/latte, high-contrast), strict YAML
  load/save, runtime switching, and `LrgStyleRule` part x state x class
  rules with CSS-like specificity.
- **Retained UI** (`src/ui/`): layout hints (margin, alignment, fill weight,
  min/max), dirty-flag layout, state flags with spring-blended looks, appear
  transitions, event bubbling, pointer capture, enter/leave, Tab and
  gamepad spatial navigation, a popup layer (placement with flipping, modal
  veil, ghost close), and new widgets: overlay, scroll box, separator, spin
  box, combo box, dialog, toast queue, virtualized list view.
- **Immediate-mode GUI / editor**: drawn through the SDF renderer, with
  shadows under popups and tooltips and `lrg_gui_style_init_from_theme()`.
- Fixed: canvas clicks passed (x, y, button) as (button, x, y); text input
  produced uppercase-only ASCII.
- **Glass and effects**: backdrop blur and clear/frosted/tinted glass
  materials (dual-Kawase, refraction rim, dispersion), eight effect shaders
  (shimmer, aurora, neon, spotlight, ripple, grain, plasma, mesh-gradient)
  plus user GLSL snippets, gradient Bezier wires with glow and travelling
  pulses, 36 vector icons and SVG icons; all reachable from theme style rules
  and YAML looks.
- **Text**: SDF glyphs from a shared, incrementally packed atlas (outline,
  glow, shadow, crisp at any scale), font fallback chains (symbols,
  monochrome emoji, CJK, Arabic, Hebrew), kerning, optional fribidi bidi
  reordering and Arabic shaping; used by `src/ui` widgets and the editor GUI.
- **Declarative UI**: `LrgUILoader` builds widget trees from YAML with
  components, expressions, includes, signal handlers, looks and hot-reload
  diffing.
- **Motion**: layout glide (`animate-layout`), `LrgIsland` morphing panel,
  touch gestures (tap, long press, pan with flick scrolling, pinch zoom).
- **Widgets**: table, tree view, tile view, splitter, expander, wrap box,
  colour picker, rating, date and time pickers, breadcrumb, and a markdown
  label built on `LrgRichText` (rich-text effect tags pass through).
- **Tools**: `LrgUIInspector` (tree snapshots, paths, pick mode, highlight,
  timings, live property edits) with six `lrg_ui_*` MCP tools;
  `examples/ui-theme-editor` (palette from an accent, WCAG contrast check and
  auto-fix, YAML export); `examples/ui-showcase` covers every feature.
- Fixed: `LrgRichText` `[[` escape, `[typewriter speed=N]` and per-span
  effect indexing.
- **Actions and shortcuts**: GTK-style widget-scoped GIO action groups
  (`lrg_widget_insert_action_group()`, `lrg_widget_activate_action()`), the
  canvas's built-in `app` / `ui` actions (quit, show/hide/toggle, page,
  theme, motion, direction, focus, toast), `lrg_canvas_add_shortcut()` with
  accelerator parsing and labels, YAML `shortcuts:` and action handlers, and
  right-to-left layout (`LrgWidgetDirection`, mirrored containers).
- **Menus**: `LrgMenu` (popup and context menus from a `GMenuModel`, check
  and radio marks from action state, submenus with a safe triangle, gliding
  highlight, type-ahead), `LrgMenuBar`, and `lrg_widget_set_context_menu()`.
- **Layout and embedding**: `LrgAnchorLayout` (HUD anchors and offsets),
  `LrgSwitcher` (pages with crossfade, slide and zoom transitions),
  `LrgSizeBox` (overrides, min/max, aspect ratio), `LrgViewport` (render
  textures and 3D scenes inside the layout, pointer mapping, fit modes) and
  `LrgCustomWidget` (paint/step/event callbacks without subclassing).
- **Tool widgets**: `LrgTextEditor` with incremental `LrgSyntax` highlighting
  (C, GLSL, Lua, Python, Bash, YAML, JSON, Markdown, INI and YAML-defined
  languages), `LrgNodeGraph` (typed ports, gradient wires, minimap, body
  widgets, YAML), `LrgTimelineView` (tracks, clips, keyframe curves,
  markers, playback, `lrg_timeline_view_evaluate()`) and `LrgDockArea`
  (tabbed, splittable, floatable panels with YAML layout persistence).
- **Examples**: `examples/ui-showcase` gains a menu bar wired to actions and
  shortcuts, card context menus, `--rtl`, and Layout, Viewport, Editor,
  Graph, Timeline and Dock pages; the new `examples/ui-studio` is a docked
  tool app loaded from `examples/data/ui/studio.yaml` (C fallback) whose
  timeline keyframes animate a live 3D scene, with a console, global
  shortcuts, theme switching and a dock layout saved as YAML.
- **Files, scripting and window chrome**: `LrgFileBrowser` (async GIO
  listing, places, filters, type-ahead, live refresh) and `LrgFileDialog`
  (GtkFileDialog-style async open/save/select-folder, in-app or through the
  XDG desktop portal), `LrgBlockEditor` (Scratch-style snapping blocks with
  a palette, undo, YAML and a walkable program API for game scripting),
  `LrgPagination`, `LrgHeaderBar` (self-drawn title bar with window buttons
  and drag-to-move), `LrgNotification` (freedesktop notifications over GDBus
  with buttons routed to widget actions, falling back to toasts), and toast
  buttons with dismiss reasons.
- **Canvas looks**: Modern, Blueprint, Blender and Neon presets for the
  node graph and timeline (link, pin, key and header styles, glow, dot and
  cross grids) with per-item overrides.
- Not planned: platform look emulation, native accessibility bridges, a
  Vulkan backend, colour emoji and complex-script shaping beyond Arabic.

### v0.6.0

- Stub gaps closed: scene serializer default file I/O; lightmap image
  load/save/upload; 2D lighting viewport culling, camera-derived viewport, a
  real light pass and compositing; rain splash particles and seedable rain;
  pause-menu confirmation dialogs. Fixed template states crashing on push
  (NULL chain-ups), safe state popping during input and a pause-menu widget
  leak.
- Registry built-ins: `lrg_registry_register_builtin()` registers 65 engine
  types (ECS, physics, triggers, lights, particles, weather, shapes,
  definitions, behavior-tree nodes) under kebab-case names; app registrations
  win. MCP debug tools drive the real profiler, overlay, console and
  inspector; `libregnum://engine/config` and `libregnum://engine/registry`
  return live data; `lrg_input_get_state` reports full keyboard, mouse,
  gamepad and input-map state (`lrg_mcp_server_set_input_map()`).
- Editor tools: tilemap painting (Tiles panel; brush, rect, flood fill,
  eyedropper, layers; one undo step per stroke), animation timeline
  (keyframed transform/colour/param channels with easing, scrub/play preview,
  autoplay in play-in-editor, saved as `timelines:` in `.rlevel`) and asset
  thumbnails (textures, models, levels/prefabs; cached per project,
  invalidated on file changes). Reachable via IPC (`tilemap.*`, `timeline.*`,
  `asset.thumbnail`), `lrgeditorctl tiles|timeline|thumbnail`, MCP and Emacs.
  Docs: `docs/editor/editor-tools.org`.
- Procgen module (`src/procgen/`): seeded, integer-only map generation (BSP
  rooms/corridors/doors, cellular-automaton caves, wave function collapse with
  learned or YAML rules and backtracking, drunkard's walk, fixed-point noise
  heightmaps); connectivity, farthest-pair start/exit, spawn placement and ECS
  spawning; tile rules with cardinal/blob autotiling, `LrgNavGrid`
  conversion, YAML `dungeon.yaml` recipes. Example `game-procgen-dungeon`,
  bench `procgen`, docs in `docs/modules/procgen/`.
- Deterministic simulation and replays (`src/replay/`): `LrgSimulation`
  (seeded random stream, per-tick input, desync detector), `LrgSimStateful`
  on random stream/timers/physics, the versioned `LrgReplay` format, template
  `--record/--replay/--replay-headless/--seed`, golden-file tests and a
  GGPO-style `LrgRollbackSession` over loopback and UDP transports. The build
  now uses `-ffp-contract=off` for cross-architecture float agreement.
- Audio robustness (graylib v0.6.0): game-thread audio calls are queued
  lock-free for graylib's `grl-audio` thread with mirrored getters
  (`sfx-calls` per-call max 0.8-1.4 ms -> under 0.1 ms). The intermittent
  `InitAudioDevice` SIGSEGV (miniaudio 0.11.24 PulseAudio NULL sink info) is
  avoided by opening through ALSA first with Pulse as fallback;
  `GRL_AUDIO_BACKEND` / `LRG_AUDIO_BACKEND` / `LrgAudioSettings:audio-backend`
  select it, and games run silently when no device opens.

### lrgeditorctl, editor MCP and the libregnum agent skill

- `lrgeditorctl`: kubectl-style CLI for running editors (`get`/`describe`/`create`/`set`/`edit`/`apply -f`/`delete`, `run`, `play`, `logs -w`, `events`, `call`, `-o yaml|json|table|wide|name`, sessions by PID/path/project, bash completion).
- MCP (mcp-glib): `lrgeditorctl mcp` bridges to a running editor, `lrgeditor --mcp` serves in-process; 39 tools including image screenshots.
- `skills/skill-libregnum` with references; `make install-skills`. The editor binary is now `lrgeditor`.
- Tests: `make test-editorctl`.

### Editor application (`lrgeditor`, `src/editor/ui/`, `src/gui/`, `editors/emacs/`)

A Unity/Godot/Unreal-style level, scene and world editor built from libregnum itself:

- **Immediate-mode GUI** (`src/gui/`): `LrgGuiContext` widgets, popups/modals, tabs, drag and drop, `LrgGuiDock` docking with a saved layout string, Catppuccin themes, a raylib backend; fully testable headless.
- **Editor runtime additions**: undo groups and node-state snapshots, dirty tracking, clipboard, history jump/limit, viewport math (`LrgEditorView`, picking, box select), a headless translate/rotate/scale gizmo, YAML preferences, the action registry with rebindable shortcuts and fuzzy search, level validation.
- **`LrgEditorApp` / `lrgeditor`**: docked hierarchy, inspector, 3D/2D viewport (lit primitives, mesh/sprite assets, icons, adaptive grid, gizmos), assets, console, history and problems panels; command palette and quick open; preferences and keybinding editor; project settings; play-in-editor with exact restore; running the game via the project's run command; autosave and crash recovery; live reload of files edited elsewhere; `--headless`, `--validate` for CI, `--new-project`.
- **External editor**: `$VISUAL`/`$EDITOR` (wrappers like `emacsclient_tty` kept), 17 presets, Godot-compatible `{file}{line}{col}{project}{dir}` templates, terminal wrapping, Neovim remote.
- **IPC**: JSON-lines Unix socket server covering documents, nodes, components, scripts, selection, history, actions, view, play/run, projects, assets, validation and events.
- **Emacs**: `libregnum.el` (open-file routing, outline, inspect, node editing, actions, play controls, log, problems, `libregnum-rlevel-mode`, evil bindings) with an ERT suite.
- Tests: `test-editor-core`, `test-editor-tools`, `test-editor-server`, `test-gui`, `test-editor-app`, `make test-emacs`.

Possible follow-ups: in-viewport multi-view layouts, a material/shader graph editor, a tilemap painting tool, an animation timeline, asset thumbnails, and per-project editor settings overrides.

### Non-networking audit follow-ups

- Added `LrgAudioMixer`: configurable parent buses and cycle-checked sends,
  gain/mute, low-pass and feedback-delay effects, copied/resampled voices,
  looping/pause/stop, headless PCM rendering, and graylib stream refills.
- Added `LrgNavMesh`: triangle-surface baking, slope filtering, edge adjacency,
  nearest projection, dynamic polygon blocking, and A* waypoint corridors.
- Implemented MaxRects and Guillotine atlas packing with bounded bin search.
  All algorithms now support rotation, preserve bounds/padding, and invalidate
  stale results correctly. Added geometry/property regressions and benchmarks.
- Documentation: `docs/modules/audio/mixer.org`,
  `docs/modules/pathfinding/nav-mesh.org`, `docs/modules/atlas/packing.org`.

### MMO server foundations

- Implemented incremental bounded TCP receive and queued nonblocking send paths,
  numeric bind addresses and ephemeral ports; fixed framing and error ownership.
- Added headless realms with account admission, replay/rate checks, idle expiry,
  fixed ticks and capacity-checked in-process zone transfers.
- Added spatial interest replication with acknowledged per-viewer deltas and
  stable entity revisions, plus authorized group membership.
- Added SQLite transactional record batches with optimistic revisions, atomic
  rollback and durable reopen tests. SQLite is now a required dependency.
- Added an executable headless simulation and a source-based gap audit in
  `docs/modules/mmo/index.org`. Identity/TLS gateways, multi-process handoff,
  game-specific social/economy services and production operations remain work
  for the game/deployment; this is not a complete production MMO stack.

### Gameplay timers and non-networking audit

- Added `LrgTimerManager`: one-shot/repeating timers, scaled/unscaled clocks,
  pause/resume, cancellation, and safe callback mutation. Repeats coalesce
  missed intervals with phase preservation.
- Game templates own and advance timers once per frame, respecting pause,
  time scale and hit stop; shutdown cancels pending timers.
- Added scheduler regression tests and headless template integration checks.
  See `docs/modules/core/timer-manager.org` and `docs/engine-audit.org` for the
  audit and the subsequent audio/navigation/atlas implementations.

### Reliability and development workflow

- Inventory additions preserve per-instance metadata. Stacks merge only when
  their item definition and all metadata agree.
- Default A* uses cost-aware Manhattan or octile estimates, retaining cheapest
  routes with fractional/zero costs and diagonal movement. Smoothed paths retain
  the original route cost.
- Event dispatch preserves registration order and listener lifetime, stops on
  cancellation, and rejects events cancelled before emission. Quest callbacks
  detach safely when tracked instances change.
- The sanitizer test runner now fails on undefined behavior. Regression tests
  cover these failures before and after their fixes.
- Loading states now load and cache assets through the asset manager, report
  failures, preserve task callback lifetimes, and complete once per run.
- YAML assets support validated loading and opt-in file monitoring, including
  atomic file replacement. Invalid edits retain the last good cached object;
  reload/error signals let applications update references explicitly.
- Analog bindings report press/release transitions from one snapshot per input
  frame. Engine and template updates poll before input consumers; injected
  software events survive that poll.
- The engine exposes a named world registry. MCP now implements ECS inspection,
  spawn/destroy, transform and component operations, live ECS resources, and
  save/list/load/delete/quick-save/quick-load operations with actual error results.

Documentation: `docs/modules/core/`, `docs/modules/input/`,
`docs/modules/mcp/`, and `docs/modules/template/states/loading.org`.

### Module configuration + `lrgldr` loader (`src/gamemodule/`, `src/launcher/`)

Standardized "configure a loadable module from a CLI-style argument vector":

- **`LrgConfigurable` interface** (`src/gamemodule/lrg-configurable.{h,c}`) —
  `apply_args(argv, error)`. `LrgGameTemplate` implements it and bridges to an
  overridable `apply_args` class vfunc; on success it emits the new
  `LrgGameTemplate::args-applied` signal and records the vector
  (`lrg_game_template_get_applied_args`).
- **`lrg_game_run_standalone` now applies its argv** before startup (previously
  ignored), so standalone games get a CLI for free and the path is unified.
- **`lrgldr`** (`src/launcher/lrgldr.c`, replaces the old `lrg-launcher`): a
  generic loader binary with its own options that forwards everything after `--`
  to the loaded module. Resolves the module from a positional arg,
  `$LRG_GAME_MODULE`, or a compiled default; module args fall back to
  `$LRG_GAME_ARGS`. Supports `--info` and a headless `--dry-run`.
- Tests: `tests/test-configurable.c`, `tests/test-lrgldr.c` (+ the
  `tests/fixtures/test-args-module.c` fixture). Engine version → 0.2.0.

### Reel — Programmatic Video Creation (`src/reel/`)

A declarative, code-driven video framework: define an `LrgReel` composition of
timed, animated `LrgReelClip` layers, then render it frame-by-frame headlessly.
Shipped in v1:

- **Composition & timing**: `LrgReel`, `LrgReelContext` (relative-frame stack),
  `LrgReelSequence` with shift / series / loop / freeze modes.
- **Animation math**: `lrg_reel_interpolate` (multi-segment, all extrapolation
  modes), `lrg_reel_spring` (damped oscillator), reusing the engine easing.
- **Renderer**: `LrgReelRenderer` — CPU/headless compositing with per-clip
  opacity and z-order; streams to exporters.
- **Exporters**: GIF (`LrgReelGifExporter`), PNG/JPEG image sequence
  (`LrgReelSeqExporter`), and MP4/WebM via an ffmpeg subprocess
  (`LrgReelVideoExporter`, runtime-discovered, graceful when absent).
- **Transitions**: CPU `LrgReelTransition` — fade, wipe, dissolve, slide.
- **Audio**: `LrgReelAudioTrack` offline mixing + muxing into MP4.
- **Preview**: `LrgReelPlayer` interactive play/scrub window (the only GPU part).
- Full test coverage in `tests/test-reel.c`; examples in `examples/reel-hello.c`
  and `examples/reel-showcase.c`; docs under `docs/modules/reel/`.

The v2 expansion below adds the CLI renderer, motion blur, and YAML authoring.
A named-reel registry and nested-clip opacity compositing remain future ideas.

### Reel v2 Feature Expansion (`src/reel/`)

Shipped: content clips (solid, gradient, image, text, shape, caption, video),
per-clip transform/blend/effect chain (blur, bloom, color-grade, vignette, grain,
chroma-key, drop-shadow, light-leak), media input (`LrgReelVideoSource`/Clip +
FFT audio analysis), five new transitions (flip, clock-wipe, iris, push, zoom)
and `LrgReelTransitionSeries`, motion blur (`render_parallel`, `render_range`,
`set_motion_blur`), GPU FBO capture (`LrgReelGpuRenderer`), new codecs
(H.265/ProRes/ProRes-alpha/VP9-alpha) and audio-only exporter, OkLab color
interpolation, bezier easing and noise, path animation (`lrg_reel_path_*`), YAML
data-driven authoring (`lrg_reel_load_yaml` + schema), `reel` CLI tool
(info/still/render, codec/crf/threads), and caption/transcription support
(`LrgReelCaptionClip`, `lrg_reel_transcribe_audio`).  Docs in `docs/modules/reel/`.

## Implemented Since the Earlier Roadmap

The previous TODO inventory was stale. These features have working
implementations and should no longer be treated as absent:

- Deckbuilder combat context, card effects/costs/targets, profile and manager
  persistence, status checks, and combat/poker template integration
  (`src/deckbuilder/`, `src/template/`).
- Transition drawing and shaders (`src/transition/`).
- Atlas, sprite sheet, nine-slice, and tutorial YAML persistence
  (`src/atlas/`, `src/tutorial/`).
- Vehicle engine/horn/tire audio (`src/vehicle/lrg-vehicle-audio.c`).
- Graphics and audio settings application (`src/settings/`); application still
  requires the corresponding engine window or audio manager.
- Line, pie, surface, and scatter 3D charts (`src/chart/`).
- FFmpeg-backed video decoding, seeking, and playback (`src/video/`), enabled
  with `FFMPEG=1`. The fallback when FFmpeg is disabled is intentional. The
  audio stream is decoded to 16-bit PCM that the host pulls in sync with the
  picture (`lrg_video_player_read_audio()`); the player opens no audio device.

Presence of an implementation does not imply every platform/rendering path has
been validated. Headless tests skip cases requiring a display or hardware.

## Next: engine gaps

The 0.8.1 gap analysis ([`docs/editor/gap-analysis.org`](docs/editor/gap-analysis.org), section "Recommended roadmap") found that most remaining gaps are engine work rather than editor work. In order of dependency, then of how much each unlocks:

1. **3D runtime scene model** (0.9.x, XL): play-in-editor, timelines, live inspection, lights, audio emitters and runtime prefabs all stop at a 2D game object today.
2. **Composite YAML loader and format writers** (0.9.x, M + S): YAML formats for particles, animation state machines and blend trees, behaviour trees, post stacks, lights, terrain, physics bodies and nav bake settings; `save_to_file` writers for locales, dialog trees and sound banks so the data editors save through the engine.
3. **Material assets, user shaders, PBR, cubemap sky and image-based lighting** (0.9.x, L).
4. **Debug draw, physics debug draw and nav agents with avoidance** (0.9.x, S + M).
5. **Animation wiring** (0.9.x, L): state machine and blend trees driving skinned glTF meshes.
6. **Runtime import settings and runtime prefab references** (0.9.x, M): close the places where the editor previews what the game does not do yet.
7. **Script hot reload, memory profiler and GPU timings** (0.9.x, M).
8. **Export and packaging pipeline** (0.10, L).
9. **3D physics** (0.10, XL), after a maintainer decision on the approach.
10. **Lightmap baker and SH probes, LOD, decals, sub-levels and streaming, a script debugger** (0.10).
11. **Visual scripting runtime, GPU particles, retargeting, a sequencer** (1.0 or later).

## Remaining Concrete Gaps

### Follow-ups from v0.6.0

- 2D shadow geometry is not yet drawn in the lighting pass; casters only feed
  `calculate_shadows`.
- `LrgParticleEmitter` uses the global `g_random`, so rain splash counts are
  seedable but droplet velocities are not deterministic.
- Procgen WFC is the simple tiled model only (no NxN overlapping patterns,
  at most 64 tiles).
- Editor: no thumbnails for tilesets or CAD (audio, fonts and scripts landed
  in 0.8.1); no tile autotiling, flips or collision editing; timelines pose
  editor nodes, not runtime entities, during play-in-editor.
- Audio: setup calls, pushed streams and non-background music still take
  raylib's audio lock on the calling thread. The ALSA-first device open forces
  the backend by briefly pointing `PULSE_SERVER` at a missing socket because
  raylib owns the miniaudio context config; a graylib-owned context would be
  cleaner.
- The MCP config resource reports the default settings object, not a running
  `LrgGameTemplate`'s own settings instance.

## Future Directions

- UI P3 (visual): backdrop blur and frosted-glass material (dual-Kawase on a
  render texture, integrated with `src/postprocess/`), pointer-reactive
  effect shaders (shimmer, aurora, neon, spotlight), SDF/MSDF text through a
  graylib wrapper for crisp scaling, declarative YAML UI with components and
  hot-reload diffing through `LrgRegistry`/`LrgDataLoader`, and a UI
  inspector exposed in the editor and over MCP.
- UI P4 (widgets): table, tree view, menu/menu bar, colour picker,
  date/time pickers, breadcrumb, expander, splitter, markdown view (on
  `LrgRichText`), a morphing island panel, and `@key` i18n strings.
- Named reel registry and nested composition opacity.
- Extend definition reload workflows to application-specific dependency graphs
  and live instance migration. Current hot reload replaces cached definitions;
  existing object references stay valid until the application replaces them.

Steam and VR fallback implementations are intentional. Base-class virtual
methods such as `LrgSettingsGroup::apply` require subclass implementations and
are not missing concrete settings features.

## MMO service expansion (2026-09-18)

Added optional TLS transport and actual cancellable async client connection;
password/token authentication; SQLite ownership leases, fenced commits, retry
receipts, audit digests and backup; durable guilds/private inboxes/blocks;
fungible escrow buyouts and transfers; client snapshot application, pagination,
interpolation and prediction reconciliation; versioned compressed envelopes;
origin admission and matchmaking. A Linux TLS reference host exercises worker
storage, authenticated requests, metrics and graceful drain.

See `docs/modules/mmo/services.org` for tested contracts and deployment. Remaining
work is explicit in the MMO audit: game-specific authority, multi-host storage
and failover, broader social/economy policies, production capacity/operations,
and content distribution. These changes do not establish MMO-scale guarantees.

## MMO shared-world completion pass (2026-09-18)

Added PostgreSQL records/leases/receipts/audit, checkpoint worker takeover,
server-owned RPG movement/combat state and snapshots, friends/guild chat
redaction, addressed trade/gift escrow, auctions and unique items, fair paged
replication, signed content verification and staged HTTPS installation. Added
real PostgreSQL tests, worker-kill/restore drills and a local TLS load sample.
See `docs/modules/mmo/completion.org` for contracts and remaining operational
inputs; no production deployment, database HA election or UDP/QUIC claim.

### MMO runtime integration

- Added mutually authenticated DTLS datagrams with bounded payloads and replay windows.
- Added verified mailbox recovery, audited moderation, ranked seasons, whole-party matchmaking and a local operator console.
- Connected authoritative simulation, fenced checkpoints and acknowledged replicas in a playable TLS reference host/client.
- Added opt-in Patroni/etcd primary-election, replica-rejoin and quorum-loss tests.
- Documented runtime contracts and live deployment inputs in `docs/modules/mmo/runtime.org`.
