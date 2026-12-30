/* lrg-condition-look.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a condition looks like, and a skin over the mesh of a thing that shows it: the
 * mesh once more, a hair further out, with a picture in which each pixel knows its spot.
 * The look of the thing itself, its materials and textures, is not touched.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <graylib.h>

#include "lrg-ageing-component.h"
#include "lrg-blood.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "lrg-condition-look-private.h"
#include "lrg-condition-private.h"
#include "lrg-substance-library.h"
#include "lrg-substance-parts.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-material.h"
#include "../graphics/lrg-uv-unwrap.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"

G_DEFINE_BOXED_TYPE (LrgConditionLook, lrg_condition_look, lrg_condition_look_copy, lrg_condition_look_free)

GType
lrg_condition_shows_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GFlagsValue values[] = {
			{ LRG_CONDITION_SHOWS_NOTHING, "LRG_CONDITION_SHOWS_NOTHING", "nothing" },
			{ LRG_CONDITION_SHOWS_WATER, "LRG_CONDITION_SHOWS_WATER", "water" },
			{ LRG_CONDITION_SHOWS_LAYERS, "LRG_CONDITION_SHOWS_LAYERS", "layers" },
			{ LRG_CONDITION_SHOWS_RUST, "LRG_CONDITION_SHOWS_RUST", "rust" },
			{ LRG_CONDITION_SHOWS_CHAR, "LRG_CONDITION_SHOWS_CHAR", "char" },
			{ LRG_CONDITION_SHOWS_FILM, "LRG_CONDITION_SHOWS_FILM", "film" },
			{ LRG_CONDITION_SHOWS_ALL, "LRG_CONDITION_SHOWS_ALL", "all" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_flags_register_static ("LrgConditionShows", values));
	}
	return type;
}

LrgConditionLook *
lrg_condition_look_copy (const LrgConditionLook *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_condition_look_free (LrgConditionLook *self)
{
	g_free (self);
}

/* ==========================================================================
 * One spot
 * ========================================================================== */

void
lrg_condition_look_put (LrgConditionLook *self,
                        const gfloat     *color,
                        gdouble           hides,
                        gdouble           roughness)
{
	gfloat over;
	gfloat all;
	guint  i;

	g_return_if_fail (self != NULL && color != NULL);
	if (!(hides > 0.0))
		return;
	over = (gfloat) MIN (hides, 1.0);
	all = over + self->color[3] * (1.0f - over);
	for (i = 0; i < 3; i++)
		self->color[i] = (CLAMP (color[i], 0.0f, 1.0f) * over + self->color[i] * self->color[3] * (1.0f - over)) / all;
	self->roughness = ((gfloat) CLAMP (roughness, 0.0, 1.0) * over + self->roughness * self->color[3] * (1.0f - over)) / all;
	self->metallic *= self->color[3] * (1.0f - over) / all;
	self->color[3] = all;
}

/* The mean at a spot, or, of one record of the whole thing, what it is where it is. */
static gdouble
amount_at (const LrgCondition *condition,
           LrgConditionKinds  *kinds,
           const gchar        *name,
           guint               cell,
           gdouble            *out_cover)
{
	const gint at = lrg_condition_kinds_find_channel (kinds, name);

	*out_cover = 1.0;
	if (at < 0)
		return 0.0;
	if (lrg_condition_get_detail (condition) > 1)
		return lrg_condition_get_at (condition, (guint) at, cell);
	*out_cover = CLAMP (lrg_condition_get_cover (condition, (guint) at), 1e-3, 1.0);
	return lrg_condition_get (condition, (guint) at) / *out_cover;
}

/* m: how deep one sees that something is wet (a guess) */
#define SEEN_DEEP 3e-4

/* What lies on things: colour, kg/m2 that hide two thirds, how rough it is when it is dry
 * (guesses; the colours of dust and mud are those of dry and wet soil) */
static const struct
{
	const gchar *name;
	gfloat       color[3];
	gfloat       covers;
	gfloat       rough;
	gfloat       most;
} coats[] = {
	{ "dust", { 0.62f, 0.56f, 0.47f }, 0.03f, 1.0f, 1.0f },
	{ "mud", { 0.33f, 0.25f, 0.17f }, 0.15f, 0.95f, 1.0f },
	{ "blood", { 0.27f, 0.03f, 0.02f }, 0.04f, 0.6f, 1.0f },      /* its colour is that of the wounds: blood_coat() */
	{ "oil", { 0.10f, 0.08f, 0.05f }, 0.02f, 0.15f, 0.45f },
	{ "soot", { 0.03f, 0.03f, 0.03f }, 0.004f, 1.0f, 1.0f },
	{ "salt", { 0.90f, 0.90f, 0.88f }, 0.06f, 0.9f, 0.9f },
	{ "rust-stain", { 0.45f, 0.23f, 0.11f }, 0.004f, 0.9f, 0.85f }
};

/* Blood on a thing has the colour that it has on people and floors.  A layer is what is
 * left when it is dry, a fifth of what it was.  How old it is a layer does not know: being
 * dry darkens it, and no more. */
static void
blood_coat (LrgConditionLook *self,
            LrgWoundSettings *settings,
            LrgSubstance     *substance,
            gdouble           amount,
            gdouble           wet)
{
	const gdouble fresh = 5.0 * amount;
	gfloat        under[4] = { 0.3f, 0.3f, 0.3f, 1.0f };
	gfloat        color[3];
	guint         i;

	if (settings != NULL && (lrg_wound_settings_get_level (settings) == LRG_WOUND_LEVEL_NONE || g_strcmp0 (lrg_wound_settings_get_color (settings), "dust") == 0))
		return;
	if (substance != NULL)
		(void) lrg_substance_get_color (substance, lrg_substance_property_find ("color"), under);
	for (i = 0; i < 3; i++)
		under[i] = under[i] <= 0.04045f ? under[i] / 12.92f : powf ((under[i] + 0.055f) / 1.055f, 2.4f);
	lrg_blood_get_color (settings, fresh, wet, 0.0, under, color);
	for (i = 0; i < 3; i++)
		color[i] = color[i] <= 0.0031308f ? 12.92f * color[i] : 1.055f * powf (color[i], 1.0f / 2.4f) - 0.055f;
	/* covers as on a floor, shines as there */
	lrg_condition_look_put (self, color, 1.0 - exp (-50.0 * fresh), 0.62 - 0.54 * CLAMP ((wet - 0.25) / 0.6, 0.0, 1.0));
}

