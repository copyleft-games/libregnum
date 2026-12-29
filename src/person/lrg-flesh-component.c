/* lrg-flesh-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * While physics has the bones, flesh is worked out in full before each of its steps, seen or
 * not: it holds people up.  While the animation has them it only looks so, and is worked out
 * for those who are seen from near enough.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <raylib.h>

#include "../core/lrg-detmath-private.h"
#include "../animation/lrg-rig-private.h"
#include "../physics/lrg-living-effort-private.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../soft/lrg-flesh-private.h"
#include "../soft/lrg-soft-body.h"
#include "../soft/lrg-soft-level.h"
#include "../substance/lrg-make-level-private.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "../world3d/lrg-world3d-renderer-private.h"
#include "lrg-flesh-component.h"
#include "lrg-living-component.h"
#include "lrg-person-component-private.h"
#include "lrg-person-hair-private.h"
#include "lrg-person-skin-private.h"

#define PART "flesh"
#define PEOPLE_KEY "lrg-people-with-flesh"

/* s after which somebody who was in no picture is no longer worked out */
#define UNSEEN (0.5f)

enum { SAYS_IDLE, SAYS_REACTS, SAYS_NEAR, SAYS_FAR, N_SAYS };

static const struct
{
	const gchar *name;
	const gchar *unit;
	gdouble      real;
	const gchar *meaning;
} says[N_SAYS] = {
	[SAYS_IDLE] = { "idle-tension", "1", 0.1, "how tense muscles are while the animation has somebody who stands (a guess); with living3d they are as tense as they work" },
	[SAYS_REACTS] = { "reacts", "s", 0.05, "in which two thirds of a change of tension come (a guess: about as fast as a muscle comes on)" },
	[SAYS_NEAR] = { "near", "m", 8.0, "up to where dents are shaded anew" },
	[SAYS_FAR] = { "far", "m", 25.0, "beyond that nobody's flesh moves for its looks; what holds somebody up in physics stays" }
};

/* one mesh of one level of detail */
typedef struct
{
	gint     mesh;
	guint    n;              /* places that move */
	guint32 *place;          /* their numbers in the mesh */
	gfloat  *rest;           /* 3 for each of them */
	gfloat  *normals;        /* the same, as they were */
	gfloat  *flat;           /* normals of the faces round it, summed, as they were */
	gint16  *who;            /* 4 */
	gfloat  *share;          /* 4 */
	gfloat  *moved;
	guint    n_faces;
	guint32 *faces;          /* 3 numbers of places, or G_MAXUINT32 for one that stays */
	gfloat  *corners;        /* 9: where the corners that stay are */
} SkinMesh;

typedef struct
{
	GrlModel *model;
	GArray   *meshes;        /* SkinMesh */
	gboolean  quiet;         /* it is drawn at rest */
} SkinLevel;

struct _LrgFleshComponent
{
	LrgComponent parent_instance;

	gfloat   female;
	gfloat   build_mass;
	gfloat   swell;
	gfloat   tension;

	LrgWorld3D         *world;
	guint64             generation;
	gboolean            on;
	gboolean            failed;
	gfloat              settings[N_SAYS];
	LrgPersonComponent *person;      /* weak */
	/* Two of them, for what is drawn must not change what is worked out.  Before physics takes them
	 * over the flesh of somebody only has to look right, and only while somebody looks; physics
	 * begins with its own, which nothing but physics ever touched. */
	LrgFlesh           *flesh;       /* the one of the two that counts now */
	LrgFlesh           *looks;       /* while the animation has them */
	LrgFlesh           *bears;       /* while physics has them */
	gboolean            kept;        /* bears is as a save had it */
	gboolean            carried;     /* cloth lay on it: it is worked out whether it is seen or not */
	LrgRig             *rig;         /* only compared */
	gboolean            physical;
	gfloat              tense[2][LRG_LIVING_N_REGIONS + 3];     /* of looks and of bears */
	gfloat              unseen;      /* s */
	gfloat              distance;
	SkinLevel           levels[LRG_PERSON_LEVELS];
	gfloat             *palette;
	PersonSkin         *ground;      /* what cloth and hair lie on; NULL until something does */
	PersonSkin         *ready;       /* the same, made when there was a cloth anywhere: that takes long */
	gboolean            looked;
	gdouble             posed_at;    /* s of the steps of the level, when that was last posed */
	gdouble             beds_at;     /* s, when it was last asked what is soft there */
	gboolean            carries;     /* the cloth that is about to step */
	gchar              *save_id;
	GBytes             *past;        /* a save that waits for the body */
};

static void lrg_flesh_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgFleshComponent, lrg_flesh_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_flesh_component_saveable_init))

enum
{
	PROP_0,
	PROP_FEMALE,
	PROP_BUILD_MASS,
	PROP_SWELL,
	PROP_TENSION,
	PROP_PRESSED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * The skin
 * ========================================================================== */

static void
skin_mesh_clear (gpointer data)
{
	SkinMesh *it = data;

	g_free (it->place);
	g_free (it->rest);
	g_free (it->normals);
	g_free (it->flat);
	g_free (it->who);
	g_free (it->share);
	g_free (it->moved);
	g_free (it->faces);
	g_free (it->corners);
}

static void
forget_level (SkinLevel *level)
{
	g_clear_pointer (&level->meshes, g_array_unref);
	g_clear_object (&level->model);
	level->quiet = TRUE;
}

static void
face_normal (const gfloat *a,
             const gfloat *b,
             const gfloat *c,
             gfloat       *out)
{
	const gfloat u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	const gfloat v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };

	out[0] = u[1] * v[2] - u[2] * v[1];
	out[1] = u[2] * v[0] - u[0] * v[2];
	out[2] = u[0] * v[1] - u[1] * v[0];
}

