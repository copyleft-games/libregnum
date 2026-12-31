# shoot.py - run by tests/test-scripting-shoot.c; shown in docs/modules/firearm/scripting.org
import gi
gi.require_version("Libregnum", "1")
from gi.repository import Libregnum as Lrg

STEP = 1.0 / 60.0

world = Lrg.World3D.new()
world.ensure_physics()
level = Lrg.Level.load_world3d(level_path, world)
pistol = world.find_by_name("Pistol")

# -- empty a magazine
gun = pistol.get_component(Lrg.FirearmComponent.__gtype__)
speeds = []
gun.connect("fired", lambda who, speed, time: speeds.append(speed))


def wait(seconds):
    for _ in range(round(seconds / STEP)):
        world.step(STEP)


wait(0.1)
assert gun.props.rounds == 7
for _ in range(3):
    gun.set_trigger(True)
    wait(0.15)
    gun.set_trigger(False)
    wait(0.25)
assert len(speeds) == 3 and all(240.0 < speed < 275.0 for speed in speeds)
assert gun.props.rounds == 4 and gun.props.jam == Lrg.ActionJam.NONE

# -- how hot and how dirty it is
heat = gun.get_heat()
dirt = gun.get_dirt()
assert heat.kelvin[0] > 293.2 and dirt.carbon > 0.0

# -- sand in it
dirt.sand = 0.004
gun.set_dirt(dirt)
jams = []
gun.connect("jammed", lambda who, jam: jams.append(jam))
gun.props.hands = False
for _ in range(4):
    gun.set_trigger(True)
    wait(0.15)
    gun.set_trigger(False)
    wait(0.25)
assert len(jams) > 0 and gun.props.rounds > 0

# -- without a level: what a longer barrel gives
nine = Lrg.Cartridge.new(Lrg.CartridgeSpec.init(getattr(Lrg.CartridgeKind, "9X19")))
speeds = []
for length in (0.10, 0.25):
    speeds.append(Lrg.interior_fire(nine, Lrg.InteriorSetup.init(length)).speed)
assert speeds[1] > speeds[0] + 30.0
assert "pistol-1911" in Lrg.Firearm.list()

# -- two bullets in gelatine
block = Lrg.Gelatin.new(0.15, 0.15, 0.6)
depths = []
for name, speed in (("45-fmj-230", 255.0), ("45-jhp-230", 265.0)):
    bullet = Lrg.Projectile.find(name).make_load(speed)
    track, *rest = block.shoot(None, [0, 0, 0.3], [0, 0, -1], 0.0, bullet, 0.02)
    found, what = block.get_track(track)
    depths.append(what.depth)
assert depths[0] > depths[1] + 0.05 and block.get_n_tracks() == 2
shoot_done = True