void
lrg_condition_look_init (LrgConditionLook   *self,
                         const LrgCondition *condition,
                         LrgSubstance       *substance,
                         guint               cell,
                         LrgConditionShows   shows)
{
	lrg_condition_look_init_with_blood (self, condition, substance, cell, shows, NULL);
}

void
lrg_condition_look_init_with_blood (LrgConditionLook   *self,
                                    const LrgCondition *condition,
                                    LrgSubstance       *substance,
                                    guint               cell,
                                    LrgConditionShows   shows,
                                    LrgWoundSettings   *blood)
{
	static const gfloat black[3] = { 0.0f, 0.0f, 0.0f };
	LrgConditionKinds  *kinds;
	gdouble             cover;
	gdouble             v;
	guint               i;

	g_return_if_fail (self != NULL && condition != NULL);
	memset (self, 0, sizeof *self);
	self->roughness = 1.0f;
	kinds = _lrg_condition_get_kinds (condition);
	if (shows & LRG_CONDITION_SHOWS_WATER)
	{
		gdouble full = 0.0;

		if (substance != NULL)
			full = lrg_substance_get (substance, lrg_substance_property_find ("water-capacity")) * lrg_substance_get (substance, lrg_substance_property_find ("density")) * SEEN_DEEP;
		/* what is full lets light in to where it is taken, two fifths come back, as wet cloth
		 * in surface-drops3d; the first drops darken most */
		v = amount_at (condition, kinds, LRG_CONDITION_WATER, cell, &cover);
		if (v > 0.0 && full > 0.0)
			lrg_condition_look_put (self, black, cover * 0.58 * (1.0 - exp (-3.0 * v / full)), 0.55);
	}
	if (shows & LRG_CONDITION_SHOWS_RUST)
	{
		gfloat  fresh[4] = { 0.50f, 0.25f, 0.11f, 1.0f };
		gfloat  old[4] = { 0.29f, 0.16f, 0.11f, 1.0f };
		/* what no file says is no iron: a dull skin, as an ageing3d has it */
		const gfloat dull[4] = { 0.62f, 0.63f, 0.64f, 1.0f };
		gfloat       color[3];
		gdouble      turns = 2e-5;

		v = amount_at (condition, kinds, LRG_CONDITION_RUST, cell, &cover);
		if (v > 0.0)
		{
			gdouble by;

			if (substance != NULL)
			{
				if (!lrg_substance_get_color (substance, lrg_substance_property_find ("rust-color"), fresh))
					memcpy (fresh, dull, sizeof fresh);
				if (!lrg_substance_get_color (substance, lrg_substance_property_find ("old-rust-color"), old))
					memcpy (old, fresh, sizeof old);
				by = lrg_substance_get (substance, lrg_substance_property_find ("rust-turns"));
				turns = by > 0.0 && isfinite (by) ? by : turns;
			}
			by = 1.0 - exp (-v / turns);
			for (i = 0; i < 3; i++)
				color[i] = fresh[i] + (gfloat) by * (old[i] - fresh[i]);
			/* 5 um of steel are 10 to 15 of rust, and nothing is bright any more */
			lrg_condition_look_put (self, color, cover * (1.0 - exp (-v / 5e-6)), 0.92);
		}
	}
	if (shows & LRG_CONDITION_SHOWS_CHAR)
	{
		static const gfloat coal[3] = { 0.045f, 0.04f, 0.038f };

		v = amount_at (condition, kinds, LRG_CONDITION_CHAR, cell, &cover);
		lrg_condition_look_put (self, coal, cover * (1.0 - exp (-MAX (v, 0.0) / 2e-4)), 0.9);
	}
	for (i = 0; (shows & (LRG_CONDITION_SHOWS_LAYERS | LRG_CONDITION_SHOWS_RUST)) && i < lrg_condition_get_n_layers (condition); i++)
	{
		const LrgConditionLayerKind *kind;
		guint                        which;
		gdouble                      wet;
		guint                        k;

		v = lrg_condition_get_layer (condition, i, (gint) cell, &which, &wet);
		kind = lrg_condition_kinds_get_layer (kinds, which);
		for (k = 0; kind != NULL && v > 0.0 && k < G_N_ELEMENTS (coats); k++)
		{
			gfloat color[3];
			guint  c;

			if (!g_str_equal (kind->name, coats[k].name) || !(shows & (k + 1u == G_N_ELEMENTS (coats) ? LRG_CONDITION_SHOWS_RUST : LRG_CONDITION_SHOWS_LAYERS)))
				continue;
			if (g_str_equal (coats[k].name, "blood"))
			{
				blood_coat (self, blood, substance, v, wet);
				continue;
			}
			for (c = 0; c < 3; c++)
				color[c] = coats[k].color[c] * (gfloat) (1.0 - 0.35 * wet);
			lrg_condition_look_put (self, color, coats[k].most * (1.0 - exp (-v / coats[k].covers)), coats[k].rough + (0.2 - coats[k].rough) * wet);
		}
	}
	if (shows & LRG_CONDITION_SHOWS_FILM)
	{
		/* a film that stands on it shines, and darkens what it lies on a little */
		v = amount_at (condition, kinds, LRG_CONDITION_FILM, cell, &cover);
		lrg_condition_look_put (self, black, cover * 0.25 * (1.0 - exp (-MAX (v, 0.0) / 0.05)), 0.05);
	}
}

/* ==========================================================================
 * What is shown
 * ========================================================================== */

