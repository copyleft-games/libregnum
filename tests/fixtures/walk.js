// walk.js - run by tests/test-scripting-walk.c; shown in docs/modules/foot/scripting.org
const { Libregnum: Lrg } = imports.gi;

const STEP = 1 / 60;

function check(what, words) {
    if (!what)
        throw new Error(words);
}

const world = Lrg.World3D.new();
world.ensure_physics();
const level = Lrg.Level.load_world3d(globalThis.level_path, world);
const sam = world.find_by_name('Sam');

// -- sneak: less care for speed, more for noise
const walker = sam.get_component(Lrg.WalkerComponent.$gtype);
let steps = 0;
walker.connect('stepped', () => steps++);
walker.care = 1;
walker.crouch = 0.5;
let x = 2;
for (let i = 0; i < 360; i++) {
    x += walker.get_speed(0.6) * STEP;
    sam.set_position_xyz(x, 0, 0);
    world.step(STEP);
}
check(steps >= 5, `${steps} steps`);
const [found, step] = walker.get_step();
check(found && step.care === 1, 'nobody sneaks');

// -- a shoe of one's own
const shoe = Lrg.Footwear.new_from_data('like: boot\ndepth: 0.001\nname: Worn out\n', -1, null);
check(shoe.get_name() === 'Worn out', shoe.get_name());
walker.footwear = 'tennis';
world.step(STEP);
check(walker.get_stride().get_footwear().get_spec().mass < 0.5, 'still in boots');
globalThis.walk_done = true;
