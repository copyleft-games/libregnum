# Makefile - Libregnum Root Build File
#
# Copyright 2025 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Main build orchestration for Libregnum - a GObject game engine.
#
# Usage:
#   make                     - Build the library
#   make DEBUG=1             - Build with debug symbols
#   make test                - Run unit tests
#   make install             - Install to PREFIX
#   make help                - Show all targets

# Set default goal before including other files
.DEFAULT_GOAL := all

# Include configuration
include config.mk
include rules.mk

# =============================================================================
# Source Files
# =============================================================================

# Public headers (for installation and GIR)
PUBLIC_HEADERS := \
	src/libregnum.h \
	src/lrg-version.h \
	src/lrg-types.h \
	src/lrg-enums.h \
	src/lrg-log.h \
	src/core/lrg-engine.h \
	src/core/lrg-registry.h \
	src/core/lrg-data-loader.h \
	src/core/lrg-math3d.h \
	src/core/lrg-color-gradient.h \
	src/core/lrg-asset-meta.h \
	src/core/lrg-asset-manager.h \
	src/core/lrg-asset-pack.h \
	src/core/lrg-pack-writer.h \
	src/core/lrg-event.h \
	src/core/lrg-event-listener.h \
	src/core/lrg-event-bus.h \
	src/core/lrg-random-stream.h \
	src/core/lrg-cpu-affinity.h \
	src/core/lrg-platform.h \
	src/core/lrg-args-file.h \
	src/core/lrg-prewarmable.h \
	src/core/lrg-prewarm.h \
	src/core/lrg-asset-cache.h \
	src/core/lrg-timer-manager.h \
	src/graphics/lrg-drawable.h \
	src/graphics/lrg-window.h \
	src/graphics/lrg-grl-window.h \
	src/graphics/lrg-camera.h \
	src/graphics/lrg-camera2d.h \
	src/graphics/lrg-camera3d.h \
	src/graphics/lrg-camera-isometric.h \
	src/graphics/lrg-camera-topdown.h \
	src/graphics/lrg-camera-sideon.h \
	src/graphics/lrg-camera-firstperson.h \
	src/graphics/lrg-camera-thirdperson.h \
	src/graphics/lrg-camera-zoom.h \
	src/graphics/lrg-renderer.h \
	src/graphics/lrg-image-canvas.h \
	src/imageedit/lrg-image-layer.h \
	src/imageedit/lrg-image-document.h \
	src/pixelart/lrg-palette.h \
	src/pixelart/lrg-pixel-selection.h \
	src/pixelart/lrg-pixel-scale.h \
	src/pixelart/lrg-pixel-painter.h \
	src/pixelart/lrg-pixel-cleanup.h \
	src/pixelart/lrg-pixel-animation.h \
	src/pixelart/lrg-aseprite.h \
	src/pixelart/lrg-tile-generator.h \
	src/graphics/lrg-vector-image.h \
	src/graphics/lrg-gltf-info.h \
	src/graphics/lrg-dds-image.h \
	src/graphics/lrg-glsl.h \
	src/graphics/lrg-texture-codec.h \
	src/graphics/lrg-gpu-caps.h \
	src/graphics/lrg-gpu-compute.h \
	src/graphics/lrg-texture-upload.h \
	src/graphics/lrg-gltf-geometry.h \
	src/graphics/lrg-meshopt.h \
	src/graphics/lrg-model-animator.h \
	src/graphics/lrg-static-batch.h \
	src/graphics/lrg-terrain-detail.h \
	src/graphics/lrg-water-surface.h \
	src/graphics/lrg-grass-field.h \
	src/graphics/lrg-tree-mesh.h \
	src/graphics/lrg-horizon-ring.h \
	src/graphics/lrg-skinned-mesh.h \
	src/graphics/lrg-billboard-batch.h \
	src/graphics/lrg-beam.h \
	src/graphics/lrg-terrain.h \
	src/graphics/lrg-terrain-asset.h \
	src/graphics/lrg-terrain-brush.h \
	src/graphics/lrg-foliage.h \
	src/graphics/lrg-water-body.h \
	src/graphics/lrg-sky-dome.h \
	src/graphics/lrg-sky-bodies.h \
	src/graphics/lrg-light-set.h \
	src/graphics/lrg-uv-unwrap.h \
	src/graphics/lrg-skinned-sprite.h \
	src/graphics/lrg-image-raster.h \
	src/graphics/lrg-material.h \
	src/graphics/lrg-shader-asset.h \
	src/graphics/lrg-shader-graph.h \
	src/graphics/lrg-hdr-image.h \
	src/graphics/lrg-hdr-canvas.h \
	src/graphics/lrg-image-resample.h \
	src/graphics/lrg-frame-layout.h \
	src/graphics/lrg-depth-prepass.h \
	src/graphics/lrg-ssao.h \
	src/graphics/lrg-decal.h \
	src/graphics/lrg-mesh-simplify.h \
	src/graphics/lrg-lod-group.h \
	src/graphics/lrg-texture-sampling.h \
	src/shading/lrg-sdf.h \
	src/shading/lrg-noise.h \
	src/shading/lrg-procedural-texture.h \
	src/voxel/lrg-voxel-types.h \
	src/voxel/lrg-voxel-chunk.h \
	src/voxel/lrg-voxel-source.h \
	src/voxel/lrg-voxel-volume.h \
	src/voxel/lrg-voxel-block-registry.h \
	src/voxel/lrg-voxel-palette.h \
	src/voxel/lrg-voxel-world.h \
	src/voxel/lrg-voxel-edit-batch.h \
	src/voxel/lrg-voxel-raycast.h \
	src/voxel/lrg-voxel-fluid-types.h \
	src/voxel/lrg-voxel-fluid.h \
	src/voxel/lrg-voxel-fluid-fx.h \
	src/voxel/lrg-voxel-weather-fx.h \
	src/voxel/lrg-voxel-wetness.h \
	src/voxel/lrg-voxel-region-store.h \
	src/voxel/lrg-voxel-mesh-data.h \
	src/voxel/lrg-voxel-mesher.h \
	src/voxel/lrg-voxel-renderer.h \
	src/voxel/lrg-voxel-generator.h \
	src/voxel/lrg-voxel-noise-generator.h \
	src/voxel/lrg-voxel-streamer.h \
	src/voxel/lrg-voxel-lighting.h \
	src/voxel/lrg-voxel-model.h \
	src/voxel/lrg-voxel-vox.h \
	src/voxel/lrg-voxel-qb.h \
	src/voxel/lrg-voxelizer.h \
	src/voxel/lrg-voxel-rig.h \
	src/voxel/lrg-voxel-frame-animation.h \
	src/voxel/lrg-voxel-physics.h \
	src/voxel/lrg-voxel-nav.h \
	src/voxel/lrg-voxel-body.h \
	src/voxel/lrg-voxel-grid.h \
	src/voxel/lrg-voxel-components.h \
	src/destruction/lrg-destruction-types.h \
	src/destruction/lrg-destruction-material.h \
	src/destruction/lrg-damage-event.h \
	src/destruction/lrg-destructible.h \
	src/destruction/lrg-debris-manager.h \
	src/destruction/lrg-fire-profile.h \
	src/destruction/lrg-fire-system.h \
	src/destruction/lrg-fire-component.h \
	src/destruction/lrg-destruction-world.h \
	src/destruction/lrg-destruction-effects.h \
	src/destruction/lrg-stress-solver.h \
	src/destruction/lrg-destructible-mesh.h \
	src/destruction/lrg-destructible-structure.h \
	src/destruction/lrg-destructible-terrain.h \
	src/destruction/lrg-destructible-heightfield.h \
	src/destruction/lrg-destructible-terrain2d.h \
	src/destruction/lrg-destructible-tilemap.h \
	src/destruction/lrg-sprite-shatter.h \
	src/destruction/lrg-voxel-destructible.h \
	src/destruction/lrg-deformable-mesh.h \
	src/world3d/components/lrg-deformable-component.h \
	src/world3d/components/lrg-sculpt-component.h \
	src/world3d/components/lrg-lamp-component.h \
	src/world3d/components/lrg-destructible-terrain-component.h \
	src/world3d/components/lrg-destructible-mesh-component.h \
	src/ecs/lrg-component.h \
	src/ecs/lrg-game-object.h \
	src/ecs/lrg-world.h \
	src/ecs/components/lrg-sprite-component.h \
	src/ecs/components/lrg-skeleton2d-component.h \
	src/ecs/components/lrg-collider-component.h \
	src/ecs/components/lrg-transform-component.h \
	src/ecs/components/lrg-animator-component.h \
	src/ecs/components/lrg-script-component.h \
	src/input/lrg-input.h \
	src/input/lrg-input-manager.h \
	src/input/lrg-input-keyboard.h \
	src/input/lrg-input-mouse.h \
	src/input/lrg-input-gamepad.h \
	src/input/lrg-controller.h \
	src/input/lrg-controller-rumble.h \
	src/input/lrg-input-steam-controller.h \
	src/input/lrg-gyro-aim.h \
	src/input/lrg-input-mock.h \
	src/input/lrg-input-software.h \
	src/input/lrg-input-merge.h \
	src/input/lrg-input-binding.h \
	src/input/lrg-input-action.h \
	src/input/lrg-input-map.h \
	src/input/lrg-binding-catalog.h \
	src/input/lrg-touch-tracker.h \
	src/input/lrg-touch-button.h \
	src/input/lrg-touch-controls.h \
	src/actionbar/lrg-action-slot.h \
	src/actionbar/lrg-action-slot-provider.h \
	src/actionbar/lrg-action-bar.h \
	src/hud/lrg-hud-layout.h \
	src/hud/lrg-floating-text.h \
	src/hud/lrg-radial-menu.h \
	src/hud/lrg-feed.h \
	src/shapes/lrg-shape.h \
	src/shapes/lrg-shape2d.h \
	src/shapes/lrg-shape3d.h \
	src/shapes/lrg-sphere3d.h \
	src/shapes/lrg-cube3d.h \
	src/shapes/lrg-line3d.h \
	src/shapes/lrg-text2d.h \
	src/shapes/lrg-rectangle2d.h \
	src/shapes/lrg-circle2d.h \
	src/shapes/lrg-cylinder3d.h \
	src/shapes/lrg-cone3d.h \
	src/shapes/lrg-plane3d.h \
	src/shapes/lrg-grid3d.h \
	src/shapes/lrg-circle3d.h \
	src/shapes/lrg-torus3d.h \
	src/shapes/lrg-icosphere3d.h \
	src/paint/lrg-paint-types.h \
	src/paint/lrg-paint-list.h \
	src/paint/lrg-paint-renderer.h \
	src/paint/lrg-paint-fx.h \
	src/paint/lrg-paint-icons.h \
	src/paint/lrg-paint-font.h \
	src/paint/lrg-paint-emoji.h \
	src/ui/lrg-ui-event.h \
	src/ui/lrg-ui-author.h \
	src/ui/lrg-widget.h \
	src/ui/lrg-container.h \
	src/ui/lrg-label.h \
	src/ui/lrg-tooltip.h \
	src/ui/lrg-tooltip-layout.h \
	src/ui/lrg-button.h \
	src/ui/lrg-panel.h \
	src/ui/lrg-vbox.h \
	src/ui/lrg-hbox.h \
	src/ui/lrg-grid.h \
	src/ui/lrg-tab-view.h \
	src/ui/lrg-canvas-input.h \
	src/ui/lrg-canvas.h \
	src/ui/lrg-checkbox.h \
	src/ui/lrg-progress-bar.h \
	src/ui/lrg-image.h \
	src/ui/lrg-slider.h \
	src/ui/lrg-text-input.h \
	src/ui/lrg-style.h \
	src/ui/lrg-theme.h \
	src/ui/lrg-overlay.h \
	src/ui/lrg-scroll-box.h \
	src/ui/lrg-separator.h \
	src/ui/lrg-spin-box.h \
	src/ui/lrg-combo-box.h \
	src/ui/lrg-dialog.h \
	src/ui/lrg-toast.h \
	src/ui/lrg-toast-queue.h \
	src/ui/lrg-flow-list.h \
	src/ui/lrg-list-view.h \
	src/ui/lrg-table.h \
	src/ui/lrg-tree-view.h \
	src/ui/lrg-tile-view.h \
	src/ui/lrg-splitter.h \
	src/ui/lrg-expander.h \
	src/ui/lrg-wrap-box.h \
	src/ui/lrg-color-picker.h \
	src/ui/lrg-rating.h \
	src/ui/lrg-date-picker.h \
	src/ui/lrg-time-picker.h \
	src/ui/lrg-breadcrumb.h \
	src/ui/lrg-markdown-label.h \
	src/ui/lrg-island.h \
	src/ui/lrg-ui-loader.h \
	src/ui/lrg-ui-inspector.h \
	src/ui/lrg-menu.h \
	src/ui/lrg-menu-bar.h \
	src/ui/lrg-viewport.h \
	src/ui/lrg-custom-widget.h \
	src/ui/lrg-anchor-layout.h \
	src/ui/lrg-switcher.h \
	src/ui/lrg-size-box.h \
	src/ui/lrg-text-area.h \
	src/ui/lrg-input-method.h \
	src/ui/lrg-clipboard-reader.h \
	src/ui/lrg-window-frame.h \
	src/ui/lrg-text-editor.h \
	src/ui/lrg-text-layout.h \
	src/ui/lrg-syntax.h \
	src/ui/lrg-node-graph.h \
	src/ui/lrg-timeline-view.h \
	src/ui/lrg-dock-area.h \
	src/ui/lrg-ui-actions.h \
	src/ui/lrg-file-browser.h \
	src/ui/lrg-file-dialog.h \
	src/ui/lrg-block-editor.h \
	src/ui/lrg-notification.h \
	src/ui/lrg-header-bar.h \
	src/ui/lrg-pagination.h \
	src/ui/lrg-drag.h \
	src/ui/lrg-drop-target.h \
	src/ui/lrg-property-source.h \
	src/ui/lrg-property-grid.h \
	src/ui/lrg-inspector-nested.h \
	src/ui/lrg-vector-edit.h \
	src/ui/lrg-curve-edit.h \
	src/ui/lrg-gradient-edit.h \
	src/tilemap/lrg-tileset.h \
	src/tilemap/lrg-tilemap-layer.h \
	src/tilemap/lrg-tilemap.h \
	src/tilemap/lrg-rule-tile.h \
	src/tilemap/lrg-tiled-map.h \
	src/save/lrg-saveable.h \
	src/save/lrg-save-context.h \
	src/save/lrg-save-game.h \
	src/save/lrg-save-manager.h \
	src/save/lrg-save-document.h \
	src/save/lrg-save-migrator.h \
	src/dialog/lrg-dialog-response.h \
	src/dialog/lrg-dialog-node.h \
	src/dialog/lrg-dialog-tree.h \
	src/dialog/lrg-dialog-runner.h \
	src/quest/lrg-quest-objective.h \
	src/quest/lrg-quest-def.h \
	src/quest/lrg-quest-instance.h \
	src/quest/lrg-quest-log.h \
	src/core/lrg-reset-schedule.h \
	src/quest/lrg-quest-chain.h \
	src/quest/lrg-quest-tracker.h \
	src/guidance/lrg-waypoint.h \
	src/guidance/lrg-waypoint-indicator.h \
	src/guidance/lrg-beacon.h \
	src/progression/lrg-experience-curve.h \
	src/progression/lrg-ability-def.h \
	src/progression/lrg-spellbook.h \
	src/progression/lrg-cooldown-set.h \
	src/progression/lrg-aura.h \
	src/progression/lrg-aura-set.h \
	src/progression/lrg-vital.h \
	src/progression/lrg-talent-tree.h \
	src/progression/lrg-talent-loadout.h \
	src/progression/lrg-talent-book.h \
	src/profession/lrg-skill-band.h \
	src/profession/lrg-profession-def.h \
	src/profession/lrg-recipe-def.h \
	src/profession/lrg-gather-node-def.h \
	src/profession/lrg-profession-state.h \
	src/collection/lrg-collectible-def.h \
	src/collection/lrg-mount-def.h \
	src/collection/lrg-pet-def.h \
	src/collection/lrg-collection.h \
	src/collection/lrg-companion-brain.h \
	src/audio/lrg-sound-bank.h \
	src/audio/lrg-music-track.h \
	src/audio/lrg-audio-manager.h \
	src/audio/lrg-wave-data.h \
	src/audio/lrg-hrtf.h \
	src/audio/lrg-binaural.h \
	src/audio/lrg-hrtf-fitting.h \
	src/audio/lrg-audio-mixer.h \
	src/audio/lrg-mixer-asset.h \
	src/audio/lrg-procedural-audio.h \
	src/audio/lrg-midi-synth.h \
	src/audio/lrg-audio-effect.h \
	src/audio/lrg-reverb.h \
	src/audio/lrg-low-pass.h \
	src/audio/lrg-high-pass.h \
	src/audio/lrg-echo.h \
	src/audio/lrg-chorus.h \
	src/audio/lrg-pitch-shift.h \
	src/audio/lrg-audio-bus.h \
	src/audio/lrg-sound-bed.h \
	src/audio/lrg-midi-output.h \
	src/audio/lrg-midi-output-alsa.h \
	src/audio/lrg-midi-sequencer.h \
	src/audio/lrg-foley.h \
	src/audio/lrg-audio-source.h \
	src/audio/lrg-foley-patch.h \
	src/audio/lrg-audio-analysis.h \
	src/audio/lrg-audio-encoder.h \
	src/music/lrg-song.h \
	src/music/lrg-midi-file.h \
	src/music/lrg-song-import.h \
	src/music/lrg-song-player.h \
	src/music/lrg-instrument.h \
	src/music/lrg-synth.h \
	src/music/lrg-drum-machine.h \
	src/music/lrg-sampler.h \
	src/music/lrg-sound-font-instrument.h \
	src/music/lrg-foley-instrument.h \
	src/audio/lrg-limiter.h \
	src/audio/lrg-distortion.h \
	src/audio/lrg-equalizer.h \
	src/audio/lrg-stereo-widener.h \
	src/audio/lrg-filter.h \
	src/audio/lrg-gate.h \
	src/audio/lrg-compressor.h \
	src/inventory/lrg-item-def.h \
	src/inventory/lrg-item-stack.h \
	src/inventory/lrg-inventory.h \
	src/inventory/lrg-equipment.h \
	src/i18n/lrg-locale.h \
	src/i18n/lrg-csv.h \
	src/i18n/lrg-localization.h \
	src/i18n/lrg-po.h \
	src/pathfinding/lrg-nav-cell.h \
	src/pathfinding/lrg-path.h \
	src/pathfinding/lrg-nav-grid.h \
	src/pathfinding/lrg-pathfinder.h \
	src/pathfinding/lrg-nav-bake.h \
	src/pathfinding/lrg-nav-agent.h \
	src/pathfinding/lrg-nav-mesh.h \
	src/pathfinding/lrg-nav-poly-mesh.h \
	src/pathfinding/lrg-nav-poly-mesh-cache.h \
	src/pathfinding/lrg-nav-rebaker.h \
	src/pathfinding/lrg-nav-level.h \
	src/pathfinding/lrg-actor-mover.h \
	src/procgen/lrg-procgen-grid.h \
	src/procgen/lrg-procgen-tile-rules.h \
	src/procgen/lrg-procgen-generator.h \
	src/procgen/lrg-procgen-bsp.h \
	src/procgen/lrg-procgen-caves.h \
	src/procgen/lrg-procgen-wfc.h \
	src/procgen/lrg-procgen-drunkard.h \
	src/procgen/lrg-procgen-noise.h \
	src/procgen/lrg-procgen-dungeon.h \
	src/procgen/lrg-procgen-structure.h \
	src/generate/lrg-asset-generation.h \
	src/generate/lrg-asset-validation.h \
	src/generate/lrg-asset-cleanup.h \
	src/generate/lrg-asset-request.h \
	src/generate/lrg-generated-asset.h \
	src/generate/lrg-asset-generator.h \
	src/generate/lrg-mock-asset-generator.h \
	src/generate/lrg-http-asset-generator.h \
	src/generate/lrg-ai-asset-generator.h \
	src/ai/lrg-blackboard.h \
	src/ai/lrg-bt-node.h \
	src/ai/lrg-bt-composite.h \
	src/ai/lrg-bt-decorator.h \
	src/ai/lrg-bt-leaf.h \
	src/ai/lrg-behavior-tree.h \
	src/ai/lrg-bt-asset.h \
	src/ai/lrg-logic-machine.h \
	src/ai/lrg-decision.h \
	src/ai/lrg-decider.h \
	src/ai/lrg-decision-brain.h \
	src/ai/lrg-bt-judgment.h \
	src/ai/lrg-breach-planner.h \
	src/ai/lrg-destruction-sense.h \
	src/ai/lrg-bt-destruction.h \
	src/physics/lrg-collision-info.h \
	src/physics/lrg-rigid-body.h \
	src/physics/lrg-rope.h \
	src/physics/lrg-physics-world.h \
	src/physics/lrg-wall-set.h \
	src/physics/lrg-collision-mesh.h \
	src/physics/lrg-solid-geometry.h \
	src/physics/lrg-collision-model.h \
	src/physics/lrg-character-controller.h \
	src/physics/lrg-dynamics.h \
	src/physics/lrg-dynamics-state.h \
	src/physics/lrg-physics-shape.h \
	src/physics/lrg-collide.h \
	src/physics/lrg-broadphase.h \
	src/physics/lrg-physics-layers.h \
	src/physics/lrg-contact-solver.h \
	src/physics/lrg-island.h \
	src/physics/lrg-joint.h \
	src/physics/lrg-ragdoll.h \
	src/physics/lrg-living-body.h \
	src/physics/lrg-cloth.h \
	src/physics/lrg-fracture.h \
	src/debug/lrg-profiler.h \
	src/debug/lrg-gpu-timer.h \
	src/debug/lrg-frame-capture.h \
	src/debug/lrg-memory-profiler.h \
	src/debug/lrg-debug-draw.h \
	src/debug/lrg-debug-console.h \
	src/debug/lrg-debug-overlay.h \
	src/debug/lrg-inspector.h \
	src/mod/lrg-mod-manifest.h \
	src/mod/lrg-mod.h \
	src/mod/lrg-mod-loader.h \
	src/mod/lrg-mod-manager.h \
	src/mod/lrg-modable.h \
	src/mod/lrg-providers.h \
	src/gamemodule/lrg-configurable.h \
	src/gamemodule/lrg-game-host.h \
	src/gamemodule/lrg-standalone-host.h \
	src/gamemodule/lrg-headless-host.h \
	src/gamemodule/lrg-loaded-game.h \
	src/gamemodule/lrg-game-module-macros.h \
	src/dlc/lrg-dlc-ownership.h \
	src/dlc/lrg-dlc-ownership-steam.h \
	src/dlc/lrg-dlc-ownership-license.h \
	src/dlc/lrg-dlc-ownership-manifest.h \
	src/dlc/lrg-dlc.h \
	src/dlc/lrg-expansion-pack.h \
	src/dlc/lrg-cosmetic-pack.h \
	src/dlc/lrg-quest-pack.h \
	src/dlc/lrg-item-pack.h \
	src/dlc/lrg-character-pack.h \
	src/dlc/lrg-map-pack.h \
	src/mmo/lrg-mmo-realm.h \
	src/mmo/lrg-mmo-replicator.h \
	src/mmo/lrg-mmo-destruction-replicator.h \
	src/mmo/lrg-mmo-destruction-replica.h \
	src/mmo/lrg-mmo-group.h \
	src/mmo/lrg-mmo-simulation.h \
	src/mmo/lrg-mmo-content.h \
	src/mmo/lrg-mmo-season.h \
	src/mmo/lrg-mmo-datagram.h \
	src/mmo/lrg-mmo-shard-directory.h \
	src/mmo/lrg-mmo-replica.h \
	src/mmo/lrg-mmo-market.h \
	src/mmo/lrg-mmo-holdings.h \
	src/mmo/lrg-mmo-social.h \
	src/mmo/lrg-mmo-prediction.h \
	src/mmo/lrg-mmo-gate.h \
	src/mmo/lrg-mmo-matchmaker.h \
	src/mmo/lrg-mmo-instances.h \
	src/mmo/lrg-mmo-lockout.h \
	src/mmo/lrg-mmo-tag-board.h \
	src/mmo/lrg-mmo-protocol.h \
	src/mmo/lrg-mmo-auth.h \
	src/mmo/lrg-mmo-store.h \
	src/net/lrg-net-message.h \
	src/net/lrg-net-peer.h \
	src/net/lrg-net-server.h \
	src/net/lrg-net-client.h \
	src/net/lrg-net-stats.h \
	src/net/lrg-lag-compensator.h \
	src/net/lrg-datagram-socket.h \
	src/net/lrg-virtual-internet.h \
	src/net/lrg-relay-ticket.h \
	src/net/lrg-relay-server.h \
	src/net/lrg-nat-traversal.h \
	src/net/lrg-match-broadcast.h \
	src/net/lrg-match-viewer.h \
	src/replay/lrg-state-buffer.h \
	src/replay/lrg-sim-stateful.h \
	src/replay/lrg-input-snapshot.h \
	src/replay/lrg-simulation.h \
	src/replay/lrg-replay.h \
	src/replay/lrg-rollback-transport.h \
	src/replay/lrg-loopback-transport.h \
	src/replay/lrg-udp-transport.h \
	src/replay/lrg-sealed-transport.h \
	src/replay/lrg-rollback-session.h \
	src/world3d/lrg-bounding-box3d.h \
	src/world3d/lrg-spawn-point3d.h \
	src/world3d/lrg-trigger3d.h \
	src/world3d/lrg-octree.h \
	src/world3d/lrg-portal.h \
	src/world3d/lrg-sector.h \
	src/world3d/lrg-level3d.h \
	src/world3d/lrg-entity3d.h \
	src/world3d/lrg-world3d.h \
	src/world3d/lrg-world-time.h \
	src/world3d/lrg-world3d-renderer.h \
	src/world3d/lrg-render-quality.h \
	src/world3d/components/lrg-mesh-renderer-component.h \
	src/world3d/components/lrg-light-component.h \
	src/world3d/components/lrg-camera-component.h \
	src/world3d/components/lrg-audio-source-component.h \
	src/world3d/components/lrg-audio-listener-component.h \
	src/world3d/components/lrg-vr-head-component.h \
	src/world3d/components/lrg-billboard-component.h \
	src/world3d/components/lrg-tilemap-component.h \
	src/world3d/components/lrg-spawn-component.h \
	src/world3d/components/lrg-trigger-component.h \
	src/world3d/components/lrg-skinned-model-component.h \
	src/world3d/components/lrg-decal-component.h \
	src/world3d/components/lrg-lod-component.h \
	src/world3d/components/lrg-animator-component3d.h \
	src/world3d/components/lrg-sequence-component.h \
	src/world3d/components/lrg-rigid-body-component.h \
	src/world3d/components/lrg-ragdoll-component.h \
	src/world3d/components/lrg-collider-component3d.h \
	src/world3d/components/lrg-joint-component.h \
	src/world3d/components/lrg-cloth-component.h \
	src/world3d/components/lrg-destructible-component.h \
	src/world3d/components/lrg-nav-agent-component.h \
	src/world3d/components/lrg-ai-component.h \
	src/world3d/components/lrg-particle-component.h \
	src/world3d/components/lrg-terrain-component.h \
	src/world3d/components/lrg-foliage-component.h \
	src/world3d/components/lrg-water-component.h \
	src/world3d/components/lrg-reflection-probe-component.h \
	src/world3d/lrg-portal-system.h \
	src/scene/lrg-material3d.h \
	src/scene/lrg-scene-object.h \
	src/scene/lrg-scene-entity.h \
	src/scene/lrg-scene.h \
	src/scene/lrg-scene-serializer.h \
	src/scene/lrg-scene-serializer-yaml.h \
	src/scene/lrg-scene-serializer-blender.h \
	src/scene/lrg-mesh-data.h \
	src/scene/lrg-mesh-surface.h \
	src/modelling/lrg-sdf-mesher.h \
	src/modelling/lrg-sdf-shape.h \
	src/modelling/lrg-mesh-field.h \
	src/modelling/lrg-mesh-profile.h \
	src/modelling/lrg-mesh-modify.h \
	src/modelling/lrg-mesh-sculpt.h \
	src/modelling/lrg-sculpt-settings.h \
	src/modelling/lrg-mesh-recipe.h \
	src/landscape/lrg-tree.h \
	src/landscape/lrg-landscape.h \
	src/landscape/lrg-landscape-component.h \
	src/modelling/lrg-mesh-multires.h \
	src/scene/lrg-gltf-writer.h \
	src/scene/lrg-obj-writer.h \
	src/scene/lrg-mesh-painter.h \
	src/scene/lrg-mesh-baker.h \
	src/scene/lrg-auto-rig.h \
	src/animation/lrg-rig.h \
	src/animation/lrg-gait.h \
	src/animation/lrg-motion.h \
	src/person/lrg-person.h \
	src/person/lrg-headwear.h \
	src/person/lrg-headwear-component.h \
	src/person/lrg-person-component.h \
	src/person/lrg-living-component.h \
	src/person/lrg-flesh-component.h \
	src/substance/lrg-substance-property.h \
	src/substance/lrg-substance-ask.h \
	src/substance/lrg-substance.h \
	src/substance/lrg-substance-pair.h \
	src/substance/lrg-substance-library.h \
	src/substance/lrg-substance-parts.h \
	src/substance/lrg-substance-bridge.h \
	src/substance/lrg-made-of.h \
	src/air/lrg-air-material.h \
	src/air/lrg-air-surface-component.h \
	src/air/lrg-air-grid.h \
	src/air/lrg-air-wave.h \
	src/air/lrg-air-wind-noise.h \
	src/air/lrg-air-component.h \
	src/air/lrg-air-paths.h \
	src/air/lrg-air-responses.h \
	src/air/lrg-air-sound.h \
	src/air/lrg-air-sound-component.h \
	src/air/lrg-air-pulse.h \
	src/air/lrg-impact.h \
	src/air/lrg-shot-profile.h \
	src/air/lrg-blast.h \
	src/air/lrg-air-free-field.h \
	src/air/lrg-air-microphone.h \
	src/air/lrg-air-sound-bus.h \
	src/air/lrg-contact-sounds.h \
	src/air/lrg-air-gun-component.h \
	src/air/lrg-air-charge-component.h \
	src/air/lrg-air-gas.h \
	src/air/lrg-air-layers.h \
	src/air/lrg-air-breath.h \
	src/air/lrg-air-wind.h \
	src/air/lrg-air-flow.h \
	src/air/lrg-air-forces.h \
	src/air/lrg-air-follow.h \
	src/air/lrg-air-smoke.h \
	src/air/lrg-air-flow-component.h \
	src/air/lrg-air-smoke-component.h \
	src/air/lrg-air-pane-component.h \
	src/air/lrg-air-devices.h \
	src/air/lrg-air-slice.h \
	src/air/lrg-air-report.h \
	src/air/lrg-air-net.h \
	src/liquid/lrg-liquid.h \
	src/liquid/lrg-liquid-matter.h \
	src/liquid/lrg-liquid-field.h \
	src/liquid/lrg-buoyancy.h \
	src/liquid/lrg-liquid-flow.h \
	src/liquid/lrg-liquid-component.h \
	src/liquid/lrg-liquid-particles.h \
	src/liquid/lrg-liquid-renderer.h \
	src/liquid/lrg-liquid-sound.h \
	src/liquid/lrg-liquid-bubbles.h \
	src/liquid/lrg-liquid-bubbles-component.h \
	src/substance/lrg-sessile.h \
	src/substance/lrg-surface-drops.h \
	src/substance/lrg-surface-drops-join.h \
	src/substance/lrg-surface-drops-renderer.h \
	src/substance/lrg-surface-drops-component.h \
	src/substance/lrg-gelatin.h \
	src/substance/lrg-gelatin-component.h \
	src/substance/lrg-climate.h \
	src/substance/lrg-ageing-settings.h \
	src/substance/lrg-ageing-component.h \
	src/substance/lrg-melt-pool.h \
	src/substance/lrg-ageing-law.h \
	src/substance/lrg-ageing.h \
	src/substance/lrg-heating.h \
	src/substance/lrg-heating-join.h \
	src/substance/lrg-ageing-join.h \
	src/substance/lrg-ageing-map.h \
	src/life/lrg-world-clock.h \
	src/life/lrg-outdoors.h \
	src/life/lrg-warm-body.h \
	src/life/lrg-scent-field.h \
	src/life/lrg-routine.h \
	src/life/lrg-species.h \
	src/life/lrg-life.h \
	src/life/lrg-ecology.h \
	src/life/lrg-creature-component.h \
	src/life/lrg-place-component.h \
	src/life/lrg-region-component.h \
	src/life/lrg-gait-component.h \
	src/life/lrg-door-component.h \
	src/life/lrg-life-component.h \
	src/life/lrg-life-brain.h \
	src/life/lrg-life-replicator.h \
	src/electric/lrg-circuit.h \
	src/machine/lrg-drive-train.h \
	src/machine/lrg-hydraulics.h \
	src/machine/lrg-hydraulics-component.h \
	src/machine/lrg-motor-sound.h \
	src/machine/lrg-machine-component.h \
	src/machine/lrg-machine-parts.h \
	src/machine/lrg-motor-component.h \
	src/automotive/lrg-suspension.h \
	src/automotive/lrg-brakes.h \
	src/automotive/lrg-tire-air.h \
	src/automotive/lrg-tire-air-sound.h \
	src/automotive/lrg-crumple-sound.h \
	src/automotive/lrg-crash-test.h \
	src/automotive/lrg-vehicle-setup.h \
	src/automotive/lrg-vehicle-bench.h \
	src/automotive/lrg-vehicle-telemetry.h \
	src/automotive/lrg-vehicle-setup-view.h \
	src/automotive/lrg-car-leaks.h \
	src/automotive/lrg-car-leaks-component.h \
	src/automotive/lrg-brake-glow-component.h \
	src/automotive/lrg-combustion.h \
	src/automotive/lrg-traction.h \
	src/automotive/lrg-gearbox.h \
	src/automotive/lrg-tire.h \
	src/automotive/lrg-drive-aids.h \
	src/automotive/lrg-motor-vehicle.h \
	src/automotive/lrg-track-drive.h \
	src/automotive/lrg-track-drive-component.h \
	src/automotive/lrg-machine-parts-component.h \
	src/ground/lrg-ground.h \
	src/ground/lrg-ground-shape.h \
	src/ground/lrg-ground-wheel.h \
	src/ground/lrg-ground-net.h \
	src/ground/lrg-ground-tool.h \
	src/ground/lrg-ground-component.h \
	src/ground/lrg-ground-tool-component.h \
	src/ground/lrg-ground-renderer.h \
	src/ground/lrg-ground-spray.h \
	src/ground/lrg-ground-blast.h \
	src/ground/lrg-ground-weather.h \
	src/automotive/lrg-car-state.h \
	src/automotive/lrg-crumple.h \
	src/automotive/lrg-occupant.h \
	src/automotive/lrg-tow-anchor.h \
	src/automotive/lrg-tow-line.h \
	src/automotive/lrg-winch.h \
	src/automotive/lrg-drive-line.h \
	src/automotive/lrg-drive-line-component.h \
	src/automotive/lrg-drive-route.h \
	src/automotive/lrg-motor-driver.h \
	src/automotive/lrg-motor-driver-component.h \
	src/automotive/lrg-machine-operator-component.h \
	src/automotive/lrg-tow-anchor-component.h \
	src/automotive/lrg-tow-line-component.h \
	src/automotive/lrg-vehicle-winch-component.h \
	src/automotive/lrg-coupling-component.h \
	src/automotive/lrg-coupling.h \
	src/foot/lrg-footwear.h \
	src/foot/lrg-stride.h \
	src/foot/lrg-footstep-sound.h \
	src/foot/lrg-effort.h \
	src/foot/lrg-walker-component.h \
	src/firearm/lrg-projectile.h \
	src/flame/lrg-flame.h \
	src/flame/lrg-burn.h \
	src/flame/lrg-flame-component.h \
	src/flame/lrg-open-air.h \
	src/flame/lrg-shimmer-component.h \
	src/flame/lrg-wisp-component.h \
	src/flame/lrg-smoke-veil.h \
	src/fight/lrg-trail.h \
	src/fight/lrg-fighter.h \
	src/fight/lrg-fighter-component.h \
	src/explosive/lrg-snuff.h \
	src/explosive/lrg-casing.h \
	src/explosive/lrg-blowout.h \
	src/explosive/lrg-smoke-component.h \
	src/explosive/lrg-grenade-component.h \
	src/explosive/lrg-blowout-component.h \
	src/explosive/lrg-quench.h \
	src/explosive/lrg-sprayer-component.h \
	src/flame/lrg-flame-sound.h \
	src/firearm/lrg-cartridge.h \
	src/firearm/lrg-trajectory.h \
	src/firearm/lrg-action.h \
	src/firearm/lrg-barrel.h \
	src/firearm/lrg-firearm.h \
	src/firearm/lrg-aim.h \
	src/firearm/lrg-firearm-systems.h \
	src/firearm/lrg-firearm-component.h \
	src/firearm/lrg-shooter-component.h \
	src/automotive/lrg-gauge.h \
	src/automotive/lrg-gauge-set.h \
	src/automotive/lrg-gauge-component.h \
	src/automotive/lrg-car-electrics.h \
	src/automotive/lrg-cooling.h \
	src/automotive/lrg-lubrication.h \
	src/automotive/lrg-car-wear.h \
	src/automotive/lrg-car-exhaust.h \
	src/automotive/lrg-car-exhaust-component.h \
	src/automotive/lrg-cabin.h \
	src/automotive/lrg-glass-pane.h \
	src/automotive/lrg-wiper.h \
	src/automotive/lrg-car-glass.h \
	src/automotive/lrg-motor-vehicle-def.h \
	src/automotive/lrg-motor-vehicle-component.h \
	src/automotive/lrg-motor-input.h \
	src/automotive/lrg-vehicle-net.h \
	src/automotive/lrg-vehicle-replica.h \
	src/automotive/lrg-vehicle-systems.h \
	src/automotive/lrg-combustion-sound.h \
	src/automotive/lrg-tire-sound.h \
	src/automotive/lrg-traction-sound.h \
	src/automotive/lrg-vehicle-sound-component.h \
	src/automotive/lrg-car-lamp-component.h \
	src/automotive/lrg-car-sound.h \
	src/automotive/lrg-hydraulic-sound.h \
	src/automotive/lrg-track-sound.h \
	src/automotive/lrg-machine-sound-component.h \
	src/automotive/lrg-car-glass-component.h \
	src/automotive/lrg-tire-marks-component.h \
	src/automotive/lrg-tire-smoke-component.h \
	src/electric/lrg-wiring.h \
	src/electric/lrg-electric-net.h \
	src/electric/lrg-control-net.h \
	src/electric/lrg-control-component.h \
	src/electric/lrg-electrode.h \
	src/electric/lrg-shock.h \
	src/electric/lrg-electric-part.h \
	src/electric/lrg-shock-component.h \
	src/electric/lrg-powered.h \
	src/electric/lrg-appliance-component.h \
	src/electric/lrg-electric-component.h \
	src/bond/lrg-volatility.h \
	src/bond/lrg-bond.h \
	src/bond/lrg-bond-component.h \
	src/substance/lrg-condition-kinds.h \
	src/substance/lrg-condition-history.h \
	src/substance/lrg-condition-surface.h \
	src/substance/lrg-condition-settings.h \
	src/substance/lrg-condition-traits.h \
	src/substance/lrg-coat-law.h \
	src/substance/lrg-coat-water.h \
	src/substance/lrg-condition.h \
	src/substance/lrg-condition-store.h \
	src/substance/lrg-condition-component.h \
	src/substance/lrg-condition-look.h \
	src/depth/lrg-sea-column.h \
	src/depth/lrg-depth-ears.h \
	src/depth/lrg-hull-wall.h \
	src/depth/lrg-implosion.h \
	src/depth/lrg-hull.h \
	src/depth/lrg-hull-sound.h \
	src/depth/lrg-sea-column-component.h \
	src/depth/lrg-hull-component.h \
	src/depth/lrg-hull-mount-component.h \
	src/depth/lrg-ship-component.h \
	src/substance/lrg-failure-settings.h \
	src/substance/lrg-failure.h \
	src/substance/lrg-failure-level-component.h \
	src/substance/lrg-ballistics.h \
	src/substance/lrg-flight.h \
	src/substance/lrg-glance.h \
	src/substance/lrg-wound-settings.h \
	src/substance/lrg-anatomy.h \
	src/substance/lrg-bleeding.h \
	src/substance/lrg-blood.h \
	src/substance/lrg-wound-component.h \
	src/substance/lrg-failure-sheet.h \
	src/substance/lrg-failure-component.h \
	src/substance/lrg-failure-voxels.h \
	src/substance/lrg-failure-net.h \
	src/substance/lrg-stuff.h \
	src/substance/lrg-grain.h \
	src/substance/lrg-measured-curve.h \
	src/substance/lrg-section.h \
	src/substance/lrg-substance-bench.h \
	src/substance/lrg-substance-edit.h \
	src/substance/lrg-substance-test.h \
	src/substance/lrg-laminate.h \
	src/substance/lrg-sounding-plate.h \
	src/substance/lrg-fastening.h \
	src/substance/lrg-fastened.h \
	src/substance/lrg-strike.h \
	src/substance/lrg-driven.h \
	src/substance/lrg-driven-component.h \
	src/substance/lrg-strike-level.h \
	src/substance/lrg-strap.h \
	src/substance/lrg-change.h \
	src/substance/lrg-changing.h \
	src/substance/lrg-joined-beam.h \
	src/substance/lrg-joinery.h \
	src/substance/lrg-heap.h \
	src/substance/lrg-fastening-component.h \
	src/substance/lrg-strap-component.h \
	src/substance/lrg-change-component.h \
	src/substance/lrg-heap-component.h \
	src/soft/lrg-soft-thing.h \
	src/soft/lrg-soft-rods.h \
	src/soft/lrg-soft-body.h \
	src/soft/lrg-soft-world.h \
	src/soft/lrg-soft-spring.h \
	src/soft/lrg-soft-filling.h \
	src/soft/lrg-soft-level.h \
	src/soft/lrg-soft-net.h \
	src/soft/lrg-rod-component.h \
	src/soft/lrg-rope-component.h \
	src/soft/lrg-spring-component.h \
	src/soft/lrg-soft-body-component.h \
	src/soft/lrg-soft-fluff.h \
	src/soft/lrg-cushion-component.h \
	src/soft/lrg-inflatable-component.h \
	src/soft/lrg-flesh.h \
	src/ocean/lrg-sea.h \
	src/ocean/lrg-sea-patch.h \
	src/ocean/lrg-surf.h \
	src/ocean/lrg-ocean-sound.h \
	src/ocean/lrg-decompression.h \
	src/ocean/lrg-swimmer.h \
	src/ocean/lrg-ocean.h \
	src/ocean/lrg-ocean-component.h \
	src/ocean/lrg-swimmer-component.h \
	src/ocean/lrg-deck-water.h \
	src/ocean/lrg-raft-component.h \
	src/substance/lrg-layers.h \
	src/substance/lrg-mass.h \
	src/substance/lrg-weight.h \
	src/substance/lrg-touch.h \
	src/substance/lrg-filling.h \
	src/substance/lrg-handling.h \
	src/substance/lrg-body-build.h \
	src/substance/lrg-weight-component.h \
	src/substance/lrg-weight-settings.h \
	src/substance/lrg-pusher-component.h \
	src/substance/lrg-shelf-component.h \
	src/substance/lrg-weight-condition.h \
	src/groom/lrg-groom-shape.h \
	src/groom/lrg-instance-set.h \
	src/groom/lrg-scatter.h \
	src/groom/lrg-feather.h \
	src/groom/lrg-groom-layer.h \
	src/groom/lrg-groom-coat.h \
	src/groom/lrg-groom.h \
	src/groom/lrg-groom-motion.h \
	src/groom/lrg-hair-region.h \
	src/groom/lrg-hair-style.h \
	src/groom/lrg-groom-component.h \
	src/groom/lrg-coat-water-component.h \
	src/scripting/lrg-scripting.h \
	src/scripting/lrg-scripting-manager.h \
	src/scripting/lrg-script-module.h \
	src/scripting/lrg-scripting-native.h \
	src/scripting/lrg-script-host.h \
	src/scripting/lrg-script-task.h \
	src/scripting/lrg-script-scheduler.h \
	src/scripting/lrg-script-debugger.h \
	src/scripting/lrg-script-reloader.h \
	src/scripting/lrg-dap-server.h \
	src/scripting/lrg-scripting-graph.h \
	src/scripting/lrg-vscript-program.h \
	src/scripting/lrg-script-task-callback.h \
	src/settings/lrg-settings-group.h \
	src/settings/lrg-graphics-settings.h \
	src/settings/lrg-audio-settings.h \
	src/settings/lrg-settings.h \
	src/gamestate/lrg-game-state.h \
	src/gamestate/lrg-game-state-manager.h \
	src/crash/lrg-crash-dialog.h \
	src/crash/lrg-crash-dialog-terminal.h \
	src/crash/lrg-crash-reporter.h \
	src/sandbox/lrg-sandbox.h \
	src/control/lrg-command.h \
	src/control/lrg-command-registry.h \
	src/control/lrg-control-server.h \
	src/control/lrg-control-client.h \
	src/io/lrg-byte-reader.h \
	src/io/lrg-byte-writer.h \
	src/vfs/lrg-vfs-source.h \
	src/vfs/lrg-vfs.h \
	src/vfs/lrg-vfs-dir-source.h \
	src/crypto/lrg-big-num.h \
	src/crypto/lrg-srp6-client.h \
	src/crypto/lrg-arc4.h \
	src/auth/lrg-auth-key.h \
	src/auth/lrg-auth-keyring.h \
	src/auth/lrg-auth-policy.h \
	src/accessibility/lrg-color-filter.h \
	src/accessibility/lrg-accessibility-settings.h \
	src/steam/lrg-steam-service.h \
	src/steam/lrg-steam-stub.h \
	src/steam/lrg-steam-client.h \
	src/steam/lrg-steam-achievements.h \
	src/steam/lrg-steam-cloud.h \
	src/steam/lrg-steam-stats.h \
	src/steam/lrg-steam-presence.h \
	src/steam/lrg-steam-input.h \
	src/steam/lrg-steam-input-manifest.h \
	src/steam/lrg-steam-input-source.h \
	src/steam/lrg-workshop-item.h \
	src/steam/lrg-workshop-query.h \
	src/steam/lrg-workshop-manager.h \
	src/economy/lrg-resource.h \
	src/economy/lrg-resource-pool.h \
	src/economy/lrg-production-recipe.h \
	src/economy/lrg-producer.h \
	src/economy/lrg-consumer.h \
	src/economy/lrg-market.h \
	src/economy/lrg-economy-manager.h \
	src/economy/lrg-offline-calculator.h \
	src/idle/lrg-big-number.h \
	src/idle/lrg-milestone.h \
	src/idle/lrg-idle-calculator.h \
	src/idle/lrg-prestige.h \
	src/idle/lrg-unlock-tree.h \
	src/idle/lrg-automation.h \
	src/building/lrg-building-def.h \
	src/building/lrg-building-instance.h \
	src/building/lrg-build-grid.h \
	src/building/lrg-placement-system.h \
	src/building/lrg-building-destruction.h \
	src/building/lrg-placement-ghost.h \
	src/building/lrg-building-ui.h \
	src/vehicle/lrg-wheel.h \
	src/vehicle/lrg-vehicle.h \
	src/vehicle/lrg-vehicle-component.h \
	src/vehicle/lrg-vehicle-controller.h \
	src/vehicle/lrg-vehicle-camera.h \
	src/vehicle/lrg-vehicle-audio.h \
	src/vehicle/lrg-road.h \
	src/vehicle/lrg-road-network.h \
	src/vehicle/lrg-traffic-agent.h \
	src/vehicle/lrg-vehicle-damage.h \
	src/particles/lrg-particle.h \
	src/particles/lrg-particle-pool.h \
	src/particles/lrg-particle-emitter.h \
	src/particles/lrg-particle-force.h \
	src/particles/lrg-particle-system.h \
	src/particles/lrg-particle-asset.h \
	src/particles/lrg-particle-ribbon-renderer.h \
	src/particles/lrg-particle-mesh-renderer.h \
	src/particles/lrg-gpu-particles.h \
	src/particles/lrg-particle-billboard-renderer.h \
	src/postprocess/lrg-post-effect.h \
	src/postprocess/lrg-post-processor.h \
	src/postprocess/lrg-post-stack.h \
	src/postprocess/effects/lrg-vignette.h \
	src/postprocess/effects/lrg-heat-haze.h \
	src/postprocess/effects/lrg-depth-of-field.h \
	src/postprocess/effects/lrg-bloom.h \
	src/postprocess/effects/lrg-film-grain.h \
	src/postprocess/effects/lrg-screen-shake.h \
	src/postprocess/effects/lrg-colorblind-filter.h \
	src/postprocess/effects/lrg-sharpen.h \
	src/postprocess/effects/lrg-auto-exposure.h \
	src/postprocess/effects/lrg-color-grade.h \
	src/postprocess/lrg-color-lut.h \
	src/postprocess/effects/lrg-palettize.h \
	src/postprocess/effects/lrg-fxaa.h \
	src/postprocess/effects/lrg-tonemap.h \
	src/postprocess/effects/lrg-blur.h \
	src/animation/lrg-bone-pose.h \
	src/animation/lrg-bone.h \
	src/animation/lrg-skeleton.h \
	src/animation/lrg-gltf-animation.h \
	src/animation/lrg-retargeter.h \
	src/animation/lrg-anim-graph.h \
	src/animation/lrg-sequence.h \
	src/animation/lrg-sequence-player.h \
	src/animation/lrg-skeleton2d.h \
	src/animation/lrg-shape-sheet.h \
	src/animation/lrg-lip-sync.h \
	src/animation/lrg-skeleton2d-procedural.h \
	src/animation/lrg-animation-keyframe.h \
	src/animation/lrg-animation-event.h \
	src/animation/lrg-animation-clip.h \
	src/animation/lrg-animator.h \
	src/animation/lrg-animation-state.h \
	src/animation/lrg-animation-transition.h \
	src/animation/lrg-animation-state-machine.h \
	src/animation/lrg-blend-tree.h \
	src/animation/lrg-animation-layer.h \
	src/animation/lrg-ik-chain.h \
	src/animation/lrg-ik-solver.h \
	src/text/lrg-text-span.h \
	src/text/lrg-text-effect.h \
	src/text/lrg-font-manager.h \
	src/text/lrg-text-baker.h \
	src/text/lrg-font-atlas.h \
	src/text/lrg-rich-text.h \
	src/video/lrg-video-texture.h \
	src/video/lrg-video-subtitle-track.h \
	src/video/lrg-video-subtitles.h \
	src/video/lrg-video-player.h \
	src/tween/lrg-easing.h \
	src/tween/lrg-tween-base.h \
	src/tween/lrg-tween.h \
	src/tween/lrg-tween-group.h \
	src/tween/lrg-tween-sequence.h \
	src/tween/lrg-tween-parallel.h \
	src/tween/lrg-tween-manager.h \
	src/tween/lrg-keyframe-curve.h \
	src/tween/lrg-spring.h \
	src/transition/lrg-transition.h \
	src/transition/lrg-fade-transition.h \
	src/transition/lrg-wipe-transition.h \
	src/transition/lrg-dissolve-transition.h \
	src/transition/lrg-slide-transition.h \
	src/transition/lrg-zoom-transition.h \
	src/transition/lrg-shader-transition.h \
	src/transition/lrg-transition-manager.h \
	src/trigger2d/lrg-trigger2d.h \
	src/trigger2d/lrg-trigger-rect.h \
	src/trigger2d/lrg-trigger-circle.h \
	src/trigger2d/lrg-trigger-polygon.h \
	src/trigger2d/lrg-trigger-event.h \
	src/trigger2d/lrg-trigger-manager.h \
	src/atlas/lrg-atlas-region.h \
	src/atlas/lrg-texture-atlas.h \
	src/atlas/lrg-sprite-sheet.h \
	src/atlas/lrg-sprite-animation.h \
	src/atlas/lrg-nine-slice.h \
	src/atlas/lrg-atlas-packer.h \
	src/atlas/lrg-sprite-sheet-builder.h \
	src/atlas/lrg-sprite-baker.h \
	src/tutorial/lrg-tutorial-step.h \
	src/tutorial/lrg-tutorial.h \
	src/tutorial/lrg-tutorial-manager.h \
	src/tutorial/lrg-highlight.h \
	src/tutorial/lrg-input-prompt.h \
	src/tutorial/lrg-tooltip-arrow.h \
	src/weather/lrg-weather-effect.h \
	src/weather/lrg-rain.h \
	src/weather/lrg-snow.h \
	src/weather/lrg-fog.h \
	src/weather/lrg-lightning.h \
	src/weather/lrg-weather.h \
	src/weather/lrg-weather-asset.h \
	src/weather/lrg-day-night-cycle.h \
	src/weather/lrg-weather-manager.h \
	src/weather/lrg-celestial.h \
	src/weather/lrg-cloud-layer.h \
	src/weather/lrg-snow-cover.h \
	src/weather/lrg-weather-field.h \
	src/weather/lrg-wet-weather.h \
	src/weather/lrg-ground-overlay.h \
	src/lighting/lrg-shadow-caster.h \
	src/lighting/lrg-light2d.h \
	src/lighting/lrg-point-light2d.h \
	src/lighting/lrg-spot-light2d.h \
	src/lighting/lrg-directional-light2d.h \
	src/lighting/lrg-shadow-map.h \
	src/lighting/lrg-shadow-renderer.h \
	src/lighting/lrg-lightmap3d.h \
	src/lighting/lrg-probe-grid.h \
	src/lighting/lrg-lightmap-baker.h \
	src/lighting/lrg-bake-bvh.h \
	src/lighting/lrg-path-tracer-water.h \
	src/lighting/lrg-path-tracer-liquid.h \
	src/lighting/lrg-path-tracer.h \
	src/lighting/lrg-environment.h \
	src/lighting/lrg-backdrop.h \
	src/lighting/lrg-reflection-probe.h \
	src/lighting/lrg-volumetric-fog.h \
	src/lighting/lrg-lightmap.h \
	src/lighting/lrg-light-probe.h \
	src/lighting/lrg-lighting-manager.h \
	src/analytics/lrg-analytics-event.h \
	src/analytics/lrg-consent.h \
	src/analytics/lrg-analytics-backend.h \
	src/analytics/lrg-analytics-backend-http.h \
	src/analytics/lrg-analytics.h \
	src/achievement/lrg-achievement-progress.h \
	src/achievement/lrg-achievement.h \
	src/achievement/lrg-achievement-manager.h \
	src/achievement/lrg-achievement-notification.h \
	src/achievement/lrg-achievement-criterion.h \
	src/achievement/lrg-achievement-toasts.h \
	src/photomode/lrg-screenshot.h \
	src/photomode/lrg-photo-camera-controller.h \
	src/photomode/lrg-photo-host.h \
	src/photomode/lrg-photo-look.h \
	src/photomode/lrg-photo-depth-target.h \
	src/photomode/lrg-photo-dof.h \
	src/photomode/lrg-photo-overlay.h \
	src/photomode/lrg-photo-mode.h \
	src/photomode/lrg-gif-recorder.h \
	src/reel/lrg-reel-anim.h \
	src/reel/lrg-reel-context.h \
	src/reel/lrg-reel-clip.h \
	src/reel/lrg-reel-sequence.h \
	src/reel/lrg-reel.h \
	src/reel/lrg-reel-renderer.h \
	src/reel/lrg-reel-exporter.h \
	src/reel/lrg-reel-gif-exporter.h \
	src/reel/lrg-reel-seq-exporter.h \
	src/reel/lrg-reel-video-exporter.h \
	src/cinematic/lrg-physical-camera.h \
	src/cinematic/lrg-camera-shot.h \
	src/cinematic/lrg-camera-path.h \
	src/cinematic/lrg-camera-rig.h \
	src/cinematic/lrg-camera-rigs.h \
	src/cinematic/lrg-frame-renderer.h \
	src/cinematic/lrg-world3d-frame-renderer.h \
	src/cinematic/lrg-path-tracer-frame-renderer.h \
	src/cinematic/lrg-cinematic-renderer.h \
	src/cinematic/lrg-cutscene.h \
	src/cinematic/lrg-cutscene-director.h \
	src/cinematic/lrg-cutscene-component.h \
	src/reel/lrg-reel-transition.h \
	src/reel/lrg-reel-fade-transition.h \
	src/reel/lrg-reel-wipe-transition.h \
	src/reel/lrg-reel-dissolve-transition.h \
	src/reel/lrg-reel-slide-transition.h \
	src/reel/lrg-reel-audio-track.h \
	src/reel/lrg-reel-player.h \
	src/reel/lrg-reel-solid-clip.h \
	src/reel/lrg-reel-gradient-clip.h \
	src/reel/lrg-reel-image-clip.h \
	src/reel/lrg-reel-text-clip.h \
	src/reel/lrg-reel-caption-clip.h \
	src/reel/lrg-reel-shape-clip.h \
	src/reel/lrg-reel-audio-analysis.h \
	src/reel/lrg-reel-video-source.h \
	src/reel/lrg-reel-video-clip.h \
	src/reel/lrg-reel-skeleton2d-clip.h \
	src/reel/lrg-reel-effect.h \
	src/reel/lrg-reel-blur-effect.h \
	src/reel/lrg-reel-bloom-effect.h \
	src/reel/lrg-reel-color-grade-effect.h \
	src/reel/lrg-reel-vignette-effect.h \
	src/reel/lrg-reel-grain-effect.h \
	src/reel/lrg-reel-chroma-key-effect.h \
	src/reel/lrg-reel-drop-shadow-effect.h \
	src/reel/lrg-reel-light-leak-effect.h \
	src/reel/lrg-reel-flip-transition.h \
	src/reel/lrg-reel-clock-wipe-transition.h \
	src/reel/lrg-reel-iris-transition.h \
	src/reel/lrg-reel-push-transition.h \
	src/reel/lrg-reel-zoom-transition.h \
	src/reel/lrg-reel-transition-series.h \
	src/reel/lrg-reel-audio-exporter.h \
	src/reel/lrg-reel-loader.h \
	src/reel/lrg-reel-gpu-renderer.h \
	src/reel/lrg-reel-path.h \
	src/demo/lrg-demo-gatable.h \
	src/demo/lrg-demo-manager.h \
	src/vr/lrg-vr-hand.h \
	src/vr/lrg-vr-service.h \
	src/vr/lrg-vr-stub.h \
	src/vr/lrg-vr-comfort.h \
	src/vr/lrg-openxr-service.h \
	src/vr/lrg-vr-draw.h \
	src/vr/lrg-vr-gesture.h \
	src/template/lrg-game-template.h \
	src/template/lrg-input-buffer.h \
	src/template/states/lrg-template-main-menu-state.h \
	src/template/states/lrg-template-pause-menu-state.h \
	src/template/states/lrg-template-settings-menu-state.h \
	src/template/states/lrg-template-loading-state.h \
	src/template/states/lrg-template-error-state.h \
	src/template/states/lrg-template-confirmation-state.h \
	src/template/lrg-template-statistics.h \
	src/template/lrg-template-daily-rewards.h \
	src/template/lrg-template-difficulty.h \
	src/template/lrg-idle-mixin.h \
	src/template/lrg-idle-template.h \
	src/template/lrg-idle-2d-template.h \
	src/template/lrg-deck-mixin.h \
	src/template/lrg-deckbuilder-template.h \
	src/template/lrg-deckbuilder-combat-template.h \
	src/template/lrg-deckbuilder-poker-template.h \
	src/template/lrg-poolable.h \
	src/template/lrg-object-pool.h \
	src/template/lrg-wave-director.h \
	src/template/lrg-template-scalable.h \
	src/template/lrg-game-2d-template.h \
	src/template/lrg-game-3d-template.h \
	src/template/lrg-shooter-2d-template.h \
	src/template/lrg-shooter-2d-template-private.h \
	src/template/lrg-twin-stick-template.h \
	src/template/lrg-shmup-template.h \
	src/template/lrg-platformer-template.h \
	src/template/lrg-top-down-template.h \
	src/template/lrg-tycoon-template.h \
	src/template/lrg-racing-2d-template.h \
	src/template/lrg-weapon-damage.h \
	src/template/lrg-fps-template.h \
	src/template/lrg-third-person-template.h \
	src/template/lrg-racing-3d-template.h \
	src/deckbuilder/lrg-card-def.h \
	src/deckbuilder/lrg-card-instance.h \
	src/deckbuilder/lrg-card-pile.h \
	src/deckbuilder/lrg-hand.h \
	src/deckbuilder/lrg-deck-def.h \
	src/deckbuilder/lrg-deck-instance.h \
	src/deckbuilder/lrg-deck-builder.h \
	src/deckbuilder/lrg-card-effect.h \
	src/deckbuilder/lrg-card-effect-executor.h \
	src/deckbuilder/lrg-card-effect-registry.h \
	src/deckbuilder/lrg-effect-stack.h \
	src/deckbuilder/lrg-card-event.h \
	src/deckbuilder/lrg-trigger-listener.h \
	src/deckbuilder/lrg-card-keyword.h \
	src/deckbuilder/lrg-card-keyword-def.h \
	src/deckbuilder/lrg-card-keyword-registry.h \
	src/deckbuilder/lrg-synergy.h \
	src/deckbuilder/lrg-status-effect-def.h \
	src/deckbuilder/lrg-status-effect-instance.h \
	src/deckbuilder/lrg-status-effect-registry.h \
	src/deckbuilder/lrg-relic-def.h \
	src/deckbuilder/lrg-relic-instance.h \
	src/deckbuilder/lrg-relic-registry.h \
	src/deckbuilder/lrg-potion-def.h \
	src/deckbuilder/lrg-potion-instance.h \
	src/deckbuilder/lrg-combatant.h \
	src/deckbuilder/lrg-combat-rules.h \
	src/deckbuilder/lrg-enemy-intent.h \
	src/deckbuilder/lrg-enemy-def.h \
	src/deckbuilder/lrg-enemy-instance.h \
	src/deckbuilder/lrg-player-combatant.h \
	src/deckbuilder/lrg-combat-context.h \
	src/deckbuilder/lrg-combat-manager.h \
	src/deckbuilder/lrg-map-node.h \
	src/deckbuilder/lrg-run-map.h \
	src/deckbuilder/lrg-run.h \
	src/deckbuilder/lrg-run-manager.h \
	src/deckbuilder/lrg-scoring-rules.h \
	src/deckbuilder/lrg-scoring-hand.h \
	src/deckbuilder/lrg-scoring-context.h \
	src/deckbuilder/lrg-joker-def.h \
	src/deckbuilder/lrg-joker-instance.h \
	src/deckbuilder/lrg-scoring-manager.h \
	src/deckbuilder/lrg-character-def.h \
	src/deckbuilder/lrg-player-profile.h \
	src/deckbuilder/lrg-unlock-def.h \
	src/deckbuilder/lrg-ascension.h \
	src/deckbuilder/lrg-deckbuilder-manager.h \
	src/chart/lrg-chart-enums.h \
	src/chart/lrg-chart-data-point.h \
	src/chart/lrg-chart-axis-config.h \
	src/chart/lrg-chart-hit-info.h \
	src/chart/lrg-chart-data-series.h \
	src/chart/lrg-chart-legend.h \
	src/chart/lrg-chart-tooltip.h \
	src/chart/lrg-chart-color-scale.h \
	src/chart/lrg-chart.h \
	src/chart/lrg-chart2d.h \
	src/chart/lrg-chart3d.h \
	src/chart/lrg-bar-chart2d.h \
	src/chart/lrg-line-chart2d.h \
	src/chart/lrg-pie-chart2d.h \
	src/chart/lrg-area-chart2d.h \
	src/chart/lrg-scatter-chart2d.h \
	src/chart/lrg-radar-chart2d.h \
	src/chart/lrg-candlestick-chart2d.h \
	src/chart/lrg-gauge-chart2d.h \
	src/chart/lrg-heatmap-chart2d.h \
	src/chart/lrg-histogram-chart2d.h \
	src/chart/lrg-bar-chart3d.h

