/* lrg-procedural-presets.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The built-in graphs of LrgProceduralTexture, in the format any graph is
 * written in, so they double as examples.  They are made for an object or
 * a texture tile about one unit across; the `scale` parameter of each fits
 * them to anything else.
 */

#include "config.h"

#include "lrg-procedural-texture-private.h"

/* parameter nodes: every preset starts with some */
#define PARAM_COLOR(id, value) \
	"- {id: " id ", type: parameter, params: {name: " id ", type: color, default: \"" value "\"}}\n"
#define PARAM_FLOAT(id, value, range) \
	"- {id: " id ", type: parameter, params: {name: " id ", type: float, default: " value ", range: " range "}}\n"
/* the position times `scale` */
#define SCALED_POSITION \
	"- {id: at, type: mul, inputs: {a: here.position, b: scale.value}}\n" \
	"- {id: here, type: position}\n"

/*
 * Felt: wool fibres pressed flat in every direction.  Three layers of long
 * thin ridges, bent by a warp and turned against each other; the highest
 * one is on top.
 */
static const gchar felt[] =
	"version: 1\n"
	"name: felt\n"
	"height_scale: 0.004\n"
	"nodes:\n"
	PARAM_COLOR ("color", "#2b2b31")
	PARAM_FLOAT ("scale", "1", "[0.1, 20]")
	PARAM_FLOAT ("fuzz", "0.5", "[0, 1]")
	SCALED_POSITION
	"- {id: bent, type: warp, params: {octaves: 3}, inputs: {position: at.out, amount: 0.05, scale: 7}}\n"
	"- {id: way1, type: transform, inputs: {position: bent.out, rotate: [20, 35, 15], scale: [1, 0.16, 1]}}\n"
	"- {id: way2, type: transform, inputs: {position: bent.out, scale: [0.16, 1, 1]}}\n"
	"- {id: turned, type: transform, inputs: {position: bent.out, rotate: [50, 20, 48]}}\n"
	"- {id: way3, type: transform, inputs: {position: turned.out, scale: [1, 0.16, 1]}}\n"
	"- {id: fiber1, type: ridged, params: {octaves: 2, gain: 0.6, seed: 1}, inputs: {position: way1.out, scale: 46}}\n"
	"- {id: fiber2, type: ridged, params: {octaves: 2, gain: 0.6, seed: 2}, inputs: {position: way2.out, scale: 46}}\n"
	"- {id: fiber3, type: ridged, params: {octaves: 2, gain: 0.6, seed: 3}, inputs: {position: way3.out, scale: 46}}\n"
	"- {id: top12, type: max, inputs: {a: fiber1.out, b: fiber2.out}}\n"
	"- {id: nap, type: max, inputs: {a: top12.out, b: fiber3.out}}\n"
	"- {id: clouds, type: fbm, params: {octaves: 4, seed: 4}, inputs: {position: at.out, scale: 5}}\n"
	"- {id: relief, type: remap, inputs: {in: nap.out, in_min: 0.35, in_max: 1}}\n"
	"- {id: light, type: remap, inputs: {in: relief.out, out_min: 0.72, out_max: 1.25}}\n"
	"- {id: mottle, type: remap, inputs: {in: clouds.out, in_min: 0.2, in_max: 0.8, out_min: 0.88, out_max: 1.12}}\n"
	"- {id: shade, type: mul, inputs: {a: light.out, b: mottle.out}}\n"
	"- {id: rgb, type: swizzle, params: {mask: rgb}, inputs: {in: color.value}}\n"
	"- {id: body, type: mul, inputs: {a: rgb.out, b: shade.out}}\n"
	/* loose fibres catch the light at the rim */
	"- {id: rim, type: fresnel, inputs: {power: 3}}\n"
	"- {id: halo, type: mul, inputs: {a: rim.out, b: fuzz.value}}\n"
	"- {id: pale, type: hsv_adjust, inputs: {color: body.out, saturation: 0.8, value: 2.2}}\n"
	"- {id: albedo, type: blend, inputs: {a: body.out, b: pale.out, t: halo.out}}\n"
	"- {id: out, type: pbr_output, inputs: {albedo: albedo.out, roughness: 0.95, height: relief.out}}\n";

/*
 * Grosgrain ribbon: round cross ribs along u, each with the fine diagonal
 * of its twisted thread.
 */