/* the normals of all faces round each place, by where @at has the places */
static void
sum_faces (const SkinMesh *it,
           const gfloat   *at,
           gfloat         *out)
{
	guint f, k, j;

	memset (out, 0, 3 * it->n * sizeof *out);
	for (f = 0; f < it->n_faces; f++)
	{
		const guint32 *t = it->faces + 3 * f;
		const gfloat  *p[3];
		gfloat         n[3];

		for (k = 0; k < 3; k++)
			p[k] = t[k] != G_MAXUINT32 ? at + 3 * t[k] : it->corners + 9 * f + 3 * k;
		face_normal (p[0], p[1], p[2], n);
		for (k = 0; k < 3; k++)
			for (j = 0; j < 3 && t[k] != G_MAXUINT32; j++)
				out[3 * t[k] + j] += n[j];
	}
}

/* finds which places of a mesh go with the flesh */
static void
bind_mesh (LrgFleshComponent *self,
           const Mesh        *mesh,
           gint               number,
           GArray            *out)
{
	const guint           n = (guint) MAX (mesh->vertexCount, 0);
	g_autofree gint16    *who = NULL;
	g_autofree gfloat    *share = NULL;
	g_autofree guint32   *named = NULL;
	SkinMesh              it;
	guint                 v, f, k, faces, at = 0;

	if (mesh->vertices == NULL || mesh->normals == NULL || mesh->boneIndices == NULL || n == 0)
		return;
	who = g_new (gint16, 4 * n);
	share = g_new (gfloat, 4 * n);
	_lrg_flesh_bind (self->flesh, mesh->vertices, n, who, share);
	memset (&it, 0, sizeof it);
	it.mesh = number;
	named = g_new (guint32, n);
	for (v = 0; v < n; v++)
	{
		named[v] = who[4 * v] >= 0 && share[4 * v] > 0.0f ? it.n : G_MAXUINT32;
		it.n += named[v] != G_MAXUINT32;
	}
	if (it.n == 0)
		return;
	it.place = g_new (guint32, it.n);
	it.rest = g_new (gfloat, 3 * it.n);
	it.normals = g_new (gfloat, 3 * it.n);
	it.flat = g_new (gfloat, 3 * it.n);
	it.moved = g_new (gfloat, 3 * it.n);
	it.who = g_new (gint16, 4 * it.n);
	it.share = g_new (gfloat, 4 * it.n);
	for (v = 0; v < n; v++)
	{
		if (named[v] == G_MAXUINT32)
			continue;
		it.place[at] = v;
		memcpy (it.rest + 3 * at, mesh->vertices + 3 * v, 3 * sizeof (gfloat));
		memcpy (it.normals + 3 * at, mesh->normals + 3 * v, 3 * sizeof (gfloat));
		memcpy (it.who + 4 * at, who + 4 * v, 4 * sizeof (gint16));
		memcpy (it.share + 4 * at, share + 4 * v, 4 * sizeof (gfloat));
		at++;
	}
	faces = (guint) MAX (mesh->triangleCount, 0);
	it.faces = g_new (guint32, 3 * MAX (faces, 1u));
	it.corners = g_new0 (gfloat, 9 * MAX (faces, 1u));
	for (f = 0; f < faces; f++)
	{
		guint t[3];

		for (k = 0; k < 3; k++)
			t[k] = mesh->indices != NULL ? mesh->indices[3 * f + k] : 3 * f + k;
		if (t[0] >= n || t[1] >= n || t[2] >= n || (named[t[0]] == G_MAXUINT32 && named[t[1]] == G_MAXUINT32 && named[t[2]] == G_MAXUINT32))
			continue;
		for (k = 0; k < 3; k++)
		{
			it.faces[3 * it.n_faces + k] = named[t[k]];
			memcpy (it.corners + 9 * it.n_faces + 3 * k, mesh->vertices + 3 * t[k], 3 * sizeof (gfloat));
		}
		it.n_faces++;
	}
	sum_faces (&it, it.rest, it.flat);
	g_array_append_val (out, it);
}

static void
drop_flesh (LrgFleshComponent *self)
{
	GPtrArray *people = self->world != NULL ? g_object_get_data (G_OBJECT (self->world), PEOPLE_KEY) : NULL;
	guint      i;

	if (people != NULL)
		(void) g_ptr_array_remove (people, self);
	g_clear_pointer (&self->ground, _lrg_person_skin_free);
	g_clear_pointer (&self->ready, _lrg_person_skin_free);
	self->looked = FALSE;
	if (self->person != NULL)
	{
		LrgSkinnedModelComponent *drawn = _lrg_person_component_get_model (self->person);

		_lrg_person_component_set_skin (self->person, NULL, NULL);
		/* back to how it was made */
		for (i = 0; i < LRG_PERSON_LEVELS; i++)
		{
			SkinLevel *level = &self->levels[i];
			guint      m, v;

			for (m = 0; level->meshes != NULL && !level->quiet && m < level->meshes->len; m++)
			{
				const SkinMesh *it = &g_array_index (level->meshes, SkinMesh, m);
				Model          *model = (Model *) grl_model_get_handle (level->model);

				if (model == NULL || it->mesh >= model->meshCount)
					continue;
				for (v = 0; v < it->n; v++)
				{
					memcpy (model->meshes[it->mesh].vertices + 3 * it->place[v], it->rest + 3 * v, 3 * sizeof (gfloat));
					memcpy (model->meshes[it->mesh].normals + 3 * it->place[v], it->normals + 3 * v, 3 * sizeof (gfloat));
				}
				if (drawn != NULL)
					_lrg_skinned_model_component_mesh_changed (drawn, level->model, it->mesh);
			}
		}
		g_object_remove_weak_pointer (G_OBJECT (self->person), (gpointer *) &self->person);
		self->person = NULL;
	}
	for (i = 0; i < LRG_PERSON_LEVELS; i++)
		forget_level (&self->levels[i]);
	self->flesh = NULL;
	g_clear_object (&self->looks);
	g_clear_object (&self->bears);
	self->carried = FALSE;
	g_clear_pointer (&self->palette, g_free);
	self->rig = NULL;
	self->physical = FALSE;
}