# Source files
SOURCES := \
	src/lrg-enums.c \
	src/core/lrg-engine.c \
	src/core/lrg-registry.c \
	src/core/lrg-data-loader.c \
	src/core/lrg-object-yaml.c \
	src/core/lrg-math3d.c \
	src/core/lrg-color-gradient.c \
	src/core/lrg-asset-meta.c \
	src/core/lrg-asset-manager.c \
	src/core/lrg-asset-pack.c \
	src/core/lrg-pack-writer.c \
	src/core/lrg-event.c \
	src/core/lrg-event-listener.c \
	src/core/lrg-event-bus.c \
	src/core/lrg-random-stream.c \
	src/core/lrg-cpu-affinity.c \
	src/core/lrg-platform.c \
	src/core/lrg-args-file.c \
	src/core/lrg-prewarmable.c \
	src/core/lrg-prewarm.c \
	src/core/lrg-asset-cache.c \
	src/core/lrg-timer-manager.c \
	src/core/lrg-worker-team.c \
	src/graphics/lrg-drawable.c \
	src/graphics/lrg-window.c \
	src/graphics/lrg-grl-window.c \
	src/graphics/lrg-camera.c \
	src/graphics/lrg-camera2d.c \
	src/graphics/lrg-camera3d.c \
	src/graphics/lrg-camera-isometric.c \
	src/graphics/lrg-camera-topdown.c \
	src/graphics/lrg-camera-sideon.c \
	src/graphics/lrg-camera-firstperson.c \
	src/graphics/lrg-camera-thirdperson.c \
	src/graphics/lrg-camera-zoom.c \
	src/graphics/lrg-renderer.c \
	src/graphics/lrg-image-canvas.c \
	src/imageedit/lrg-image-layer.c \
	src/imageedit/lrg-image-document.c \
	src/pixelart/lrg-pixelart-private.c \
	src/pixelart/lrg-palette.c \
	src/pixelart/lrg-palette-io.c \
	src/pixelart/lrg-palette-image.c \
	src/pixelart/lrg-pixel-selection.c \
	src/pixelart/lrg-pixel-scale.c \
	src/pixelart/lrg-pixel-painter.c \
	src/pixelart/lrg-pixel-cleanup.c \
	src/pixelart/lrg-pixel-animation.c \
	src/pixelart/lrg-aseprite.c \
	src/pixelart/lrg-tile-generator.c \
	src/graphics/lrg-vector-image.c \
	src/graphics/lrg-gltf-info.c \
	src/graphics/lrg-dds-image.c \
	src/graphics/lrg-glsl.c \
	src/graphics/lrg-texture-codec.c \
	src/graphics/lrg-gpu-caps.c \
	src/graphics/lrg-gpu-compute.c \
	src/graphics/lrg-texture-upload.c \
	src/graphics/lrg-gltf-geometry.c \
	src/graphics/lrg-meshopt.c \
	src/graphics/lrg-model-animator.c \
	src/graphics/lrg-static-batch.c \
	src/graphics/lrg-terrain-detail.c \
	src/graphics/lrg-water-surface.c \
	src/graphics/lrg-water-sea.c \
	src/graphics/lrg-grass-field.c \
	src/graphics/lrg-tree-mesh.c \
	src/graphics/lrg-horizon-ring.c \
	src/graphics/lrg-gpu-skin.c \
	src/graphics/lrg-skinned-mesh.c \
	src/graphics/lrg-billboard-batch.c \
	src/graphics/lrg-beam.c \
	src/graphics/lrg-terrain.c \
	src/graphics/lrg-terrain-asset.c \
	src/graphics/lrg-terrain-brush.c \
	src/graphics/lrg-foliage.c \
	src/graphics/lrg-water-body.c \
	src/graphics/lrg-sky-dome.c \
	src/graphics/lrg-sky-bodies.c \
	src/graphics/lrg-light-set.c \
	src/graphics/lrg-uv-unwrap.c \
	src/graphics/lrg-skinned-sprite.c \
	src/graphics/lrg-image-raster.c \
	src/graphics/lrg-material.c \
	src/graphics/lrg-shader-asset.c \
	src/graphics/lrg-shader-graph.c \
	src/graphics/lrg-hdr-image.c \
	src/graphics/lrg-hdr-canvas.c \
	src/graphics/lrg-gpu-thread.c \
	src/graphics/lrg-image-resample.c \
	src/graphics/lrg-frame-layout.c \
	src/graphics/lrg-depth-prepass.c \
	src/graphics/lrg-ssao.c \
	src/graphics/lrg-decal.c \
	src/graphics/lrg-mesh-simplify.c \
	src/graphics/lrg-lod-group.c \
	src/graphics/lrg-ray-scene.c \
	src/graphics/lrg-texture-sampling.c \
	src/shading/lrg-sdf.c \
	src/shading/lrg-noise.c \
	src/shading/lrg-procedural-texture.c \
	src/shading/lrg-procedural-texture-eval.c \
	src/shading/lrg-procedural-texture-bake.c \
	src/shading/lrg-procedural-presets.c \
	src/voxel/lrg-voxel-types.c \
	src/voxel/lrg-voxel-chunk.c \
	src/voxel/lrg-voxel-chunk-snapshot.c \
	src/voxel/lrg-voxel-source.c \
	src/voxel/lrg-voxel-volume.c \
	src/voxel/lrg-voxel-block-registry.c \
	src/voxel/lrg-voxel-palette.c \
	src/voxel/lrg-voxel-world.c \
	src/voxel/lrg-voxel-edit-batch.c \
	src/voxel/lrg-voxel-raycast.c \
	src/voxel/lrg-voxel-fluid-types.c \
	src/voxel/lrg-voxel-fluid.c \
	src/voxel/lrg-voxel-fluid-fx.c \
	src/voxel/lrg-voxel-weather-fx.c \
	src/voxel/lrg-voxel-wetness.c \
	src/voxel/lrg-voxel-region-store.c \
	src/voxel/lrg-voxel-yaml.c \
	src/voxel/lrg-voxel-mesh-data.c \
	src/voxel/lrg-voxel-mesher.c \
	src/voxel/lrg-voxel-renderer.c \
	src/voxel/lrg-voxel-generator.c \
	src/voxel/lrg-voxel-noise-generator.c \
	src/voxel/lrg-voxel-streamer.c \
	src/voxel/lrg-voxel-lighting.c \
	src/voxel/lrg-voxel-model.c \
	src/voxel/lrg-voxel-vox.c \
	src/voxel/lrg-voxel-qb.c \
	src/voxel/lrg-voxelizer.c \
	src/voxel/lrg-voxel-rig.c \
	src/voxel/lrg-voxel-frame-animation.c \
	src/voxel/lrg-voxel-physics.c \
	src/voxel/lrg-voxel-nav.c \
	src/voxel/lrg-voxel-body.c \
	src/voxel/lrg-voxel-grid.c \
	src/voxel/lrg-voxel-components.c \
	src/destruction/lrg-destruction-types.c \
	src/destruction/lrg-destruction-material.c \
	src/destruction/lrg-damage-event.c \
	src/destruction/lrg-destructible.c \
	src/destruction/lrg-debris-manager.c \
	src/destruction/lrg-fire-profile.c \
	src/destruction/lrg-fire-system.c \
	src/destruction/lrg-fire-component.c \
	src/destruction/lrg-destruction-world.c \
	src/destruction/lrg-destruction-effects.c \
	src/destruction/lrg-stress-solver.c \
	src/destruction/lrg-destructible-mesh.c \
	src/destruction/lrg-destructible-structure.c \
	src/destruction/lrg-destructible-terrain.c \
	src/destruction/lrg-destructible-heightfield.c \
	src/destruction/lrg-destructible-terrain2d.c \
	src/destruction/lrg-destructible-tilemap.c \
	src/destruction/lrg-sprite-shatter.c \
	src/destruction/lrg-voxel-destructible.c \
	src/destruction/lrg-deformable-mesh.c \
	src/world3d/components/lrg-deformable-component.c \
	src/world3d/components/lrg-sculpt-component.c \
	src/world3d/components/lrg-lamp-component.c \
	src/world3d/components/lrg-sculpt-parts.c \
	src/world3d/components/lrg-destructible-terrain-component.c \
	src/world3d/components/lrg-destructible-mesh-component.c \
	src/ecs/lrg-component.c \
	src/ecs/lrg-game-object.c \
	src/ecs/lrg-world.c \
	src/ecs/components/lrg-sprite-component.c \
	src/ecs/components/lrg-skeleton2d-component.c \
	src/ecs/components/lrg-collider-component.c \
	src/ecs/components/lrg-transform-component.c \
	src/ecs/components/lrg-animator-component.c \
	src/ecs/components/lrg-script-component.c \
	src/input/lrg-input.c \
	src/input/lrg-input-manager.c \
	src/input/lrg-input-keyboard.c \
	src/input/lrg-input-mouse.c \
	src/input/lrg-input-gamepad.c \
	src/input/lrg-controller.c \
	src/input/lrg-controller-rumble.c \
	src/input/lrg-input-steam-controller.c \
	src/input/lrg-gyro-aim.c \
	src/input/lrg-input-mock.c \
	src/input/lrg-input-software.c \
	src/input/lrg-input-merge.c \
	src/input/lrg-touch-tracker.c \
	src/input/lrg-touch-button.c \
	src/input/lrg-touch-controls.c \
	src/input/lrg-input-binding.c \
	src/input/lrg-input-action.c \
	src/input/lrg-input-map.c \
	src/input/lrg-binding-catalog.c \
	src/actionbar/lrg-action-slot.c \
	src/actionbar/lrg-action-slot-provider.c \
	src/actionbar/lrg-action-bar.c \
	src/hud/lrg-hud-layout.c \
	src/hud/lrg-floating-text.c \
	src/hud/lrg-radial-menu.c \
	src/hud/lrg-feed.c \
	src/shapes/lrg-shape.c \
	src/shapes/lrg-shape2d.c \
	src/shapes/lrg-shape3d.c \
	src/shapes/lrg-sphere3d.c \
	src/shapes/lrg-cube3d.c \
	src/shapes/lrg-line3d.c \
	src/shapes/lrg-text2d.c \
	src/shapes/lrg-rectangle2d.c \
	src/shapes/lrg-circle2d.c \
	src/shapes/lrg-cylinder3d.c \
	src/shapes/lrg-cone3d.c \
	src/shapes/lrg-plane3d.c \
	src/shapes/lrg-grid3d.c \
	src/shapes/lrg-circle3d.c \
	src/shapes/lrg-torus3d.c \
	src/shapes/lrg-icosphere3d.c \
	src/shapes/lrg-shape3d-mesh.c \
	src/paint/lrg-paint-types.c \
	src/paint/lrg-paint-list.c \
	src/paint/lrg-paint-renderer.c \
	src/paint/lrg-paint-fx.c \
	src/paint/lrg-paint-icons.c \
	src/paint/lrg-paint-font.c \
	src/paint/lrg-paint-emoji.c \
	src/paint/lrg-paint-outline.c \
	src/ui/lrg-ui-event.c \
	src/ui/lrg-ui-author.c \
	src/ui/lrg-widget.c \
	src/ui/lrg-container.c \
	src/ui/lrg-label.c \
	src/ui/lrg-tooltip.c \
	src/ui/lrg-tooltip-layout.c \
	src/ui/lrg-button.c \
	src/ui/lrg-panel.c \
	src/ui/lrg-vbox.c \
	src/ui/lrg-hbox.c \
	src/ui/lrg-grid.c \
	src/ui/lrg-tab-view.c \
	src/ui/lrg-canvas-input.c \
	src/ui/lrg-canvas.c \
	src/ui/lrg-checkbox.c \
	src/ui/lrg-progress-bar.c \
	src/ui/lrg-image.c \
	src/ui/lrg-slider.c \
	src/ui/lrg-text-input.c \
	src/ui/lrg-style.c \
	src/ui/lrg-theme.c \
	src/ui/lrg-overlay.c \
	src/ui/lrg-scroll-box.c \
	src/ui/lrg-separator.c \
	src/ui/lrg-spin-box.c \
	src/ui/lrg-combo-box.c \
	src/ui/lrg-dialog.c \
	src/ui/lrg-toast.c \
	src/ui/lrg-toast-queue.c \
	src/ui/lrg-flow-list.c \
	src/ui/lrg-list-view.c \
	src/ui/lrg-table.c \
	src/ui/lrg-tree-view.c \
	src/ui/lrg-tile-view.c \
	src/ui/lrg-splitter.c \
	src/ui/lrg-expander.c \
	src/ui/lrg-wrap-box.c \
	src/ui/lrg-color-picker.c \
	src/ui/lrg-rating.c \
	src/ui/lrg-date-picker.c \
	src/ui/lrg-time-picker.c \
	src/ui/lrg-breadcrumb.c \
	src/ui/lrg-markdown-label.c \
	src/ui/lrg-island.c \
	src/ui/lrg-ui-loader.c \
	src/ui/lrg-ui-inspector.c \
	src/ui/lrg-menu.c \
	src/ui/lrg-menu-bar.c \
	src/ui/lrg-viewport.c \
	src/ui/lrg-custom-widget.c \
	src/ui/lrg-anchor-layout.c \
	src/ui/lrg-switcher.c \
	src/ui/lrg-size-box.c \
	src/ui/lrg-text-area.c \
	src/ui/lrg-input-method.c \
	src/ui/lrg-clipboard-reader.c \
	src/ui/lrg-window-frame.c \
	src/ui/lrg-wayland.c \
	src/ui/lrg-text-editor.c \
	src/ui/lrg-text-layout.c \
	src/ui/lrg-syntax.c \
	src/ui/lrg-node-graph.c \
	src/ui/lrg-timeline-view.c \
	src/ui/lrg-dock-area.c \
	src/ui/lrg-ui-actions.c \
	src/ui/lrg-file-browser.c \
	src/ui/lrg-file-dialog.c \
	src/ui/lrg-block-editor.c \
	src/ui/lrg-notification.c \
	src/ui/lrg-header-bar.c \
	src/ui/lrg-pagination.c \
	src/ui/lrg-drag.c \
	src/ui/lrg-drop-target.c \
	src/ui/lrg-property-source.c \
	src/ui/lrg-property-grid.c \
	src/ui/lrg-inspector-nested.c \
	src/ui/lrg-vector-edit.c \
	src/ui/lrg-curve-edit.c \
	src/ui/lrg-gradient-edit.c \
	src/tilemap/lrg-tileset.c \
	src/tilemap/lrg-tilemap-layer.c \
	src/tilemap/lrg-tilemap.c \
	src/tilemap/lrg-rule-tile.c \
	src/tilemap/lrg-tiled-map.c \
	src/tilemap/lrg-tiled-tmj.c \
	src/tilemap/lrg-tiled-tmx.c \
	src/save/lrg-saveable.c \
	src/save/lrg-save-context.c \
	src/save/lrg-save-game.c \
	src/save/lrg-save-manager.c \
	src/save/lrg-save-document.c \
	src/save/lrg-save-migrator.c \
	src/dialog/lrg-dialog-response.c \
	src/dialog/lrg-dialog-node.c \
	src/dialog/lrg-dialog-tree.c \
	src/dialog/lrg-dialog-runner.c \
	src/quest/lrg-quest-objective.c \
	src/quest/lrg-quest-def.c \
	src/quest/lrg-quest-instance.c \
	src/quest/lrg-quest-log.c \
	src/core/lrg-reset-schedule.c \
	src/quest/lrg-quest-chain.c \
	src/quest/lrg-quest-tracker.c \
	src/guidance/lrg-waypoint.c \
	src/guidance/lrg-waypoint-indicator.c \
	src/guidance/lrg-beacon.c \
	src/progression/lrg-experience-curve.c \
	src/progression/lrg-ability-def.c \
	src/progression/lrg-spellbook.c \
	src/progression/lrg-cooldown-set.c \
	src/progression/lrg-aura.c \
	src/progression/lrg-aura-set.c \
	src/progression/lrg-vital.c \
	src/progression/lrg-talent-tree.c \
	src/progression/lrg-talent-loadout.c \
	src/progression/lrg-talent-book.c \
	src/profession/lrg-skill-band.c \
	src/profession/lrg-profession-def.c \
	src/profession/lrg-recipe-def.c \
	src/profession/lrg-gather-node-def.c \
	src/profession/lrg-profession-state.c \
	src/collection/lrg-collectible-def.c \
	src/collection/lrg-mount-def.c \
	src/collection/lrg-pet-def.c \
	src/collection/lrg-collection.c \
	src/collection/lrg-companion-brain.c \
	src/audio/lrg-sound-bank.c \
	src/audio/lrg-music-track.c \
	src/audio/lrg-audio-manager.c \
	src/audio/lrg-wave-data.c \
	src/core/lrg-data-folders.c \
	src/audio/lrg-hrtf.c \
	src/audio/lrg-binaural.c \
	src/audio/lrg-hrtf-fitting.c \
	src/audio/lrg-mixer-thread.c \
	src/audio/lrg-sofa-vendor.c \
	src/audio/lrg-audio-mixer.c \
	src/audio/lrg-mixer-asset.c \
	src/audio/lrg-procedural-audio.c \
	src/audio/lrg-midi-synth.c \
	src/audio/lrg-midi-synth-vendor.c \
	src/audio/lrg-audio-effect.c \
	src/audio/lrg-reverb.c \
	src/audio/lrg-low-pass.c \
	src/audio/lrg-high-pass.c \
	src/audio/lrg-echo.c \
	src/audio/lrg-chorus.c \
	src/audio/lrg-pitch-shift.c \
	src/audio/lrg-audio-bus.c \
	src/audio/lrg-sound-bed.c \
	src/audio/lrg-audio-thread-private.c \
	src/audio/lrg-midi-output.c \
	src/audio/lrg-midi-output-alsa.c \
	src/audio/lrg-midi-sequencer.c \
	src/audio/lrg-foley.c \
	src/audio/lrg-audio-source.c \
	src/audio/lrg-foley-patch.c \
	src/audio/lrg-audio-analysis.c \
	src/audio/lrg-audio-encoder.c \
	src/audio/lrg-audio-encoder-libav.c \
	src/music/lrg-song.c \
	src/music/lrg-song-render.c \
	src/music/lrg-midi-file.c \
	src/music/lrg-song-import.c \
	src/music/lrg-song-player.c \
	src/music/lrg-instrument.c \
	src/music/lrg-synth.c \
	src/music/lrg-drum-machine.c \
	src/music/lrg-sampler.c \
	src/music/lrg-sound-font-instrument.c \
	src/music/lrg-foley-instrument.c \
	src/audio/lrg-audio-yaml-private.c \
	src/audio/lrg-limiter.c \
	src/audio/lrg-distortion.c \
	src/audio/lrg-equalizer.c \
	src/audio/lrg-stereo-widener.c \
	src/audio/lrg-filter.c \
	src/audio/lrg-gate.c \
	src/audio/lrg-compressor.c \
	src/inventory/lrg-item-def.c \
	src/inventory/lrg-item-stack.c \
	src/inventory/lrg-inventory.c \
	src/inventory/lrg-equipment.c \
	src/i18n/lrg-locale.c \
	src/i18n/lrg-csv.c \
	src/i18n/lrg-localization.c \
	src/i18n/lrg-po.c \
	src/pathfinding/lrg-nav-cell.c \
	src/pathfinding/lrg-path.c \
	src/pathfinding/lrg-nav-grid.c \
	src/pathfinding/lrg-pathfinder.c \
	src/pathfinding/lrg-nav-bake.c \
	src/pathfinding/lrg-nav-agent.c \
	src/pathfinding/lrg-nav-mesh.c \
	src/pathfinding/lrg-nav-poly-mesh.c \
	src/pathfinding/lrg-nav-poly-mesh-cache.c \
	src/pathfinding/lrg-nav-rebaker.c \
	src/pathfinding/lrg-nav-level.c \
	src/pathfinding/lrg-actor-mover.c \
	src/procgen/lrg-procgen-grid.c \
	src/procgen/lrg-procgen-tile-rules.c \
	src/procgen/lrg-procgen-generator.c \
	src/procgen/lrg-procgen-bsp.c \
	src/procgen/lrg-procgen-caves.c \
	src/procgen/lrg-procgen-wfc.c \
	src/procgen/lrg-procgen-drunkard.c \
	src/procgen/lrg-procgen-noise.c \
	src/procgen/lrg-procgen-dungeon.c \
	src/procgen/lrg-procgen-structure.c \
	src/generate/lrg-asset-generation.c \
	src/generate/lrg-asset-validation.c \
	src/generate/lrg-asset-cleanup.c \
	src/generate/lrg-asset-request.c \
	src/generate/lrg-generated-asset.c \
	src/generate/lrg-asset-generator.c \
	src/generate/lrg-mock-asset-generator.c \
	src/generate/lrg-http-asset-generator.c \
	src/generate/lrg-ai-asset-generator.c \
	src/generate/lrg-asset-http.c \
	src/ai/lrg-blackboard.c \
	src/ai/lrg-bt-node.c \
	src/ai/lrg-bt-composite.c \
	src/ai/lrg-bt-decorator.c \
	src/ai/lrg-bt-leaf.c \
	src/ai/lrg-behavior-tree.c \
	src/ai/lrg-bt-asset.c \
	src/ai/lrg-logic-machine.c \
	src/ai/lrg-decision.c \
	src/ai/lrg-decider.c \
	src/ai/lrg-decision-brain.c \
	src/ai/lrg-bt-judgment.c \
	src/ai/lrg-breach-planner.c \
	src/ai/lrg-destruction-sense.c \
	src/ai/lrg-bt-destruction.c \
	src/physics/lrg-collision-info.c \
	src/physics/lrg-rigid-body.c \
	src/physics/lrg-rope.c \
	src/physics/lrg-physics-world.c \
	src/physics/lrg-wall-set.c \
	src/physics/lrg-collision-mesh.c \
	src/physics/lrg-solid-geometry.c \
	src/physics/lrg-collision-model.c \
	src/physics/lrg-character-controller.c \
	src/physics/lrg-dynamics.c \
	src/physics/lrg-dynamics-state.c \
	src/physics/lrg-body-state.c \
	src/physics/lrg-physics-shape.c \
	src/physics/lrg-collide.c \
	src/physics/lrg-collide2d.c \
	src/physics/lrg-broadphase.c \
	src/physics/lrg-physics-layers.c \
	src/physics/lrg-contact-solver.c \
	src/physics/lrg-island.c \
	src/physics/lrg-joint.c \
	src/physics/lrg-ragdoll.c \
	src/physics/lrg-muscle.c \
	src/physics/lrg-living-asset.c \
	src/physics/lrg-living-body.c \
	src/physics/lrg-living-balance.c \
	src/physics/lrg-living-fall.c \
	src/physics/lrg-living-grip.c \
	src/physics/lrg-living-limp.c \
	src/physics/lrg-living-touch.c \
	src/physics/lrg-limb-touch.c \
	src/physics/lrg-living-hit.c \
	src/physics/lrg-living-save.c \
	src/physics/lrg-living-rise.c \
	src/physics/lrg-living-effort.c \
	src/physics/lrg-cloth.c \
	src/physics/lrg-fracture.c \
	src/physics/lrg-fracture-geometry.c \
	src/debug/lrg-profiler.c \
	src/debug/lrg-gpu-timer.c \
	src/debug/lrg-frame-capture.c \
	src/debug/lrg-memory-profiler.c \
	src/debug/lrg-debug-draw.c \
	src/debug/lrg-debug-console.c \
	src/debug/lrg-debug-overlay.c \
	src/debug/lrg-inspector.c \
	src/mod/lrg-mod-manifest.c \
	src/mod/lrg-mod.c \
	src/mod/lrg-mod-loader.c \
	src/mod/lrg-mod-manager.c \
	src/mod/lrg-modable.c \
	src/mod/lrg-providers.c \
	src/gamemodule/lrg-configurable.c \
	src/gamemodule/lrg-game-host.c \
	src/gamemodule/lrg-standalone-host.c \
	src/gamemodule/lrg-headless-host.c \
	src/gamemodule/lrg-loaded-game.c \
	src/dlc/lrg-dlc-ownership.c \
	src/dlc/lrg-dlc-ownership-steam.c \
	src/dlc/lrg-dlc-ownership-license.c \
	src/dlc/lrg-dlc-ownership-manifest.c \
	src/dlc/lrg-dlc.c \
	src/dlc/lrg-expansion-pack.c \
	src/dlc/lrg-cosmetic-pack.c \
	src/dlc/lrg-quest-pack.c \
	src/dlc/lrg-item-pack.c \
	src/dlc/lrg-character-pack.c \
	src/dlc/lrg-map-pack.c \
	src/net/lrg-net-buffer.c \
	src/mmo/lrg-mmo-realm.c \
	src/mmo/lrg-mmo-replicator.c \
	src/mmo/lrg-mmo-destruction-replicator.c \
	src/mmo/lrg-mmo-destruction-replica.c \
	src/mmo/lrg-mmo-group.c \
	src/mmo/lrg-mmo-simulation.c \
	src/mmo/lrg-mmo-content.c \
	src/mmo/lrg-mmo-season.c \
	src/mmo/lrg-mmo-datagram.c \
	src/mmo/lrg-mmo-service.c \
	src/mmo/lrg-mmo-postgres.c \
	src/mmo/lrg-mmo-shard-directory.c \
	src/mmo/lrg-mmo-replica.c \
	src/mmo/lrg-mmo-market.c \
	src/mmo/lrg-mmo-holdings.c \
	src/mmo/lrg-mmo-social.c \
	src/mmo/lrg-mmo-prediction.c \
	src/mmo/lrg-mmo-gate.c \
	src/mmo/lrg-mmo-matchmaker.c \
	src/mmo/lrg-mmo-instances.c \
	src/mmo/lrg-mmo-lockout.c \
	src/mmo/lrg-mmo-tag-board.c \
	src/mmo/lrg-mmo-protocol.c \
	src/mmo/lrg-mmo-auth.c \
	src/mmo/lrg-mmo-store.c \
	src/net/lrg-net-message.c \
	src/net/lrg-net-peer.c \
	src/net/lrg-net-server.c \
	src/net/lrg-net-client.c \
	src/net/lrg-net-stats.c \
	src/net/lrg-lag-compensator.c \
	src/net/lrg-squeeze.c \
	src/net/lrg-secure-link.c \
	src/net/lrg-datagram-socket.c \
	src/net/lrg-virtual-internet.c \
	src/net/lrg-relay-ticket.c \
	src/net/lrg-relay-server.c \
	src/net/lrg-relay-client.c \
	src/net/lrg-nat-traversal.c \
	src/net/lrg-match-broadcast.c \
	src/net/lrg-match-viewer.c \
	src/replay/lrg-state-buffer.c \
	src/replay/lrg-sim-stateful.c \
	src/replay/lrg-input-snapshot.c \
	src/replay/lrg-simulation.c \
	src/replay/lrg-replay.c \
	src/replay/lrg-rollback-transport.c \
	src/replay/lrg-loopback-transport.c \
	src/replay/lrg-udp-transport.c \
	src/replay/lrg-sealed-transport.c \
	src/replay/lrg-rollback-session.c \
	src/world3d/lrg-bounding-box3d.c \
	src/world3d/lrg-spawn-point3d.c \
	src/world3d/lrg-trigger3d.c \
	src/world3d/lrg-octree.c \
	src/world3d/lrg-portal.c \
	src/world3d/lrg-sector.c \
	src/world3d/lrg-level3d.c \
	src/world3d/lrg-entity3d.c \
	src/world3d/lrg-look.c \
	src/world3d/lrg-world3d.c \
	src/world3d/lrg-world-time.c \
	src/world3d/lrg-world3d-presses.c \
	src/world3d/lrg-world3d-renderer.c \
	src/world3d/lrg-render-quality.c \
	src/world3d/lrg-realtime.c \
	src/world3d/components/lrg-mesh-renderer-component.c \
	src/world3d/components/lrg-light-component.c \
	src/world3d/components/lrg-camera-component.c \
	src/world3d/components/lrg-audio-source-component.c \
	src/world3d/components/lrg-audio-listener-component.c \
	src/world3d/components/lrg-vr-head-component.c \
	src/world3d/components/lrg-billboard-component.c \
	src/world3d/components/lrg-tilemap-component.c \
	src/world3d/components/lrg-spawn-component.c \
	src/world3d/components/lrg-trigger-component.c \
	src/world3d/components/lrg-skinned-model-component.c \
	src/world3d/components/lrg-decal-component.c \
	src/world3d/components/lrg-lod-component.c \
	src/world3d/components/lrg-animator-component3d.c \
	src/world3d/components/lrg-sequence-component.c \
	src/world3d/components/lrg-rigid-body-component.c \
	src/world3d/components/lrg-ragdoll-component.c \
	src/world3d/components/lrg-collider-component3d.c \
	src/world3d/components/lrg-joint-component.c \
	src/world3d/components/lrg-cloth-component.c \
	src/world3d/components/lrg-destructible-component.c \
	src/world3d/components/lrg-nav-agent-component.c \
	src/world3d/components/lrg-ai-component.c \
	src/world3d/components/lrg-particle-component.c \
	src/world3d/components/lrg-terrain-component.c \
	src/world3d/components/lrg-foliage-component.c \
	src/world3d/components/lrg-water-component.c \
	src/world3d/components/lrg-reflection-probe-component.c \
	src/world3d/lrg-portal-system.c \
	src/scene/lrg-material3d.c \
	src/scene/lrg-scene-object.c \
	src/scene/lrg-scene-entity.c \
	src/scene/lrg-scene.c \
	src/scene/lrg-scene-serializer.c \
	src/scene/lrg-scene-serializer-yaml.c \
	src/scene/lrg-scene-serializer-blender.c \
	src/scene/lrg-mesh-data.c \
	src/scene/lrg-mesh-data-bytes.c \
	src/scene/lrg-mesh-data-ops.c \
	src/scene/lrg-mesh-data-convert.c \
	src/scene/lrg-mesh-surface.c \
	src/modelling/lrg-modelling-private.c \
	src/modelling/lrg-sdf-mesher.c \
	src/modelling/lrg-sdf-shape.c \
	src/modelling/lrg-mesh-field.c \
	src/modelling/lrg-mesh-profile.c \
	src/modelling/lrg-mesh-modify.c \
	src/modelling/lrg-mesh-boolean.c \
	src/modelling/lrg-mesh-even.c \
	src/modelling/lrg-mesh-sculpt.c \
	src/modelling/lrg-mesh-sculpt-mask.c \
	src/modelling/lrg-sculpt-brush.c \
	src/modelling/lrg-sculpt-core.c \
	src/modelling/lrg-sculpt-refine.c \
	src/modelling/lrg-sculpt-settings.c \
	src/modelling/lrg-mesh-recipe.c \
	src/landscape/lrg-tree.c \
	src/landscape/lrg-landscape.c \
	src/landscape/lrg-landscape-component.c \
	src/landscape/lrg-landscape-trace.c \
	src/landscape/lrg-landscape-rays.c \
	src/landscape/lrg-landscape-parts.c \
	src/modelling/lrg-mesh-multires.c \
	src/scene/lrg-export-files.c \
	src/scene/lrg-gltf-writer.c \
	src/scene/lrg-obj-writer.c \
	src/scene/lrg-texel-map.c \
	src/scene/lrg-mesh-painter.c \
	src/scene/lrg-mesh-baker.c \
	src/scene/lrg-auto-rig.c \
	src/animation/lrg-rig.c \
	src/animation/lrg-gait.c \
	src/animation/lrg-motion.c \
	src/person/lrg-person.c \
	src/person/lrg-headwear.c \
	src/person/lrg-headwear-component.c \
	src/person/lrg-person-component.c \
	src/person/lrg-person-hair.c \
	src/person/lrg-person-near.c \
	src/person/lrg-person-skin.c \
	src/person/lrg-living-component.c \
	src/person/lrg-flesh-component.c \
	src/person/lrg-person-limp.c \
	src/substance/lrg-substance-unit.c \
	src/substance/lrg-substance-rule.c \
	src/substance/lrg-substance-property.c \
	src/substance/lrg-substance-file.c \
	src/substance/lrg-substance-value.c \
	src/substance/lrg-substance.c \
	src/substance/lrg-substance-pair.c \
	src/substance/lrg-substance-library.c \
	src/substance/lrg-substance-parts.c \
	src/substance/lrg-substance-level.c \
	src/substance/lrg-substance-bridge.c \
	src/substance/lrg-made-of.c \
	src/substance/lrg-made-of-fire.c \
	src/air/lrg-air-material.c \
	src/air/lrg-air-surface-component.c \
	src/air/lrg-air-snapshot.c \
	src/air/lrg-air-coarse.c \
	src/air/lrg-air-rooms.c \
	src/air/lrg-air-walls.c \
	src/air/lrg-air-grid.c \
	src/air/lrg-air-grid-world.c \
	src/air/lrg-air-wave.c \
	src/air/lrg-air-share.c \
	src/air/lrg-air-wind-noise.c \
	src/air/lrg-air-draught.c \
	src/air/lrg-air-immersion.c \
	src/air/lrg-air-component.c \
	src/air/lrg-air-paths.c \
	src/air/lrg-air-responses.c \
	src/air/lrg-air-convolver.c \
	src/air/lrg-air-sound.c \
	src/air/lrg-air-sound-component.c \
	src/air/lrg-air-pulse.c \
	src/air/lrg-impact.c \
	src/air/lrg-shot-profile.c \
	src/air/lrg-blast.c \
	src/air/lrg-air-free-field.c \
	src/air/lrg-air-microphone.c \
	src/air/lrg-air-sound-bus.c \
	src/air/lrg-contact-sounds.c \
	src/air/lrg-air-gun-burst.c \
	src/air/lrg-air-gun-component.c \
	src/air/lrg-air-charge-component.c \
	src/air/lrg-air-gas.c \
	src/air/lrg-air-layers.c \
	src/air/lrg-air-breath.c \
	src/air/lrg-air-poisson.c \
	src/air/lrg-air-wind.c \
	src/air/lrg-air-flow.c \
	src/air/lrg-air-forces.c \
	src/air/lrg-air-follow.c \
	src/air/lrg-air-smoke.c \
	src/air/lrg-air-smoke-gpu.c \
	src/air/lrg-air-smoke-draw.c \
	src/air/lrg-smoke-threads.c \
	src/air/lrg-air-flow-component.c \
	src/air/lrg-air-smoke-component.c \
	src/air/lrg-air-pane-component.c \
	src/air/lrg-air-devices.c \
	src/air/lrg-air-slice.c \
	src/air/lrg-air-report.c \
	src/air/lrg-air-names.c \
	src/air/lrg-air-net.c \
	src/air/lrg-air-net-things.c \
	src/liquid/lrg-liquid.c \
	src/liquid/lrg-liquid-field.c \
	src/liquid/lrg-buoyancy.c \
	src/liquid/lrg-liquid-flow.c \
	src/liquid/lrg-liquid-component.c \
	src/liquid/lrg-liquid-air.c \
	src/liquid/lrg-liquid-particles.c \
	src/liquid/lrg-liquid-box.c \
	src/liquid/lrg-liquid-viscous.c \
	src/liquid/lrg-liquid-mix.c \
	src/liquid/lrg-liquid-matter.c \
	src/liquid/lrg-liquid-renderer.c \
	src/liquid/lrg-liquid-sound.c \
	src/graphics/lrg-scene-copy.c \
	src/substance/lrg-sessile.c \
	src/substance/lrg-surface-drops.c \
	src/substance/lrg-surface-drops-join.c \
	src/substance/lrg-surface-drops-renderer.c \
	src/substance/lrg-surface-drops-component.c \
	src/substance/lrg-gelatin.c \
	src/substance/lrg-gelatin-component.c \
	src/liquid/lrg-liquid-bubbles.c \
	src/liquid/lrg-liquid-bubbles-component.c \
	src/substance/lrg-climate.c \
	src/substance/lrg-ageing-settings.c \
	src/substance/lrg-ageing-component.c \
	src/substance/lrg-melt-pool.c \
	src/substance/lrg-ageing-level.c \
	src/substance/lrg-ageing-law.c \
	src/substance/lrg-ageing-laws.c \
	src/substance/lrg-ageing.c \
	src/substance/lrg-heating.c \
	src/substance/lrg-heating-join.c \
	src/substance/lrg-ageing-join.c \
	src/substance/lrg-ageing-map.c \
	src/life/lrg-world-clock.c \
	src/life/lrg-outdoors.c \
	src/life/lrg-warm-body.c \
	src/life/lrg-scent-field.c \
	src/life/lrg-routine.c \
	src/life/lrg-species.c \
	src/life/lrg-life.c \
	src/life/lrg-life-senses.c \
	src/life/lrg-life-mind.c \
	src/life/lrg-life-memory.c \
	src/life/lrg-life-explain.c \
	src/life/lrg-ecology.c \
	src/life/lrg-creature-component.c \
	src/life/lrg-place-component.c \
	src/life/lrg-region-component.c \
	src/life/lrg-gait-component.c \
	src/life/lrg-door-component.c \
	src/life/lrg-life-watch.c \
	src/life/lrg-life-component.c \
	src/life/lrg-life-brain.c \
	src/life/lrg-life-replicator.c \
	src/electric/lrg-sparse.c \
	src/machine/lrg-drive-train.c \
	src/machine/lrg-hydraulics.c \
	src/machine/lrg-hydraulics-component.c \
	src/machine/lrg-motor-sound.c \
	src/machine/lrg-machine-component.c \
	src/machine/lrg-machine-parts.c \
	src/machine/lrg-motor-component.c \
	src/automotive/lrg-suspension.c \
	src/automotive/lrg-brakes.c \
	src/automotive/lrg-tire-air.c \
	src/automotive/lrg-tire-air-sound.c \
	src/automotive/lrg-crumple-sound.c \
	src/automotive/lrg-crash-test.c \
	src/automotive/lrg-vehicle-setup.c \
	src/automotive/lrg-vehicle-bench.c \
	src/automotive/lrg-vehicle-telemetry.c \
	src/automotive/lrg-vehicle-setup-view.c \
	src/automotive/lrg-muffled-sound.c \
	src/automotive/lrg-car-leaks.c \
	src/automotive/lrg-car-leaks-component.c \
	src/automotive/lrg-brake-glow-component.c \
	src/automotive/lrg-combustion.c \
	src/automotive/lrg-traction.c \
	src/automotive/lrg-gearbox.c \
	src/automotive/lrg-tire.c \
	src/automotive/lrg-tire-look.c \
	src/automotive/lrg-drive-aids.c \
	src/automotive/lrg-motor-vehicle.c \
	src/automotive/lrg-track-drive.c \
	src/automotive/lrg-track-drive-component.c \
	src/automotive/lrg-machine-parts-component.c \
	src/ground/lrg-ground.c \
	src/ground/lrg-ground-shape.c \
	src/ground/lrg-ground-wheel.c \
	src/ground/lrg-ground-net.c \
	src/ground/lrg-ground-tool.c \
	src/ground/lrg-ground-component.c \
	src/ground/lrg-ground-tool-component.c \
	src/ground/lrg-ground-grain.c \
	src/ground/lrg-ground-renderer.c \
	src/ground/lrg-ground-spray.c \
	src/ground/lrg-ground-soles.c \
	src/ground/lrg-ground-dirt.c \
	src/ground/lrg-ground-draw.c \
	src/ground/lrg-ground-blast.c \
	src/ground/lrg-ground-weather.c \
	src/automotive/lrg-car-system.c \
	src/automotive/lrg-car-faults.c \
	src/automotive/lrg-car-crumple.c \
	src/automotive/lrg-crash-rules.c \
	src/automotive/lrg-car-doors.c \
	src/automotive/lrg-glass-cracks.c \
	src/automotive/lrg-car-occupants.c \
	src/automotive/lrg-crumple.c \
	src/automotive/lrg-occupant.c \
	src/automotive/lrg-crumple-look.c \
	src/automotive/lrg-restraint-look.c \
	src/automotive/lrg-chain-look.c \
	src/automotive/lrg-tow-anchor.c \
	src/automotive/lrg-tow-line.c \
	src/automotive/lrg-winch.c \
	src/automotive/lrg-drive-line.c \
	src/automotive/lrg-drive-line-component.c \
	src/automotive/lrg-drive-route.c \
	src/automotive/lrg-motor-driver.c \
	src/automotive/lrg-motor-driver-component.c \
	src/automotive/lrg-machine-operator-component.c \
	src/automotive/lrg-tow-gear.c \
	src/automotive/lrg-tow-anchor-component.c \
	src/automotive/lrg-tow-line-component.c \
	src/automotive/lrg-vehicle-winch-component.c \
	src/automotive/lrg-coupling-component.c \
	src/automotive/lrg-coupling.c \
	src/automotive/lrg-mesh-fine.c \
	src/foot/lrg-footwear.c \
	src/foot/lrg-stride.c \
	src/foot/lrg-footstep-sound.c \
	src/foot/lrg-effort.c \
	src/foot/lrg-walker-component.c \
	src/foot/lrg-sole-marks.c \
	src/firearm/lrg-projectile.c \
	src/flame/lrg-flame.c \
	src/flame/lrg-flame-draw.c \
	src/flame/lrg-flame-level.c \
	src/flame/lrg-flame-component.c \
	src/flame/lrg-burn.c \
	src/flame/lrg-flame-embers.c \
	src/flame/lrg-open-air.c \
	src/flame/lrg-room-fire.c \
	src/flame/lrg-shimmer.c \
	src/flame/lrg-shimmer-component.c \
	src/flame/lrg-wisp-component.c \
	src/flame/lrg-flame-plume.c \
	src/flame/lrg-smoke-veil.c \
	src/fight/lrg-trail.c \
	src/fight/lrg-fighter.c \
	src/fight/lrg-fighter-component.c \
	src/explosive/lrg-snuff.c \
	src/explosive/lrg-casing.c \
	src/explosive/lrg-blowout.c \
	src/explosive/lrg-snuff-level.c \
	src/explosive/lrg-smoke-component.c \
	src/explosive/lrg-casing-level.c \
	src/explosive/lrg-grenade-component.c \
	src/explosive/lrg-blowout-component.c \
	src/explosive/lrg-quench.c \
	src/explosive/lrg-sprayer-component.c \
	src/flame/lrg-flame-sound.c \
	src/firearm/lrg-cartridge.c \
	src/firearm/lrg-cartridge-mesh.c \
	src/firearm/lrg-trajectory.c \
	src/firearm/lrg-action.c \
	src/firearm/lrg-barrel.c \
	src/firearm/lrg-firearm.c \
	src/firearm/lrg-muzzle-flash.c \
	src/firearm/lrg-firearm-look.c \
	src/firearm/lrg-firearm-belt.c \
	src/firearm/lrg-firearm-systems.c \
	src/firearm/lrg-aim.c \
	src/firearm/lrg-firearm-component.c \
	src/firearm/lrg-shooter-component.c \
	src/automotive/lrg-gauge.c \
	src/automotive/lrg-gauge-set.c \
	src/automotive/lrg-gauge-component.c \
	src/automotive/lrg-car-electrics.c \
	src/automotive/lrg-car-electric.c \
	src/automotive/lrg-cooling.c \
	src/automotive/lrg-car-cooling.c \
	src/automotive/lrg-lubrication.c \
	src/automotive/lrg-car-oil.c \
	src/automotive/lrg-car-wear.c \
	src/automotive/lrg-car-wearing.c \
	src/automotive/lrg-car-exhaust.c \
	src/automotive/lrg-car-exhaust-component.c \
	src/automotive/lrg-car-brakes.c \
	src/automotive/lrg-car-tire-air.c \
	src/automotive/lrg-humid-air.c \
	src/automotive/lrg-cabin.c \
	src/automotive/lrg-glass-pane.c \
	src/automotive/lrg-wiper.c \
	src/automotive/lrg-car-glass.c \
	src/automotive/lrg-car-cabin-row.c \
	src/automotive/lrg-car-glass-row.c \
	src/automotive/lrg-motor-vehicle-def.c \
	src/automotive/lrg-motor-vehicle-component.c \
	src/automotive/lrg-motor-input.c \
	src/automotive/lrg-vehicle-net.c \
	src/automotive/lrg-vehicle-net-wire.c \
	src/automotive/lrg-vehicle-replica.c \
	src/automotive/lrg-vehicle-systems.c \
	src/automotive/lrg-combustion-sound.c \
	src/automotive/lrg-tire-sound.c \
	src/automotive/lrg-traction-sound.c \
	src/automotive/lrg-vehicle-part.c \
	src/automotive/lrg-vehicle-sound-component.c \
	src/automotive/lrg-car-lamp-component.c \
	src/automotive/lrg-car-sound.c \
	src/automotive/lrg-hydraulic-sound.c \
	src/automotive/lrg-track-sound.c \
	src/automotive/lrg-machine-sound-component.c \
	src/automotive/lrg-car-glass-component.c \
	src/automotive/lrg-tire-marks-component.c \
	src/automotive/lrg-smoke-draw.c \
	src/automotive/lrg-tire-smoke-component.c \
	src/electric/lrg-circuit-laws.c \
	src/electric/lrg-circuit.c \
	src/electric/lrg-wiring.c \
	src/electric/lrg-electric-net.c \
	src/electric/lrg-control-net.c \
	src/electric/lrg-control-component.c \
	src/electric/lrg-sensor.c \
	src/electric/lrg-electrode.c \
	src/electric/lrg-shock.c \
	src/electric/lrg-electric-part.c \
	src/electric/lrg-wire-component.c \
	src/electric/lrg-powered.c \
	src/electric/lrg-appliance-component.c \
	src/electric/lrg-electric-component.c \
	src/electric/lrg-electric-leaks.c \
	src/electric/lrg-shock-component.c \
	src/bond/lrg-volatility.c \
	src/bond/lrg-bond.c \
	src/bond/lrg-bond-life.c \
	src/bond/lrg-bond-tanks.c \
	src/bond/lrg-bond-component.c \
	src/substance/lrg-condition-kinds.c \
	src/substance/lrg-condition-history.c \
	src/substance/lrg-condition-surface.c \
	src/substance/lrg-condition-flow.c \
	src/substance/lrg-condition-settings.c \
	src/substance/lrg-condition-traits.c \
	src/substance/lrg-coat-law.c \
	src/substance/lrg-coat-water.c \
	src/substance/lrg-condition.c \
	src/substance/lrg-condition-store.c \
	src/substance/lrg-condition-component.c \
	src/substance/lrg-condition-look.c \
	src/depth/lrg-sea-column.c \
	src/depth/lrg-depth-ears.c \
	src/depth/lrg-hull-wall.c \
	src/depth/lrg-hull-crack.c \
	src/depth/lrg-implosion.c \
	src/depth/lrg-hull.c \
	src/depth/lrg-hull-break.c \
	src/depth/lrg-hull-flow.c \
	src/depth/lrg-hull-sound.c \
	src/depth/lrg-sea-column-component.c \
	src/depth/lrg-hull-component.c \
	src/depth/lrg-hull-mount-component.c \
	src/depth/lrg-ship-component.c \
	src/substance/lrg-make-parts.c \
	src/substance/lrg-stuff.c \
	src/substance/lrg-grain.c \
	src/substance/lrg-measured-curve.c \
	src/substance/lrg-section.c \
	src/substance/lrg-substance-bench.c \
	src/substance/lrg-substance-bench-tests.c \
	src/substance/lrg-substance-bench-time.c \
	src/substance/lrg-substance-edit.c \
	src/substance/lrg-substance-test.c \
	src/substance/lrg-laminate.c \
	src/substance/lrg-sounding-plate.c \
	src/substance/lrg-fastening.c \
	src/substance/lrg-fastening-laws.c \
	src/substance/lrg-fastened.c \
	src/substance/lrg-firmness.c \
	src/substance/lrg-strike.c \
	src/substance/lrg-driven.c \
	src/substance/lrg-driven-component.c \
	src/substance/lrg-strike-level.c \
	src/substance/lrg-strike-ways.c \
	src/substance/lrg-strike-settings.c \
	src/substance/lrg-strap.c \
	src/substance/lrg-change-laws.c \
	src/substance/lrg-change.c \
	src/substance/lrg-changing.c \
	src/substance/lrg-joined-beam.c \
	src/substance/lrg-joinery.c \
	src/substance/lrg-heap.c \
	src/substance/lrg-make-condition.c \
	src/substance/lrg-make-level.c \
	src/substance/lrg-fastening-component.c \
	src/substance/lrg-strap-component.c \
	src/substance/lrg-change-component.c \
	src/substance/lrg-heap-component.c \
	src/soft/lrg-soft-thing.c \
	src/soft/lrg-soft-chain.c \
	src/soft/lrg-soft-rods.c \
	src/soft/lrg-soft-cage.c \
	src/soft/lrg-soft-bench.c \
	src/soft/lrg-soft-body.c \
	src/soft/lrg-soft-world.c \
	src/soft/lrg-soft-spring.c \
	src/soft/lrg-soft-filling.c \
	src/soft/lrg-soft-stuffed.c \
	src/soft/lrg-soft-level.c \
	src/soft/lrg-soft-heat.c \
	src/soft/lrg-soft-net.c \
	src/soft/lrg-rod-component.c \
	src/soft/lrg-rope-component.c \
	src/soft/lrg-spring-component.c \
	src/soft/lrg-soft-body-component.c \
	src/soft/lrg-soft-fluff.c \
	src/soft/lrg-soft-tear.c \
	src/soft/lrg-soft-sum.c \
	src/soft/lrg-soft-sound.c \
	src/soft/lrg-soft-holder.c \
	src/soft/lrg-cushion-component.c \
	src/soft/lrg-inflatable-component.c \
	src/soft/lrg-flesh.c \
	src/soft/lrg-flesh-touch.c \
	src/soft/lrg-flesh-skin.c \
	src/depth/lrg-hull-parts.c \
	src/depth/lrg-hull-shape.c \
	src/depth/lrg-hull-look.c \
	src/depth/lrg-hull-spray.c \
	src/substance/lrg-failure-settings.c \
	src/substance/lrg-failure-level-component.c \
	src/substance/lrg-ballistics.c \
	src/substance/lrg-flight.c \
	src/substance/lrg-glance.c \
	src/substance/lrg-glance-world.c \
	src/substance/lrg-wound-settings.c \
	src/substance/lrg-anatomy.c \
	src/substance/lrg-bleeding.c \
	src/substance/lrg-blood.c \
	src/substance/lrg-blood-floor.c \
	src/substance/lrg-wound-cloth.c \
	src/substance/lrg-wound-world.c \
	src/substance/lrg-wound-component.c \
	src/substance/lrg-failure.c \
	src/substance/lrg-failure-ways.c \
	src/substance/lrg-failure-loads.c \
	src/substance/lrg-failure-sheet-mesh.c \
	src/substance/lrg-failure-sheet.c \
	src/substance/lrg-failure-skin.c \
	src/substance/lrg-failure-pieces.c \
	src/substance/lrg-failure-component.c \
	src/substance/lrg-failure-voxels.c \
	src/substance/lrg-failure-net.c \
	src/substance/lrg-failure-coupling.c \
	src/ocean/lrg-sea.c \
	src/ocean/lrg-sea-patch.c \
	src/ocean/lrg-surf.c \
	src/ocean/lrg-ocean-sound.c \
	src/ocean/lrg-decompression.c \
	src/ocean/lrg-swimmer.c \
	src/ocean/lrg-ocean.c \
	src/ocean/lrg-ocean-component.c \
	src/ocean/lrg-ocean-effects.c \
	src/ocean/lrg-swimmer-component.c \
	src/ocean/lrg-deck-water.c \
	src/ocean/lrg-raft-component.c \
	src/substance/lrg-layers.c \
	src/substance/lrg-mass.c \
	src/substance/lrg-weight-solid.c \
	src/substance/lrg-weight.c \
	src/substance/lrg-touch.c \
	src/substance/lrg-filling.c \
	src/substance/lrg-handling.c \
	src/substance/lrg-body-build.c \
	src/substance/lrg-weight-component.c \
	src/substance/lrg-weight-settings.c \
	src/substance/lrg-pusher-component.c \
	src/substance/lrg-shelf-component.c \
	src/substance/lrg-weight-condition.c \
	src/groom/lrg-groom-util.c \
	src/groom/lrg-groom-shape.c \
	src/groom/lrg-instance-set.c \
	src/groom/lrg-scatter.c \
	src/groom/lrg-feather.c \
	src/groom/lrg-groom-layer.c \
	src/groom/lrg-groom-grow.c \
	src/groom/lrg-groom-coat.c \
	src/groom/lrg-groom-wear.c \
	src/groom/lrg-groom-live.c \
	src/groom/lrg-groom-motion.c \
	src/groom/lrg-groom-near.c \
	src/groom/lrg-groom-solve.c \
	src/groom/lrg-groom-body.c \
	src/groom/lrg-hair-region.c \
	src/groom/lrg-hair-style.c \
	src/groom/lrg-groom.c \
	src/groom/lrg-groom-component.c \
	src/groom/lrg-coat-water-component.c \
	src/scripting/lrg-scripting.c \
	src/scripting/lrg-scriptable.c \
	src/scripting/lrg-scripting-manager.c \
	src/scripting/lrg-scripting-native.c \
	src/scripting/lrg-script-host.c \
	src/scripting/lrg-script-task.c \
	src/scripting/lrg-script-scheduler.c \
	src/scripting/lrg-script-debugger.c \
	src/scripting/lrg-script-reloader.c \
	src/scripting/lrg-dap-server.c \
	src/scripting/lrg-scripting-graph.c \
	src/scripting/lrg-vscript-program.c \
	src/scripting/lrg-script-task-callback.c \
	src/settings/lrg-settings-group.c \
	src/settings/lrg-graphics-settings.c \
	src/settings/lrg-audio-settings.c \
	src/settings/lrg-settings.c \
	src/gamestate/lrg-game-state.c \
	src/gamestate/lrg-game-state-manager.c \
	src/crash/lrg-crash-dialog.c \
	src/crash/lrg-crash-dialog-terminal.c \
	src/crash/lrg-crash-reporter.c \
	src/sandbox/lrg-sandbox.c \
	src/control/lrg-command.c \
	src/control/lrg-command-registry.c \
	src/control/lrg-control-server.c \
	src/control/lrg-control-client.c \
	src/io/lrg-byte-reader.c \
	src/io/lrg-byte-writer.c \
	src/vfs/lrg-vfs-source.c \
	src/vfs/lrg-vfs.c \
	src/vfs/lrg-vfs-dir-source.c \
	src/crypto/lrg-big-num.c \
	src/crypto/lrg-srp6-client.c \
	src/crypto/lrg-arc4.c \
	src/auth/lrg-auth-key.c \
	src/auth/lrg-auth-keyring.c \
	src/auth/lrg-auth-policy.c \
	src/accessibility/lrg-color-filter.c \
	src/accessibility/lrg-accessibility-settings.c \
	src/steam/lrg-steam-service.c \
	src/steam/lrg-steam-stub.c \
	src/steam/lrg-steam-client.c \
	src/steam/lrg-steam-achievements.c \
	src/steam/lrg-steam-cloud.c \
	src/steam/lrg-steam-stats.c \
	src/steam/lrg-steam-presence.c \
	src/steam/lrg-steam-input.c \
	src/steam/lrg-steam-input-manifest.c \
	src/steam/lrg-steam-input-source.c \
	src/steam/lrg-workshop-item.c \
	src/steam/lrg-workshop-query.c \
	src/steam/lrg-workshop-manager.c \
	src/economy/lrg-resource.c \
	src/economy/lrg-resource-pool.c \
	src/economy/lrg-production-recipe.c \
	src/economy/lrg-producer.c \
	src/economy/lrg-consumer.c \
	src/economy/lrg-market.c \
	src/economy/lrg-economy-manager.c \
	src/economy/lrg-offline-calculator.c \
	src/idle/lrg-big-number.c \
	src/idle/lrg-milestone.c \
	src/idle/lrg-idle-calculator.c \
	src/idle/lrg-prestige.c \
	src/idle/lrg-unlock-tree.c \
	src/idle/lrg-automation.c \
	src/building/lrg-building-def.c \
	src/building/lrg-building-instance.c \
	src/building/lrg-build-grid.c \
	src/building/lrg-placement-system.c \
	src/building/lrg-building-destruction.c \
	src/building/lrg-placement-ghost.c \
	src/building/lrg-building-ui.c \
	src/vehicle/lrg-wheel.c \
	src/vehicle/lrg-vehicle.c \
	src/vehicle/lrg-vehicle-component.c \
	src/vehicle/lrg-vehicle-controller.c \
	src/vehicle/lrg-vehicle-camera.c \
	src/vehicle/lrg-vehicle-audio.c \
	src/vehicle/lrg-road.c \
	src/vehicle/lrg-road-network.c \
	src/vehicle/lrg-traffic-agent.c \
	src/vehicle/lrg-vehicle-damage.c \
	src/particles/lrg-particle.c \
	src/particles/lrg-particle-pool.c \
	src/particles/lrg-particle-emitter.c \
	src/particles/lrg-particle-force.c \
	src/particles/lrg-particle-system.c \
	src/particles/lrg-particle-asset.c \
	src/particles/lrg-particle-ribbon-renderer.c \
	src/particles/lrg-particle-mesh-renderer.c \
	src/particles/lrg-gpu-particles.c \
	src/particles/lrg-particle-billboard-renderer.c \
	src/postprocess/lrg-post-effect.c \
	src/postprocess/lrg-post-processor.c \
	src/postprocess/lrg-post-stack.c \
	src/postprocess/effects/lrg-vignette.c \
	src/postprocess/effects/lrg-heat-haze.c \
	src/postprocess/effects/lrg-depth-of-field.c \
	src/postprocess/effects/lrg-bloom.c \
	src/postprocess/effects/lrg-film-grain.c \
	src/postprocess/effects/lrg-screen-shake.c \
	src/postprocess/effects/lrg-colorblind-filter.c \
	src/postprocess/effects/lrg-sharpen.c \
	src/postprocess/effects/lrg-auto-exposure.c \
	src/postprocess/effects/lrg-color-grade.c \
	src/postprocess/lrg-color-lut.c \
	src/postprocess/effects/lrg-palettize.c \
	src/postprocess/effects/lrg-fxaa.c \
	src/postprocess/effects/lrg-tonemap.c \
	src/postprocess/effects/lrg-blur.c \
	src/animation/lrg-bone-pose.c \
	src/animation/lrg-bone.c \
	src/animation/lrg-skeleton.c \
	src/animation/lrg-gltf-animation.c \
	src/animation/lrg-retargeter.c \
	src/animation/lrg-anim-graph.c \
	src/animation/lrg-sequence.c \
	src/animation/lrg-sequence-player.c \
	src/animation/lrg-skeleton2d.c \
	src/animation/lrg-shape-sheet.c \
	src/animation/lrg-lip-sync.c \
	src/animation/lrg-skeleton2d-procedural.c \
	src/animation/lrg-animation-keyframe.c \
	src/animation/lrg-animation-event.c \
	src/animation/lrg-animation-clip.c \
	src/animation/lrg-animator.c \
	src/animation/lrg-animation-state.c \
	src/animation/lrg-animation-transition.c \
	src/animation/lrg-animation-state-machine.c \
	src/animation/lrg-blend-tree.c \
	src/animation/lrg-animation-layer.c \
	src/animation/lrg-ik-chain.c \
	src/animation/lrg-ik-solver.c \
	src/text/lrg-text-span.c \
	src/text/lrg-text-effect.c \
	src/text/lrg-font-manager.c \
	src/text/lrg-text-baker.c \
	src/text/lrg-font-atlas.c \
	src/text/lrg-rich-text.c \
	src/video/lrg-video-texture.c \
	src/video/lrg-video-subtitle-track.c \
	src/video/lrg-video-subtitles.c \
	src/video/lrg-video-decoder.c \
	src/video/lrg-video-player.c \
	src/tween/lrg-easing.c \
	src/tween/lrg-tween-base.c \
	src/tween/lrg-tween.c \
	src/tween/lrg-tween-group.c \
	src/tween/lrg-tween-sequence.c \
	src/tween/lrg-tween-parallel.c \
	src/tween/lrg-tween-manager.c \
	src/tween/lrg-keyframe-curve.c \
	src/tween/lrg-spring.c \
	src/transition/lrg-transition.c \
	src/transition/lrg-fade-transition.c \
	src/transition/lrg-wipe-transition.c \
	src/transition/lrg-dissolve-transition.c \
	src/transition/lrg-slide-transition.c \
	src/transition/lrg-zoom-transition.c \
	src/transition/lrg-shader-transition.c \
	src/transition/lrg-transition-manager.c \
	src/trigger2d/lrg-trigger2d.c \
	src/trigger2d/lrg-trigger-rect.c \
	src/trigger2d/lrg-trigger-circle.c \
	src/trigger2d/lrg-trigger-polygon.c \
	src/trigger2d/lrg-trigger-event.c \
	src/trigger2d/lrg-trigger-manager.c \
	src/atlas/lrg-atlas-region.c \
	src/atlas/lrg-texture-atlas.c \
	src/atlas/lrg-sprite-sheet.c \
	src/atlas/lrg-sprite-animation.c \
	src/atlas/lrg-nine-slice.c \
	src/atlas/lrg-atlas-packer.c \
	src/atlas/lrg-sprite-sheet-builder.c \
	src/atlas/lrg-sheet-file.c \
	src/atlas/lrg-sprite-baker.c \
	src/atlas/lrg-sprite-baker-source.c \
	src/atlas/lrg-sprite-baker-pixels.c \
	src/tutorial/lrg-tutorial-step.c \
	src/tutorial/lrg-tutorial.c \
	src/tutorial/lrg-tutorial-manager.c \
	src/tutorial/lrg-highlight.c \
	src/tutorial/lrg-input-prompt.c \
	src/tutorial/lrg-tooltip-arrow.c \
	src/weather/lrg-weather-effect.c \
	src/weather/lrg-rain.c \
	src/weather/lrg-snow.c \
	src/weather/lrg-fog.c \
	src/weather/lrg-lightning.c \
	src/weather/lrg-weather.c \
	src/weather/lrg-weather-asset.c \
	src/weather/lrg-day-night-cycle.c \
	src/weather/lrg-weather-manager.c \
	src/weather/lrg-celestial.c \
	src/weather/lrg-cloud-layer.c \
	src/weather/lrg-snow-cover.c \
	src/weather/lrg-weather-field.c \
	src/weather/lrg-wet-weather.c \
	src/weather/lrg-wet-weather-draw.c \
	src/weather/lrg-ground-overlay.c \
	src/lighting/lrg-shadow-caster.c \
	src/lighting/lrg-light2d.c \
	src/lighting/lrg-point-light2d.c \
	src/lighting/lrg-spot-light2d.c \
	src/lighting/lrg-directional-light2d.c \
	src/lighting/lrg-shadow-map.c \
	src/lighting/lrg-shadow-renderer.c \
	src/lighting/lrg-lightmap3d.c \
	src/lighting/lrg-probe-grid.c \
	src/lighting/lrg-lightmap-baker.c \
	src/lighting/lrg-bake-bvh.c \
	src/lighting/lrg-path-tracer.c \
	src/lighting/lrg-path-tracer-world.c \
	src/lighting/lrg-path-tracer-content.c \
	src/lighting/lrg-path-tracer-trace.c \
	src/lighting/lrg-path-tracer-denoise.c \
	src/lighting/lrg-path-tracer-water.c \
	src/lighting/lrg-path-tracer-smoke.c \
	src/lighting/lrg-path-tracer-liquid.c \
	src/lighting/lrg-environment.c \
	src/lighting/lrg-backdrop.c \
	src/lighting/lrg-backdrop-sky.c \
	src/lighting/lrg-backdrop-scenery.c \
	src/lighting/lrg-reflection-probe.c \
	src/lighting/lrg-volumetric-fog.c \
	src/lighting/lrg-lightmap.c \
	src/lighting/lrg-light-probe.c \
	src/lighting/lrg-lighting-manager.c \
	src/analytics/lrg-analytics-event.c \
	src/analytics/lrg-consent.c \
	src/analytics/lrg-analytics-backend.c \
	src/analytics/lrg-analytics-backend-http.c \
	src/analytics/lrg-analytics.c \
	src/achievement/lrg-achievement-progress.c \
	src/achievement/lrg-achievement.c \
	src/achievement/lrg-achievement-manager.c \
	src/achievement/lrg-achievement-notification.c \
	src/achievement/lrg-achievement-criterion.c \
	src/achievement/lrg-achievement-toasts.c \
	src/photomode/lrg-screenshot.c \
	src/photomode/lrg-photo-camera-controller.c \
	src/photomode/lrg-photo-host.c \
	src/photomode/lrg-photo-look.c \
	src/photomode/lrg-photo-depth-target.c \
	src/photomode/lrg-photo-dof.c \
	src/photomode/lrg-photo-overlay.c \
	src/photomode/lrg-photo-mode.c \
	src/photomode/lrg-gif-recorder.c \
	src/reel/lrg-reel-anim.c \
	src/reel/lrg-reel-context.c \
	src/reel/lrg-reel-clip.c \
	src/reel/lrg-reel-sequence.c \
	src/reel/lrg-reel.c \
	src/reel/lrg-reel-renderer.c \
	src/reel/lrg-reel-exporter.c \
	src/reel/lrg-reel-gif-exporter.c \
	src/reel/lrg-reel-seq-exporter.c \
	src/reel/lrg-reel-video-exporter.c \
	src/cinematic/lrg-physical-camera.c \
	src/cinematic/lrg-camera-shot.c \
	src/cinematic/lrg-camera-path.c \
	src/cinematic/lrg-camera-rig.c \
	src/cinematic/lrg-camera-rigs.c \
	src/cinematic/lrg-frame-renderer.c \
	src/cinematic/lrg-world3d-frame-renderer.c \
	src/cinematic/lrg-path-tracer-frame-renderer.c \
	src/cinematic/lrg-cinematic-renderer.c \
	src/cinematic/lrg-cutscene.c \
	src/cinematic/lrg-cutscene-actor.c \
	src/cinematic/lrg-cutscene-director.c \
	src/cinematic/lrg-cutscene-component.c \
	src/reel/lrg-reel-transition.c \
	src/reel/lrg-reel-fade-transition.c \
	src/reel/lrg-reel-wipe-transition.c \
	src/reel/lrg-reel-dissolve-transition.c \
	src/reel/lrg-reel-slide-transition.c \
	src/reel/lrg-reel-audio-track.c \
	src/reel/lrg-reel-player.c \
	src/reel/lrg-reel-solid-clip.c \
	src/reel/lrg-reel-gradient-clip.c \
	src/reel/lrg-reel-image-clip.c \
	src/reel/lrg-reel-text-clip.c \
	src/reel/lrg-reel-caption-clip.c \
	src/reel/lrg-reel-shape-clip.c \
	src/reel/lrg-reel-audio-analysis.c \
	src/reel/lrg-reel-video-source.c \
	src/reel/lrg-reel-video-clip.c \
	src/reel/lrg-reel-skeleton2d-clip.c \
	src/reel/lrg-reel-effect.c \
	src/reel/lrg-reel-blur-effect.c \
	src/reel/lrg-reel-bloom-effect.c \
	src/reel/lrg-reel-color-grade-effect.c \
	src/reel/lrg-reel-vignette-effect.c \
	src/reel/lrg-reel-grain-effect.c \
	src/reel/lrg-reel-chroma-key-effect.c \
	src/reel/lrg-reel-drop-shadow-effect.c \
	src/reel/lrg-reel-light-leak-effect.c \
	src/reel/lrg-reel-flip-transition.c \
	src/reel/lrg-reel-clock-wipe-transition.c \
	src/reel/lrg-reel-iris-transition.c \
	src/reel/lrg-reel-push-transition.c \
	src/reel/lrg-reel-zoom-transition.c \
	src/reel/lrg-reel-transition-series.c \
	src/reel/lrg-reel-audio-exporter.c \
	src/reel/lrg-reel-loader.c \
	src/reel/lrg-reel-gpu-renderer.c \
	src/reel/lrg-reel-path.c \
	src/demo/lrg-demo-gatable.c \
	src/demo/lrg-demo-manager.c \
	src/vr/lrg-vr-hand.c \
	src/vr/lrg-vr-service.c \
	src/vr/lrg-vr-stub.c \
	src/vr/lrg-vr-comfort.c \
	src/vr/lrg-openxr-service.c \
	src/vr/lrg-vr-draw.c \
	src/vr/lrg-vr-gesture.c \
	src/template/lrg-game-template.c \
	src/template/lrg-input-buffer.c \
	src/template/states/lrg-template-main-menu-state.c \
	src/template/states/lrg-template-pause-menu-state.c \
	src/template/states/lrg-template-settings-menu-state.c \
	src/template/states/lrg-template-loading-state.c \
	src/template/states/lrg-template-error-state.c \
	src/template/states/lrg-template-confirmation-state.c \
	src/template/lrg-template-statistics.c \
	src/template/lrg-template-daily-rewards.c \
	src/template/lrg-template-difficulty.c \
	src/template/lrg-idle-mixin.c \
	src/template/lrg-idle-template.c \
	src/template/lrg-idle-2d-template.c \
	src/template/lrg-deck-mixin.c \
	src/template/lrg-deckbuilder-template.c \
	src/template/lrg-deckbuilder-combat-template.c \
	src/template/lrg-deckbuilder-poker-template.c \
	src/template/lrg-poolable.c \
	src/template/lrg-object-pool.c \
	src/template/lrg-wave-director.c \
	src/template/lrg-template-scalable.c \
	src/template/lrg-game-2d-template.c \
	src/template/lrg-game-3d-template.c \
	src/template/lrg-shooter-2d-template.c \
	src/template/lrg-twin-stick-template.c \
	src/template/lrg-shmup-template.c \
	src/template/lrg-platformer-template.c \
	src/template/lrg-top-down-template.c \
	src/template/lrg-tycoon-template.c \
	src/template/lrg-racing-2d-template.c \
	src/template/lrg-weapon-damage.c \
	src/template/lrg-template-level.c \
	src/template/lrg-fps-template.c \
	src/template/lrg-third-person-template.c \
	src/template/lrg-racing-3d-template.c \
	src/deckbuilder/lrg-card-def.c \
	src/deckbuilder/lrg-card-instance.c \
	src/deckbuilder/lrg-card-pile.c \
	src/deckbuilder/lrg-hand.c \
	src/deckbuilder/lrg-deck-def.c \
	src/deckbuilder/lrg-deck-instance.c \
	src/deckbuilder/lrg-deck-builder.c \
	src/deckbuilder/lrg-card-effect.c \
	src/deckbuilder/lrg-card-effect-executor.c \
	src/deckbuilder/lrg-card-effect-registry.c \
	src/deckbuilder/lrg-effect-stack.c \
	src/deckbuilder/lrg-card-event.c \
	src/deckbuilder/lrg-trigger-listener.c \
	src/deckbuilder/lrg-card-keyword.c \
	src/deckbuilder/lrg-card-keyword-def.c \
	src/deckbuilder/lrg-card-keyword-registry.c \
	src/deckbuilder/lrg-synergy.c \
	src/deckbuilder/lrg-status-effect-def.c \
	src/deckbuilder/lrg-status-effect-instance.c \
	src/deckbuilder/lrg-status-effect-registry.c \
	src/deckbuilder/lrg-relic-def.c \
	src/deckbuilder/lrg-relic-instance.c \
	src/deckbuilder/lrg-relic-registry.c \
	src/deckbuilder/lrg-potion-def.c \
	src/deckbuilder/lrg-potion-instance.c \
	src/deckbuilder/lrg-combatant.c \
	src/deckbuilder/lrg-combat-rules.c \
	src/deckbuilder/lrg-enemy-intent.c \
	src/deckbuilder/lrg-enemy-def.c \
	src/deckbuilder/lrg-enemy-instance.c \
	src/deckbuilder/lrg-player-combatant.c \
	src/deckbuilder/lrg-combat-context.c \
	src/deckbuilder/lrg-combat-manager.c \
	src/deckbuilder/lrg-map-node.c \
	src/deckbuilder/lrg-run-map.c \
	src/deckbuilder/lrg-run.c \
	src/deckbuilder/lrg-run-manager.c \
	src/deckbuilder/lrg-scoring-rules.c \
	src/deckbuilder/lrg-scoring-hand.c \
	src/deckbuilder/lrg-scoring-context.c \
	src/deckbuilder/lrg-joker-def.c \
	src/deckbuilder/lrg-joker-instance.c \
	src/deckbuilder/lrg-scoring-manager.c \
	src/deckbuilder/lrg-character-def.c \
	src/deckbuilder/lrg-player-profile.c \
	src/deckbuilder/lrg-unlock-def.c \
	src/deckbuilder/lrg-ascension.c \
	src/deckbuilder/lrg-deckbuilder-manager.c \
	src/chart/lrg-chart-enums.c \
	src/chart/lrg-chart-data-point.c \
	src/chart/lrg-chart-axis-config.c \
	src/chart/lrg-chart-hit-info.c \
	src/chart/lrg-chart-data-series.c \
	src/chart/lrg-chart-legend.c \
	src/chart/lrg-chart-tooltip.c \
	src/chart/lrg-chart-color-scale.c \
	src/chart/lrg-chart.c \
	src/chart/lrg-chart2d.c \
	src/chart/lrg-chart3d.c \
	src/chart/lrg-bar-chart2d.c \
	src/chart/lrg-line-chart2d.c \
	src/chart/lrg-pie-chart2d.c \
	src/chart/lrg-area-chart2d.c \
	src/chart/lrg-scatter-chart2d.c \
	src/chart/lrg-radar-chart2d.c \
	src/chart/lrg-candlestick-chart2d.c \
	src/chart/lrg-gauge-chart2d.c \
	src/chart/lrg-heatmap-chart2d.c \
	src/chart/lrg-histogram-chart2d.c \
	src/chart/lrg-bar-chart3d.c

