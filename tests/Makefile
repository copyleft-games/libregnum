# tests/Makefile - Libregnum Test Suite
#
# Copyright 2025 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Test suite using GLib testing framework (GTest).
#
# Usage:
#   make           - Build all tests
#   make run       - Build and run all tests
#   make test-X    - Build specific test (e.g., test-registry)
#   make clean     - Remove test binaries

# Include parent configuration
include ../config.mk
include ../rules.mk

# =============================================================================
# Test Configuration
# =============================================================================

# Test output directory
TEST_BUILDDIR := $(BUILDDIR)/tests

# Library paths (for linking and runtime)
LIBREGNUM_LIB := ../$(LIBOUTDIR)/$(LIB_SHARED)
LIBREGNUM_STATIC := ../$(LIBOUTDIR)/$(LIB_STATIC)

# Test CFLAGS
TEST_CFLAGS := $(BASE_CFLAGS) $(OPT_CFLAGS)
TEST_CFLAGS += -I../src
TEST_CFLAGS += -DLIBREGNUM_COMPILATION
# libdex and girepository only where they exist (not Windows; no libdex on
# Android): one missing module empties the whole pkg-config answer
LRG_TEST_DEX_PKG := $(if $(filter 1,$(HAS_LIBDEX)),libdex-1)
LRG_TEST_GIR_PKG := $(if $(filter windows android,$(TARGET_PLATFORM)),,girepository-2.0)
TEST_CFLAGS += $(shell $(PKG_CONFIG) --cflags glib-2.0 gobject-2.0 gio-2.0 $(LRG_TEST_DEX_PKG) json-glib-1.0 $(LRG_TEST_GIR_PKG))

# Add dependency include paths
TEST_CFLAGS += -I$(GRAYLIB_DIR)/src
TEST_CFLAGS += -I$(GRAYLIB_DIR)/deps/raylib/src
TEST_CFLAGS += -I$(YAMLGLIB_DIR)/src

# Test LDFLAGS
TEST_LDFLAGS := -L../$(LIBOUTDIR)
TEST_LDFLAGS += -Wl,-rpath,'$$ORIGIN/../$(LIBOUTDIR)'

# Every test binary links lrg-test-guard.o: its constructor sets
# LRG_EXTERNAL_EDITOR=none before main(), so no test can open an editor
# window, whether it is run by `make run` or by hand.
TEST_GUARD_OBJ := $(TEST_BUILDDIR)/lrg-test-guard.o
TEST_LDFLAGS += $(TEST_GUARD_OBJ)

# Test libraries (graylib and yaml-glib are embedded in libregnum)
TEST_LIBS := -l$(LIB_NAME)
TEST_LIBS += $(shell $(PKG_CONFIG) --libs glib-2.0 gobject-2.0 gio-2.0 $(LRG_TEST_DEX_PKG) $(LRG_TEST_GIR_PKG) json-glib-1.0)
TEST_LIBS += $(PYTHON_LIBS) $(GJS_LIBS)
# libregnum.dll imports graylib (with raylib) and yaml-glib from their DLLs
# instead of embedding them as liblibregnum.so does, so a test calling them
# links them itself
ifeq ($(TARGET_PLATFORM),windows)
TEST_LIBS += -L$(GRAYLIB_BUILDDIR)/lib -lgraylib -L$(YAMLGLIB_BUILDDIR)/$(DEP_BUILD_TYPE) -lyaml-glib-1.0
endif
TEST_LIBS += -lm
# Link sanitizers into the test binaries when SANITIZE/ASAN/UBSAN is active
# (SANITIZER_LIBS is empty for a normal build, so this is a no-op then).
TEST_LIBS += $(SANITIZER_LIBS)

# =============================================================================
# Test Sources
# =============================================================================

