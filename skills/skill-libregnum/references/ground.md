# Ground that gives (0.47)

`ground3d` is a field of soil that wheels, blades and charges change; `ground-patch3d` is a bed of another soil in it. Reference: `docs/modules/ground/index.org`; the editor: `docs/editor/ground.org`.

## Make and shape it

```bash
lrgeditorctl ground items                                      # kinds to add
lrgeditorctl ground create ground-yard                         # with beds of sand, mud and gravel
lrgeditorctl ground create ground-bed-snow 'location=[12,0,4]'
lrgeditorctl ground stroke dig '[[-6,3],[-1,4]]' radius=1.2 depth=0.2
lrgeditorctl ground stroke pour '[[5,-5]]' radius=0.8 strength=1 depth=1 soil=sand
lrgeditorctl ground problems                                   # what will not work
```

In a level file:

```yaml
- name: Field
  components:
    - {type: ground3d, props: {size-x: 40, size-z: 40, soil: loam, depth: 0.5, cell: 0.1}}
  children:
    - name: Mud
      transform: {location: [6, 0, 0]}
      components:
        - {type: ground-patch3d, props: {soil: mud, depth: 0.3, size-x: 8, size-z: 8, blend: 1.5}}
```

## Look into it, and try

```bash
lrgeditorctl ground probe '[0,0]'                              # layers, Pa it bears, how far a foot and a wheel sink
lrgeditorctl ground try '[2,2]' charge=2 buried=0.4            # crater: size and volume
lrgeditorctl ground try '[-4,3]' 'to=[4,3]' load=400 passes=3  # rut
lrgeditorctl ground drop                                       # the level never changed
```

## Rules

- Save the level before the first stroke: what is shaped is a `.rground` file beside it, named by `shaped` of `ground3d`, and written when the level is saved. Never write or edit that file by hand; it has a checksum.
- Modes: `raise pour dig flatten smooth paint restore`. A stroke is one undo step. `depth` is what one dab does at full strength; dabs overlap, so a line digs several times that.
- What is shaped is the nature of the ground: a reset in the game goes back to it.
- One `ground3d` in a level. Soils: `sand gravel loam clay mud snow`. A bed is let into the ground and does not raise it.
- A finer `cell` costs memory with its square. After shaping it cannot be changed: `ground clear` first.
- With `terrain` it follows the terrain node of that name, which must not be turned.
- `ground try` adds up until `ground drop` or a stroke.
