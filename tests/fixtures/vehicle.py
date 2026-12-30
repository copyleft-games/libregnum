# vehicle.py - run by tests/test-scripting-vehicle.c; shown in docs/modules/automotive/scripting.org
import gi
gi.require_version("Libregnum", "1")
from gi.repository import Libregnum as Lrg

STEP = 1.0 / 60.0


def run(world, seconds):
    for _ in range(round(seconds / STEP)):
        world.step(STEP)


world = Lrg.World3D.new()
world.ensure_physics()
level = Lrg.Level.load_world3d(level_path, world)
run(world, 1.0)

# -- pedals and dials
car = world.find_by_name("Car").get_component(Lrg.MotorVehicleComponent.__gtype__)
full = car.props.fuel
car.props.throttle = 0.6
run(world, 6.0)
assert car.props.speed > 8.0 and car.props.gear >= 1 and car.props.rpm > 1000.0
assert car.props.fuel < full                   # "standard" burns fuel

# -- every wheel by itself
vehicle = car.get_vehicle()
found, wheel = vehicle.get_wheel(0, 0)
assert found and 1500.0 < wheel.load < 6000.0

# -- and stop
car.props.throttle = 0.0
car.props.brake = 1.0
run(world, 5.0)
assert abs(car.props.speed) < 0.1

# -- ground: 5 cm columns of loam over a firm floor at 0
soil = Lrg.GroundSoil.init(Lrg.GroundSoilKind.LOAM)
ground = Lrg.Ground.new(0.05)
found, loam = ground.add_soil(soil)
ground.pour(0.0, 0.0, 1.0, loam, 800.0)
top = ground.get_height(0.0, 0.0)
assert top > 0.05

# -- a hole: what is taken out is known, and nothing gets lost
taken, by_soil = ground.dig(0.0, 0.0, 0.3, 0.0)
assert taken > 5.0 and ground.get_height(0.0, 0.0) < top
assert ground.balances()

# -- how large a crater 5 kg of TNT would leave
found, crater = soil.expect_crater(5.0, 0.0)
assert found and 0.3 < crater.radius < 2.0
vehicle_done = True
