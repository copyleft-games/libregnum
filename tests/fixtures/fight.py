# fight.py - run by tests/test-scripting-fight.c; shown in docs/modules/fight/scripting.org
import gi
gi.require_version("Libregnum", "1")
from gi.repository import Libregnum as Lrg

STEP = 1.0 / 60.0

world = Lrg.World3D.new()
world.ensure_physics()
level = Lrg.Level.load_world3d(level_path, world)

# -- tell one of them where the other is, and see what comes of it
red = world.find_by_name("Red").get_component(Lrg.FighterComponent.__gtype__)
did = set()
red.connect("notify::does", lambda who, what: did.add(who.props.does))
red.tell([18.0, 0.0, 0.0])
for _ in range(120):
    world.step(STEP)
assert Lrg.FighterDoes.WATCH in did and red.get_view().sees

# -- footprints of a game's own, and whoever follows them
trail = Lrg.Trail.new()
for i in range(20):
    assert trail.add(Lrg.trail_print_init(7, 3, [0.7 * i, 0.0, 0.0], 0.0)) == i + 1
seen, last = trail.find([0.0, 0.0, 0.0], 6.0, 0.0, None)
assert seen and last.number == 9       # 5.6 m off: what is farther he does not see

fight_done = True