# Test source files
TEST_SOURCES := \
	test-gameplay-utilities.c \
	test-engine.c \
	test-random-stream.c \
	test-cpu-affinity.c \
	test-platform.c \
	test-args-file.c \
	test-input-merge.c \
	test-touch.c \
	test-timer-manager.c \
	test-replay.c \
	test-rollback.c \
	test-rollback-session.c \
	test-udp-transport.c \
	test-secure-link.c \
	test-relay.c \
	test-fan-out.c \
	test-electric-net.c \
	test-vehicle-rollback.c \
	test-vehicle-net.c \
	test-ground-net.c \
	test-life-net.c \
	test-nat-traversal.c \
	test-lrgrelay.c \
	test-lag-compensator.c \
	test-audio-mixer.c \
	test-nav-mesh.c \
	test-nav-poly-mesh.c \
	test-nav-level.c \
	test-atlas-packing.c \
	test-registry.c \
	test-data-loader.c \
	test-math3d.c \
	test-debug-draw.c \
	test-data-loader-composite.c \
	test-format-writers.c \
	test-render-layers.c \
	test-level-runtime.c \
	test-entity3d.c \
	test-world3d-renderer.c \
	test-world3d-components.c \
	test-level-instantiate-3d.c \
	test-material.c \
	test-look.c \
	test-shader-asset.c \
	test-shader-graph.c \
	test-pbr.c \
	test-environment.c \
	test-reflection-probe.c \
	test-ssao.c \
	test-decal.c \
	test-mesh-simplify.c \
	test-lod.c \
	test-post-stack.c \
	test-post-cpu.c \
	test-render-pipeline.c \
	test-render-quality.c \
	test-ray-tracing.c \
	test-photoreal.c \
	test-glass.c \
	test-wet-weather.c \
	test-lamps.c \
	test-level-look.c \
	test-shape.c \
	test-broadphase.c \
	test-physics-solver.c \
	test-joint.c \
	test-ragdoll.c \
	test-physics-bodies.c \
	test-cloth.c \
	test-fracture.c \
	test-fracture-shapes.c \
	test-nav-bake.c \
	test-nav-agent.c \
	test-bt-asset.c \
	test-logic-machine.c \
	test-particle-asset.c \
	test-gpu-particles.c \
	test-weather-asset.c \
	test-terrain-asset.c \
	test-mixer-asset.c \
	test-rule-tile.c \
	test-tiled.c \
	test-world-ui.c \
	test-actor-mover.c \
	test-slot-set.c \
	test-beam.c \
	test-frame-export.c \
	test-screenshot-frames.c \
	test-world-adapter.c \
	test-sprite-sheet-builder.c \
	test-sprite-baker.c \
	test-sprite-animation.c \
	test-lightmap-bake.c \
	test-mesh-data.c \
	test-modelling.c \
	test-sculpt.c \
	test-sculpt-component.c \
	test-person.c \
	test-living-off.c \
	test-living.c \
	test-living-build.c \
	test-generated-assets.c \
	test-mesh-boolean.c \
	test-path-tracer.c \
	test-path-tracer-world.c \
	test-gltf-writer.c \
	test-mesh-painter.c \
	test-mesh-baker.c \
	test-auto-rig.c \
	test-groom.c \
	test-gpu-compute.c \
	test-air-grid.c \
	test-air-wave.c \
	test-air-extreme.c \
	test-air-sound.c \
	test-air-shot.c \
	test-air-gun.c \
	test-ballistics.c \
	test-ballistics-level.c \
	test-ballistics-off.c \
	test-air-shot-limits.c \
	test-air-gas.c \
	test-air-layers.c \
	test-air-wind.c \
	test-air-forces.c \
	test-air-flow.c \
	test-air-smoke.c \
	test-air-pane.c \
	test-air-flow-limits.c \
	test-air-join.c \
	test-air-level.c \
	test-air-tools.c \
	test-air-types.c \
	test-air-world.c \
	test-liquid-body.c \
	test-liquid-laws.c \
	test-liquid-mix.c \
	test-liquid-thick.c \
	test-liquid-cargo.c \
	test-liquid-flow.c \
	test-liquid-level.c \
	test-liquid-particles.c \
	test-liquid-tension.c \
	test-liquid-cling.c \
	test-wound.c \
	test-blood.c \
	test-wound-cloth.c \
	test-wound-level.c \
	test-wound-more.c \
	test-surface-drops.c \
	test-surface-drops-join.c \
	test-surface-drops-level.c \
	test-coat-off.c \
	test-coat-law.c \
	test-coat-water.c \
	test-groom-water.c \
	test-groom-motion.c \
	test-hair-contact.c \
	test-hair-style.c \
	test-headwear.c \
	test-headwear-level.c \
	test-liquid-sound.c \
	test-liquid-look.c \
	test-liquid-extreme.c \
	test-liquid-life.c \
	test-ageing.c \
	test-heating.c \
	test-heating-join.c \
	test-ageing-library.c \
	test-ageing-settings.c \
	test-ageing-level.c \
	test-heating-cases.c \
	test-substance.c \
	test-substance-bench.c \
	test-substance-library.c \
	test-substance-parts.c \
	test-substance-use.c \
	test-circuit.c \
	test-world-clock.c \
	test-outdoors.c \
	test-warm-body.c \
	test-scent.c \
	test-species.c \
	test-life.c \
	test-life-level.c \
	test-life-watch.c \
	test-epic-interplay.c \
	test-life-recipes.c \
	test-senses.c \
	test-life-golden.c \
	test-electric-golden.c \
	test-life-brain.c \
	test-herd.c \
	test-routine.c \
	test-place-level.c \
	test-region-level.c \
	test-creature-body.c \
	test-memory.c \
	test-ecology.c \
	test-drive-train.c \
	test-hydraulics.c \
	test-suspension.c \
	test-tire.c \
	test-combustion.c \
	test-gearbox.c \
	test-drive-aids.c \
	test-motor-vehicle.c \
	test-motor-vehicle-def.c \
	test-car-systems.c \
	test-car-crumple.c \
	test-crash-test.c \
	test-vehicle-setup.c \
	test-vehicle-bench.c \
	test-vehicle-telemetry.c \
	test-vehicle-setup-view.c \
	test-crumple-look.c \
	test-crumple.c \
	test-occupants.c \
	test-towing.c \
	test-drive-line.c \
	test-ai-driver.c \
	test-machine-operator.c \
	test-ai-driver-level.c \
	test-towing-level.c \
	test-gauges.c \
	test-car-electrics.c \
	test-car-lamp.c \
	test-car-cooling.c \
	test-car-oil.c \
	test-car-wear.c \
	test-car-exhaust.c \
	test-car-brakes.c \
	test-car-faults.c \
	test-tire-air.c \
	test-footwear.c \
	test-stride.c \
	test-walker.c \
	test-footstep.c \
	test-cartridge.c \
	test-terminal.c \
	test-gelatin.c \
	test-projectile.c \
	test-trajectory.c \
	test-action.c \
	test-barrel.c \
	test-firearm-level.c \
	test-flame.c \
	test-flame-room.c \
	test-snuff.c \
	test-explosives.c \
	test-smoke-veil.c \
	test-fighter.c \
	test-quench.c \
	test-flame-level.c \
	test-aim.c \
	test-effort.c \
	test-car-cabin.c \
	test-glass-pane.c \
	test-car-glass.c \
	test-motor-vehicle-level.c \
	test-trucks.c \
	test-vehicle-sound.c \
	test-machine-sound.c \
	test-vehicle-effects.c \
	test-machine-level.c \
	test-machine-models.c \
	test-hydraulics-level.c \
	test-circuit-random.c \
	test-circuit-protect.c \
	test-wiring.c \
	test-control-net.c \
	test-control-level.c \
	test-power-recipes.c \
	test-vehicle-recipes.c \
	test-traction.c \
	test-motor-vehicle-off.c \
	test-motor-vehicle-golden.c \
	test-ground.c \
	test-ground-shape.c \
	test-ground-collide.c \
	test-ground-tire.c \
	test-ground-tool.c \
	test-ground-blast.c \
	test-ground-tool-level.c \
	test-ground-weather.c \
	test-track-drive.c \
	test-machines-work.c \
	test-ground-level.c \
	test-ground-render.c \
	test-tire-look.c \
	test-ground-drawing.c \
	test-vehicle-soil.c \
	test-electric-heat.c \
	test-electric-water.c \
	test-shock.c \
	test-electric-world.c \
	test-electric-level.c \
	test-appliance.c \
	test-bond.c \
	test-bond-rooms.c \
	test-bond-level.c \
	test-bond-extreme.c \
	test-bond-full.c \
	test-liquid-displace.c \
	test-condition.c \
	test-condition-water.c \
	test-condition-switch.c \
	test-depth.c \
	test-depth-level.c \
	test-failure.c \
	test-failure-sheet.c \
	test-failure-library.c \
	test-failure-settings.c \
	test-failure-shapes.c \
	test-failure-net.c \
	test-boots-net.c \
	test-strike.c \
	test-strike-level.c \
	test-substance-layers.c \
	test-substance-joints.c \
	test-substance-strap.c \
	test-soft-off.c \
	test-soft-rods.c \
	test-soft-bodies.c \
	test-soft-springs.c \
	test-soft-fillings.c \
	test-soft-cushions.c \
	test-flesh.c \
	test-flesh-off.c \
	test-flesh-level.c \
	test-skin-ground.c \
	test-soft-bench.c \
	test-soft-start.c \
	test-soft-tear.c \
	test-soft-things.c \
	test-soft-world.c \
	test-soft-heat.c \
	test-physics-ledger.c \
	test-proofs-match.c \
	test-soft-level.c \
	test-substance-level.c \
	test-substance-change.c \
	test-substance-join.c \
	test-substance-heap.c \
	test-ocean-sea.c \
	test-ocean-patch.c \
	test-ocean-surf.c \
	test-ocean-bodies.c \
	test-ocean-swimmer.c \
	test-ocean-raft.c \
	test-ocean-sound.c \
	test-ocean-level.c \
	test-ocean-api.c \
	test-weight.c \
	test-weight-bodies.c \
	test-weight-level.c \
	test-weight-off.c \
	test-weight-joined.c \
	test-made-of.c \
	test-made-of-levels.c \
	test-condition-look.c \
	test-made-of-fire.c \
	test-house.c \
	test-materials-whole.c \
	test-weight-faults.c \
	test-asset-generation.c \
	test-studio.c \
	test-studio-api.c \
	test-studio-api-cinematic.c \
	test-studio-api-editor.c \
	test-probe-grid.c \
	test-gltf-animation.c \
	test-anim-graph.c \
	test-sequence.c \
	test-cinematic.c \
	test-cutscene.c \
	test-skeleton2d.c \
	test-lip-sync.c \
	test-skeleton2d-character.c \
	test-runtime-prefab.c \
	test-runtime-import-settings.c \
	test-asset-dependencies.c \
	test-asset-manager.c \
	test-graphics.c \
	test-ecs.c \
	test-input.c \
	test-ui.c \
	test-ui-input.c \
	test-paint.c \
	test-spring.c \
	test-ui-theme.c \
	test-ui-widgets.c \
	test-ui-chat-text.c \
	test-ui-secret-entry.c \
	$(if $(filter 1,$(HAS_WAYLAND_INPUT)),test-ui-wayland-input.c) \
	test-ui-new-widgets.c \
	test-ui-layout.c \
	test-ui-popups.c \
	test-paint-fx.c \
	test-paint-text.c \
	test-paint-emoji.c \
	test-ui-data-widgets.c \
	test-ui-pickers.c \
	test-ui-loader.c \
	test-ui-inspector.c \
	test-ui-motion.c \
	test-ui-dock.c \
	test-ui-timeline.c \
	test-ui-node-graph.c \
	test-ui-text-editor.c \
	test-ui-actions.c \
	test-ui-layout-helpers.c \
	test-ui-viewport.c \
	test-ui-file-browser.c \
	test-ui-block-editor.c \
	test-ui-chrome.c \
	test-ui-graph-looks.c \
	test-ui-menus.c \
	test-tooltip.c \
	test-tilemap.c \
	test-save.c \
	test-save-migrator.c \
	test-script-scheduler.c \
	test-script-reload.c \
	test-script-debugger.c \
	test-dap-server.c \
	test-vscript.c \
	test-pack-writer.c \
	test-workflows.c \
	test-profiler-capture.c \
	test-frame-capture.c \
	test-memory-profiler.c \
	test-net-stats.c \
	test-ui-dock-overflow.c \
	test-binding-catalog.c \
	test-action-bar.c \
	test-action-belt.c \
	test-dialog.c \
	test-dialog-yaml.c \
	test-quest.c \
	test-guidance.c \
	test-hud.c \
	test-reset-schedule.c \
	test-experience-curve.c \
	test-ability.c \
	test-cooldown-aura.c \
	test-talent.c \
	test-profession.c \
	test-collection.c \
	test-wall-set.c \
	test-collision-mesh.c \
	test-solid-geometry.c \
	test-dynamics.c \
	test-character-controller.c \
	test-asset-model-cache.c \
	test-gltf-info.c \
	test-dds-image.c \
	test-glsl.c \
	test-texture-decode.c \
	test-gltf-animation-roots.c \
	test-gltf-geometry.c \
	test-gltf-rig.c \
	test-meshopt.c \
	test-sharpen.c \
	test-rope.c \
	test-model-animator.c \
	test-static-batch.c \
	test-shape-batch.c \
	test-draw-fast-path.c \
	test-skinned-mesh.c \
	test-billboard-batch.c \
	test-terrain.c \
	test-terrain-render.c \
	test-sky-dome.c \
	test-world-look.c \
	test-light-set.c \
	test-prewarm.c \
	test-shadow-renderer.c \
	test-audio.c \
	test-audio-positional.c \
	test-midi-synth.c \
	test-audio-effects.c \
	test-audio-dynamics.c \
	test-foley.c \
	test-foley-patch.c \
	test-music-instruments.c \
	test-music-song.c \
	test-music-player.c \
	test-music-demo.c \
	test-music-import.c \
	test-audio-encoder.c \
	test-audio-bus.c \
	test-audio-robustness.c \
	test-midi-output.c \
	test-inventory.c \
	test-i18n.c \
	test-pathfinding.c \
	test-procgen.c \
	test-procgen-structure.c \
	test-weapon-damage.c \
	test-ai.c \
	test-physics.c \
	test-debug.c \
	test-mod.c \
	test-net.c \
	test-mmo.c \
	test-mmo-services.c \
	test-mmo-holdings.c \
	test-mmo-completion.c \
	test-mmo-replicator.c \
	test-mmo-destruction-replicator.c \
	test-mmo-datagram.c \
	test-mmo-runtime.c \
	test-mmo-finder.c \
	test-mmo-raid.c \
	test-net-tls.c \
	test-net-transport.c \
	test-world3d.c \
	test-scene.c \
	test-primitives.c \
	test-settings.c \
	test-gamestate.c \
	test-crash.c \
	test-sandbox.c \
	test-control.c \
	test-byte-io.c \
	test-vfs.c \
	test-crypto.c \
	test-auth.c \
	test-accessibility.c \
	test-steam.c \
	test-controller.c \
	test-input-steam-controller.c \
	test-gyro-aim.c \
	test-steam-input-manifest.c \
	test-economy.c \
	test-idle.c \
	test-building.c \
	test-vehicle.c \
	test-vehicle-damage.c \
	test-particles.c \
	test-particle-billboard-renderer.c \
	test-postprocess.c \
	test-accessibility-filters.c \
	test-animation.c \
	test-text.c \
	test-font-manager.c \
	test-video.c \
	test-tween.c \
	test-keyframe-curve.c \
	test-transition.c \
	test-trigger2d.c \
	test-atlas.c \
	test-tutorial.c \
	test-weather.c \
	test-weather-render.c \
	test-sky-weather.c \
	test-lighting.c \
	test-lighting-render.c \
	test-wave-data.c \
	test-procedural-audio.c \
	test-asset-pack.c \
	test-analytics.c \
	test-achievement.c \
	test-photomode.c \
	test-photo-pipeline.c \
	test-workshop.c \
	test-demo.c \
	test-dlc.c \
	test-vr.c \
	test-vr-hand.c \
	test-vr-gesture.c \
	test-decision.c \
	test-deckbuilder.c \
	test-object-pool.c \
	test-template-2d.c \
	test-template-3d.c \
	test-template-level.c \
	test-template.c \
	test-interpolation.c \
	test-wave-director.c \
	test-input-buffer.c \
	test-template-states.c \
	test-template-engagement.c \
	test-template-idle.c \
	test-template-deckbuilder.c \
	test-chart.c \
	test-game-module.c \
	test-configurable.c \
	test-lrgldr.c \
	test-standalone-host.c \
	test-editor.c \
	test-editor-core.c \
	test-editor-tools.c \
	test-editor-server.c \
	test-editor-app.c \
	test-editor-app-hierarchy.c \
	test-editor-app-inspector.c \
	test-editor-app-viewport.c \
	test-editor-app-material.c \
	test-editor-app-environment.c \
	test-editor-app-bake.c \
	test-editor-app-physics.c \
	test-editor-app-physasset.c \
	test-editor-app-nav.c \
	test-editor-app-ai.c \
	test-editor-app-vfx.c \
	test-editor-app-terrain.c \
	test-editor-app-voxel.c \
	test-editor-app-sculpt.c \
	test-editor-app-destruction.c \
	test-editor-app-studio.c \
	test-editor-app-air.c \
	test-editor-app-power.c \
	test-editor-app-vehicle.c \
	test-editor-app-firearm.c \
	test-editor-app-fire.c \
	test-editor-app-blast.c \
	test-editor-app-fight.c \
	test-editor-app-foot.c \
	test-editor-app-ground.c \
	test-editor-app-life.c \
	test-editor-app-bench.c \
	test-editor-app-hair.c \
	test-editor-app-audio.c \
	test-editor-app-music.c \
	test-editor-app-2d.c \
	test-lsp-client.c \
	test-editor-app-debug.c \
	test-editor-app-vscript.c \
	test-editor-app-toolscript.c \
	test-editor-app-frame.c \
	test-editor-app-memnet.c \
	test-editor-app-anim.c \
	test-editor-app-sequencer.c \
	test-editor-app-rig.c \
	test-editor-app-assets.c \
	test-editor-app-panels.c \
	test-editor-app-dialogs.c \
	test-editor-app-hosted.c \
	test-editor-app-data-1.c \
	test-editor-app-data-2.c \
	test-editor-tilemap.c \
	test-editor-timeline.c \
	test-editor-settings-migrate.c \
	test-editor-node-model.c \
	test-editor-node-source.c \
	test-ui-dnd.c \
	test-ui-property-grid.c \
	test-editor-actions.c \
	test-editor-view-state.c \
	test-editor-play-session.c \
	test-editor-viewport-nav.c \
	test-editor-asset-meta.c \
	test-editor-vcs.c \
	test-editor-prefab-link.c \
	test-editor-document.c \
	test-editor-sources.c \
	test-thumbnail-cache.c \
	test-gui.c \
	test-gif-recorder.c \
	test-text-baker.c \
	test-font-atlas.c \
	test-csv.c \
	test-image-canvas.c \
	test-sdf.c \
	test-noise.c \
	test-procedural-texture.c \
	test-backdrop.c \
	test-asset-cache.c \
	test-doc-reference.c \
	test-hrtf.c \
	test-hrtf-sofa.c \
	test-binaural.c \
	test-binaural-mixer.c \
	test-mixer-thread.c \
	test-listening.c \
	test-hrtf-fitting.c \
	test-binaural-off.c \
	test-binaural-place.c \
	test-landscape.c \
	test-destruction-material.c \
	test-damage-event.c \
	test-destructible.c \
	test-destruction-world.c \
	test-destructible-occupancy.c \
	test-destructible-snapshot.c \
	test-dynamics-contact-state.c \
	test-voxel-snapshot.c \
	test-fire-system.c \
	test-debris-manager.c \
	test-debris-order.c \
	test-destruction-effects.c \
	test-stress-solver.c \
	test-destructible-mesh.c \
	test-destructible-structure.c \
	test-building-destruction.c \
	test-ai-destruction.c \
	test-ai-state.c \
	test-nav-rebaker.c \
	test-destruction-terrain-deform.c \
	test-destruction-2d.c \
	test-voxel-destructible.c \
	test-editor-destruction.c \
	test-editor-studio.c \
	test-destruction-golden.c \
	test-detmath.c \
	test-physics2d-contacts.c \
	test-voxel-chunk.c \
	test-voxel-world.c \
	test-voxel-raycast.c \
	test-voxel-grid.c \
	test-voxel-region.c \
	test-voxel-blocks.c \
	test-voxel-mesher.c \
	test-voxel-render.c \
	test-voxel-generator.c \
	test-voxel-streamer.c \
	test-voxel-lighting.c \
	test-voxel-model.c \
	test-voxel-formats.c \
	test-voxel-voxelize.c \
	test-voxel-rig.c \
	test-voxel-physics.c \
	test-voxel-nav.c \
	test-voxel-state.c \
	test-voxel-block-state.c \
	test-voxel-fluid.c \
	test-voxel-fluid-fx.c \
	test-voxel-fluid-box-cells.c \
	test-voxel-weather-fx.c \
	test-voxel-wetness.c \
	test-auto-exposure.c \
	test-voxel-box-shapes.c \
	test-image-resample.c \
	test-hdr-canvas.c \
	test-frame-layout.c \
	test-image-raster.c \
	test-cookbook.c \
	test-image-document.c \
	test-palette.c \
	test-pixel-painter.c \
	test-pixel-cleanup.c \
	test-pixel-animation.c \
	test-tile-generator.c \
	test-vector-image.c \
	test-reel.c \
	test-term.c \
	test-scripting-native.c

