# air.py - run by tests/test-scripting-air.c; shown in docs/modules/air/scripting.org
import gi
gi.require_version("Libregnum", "1")
from gi.repository import GLib, Libregnum as Lrg

STEP = 1.0 / 60.0


def load(path):
    world = Lrg.World3D.new()
    Lrg.Level.load_world3d(path, world)
    air = Lrg.AirComponent.find(world)
    air.props.smoke = False
    air.props.sound = False                 # a test is not heard; a game leaves this out
    assert air.prepare()
    return world, air


def part(world, name, kind):
    return world.find_by_name(name).get_component(kind.__gtype__)


def run(world, seconds):
    for _ in range(round(seconds / STEP)):
        world.fixed_update(STEP)


world, air = load(level_path)
flow = air.get_flow_component().get_flow()
gas = flow.get_gas()

# -- what the air is like somewhere
found, here = flow.sample([2.0, 1.2, 2.0])
assert found and not here.outside
assert abs(here.temperature - 293.15) < 2.0
assert 0.2 < here.get_fraction(Lrg.AirSpecies.OXYGEN) < 0.21

# -- a fan that is switched on, a bottle that is opened
part(world, "Vent", Lrg.AirVentComponent).props.running = True
bottle = part(world, "Bottle", Lrg.AirTankComponent)
bottle.props.open = True
run(world, 2.0)
rate, inside = bottle.get_content()
assert rate > 0.0 and inside.pressure < 5.0e6
found, after = flow.sample([2.0, 1.2, 2.0])
assert after.get_fraction(Lrg.AirSpecies.CARBON_DIOXIDE) > 2.0 * here.get_fraction(Lrg.AirSpecies.CARBON_DIOXIDE)

# -- a gun, and what it does to the window behind the door
shots = []
gun = part(world, "Gun", Lrg.AirGunComponent)
gun.connect("shot", lambda gun, number, time: shots.append((number, time)))
broken = []
window = part(world, "Window", Lrg.AirPaneComponent)
window.connect("broke", lambda pane, pressure: broken.append(pressure))
assert gun.fire(3, 0.2)
run(world, 1.0)
assert [n for n, _ in shots] == [0, 1, 2]
assert abs(shots[2][1] - shots[0][1] - 0.4) < 1e-6
assert broken == [0.0] and window.props.broken

# -- weather
air.props.wind_speed = 20.0
air.props.wind_heading = 0.0
run(world, 2.0)
state = flow.ref_state()
wind = state.get_velocity([-2.0, 4.0, 2.0])
assert wind[0] > 5.0, wind

# -- a slice through it, and what the level is made of
floor = Lrg.AirSlice.new(state, Lrg.AirQuantity.WIND, Lrg.AirSpecies.OXYGEN, [0, 0, 0], [8.2, 2.5, 4], 1, 1.2, 0.25)
width, height = floor.get_size()
speeds = [floor.get_value(x, y) for y in range(height) for x in range(width)]
assert (width, height) == (33, 16) and any(ok and v > 0.05 for ok, v in speeds)
report = Lrg.AirReport.new(world, None)
materials = {report.get_guess(i).name: report.get_guess(i).material for i in range(report.get_n_guesses())}
assert materials["Brick wall N"] == "brick" and materials["Carpet"] == "carpet"
texts = [report.get_finding(i).text for i in range(report.get_n_findings())]
assert not any("inside" in t for t in texts), texts

# -- saved and loaded
save = Lrg.SaveContext.new_for_save()
assert air.save(save)
text = save.to_string()
world2, air2 = load(level_path)
assert air2.load(Lrg.SaveContext.new_for_load(text))
assert part(world2, "Window", Lrg.AirPaneComponent).props.broken
assert part(world2, "Gun", Lrg.AirGunComponent).props.rounds == gun.props.rounds

# -- the same level on another machine
world3, _ = load(level_path)
host = Lrg.AirNet.new(world, True)
guest = Lrg.AirNet.new(world3, False)
assert guest.apply(host.make_state(True))
assert part(world3, "Window", Lrg.AirPaneComponent).props.broken
heard = []
part(world3, "Gun", Lrg.AirGunComponent).connect("shot", lambda gun, number, time: heard.append(number))
host.take_events()
gun.fire(1, 0.0)
for _ in range(30):
    world.fixed_update(STEP)
    message = host.take_events()
    if message is not None:
        guest.apply(message)
    world3.fixed_update(STEP)
assert heard == [3]
try:
    guest.apply(GLib.Bytes.new(b"nonsense"))
    raise SystemExit("nonsense was taken for a message")
except GLib.Error:
    pass

# -- a material and a way for sound
felt = Lrg.AirMaterial.new("felt")
felt.set_absorption([0.1, 0.2, 0.4, 0.6, 0.8, 0.9, 0.9, 0.9])
assert abs(felt.get_absorption(4) - 0.8) < 1e-6
paths = Lrg.AirPaths.new(flow.get_grid().ref_snapshot())
paths.set_listener([7.0, 1.6, 0.5], 50.0)
found, way = paths.find([1.0, 1.0, 0.5])
assert found and way.n_bends >= 1 and 6.0 < way.length < 7.0
air_done = True