# Terminal / display backend module (output_lrg) -- always built
PUBLIC_HEADERS += \
	src/term/lrg-render-mode.h \
	src/term/lrg-3d-enums.h \
	src/term/lrg-pose.h \
	src/term/lrg-glyph-key.h \
	src/term/lrg-glyph-metrics.h \
	src/term/lrg-glyph-atlas.h \
	src/term/lrg-text-renderer.h \
	src/term/lrg-frame-surface.h \
	src/term/lrg-2d-surface.h \
	src/term/lrg-spatial-camera.h \
	src/term/lrg-scene-panel.h \
	src/term/lrg-scene-arrangement.h \
	src/term/lrg-arrangement-single.h \
	src/term/lrg-arrangement-per-window.h \
	src/term/lrg-arrangement-free.h \
	src/term/lrg-arrangement-carousel.h \
	src/term/lrg-arrangement-grid.h \
	src/term/lrg-arrangement-stack.h \
	src/term/lrg-panel-environment.h \
	src/term/lrg-environment-solid.h \
	src/term/lrg-environment-workshop.h \
	src/term/lrg-environment-cockpit.h \
	src/term/lrg-environment-sky.h \
	src/term/lrg-environment-studio.h \
	src/term/lrg-mode-registry.h \
	src/term/lrg-3d-surface.h