/* ==========================================================================
 * The switch
 * ========================================================================== */

static void
learn_about_flesh (void)
{
	static gsize done = 0;

	if (g_once_init_enter (&done))
	{
		const FleshConstant *of;
		guint                n, i;

		lrg_substance_part_register (PART, "the soft parts of people come after their bones, are pressed flat and soften falls; the factor is how soft they are");
		of = _lrg_flesh_get_constants (&n);
		for (i = 0; i < n; i++)
			lrg_substance_part_register_setting (PART, of[i].name, of[i].unit, of[i].real, of[i].meaning);
		for (i = 0; i < N_SAYS; i++)
			lrg_substance_part_register_setting (PART, says[i].name, says[i].unit, says[i].real, says[i].meaning);
		g_once_init_leave (&done, 1);
	}
}

static void
tell_settings (LrgFleshComponent *self)
{
	GObject             *entity = G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self)));
	const FleshConstant *of;
	const gdouble        factor = lrg_substance_part_get_factor (entity, PART);
	guint                n, i;

	of = _lrg_flesh_get_constants (&n);
	for (i = 0; self->flesh != NULL && i < n; i++)
	{
		gdouble value = lrg_substance_part_get_setting (entity, PART, of[i].name);

		if (i == FLESH_STIFFNESS && factor > 0.0)
			value /= factor;
		(void) lrg_flesh_set_setting (self->looks, of[i].name, value);
		(void) lrg_flesh_set_setting (self->bears, of[i].name, value);
	}
}

static gboolean
ask (LrgFleshComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const guint64 now = lrg_substance_parts_get_generation ();
	guint         i;

	if (entity == NULL || !lrg_component_get_enabled (LRG_COMPONENT (self)))
		return FALSE;
	if (now != self->generation)
	{
		self->generation = now;
		self->on = lrg_substance_part_is_on (G_OBJECT (entity), PART);
		if (self->on)
		{
			for (i = 0; i < N_SAYS; i++)
				self->settings[i] = (gfloat) lrg_substance_part_get_setting (G_OBJECT (entity), PART, says[i].name);
			tell_settings (self);
		}
	}
	return self->on;
}

/* ==========================================================================
 * How tense
 * ========================================================================== */

/* the joints whose muscles lie in a region */
static const struct
{
	const gchar *region;
	const gchar *bones[3];
} works[] = {
	{ "belly", { "spine", "chest", NULL } },
	{ "chest", { "chest", "spine", NULL } },
	{ "hip", { "upper_leg.L", "upper_leg.R", NULL } },
	{ "thigh.L", { "upper_leg.L", "lower_leg.L", NULL } },
	{ "thigh.R", { "upper_leg.R", "lower_leg.R", NULL } },
	{ "calf.L", { "foot.L", NULL, NULL } },
	{ "calf.R", { "foot.R", NULL, NULL } },
	{ "upper-arm.?", { "lower_arm.L", "lower_arm.R", NULL } },
	{ "forearm.?", { "hand.L", "hand.R", NULL } }
};

G_STATIC_ASSERT (G_N_ELEMENTS (works) == LRG_LIVING_N_REGIONS + 3);

static void
tell_tension (LrgFleshComponent *self,
              LrgLivingBody     *body,
              gboolean           limp,
              gfloat             dt)
{
	const gfloat share = 1.0f - (gfloat) lrg_det_exp (-dt / MAX (self->settings[SAYS_REACTS], 1e-3f));
	guint        i, k;

	for (i = 0; i < G_N_ELEMENTS (works); i++)
	{
		gfloat want = 0.0f;

		if (self->tension >= 0.0f)
			want = self->tension;
		else if (body != NULL)
			for (k = 0; k < 3 && works[i].bones[k] != NULL; k++)
				want = MAX (want, _lrg_living_body_get_effort (body, works[i].bones[k]));
		else if (!limp)
			want = self->settings[SAYS_IDLE];
		self->tense[self->physical][i] += share * (want - self->tense[self->physical][i]);
		lrg_flesh_set_tension (self->flesh, works[i].region, self->tense[self->physical][i]);
	}
}

/* muscles as in somebody who stands about: from here on it goes the same way, whatever was before */
static void
begin_tension (LrgFleshComponent *self,
               guint              which)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (works); i++)
		self->tense[which][i] = self->tension >= 0.0f ? self->tension : self->settings[SAYS_IDLE];
}

/* physics takes them over, or gives them back */
static void
pass_on (LrgFleshComponent *self,
         gboolean           physical)
{
	if (self->physical == physical || self->flesh == NULL)
		return;
	self->physical = physical;
	self->flesh = physical ? self->bears : self->looks;
	if (!self->kept)
		lrg_flesh_settle (self->flesh);
	self->kept = FALSE;
	begin_tension (self, physical);
	if (self->ground != NULL)
		_lrg_person_skin_set_flesh (self->ground, self->flesh);
}

/* ==========================================================================
 * The body
 * ========================================================================== */

static void skin_moved (LrgPersonComponent *person, gfloat delta, gpointer data);
static void skin_shown (LrgPersonComponent *person, GrlModel *model, guint level, gfloat distance, gpointer data);

static const LrgPersonSkinClass skin_class = { skin_moved, skin_shown };

/* what is on the person, or what the person is on as a part of it */
static gboolean
is_own (guint    body,
        gpointer data)
{
	LrgFleshComponent *self = data;
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D       *it = self->world != NULL ? lrg_world3d_find_body_entity (self->world, body) : NULL;

	for (; it != NULL; it = lrg_entity3d_get_parent (it))
		if (it == entity)
			return TRUE;
	return FALSE;
}