static const gchar ribbon[] =
	"version: 1\n"
	"name: ribbon\n"
	"height_scale: 0.006\n"
	"nodes:\n"
	PARAM_COLOR ("color", "#8c1526")
	PARAM_FLOAT ("ribs", "40", "[1, 400]")
	PARAM_FLOAT ("threads", "24", "[0, 400]")
	PARAM_FLOAT ("sheen", "0.35", "[0, 1]")
	"- {id: uv, type: uv}\n"
	"- {id: part, type: split, inputs: {in: uv.uv}}\n"
	"- {id: rib, type: stripes, params: {seed: 1}, inputs: {in: part.x, scale: ribs.value, width: 0.9}}\n"
	/* the thread runs across the rib and is twisted: a slanted stripe */
	"- {id: slant, type: mul, inputs: {a: part.x, b: ribs.value}}\n"
	"- {id: twist, type: stripes, inputs: {in: part.y, scale: threads.value, phase: slant.out}}\n"
	"- {id: fine, type: remap, inputs: {in: twist.height, out_min: 0.7, out_max: 1}}\n"
	"- {id: round, type: pow, inputs: {a: rib.height, b: 0.6}}\n"
	"- {id: relief, type: mul, inputs: {a: round.out, b: fine.out}}\n"
	"- {id: depth, type: remap, inputs: {in: relief.out, out_min: 0.45, out_max: 1.12}}\n"
	"- {id: lot, type: remap, inputs: {in: rib.id, out_min: 0.95, out_max: 1.05}}\n"
	"- {id: shade, type: mul, inputs: {a: depth.out, b: lot.out}}\n"
	"- {id: rgb, type: swizzle, params: {mask: rgb}, inputs: {in: color.value}}\n"
	"- {id: albedo, type: mul, inputs: {a: rgb.out, b: shade.out}}\n"
	"- {id: gloss, type: mul, inputs: {a: relief.out, b: sheen.value}}\n"
	"- {id: rough, type: remap, inputs: {in: gloss.out, out_min: 0.75, out_max: 0.3}}\n"
	"- {id: ao, type: remap, inputs: {in: round.out, out_min: 0.6, out_max: 1}}\n"
	"- {id: out, type: pbr_output, inputs: {albedo: albedo.out, roughness: rough.out, ao: ao.out,"
	" height: relief.out}}\n";

/*
 * Keratin: a waxy, slightly translucent-looking skin with cloudy pigment,
 * faint growth lines and shallow pits.  Folds are darker.
 */
static const gchar bill[] =
	"version: 1\n"
	"name: bill\n"
	"height_scale: 0.004\n"
	"nodes:\n"
	PARAM_COLOR ("color", "#e8801c")
	PARAM_COLOR ("deep", "#b3420c")
	PARAM_FLOAT ("scale", "1", "[0.1, 20]")
	SCALED_POSITION
	"- {id: cloud, type: fbm, params: {octaves: 5, seed: 1}, inputs: {position: at.out, scale: 3.5}}\n"
	"- {id: pigment, type: remap, inputs: {in: cloud.out, in_min: 0.15, in_max: 0.7, out_min: 0.35, out_max: 1}}\n"
	"- {id: stretched, type: transform, inputs: {position: at.out, scale: [0.6, 1, 0.6]}}\n"
	"- {id: lines, type: fbm, params: {octaves: 3, seed: 2}, inputs: {position: stretched.out, scale: 26}}\n"
	"- {id: pits, type: cellular, params: {seed: 3}, inputs: {position: at.out, scale: 42}}\n"
	"- {id: pit, type: smoothstep, inputs: {edge0: 0.05, edge1: 0.3, x: pits.f1}}\n"
	"- {id: fold, type: curvature, inputs: {scale: 0.08}}\n"
	"- {id: base, type: blend, inputs: {a: deep.value, b: color.value, t: pigment.out}}\n"
	"- {id: grain, type: remap, inputs: {in: lines.out, in_min: 0.2, in_max: 0.8, out_min: 0.93, out_max: 1.06}}\n"
	"- {id: grained, type: mul, inputs: {a: base.out, b: grain.out}}\n"
	"- {id: albedo, type: blend, inputs: {a: grained.out, b: deep.value, t: fold.concave}}\n"
	"- {id: rough, type: remap, inputs: {in: cloud.out, in_min: 0.25, in_max: 0.75, out_min: 0.28, out_max: 0.44}}\n"
	"- {id: relief1, type: mul, inputs: {a: lines.out, b: 0.5}}\n"
	"- {id: relief2, type: mul, inputs: {a: pit.out, b: 0.35}}\n"
	"- {id: relief, type: add, inputs: {a: relief1.out, b: relief2.out}}\n"
	"- {id: out, type: pbr_output, inputs: {albedo: albedo.out, roughness: rough.out, height: relief.out}}\n";

