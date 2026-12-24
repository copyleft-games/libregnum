# Making assets (studio tools)

Models, fur, pictures, films, textures, skies, sprites and pixel art through a running editor, windowed or headless. Full reference: `docs/editor/studio-tools.org`; parameters: "Studio methods" in `docs/editor/ipc-protocol.org`. MCP tools have the same names with `_` (`mesh_build`).

## Rules

- **Jobs.** `mesh build`, `groom apply`, `render still`, `render sequence`, `texture bake`, `backdrop bake`, `sprite bake`, `pixel cleanup` and `generate start` answer at once with a job. In a shell add `--wait`: it prints the result, exit 1 on failure. Over MCP call `job_status` until `state` is not `running`; `done` means `result` is there.
- **One render at a time.** A second one is refused with the number of the first. Cancel only renders you started.
- **Look at what you made** before you say it is right: open the PNG, or `pixel get` for pixel art. Shapes that parse can still look wrong.
- `output` is project-relative or absolute, its folder is made, and an existing file is replaced. Ask before you write over something you did not make. `pixel new` and `generate start` never replace.
- Errors name the parameter and what it takes: read them instead of guessing again.

## A model from a shape file

```bash
cat > shapes/duck.yaml <<'YAML'
version: 1
shape:
  type: union
  smooth: 0.25                 # blends the parts
  color: [0.95, 0.8, 0.2]
  children:
    - { type: ellipsoid, radii: [0.6, 0.5, 0.9] }
    - { type: sphere, radius: 0.42, location: [0, 0.85, 0.6] }
    - { type: ellipsoid, radii: [0.18, 0.07, 0.25], location: [0, 0.8, 1.05], color: [0.95, 0.45, 0.1] }
YAML
lrgeditorctl mesh build shapes/duck.yaml models/duck.glb resolution=64 --wait    # draft; 128 and more to keep
lrgeditorctl create node Duck --kind mesh-asset
lrgeditorctl set node Duck 'visual={"kind":"mesh-asset","asset":"models/duck.glb"}'
```

- Types and parameters: `docs/modules/modelling/sdf-shape.org`. `rotation` is in radians. The front of a character is +Z.
- Turned, extruded and swept parts: `mesh profile lathe|extrude|sweep OUT points=[[x,y],[x,y,true]..]` (`true` = curve). In a lathe x is the radius.
- `smooth=`, `subdivide=`, `unwrap=true`, `color=`, `texture=PRESET`, `material=FILE.rmat` work on both.
- Cut, join, even out: `mesh boolean A.glb B.glb OUT.glb operation=subtract --wait` (closed meshes; keeps uvs and thin parts), `mesh remesh IN OUT size=0.02 --wait`.
- Sculpt a node: `sculpt refine 0.02 --node Head`, then `sculpt stroke brush=clay radius=0.1 view=front symmetry=x 'points=[[0.1,0.1],[0.2,0.1]]' --node Head`; look with `screenshot`, take back with `undo`. `by=[x,y,z]` drags with `grab` and `snake-hook`. Without a level: `mesh sculpt IN OUT 'strokes=[..]' --wait`. Units are those of the mesh. Brushes: `docs/modules/modelling/sculpt.org`.
- Bones: `mesh rig IN OUT.glb skeleton=biped --wait`. A texture: `mesh paint`. Normal maps from a fine model: `mesh bake LOW HIGH DIR --wait`.
- Fur, hair, feathers: `groom apply coat.rgroom OUT.glb --node Duck --wait` (`detail=card` for games, `full` for stills). Files: `docs/modules/groom/index.org`.

## A picture or a film of the level

```bash
lrgeditorctl render still shots/a.png camera=Camera width=480 height=270 samples=16 --wait     # is the framing right?
lrgeditorctl render still shots/a.png camera=Camera width=1920 height=1080 samples=256 --wait  # then the real one
lrgeditorctl render sequence seq/intro.rseq intro.mp4 motion_samples=8 --wait                  # windowed editor, ffmpeg
lrgeditorctl render sequence seq/intro.rseq frames path_traced=64 resume=true --wait           # headless
```

- Always make a small draft first. Time grows with pixels times samples; four times the samples halve the noise.
- The level as it is in the editor is rendered, saved or not. Scripts do not run.
- `position=`, `target=`, `fov=` instead of a camera; `f_number=2.8 focus_distance=3` for depth of field; `exposure=` in stops.

## Textures, skies, sprites of 3D models

```bash
lrgeditorctl texture presets
lrgeditorctl texture bake stone textures name=wall size=1024 --wait           # maps + wall.rmat
lrgeditorctl backdrop bake sky/noon.hdr sky=cloudy scenery=meadow preview=/tmp/sky.png --wait
lrgeditorctl sprite bake models/hero.glb sprites/hero.rsprite directions=8 frame_width=48 frame_height=48 palette=studio32 --wait
```

## Pixel art

```bash
lrgeditorctl pixel new art/heart.aseprite 9 8 palette=studio32
lrgeditorctl pixel draw rows 'at=[1,1]' 'legend={"r":"#e03048","w":"#ffd0d8"}' 'rows=[".rr.rr.","rwrrrrr","rrrrrrr",".rrrrr.","..rrr..","...r..."]'
lrgeditorctl pixel fix outline color='#401020'
lrgeditorctl pixel get                                # read it back as text and check
lrgeditorctl pixel save
```

- `rows` is the quickest way to draw: one character per pixel, `.` leaves the pixel, `_` clears it. Give every row the same length. Several operations in `ops=[..]` are one undo step, and none happens when one is wrong.
- Keep to few colours: 3 to 5 per material, dark to light, with shadows shifted towards blue. `pixel palette ramp color=.. colors=5` adds such a ramp.
- Leave one free pixel around the shape for the outline.
- Animate: `pixel frame duplicate`, change the copy (`pixel transform move`, `pixel draw`), `pixel frame set duration=120`, `pixel tag add walk from=0 to=3`. Then `pixel export sprites/x.rsprite`: a clip per tag.
- `pixel layer add name=Hat` for parts that move on their own. Check `layer` and `frame` in the reply: drawing goes to the active ones.
- Look at a large copy: `pixel export /tmp/x.png scale=16`.
- Files without opening them: `pixel convert hero.aseprite hero.rsprite`, `pixel convert sheet.png walk.aseprite frame_size=32,32`.
- The picture of a `.rsprite` (`pixel export`, `pixel convert`, `sprite bake`) is `image` in the reply: `NAME.png`, or `NAME-sheet.png` when another picture has that name.
- Pictures from an image model that only look like pixel art: `pixel cleanup in.png out.aseprite colors=16 --wait`.
- `pixel undo` undoes in the picture; `undo` in the level.

## Generation

`generate status` first. When it is off, tell the user how to turn it on (Preferences > Server > Asset generator) and offer to draw or model the asset with the tools above; do not edit their `editor.yaml`. The prompt and reference pictures are sent to the service they chose. Results come with a `.provenance.yaml`: keep it beside the file.
