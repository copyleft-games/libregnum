// burn.js - run by tests/test-scripting-burn.c; shown in docs/modules/flame/scripting.org
const { Libregnum: Lrg } = imports.gi;

const STEP = 1 / 60;

function check(what, words) {
    if (!what)
        throw new Error(words);
}

const world = Lrg.World3D.new();
world.ensure_physics();
const level = Lrg.Level.load_world3d(globalThis.level_path, world);

// -- wait until the hay burns
const hay = world.find_by_name('Hay').get_component(Lrg.FlameComponent.$gtype);
let caught = false;
hay.connect('caught', () => { caught = true; });
for (let i = 0; i < 60 * 60 && !caught; i++)
    world.step(STEP);
const [watts, flux, air, burnt] = hay.get_heat();
check(caught && flux > 5000, `${flux} W/m2`);

// -- green flames, and black smoke
hay.salt = 'copper';
hay.material = 'rubber';
check(hay.salt === 'copper', hay.salt);
globalThis.burn_done = true;