LrgConditionShows
_lrg_condition_shows_of (LrgEntity3D *entity,
                         gboolean     shows,
                         gfloat      *strength)
{
	static const struct
	{
		const gchar       *part;
		LrgConditionShows  what;
	} parts[] = { { "soaking", LRG_CONDITION_SHOWS_WATER | LRG_CONDITION_SHOWS_FILM | LRG_CONDITION_SHOWS_LAYERS }, { "decay", LRG_CONDITION_SHOWS_RUST }, { "heat", LRG_CONDITION_SHOWS_CHAR } };
	/* Who draws a part of it by itself: films and beads near the player are the drops', what
	 * is in the material and what has dried on it is not; things that age; wounds. */
	static const struct
	{
		const gchar       *type;
		LrgConditionShows  what;
	} others[] = { { "LrgSurfaceDropsComponent", LRG_CONDITION_SHOWS_FILM }, { "LrgAgeingComponent", LRG_CONDITION_SHOWS_RUST | LRG_CONDITION_SHOWS_CHAR },
		           { "LrgWoundComponent", LRG_CONDITION_SHOWS_WATER | LRG_CONDITION_SHOWS_FILM | LRG_CONDITION_SHOWS_LAYERS } };
	LrgConditionShows out = LRG_CONDITION_SHOWS_NOTHING;
	guint             i;

	*strength = shows ? 1.0f : 0.0f;
	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		gdouble by;

		if (!lrg_substance_part_is_on (G_OBJECT (entity), parts[i].part))
			continue;
		by = lrg_substance_part_get_setting (G_OBJECT (entity), parts[i].part, "shows");
		if (!(by > 0.0) && !shows)
			continue;
		*strength = MAX (*strength, (gfloat) MIN (by, 1.0));
		out |= parts[i].what;
	}
	for (i = 0; out != 0 && i < G_N_ELEMENTS (others); i++)
	{
		const GType type = g_type_from_name (others[i].type);

		LrgComponent *it = type != 0 ? lrg_entity3d_get_component (entity, type) : NULL;
		gboolean      tints = TRUE;

		if (it == NULL)
			continue;
		/* one that ages colours the thing itself only when it is told to */
		if (LRG_IS_AGEING_COMPONENT (it))
			g_object_get (it, "tints", &tints, NULL);
		if (tints)
			out &= ~others[i].what;
	}
	return out;
}