SOURCES += \
	src/term/lrg-render-mode.c \
	src/term/lrg-3d-enums.c \
	src/term/lrg-pose.c \
	src/term/lrg-glyph-key.c \
	src/term/lrg-glyph-metrics.c \
	src/term/lrg-glyph-atlas.c \
	src/term/lrg-text-renderer.c \
	src/term/lrg-frame-surface.c \
	src/term/lrg-2d-surface.c \
	src/term/lrg-spatial-camera.c \
	src/term/lrg-scene-panel.c \
	src/term/lrg-scene-arrangement.c \
	src/term/lrg-arrangement-single.c \
	src/term/lrg-arrangement-per-window.c \
	src/term/lrg-arrangement-free.c \
	src/term/lrg-arrangement-carousel.c \
	src/term/lrg-arrangement-grid.c \
	src/term/lrg-arrangement-stack.c \
	src/term/lrg-panel-environment.c \
	src/term/lrg-environment-solid.c \
	src/term/lrg-environment-workshop.c \
	src/term/lrg-environment-cockpit.c \
	src/term/lrg-environment-sky.c \
	src/term/lrg-environment-studio.c \
	src/term/lrg-mode-registry.c \
	src/term/lrg-3d-surface.c

# World-space UI (speech bubbles, nameplates, emotes) -- always built
PUBLIC_HEADERS += \
	src/worldui/lrg-world-widget.h \
	src/worldui/lrg-speech-bubble.h \
	src/worldui/lrg-nameplate.h \
	src/worldui/lrg-emote.h