/* ==========================================================================
 * What lies on them
 * ========================================================================== */

/* the bones in the world, as they are drawn */
static gboolean
read_palette (LrgFleshComponent *self,
              guint             *out_n)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gfloat *palette = self->person != NULL ? _lrg_person_component_get_palette (self->person, out_n) : NULL;
	const gfloat *m = entity != NULL ? lrg_entity3d_peek_world_matrix (entity) : NULL;
	guint         i, r, c;

	if (palette == NULL || m == NULL || self->palette == NULL)
		return FALSE;
	for (i = 0; i < *out_n; i++)
		for (c = 0; c < 4; c++)
			for (r = 0; r < 4; r++)
			{
				const gfloat *b = palette + 16 * i + 4 * c;

				self->palette[16 * i + 4 * c + r] = m[r] * b[0] + m[4 + r] * b[1] + m[8 + r] * b[2] + m[12 + r] * b[3];
			}
	return TRUE;
}

static PersonSkin *
ensure_ground (LrgFleshComponent *self)
{
	LrgPerson *who = self->person != NULL ? lrg_person_component_get_person (self->person) : NULL;
	guint      n;

	if (self->ground != NULL || who == NULL || self->flesh == NULL || !read_palette (self, &n))
		return self->ground;
	self->ground = self->ready != NULL ? g_steal_pointer (&self->ready) : _lrg_person_skin_new (who, self->flesh, self->swell);
	if (self->ground != NULL)
	{
		guint              n_points = 0;
		g_autofree gfloat *points = _lrg_person_hair_get_points (_lrg_person_component_get_hair (self->person), &n_points);

		if (points != NULL)
			_lrg_person_skin_pad (self->ground, points, n_points);
		_lrg_person_skin_pose (self->ground, self->palette, n, 0.0f);
		self->posed_at = self->world != NULL ? lrg_world3d_get_fixed_time (self->world) : 0.0;
	}
	return self->ground;
}

/* them themselves in physics: the parts of a body, or what they walk about in; not what they
 * carry */
static gboolean
is_part (guint    body,
         gpointer data)
{
	LrgFleshComponent *self = data;
	LrgRagdoll        *ragdoll = self->physical && self->flesh != NULL ? self->flesh->ragdoll : NULL;
	guint              k;

	if (self->world != NULL && lrg_world3d_find_body_entity (self->world, body) == lrg_component_get_entity (LRG_COMPONENT (self)))
		return TRUE;
	for (k = 0; ragdoll != NULL && k < lrg_ragdoll_get_part_count (ragdoll); k++)
		if (lrg_ragdoll_get_body (ragdoll, k) == body)
			return TRUE;
	return FALSE;
}

/* what is soft in the level, and takes room */
static void
find_beds (LrgFleshComponent *self)
{
	g_autoptr(GArray) beds = NULL;
	LrgSoftWorld     *soft = lrg_substance_part_is_on (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), "soft") ? lrg_soft_world_get_for_level (self->world) : NULL;
	guint             i, k;

	self->beds_at = lrg_world3d_get_fixed_time (self->world);
	for (i = 0; soft != NULL && i < lrg_soft_world_get_n_things (soft); i++)
	{
		LrgSoftThing *thing = lrg_soft_world_get_thing (soft, i);
		gfloat        both[6];

		if (!LRG_IS_SOFT_BODY (thing) || !lrg_soft_thing_get_bounds (thing, both, both + 3))
			continue;
		if (beds == NULL)
			beds = g_array_new (FALSE, FALSE, 6 * sizeof (gfloat));
		for (k = 0; k < 3; k++)
		{
			both[k] -= 0.04f;
			both[3 + k] += 0.04f;
		}
		g_array_append_vals (beds, both, 1);
	}
	_lrg_person_skin_set_beds (self->ground, beds);
}

/* A corner of cloth that got through a mattress while somebody fell on both comes to the top
 * again.  It would lie below, and all of the cloth be drawn after it. */
static void
free_corners (LrgFleshComponent *self,
              LrgCloth          *cloth)
{
	LrgSoftWorld *soft = self->ground != NULL && lrg_substance_part_is_on (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), "soft") ? lrg_soft_world_get_for_level (self->world) : NULL;
	guint         i, v, q;

	for (i = 0; soft != NULL && i < lrg_soft_world_get_n_things (soft); i++)
	{
		LrgSoftThing *thing = lrg_soft_world_get_thing (soft, i);
		const gfloat *at, *p, *n;
		gfloat        low[3], high[3];
		guint         many, n_spots;

		if (!LRG_IS_SOFT_BODY (thing) || !lrg_soft_thing_get_bounds (thing, low, high))
			continue;
		p = lrg_soft_thing_get_points (thing, &n_spots);
		n = lrg_soft_body_get_normals (LRG_SOFT_BODY (thing), NULL);
		at = lrg_cloth_get_positions (cloth, &many);
		for (v = 0; p != NULL && n != NULL && v + 2 < many; v += 3)
		{
			gfloat  best = 0.15f * 0.15f, by[3] = { 0.0f, 0.0f, 0.0f };
			gfloat *plane;

			/* what hangs down beside it is where it belongs */
			if (at[v] < low[0] + 0.03f || at[v] > high[0] - 0.03f || at[v + 2] < low[2] + 0.03f || at[v + 2] > high[2] - 0.03f ||
			    at[v + 1] < low[1] - 0.03f || at[v + 1] > low[1] + 0.5f * (high[1] - low[1]) || lrg_cloth_is_pinned (cloth, v / 3))
				continue;
			for (q = 0; q + 2 < n_spots; q += 3)
			{
				const gfloat x = p[q] - at[v], z = p[q + 2] - at[v + 2];

				if (n[q + 1] < 0.4f || x * x + z * z >= best)
					continue;
				best = x * x + z * z;
				by[1] = p[q + 1] - at[v + 1];
			}
			if (by[1] <= 0.04f)
				continue;
			_lrg_cloth_shift_vertex (cloth, v / 3, by);
			/* what holds it off the lower side would take it back there */
			plane = _lrg_cloth_peek_vertex_plane (cloth, v / 3);
			if (plane != NULL)
				memset (plane, 0, 4 * sizeof *plane);
		}
	}
}