# Each of its scripts runs where its language is built in
TEST_SOURCES += test-scripting-air.c
TEST_SOURCES += test-scripting-electric.c
TEST_SOURCES += test-scripting-life.c
TEST_SOURCES += test-scripting-substance.c
TEST_SOURCES += test-scripting-drops.c
TEST_SOURCES += test-scripting-wound.c
TEST_SOURCES += test-scripting-vehicle.c test-scripting-walk.c test-scripting-shoot.c test-scripting-burn.c

# Match the optional scripting sources selected by the library build.
ifeq ($(HAS_LUAJIT),1)
TEST_SOURCES += test-scripting.c
endif
ifeq ($(HAS_PYTHON),1)
TEST_SOURCES += test-scripting-python.c test-scripting-pygobject.c
endif
ifeq ($(HAS_GI),1)
TEST_SOURCES += test-scripting-gi.c
endif
ifeq ($(HAS_GJS),1)
TEST_SOURCES += test-scripting-gjs.c
endif

# Steam (STEAM=1): the tests see LRG_ENABLE_STEAM like the library does,
# so test-steam checks the real client's behaviour, not the stub's
TEST_CFLAGS += $(STEAM_CFLAGS)

# CAD test sources (conditional on CAD=1)
ifeq ($(CAD),1)
TEST_SOURCES += \
	test-cad.c

