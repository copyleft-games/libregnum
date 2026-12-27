# Air: sound, wind, gas, smoke, shots, liquids (0.36)

One component, `air3d`, switches the air of a 3D level on; everything else works on the grid it makes. Reference: `docs/modules/air/index.org`; from zero: `docs/modules/air/start.org`.

## Give a level air

```bash
lrgeditorctl air info                    # rooms, openings, what is wrong; works without air too
lrgeditorctl air breathe medium          # air3d around the level, materials from names; one undo step
lrgeditorctl air materials -o json       # said_by "nothing" counts as plaster: say what it is
lrgeditorctl air material carpet --node "House/Rug"
lrgeditorctl air create air-gun location=[2,1.5,1]     # kinds: air items
lrgeditorctl air preset "Bathroom fan" --node "Exhaust Vent"
lrgeditorctl air bake levels/house.rair level=1 --wait
```

## Rules

- Units are SI: metres, pascal, kelvin, kg; `rate` of `air-source3d` is g/s, of `liquid-source3d` m3/s. Rotations in level files are radians.
- Guns and vents work along the node's **-Z**.
- One `air3d` a level. Its entity stands in the middle of the **bottom** of its box; `liquid3d` and `air-sound3d` have theirs in the middle.
- An audio source goes through the air only with an `air-level` (dB at 1 m: speech 60 to 70 of level, 80 at its peaks; a pistol 157).
- `ears: binaural` and `head: ku100` on `air3d` are for headphones: above, below and behind (0.41). `air heads` lists the measured heads; `air sounds forward=[0,0,-1]` says on which side and how high each source is heard. What the player set (speakers, mono) outranks it. More in `engine.md`, "Ears".
- Hard rooms ring: a finding `bare` means carpet, curtains or furniture are missing, not that a number is wrong. Never change the physics to make a level sound better; change what is in it.
- A pane breaks only when it parts two airs: `not-closed` means there is a gap beside it.
- Things count for the air at rest: free bodies are no walls. Doors on a joint are.
- `play start` can be heard. Do not start it unasked.
- Multiplayer: the host decides shots, blasts, panes, valves and weather (`LrgAirNet`); guests work out sound and look themselves. `docs/modules/air/multiplayer.org`.
- Figures of the physics are in `docs/modules/air/physics.org`, made by `make physics`; never type one by hand.
