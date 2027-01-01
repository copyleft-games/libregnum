# boom.py - run by tests/test-scripting-boom.c; shown in docs/modules/explosive/scripting.org
import gi
gi.require_version("Libregnum", "1")
from gi.repository import Libregnum as Lrg

STEP = 1.0 / 60.0

world = Lrg.World3D.new()
world.ensure_physics()
level = Lrg.Level.load_world3d(level_path, world)

# -- throw it, and wait until it goes off
grenade = world.find_by_name("Grenade").get_component(Lrg.GrenadeComponent.__gtype__)
seconds = []
grenade.connect("goes-off", lambda who: seconds.append(world.get_fixed_time()))
assert grenade.throw([6.0, 4.0, 0.0])
for _ in range(120):
    world.step(STEP)
assert seconds and grenade.has_gone_off()

# -- light the well, and ask what it takes to blow it out
well = world.find_by_name("Well").get_component(Lrg.BlowoutComponent.__gtype__)
assert well.light()
jet = Lrg.blowout_get_jet(well.get_spec(), well.get_state())
fire = Lrg.snuff_fire_init(jet.watts, 0.18)
near = Lrg.snuff_get_charge(fire, 3.0, Lrg.BlastBurst.GROUND)
far = Lrg.snuff_get_charge(fire, 10.0, Lrg.BlastBurst.GROUND)
assert 20.0 < near < far

# -- how fast the pieces of a casing are
known, casing = Lrg.casing_init("hand-grenade")
assert known and 1500.0 < casing.get_speed("comp-b", 0.18) < 2500.0

boom_done = True