TEST_CFLAGS += $(CAD_CFLAGS)
TEST_LIBS += $(CAD_LIBS)
endif

# MCP test sources (conditional on MCP=1)
ifeq ($(MCP),1)
TEST_SOURCES += \
	test-mcp-server.c \
	test-mcp-tools.c \
	test-mcp-resources.c

TEST_CFLAGS += $(MCP_CFLAGS)
TEST_CFLAGS += $(shell $(PKG_CONFIG) --cflags libsoup-3.0 json-glib-1.0)
TEST_LDFLAGS += -L$(MCP_GLIB_DIR)/build
TEST_LDFLAGS += -Wl,-rpath,$(MCP_GLIB_DIR)/build
TEST_LIBS += $(MCP_LIBS)
TEST_LIBS += $(shell $(PKG_CONFIG) --libs libsoup-3.0 json-glib-1.0)
endif

# FFmpeg test sources (conditional on FFMPEG=1).  test-video-player exercises
# the in-process LrgVideoPlayer + internal LrgVideoDecoder; it generates its
# own fixture clip with the `ffmpeg` binary and skips if that is unavailable.
ifeq ($(FFMPEG),1)
TEST_SOURCES += \
	test-video-player.c

TEST_CFLAGS += $(FFMPEG_CFLAGS)
TEST_LIBS += $(FFMPEG_LIBS)
endif

# Test executables
# Suites whose test code is POSIX-only, not built for Windows (the library
# code they cover builds and is exercised by the rest; porting the tests is
# separate work, listed in docs/platforms/windows.org):
#   Unix sockets / sendmsg:        test-control test-dap-server
#                                  test-frame-export test-screenshot-frames
#   symlink(), utimensat(), geteuid(): test-vfs test-pack-writer
#                                  test-editor-settings-migrate
#                                  test-ui-file-browser
#   sched_setaffinity(), seccomp:  test-profiler-capture test-sandbox
#   getpid(), alarm() unguarded:   test-gltf-animation-roots
#   libdex async API (no libdex):  test-net-tls
#   GI runtime without HAS_GI:     test-static-batch
#   load .so fixture modules:      test-lrgldr test-editor-sources
#                                  test-scripting-native
#   signals to a program:          test-lrgrelay
ifeq ($(TARGET_PLATFORM),windows)
LRG_WINDOWS_UNPORTED_TESTS := \
	test-control.c test-dap-server.c test-frame-export.c test-screenshot-frames.c \
	test-vfs.c test-pack-writer.c test-editor-settings-migrate.c test-ui-file-browser.c \
	test-profiler-capture.c test-sandbox.c test-gltf-animation-roots.c test-net-tls.c \
	test-static-batch.c test-lrgldr.c test-editor-sources.c test-scripting-native.c \
	test-lrgrelay.c
TEST_SOURCES := $(filter-out $(LRG_WINDOWS_UNPORTED_TESTS),$(TEST_SOURCES))
endif

TEST_BINARIES := $(patsubst %.c,$(TEST_BUILDDIR)/%$(EXE_EXT),$(TEST_SOURCES))

# The lrgldr loader binary (built by the root) and the fixture game module used
# by test-lrgldr. Their absolute paths are baked into the test at compile time.
LRGLDR_BIN     := $(abspath ../$(BUILDDIR)/lrgldr$(EXE_EXT))
FIXTURE_SO     := $(TEST_BUILDDIR)/test-args-module.so
FIXTURE_SO_ABS := $(abspath $(FIXTURE_SO))

# Flags for the fixture module: a libregnum *consumer* (no LIBREGNUM_COMPILATION),
# built as a position-independent shared object whose lrg_*/g_* symbols resolve
# from the host (lrgldr) at load time.
FIXTURE_CFLAGS := $(BASE_CFLAGS) $(OPT_CFLAGS) -fPIC -I../src -DLRG_GAME_BUILD_MODULE=1
FIXTURE_CFLAGS += $(shell $(PKG_CONFIG) --cflags glib-2.0 gobject-2.0 gio-2.0 $(LRG_TEST_DEX_PKG) json-glib-1.0 $(LRG_TEST_GIR_PKG))
FIXTURE_CFLAGS += -I$(GRAYLIB_DIR)/src -I$(GRAYLIB_DIR)/deps/raylib/src -I$(YAMLGLIB_DIR)/src

# Binaries to run under valgrind. The test-scripting* binaries dlopen CPython
# and GJS, whose runtimes emit large benign leak footprints that drown the
# signal, so they are excluded by default. Override with VALGRIND_TESTS to
# run a custom set (e.g. VALGRIND_TESTS="$(TEST_BINARIES)" for everything).
VALGRIND_BINARIES ?= $(filter-out $(TEST_BUILDDIR)/test-scripting%,$(TEST_BINARIES))

