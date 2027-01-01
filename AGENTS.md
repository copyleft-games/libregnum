# Libregnum Project Guide

## Project Overview

Libregnum is a GObject-based game engine library built on top of graylib (raylib GObject wrapper) and yaml-glib (YAML parsing with GObject serialization). It provides high-level game systems with a focus on data-driven design, extensibility, and modding support.

## Directory Structure

```
libregnum/
├── COPYING/LICENSE           # AGPL-3.0-or-later license
├── Makefile                  # Root build orchestration
├── config.mk                 # Build configuration
├── rules.mk                  # Build rules and helpers
├── libregnum.pc.in           # pkg-config template
├── README.org                # Build instructions
├── CLAUDE.md                 # This file (AI context)
├── ROADMAP.md                # Development history and feature planning
├── deps/
│   ├── graylib/              # GObject wrapper for raylib
│   └── yaml-glib/            # YAML parsing library
├── src/                      # 55+ modules, 310+ header files
│   ├── libregnum.h           # Master include header
│   ├── lrg-version.h.in      # Version template
│   ├── config.h.in           # Internal config template
│   ├── lrg-types.h           # Forward declarations (all types)
│   ├── lrg-enums.h/.c        # Enumerations with GType
│   ├── lrg-log.h             # Logging macros
│   │
│   │ # Core Systems
│   ├── core/                 # Engine, Registry, DataLoader, AssetManager, AssetPack
│   ├── ecs/                  # World, GameObject, Component + transform/sprite/collider/animator
│   ├── graphics/             # Window, Renderer, Camera (7 types), Drawable, GltfInfo, ModelAnimator, StaticBatch, BillboardBatch, Terrain, SkyDome, LightSet
│   ├── input/                # Keyboard, Mouse, Gamepad, InputMap/Action/Binding
│   ├── audio/                # AudioManager, SoundBank, MusicTrack, WaveData, ProceduralAudio, Hrtf (measured heads, .rhrtf, SOFA through src/audio/vendor/libmysofa), Binaural (headphones)
│   │
│   │ # Game Systems
│   ├── ui/                   # 8 widgets, 3 layouts, Theme, Canvas
│   ├── gui/                  # Immediate-mode GUI (GuiContext, DrawList, Dock, raylib backend); the editor is drawn with it
│   ├── editor/               # Level/Node authoring, LrgEditor (undo, selection), math, gizmo, settings, external editor, IPC server, actions, validation
│   │   └── ui/               # LrgEditorApp: the lrgeditor application (panels, viewport render, dialogs, play mode)
│   ├── tilemap/              # Tileset, TilemapLayer, Tilemap, TiledMap (.tmj/.tmx import)
│   ├── worldui/              # WorldWidget, SpeechBubble, Nameplate, Emote (world-space UI)
│   ├── stage/                # SlotSet, WorldAdapter interface, TiledWorld
│   ├── remote/               # FrameExport, FrameReceiver, InputInject (frames over a Unix socket)
│   ├── dialog/               # DialogNode, DialogTree, DialogRunner
│   ├── quest/                # QuestDef, QuestObjective, QuestInstance, QuestLog, QuestChain
│   ├── progression/          # ExperienceCurve, AbilityDef, Spellbook, CooldownSet, Aura(Set), Vital, Talent*
│   ├── profession/           # SkillBand, ProfessionDef, RecipeDef, GatherNodeDef, ProfessionState
│   ├── collection/           # CollectibleDef, MountDef, PetDef, Collection, CompanionBrain
│   ├── inventory/            # ItemDef, ItemStack, Inventory, Equipment
│   ├── save/                 # Saveable interface, SaveContext, SaveGame, SaveManager
│   ├── ai/                   # BehaviorTree, Blackboard, BTNode hierarchy
│   ├── pathfinding/          # NavGrid, NavCell, Path, Pathfinder (A*)
│   ├── procgen/              # ProcgenGrid, generators (BSP, caves, WFC, drunkard, noise), TileRules, Dungeon (YAML recipes)
│   ├── voxel/                # Chunks, worlds, blocks, meshers, renderer, generator, streamer, lighting, models (.vox/.qb/.rvoxel), rigs, physics, nav, destruction
│   ├── physics/              # PhysicsWorld, RigidBody, CollisionInfo, WallSet, CollisionMesh, CharacterController, DynamicsWorld
│   │
│   │ # Genre-Specific
│   ├── economy/              # Resource, ResourcePool, Producer, Consumer, Market, EconomyManager
│   ├── building/             # BuildingDef, BuildingInstance, PlacementSystem, BuildGrid, BuildingDestruction
│   ├── vehicle/              # Vehicle, VehicleController, Wheel, TrafficAgent, Road, RoadNetwork
│   ├── idle/                 # IdleCalculator, BigNumber, Prestige, UnlockTree, Automation
│   │
│   │ # Visual Effects
│   ├── particles/            # ParticleEmitter, Particle, ParticleSystem, ParticleForce
│   ├── postprocess/          # PostProcessor, PostEffect, PostStack (.rpost), Bloom, Tonemap, ColorGrade, FXAA, ...
│   ├── lighting/             # Light2D, PointLight2D, SpotLight2D, DirectionalLight2D, ShadowMap, PathTracer (photoreal stills), Backdrop
│   ├── weather/              # Rain, Snow, Fog, Lightning, Weather, DayNightCycle
│   │
│   │ # Animation & Transitions
│   ├── animation/            # Skeleton, Bone, AnimationClip, Animator, StateMachine, IKSolver
│   ├── tween/                # Easing, Tween, TweenGroup, TweenSequence, TweenParallel
│   ├── transition/           # Fade, Wipe, Dissolve, Slide, Zoom, Shader transitions
│   │
│   │ # Content & UI
│   ├── text/                 # RichText, TextSpan, TextEffect, FontManager
│   ├── video/                # VideoPlayer, VideoTexture, VideoSubtitles
│   ├── atlas/                # AtlasRegion, TextureAtlas, SpriteSheet, NineSlice, AtlasPacker, SpriteBaker (3D to pixel art)
│   ├── pixelart/             # Palette, PixelPainter, PixelAnimation, Aseprite files, pixel cleanup, TileGenerator
│   ├── tutorial/             # TutorialStep, Tutorial, TutorialManager, Highlight, InputPrompt
│   ├── trigger2d/            # TriggerRect, TriggerCircle, TriggerPolygon, TriggerManager
│   │
│   │ # Infrastructure
│   ├── i18n/                 # Locale, Localization
│   ├── net/                  # NetMessage, NetPeer, NetServer, NetClient (TCP), LagCompensator, NatTraversal, RelayServer (lrgrelay), MatchBroadcast/Viewer, VirtualInternet
│   ├── replay/               # Simulation, SimStateful, StateBuffer, InputSnapshot, Replay, RollbackSession (drops, late join, spectators), loopback/UDP (keyed) transports
│   ├── world3d/              # Level3D, Octree, Sector, Portal, Trigger3D, SpawnPoint3D
│   ├── modelling/            # SdfMesher, SdfShape (YAML), MeshField, MeshProfile (lathe, extrude, sweep, loft), mesh booleans/remesh/smooth/subdivide, MeshSculpt
│   ├── person/               # LrgPerson (.person.yaml: body, clothes, hair), LrgPersonComponent (walk, sit, drive, look, speak); Headwear (headwear3d), Flesh (flesh3d)
│   ├── flame/                # LrgFlame (burning gas on the GPU), flame3d, LrgBurn (ignition, growth: decides), rooms (flashover, backdraft), LrgOpenAir, shimmer3d, wisp3d
│   ├── firearm/              # Cartridge (interior ballistics), Action (slides, bolts, jams), BarrelHeat, Dirt, Trajectory, firearm3d, shooter3d, Aim
│   ├── foot/                 # Footwear, Stride (planted feet, slips), walker3d, SoleMarks, Footstep (sound), Effort
│   ├── air/                  # AirGrid (solid and open cells, rooms, openings), AirSnapshot, AirMaterial, AirWave (low-frequency sound), AirPaths, AirResponses (bakes), AirSound (sound through a level, an AudioSource)
│   ├── substance/            # What things are made of; all parts are off until "materials:" of a project, level or thing says so (LrgSubstanceParts)
│   │                         # LrgSubstance (*.material.yaml: sources, guesses, curves), library, pairs, bridge to the older material types, LrgMadeOf
│   │                         # LrgWeight, LrgFailurePanel/Sheet (bullets, blows), LrgCondition(Store) (wet, dirty, rusty), LrgAgeing (years), LrgHeating (fire)
│   │                         # SurfaceDrops (beads, film), fastenings, straps, change (dough to bread), heaps, SubstanceBench (tests of materials)
│   │                         # Anatomy + Outfit (a bullet through somebody), Bleeding, BloodFloor, WoundSettings, WoundComponent (wound3d, wounds3d)
│   ├── liquid/               # Liquid (data), LiquidField, Buoyancy, LiquidFlow (floods), LiquidParticles (3D), LiquidRenderer, LiquidSound, LiquidBubbles
│   ├── bond/                 # Bond (all exchange between air and liquid, with a ledger), Volatility, bond3d, vessel3d, pipe3d, hatch3d, dew3d, bond-source3d
│   ├── depth/                # SeaColumn (pressure by depth), HullWall (what plates and shells hold), Hull (rooms, leaks, floods), Implosion, Ship, DepthEars
│   ├── electric/             # Circuit (nodal, sparse), Wiring (parts by name, cables, heat, harm, .rcircuit), ControlNet, Shock; electric3d, wire3d, breaker3d, appliance3d, control3d, sensor3d, shock3d, ...
│   ├── ground/               # LrgGround (layers of soil in columns), weather, blasts, renderer, spray; ground3d, ground-patch3d, ground-tool3d
│   ├── automotive/           # MotorVehicle (real), Tire, Suspension, Combustion, Traction (electric), Gearbox, DriveAids, Occupant (belts, airbags), VehicleDef (.vehicle.yaml), motor-vehicle3d, drive-surface3d, vehicle-sound3d, machine-sound3d, tire-marks3d
│   ├── machine/              # DriveTrain, Hydraulics (pumps, spools, cylinders; try, find the speed, step); machine3d, shaft3d, gearbox3d, winch3d, motor3d, generator3d
│   ├── life/                 # LrgLife (species, needs, senses, herds, routines, memory), WorldClock, Outdoors, ScentField, Ecology; life3d, creature3d, place3d, door3d, region3d
│   ├── ocean/                # Sea (spectra), SeaPatch (wakes), Surf, Ocean (a LiquidField), OceanComponent, RaftComponent + DeckWater, Swimmer(Component), Decompression, OceanSound
│   ├── groom/                # Groom (.rgroom), GroomLayer, Feather, GroomCoat, GroomComponent, Scatter, InstanceSet; HairStyle (.hair.yaml), GroomMotion (hair that swings), coat-water3d
│   ├── soft/                 # SoftWorld: SoftRods, SoftBody, SoftSpring, SoftFilling, SoftFluff, SoftNet; rod3d, spring3d, softbody3d, cushion3d, inflatable3d
│   ├── generate/             # AssetGenerator interface (mock, HTTP, ai-glib), AssetRequest, AssetCleanup, validation
│   ├── explosive/            # LrgSnuffFire (blasts that blow fires out), LrgCasing (fragments), grenade3d, smoke3d, LrgBlowoutSpec + blowout3d (burning wells), fire fighting
│   ├── scene/                # Scene, SceneObject, SceneSerializer interface
│   ├── mod/                  # ModManifest, Mod, ModLoader, Modable interface, Providers
│   ├── debug/                # Profiler, DebugConsole, DebugOverlay, Inspector
│   ├── scripting/            # Lua, Python, PyGObject, Gjs backends, Scriptable interface
│   ├── shapes/               # Shape, Shape2D, Shape3D primitives
│   │
│   │ # Platform Integration
│   ├── steam/                # SteamService, SteamClient, Achievements, Cloud, Workshop, Leaderboards
│   ├── settings/             # Settings, GraphicsSettings, AudioSettings, ControlSettings
│   ├── accessibility/        # ColorFilter, SubtitleManager, ScreenReader
│   ├── crash/                # CrashReporter, CrashDialog
│   ├── sandbox/              # LrgSandbox (Landlock, seccomp, no_new_privs)
│   ├── gamestate/            # GameState, GameStateManager, MainMenu, PauseMenu, LoadingScreen
│   │
│   │ # Enhancements
│   ├── analytics/            # Analytics, AnalyticsEvent, Consent, AnalyticsBackend
│   ├── achievement/          # Achievement, AchievementProgress, AchievementManager, Notification
│   ├── photomode/            # Screenshot, PhotoCameraController, PhotoMode
│   ├── cinematic/            # PhysicalCamera, camera rigs, CameraShot, FrameRenderer interface (real time, path traced), CinematicRenderer (sequence to film)
│   │                         # CutsceneDirector (sequences live in a running game), Cutscene, CutsceneComponent
│   ├── demo/                 # DemoGatable interface, DemoManager
│   ├── vr/                   # VRService interface, VRStub, VRComfort
│   │
│   │ # Game Templates
│   └── template/             # Genre-specific game templates with ready-to-use game loops
│
├── tests/
│   ├── Makefile
│   └── test-*.c              # 70+ test files covering all modules
└── docs/
    └── modules/              # Per-module documentation
```

## Build Commands

```bash
make              # Build dependencies, then library + GIR
make DEBUG=1      # Debug build with -g3 -O0
make test         # Build and run all tests
make install      # Install to PREFIX (default: /usr/local)
make clean        # Remove build artifacts (cross targets' directories are kept)
make help         # Show all targets
```

### Cross targets (0.12.0; docs/cross-compile.org)

```bash
make WINDOWS=1    # build/release-windows-amd64, in its podman build container
make ARM64=1      # build/release-arm64 (gcc + Fedora aarch64 sysroot)
make ANDROID=1    # build/release-android-arm64 (NDK clang); `apk APK_GAME=x.c`
make targets      # every target; make <switch> print-target / print-container
make test-build-system   # build-system tests + native no-regression gate
make test-install        # install to a scratch prefix; the library finds its files there
```

Rules for build-system changes:

- `LRG_DATADIR` is `$(DATADIR)` for the objects in `LRG_DATADIR_OBJECTS` only (not Windows or
  Android, never `DESTDIR`): code that looks for installed files goes there, inside
  `#ifdef LRG_DATADIR`, and falls back to the program's folder and `$XDG_DATA_DIRS`.
- The native build's commands must not change: `make test-native-unchanged`
  (add `EXCLUDE_ADDED=1` on a branch that adds sources) diffs `make -Bn`
  against the merge-base. Put cross-only flags behind `ifeq ($(LRG_IS_CROSS),1)`
  or a profile variable that is empty natively; append with `ifneq` guards so an
  empty variable does not leave a stray space in a command.
- A target is one profile (`build-aux/mk/targets/<target>.mk`) plus one image
  (`build-aux/containers/<target>/`) plus tests (`tests/test-build-*.sh`) plus a
  `docs/platforms/<target>.org` page; never add one without all four.
- Cross dependency builds go to `$(BUILDDIR)/deps/`; native ones stay in the
  submodules (cmacs links those paths).
- Platform code: guard with `G_OS_WIN32`/`G_OS_UNIX`, `__linux__`/`__ANDROID__`
  or `LRG_PLATFORM_{LINUX,WINDOWS,ANDROID}`; POSIX file calls with a Windows
  equivalent go through `src/lrg-portable-private.h`. Shaders start with
  `LRG_GLSL_HEADER` and stay in the GLSL 3.30 / ES 3.00 common subset
  (`make test-shaders`).
- Android's clang accepts one gcc/clang dialect gap, `-Wno-typedef-redefinition`
  (decided 2026-11-24); every other warning is fixed in the code.
- Don't `make -j all test` in one go (both build the library at once).

## Versioning

The version lives in `config.mk` (`VERSION_MAJOR`, `VERSION_MINOR`, `VERSION_MICRO`; it feeds
`lrg-version.h`, `LRG_VERSION_STRING`, the `.pc` file and the library file name) and every
release on master carries an annotated tag `v<MAJOR>.<MINOR>.<MICRO>` (e.g. `v0.1.0`) on the
commit that sets it. `v0.1.0` is the first tagged release.

- **Micro** (+1): every change landing on master that changes what is built: bug fixes, patches,
  performance work, small features, options, polish (`fix`, `perf`, small `feat`, `refactor`,
  `build`). Changes that touch only docs, tests or tooling (`docs`, `test`, `ci`, `chore`) do not
  bump; they ride with the next release.
- **Minor** (+1, micro back to 0): a major feature (a new module or subsystem, a new tool such
  as the editor) or anything that breaks compatibility with earlier versions: public C API or
  ABI, GIR API, YAML/data formats (`.rlevel`, `.rprefab`, `project.ryaml`, save files), IPC/MCP
  protocol, signals, property names.
- **Major**: never bumped without asking the user first.
- `API_VERSION` (GIR namespace, `.pc` name, parallel installability) and `SO_VERSION` are
  separate and not changed by these bumps; they move only on an ABI break, and only when asked.

