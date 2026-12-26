# substance.py - run by tests/test-scripting-substance.c; shown in
# docs/modules/substance/extend.org
import gi
gi.require_version("Libregnum", "1")
from gi.repository import Libregnum as Lrg

calls = []


def hold_magnet(what, *data):
    """A fastening of this game: it holds iron, and nothing else."""
    calls.append("magnet")
    hold = Lrg.FasteningHold.new()
    if what.far.ask_or("density", 0.0) > 7000.0:
        hold.pull = what.fastening.get_number("force", 50.0)
        hold.shear = 0.2 * hold.pull
    hold.set_ways("lets go", "slides off")
    return hold


Lrg.Fastening.register_law("magnet", hold_magnet)

iron = Lrg.Stuff.new()
iron.set_number("density", 7870.0)
wood = Lrg.Stuff.new()
wood.set_number("density", 420.0)

magnet = Lrg.Fastening.new_from_data("type: fastening\nlaw: magnet\nforce: 80\n", -1, None)
on_iron = Lrg.Fastened.new(magnet, wood, 0.01, iron, 0.01)
on_wood = Lrg.Fastened.new(magnet, wood, 0.01, wood, 0.01)
assert on_iron.get_strength(True) == 80.0
assert on_wood.get_strength(True) == 0.0
assert on_iron.load([0.0, 0.0, 100.0], [0.0, 0.0, 0.0], 0.1) == 1
assert on_iron.get_way() == "lets go"


def grow(what, *data):
    """Something that grows in the warm, a share of what is left each second."""
    calls.append("grow")
    if what.temperature < 290.0:
        return 0.0
    return min(what.change.get_number(what.step, "speed", 0.01) * what.seconds, 1.0)


Lrg.Change.register_law("growing", grow)

rule = Lrg.Change.new_from_data("""
type: change
phases:
  seed: { density: 700 }
  tree: { density: 500, becomes: oak }
steps:
  - { from: seed, to: tree, law: growing, speed: 0.05 }
""", -1)
plant = Lrg.Changing.new(rule, Lrg.ChangingShape.BALL, 0.1, 1)
around = Lrg.ChangeAround()
around.init()
plant.step(around, 100.0)
assert plant.get_share("tree", -1.0) > 0.9
assert plant.get_name(-1.0) == "oak"
assert "magnet" in calls and "grow" in calls
substance_done = True

# the switches, for the game, and a list of layers with all that follows from it
parts = Lrg.SubstanceParts.get_default()
assert not Lrg.Substance.part_is_on(None, "joints")
assert parts.set_text("joints: { strap-stretch: 0.9 }")
assert Lrg.Substance.part_is_on(None, "joints") and not Lrg.Substance.part_is_on(None, "change")
door = Lrg.Stuff.find("oak 4 mm, mineral-wool 32 mm, oak 4 mm")
assert 100.0 < door.ask("density") < 250.0

sand = Lrg.Heap.new(Lrg.Stuff.find("sand"), 41, 41, 0.05)
sand.pour(0.0, 0.0, 0.1, 200.0)
while sand.step(0.1):
    pass
assert 0.3 < sand.get_height(0.0, 0.0) < 0.5
assert sand.press(0.0, 0.0, 0.1, 0.1, 0.0, 3000.0) > 0.0
parts.set_text("")
substance_done = "all"


# the test bench: a game checks its own materials (docs/modules/substance/bench.org)
bench = Lrg.SubstanceBench.new()
bench.set("thickness", "20 mm")
bench.set("load", "80 kg")
shelf = Lrg.SubstanceLibrary.get_default().get("oak")
bent = bench.run("bend", shelf)
assert bent.get_held(), bent.get_sentence()
assert bent.get_number("holds") > 200.0


def swim(bench, piece, result, *data):
    """A test of this game: is it lighter than water?"""
    share = piece.get(Lrg.substance_property_find("density")) / 1000.0
    result.add_number("deep", min(share, 1.0), None, "the part of it that is under water")
    result.set_sentence("It swims." if share < 1.0 else "It sinks.", share < 1.0)
    return True


Lrg.SubstanceTest.register("swim", "Swim", "A piece is laid on water.", swim)
assert bench.run("swim", shelf).get_sentence() == "It swims."
assert "It swims." in bench.report(shelf)
Lrg.SubstanceTest.unregister("swim")
substance_done = "bench"


# an iron hammer drives a nail, one of ice breaks on it (docs/modules/substance/striking.org)
went = {}
for name in ("cast-iron", "ice"):
    nail = Lrg.Driven.new(Lrg.Stuff.find("nail-wire"), 0.0031, 0.08)
    nail.add_layer(Lrg.Stuff.find("pine"), 0.1, False)
    nail.set_depth(0.02)
    hammer = Lrg.Striker.init(Lrg.StrikerForm.LUMP, None, None, 0.04, 0.1, 0.8)
    hammer.set_substance(Lrg.SubstanceLibrary.get_default().get(name))
    blow = nail.strike(hammer, 5.0, 0.0, 0.0)
    went[name] = (nail.get_depth() - 0.02, blow.is_broken(0))
assert went["cast-iron"][0] > 0.005 and not went["cast-iron"][1], went
assert went["ice"][0] < 0.001 and went["ice"][1], went
came, motion, first, second, pieces, heat = blow.get_energy()
assert abs(came - motion - first - second - pieces - heat) < 1e-6
substance_done = "blows"