/* the bodies of somebody whose skin keeps the cloth off */
static gboolean
passes_body (guint    body,
             gpointer data)
{
	GPtrArray *people = data;
	guint      i;

	for (i = 0; i < people->len; i++)
	{
		LrgFleshComponent *self = g_ptr_array_index (people, i);

		if (self->carries && is_part (body, self))
			return TRUE;
	}
	return FALSE;
}

void
_lrg_flesh_component_hold_cloth (LrgWorld3D *world,
                                 LrgCloth   *cloth,
                                 gfloat      step)
{
	GPtrArray *people = g_object_get_data (G_OBJECT (world), PEOPLE_KEY);
	gfloat     low[3], high[3];
	gboolean   any = FALSE;
	guint      i, k;

	if (people == NULL || people->len == 0 || !lrg_cloth_get_bounds (cloth, low, high))
		return;
	for (i = 0; i < people->len; i++)
	{
		LrgFleshComponent *self = g_ptr_array_index (people, i);
		LrgBonePose        root;
		const LrgBonePose *local;
		gfloat             velocity[3];
		gboolean           is_near = self->person != NULL && _lrg_person_component_peek (self->person, &local, &root, velocity) != NULL;

		/* nobody is longer than this from the hips on */
		for (k = 0; k < 3 && is_near; k++)
			is_near = (&root.position_x)[k] > low[k] - 2.2f && (&root.position_x)[k] < high[k] + 2.2f;
		/* not when it comes near, in the middle of a game */
		if (self->ground == NULL && self->ready == NULL && !self->looked && self->flesh != NULL && self->person != NULL && lrg_person_component_get_person (self->person) != NULL)
		{
			self->ready = _lrg_person_skin_new (lrg_person_component_get_person (self->person), self->flesh, self->swell);
			self->looked = TRUE;
		}
		if (is_near && ensure_ground (self) != NULL && self->beds_at != lrg_world3d_get_fixed_time (world))
			find_beds (self);
		if (is_near && self->ground != NULL && !self->carried)
		{
			/* from now on physics reads it: it begins at rest, and goes on unseen */
			self->carried = TRUE;
			lrg_flesh_settle (self->looks);
			begin_tension (self, 0);
		}
		self->carries = is_near && self->ground != NULL &&
		                _lrg_person_skin_hold (self->ground, cloth, (gfloat) (lrg_world3d_get_fixed_time (world) - self->posed_at) + step);
		if (self->carries)
			free_corners (self, cloth);
		any = any || self->carries;
	}
	if (any)
		_lrg_cloth_set_passes (cloth, passes_body, people);
}

gboolean
_lrg_flesh_component_push_cloth (LrgWorld3D *world,
                                 LrgCloth   *cloth)
{
	GPtrArray *people = g_object_get_data (G_OBJECT (world), PEOPLE_KEY);
	gboolean   any = FALSE;
	guint      i;

	for (i = 0; people != NULL && i < people->len; i++)
	{
		LrgFleshComponent *self = g_ptr_array_index (people, i);

		if (self->ground == NULL)
			continue;
		_lrg_person_skin_push (self->ground, cloth);
		any = TRUE;
	}
	return any;
}

gboolean
_lrg_flesh_component_is_part (LrgFleshComponent *self,
                              guint              body)
{
	return is_part (body, self);
}