**graylib moves in lockstep on MAJOR.MINOR.** libregnum `vX.Y.*` always bundles a graylib
`vX.Y.*`; only the micro versions move independently (graylib's rules are in its `CLAUDE.md`).
When libregnum bumps its minor, graylib is bumped to the same `X.Y.0` in the same landing (a
version-only graylib commit is fine), tagged and pushed first; when a graylib change is worth a
minor, libregnum takes the same minor bump when it adopts it. `make test` runs
`tests/test-version-lockstep.sh`, which fails when `config.mk` and `deps/graylib/config.mk`
disagree on MAJOR.MINOR.

One bump per landing, the highest kind it contains: a merge that brings in several commits or
branches bumps once (minor if any part is a major feature, else micro).

- **Every landing is released at once.** Each landing on master that changes the build bumps,
  is tagged and is pushed immediately; nothing that changes the build waits on master untagged
  for a later release. Pushing is otherwise only done when asked, but a version bump is always
  pushed with its tag.
- **Submodules first.** When a landing moves a submodule we own (`deps/graylib`, `deps/yaml-glib`,
  `deps/mcp-glib`, `deps/ai-glib`, `deps/crispy`, `deps/cad-glib`), that repository's commits are
  pushed (and tagged under its own rules) before the libregnum commit that points at them.
- **Merging a branch** (the usual case): bump in the merge commit itself, so the tag marks the
  merge and the branch never carries a version:

  ```bash
  git merge --no-ff --no-commit feat/x     # resolve conflicts if any
  $EDITOR config.mk                        # bump VERSION_MINOR or VERSION_MICRO
  make clean && make -j"$(nproc)" && make test   # plus the targets the change needs
  git commit                               # merge message names the new version
  git tag -a v0.2.0 -m 'v0.2.0'
  git push origin master v0.2.0
  ```

  Fast-forward merges have no commit to hold the bump; use `--no-ff`. A merge that lands only
  docs/tests may fast-forward and is not tagged.
- **Working directly on master**: bump `config.mk` in the change's own commit (or, for a run of
  commits, in the last one), then tag that commit and push it with the tag.
- Tag only a commit whose `config.mk` matches the tag, after its build and tests pass with zero
  warnings; never move or delete a pushed tag; a broken release is fixed by the next micro.
- Code that reports the version uses `LRG_VERSION_STRING` (or the `LRG_VERSION_*` macros), never a
  literal; code built outside the library (`lrgeditorctl`, the MCP tool table) gets it as
  `-DLRG_EDITORCTL_VERSION="$(VERSION)"` from the Makefile.

## C Standard and Compiler Flags

- **Standard**: `gnu89` (GNU C89 extensions)
- **No `-pedantic`** - GNU extensions are allowed
- **Zero warning tolerance** - All warnings are errors (`-Werror`)

Key warning flags:
```makefile
WARN_CFLAGS := -Wall -Wextra -Werror
WARN_CFLAGS += -Wformat=2 -Wformat-security
WARN_CFLAGS += -Wnull-dereference
WARN_CFLAGS += -Wstrict-prototypes -Wmissing-prototypes
WARN_CFLAGS += -Wold-style-definition -Wdeclaration-after-statement
WARN_CFLAGS += -Wno-unused-parameter
```

## Code Style

### Naming Conventions

| Type | Convention | Example |
|------|------------|---------|
| Macros/Defines | `UPPERCASE_SNAKE_CASE` | `LRG_TYPE_ENGINE` |
| Types/Classes | `PascalCase` | `LrgEngine`, `LrgDataLoader` |
| Functions | `lowercase_snake_case` | `lrg_engine_startup` |
| Variables | `lowercase_snake_case` | `default_engine` |
| Properties | `kebab-case` | `"type-field-name"` |
| Signals | `kebab-case` | `"pre-update"` |

### Function Signature Style

Return type on separate line, parameters aligned:

```c
LrgEngine *
lrg_engine_get_default (void)
{
    /* ... */
}

gboolean
lrg_engine_startup (LrgEngine  *self,
                    GError    **error)
{
    /* ... */
}
```

### Comment Style

Always use `/* */` style, never `//`:

```c
/* Single line comment */

/*
 * Multi-line comment
 * with additional lines.
 */
```

### GObject Patterns

**Derivable types** (for inheritance):
```c
G_DECLARE_DERIVABLE_TYPE (LrgEngine, lrg_engine, LRG, ENGINE, GObject)

struct _LrgEngineClass
{
    GObjectClass parent_class;

    void (*startup)  (LrgEngine *self);
    void (*shutdown) (LrgEngine *self);

    gpointer _reserved[8];  /* ABI stability padding */
};
```

**Final types** (no subclassing):
```c
G_DECLARE_FINAL_TYPE (LrgRegistry, lrg_registry, LRG, REGISTRY, GObject)
```

**Memory management**:
```c
g_autoptr(GError) error = NULL;
g_autofree gchar *str = g_strdup ("value");
g_clear_object (&self->registry);
g_clear_pointer (&self->name, g_free);
return g_steal_pointer (&object);
```

## CRITICAL: GBoxed Types vs GObjects (graylib)

**This is the most common source of crashes.** Graylib uses GBoxed types for lightweight value types, NOT GObjects. Using `g_object_unref()` on them causes segfaults.

### GBoxed Types from graylib

These types use `*_free()` functions, NOT `g_object_unref()`:

| Type | Free Function | Autoptr Cleanup |
|------|---------------|-----------------|
| `GrlColor` | `grl_color_free()` | `g_autoptr(GrlColor)` |
| `GrlVector2` | `grl_vector2_free()` | `g_autoptr(GrlVector2)` |
| `GrlVector3` | `grl_vector3_free()` | `g_autoptr(GrlVector3)` |
| `GrlVector4` | `grl_vector4_free()` | `g_autoptr(GrlVector4)` |
| `GrlRectangle` | `grl_rectangle_free()` | `g_autoptr(GrlRectangle)` |
| `GrlMatrix` | `grl_matrix_free()` | `g_autoptr(GrlMatrix)` |
| `GrlQuaternion` | `grl_quaternion_free()` | `g_autoptr(GrlQuaternion)` |

### Correct Usage

```c
/* CORRECT - using g_autoptr (recommended) */
g_autoptr(GrlColor) color = grl_color_new (255, 100, 100, 255);
grl_draw_rectangle (x, y, w, h, color);
/* Automatically freed when scope exits */

/* CORRECT - manual free */
GrlColor *color = grl_color_new (255, 100, 100, 255);
grl_draw_rectangle (x, y, w, h, color);
grl_color_free (color);

/* CORRECT - clearing a pointer */
g_clear_pointer (&self->cached_color, grl_color_free);
```

### WRONG Usage (causes segfault)

```c
/* WRONG - GrlColor is NOT a GObject! */
GrlColor *color = grl_color_new (255, 100, 100, 255);
g_object_unref (color);  /* SEGFAULT! */

/* WRONG - g_clear_object is for GObjects only */
g_clear_object (&self->cached_color);  /* SEGFAULT! */
```

### GObjects from graylib (use g_object_unref)

These ARE proper GObjects:

| Type | Use |
|------|-----|
| `GrlWindow` | `g_object_unref()` / `g_autoptr(GrlWindow)` |
| `GrlTexture` | `g_object_unref()` / `g_autoptr(GrlTexture)` |
| `GrlSound` | `g_object_unref()` / `g_autoptr(GrlSound)` |
| `GrlFont` | `g_object_unref()` / `g_autoptr(GrlFont)` |
| `GrlImage` | `g_object_unref()` / `g_autoptr(GrlImage)` |

### How to Tell the Difference

Check the header file:
- **GBoxed**: Uses `G_DEFINE_BOXED_TYPE` and has `*_copy()` / `*_free()` functions
- **GObject**: Uses `G_DECLARE_*_TYPE` macros

## Image Drawing (graylib `GrlImage`)

For CPU-side image generation (sprites, procedural textures, headless asset
baking) use graylib's `GrlImage` software rasterizer. Key points:

