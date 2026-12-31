# walk.py - run by tests/test-scripting-walk.c; shown in docs/modules/foot/scripting.org
import gi
gi.require_version("Libregnum", "1")
from gi.repository import Libregnum as Lrg

STEP = 1.0 / 60.0

world = Lrg.World3D.new()
world.ensure_physics()
level = Lrg.Level.load_world3d(level_path, world)
sam = world.find_by_name("Sam")

# -- walk as fast as the ground and the breath allow
walker = sam.get_component(Lrg.WalkerComponent.__gtype__)
steps = []
walker.connect("stepped", lambda who, side: steps.append(who.get_step()[1].ground))


def walk(wanted, seconds):
    x, y, z = sam.get_position()
    for _ in range(round(seconds / STEP)):
        x += walker.get_speed(wanted) * STEP
        sam.set_position_xyz(x, y, z)
        world.step(STEP)
    return x


assert walk(1.3, 6.0) > 2.0
assert Lrg.FootstepGround.MUD in steps and Lrg.FootstepGround.STONE in steps

# -- each foot by itself, and what is on its sole
stride = walker.get_stride()
found, foot = stride.get_foot(0)
assert found and foot.load >= 0.0
found, sole = stride.get_sole(0)
assert found and 0.0 < sole.mud < 1.0
assert walker.get_n_marks() > 3

# -- how tired somebody is
now = walker.get_effort().read()
assert now.power > 200.0 and 0.0 < now.reserve <= 1.0

# -- without a level: which shoe holds in snow
snow = Lrg.GroundSoil.init(Lrg.GroundSoilKind.SNOW)
boot = Lrg.Footwear.new(Lrg.FootwearSpec.init(Lrg.FootwearKind.BOOT))
snowshoe = Lrg.Footwear.new(Lrg.FootwearSpec.init(Lrg.FootwearKind.SNOWSHOE))
assert snowshoe.sink(None, snow, 800.0) < 0.6 * boot.sink(None, snow, 800.0)

# -- the sound of one step
step = Lrg.Footstep.init(Lrg.FootstepGround.GRAVEL)
samples = step.synthesize(48000)
assert 40.0 < Lrg.footstep_get_level(samples, 48000) < 80.0
walk_done = True