SOURCES += \
	src/worldui/lrg-world-widget.c \
	src/worldui/lrg-speech-bubble.c \
	src/worldui/lrg-nameplate.c \
	src/worldui/lrg-emote.c

# Staging actors in a world (seat allocation, world adapters) -- always built
PUBLIC_HEADERS += \
	src/stage/lrg-slot-set.h \
	src/stage/lrg-world-adapter.h \
	src/stage/lrg-tiled-world.h
SOURCES += \
	src/stage/lrg-slot-set.c \
	src/stage/lrg-world-adapter.c \
	src/stage/lrg-tiled-world.c

# Frame export / input injection over a Unix socket -- always built
# (the socket code is compiled for G_OS_UNIX only and reports an error
# elsewhere)
PUBLIC_HEADERS += \
	src/remote/lrg-frame-protocol.h \
	src/remote/lrg-frame-export.h \
	src/remote/lrg-frame-receiver.h \
	src/remote/lrg-input-inject.h
SOURCES += \
	src/remote/lrg-frame-wire.c \
	src/remote/lrg-frame-export.c \
	src/remote/lrg-frame-receiver.c \
	src/remote/lrg-input-inject.c

# Conditional scripting backends
ifeq ($(HAS_LUAJIT),1)
PUBLIC_HEADERS += \
	src/scripting/lrg-scripting-lua.h \
	src/scripting/lrg-script-task-lua.h
SOURCES += \
	src/scripting/lrg-scripting-lua.c \
	src/scripting/lrg-lua-bridge.c \
	src/scripting/lrg-lua-api.c \
	src/scripting/lrg-script-task-lua.c
endif

ifeq ($(HAS_PYTHON),1)
PUBLIC_HEADERS += \
	src/scripting/lrg-scripting-python.h \
	src/scripting/lrg-scripting-pygobject.h
SOURCES += \
	src/scripting/lrg-scripting-python.c \
	src/scripting/lrg-python-bridge.c \
	src/scripting/lrg-python-api.c \
	src/scripting/lrg-scripting-pygobject.c
endif

ifeq ($(HAS_GI),1)
PUBLIC_HEADERS += \
	src/scripting/lrg-scripting-gi.h
SOURCES += \
	src/scripting/lrg-scripting-gi.c
endif

ifeq ($(HAS_GJS),1)
PUBLIC_HEADERS += \
	src/scripting/lrg-scripting-gjs.h
SOURCES += \
	src/scripting/lrg-scripting-gjs.c
endif

ifeq ($(HAS_CRISPY),1)
PUBLIC_HEADERS += \
	src/scripting/lrg-scripting-crispy.h
SOURCES += \
	src/scripting/lrg-scripting-crispy.c
endif

# Immediate-mode GUI toolkit (used by the editor; always built)
PUBLIC_HEADERS += \
	src/gui/lrg-gui-types.h \
	src/gui/lrg-gui-draw-list.h \
	src/gui/lrg-gui-context.h \
	src/gui/lrg-gui-dock.h \
	src/gui/lrg-gui-raylib.h
SOURCES += \
	src/gui/lrg-gui-draw-list.c \
	src/gui/lrg-gui-context.c \
	src/gui/lrg-gui-widgets.c \
	src/gui/lrg-gui-dock.c \
	src/gui/lrg-gui-raylib.c

# Runtime level module (always built since 0.9.0): the .rlevel/.rprefab data
# model (LrgLevel, LrgNode, LrgNodeVisual, LrgNodeTilemap, LrgTimeline,
# LrgComponentDesc, LrgScriptBinding), the YAML serializer, prefab
# resolution/linking and lrg_level_instantiate().  Games load levels with
# BUILD_EDITOR=0; the editor (below) only adds the authoring layer.
PUBLIC_HEADERS += \
	src/level/lrg-component-desc.h \
	src/level/lrg-script-binding.h \
	src/level/lrg-node-visual.h \
	src/level/lrg-node-physics.h \
	src/level/lrg-node-tilemap.h \
	src/level/lrg-timeline.h \
	src/level/lrg-node.h \
	src/level/lrg-level.h \
	src/level/lrg-level-serializer.h \
	src/level/lrg-level-stream.h \
	src/level/lrg-level-instantiate.h \
	src/level/lrg-prefab.h
SOURCES += \
	src/level/lrg-component-desc.c \
	src/level/lrg-script-binding.c \
	src/level/lrg-node-visual.c \
	src/level/lrg-node-physics.c \
	src/level/lrg-node-tilemap.c \
	src/level/lrg-timeline.c \
	src/level/lrg-node.c \
	src/level/lrg-level.c \
	src/level/lrg-level-serializer.c \
	src/level/lrg-level-stream.c \
	src/level/lrg-level-instantiate.c \
	src/level/lrg-level-prepare.c \
	src/level/lrg-prefab.c

# Old src/editor/ paths of the headers above (thin "#include ../level/..."
# forwarders kept for source compatibility).  Never GIR-scanned.
LRG_LEVEL_COMPAT_HEADERS := \
	src/editor/lrg-component-desc.h \
	src/editor/lrg-script-binding.h \
	src/editor/lrg-node-visual.h \
	src/editor/lrg-node-tilemap.h \
	src/editor/lrg-timeline.h \
	src/editor/lrg-node.h \
	src/editor/lrg-level.h \
	src/editor/lrg-level-serializer.h \
	src/editor/lrg-level-instantiate.h \
	src/editor/lrg-prefab.h \
	src/editor/lrg-asset-meta.h

# Editor / level authoring module (conditional on BUILD_EDITOR=1)
ifeq ($(BUILD_EDITOR),1)
# Compatibility forwarding headers for the types that moved to src/level/ in
# 0.9.0: installed at their old editor/ path, excluded from the GIR scan.
PUBLIC_HEADERS += $(LRG_LEVEL_COMPAT_HEADERS)
PUBLIC_HEADERS += \
	src/editor/lrg-scene-import.h \
	src/editor/lrg-editor-command.h \
	src/editor/lrg-editor-selection.h \
	src/editor/lrg-editor.h \
	src/editor/lrg-editor-tile-painter.h \
	src/editor/lrg-editor-voxel-brush.h \
	src/editor/lrg-editor-voxel-store.h \
	src/editor/lrg-editor-sculptor.h \
	src/editor/lrg-editor-destruction.h \
	src/editor/lrg-editor-job.h \
	src/editor/lrg-editor-pixel-document.h \
	src/editor/lrg-editor-timeline.h \
	src/editor/lrg-thumbnail-cache.h \
	src/editor/lrg-editor-host.h \
	src/editor/lrg-editor-math.h \
	src/editor/lrg-editor-gizmo.h \
	src/editor/lrg-editor-settings.h \
	src/editor/lrg-external-editor.h \
	src/editor/lrg-editor-log.h \
	src/editor/lrg-editor-server.h \
	src/editor/lrg-editor-actions.h \
	src/editor/lrg-editor-validate.h \
	src/editor/lrg-asset-database.h \
	src/editor/lrg-project.h \
	src/editor/lrg-editor-shortcut-legacy.h \
	src/editor/lrg-editor-view-state.h \
	src/editor/lrg-editor-play-session.h \
	src/editor/lrg-editor-viewport-nav.h \
	src/editor/lrg-editor-vcs.h \
	src/editor/lrg-transform-tools.h \
	src/editor/lrg-level-merge.h \
	src/editor/lrg-collab.h \
	src/editor/lrg-editor-scenes.h \
	src/editor/lrg-game-view.h \
	src/editor/lrg-editor-document.h \
	src/editor/lrg-lsp-client.h \
	src/editor/lrg-editor-script-api.h \
	src/editor/lrg-editor-settings-migrate.h \
	src/editor/lrg-editor-node-model.h \
	src/editor/lrg-editor-node-source.h \
	src/editor/lrg-asset-source.h \
	src/editor/lrg-asset-refs.h \
	src/editor/lrg-asset-importer.h \
	src/editor/lrg-editor-plugin.h \
	src/editor/lrg-project-config.h \
	src/editor/lrg-project-template.h \
	src/editor/lrg-editor-export.h
SOURCES += \
	src/editor/lrg-scene-import.c \
	src/editor/lrg-editor-command.c \
	src/editor/lrg-editor-selection.c \
	src/editor/lrg-editor.c \
	src/editor/lrg-editor-tile-painter.c \
	src/editor/lrg-editor-voxel-brush.c \
	src/editor/lrg-editor-voxel-store.c \
	src/editor/lrg-editor-server-voxel.c \
	src/editor/lrg-editor-destruction.c \
	src/editor/lrg-editor-air.c \
	src/editor/lrg-editor-server-air.c \
	src/editor/lrg-editor-power.c \
	src/editor/lrg-editor-server-power.c \
	src/editor/lrg-editor-ground.c \
	src/editor/lrg-editor-server-ground.c \
	src/editor/lrg-editor-vehicle.c \
	src/editor/lrg-editor-firearm.c \
	src/editor/lrg-editor-fire.c \
	src/editor/lrg-editor-fire-run.c \
	src/editor/lrg-editor-blast.c \
	src/editor/lrg-editor-blast-run.c \
	src/editor/lrg-editor-fight.c \
	src/editor/lrg-editor-fight-run.c \
	src/editor/lrg-editor-foot.c \
	src/editor/lrg-editor-towing.c \
	src/editor/lrg-editor-drivers.c \
	src/editor/lrg-editor-server-vehicle.c \
	src/editor/lrg-editor-server-vehicle-setup.c \
	src/editor/lrg-editor-life.c \
	src/editor/lrg-editor-server-life.c \
	src/editor/lrg-editor-bench.c \
	src/editor/lrg-editor-bench-work.c \
	src/editor/lrg-editor-hair.c \
	src/editor/lrg-editor-hair-head.c \
	src/editor/lrg-editor-server-hair.c \
	src/editor/lrg-editor-server-bench.c \
	src/editor/lrg-editor-server-destruction.c \
	src/editor/lrg-editor-job.c \
	src/editor/lrg-editor-pixel-document.c \
	src/editor/lrg-editor-server-studio.c \
	src/editor/lrg-editor-server-sculpt.c \
	src/editor/lrg-editor-sculptor.c \
	src/editor/lrg-editor-server-render.c \
	src/editor/lrg-editor-server-pixel.c \
	src/editor/lrg-editor-timeline.c \
	src/editor/lrg-thumbnail-cache.c \
	src/editor/lrg-editor-host.c \
	src/editor/lrg-editor-math.c \
	src/editor/lrg-editor-gizmo.c \
	src/editor/lrg-editor-settings.c \
	src/editor/lrg-external-editor.c \
	src/editor/lrg-editor-log.c \
	src/editor/lrg-editor-server.c \
	src/editor/lrg-editor-server-tools.c \
	src/editor/lrg-editor-actions.c \
	src/editor/lrg-editor-validate.c \
	src/editor/lrg-asset-database.c \
	src/editor/lrg-project.c \
	src/editor/lrg-asset-refs.c \
	src/editor/lrg-asset-importer.c \
	src/editor/lrg-fbx-ufbx.c \
	deps/ufbx/ufbx.c \
	src/editor/lrg-editor-plugin.c \
	src/editor/lrg-project-config.c \
	src/editor/lrg-project-template.c \
	src/editor/lrg-editor-export.c \
	src/editor/lrg-editor-view-state.c \
	src/editor/lrg-editor-play-session.c \
	src/editor/lrg-editor-viewport-nav.c \
	src/editor/lrg-editor-vcs.c \
	src/editor/lrg-transform-tools.c \
	src/editor/lrg-level-merge.c \
	src/editor/lrg-collab.c \
	src/editor/lrg-editor-scenes.c \
	src/editor/lrg-game-view.c \
	src/editor/lrg-editor-document.c \
	src/editor/lrg-lsp-client.c \
	src/editor/lrg-editor-script-api.c \
	src/editor/lrg-editor-settings-migrate.c \
	src/editor/lrg-editor-node-model.c \
	src/editor/lrg-editor-node-source.c \
	src/editor/lrg-asset-source.c
ifeq ($(BUILD_EDITOR_UI),1)
PUBLIC_HEADERS += \
	src/editor/ui/data/lrg-editor-data-editor.h \
	src/editor/ui/data/lrg-editor-input-map-editor.h \
	src/editor/ui/data/lrg-editor-locale-editor.h \
	src/editor/ui/data/lrg-editor-sound-bank-editor.h \
	src/editor/ui/data/lrg-editor-theme-editor.h \
	src/editor/ui/data/lrg-editor-hud-layout-editor.h \
	src/editor/ui/data/lrg-editor-ui-layout-editor.h \
	src/editor/ui/data/lrg-editor-dialog-tree-editor.h \
	src/editor/ui/data/lrg-editor-dungeon-editor.h \
	src/editor/ui/lrg-editor-window.h \
	src/editor/ui/lrg-editor-legacy-input.h \
	src/editor/ui/lrg-editor-hierarchy-panel.h \
	src/editor/ui/lrg-editor-inspector-panel.h \
	src/editor/ui/lrg-editor-viewport-panel.h \
	src/editor/ui/lrg-editor-viewport-split.h \
	src/editor/ui/lrg-editor-scene-renderer.h \
	src/editor/ui/lrg-editor-gizmo-paint.h \
	src/editor/ui/lrg-editor-assets-panel.h \
	src/editor/ui/lrg-editor-console-panel.h \
	src/editor/ui/lrg-editor-tiles-panel.h \
	src/editor/ui/lrg-editor-timeline-panel.h \
	src/editor/ui/lrg-editor-profiler-panel.h \
	src/editor/ui/lrg-editor-code-panel.h \
	src/editor/ui/lrg-editor-shader-graph-editor.h \
	src/editor/ui/lrg-editor-environment-panel.h \
	src/editor/ui/lrg-editor-bake-panel.h \
	src/editor/ui/lrg-editor-physics-panel.h \
	src/editor/ui/data/lrg-editor-physics-asset-editor.h \
	src/editor/ui/lrg-editor-nav-panel.h \
	src/editor/ui/lrg-editor-ai-debug-panel.h \
	src/editor/ui/lrg-editor-terrain-panel.h \
	src/editor/ui/lrg-editor-voxel-panel.h \
	src/editor/ui/lrg-editor-sculpt-panel.h \
	src/editor/ui/lrg-editor-destruction-panel.h \
	src/editor/ui/lrg-editor-air-panel.h \
	src/editor/ui/lrg-editor-power-panel.h \
	src/editor/ui/lrg-editor-vehicle-panel.h \
	src/editor/ui/lrg-editor-ground-panel.h \
	src/editor/ui/lrg-editor-life-panel.h \
	src/editor/ui/lrg-editor-materials-panel.h \
	src/editor/ui/lrg-editor-weight-panel.h \
	src/editor/ui/lrg-editor-firearm-panel.h \
	src/editor/ui/lrg-editor-fire-panel.h \
	src/editor/ui/lrg-editor-explosives-panel.h \
	src/editor/ui/lrg-editor-foot-panel.h \
	src/editor/ui/lrg-editor-bench-panel.h \
	src/editor/ui/lrg-editor-hair-panel.h \
	src/editor/ui/lrg-editor-render-panel.h \
	src/editor/ui/data/lrg-editor-pixel-editor.h \
	src/editor/ui/lrg-editor-mixer-panel.h \
	src/editor/ui/lrg-editor-debug-panel.h \
	src/editor/ui/lrg-editor-frame-debugger.h \
	src/editor/ui/lrg-editor-memory-panel.h \
	src/editor/ui/lrg-editor-network-panel.h \
	src/editor/ui/data/lrg-editor-bt-editor.h \
	src/editor/ui/data/lrg-editor-fsm-editor.h \
	src/editor/ui/data/lrg-editor-particle-editor.h \
	src/editor/ui/data/lrg-editor-weather-editor.h \
	src/editor/ui/data/lrg-editor-water-editor.h \
	src/editor/ui/data/lrg-editor-mixer-editor.h \
	src/editor/ui/data/lrg-editor-foley-editor.h \
	src/editor/ui/data/lrg-editor-song-editor.h \
	src/editor/ui/data/lrg-editor-vscript-editor.h \
	src/editor/ui/data/lrg-editor-blocks-editor.h \
	src/editor/ui/data/lrg-editor-tileset-editor.h \
	src/editor/ui/data/lrg-editor-sprite-editor.h \
	src/editor/ui/lrg-editor-sequencer-panel.h \
	src/editor/ui/data/lrg-editor-anim-graph-editor.h \
	src/editor/ui/data/lrg-editor-bone-map-editor.h \
	src/editor/ui/data/lrg-editor-skeleton2d-editor.h \
	src/editor/ui/data/lrg-editor-material-editor.h \
	src/editor/ui/data/lrg-editor-post-stack-editor.h \
	src/editor/ui/lrg-editor-sources-panel.h \
	src/editor/ui/lrg-editor-m10-panels.h \
	src/editor/ui/lrg-editor-palette.h \
	src/editor/ui/lrg-editor-preferences.h \
	src/editor/ui/lrg-editor-app.h
SOURCES += \
	src/editor/ui/lrg-editor-app.c \
	src/editor/ui/data/lrg-editor-data-editor.c \
	src/editor/ui/data/lrg-editor-input-map-editor.c \
	src/editor/ui/data/lrg-editor-locale-editor.c \
	src/editor/ui/data/lrg-editor-sound-bank-editor.c \
	src/editor/ui/data/lrg-editor-theme-editor.c \
	src/editor/ui/data/lrg-editor-hud-layout-editor.c \
	src/editor/ui/data/lrg-editor-ui-layout-editor.c \
	src/editor/ui/data/lrg-editor-dialog-tree-editor.c \
	src/editor/ui/data/lrg-editor-dungeon-editor.c \
	src/editor/ui/lrg-editor-window.c \
	src/editor/ui/lrg-editor-legacy-input.c \
	src/editor/ui/lrg-editor-hierarchy-panel.c \
	src/editor/ui/lrg-editor-inspector-panel.c \
	src/editor/ui/lrg-editor-viewport-panel.c \
	src/editor/ui/lrg-editor-viewport-split.c \
	src/editor/ui/lrg-editor-scene-renderer.c \
	src/editor/ui/lrg-editor-gizmo-paint.c \
	src/editor/ui/lrg-editor-assets-panel.c \
	src/editor/ui/lrg-editor-console-panel.c \
	src/editor/ui/lrg-editor-tiles-panel.c \
	src/editor/ui/lrg-editor-timeline-panel.c \
	src/editor/ui/lrg-editor-profiler-panel.c \
	src/editor/ui/lrg-editor-code-panel.c \
	src/editor/ui/lrg-editor-shader-graph-editor.c \
	src/editor/ui/lrg-editor-environment-panel.c \
	src/editor/ui/lrg-editor-bake-panel.c \
	src/editor/ui/lrg-editor-physics-panel.c \
	src/editor/ui/data/lrg-editor-physics-asset-editor.c \
	src/editor/ui/lrg-editor-nav-panel.c \
	src/editor/ui/lrg-editor-ai-debug-panel.c \
	src/editor/ui/lrg-editor-terrain-panel.c \
	src/editor/ui/lrg-editor-voxel-panel.c \
	src/editor/ui/lrg-editor-sculpt-panel.c \
	src/editor/ui/lrg-editor-destruction-panel.c \
	src/editor/ui/lrg-editor-air-panel.c \
	src/editor/ui/lrg-editor-rows.c \
	src/editor/ui/lrg-editor-power-panel.c \
	src/editor/ui/lrg-editor-vehicle-panel.c \
	src/editor/ui/lrg-editor-vehicle-tune.c \
	src/editor/ui/lrg-editor-ground-panel.c \
	src/editor/ui/lrg-editor-life-panel.c \
	src/editor/ui/lrg-editor-fight-view.c \
	src/editor/ui/lrg-editor-materials-panel.c \
	src/editor/ui/lrg-editor-weight-panel.c \
	src/editor/ui/lrg-editor-firearm-panel.c \
	src/editor/ui/lrg-editor-fire-panel.c \
	src/editor/ui/lrg-editor-explosives-panel.c \
	src/editor/ui/lrg-editor-foot-panel.c \
	src/editor/ui/lrg-editor-bench-panel.c \
	src/editor/ui/lrg-editor-hair-panel.c \
	src/editor/ui/lrg-editor-bench-plot.c \
	src/editor/ui/lrg-editor-render-panel.c \
	src/editor/ui/data/lrg-editor-pixel-editor.c \
	src/editor/ui/lrg-editor-mixer-panel.c \
	src/editor/ui/lrg-editor-debug-panel.c \
	src/editor/ui/lrg-editor-frame-debugger.c \
	src/editor/ui/lrg-editor-memory-panel.c \
	src/editor/ui/lrg-editor-network-panel.c \
	src/editor/ui/data/lrg-editor-bt-editor.c \
	src/editor/ui/data/lrg-editor-fsm-editor.c \
	src/editor/ui/data/lrg-editor-particle-editor.c \
	src/editor/ui/data/lrg-editor-weather-editor.c \
	src/editor/ui/data/lrg-editor-water-editor.c \
	src/editor/ui/data/lrg-editor-mixer-editor.c \
	src/editor/ui/data/lrg-editor-foley-editor.c \
	src/editor/ui/data/lrg-editor-song-editor.c \
	src/editor/ui/data/lrg-editor-song-ops.c \
	src/editor/ui/data/lrg-editor-vscript-editor.c \
	src/editor/ui/data/lrg-editor-blocks-editor.c \
	src/editor/ui/data/lrg-editor-tileset-editor.c \
	src/editor/ui/data/lrg-editor-sprite-editor.c \
	src/editor/ui/lrg-editor-sequencer-panel.c \
	src/editor/ui/data/lrg-editor-anim-graph-editor.c \
	src/editor/ui/data/lrg-editor-bone-map-editor.c \
	src/editor/ui/data/lrg-editor-skeleton2d-editor.c \
	src/editor/ui/data/lrg-editor-material-editor.c \
	src/editor/ui/data/lrg-editor-post-stack-editor.c \
	src/editor/ui/lrg-editor-sources-panel.c \
	src/editor/ui/lrg-editor-m10-panels.c \
	src/editor/ui/lrg-editor-palette.c \
	src/editor/ui/lrg-editor-preferences.c \
	src/editor/ui/lrg-editor-app-actions.c \
	src/editor/ui/lrg-editor-dialogs.c \
	src/editor/ui/lrg-editor-play.c \
	src/editor/ui/lrg-editor-thumbnails.c \
	src/editor/ui/lrg-editor-sources.c
endif
endif

# CAD part support (conditional on CAD=1).  Headers are deliberately
# NOT in PUBLIC_HEADERS yet: they reference cad-glib types the GIR
# scan does not know; GIR-ification is a planned follow-up.
ifeq ($(CAD),1)
SOURCES += \
	src/cad/lrg-cad-baker.c \
	src/cad/lrg-cad-manager.c
endif

# MCP server support (conditional on MCP=1)
ifeq ($(MCP),1)
PUBLIC_HEADERS += \
	src/mcp/lrg-mcp.h \
	src/mcp/lrg-mcp-enums.h \
	src/mcp/lrg-mcp-tool-provider.h \
	src/mcp/lrg-mcp-resource-provider.h \
	src/mcp/lrg-mcp-tool-group.h \
	src/mcp/lrg-mcp-resource-group.h \
	src/mcp/lrg-mcp-server.h \
	src/mcp/tools/lrg-mcp-input-tools.h \
	src/mcp/tools/lrg-mcp-screenshot-tools.h \
	src/mcp/tools/lrg-mcp-engine-tools.h \
	src/mcp/tools/lrg-mcp-ecs-tools.h \
	src/mcp/tools/lrg-mcp-save-tools.h \
	src/mcp/tools/lrg-mcp-debug-tools.h \
	src/mcp/tools/lrg-mcp-reel-tools.h \
	src/mcp/resources/lrg-mcp-engine-resources.h \
	src/mcp/resources/lrg-mcp-ecs-resources.h \
	src/mcp/resources/lrg-mcp-screenshot-resources.h
SOURCES += \
	src/mcp/lrg-mcp-enums.c \
	src/mcp/lrg-mcp-tool-provider.c \
	src/mcp/lrg-mcp-resource-provider.c \
	src/mcp/lrg-mcp-tool-group.c \
	src/mcp/lrg-mcp-resource-group.c \
	src/mcp/lrg-mcp-server.c \
	src/mcp/lrg-mcp-inspect.c \
	src/mcp/tools/lrg-mcp-input-tools.c \
	src/mcp/tools/lrg-mcp-screenshot-tools.c \
	src/mcp/tools/lrg-mcp-engine-tools.c \
	src/mcp/tools/lrg-mcp-ecs-tools.c \
	src/mcp/tools/lrg-mcp-save-tools.c \
	src/mcp/tools/lrg-mcp-debug-tools.c \
	src/mcp/tools/lrg-mcp-reel-tools.c \
	src/mcp/resources/lrg-mcp-engine-resources.c \
	src/mcp/resources/lrg-mcp-ecs-resources.c \
	src/mcp/resources/lrg-mcp-screenshot-resources.c
endif

# Object files
ifeq ($(TARGET_PLATFORM),windows)
SOURCES += src/core/lrg-numbers-windows.c
endif

OBJECTS := $(patsubst %.c,$(OBJDIR)/%.o,$(SOURCES))
DEPENDS := $(patsubst %.c,$(OBJDIR)/%.d,$(SOURCES))

# =============================================================================
# Generated Headers (must be built first)
# =============================================================================

GENERATED_HEADERS := src/lrg-version.h src/config.h

.PHONY: generate
generate: $(GENERATED_HEADERS)

# =============================================================================
# Platform Marker (auto-clean on platform switch)
# =============================================================================

PLATFORM_MARKER := $(BUILDDIR)/.platform-marker

.PHONY: platform-check
platform-check:
	@$(MKDIR_P) $(BUILDDIR)
	@if [ -f "$(PLATFORM_MARKER)" ] && \
	   [ "$$(cat $(PLATFORM_MARKER))" != "$(TARGET_PLATFORM)" ]; then \
		echo "Platform changed from $$(cat $(PLATFORM_MARKER)) to $(TARGET_PLATFORM), cleaning..."; \
		$(RMDIR) $(OBJDIR); \
		$(RMDIR) $(LIBOUTDIR); \
	fi
	@echo "$(TARGET_PLATFORM)" > $(PLATFORM_MARKER)

# =============================================================================
# Default Target
# =============================================================================

# Use recursive make to ensure generate completes before lib starts
all: check-deps platform-check deps generate
	@$(MAKE) --no-print-directory _lib
ifeq ($(BUILD_GIR),1)
	@$(MAKE) --no-print-directory gir
endif
ifeq ($(BUILD_TOOLS),1)
ifeq ($(BUILD_SHARED),1)
	@$(MAKE) --no-print-directory lrgldr
	@$(MAKE) --no-print-directory lrgpack
	@$(MAKE) --no-print-directory lrgmaterial
	@$(MAKE) --no-print-directory lrghrtf
ifeq ($(BUILD_EDITOR_UI),1)
	@$(MAKE) --no-print-directory lrgeditor
endif
endif
	@$(MAKE) --no-print-directory lrgrelay
ifeq ($(BUILD_EDITOR),1)
	@$(MAKE) --no-print-directory lrgeditorctl
endif
endif

# Internal target for actual library build (called after generate)
.PHONY: _lib
_lib: lib-static lib-shared

# =============================================================================
# Dependencies (Submodules)
# =============================================================================

.PHONY: deps deps-graylib deps-yamlglib deps-mcp deps-crispy deps-cad-glib deps-ai-glib

deps: deps-graylib deps-yamlglib
ifeq ($(MCP),1)
deps: deps-mcp
endif
ifeq ($(HAS_CRISPY),1)
deps: deps-crispy
endif
# Build the bundled cad-glib only for a standalone CAD=1 build; a cmacs
# build supplies its own CAD_GLIB_DIR and builds the canonical copy.
ifeq ($(CAD),1)
ifeq ($(CAD_GLIB_DIR),$(CAD_GLIB_BUNDLED))
deps: deps-cad-glib
endif
endif

# The bundled ai-glib only for an AI=1 build of the bundled copy.
ifeq ($(AI),1)
ifeq ($(AI_GLIB_DIR),$(AI_GLIB_BUNDLED))
deps: deps-ai-glib
endif
endif

# Pass cross-compilation settings to dependencies
ifeq ($(TARGET_PLATFORM),windows)
    GRAYLIB_LIB := $(GRAYLIB_BUILDDIR)/lib/graylib.dll
    YAMLGLIB_LIB := $(YAMLGLIB_BUILDDIR)/$(DEP_BUILD_TYPE)/yaml-glib-1.0.dll
    # DEBUG reaches yaml-glib, whose archive directory is keyed on it
    DEP_BUILD_FLAGS := WINDOWS=1 $(if $(filter 1,$(DEBUG)),DEBUG=1)
else
    GRAYLIB_LIB := $(GRAYLIB_BUILDDIR)/lib/libgraylib.a
    YAMLGLIB_LIB := $(YAMLGLIB_BUILDDIR)/$(DEP_BUILD_TYPE)/libyaml-glib-1.0.a
    # Forward DEBUG to the bundled deps (graylib/yaml-glib/mcp-glib) so a
    # `make DEBUG=1` libregnum also gets debug-instrumented graylib etc.
    # (they build to build/ regardless, so only the flags change).
    DEP_BUILD_FLAGS := $(if $(filter 1,$(DEBUG)),DEBUG=1) WAYLAND=$(LRG_WAYLAND)
endif

# Crispy and cad-glib place their static archive under build/<debug|release>/
# keyed on DEBUG, so they MUST be built in the same mode as libregnum or the
# link looks for an archive that was never produced. DEP_BUILD_TYPE is "debug"
# for SANITIZE=1 or DEBUG=1 (see config.mk); forward DEBUG accordingly. (This
# is platform-independent and deliberately omits the windows flag -- these are
# host-side backends.)
DEP_DEBUG_FLAG := $(if $(filter debug,$(DEP_BUILD_TYPE)),DEBUG=1)