static gboolean
ensure_flesh (LrgFleshComponent *self)
{
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgPersonComponent *person = entity != NULL ? (LrgPersonComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT) : NULL;
	const LrgBonePose  *local;
	LrgBonePose         root;
	LrgRig             *rig;
	gfloat              velocity[3], mass = 75.0f;
	g_autoptr(GError)   error = NULL;

	if (person == NULL)
	{
		drop_flesh (self);
		return FALSE;
	}
	if (self->flesh != NULL && self->person == person)
	{
		/* somebody else came in their place */
		if (_lrg_person_component_peek (person, &local, &root, velocity) == self->rig || self->rig == NULL)
			return TRUE;
	}
	rig = _lrg_person_component_peek (person, &local, &root, velocity);
	if (rig == NULL)
		return self->flesh != NULL && self->person == person;
	drop_flesh (self);
	if (self->failed)
		return FALSE;
	g_object_get (person, "body-mass", &mass, NULL);
	self->looks = lrg_flesh_new (rig, self->build_mass > 0.0f ? self->build_mass : mass, self->female, &error);
	if (self->looks != NULL)
		self->bears = lrg_flesh_new (rig, self->build_mass > 0.0f ? self->build_mass : mass, self->female, &error);
	if (self->bears == NULL)
	{
		g_clear_object (&self->looks);
		self->failed = TRUE;
		g_warning ("flesh3d: %s", error->message);
		return FALSE;
	}
	self->flesh = self->looks;
	self->looks->is_own = self->bears->is_own = is_own;
	self->looks->own_data = self->bears->own_data = self;
	self->rig = rig;
	self->person = person;
	g_object_add_weak_pointer (G_OBJECT (person), (gpointer *) &self->person);
	self->palette = g_new0 (gfloat, 16 * lrg_rig_get_n_bones (rig));
	tell_settings (self);
	if (self->world != NULL && lrg_substance_part_is_on (G_OBJECT (entity), "soft"))
		lrg_flesh_set_soft_world (self->bears, lrg_soft_world_get_for_level (self->world));
	_lrg_person_component_set_skin (person, &skin_class, self);
	if (self->world != NULL)
	{
		GPtrArray *people = g_object_get_data (G_OBJECT (self->world), PEOPLE_KEY);

		if (people == NULL)
		{
			people = g_ptr_array_new ();
			g_object_set_data_full (G_OBJECT (self->world), PEOPLE_KEY, people, (GDestroyNotify) g_ptr_array_unref);
		}
		g_ptr_array_add (people, self);
	}
	if (self->past != NULL)
	{
		if (!lrg_flesh_load (self->looks, self->past, &error) || !lrg_flesh_load (self->bears, self->past, &error))
			g_warning ("flesh3d: %s", error->message);
		else
			self->kept = TRUE;
		g_clear_pointer (&self->past, g_bytes_unref);
	}
	return TRUE;
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgFleshComponent  *self = LRG_FLESH_COMPONENT (client);
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgLivingComponent *living;
	LrgLivingBody      *body;
	LrgRagdoll         *ragdoll;

	(void) physics;
	if (entity == NULL || !ask (self) || !lrg_entity3d_is_active_in_hierarchy (entity))
	{
		if (self->flesh != NULL)
			drop_flesh (self);
		return;
	}
	if (!ensure_flesh (self))
		return;
	living = (LrgLivingComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_LIVING_COMPONENT);
	body = living != NULL ? lrg_living_component_get_body (living) : NULL;
	ragdoll = body != NULL ? lrg_living_body_get_ragdoll (body) : lrg_person_component_get_ragdoll (self->person);
	if (ragdoll != NULL && lrg_ragdoll_get_world (ragdoll) == NULL)
		ragdoll = NULL;
	pass_on (self, ragdoll != NULL);
	lrg_flesh_set_ragdoll (self->bears, ragdoll);
	if (!self->physical)
		return;
	tell_tension (self, body, body == NULL, dt);
	lrg_flesh_step (self->flesh, NULL, 0, NULL, dt);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	(void) old_physics;
	(void) new_physics;
	drop_flesh (LRG_FLESH_COMPONENT (client));
}

static const LrgPhysicsClientClass flesh_client = {
	client_physics_changed,
	client_pre_step,
	NULL,
	NULL
};

/* ==========================================================================
 * What is seen
 * ========================================================================== */

/* after the animation */
static void
skin_moved (LrgPersonComponent *person,
            gfloat              delta,
            gpointer            data)
{
	LrgFleshComponent *self = data;
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	guint              n;

	self->unseen += delta;
	if (self->flesh == NULL || entity == NULL || delta <= 0.0f)
		return;
	if (!self->physical && !self->carried && (self->unseen > UNSEEN || self->distance > self->settings[SAYS_FAR]))
	{
		if (self->unseen - delta <= UNSEEN)
			lrg_flesh_settle (self->flesh);
	}
	else if (!self->physical && read_palette (self, &n))
	{
		tell_tension (self, NULL, FALSE, delta);
		lrg_flesh_step (self->flesh, self->palette, n, self->world != NULL ? lrg_world3d_get_physics (self->world) : NULL, delta);
	}
	if (self->ground != NULL && read_palette (self, &n))
	{
		_lrg_person_skin_pose (self->ground, self->palette, n, delta);
		self->posed_at = self->world != NULL ? lrg_world3d_get_fixed_time (self->world) : 0.0;
	}
}

/* before a picture */
static void
skin_shown (LrgPersonComponent *person,
            GrlModel           *drawn,
            guint               number,
            gfloat              distance,
            gpointer            data)
{
	LrgFleshComponent *self = data;
	SkinLevel         *level = &self->levels[MIN (number, LRG_PERSON_LEVELS - 1u)];
	Model             *model = drawn != NULL ? (Model *) grl_model_get_handle (drawn) : NULL;
	const gboolean     moves = self->physical || distance <= self->settings[SAYS_FAR];
	gboolean           quiet;
	guint              i, v, k;

	self->unseen = 0.0f;
	self->distance = distance;
	if (self->flesh == NULL || model == NULL)
		return;
	if (level->model != drawn)
	{
		/* one that stays as it was made needs no list of what moves */
		forget_level (level);
		level->model = g_object_ref (drawn);
		level->meshes = g_array_new (FALSE, FALSE, sizeof (SkinMesh));
		g_array_set_clear_func (level->meshes, skin_mesh_clear);
		for (i = 0; (moves || self->swell > 0.0f) && i < (guint) model->meshCount; i++)
			bind_mesh (self, &model->meshes[i], (gint) i, level->meshes);
		level->quiet = self->swell <= 0.0f;
	}
	quiet = !moves || lrg_flesh_is_quiet (self->flesh);
	/* at rest it is drawn once more, and then stays */
	if (quiet && level->quiet)
		return;
	for (i = 0; i < level->meshes->len; i++)
	{
		SkinMesh *it = &g_array_index (level->meshes, SkinMesh, i);
		Mesh     *mesh = &model->meshes[it->mesh];

		_lrg_flesh_move (self->flesh, it->rest, it->who, it->share, it->moved, it->n, self->swell);
		for (v = 0; v < it->n; v++)
			memcpy (mesh->vertices + 3 * it->place[v], it->moved + 3 * v, 3 * sizeof (gfloat));
		if (distance <= self->settings[SAYS_NEAR] || quiet)
		{
			g_autofree gfloat *flat = g_new (gfloat, 3 * it->n);

			sum_faces (it, it->moved, flat);
			for (v = 0; v < it->n; v++)
			{
				/* as much as the faces round it turned, so that seams stay unseen */
				const gfloat *was = it->flat + 3 * v, *now = flat + 3 * v, *n = it->normals + 3 * v;
				const gfloat  a = sqrtf (was[0] * was[0] + was[1] * was[1] + was[2] * was[2]);
				const gfloat  b = sqrtf (now[0] * now[0] + now[1] * now[1] + now[2] * now[2]);
				gfloat        out[3], l = 0.0f;

				for (k = 0; k < 3; k++)
				{
					out[k] = n[k] + (a > 0.0f && b > 0.0f ? now[k] / b - was[k] / a : 0.0f);
					l += out[k] * out[k];
				}
				l = sqrtf (l);
				for (k = 0; k < 3 && l > 1e-6f; k++)
					mesh->normals[3 * it->place[v] + k] = out[k] / l;
			}
		}
		_lrg_skinned_model_component_mesh_changed (_lrg_person_component_get_model (person), drawn, it->mesh);
	}
	level->quiet = quiet;
}

