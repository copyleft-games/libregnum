# life.py - run by tests/test-scripting-life.c; shown in docs/modules/life/scripting.org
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
run(world, 1.0)

# -- all of them, and how it is with one
whole = Lrg.LifeComponent.find(world)
life = whole.get_life()
assert life.count(None) == 3 and life.count("deer") == 2
bella = life.find("Bella")
found, now = life.read(bella)
assert found and now.alive and now.species == "deer" and 0.0 <= now.health <= 1.0
assert life.explain(bella)                     # "stands about, for nothing is urgent"

# -- told, and not asked: somebody does something else
did = []
part(world, "Bella", Lrg.CreatureComponent).connect("action-changed", lambda deer, action: did.append(action))

# -- a shot that all of them hear
life.make_noise("shot", 0, [-160.0, 1.0, -130.0], 160.0)
run(world, 2.0)
found, now = life.read(bella)
assert now.action == Lrg.LifeAction.FLEE and Lrg.LifeAction.FLEE in did
assert now.velocity[0] > 1.0                   # away from it

# -- a day for somebody: at nine Tom sells, at four in the morning he bakes
tom = life.find("Tom")
run(world, 10.0)
assert life.read(tom)[1].task == "sell"
clock = whole.get_clock()
clock.skip(19.0 * 3600.0)
run(world, 30.0)
found, now = life.read(tom)
assert now.task == "bake" and now.busy
assert part(world, "Oven", Lrg.PlaceComponent).get_n_users() == 1

# -- sent somewhere, as a cutscene does, and left to itself again
life.send(tom, [6.0, 0.0, 0.0], 1.4)
run(world, 15.0)
assert abs(life.read(tom)[1].position[0] - 6.0) < 1.0
life.send(tom, None, 0.0)

# -- friends and grudges
life.change_opinion(tom, bella, 0.4)
assert abs(life.get_opinion(tom, bella) - 0.4) < 0.01

# -- the wood is numbers until somebody comes
land = whole.get_ecology()
assert land.count("Wood", "deer") == 40 and not land.is_near("Wood")
assert life.count("wolf") == 0

# -- saved and loaded
save = Lrg.SaveContext.new_for_save()
assert whole.save(save)
world2 = Lrg.World3D.new()
level2 = Lrg.Level.load_world3d(level_path, world2)
again = Lrg.LifeComponent.find(world2)
assert again.load(Lrg.SaveContext.new_for_load(save.to_string()))
run(world2, 0.1)
assert abs(again.get_clock().get_hours() - clock.get_hours()) < 0.01
life_done = True
