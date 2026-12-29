/* lrg-soft-holder-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What cushion3d and inflatable3d share: a soft body that moves its entity, is drawn, heard,
 * told to others and saved.  Private.
 */

#pragma once

#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-soft-body.h"
#include "lrg-soft-fluff.h"
#include "lrg-soft-level-private.h"

G_BEGIN_DECLS

/* how it sounds: lrg-soft-sound.c */
typedef struct
{
	gfloat   samples[2400];  /* 50 ms */
	guint    n;
	gdouble  time;           /* of the first of them */
	gdouble  loads[3];       /* N, in the last steps */
	gdouble  age;            /* s since it was put there */
	gdouble  volumes[3];
	gdouble  hush;           /* W of rustling, smoothed */
	gdouble  hiss;           /* Pa at 1 m */
	gdouble  bands[6];       /* of the filters */
	gdouble  creaks;         /* m that springs moved since the last tick */
	gdouble  ring[2];        /* of a spring: how loud still, radians */
	gdouble  note;           /* Hz */
	guint32  dice;
	gboolean begun;
	gdouble  loudest;
} SoftVoice;

G_GNUC_INTERNAL void _lrg_soft_voice_step (SoftVoice   *self,
                                           LrgSoftBody *body,
                                           LrgWorld3D  *world,
                                           const gfloat *place,
                                           gdouble      loudness,
                                           gdouble      dt);

typedef struct
{
	LrgComponent *component;          /* not owned: this is in it */
	const gchar  *tag;                /* of its saves */
	MakeBodies    bodies;
	LrgSoftBody  *body;
	LrgMeshData  *mesh;
	MakeSwitch    power;
	guint         tick;
	gfloat        place[16];
	gdouble       lay[3];
	guint         rests;
	gboolean      drawn;
	gchar        *held;
	gchar        *past;
	gboolean      away;               /* that is of one that was put away, and it was there: */
	gfloat        left[16];
	gchar        *save_id;
	SoftVoice     voice;
	LrgSoftBody * (*make) (LrgComponent *component);      /* NULL: it cannot be */
	/* what else belongs to its state */
	void          (*write) (LrgComponent *component, LrgStateBuffer *buffer);
	gboolean      (*read)  (LrgComponent *component, LrgStateBuffer *buffer);
} SoftHolder;

G_GNUC_INTERNAL void     _lrg_soft_holder_enter     (SoftHolder *self,
                                                     LrgWorld3D *world,
                                                     const LrgPhysicsClientClass *klass);
G_GNUC_INTERNAL void     _lrg_soft_holder_leave     (SoftHolder *self,
                                                     LrgWorld3D *world);
G_GNUC_INTERNAL void     _lrg_soft_holder_clear     (SoftHolder *self);
G_GNUC_INTERNAL void     _lrg_soft_holder_physics   (SoftHolder *self,
                                                     LrgDynamicsWorld *physics);
/* FALSE when there is no body in this step; @material: what it touches others with */
G_GNUC_INTERNAL gboolean _lrg_soft_holder_begin     (SoftHolder *self,
                                                     LrgDynamicsWorld *physics,
                                                     const gchar *material,
                                                     const gchar *otherwise);
G_GNUC_INTERNAL void     _lrg_soft_holder_end       (SoftHolder *self,
                                                     gdouble     dt,
                                                     gboolean    sounds);
G_GNUC_INTERNAL void     _lrg_soft_holder_draw      (SoftHolder *self);
/* a new one, as it is described */
G_GNUC_INTERNAL void     _lrg_soft_holder_renew     (SoftHolder *self);
G_GNUC_INTERNAL gdouble  _lrg_soft_holder_mark      (SoftHolder *self);
G_GNUC_INTERNAL gboolean _lrg_soft_holder_write     (SoftHolder *self,
                                                     LrgStateBuffer *buffer);
G_GNUC_INTERNAL gboolean _lrg_soft_holder_read      (SoftHolder *self,
                                                     LrgStateBuffer *buffer);
G_GNUC_INTERNAL const gchar * _lrg_soft_holder_save_id (SoftHolder *self);
G_GNUC_INTERNAL void     _lrg_soft_holder_save      (SoftHolder *self,
                                                     gpointer    context);
G_GNUC_INTERNAL void     _lrg_soft_holder_load      (SoftHolder *self,
                                                     gpointer    context);
/* the wind of a level, for LrgSoftAirFunc; @level: an LrgWorld3D */
G_GNUC_INTERNAL void     _lrg_soft_level_blow       (const gfloat *points,
                                                     gfloat       *velocities,
                                                     guint         n_floats,
                                                     gpointer      level);

G_END_DECLS
