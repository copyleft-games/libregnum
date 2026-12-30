// vehicle.js - run by tests/test-scripting-vehicle.c; shown in docs/modules/automotive/scripting.org
const { Libregnum: Lrg } = imports.gi;

const STEP = 1 / 60;

function check(what, words) {
    if (!what)
        throw new Error(words);
}

function run(world, seconds) {
    for (let i = 0; i < Math.round(seconds / STEP); i++)
        world.step(STEP);
}

const world = Lrg.World3D.new();
world.ensure_physics();
const level = Lrg.Level.load_world3d(globalThis.level_path, world);
run(world, 1);

// -- drive, turn, and look at the dials
const car = world.find_by_name('Car').get_component(Lrg.MotorVehicleComponent.$gtype);
car.throttle = 0.5;
run(world, 4);
check(car.speed > 5, `only ${car.speed} m/s`);
car.steer = 0.3;
run(world, 1);
check(Math.abs(car.wheel_angle) > 10, `the wheel is at ${car.wheel_angle}`);

// -- the engine off: it rolls on, and slows down
car.steer = 0;
car.throttle = 0;
car.ignition = false;
const before = car.speed;
run(world, 3);
check(car.rpm < 3000 && car.speed < before, `${car.speed} m/s after ${before}`);

// -- ground that is poured, dug and put back
const soil = Lrg.GroundSoil.init(Lrg.GroundSoilKind.SAND);
const ground = Lrg.Ground.new(0.05);
const [found, sand] = ground.add_soil(soil);
ground.pour(0, 0, 1, sand, 500);
check(found && ground.get_height(0, 0) > 0.03, `${ground.get_height(0, 0)} m of sand`);
ground.reset(0, 0, 3, 3);
check(Math.abs(ground.get_height(0, 0)) < 1e-6, 'it is still there');
globalThis.vehicle_done = true;