/*
 * A feather.  Across: the pale shaft, the body colour, a paler edge; along:
 * downy grey at the root.  Barbs are fine slanted lines.  Every instance is
 * a little lighter or darker, and warmer or colder.
 */
static const gchar feather[] =
	"version: 1\n"
	"name: feather\n"
	"height_scale: 0.002\n"
	"nodes:\n"
	PARAM_COLOR ("color", "#d9a01e")
	PARAM_COLOR ("edge", "#f2cf72")
	PARAM_COLOR ("shaft_color", "#f3e3b8")
	PARAM_COLOR ("down", "#d8cdb4")
	PARAM_FLOAT ("barbs", "60", "[1, 1000]")
	PARAM_FLOAT ("variation", "0.5", "[0, 1]")
	"- {id: uv, type: uv}\n"
	"- {id: part, type: split, inputs: {in: uv.uv}}\n"
	/* |2u - 1| unless the groom gives the place on the barb */
	"- {id: side, type: remap, params: {clamp: 0}, inputs: {in: part.x, out_min: -1, out_max: 1}}\n"
	"- {id: across, type: abs, inputs: {in: side.out}}\n"
	"- {id: barb, type: layer, params: {name: barb}, inputs: {default: across.out}}\n"
	"- {id: shaft, type: layer, params: {name: shaft}, inputs: {default: part.y}}\n"
	"- {id: to_edge, type: smoothstep, inputs: {edge0: 0.35, edge1: 1, x: barb.value}}\n"
	"- {id: vane, type: blend, inputs: {a: color.value, b: edge.value, t: to_edge.out}}\n"
	"- {id: at_root, type: smoothstep, inputs: {edge0: 0.32, edge1: 0.05, x: shaft.value}}\n"
	"- {id: grown, type: blend, inputs: {a: vane.out, b: down.value, t: at_root.out}}\n"
	/* barbs lean towards the tip */
	"- {id: lean, type: mul, inputs: {a: barb.value, b: -0.35}}\n"
	"- {id: along, type: add, inputs: {a: shaft.value, b: lean.out}}\n"
	"- {id: lines, type: stripes, params: {seed: 1}, inputs: {in: along.out, scale: barbs.value, width: 0.7}}\n"
	"- {id: lot, type: remap, inputs: {in: lines.id, out_min: 0.9, out_max: 1.06}}\n"
	"- {id: groove, type: remap, inputs: {in: lines.height, out_min: 0.82, out_max: 1.04}}\n"
	"- {id: line, type: mul, inputs: {a: lot.out, b: groove.out}}\n"
	"- {id: lined, type: mul, inputs: {a: grown.out, b: line.out}}\n"
	"- {id: on_shaft, type: smoothstep, inputs: {edge0: 0.07, edge1: 0.03, x: barb.value}}\n"
	"- {id: whole, type: blend, inputs: {a: lined.out, b: shaft_color.value, t: on_shaft.out}}\n"
	"- {id: whole3, type: swizzle, params: {mask: rgb}, inputs: {in: whole.out}}\n"
	/* per feather */
	"- {id: r1, type: random, params: {seed: 1}}\n"
	"- {id: r2, type: random, params: {seed: 2}}\n"
	"- {id: value1, type: remap, inputs: {in: r1.out, out_min: 0.78, out_max: 1.12}}\n"
	"- {id: value2, type: lerp, inputs: {a: 1, b: value1.out, t: variation.value}}\n"
	"- {id: hue1, type: remap, inputs: {in: r2.out, out_min: -0.025, out_max: 0.025}}\n"
	"- {id: hue2, type: mul, inputs: {a: hue1.out, b: variation.value}}\n"
	"- {id: albedo, type: hsv_adjust, inputs: {color: whole3.out, hue: hue2.out, value: value2.out}}\n"
	"- {id: relief, type: max, inputs: {a: lines.height, b: on_shaft.out}}\n"
	"- {id: out, type: pbr_output, inputs: {albedo: albedo.out, roughness: 0.55, height: relief.out}}\n";