/* ==========================================================================
 * With the world
 * ========================================================================== */

static void
lrg_flesh_component_world_entered (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	LrgFleshComponent *self = LRG_FLESH_COMPONENT (component);

	self->world = world;
	self->failed = FALSE;
	self->generation = G_MAXUINT64;
	/* after the living body, wherever that is in the file */
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT + 1, &flesh_client);
}

static void
lrg_flesh_component_world_exited (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	LrgFleshComponent *self = LRG_FLESH_COMPONENT (component);

	drop_flesh (self);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->world = NULL;
}

/* a level without physics has people too */
static void
lrg_flesh_component_update (LrgComponent *component,
                            gfloat        delta)
{
	LrgFleshComponent *self = LRG_FLESH_COMPONENT (component);

	(void) delta;
	if (self->world == NULL || lrg_world3d_get_physics (self->world) != NULL)
		return;
	if (ask (self))
		(void) ensure_flesh (self);
	else if (self->flesh != NULL)
		drop_flesh (self);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_flesh_component_dispose (GObject *object)
{
	LrgFleshComponent *self = LRG_FLESH_COMPONENT (object);

	drop_flesh (self);
	g_clear_pointer (&self->past, g_bytes_unref);
	g_clear_pointer (&self->save_id, g_free);
	G_OBJECT_CLASS (lrg_flesh_component_parent_class)->dispose (object);
}

static void
lrg_flesh_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgFleshComponent *self = LRG_FLESH_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_FEMALE:     g_value_set_float (value, self->female); break;
	case PROP_BUILD_MASS: g_value_set_float (value, self->build_mass); break;
	case PROP_SWELL:      g_value_set_float (value, self->swell); break;
	case PROP_TENSION:    g_value_set_float (value, self->tension); break;
	case PROP_PRESSED:
	{
		gfloat most = 0.0f;
		guint  i;

		for (i = 0; self->flesh != NULL && i < self->flesh->n; i++)
			if (self->flesh->pads[i].touches)
				most = MAX (most, 1.0f - self->flesh->pads[i].left);
		g_value_set_float (value, most);
		break;
	}
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_flesh_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgFleshComponent *self = LRG_FLESH_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_FEMALE:
		if (!isfinite (g_value_get_float (value)))
			return;
		self->female = g_value_get_float (value);
		break;
	case PROP_BUILD_MASS:
		if (!isfinite (g_value_get_float (value)))
			return;
		self->build_mass = g_value_get_float (value);
		break;
	case PROP_SWELL:
		if (!isfinite (g_value_get_float (value)))
			return;
		self->swell = g_value_get_float (value);
		break;
	case PROP_TENSION:
		if (isfinite (g_value_get_float (value)))
			self->tension = g_value_get_float (value);
		return;
	default:              G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	/* somebody of another build: made with the next step */
	self->failed = FALSE;
	drop_flesh (self);
}

static void
lrg_flesh_component_class_init (LrgFleshComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_flesh_component_dispose;
	object_class->get_property = lrg_flesh_component_get_property;
	object_class->set_property = lrg_flesh_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_flesh_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_flesh_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->update = lrg_flesh_component_update;

	/**
	 * LrgFleshComponent:female:
	 *
	 * Where their fat is: 0 as on men, 1 as on women.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FEMALE] = g_param_spec_float ("female", NULL, "0: fat as on men, 1: as on women", 0.0f, 1.0f, 0.5f, rw);
	/**
	 * LrgFleshComponent:build-mass:
	 *
	 * Kilograms: as fat as people of their height and this mass are; 0 for
	 * #LrgPersonComponent:body-mass.
	 *
	 * Since: 0.45
	 */
	properties[PROP_BUILD_MASS] = g_param_spec_float ("build-mass", NULL, "As fat as somebody of so many kg; 0: of their own", 0.0f, 1000.0f, 0.0f, rw);
	/**
	 * LrgFleshComponent:swell:
	 *
	 * 1 draws somebody whose mesh was made for a mean build, 75 kg at 1.76 m, as much fatter
	 * or thinner as they are; 0 for a mesh that looks so already.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SWELL] = g_param_spec_float ("swell", NULL, "Drawn as fat as they are; 0: the mesh is", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgFleshComponent:tension:
	 *
	 * How tense all muscles are, 0 to 1; less than 0: as hard as those of a
	 * #LrgLivingComponent work, and nothing of somebody limp.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TENSION] = g_param_spec_float ("tension", NULL, "How tense their muscles are (-1: as they work)", -1.0f, 1.0f, -1.0f, rw);
	/**
	 * LrgFleshComponent:pressed:
	 *
	 * The most of its thickness that any of it has lost, 0 to 1.
	 *
	 * Since: 0.45
	 */
	properties[PROP_PRESSED] = g_param_spec_float ("pressed", NULL, "Share of its thickness that is gone somewhere", 0.0f, 1.0f, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);
	learn_about_flesh ();
}

