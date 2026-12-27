# electric.py - run by tests/test-scripting-electric.c; shown in docs/modules/electric/scripting.org
import gi
gi.require_version("Libregnum", "1")
from gi.repository import GLib, Libregnum as Lrg

STEP = 1.0 / 60.0


def part(world, name, kind):
    return world.find_by_name(name).get_component(kind.__gtype__)


def run(world, seconds):
    for _ in range(round(seconds / STEP)):
        world.step(STEP)


world = Lrg.World3D.new()
level = Lrg.Level.load_world3d(level_path, world)
run(world, 2.0)

# -- what a part is doing
lamp = part(world, "Hall Lamp", Lrg.ElectricPartComponent)
found, now = lamp.read()
assert found and abs(now.watts - 75.0) < 2.0 and abs(now.volts - 230.0) < 5.0

# -- a switch, and all of the house at once
hall = part(world, "Hall Switch", Lrg.ElectricPartComponent)
hall.set_closed(False)
run(world, 1.0)
assert lamp.read()[1].watts < 0.01
hall.set_closed(True)
electric = Lrg.ElectricComponent.find(world)
wiring = electric.get_wiring()
found, main = wiring.read(wiring.find("Box/main"))
assert found and main.closed and main.amps > 5.0

# -- the engine of the generator
engine = part(world, "Generator", Lrg.MotorComponent)
found, drive = engine.read_drive()
assert found and drive.watts < -2000.0         # it takes from the shaft what the house takes, and more

# -- told, and not asked: what opens by itself, and a cable that is cut
opened = []
part(world, "Box", Lrg.ElectricPartComponent).connect("opened", lambda box, name: opened.append(name))
harmed = []
line = part(world, "Kitchen Line", Lrg.WireComponent)
line.connect("harmed", lambda cable, harm: harmed.append(harm))
assert line.cut([4.0, 0.2, -3.8])
run(world, 0.5)
assert harmed and harmed[0] & Lrg.WiringHarm.CUT
assert part(world, "Heater", Lrg.ElectricPartComponent).read()[1].watts < 0.01
assert opened == []                            # no current goes astray in a dry kitchen

# -- the logic: what the float switch in the cellar says
water = part(world, "Float Switch", Lrg.ControlPartComponent)
changes = []
water.connect("changed", lambda eye, value: changes.append(value))
part(world, "Burst", Lrg.LiquidSourceComponent).props.rate = 0.2
run(world, 12.0)
assert water.is_on() and changes == [1.0]
assert part(world, "Pump", Lrg.ElectricPartComponent).read()[1].watts > 2000.0

# -- a circuit without a level
own = Lrg.Circuit.new()
feed, end = own.add_node(), own.add_node()
battery = own.add_source(feed, Lrg.CIRCUIT_EARTH, 12.0, 0.1, 0.0)
wire = own.add_resistor(feed, end, 1.0)
load = own.add_resistor(end, Lrg.CIRCUIT_EARTH, 4.9)
own.step(STEP)
assert abs(own.get_volts(end, Lrg.CIRCUIT_EARTH) - 12.0 * 4.9 / 6.0) < 1e-6

# -- saved and loaded
save = Lrg.SaveContext.new_for_save()
assert electric.save(save)
world2 = Lrg.World3D.new()
level2 = Lrg.Level.load_world3d(level_path, world2)
run(world2, STEP)
assert Lrg.ElectricComponent.find(world2).load(Lrg.SaveContext.new_for_load(save.to_string()))
run(world2, 0.1)
assert part(world2, "Heater", Lrg.ElectricPartComponent).read()[1].watts < 0.01
electric_done = True