/*
 * Skin: uneven redness below, pores and fine creases above.  Folds are
 * redder.
 */
static const gchar skin[] =
	"version: 1\n"
	"name: skin\n"
	"height_scale: 0.003\n"
	"nodes:\n"
	PARAM_COLOR ("color", "#d8a184")
	PARAM_COLOR ("blood", "#b9553f")
	PARAM_COLOR ("spots", "#7a4630")
	PARAM_FLOAT ("scale", "1", "[0.1, 20]")
	PARAM_FLOAT ("freckles", "0.25", "[0, 1]")
	SCALED_POSITION
	"- {id: blotch, type: fbm, params: {octaves: 5, seed: 1}, inputs: {position: at.out, scale: 4}}\n"
	"- {id: red, type: remap, inputs: {in: blotch.out, in_min: 0.35, in_max: 0.85, out_max: 0.6}}\n"
	"- {id: fold, type: curvature, inputs: {scale: 0.06}}\n"
	"- {id: redder, type: max, inputs: {a: red.out, b: fold.concave}}\n"
	"- {id: base, type: blend, inputs: {a: color.value, b: blood.value, t: redder.out}}\n"
	"- {id: bent, type: warp, inputs: {position: at.out, amount: 0.02, scale: 14}}\n"
	"- {id: cells, type: cellular, params: {seed: 2}, inputs: {position: bent.out, scale: 55}}\n"
	"- {id: crease, type: smoothstep, inputs: {edge0: 0, edge1: 0.22, x: cells.edge}}\n"
	"- {id: pores, type: cellular, params: {seed: 3}, inputs: {position: at.out, scale: 30}}\n"
	"- {id: pore, type: smoothstep, inputs: {edge0: 0.04, edge1: 0.2, x: pores.f1}}\n"
	"- {id: speck, type: cellular, params: {seed: 4}, inputs: {position: bent.out, scale: 11}}\n"
	"- {id: spot, type: smoothstep, inputs: {edge0: 0.26, edge1: 0.1, x: speck.f1}}\n"
	"- {id: few, type: step, inputs: {a: 0.55, b: speck.id}}\n"
	"- {id: freckle, type: mul, inputs: {a: spot.out, b: few.out}}\n"
	"- {id: freckle_t, type: mul, inputs: {a: freckle.out, b: freckles.value}}\n"
	"- {id: spotted, type: blend, inputs: {a: base.out, b: spots.value, t: freckle_t.out}}\n"
	"- {id: relief1, type: mul, inputs: {a: crease.out, b: 0.6}}\n"
	"- {id: relief2, type: mul, inputs: {a: pore.out, b: 0.4}}\n"
	"- {id: relief, type: add, inputs: {a: relief1.out, b: relief2.out}}\n"
	"- {id: shade, type: remap, inputs: {in: relief.out, out_min: 0.86, out_max: 1.02}}\n"
	"- {id: albedo, type: mul, inputs: {a: spotted.out, b: shade.out}}\n"
	"- {id: rough, type: remap, inputs: {in: relief.out, out_min: 0.62, out_max: 0.42}}\n"
	"- {id: out, type: pbr_output, inputs: {albedo: albedo.out, roughness: rough.out, height: relief.out}}\n";

/*
 * Metal brushed along x, tarnished in patches; convex edges are worn
 * bright and smooth, hollows keep the tarnish.
 */
