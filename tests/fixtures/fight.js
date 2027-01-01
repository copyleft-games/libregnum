// fight.js - run by tests/test-scripting-fight.c; shown in docs/modules/fight/scripting.org
const { Libregnum: Lrg } = imports.gi;

const STEP = 1 / 60;

function check(what, words) {
    if (!what)
        throw new Error(words);
}

const world = Lrg.World3D.new();
world.ensure_physics();
const level = Lrg.Level.load_world3d(globalThis.level_path, world);

// -- send him to a post, and see that he gets there
const red = world.find_by_name('Red').get_component(Lrg.FighterComponent.$gtype);
red.foes = 'wolf';
red.team = 'blue';
red.set_post([0, 0, 6]);
for (let i = 0; i < 360; i++)
    world.step(STEP);
check(red.does === Lrg.FighterDoes.WAIT, `he does ${red.does}`);
check(red.get_view().at[2] > 4, 'he is not there');

// -- how much smoke hides somebody
const veil = Lrg.SmokeVeil.new();
veil.add([0, 1, 0], 1.0, 60.0, 0.0);
check(veil.get_depth([-9, 1, 0], [9, 1, 0]) > 3, 'one sees through it');
check(veil.get_reach([-9, 1, 0], [1, 0, 0], 50) < 11, 'one sees too far');
globalThis.fight_done = true;
