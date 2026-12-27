// electric.js - run by tests/test-scripting-electric.c; shown in docs/modules/electric/scripting.org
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
        world.step(STEP);
}

const world = Lrg.World3D.new();
const level = Lrg.Level.load_world3d(globalThis.level_path, world);
run(world, 2);

// -- a switch and its lamp
const lamp = part(world, 'Hall Lamp', Lrg.ElectricPartComponent);
let [found, now] = lamp.read();
check(found && Math.abs(now.watts - 75) < 2, `lamp ${now.watts} W`);
part(world, 'Hall Switch', Lrg.ElectricPartComponent).set_closed(false);
run(world, 1);
[found, now] = lamp.read();
check(now.watts < 0.01, `dark ${now.watts} W`);

// -- the breaker of the kitchen, by its name in the box
const wiring = Lrg.ElectricComponent.find(world).get_wiring();
wiring.set_closed(wiring.find('Box/kitchen'), false);
run(world, 0.5);
check(part(world, 'Heater', Lrg.ElectricPartComponent).read()[1].watts < 0.01, 'the heater is on');
wiring.set_closed(wiring.find('Box/kitchen'), true);

// -- a flooded cellar, a cut cable, and what opens
const opened = [];
part(world, 'Box', Lrg.ElectricPartComponent).connect('opened', (_box, name) => opened.push(name));
part(world, 'Burst', Lrg.LiquidSourceComponent).rate = 0.2;
run(world, 12);
check(part(world, 'Pump', Lrg.ElectricPartComponent).read()[1].watts > 2000, 'the pump rests');
check(part(world, 'Pump Line', Lrg.WireComponent).cut([2.85, -0.5, -2.44]), 'nothing to cut');
run(world, 1);
check(opened.join() === 'Box/main', `opened ${opened}`);
globalThis.electric_done = true;