static const gchar metal[] =
	"version: 1\n"
	"name: metal\n"
	"height_scale: 0.0006\n"
	"nodes:\n"
	PARAM_COLOR ("color", "#c9ccd1")
	PARAM_COLOR ("tarnish", "#6d5a45")
	PARAM_FLOAT ("scale", "1", "[0.1, 20]")
	PARAM_FLOAT ("roughness", "0.32", "[0, 1]")
	PARAM_FLOAT ("wear", "0.4", "[0, 1]")
	SCALED_POSITION
	"- {id: along, type: transform, inputs: {position: at.out, scale: [0.02, 1, 1]}}\n"
	"- {id: brush, type: fbm, params: {octaves: 4, gain: 0.75, seed: 1}, inputs: {position: along.out, scale: 48}}\n"
	"- {id: patch, type: fbm, params: {octaves: 6, gain: 0.6, seed: 2}, inputs: {position: at.out, scale: 3}}\n"
	"- {id: edge, type: curvature, inputs: {scale: 0.05}}\n"
	"- {id: kept1, type: sub, inputs: {a: patch.out, b: edge.convex}}\n"
	"- {id: kept2, type: add, inputs: {a: kept1.out, b: edge.concave}}\n"
	/* more wear: a lower threshold */
	"- {id: limit, type: remap, inputs: {in: wear.value, out_min: 0.85, out_max: 0.35}}\n"
	"- {id: limit2, type: add, inputs: {a: limit.out, b: 0.16}}\n"
	"- {id: dirty, type: smoothstep, inputs: {edge0: limit.out, edge1: limit2.out, x: kept2.out}}\n"
	"- {id: grain, type: remap, inputs: {in: brush.out, in_min: 0.25, in_max: 0.75, out_min: 0.88, out_max: 1.06}}\n"
	"- {id: clean, type: mul, inputs: {a: color.value, b: grain.out}}\n"
	"- {id: albedo, type: blend, inputs: {a: clean.out, b: tarnish.value, t: dirty.out}}\n"
	"- {id: vary, type: remap, inputs: {in: brush.out, in_min: 0.25, in_max: 0.75, out_min: -0.08, out_max: 0.1}}\n"
	"- {id: rough1, type: add, inputs: {a: roughness.value, b: vary.out}}\n"
	"- {id: rough, type: lerp, inputs: {a: rough1.out, b: 0.75, t: dirty.out}}\n"
	"- {id: metallic, type: remap, inputs: {in: dirty.out, out_min: 1, out_max: 0.35}}\n"
	"- {id: out, type: pbr_output, inputs: {albedo: albedo.out, roughness: rough.out, metallic: metallic.out,"
	" height: brush.out}}\n";

/*
 * Stone: weathered lumps, mineral grains and a few cracks, which collect
 * dirt like every hollow.
 */
static const gchar stone[] =
	"version: 1\n"
	"name: stone\n"
	"height_scale: 0.05\n"
	"nodes:\n"
	PARAM_COLOR ("color", "#8d8a83")
	PARAM_COLOR ("dirt", "#3f3a31")
	PARAM_FLOAT ("scale", "1", "[0.1, 20]")
	PARAM_FLOAT ("cracks", "0.7", "[0, 1]")
	SCALED_POSITION
	"- {id: lumps, type: fbm, params: {octaves: 8, gain: 0.55, seed: 1}, inputs: {position: at.out, scale: 3}}\n"
	"- {id: bent, type: warp, params: {octaves: 5}, inputs: {position: at.out, amount: 0.12, scale: 4}}\n"
	"- {id: plates, type: cellular, params: {seed: 2}, inputs: {position: bent.out, scale: 2.2}}\n"
	"- {id: seam, type: smoothstep, inputs: {edge0: 0.035, edge1: 0, x: plates.edge}}\n"
	/* cracks run out: they follow only some of the borders */
	"- {id: part, type: fbm, params: {octaves: 3, seed: 5}, inputs: {position: at.out, scale: 2}}\n"
	"- {id: broken, type: smoothstep, inputs: {edge0: 0.46, edge1: 0.6, x: part.out}}\n"
	"- {id: crack1, type: mul, inputs: {a: seam.out, b: broken.out}}\n"
	"- {id: crack, type: mul, inputs: {a: crack1.out, b: cracks.value}}\n"
	"- {id: grains, type: cellular, params: {seed: 3}, inputs: {position: at.out, scale: 60}}\n"
	"- {id: grain, type: ramp, params: {interpolation: constant, stops: [{at: 0, color: 0.72}, {at: 0.12, color: 0.95},"
	" {at: 0.55, color: 1.0}, {at: 0.86, color: 1.18}]}, inputs: {t: grains.id}}\n"
	"- {id: tone, type: ramp, params: {stops: [{at: 0.25, color: [0.62, 0.6, 0.57]}, {at: 0.5, color: [0.95, 0.94, 0.92]},"
	" {at: 0.72, color: [1.2, 1.17, 1.1]}]}, inputs: {t: lumps.out}}\n"
	"- {id: toned, type: mul, inputs: {a: color.value, b: tone.color}}\n"
	"- {id: grained, type: mul, inputs: {a: toned.out, b: grain.color}}\n"
	"- {id: fold, type: curvature, inputs: {scale: 0.1}}\n"
	"- {id: dirty, type: max, inputs: {a: crack.out, b: fold.concave}}\n"
	"- {id: albedo, type: blend, inputs: {a: grained.out, b: dirt.value, t: dirty.out}}\n"
	"- {id: deep, type: mul, inputs: {a: crack.out, b: 0.25}}\n"
	"- {id: relief, type: sub, inputs: {a: lumps.out, b: deep.out}}\n"
	"- {id: ao, type: remap, inputs: {in: crack.out, out_min: 1, out_max: 0.4}}\n"
	"- {id: out, type: pbr_output, inputs: {albedo: albedo.out, roughness: 0.88, ao: ao.out, height: relief.out}}\n";