LrgMeshData *
_lrg_condition_mesh_of (LrgEntity3D *entity)
{
	LrgComponent             *drawn = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	LrgMeshRendererComponent *looks = drawn != NULL ? LRG_MESH_RENDERER_COMPONENT (drawn) : NULL;
	const LrgMeshData        *mesh;
	GrlModel                 *model;
	g_autoptr(LrgUvMesh)      solid = NULL;
	gfloat                    params[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	gfloat                    size[3];
	gfloat                    radius, height, major, minor;

	if (looks == NULL)
		return NULL;
	mesh = lrg_mesh_renderer_component_get_mesh_data (looks);
	if (mesh != NULL)
		return lrg_mesh_data_copy (mesh);
	model = lrg_mesh_renderer_component_get_model (looks);
	if (model != NULL)
		return lrg_mesh_data_new_from_model (model, NULL);
	if (lrg_mesh_renderer_component_get_mesh_asset (looks) != NULL)
		return NULL;
	lrg_mesh_renderer_component_get_size (looks, size);
	g_object_get (looks, "radius", &radius, "height", &height, "major-radius", &major, "minor-radius", &minor, NULL);
	switch (lrg_mesh_renderer_component_get_primitive (looks))
	{
	case LRG_PRIMITIVE_CUBE:       params[0] = size[0]; params[1] = size[1]; params[2] = size[2]; break;
	case LRG_PRIMITIVE_PLANE:      params[0] = size[0]; params[1] = size[2]; break;
	case LRG_PRIMITIVE_UV_SPHERE:
	case LRG_PRIMITIVE_ICO_SPHERE:
	case LRG_PRIMITIVE_CIRCLE:     params[0] = radius; break;
	case LRG_PRIMITIVE_CYLINDER:
	case LRG_PRIMITIVE_CONE:       params[0] = radius; params[1] = height; break;
	case LRG_PRIMITIVE_TORUS:      params[0] = major; params[1] = minor; break;
	default:                       return NULL;
	}
	solid = lrg_uv_mesh_new_primitive (lrg_mesh_renderer_component_get_primitive (looks), params);
	return solid != NULL ? lrg_mesh_data_new_from_uv_mesh (solid) : NULL;
}

/* ==========================================================================
 * The skin
 * ========================================================================== */

/* s between two pictures of one thing */
#define EVERY   0.2
/* m that it lies above the thing */
#define ABOVE   6e-4f
#define NOWHERE G_MAXUINT32

struct _ConditionSkin
{
	LrgEntity3D   *entity;       /* the skin itself, below the thing */
	gconstpointer  mesh;         /* of what it was made, only to compare */
	guint          corners;
	gboolean       failed;       /* there is no skin for that mesh: not before it is another one */
	guint          size;         /* pixels a side */
	guint32       *cells;        /* of each pixel, or NOWHERE */
	guint          n_cells;
	gfloat         grain;        /* m, of the clods it is broken into; 0 for a square a spot */
	guint32       *near;         /* with a grain: NEAR spots a pixel, NOWHERE after the last */
	gfloat        *share;        /* of each of those */
	guint8        *clod;         /* of each pixel: how much of a coat it takes to hide it */
	GrlTexture    *color;
	GrlTexture    *rough;
	LrgMaterial   *material;
	guint8        *was;          /* 4 a pixel: what was sent last */
	guint8        *pixels[2];
	gdouble        next;
	gboolean       seen;
	gconstpointer  window;       /* whose context its pictures are in */

	/* of a skin that bends, else NULL */
	gfloat        *rest;         /* 3 a corner */
	guint16       *joints;       /* 4 a corner */
	gfloat        *weights;
	guint          n_corners;
	gfloat        *bent;         /* the pose it was sent in, 16 a joint, in the frame of the thing */
	guint          n_bent;
};

static gint n_coats;             /* that there are */

static GQuark
coat_quark (void)
{
	return g_quark_from_static_string ("lrg-condition-coat");
}

gboolean
_lrg_condition_has_coats (void)
{
	return g_atomic_int_get (&n_coats) > 0;
}

gboolean
_lrg_condition_is_coat (GObject *material)
{
	return material != NULL && g_object_get_qdata (material, coat_quark ()) != NULL;
}

static void
skin_undo (ConditionSkin *self)
{
	/* those of a window that was closed went with it, and their names are others' now */
	if (self->window != _lrg_gpu_window_context ())
	{
		GrlTexture *mine[2] = { self->color, self->rough };
		guint       i;

		for (i = 0; i < 2; i++)
			if (mine[i] != NULL)
				((Texture2D *) grl_texture_get_handle (mine[i]))->id = 0;
	}
	if (self->material != NULL)
		(void) g_atomic_int_add (&n_coats, -1);
	if (self->entity != NULL)
	{
		LrgEntity3D *parent = lrg_entity3d_get_parent (self->entity);

		if (parent != NULL)
			(void) lrg_entity3d_remove_child (parent, self->entity);
	}
	g_clear_object (&self->entity);
	g_clear_object (&self->material);
	g_clear_object (&self->color);
	g_clear_object (&self->rough);
	g_clear_pointer (&self->rest, g_free);
	g_clear_pointer (&self->joints, g_free);
	g_clear_pointer (&self->weights, g_free);
	g_clear_pointer (&self->bent, g_free);
	self->n_bent = 0;
	g_clear_pointer (&self->cells, g_free);
	g_clear_pointer (&self->near, g_free);
	g_clear_pointer (&self->share, g_free);
	g_clear_pointer (&self->clod, g_free);
	g_clear_pointer (&self->was, g_free);
	g_clear_pointer (&self->pixels[0], g_free);
	g_clear_pointer (&self->pixels[1], g_free);
	self->mesh = NULL;
	self->failed = FALSE;
	self->seen = FALSE;
}

void
_lrg_condition_skin_free (ConditionSkin *self)
{
	if (self == NULL)
		return;
	skin_undo (self);
	g_free (self);
}

/* Spots that a pixel is a mixture of */
#define NEAR 4u

/* The spots of a surface by where they are, to find those near a place */
typedef struct
{
	GHashTable *first;           /* the key of a box -> 1 + the first spot in it */
	guint32    *next;            /* 1 + the next one of the same box, 0 for none */
	gfloat     *at;              /* 3 a spot */
	gfloat      box;             /* m, as far as a spot reaches */
} Spots;

static gpointer
box_key (gint x,
         gint y,
         gint z)
{
	/* boxes that share a key only cost time */
	return GUINT_TO_POINTER (lrg_hash_2d ((guint32) y, x, z) | 1u);
}

static void
spots_begin (Spots               *spots,
             LrgConditionSurface *surface)
{
	const guint n = lrg_condition_surface_get_n_cells (surface);
	guint       i;

	spots->first = g_hash_table_new (NULL, NULL);
	spots->next = g_new0 (guint32, n);
	spots->at = g_new0 (gfloat, (gsize) n * 3);
	spots->box = 1.7f * (gfloat) sqrt (MAX (lrg_condition_surface_get_area (surface), 1e-9) / MAX (n, 1u));
	for (i = 0; i < n; i++)
	{
		gfloat  *p = spots->at + (gsize) i * 3;
		gpointer key;

		(void) lrg_condition_surface_get_cell (surface, i, p, NULL);
		key = box_key ((gint) floorf (p[0] / spots->box), (gint) floorf (p[1] / spots->box), (gint) floorf (p[2] / spots->box));
		spots->next[i] = GPOINTER_TO_UINT (g_hash_table_lookup (spots->first, key));
		g_hash_table_insert (spots->first, key, GUINT_TO_POINTER (i + 1u));
	}
}

static void
spots_end (Spots *spots)
{
	g_hash_table_unref (spots->first);
	g_free (spots->next);
	g_free (spots->at);
}

/* What a pixel at @place is a mixture of; @fallback where no spot is that near. */
static void
spots_mix (const Spots  *spots,
           const gfloat *place,
           guint32       fallback,
           guint32      *near,
           gfloat       *share)
{
	const gint box[3] = { (gint) floorf (place[0] / spots->box), (gint) floorf (place[1] / spots->box), (gint) floorf (place[2] / spots->box) };
	gfloat     sum = 0.0f;
	guint      k;
	gint       way;

	for (k = 0; k < NEAR; k++)
	{
		near[k] = NOWHERE;
		share[k] = 0.0f;
	}
	for (way = 0; way < 27; way++)
	{
		guint32 at = GPOINTER_TO_UINT (g_hash_table_lookup (spots->first, box_key (box[0] + way % 3 - 1, box[1] + way / 3 % 3 - 1, box[2] + way / 9 - 1)));

		for (; at != 0; at = spots->next[at - 1u])
		{
			const gfloat *p = spots->at + (gsize) (at - 1u) * 3;
			const gfloat  d = (p[0] - place[0]) * (p[0] - place[0]) + (p[1] - place[1]) * (p[1] - place[1]) + (p[2] - place[2]) * (p[2] - place[2]);
			gfloat        w = 1.0f - d / (spots->box * spots->box);
			guint         least = 0;

			if (!(w > 0.0f))
				continue;
			w *= w;
			for (k = 0; k < NEAR && near[k] != at - 1u; k++)
				if (share[k] < share[least])
					least = k;
			/* two boxes with one key */
			if (k < NEAR || w <= share[least])
				continue;
			near[least] = at - 1u;
			share[least] = w;
		}
	}
	for (k = 0; k < NEAR; k++)
		sum += share[k];
	if (!(sum > 0.0f))
	{
		near[0] = fallback;
		share[0] = sum = 1.0f;
	}
	for (k = 0; k < NEAR; k++)
		share[k] /= sum;
}

/* Clods: 0 to 255, about as often each, the same at a place of a thing always */
static guint8
clod_at (const gfloat *place,
         gfloat        grain)
{
	const gdouble per = 1.0 / (gdouble) grain;
	/* two slanted planes, so that no side of a thing sees stripes */
	const gdouble u = ((gdouble) place[0] + 0.37 * (gdouble) place[1]) * per;
	const gdouble v = ((gdouble) place[2] + 0.81 * (gdouble) place[1]) * per;
	const gdouble w = ((gdouble) place[1] - 0.43 * (gdouble) place[0]) * per;
	const gdouble wide = 0.5 * (lrg_value_noise (71u, 0.31 * u, 0.31 * v) + lrg_value_noise (72u, 0.31 * w, 0.31 * v));
	const gdouble fine = 0.5 * (lrg_value_noise (73u, u, v) + lrg_value_noise (74u, w, u));
	const gdouble dust = 0.5 * (lrg_value_noise (75u, 2.7 * u, 2.7 * v) + lrg_value_noise (76u, 2.7 * w, 2.7 * u));

	return (guint8) (CLAMP (0.5 + 1.9 * (0.40 * wide + 0.38 * fine + 0.22 * dust - 0.5), 0.0, 1.0) * 255.0 + 0.5);
}

/* Which spot each pixel shows, and those just beside the triangles too. */
static void
find_cells (ConditionSkin       *self,
            LrgConditionSurface *surface,
            const gfloat        *at,
            const gfloat        *uv,
            const guint32       *indices,
            gsize                n_indices)
{
	const guint n = self->size;
	Spots       spots = { NULL, NULL, NULL, 0.0f };
	gsize       t;
	guint       round;

	self->cells = g_new (guint32, (gsize) n * n);
	memset (self->cells, 0xff, (gsize) n * n * sizeof (guint32));
	if (self->grain > 0.0f && surface != NULL)
	{
		spots_begin (&spots, surface);
		self->near = g_new (guint32, (gsize) n * n * NEAR);
		memset (self->near, 0xff, (gsize) n * n * NEAR * sizeof (guint32));
		self->share = g_new0 (gfloat, (gsize) n * n * NEAR);
		self->clod = g_malloc0 ((gsize) n * n);
	}
	for (t = 0; t + 2 < n_indices; t += 3)
	{
		const guint32 *c = indices + t;
		gfloat         p[3][2];
		gfloat         twice;
		gint           from[2];
		gint           to[2];
		gint           x;
		gint           y;
		guint          i;

		for (i = 0; i < 3; i++)
		{
			p[i][0] = uv[2 * c[i]] * n;
			p[i][1] = uv[2 * c[i] + 1] * n;
		}
		twice = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
		if (!(fabsf (twice) > 1e-12f))
			continue;
		for (i = 0; i < 2; i++)
		{
			from[i] = MAX ((gint) floorf (MIN (p[0][i], MIN (p[1][i], p[2][i]))) - 1, 0);
			to[i] = MIN ((gint) ceilf (MAX (p[0][i], MAX (p[1][i], p[2][i]))) + 1, (gint) n - 1);
		}
		for (y = from[1]; y <= to[1]; y++)
			for (x = from[0]; x <= to[0]; x++)
			{
				const gfloat q[2] = { (gfloat) x + 0.5f, (gfloat) y + 0.5f };
				gfloat       w[3];
				gfloat       place[3];

				w[1] = ((q[0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (q[1] - p[0][1])) / twice;
				w[2] = ((p[1][0] - p[0][0]) * (q[1] - p[0][1]) - (q[0] - p[0][0]) * (p[1][1] - p[0][1])) / twice;
				w[0] = 1.0f - w[1] - w[2];
				if (w[0] < 0.0f || w[1] < 0.0f || w[2] < 0.0f)
					continue;
				for (i = 0; i < 3; i++)
					place[i] = w[0] * at[3 * c[0] + i] + w[1] * at[3 * c[1] + i] + w[2] * at[3 * c[2] + i];
				i = (guint) y * n + (guint) x;
				if (self->near != NULL)
				{
					/* to look for the next one through all spots takes too long for so many pixels */
					self->cells[i] = 0;
					spots_mix (&spots, place, 0, self->near + (gsize) i * NEAR, self->share + (gsize) i * NEAR);
					self->clod[i] = clod_at (place, self->grain);
				}
				else
				{
					self->cells[i] = surface != NULL ? lrg_condition_surface_find_cell (surface, place) : 0;
				}
			}
	}
	if (spots.first != NULL)
		spots_end (&spots);
	/* the picture is read between pixels: those outside take what is next to them */
	for (round = 0; round < 2; round++)
	{
		g_autofree guint32 *old = g_memdup2 (self->cells, (gsize) n * n * sizeof (guint32));
		guint               x;
		guint               y;

		for (y = 0; y < n; y++)
			for (x = 0; x < n; x++)
			{
				static const gint way[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 } };
				guint             k;

				for (k = 0; k < 8 && self->cells[(gsize) y * n + x] == NOWHERE; k++)
				{
					const gint u = (gint) x + way[k][0], v = (gint) y + way[k][1];

					if (u >= 0 && v >= 0 && u < (gint) n && v < (gint) n)
					{
						const gsize from = (gsize) v * n + (guint) u;
						const gsize to = (gsize) y * n + x;

						self->cells[to] = old[from];
						if (self->near != NULL && old[from] != NOWHERE)
						{
							memcpy (self->near + to * NEAR, self->near + from * NEAR, NEAR * sizeof (guint32));
							memcpy (self->share + to * NEAR, self->share + from * NEAR, NEAR * sizeof (gfloat));
							self->clod[to] = self->clod[from];
						}
					}
				}
			}
	}
}

/* A pixel of a coat with a grain: between spots, and only where a clod is. */
static void
mix_look (const ConditionSkin    *self,
          gsize                   pixel,
          const LrgConditionLook *looks,
          guint                   n,
          LrgConditionLook       *out)
{
	const guint32 *near = self->near + pixel * NEAR;
	const gfloat  *share = self->share + pixel * NEAR;
	const gfloat   clod = (gfloat) self->clod[pixel] / 255.0f;
	gfloat         hides = 0.0f;
	gfloat         grey;
	guint          k;
	guint          j;

	memset (out, 0, sizeof *out);
	for (k = 0; k < NEAR; k++)
	{
		const LrgConditionLook *spot;
		gfloat                  w;

		if (near[k] == NOWHERE)
			continue;
		spot = &looks[MIN (near[k], n - 1u)];
		w = share[k] * spot->color[3];
		for (j = 0; j < 3; j++)
			out->color[j] += w * spot->color[j];
		out->roughness += w * spot->roughness;
		out->metallic += w * spot->metallic;
		hides += w;
	}
	if (!(hides > 1e-4f))
		return;
	for (j = 0; j < 3; j++)
		/* thicker is darker in its cracks */
		out->color[j] *= (1.12f - 0.24f * clod) / hides;
	/* light goes back and forth between clods and comes out greyer (a guess) */
	grey = 0.30f * out->color[0] + 0.59f * out->color[1] + 0.11f * out->color[2];
	for (j = 0; j < 3; j++)
		out->color[j] = CLAMP (0.38f * out->color[j] + 0.62f * grey, 0.0f, 1.0f);
	out->roughness /= hides;
	out->metallic /= hides;
	/* all of it where it hides all, nothing where there is nothing, clods between */
	out->color[3] = CLAMP ((1.35f * hides - clod) / 0.35f, 0.0f, 1.0f);
}

static GrlTexture *
make_picture (guint         size,
              const guint8 *pixels)
{
	g_autoptr(GrlImage) image = grl_image_new_from_pixels ((gint) size, (gint) size, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	GrlTexture         *texture = image != NULL ? grl_texture_new_from_image (image) : NULL;

	if (texture != NULL)
	{
		grl_texture_set_filter (texture, GRL_TEXTURE_FILTER_BILINEAR);
		grl_texture_set_wrap (texture, GRL_TEXTURE_WRAP_CLAMP);
	}
	return texture;
}

/* Laying out has cut corners in two: each goes with the joints of the one it was. */
static void
take_joints (ConditionSkin     *self,
             const LrgMeshData *mesh,
             const gfloat      *at,
             guint              n)
{
	const guint16         *joints = lrg_mesh_data_get_joints (mesh, NULL);
	const gfloat          *weights = lrg_mesh_data_get_weights (mesh, NULL);
	const gfloat          *was = lrg_mesh_data_get_positions (mesh, NULL);
	const guint            m = lrg_mesh_data_get_n_vertices (mesh);
	g_autoptr(GHashTable)  places = NULL;
	guint                  i, k;

	if (joints == NULL || weights == NULL)
		return;
	places = g_hash_table_new_full (g_bytes_hash, g_bytes_equal, (GDestroyNotify) g_bytes_unref, NULL);
	for (i = 0; i < m; i++)
		g_hash_table_insert (places, g_bytes_new_static (was + (gsize) i * 3, 3 * sizeof (gfloat)), GUINT_TO_POINTER (i));
	self->n_corners = n;
	self->joints = g_new0 (guint16, (gsize) n * 4);
	self->weights = g_new0 (gfloat, (gsize) n * 4);
	for (i = 0; i < n; i++)
	{
		g_autoptr(GBytes) here = g_bytes_new_static (at + (gsize) i * 3, 3 * sizeof (gfloat));
		const guint       from = GPOINTER_TO_UINT (g_hash_table_lookup (places, here));

		for (k = 0; k < 4; k++)
		{
			self->joints[(gsize) i * 4 + k] = joints[(gsize) from * 4 + k];
			self->weights[(gsize) i * 4 + k] = weights[(gsize) from * 4 + k];
		}
	}
}

/* FALSE when it cannot be made of @mesh. @rigged: it goes with the joints of @mesh. */
static gboolean
skin_make (ConditionSkin       *self,
           LrgEntity3D         *entity,
           LrgMeshData         *mesh,
           gboolean             rigged,
           LrgConditionSurface *surface)
{
	g_autoptr(LrgUvMesh)                bare = NULL;
	g_autoptr(LrgUvMesh)                laid = NULL;
	g_autoptr(LrgUvUnwrap)              unwrap = lrg_uv_unwrap_new ();
	g_autoptr(LrgMeshData)              out = NULL;
	g_autoptr(LrgMeshRendererComponent) drawn = NULL;
	const gfloat                       *at;
	const gfloat                       *normals;
	const gfloat                       *uv;
	const guint32                      *indices;
	gsize                               n_floats;
	gsize                               n_indices;
	gfloat                             *moved;
	gsize                               i;

	at = lrg_mesh_data_get_positions (mesh, &n_floats);
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	/* a mesh of a million corners is no thing to lay out in a frame */
	if (at == NULL || indices == NULL || n_indices < 3 || n_indices > 150000)
		return FALSE;
	bare = lrg_uv_mesh_new (at, n_floats, indices, n_indices);
	if (bare == NULL)
		return FALSE;
	{
		gsize         n_normals = 0;
		const gfloat *had = lrg_mesh_data_get_normals (mesh, &n_normals);

		if (had == NULL || n_normals != n_floats || !lrg_uv_mesh_set_normals (bare, had, n_normals))
			lrg_uv_mesh_compute_normals (bare);
	}
	self->n_cells = surface != NULL ? lrg_condition_surface_get_n_cells (surface) : 1;
	/* two pixels to a spot, and a third of the picture is between the pieces */
	for (self->size = 32; self->size < 512 && self->size * self->size < 6 * self->n_cells; self->size *= 2)
		;
	/* four pixels to a clod */
	if (self->grain > 0.0f && surface != NULL)
		while (self->size < 1024 && 0.6 * self->size * self->size * self->grain * self->grain < 16.0 * lrg_condition_surface_get_area (surface))
			self->size *= 2;
	else
		self->grain = 0.0f;
	lrg_uv_unwrap_set_resolution (unwrap, self->size);
	lrg_uv_unwrap_set_padding (unwrap, 3);
	laid = lrg_uv_unwrap_run (unwrap, bare, NULL);
	if (laid == NULL)
		return FALSE;
	at = lrg_uv_mesh_get_positions (laid, &n_floats);
	normals = lrg_uv_mesh_get_normals (laid, NULL);
	uv = lrg_uv_mesh_get_uv2 (laid, NULL);
	indices = lrg_uv_mesh_get_indices (laid, &n_indices);
	if (at == NULL || normals == NULL || uv == NULL || indices == NULL)
		return FALSE;
	find_cells (self, surface, at, uv, indices, n_indices);
	self->was = g_malloc0 (4 * (gsize) self->size * self->size);
	self->pixels[0] = g_malloc0 (4 * (gsize) self->size * self->size);
	self->pixels[1] = g_malloc0 (4 * (gsize) self->size * self->size);
	self->window = _lrg_gpu_window_context ();
	self->color = make_picture (self->size, self->pixels[0]);
	self->rough = make_picture (self->size, self->pixels[1]);
	if (self->color == NULL || self->rough == NULL)
		return FALSE;

	out = lrg_mesh_data_new_from_triangles (at, n_floats, indices, n_indices, NULL);
	if (out == NULL)
		return FALSE;
	(void) lrg_mesh_data_set_normals (out, normals, n_floats);
	(void) lrg_mesh_data_set_uvs (out, uv, n_floats / 3 * 2);
	moved = lrg_mesh_data_edit_positions (out);
	for (i = 0; i < n_floats; i++)
		moved[i] += ABOVE * normals[i];
	if (rigged)
	{
		take_joints (self, mesh, at, (guint) (n_floats / 3));
		if (self->joints != NULL)
			self->rest = (gfloat *) g_memdup2 (moved, n_floats * sizeof (gfloat));
	}

	self->material = lrg_material_new ();
	lrg_material_set_name (self->material, "condition");
	lrg_material_set_blend_mode (self->material, LRG_MATERIAL_BLEND_ALPHA);
	g_object_set_qdata (G_OBJECT (self->material), coat_quark (), GUINT_TO_POINTER (1u));
	g_atomic_int_inc (&n_coats);
	lrg_material_set_roughness (self->material, 1.0f);
	lrg_material_set_metallic (self->material, 1.0f);
	lrg_material_set_texture (self->material, LRG_MATERIAL_SLOT_ALBEDO, self->color);
	lrg_material_set_texture (self->material, LRG_MATERIAL_SLOT_ORM, self->rough);
	drawn = lrg_mesh_renderer_component_new_mesh_data (out);
	lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (self->material));
	lrg_mesh_renderer_component_set_cast_shadows (drawn, FALSE);
	self->entity = lrg_entity3d_new_with_name ("condition");
	lrg_entity3d_add_component (self->entity, LRG_COMPONENT (drawn));
	lrg_entity3d_set_active (self->entity, FALSE);
	lrg_entity3d_add_child (entity, self->entity);
	return TRUE;
}

/* Another mesh than that the skin lies on: scars, pieces that broke off. */
static gconstpointer
mesh_mark (LrgEntity3D *entity,
           guint       *out_corners)
{
	LrgComponent      *drawn = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	const LrgMeshData *mesh = drawn != NULL ? lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (drawn)) : NULL;
	gconstpointer      model = drawn != NULL && mesh == NULL ? lrg_mesh_renderer_component_get_model (LRG_MESH_RENDERER_COMPONENT (drawn)) : NULL;

	*out_corners = mesh != NULL ? lrg_mesh_data_get_n_vertices (mesh) : 0;
	return mesh != NULL ? (gconstpointer) mesh : model != NULL ? model : (gconstpointer) drawn;
}

/* @over: the mesh it lies on, NULL for that of @entity; @n: spots, 0 when there is nothing */
static void
skin_update (ConditionSkin       **slot,
             LrgEntity3D          *entity,
             const LrgMeshData    *over,
             LrgConditionSurface  *surface,
             guint                 n,
             gfloat                grain,
             gdouble               now,
             ConditionSkinFunc     look,
             gpointer              component)
{
	ConditionSkin                *self = *slot;
	g_autofree LrgConditionLook  *looks = NULL;
	gboolean                      any = FALSE;
	gconstpointer                 mesh;
	guint                         corners;
	gsize                         i;

	/* pictures need a card, and the one they were made for */
	if (n == 0 || _lrg_gpu_window_context () == NULL || (self != NULL && self->entity != NULL && self->window != _lrg_gpu_window_context ()))
	{
		if (self != NULL)
			_lrg_condition_skin_free (self);
		*slot = NULL;
		return;
	}
	if (self != NULL && now >= self->next - EVERY && now < self->next)
		return;
	if (self == NULL)
		self = *slot = g_new0 (ConditionSkin, 1);
	/* not all of a level in one frame */
	self->next = now + EVERY * (0.8 + 0.2 * (gdouble) (g_direct_hash (entity) >> 4 & 15u) / 15.0);

	looks = g_new (LrgConditionLook, n);
	for (i = 0; i < n; i++)
	{
		look (component, (guint) i, &looks[i]);
		any = any || looks[i].color[3] > 0.004f;
	}
	if (!any)
	{
		/* nothing to be seen costs nothing to draw */
		if (self->entity != NULL && self->seen)
			lrg_entity3d_set_active (self->entity, FALSE);
		self->seen = FALSE;
		return;
	}
	if (over != NULL)
	{
		mesh = over;
		corners = lrg_mesh_data_get_n_vertices (over);
	}
	else
		mesh = mesh_mark (entity, &corners);
	if (self->failed && mesh == self->mesh && corners == self->corners && self->window == _lrg_gpu_window_context ())
		return;
	if (self->entity == NULL || mesh != self->mesh || corners != self->corners)
	{
		g_autoptr(LrgMeshData) shape = NULL;

		skin_undo (self);
		shape = over != NULL ? lrg_mesh_data_copy (over) : _lrg_condition_mesh_of (entity);
		if (shape == NULL)
		{
			/* ask again when there is a mesh, now and then */
			self->next = now + 2.0;
			return;
		}
		self->corners = corners;
		self->grain = grain;
		if (!skin_make (self, entity, shape, over != NULL, surface))
		{
			/* to lay it out takes long, and would fail again */
			skin_undo (self);
			self->failed = TRUE;
			self->mesh = mesh;
			self->window = _lrg_gpu_window_context ();
			return;
		}
		self->mesh = mesh;
	}
	for (i = 0; i < (gsize) self->size * self->size; i++)
	{
		const guint32 cell = self->cells[i];
		const LrgConditionLook *spot;
		LrgConditionLook        mixed;
		guint8                 *c = self->pixels[0] + 4 * i;
		guint8                 *r = self->pixels[1] + 4 * i;

		if (cell == NOWHERE)
			continue;
		spot = &looks[MIN (cell, n - 1u)];
		if (self->near != NULL)
		{
			mix_look (self, i, looks, n, &mixed);
			spot = &mixed;
		}
		c[0] = (guint8) (spot->color[0] * 255.0f + 0.5f);
		c[1] = (guint8) (spot->color[1] * 255.0f + 0.5f);
		c[2] = (guint8) (spot->color[2] * 255.0f + 0.5f);
		c[3] = (guint8) (CLAMP (spot->color[3], 0.0f, 1.0f) * 255.0f + 0.5f);
		r[0] = 255;
		r[1] = (guint8) (CLAMP (spot->roughness, 0.03f, 1.0f) * 255.0f + 0.5f);
		r[2] = (guint8) (CLAMP (spot->metallic, 0.0f, 1.0f) * 255.0f + 0.5f);
		r[3] = 255;
	}
	/* no steps from spot to spot */
	if (over != NULL)
	{
		const guint        side = self->size;
		g_autofree guint8 *had = g_malloc ((gsize) side * side);
		guint              round, x, y;

		for (round = 0; round < 2; round++)
		{
			for (i = 0; i < (gsize) side * side; i++)
				had[i] = self->pixels[0][4 * i + 3];
			for (y = 1; y + 1 < side; y++)
				for (x = 1; x + 1 < side; x++)
				{
					guint sum = 0, many = 0;
					gint  u, w;

					i = (gsize) y * side + x;
					if (self->cells[i] == NOWHERE)
						continue;
					for (w = -1; w <= 1; w++)
						for (u = -1; u <= 1; u++)
						{
							const gsize at = (gsize) ((gint) y + w) * side + (gsize) ((gint) x + u);

							if (self->cells[at] != NOWHERE)
							{
								sum += had[at];
								many++;
							}
						}
					self->pixels[0][4 * i + 3] = (guint8) (sum / many);
				}
		}
	}
	if (!self->seen || memcmp (self->was, self->pixels[0], 4 * (gsize) self->size * self->size) != 0)
	{
		memcpy (self->was, self->pixels[0], 4 * (gsize) self->size * self->size);
		rlUpdateTexture (((Texture2D *) grl_texture_get_handle (self->color))->id, 0, 0, (gint) self->size, (gint) self->size, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, self->pixels[0]);
		rlUpdateTexture (((Texture2D *) grl_texture_get_handle (self->rough))->id, 0, 0, (gint) self->size, (gint) self->size, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, self->pixels[1]);
	}
	if (!self->seen)
		lrg_entity3d_set_active (self->entity, TRUE);
	self->seen = TRUE;
}

void
_lrg_condition_skin_update (ConditionSkin       **slot,
                            LrgEntity3D          *entity,
                            LrgConditionSurface  *surface,
                            const LrgCondition   *condition,
                            gfloat                grain,
                            gdouble               now,
                            ConditionSkinFunc     look,
                            gpointer              component)
{
	/* one record from afar: all spots are the same */
	const guint n = condition == NULL ? 0 : lrg_condition_get_detail (condition) > 1 && surface != NULL ? lrg_condition_surface_get_n_cells (surface) : 1;

	skin_update (slot, entity, NULL, surface, n, grain, now, look, component);
}

void
_lrg_condition_skin_update_over (ConditionSkin       **slot,
                                 LrgEntity3D          *entity,
                                 const LrgMeshData    *mesh,
                                 LrgConditionSurface  *surface,
                                 gdouble               now,
                                 ConditionSkinFunc     look,
                                 gpointer              component)
{
	skin_update (slot, entity, mesh, surface, mesh != NULL && surface != NULL ? lrg_condition_surface_get_n_cells (surface) : 0, 0.0f, now, look, component);
}

void
_lrg_condition_skin_bend (ConditionSkin *self,
                          const gfloat  *pose,
                          guint          n_joints,
                          const gfloat  *frame)
{
	LrgComponent      *drawn;
	GrlModel          *model;
	const Model       *there;
	g_autofree gfloat *now = NULL, *at = NULL;
	gfloat             back[16];
	gboolean           same;
	guint              i, j, k;

	if (self == NULL || self->entity == NULL || self->rest == NULL || !self->seen || self->window != _lrg_gpu_window_context () || !lrg_math3d_invert (frame, back))
		return;
	drawn = lrg_entity3d_get_component (self->entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	model = drawn != NULL ? lrg_mesh_renderer_component_get_model (LRG_MESH_RENDERER_COMPONENT (drawn)) : NULL;
	there = model != NULL ? (const Model *) grl_model_get_handle (model) : NULL;
	/* in pieces it is one of a great many corners: it stays stiff */
	if (there == NULL || there->meshCount != 1 || there->meshes[0].vertexCount != (gint) self->n_corners || there->meshes[0].vboId == NULL)
		return;
	now = g_new (gfloat, (gsize) n_joints * 16);
	for (i = 0; i < n_joints; i++)
		lrg_math3d_multiply (back, pose + (gsize) i * 16, now + (gsize) i * 16);
	/* a tenth of a millimetre is not to be seen */
	same = self->bent != NULL && self->n_bent == n_joints;
	for (i = 0; same && i < n_joints * 16; i++)
		same = fabsf (now[i] - self->bent[i]) < 1e-4f;
	if (same)
		return;
	at = g_new0 (gfloat, (gsize) self->n_corners * 3);
	for (i = 0; i < self->n_corners; i++)
		for (k = 0; k < 4; k++)
		{
			const gfloat w = self->weights[(gsize) i * 4 + k];
			gfloat       q[3];

			if (!(w > 0.0f) || self->joints[(gsize) i * 4 + k] >= n_joints)
				continue;
			lrg_math3d_transform_point (now + (gsize) self->joints[(gsize) i * 4 + k] * 16, self->rest + (gsize) i * 3, q);
			for (j = 0; j < 3; j++)
				at[(gsize) i * 3 + j] += w * q[j];
		}
	UpdateMeshBuffer (there->meshes[0], 0, at, (gint) (self->n_corners * 3 * sizeof (gfloat)), 0);
	g_free (self->bent);
	self->bent = (gfloat *) g_steal_pointer (&now);
	self->n_bent = n_joints;
}
