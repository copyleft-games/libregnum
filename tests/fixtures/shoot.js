// shoot.js - run by tests/test-scripting-shoot.c; shown in docs/modules/firearm/scripting.org
const { Libregnum: Lrg } = imports.gi;

const STEP = 1 / 60;

function check(what, words) {
    if (!what)
        throw new Error(words);
}

const world = Lrg.World3D.new();
world.ensure_physics();
const level = Lrg.Level.load_world3d(globalThis.level_path, world);

// -- follow a bullet
const gun = world.find_by_name('Pistol').get_component(Lrg.FirearmComponent.$gtype);
world.step(STEP);
gun.trigger = true;
let lowest = 9;
let seen = 0;
for (let i = 0; i < 20; i++) {
    world.step(STEP);
    const [flies, bullet] = gun.get_flying(0);
    if (flies) {
        lowest = Math.min(lowest, bullet.position[1]);
        seen++;
    }
}
check(seen > 5, `seen ${seen} times`);
check(lowest < 1.5 && lowest > 1.2, `down to ${lowest} m`);

// -- a gun of one's own
const own = Lrg.Firearm.new_from_data('name: Long one\ncartridge: 45-acp\naction: {kind: recoil}\nbarrel: {length: 0.4}\n', -1, null);
check(own.get_name() === 'Long one', own.get_name());
check(Math.abs(own.get_barrel().length - 0.4) < 1e-6, `${own.get_barrel().length} m`);

// -- how far water lets them
const steel = Lrg.SubstanceLibrary.get_default().get('hardened-armour-steel');
check(steel.ask('hardness', NaN, NaN, NaN) > 4e9, 'hard');
const depth = (name, speed) => {
    const [got] = Lrg.Projectile.find(name).make_load(speed).go_through_liquid(null, 1000, 5, 0.02);
    return got;
};
check(depth('50-ball-660', 850) > 1.5 * depth('5-56-fmj-55', 960), 'heavy ones go on');
globalThis.shoot_done = true;
