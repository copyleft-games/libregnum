// life.js - run by tests/test-scripting-life.c; shown in docs/modules/life/scripting.org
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
run(world, 1);

// -- a deer that is thirsty goes to the pond
const life = Lrg.LifeComponent.find(world).get_life();
const bella = life.find('Bella');
life.set_need(bella, Lrg.LifeNeed.WATER, 40);
run(world, 8);
let [found, now] = life.read(bella);
check(found && now.action === Lrg.LifeAction.DRINK, `Bella ${life.explain(bella)}`);

// -- a locked door
const door = part(world, 'Door', Lrg.DoorComponent);
let refused = 0;
door.connect('refused', () => refused++);
door.locked = true;
check(!door.open(), 'it opened');
door.locked = false;
check(door.open(), 'it stayed shut');
run(world, 2);
check(door.get_openness() > 0.9, `only ${door.get_openness()} open`);

// -- one of them dies, and says of what
let cause = null;
part(world, 'Fern', Lrg.CreatureComponent).connect('died', (_deer, why) => { cause = why; });
check(!life.hurt(life.find('Fern'), 1, 'shot', 0, null), 'Fern lives');
run(world, 0.1);
check(cause === 'shot', `died of ${cause}`);
globalThis.life_done = true;
