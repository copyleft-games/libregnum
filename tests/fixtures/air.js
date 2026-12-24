// air.js - run by tests/test-scripting-air.c; shown in docs/modules/air/scripting.org
const { GLib, Libregnum: Lrg } = imports.gi;

const STEP = 1 / 60;

function check(what, words) {
    if (!what)
        throw new Error(words);
}

function part(world, name, kind) {
    return world.find_by_name(name).get_component(kind.$gtype);
}

function run(world, seconds) {
    for (let i = 0; i < Math.round(seconds / STEP); i++)
        world.fixed_update(STEP);
}

const world = Lrg.World3D.new();
Lrg.Level.load_world3d(globalThis.level_path, world);
const air = Lrg.AirComponent.find(world);
air.smoke = false;
air.sound = false;                          // a test is not heard; a game leaves this out
check(air.prepare(), 'no air');
const flow = air.get_flow_component().get_flow();

// -- what the air is like somewhere
let [found, here] = flow.sample([2, 1.2, 2]);
check(found && Math.abs(here.temperature - 293.15) < 2, `temperature ${here.temperature}`);
check(Math.abs(here.get_fraction(Lrg.AirSpecies.OXYGEN) - 0.207) < 0.003, 'oxygen');

// -- a fan, a bottle, a tap
part(world, 'Vent', Lrg.AirVentComponent).running = true;
const bottle = part(world, 'Bottle', Lrg.AirTankComponent);
bottle.open = true;
part(world, 'Tap', Lrg.LiquidSourceComponent).rate = 0.05;
run(world, 2);
const [rate, inside] = bottle.get_content();
check(rate > 0 && inside.pressure < 5e6, `bottle ${rate} ${inside.pressure}`);
const water = part(world, 'Water', Lrg.LiquidComponent).get_flow();
check(water.get_volume() > 0.05, `water ${water.get_volume()}`);

// -- a gun and the window
const shots = [];
const gun = part(world, 'Gun', Lrg.AirGunComponent);
gun.connect('shot', (_gun, number, _time) => shots.push(number));
let broke = 0;
const pane = part(world, 'Window', Lrg.AirPaneComponent);
pane.connect('broke', () => broke++);
check(gun.fire(2, 0.2), 'the gun does not fire');
run(world, 0.5);
check(shots.join() === '0,1', `shots ${shots}`);
check(broke === 1 && pane.broken, 'the window holds');

// -- weather, a slice, a report
air.wind_speed = 20;
run(world, 1);
const slice = Lrg.AirSlice.new(flow.ref_state(), Lrg.AirQuantity.PRESSURE, Lrg.AirSpecies.OXYGEN,
    [0, 0, 0], [8.2, 2.5, 4], 1, 1.2, 0.25);
check(slice.get_unit() === 'Pa' && slice.get_size()[0] === 33, 'slice');
const report = Lrg.AirReport.new(world, null);
check(report.get_n_guesses() > 10, 'guesses');
check(report.get_guess(0).material.length > 0, 'material');

// -- another machine
const other = Lrg.World3D.new();
Lrg.Level.load_world3d(globalThis.level_path, other);
Lrg.AirComponent.find(other).sound = false;
const host = Lrg.AirNet.new(world, true);
const guest = Lrg.AirNet.new(other, false);
check(guest.apply(host.make_state(true)), 'state');
check(part(other, 'Window', Lrg.AirPaneComponent).broken, 'the guest has a whole window');

globalThis.air_done = true;