# Each bundled dependency's make flags.  A cross target sends every one of
# them to its own directory under $(BUILDDIR)/deps (GRAYLIB_BUILDDIR and
# friends, config.mk) and adds whatever its profile needs the dependencies
# to know (LRG_DEP_FLAGS: a toolchain, LRG_GRAYLIB_FLAGS: raylib's platform);
# the native build passes exactly what it always did.
ifeq ($(LRG_IS_CROSS),1)
    # (GIR scans by running the library: never for a cross target)
    GRAYLIB_MAKE_FLAGS := $(DEP_BUILD_FLAGS) $(LRG_DEP_FLAGS) BUILD_GIR=0 BUILDDIR=$(GRAYLIB_BUILDDIR) \
                          RAYLIB_BUILD_DIR=$(RAYLIB_BUILD_DIR) $(LRG_GRAYLIB_FLAGS)
    YAMLGLIB_MAKE_FLAGS := $(DEP_BUILD_FLAGS) $(LRG_DEP_FLAGS) BUILD_GIR=0 BUILDDIR=$(YAMLGLIB_BUILDDIR)
    CRISPY_MAKE_FLAGS := $(DEP_DEBUG_FLAG) $(LRG_DEP_FLAGS) BUILDDIR=$(CRISPY_BUILDDIR)
    MCPGLIB_MAKE_FLAGS := $(DEP_BUILD_FLAGS) $(LRG_DEP_FLAGS) BUILDDIR=$(MCPGLIB_BUILDDIR)
else
    GRAYLIB_MAKE_FLAGS := $(DEP_BUILD_FLAGS)
    YAMLGLIB_MAKE_FLAGS := $(DEP_BUILD_FLAGS)
    CRISPY_MAKE_FLAGS := $(DEP_DEBUG_FLAG)
    MCPGLIB_MAKE_FLAGS := $(DEP_BUILD_FLAGS)
endif

# graylib/yaml-glib/crispy get merged into liblibregnum.a (ADDLIB below),
# so their sub-makes always run and decide incrementality themselves.  An
# existence check alone left stale archives behind when their sources
# changed, which surfaced as undefined references at the final link.
deps-graylib:
	@$(MAKE) -C $(GRAYLIB_DIR) $(GRAYLIB_MAKE_FLAGS)

deps-yamlglib:
	@$(MAKE) -C $(YAMLGLIB_DIR) $(YAMLGLIB_MAKE_FLAGS)

# Crispy: the vendored compiled-C scripting backend (deps/crispy submodule).
# Built standalone here so libregnum is self-contained; its `lib' target
# produces build/$(DEP_BUILD_TYPE)/libcrispy.a (debug when DEBUG=1).
deps-crispy:
	@$(MAKE) -C $(CRISPY_DIR) $(CRISPY_MAKE_FLAGS) lib

# cad-glib: the bundled parametric CAD kernel (deps/cad-glib submodule),
# built standalone so a CAD=1 libregnum is self-contained.  Builds its own
# vendored kernels (manifold, solvespace) via `make deps` then the library.
deps-cad-glib:
	@if [ ! -f "$(CAD_GLIB_DIR)/build/$(DEP_BUILD_TYPE)/libcad-glib-1.0.a" ]; then \
		$(call print_status,"Building cad-glib..."); \
		$(MAKE) -C $(CAD_GLIB_DIR) deps && $(MAKE) -C $(CAD_GLIB_DIR) $(DEP_DEBUG_FLAG); \
	fi

# ai-glib: the decision models' library (deps/ai-glib submodule, AI=1).
# Only its static archive: its own sub-make decides what is stale.
deps-ai-glib:
	@$(MAKE) -C $(AI_GLIB_DIR) $(DEP_DEBUG_FLAG) static

ifeq ($(MCP),1)
ifeq ($(TARGET_PLATFORM),windows)
    MCP_GLIB_LIB := $(MCPGLIB_BUILDDIR)/mcp-glib.dll
else
    MCP_GLIB_LIB := $(MCPGLIB_BUILDDIR)/libmcp-glib.so
endif

deps-mcp:
	@if [ ! -f "$(MCP_GLIB_LIB)" ]; then \
		$(call print_status,"Building mcp-glib ($(TARGET_PLATFORM))..."); \
		$(MAKE) -C $(MCP_GLIB_DIR) $(MCPGLIB_MAKE_FLAGS); \
	fi
endif

deps-clean:
ifeq ($(LRG_IS_CROSS),1)
	$(MAKE) -C $(GRAYLIB_DIR) $(GRAYLIB_MAKE_FLAGS) clean raylib-clean
	$(MAKE) -C $(YAMLGLIB_DIR) $(YAMLGLIB_MAKE_FLAGS) clean
else
	$(MAKE) -C $(GRAYLIB_DIR) clean
	$(MAKE) -C $(YAMLGLIB_DIR) clean
endif
ifeq ($(MCP),1)
	$(MAKE) -C $(MCP_GLIB_DIR) clean
endif

# =============================================================================
# Library Targets
# =============================================================================

# Note: 'lib' target uses recursive make to ensure generate runs first
lib: generate
	@$(MAKE) --no-print-directory _lib

lib-static: $(LIBOUTDIR)/$(LIB_STATIC)

lib-shared: $(LIBOUTDIR)/$(LIB_SHARED)

# Static library (merges graylib, yaml-glib -- and vendored crispy -- on Unix)
# The archives merged below are real prerequisites: a rebuilt graylib/
# yaml-glib/crispy must trigger a re-archive, or the merged copy goes stale.
# $(wildcard) so a not-yet-built archive (created by the `deps' phase, then
# re-evaluated when `lib' re-invokes make for _lib) isn't a hard error.
ifneq ($(TARGET_PLATFORM),windows)
_STATIC_EMBED_DEPS := $(GRAYLIB_STATIC) $(RAYLIB_STATIC) $(YAMLGLIB_STATIC)
ifeq ($(HAS_CRISPY),1)
_STATIC_EMBED_DEPS += $(CRISPY_STATIC)
endif
else
_STATIC_EMBED_DEPS :=
endif
#
# The merge is an ar -M (MRI) script in the subset both GNU ar and FreeBSD's
# ar (elftoolchain) accept: CREATE, one ADDMOD per object, ADDLIB per
# archive, SAVE. (OPEN, and several files on one ADDMOD line, are GNU-only.)
$(LIBOUTDIR)/$(LIB_STATIC): $(OBJECTS) $(wildcard $(_STATIC_EMBED_DEPS)) | $(LIBOUTDIR)
	$(call print_archive,$(LIB_STATIC))
ifneq ($(TARGET_PLATFORM),windows)
	@rm -f $@
	@{ printf 'CREATE %s\n' '$@'; \
	   for o in $(OBJECTS); do printf 'ADDMOD %s\n' "$$o"; done; \
	   for a in $(_STATIC_EMBED_DEPS); do printf 'ADDLIB %s\n' "$$a"; done; \
	   printf 'SAVE\nEND\n'; } | $(AR) -M
else
	@$(AR) rcs $@ $(OBJECTS)
endif
	@$(RANLIB) $@

# Shared library (platform-specific build)
ifeq ($(TARGET_PLATFORM),windows)
$(LIBOUTDIR)/$(LIB_SHARED): $(OBJECTS) | $(LIBOUTDIR)
	$(call print_link,$(LIB_SHARED))
	@$(CC) $(LIB_LDFLAGS) -o $(LIBOUTDIR)/$(LIB_SHARED) $(OBJECTS) $(ALL_LIBS)
	@echo "Built: $(LIB_SHARED) and $(LIB_IMPORT)"
else
# The shared library embeds the same archives as the static library. Rebuilt
# dependencies must trigger a relink even when their public C ABI is unchanged.
$(LIBOUTDIR)/$(LIB_SHARED): $(OBJECTS) $(wildcard $(_STATIC_EMBED_DEPS)) | $(LIBOUTDIR)
	$(call print_link,$(LIB_SHARED))
	@$(CC) $(LIB_LDFLAGS) -o $(LIBOUTDIR)/$(LIB_SHARED_VERSION) $(OBJECTS) $(ALL_LIBS)
	@cd $(LIBOUTDIR) && ln -sf $(LIB_SHARED_VERSION) $(LIB_SHARED_SONAME)
	@cd $(LIBOUTDIR) && ln -sf $(LIB_SHARED_SONAME) $(LIB_SHARED)
endif

# =============================================================================
# Generated Files
# =============================================================================

# Generate version header from template
src/lrg-version.h: src/lrg-version.h.in config.mk
	$(call print_status,"Generating lrg-version.h")
	@$(SED) -e 's/@VERSION_MAJOR@/$(VERSION_MAJOR)/g' \
	        -e 's/@VERSION_MINOR@/$(VERSION_MINOR)/g' \
	        -e 's/@VERSION_MICRO@/$(VERSION_MICRO)/g' \
	        -e 's/@VERSION@/$(VERSION)/g' \
	        -e 's/@API_VERSION@/$(API_VERSION)/g' \
	        $< > $@

# Generate config header from template
src/config.h: src/config.h.in config.mk
	$(call print_status,"Generating config.h")
	@$(SED) -e 's/@VERSION_MAJOR@/$(VERSION_MAJOR)/g' \
	        -e 's/@VERSION_MINOR@/$(VERSION_MINOR)/g' \
	        -e 's/@VERSION_MICRO@/$(VERSION_MICRO)/g' \
	        -e 's/@VERSION@/$(VERSION)/g' \
	        $< > $@

# Generate pkg-config file
# It names the install folders, so it is written again when one of them changes.
PC_DIRS := pc: $(PREFIX) $(EXEC_PREFIX) $(LIBDIR) $(INCLUDEDIR)
PC_STAMP := $(BUILDDIR)/.pc-dirs
ifneq ($(file < $(PC_STAMP)),$(PC_DIRS))
$(PC_STAMP): FORCE
endif
$(PC_STAMP): | $(BUILDDIR)
	@printf '%s\n' '$(PC_DIRS)' > $@
$(BUILDDIR)/$(PC_FILE): libregnum.pc.in config.mk $(PC_STAMP) | $(BUILDDIR)
	$(call print_status,"Generating pkg-config file")
	@$(SED) -e 's|@PREFIX@|$(PREFIX)|g' \
	        -e 's|@EXEC_PREFIX@|$(EXEC_PREFIX)|g' \
	        -e 's|@LIBDIR@|$(LIBDIR)|g' \
	        -e 's|@INCLUDEDIR@|$(INCLUDEDIR)|g' \
	        -e 's|@VERSION@|$(VERSION)|g' \
	        -e 's|@API_VERSION@|$(API_VERSION)|g' \
	        -e 's|@FRIBIDI_PC@|$(if $(filter 1,$(HAS_FRIBIDI)),fribidi,)|g' \
	        -e 's|@HARFBUZZ_PC@|$(if $(filter 1,$(HAS_HARFBUZZ)),harfbuzz,)|g' \
	        $< > $@

# =============================================================================
# GObject Introspection
# =============================================================================

gir: $(GIROUTDIR)/$(GIR_NAME) $(GIROUTDIR)/$(TYPELIB_NAME) $(GIROUTDIR)/Graylib-1.typelib

# Libregnum-1.typelib hard-depends on Graylib-1.typelib.  Keeping a copy next
# to it makes the build tree's gir/ directory self-contained, so a runtime
# (for example the Gjs host bridge) that finds one finds both.
$(GIROUTDIR)/Graylib-1.typelib: $(GRAYLIB_DIR)/build/gir/Graylib-1.typelib | $(GIROUTDIR)
	@cp $< $@

# MCP=1 exposes Mcp-typed API (LrgMcpToolProvider, LrgMcpResourceProvider,
# LrgMcpResourceGroup take and return McpTool / McpResource /
# McpResourceContents), so the scan must know the Mcp namespace.  mcp-glib
# builds its own Mcp-1.0.gir (--warn-error clean); the libregnum scan
# includes it uninstalled, and like Graylib-1.typelib a copy of
# Mcp-1.0.typelib sits next to Libregnum-1.typelib so the build tree's gir/
# directory stays self-contained.
ifeq ($(MCP),1)
MCP_GIR_FILE := $(MCPGLIB_BUILDDIR)/Mcp-1.0.gir
MCP_TYPELIB_FILE := $(MCPGLIB_BUILDDIR)/Mcp-1.0.typelib
MCP_GIR_LIB_PATH := --library-path=$(MCPGLIB_BUILDDIR) \
	--include-uninstalled=$(MCP_GIR_FILE)
MCP_GIR_DEPS := $(MCP_GIR_FILE)

gir: $(GIROUTDIR)/Mcp-1.0.typelib

# mcp-glib's own sub-make decides what is stale; the GIR and typelib come
# out of one recipe there.
$(MCP_GIR_FILE) $(MCP_TYPELIB_FILE) &: $(MCPGLIB_BUILDDIR)/libmcp-glib-1.0.so
	@$(MAKE) --no-print-directory -C $(MCP_GLIB_DIR) $(MCPGLIB_MAKE_FLAGS) gir

$(GIROUTDIR)/Mcp-1.0.typelib: $(MCP_TYPELIB_FILE) | $(GIROUTDIR)
	@cp $< $@
else
MCP_GIR_LIB_PATH :=
MCP_GIR_DEPS :=
endif

# Exclude the internal GI scripting BRIDGES from the introspection scan.
# lrg-scripting-{gi,pygobject,gjs}.{h,c} #include <girepository.h>, which would
# make the Libregnum typelib depend on GIRepository-2.0 -- a namespace gjs /
# PyGObject cannot resolve across the girepository->GLib transition, which breaks
# `import Libregnum` from scripts.  These bridge classes (LrgScriptingGI /
# PyGObject / Gjs) are internal plumbing for the python/gjs backends; script
# authors use the editor types + the LrgScripting base / manager / component +
# the LrgScriptLanguage enum, all of which remain introspectable.
GIR_EXCLUDE := \
	$(LRG_LEVEL_COMPAT_HEADERS) \
	src/audio/lrg-midi-synth-vendor.c \
	src/audio/lrg-sofa-vendor.c \
	src/scripting/lrg-scripting-gi.h \
	src/scripting/lrg-scripting-gi.c \
	src/scripting/lrg-scripting-gi-private.h \
	src/scripting/lrg-scripting-pygobject.h \
	src/scripting/lrg-scripting-pygobject.c \
	src/scripting/lrg-scripting-gjs.h \
	src/scripting/lrg-scripting-gjs.c
GIR_HEADERS := $(filter-out $(GIR_EXCLUDE),$(PUBLIC_HEADERS))
GIR_SOURCES := $(filter-out $(GIR_EXCLUDE),$(SOURCES))

$(GIROUTDIR)/$(GIR_NAME): $(LIBOUTDIR)/$(LIB_SHARED) $(PUBLIC_HEADERS) $(SOURCES) $(MCP_GIR_DEPS) | $(GIROUTDIR)
	$(call print_gir,$(GIR_NAME))
	@$(GIR_SCANNER) $(GIR_SCANNER_FLAGS) \
		--library=$(LIB_NAME) \
		--library-path=$(LIBOUTDIR) \
		$(MCP_GIR_LIB_PATH) \
		--output=$@ \
		$(GIR_HEADERS) $(GIR_SOURCES)

$(GIROUTDIR)/$(TYPELIB_NAME): $(GIROUTDIR)/$(GIR_NAME)
	$(call print_gir,$(TYPELIB_NAME))
	@$(GIR_COMPILER) $(GIR_COMPILER_FLAGS) \
		--output=$@ $<

# =============================================================================
# Tests
# =============================================================================

# A cross target runs its tests through its profile's LRG_EXEC_WRAPPER
# (Wine for windows-amd64, qemu for linux-arm64) in its build container;
# Android has no runner (tests/Makefile, docs/cross-compile.org)
test tests check: lib
ifeq ($(TARGET_PLATFORM),android)
	$(call print_warning,"Android test binaries cannot run in the build container.")
	$(call print_info,"Use make ANDROID=1 test-apk test-shaders, and a device for the game.")
else ifeq ($(BUILD_TESTS),1)
	$(call print_status,"Building and running tests...")
	@$(MAKE) -C tests run
else
	$(call print_warning,"Tests disabled (BUILD_TESTS=0)")
endif

# =============================================================================
# Android APK (docs/platforms/android.org, "The APK")
# =============================================================================
#
#   make ANDROID=1 apk APK_GAME=examples/game-chocolate-chip-clicker.c
#   make ANDROID=1 apk-install apk-run APK_GAME=...   (host: adb + a device)
#   make keystore                                     (host: a release key)
#   make ANDROID=1 apk-push APK_GAME=... PUSH_FILES=...  (host: data to the device)
#
# One shared object per game, libmain.so: the game's source, the static
# liblibregnum.a (graylib and raylib, with its NativeActivity glue, inside)
# and the static GLib stack.  build-aux/android/mkapk.sh packages it with
# APK_ASSETS (one or more directories, extracted on the device by
# lrg_platform_prepare()), refusing any asset that matches APK_FORBID_GLOBS.
#
# Release signing ("Signing a release" in docs/platforms/android.org):
# APK_KEYSTORE names the keystore (container.mk mounts it read-only),
# APK_KEY_ALIAS its key; the passwords are read from the environment
# variables APK_KEYSTORE_PASSWORD and APK_KEY_PASSWORD (the latter
# defaulting to the former), forwarded into the container by name and
# handed to apksigner by name: no command line ever holds them.  Never
# put them on make's command line.

APK_GAME ?=
APK_NAME ?= $(basename $(notdir $(APK_GAME)))
APK_ASSETS ?=
APK_FORBID_GLOBS ?=
# Android permissions the game needs (mkapk.sh --permission; INTERNET for
# any socket, loopback included)
APK_PERMISSIONS ?=
APK_KEYSTORE ?=
APK_KEY_ALIAS ?=
APK_PACKAGE ?= org.libregnum.$(subst -,_,$(APK_NAME))
APK_LABEL ?= $(APK_NAME)
APK_VERSION_CODE ?= 1
APK_VERSION_NAME ?= $(VERSION)
APK_ORIENTATION ?= landscape
APK_DIR := $(BUILDDIR)/apk
APK_FILE := $(APK_DIR)/$(APK_NAME).apk
APK_LIB := $(APK_DIR)/$(APK_NAME)/libmain.so

# A game compiles like an example (examples/Makefile)
APK_CFLAGS := $(BASE_CFLAGS) $(OPT_CFLAGS) $(PIC_CFLAGS) \
              -I$(CURDIR)/src -isystem $(GRAYLIB_DIR)/src -isystem $(GRAYLIB_DIR)/deps/raylib/src \
              -isystem $(YAMLGLIB_DIR)/src $(subst -I,-isystem ,$(DEP_CFLAGS)) $(LRG_TARGET_CFLAGS)

# The android-arm64 profile's LRG_APK_LDFLAGS (shared with projects that
# link their own libmain.so)
APK_LDFLAGS := $(LRG_APK_LDFLAGS)

.PHONY: apk apk-install apk-run apk-check-game
apk-check-game:
	@if [ -z "$(APK_GAME)" ]; then \
		echo "Set APK_GAME=<game.c>, e.g. make ANDROID=1 apk APK_GAME=examples/game-chocolate-chip-clicker.c" >&2; \
		exit 1; \
	fi

apk: apk-check-game
ifneq ($(TARGET_PLATFORM),android)
	@echo "make apk builds an Android APK: add ANDROID=1" >&2; exit 1
else
	@$(MAKE) --no-print-directory all
	$(call print_link,$(APK_NAME)/libmain.so)
	@$(MKDIR_P) $(dir $(APK_LIB))
	@$(CC) $(APK_CFLAGS) $(APK_LDFLAGS) -o $(APK_LIB) $(APK_GAME) \
		$(LIBOUTDIR)/$(LIB_STATIC) $(DEP_LIBS) $(PLATFORM_LIBS)
	@bash $(LRG_MKAPK) --lib $(APK_LIB) --out $(APK_FILE) \
		$(foreach a,$(APK_ASSETS),--assets $(a)) \
		$(foreach g,$(APK_FORBID_GLOBS),--forbid '$(g)') \
		$(foreach p,$(APK_PERMISSIONS),--permission $(p)) \
		$(if $(APK_KEYSTORE),--keystore $(APK_KEYSTORE) --ks-pass-env APK_KEYSTORE_PASSWORD) \
		$(if $(APK_KEYSTORE),$(if $(APK_KEY_PASSWORD),--key-pass-env APK_KEY_PASSWORD)) \
		$(if $(APK_KEY_ALIAS),--ks-key-alias $(APK_KEY_ALIAS)) \
		--package $(APK_PACKAGE) --label "$(APK_LABEL)" \
		--version-code $(APK_VERSION_CODE) --version-name $(APK_VERSION_NAME) \
		--orientation $(APK_ORIENTATION) --min-sdk $(ANDROID_MIN_API)
endif

# A release keystore, on the host (keytool from a JDK: Fedora
# java-21-openjdk-headless or newer).  keytool asks for the password (and
# the certificate's name unless KEYSTORE_DNAME is set); it is never on a
# command line.  An existing file is never overwritten.
KEYSTORE_OUT ?= $(HOME)/.local/share/libregnum-android/release.jks
KEYSTORE_ALIAS ?= release
KEYSTORE_DNAME ?=

.PHONY: keystore
keystore:
	@command -v keytool > /dev/null || { echo "keytool not found (a JDK, Fedora: java-21-openjdk-headless)" >&2; exit 1; }
	@if [ -e '$(KEYSTORE_OUT)' ]; then \
		echo "$(KEYSTORE_OUT) exists; not overwriting it (set KEYSTORE_OUT= for another file)" >&2; exit 1; \
	fi
	@mkdir -p -m 700 '$(dir $(KEYSTORE_OUT))'
	@umask 077 && keytool -genkeypair -keystore '$(KEYSTORE_OUT)' -storetype PKCS12 \
		-alias '$(KEYSTORE_ALIAS)' -keyalg RSA -keysize 4096 -validity 10000 \
		$(if $(KEYSTORE_DNAME),-dname '$(KEYSTORE_DNAME)')
	@echo "Release keystore: $(KEYSTORE_OUT) (alias $(KEYSTORE_ALIAS)); back it up, never commit it."
	@echo "Sign with: APK_KEYSTORE_PASSWORD=... make ANDROID=1 apk APK_KEYSTORE=$(KEYSTORE_OUT) APK_KEY_ALIAS=$(KEYSTORE_ALIAS)"

# Files into the app's external files directory on the device (what
# Android's getExternalFilesDir() returns; the app reads it without a
# permission), on the host with adb: PUSH_FILES (files or directories)
# into PUSH_DEST below it
PUSH_FILES ?=
PUSH_DEST ?=
APK_DEVICE_FILES = /sdcard/Android/data/$(APK_PACKAGE)/files$(if $(PUSH_DEST),/$(PUSH_DEST))

.PHONY: apk-push
apk-push:
	@command -v adb > /dev/null || { echo "adb not found (Fedora: android-tools)" >&2; exit 1; }
	@case '$(APK_PACKAGE)' in *.) echo "Set APK_GAME=<game.c> or APK_PACKAGE=<id>" >&2; exit 1 ;; esac
	@if [ -z '$(strip $(PUSH_FILES))' ]; then echo "Set PUSH_FILES=<files or directories>" >&2; exit 1; fi
	adb shell mkdir -p '$(APK_DEVICE_FILES)'
	adb push $(PUSH_FILES) '$(APK_DEVICE_FILES)/'

# On the host, with a device connected (adb from Fedora's android-tools)
apk-install: apk-check-game
	@command -v adb > /dev/null || { echo "adb not found (Fedora: android-tools)" >&2; exit 1; }
	@test -f $(APK_FILE) || { echo "no $(APK_FILE): run make ANDROID=1 apk APK_GAME=$(APK_GAME) first" >&2; exit 1; }
	adb install -r $(APK_FILE)

apk-run: apk-check-game
	@command -v adb > /dev/null || { echo "adb not found (Fedora: android-tools)" >&2; exit 1; }
	adb shell am start -n $(APK_PACKAGE)/android.app.NativeActivity

# The game on a real device or emulator, from the host (adb): installs,
# starts, checks it keeps running, logs no GLib warning and draws something
# (tests/test-apk-device.sh).  Skips with the reason when adb sees nothing.
.PHONY: test-device
test-device: apk-check-game
	@bash tests/test-apk-device.sh --apk $(APK_FILE) --package $(APK_PACKAGE)

# The same test on an Android emulator, from the host: downloads the pinned
# emulator and system image (build-aux/android/emulator/versions.sh) into
# EMULATOR_CACHE, boots it in a container with /dev/kvm and runs
# tests/test-apk-device.sh; the screenshot lands next to the APK
# (<name>-emulator.png).  The APK is built first, in the android-arm64
# build container (a sub-make, as test-cross does).
EMULATOR_CACHE ?= build/android-emulator
.PHONY: test-emulator
test-emulator: apk-check-game
	@$(MAKE) --no-print-directory apk
	@bash build-aux/android/emulator-test.sh --apk $(APK_FILE) --package $(APK_PACKAGE) \
		--cache $(EMULATOR_CACHE)

# The APK's structure (in the android-arm64 container: aapt2, zipalign,
# apksigner, llvm-readelf)
.PHONY: test-apk
test-apk: apk
	@bash tests/test-apk-layout.sh --apk $(APK_FILE) --package $(APK_PACKAGE) \
		--min-sdk $(ANDROID_MIN_API) $(foreach a,$(APK_ASSETS),--assets $(a))

# build-aux/android/mkapk.sh's asset roots, forbidden files and signing,
# with stub build tools (any host) and, in the android-arm64 container
# (make ANDROID=1 test-mkapk), with the real ones
.PHONY: test-mkapk
test-mkapk:
	@bash tests/test-mkapk.sh

# Cross-target checks (docs/cross-compile.org, "Testing cross builds").
#
# test-cross-artifacts runs in the target's container after a build and
# checks what its tests cannot see: architecture, 16 KB alignment, DLL
# exports and imports (tests/test-cross-artifacts.sh).
#
# test-cross-<target> is the whole gate for one target, run from the host:
# build, unit tests (qemu / Wine), examples and artifacts; for Android, which
# has no test runner off a device, the libraries, the shaders and an APK.
# test-cross runs all three, one after another.  Each step is its own make
# so `all' and `test' never build the library twice at once.
TEST_CROSS_APK_GAME ?= examples/game-chocolate-chip-clicker.c

.PHONY: test-cross-artifacts test-cross test-cross-arm64 test-cross-windows test-cross-android
test-cross-artifacts:
ifeq ($(LRG_IS_CROSS),1)
	@bash tests/test-cross-artifacts.sh --target $(LRG_TARGET) --builddir $(BUILDDIR) \
		$(if $(LRG_READELF),--readelf $(LRG_READELF)) $(if $(LRG_OBJDUMP),--objdump $(LRG_OBJDUMP)) \
		$(if $(LRG_MINGW_BIN),--dll-path $(LRG_MINGW_BIN))
else
	$(error test-cross-artifacts checks a cross build: add WINDOWS=1, ARM64=1 or ANDROID=1)
endif

test-cross-arm64:
	$(MAKE) ARM64=1 all
	$(MAKE) ARM64=1 test
	$(MAKE) ARM64=1 examples
	$(MAKE) ARM64=1 test-cross-artifacts

test-cross-windows:
	$(MAKE) WINDOWS=1 all
	$(MAKE) WINDOWS=1 test
	$(MAKE) WINDOWS=1 examples
	$(MAKE) WINDOWS=1 test-cross-artifacts

test-cross-android:
	$(MAKE) ANDROID=1 all
	$(MAKE) ANDROID=1 test-cross-artifacts
	$(MAKE) ANDROID=1 test-shaders
	$(MAKE) ANDROID=1 test-apk APK_GAME=$(TEST_CROSS_APK_GAME)
	$(MAKE) ANDROID=1 test-mkapk

test-cross:
	$(MAKE) test-cross-arm64
	$(MAKE) test-cross-windows
	$(MAKE) test-cross-android

# Native no-regression gate: `make -Bn` for all, tests and examples must print
# the same commands as BASE (default: the merge-base with master).  Needs a
# native `make all` first.  See docs/cross-compile.org, "Testing cross builds".
.PHONY: test-native-unchanged
test-native-unchanged:
	@bash tests/test-native-unchanged.sh $(if $(BASE),--base $(BASE)) $(if $(filter 1,$(EXCLUDE_ADDED)),--exclude-added)

# Record the base's native commands as the stored baseline
# (tests/golden/native-make-n/, with this host's signature); review and
# commit the diff.  The test compares against it on a matching host only.
.PHONY: update-native-golden
update-native-golden:
	@bash tests/test-native-unchanged.sh --update-golden --exclude-added $(if $(BASE),--base $(BASE))

# Every built-in shader compiled by glslangValidator as GLSL 3.30 (desktop)
# and GLSL ES 3.00 (Android's header, LRG_GLSL_ES), from the preprocessed
# sources with the library's own flags.  Needs glslangValidator (Fedora:
# glslang); the android-arm64 build container has it: make ANDROID=1
# test-shaders.  docs/guides/rendering-pipeline.org, "ES compatibility".
.PHONY: test-shaders
test-shaders: generate
	@CC="$(CC)" LRG_SHADER_CFLAGS="$(LIB_CFLAGS)" bash tests/test-shader-glsl.sh

# The numbers of the air and of liquids against formulas and papers, in a table.
# physics-write puts it into docs/modules/air/physics.org, physics-check says
# what is stale there.
.PHONY: physics physics-write physics-check
physics physics-write physics-check: lib
	@$(MAKE) --no-print-directory -C tests $@

# Every build-system test: target resolution, directories, clean goals,
# container dispatch, ShellCheck, plus the native no-regression gate above
.PHONY: test-build-system
test-build-system:
	@$(MAKE) --no-print-directory -C tests check-build-system
	@$(MAKE) --no-print-directory test-native-unchanged EXCLUDE_ADDED=1

# A real install into a scratch prefix: a program elsewhere finds the engine's
# files.  Links the library for that prefix and again for its own, so it is
# not part of `make test'.
.PHONY: test-install
test-install: all
	@MAKE="$(MAKE)" bash tests/test-install.sh --cc "$(CC)" --cflags '$(LRGLDR_CFLAGS)'

# Explicit binding check: requires python3-gobject and the generated typelib.
GI_PYTHON ?= /usr/bin/python3
.PHONY: test-followups-gi
test-followups-gi: lib
	@$(MAKE) --no-print-directory gir
	@GI_TYPELIB_PATH="$(GIROUTDIR):$(GRAYLIB_DIR)/build/gir:$$GI_TYPELIB_PATH" \
	 LD_LIBRARY_PATH="$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
	 $(GI_PYTHON) tests/test-engine-followups-gi.py

.PHONY: test-mmo-content
test-mmo-content: lib
	@$(MAKE) --no-print-directory gir
	@GI_TYPELIB_PATH="$(GIROUTDIR):$(GRAYLIB_DIR)/build/gir:$$GI_TYPELIB_PATH" \
	 LD_LIBRARY_PATH="$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
	 $(GI_PYTHON) tests/test-mmo-content.py

.PHONY: test-mmo-gi
test-mmo-gi: lib
	@$(MAKE) --no-print-directory gir
	@GI_TYPELIB_PATH="$(GIROUTDIR):$(GRAYLIB_DIR)/build/gir:$$GI_TYPELIB_PATH" \
	 LD_LIBRARY_PATH="$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
	 $(GI_PYTHON) tests/test-mmo-gi.py

# Builds the library with every optional dependency left out (libsoup,
# libpq: SOUP=0 LIBPQ=0) into build/minimal and runs the suites that cover
# what those switches change: test-optional-features checks each stub's
# documented error, test-analytics and test-mmo that the rest still works.
# The Android target always builds this way; this keeps the stubs tested
# on the host (docs/building.org, "Optional features").
.PHONY: test-minimal-features
test-minimal-features:
ifeq ($(LRG_IS_CROSS),1)
	$(error test-minimal-features is native-only)
else ifeq ($(BUILD_TESTS),1)
	$(call print_status,"Building the library without optional dependencies (build/minimal)...")
	$(MAKE) MINIMAL_FEATURES=1 deps
	$(MAKE) MINIMAL_FEATURES=1 lib
	@$(MAKE) -C tests MINIMAL_FEATURES=1 run-minimal-features
else
	$(call print_warning,"Tests disabled (BUILD_TESTS=0)")
endif

# Run the test suite under AddressSanitizer + UndefinedBehaviorSanitizer.
# Builds into an isolated build/sanitize/ directory (SANITIZE=1 implies
# DEBUG=1, ASAN=1, UBSAN=1), so a normal build/test run is unaffected and no
# prior `make clean` is required.
test-sanitize:
ifeq ($(TARGET_PLATFORM),windows)
	$(call print_warning,"Sanitized tests are not supported for Windows cross-compile.")
else ifeq ($(BUILD_TESTS),1)
	$(call print_status,"Building sanitized library (ASan+UBSan)...")
	$(MAKE) SANITIZE=1 deps
	$(MAKE) SANITIZE=1 lib
ifeq ($(BUILD_GIR),1)
	@# the Gjs suites need Libregnum-1.typelib; g-ir-scanner cannot run
	@# its dumper against the ASan library, and a typelib does not depend
	@# on build flags, so the plain release one is used (LRG_TYPELIB_PATH)
	$(MAKE) gir
endif
	$(call print_status,"Running tests under ASan+UBSan...")
	@$(MAKE) -C tests SANITIZE=1 run-sanitize
else
	$(call print_warning,"Tests disabled (BUILD_TESTS=0)")
endif

# Run the test suite under valgrind. Builds a plain (non-instrumented) DEBUG=1
# build, since ASan-instrumented binaries conflict with valgrind. The
# test-scripting* binaries are excluded (see tests/Makefile VALGRIND_BINARIES).
test-valgrind:
ifeq ($(TARGET_PLATFORM),windows)
	$(call print_warning,"Valgrind is not supported for Windows cross-compile.")
else ifeq ($(BUILD_TESTS),1)
	$(call print_status,"Building debug library for valgrind...")
	$(MAKE) DEBUG=1 deps
	$(MAKE) DEBUG=1 lib
ifeq ($(BUILD_GIR),1)
	@# the Gjs suites load Libregnum-1.typelib from beside the library
	$(MAKE) DEBUG=1 gir
endif
	$(call print_status,"Running tests under valgrind...")
	@$(MAKE) -C tests DEBUG=1 run-valgrind
else
	$(call print_warning,"Tests disabled (BUILD_TESTS=0)")
endif

# =============================================================================
# Examples
# =============================================================================

examples: lib
ifeq ($(BUILD_EXAMPLES),1)
	$(call print_status,"Building examples...")
	@$(MAKE) -C examples
else
	$(call print_warning,"Examples disabled (BUILD_EXAMPLES=0)")
endif