/*
 * Wood: rings around the Y axis, `offset` away from the object so that a
 * board shows its long grain, with fibres and dark pores along the trunk.
 */
static const gchar wood[] =
	"version: 1\n"
	"name: wood\n"
	"height_scale: 0.002\n"
	"nodes:\n"
	PARAM_COLOR ("light", "#c99a62")
	PARAM_COLOR ("dark", "#7d4b26")
	PARAM_FLOAT ("scale", "1", "[0.1, 20]")
	PARAM_FLOAT ("rings", "9", "[1, 200]")
	"- {id: offset, type: parameter, params: {name: offset, type: vec3, default: [0.15, 0.3, 0.55]}}\n"
	SCALED_POSITION
	"- {id: cut, type: transform, inputs: {position: at.out, rotate: [4, 0, 3], offset: offset.value}}\n"
	"- {id: trunk, type: wood, params: {axis: y, seed: 1}, inputs: {position: cut.out, scale: rings.value,"
	" distortion: 1.2}}\n"
	"- {id: ring, type: mul, inputs: {a: trunk.out, b: 0.75}}\n"
	"- {id: year, type: remap, inputs: {in: trunk.id, out_min: -0.08, out_max: 0.12}}\n"
	"- {id: ring2, type: add, inputs: {a: ring.out, b: year.out}}\n"
	"- {id: base, type: blend, inputs: {a: light.value, b: dark.value, t: ring2.out}}\n"
	"- {id: streak, type: remap, inputs: {in: trunk.fiber, in_min: 0.2, in_max: 0.8, out_min: 0.86, out_max: 1.1}}\n"
	"- {id: fibrous, type: mul, inputs: {a: base.out, b: streak.out}}\n"
	/* pores: short dark dashes */
	"- {id: dash, type: transform, inputs: {position: cut.out, scale: [1, 0.05, 1]}}\n"
	"- {id: holes, type: cellular, params: {seed: 2}, inputs: {position: dash.out, scale: 80}}\n"
	"- {id: hole, type: smoothstep, inputs: {edge0: 0.3, edge1: 0.12, x: holes.f1}}\n"
	"- {id: some, type: step, inputs: {a: 0.45, b: holes.id}}\n"
	"- {id: pore, type: mul, inputs: {a: hole.out, b: some.out}}\n"
	"- {id: pore_t, type: mul, inputs: {a: pore.out, b: 0.6}}\n"
	"- {id: albedo, type: blend, inputs: {a: fibrous.out, b: dark.value, t: pore_t.out}}\n"
	"- {id: rough, type: remap, inputs: {in: trunk.out, out_min: 0.6, out_max: 0.45}}\n"
	"- {id: raised, type: lerp, inputs: {a: trunk.fiber, b: trunk.out, t: 0.4}}\n"
	"- {id: relief, type: sub, inputs: {a: raised.out, b: pore_t.out}}\n"
	"- {id: out, type: pbr_output, inputs: {albedo: albedo.out, roughness: rough.out, height: relief.out}}\n";

const gchar *
_lrg_procedural_preset_get_data (LrgProceduralPreset preset)
{
	switch (preset)
	{
	case LRG_PROCEDURAL_PRESET_FELT:
		return felt;
	case LRG_PROCEDURAL_PRESET_RIBBON:
		return ribbon;
	case LRG_PROCEDURAL_PRESET_BILL:
		return bill;
	case LRG_PROCEDURAL_PRESET_FEATHER:
		return feather;
	case LRG_PROCEDURAL_PRESET_SKIN:
		return skin;
	case LRG_PROCEDURAL_PRESET_METAL:
		return metal;
	case LRG_PROCEDURAL_PRESET_STONE:
		return stone;
	case LRG_PROCEDURAL_PRESET_WOOD:
		return wood;
	default:
		return NULL;
	}
}
