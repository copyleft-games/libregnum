// boom.js - run by tests/test-scripting-boom.c; shown in docs/modules/explosive/scripting.org
const { Libregnum: Lrg } = imports.gi;

const STEP = 1 / 60;

function check(what, words) {
    if (!what)
        throw new Error(words);
}

const world = Lrg.World3D.new();
world.ensure_physics();
const level = Lrg.Level.load_world3d(globalThis.level_path, world);

// -- a well that burns, and water on its steel
const well = world.find_by_name('Well').get_component(Lrg.BlowoutComponent.$gtype);
let by_steel = null;
well.connect('caught', (who, again) => { by_steel = again; });
check(well.light(), 'it does not light');
well.cool(15);
for (let i = 0; i < 60; i++)
    world.step(STEP);
check(by_steel === false && well.lit, 'it does not burn');

// -- the flames are gone, the oil still comes
well.put_out();
check(!well.lit && well.get_state().out > 0, 'nothing came');

// -- how long a flash blinds
const [blind, deaf] = Lrg.grenade_get_flash(3, 0);
check(blind > 1 && deaf > 1, `${blind} s`);
globalThis.boom_done = true;