# Builds the examples and runs most of them at a small size into temp dirs,
# checking what they write (tests/test-examples-smoke.sh; DISPLAY and
# WAYLAND_DISPLAY are unset, windows open on a private X server).
.PHONY: test-examples
test-examples: examples
	$(call print_status,"Running example smoke tests...")
	@tests/test-examples-smoke.sh examples/$(BUILDDIR)/examples

# =============================================================================
# lrgldr (generic game-module loader/runner)
# =============================================================================

LRGLDR_BIN := $(BUILDDIR)/lrgldr$(EXE_EXT)

LRGLDR_CFLAGS := $(BASE_CFLAGS) $(OPT_CFLAGS) -I src
LRGLDR_CFLAGS += -isystem $(GRAYLIB_DIR)/src
LRGLDR_CFLAGS += -isystem $(GRAYLIB_DIR)/deps/raylib/src
LRGLDR_CFLAGS += -isystem $(YAMLGLIB_DIR)/src
# DEP_CFLAGS carries the optional-dependency include paths (libdex, json-glib,
# etc.) that <libregnum.h> pulls in when those backends are enabled.
LRGLDR_CFLAGS += $(DEP_CFLAGS)

# Link the loader against the SHARED libregnum so it and any module it loads
# share one copy of the engine singleton, the GType registry, and raylib's
# globals. --export-dynamic puts libregnum's symbols in the dynamic table so a
# host-agnostic module (which does not link libregnum itself) resolves them here.
LRGLDR_LIBS := -L$(LIBOUTDIR) -l$(LIB_NAME)
ifneq ($(TARGET_PLATFORM),windows)
# (ELF only: a Windows .exe finds its DLLs next to it, and exports nothing)
LRGLDR_LIBS += -Wl,--export-dynamic
LRGLDR_LIBS += -Wl,-rpath,'$$ORIGIN/lib' -Wl,-rpath,'$$ORIGIN/../lib'
endif
LRGLDR_LIBS += $(GLIB_LIBS) $(PLATFORM_LIBS)
ifneq ($(TSAN_LIBDIR),)
# where libtsan is when the system has none
LRGLDR_LIBS += $(SANITIZER_LIBS)
endif

.PHONY: lrgldr
lrgldr: lib-shared $(LRGLDR_BIN)

$(LRGLDR_BIN): src/launcher/lrgldr.c $(LIBOUTDIR)/$(LIB_SHARED)
	$(call print_link,lrgldr)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(LRGLDR_CFLAGS) -o $@ $< $(LRGLDR_LIBS)

# lrgpack: project packer. Same shared-library linkage as lrgldr.
LRGPACK_BIN := $(BUILDDIR)/lrgpack$(EXE_EXT)

.PHONY: lrgpack
lrgpack: lib-shared $(LRGPACK_BIN)

$(LRGPACK_BIN): src/launcher/lrgpack.c $(LIBOUTDIR)/$(LIB_SHARED)
	$(call print_link,lrgpack)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(LRGLDR_CFLAGS) -o $@ $< $(LRGLDR_LIBS)

# lrgmaterial: tests and reports of material files. Same linkage as lrgldr.
LRGMATERIAL_BIN := $(BUILDDIR)/lrgmaterial$(EXE_EXT)

.PHONY: lrgmaterial
lrgmaterial: lib-shared $(LRGMATERIAL_BIN)

$(LRGMATERIAL_BIN): src/launcher/lrgmaterial.c $(LIBOUTDIR)/$(LIB_SHARED)
	$(call print_link,lrgmaterial)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(LRGLDR_CFLAGS) -o $@ $< $(LRGLDR_LIBS)

# lrghrtf: converts, checks and shows measured heads. Same linkage as lrgldr,
# and it draws: on Windows graylib is a DLL of its own.
LRGHRTF_BIN := $(BUILDDIR)/lrghrtf$(EXE_EXT)
LRGHRTF_LIBS := $(LRGLDR_LIBS)
ifeq ($(TARGET_PLATFORM),windows)
LRGHRTF_LIBS += -L$(GRAYLIB_BUILDDIR)/lib -lgraylib
endif

.PHONY: lrghrtf
lrghrtf: lib-shared $(LRGHRTF_BIN)

$(LRGHRTF_BIN): src/launcher/lrghrtf.c $(LIBOUTDIR)/$(LIB_SHARED)
	$(call print_link,lrghrtf)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(LRGLDR_CFLAGS) -o $@ $< $(LRGHRTF_LIBS)

# lrgrelay: where the players of a match meet. A server program: it is linked
# with the few objects it needs and not with the engine, so that a container
# of it holds GLib, libyaml and OpenSSL and no graphics. `make lrgrelay` builds
# it alone, without raylib.
LRGRELAY_BIN := $(BUILDDIR)/lrgrelay$(EXE_EXT)
LRGRELAY_OBJECTS := $(patsubst %,$(OBJDIR)/src/net/%.o,lrg-datagram-socket lrg-secure-link lrg-relay-ticket lrg-relay-server)

.PHONY: lrgrelay
lrgrelay: generate
	@$(MAKE) --no-print-directory $(YAMLGLIB_STATIC) $(LRGRELAY_BIN)

$(LRGRELAY_BIN): src/launcher/lrgrelay.c $(LRGRELAY_OBJECTS) $(YAMLGLIB_STATIC)
	$(call print_link,lrgrelay)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(LRGLDR_CFLAGS) -o $@ $< $(LRGRELAY_OBJECTS) $(YAMLGLIB_STATIC) $(GLIB_LIBS) $(JSON_LIBS) $(YAML_LIBS) $(OPENSSL_LIBS) $(LRGRELAY_LIBS)

# =============================================================================
# lrgeditor (the level / scene / world editor application)
# =============================================================================

LRG_EDITOR_BIN := $(BUILDDIR)/lrgeditor$(EXE_EXT)

# Same linkage as lrgldr: the shared library, so game modules and the
# editor share one engine, type registry and raylib state.
.PHONY: lrgeditor
lrgeditor: lib-shared $(LRG_EDITOR_BIN)

# MCP (Model Context Protocol) for the editor: `lrgeditorctl mcp` and
# `lrgeditor --mcp`, on the bundled mcp-glib. On by default when its
# Linux dependencies (libsoup-3.0, libdex-1) are installed; EDITOR_MCP=0
# builds both programs without it.
EDITOR_MCP ?= $(shell $(PKG_CONFIG) --exists libsoup-3.0 libdex-1 2>/dev/null && echo 1 || echo 0)
EDITOR_MCP_DIR := $(PROJECT_ROOT)/deps/mcp-glib
EDITOR_MCP_STATIC := $(MCPGLIB_BUILDDIR)/libmcp-glib-1.0.a
EDITOR_MCP_SOURCES := src/editorctl/lrgeditorctl-mcp.c src/editorctl/lrgeditorctl-client.c

ifeq ($(EDITOR_MCP),1)
EDITOR_MCP_CFLAGS := -I$(EDITOR_MCP_DIR)/src -Isrc/editorctl \
	$(shell $(PKG_CONFIG) --cflags libsoup-3.0 libdex-1 gio-unix-2.0)
EDITOR_MCP_LIBS := $(EDITOR_MCP_STATIC) $(shell $(PKG_CONFIG) --libs libsoup-3.0 libdex-1 gio-unix-2.0 json-glib-1.0)
EDITOR_MCP_DEP := $(EDITOR_MCP_STATIC)
else
EDITOR_MCP_CFLAGS :=
EDITOR_MCP_LIBS :=
EDITOR_MCP_DEP :=
endif

$(EDITOR_MCP_STATIC):
	$(call print_status,"Building mcp-glib for the editor...")
	@$(MAKE) -C $(EDITOR_MCP_DIR) $(MCPGLIB_MAKE_FLAGS)

ifeq ($(EDITOR_MCP),1)
$(LRG_EDITOR_BIN): src/launcher/lrgeditor.c $(EDITOR_MCP_SOURCES) $(LIBOUTDIR)/$(LIB_SHARED) $(EDITOR_MCP_DEP)
	$(call print_link,lrgeditor)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(LRGLDR_CFLAGS) $(EDITOR_MCP_CFLAGS) -DLRG_EDITOR_HAVE_MCP=1 \
		-DLRG_EDITORCTL_VERSION=\"$(VERSION)\" -o $@ \
		src/launcher/lrgeditor.c $(EDITOR_MCP_SOURCES) $(EDITOR_MCP_LIBS) $(LRGLDR_LIBS)
else
$(LRG_EDITOR_BIN): src/launcher/lrgeditor.c $(LIBOUTDIR)/$(LIB_SHARED)
	$(call print_link,lrgeditor)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(LRGLDR_CFLAGS) -o $@ $< $(LRGLDR_LIBS)
endif

# =============================================================================
# lrgeditorctl (kubectl-like control of running editors; MCP bridge)
# =============================================================================
#
# Standalone: GLib, GIO, json-glib and the bundled yaml-glib, no engine or
# GL, so it starts instantly and runs anywhere a session socket is reachable.

LRGEDITORCTL_BIN := $(BUILDDIR)/lrgeditorctl$(EXE_EXT)
LRGEDITORCTL_SOURCES := \
	src/editorctl/lrgeditorctl.c \
	src/editorctl/lrgeditorctl-client.c \
	src/editorctl/lrgeditorctl-format.c
LRGEDITORCTL_HEADERS := \
	src/editorctl/lrgeditorctl-client.h \
	src/editorctl/lrgeditorctl-format.h \
	src/editorctl/lrgeditorctl-mcp.h

LRGEDITORCTL_CFLAGS := $(BASE_CFLAGS) $(OPT_CFLAGS) -Isrc/editorctl
LRGEDITORCTL_CFLAGS += $(GLIB_CFLAGS) $(JSON_CFLAGS) $(if $(LRG_GIO_UNIX_PKG),$(shell $(PKG_CONFIG) --cflags gio-unix-2.0))
LRGEDITORCTL_CFLAGS += -isystem $(YAMLGLIB_DIR)/src $(YAML_CFLAGS)
LRGEDITORCTL_CFLAGS += -DLRG_EDITORCTL_VERSION=\"$(VERSION)\"
# -lm last: the static mcp-glib calls isfinite(), which glibc expands inline
# but FreeBSD resolves to __isfinite in libm.
LRGEDITORCTL_LIBS := $(YAMLGLIB_STATIC) $(YAML_LIBS) $(JSON_LIBS) $(GLIB_LIBS) -lm

ifeq ($(EDITOR_MCP),1)
LRGEDITORCTL_SOURCES += src/editorctl/lrgeditorctl-mcp.c
LRGEDITORCTL_CFLAGS += $(EDITOR_MCP_CFLAGS) -DLRG_EDITORCTL_HAVE_MCP=1
LRGEDITORCTL_LIBS := $(EDITOR_MCP_LIBS) $(LRGEDITORCTL_LIBS)
endif

.PHONY: lrgeditorctl
lrgeditorctl: $(LRGEDITORCTL_BIN)

$(LRGEDITORCTL_BIN): $(LRGEDITORCTL_SOURCES) $(LRGEDITORCTL_HEADERS) $(YAMLGLIB_STATIC) $(EDITOR_MCP_DEP)
	$(call print_link,lrgeditorctl)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(LRGEDITORCTL_CFLAGS) -o $@ $(LRGEDITORCTL_SOURCES) $(LRGEDITORCTL_LIBS)