# run-valgrind and run-sanitize run their binaries side by side through
# build-aux/run-tests-parallel.sh (GNU parallel, moreutils parallel or
# xargs -P, whichever is installed), one log each under
# $(TEST_BUILDDIR)/logs/.  Override the job counts to trade speed for memory
# (each valgrind job of an editor suite can use 1-2 GB).
RUN_TESTS_PARALLEL := ../build-aux/run-tests-parallel.sh
NPROC := $(shell nproc 2>/dev/null || echo 2)
VALGRIND_JOBS ?= $(NPROC)
SANITIZE_JOBS ?= $(NPROC)

# Binaries to run under ASan+UBSan (make test-sanitize / run-sanitize). The
# test-scripting* binaries are excluded for the same reason as valgrind above
# -- the dlopen'd CPython/GJS runtimes leak heavily (observed ~840 KB and
# ~2.4 MB) and drown any real libregnum finding. Override with SANITIZE_TESTS
# to run a custom set (e.g. SANITIZE_TESTS="$(TEST_BINARIES)" for everything).
# test-editor-app-toolscript runs Python tool scripts: like test-scripting*
# it keeps objects alive from CPython's mmap()ed arenas, which LeakSanitizer
# does not scan (valgrind does, and covers it with no definite leak).
SANITIZE_BINARIES ?= $(filter-out $(TEST_BUILDDIR)/test-scripting% $(TEST_BUILDDIR)/test-editor-app-toolscript,$(TEST_BINARIES))

# What `make run' runs.  A cross target runs its binaries through its
# profile's LRG_EXEC_WRAPPER (wine, qemu-aarch64) and may list suites that
# cannot run there in LRG_TEST_SKIP (test names, % patterns allowed); every
# entry in a profile carries the reason next to it.  Natively: all of them.
RUN_BINARIES ?= $(filter-out $(addsuffix $(EXE_EXT),$(addprefix $(TEST_BUILDDIR)/,$(LRG_TEST_SKIP))),$(TEST_BINARIES))

# Single test paths a target cannot run (LRG_TEST_SKIP_PATHS: environment
# limits, e.g. emulation) and known target bugs (LRG_TEST_KNOWN_FAILURES):
# both are skipped with GTest's -s in every binary, so the rest of each
# binary still runs, and the known bugs are named at the end of the run.
# (Test binaries carry $(EXE_EXT): MinGW writes test-x.exe, and Wine needs
# the name as written.)
LRG_TEST_ARGS := $(foreach path,$(LRG_TEST_SKIP_PATHS) $(LRG_TEST_KNOWN_FAILURES),-s $(path))

# =============================================================================
# Targets
# =============================================================================

.PHONY: all run physics physics-write physics-check run-sanitize run-valgrind check-build-config check-build-system check-glsl-script check-version-lockstep check-api-coverage check-signal-handlers check-doc-snippets check-sanitize-exit clean

all: $(TEST_BINARIES)

check-build-config:
	@sh $(CURDIR)/test-build-config.sh

# Build-system regression tests: target resolution, build directories, the
# clean goals and (from build-aux/mk/container.mk) the container dispatch.
# No compiling, no podman.  ShellCheck is part of the check, so a missing
# shellcheck fails rather than skipping.  docs/cross-compile.org, "Testing
# cross builds".
BUILD_SYSTEM_SCRIPTS := \
	$(PROJECT_ROOT)/build-aux/run-tests-parallel.sh \
	$(CURDIR)/test-run-tests-parallel.sh \
	$(CURDIR)/build-system-lib.sh \
	$(CURDIR)/test-build-targets.sh \
	$(CURDIR)/test-build-clean.sh \
	$(CURDIR)/test-build-datadir.sh \
	$(CURDIR)/test-install.sh \
	$(CURDIR)/test-build-dispatch.sh \
	$(CURDIR)/test-native-unchanged.sh \
	$(CURDIR)/test-cross-artifacts.sh \
	$(CURDIR)/test-apk-layout.sh \
	$(CURDIR)/test-mkapk.sh \
	$(CURDIR)/test-apk-device.sh \
	$(CURDIR)/test-emulator-args.sh \
	$(CURDIR)/test-pipefail-pipes.sh \
	$(CURDIR)/test-shader-glsl.sh \
	$(CURDIR)/test-check-glsl.sh \
	$(PROJECT_ROOT)/build-aux/check-glsl.sh \
	$(PROJECT_ROOT)/build-aux/android/mkapk.sh \
	$(PROJECT_ROOT)/build-aux/android/emulator-test.sh \
	$(wildcard $(PROJECT_ROOT)/build-aux/android/emulator/*.sh) \
	$(wildcard $(PROJECT_ROOT)/build-aux/cross/lrg-*) \
	$(wildcard $(PROJECT_ROOT)/build-aux/containers/*/*.sh)

check-build-system:
	@command -v shellcheck > /dev/null 2>&1 || \
		{ echo "check-build-system: shellcheck is required (Fedora: ShellCheck)" >&2; exit 1; }
	@cd $(PROJECT_ROOT) && shellcheck -x $(BUILD_SYSTEM_SCRIPTS)
	@bash $(CURDIR)/test-build-targets.sh
	@bash $(CURDIR)/test-build-clean.sh
	@bash $(CURDIR)/test-build-datadir.sh
	@bash $(CURDIR)/test-build-dispatch.sh
	@bash $(CURDIR)/test-mkapk.sh
	@bash $(CURDIR)/test-emulator-args.sh
	@bash $(CURDIR)/test-pipefail-pipes.sh $(PROJECT_ROOT)
	@bash $(CURDIR)/test-run-tests-parallel.sh

# build-aux/check-glsl.sh, the shader checker consumers run on their own
# shader files; its compile cases skip without glslangValidator
check-glsl-script:
	@bash $(CURDIR)/test-check-glsl.sh $(CURDIR)/..