static void
lrg_flesh_component_init (LrgFleshComponent *self)
{
	guint i;

	self->female = 0.5f;
	self->tension = -1.0f;
	self->generation = G_MAXUINT64;
	self->unseen = 2.0f * UNSEEN;
	self->beds_at = -1.0;
	for (i = 0; i < N_SAYS; i++)
		self->settings[i] = (gfloat) says[i].real;
}

LrgFleshComponent *
lrg_flesh_component_new (void)
{
	return g_object_new (LRG_TYPE_FLESH_COMPONENT, NULL);
}

LrgFlesh *
lrg_flesh_component_get_flesh (LrgFleshComponent *self)
{
	g_return_val_if_fail (LRG_IS_FLESH_COMPONENT (self), NULL);
	return self->flesh;
}

gboolean
lrg_flesh_component_hit (LrgFleshComponent *self,
                         const gfloat      *at,
                         const gfloat      *impulse)
{
	const gfloat *palette, *m;
	LrgEntity3D  *entity;
	gfloat        least = G_MAXFLOAT, place[3] = { 0.0f, 0.0f, 0.0f }, push[3] = { 0.0f, 0.0f, 0.0f };
	guint         n, i, k;

	g_return_val_if_fail (LRG_IS_FLESH_COMPONENT (self), FALSE);
	g_return_val_if_fail (at != NULL && impulse != NULL, FALSE);
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	palette = self->person != NULL ? _lrg_person_component_get_palette (self->person, &n) : NULL;
	m = entity != NULL ? lrg_entity3d_peek_world_matrix (entity) : NULL;
	if (self->flesh == NULL || palette == NULL || m == NULL)
		return FALSE;
	/* the nearest column, where it is now */
	for (i = 0; i < self->flesh->n; i++)
	{
		const FleshPad *pad = &self->flesh->pads[i];
		const gfloat   *b = palette + 16 * pad->bone;
		gfloat          in[3], out[3], d = 0.0f;

		for (k = 0; k < 3; k++)
			in[k] = b[k] * pad->rest[0] + b[4 + k] * pad->rest[1] + b[8 + k] * pad->rest[2] + b[12 + k];
		for (k = 0; k < 3; k++)
		{
			out[k] = m[k] * in[0] + m[4 + k] * in[1] + m[8 + k] * in[2] + m[12 + k];
			d += (out[k] - at[k]) * (out[k] - at[k]);
		}
		if (d < least)
		{
			gfloat turned[3];

			least = d;
			memcpy (place, pad->rest, sizeof place);
			for (k = 0; k < 3; k++)
				turned[k] = m[4 * k] * impulse[0] + m[4 * k + 1] * impulse[1] + m[4 * k + 2] * impulse[2];
			for (k = 0; k < 3; k++)
				push[k] = b[4 * k] * turned[0] + b[4 * k + 1] * turned[1] + b[4 * k + 2] * turned[2];
		}
	}
	/* a finger or the forehead has none */
	if (least > 0.12f * 0.12f)
		return FALSE;
	/* a hit may be what makes physics take them */
	lrg_flesh_hit (self->flesh, place, push);
	if (!self->physical)
		lrg_flesh_hit (self->bears, place, push);
	return TRUE;
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

GBytes *
lrg_flesh_component_save (LrgFleshComponent *self)
{
	g_return_val_if_fail (LRG_IS_FLESH_COMPONENT (self), NULL);
	if (self->flesh != NULL)
		return lrg_flesh_save (self->flesh);
	return self->past != NULL ? g_bytes_ref (self->past) : g_bytes_new_static ("", 0);
}

gboolean
lrg_flesh_component_load (LrgFleshComponent  *self,
                          GBytes             *data,
                          GError            **error)
{
	g_return_val_if_fail (LRG_IS_FLESH_COMPONENT (self), FALSE);
	g_return_val_if_fail (data != NULL, FALSE);
	g_clear_pointer (&self->past, g_bytes_unref);
	if (g_bytes_get_size (data) == 0)
	{
		if (self->flesh != NULL)
		{
			lrg_flesh_settle (self->looks);
			lrg_flesh_settle (self->bears);
		}
		return TRUE;
	}
	if (self->flesh != NULL)
	{
		self->kept = lrg_flesh_load (self->looks, data, error) && lrg_flesh_load (self->bears, data, error);
		return self->kept;
	}
	self->past = g_bytes_ref (data);
	return TRUE;
}

static const gchar *
lrg_flesh_component_get_save_id (LrgSaveable *saveable)
{
	LrgFleshComponent *self = LRG_FLESH_COMPONENT (saveable);

	return _lrg_make_save_id (LRG_COMPONENT (self), "flesh", &self->save_id);
}

static gboolean
lrg_flesh_component_write (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgFleshComponent *self = LRG_FLESH_COMPONENT (saveable);

	(void) error;
	/* one that is at rest has nothing to tell */
	if (self->past != NULL || (self->flesh != NULL && !lrg_flesh_is_quiet (self->flesh)))
	{
		g_autoptr(GBytes)  bytes = lrg_flesh_component_save (self);
		gsize              size;
		const guchar      *data = g_bytes_get_data (bytes, &size);
		g_autofree gchar  *text = g_base64_encode (data, size);

		lrg_save_context_write_string (context, "past", text);
	}
	return TRUE;
}

static gboolean
lrg_flesh_component_read (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	const gchar       *text = lrg_save_context_read_string (context, "past", NULL);
	g_autoptr(GBytes)  bytes = NULL;
	gsize              size = 0;
	guchar            *data = text != NULL ? g_base64_decode (text, &size) : NULL;

	bytes = data != NULL ? g_bytes_new_take (data, size) : g_bytes_new_static ("", 0);
	return lrg_flesh_component_load (LRG_FLESH_COMPONENT (saveable), bytes, error);
}

static void
lrg_flesh_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_flesh_component_get_save_id;
	iface->save = lrg_flesh_component_write;
	iface->load = lrg_flesh_component_read;
}