# Agent skills (skills/<name>/SKILL.md + references) for Claude Code and
# compatible tools. SKILLS_LINK=1 symlinks instead of copying, so edits
# in the checkout show up immediately.
SKILLS_SRC_DIR := skills
SKILLS_DIR ?= $(HOME)/.claude/skills
SKILLS := $(notdir $(patsubst %/SKILL.md,%,$(wildcard $(SKILLS_SRC_DIR)/*/SKILL.md)))

.PHONY: install-skills uninstall-skills
install-skills:
	@test -n "$(SKILLS)" || { echo "no skills under $(SKILLS_SRC_DIR)/"; exit 1; }
	@$(MKDIR_P) $(DESTDIR)$(SKILLS_DIR)
	@for s in $(SKILLS); do \
		dst="$(DESTDIR)$(SKILLS_DIR)/$$s"; \
		if [ -L "$$dst" ]; then \
			rm -f "$$dst" || exit 1; \
		elif [ -e "$$dst" ]; then \
			if ! grep -qx "name: $$s" "$$dst/SKILL.md" 2>/dev/null; then \
				echo "$$dst exists and is not this skill; leaving it"; \
				exit 1; \
			fi; \
			rm -rf "$$dst" || exit 1; \
		fi; \
		if [ "$(SKILLS_LINK)" = "1" ]; then \
			ln -s "$(abspath $(SKILLS_SRC_DIR))/$$s" "$$dst" || exit 1; \
			echo "  linked    $$dst -> $(abspath $(SKILLS_SRC_DIR))/$$s"; \
		else \
			cp -R "$(SKILLS_SRC_DIR)/$$s" "$$dst" || exit 1; \
			chmod -R u+rwX,go+rX "$$dst" || exit 1; \
			echo "  installed $$dst"; \
		fi; \
	done

uninstall-skills:
	@for s in $(SKILLS); do \
		dst="$(DESTDIR)$(SKILLS_DIR)/$$s"; \
		if [ -L "$$dst" ] || grep -qx "name: $$s" "$$dst/SKILL.md" 2>/dev/null; then \
			rm -rf "$$dst" && echo "  removed   $$dst" || exit 1; \
		fi; \
	done

# Byte-compiles the Emacs package (warnings are errors) and runs its ERT
# suite, including an end-to-end session with a headless lrgeditor.
.PHONY: test-emacs
test-emacs: lrgeditor
	@if command -v emacs >/dev/null 2>&1; then \
		emacs -Q --batch -L editors/emacs --eval '(setq byte-compile-error-on-warn t)' \
			-f batch-byte-compile editors/emacs/libregnum.el editors/emacs/libregnum-tests.el editors/emacs/libregnum-dape.el && \
		LRG_EDITOR=$(LRG_EDITOR_BIN) emacs -Q --batch -L editors/emacs -l libregnum-tests.el \
			-f ert-run-tests-batch-and-exit < /dev/null; \
		status=$$?; rm -f editors/emacs/*.elc; exit $$status; \
	else \
		echo "emacs not found; skipping the Emacs package tests"; \
	fi

# lrgeditorctl against a headless lrgeditor: every verb, apply/edit,
# events, and both MCP servers (bridge and in-process).
.PHONY: test-editorctl
test-editorctl: lrgeditor lrgeditorctl lrgmaterial
	@tests/editorctl-smoke.sh $(BUILDDIR)

# Drives a real lrgeditor window with real X events (Xvfb + xdotool) and
# checks it over IPC: menus, shortcuts, viewport navigation. Skips when
# Xvfb, xdotool, socat or yq is missing.
.PHONY: test-editor-x11
test-editor-x11: lrgeditor
	@tests/editor-x11-smoke.sh $(LRG_EDITOR_BIN)

# =============================================================================
# Reel CLI (renders YAML-defined reels to video/stills)
# =============================================================================

REEL_CLI_BIN := $(BUILDDIR)/reel$(EXE_EXT)

REEL_CLI_CFLAGS := $(BASE_CFLAGS) $(OPT_CFLAGS) -I src
REEL_CLI_CFLAGS += -isystem $(GRAYLIB_DIR)/src
REEL_CLI_CFLAGS += -isystem $(GRAYLIB_DIR)/deps/raylib/src
REEL_CLI_CFLAGS += -isystem $(YAMLGLIB_DIR)/src
REEL_CLI_CFLAGS += $(DEP_CFLAGS)

REEL_CLI_LIBS := -L$(LIBOUTDIR) -l$(LIB_NAME)
REEL_CLI_LIBS += -Wl,-rpath,'$$ORIGIN/lib' -Wl,-rpath,'$$ORIGIN/../lib'
REEL_CLI_LIBS += $(GLIB_LIBS) $(PLATFORM_LIBS)

.PHONY: reel-cli
reel-cli: lib-shared $(REEL_CLI_BIN)

$(REEL_CLI_BIN): src/reel-cli/lrg-reel-cli.c $(LIBOUTDIR)/$(LIB_SHARED)
	$(call print_link,reel)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(REEL_CLI_CFLAGS) -o $@ $< $(REEL_CLI_LIBS)

# =============================================================================
# Documentation
# =============================================================================

# Every public symbol of the paint, spring and retained UI modules must
# be mentioned somewhere under docs/ (org pages)
DOCS_CHECK_HEADERS := src/scripting/lrg-script-debugger.h src/scripting/lrg-script-reloader.h src/scripting/lrg-dap-server.h src/scripting/lrg-scripting-graph.h src/scripting/lrg-vscript-program.h src/debug/lrg-gpu-timer.h src/debug/lrg-frame-capture.h src/debug/lrg-memory-profiler.h src/net/lrg-net-stats.h $(wildcard src/paint/*.h) $(wildcard src/ui/*.h) src/tween/lrg-spring.h src/i18n/lrg-po.h \
	$(filter-out %-private.h,$(wildcard src/level/*.h)) src/core/lrg-math3d.h src/graphics/lrg-glsl.h src/graphics/lrg-texture-codec.h src/graphics/lrg-gpu-caps.h src/graphics/lrg-texture-upload.h \
	$(wildcard src/editor/*.h) $(wildcard src/editor/ui/*.h) $(wildcard src/editor/ui/data/*.h) \
	src/debug/lrg-debug-draw.h src/graphics/lrg-camera.h src/graphics/lrg-static-batch.h src/graphics/lrg-billboard-batch.h src/graphics/lrg-terrain.h src/lighting/lrg-shadow-renderer.h src/particles/lrg-particle-system.h src/particles/lrg-particle-billboard-renderer.h \
	src/world3d/lrg-entity3d.h src/world3d/lrg-world3d.h src/ecs/lrg-component.h \
	src/world3d/lrg-render-quality.h src/world3d/lrg-world3d-renderer.h \
	$(filter-out %-private.h,$(wildcard src/world3d/components/*.h)) \
	src/core/lrg-asset-cache.h $(filter-out %-private.h,$(wildcard src/landscape/*.h)) src/core/lrg-asset-meta.h src/core/lrg-pack-writer.h src/core/lrg-asset-manager.h \
	$(wildcard src/ai/*.h) \
	src/graphics/lrg-light-set.h src/scene/lrg-material3d.h src/postprocess/lrg-post-processor.h src/postprocess/lrg-post-effect.h src/postprocess/effects/lrg-blur.h src/postprocess/effects/lrg-depth-of-field.h \
	$(filter-out %-private.h,$(wildcard src/generate/*.h)) \
	src/pathfinding/lrg-nav-bake.h src/pathfinding/lrg-nav-agent.h src/ai/lrg-bt-asset.h src/ai/lrg-logic-machine.h src/particles/lrg-particle-asset.h src/particles/lrg-particle-ribbon-renderer.h src/particles/lrg-particle-mesh-renderer.h src/particles/lrg-gpu-particles.h src/core/lrg-color-gradient.h src/weather/lrg-weather-asset.h src/graphics/lrg-terrain-asset.h src/graphics/lrg-terrain-brush.h src/graphics/lrg-foliage.h src/graphics/lrg-water-body.h src/audio/lrg-mixer-asset.h src/tilemap/lrg-rule-tile.h src/atlas/lrg-sprite-animation.h src/world3d/components/lrg-nav-agent-component.h src/world3d/components/lrg-ai-component.h src/world3d/components/lrg-particle-component.h src/world3d/components/lrg-terrain-component.h src/world3d/components/lrg-foliage-component.h src/world3d/components/lrg-water-component.h \
	src/tilemap/lrg-tiled-map.h $(wildcard src/worldui/*.h) src/pathfinding/lrg-actor-mover.h $(wildcard src/stage/*.h) src/graphics/lrg-beam.h $(filter-out %-private.h,$(wildcard src/remote/*.h)) src/atlas/lrg-sprite-sheet-builder.h \
	src/physics/lrg-dynamics.h src/physics/lrg-physics-shape.h src/physics/lrg-collide.h src/physics/lrg-broadphase.h src/physics/lrg-physics-layers.h src/physics/lrg-contact-solver.h src/physics/lrg-island.h src/physics/lrg-joint.h src/physics/lrg-ragdoll.h src/physics/lrg-cloth.h src/physics/lrg-fracture.h src/world3d/components/lrg-rigid-body-component.h src/world3d/components/lrg-collider-component3d.h src/world3d/components/lrg-joint-component.h src/world3d/components/lrg-cloth-component.h src/world3d/components/lrg-destructible-component.h \
	src/lighting/lrg-lightmap3d.h src/lighting/lrg-probe-grid.h src/lighting/lrg-lightmap-baker.h src/lighting/lrg-bake-bvh.h src/graphics/lrg-uv-unwrap.h src/graphics/lrg-skinned-sprite.h src/graphics/lrg-image-raster.h src/reel/lrg-reel-skeleton2d-clip.h src/animation/lrg-gltf-animation.h src/animation/lrg-retargeter.h src/animation/lrg-anim-graph.h src/animation/lrg-sequence.h src/animation/lrg-sequence-player.h src/animation/lrg-skeleton2d.h src/world3d/components/lrg-animator-component3d.h src/world3d/components/lrg-sequence-component.h src/ecs/components/lrg-skeleton2d-component.h \
	src/graphics/lrg-material.h src/graphics/lrg-shader-asset.h src/graphics/lrg-shader-graph.h src/graphics/lrg-hdr-image.h src/graphics/lrg-hdr-canvas.h src/graphics/lrg-image-resample.h src/graphics/lrg-frame-layout.h src/graphics/lrg-depth-prepass.h src/graphics/lrg-ssao.h src/graphics/lrg-decal.h src/graphics/lrg-mesh-simplify.h src/graphics/lrg-lod-group.h src/lighting/lrg-environment.h src/lighting/lrg-reflection-probe.h src/lighting/lrg-volumetric-fog.h src/postprocess/lrg-post-stack.h src/world3d/components/lrg-decal-component.h src/world3d/components/lrg-lod-component.h \
	src/shading/lrg-sdf.h src/shading/lrg-noise.h \
	src/shading/lrg-procedural-texture.h src/lighting/lrg-backdrop.h \
	src/scene/lrg-mesh-data.h src/scene/lrg-mesh-surface.h \
	$(filter-out %-private.h,$(wildcard src/modelling/*.h)) \
	src/lighting/lrg-path-tracer.h src/lighting/lrg-path-tracer-water.h src/lighting/lrg-path-tracer-liquid.h \
	src/scene/lrg-gltf-writer.h src/scene/lrg-obj-writer.h src/scene/lrg-mesh-painter.h src/scene/lrg-mesh-baker.h src/scene/lrg-auto-rig.h \
	src/animation/lrg-rig.h src/animation/lrg-motion.h $(filter-out %-private.h,$(wildcard src/person/*.h)) \
	$(filter-out %-private.h,$(wildcard src/groom/*.h)) \
	$(filter-out %-private.h,$(wildcard src/air/*.h)) src/graphics/lrg-gpu-compute.h \
	$(filter-out %-private.h,$(filter-out %-glsl.h,$(wildcard src/liquid/*.h))) \
	$(filter-out %-private.h,$(wildcard src/substance/*.h)) \
	$(filter-out %-private.h,$(wildcard src/bond/*.h)) \
	$(filter-out %-private.h,$(wildcard src/electric/*.h)) \
	$(filter-out %-private.h,$(wildcard src/life/*.h)) \
	$(filter-out %-private.h,$(wildcard src/machine/*.h)) \
	$(filter-out %-private.h,$(wildcard src/automotive/*.h)) \
	$(filter-out %-private.h,$(wildcard src/foot/*.h)) \
	$(filter-out %-private.h,$(wildcard src/firearm/*.h)) \
	$(filter-out %-private.h,$(wildcard src/depth/*.h)) \
	$(filter-out %-private.h,$(wildcard src/ocean/*.h)) \
	$(filter-out %-private.h,$(wildcard src/soft/*.h)) \
	$(filter-out %-private.h,$(wildcard src/pixelart/*.h)) \
	src/atlas/lrg-sprite-baker.h \
	$(filter-out %-private.h,$(wildcard src/cinematic/*.h)) \
	$(filter-out %-private.h,$(wildcard src/voxel/*.h)) $(filter-out %-private.h,$(wildcard src/destruction/*.h))

docs-check:
	@build-aux/docs-check.sh -d docs $(DOCS_CHECK_HEADERS)

docs:
ifeq ($(BUILD_DOCS),1)
	$(call print_status,"Building documentation...")
	@$(GI_DOCGEN) generate --config docs/libregnum.toml $(GIROUTDIR)/$(GIR_NAME)
else
	$(call print_warning,"Documentation build disabled (BUILD_DOCS=0)")
endif

# =============================================================================
# Installation
# =============================================================================

install: lib $(BUILDDIR)/$(PC_FILE)
ifeq ($(TARGET_PLATFORM),windows)
	$(call print_warning,"Install target is for native Linux builds only.")
	$(call print_info,"For Windows, copy the DLL and headers manually:")
	$(call print_info,"  DLL: $(LIBOUTDIR)/$(LIB_SHARED)")
	$(call print_info,"  Import lib: $(LIBOUTDIR)/$(LIB_IMPORT)")
	$(call print_info,"  Headers: src/*.h src/*/*.h")
	@exit 0
else
	$(call print_status,"Installing to $(PREFIX)...")
	# Create directories (per-module include subdirs are created by the
	# header-install loop below, driven by $(PUBLIC_HEADERS)).
	@$(MKDIR_P) $(DESTDIR)$(LIBDIR)
	@$(MKDIR_P) $(DESTDIR)$(INCLUDEDIR)/libregnum
	@$(MKDIR_P) $(DESTDIR)$(PKGCONFIGDIR)
ifeq ($(BUILD_GIR),1)
	@$(MKDIR_P) $(DESTDIR)$(GIRDIR)
	@$(MKDIR_P) $(DESTDIR)$(TYPELIBDIR)
endif
	# Install libraries
ifeq ($(BUILD_STATIC),1)
	$(INSTALL_DATA) $(LIBOUTDIR)/$(LIB_STATIC) $(DESTDIR)$(LIBDIR)/
endif
ifeq ($(BUILD_SHARED),1)
	$(INSTALL_PROGRAM) $(LIBOUTDIR)/$(LIB_SHARED_VERSION) $(DESTDIR)$(LIBDIR)/
	cd $(DESTDIR)$(LIBDIR) && ln -sf $(LIB_SHARED_VERSION) $(LIB_SHARED_SONAME)
	cd $(DESTDIR)$(LIBDIR) && ln -sf $(LIB_SHARED_SONAME) $(LIB_SHARED)
endif
	# Install headers — every public header, driven by $(PUBLIC_HEADERS) so all
	# modules are covered and the list stays correct as modules are added.
	# Each header's destination mirrors its src/<module>/... path under the
	# libregnum include dir; per-module subdirs are created on demand.
	@for hdr in $(PUBLIC_HEADERS); do \
		rel="$${hdr#src/}"; \
		dest="$(DESTDIR)$(INCLUDEDIR)/libregnum/$$(dirname "$$rel")"; \
		$(MKDIR_P) "$$dest"; \
		$(INSTALL_DATA) "$$hdr" "$$dest/" || exit 1; \
	done
	# Install the generic loader binary (needs the shared library)
ifeq ($(BUILD_SHARED),1)
	@$(MAKE) --no-print-directory lrgldr
	@$(MAKE) --no-print-directory lrgpack
	@$(MAKE) --no-print-directory lrgmaterial
	@$(MAKE) --no-print-directory lrghrtf
	@$(MKDIR_P) $(DESTDIR)$(BINDIR)
	$(INSTALL_PROGRAM) $(LRGLDR_BIN) $(DESTDIR)$(BINDIR)/
	$(INSTALL_PROGRAM) $(LRGPACK_BIN) $(DESTDIR)$(BINDIR)/
	$(INSTALL_PROGRAM) $(LRGMATERIAL_BIN) $(DESTDIR)$(BINDIR)/
	$(INSTALL_PROGRAM) $(LRGHRTF_BIN) $(DESTDIR)$(BINDIR)/
ifeq ($(BUILD_EDITOR_UI),1)
	@$(MAKE) --no-print-directory lrgeditor
	$(INSTALL_PROGRAM) $(LRG_EDITOR_BIN) $(DESTDIR)$(BINDIR)/
	@$(MKDIR_P) $(DESTDIR)$(DATADIR)/emacs/site-lisp
	$(INSTALL_DATA) editors/emacs/libregnum.el $(DESTDIR)$(DATADIR)/emacs/site-lisp/
	@$(MKDIR_P) $(DESTDIR)$(DATADIR)/libregnum/editor/themes
	$(INSTALL_DATA) data/editor/themes/catppuccin-macchiato.yaml data/editor/themes/catppuccin-frappe.yaml $(DESTDIR)$(DATADIR)/libregnum/editor/themes/
endif
endif
	# The materials of the engine: text files that games and mods may build on
	@$(MKDIR_P) $(DESTDIR)$(DATADIR)/libregnum/materials $(DESTDIR)$(DATADIR)/libregnum/changes $(DESTDIR)$(DATADIR)/libregnum/hair
	$(INSTALL_DATA) data/materials/*.yaml $(DESTDIR)$(DATADIR)/libregnum/materials/
	$(INSTALL_DATA) data/changes/*.yaml $(DESTDIR)$(DATADIR)/libregnum/changes/
	# Measured heads for headphones, with their license
	@$(MKDIR_P) $(DESTDIR)$(DATADIR)/libregnum/hrtf
	$(INSTALL_DATA) data/hrtf/*.rhrtf data/hrtf/LICENSE data/hrtf/README.org $(DESTDIR)$(DATADIR)/libregnum/hrtf/
	# Animals and people
	@$(MKDIR_P) $(DESTDIR)$(DATADIR)/libregnum/creatures $(DESTDIR)$(DATADIR)/libregnum/routines
	$(INSTALL_DATA) data/routines/*.routine.yaml data/routines/README.org $(DESTDIR)$(DATADIR)/libregnum/routines/
	$(INSTALL_DATA) data/creatures/*.creature.yaml data/creatures/README.org $(DESTDIR)$(DATADIR)/libregnum/creatures/
	@$(MKDIR_P) $(DESTDIR)$(DATADIR)/libregnum/creatures/bodies
	$(INSTALL_DATA) data/creatures/bodies/* $(DESTDIR)$(DATADIR)/libregnum/creatures/bodies/
	# Cars, each in a folder with its model
	for d in common gauges coupe dragster bulldozer excavator offroader hatchback truck truck6x6 truck6x4 trailer-semi trailer-drawbar cargo; do \
		$(MKDIR_P) $(DESTDIR)$(DATADIR)/libregnum/vehicles/$$d; \
		$(INSTALL_DATA) data/vehicles/$$d/* $(DESTDIR)$(DATADIR)/libregnum/vehicles/$$d/ || exit 1; \
	done
	# Guns, each with a folder of its meshes, and what they are loaded with
	for d in common machine-gun-762 pistol-1911 pistol-9mm revolver-357 rifle-308 rifle-50 rifle-556 shotgun-12; do \
		$(MKDIR_P) $(DESTDIR)$(DATADIR)/libregnum/firearms/$$d; \
		$(INSTALL_DATA) data/firearms/$$d/* $(DESTDIR)$(DATADIR)/libregnum/firearms/$$d/ || exit 1; \
	done
	$(INSTALL_DATA) data/firearms/*.firearm.yaml data/firearms/*.rprefab $(DESTDIR)$(DATADIR)/libregnum/firearms/
	@$(MKDIR_P) $(DESTDIR)$(DATADIR)/libregnum/cartridges $(DESTDIR)$(DATADIR)/libregnum/projectiles
	$(INSTALL_DATA) data/cartridges/*.cartridge.yaml $(DESTDIR)$(DATADIR)/libregnum/cartridges/
	$(INSTALL_DATA) data/projectiles/*.projectile.yaml $(DESTDIR)$(DATADIR)/libregnum/projectiles/
	@$(MKDIR_P) $(DESTDIR)$(DATADIR)/libregnum/armour
	$(INSTALL_DATA) data/armour/*.outfit.yaml $(DESTDIR)$(DATADIR)/libregnum/armour/
	@$(MAKE) --no-print-directory lrgrelay
	@$(MKDIR_P) $(DESTDIR)$(BINDIR)
	$(INSTALL_PROGRAM) $(LRGRELAY_BIN) $(DESTDIR)$(BINDIR)/
	$(INSTALL_DATA) data/hair/*.yaml $(DESTDIR)$(DATADIR)/libregnum/hair/
	$(MKDIR_P) $(DESTDIR)$(DATADIR)/libregnum/headwear
	$(INSTALL_DATA) data/headwear/*.yaml $(DESTDIR)$(DATADIR)/libregnum/headwear/
ifeq ($(BUILD_EDITOR),1)
	@$(MAKE) --no-print-directory lrgeditorctl
	@$(MKDIR_P) $(DESTDIR)$(BINDIR)
	$(INSTALL_PROGRAM) $(LRGEDITORCTL_BIN) $(DESTDIR)$(BINDIR)/
	@$(MKDIR_P) $(DESTDIR)$(DATADIR)/bash-completion/completions
	$(LRGEDITORCTL_BIN) completion bash > $(DESTDIR)$(DATADIR)/bash-completion/completions/lrgeditorctl
endif
	# Install pkg-config
	$(INSTALL_DATA) $(BUILDDIR)/$(PC_FILE) $(DESTDIR)$(PKGCONFIGDIR)/
	# Install GIR
ifeq ($(BUILD_GIR),1)
	@$(MKDIR_P) $(DESTDIR)$(GIRDIR)
	@$(MKDIR_P) $(DESTDIR)$(TYPELIBDIR)
	$(INSTALL_DATA) $(GIROUTDIR)/$(GIR_NAME) $(DESTDIR)$(GIRDIR)/
	$(INSTALL_DATA) $(GIROUTDIR)/$(TYPELIB_NAME) $(DESTDIR)$(TYPELIBDIR)/
	# Libregnum-1.typelib has a hard <include name="Graylib" version="1">
	# dependency, so it cannot be loaded by any binding unless Graylib-1.typelib
	# is also on the GI search path. graylib is statically embedded into
	# liblibregnum, so it is not installed otherwise — install its GIR/typelib
	# here. (Calling graylib functions directly from a binding additionally
	# needs libgraylib.so, which the self-contained build does not install; the
	# typelib is required regardless for libregnum's own introspection to load.)
	-$(INSTALL_DATA) $(GRAYLIB_DIR)/build/gir/Graylib-1.gir $(DESTDIR)$(GIRDIR)/
	-$(INSTALL_DATA) $(GRAYLIB_DIR)/build/gir/Graylib-1.typelib $(DESTDIR)$(TYPELIBDIR)/
ifeq ($(MCP),1)
	# With MCP=1 Libregnum-1.typelib also includes Mcp-1.0 (same reason).
	-$(INSTALL_DATA) $(MCP_GIR_FILE) $(DESTDIR)$(GIRDIR)/
	-$(INSTALL_DATA) $(MCP_TYPELIB_FILE) $(DESTDIR)$(TYPELIBDIR)/
endif
endif
	$(call print_status,"Installation complete!")
endif
# End of ifeq ($(TARGET_PLATFORM),windows) else block

uninstall:
	$(call print_status,"Uninstalling from $(PREFIX)...")
	$(RM) $(DESTDIR)$(LIBDIR)/$(LIB_STATIC)
	$(RM) $(DESTDIR)$(LIBDIR)/$(LIB_SHARED)
	$(RM) $(DESTDIR)$(LIBDIR)/$(LIB_SHARED_SONAME)
	$(RM) $(DESTDIR)$(LIBDIR)/$(LIB_SHARED_VERSION)
	$(RMDIR) $(DESTDIR)$(INCLUDEDIR)/libregnum
	$(RM) $(DESTDIR)$(PKGCONFIGDIR)/$(PC_FILE)
	$(RM) $(DESTDIR)$(BINDIR)/lrgldr$(EXE_EXT)
	$(RM) $(DESTDIR)$(BINDIR)/lrgpack$(EXE_EXT)
	$(RM) $(DESTDIR)$(BINDIR)/lrgmaterial$(EXE_EXT)
	$(RM) $(DESTDIR)$(BINDIR)/lrghrtf$(EXE_EXT)
	$(RM) $(DESTDIR)$(BINDIR)/lrgrelay$(EXE_EXT)
	$(RM) $(DESTDIR)$(BINDIR)/lrgeditor$(EXE_EXT)
	$(RM) $(DESTDIR)$(DATADIR)/emacs/site-lisp/libregnum.el
	$(RM) -r $(DESTDIR)$(DATADIR)/libregnum/materials $(DESTDIR)$(DATADIR)/libregnum/changes
	$(RM) -r $(DESTDIR)$(DATADIR)/libregnum/hrtf
	$(RM) -r $(DESTDIR)$(DATADIR)/libregnum/vehicles
	$(RM) -r $(DESTDIR)$(DATADIR)/libregnum/creatures $(DESTDIR)$(DATADIR)/libregnum/routines
	$(RM) -r $(DESTDIR)$(DATADIR)/libregnum/hair $(DESTDIR)$(DATADIR)/libregnum/headwear
	$(RM) $(DESTDIR)$(DATADIR)/libregnum/editor/themes/catppuccin-macchiato.yaml $(DESTDIR)$(DATADIR)/libregnum/editor/themes/catppuccin-frappe.yaml
	$(RM) $(DESTDIR)$(BINDIR)/lrgeditorctl$(EXE_EXT)
	$(RM) $(DESTDIR)$(DATADIR)/bash-completion/completions/lrgeditorctl
ifeq ($(BUILD_GIR),1)
	$(RM) $(DESTDIR)$(GIRDIR)/$(GIR_NAME)
	$(RM) $(DESTDIR)$(TYPELIBDIR)/$(TYPELIB_NAME)
	$(RM) $(DESTDIR)$(GIRDIR)/Graylib-1.gir
	$(RM) $(DESTDIR)$(TYPELIBDIR)/Graylib-1.typelib
ifeq ($(MCP),1)
	$(RM) $(DESTDIR)$(GIRDIR)/Mcp-1.0.gir
	$(RM) $(DESTDIR)$(TYPELIBDIR)/Mcp-1.0.typelib
endif
endif

# =============================================================================
# Cleanup
# =============================================================================

# A native `make clean' removes everything under build/ except the cross
# targets' directories (LRG_CROSS_BUILD_DIRS, from target.mk); a cross
# `make WINDOWS=1 clean' removes only that target's release and debug
# directories and keeps the shared generated headers.  `make clean-targets'
# removes every cross directory, `make distclean' all of build/.
clean:
ifeq ($(LRG_IS_CROSS),1)
	$(call print_status,"Cleaning $(LRG_TARGET) build artifacts...")
	$(RMDIR) build/release$(LRG_BUILD_SUFFIX) build/debug$(LRG_BUILD_SUFFIX)
else
	$(call print_status,"Cleaning build artifacts...")
	$(RMDIR) $(filter-out $(LRG_CROSS_BUILD_DIRS),$(wildcard build/* build/.[!.]*))
	$(RM) src/lrg-version.h
	$(RM) src/config.h
endif

clean-targets:
	$(call print_status,"Cleaning every cross target's build artifacts...")
	$(RMDIR) $(LRG_CROSS_BUILD_DIRS)

distclean: clean deps-clean
	$(call print_status,"Cleaning all generated files...")
	$(RMDIR) build

# =============================================================================
# Debug Target (shorthand for DEBUG=1)
# =============================================================================

debug-build:
	$(MAKE) DEBUG=1 all

# =============================================================================
# Dependencies
# =============================================================================

# Source files depend on generated headers
$(OBJECTS): src/lrg-version.h src/config.h

# Objects also depend on the effective compile flags. Feature detection
# changes them between invocations (BUILD_GIR=0 drops GI and with it the
# Python and gjs scripting backends), and without this a build directory
# reused with other options keeps objects such as lrg-scripting-manager.o
# that still reference backends which are no longer compiled, failing at
# link time. The stamp is rewritten only when the flags differ, so an
# unchanged configuration rebuilds nothing.
#
# The stamp is written by its recipe, never while the Makefile is parsed.
# A parse-time write let every root `make' invocation flip it, including
# the ones that only inspect variables with other options (the
# build-system checks under tests/ run `make PKG_CONFIG=: ...' on this
# tree). The next real build then found every object older than the stamp
# and recompiled and relinked the whole library, and during `make test'
# that relink ran under test binaries that were linking against it.
# FORCE is added only when the recorded flags differ, so a matching stamp
# keeps its mtime and an unchanged configuration rebuilds nothing.
CFLAGS_STAMP := $(OBJDIR)/.cflags
.PHONY: FORCE
FORCE:
ifneq ($(file < $(CFLAGS_STAMP)),$(strip $(LIB_CFLAGS)))
$(CFLAGS_STAMP): FORCE
endif
$(CFLAGS_STAMP): | $(OBJDIR)
	$(file > $@,$(strip $(LIB_CFLAGS)))
$(OBJECTS): $(CFLAGS_STAMP)

# Those that look for installed files know where those are (config.mk,
# LRG_DATADIR_CFLAGS), and are compiled again when that changes.  `private'
# keeps the flag out of what they depend on: $(CFLAGS_STAMP) would record it.
# The stamp is written by the shell, so `make -n PREFIX=...' leaves it alone.
LRG_DATADIR_OBJECTS := $(OBJDIR)/src/substance/lrg-substance-library.o \
                       $(OBJDIR)/src/audio/lrg-hrtf.o \
                       $(OBJDIR)/src/core/lrg-data-folders.o \
                       $(OBJDIR)/src/editor/lrg-editor-settings.o
DATADIR_STAMP := $(OBJDIR)/.datadir
ifneq ($(file < $(DATADIR_STAMP)),datadir: $(abspath $(DATADIR)))
$(DATADIR_STAMP): FORCE
endif
$(DATADIR_STAMP): | $(OBJDIR)
	@printf '%s\n' 'datadir: $(abspath $(DATADIR))' > $@
$(LRG_DATADIR_OBJECTS): private LIB_CFLAGS += $(LRG_DATADIR_CFLAGS)
$(LRG_DATADIR_OBJECTS): $(DATADIR_STAMP)

# =============================================================================
# Object File Rules
# =============================================================================

# Pattern rule for source compilation
$(OBJDIR)/src/%.o: src/%.c | $(OBJDIR)
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -MMD -MP -c -o $@ $<

# Vendored ufbx is C99 (MIT, deps/ufbx/LICENSE). The wrapper includes
# ufbx.h, so it cannot be gnu89 either. -std=gnu11 is last so it wins
# over BASE_CFLAGS, and -w is last so the third-party translation unit
# is not held to -Werror. Do not append these to LIB_CFLAGS: a target
# that references $(LIB_CFLAGS) in its own LIB_CFLAGS assignment recurses.
$(OBJDIR)/src/editor/lrg-fbx-ufbx.o: src/editor/lrg-fbx-ufbx.c | $(OBJDIR)
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -std=gnu11 -w -I$(CURDIR)/deps/ufbx -MMD -MP -c -o $@ $<

$(OBJDIR)/deps/ufbx/ufbx.o: deps/ufbx/ufbx.c | $(OBJDIR)
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -std=gnu11 -w -I$(CURDIR)/deps/ufbx -MMD -MP -c -o $@ $<

# Header dependencies: the compiler writes one .d file per object (-MMD -MP
# above, system headers left out), so editing a header (a private one included)
# rebuilds every object that includes it.
-include $(DEPENDS)

# The vendored, unmodified TinySoundFont / TinyMidiLoader single headers
# (src/audio/vendor/) are compiled in this one translation unit only.  They
# are third-party code we must not edit, so their directory is a system
# include path here: their own style (C++ comments, mixed declarations)
# is not held to libregnum's warning set, while the file's own code is.
$(OBJDIR)/src/audio/lrg-midi-synth-vendor.o: LIB_CFLAGS += -isystem $(CURDIR)/src/audio/vendor
$(OBJDIR)/src/audio/lrg-midi-synth-vendor.o: src/audio/vendor/tsf.h src/audio/vendor/tml.h src/audio/lrg-midi-synth-private.h
$(OBJDIR)/src/audio/lrg-midi-synth.o: src/audio/lrg-midi-synth-private.h
# The same for the SOFA reader of libmysofa, which is written in C99.
$(OBJDIR)/src/audio/lrg-sofa-vendor.o: LIB_CFLAGS += -isystem $(CURDIR)/src/audio/vendor/libmysofa -std=gnu99
$(OBJDIR)/src/audio/lrg-sofa-vendor.o: $(wildcard src/audio/vendor/libmysofa/*/*)
$(OBJDIR)/src/audio/lrg-midi-sequencer.o: src/audio/lrg-midi-synth-private.h

# The ALSA MIDI output compiles without its backend when ALSA=0 (or no
# alsa.pc), so it rebuilds when that flips (as the OpenXR stamp below).
ALSA_STAMP := $(OBJDIR)/.alsa-$(HAS_ALSA)
$(ALSA_STAMP): | $(OBJDIR)
	@rm -f $(OBJDIR)/.alsa-*
	@touch $@
$(OBJDIR)/src/audio/lrg-midi-output-alsa.o: $(ALSA_STAMP)

# The OpenXR backend compiles to a stub without OPENXR=1, so it must rebuild
# when the flag flips; the stamp's name carries the value.
OPENXR_STAMP := $(OBJDIR)/.openxr-$(HAS_OPENXR)
$(OPENXR_STAMP): | $(OBJDIR)
	@rm -f $(OBJDIR)/.openxr-*
	@touch $@
$(OBJDIR)/src/vr/lrg-openxr-service.o: $(OPENXR_STAMP)

# The Wayland protocol of input methods, generated from the description
# wayland-protocols installs (config.mk, HAS_WAYLAND_INPUT)
ifeq ($(HAS_WAYLAND_INPUT),1)
PROTOCOL_DIR := $(BUILDDIR)/protocol
$(PROTOCOL_DIR)/text-input-unstable-v3-client-protocol.h: $(LRG_TEXT_INPUT_XML)
	@$(MKDIR_P) $(dir $@)
	@wayland-scanner client-header $< $@
$(PROTOCOL_DIR)/text-input-unstable-v3-protocol.c: $(LRG_TEXT_INPUT_XML)
	@$(MKDIR_P) $(dir $@)
	@wayland-scanner private-code $< $@

# The window's own frame: the shell protocol and the window library's
# internals, both as raylib carries them
RAYLIB_GLFW_DIR := deps/graylib/deps/raylib/src/external/glfw
$(PROTOCOL_DIR)/xdg-shell-client-protocol.h: $(RAYLIB_GLFW_DIR)/deps/wayland/xdg-shell.xml
	@$(MKDIR_P) $(dir $@)
	@wayland-scanner client-header $< $@
$(OBJDIR)/src/ui/lrg-window-frame.o: LIB_CFLAGS += -isystem $(RAYLIB_GLFW_DIR)/src -isystem $(RAYLIB_GLFW_DIR)/include
$(OBJDIR)/src/ui/lrg-window-frame.o: $(PROTOCOL_DIR)/xdg-shell-client-protocol.h

$(OBJDIR)/src/ui/lrg-input-method.o: $(PROTOCOL_DIR)/text-input-unstable-v3-client-protocol.h $(PROTOCOL_DIR)/text-input-unstable-v3-protocol.c
endif

# Explicit rules for each source file (for proper dependency tracking)

# Core module
$(OBJDIR)/src/lrg-enums.o: src/lrg-enums.c src/lrg-enums.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/core/lrg-engine.o: src/core/lrg-engine.c src/core/lrg-engine.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/core/lrg-registry.o: src/core/lrg-registry.c src/core/lrg-registry.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/core/lrg-data-loader.o: src/core/lrg-data-loader.c src/core/lrg-data-loader.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/core/lrg-asset-manager.o: src/core/lrg-asset-manager.c src/core/lrg-asset-manager.h src/core/lrg-asset-meta.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Graphics module
$(OBJDIR)/src/graphics/lrg-drawable.o: src/graphics/lrg-drawable.c src/graphics/lrg-drawable.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-window.o: src/graphics/lrg-window.c src/graphics/lrg-window.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-grl-window.o: src/graphics/lrg-grl-window.c src/graphics/lrg-grl-window.h src/graphics/lrg-window.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-camera.o: src/graphics/lrg-camera.c src/graphics/lrg-camera.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-camera2d.o: src/graphics/lrg-camera2d.c src/graphics/lrg-camera2d.h src/graphics/lrg-camera.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-camera3d.o: src/graphics/lrg-camera3d.c src/graphics/lrg-camera3d.h src/graphics/lrg-camera.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@# raylib 6.0 raymath.h uses C99 for-loop declarations (e.g. MatrixDecompose);
	@# this is the only TU that includes <raymath.h>, so build it as gnu99.
	@$(CC) $(subst -std=gnu89,-std=gnu99,$(LIB_CFLAGS)) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-camera-isometric.o: src/graphics/lrg-camera-isometric.c src/graphics/lrg-camera-isometric.h src/graphics/lrg-camera3d.h src/graphics/lrg-camera.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-camera-topdown.o: src/graphics/lrg-camera-topdown.c src/graphics/lrg-camera-topdown.h src/graphics/lrg-camera2d.h src/graphics/lrg-camera.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-camera-sideon.o: src/graphics/lrg-camera-sideon.c src/graphics/lrg-camera-sideon.h src/graphics/lrg-camera2d.h src/graphics/lrg-camera.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-camera-firstperson.o: src/graphics/lrg-camera-firstperson.c src/graphics/lrg-camera-firstperson.h src/graphics/lrg-camera3d.h src/graphics/lrg-camera.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-camera-thirdperson.o: src/graphics/lrg-camera-thirdperson.c src/graphics/lrg-camera-thirdperson.h src/graphics/lrg-camera3d.h src/graphics/lrg-camera.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-renderer.o: src/graphics/lrg-renderer.c src/graphics/lrg-renderer.h src/graphics/lrg-window.h src/graphics/lrg-camera.h src/graphics/lrg-drawable.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/imageedit/lrg-image-layer.o: src/imageedit/lrg-image-layer.c src/imageedit/lrg-image-layer.h
$(OBJDIR)/src/imageedit/lrg-image-document.o: src/imageedit/lrg-image-document.c src/imageedit/lrg-image-document.h src/imageedit/lrg-image-layer.h
$(OBJDIR)/src/graphics/lrg-image-canvas.o: src/graphics/lrg-image-canvas.c src/graphics/lrg-image-canvas.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/graphics/lrg-vector-image.o: src/graphics/lrg-vector-image.c src/graphics/lrg-vector-image.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# ECS module
$(OBJDIR)/src/ecs/lrg-component.o: src/ecs/lrg-component.c src/ecs/lrg-component.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ecs/lrg-game-object.o: src/ecs/lrg-game-object.c src/ecs/lrg-game-object.h src/ecs/lrg-component.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ecs/lrg-world.o: src/ecs/lrg-world.c src/ecs/lrg-world.h src/ecs/lrg-game-object.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ecs/components/lrg-sprite-component.o: src/ecs/components/lrg-sprite-component.c src/ecs/components/lrg-sprite-component.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ecs/components/lrg-collider-component.o: src/ecs/components/lrg-collider-component.c src/ecs/components/lrg-collider-component.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ecs/components/lrg-transform-component.o: src/ecs/components/lrg-transform-component.c src/ecs/components/lrg-transform-component.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ecs/components/lrg-animator-component.o: src/ecs/components/lrg-animator-component.c src/ecs/components/lrg-animator-component.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Input module
$(OBJDIR)/src/input/lrg-input.o: src/input/lrg-input.c src/input/lrg-input.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-manager.o: src/input/lrg-input-manager.c src/input/lrg-input-manager.h src/input/lrg-input.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-keyboard.o: src/input/lrg-input-keyboard.c src/input/lrg-input-keyboard.h src/input/lrg-input.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-mouse.o: src/input/lrg-input-mouse.c src/input/lrg-input-mouse.h src/input/lrg-input.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-gamepad.o: src/input/lrg-input-gamepad.c src/input/lrg-input-gamepad.h src/input/lrg-input.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-controller.o: src/input/lrg-controller.c src/input/lrg-controller.h src/input/lrg-input.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-controller-rumble.o: src/input/lrg-controller-rumble.c src/input/lrg-controller-rumble.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-gyro-aim.o: src/input/lrg-gyro-aim.c src/input/lrg-gyro-aim.h src/input/lrg-controller.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-steam-controller.o: src/input/lrg-input-steam-controller.c src/input/lrg-input-steam-controller.h src/input/lrg-input.h src/input/lrg-controller.h src/input/lrg-controller-rumble.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-mock.o: src/input/lrg-input-mock.c src/input/lrg-input-mock.h src/input/lrg-input.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-software.o: src/input/lrg-input-software.c src/input/lrg-input-software.h src/input/lrg-input.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-merge.o: src/input/lrg-input-merge.c src/input/lrg-input-merge.h src/input/lrg-input.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-binding.o: src/input/lrg-input-binding.c src/input/lrg-input-binding.h src/input/lrg-input-manager.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-action.o: src/input/lrg-input-action.c src/input/lrg-input-action.h src/input/lrg-input-binding.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/input/lrg-input-map.o: src/input/lrg-input-map.c src/input/lrg-input-map.h src/input/lrg-input-action.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Shapes module
$(OBJDIR)/src/shapes/lrg-shape.o: src/shapes/lrg-shape.c src/shapes/lrg-shape.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-shape2d.o: src/shapes/lrg-shape2d.c src/shapes/lrg-shape2d.h src/shapes/lrg-shape.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-shape3d.o: src/shapes/lrg-shape3d.c src/shapes/lrg-shape3d.h src/shapes/lrg-shape.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-sphere3d.o: src/shapes/lrg-sphere3d.c src/shapes/lrg-sphere3d.h src/shapes/lrg-shape3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-cube3d.o: src/shapes/lrg-cube3d.c src/shapes/lrg-cube3d.h src/shapes/lrg-shape3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-line3d.o: src/shapes/lrg-line3d.c src/shapes/lrg-line3d.h src/shapes/lrg-shape3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-text2d.o: src/shapes/lrg-text2d.c src/shapes/lrg-text2d.h src/shapes/lrg-shape2d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-rectangle2d.o: src/shapes/lrg-rectangle2d.c src/shapes/lrg-rectangle2d.h src/shapes/lrg-shape2d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-circle2d.o: src/shapes/lrg-circle2d.c src/shapes/lrg-circle2d.h src/shapes/lrg-shape2d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-cylinder3d.o: src/shapes/lrg-cylinder3d.c src/shapes/lrg-cylinder3d.h src/shapes/lrg-shape3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-cone3d.o: src/shapes/lrg-cone3d.c src/shapes/lrg-cone3d.h src/shapes/lrg-shape3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-plane3d.o: src/shapes/lrg-plane3d.c src/shapes/lrg-plane3d.h src/shapes/lrg-shape3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-grid3d.o: src/shapes/lrg-grid3d.c src/shapes/lrg-grid3d.h src/shapes/lrg-shape3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-circle3d.o: src/shapes/lrg-circle3d.c src/shapes/lrg-circle3d.h src/shapes/lrg-shape3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-torus3d.o: src/shapes/lrg-torus3d.c src/shapes/lrg-torus3d.h src/shapes/lrg-shape3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/shapes/lrg-icosphere3d.o: src/shapes/lrg-icosphere3d.c src/shapes/lrg-icosphere3d.h src/shapes/lrg-shape3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# UI module
$(OBJDIR)/src/ui/lrg-ui-event.o: src/ui/lrg-ui-event.c src/ui/lrg-ui-event.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-widget.o: src/ui/lrg-widget.c src/ui/lrg-widget.h src/ui/lrg-widget-private.h src/ui/lrg-container.h src/ui/lrg-theme.h src/ui/lrg-style.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-container.o: src/ui/lrg-container.c src/ui/lrg-container.h src/ui/lrg-widget.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-label.o: src/ui/lrg-label.c src/ui/lrg-label.h src/ui/lrg-widget.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-button.o: src/ui/lrg-button.c src/ui/lrg-button.h src/ui/lrg-widget.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-panel.o: src/ui/lrg-panel.c src/ui/lrg-panel.h src/ui/lrg-container.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-vbox.o: src/ui/lrg-vbox.c src/ui/lrg-vbox.h src/ui/lrg-container.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-hbox.o: src/ui/lrg-hbox.c src/ui/lrg-hbox.h src/ui/lrg-container.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-grid.o: src/ui/lrg-grid.c src/ui/lrg-grid.h src/ui/lrg-container.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-tab-view.o: src/ui/lrg-tab-view.c src/ui/lrg-tab-view.h src/ui/lrg-container.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-canvas.o: src/ui/lrg-canvas.c src/ui/lrg-canvas.h src/ui/lrg-canvas-input.h src/ui/lrg-canvas-private.h src/ui/lrg-container.h src/ui/lrg-ui-event.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-checkbox.o: src/ui/lrg-checkbox.c src/ui/lrg-checkbox.h src/ui/lrg-widget.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-progress-bar.o: src/ui/lrg-progress-bar.c src/ui/lrg-progress-bar.h src/ui/lrg-widget.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-image.o: src/ui/lrg-image.c src/ui/lrg-image.h src/ui/lrg-widget.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-slider.o: src/ui/lrg-slider.c src/ui/lrg-slider.h src/ui/lrg-widget.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-text-input.o: src/ui/lrg-text-input.c src/ui/lrg-text-input.h src/ui/lrg-widget.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/ui/lrg-theme.o: src/ui/lrg-theme.c src/ui/lrg-theme.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# I18N module
$(OBJDIR)/src/i18n/lrg-locale.o: src/i18n/lrg-locale.c src/i18n/lrg-locale.h src/i18n/lrg-csv.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/i18n/lrg-localization.o: src/i18n/lrg-localization.c src/i18n/lrg-localization.h src/i18n/lrg-locale.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Networking module
$(OBJDIR)/src/net/lrg-net-message.o: src/net/lrg-net-message.c src/net/lrg-net-message.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/net/lrg-net-peer.o: src/net/lrg-net-peer.c src/net/lrg-net-peer.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/net/lrg-net-server.o: src/net/lrg-net-server.c src/net/lrg-net-server.h src/net/lrg-net-peer.h src/net/lrg-net-message.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/net/lrg-net-client.o: src/net/lrg-net-client.c src/net/lrg-net-client.h src/net/lrg-net-message.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# World3D module
$(OBJDIR)/src/world3d/lrg-bounding-box3d.o: src/world3d/lrg-bounding-box3d.c src/world3d/lrg-bounding-box3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/world3d/lrg-spawn-point3d.o: src/world3d/lrg-spawn-point3d.c src/world3d/lrg-spawn-point3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/world3d/lrg-trigger3d.o: src/world3d/lrg-trigger3d.c src/world3d/lrg-trigger3d.h src/world3d/lrg-bounding-box3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/world3d/lrg-octree.o: src/world3d/lrg-octree.c src/world3d/lrg-octree.h src/world3d/lrg-bounding-box3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/world3d/lrg-portal.o: src/world3d/lrg-portal.c src/world3d/lrg-portal.h src/world3d/lrg-bounding-box3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/world3d/lrg-sector.o: src/world3d/lrg-sector.c src/world3d/lrg-sector.h src/world3d/lrg-bounding-box3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/world3d/lrg-level3d.o: src/world3d/lrg-level3d.c src/world3d/lrg-level3d.h src/world3d/lrg-octree.h src/world3d/lrg-spawn-point3d.h src/world3d/lrg-trigger3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/world3d/lrg-portal-system.o: src/world3d/lrg-portal-system.c src/world3d/lrg-portal-system.h src/world3d/lrg-portal.h src/world3d/lrg-sector.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Scene module
$(OBJDIR)/src/scene/lrg-material3d.o: src/scene/lrg-material3d.c src/scene/lrg-material3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scene/lrg-scene-object.o: src/scene/lrg-scene-object.c src/scene/lrg-scene-object.h src/scene/lrg-material3d.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scene/lrg-scene-entity.o: src/scene/lrg-scene-entity.c src/scene/lrg-scene-entity.h src/scene/lrg-scene-object.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scene/lrg-scene.o: src/scene/lrg-scene.c src/scene/lrg-scene.h src/scene/lrg-scene-entity.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scene/lrg-scene-serializer.o: src/scene/lrg-scene-serializer.c src/scene/lrg-scene-serializer.h src/scene/lrg-scene.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scene/lrg-scene-serializer-yaml.o: src/scene/lrg-scene-serializer-yaml.c src/scene/lrg-scene-serializer-yaml.h src/scene/lrg-scene-serializer.h src/scene/lrg-scene.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scene/lrg-scene-serializer-blender.o: src/scene/lrg-scene-serializer-blender.c src/scene/lrg-scene-serializer-blender.h src/scene/lrg-scene-serializer-yaml.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scene/lrg-mesh-data.o: src/scene/lrg-mesh-data.c src/scene/lrg-mesh-data.h src/scene/lrg-mesh-data-private.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Scripting module
$(OBJDIR)/src/scripting/lrg-scripting.o: src/scripting/lrg-scripting.c src/scripting/lrg-scripting.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scripting/lrg-scriptable.o: src/scripting/lrg-scriptable.c src/scripting/lrg-scriptable.h src/scripting/lrg-scripting.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scripting/lrg-scripting-lua.o: src/scripting/lrg-scripting-lua.c src/scripting/lrg-scripting-lua.h src/scripting/lrg-scripting-lua-private.h src/scripting/lrg-lua-bridge.h src/scripting/lrg-lua-api.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scripting/lrg-lua-bridge.o: src/scripting/lrg-lua-bridge.c src/scripting/lrg-lua-bridge.h src/scripting/lrg-scripting-lua-private.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scripting/lrg-lua-api.o: src/scripting/lrg-lua-api.c src/scripting/lrg-lua-api.h src/scripting/lrg-lua-bridge.h src/scripting/lrg-scripting-lua-private.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scripting/lrg-scripting-gi.o: src/scripting/lrg-scripting-gi.c src/scripting/lrg-scripting-gi.h src/scripting/lrg-scripting-gi-private.h src/scripting/lrg-scripting.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scripting/lrg-scripting-python.o: src/scripting/lrg-scripting-python.c src/scripting/lrg-scripting-python.h src/scripting/lrg-scripting-python-private.h src/scripting/lrg-python-bridge.h src/scripting/lrg-python-api.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scripting/lrg-python-bridge.o: src/scripting/lrg-python-bridge.c src/scripting/lrg-python-bridge.h src/scripting/lrg-scripting-python-private.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scripting/lrg-python-api.o: src/scripting/lrg-python-api.c src/scripting/lrg-python-api.h src/scripting/lrg-python-bridge.h src/scripting/lrg-scripting-python-private.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scripting/lrg-scripting-pygobject.o: src/scripting/lrg-scripting-pygobject.c src/scripting/lrg-scripting-pygobject.h src/scripting/lrg-scripting-gi.h src/scripting/lrg-scripting-gi-private.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/scripting/lrg-scripting-gjs.o: src/scripting/lrg-scripting-gjs.c src/scripting/lrg-scripting-gjs.h src/scripting/lrg-scripting-gi.h src/scripting/lrg-scripting-gi-private.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Game State module
$(OBJDIR)/src/gamestate/lrg-game-state.o: src/gamestate/lrg-game-state.c src/gamestate/lrg-game-state.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/gamestate/lrg-game-state-manager.o: src/gamestate/lrg-game-state-manager.c src/gamestate/lrg-game-state-manager.h src/gamestate/lrg-game-state.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Crash module
$(OBJDIR)/src/crash/lrg-crash-dialog.o: src/crash/lrg-crash-dialog.c src/crash/lrg-crash-dialog.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/crash/lrg-crash-dialog-terminal.o: src/crash/lrg-crash-dialog-terminal.c src/crash/lrg-crash-dialog-terminal.h src/crash/lrg-crash-dialog.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/crash/lrg-crash-reporter.o: src/crash/lrg-crash-reporter.c src/crash/lrg-crash-reporter.h src/crash/lrg-crash-dialog.h src/crash/lrg-crash-dialog-terminal.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Sandbox module
$(OBJDIR)/src/sandbox/lrg-sandbox.o: src/sandbox/lrg-sandbox.c src/sandbox/lrg-sandbox.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Accessibility module
$(OBJDIR)/src/accessibility/lrg-color-filter.o: src/accessibility/lrg-color-filter.c src/accessibility/lrg-color-filter.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/accessibility/lrg-accessibility-settings.o: src/accessibility/lrg-accessibility-settings.c src/accessibility/lrg-accessibility-settings.h src/accessibility/lrg-color-filter.h src/settings/lrg-settings-group.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) -c -o $@ $<

# Steam module
$(OBJDIR)/src/steam/lrg-steam-service.o: src/steam/lrg-steam-service.c src/steam/lrg-steam-service.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-steam-stub.o: src/steam/lrg-steam-stub.c src/steam/lrg-steam-stub.h src/steam/lrg-steam-service.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-steam-client.o: src/steam/lrg-steam-client.c src/steam/lrg-steam-client.h src/steam/lrg-steam-service.h src/steam/lrg-steam-types.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-steam-achievements.o: src/steam/lrg-steam-achievements.c src/steam/lrg-steam-achievements.h src/steam/lrg-steam-client.h src/steam/lrg-steam-types.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-steam-cloud.o: src/steam/lrg-steam-cloud.c src/steam/lrg-steam-cloud.h src/steam/lrg-steam-client.h src/steam/lrg-steam-types.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-steam-stats.o: src/steam/lrg-steam-stats.c src/steam/lrg-steam-stats.h src/steam/lrg-steam-client.h src/steam/lrg-steam-types.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-steam-presence.o: src/steam/lrg-steam-presence.c src/steam/lrg-steam-presence.h src/steam/lrg-steam-client.h src/steam/lrg-steam-types.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-steam-input.o: src/steam/lrg-steam-input.c src/steam/lrg-steam-input.h src/input/lrg-controller.h src/steam/lrg-steam-client.h src/steam/lrg-steam-types.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-steam-input-manifest.o: src/steam/lrg-steam-input-manifest.c src/steam/lrg-steam-input-manifest.h src/input/lrg-input-map.h src/steam/lrg-steam-client.h src/steam/lrg-steam-types.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-steam-input-source.o: src/steam/lrg-steam-input-source.c src/steam/lrg-steam-input-source.h src/steam/lrg-steam-input.h src/steam/lrg-steam-input-manifest.h src/input/lrg-input.h src/steam/lrg-steam-client.h src/steam/lrg-steam-types.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-workshop-item.o: src/steam/lrg-workshop-item.c src/steam/lrg-workshop-item.h src/steam/lrg-steam-types.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-workshop-query.o: src/steam/lrg-workshop-query.c src/steam/lrg-workshop-query.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

$(OBJDIR)/src/steam/lrg-workshop-manager.o: src/steam/lrg-workshop-manager.c src/steam/lrg-workshop-manager.h src/steam/lrg-workshop-item.h src/steam/lrg-workshop-query.h src/steam/lrg-steam-types.h
	@$(MKDIR_P) $(dir $@)
	$(call print_compile,$<)
	@$(CC) $(LIB_CFLAGS) $(STEAM_CFLAGS) -c -o $@ $<

# =============================================================================
# Phony Targets
# =============================================================================

.PHONY: all lib lib-static lib-shared gir test tests check examples docs docs-check
.PHONY: install uninstall clean clean-targets distclean debug-build generate
.PHONY: deps deps-graylib deps-yamlglib deps-crispy deps-clean check-deps

# Explicit local integrations; neither target contacts a production service.
.PHONY: test-mmo-runtime test-mmo-ha
test-mmo-runtime: lib
	@$(MAKE) --no-print-directory gir
	@GI_TYPELIB_PATH="$(GIROUTDIR):$(GRAYLIB_DIR)/build/gir:$$GI_TYPELIB_PATH" \
	 LD_LIBRARY_PATH="$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
	 $(GI_PYTHON) tests/check-mmo-runtime.py
	@GI_TYPELIB_PATH="$(GIROUTDIR):$(GRAYLIB_DIR)/build/gir:$$GI_TYPELIB_PATH" \
	 LD_LIBRARY_PATH="$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
	 $(GI_PYTHON) tests/check-mmo-delivery.py

test-mmo-ha: lib
	@$(MAKE) --no-print-directory gir
	@GI_TYPELIB_PATH="$(GIROUTDIR):$(GRAYLIB_DIR)/build/gir:$$GI_TYPELIB_PATH" \
	 LD_LIBRARY_PATH="$(LIBOUTDIR):$$LD_LIBRARY_PATH" \
	 $(GI_PYTHON) tests/check-mmo-ha.py