- **Headless text works**: `grl_image_draw_text()` falls back to an embedded
  bitmap font when no window exists; `grl_image_draw_text_bitmap()` always uses
  it. (raylib's raw `ImageDrawText` crashes without a GL context.)
- **Rich primitives**: `grl_image_draw_line_ex` (thick), `circle_lines`,
  `ellipse`/`ellipse_lines`, `triangle`/`triangle_lines`, `polygon`, `polyline`,
  `bezier`, `gradient_rect`, `gradient_radial`, `flood_fill`.
- **Blend modes / clip / AA**: `grl_image_set_blend_mode()` (`GRL_IMAGE_BLEND_ADD`
  for glow, etc.), `grl_image_set_clip_rect()`, `grl_image_set_antialias()`.
  Default blend mode is `REPLACE` (overwrite); non-REPLACE needs an RGBA8 image.
- **`grl_image_draw_image()` tint is nullable** (`NULL` = no tint / white).
- **Resize to a new image**: `grl_image_resized()` / `grl_image_scaled_nearest()`.
- **Animated export**: `GrlGifWriter` writes multi-frame GIFs.

See `deps/graylib/docs/api/graphics.md` for the full API.

## Headless / offline animation baking

For driving frame values without a running game loop (e.g. baking to `GrlImage` / `GrlGifWriter`): use `lrg_easing_interpolate()` directly for two-value transitions, or `LrgKeyframeCurve` (`src/tween/lrg-keyframe-curve.h`) for multi-keyframe curves. The loop variable is the clock — do **not** use `LrgTweenManager`, which has no seek API and requires `lrg_tween_manager_update()` calls. See `docs/modules/tween/index.org` § "Headless / offline rendering with easing".

## Transfer Semantics (Ownership)

The `(transfer full)` annotation means the function takes ownership. **Do NOT unref after calling.**

### Common Mistake

```c
/* WRONG - double-free! */
LrgGameState *state = g_object_new (MY_TYPE_STATE, NULL);
lrg_game_state_manager_push (manager, state);  /* Takes ownership */
g_object_unref (state);  /* CRASH - already owned by manager */

/* CORRECT */
LrgGameState *state = g_object_new (MY_TYPE_STATE, NULL);
lrg_game_state_manager_push (manager, state);  /* Takes ownership, done */
```

### Functions with `(transfer full)` Parameters

| Function | Parameter | Notes |
|----------|-----------|-------|
| `lrg_game_state_manager_push()` | `state` | Manager takes ownership |
| `lrg_game_state_manager_replace()` | `state` | Manager takes ownership |
| `g_ptr_array_add()` with free func | element | Array takes ownership |

### Reading Transfer Annotations

```c
/**
 * @state: (transfer full): the state to push  <-- Caller gives up ownership
 */
void lrg_game_state_manager_push (LrgGameStateManager *self,
                                   LrgGameState        *state);

/**
 * Returns: (transfer full): A new object  <-- Caller receives ownership
 */
GrlColor *grl_color_new (guint8 r, guint8 g, guint8 b, guint8 a);
```

## GObject Introspection Annotations

All public API must include gtk-doc comments with GIR annotations:

```c
/**
 * lrg_data_loader_load_file:
 * @self: an #LrgDataLoader
 * @path: path to the YAML file
 * @error: (nullable): return location for error
 *
 * Loads a GObject from a YAML file.
 *
 * Returns: (transfer full) (nullable): The loaded #GObject, or %NULL on error
 */
```

Common annotations:
- `(transfer full)` - Caller owns returned value
- `(transfer none)` - Caller does NOT own returned value
- `(nullable)` - Can be NULL
- `(out)` - Output parameter
- `(element-type X)` - Container element type
- `(array length=n)` - Array with length parameter

## Dependencies

### Required packages (Fedora)

```bash
glib2-devel gobject-introspection-devel libdex-devel
libyaml-devel json-glib-devel
```

Optional, for the editor's tests: `emacs` (`make test-emacs`), `xorg-x11-server-Xvfb` (windowed smoke runs).

### Submodules

- `deps/graylib/` - Raylib GObject wrapper
- `deps/yaml-glib/` - YAML parsing library

`deps/ai-glib` (opt-in, `make AI=1`: the decision models behind `src/ai/lrg-decider.c`) is
cloned from its GitLab mirror, `git@gitlab.com:zachpodbielniak/ai-glib.git`. Never commit in
the submodule: a fix ai-glib needs is made in its canonical checkout (`../ai-glib` beside the
consuming project; origin `git@git-ssh.podbielniak.com:zachpodbielniak/ai-glib`, which mirrors
every push to GitLab), committed and pushed there; once GitLab has it, the submodule is moved to
that commit (`git -C deps/ai-glib fetch && git -C deps/ai-glib checkout <commit>`) and the
pointer committed here. It needs its own submodules: `git submodule update --init --recursive
deps/ai-glib`.

## Key Type Patterns

### Engine Singleton

```c
LrgEngine *engine = lrg_engine_get_default ();
lrg_engine_startup (engine, &error);
lrg_engine_update (engine, delta_time);
lrg_engine_shutdown (engine);
```

### Registry (Type Mapping)

```c
LrgRegistry *registry = lrg_engine_get_registry (engine);
lrg_registry_register (registry, "player", MY_TYPE_PLAYER);
GType type = lrg_registry_lookup (registry, "player");
GObject *obj = lrg_registry_create (registry, "player", "name", "Hero", NULL);
```

### Data Loader (YAML)

```c
LrgDataLoader *loader = lrg_engine_get_data_loader (engine);
lrg_data_loader_set_registry (loader, registry);
GObject *obj = lrg_data_loader_load_file (loader, "data/player.yaml", &error);
```

### Async Operations (libdex)

```c
DexFuture *future = lrg_data_loader_load_file_async (loader, path);
/* Use dex_await() in fibers or dex_future_then() for callbacks */
```

### Procedural Audio (Synthesis)

```c
/* Create a custom synthesizer by subclassing LrgProceduralAudio */
G_DECLARE_FINAL_TYPE (MySynth, my_synth, MY, SYNTH, LrgProceduralAudio)

static void
my_synth_generate (LrgProceduralAudio *self,
                   gfloat             *buffer,
                   gint                frame_count)
{
    MySynth *synth = MY_SYNTH (self);
    guint channels = lrg_procedural_audio_get_channels (self);
    guint sample_rate = lrg_procedural_audio_get_sample_rate (self);

    for (gint i = 0; i < frame_count; i++)
    {
        gfloat sample = sinf (synth->phase * 2.0f * G_PI);
        synth->phase += synth->frequency / sample_rate;
        if (synth->phase >= 1.0f) synth->phase -= 1.0f;

        for (guint c = 0; c < channels; c++)
            buffer[i * channels + c] = sample;
    }
}

/* In class_init, override the generate vfunc */
static void
my_synth_class_init (MySynthClass *klass)
{
    LrgProceduralAudioClass *audio_class = LRG_PROCEDURAL_AUDIO_CLASS (klass);
    audio_class->generate = my_synth_generate;
}

/* Usage */
LrgProceduralAudio *synth = g_object_new (MY_TYPE_SYNTH,
                                           "sample-rate", 44100,
                                           "channels", 2,
                                           NULL);
lrg_procedural_audio_play (synth);
/* generate() runs on the audio device's thread (the "audio-thread"
 * property, default TRUE): change the state it reads with
 * lrg_procedural_audio_queue_command () (or atomics), never directly;
 * lrg_procedural_audio_update () each frame stays harmless */
```

### Ground That Gives, Earthmoving, Tracks (0.47)

`src/ground/`, `src/automotive/lrg-track-*`, `src/machine/lrg-hydraulics*`; docs: `docs/modules/ground/`, `docs/guides/{offroad-level,earthmoving}.org`.

- `LrgGround` counts whole milligrams (`gint64`); every change goes through its books and `lrg_ground_balances()` must stay TRUE in every test. A column has four layers at most: loose soil never goes below firm soil (it would lift it, and firm soil stands as a wall), what finds no room is mixed into the loose top.
- All columns look at the ground as it is, then all of it moves (`lrg_ground_step()`): the order of tiles decides nothing. No libm transcendentals.
- Everything drawn (`lrg-ground-draw.c`, `-renderer.c`, `-spray.c`) only looks at the simulation. A bucket's load and what falls from it are pictures of `masses`.
- `ground-tool3d` steers nothing. Demos steer a blade by the height of its edge, not by `depth`, which counts the heap too.
- `data/vehicles/make-vehicles.py` writes the models, prefabs and `.machine.yaml` files; never edit those by hand (`--check`).
- `full-scale` of `air-sound3d` is in dB (40 to 200): 10 more makes a film 10 dB quieter.

### Vehicles (0.46)

`src/automotive/`; docs: `docs/modules/automotive/`, `docs/guides/{build-a-vehicle,vehicle-recipes}.org`, plan: `docs/epics/wheels-and-ground.org`. `LrgVehicle` (`src/vehicle/`) is the arcade car and stays the same to the bit (`tests/test-motor-vehicle-off.c`).

- +X ahead, +Y up, +Z right; side 0 is left; the origin of a body is on the ground. Wheels are states of the vehicle, not bodies: it takes steps of 1/480 s of its own in `pre-substep` and hands the body the sum.
- Laws (`LrgTire`, `LrgSuspension`, `LrgCombustion`, `LrgTractionSpec`, `LrgGearbox`) know nothing of vehicles or levels. Each gives a torque and its slope to `LrgDriveTrain`, which solves them together; never add a stiff force beside that.
- Simulated code uses `lrg_det_*` only. A changed law changes `tests/test-motor-vehicle-golden.c`; print the new sums and say why.
- Each system beyond driving is a row in `lrg-vehicle-systems.c` with a switch, off at first, and a stand-in. Off: no state, no step, nothing saved.
- `docs/guides/vehicle-recipes.org` is read and driven by `tests/test-vehicle-recipes.c`: change both.
- Models in `data/vehicles/` come from `make-vehicles.py`; `/motor-vehicle-level/hands` measures that a driver's fingers lie on the wheel.
- A component's prefab and vehicle names are found from the level's folder, then `$LRG_VEHICLE_PATH` and the data folders. Start the engine before a level is loaded.
- A new number of `LrgMotorVehicleSpec` that people tune gets a row in `make_list()` of `lrg-vehicle-setup.c` and a line in `docs/modules/automotive/tuning.org`; the setup screen, the page Tune and `vehicle setup` show it by themselves. A live setup replaces the `LrgMotorVehicle` of the component: never keep that pointer over a step.

- Net (`lrg-vehicle-net.c`, `src/ground/lrg-ground-net.c`): any change on the wire bumps its version and the section "On the wire" of `net.org` in the same change. Every state that a tick changes has to be in the vehicle's `LrgSimStateful` state, or the predicted car parts from the server's.

### Soft Things, Living Bodies, Hair (0.45)

`src/soft/`, `src/physics/lrg-living-*`, `src/person/lrg-{flesh,headwear}*`, `src/groom/lrg-{groom-motion,groom-solve,groom-near,hair-style}*`, `src/substance/lrg-coat-*`; docs: `docs/modules/soft/`, `docs/modules/physics/living.org`, `docs/modules/person/headwear.org`, `docs/modules/groom/`.

- Each is a part of the material system and off until said: `soft`, `living`, `flesh`, `coats`, `strands`. Off means the same to the last bit as 0.44: `tests/test-{soft,living,flesh,coat}-off.c` hold the sums. Never renew them to make a change pass.
- Simulated state uses `lrg_det_*` only (`src/core/lrg-detmath-private.h`); any number of threads gives the same bits (`/soft-world/threads`).
- Signals (`snapped`, `changed`, ...) may remove the thing, its entity or the world: the emitter holds a reference to itself and looks things up again afterwards.
- Loading is all or nothing: read and check everything, then apply. `LrgSoftNet` is wire version 2; a change bumps it and `docs/modules/soft/index.org` in the same commit. On a guest nothing bends, snaps or tears by itself.
- A groom motion is worked out on a worker: what the main thread may change meanwhile is copied in `lrg_groom_motion_step()` before the work begins, and drawing asks only for what does not wait (`_lrg_groom_motion_get_combed()`).
- Cloth stays out of two things at once only with `lrg_cloth_set_keeps_apart()`.
- `tests/test-physics-ledger.c` keeps books of energy, momentum and depth; a row that is known to be wrong has a bound above it too. The proofs in Lean are `make -C tests proofs`, and nothing else needs them.

### Life (0.43)

`src/life/`, `src/animation/lrg-gait.*`; docs: `docs/modules/life/`, `docs/guides/{living-world,npc-day,life-recipes}.org`.

- One `life3d` a level owns the state (`LrgLife`, `LrgEcology`, clock, outdoors, scent); register it with an `LrgSimulation`, never a creature. It also saves the level's `nav-agent`s and trees.
- `lrg_life_step()` is simulation: `lrg_det_*` only, creatures in id order, signals after the whole step (`tell_all`). `tests/test-life-golden.c` holds the sums of two days and ten years; renew them with `LRG_UPDATE_GOLDEN=1` only when a change means it, and say so. Its `crowd-off` sum is 0.42's and must not change.
- `tests/test-senses.c` has the laws of sight and hearing a second time: change `docs/modules/life/senses.org`, the code and the test together.
- The life begins with a level's second step (`ready`): bodies exist only then, and creatures saw through walls before.
- Noticing is quadratic in creatures; `_lrg_life_notice()` leaves out species nobody minds before it measures. Benches: `lrg-bench -s life-near|life-mid|life-regions`.
- The recipes and guides are tests: `tests/test-life-recipes.c` reads their levels by `CUSTOM_ID`.
- `LrgGait` only draws (floats, libm allowed); nothing in the simulation may read it.
- Fighters (0.56) in the editor: `src/editor/lrg-editor-fight.c` (looks, cover, problems), `-fight-run.c` (a job; what a fight needs goes into `lives[]` and `fights[]` of `strip_node()`), the page Fighters of the Life panel in `src/editor/ui/lrg-editor-fight-view.c`, test `test-editor-app-fight`; why a place is cover comes from `_lrg_fighter_component_find_cover()`, by which `fighter3d` goes itself: never work it out a second time.

### What a Bullet Does (0.53)

Docs: `docs/modules/firearm/projectiles.org`, `docs/modules/substance/gelatin.org`; tests `test-terminal`, `test-gelatin`; examples `gel-test`, `hard-targets`, `armor-test`, `water-and-sand`.

- An `LrgLoad` whose `core_mass`, `hollow`, `heat` and `blast` are 0 must meet everything as before 0.53, to the bit. `lrg_projectile_make_load()` is the only place that fills them.
- After a mark, `lrg_load_follow()` makes the load what goes on; never copy speed and mass by hand, or a bare core gets its shell back.
- Layers have a front (+X, +Y or +Z of the thing). Ceramic belongs in front of its cloth; a level with it behind looks like a bug of the engine.
- A thing that is only seen as water needs `air-surface3d` with `solid: false`, else `liquid3d` finds no room in it.
- Numbers that are "quoted" in the docs were not looked up in their first source: say so when you use them.

### Fire and Smoke (0.54)

`src/flame/`; docs: `docs/modules/flame/`, `docs/guides/fire-and-smoke.org`; tests `test-flame`, `test-flame-room`; examples `campfire`, `house-fire` (levels by `data/make-*.py`, `--check` must be clean).

- **Two halves.** `lrg-burn.c`, `lrg-room-fire.c`, `lrg-open-air.c` and `live()` in `lrg-flame-component.c` decide: `lrg_det_*` only, saved, the same everywhere. `lrg-flame.c`, `-draw.c`, `-level.c`, `-embers.c`, `lrg-shimmer.c` are for looks and run on the card: nothing that decides may read them.
- The solver is checked in runs of ten seconds and more *with a wind that changes* (`/flame/wind`): faults grew for seconds before they showed. Limit mixtures by the weight of the gas (`hold_gas()`), and let air that comes in at an open side carry the wind's speed.
- Everything given to `_lrg_flame_level_give()` in a step burns in the next one; what burns alike shares a box (`is_same_fuel()`).
- `LrgAirGas:radiation` is off by default and must stay so: goldens of the air depend on it. With it walls are stepped with the air, not every 0.1 s, or the pressure pumps.
- Editor: `src/editor/lrg-editor-fire.c`, `-fire-run.c` (a job that steps a copy of the level on its thread, made with `_lrg_level_instantiate_3d_aside()`; a component that a fire needs goes into `stay[]` there), panel `src/editor/ui/lrg-editor-fire-panel.c`, test `test-editor-app-fire`.
- `--mute` and `--self-test` of an example take the entity called `Air` away (it carries sound): never put an `air-flow3d` on it.

### Fighters, Trails, Smoke That Hides (0.56)

`src/fight/`, `src/flame/lrg-smoke-veil.[ch]`; docs: `docs/modules/fight/`; tests `test-fighter`, `test-smoke-veil`, `test-boots-net`, `test-template-level`; examples `night-patrol` (`data/make-night-patrol.py --check`), `training-yard`.

- `lrg_fighter_think()` is pure: view in, order out. Everything that needs a level is in `lrg-fighter-component.c`. Seeing and hearing are the creature's (`LrgLife`), never the fighter's own ray casts: else it sees what it cannot.
- A `fighter3d` always sends its creature somewhere (`lrg_life_send()`); that only holds with a species whose `shy` is 0, others run from shots.
- A gun held by a `shooter3d` is no child of the person: use `find_gun()` / `find_carrier()`, not parents alone.
- `LrgSmokeVeil` and `LrgTrail` are one per level (`*_of (world)`), deterministic, and never read from the GPU. The veil steps in tenths of a second, whoever asks. What clears smoke that is drawn (`CLEARS` in `lrg-flame-level.c`) and in the veil have to be the same number.
- To see why somebody does what they do: `lrg_life_explain()` for the creature, `get_mind()` / `get_view()` for the fighter.

### Explosives and Fire Fighting (0.55)

`src/explosive/`; docs: `docs/modules/explosive/`, `docs/guides/grenades.org`; tests `test-snuff`, `test-explosives`, `test-quench`; examples `smoke-screen`, `oil-well` (`data/make-explosives.py --check` must be clean).

- Scope: effects and published numbers for a game. Never add how such things are made.
- Whether a fire goes out is asked of `lrg_snuff_blast()` only; `_lrg_flame_level_burst()` is the picture of it and decides nothing.
- A fire that only smokes has `LrgFlameFuel.heat` 0; unburnt oil that is seen has `mist`. `lrg_flame_set_lit()` keeps gas from burning: a snuffed well feeds hot remains with new gas otherwise.
- Threads of bullets are drawn into smoke by `lrg-smoke-threads.c`, for both solvers. A hole in thick smoke is seen only because its inside is shaded.
- Lamps of the engine do not fall off by the square: `shine` of large fires by day is 0.1.
- A test level needs `shapes` on its floor (grenades), and a floor at all (else waves go under walls).
- Editor: `src/editor/lrg-editor-blast.c`, `-blast-run.c` (a job, as that of fire: what a blast needs goes into `stays[]` there), panel `src/editor/ui/lrg-editor-explosives-panel.c`, test `test-editor-app-blast`. What a `grenade3d` puts on its entity is written down again in `fill_grenade()`; the rings are in `draw_blast()` of `lrg-editor-air.c`.

### Firearms (0.52)

`src/firearm/`; docs: `docs/modules/firearm/`; guns: `data/firearms/` (generators `make-*.py`, `--check` must be clean); examples `examples/brass.c`, `examples/dirty-gun.c`; loads: `data/cartridges/`, `data/projectiles/`.

- `firearm3d` drives the `air-gun3d` on an entity below it (`src/air/lrg-air-gun-component-private.h`); an `air-gun3d` alone must stay as before 0.52, to the bit.
- A belt (0.55, `src/firearm/lrg-firearm-belt.c`) is only seen; the action knows its state (`LrgActionReading.belt`, `link`). `/action-belt/unchanged` holds hashes of all older guns: they must not change.
- What moves in a model is where the masses of `LrgAction` are. Never pose a part by hand: name it under `parts:` in the `*.firearm.yaml`.
- `let_fly()` marks a shot as ended at its start and says otherwise only at its end: every early return means that something stopped it.
- The gun is placed first (sights between eye and target, butt in the shoulder), then the hands go to `GripRight`, `GripLeft`, `GripSlide`, `GripMagazine`; look at a new gun with `shooter3d` before calling it done.
- Switches are asked through `lrg_firearm_system_is_on()` (thing, `systems` of the component, level, project), never through `lrg_substance_part_get_state()` alone.
- `src/firearm/lrg-firearm-look.c` (tracers, glow) and the suppressor's tube are only seen: nothing in the simulation may read them.
- `lrg_action_state_init()` before `lrg_firearm_dirt_get_state()`: it adds to what stands there, and an extractor of 0 jams everything.
- The YAML of `docs/guides/build-a-firearm.org` is fired by `/firearm/guide`; a new folder below `data/firearms/` goes into the `install` rule of the Makefile.

### On Foot (0.51)

`src/foot/`; docs: `docs/modules/foot/`, `docs/guides/footwear.org`; example `examples/hike.c`.

- `LrgStride` (pure logic, `lrg_det_*` only) decides where feet are, what force they take and whether they slip; `walker3d` asks the level for ground, gives legs to a `person3d`, presses prints, makes marks and sound. Whoever moves the entity goes on doing so, at `lrg_walker_component_get_speed()`.
- A walker's ground comes from `find_ground()` in `lrg-walker-component.c`: bodies by ray, a landscape by its height. A `ground3d` that lies in a landscape wins over it; they are millimetres apart.
- `LrgStrideGround` has two layers (`soil` with `thickness`, `under`). Any new field that a foot stands on goes into `list_foot()` and `STATE_VERSION`.
- Prints are a second, fine `LrgGround` (`src/ground/lrg-ground-soles.c`) above the coarse one that wheels use; what changes the coarse one calls `_lrg_ground_soles_follow()`.
- The triangles of a `mesh_asset` only come from the GPU model: a headless run that needs its body calls `lrg_collider_component3d_set_mesh_data()` (`harden_slab()` in the example).

### Electricity and Machines (0.42)

`src/electric/`, `src/machine/`; docs: `docs/modules/{electric,machine}/`, `docs/guides/{wiring-a-building,power-recipes}.org`.

- One `electric3d` (and `machine3d`) a level owns the state (`LrgWiring` on an `LrgCircuit`, `LrgDriveTrain`); parts only register. Register the owner with an `LrgSimulation`, never a part.
- Order in `lrg_wiring_step()`: control logic (sees the meters of the step before), the cables' heat, the circuit (emits `opened`), what broke, then `harmed` and `spark`. `machine3d` steps in its own `fixed_update`. Handlers may remove the part, its entity or the owner: loops snapshot ids and look them up again.
- `LrgCircuit` works only on islands where something changed; `lrg_circuit_get_work()` counts it and tests assert the counts. Do not touch a part each step with a value it already has.
- `watts` of a transformer is what it takes for itself. `joint3d` limits and motors count how the target moves.
- What a winch hangs on is a `reeled` distance joint (`src/physics/lrg-joint-private.h`): the rope's speed is its bias, so the load has a velocity.
- The recipes page is a test: `tests/test-power-recipes.c` reads its levels by `CUSTOM_ID`. A changed recipe needs its case changed too.

### Feet, Guns, Fire and Smoke on Several Machines (0.56)

Page: `docs/guides/boots-net.org`; code: `src/air/lrg-air-net-things.c`, `src/world3d/lrg-world-time.c`; tests: `tests/test-boots-net.c`.

- `LrgAirNet:things` sends `LrgSimStateful` bytes of components. Something that makes a noise, a mark or a bullet is told by the state just BEFORE it (`_lrg_air_net_tell_thing()`, then the consequence); a guest loads that and runs the same consequence. Never run it on a guest by itself (`_lrg_air_net_is_told()`).
- Those `load_state()` functions get bytes from a network now: bound every number, and refuse without a change. A changed layout bumps `VERSION_THINGS` in `lrg-air-net.c` and the table of the page.
- A new kind of component goes at the end of `Kind` (before the level's two: bump the version) and at the end of the types in `lrg-air-names.c`.
- State that keeps a time of the level needs `LrgWorldTime` in a rollback; clear smoke and air save the time 0.

### Listening (0.41)

`LrgBinaural` filters by a measured head (`LrgHrtf`, `data/hrtf/`); docs: `docs/modules/audio/{binaural,hrtf-profiles,mixer}.org`.

- The player's choice (`lrg_audio_manager_set_listening()`, `set_mono()`, kept by `LrgAudioSettings`) outranks a level's `ears`; `LrgAirSoundComponent` polls it (`follow_player()`), except when it renders offline.
- With the default `game`, every output stays byte for byte that of 0.40 (`tests/test-binaural-off.c`).
- Nothing in `lrg_binaural_add*()` or `render()` may allocate, lock or wait. The mixer does both, so it renders on its own thread (`src/audio/lrg-mixer-thread.c`), never in the device's callback.

### Wave Data (Audio Samples)

```c
/* Load from file */
LrgWaveData *wave = lrg_wave_data_new_from_file ("sound.wav", &error);

/* Create procedural (empty buffer for synthesis) */
LrgWaveData *wave = lrg_wave_data_new_procedural (44100, 2, 1.0f);

/* Manipulate */
LrgWaveData *cropped = lrg_wave_data_crop (wave, 0.0f, 0.5f);
LrgWaveData *resampled = lrg_wave_data_resample (wave, 22050);

/* Convert to playable sound */
GrlSound *sound = lrg_wave_data_to_sound (wave);
```

### Asset Packs (Resource Bundles)

```c
/* Load a resource pack */
LrgAssetPack *pack = lrg_asset_pack_new ("assets.rres", &error);

/* Load encrypted pack */
LrgAssetPack *pack = lrg_asset_pack_new_encrypted ("assets.rres", "password", &error);

/* Load resources */
GrlTexture *tex = lrg_asset_pack_load_texture (pack, "player.png", &error);
GrlSound *sfx = lrg_asset_pack_load_sound (pack, "jump.wav", &error);
LrgWaveData *wave = lrg_asset_pack_load_wave (pack, "ambient.wav", &error);

/* Check contents */
if (lrg_asset_pack_contains (pack, "config.yaml"))
{
    GObject *obj = lrg_asset_pack_load_object (pack, "config.yaml", loader, &error);
}
```

### Quaternion Rotations (3D)

```c
/* Use GrlQuaternion directly from graylib */
GrlQuaternion *quat = grl_quaternion_from_euler (pitch, yaw, roll);

/* Camera orientation */
lrg_camera3d_set_orientation (camera, quat);
lrg_camera3d_slerp_to (camera, target_quat, 0.1f);

/* Transform component */
lrg_transform_component_set_rotation_quaternion (transform, quat);
lrg_transform_component_slerp_rotation (transform, target, amount);
```

### MMO Character Progression (quest, progression, profession, collection)

These modules model the *rules and persistent state* of RPG/MMO character growth
without owning rendering or networking, so they work inside an authoritative
server simulation as well as a single-player game.

- **Definitions are data** (`LrgQuestDef`, `LrgAbilityDef`, `LrgTalentTree`,
  `LrgProfessionDef`, `LrgRecipeDef`, `LrgGatherNodeDef`, `LrgMountDef`,
  `LrgPetDef`): derivable, property-based, loadable from YAML, immutable
  after loading.
- **Runtime state is per character** (`LrgQuestLog`, `LrgSpellbook`,
  `LrgCooldownSet`, `LrgAuraSet`, `LrgVital`, `LrgTalentBook`,
  `LrgProfessionState`, `LrgCollection`) and every state type round-trips
  through `*_to_variant()` / `*_new_from_variant()`. Restores validate every
  field (type string, normal form, bounds, UTF-8 ids, duplicates) and fail
  with `LRG_PROGRESSION_ERROR` without touching live state. Persist the
  variants inside `LrgMmoStore` records; send clients projections only.
- **No hidden clocks or randomness**: pass trusted Unix seconds (`now`),
  tick deltas and `[0,1)` rolls from your own deterministic stream.
- **Daily/weekly content**: `LrgResetSchedule` turns Unix time into period
  indices; `lrg_quest_log_can_start()` enforces repeat periods, min level,
  prerequisites and exclusive branches; use `start_quest_checked()` and
  `turn_in()` for server quests.
- **Talents**: `lrg_talent_loadout_validate()` replays every spent point, so a
  tampered save is rejected. Call `lrg_talent_book_set_point_rules()` after
  restoring a book because point rules are not part of the variant.
- **Professions**: restore with `lrg_profession_state_new_from_variant_full()`
  so the primary limit is enforced exactly.
- **Companions**: `lrg_companion_brain_think()` is pure decision logic;
  initialise `LrgCompanionInput.alive = TRUE`.

See `docs/modules/{quest,progression,profession,collection}/index.org` and
`docs/modules/core/reset-schedule.org`.

### Scripting Hosts and Script Mods

Everything a plugin/addon host needs, driven through the generic API only:

- **Backends**: Lua, Python/PyGObject, Gjs, Crispy (C compiled at load) and
  native `.so`. `lrg_scripting_manager_language_for_path()` picks one from a
  file extension; `is_available()` says whether this build has it (Python and
  Gjs need `HAS_GI`; native is always there).
- **Isolation**: every context is private. Python contexts own a globals
  dict. Gjs contexts share the one runtime Gjs allows per thread but run in
  private scopes via the `LrgScriptHost` bridge (needs `Libregnum-1.typelib`
  and `Graylib-1.typelib`; the build copies both into `build/*/gir`).
- **Generic ops**: `lrg_scripting_add_search_path()` (Lua `package.path`,
  `sys.path`, Gjs search path, Crispy `-I`) and `lrg_scripting_has_function()`
  for optional entry points. nil/None/null reach C as a NULL `G_TYPE_POINTER`.
- **C ABI**: compiled scripts export `LrgNativeFunction`
  (`gboolean fn (struct _LrgScripting *, guint, const GValue *, GValue *ret,
  GError **)`); `ret` is uninitialized, leave it unset for "no value". They
  call host functions with `lrg_scripting_native_call_host()`.
- **Script mods**: `type: script` + `entry_point`. Connect
  `LrgModManager::mod-prepare-scripting` to register API functions before
  the entry runs; `lrg_mod_init`/`lrg_mod_shutdown` are optional hooks.
  Load order is a topological sort (priority breaks ties only); failed
  requirements and cycles fail individual mods; `lrg_mod_mark_failed()`,
  `reload_mod()`, persistent `disable_mod()`, implicit single-file folders,
  and `lrg_mod_manifest_get_extra()` (all keys as `a{sv}`) support game
  hosts. See `docs/modules/scripting/scripting-native.org` and
  `docs/modules/mod/`.

### MMO Replication (`mmo/lrg-mmo-replicator.h`)

`LrgMmoReplicator` sends each viewer the public entity state near it as
`(ta(ttddday)at)` deltas against the baseline that viewer acknowledged.
Full contract: `docs/modules/mmo/index.org` ("Replication contract and
bounds", "Cost of a page").

- `upsert()`/`remove()` publish; `build_page (viewer, zone, x, y, z, radius,
  budget, &more)` returns removals first, then the viewer's focus entity
  (`set_focus()`), then a round-robin by ID; the same pending page comes
  back until `acknowledge (viewer, sequence)`; `forget()` on disconnect.
- Cost: a page costs the visible set's scan plus the entities it carries.
  Baselines are flat (ID, revision) tables; a pending page stores only its
  own changes, so `acknowledge()` costs the page, not the visible set;
  changes are heap-selected, never fully sorted; each entity's wire record
  is serialized once per revision and shared by every page carrying it.
  Building allocates nothing per visible entity.
- `get_counters (&pages, &updates, &encodings)`: work done since creation;
  `updates - encodings` records were shared. Useful as host metrics.
- One thread owns a replicator. Pages are byte-for-byte what the original
  implementation produced (`tests/test-mmo-replicator.c` keeps it as a
  reference model and fuzzes both; its benchmark prints ms a cycle).

### Deterministic Simulation, Replays and Rollback (`replay/`)

- `LrgSimulation` is the deterministic container: tick counter, fixed step, seeded `LrgRandomStream`
  (`lrg_simulation_get_random()`), action table, per-player `LrgInputSnapshot`s and the ordered
  list of state objects (`LrgSimStateful`, or `LrgSaveable` as a slow fallback). Game logic runs in
  its `tick` signal (in a template: `fixed_update` with `LrgGameTemplate:deterministic`).
- Simulation code never reads the wall clock, `g_random_*()`, raw devices or hash-table order, and
  every object a tick changes is registered (`docs/modules/replay/determinism.org`). The build uses
  `-ffp-contract=off` so float results match across x86-64 and aarch64; do not remove it.
- `LrgRandomStream`, `LrgTimerManager` and `LrgPhysicsWorld` implement `LrgSimStateful`. Changing
  their `save_state` layout changes every checksum: regenerate `tests/golden/` with
  `LRG_UPDATE_GOLDEN=1` and say so in the commit.
- Replays: `--record FILE`, `--replay FILE`, `--replay-headless FILE`, `--seed N` are consumed by
  `lrg_game_run_standalone()`; the file is a YAML header + delta-encoded binary body
  (`docs/modules/replay/replay-format.org`). `lrg_replay_check_golden()` is the golden-test helper.
- `LrgRollbackSession` is GGPO-style netcode over `LrgRollbackTransport` (`LrgLoopbackNetwork`
  for tests with latency/jitter/loss, `LrgUdpTransport` for real sockets). Instance structs over
  64 KiB fail GType registration: keep large rings on the heap.

### Netcode (0.40.0)

Pages: `docs/guides/multiplayer.org`, `docs/modules/replay/{rollback,udp-transport}.org`, `docs/modules/net/lag-compensation.org`.

- **Membership** (`src/replay/lrg-rollback-session.c`, comment at the top): every peer packet carries the sender's table (dropped, epoch, how much of everybody's input it holds). A dropped player's *cut* is the largest amount any present peer holds, settled only when all their tables agree and applied only by a peer that holds that much. Nothing past an unsettled cut is final; keep it so: `final_frames()` is what checksums, clients and joiners rely on. A joiner's start frame lies beyond every frame the host's own input is known for.
- A dropped peer's checksums are forgotten (they may rest on input nobody else got). Packets from a host to a client carry the client's nonce (a slot is reused quickly; without it a late piece for the previous session wedged the new one).
- Any wire change bumps `PACKET_VERSION` and the Protocol section of `rollback.org` in the same change. Packets stay within `LRG_ROLLBACK_MAX_PACKET`.
- Changes must pass `test-rollback-session` whole: `crashes-random` and `join/host-dies` run 60 seeds each against an offline run and found what the hand-written cases missed. Give sessions the network's clock (`set_time_func`); never sleep in these tests.
- **`LrgUdpTransport`** with a key: a new peer salt is accepted only from a hello that echoes ours; data counters never repeat under one key; the replay window is checked before and marked after decryption. Never log keys, never compare tags with `memcmp`.
- **`LrgLagCompensator`** is pure logic: square roots only, no libm transcendentals; query numbers may come straight from a client, so anything impossible misses.

### Reaching Each Other (0.44.0)

Pages: `docs/modules/net/{nat,relay,fan-out}.org`, `docs/guides/hosting-a-relay.org`, `docs/modules/{electric,life}/multiplayer.org`.

- **`src/net/lrg-secure-link.c`** is the only place with keys: X25519 per link, HKDF, ChaCha20-Poly1305. `LrgUdpTransport`, `LrgSealedTransport` and the traversal use it. Every secret is wiped with `OPENSSL_cleanse()`; any wire change bumps `LRG_LINK_VERSION` and `udp-transport.org#wire`.
- **The relay** (`lrg-relay-{server,client,ticket}.c`) sees no key. It answers nothing longer than the question to an address that has not returned its cookie, and `test-relay` counts that. A change on the wire bumps `LRG_RELAY_VERSION` and `relay.org#relay-wire`. `lrgrelay` links only `LRGRELAY_OBJECTS`: no raylib, no engine; keep it so (`make lrgrelay` in the container has no graphics headers).
- **A broadcast** sends only final frames; `finish()` waits for the last ones. `test-fan-out` runs the players on a line longer than the input delay, or the newest frames are final at once and such a bug does not show.
- **Everything here takes a clock** (`_set_time_func()`, `lrg_relay_server_step (now, unix_time)`): tests run on `LrgVirtualInternet` and never sleep.
- **Guests are told, they do not decide**: `_lrg_wiring_set_told()`, `_lrg_control_net_set_told()`, `_lrg_life_set_told()`. A new way to change such an object needs the same check. What `LrgLifeReplicator` sends must stay what can be seen (`/life-net/intentions`).

### Worlds Shown Elsewhere: Tiled, World UI, Actors, Remote View (0.11.0)

Generic pieces an application uses to put its own actors into a world and show it inside another program (clawtilla's office view is the first user):

- **`LrgTiledMap`** (`tilemap/lrg-tiled-map.h`): `.tmj`/`.tmx` (and `.tsj`/`.tsx`), format sniffed from the first byte. Raw gids keep Tiled's flip bits (= `LRG_TILE_FLIP_*`); groups are flattened into `group/name` layers; object centres and `contains_point()` honour rotation; `build_tilemap (map, tileset_index)` keeps one tileset's tiles. Infinite maps, zstd and templates fail with `LRG_TILED_ERROR_UNSUPPORTED`.
- **World UI** (`worldui/`): `LrgWorldWidget` subclasses lay out and hit-test headless (text measured at 0.6 x size without GL); draw them after the camera pass. `lrg_camera3d_project_point()` is the GL-free projection.
- **`LrgActorMover`** (`pathfinding/`): pure logic, x/y or x/z plane; re-paths when any cell ahead blocks. **`LrgSlotSet`** (`stage/`): sticky, input-order independent seating. **`LrgWorldAdapter`** (`stage/`): required vfuncs left NULL report `NOT_SUPPORTED`, never success; `LrgTiledWorld` is the reference implementation.
- **Remote view** (`remote/`): one AF_UNIX stream socket, MSG_DONTWAIT both ways; frames are dropped (counted), never queued; input is never dropped. Any wire change bumps `LRG_FRAME_PROTOCOL_VERSION` and `docs/modules/remote/frame-protocol.org` in the same change.
- **`lrg_screenshot_after_frames()`** opens (and closes) a hidden window when none exists, so its GPU test runs under `build-aux/xrun.sh`; without a display it refuses with `LRG_PHOTO_MODE_ERROR_CAPTURE`.
- GIR warnings are fatal in this build: a callback's user data is annotated `(closure user_data)` on the callback parameter, not `(closure)` on the data.

### Android Consumers, Touch, Portable Graphics (0.13.0)

What a game built on libregnum needs to ship on Android, all generic (librewow is the first user):

- **Cross builds from a parent project**: `build-aux/mk/dispatch.mk` holds the container decision; a parent's `GNUmakefile` includes `target.mk`, `dispatch.mk` and `container.mk` with `LRG_ROOT` (libregnum), `LRG_CONTAINER_MOUNT_ROOT`, `LRG_CONTAINER_EXTRA_MOUNTS`, `LRG_CONTAINER_RO_MOUNTS`, `LRG_CONTAINER_ENV` (names only) and `LRG_EXTRA_HOST_SAFE_GOALS`; same image, same tag. The profile exports `LRG_APK_LDFLAGS` and `LRG_MKAPK` (`docs/cross-compile.org`, "Consuming the cross builds").
- **APKs**: `mkapk.sh` signs releases with `--ks-pass-env`/`--key-pass-env` (never a password on argv), takes several `--assets` roots and `--forbid GLOB`; `make keystore`, `apk-push`. The Android sysroot has LuaJIT, bzip2 and libjpeg-turbo.
- **Platform** (`core/lrg-platform.h`): `lrg_platform_get_external_data_dir()`, `get_dp_scale()`, `show/hide_soft_keyboard()`, the lifecycle signals; `g_print`/`g_printerr` reach logcat. `core/lrg-args-file.h`: arguments from a file (NativeActivity passes none).
- **Touch** (`input/lrg-touch-*`): `LrgTouchTracker` gestures and `LrgTouchControls` (stick, look region, buttons, YAML layouts, auto show/hide) writing an `LrgInputSoftware` sink; `LrgInputMerge` reads a real pad and the sink as one.
- **Graphics**: `lrg_glsl_prepare_source()` (one GLSL source, 330 or 300 es) and `build-aux/check-glsl.sh`; `lrg_texture_upload_compressed()` decodes BC1-3 on the CPU where the GPU has no S3TC (`LRG_TEXTURE_FALLBACK`), `lrg_gpu_caps_*`.
- **Android pitfalls**: never call GLFW unguarded (no GLFW on Android: `#ifndef LRG_PLATFORM_ANDROID`, EGL for the current context); the emulator test needs the app's activity to hold the focus (`test-apk-device.sh`), and a game's own checks run through `emulator-test.sh --device-script`.

### Voxel Worlds and Assets (0.15.0, `src/voxel/`)

Everything a voxel game needs; the module index is `docs/modules/voxel/index.org`, the tutorial `docs/guides/voxel-game.org`.

- **Storage**: `LrgVoxelChunk` is 32^3, palette-compressed; `LrgVoxelWorld` hashes chunks by packed `gint64` keys (floor division, so negative coordinates work). Id 0 is air; block ids follow registry order, so append blocks, never reorder (saves store ids). Big edits go through one `LrgVoxelEditBatch` (each chunk re-meshes once; `apply()` returns the undo batch).
- **Block state (0.19)**: every voxel has a 16-bit state beside its id, in a second palette layer that exists only while some state is non-zero (`docs/modules/voxel/block-state.org`). Air never has a state; `set_voxel()` / `chunk_set()` / `edit_batch_set()` reset it to 0, `set_ids()` and `fill()` drop all states. States change looks only (registry variants: `set_variant (id, state, visual_id)`, YAML `variants:`); collision, light, culling and AO stay the id's, except an emission condition (0.29, `set_emission_state (id, mask, value)`, YAML `emission-state:`): the block emits only while `(state & mask) == value`, and LrgVoxelLighting relights it from `voxel-state-changed` (connected only while such a block exists, so other state changes stay free). Formats write the oldest version that holds the content: stateless chunks (`LVCK` 1) and batches (`LVEB` 1) keep their old bytes and checksums.
- **Block names in saves (0.19)**: `lrg_voxel_region_store_set_registry()` writes the id -> name table into region files (`LVRG` 2) and remaps chunks by name on load (fallback block with a warning, or `LRG_VOXEL_ERROR_UNKNOWN_BLOCK` in strict mode); the store copies the names, so set it again after adding blocks.
- **Surfaces**: greedy + AO by default; blocks flagged `smooth` mesh with surface nets from the density channel. Clearing a smooth voxel also needs `set_density (0)` or the surface stays.
- **Threads**: generation, stored-chunk loads, lighting and meshing of new chunks run on the streamer's libdex workers over snapshots; edits, integration, re-meshing of edited chunks and GL uploads are main-thread work capped by `set_mesh_budget()` / `set_integrate_budget()` / `set_budget()`. Generators must be pure functions of (seed, chunk coords). Destroy the streamer before the world, and release renderer GPU meshes before the window closes.
- **Light**: flood-fill sky (4 bits) + block (4 bits) baked into vertex colours; fixed worlds call `lrg_voxel_lighting_light_all()` once then `update()` each frame; streamed ones let the streamer run it. Shadow passes still go before `lrg_light_set_apply()`.
- **Drawing elsewhere**: `lrg_voxel_renderer_foreach_mesh()` hands out chunk-local meshes plus each chunk's column-major model matrix; ignoring the matrix stacks every chunk at the origin (a 0.15 bug found by the editor).
- **Models and rigs**: `.vox` keeps bones/parents/pivots in libregnum's own node attributes; `lrg_voxel_rig_build_skeleton()` + `lrg_voxel_rig_build_skinned_mesh()` give an `LrgSkinnedMesh` the animation system drives. `lrg_bone_pose_set_rotation_euler()` swaps its X and Y angles (pre-existing, documented); build keyframe quaternions by hand as the examples do.
- **Determinism**: `LrgVoxelWorld` is `LrgSimStateful` (modified chunks only; golden `tests/golden/voxel-world-state.golden`); changing chunk byte layout changes every checksum: regenerate with `LRG_UPDATE_GOLDEN=1` and say so.
- **Editor**: `src/editor/lrg-editor-voxel-{brush,store}.*`, `src/editor/lrg-editor-server-voxel.c` (IPC), `src/editor/ui/lrg-editor-voxel-panel.*` (dock id `voxels`, a tab beside Terrain; a dock panel without a `dock_default` entry would cover the viewport). Headless editor tests that drive the viewport need a viewport split installed (see `tests/test-editor-app-voxel.c`).
- Tests: `tests/test-voxel-*.c` (GPU cases through `build-aux/xrun.sh`), `tests/test-editor-app-voxel.c`, the examples' `--self-test` in `tests/test-examples-smoke.sh`; benches `lrg-bench -s voxel-mesh|voxel-generate|voxel-light|voxel-stream`.

### Destructible Environments (0.16.0, `src/destruction/`)

One damage model for every environment; the module index is `docs/modules/destruction/index.org`.

- **Core**: `LrgDestructionMaterial` (presets, `.rdmat`), `LrgDamageEvent` (boxed; 128-byte checksummed record), the `LrgDestructible` interface (prerequisite `LrgSimStateful`), `LrgDestructionWorld` (routes events, queue + budget, contact damage, log, rollback, saves), `LrgDebrisManager`, `LrgDestructionEffects`.
- **Order is simulation**: destructibles are served in registration order; delivery and steps snapshot (and reference) the destructibles first because signal handlers may remove some (a use-after-free here was caught by `test-destruction-world`).
- **Physics callbacks queue**: never apply damage inside an `LrgDynamicsWorld` signal; queue it. The world only listens to `contact-added` while bodies are bound (the dynamics world computes contact info only while someone listens).
- **Implementations** call `lrg_destructible_emit_state_changed()` for changes outside `apply_damage` (the wrapper emits for `apply_damage` and `restore`), `lrg_destructible_emit_debris_spawned()` for each new body, keep bounds current and load all-or-nothing.
- **Effects** never open the audio device (`IsAudioDeviceReady()`, not `grl_audio_device_get_default()`, which opens it); clips are synthesized by `lrg_destruction_effects_preload_sounds()` on a worker into a refcounted cache.
- **Test gates** (in `make test`): `tests/test-signal-handlers.py` compares the parameters of every signal handler with its `g_signal_new()` (0.41; the cast hides a wrong one, which then crashes or only works on Linux); `tests/test-api-coverage.sh` fails when a function documented `Since: 0.16` is not called by any test (`--since 0.15 --list` shows older gaps); `tests/test-doc-snippets.sh` compiles every C block of the destruction pages (statement lists are wrapped in a function; a column-0 `{` or `#include`/`typedef`/`G_DECLARE` makes a block a whole file; `:snippet no` skips one; `:snippet run` blocks are whole programs, linked and run, exit 0; a `for` body brace at column 0 also makes a block a whole file, so write such blocks as functions).
- **Fracture (0.16)**: `LrgFracture` takes any closed outward mesh; patterns, bonds (`get_bond`), hierarchies and worker jobs (`build_start`/`job_wait`, picked up at a fixed tick). Cut geometry lives in `src/physics/lrg-fracture-geometry.c`; any change there must pass `LRG_TEST_FUZZ_ROUNDS=6000 test-fracture-shapes -p /fracture/shapes/fuzz-blobs` (block solids found every bug the analytic tests missed: shared bridge corners, collinear corners on diagonals, edge-touching solids).
- **Structures (M3)**: `LrgStressSolver` solves J M^-1 J^T x = -J v0 with preconditioned conjugate gradients (Gauss-Seidel needed ~16000 sweeps for an 8-node chain; CG converges in < 64). `LrgDestructibleMesh` keeps falling clusters' nodes and bonds in the graph, moves them with the body and anchors them at contacts (`evaluate_clusters`), so a building cut off its foundation folds instead of standing rigid; real strengths hold buildings up, games lower `strength-scale` (the example: 0.2). Bond tension is bending minus axial compression (the kern rule, 0.16 M6): walls under their own weight hold. Parts must not overlap (they bond only where faces lie on each other). `destructible-mesh3d` joins on its first fixed update; a `structure` stands from the next tick. In a level, a node's `destructible:` block (0.16.2) is parsed into that component description (`parse_destructible()` in `lrg-level-serializer.c`) and saved in component form; never give it its own node object. `LrgDestructibleStructure` (0.16.4) names a mesh's parts: a prepared mesh grows (`grow()` shares `add_part_chunks`/`bond_part`/`bond_touching`/`anchor_chunks` with `prepare()`; keep `bond_touching`'s pair order, the golden depends on it) and drops a part in place (`drop_part_chunks`); removed parts keep their indices, restore keeps them removed, and a state from another membership is refused. The component's structures are `LrgDestructibleStructure`s (object data on the world); members are named by GUID, else entity name.
- **2D (M5)**: the 2D `LrgPhysicsWorld` resolves contacts only with `contact-solver` on (default off keeps old games unchanged; `src/physics/lrg-collide2d.c` is the narrow phase). Polygon shapes are convex and CCW; chain shapes are two-sided, static only, and never collide with each other. `LrgDestructibleTerrain2D`, `LrgDestructibleTilemap`, `LrgSpriteShatter` (`docs/modules/destruction/2d.org`) all take `units-per-meter`: materials and stress are in metres, positions in world units. The tilemap's stress graph is built over the intact picture (solver state indices depend on it); `rebuild()` adopts a hand-edited layer.
- **Voxel (M6)**: `LrgVoxelDestructible` (`docs/modules/destruction/voxel.org`). Anchors: bedrock, `floor-y`, voxels on an unbroken column to the floor except columns over the edit above its lowest voxel, and box-border bricks whose structure continues; without the column rule the ground's thin dirt faces fail under the impulse model's bending. Stress uses the kern rule (tension = bending - axial compression). Examples link libregnum statically and their rules do not depend on the library: after a library change, delete the example binary (or touch its .c) before rebuilding it.
- **Net and editor (M7)**: no allocation handles in state (body ids differ between equal worlds; the debris manager dropped them, owners hand rebuilt bodies back with `lrg_debris_manager_rebind_piece()`, never re-add them: a new piece restarts its age and parts a run that loaded from one that did not); body rest (quiet substeps, asleep, frozen; `lrg_dyn_get/set_body_rest()` in `lrg-dynamics-private.h`) is saved with each rebuilt body. The golden test compares a loaded run against one that never loaded: keep it that way; the 2D pieces are transient bodies saved by their owners. Golden: `tests/golden/destruction-stream.golden` (`tests/test-destruction-golden.c`; regenerate with `LRG_UPDATE_GOLDEN=1` and say so). Editor: `LrgEditorDestruction` sandbox (object data on `LrgEditor`, its own destruction and dynamics worlds; never writes the level except material/anchors/bake through `lrg_editor_set_component_value`, which replaces the component desc: re-fetch it after each edit), IPC in `src/editor/lrg-editor-server-destruction.c`, panel `src/editor/ui/lrg-editor-destruction-panel.c` (dock id `destruction`, tab beside Terrain); the viewport redraws on `lrg_editor_destruction_get_revision()` changes. Docs: `docs/editor/destruction-tools.org`, `docs/modules/destruction/net-replay.org`.
- **No libm transcendentals in simulation code** (0.16.1): glibc's `cbrt`/`pow`/`exp`/`sin`/`cos`/`atan2` differ between x86-64 and aarch64 (a `cbrt` in chunk inertia broke the cross-arch golden). Use `src/core/lrg-detmath-private.h` (`lrg_det_*`); drawing code may keep libm. Check goldens under ARM64: `make ARM64=1 test RUN_BINARIES='$(TEST_BUILDDIR)/test-destruction-golden $(TEST_BUILDDIR)/test-detmath'`.
- **Measure on an idle machine**: timings taken during a build were 10x off (foley synthesis looked like 80 ms a clip; it is 3-7 ms).

### Systems on Destruction (0.17.0)

Six pieces built on the destruction module; 0.18.0 added three optional `LrgDestructible` vfuncs for them (`save_snapshot`, `load_snapshot`, `occupancy`; `_reserved` is 5; a type without them is its `LrgSimStateful` bytes and its bounds box); each has a page, a test and an example with `--self-test` and `--screenshot FILE --frames N`.

- **Fire** (`src/destruction/lrg-fire-system.h`, `docs/modules/destruction/fire.org`): `LrgFireSystem` steps a sparse, sorted heat grid and only ever QUEUES thermal damage into the world. Its own events are recognised by a 16-bit tag in the seed plus the instigator; keep both when changing event construction. Fuel is read chunk by chunk for meshes; every other destructible answers `lrg_destructible_get_occupancy()` (0.18.0), and `lrg_fire_system_set_fuel_func()` only overrides. Energies are game-scale (`damage-fraction`), not physical. Call `lrg_fire_system_release_gpu()` before the window closes.
- **Building** (`src/building/lrg-building-destruction.h`, `docs/modules/destruction/building.org`): one bridge per structure, one `LrgBuildGrid` per level (a grid holds one building per cell). The save form is the member operation log, because members that left keep their part index; never save only the living pieces. Repair is `lrg_destructible_structure_restore_member()` (0.18.0): in place, mesh state, not in the piece list (lists from 0.17.0 hold REMOVE+ADD for old repairs and still load). Destroyed pieces come from the structure's `member-state-changed`, emitted only by `lrg_destructible_structure_update()`: the bridge calls it in its step, and (0.18.1) the `destructible-mesh3d` component calls it once per structure per fixed step in the component phase, so a change from step k is reported at the start of step k+1, and re-emits each member's change as its own `member-state-changed`. `bond_touching()` gives a pair with a downed chunk of a living part a broken (latent) bond record; keep that, restore and rebuild-from-list depend on it. `lrg_destructible_mesh_restore_part()` uses `lrg_stress_solver_restore_node()` / `reset_bond()` / `mend_bond()` (0.18.1); `tests/test-stress-solver.c` keeps the old save-rewrite-load as `reference_restore()` and asserts both give the same bytes, so a change to the solver's state layout must update that reference.
- **AI** (`src/ai/lrg-destruction-sense.h`, `docs/modules/ai/destruction.org`): facts are written in `lrg_destruction_sense_step()`, never in the world's signal handlers. Obstacles are their matter (0.18.0), marched in at most 128 probes per destructible; only a destructible without the `occupancy` vfunc is its bounds box; prepared meshes are costed chunk by chunk. The world emits nothing when a destructible is removed: call `lrg_destruction_sense_resync()`. `lrg_bt_destruction_register_node_types()` registers the `.rbt` types.
- **Vehicles** (`src/vehicle/lrg-vehicle-damage.h`, `docs/modules/destruction/vehicle.org`): report a car-against-car crash once, not from both cars (the world delivers by area). Loose parts are removed last part first and rebuilt first part first so they keep their dynamics slots; changing that order breaks peers that load state. LrgVehicle calls -X "left".
- **MMO** (`src/mmo/lrg-mmo-destruction-replicator.h`, `docs/modules/mmo/destruction-replication.org`): the replica applies events to one destructible directly, never through the client world. The server calls `refresh()` after each step and `remove (id)` after removing a destructible. Client worlds set `contact-damage` FALSE. Any wire change is documented in the page in the same change. Snapshots are `lrg_destructible_save_snapshot()` blocks (protocol 2, 0.18.0): voxel = state + the chunks that destructible edited (inner version 2 since 0.18.1, 3 with a contacts block since 0.24.1, rows of runs; older blocks still load), mesh and vehicle (0.18.1, magic "LRVP") = state + debris owner records + the dynamics contact state (inner version 2); all carry exact body poses (`lrg_dyn_get/set_body_exact_pose()`, because the public pose round trip is 1 ulp off). The replicator caches them per revision and tick. Since 0.18.1 mesh and vehicle snapshots carry the dynamics world's contact state (`lrg_dyn_save/check/load_contact_state()`, internal; `docs/modules/physics/dynamics.org#contact-state`): a late joiner equals the server on every step from the snapshot tick on, moving rubble included, until the server originates new damage. A world that loaded a contact state orders by rank, not slot (`self->ordered`): every new slot-ordered loop in `lrg-dynamics.c` needs a rank path; a world that never loads takes none of them. Voxel snapshots carry it since 0.24.1 (inner version 3, only when a piece is in flight in a world that holds anything else; else version 2 unchanged). Exact late joiners need `LrgVoxelCollider:immediate` on both ends: it rebuilds chunks inside `chunk-changed` (so the bodies exist before the contact state loads, in one load) and replaces a body only when its triangles changed (lighting's `mark_dirty` at thread-decided times would otherwise wake rubble on one side). The block lists the chunk bodies of edited chunks and their neighbours (`lrg_voxel_collider_find_chunk_body()`, internal); mixed collider modes load cold. In immediate mode every `set_voxel()` outside a batch is a rebuild: build levels in a batch. Debris owner records are version 2 since 0.24.1 (ids + id counter, 24 bytes + 41 a piece): `load_owner()` renumbers the owner's pieces to the sender's ids, moves another owner's piece off a claimed id, sets the counter to the sender's and announces every changed id with `piece-removed` after the load; never hold a piece id across a load (use `find_piece (owner, tag)`). Version 1 goes through `owner_load_plain()` unchanged; keep it so. Since 0.24.1 `split-snapshots` (replicator, default FALSE) sends a snapshot too large for a page, or above `max-snapshot-bytes`, as parts (update kind 2 in pages of protocol version 3; every other page stays version 2 byte for byte; the replica accepts 2 with no part and 3 with exactly one). The bytes are pinned per viewer transfer, one transfer per viewer and one open transfer per replica, nothing is applied before the last part. Never write version 3 on a page without a part (`hostile-pages` requires such a page to be refused),. Since 0.25.1 parts go only to viewers declared with `lrg_mmo_destruction_replicator_set_viewer_protocol()` (undeclared = split off; `forget()` drops the declaration, so tests re-declare after it); a part's u32 after the magic is its slot, version 4 pages carry several parts or a slot other than 0, and one part in slot 0 must stay the 0.24.1 version 3 page byte for byte; the replica matches continuations by destructible id, and a first part replaces only its slot and its destructible; resume uses the track's `pinned` bytes (replaced only by a transfer with other bytes or a change) and must never serialize. Snapshots that reach a client at different ticks: `cross-owner-order` on the server world's debris manager (0.25.1, owner block version 3; `docs/modules/destruction/debris.org#debris-cross-owner`). An owner is *followed* once a version 2 or 3 block was loaded for it; a version 3 block removes a followed owner's pieces it does not name (id below the sender's counter), body included, and resets followed owners' bodies and ranks: never give this side's own debris the owner id of a replicated destructible; `followed` is not LrgSimStateful state. With that property a snapshot's bytes depend on other owners: in `lrg-mmo-destruction-replicator.c` every per-revision cache goes through `measure_holds()` (same tick, change counter unchanged); a new cache must too, and must stay untouched when the property is FALSE. `LrgVoxelDestructible:exact-snapshots` (0.25.1, default off = 0.24.1 bytes and no collider touched): on, a voxel snapshot is version 3 also at rest whenever the dynamics world holds anything besides the pieces, and with a default-mode `LrgVoxelCollider` it is version 4 (`"LRVQ"` mark, chunk bodies listed) and the save calls `lrg_voxel_collider_prepare_snapshot()` (`src/voxel/lrg-voxel-physics-private.h`: flush, then keep unchanged bodies). Only a version 4 load touches a collider, whatever the receiver's property; versions 1 to 3 and every undo copy must stay off colliders, or a 0.25.1 client parts from a 0.24.1 server. `tests/test-voxel-snapshot.c` `rest/*` and `queued/*` compare without taking snapshots on purpose (an exact save flushes). All three are opt-in: with default properties every byte is 0.24.1's; keep it that way.
- **Procgen and weapons** (`src/procgen/lrg-procgen-structure.h`, `src/template/lrg-weapon-damage.h`): the wall merge order (per tag, row-major, grow right then down) decides part ids; changing it changes every generated structure's checksum. Templates with a NULL `destruction-world` behave exactly as before; keep it that way.
- Screenshots: examples draw `--screenshot` runs into a render texture of the requested size, since the private display may be smaller than 1920x1080.

### Editor Application (`editor/ui/`, `gui/`, `launcher/lrgeditor.c`)

- `lrgeditor` is built by default (`BUILD_EDITOR_UI=1`); the app is `LrgEditorApp`, split across `src/editor/ui/lrg-editor-*.c` with shared state in `lrg-editor-app-private.h` (internal functions are `G_GNUC_INTERNAL`, prefixed `editor_`).
- Everything the UI does is an action (`lrg-editor-app-actions.c`, `LrgEditorActions`): add new features as actions so they get a menu entry, palette entry, rebindable shortcut and `action.run` over IPC for free.
- Tests must never touch the desktop. `tests/lrg-test-guard.c` is linked into every test binary (through `TEST_LDFLAGS`) and sets `LRG_EXTERNAL_EDITOR=none` before `main()`, so no test opens `$VISUAL`; do not set it in a test's `main()`, and keep `$(TEST_LDFLAGS)` in any custom link rule.
- The app runs headless frame by frame (`lrg_editor_app_frame()` with a synthetic `LrgGuiInput`); add app tests to `tests/test-editor-app.c`. In tests, release keys after a press (`input.key_down[key] = FALSE`) or the next press counts as a repeat.
- **raylib `bool` under gnu89**: `<raylib.h>` without `<stdbool.h>` typedefs `bool` as an int-sized enum while raylib returns/stores a one-byte `_Bool`, so callers read garbage (this made `IsMouseButtonDown()` always "held": the editor's menus never opened and the camera never rotated; `RayCollision.hit` and `Music.looping` read padding). `BASE_CFLAGS` now has `-include stdbool.h` and `libregnum.h` includes it first; new code needs nothing special. `src/gui/lrg-gui-raylib-private.h` asserts `sizeof (bool) == 1`.
- The raylib GUI backend chains GLFW mouse-button and key callbacks (`lrg-gui-raylib.c`) so clicks and chords shorter than a frame are latched with their own modifiers; raylib alone samples state once per frame and loses them.
- `make test-editor-x11` (`tests/editor-x11-smoke.sh`) drives a real window with xdotool under Xvfb and checks results over IPC (`ui.state` reports open menu, nav mode, rects and input). Run it for anything touching input; the headless app tests inject input straight into the GUI and cannot see backend bugs. Run the editor under Xvfb by hand only through `build-aux/xrun.sh` (see Testing > GPU tests, editor runs and screenshots): it sets the display, `XDG_RUNTIME_DIR` and throwaway config dirs, without which GLFW opens the window on your Wayland session and the run rewrites your `editor.yaml`.
- Viewport rendering (`lrg-editor-render.c`) uses raw raylib/rlgl with matrices from `LrgEditorView`; raylib `Matrix` fields are named by storage index but declared in row order, so convert by name (`to_matrix`/`from_matrix`), never `memcpy`. `raymath.h` is not gnu89-clean; do not include it.
- `g_ptr_array_copy (src, NULL, NULL)` inherits `src`'s free function: copying a node's children that way and freeing the copy unrefs the live nodes. Pass a ref-copy function or use the original array.
- Unix socket paths must fit `sun_path` (107 bytes); the server rejects longer ones. Keep test sockets under `$XDG_RUNTIME_DIR`.
- `lrgeditorctl` (`src/editorctl/`) is the kubectl-like CLI over the IPC socket and the MCP bridge (`lrgeditorctl mcp`); `lrgeditor --mcp` serves the same tool table in-process (it reserves stdout: never print to fd 1 on paths that run under it). Add MCP tools as rows in `src/editorctl/lrgeditorctl-mcp.c`. `make test-editorctl` exercises every verb and both MCP servers. The agent skill lives in `skills/skill-libregnum/` (`make install-skills`); keep it in sync with the CLI and tools.
- The Emacs package is `editors/emacs/libregnum.el` (+ `libregnum-tests.el`); `make test-emacs` byte-compiles with warnings as errors and runs ERT, including a headless editor end to end.
- Editor tools (`docs/editor/editor-tools.org`): tile painting (`LrgNodeTilemap` on the tilemap visual + `LrgEditorTilePainter`; strokes are one undo group), timelines (`LrgTimeline` in the level, edited only through `lrg_editor_timeline_*()`), thumbnails (`LrgThumbnailCache`: CPU kinds on a worker, models through a main-thread renderer, `process()` once per frame). Headless IPC methods for tools live in `lrg-editor-server-tools.c` (registered via `lrg-editor-server-private.h`). A timeline preview poses nodes outside the history; anything that writes the level must call `editor_timeline_end_preview()` first (the app overrides `level.save` for that). Alt+letter opens menus, so do not give actions Alt+letter shortcuts.
- Long work is an `LrgEditorJob` (`editor/lrg-editor-job.h`): a method starts it and answers with its number, `job.status` tells the rest, `lrgeditorctl ... --wait` waits. A job's thread owns what it uses and never touches the editor, its level or the GPU: `job_thread()` calls `_lrg_gpu_forbid_thread()`, and files that include `graphics/lrg-gpu-thread-private.h` see `IsWindowReady()` as false there. Include it in new code that loads GPU resources lazily and may run in a job. Films drawn by the GPU advance one frame per editor frame in `editor_render_pump()`.
- Studio methods (`lrg-editor-server-studio.c`, `-render.c`, `-pixel.c`) read parameters with the `sp_*()` helpers of `lrg-editor-server-params-private.h`: absent keeps the default, wrong is an error that names the parameter. Pixel art is edited through `LrgEditorPixelDocument` only (`begin` / `end` around every change), which the tab and IPC share. Docs: `docs/editor/studio-tools.org`.
- Docs: `docs/editor/editor-app.org`, `external-editor.org`, `emacs.org`, `ipc-protocol.org`, `docs/modules/gui/index.org`.

### GPU-Resource Prewarm (`core/lrg-prewarm.h`, `core/lrg-prewarmable.h`)

Renderers that build GPU resources lazily (compile a shader, upload buffers on
their first draw) implement **`LrgPrewarmable`** and call
`lrg_prewarm_track (LRG_PREWARMABLE (self))` in their instance init, which
queues them (weakly) on the default **`LrgPrewarm`** (`lrg_engine_get_prewarm()`).
`LrgTemplateLoadingState` runs that queue with a per-frame budget after its
tasks, then emits `prewarm-draw` inside `lrg_prewarm_begin/end_hidden_draw()`
(empty scissor) for the driver's draw-time variants.

- A new renderer with a lazy `ensure_shader()`/upload path must implement
  `prewarm()` by calling that same path (idempotent, no visible change, no
  extra work on the next draw) and track itself; list it in
  `docs/modules/core/prewarm.org`.
- `prewarm()` only runs with a window (`lrg_prewarmable_prewarm()` checks);
  never set a "tried" flag before `IsWindowReady()`.
- Only objects created on the default queue's thread are tracked; running the
  queue makes GL calls and belongs to the GL thread.
- Docs: `docs/modules/core/prewarm.org`, `docs/performance.org` § prewarm.

### Static World Collision and Model Rendering

Generic building blocks for MMO-style worlds: a server-side collision world
and client-side helpers for skinned and static models.

- **`LrgWallSet`** (`physics/lrg-wall-set.h`): static axis-aligned boxes on
  the XZ plane. `is_clear()`, `move_slide()` (swept square agent, slides
  along walls, 4 iterations), `segment_clear()` (line of sight),
  `raycast_distance()` (camera boom) and interior volumes (`volume_at()`).
  Semantics are a fixed reference algorithm: strict overlap, later wall wins
  ties, contact at t == 1 counts, 1e-7 push-out. The uniform-grid
  broadphase (`cell-size`, default 16, 0 = brute force) never changes a
  result. Call `lrg_wall_set_build_index()` before sharing across threads.

- **Model cache** (`LrgAssetManager`): `lrg_asset_manager_load_model()` and
  `lrg_asset_manager_load_model_animations()` return *borrowed* objects cached
  under the canonical resolved path (`lrg_asset_manager_resolve_path()`).
  The manager unloads the model, the textures its loader created and the
  skinning pose caches; never unref the results. Animation loading works
  headlessly; an animation-less file gives an empty array.

- **`LrgGltfInfo`** (`graphics/lrg-gltf-info.h`): headless glTF/GLB
  inspection. Per *raylib mesh index* it reports the node name (the useful
  one, e.g. `Knight_Helmet`), the glTF mesh name (`Cube.124`, or `Horse#3`
  for multi-primitive meshes), vertex count and material. Order matches
  raylib's LoadGLTF exactly (nodes in array order, triangle primitives).
  `lrg_gltf_info_build_node_mask()` turns hidden node names into a mesh
  mask. Files cgltf rejects structurally (e.g. a scene root with a parent)
  fail with `LRG_GLTF_ERROR_INVALID_REFERENCE` — raylib would load 0 meshes.
  Skin-joint getters (`get_joint_name/parent/root_transform`) and
  `lrg_gltf_info_fix_animation_roots()` repair raylib 6.0 clips of rigs with
  several root joints (raylib applied the armature transform to bone 0
  only); the asset manager applies it to .glb/.gltf clips automatically.
  raylib 6.2 fixed this upstream (#5876): built against it the call only
  marks clips, and `get_joint_parent()` walks past non-joint nodes like
  6.2's LoadBoneInfoGLTF().

- **`LrgDdsImage`** (`graphics/lrg-dds-image.h`): headless DDS reader.
  Decodes any mip level of DXT1/3/5 (legacy FourCC or DX10 header) and
  masked uncompressed, luminance and alpha surfaces to RGBA8 on the CPU;
  `get_mip_data()` returns the stored blocks for compressed uploads.
  Malformed files fail with `LRG_DDS_ERROR`; a short mip chain keeps the
  complete levels.

- **`LrgSkinnedMesh`** (`graphics/lrg-skinned-mesh.h`): a mesh posed by a
  bone matrix palette (`world(bone) * inverse_bind(bone)`, column-major).
  Geometry is validated and weights renormalised up front; `skin()` is the
  CPU reference. `draw()` skins on the GPU (GLSL 3.30, 64 bones) by adding
  the bone index/weight buffers to the raylib mesh's VAO itself, because
  graylib's raylib is built without `SUPPORT_GPU_SKINNING`; more bones or
  no VAO falls back to CPU skinning into dynamic buffers. Skeleton world
  poses use `lrg_bone_pose_compose()` (child offsets rotated by the parent);
  `lrg_bone_pose_multiply()` keeps its translation-only additive meaning.

- **`LrgModelAnimator`** (`graphics/lrg-model-animator.h`): one animator per
  shared model, one `LrgModelAnimState` per actor (embed by value, init with
  `lrg_model_anim_state_reset()`). `find_clip()` = exact, alias, then
  boundary suffix (`|` beats `_`). Repair raylib's 31-byte clip names with
  `set_clip_names_from_info()`. `play()` of the current clip does not
  restart. Call `apply()` right before drawing each actor; it re-skins only
  when (clip, frame, previous clip/frame, 64-level blend) changes. Draw with
  `draw_masked[_ex]()` and a mask from `build_node_mask()`.

- **`LrgStaticBatch`** (`graphics/lrg-static-batch.h`): CPU-merges static
  meshes (`add_mesh`, `add_grl_mesh`, `add_model`) into chunks per
  (material, layer) of at most 65535 vertices, splitting big meshes by
  triangle; normals use the inverse transpose, mirrors flip winding. Merge
  is headless; `upload()` then `draw (layer_mask)` need GL. `add_model()`
  keys materials by albedo texture id and borrows the texture (keep the
  model alive).

- **`LrgBillboardBatch`** (`graphics/lrg-billboard-batch.h`): camera-facing
  textured quads (sprite "flats": trees, NPCs, monsters). Records only;
  quads are rebuilt from the camera position each `draw()` and emitted
  through rlgl grouped by material (one bind per texture). Axis-Y mode
  (default) stays upright; spherical mode reads the camera basis from the
  modelview matrix. An alpha-test shader (cutoff 0.5, 0 = plain blend)
  keeps transparent texels out of the depth buffer. `get_corners()` is
  headless and returns exactly the drawn quad.

- **`LrgTerrain`** (`graphics/lrg-terrain.h`): chunked heightfield for
  streamed worlds. Chunks `(cx, cz)` hold `(res+1)²` heights plus one
  material and one `LrgTerrainUvVariant` (rotate 90 / flip U / flip V)
  per cell. `height_at()` is bilinear, world coordinates, FALSE outside
  loaded chunks. Meshes are built lazily per material (≤65535 vertices,
  4 vertices per cell, CCW from above), chunk-local and inspectable;
  normals difference across loaded neighbours. `set_origin()` (double)
  is applied as the model matrix at draw time, so moving it re-uploads
  nothing. `set_texture_repeat (N)` spans a texture over N×N cells.
  On GL 3.3 chunks live in fixed-size slots of shared buffer pages and
  draw with one `glDrawElementsBaseVertex()` per mesh, sending the exact
  uniforms `DrawMesh()` would (pixel-identical, `tests/test-terrain-render.c`);
  `LRG_TERRAIN_DRAW=meshes` forces the old one-`Mesh`-each path.

- **`LrgSkyDome`** (`graphics/lrg-sky-dome.h`): camera-centred sky drawn
  first in 3D mode (depth test/write and culling off, then restored).
  Gradient ground→horizon→zenith by sin(elevation); a horizon band as a
  cylinder with one wrapped texture or two 180° halves (azimuth 0 = -Z,
  90 = +X, u grows with azimuth); sun disc + halo. `set_time_of_day()`
  interpolates sorted, cyclic keyframes (zenith, horizon, sun colours)
  and moves the sun (+X at 6, tilted noon, -X at 18). Geometry, colours
  and `get_band_uv()` are headless.

- **`LrgLightSet`** (`graphics/lrg-light-set.h`): forward lighting for
  `DrawMesh()` geometry. Ambient + one directional + point lights;
  `select (camera)` (headless) keeps the 16 (`set_max_active`) nearest
  by distance to the light's sphere, ties to the lower id. `get_shader()`
  (GLSL 330, raylib default names) goes to
  `lrg_static_batch_set_shader()` / `lrg_terrain_set_shader()`; it is
  NULL without GL or on compile failure (stay on the default shader).
  `apply (camera)` selects and uploads uniforms once per frame. Light
  positions are uploaded relative to `set_origin()` to match an
  origin-relative terrain. Optional alpha cutout. Optional distance fog
  (`set_fog()`: linear / exponential / uniform / height, colour alpha
  caps it) in the same shader and in lit billboard batches;
  `sample_fog()` is the headless twin. Release the shader before the
  window closes.

- **Weather rendering** (`weather/`): effects have a space
  (`LRG_WEATHER_SPACE_SCREEN` pixels, default; `..._WORLD` world units
  in a box around the camera, particles wrap so the camera never
  escapes them) and three passes: `render()` (2D), `render_world
  (camera)` inside 3D mode, `render_overlay (w, h)` after it (fog veil,
  lightning flash). `set_space()` resets unit-dependent settings to
  that space's defaults. `LrgFog` feeds an `LrgLightSet`
  (`lrg_fog_apply()`, `lrg_weather_manager_apply_fog()` crossfades);
  `LrgLightning` has a flash-level curve and optional bolts. Built-in
  effects draw nothing headless.

- **`LrgCollisionMesh`** (`physics/lrg-collision-mesh.h`): 3D triangle
  soup in a binned-SAH BVH plus transformed instances (doors, platforms).
  Double-sided ray casts, sphere/capsule sweeps by conservative
  advancement (no tunnelling), strict capsule overlap. A touching
  triangle only blocks motion that goes deeper. Deterministic.
- **`LrgCharacterController`** (`physics/lrg-character-controller.h`):
  Unity-style capsule move-and-slide on a collision mesh and optional
  terrain `LrgHeightFunc`: depenetration, wall sliding, step climbing
  (retry raised, keep when landing on a walkable face within a step),
  slope limit, ground snapping. Gravity and speeds stay with the caller.
- **`LrgDynamicsWorld`** (`physics/lrg-dynamics.h`): bounded 3D spheres and
  infinite planes. Mass, a diagonal inertia (solid sphere, or a box tensor
  that does not change the sphere contact), joint anchor/axis frames with
  linear and angular limits, sphere-sphere and sphere-plane contacts, a
  fixed substep cap, sleep, freeze, bounds eviction, and
  `lrg_bone_pose_compose()` for skeleton poses. This is not a ragdoll and
  it does not change the 2D `LrgRigidBody` collision callback. See
  `docs/modules/physics/dynamics.org`.

- **World look** (`graphics/lrg-terrain-detail.h`, `lrg-water-surface.h`,
  `lrg-grass-field.h`, `lrg-tree-mesh.h`, `lrg-horizon-ring.h`,
  `postprocess/effects/lrg-heat-haze.h`): landform noise to apply where
  heights are made (collision then matches), Gerstner water with a
  captured-frame screen-space reflection/refraction and shore foam,
  hash-placed instanced grass (same cell = same blades, density only
  adds), seeded low-poly tree meshes for an `LrgStaticBatch`, a
  distant-terrain ring drawn with a light set's shader (fog = aerial
  haze), and a horizon heat haze. All hashing is in
  `graphics/lrg-hash-noise-private.h`; lit pieces read the bound light
  set. See `docs/modules/graphics/world-look.org`.

See `docs/modules/physics/wall-set.org`,
`docs/modules/physics/collision-mesh.org`,
`docs/modules/physics/character-controller.org`,
`docs/modules/physics/dynamics.org`,
`docs/modules/core/asset-manager.org` (Models and animations),
`docs/modules/graphics/gltf-info.org`,
`docs/modules/graphics/model-animator.org` and
`docs/modules/graphics/static-batch.org`,
`docs/modules/graphics/billboard-batch.org`,
`docs/modules/graphics/terrain.org`,
`docs/modules/graphics/sky-dome.org`,
`docs/modules/graphics/light-set.org`,
`docs/modules/weather/index.org`.

## Architecture Overview

Libregnum uses a layered GObject architecture with three primary patterns:

1. **Interfaces** (`G_DECLARE_INTERFACE`) - Implement for custom backends/plugins
2. **Derivable Types** (`G_DECLARE_DERIVABLE_TYPE`) - Subclass for custom game behavior
3. **Final Types** (`G_DECLARE_FINAL_TYPE`) - Use directly as data containers/managers

### GObject Interfaces

Interfaces define contracts for pluggable implementations. Implement these when you need custom backends or behavior.

| Interface | Location | Purpose | Key Methods |
|-----------|----------|---------|-------------|
| `LrgVRService` | `src/vr/lrg-vr-service.h` | VR backend abstraction | `initialize`, `shutdown`, `poll_events`, `get_hmd_pose`, `submit_frame` |
| `LrgSteamService` | `src/steam/lrg-steam-service.h` | Steam SDK abstraction | `init`, `shutdown`, `run_callbacks`, `is_available` |
| `LrgSaveable` | `src/save/lrg-saveable.h` | Save/load persistence | `get_save_id`, `save`, `load` |
| `LrgModable` | `src/mod/lrg-modable.h` | Mod lifecycle hooks | `mod_init`, `mod_shutdown`, `mod_get_info` |
| `LrgScriptable` | `src/scripting/lrg-scriptable.h` | Script exposure control | `get_script_methods`, `get_property_access` |
| `LrgDrawable` | `src/graphics/lrg-drawable.h` | Rendering interface | `draw`, `get_bounds` |
| `LrgShadowCaster` | `src/lighting/lrg-shadow-caster.h` | 2D shadow casting | `get_edges`, `is_opaque`, `get_shadow_opacity` |
| `LrgDemoGatable` | `src/demo/lrg-demo-gatable.h` | Demo content gating | `get_content_id`, `is_demo_content`, `get_unlock_message` |
| `LrgSceneSerializer` | `src/scene/lrg-scene-serializer.h` | Scene format handlers | `load_from_file`, `save_to_file` |

**Content Provider Interfaces** (`src/mod/lrg-providers.h`) - For mods providing content:

| Interface | Purpose |
|-----------|---------|
| `LrgEntityProvider` | Provide custom entity GTypes |
| `LrgItemProvider` | Provide item definitions |
| `LrgSceneProvider` | Provide scene objects |
| `LrgDialogProvider` | Provide dialog trees |
| `LrgQuestProvider` | Provide quest definitions |
| `LrgAIProvider` | Provide behavior tree node GTypes |
| `LrgCommandProvider` | Provide console commands |
| `LrgLocaleProvider` | Provide localization data |

### Derivable Type Hierarchies

These are base classes designed for subclassing. Override virtual methods to customize behavior.

```
GObject
│
├── LrgWidget (src/ui/lrg-widget.h)
│   │   vfuncs: draw(), measure(), handle_event()
│   └── LrgContainer (src/ui/lrg-container.h)
│           vfunc: layout_children()
│
├── LrgComponent (src/ecs/lrg-component.h)
│       vfuncs: attached(), detached(), update(delta)
│
├── LrgBTNode (src/ai/lrg-bt-node.h)
│   │   vfuncs: tick(blackboard, delta), reset(), abort()
│   ├── LrgBTComposite (src/ai/lrg-bt-composite.h)
│   └── LrgBTDecorator (src/ai/lrg-bt-decorator.h)
│
├── LrgCamera (src/graphics/lrg-camera.h)
│   │   vfuncs: begin(), end(), world_to_screen(), screen_to_world()
│   ├── LrgCamera2D (src/graphics/lrg-camera2d.h)
│   └── LrgCamera3D (src/graphics/lrg-camera3d.h)
│
├── LrgLight2D (src/lighting/lrg-light2d.h)
│       vfuncs: render(), is_visible(), update(delta), calculate_shadows()
│
├── LrgWeatherEffect (src/weather/lrg-weather-effect.h)
│       vfuncs: activate(), deactivate(), update(delta), render(), set_intensity()
│
├── LrgTransition (src/transition/lrg-transition.h)
│       vfuncs: initialize(), start(), update(delta), render(), reset()
│
├── LrgPostEffect (src/postprocess/lrg-post-effect.h)
│       vfuncs: initialize(), shutdown(), apply(), resize(), get_name()
│
├── LrgTrigger2D (src/trigger2d/lrg-trigger2d.h)
│       vfuncs: test_point(), get_bounds(), get_shape()
│
├── LrgTweenBase (src/tween/lrg-tween-base.h)
│       vfuncs: start(), stop(), pause(), resume(), update(delta), reset()
│
├── LrgAnalyticsBackend (src/analytics/lrg-analytics-backend.h)
│       vfuncs: send_event(), flush(), is_enabled()
│
├── LrgProceduralAudio (src/audio/lrg-procedural-audio.h)
│       vfunc: generate(buffer, frame_count)
│
├── LrgAchievement (src/achievement/lrg-achievement.h)
│       vfuncs: check_unlock(), on_unlocked()
│
├── LrgShape (src/shapes/lrg-shape.h)
│   ├── LrgShape2D (src/shapes/lrg-shape2d.h)
│   └── LrgShape3D (src/shapes/lrg-shape3d.h)
│
├── LrgGameState (src/gamestate/lrg-game-state.h)
│       vfuncs: enter(), exit(), update(delta)
│
└── LrgIKSolver (src/animation/lrg-ik-solver.h)
        vfunc: solve()
```

### Singleton Managers

Access via `*_get_default()`. These are application-wide managers.

| Manager | Location | Access Function | Purpose |
|---------|----------|-----------------|---------|
| `LrgEngine` | `src/core/` | `lrg_engine_get_default()` | Central engine hub, subsystem coordination |
| `LrgAudioManager` | `src/audio/` | `lrg_audio_manager_get_default()` | Audio playback, volume channels |
| `LrgInputManager` | `src/input/` | `lrg_input_manager_get_default()` | Keyboard, mouse, gamepad input |
| `LrgTheme` | `src/ui/` | `lrg_theme_get_default()` | UI theming and styling |
| `LrgSaveManager` | `src/save/` | `lrg_save_manager_get_default()` | Save/load game management |
| `LrgModManager` | `src/mod/` | `lrg_mod_manager_get_default()` | Mod loading and lifecycle |
| `LrgEconomyManager` | `src/economy/` | `lrg_economy_manager_get_default()` | Economy/trading simulation |
| `LrgLocalization` | `src/i18n/` | `lrg_localization_get_default()` | I18N and localization |
| `LrgTweenManager` | `src/tween/` | `lrg_tween_manager_get_default()` | Tween update coordination |
| `LrgTransitionManager` | `src/transition/` | `lrg_transition_manager_get_default()` | Scene transitions |
| `LrgWeatherManager` | `src/weather/` | `lrg_weather_manager_get_default()` | Weather effects, day/night |
| `LrgLightingManager` | `src/lighting/` | `lrg_lighting_manager_get_default()` | 2D lighting system |
| `LrgTriggerManager` | `src/trigger2d/` | `lrg_trigger_manager_get_default()` | 2D trigger zones |
| `LrgAchievementManager` | `src/achievement/` | `lrg_achievement_manager_get_default()` | Local achievements |
| `LrgAnalytics` | `src/analytics/` | `lrg_analytics_get_default()` | Event tracking, telemetry |
| `LrgConsent` | `src/analytics/` | `lrg_consent_get_default()` | GDPR consent management |
| `LrgPhotoMode` | `src/photomode/` | `lrg_photo_mode_get_default()` | Photo mode, screenshots |
| `LrgDemoManager` | `src/demo/` | `lrg_demo_manager_get_default()` | Demo content gating |
| `LrgFontManager` | `src/text/` | `lrg_font_manager_get_default()` | Font loading, fallbacks |
| `LrgProfiler` | `src/debug/` | `lrg_profiler_get_default()` | Performance profiling |
| `LrgDebugConsole` | `src/debug/` | `lrg_debug_console_get_default()` | Debug command console |
| `LrgDebugOverlay` | `src/debug/` | `lrg_debug_overlay_get_default()` | Debug visualization |
| `LrgInspector` | `src/debug/` | `lrg_inspector_get_default()` | Object inspection |
| `LrgCrashReporter` | `src/crash/` | `lrg_crash_reporter_get_default()` | Crash capture/reporting |
| `LrgTutorialManager` | `src/tutorial/` | `lrg_tutorial_manager_get_default()` | Tutorial progression |

## When to Subclass

### Custom UI Widgets

Subclass `LrgWidget` or `LrgContainer`:

```c
G_DECLARE_FINAL_TYPE (MyWidget, my_widget, MY, WIDGET, LrgWidget)

static void
my_widget_draw (LrgWidget *widget)
{
    /* Custom rendering */
}

static void
my_widget_class_init (MyWidgetClass *klass)
{
    LrgWidgetClass *widget_class = LRG_WIDGET_CLASS (klass);
    widget_class->draw = my_widget_draw;
}
```

### Custom ECS Components

Subclass `LrgComponent`:

```c
G_DECLARE_FINAL_TYPE (HealthComponent, health_component, GAME, HEALTH_COMPONENT, LrgComponent)

static void
health_component_update (LrgComponent *component, gfloat delta)
{
    HealthComponent *self = GAME_HEALTH_COMPONENT (component);
    /* Regeneration, poison damage, etc. */
}

static void
health_component_class_init (HealthComponentClass *klass)
{
    LrgComponentClass *comp_class = LRG_COMPONENT_CLASS (klass);
    comp_class->update = health_component_update;
}
```

### Custom AI Behaviors

Subclass `LrgBTNode` (or `LrgBTLeaf` for actions):

```c
static LrgBTStatus
patrol_node_tick (LrgBTNode *node, LrgBlackboard *bb, gfloat delta)
{
    /* Check patrol waypoints, move agent */
    return LRG_BT_STATUS_RUNNING;
}
```

### Custom Audio Synthesis

Subclass `LrgProceduralAudio`:

```c
static void
synth_generate (LrgProceduralAudio *audio, gfloat *buffer, gint frames)
{
    /* Fill buffer with generated samples */
}
```

### Custom Post-Processing Effects

Subclass `LrgPostEffect`; the full walkthrough (shader compile, fullscreen draw, prewarm, registering the type for `.rpost`) is in `docs/modules/postprocess/post-effect.org#post-effect-custom`.

### Custom Weather Effects

Subclass `LrgWeatherEffect` and override the passes you need
(`render` 2D, `render_world` 3D, `render_overlay` screen after 3D):

```c
static void
sandstorm_render_world (LrgWeatherEffect *effect,
                        const GrlVector3 *camera_position)
{
    /* Render sand particles around the camera */
}
```

### Custom Achievements

Subclass `LrgAchievement` for complex unlock conditions:

```c
static gboolean
speedrun_check_unlock (LrgAchievement *achievement)
{
    /* Check if level completed under time limit */
    return elapsed_time < 300.0f;
}
```

## When to Implement Interfaces

### LrgSaveable - For Persistent State

Implement on objects that need save/load support:

```c
static const gchar *
my_object_get_save_id (LrgSaveable *saveable)
{
    return "my-unique-id";
}

static gboolean
my_object_save (LrgSaveable *saveable, LrgSaveContext *ctx, GError **error)
{
    MyObject *self = MY_OBJECT (saveable);
    lrg_save_context_write_int (ctx, "health", self->health);
    return TRUE;
}

static gboolean
my_object_load (LrgSaveable *saveable, LrgSaveContext *ctx, GError **error)
{
    MyObject *self = MY_OBJECT (saveable);
    self->health = lrg_save_context_read_int (ctx, "health");
    return TRUE;
}
```

### LrgModable - For Mod Entry Points

Implement as your mod's main class:

```c
static void
my_mod_init (LrgModable *modable, LrgEngine *engine)
{
    LrgRegistry *registry = lrg_engine_get_registry (engine);
    lrg_registry_register (registry, "custom-enemy", MY_TYPE_ENEMY);
}
```

### LrgDrawable - For Custom Renderables

Implement on objects that draw themselves:

```c
static void
my_entity_draw (LrgDrawable *drawable)
{
    MyEntity *self = MY_ENTITY (drawable);
    grl_draw_texture (self->texture, self->x, self->y, WHITE);
}
```

### LrgShadowCaster - For 2D Shadow Casting

Implement on objects that cast shadows:

```c
static GPtrArray *
wall_get_edges (LrgShadowCaster *caster)
{
    /* Return array of LrgEdge representing shadow-casting edges */
}
```

### LrgDemoGatable - For Demo Content Gating

Implement on content that should be restricted in demo mode:

```c
static const gchar *
level_get_content_id (LrgDemoGatable *gatable)
{
    return "level-5";  /* Unique content identifier */
}

static gboolean
level_is_demo_content (LrgDemoGatable *gatable)
{
    Level *self = GAME_LEVEL (gatable);
    return self->level_number <= 3;  /* First 3 levels in demo */
}
```

## Testing

Tests use GLib testing framework. For memory-correctness verification, two
targets automate detection across the 85-file test suite:

- `make test-sanitize` builds + runs under ASan+UBSan, isolated in
  `build/sanitize/` (sets `G_SLICE=always-malloc` + `G_DEBUG=gc-friendly` and
  `detect_leaks=1`). The separate build dir means no `make clean` is needed
  and a normal `make test` run is unaffected.
- `make test-valgrind` runs the suite under valgrind `--leak-check=full`
  against a plain (non-instrumented) debug build, using
  `tests/valgrind.supp`. It excludes the `test-scripting*` binaries, which
  `dlopen` CPython/GJS and emit benign leak noise.
- Both run their binaries in parallel (`VALGRIND_JOBS` / `SANITIZE_JOBS`,
  default `nproc`) through `build-aux/run-tests-parallel.sh`, one log per
  binary under `tests/build/<mode>/tests/logs/`. The runner supports GNU
  parallel, moreutils parallel (different syntax, detected from `--version`)
  and `xargs -P`; keep it working with all three
  (`tests/test-run-tests-parallel.sh`). Never gate on a serial valgrind run.
- `run-valgrind` sets `LRG_TEST_MEMCHECK=1`: a test that times itself or
  renders minutes of output does less under it (see `test-broadphase`,
  `test-music-demo`), since valgrind is 30-50x slower. Only definite leaks
  fail the run; llvmpipe JIT frames are suppressed with `obj:???` (object-less
  frames only).
- UI ownership: `lrg_container_add_child()` (and `insert_child_at`,
  `lrg_tab_view_add_tab`) take their own reference; `LrgWidget` is a plain
  GObject, not floating. Unref a widget you created after adding it.
- `json_node_init_array/object()` add a reference to the container; for a
  fresh array or object use `json_node_take_*()` or `json_object_set_*_member()`.

Any ASan/UBSan report or valgrind "definite leak" is a real defect — file it;
do not add a suppression to `tests/valgrind.supp` unless confirmed benign.
See `docs/building.org` § "Testing & Memory Checking".

### GPU tests, editor runs and screenshots (isolated Xvfb)

Never open a window on the developer's desktop session. Every GPU test, `make test`
run that needs a display, hand-started `lrgeditor`, example and screenshot goes through
`build-aux/xrun.sh`, which gives the command a private display set up correctly:

- a free Xvfb display (`xvfb-run -a`) with a **1920x1200** screen;
- `-noreset` (without it Xvfb resets when its last client disconnects and the next window
  in the same process fails with "X11: Failed to open display");
- `WAYLAND_DISPLAY` unset and `XDG_SESSION_TYPE=x11`, so GLFW uses X11;
- a short, empty `XDG_RUNTIME_DIR` (IPC socket paths must fit 107 bytes);
- throwaway `XDG_CONFIG_HOME`/`XDG_DATA_HOME`/`XDG_CACHE_HOME`, so a run never reads or
  rewrites `~/.config/libregnum/editor.yaml` (a saved dock layout or theme from a dev run
  silently changes what later runs show). `-k` keeps the real dirs when you need them.

```bash
build-aux/xrun.sh make test                                  # whole suite with a display
build-aux/xrun.sh -t 300 tests/build/release/tests/test-pbr  # one GPU suite, 5 min limit
build-aux/xrun.sh build/release/lrgeditor --width 1920 --height 1080 ~/games/demo
```

**Screenshot size: 1920x1080.** Editor and example screenshots (visual checks, docs,
reports) are taken at 1920x1080 inside the 1920x1200 screen: start the editor with
`--width 1920 --height 1080`, open example windows at 1920x1080 (or use the example's
`--screenshot FILE --frames N` option where it has one). Smaller windows squash the
panels and make the shot useless for judging layout.

An editor screenshot from a script, run as one command under `build-aux/xrun.sh`:

```bash
#!/bin/bash
# shot.sh THEME OUT.png PROJECT (run: build-aux/xrun.sh -t 300 ./shot.sh catppuccin-latte out.png ~/games/demo)
set -euo pipefail
mkdir -p "${XDG_CONFIG_HOME}/libregnum"
printf 'theme: %s\n' "${1}" > "${XDG_CONFIG_HOME}/libregnum/editor.yaml"   # dark/light theme
build/release/lrgeditor --width 1920 --height 1080 "${3}" &
for _ in $(seq 60); do build/release/lrgeditorctl get info >/dev/null 2>&1 && break; sleep 0.5; done
build/release/lrgeditorctl create node Crate --primitive cube location=0,0.5,0  # set up the scene/tool state
sleep 1                                                                         # let a few frames draw
build/release/lrgeditorctl screenshot "${2}" --window    # whole window; without --window: viewport only
build/release/lrgeditorctl quit --force                  # throwaway project only
wait
```

- Shoot every new editor tool in a dark theme (`catppuccin-mocha`) and a light one
  (`catppuccin-latte`), then **look at the images** and fix what is off (clipped labels,
  overflowing rows, unreadable colours) before calling the work done.
- Software GL (llvmpipe) under Xvfb: frame rates in shots are meaningless; colours,
  layout and lighting are not. Keep FPS counters out of doc images where possible.
- Doc images live next to their pages: `docs/examples/images/<example>.png`,
  `docs/editor/images/<tool>.png`. Scratch shots go in your scratch directory, not the repo.

Tests use GLib testing framework:

```c
static void
test_registry_register (RegistryFixture *fixture,
                        gconstpointer    user_data)
{
    lrg_registry_register (fixture->registry, "test", TEST_TYPE_OBJECT);
    g_assert_true (lrg_registry_is_registered (fixture->registry, "test"));
}

int main (int argc, char *argv[])
{
    g_test_init (&argc, &argv, NULL);
    g_test_add ("/registry/register", RegistryFixture, NULL,
                fixture_set_up, test_registry_register, fixture_tear_down);
    return g_test_run ();
}
```

Run with: `make test`

### Headless Environment Testing

`tests/lrg-test-guard.c` is linked into every test and runs before `main()`. On a live session (`WAYLAND_DISPLAY` is set) it unsets both display variables, so a test started by hand skips its window cases instead of opening on somebody's desktop; it tells GLFW to use X11 only, because libwayland tries `$XDG_RUNTIME_DIR/wayland-0` even with the variable unset; and it turns the user's asset cache off. Run window cases through `build-aux/xrun.sh`, which provides a private X server and a throwaway cache. Never work around the guard.

For tests that require display or audio (graphics, procedural audio), use skip macros:

```c
/* Skip if no display available (CI/headless) */
#define SKIP_IF_NO_DISPLAY() \
    do { \
        if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL) \
        { \
            g_test_skip ("No display available (headless environment)"); \
            return; \
        } \
    } while (0)

/* Skip if resource creation failed (e.g., no audio device) */
#define SKIP_IF_NULL(ptr) \
    do { \
        if ((ptr) == NULL) \
        { \
            g_test_skip ("Resource not available"); \
            return; \
        } \
    } while (0)

static void
test_procedural_audio_new (void)
{
    g_autoptr(LrgProceduralAudio) audio = NULL;

    SKIP_IF_NO_DISPLAY ();

    audio = lrg_procedural_audio_new (44100, 1);
    SKIP_IF_NULL (audio);

    g_assert_cmpuint (lrg_procedural_audio_get_sample_rate (audio), ==, 44100);
}
```

### Warning Levels in Tests

GTest treats `g_warning()` as fatal by default. For expected failure paths that return FALSE/NULL, use `lrg_debug` instead of `lrg_warning` to avoid test failures:

```c
/* Good - use debug for expected failures */
if (sound == NULL)
{
    lrg_log_debug ("Failed to convert wave - audio device unavailable");
    return FALSE;
}

/* Bad - warning becomes fatal in tests */
if (sound == NULL)
{
    lrg_log_warning ("Failed to convert wave");  /* Test fails! */
    return FALSE;
}
```

## Logging

Per-module log domains:

```c
#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_CORE
#include "lrg-log.h"

lrg_debug (LRG_LOG_DOMAIN_CORE, "Debug message: %s", value);
lrg_info (LRG_LOG_DOMAIN_CORE, "Info message");
lrg_warning (LRG_LOG_DOMAIN_CORE, "Warning: %d", code);
```

Enable debug output: `G_MESSAGES_DEBUG=Libregnum-Core ./my-app`

## Error Handling

Use GError pattern:

```c
g_autoptr(GError) error = NULL;

if (!lrg_engine_startup (engine, &error))
{
    lrg_warning (LRG_LOG_DOMAIN_CORE, "Startup failed: %s", error->message);
    return FALSE;
}
```

Error domains:
- `LRG_ENGINE_ERROR` - Engine errors
- `LRG_DATA_LOADER_ERROR` - Data loading errors
- `LRG_ASSET_PACK_ERROR` - Asset pack loading errors
- `LRG_MOD_ERROR` - Mod system errors
- `LRG_SAVE_ERROR` - Save/load errors
- `LRG_NET_ERROR` - Network errors
- `LRG_REPLAY_ERROR` - Replays and rollback sessions (`DISCONNECTED`: the session is over)
- `LRG_ANALYTICS_ERROR` - Analytics errors
- `LRG_ACHIEVEMENT_ERROR` - Achievement errors
- `LRG_PHOTO_MODE_ERROR` - Photo mode errors
- `LRG_WORKSHOP_ERROR` - Steam Workshop errors
- `LRG_DEMO_ERROR` - Demo mode errors
- `LRG_VR_ERROR` - VR errors

## Files to Reference for Patterns

### GObject Patterns

| Pattern | File |
|---------|------|
| Derivable GObject with signals | `src/core/lrg-engine.h/.c` |
| Derivable GObject with virtual method | `src/audio/lrg-procedural-audio.h/.c` |
| Final GObject with properties | `src/core/lrg-registry.h/.c` |
| GObject wrapper for graylib type | `src/audio/lrg-wave-data.h/.c` |
| Interface definition (`G_DECLARE_INTERFACE`) | `src/vr/lrg-vr-service.h/.c` |
| Interface implementation | `src/vr/lrg-vr-stub.h/.c` |
| Multiple interfaces on one class | `src/achievement/lrg-achievement-manager.c` |
| Singleton manager pattern | `src/analytics/lrg-analytics.h/.c` |

### Architecture Patterns

| Pattern | File |
|---------|------|
| Widget hierarchy (UI) | `src/ui/lrg-widget.h`, `src/ui/lrg-container.h` |
| Component hierarchy (ECS) | `src/ecs/lrg-component.h` |
| Behavior tree nodes (AI) | `src/ai/lrg-bt-node.h`, `src/ai/lrg-bt-composite.h` |
| Camera hierarchy | `src/graphics/lrg-camera.h`, `src/graphics/lrg-camera3d.h` |
| Effect base classes | `src/postprocess/lrg-post-effect.h`, `src/weather/lrg-weather-effect.h` |
| Transition base class | `src/transition/lrg-transition.h` |
| Trigger base class | `src/trigger2d/lrg-trigger2d.h` |
| Backend abstraction | `src/analytics/lrg-analytics-backend.h` |

### System Patterns

| Pattern | File |
|---------|------|
| Resource pack loading | `src/core/lrg-asset-pack.h/.c` |
| Async with libdex | `src/core/lrg-data-loader.c` |
| Quaternion/3D rotation | `src/graphics/lrg-camera3d.h/.c` |
| ECS transform component | `src/ecs/components/lrg-transform-component.h/.c` |
| Content gating (demo) | `src/demo/lrg-demo-gatable.h/.c` |
| GDPR consent handling | `src/analytics/lrg-consent.h/.c` |
| Mod provider interfaces | `src/mod/lrg-providers.h` |
| Steam integration | `src/steam/lrg-steam-client.h/.c` |

### Testing Patterns

| Pattern | File |
|---------|------|
| GTest with fixtures | `tests/test-registry.c` |
| Headless-safe tests | `tests/test-procedural-audio.c` |
| Skip macros for CI | `tests/test-graphics.c` |

### Build System

| Pattern | File |
|---------|------|
| Root Makefile | `Makefile` |
| Build configuration | `config.mk` |
| Build rules and helpers | `rules.mk` |
| pkg-config template | `libregnum.pc.in` |

### Dependencies

| Pattern | File |
|---------|------|
| graylib patterns | `deps/graylib/src/scene/grl-entity.h` |
| yaml-glib patterns | `deps/yaml-glib/src/yaml-gobject.h` |

## Template System

The template module provides ready-to-use game loop implementations for common game genres. Templates handle window creation, input setup, camera management, physics, and rendering so developers can focus on game-specific logic.

### Template Hierarchy

```
LrgGameTemplate (base)
├── LrgGame2DTemplate (virtual resolution, 2D camera)
│   ├── LrgShooter2DTemplate (derivable - projectiles, health)
│   │   ├── LrgTwinStickTemplate (final - dual analog)
│   │   └── LrgShmupTemplate (final - scrolling shooter)
│   ├── LrgPlatformerTemplate (derivable - gravity, jumping)
│   ├── LrgTopDownTemplate (derivable - 4/8-way movement)
│   ├── LrgTycoonTemplate (derivable - grid building)
│   └── LrgRacing2DTemplate (derivable - top-down racing)
│
├── LrgGame3DTemplate (3D camera, mouse look)
│   ├── LrgFPSTemplate (derivable - WASD + mouse look)
│   ├── LrgThirdPersonTemplate (derivable - orbit camera)
│   └── LrgRacing3DTemplate (derivable - 3D racing)
│
├── LrgDeckbuilderTemplate (derivable - card game base)
│   ├── LrgDeckbuilderCombatTemplate (final - Slay the Spire-style)
│   └── LrgDeckbuilderPokerTemplate (final - Balatro-style)
│
└── LrgIdleTemplate (derivable - offline progress, prestige)
```

### Quick Start - Creating a Game

```c
/* Minimal platformer using template */
#include <libregnum.h>

int
main (int argc, char *argv[])
{
    g_autoptr(LrgPlatformerTemplate) game = NULL;

    game = g_object_new (LRG_TYPE_PLATFORMER_TEMPLATE,
                          "title", "My Platformer",
                          "virtual-width", 320,
                          "virtual-height", 240,
                          "gravity", 980.0f,
                          "jump-height", 64.0f,
                          NULL);

    return lrg_game_template_run (LRG_GAME_TEMPLATE (game), argc, argv);
}
```

### Subclassing Templates

Templates are designed for subclassing to add custom behavior:

```c
G_DECLARE_FINAL_TYPE (MyGame, my_game, MY, GAME, LrgPlatformerTemplate)

static void
my_game_on_landed (LrgPlatformerTemplate *platformer)
{
    /* Play landing sound */
    play_sound ("land.wav");
}

static void
my_game_draw_world (LrgGame2DTemplate *template)
{
    MyGame *self = MY_GAME (template);

    /* Draw tilemap, player, enemies */
    draw_tilemap (self->tilemap);
    draw_player (self);
}

static void
my_game_class_init (MyGameClass *klass)
{
    LrgPlatformerTemplateClass *platform_class;
    LrgGame2DTemplateClass *template_class;

    platform_class = LRG_PLATFORMER_TEMPLATE_CLASS (klass);
    platform_class->on_landed = my_game_on_landed;

    template_class = LRG_GAME_2D_TEMPLATE_CLASS (klass);
    template_class->draw_world = my_game_draw_world;
}
```

### Players in a Level (0.56.0)

`lrg_fps_template_set_level()` / `lrg_third_person_template_set_level()` bind a template's player to an entity of an `LrgWorld3D`; `level-steps`, `level-guns`, `level-grenades` and (third person) `level-body` say what of it is used. The shared half is `src/template/lrg-template-level.c` (private). With all off every number is as before (`/template/level/off-unchanged` has checksums taken from 0.55; never regenerate them): old code paths keep their mirrored controls. Docs: `docs/modules/template/level.org`.

### Template Key Features

| Template | Key Features |
|----------|--------------|
| `LrgGame2DTemplate` | Virtual resolution, letterboxing, 2D camera follow |
| `LrgPlatformerTemplate` | Gravity, jump, coyote time, wall slide/jump |
| `LrgTopDownTemplate` | 4-way/8-way movement, dash, stamina |
| `LrgShooter2DTemplate` | Projectiles, health, waves, score |
| `LrgTycoonTemplate` | Grid building, panning, time speed |
| `LrgRacing2DTemplate` | Vehicle physics, laps, checkpoints, boost |
| `LrgGame3DTemplate` | 3D camera, mouse look, pitch limits |
| `LrgFPSTemplate` | WASD movement, sprint, jump, weapons |
| `LrgThirdPersonTemplate` | Orbit camera, aim modes, dodge, stamina |
| `LrgRacing3DTemplate` | 3D vehicle physics, camera modes |
| `LrgDeckbuilderTemplate` | Deck, hand, discard, energy, turns |
| `LrgIdleTemplate` | Offline progress, prestige, automation |

### Template Virtual Methods

All templates provide virtual methods for customization:

```c
struct _LrgGame2DTemplateClass
{
    LrgGameTemplateClass parent_class;

    void (*draw_background) (LrgGame2DTemplate *self);
    void (*draw_world)      (LrgGame2DTemplate *self);
    void (*draw_ui)         (LrgGame2DTemplate *self);
    void (*update_camera)   (LrgGame2DTemplate *self, gdouble delta);

    gpointer _reserved[8];
};
```

### Render Interpolation

With a fixed timestep (default 1/60 s) `LrgGameTemplate` drives graylib's interpolation clock
(`grl-interpolation.h`; template property `interpolate`, default TRUE): `GrlEntity`/`LrgGameObject`,
`LrgTransformComponent`, `LrgShape2D`/`LrgShape3D` and `LrgCamera2D`/`LrgCamera3D` moved in
`fixed_update` are drawn between their last two simulated poses. Getters return the true state;
draw code uses the render getters (`grl_entity_get_render_pose()`,
`lrg_transform_component_get_render_transform()`, `lrg_shape3d_get_render_transform()`, ...).
Use `*_teleport()` / `*_reset_interpolation()` for warps and camera cuts, the per-object
`interpolate` property to opt out. A new interpolated type embeds a `GrlInterpolationTrack`,
captures its previous pose when `grl_interpolation_track_begin_write()` returns TRUE and stores
fields with `grl_interpolation_track_write_float()`. See
`docs/modules/template/templates/game-template.org` (Render Interpolation).

### Related Documentation

- Full template documentation: `docs/modules/template/index.org`
- Example games: `examples/game-*.c`

## Implementation Status

The library's core systems are implemented and the public API surface is
broad (see the module inventory above). A number of subsystems are still
scaffolded with `not yet implemented` paths — notably the MCP profiler/debug
tools and engine config/registry resources, the scene-serializer base class,
the Steam integration (currently a
no-op stub), VR frame submission, and Windows signal-based crash handling.
Treat the implementation-status checklist below as "API present," not
"production-hardened," and verify any subsystem you depend on.

MCP ECS and save tools now operate on registered engine worlds and the save
manager. YAML assets support validated loading and opt-in file monitoring;
reload signals replace cached definitions while existing references remain valid.
See `ROADMAP.md` for current completed work and remaining gaps.

### Library Statistics

| Metric | Count |
|--------|-------|
| Modules | 55+ |
| Header files | 310+ |
| GObject interfaces | 18 |
| Derivable types | 76 |
| Singleton managers | 25 |
| Final types | 182+ |
| Test files | 70+ |

### Core Systems
- [x] Engine singleton, Registry, DataLoader, AssetManager, AssetPack
- [x] Settings/Options system (Graphics, Audio, Controls, Gameplay)
- [x] Game state management (GameState, MainMenu, PauseMenu, LoadingScreen)
- [x] Crash reporting (CrashReporter, CrashDialog)

### Graphics & Rendering
- [x] Window, Renderer, Camera hierarchy (7 camera types)
- [x] Particle system (ParticleEmitter, ParticleSystem, ParticleForce)
- [x] Post-processing pipeline (PostProcessor, PostEffect, Bloom, ColorGrade, FXAA)
- [x] 2D lighting system (Light2D, PointLight2D, SpotLight2D, ShadowMap, Lightmap)
- [x] Weather system (Rain, Snow, Fog, Lightning, DayNightCycle, WeatherManager)
- [x] Video playback (VideoPlayer, VideoTexture, VideoSubtitles)

### Animation & Effects
- [x] Animation state machine (Skeleton, Animator, AnimationStateMachine, IKSolver)
- [x] Tweening/easing (Easing, Tween, TweenSequence, TweenParallel, TweenManager)
- [x] Scene transitions (Fade, Wipe, Dissolve, Slide, Zoom, Shader transitions)

### Game Systems
- [x] ECS (World, GameObject, Component, Transform, Sprite, Collider, Animator)
- [x] Input handling (Keyboard, Mouse, Gamepad, InputMap/Action/Binding)
- [x] UI widgets (8 widgets, 3 layouts, Theme, Canvas)
- [x] Tilemap, Dialog, Inventory, Quest systems
- [x] Save/Load, AI (Behavior Trees), Pathfinding (A*)
- [x] 2D trigger system (TriggerRect, TriggerCircle, TriggerPolygon, TriggerManager)
- [x] Tutorial system (TutorialStep, Tutorial, TutorialManager, Highlight)
- [x] Texture atlas / sprite sheet tools (AtlasPacker, SpriteSheet, NineSlice)

### Genre-Specific Systems
- [x] Economy/Resource system (Resource, Producer, Consumer, Market, EconomyManager)
- [x] Building/Placement system (BuildingDef, PlacementSystem, BuildGrid)
- [x] Vehicle/Driving system (Vehicle, VehicleController, Wheel, TrafficAgent, Road)
- [x] Idle game support (IdleCalculator, BigNumber, Prestige, UnlockTree, Automation)
- [x] Game templates (2D: Platformer, TopDown, Shooter, Shmup, Tycoon, Racing)
- [x] Game templates (3D: FPS, ThirdPerson, Racing3D)
- [x] Deckbuilder templates (Combat, Poker variants)

### Platform Integration
- [x] Steam SDK integration (SteamClient, Cloud, Achievements, Leaderboards, Workshop)
- [x] Analytics/telemetry (Analytics, AnalyticsEvent, Consent, AnalyticsBackend)
- [x] Local achievement system (Achievement, AchievementProgress, AchievementManager)
- [x] Photo mode (Screenshot, PhotoCameraController, PhotoMode)
- [x] Demo support (DemoGatable interface, DemoManager)
- [x] VR support (VRService interface, VRStub, VRComfort)
- [x] Accessibility features (colorblind modes, screen reader, subtitle manager)
- [x] Cross targets: Windows x86_64 (MinGW-w64, tests under Wine), Linux aarch64 (gcc + sysroot, tests under qemu), Android arm64-v8a (NDK clang, APKs); podman build containers (0.12.0)

### Infrastructure
- [x] I18N/Localization, Networking (NetServer, NetClient)
- [x] Mod system (ModManifest, Mod, ModLoader, ModManager, Provider interfaces)
- [x] Scripting (Python, GJS backends)
- [x] Debug tools (Profiler, DebugConsole, DebugOverlay, Inspector)
- [x] Rich text / font improvements (RichText, TextEffect, FontManager)

### Testing
- [x] 70+ test files covering all modules
- [x] Headless environment support (SKIP_IF_NO_DISPLAY macro)
- [x] GTest with TAP output
- [x] CI-friendly skip macros for hardware-dependent tests
