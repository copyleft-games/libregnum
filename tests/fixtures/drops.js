// drops.js - tests/test-surface-drops-script.c
//
// Copyright 2026 Zach Podbielniak
// SPDX-License-Identifier: AGPL-3.0-or-later

const Lrg = imports.gi.Libregnum;

// a pane of 40 x 40 cm that stands upright
const pane = Lrg.MeshData.new_from_triangles(
    [-0.2, 0, 0, 0.2, 0, 0, 0.2, 0.4, 0, -0.2, 0.4, 0], [0, 1, 2, 0, 2, 3]);
const drops = Lrg.SurfaceDrops.new(pane, null, 0.01, 1000);
drops.set_angles(70, 50);

// glue: they hold ten times as hard
drops.add_pull('glue', (d, drop, x, y, z, dt, pull) => { pull.grip *= 10; });
drops.add([0, 0.3, 0], 0.01, 40e-9, null, 0);
for (let i = 0; i < 60; i++)
    drops.advance(1 / 60);
const stuck = drops.get_totals();
if (!(stuck.left === 0 && stuck.drops > 39e-9))
    throw new Error(`they moved: ${stuck.drops} ${stuck.left}`);
globalThis.drops_done = true;
