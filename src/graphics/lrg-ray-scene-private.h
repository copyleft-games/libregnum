/* lrg-ray-scene-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRayScene: what is around, for rays traced in a fragment shader
 * (OpenGL 3.3, OpenGL ES 3).  A search tree per mesh, made once on a worker
 * thread and simplified to a budget, and one over the things as they stand,
 * made anew every frame.  Both are in float textures; small versions of the
 * material textures are the layers of a third.
 *
 * Every frame, with a context:
 *
 *   _lrg_ray_scene_begin (scene, eye, distance, triangles, FALSE);
 *   _lrg_ray_scene_add (scene, &thing);      for each
 *   _lrg_ray_scene_end (scene);              tree and uploads
 *   _lrg_ray_scene_bind (scene, program, unit);
 *
 * and any program that has LRG_RAY_GLSL (lrg-ray-glsl-private.h) can call
 * lrg_ray_trace().  A mesh seen for the first time takes a few frames to
 * appear; one that changed keeps its old shape until the new one is there.
 *
 * Internal; not installed, not scanned.
 */

#pragma once

#include <glib-object.h>

G_BEGIN_DECLS

/* texture units _lrg_ray_scene_bind() takes */
#define LRG_RAY_SCENE_N_UNITS   (3)

/* the most things a frame can hold */
#define LRG_RAY_SCENE_MAX_THINGS (4096)

typedef struct _LrgRayScene LrgRayScene;

/* The geometry of a thing, borrowed while _lrg_ray_scene_add() runs.  Without
 * indices every three vertices are a triangle. */
typedef struct
{
	const gfloat  *positions;
	const gfloat  *normals;      /* nullable */
	const gfloat  *texcoords;    /* nullable */
	const guint8  *colors;       /* nullable: RGBA */
	const guint16 *indices;      /* nullable */
	guint          n_vertices;
	guint          n_indices;
} LrgRayShape;

typedef struct
{
	gfloat color[3];             /* as on the screen */
	gfloat cutoff;               /* above 0: holes where the texture's alpha is below it */
	gfloat roughness;
	gfloat metallic;
	gfloat coat;
	gfloat coat_roughness;
	gfloat emission[3];          /* as on the screen, may be above 1 */
	guint  albedo;               /* GL textures, 0 for none */
	guint  orm;
	guint  metallic_gloss;
	guint  emission_map;
} LrgRayMaterial;

typedef struct
{
	guint64        shape_key;    /* the same for the same mesh, however often it stands around */
	guint64        revision;     /* another number after its vertices changed */
	guint64        thing_key;    /* the same for the same thing every frame */
	gboolean       one_sided;    /* rays pass its triangles from behind */
	gboolean       deforms;      /* the vertices move from frame to frame, their number stays */
	LrgRayShape    shape;
	gfloat         world[16];
	LrgRayMaterial material;
} LrgRayThing;

typedef struct
{
	guint things;                /* of the last frame */
	guint waiting;               /* of them without a tree so far */
	guint meshes;
	guint triangles;             /* in the trees */
	guint left_out;              /* things there was no room for */
	guint uploads;               /* meshes uploaded in the last frame */
	gsize bytes;                 /* on the graphics card */
} LrgRaySceneStats;

G_GNUC_INTERNAL
LrgRayScene * _lrg_ray_scene_new (void);
G_GNUC_INTERNAL
void _lrg_ray_scene_free (LrgRayScene *self);
/* Frees what is on the graphics card (@gl: the context lives) and all trees. */
G_GNUC_INTERNAL
void _lrg_ray_scene_release (LrgRayScene *self,
                             gboolean     gl);

/* NULL, or why the driver cannot do it (tried once). */
G_GNUC_INTERNAL
const gchar * _lrg_ray_scene_unsupported (LrgRayScene *self);

/* @distance: things further than that from @eye are left out; @triangles: the
 * budget over all meshes; @hurry: everything that is ready at once, whatever it
 * takes (a first frame, a still). */
G_GNUC_INTERNAL
void _lrg_ray_scene_begin (LrgRayScene  *self,
                           const gfloat *eye,
                           gfloat        distance,
                           guint         triangles,
                           gboolean      hurry);
/* Returns: whether rays can hit it this frame. */
G_GNUC_INTERNAL
gboolean _lrg_ray_scene_add (LrgRayScene       *self,
                         const LrgRayThing *thing);
/* Whether @bounds (smallest, then largest corner) is near enough to count. */
G_GNUC_INTERNAL
gboolean _lrg_ray_scene_wants (LrgRayScene  *self,
                               const gfloat *bounds);
G_GNUC_INTERNAL
void _lrg_ray_scene_end (LrgRayScene *self);
/* Lets the workers finish, at most @milliseconds; add the things again after. */
G_GNUC_INTERNAL
gboolean _lrg_ray_scene_wait (LrgRayScene *self,
                              guint        milliseconds);

/* Points LRG_RAY_GLSL's uniforms of the program in use at the scene, with
 * textures on @unit and the next ones. */
G_GNUC_INTERNAL
void _lrg_ray_scene_bind (LrgRayScene *self,
                          guint        program,
                          gint         unit);
G_GNUC_INTERNAL
void _lrg_ray_scene_unbind (LrgRayScene *self,
                            gint         unit);

G_GNUC_INTERNAL
void _lrg_ray_scene_get_stats (LrgRayScene      *self,
                               LrgRaySceneStats *out);

/* The same search as the shader's, on the processor, through the very same
 * numbers: for tests.  @out: distance, thing, triangle. */
G_GNUC_INTERNAL
gboolean _lrg_ray_scene_trace_cpu (LrgRayScene  *self,
                                   const gfloat *origin,
                                   const gfloat *direction,
                                   gfloat        longest,
                                   gfloat       *out_t,
                                   guint        *out_thing);

G_END_DECLS
