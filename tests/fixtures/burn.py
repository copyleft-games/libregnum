# burn.py - run by tests/test-scripting-burn.c; shown in docs/modules/flame/scripting.org
import gi
gi.require_version("Libregnum", "1")
from gi.repository import Libregnum as Lrg

STEP = 1.0 / 60.0

world = Lrg.World3D.new()
world.ensure_physics()
level = Lrg.Level.load_world3d(level_path, world)

# -- wait until the hay burns
hay = world.find_by_name("Hay").get_component(Lrg.FlameComponent.__gtype__)
seconds = []
hay.connect("caught", lambda who: seconds.append(world.get_fixed_time()))
assert hay.get_phase() == Lrg.BurnPhase.COLD
for _ in range(60 * 60):
    world.step(STEP)
    if seconds:
        break
watts, flux, air, burnt = hay.get_heat()
assert hay.get_phase() == Lrg.BurnPhase.BURNING and flux > 5000.0

# -- and put it out
hay.put_out()
assert hay.get_phase() == Lrg.BurnPhase.COLD

# -- without a level: how long oak holds out beside a fire of a megawatt
oak = Lrg.SubstanceLibrary.get_default().get("oak")
burns, door = Lrg.BurnSpec.init(oak, 400e3, 0.0)
near = door.get_ignition_time(Lrg.burn_get_flux(1e6, 1.0))
far = door.get_ignition_time(Lrg.burn_get_flux(1e6, 1.4))
assert burns and near < far

# -- air without oxygen
air = Lrg.OpenAir.new()
air.take([0.0, 1.0, 0.0], 0.5, 2.0, 0.0)
assert air.get_share([0.0, 1.0, 0.0]) < 0.2 and air.get_share([9.0, 1.0, 0.0]) > 0.99

burn_done = True