# every public function new in this release is called by a test, and
# every C example of the destruction pages compiles (docs/modules/
# destruction, the destruction guides; 0.16 quality bar)
DOC_SNIPPET_PAGES := $(wildcard ../docs/modules/person/headwear.org ../docs/modules/physics/living.org ../docs/modules/soft/*.org ../docs/modules/destruction/*.org ../docs/guides/destruction*.org ../docs/modules/input/steam-controller.org ../docs/modules/input/controller.org ../docs/modules/steam/index.org ../docs/modules/graphics/mesh-data.org ../docs/modules/modelling/*.org ../docs/modules/shading/procedural-texture.org ../docs/modules/lighting/backdrop.org ../docs/modules/graphics/gltf-writer.org ../docs/modules/graphics/mesh-painting.org ../docs/modules/animation/auto-rig.org ../docs/modules/groom/*.org ../docs/modules/air/*.org ../docs/modules/substance/*.org ../docs/modules/liquid/*.org ../docs/modules/ocean/*.org ../docs/modules/depth/*.org ../docs/modules/bond/*.org ../docs/modules/electric/*.org ../docs/modules/machine/*.org ../docs/modules/automotive/*.org ../docs/modules/ground/*.org ../docs/modules/foot/*.org ../docs/modules/firearm/*.org ../docs/modules/flame/*.org ../docs/modules/explosive/*.org ../docs/modules/fight/*.org ../docs/guides/grenades.org ../docs/guides/fire-and-smoke.org ../docs/guides/footwear.org ../docs/guides/build-a-firearm.org ../docs/guides/shooting-range.org ../docs/guides/template-player.org ../docs/modules/template/level.org ../docs/modules/life/*.org ../docs/modules/cinematic/index.org ../docs/modules/generate/*.org ../docs/modules/replay/rollback.org ../docs/modules/replay/udp-transport.org ../docs/modules/net/lag-compensation.org ../docs/modules/net/nat.org ../docs/modules/net/relay.org ../docs/modules/net/fan-out.org ../docs/guides/multiplayer.org ../docs/guides/boots-net.org ../docs/guides/hosting-a-relay.org ../docs/modules/audio/mixer.org ../docs/modules/audio/binaural.org ../docs/modules/audio/hrtf-profiles.org ../docs/guides/headphones-and-vr.org ../docs/guides/wiring-a-building.org)
# `:snippet run` blocks (whole programs) are linked with these and run
DOC_SNIPPET_LDFLAGS = -L$(CURDIR)/../$(LIBOUTDIR) -Wl,-rpath,$(CURDIR)/../$(LIBOUTDIR) $(TEST_LIBS)
# a handler takes what its signal carries; the compiler cannot say, for the cast hides it
check-signal-handlers:
	@python3 $(CURDIR)/test-signal-handlers.py $(CURDIR)/..

check-api-coverage:
	@bash $(CURDIR)/test-api-coverage.sh $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.17 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.18 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.19 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.20 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.21 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.22 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.23 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.24 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.25 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.26 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.27 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.28 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.31 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.33 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.34 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.36 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.38 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.39 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.40 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.41 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.42 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.43 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.44 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.45 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.46 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.47 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.48 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.49 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.50 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.51 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.52 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.53 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.54 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.55 $(CURDIR)/..
	@bash $(CURDIR)/test-api-coverage.sh --since 0.56 $(CURDIR)/..

check-doc-snippets: $(GENERATED_HEADERS)
	@$(if $(DOC_SNIPPET_PAGES),LRG_MATERIAL_PATH="$(CURDIR)/../data/materials" LRG_HRTF_PATH="$(CURDIR)/../data/hrtf" LRG_CREATURE_PATH="$(CURDIR)/../data/creatures" LRG_ROUTINE_PATH="$(CURDIR)/../data/routines" LRG_VEHICLE_PATH="$(CURDIR)/../data/vehicles" bash $(CURDIR)/test-doc-snippets.sh --cc "$(CC)" --cflags "$(TEST_CFLAGS)" \
		--ldflags "$(DOC_SNIPPET_LDFLAGS)" --exec "$(LRG_EXEC_WRAPPER)" $(DOC_SNIPPET_PAGES),true)

# libregnum and the bundled graylib share MAJOR.MINOR (AGENTS.md, Versioning)
check-version-lockstep:
	@bash $(CURDIR)/test-version-lockstep.sh $(CURDIR)/..

check-sanitize-exit:
	@if [ "$(SANITIZER_EXIT_CHECK)" != "0" ]; then \
		CC="$(CC)" sh $(CURDIR)/test-sanitize-exit.sh; \
	fi

# No test may start an external editor ($VISUAL) or the desktop default:
# lrg_external_editor_open() does nothing while this is "none". The test
# binaries also set it themselves (lrg-test-guard.c); this covers anything
# else `make run` starts.
export LRG_EXTERNAL_EDITOR := none

# MCP library path (conditional)
ifeq ($(MCP),1)
MCP_LD_PATH := $(MCP_GLIB_DIR)/build:
else
MCP_LD_PATH :=
endif

# Every number of the air and liquid modules that a formula or a paper knows:
# print the table; put it into docs/modules/air/physics.org; say what is stale
# there.
PHYSICS_BINARIES := $(filter $(addprefix %/test-,air-gas air-layers air-tools air-wind air-forces air-pane air-smoke air-sound \
	air-wave air-join air-shot liquid-flow liquid-body liquid-sound liquid-particles liquid-laws liquid-mix liquid-thick \
	liquid-tension liquid-cling surface-drops surface-drops-join surface-drops-level liquid-cargo liquid-displace circuit wiring electric-heat electric-water shock appliance drive-train hydraulics footwear stride footstep effort tire tire-air car-electrics combustion car-brakes car-cabin crumple ground ground-tool ground-blast outdoors scent warm-body bond bond-rooms bond-level bond-full depth depth-level coat-law groom-motion \
	ocean-sea ocean-patch ocean-surf ocean-bodies ocean-swimmer ocean-raft ocean-sound ageing ageing-library ageing-level heating heating-join heating-cases condition condition-water weight weight-bodies weight-level \
	weight-joined weight-faults ballistics failure failure-library made-of made-of-fire wound blood wound-cloth \
	substance-layers substance-joints substance-strap substance-level substance-change \
	substance-join substance-heap strike \
	soft-rods soft-bodies soft-springs soft-world soft-level soft-fillings soft-cushions soft-things living flesh),$(TEST_BINARIES))

physics physics-write physics-check: $(PHYSICS_BINARIES)
	@LD_LIBRARY_PATH="$(MCP_LD_PATH)../$(LIBOUTDIR):$$LD_LIBRARY_PATH" G_TEST_SRCDIR="$(CURDIR)" \
		bash ../build-aux/physics-suite.sh "$(CURDIR)/$(patsubst %/,%,$(dir $(firstword $(PHYSICS_BINARIES))))" \
		$(patsubst physics%,-%,$(filter-out physics,$@))

# One suite after the other, or with RUN_JOBS=N that many at a time with a log
# each (a cross target runs through an emulator: hours in turn)
RUN_JOBS ?=
define run_in_turn
for test in $(RUN_BINARIES); do \
		LD_LIBRARY_PATH="$(MCP_LD_PATH)../$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
		G_TEST_SRCDIR="$(shell pwd)" \
		$(LRG_EXEC_WRAPPER) $$test --tap $(LRG_TEST_ARGS) || failed=1; \
	done;
endef
define run_side_by_side
LD_LIBRARY_PATH="$(MCP_LD_PATH)../$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
	G_TEST_SRCDIR="$(shell pwd)" \
	RUN_TESTS_PARALLEL_ARGS="$(strip $(LRG_TEST_ARGS))" \
	$(RUN_TESTS_PARALLEL) -j $(RUN_JOBS) -o $(TEST_BUILDDIR)/logs/run \
		$(RUN_BINARIES) $(if $(LRG_EXEC_WRAPPER),-- $(LRG_EXEC_WRAPPER)) || failed=1;
endef

# The build-system checks describe the host's make, and the API coverage
# check the source tree (it needs perl, which cross containers lack), not
# the target, so a cross test run (in its container) leaves them to the
# native one
run: check-build-config check-version-lockstep check-doc-snippets check-glsl-script $(if $(filter 1,$(LRG_IS_CROSS)),,check-build-system check-api-coverage check-signal-handlers) all
	$(call print_status,"Running tests...")
	@failed=0; \
	$(if $(LRG_TEST_SETUP),$(LRG_TEST_SETUP) || exit 1;) \
	$(if $(LRG_EXEC_WRAPPER),ulimit -c 0;) \
	$(if $(RUN_JOBS),$(run_side_by_side),$(run_in_turn)) \
	$(if $(strip $(LRG_TEST_SKIP_PATHS)),printf '==> Not run on $(LRG_TARGET) (see its profile for why): %s\n' '$(strip $(LRG_TEST_SKIP_PATHS))';) \
	$(if $(strip $(LRG_TEST_KNOWN_FAILURES)),printf '\033[33m\033[1m==> KNOWN $(LRG_TARGET) BUGS (skipped):\033[0m %s\n' '$(strip $(LRG_TEST_KNOWN_FAILURES))';) \
	if [ $$failed -eq 0 ]; then \
		printf "\033[32m\033[1m==>\033[0m All tests passed!\n"; \
	else \
		printf "\033[31m\033[1mERROR:\033[0m Some tests failed!\n"; \
		exit 1; \
	fi

# The suites `make test-minimal-features' runs against build/minimal (see
# the root Makefile); only these are built, not the whole suite.
MINIMAL_FEATURES_BINARIES := $(addprefix $(TEST_BUILDDIR)/,$(addsuffix $(EXE_EXT),\
    test-optional-features test-analytics test-mmo))

.PHONY: run-minimal-features
run-minimal-features: $(MINIMAL_FEATURES_BINARIES)
	$(call print_status,"Running the optional-feature suites (SOUP=0 LIBPQ=0)...")
	@failed=0; \
	for test in $(MINIMAL_FEATURES_BINARIES); do \
		LD_LIBRARY_PATH="$(MCP_LD_PATH)../$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
		G_TEST_SRCDIR="$(shell pwd)" \
		$$test --tap || failed=1; \
	done; \
	if [ $$failed -eq 0 ]; then \
		printf "\033[32m\033[1m==>\033[0m All optional-feature tests passed!\n"; \
	else \
		printf "\033[31m\033[1mERROR:\033[0m Some optional-feature tests failed!\n"; \
		exit 1; \
	fi

# Run the suite under ASan+UBSan. Requires the library and tests to have
# been built with SANITIZE=1 (the build/sanitize/ directory), which sets
# G_SLICE=always-malloc + G_DEBUG=gc-friendly so GLib's slice allocator does
# not hide individual allocations from the tools. The test-scripting* binaries
# are excluded (see SANITIZE_BINARIES) and confirmed-benign leaks are filtered
# via tests/lsan.supp (see LSAN_OPTIONS=suppressions= below). Note: leak
# suppressions go in LSAN_OPTIONS (the `leak:` format), NOT ASAN_OPTIONS --
# ASan's suppressions= only accepts interceptor types and rejects `leak:`.
# LRG_TEST_MEMCHECK=1 makes the few self-timing tests skip their ceilings
# (instrumented code runs several times slower).
run-sanitize: check-build-config check-sanitize-exit all
	$(call print_status,"Running tests under ASan+UBSan ($(SANITIZE_JOBS) at a time)...")
	@ASAN_OPTIONS="detect_leaks=1:abort_on_error=0:print_summary=1" \
	LRG_TEST_MEMCHECK=1 \
	LRG_TYPELIB_PATH="$(abspath ../build/release/gir)" \
	LSAN_OPTIONS="suppressions=$(CURDIR)/lsan.supp" \
	UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1" \
	G_SLICE=always-malloc \
	G_DEBUG=gc-friendly \
	LD_LIBRARY_PATH="$(MCP_LD_PATH)../$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
	G_TEST_SRCDIR="$(shell pwd)" \
	$(RUN_TESTS_PARALLEL) -j $(SANITIZE_JOBS) -o $(TEST_BUILDDIR)/logs/sanitize \
		$(SANITIZE_BINARIES) || { \
		printf "\033[31m\033[1mERROR:\033[0m Some sanitized tests failed!\n"; exit 1; }; \
	printf "\033[32m\033[1m==>\033[0m All sanitized tests passed!\n"

# Run the suite under valgrind. Expects a plain (non-sanitized) DEBUG=1
# build -- ASan-instrumented binaries conflict with valgrind. The
# test-scripting* binaries are excluded by default (see VALGRIND_BINARIES).
# LRG_TEST_MEMCHECK tells the few tests that time themselves or render
# minutes of audio to do less: valgrind is 30-50x slower.  Core dumps are off
# (an abort's stack is in the log; vgcore files would land in tests/), and
# Mesa's shader disk cache too (its zstd compressor reads uninitialised
# padding, noise that is not ours).
run-valgrind: check-build-config all
	$(call print_status,"Running tests under valgrind ($(VALGRIND_JOBS) at a time)...")
	@command -v valgrind >/dev/null 2>&1 || { \
		printf "\033[31m\033[1mERROR:\033[0m valgrind not found on PATH\n"; exit 1; }; \
	ulimit -c 0; \
	MESA_SHADER_CACHE_DISABLE=true \
	LRG_TEST_MEMCHECK=1 \
	G_SLICE=always-malloc \
	G_DEBUG=gc-friendly \
	LD_LIBRARY_PATH="$(MCP_LD_PATH)../$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
	G_TEST_SRCDIR="$(shell pwd)" \
	$(RUN_TESTS_PARALLEL) -j $(VALGRIND_JOBS) -o $(TEST_BUILDDIR)/logs/valgrind \
		$(VALGRIND_BINARIES) -- \
		valgrind --error-exitcode=1 --leak-check=full \
			--show-leak-kinds=definite --errors-for-leak-kinds=definite \
			--run-libc-freeres=yes --num-callers=30 \
			--suppressions=$(CURDIR)/valgrind.supp || { \
		printf "\n\033[31m\033[1mERROR:\033[0m valgrind reported errors or definite leaks!\n"; exit 1; }; \
	printf "\n\033[32m\033[1m==>\033[0m All valgrind runs clean!\n"

# Generated headers (produced by the root build). Test binaries bake in the
# LRG_VERSION_* macros via <libregnum.h>, so a version/config bump must force a
# recompile -- otherwise a stale macro mismatches the freshly-built library at
# runtime (e.g. test-engine's version assertion). The fallback rule lets a
# standalone `make -C tests` regenerate them when no root build ran first.
GENERATED_HEADERS := ../src/lrg-version.h ../src/config.h
$(GENERATED_HEADERS):
	@$(MAKE) -C .. generate

# Pattern rule for test compilation. -MMD -MP writes a .d file next to
# each binary listing the headers it includes, so changing a public
# struct (e.g. LrgCanvasInput) rebuilds the tests that embed it instead
# of leaving stale binaries that crash on the new layout.
$(TEST_BUILDDIR)/test-%$(EXE_EXT): test-%.c $(GENERATED_HEADERS) | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(TEST_CFLAGS) -MMD -MP -MF $@.d -o $@ $< $(TEST_LDFLAGS) $(TEST_LIBS)

-include $(wildcard $(TEST_BUILDDIR)/*.d)

# A compositor of its own: the server side of the protocol, and libwayland-server
ifeq ($(HAS_WAYLAND_INPUT),1)
WL_TEST_PROTOCOL := $(TEST_BUILDDIR)/protocol
$(WL_TEST_PROTOCOL)/text-input-unstable-v3-server-protocol.h: $(LRG_TEXT_INPUT_XML)
	@$(MKDIR_P) $(dir $@)
	@wayland-scanner server-header $< $@
$(WL_TEST_PROTOCOL)/text-input-unstable-v3-protocol.c: $(LRG_TEXT_INPUT_XML)
	@$(MKDIR_P) $(dir $@)
	@wayland-scanner private-code $< $@
$(TEST_BUILDDIR)/test-ui-wayland-input$(EXE_EXT): TEST_CFLAGS += -I$(WL_TEST_PROTOCOL)
$(TEST_BUILDDIR)/test-ui-wayland-input$(EXE_EXT): TEST_LIBS += $(shell $(PKG_CONFIG) --libs wayland-server wayland-client)
$(TEST_BUILDDIR)/test-ui-wayland-input$(EXE_EXT): | $(WL_TEST_PROTOCOL)/text-input-unstable-v3-server-protocol.h $(WL_TEST_PROTOCOL)/text-input-unstable-v3-protocol.c
endif

# The contact-state test calls G_GNUC_INTERNAL functions of lrg-dynamics.c
# (lrg_dyn_save/check/load_contact_state), which the shared library hides:
# it links the static library instead, and never the shared one, so the
# process holds one copy of every GType.  So does the test of the ray traced
# reflections (LrgRayScene is internal), that of blood in cloth, that of the
# thread a mixer renders on and that of the secure link.
$(TEST_BUILDDIR)/test-groom-motion$(EXE_EXT) $(TEST_BUILDDIR)/test-tire-look$(EXE_EXT) $(TEST_BUILDDIR)/test-dynamics-contact-state$(EXE_EXT) $(TEST_BUILDDIR)/test-ray-tracing$(EXE_EXT) $(TEST_BUILDDIR)/test-wound-cloth$(EXE_EXT) $(TEST_BUILDDIR)/test-mixer-thread$(EXE_EXT) $(TEST_BUILDDIR)/test-binaural$(EXE_EXT) $(TEST_BUILDDIR)/test-secure-link$(EXE_EXT) $(TEST_BUILDDIR)/test-relay$(EXE_EXT) $(TEST_BUILDDIR)/test-fan-out$(EXE_EXT) $(TEST_BUILDDIR)/test-skin-ground$(EXE_EXT) $(TEST_BUILDDIR)/test-hair-contact$(EXE_EXT) $(TEST_BUILDDIR)/test-soft-heat$(EXE_EXT) $(TEST_BUILDDIR)/test-physics-ledger$(EXE_EXT): $(TEST_BUILDDIR)/test-%$(EXE_EXT): test-%.c $(GENERATED_HEADERS) | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(TEST_CFLAGS) -MMD -MP -MF $@.d -o $@ $< $(TEST_GUARD_OBJ) -Wl,--allow-multiple-definition $(LIBREGNUM_STATIC) $(DEP_LIBS) $(PLATFORM_LIBS) $(filter-out -l$(LIB_NAME),$(TEST_LIBS))

# The talking-character test builds the demo character shared with the
# skeleton2d examples (examples/skeleton2d/) into the test binary.
DEMO_CHARACTER_DIR := ../examples/skeleton2d
$(TEST_BUILDDIR)/test-skeleton2d-character$(EXE_EXT): test-skeleton2d-character.c $(DEMO_CHARACTER_DIR)/lrg-demo-character.c $(DEMO_CHARACTER_DIR)/lrg-demo-character.h $(GENERATED_HEADERS) | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(TEST_CFLAGS) -I$(DEMO_CHARACTER_DIR) -MMD -MP -MF $@.d -o $@ $< $(DEMO_CHARACTER_DIR)/lrg-demo-character.c $(TEST_LDFLAGS) $(TEST_LIBS)

# The desktop guard every test binary links (see TEST_GUARD_OBJ).
$(TEST_GUARD_OBJ): lrg-test-guard.c | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(TEST_CFLAGS) -c -o $@ $<

$(TEST_BINARIES): $(TEST_GUARD_OBJ)

# The replay tests share the deterministic scenario
$(TEST_BUILDDIR)/test-replay$(EXE_EXT) $(TEST_BUILDDIR)/test-rollback$(EXE_EXT) \
$(TEST_BUILDDIR)/test-rollback-session$(EXE_EXT) $(TEST_BUILDDIR)/test-udp-transport$(EXE_EXT): replay-scenario.h

# Build lrgldr by recursing into the root (it links the shared library).
.PHONY: $(LRGLDR_BIN)
$(LRGLDR_BIN):
	@$(MAKE) -C .. lrgldr

# That recursion runs the root's lib-shared, which relinks the shared library
# whenever an object is stale. A test binary that links during the relink
# reads a half-written library and fails with undefined references, so every
# test binary waits for the recursion. Order-only: it orders the links, and
# a rebuilt loader does not by itself relink every test.
ifneq ($(filter $(TEST_BUILDDIR)/test-lrgldr,$(TEST_BINARIES)),)
$(filter-out $(TEST_BUILDDIR)/test-lrgldr,$(TEST_BINARIES)): | $(LRGLDR_BIN)
endif

# Fixture game module (.so) loaded by the lrgldr subprocess test.
$(FIXTURE_SO): fixtures/test-args-module.c | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(FIXTURE_CFLAGS) -shared -o $@ $<

# test-lrgldr needs the loader binary and the fixture module, and has their
# absolute paths baked in (so it can spawn/load them regardless of CWD).
$(TEST_BUILDDIR)/test-lrgldr: test-lrgldr.c $(GENERATED_HEADERS) $(LRGLDR_BIN) $(FIXTURE_SO) | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(TEST_CFLAGS) \
		-DLRGLDR_BIN_PATH='"$(LRGLDR_BIN)"' \
		-DTEST_ARGS_MODULE_PATH='"$(FIXTURE_SO_ABS)"' \
		-o $@ $< $(TEST_LDFLAGS) $(TEST_LIBS)

# So has test-lrgrelay that of the relay, which is built after the loader: the
# two recursions must not compile the same objects at once.
LRGRELAY_BIN := $(abspath ../$(BUILDDIR)/lrgrelay$(EXE_EXT))

.PHONY: $(LRGRELAY_BIN)
$(LRGRELAY_BIN): | $(LRGLDR_BIN)
	@$(MAKE) -C .. lrgrelay

$(TEST_BUILDDIR)/test-lrgrelay: test-lrgrelay.c $(GENERATED_HEADERS) $(LRGRELAY_BIN) | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(TEST_CFLAGS) -DLRGRELAY_BIN_PATH='"$(LRGRELAY_BIN)"' -o $@ $< $(TEST_LDFLAGS) $(TEST_LIBS)

# Fixture game module with an editor hook (LRG_DEFINE_GAME_MODULE_EDITOR),
# loaded in-process by test-editor-sources together with the plain fixture.
EDITOR_FIXTURE_SO     := $(TEST_BUILDDIR)/test-editor-module.so
EDITOR_FIXTURE_SO_ABS := $(abspath $(EDITOR_FIXTURE_SO))

$(EDITOR_FIXTURE_SO): fixtures/test-editor-module.c ../src/gamemodule/lrg-game-module-macros.h ../src/editor/lrg-asset-source.h | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(FIXTURE_CFLAGS) -shared -o $@ $<

$(TEST_BUILDDIR)/test-editor-sources: test-editor-sources.c editor-app-fixture.h $(GENERATED_HEADERS) $(FIXTURE_SO) $(EDITOR_FIXTURE_SO) | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(TEST_CFLAGS) -MMD -MP -MF $@.d \
		-DTEST_EDITOR_MODULE_PATH='"$(EDITOR_FIXTURE_SO_ABS)"' \
		-DTEST_ARGS_MODULE_PATH='"$(FIXTURE_SO_ABS)"' \
		-o $@ $< $(TEST_LDFLAGS) $(TEST_LIBS)

# test-cookbook renders the image-quality cookbook scenes, so it compiles
# their shared source from examples/cookbook/ into the binary.
COOKBOOK_DIR := ../examples/cookbook
$(TEST_BUILDDIR)/test-cookbook$(EXE_EXT): test-cookbook.c $(COOKBOOK_DIR)/lrg-cookbook-scenes.c $(COOKBOOK_DIR)/lrg-cookbook-scenes.h $(GENERATED_HEADERS) | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(TEST_CFLAGS) -I$(COOKBOOK_DIR) -MMD -MP -MF $@.d -o $@ $< $(COOKBOOK_DIR)/lrg-cookbook-scenes.c $(TEST_LDFLAGS) $(TEST_LIBS)

# Fixture script loaded by test-scripting-native: prebuilt here as a shared
# object, and compiled from the same source by the Crispy backend at runtime.
NATIVE_FIXTURE_SO     := $(TEST_BUILDDIR)/test-native-script.so
NATIVE_FIXTURE_SO_ABS := $(abspath $(NATIVE_FIXTURE_SO))
NATIVE_FIXTURE_SRC    := $(abspath fixtures/test-native-script.c)

$(NATIVE_FIXTURE_SO): fixtures/test-native-script.c ../src/scripting/lrg-script-module.h | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(FIXTURE_CFLAGS) -shared -o $@ $<

$(TEST_BUILDDIR)/test-scripting-native: test-scripting-native.c $(GENERATED_HEADERS) $(NATIVE_FIXTURE_SO) | $(TEST_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(TEST_CFLAGS) \
		-DTEST_NATIVE_MODULE_PATH='"$(NATIVE_FIXTURE_SO_ABS)"' \
		-DTEST_NATIVE_SOURCE_PATH='"$(NATIVE_FIXTURE_SRC)"' \
		-DTEST_LIBREGNUM_SRC_DIR='"$(abspath ../src)"' \
		-o $@ $< $(TEST_LDFLAGS) $(TEST_LIBS)

# Create test build directory
$(TEST_BUILDDIR):
	@$(MKDIR_P) $@

# The proofs of the formulas of the physics, in Lean (tests/proofs/README.org).  Nothing depends
# on them, and without lake they are skipped.
.PHONY: proofs
proofs:
	@./proofs/check.sh

clean:
	$(call print_status,"Cleaning test artifacts...")
	$(RM) $(TEST_BINARIES) $(TEST_GUARD_OBJ) $(FIXTURE_SO) $(NATIVE_FIXTURE_SO) $(EDITOR_FIXTURE_SO)
	@if [ -d "$(TEST_BUILDDIR)" ]; then rmdir --ignore-fail-on-non-empty "$(TEST_BUILDDIR)"; fi
