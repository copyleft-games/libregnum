/* lrg-tree.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTree: a skeleton of branches, each grown in short steps with a bit of
 * chance, gravity and light, then tubes around the thick ones and flat twigs
 * on the thin ones.  All chance is a hash of the seed and the place in the
 * tree, so the details of one tree agree with each other.
 */

#include "config.h"

#include <raylib.h>

#include "lrg-landscape-private.h"
#include "../core/lrg-data-loader.h"
#include "../core/lrg-object-yaml-private.h"
#include "../scene/lrg-mesh-data-bytes-private.h"
#include "../shading/lrg-noise.h"
#include "../shading/lrg-parallel-rows-private.h"

/* goes up when the same settings grow another tree than before */
#define TREE_VERSION (6)

#define TEXTURE_SIZE (1024)

/* the picture: bark up to here, then two by two twigs */
#define BARK_WIDTH (0.25f)

#define PI_F ((gfloat) G_PI)

/* the graphics card counts the vertices of a mesh in 16 bits */
#define MOST_VERTICES (65535)

GType
lrg_tree_species_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_TREE_SPECIES_OAK, "LRG_TREE_SPECIES_OAK", "oak" },
			{ LRG_TREE_SPECIES_BIRCH, "LRG_TREE_SPECIES_BIRCH", "birch" },
			{ LRG_TREE_SPECIES_SPRUCE, "LRG_TREE_SPECIES_SPRUCE", "spruce" },
			{ LRG_TREE_SPECIES_POPLAR, "LRG_TREE_SPECIES_POPLAR", "poplar" },
			{ LRG_TREE_SPECIES_HAWTHORN, "LRG_TREE_SPECIES_HAWTHORN", "hawthorn" },
			{ LRG_TREE_SPECIES_HEDGE, "LRG_TREE_SPECIES_HEDGE", "hedge" },
			{ 0, NULL, NULL }
		};
		GType type = g_enum_register_static ("LrgTreeSpecies", values);

		g_once_init_leave (&type_id, type);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * Species
 * ========================================================================== */

typedef struct
{
	gfloat height;
	gfloat crown_width;     /* of the height */
	gfloat crown_base;      /* where limbs begin, of the height */
	gfloat trunk;           /* radius, of the height */
	guint  stems;
	guint  limbs;           /* on a stem */
	gfloat angle_low;       /* of the lowest limbs from the stem, degrees */
	gfloat angle_high;
	gfloat rise;            /* limbs bend up (or, below 0, down) */
	gfloat gnarl;
	guint  boughs;          /* on a limb */
	guint  twigs;           /* on a bough, or on a limb without boughs */
	gfloat twig;            /* length in units */
	gfloat droop;           /* of twigs */
	gfloat leaf;            /* length, of the twig's */
	gfloat leaf_width;      /* of its length */
	guint  leaves;          /* on a twig */
	guint  lobes;
	gfloat leaf_color[3];   /* display values */
	gfloat bark_color[3];
	gfloat bark_rough;      /* depth of its relief */
	gfloat translucency;
	gfloat keep[2];         /* the share of twigs in the coarser details */
} Species;

static const Species species[] = {
	/* oak */
	{ 13.0f, 0.95f, 0.20f, 0.030f, 1, 13, 82, 28, 0.30f, 0.30f, 8, 15, 0.86f, 0.10f, 0.062f, 0.60f, 168, 4,
	  { 0.29f, 0.37f, 0.13f }, { 0.36f, 0.31f, 0.26f }, 1.0f, 0.42f, { 0.42f, 0.13f } },
	/* birch */
	{ 14.0f, 0.42f, 0.24f, 0.012f, 1, 26, 62, 30, 0.10f, 0.14f, 4, 14, 0.66f, 0.85f, 0.060f, 0.76f, 132, 0,
	  { 0.40f, 0.47f, 0.17f }, { 0.80f, 0.78f, 0.73f }, 0.35f, 0.50f, { 0.42f, 0.13f } },
	/* spruce */
	{ 17.0f, 0.36f, 0.07f, 0.014f, 1, 78, 102, 48, 0.10f, 0.06f, 0, 9, 1.25f, 0.28f, 0.085f, 0.06f, 260, 0,
	  { 0.17f, 0.26f, 0.13f }, { 0.37f, 0.29f, 0.24f }, 0.8f, 0.18f, { 0.55f, 0.20f } },
	/* poplar */
	{ 19.0f, 0.18f, 0.09f, 0.014f, 1, 44, 32, 16, 0.32f, 0.10f, 3, 11, 0.74f, -0.10f, 0.062f, 0.85f, 136, 0,
	  { 0.34f, 0.43f, 0.16f }, { 0.46f, 0.43f, 0.37f }, 0.8f, 0.46f, { 0.42f, 0.13f } },
	/* hawthorn */
	{ 4.2f, 1.05f, 0.05f, 0.012f, 6, 8, 70, 32, 0.18f, 0.35f, 4, 10, 0.50f, 0.10f, 0.070f, 0.80f, 132, 3,
	  { 0.27f, 0.35f, 0.12f }, { 0.34f, 0.30f, 0.26f }, 0.8f, 0.42f, { 0.45f, 0.15f } },
	/* hedge */
	{ 1.75f, 1.75f, 0.0f, 0.012f, 7, 0, 60, 30, 0.10f, 0.30f, 0, 60, 0.38f, 0.0f, 0.080f, 0.78f, 126, 3,
	  { 0.24f, 0.33f, 0.11f }, { 0.32f, 0.28f, 0.24f }, 0.8f, 0.42f, { 0.55f, 0.22f } }
};

struct _LrgTree
{
	GObject parent_instance;

	gint    species;
	guint   seed;
	guint   variants;
	gfloat  height;
	gfloat  crown_width;
	gfloat  crown_base;
	gfloat  trunk_radius;
	gfloat  foliage;
	gfloat  twig_size;
	gfloat  leaf_size;
	gfloat  leaf_color[3];
	gfloat  bark_color[3];
	gfloat  color_random;
};

#define F(member) G_STRUCT_OFFSET (LrgTree, member)

static const GroomField fields[] = {
	{ "species", GROOM_FIELD_ENUM, F (species), 0, 0, LRG_TREE_SPECIES_OAK, 0, 0, lrg_tree_species_get_type,
	  "What it looks like when nothing else is said" },
	{ "seed", GROOM_FIELD_UINT, F (seed), 0, G_MAXUINT32, 0, 0, 0, NULL, "Another number, other individuals" },
	{ "variants", GROOM_FIELD_UINT, F (variants), 1, TREE_MAX_VARIANTS, 2, 0, 0, NULL, "How many individuals there are" },
	{ "height", GROOM_FIELD_FLOAT, F (height), 0, 200, 0, 0, 0, NULL, "Height in units, 0 for the species'" },
	{ "crown-width", GROOM_FIELD_FLOAT, F (crown_width), 0, 200, 0, 0, 0, NULL,
	  "Width of the crown in units, 0 for the species'" },
	{ "crown-base", GROOM_FIELD_FLOAT, F (crown_base), 0, 200, 0, 0, 0, NULL,
	  "Height of the lowest limbs in units, 0 for the species'" },
	{ "trunk-radius", GROOM_FIELD_FLOAT, F (trunk_radius), 0, 20, 0, 0, 0, NULL,
	  "Radius of the trunk in units, 0 for the species'" },
	{ "foliage", GROOM_FIELD_FLOAT, F (foliage), 0, 4, 1, 0, 0, NULL, "How many twigs there are, 1 for the species'" },
	{ "twig-size", GROOM_FIELD_FLOAT, F (twig_size), 0, 20, 0, 0, 0, NULL, "Length of a twig in units, 0 for the species'" },
	{ "leaf-size", GROOM_FIELD_FLOAT, F (leaf_size), 0.1, 4, 1, 0, 0, NULL, "Size of the leaves, 1 for the species'" },
	{ "leaf-color", GROOM_FIELD_VEC3, F (leaf_color), 0, 1, 0, 0, 0, NULL,
	  "Colour of the leaves as displayed, \"0 0 0\" for the species'" },
	{ "bark-color", GROOM_FIELD_VEC3, F (bark_color), 0, 1, 0, 0, 0, NULL,
	  "Colour of the bark as displayed, \"0 0 0\" for the species'" },
	{ "color-random", GROOM_FIELD_FLOAT, F (color_random), 0, 1, 0.45, 0, 0, NULL, "How much leaves differ in colour" },
};

#undef F

G_DEFINE_FINAL_TYPE (LrgTree, lrg_tree, G_TYPE_OBJECT)

static void
lrg_tree_get_property (GObject    *object,
                       guint       prop_id,
                       GValue     *value,
                       GParamSpec *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
		_lrg_groom_field_get (object, &fields[prop_id - 1], value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_tree_set_property (GObject      *object,
                       guint         prop_id,
                       const GValue *value,
                       GParamSpec   *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
		_lrg_groom_field_set (object, &fields[prop_id - 1], value, pspec);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_tree_class_init (LrgTreeClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_tree_get_property;
	object_class->set_property = lrg_tree_set_property;
	_lrg_groom_fields_install (object_class, fields, G_N_ELEMENTS (fields), 1);
}

static void
lrg_tree_init (LrgTree *self)
{
	_lrg_groom_fields_init (self, fields, G_N_ELEMENTS (fields));
}

LrgTree *
lrg_tree_new (LrgTreeSpecies kind)
{
	return (LrgTree *) g_object_new (LRG_TYPE_TREE, "species", kind, NULL);
}

static LrgTree *
load_text (const gchar  *data,
           gssize        length,
           const gchar  *source,
           GError      **error)
{
	g_autoptr(LrgTree) self = lrg_tree_new (LRG_TREE_SPECIES_OAK);

	if (!_lrg_object_yaml_read (G_OBJECT (self), data, length, source, NULL, LRG_DATA_LOADER_ERROR,
	                            LRG_DATA_LOADER_ERROR_PROPERTY, error))
		return NULL;
	if (_lrg_groom_fields_problem (self) != NULL)
	{
		g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: /%s", source,
		             _lrg_groom_fields_problem (self));
		return NULL;
	}
	return (LrgTree *) g_steal_pointer (&self);
}

LrgTree *
lrg_tree_new_from_data (const gchar  *data,
                        gssize        length,
                        GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return load_text (data, length, "<data>", error);
}

LrgTree *
lrg_tree_new_from_file (const gchar  *path,
                        GError      **error)
{
	g_autofree gchar *contents = NULL;
	gsize             length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &contents, &length, error))
		return NULL;
	return load_text (contents, (gssize) length, path, error);
}

gboolean
lrg_tree_save_to_file (LrgTree      *self,
                       const gchar  *path,
                       GError      **error)
{
	g_autoptr(YamlNode) root = NULL;

	g_return_val_if_fail (LRG_IS_TREE (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	root = _lrg_object_yaml_write (G_OBJECT (self), "species");
	return lrg_data_yaml_to_file (root, path, error);
}

guint
lrg_tree_get_n_variants (LrgTree *self)
{
	g_return_val_if_fail (LRG_IS_TREE (self), 0);
	return self->variants;
}

/* The species with what the settings say instead. */
static Species
settings_of (LrgTree *self)
{
	Species s = species[CLAMP (self->species, 0, (gint) G_N_ELEMENTS (species) - 1)];

	if (self->height > 0.0f)
		s.height = self->height;
	if (self->crown_width > 0.0f)
		s.crown_width = self->crown_width / s.height;
	if (self->crown_base > 0.0f)
		s.crown_base = CLAMP (self->crown_base / s.height, 0.0f, 0.9f);
	if (self->trunk_radius > 0.0f)
		s.trunk = self->trunk_radius / s.height;
	if (self->twig_size > 0.0f)
		s.twig = self->twig_size;
	s.leaf *= self->leaf_size;
	if (self->leaf_color[0] + self->leaf_color[1] + self->leaf_color[2] > 0.0f)
		memcpy (s.leaf_color, self->leaf_color, sizeof s.leaf_color);
	if (self->bark_color[0] + self->bark_color[1] + self->bark_color[2] > 0.0f)
		memcpy (s.bark_color, self->bark_color, sizeof s.bark_color);
	return s;
}

/* ==========================================================================
 * Skeleton
 * ========================================================================== */

#define MAX_STEPS (10)

typedef struct
{
	GroomV3 p[MAX_STEPS + 1];
	gfloat  r[MAX_STEPS + 1];
	guint   n;                 /* points */
	guint   level;             /* 0 stem, 1 limb, 2 bough */
	gfloat  length;
	guint32 key;
} Branch;

typedef struct
{
	GroomV3 at;
	GroomV3 along;             /* unit */
	GroomV3 facing;            /* unit, across it */
	gfloat  size;
	guint32 key;
} Twig;

typedef struct
{
	Species    s;
	gint       kind;
	gfloat     foliage;
	GArray    *branches;
	GArray    *twigs;
	GroomV3    middle;         /* of the crown */
	gfloat     radius[2];      /* of the crown: across, up */
} Skeleton;

static GroomV3
direction_of (gfloat azimuth,
              gfloat from_up)
{
	return gv (cosf (azimuth) * sinf (from_up), cosf (from_up), sinf (azimuth) * sinf (from_up));
}

/* Where a branch is at @t, 0 .. 1, its direction and its radius there. */
static GroomV3
point_on (const Branch *b,
          gfloat        t,
          GroomV3      *out_along,
          gfloat       *out_radius)
{
	gfloat x = CLAMP (t, 0.0f, 1.0f) * (gfloat) (b->n - 1);
	guint  i = MIN ((guint) x, b->n - 2);
	gfloat f = x - (gfloat) i;

	*out_along = gv_unit_or (gv_sub (b->p[i + 1], b->p[i]), gv (0.0f, 1.0f, 0.0f));
	*out_radius = b->r[i] + (b->r[i + 1] - b->r[i]) * f;
	return gv_mix (b->p[i], b->p[i + 1], f);
}

static void
grow_branch (Skeleton *k,
             GroomV3   from,
             GroomV3   along,
             gfloat    length,
             gfloat    radius,
             gfloat    rise,
             guint     level,
             guint32   key)
{
	Branch b;
	guint  steps = level == 0 ? MAX_STEPS : level == 1 ? 7 : 4;
	guint  i;

	memset (&b, 0, sizeof b);
	b.n = steps + 1;
	b.level = level;
	b.length = length;
	b.key = key;
	b.p[0] = from;
	for (i = 0; i <= steps; i++)
	{
		gfloat t = (gfloat) i / (gfloat) steps;

		b.r[i] = MAX (radius * powf (1.0f - t, level == 0 ? 0.75f : 0.9f), 0.12f * radius);
		if (i == steps)
			break;
		along.x += k->s.gnarl * 0.55f * groom_rnd2 (key, 10 + i * 3);
		along.z += k->s.gnarl * 0.55f * groom_rnd2 (key, 11 + i * 3);
		along.y += (level == 0 ? 0.0f : rise) + k->s.gnarl * 0.3f * groom_rnd2 (key, 12 + i * 3);
		/* a stem finds back to upright */
		if (level == 0)
			along = gv_mix (gv_unit_or (along, gv (0.0f, 1.0f, 0.0f)), gv (0.0f, 1.0f, 0.0f), k->s.stems > 1 ? 0.05f : 0.35f);
		along = gv_unit_or (along, gv (0.0f, 1.0f, 0.0f));
		b.p[i + 1] = gv_mad (b.p[i], along, length / (gfloat) steps);
	}
	/* the foot of a tree spreads */
	if (level == 0 && k->s.stems == 1)
		b.r[0] *= 1.45f;
	g_array_append_val (k->branches, b);
}

/* How far limbs reach at @t of the crown, 0 at its base, as a share of its
 * width. */
static gfloat
reach_at (gint   kind,
          gfloat t)
{
	switch (kind)
	{
	case LRG_TREE_SPECIES_SPRUCE:
		return 1.02f - t * 0.97f;
	case LRG_TREE_SPECIES_POPLAR:
		return 0.55f + 0.45f * sinf (PI_F * MIN (t * 1.15f, 1.0f));
	case LRG_TREE_SPECIES_BIRCH:
		return 0.35f + 0.65f * sinf (PI_F * powf (1.0f - t * 0.94f, 1.3f));
	default:
		return sqrtf (MAX (1.0f - (t * 1.12f - 0.30f) * (t * 1.12f - 0.30f) / 0.72f, 0.05f));
	}
}

static void
add_twig (Skeleton *k,
          GroomV3   at,
          GroomV3   along,
          gfloat    size,
          guint32   key)
{
	Twig twig;

	along.y -= k->s.droop * (0.6f + 0.8f * groom_rnd (key, 1));
	twig.at = at;
	twig.along = gv_unit_or (along, gv (0.0f, 1.0f, 0.0f));
	twig.facing = gv_rotate (gv_perp (twig.along), twig.along, groom_rnd (key, 2) * 2.0f * PI_F);
	/* twigs hold their leaves to the light */
	if (k->kind == LRG_TREE_SPECIES_SPRUCE)
	{
		GroomV3 up = gv_reject (gv (0.0f, 1.0f, 0.0f), twig.along);

		twig.facing = gv_unit_or (gv_mad (gv_cross (twig.along, gv_unit_or (up, gv (1.0f, 0.0f, 0.0f))), up,
		                                  0.35f * groom_rnd2 (key, 3)), twig.facing);
	}
	twig.size = size * (0.75f + 0.5f * groom_rnd (key, 4));
	twig.key = key;
	g_array_append_val (k->twigs, twig);
}

/* Twigs along the outer part of a branch, and one at its end. */
static void
dress_branch (Skeleton *k,
              guint     index,
              guint     n,
              gfloat    from)
{
	const Branch b = g_array_index (k->branches, Branch, index);
	guint        i;

	n = (guint) ((gfloat) n * k->foliage + 0.5f);
	for (i = 0; i < n; i++)
	{
		guint32 key = lrg_hash_mix (b.key ^ (0x7716U + i * 0x9e3779b9U));
		gfloat  t = from + (1.0f - from) * ((gfloat) i + 0.3f + 0.6f * groom_rnd (key, 8)) / (gfloat) n;
		GroomV3 along, side;
		gfloat  radius;
		GroomV3 at = point_on (&b, t, &along, &radius);

		side = gv_rotate (gv_perp (along), along, (gfloat) i * 2.4f + groom_rnd (key, 9));
		if (k->kind == LRG_TREE_SPECIES_SPRUCE)
			/* left and right, a little down */
			side = gv_mad (gv_scale (gv_unit_or (gv_cross (along, gv (0.0f, 1.0f, 0.0f)), side), i % 2 == 0 ? 1.0f : -1.0f),
			               gv (0.0f, 1.0f, 0.0f), -0.25f);
		add_twig (k, at, gv_mad (along, side, 0.55f + 0.9f * (1.0f - t) + 0.3f * groom_rnd2 (key, 7)), k->s.twig, key);
	}
	add_twig (k, b.p[b.n - 1], gv_unit_or (gv_sub (b.p[b.n - 1], b.p[b.n - 2]), gv (0.0f, 1.0f, 0.0f)), k->s.twig,
	          lrg_hash_mix (b.key ^ 0xe4dU));
}

/* A clipped box of twigs, 3 units long along X. */
static void
grow_hedge (Skeleton *k,
            guint32   seed)
{
	const gfloat h = k->s.height;
	const gfloat w = 0.5f * MIN (k->s.crown_width * h * 0.36f, h);
	const guint  n = (guint) (400.0f * k->foliage);
	guint        i;

	for (i = 0; i < k->s.stems; i++)
	{
		guint32 key = lrg_hash_mix (seed ^ (i * 0x9e3779b9U + 5U));

		grow_branch (k, gv (((gfloat) i + 0.5f) / (gfloat) k->s.stems * 3.0f - 1.5f, -0.1f, 0.25f * groom_rnd2 (key, 1)),
		             gv (0.2f * groom_rnd2 (key, 2), 1.0f, 0.2f * groom_rnd2 (key, 3)), h * 0.8f, h * k->s.trunk * 1.5f, 0.0f, 0,
		             key);
	}
	for (i = 0; i < n; i++)
	{
		guint32 key = lrg_hash_mix (seed ^ (i * 0x85ebca6bU + 77U));
		gfloat  x = groom_rnd2 (key, 1) * 1.55f;
		gfloat  around = groom_rnd (key, 2);
		gfloat  bump = 0.10f * sinf (x * 2.1f + (gfloat) (seed % 7)) + 0.07f * groom_rnd2 (key, 5);
		GroomV3 at, out;

		/* up one side, over the top, down the other, and some inside */
		if (around < 0.38f)
		{
			at = gv (x, h * (0.02f + 0.9f * around / 0.38f), -w);
			out = gv (0.0f, 0.25f, -1.0f);
		}
		else if (around < 0.62f)
		{
			at = gv (x, h * 0.93f, w * ((around - 0.5f) / 0.12f));
			out = gv (0.0f, 1.0f, 0.0f);
		}
		else
		{
			at = gv (x, h * (0.02f + 0.9f * (1.0f - around) / 0.38f), w);
			out = gv (0.0f, 0.25f, 1.0f);
		}
		at = gv_mad (at, out, bump - 0.24f - 0.16f * groom_rnd (key, 6));
		out.x += 0.8f * groom_rnd2 (key, 3);
		out.y += 0.6f * groom_rnd2 (key, 4);
		add_twig (k, at, gv_unit_or (out, gv (0.0f, 1.0f, 0.0f)), k->s.twig, key);
	}
	k->middle = gv (0.0f, 0.45f * h, 0.0f);
	k->radius[0] = 1.6f;
	k->radius[1] = 0.6f * h;
}

static void
skeleton_clear (Skeleton *k)
{
	g_array_unref (k->branches);
	g_array_unref (k->twigs);
}

static void
grow (LrgTree  *self,
      guint     variant,
      Skeleton *k)
{
	const guint32 seed = lrg_hash_mix (self->seed * 0x9e3779b9U + variant * 0x85ebca6bU + (guint32) self->species * 31U + 1U);
	gfloat        height, half;
	guint         stem, i, j, first, last;

	k->s = settings_of (self);
	k->kind = self->species;
	k->foliage = self->foliage;
	k->branches = g_array_new (FALSE, FALSE, sizeof (Branch));
	k->twigs = g_array_new (FALSE, FALSE, sizeof (Twig));
	if (self->species == LRG_TREE_SPECIES_HEDGE)
	{
		grow_hedge (k, seed);
		return;
	}
	height = k->s.height * (0.9f + 0.2f * groom_rnd (seed, 1));
	half = 0.5f * k->s.crown_width * height;
	k->middle = gv (0.0f, height * (0.5f + 0.42f * k->s.crown_base), 0.0f);
	k->radius[0] = half;
	k->radius[1] = 0.5f * height * (1.0f - k->s.crown_base);

	for (stem = 0; stem < k->s.stems; stem++)
	{
		guint32 key = lrg_hash_mix (seed ^ (stem * 0x9e3779b9U + 3U));
		gfloat  lean = k->s.stems > 1 ? 0.75f : 0.05f;
		gfloat  turn = (gfloat) stem * 2.4f;
		GroomV3 way = gv (lean * cosf (turn) * groom_rnd (key, 1), 1.0f, lean * sinf (turn) * groom_rnd (key, 2));
		gfloat  tall = height * (k->s.stems > 1 ? 0.7f + 0.3f * groom_rnd (key, 3) : 1.0f);
		Branch  trunk;

		/* an oak's trunk ends in limbs well below its top */
		if (self->species == LRG_TREE_SPECIES_OAK)
			tall *= 0.80f;
		grow_branch (k, gv (0.0f, -0.15f, 0.0f), gv_unit_or (way, gv (0.0f, 1.0f, 0.0f)), tall, height * k->s.trunk, 0.0f, 0, key);
		first = k->branches->len;
		trunk = g_array_index (k->branches, Branch, first - 1);
		for (i = 0; i < k->s.limbs; i++)
		{
			guint32 limb = lrg_hash_mix (key ^ (i * 0x85ebca6bU + 11U));
			gfloat  t = ((gfloat) i + 0.8f * groom_rnd (limb, 1)) / (gfloat) k->s.limbs;
			gfloat  up = k->s.crown_base + (0.97f - k->s.crown_base) * t;
			gfloat  angle = (k->s.angle_low + (k->s.angle_high - k->s.angle_low) * t + 9.0f * groom_rnd2 (limb, 2)) * PI_F / 180.0f;
			gfloat  length = half * reach_at (self->species, t) * (0.8f + 0.35f * groom_rnd (limb, 3)) / MAX (sinf (angle), 0.45f);
			gfloat  thick;
			GroomV3 along;
			GroomV3 at = point_on (&trunk, up, &along, &thick);

			if (k->s.stems > 1)
				length *= 0.6f;
			grow_branch (k, at, direction_of ((gfloat) i * 2.39996f + 0.5f * groom_rnd2 (limb, 4), angle), length,
			             MIN (thick * 0.72f, (self->species == LRG_TREE_SPECIES_SPRUCE ? 0.011f : 0.042f) * length + 0.01f), k->s.rise * 0.45f, 1, limb);
		}
		last = k->branches->len;
		for (i = first; i < last; i++)
		{
			const Branch limb = g_array_index (k->branches, Branch, i);

			for (j = 0; j < k->s.boughs; j++)
			{
				guint32 bough = lrg_hash_mix (limb.key ^ (j * 0x9e3779b9U + 23U));
				gfloat  t = 0.22f + 0.76f * ((gfloat) j + groom_rnd (bough, 1)) / (gfloat) k->s.boughs;
				gfloat  thick;
				GroomV3 along;
				GroomV3 at = point_on (&limb, t, &along, &thick);
				GroomV3 side = gv_rotate (gv_perp (along), along, (gfloat) j * 2.39996f + groom_rnd (bough, 2));
				gfloat  length = limb.length * (0.52f - 0.25f * t) * (0.75f + 0.5f * groom_rnd (bough, 3));

				side.y = side.y * 0.7f + 0.15f;
				grow_branch (k, at, gv_unit_or (gv_mad (along, side, 1.0f), along), MAX (length, 0.5f * k->s.twig),
				             MIN (thick * 0.6f, 0.03f * length + 0.006f), k->s.rise * 0.5f, 2, bough);
				dress_branch (k, k->branches->len - 1, k->s.twigs, 0.18f);
			}
			dress_branch (k, i, k->s.boughs > 0 ? k->s.twigs / 2 : k->s.twigs, k->s.boughs > 0 ? 0.55f : 0.16f);
		}
		dress_branch (k, first - 1, k->s.boughs > 0 ? 4 : 6, 0.9f);
	}
}

/* ==========================================================================
 * Meshes
 * ========================================================================== */

typedef struct
{
	GArray *p;       /* 3 floats a vertex */
	GArray *n;
	GArray *uv;
	GArray *uv2;
	GArray *color;
	GArray *index;
	GArray *root;    /* 4 floats: where the twig grows from, and its number; only in trees */
	gfloat  from[4];
} Pile;

static guint32
put (Pile    *pile,
     GroomV3  p,
     GroomV3  n,
     gfloat   u,
     gfloat   v,
     gfloat   sway,
     gfloat   phase,
     const gfloat *color)
{
	const gfloat uv[2] = { u, v }, uv2[2] = { sway, phase };

	g_array_append_vals (pile->p, &p, 3);
	g_array_append_vals (pile->n, &n, 3);
	g_array_append_vals (pile->uv, uv, 2);
	g_array_append_vals (pile->uv2, uv2, 2);
	g_array_append_vals (pile->color, color, 4);
	if (pile->root != NULL)
		g_array_append_vals (pile->root, pile->from, 4);
	return pile->p->len / 3 - 1;
}

static void
put_quad (Pile    *pile,
          guint32  a,
          guint32  b,
          guint32  c,
          guint32  d)
{
	const guint32 t[6] = { a, b, c, a, c, d };

	g_array_append_vals (pile->index, t, 6);
}

/* how far wind moves what is at @p: trees bend as a whole, more at the top */
static gfloat
sway_at (const Skeleton *k,
         GroomV3         p)
{
	gfloat up = MAX (p.y, 0.0f) / k->s.height;

	return 0.022f * k->s.height * up * up;
}

static void
put_tube (Pile           *pile,
          const Skeleton *k,
          const Branch   *b,
          guint           sides,
          guint           stride)
{
	static const gfloat white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	GroomV3 across = gv_perp (gv_unit_or (gv_sub (b->p[1], b->p[0]), gv (0.0f, 1.0f, 0.0f)));
	/* the bark repeats every two units, and a whole number of times around */
	gfloat  turns = MAX (roundf (2.0f * PI_F * b->r[0] / 0.7f), 1.0f);
	gfloat  way = 0.0f;
	guint   last = pile->p->len / 3;
	guint   i, s;

	for (i = 0; ; i = MIN (i + stride, b->n - 1))
	{
		GroomV3 along = gv_unit_or (gv_sub (b->p[MIN (i + 1, b->n - 1)], b->p[i > 0 ? i - 1 : 0]), gv (0.0f, 1.0f, 0.0f));
		GroomV3 up;
		guint   ring = pile->p->len / 3;

		across = gv_unit_or (gv_reject (across, along), gv_perp (along));
		up = gv_cross (along, across);
		for (s = 0; s <= sides; s++)
		{
			gfloat  a = (gfloat) s / (gfloat) sides;
			GroomV3 n = gv_add (gv_scale (across, cosf (a * 2.0f * PI_F)), gv_scale (up, sinf (a * 2.0f * PI_F)));
			gfloat  u = a * turns;

			/* back and forth within the strip, which only repeats upward */
			u = fabsf (u - 2.0f * floorf (u * 0.5f + 0.5f));
			put (pile, gv_mad (b->p[i], n, b->r[i]), n, (0.02f + 0.96f * u) * BARK_WIDTH, way * 0.5f, sway_at (k, b->p[i]), 0.0f, white);
		}
		if (i > 0)
			for (s = 0; s < sides; s++)
				put_quad (pile, last + s, last + s + 1, ring + s + 1, ring + s);
		if (i == b->n - 1)
			break;
		last = ring;
		way += gv_len (gv_sub (b->p[MIN (i + stride, b->n - 1)], b->p[i]));
	}
}

static void
put_twig (Pile           *pile,
          const Skeleton *k,
          const Twig     *twig,
          gfloat          larger,
          gboolean        crossed,
          gfloat          random)
{
	const guint  cell = lrg_hash_mix (twig->key ^ 0xce11U) & 3U;
	const gfloat u0 = BARK_WIDTH + (1.0f - BARK_WIDTH) * 0.5f * (gfloat) (cell & 1U);
	const gfloat v0 = 0.5f * (gfloat) (cell >> 1);
	const gfloat size = twig->size * larger;
	const gfloat half = size * 0.375f;   /* the cells are 3 by 4 */
	GroomV3      middle = gv_mad (twig->at, twig->along, 0.5f * size);
	GroomV3      out = gv_sub (middle, k->middle);
	GroomV3      crown;
	gfloat       deep, light, color[4], sway, phase;
	guint        i, side;

	/* the crown is lit as the round thing it is */
	deep = sqrtf ((out.x * out.x + out.z * out.z) / (k->radius[0] * k->radius[0]) + out.y * out.y / (k->radius[1] * k->radius[1]));
	crown = gv_unit_or (gv (out.x / k->radius[0], out.y / k->radius[1] + 0.25f, out.z / k->radius[0]), gv (0.0f, 1.0f, 0.0f));
	light = 0.42f + 0.58f * groom_smooth (0.25f, 0.95f, deep);
	light *= 1.0f - 0.18f * groom_smooth (0.2f, -0.8f, crown.y);
	for (i = 0; i < 3; i++)
		color[i] = light * (1.0f + random * (0.32f * groom_rnd2 (twig->key, 40) + (i == 0 ? 0.30f : i == 2 ? -0.1f : 0.0f) *
		                                      groom_rnd2 (twig->key, 41)));
	color[3] = 1.0f;
	sway = sway_at (k, twig->at);
	gv_store (pile->from, twig->at);
	pile->from[3] = groom_rnd (twig->key, 43);
	phase = groom_rnd (twig->key, 42);
	for (side = 0; side < (crossed ? 2u : 1u); side++)
	{
		GroomV3 wide = side == 0 ? twig->facing : gv_cross (twig->along, twig->facing);
		GroomV3 n = gv_unit_or (gv_mad (crown, gv_cross (wide, twig->along), 0.10f * (side == 0 ? 1.0f : -1.0f)), crown);
		GroomV3 tip = gv_mad (twig->at, twig->along, size);
		guint32 v[4];

		v[0] = put (pile, gv_mad (twig->at, wide, -half), n, u0 + 0.004f, v0 + 0.496f, sway, phase, color);
		v[1] = put (pile, gv_mad (twig->at, wide, half), n, u0 + 0.371f, v0 + 0.496f, sway, phase, color);
		v[2] = put (pile, gv_mad (tip, wide, half), n, u0 + 0.371f, v0 + 0.004f, sway + 0.03f * size, phase, color);
		v[3] = put (pile, gv_mad (tip, wide, -half), n, u0 + 0.004f, v0 + 0.004f, sway + 0.03f * size, phase, color);
		put_quad (pile, v[0], v[1], v[2], v[3]);
	}
}

/* Fewer twigs cover as much when they are larger. */
static gfloat
larger_of (gfloat keep)
{
	return powf (keep, -0.44f);
}

static LrgMeshData *
mesh_of (LrgTree        *self,
         const Skeleton *k,
         guint           detail)
{
	gfloat              keep = detail == 0 ? 1.0f : k->s.keep[detail - 1];
	const gboolean      crossed = detail < 2 && k->kind != LRG_TREE_SPECIES_SPRUCE;
	static const guint  sides[LRG_TREE_N_DETAILS][3] = { { 10, 6, 3 }, { 6, 3, 0 }, { 4, 0, 0 } };
	static const guint  strides[LRG_TREE_N_DETAILS] = { 1, 2, 5 };
	const gfloat        larger = larger_of (keep);
	LrgMeshData        *mesh = lrg_mesh_data_new ();
	Pile                pile;
	guint               i, n, split, n_twigs = 0, most;

	pile.p = g_array_new (FALSE, FALSE, 4);
	pile.n = g_array_new (FALSE, FALSE, 4);
	pile.uv = g_array_new (FALSE, FALSE, 4);
	pile.uv2 = g_array_new (FALSE, FALSE, 4);
	pile.color = g_array_new (FALSE, FALSE, 4);
	pile.index = g_array_new (FALSE, FALSE, 4);
	pile.root = g_array_new (FALSE, FALSE, 4);
	memset (pile.from, 0, sizeof pile.from);
	for (i = 0; i < k->branches->len; i++)
	{
		const Branch *b = &g_array_index (k->branches, Branch, i);

		if (sides[detail][b->level] > 0)
			put_tube (&pile, k, b, sides[detail][b->level], strides[detail]);
	}
	split = pile.index->len;
	/* a tree with more foliage than fits gets fewer twigs, all over */
	most = (MOST_VERTICES - MIN (pile.p->len / 3, MOST_VERTICES)) / (crossed ? 8 : 4);
	for (i = 0; i < k->twigs->len; i++)
		n_twigs += groom_rnd (g_array_index (k->twigs, Twig, i).key, 43) < keep;
	if (n_twigs > most)
		keep *= 0.97f * (gfloat) most / (gfloat) n_twigs;
	for (i = 0, n = 0; i < k->twigs->len && n < most; i++)
	{
		const Twig *twig = &g_array_index (k->twigs, Twig, i);

		if (groom_rnd (twig->key, 43) >= keep)
			continue;
		put_twig (&pile, k, twig, larger, crossed, self->color_random);
		n++;
	}
	n = pile.p->len / 3;
	(void) lrg_mesh_data_set_positions (mesh, (const gfloat *) (gpointer) pile.p->data, (gsize) n * 3);
	(void) lrg_mesh_data_set_normals (mesh, (const gfloat *) (gpointer) pile.n->data, (gsize) n * 3);
	(void) lrg_mesh_data_set_uvs (mesh, (const gfloat *) (gpointer) pile.uv->data, (gsize) n * 2);
	(void) lrg_mesh_data_set_uv2 (mesh, (const gfloat *) (gpointer) pile.uv2->data, (gsize) n * 2);
	(void) lrg_mesh_data_set_colors (mesh, (const gfloat *) (gpointer) pile.color->data, (gsize) n * 4);
	(void) lrg_mesh_data_set_tangents (mesh, (const gfloat *) (gpointer) pile.root->data, (gsize) n * 4);
	lrg_mesh_data_begin_submesh (mesh, "bark", 0);
	lrg_mesh_data_add_indices (mesh, (const guint32 *) (gpointer) pile.index->data, split);
	lrg_mesh_data_begin_submesh (mesh, "leaves", 1);
	lrg_mesh_data_add_indices (mesh, (const guint32 *) (gpointer) pile.index->data + split, pile.index->len - split);
	g_array_unref (pile.p);
	g_array_unref (pile.n);
	g_array_unref (pile.uv);
	g_array_unref (pile.uv2);
	g_array_unref (pile.color);
	g_array_unref (pile.index);
	g_array_unref (pile.root);
	return mesh;
}

LrgMeshData *
lrg_tree_build (LrgTree *self,
                guint    variant,
                guint    detail)
{
	LrgMeshData *mesh;
	Skeleton     k;

	g_return_val_if_fail (LRG_IS_TREE (self), NULL);
	g_return_val_if_fail (detail < LRG_TREE_N_DETAILS, NULL);

	grow (self, variant, &k);
	mesh = mesh_of (self, &k, detail);
	skeleton_clear (&k);
	return mesh;
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

/* A leaf as a fan around its middle, along @along from @at. */
static void
put_leaf (Pile         *pile,
          const gfloat *base,
          GroomV3       at,
          GroomV3       along,
          GroomV3       normal,
          gfloat        length,
          gfloat        width,
          guint         lobes,
          guint32       key,
          gfloat        random)
{
	enum { N = 18 };
	const GroomV3 side = gv_unit_or (gv_cross (along, normal), gv (1.0f, 0.0f, 0.0f));
	const gfloat  tone = 1.0f + 0.7f * random * groom_rnd2 (key, 1);
	const gfloat  warm = random * groom_rnd2 (key, 2);
	gfloat        color[4], edge[4];
	guint32       first, middle;
	guint         i;

	color[0] = base[0] * tone * (1.0f + 0.5f * warm);
	color[1] = base[1] * tone;
	color[2] = base[2] * tone * (1.0f - 0.4f * warm);
	color[3] = 1.0f;
	for (i = 0; i < 3; i++)
		edge[i] = color[i] * 0.82f;
	edge[3] = 1.0f;
	middle = put (pile, gv_mad (at, along, 0.45f * length), normal, 0.0f, 0.0f, 0.0f, 0.0f, color);
	first = pile->p->len / 3;
	for (i = 0; i < N; i++)
	{
		gfloat  a = (gfloat) i / (gfloat) N * 2.0f * PI_F;
		/* pointed at both ends, widest below the middle */
		gfloat  y = 0.5f - 0.5f * cosf (a);
		gfloat  x = 0.5f * sinf (a) * (1.15f - 0.45f * y);
		GroomV3 p, n;

		if (lobes > 0)
			x *= 0.80f + 0.30f * cosf (y * (gfloat) lobes * 2.0f * PI_F);
		/* the halves fold up along the rib */
		p = gv_mad (gv_mad (at, along, y * length), side, x * width);
		p = gv_mad (p, normal, 0.35f * fabsf (x) * width);
		n = gv_unit_or (gv_mad (normal, side, x > 0.0f ? -0.35f : 0.35f), normal);
		put (pile, p, n, 0.0f, 0.0f, 0.0f, 0.0f, edge);
	}
	for (i = 0; i < N; i++)
	{
		const guint32 t[3] = { middle, first + i, first + (i + 1) % N };

		g_array_append_vals (pile->index, t, 3);
	}
}

static void
put_stick (Pile         *pile,
           const gfloat *bark,
           GroomV3       a,
           GroomV3       b,
           gfloat        width)
{
	const GroomV3 side = gv_unit_or (gv_cross (gv_sub (b, a), gv (0.0f, 0.0f, 1.0f)), gv (1.0f, 0.0f, 0.0f));
	const GroomV3 up = gv (0.0f, 0.0f, 1.0f);
	gfloat        color[4] = { bark[0] * 0.8f, bark[1] * 0.8f, bark[2] * 0.8f, 1.0f };
	guint32       v[4];

	v[0] = put (pile, gv_mad (a, side, -width), up, 0.0f, 0.0f, 0.0f, 0.0f, color);
	v[1] = put (pile, gv_mad (a, side, width), up, 0.0f, 0.0f, 0.0f, 0.0f, color);
	v[2] = put (pile, gv_mad (b, side, 0.5f * width), up, 0.0f, 0.0f, 0.0f, 0.0f, color);
	v[3] = put (pile, gv_mad (b, side, -0.5f * width), up, 0.0f, 0.0f, 0.0f, 0.0f, color);
	put_quad (pile, v[0], v[1], v[2], v[3]);
}

/* A twig from (0, 0) to (0, 1), within half a width of 0.375. */
static LrgMeshData *
twig_mesh (const Species *s,
           gint           kind,
           gfloat         random,
           guint32        seed)
{
	const guint  shoots = kind == LRG_TREE_SPECIES_SPRUCE ? 9 : 11;
	LrgMeshData *mesh = lrg_mesh_data_new ();
	gfloat       leaf[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, bark[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	Pile         pile;
	guint        i, j, n;

	pile.p = g_array_new (FALSE, FALSE, 4);
	pile.n = g_array_new (FALSE, FALSE, 4);
	pile.uv = g_array_new (FALSE, FALSE, 4);
	pile.uv2 = g_array_new (FALSE, FALSE, 4);
	pile.color = g_array_new (FALSE, FALSE, 4);
	pile.index = g_array_new (FALSE, FALSE, 4);
	pile.root = NULL;
	memcpy (leaf, s->leaf_color, sizeof s->leaf_color);
	memcpy (bark, s->bark_color, sizeof s->bark_color);
	lrg_mesh_data_color_from_srgb (leaf, leaf);
	lrg_mesh_data_color_from_srgb (bark, bark);
	put_stick (&pile, bark, gv (0.0f, 0.0f, 0.0f), gv (0.0f, 0.93f, 0.0f), 0.008f);
	for (i = 0; i <= shoots; i++)
	{
		/* the last one is the end of the twig itself */
		const guint32 key = lrg_hash_mix (seed ^ (i * 0x9e3779b9U + 1U));
		const gfloat  t = i == shoots ? 0.5f : 0.05f + 0.78f * ((gfloat) i + 0.5f * groom_rnd (key, 1)) / (gfloat) shoots;
		const gfloat  sign = i % 2 == 0 ? 1.0f : -1.0f;
		const gfloat  angle = i == shoots ? 0.0f : sign * (0.80f + (kind == LRG_TREE_SPECIES_SPRUCE ? 0.2f : 0.55f) * groom_rnd2 (key, 2));
		const gfloat  length = i == shoots ? 0.46f : MIN (0.38f * (1.15f - t), 0.33f) * (kind == LRG_TREE_SPECIES_SPRUCE ? 0.8f + 0.4f * groom_rnd (key, 3) : 0.45f + 0.75f * groom_rnd (key, 3));
		const GroomV3 from = gv (0.0f, t, 0.01f);
		const GroomV3 way = gv (sinf (angle), cosf (angle), 0.0f);
		const guint   leaves = s->leaves / (shoots + 1);

		put_stick (&pile, bark, from, gv_mad (from, way, length * 0.9f), 0.0045f);
		for (j = 0; j < leaves; j++)
		{
			const guint32 lk = lrg_hash_mix (key ^ (j * 0x85ebca6bU + 9U));
			const gfloat  u = ((gfloat) j + 0.6f) / (gfloat) leaves;
			const gfloat  off = (j % 2 == 0 ? 1.0f : -1.0f) * (kind == LRG_TREE_SPECIES_SPRUCE ? 0.9f : 0.75f + 0.4f * groom_rnd2 (lk, 3));
			gfloat        size = s->leaf * (0.7f + 0.55f * groom_rnd (lk, 4));
			GroomV3       at = gv_mad (from, way, length * u);
			GroomV3       along = j + 1 == leaves ? way : gv (sinf (angle + off), cosf (angle + off), 0.0f);
			GroomV3       normal = gv_unit_or (gv (0.55f * groom_rnd2 (lk, 5), 0.55f * groom_rnd2 (lk, 6), 1.0f), gv (0.0f, 0.0f, 1.0f));

			at.z = 0.02f + 0.10f * groom_rnd (lk, 7);
			along = gv_unit_or (gv_reject (along, normal), along);
			/* nothing sticks out of the picture */
			if (at.x + along.x * size > 0.365f || at.x + along.x * size < -0.365f)
				size = MAX ((0.365f - fabsf (at.x)) / MAX (fabsf (along.x), 0.01f), 0.02f);
			if (at.y + along.y * size > 0.99f)
				size = MAX ((0.99f - at.y) / MAX (along.y, 0.01f), 0.02f);
			put_leaf (&pile, leaf, at, along, normal, size, MAX (size * s->leaf_width, 0.007f), s->lobes, lk, random);
		}
	}
	n = pile.p->len / 3;
	(void) lrg_mesh_data_set_positions (mesh, (const gfloat *) (gpointer) pile.p->data, (gsize) n * 3);
	(void) lrg_mesh_data_set_normals (mesh, (const gfloat *) (gpointer) pile.n->data, (gsize) n * 3);
	(void) lrg_mesh_data_set_colors (mesh, (const gfloat *) (gpointer) pile.color->data, (gsize) n * 4);
	lrg_mesh_data_set_indices (mesh, (const guint32 *) (gpointer) pile.index->data, pile.index->len);
	g_array_unref (pile.p);
	g_array_unref (pile.n);
	g_array_unref (pile.uv);
	g_array_unref (pile.uv2);
	g_array_unref (pile.color);
	g_array_unref (pile.index);
	return mesh;
}

typedef struct
{
	const LrgTree *tree;
	Species        s;
	guint          size;
	guint8        *color;
	guint8        *normal;
} Picture;

static guint8
byte_of (gfloat value)
{
	return (guint8) (CLAMP (value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* One of the four twigs: its colours, then its normals. */
static void
paint_twig (guint    cell,
            gpointer user_data)
{
	const guint            ss = GROOM_SUPERSAMPLE;
	const Picture         *pic = (const Picture *) user_data;
	const guint            high = pic->size / 2;
	const guint            left = (guint) (BARK_WIDTH * (gfloat) pic->size);
	const guint            wide = (pic->size - left) / 2;
	const gfloat           bounds[4] = { -0.375f, 0.375f, 0.0f, 1.0f };
	const guint            x0 = left + (cell & 1U) * wide;
	const guint            y0 = (cell >> 1) * high;
	g_autoptr(LrgMeshData) twig = twig_mesh (&pic->s, pic->tree->species, pic->tree->color_random,
	                                         lrg_hash_mix (pic->tree->seed ^ (cell * 77U + 0x7e1U)));
	g_autoptr(LrgMeshData) relief = lrg_mesh_data_copy (twig);
	g_autofree gfloat     *seen = g_new0 (gfloat, (gsize) high * ss * wide * ss * 4);
	g_autofree gfloat     *bent = g_new0 (gfloat, (gsize) high * ss * wide * ss * 4);
	const gfloat          *normals = lrg_mesh_data_get_normals (twig, NULL);
	gfloat                *colors = lrg_mesh_data_edit_colors (relief);
	gfloat                 mean[3] = { 0.0f, 0.0f, 0.0f }, total = 0.0f;
	guint                  x, y, i, c;

	for (i = 0; i < lrg_mesh_data_get_n_vertices (relief); i++)
		for (c = 0; c < 3; c++)
			colors[i * 4 + c] = normals[i * 3 + c] * 0.5f + 0.5f;
	lrg_mesh_data_remove_attribute (relief, LRG_MESH_ATTRIBUTE_NORMAL);
	/* rows of the raster run along the twig */
	_lrg_groom_raster (twig, bounds, seen, high * ss, wide * ss);
	_lrg_groom_raster (relief, bounds, bent, high * ss, wide * ss);
	for (i = 0; i < high * ss * wide * ss; i++)
		if (seen[(gsize) i * 4 + 3] > 0.0f)
		{
			for (c = 0; c < 3; c++)
				mean[c] += seen[(gsize) i * 4 + c];
			total += 1.0f;
		}
	for (y = 0; y < high; y++)
		for (x = 0; x < wide; x++)
		{
			const gsize at = ((gsize) (y0 + y) * pic->size + x0 + x) * 4;
			gfloat      sum[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, n[3] = { 0.0f, 0.0f, 0.0f };

			for (i = 0; i < ss * ss; i++)
			{
				/* up in the picture is along the twig, right is its +x */
				const gsize row = (gsize) (wide - 1 - x) * ss + i / ss;
				const gsize column = (gsize) (high - 1 - y) * ss + i % ss;
				const gsize from = (row * high * ss + column) * 4;

				for (c = 0; c < 4; c++)
					sum[c] += seen[from + c];
				for (c = 0; c < 3; c++)
					n[c] += bent[from + c];
			}
			/* what is cut out has the mean colour, for the smaller copies */
			for (c = 0; c < 3; c++)
			{
				gfloat rest = (mean[c] / MAX (total, 1.0f)) * 2.0f;
				gfloat share = sum[3] / (gfloat) (ss * ss);

				n[c] = sum[3] > 0.0f ? n[c] / sum[3] : c == 2 ? 1.0f : 0.5f;
				sum[c] = (sum[c] + rest * 0.5f * (1.0f - share)) / MAX (sum[3] + (1.0f - share), 1e-3f);
			}
			sum[3] /= (gfloat) (ss * ss);
			lrg_mesh_data_color_to_srgb (sum, sum);
			for (c = 0; c < 4; c++)
				pic->color[at + c] = byte_of (sum[c]);
			pic->normal[at] = byte_of (n[0]);
			pic->normal[at + 1] = byte_of (n[1]);
			pic->normal[at + 2] = byte_of (0.8f);
			pic->normal[at + 3] = 255;
		}
}

/* The relief of the bark at u, v, 0 .. 1 each; repeats upward, and fits itself
 * mirrored to the sides. */
static gfloat
bark_height (const Picture *pic,
             gfloat         u,
             gfloat         v)
{
	const guint32 seed = pic->tree->seed + 91U;
	const gfloat  a = v * 2.0f * PI_F;
	const gfloat  x = u * 3.0f;
	gfloat        h;

	if (pic->tree->species == LRG_TREE_SPECIES_BIRCH)
	{
		/* smooth, with dark cracks across */
		gfloat line = lrg_noise_fbm3 (x * 0.55f, cosf (a) * 5.5f, sinf (a) * 5.5f, 4, 2.0f, 0.5f, 0.0f, seed);

		return 1.0f - groom_smooth (0.16f, 0.42f, line) + 0.1f * lrg_noise_simplex3 (x * 6.0f, cosf (a) * 9.0f, sinf (a) * 9.0f, seed + 1U);
	}
	/* long ridges that part and meet, much longer than wide, and finer ones
	 * on them */
	h = lrg_noise_fbm3 (x * 1.0f, cosf (a) * 1.1f, sinf (a) * 1.1f, 3, 2.0f, 0.5f, 0.0f, seed);
	h = groom_smooth (0.0f, 0.42f, fabsf (lrg_noise_simplex3 (x * 6.4f + h * 1.1f, cosf (a) * 0.72f, sinf (a) * 0.72f, seed + 2U))) *
	    (0.62f + 0.38f * groom_smooth (0.0f, 0.4f, fabsf (lrg_noise_simplex3 (x * 13.0f, cosf (a) * 2.4f, sinf (a) * 2.4f, seed + 5U))));
	return CLAMP (h * 0.8f + 0.25f * lrg_noise_fbm3 (x * 9.0f, cosf (a) * 7.0f, sinf (a) * 7.0f, 3, 2.0f, 0.55f, 0.0f, seed + 3U), 0.0f, 1.0f);
}

static void
paint_bark (guint    row,
            gpointer user_data)
{
	const Picture *pic = (const Picture *) user_data;
	const guint    wide = (guint) (BARK_WIDTH * (gfloat) pic->size);
	const gfloat   step = 1.0f / (gfloat) wide;
	const gfloat   v = ((gfloat) row + 0.5f) / (gfloat) pic->size;
	const gfloat   dv = 1.0f / (gfloat) pic->size;
	gfloat         base[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	guint          x, c;

	memcpy (base, pic->s.bark_color, sizeof pic->s.bark_color);
	lrg_mesh_data_color_from_srgb (base, base);
	for (x = 0; x < wide; x++)
	{
		const gfloat u = ((gfloat) x + 0.5f) * step;
		const gfloat h = bark_height (pic, u, v);
		const gfloat moss = groom_smooth (0.25f, 0.6f, lrg_noise_fbm3 (u * 2.0f, cosf (v * 2.0f * PI_F), sinf (v * 2.0f * PI_F), 4, 2.0f, 0.5f,
		                                                               0.0f, pic->tree->seed + 17U));
		const gfloat deep = pic->s.bark_rough * 2.6f;
		const gsize  at = ((gsize) row * pic->size + x) * 4;
		GroomV3      n = gv_unit_or (gv ((bark_height (pic, u - step, v) - bark_height (pic, u + step, v)) * deep,
		                                 (bark_height (pic, u, v + dv) - bark_height (pic, u, v - dv)) * deep, 1.0f), gv (0.0f, 0.0f, 1.0f));
		gfloat       color[4];

		for (c = 0; c < 3; c++)
			color[c] = base[c] * (pic->tree->species == LRG_TREE_SPECIES_BIRCH ? 0.10f + 0.95f * h : 0.30f + 0.95f * h);
		if (pic->tree->species != LRG_TREE_SPECIES_BIRCH)
		{
			color[0] += (0.055f - color[0]) * moss * 0.45f;
			color[1] += (0.070f - color[1]) * moss * 0.45f;
			color[2] += (0.022f - color[2]) * moss * 0.45f;
		}
		color[3] = 1.0f;
		lrg_mesh_data_color_to_srgb (color, color);
		for (c = 0; c < 4; c++)
			pic->color[at + c] = byte_of (color[c]);
		pic->normal[at] = byte_of (n.x * 0.5f + 0.5f);
		pic->normal[at + 1] = byte_of (n.y * 0.5f + 0.5f);
		pic->normal[at + 2] = byte_of (0.9f);
		pic->normal[at + 3] = 255;
	}
}

static void
paint (LrgTree  *self,
       guint     size,
       guint8  **out_color,
       guint8  **out_normal)
{
	Picture pic;

	pic.tree = self;
	pic.s = settings_of (self);
	pic.size = size;
	pic.color = (guint8 *) g_malloc0 ((gsize) size * size * 4);
	pic.normal = (guint8 *) g_malloc0 ((gsize) size * size * 4);
	lrg_parallel_rows (4, paint_twig, &pic);
	lrg_parallel_rows (size, paint_bark, &pic);
	*out_color = pic.color;
	*out_normal = pic.normal;
}

GrlImage *
lrg_tree_bake_texture (LrgTree   *self,
                       guint      size,
                       GrlImage **out_normal)
{
	g_autofree guint8 *color = NULL;
	g_autofree guint8 *normal = NULL;

	g_return_val_if_fail (LRG_IS_TREE (self), NULL);

	size = CLAMP (size, 128u, 4096u) & ~7u;
	paint (self, size, &color, &normal);
	if (out_normal != NULL)
		*out_normal = grl_image_new_from_pixels ((gint) size, (gint) size, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, normal);
	return grl_image_new_from_pixels ((gint) size, (gint) size, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, color);
}

/* ==========================================================================
 * Finished trees
 * ========================================================================== */

TreeModel *
_lrg_tree_model_ref (TreeModel *model)
{
	g_atomic_int_inc (&model->ref_count);
	return model;
}

void
_lrg_tree_model_unref (TreeModel *model)
{
	guint v, d;

	if (model == NULL || !g_atomic_int_dec_and_test (&model->ref_count))
		return;
	for (v = 0; v < TREE_MAX_VARIANTS; v++)
		for (d = 0; d < LRG_TREE_N_DETAILS; d++)
			g_clear_pointer (&model->mesh[v][d], lrg_mesh_data_free);
	g_free (model->color);
	g_free (model->normal);
	g_free (model->name);
	g_free (model);
}

/* Meshes and pictures of one tree one after the other: each part is a mesh in
 * bytes, with the pictures as lists of the first. */
GBytes *
_lrg_tree_model_to_bytes (const TreeModel *model)
{
	GByteArray *out = g_byte_array_new ();
	guint       v, d;

	for (v = 0; v < model->n_variants; v++)
		for (d = 0; d < LRG_TREE_N_DETAILS; d++)
		{
			g_autoptr(GBytes) part = NULL;
			LrgMeshNumbers    list[2];
			guint64           length;

			list[0].name = "color";
			list[0].numbers = (const guint32 *) (gconstpointer) model->color;
			list[1].name = "normal";
			list[1].numbers = (const guint32 *) (gconstpointer) model->normal;
			list[0].n = list[1].n = (gsize) model->size * model->size;
			part = _lrg_mesh_data_encode_plain (model->mesh[v][d], list, v + d == 0 ? 2 : 0);
			length = g_bytes_get_size (part);
			g_byte_array_append (out, (const guint8 *) &length, sizeof length);
			g_byte_array_append (out, (const guint8 *) g_bytes_get_data (part, NULL), (guint) length);
		}
	return g_byte_array_free_to_bytes (out);
}

gboolean
_lrg_tree_model_from_bytes (TreeModel *model,
                            GBytes    *bytes)
{
	const gsize   n = (gsize) model->size * model->size;
	gsize         left = 0;
	const guint8 *data = (const guint8 *) g_bytes_get_data (bytes, &left);
	gsize         at = 0;
	guint         v, d;

	for (v = 0; v < model->n_variants; v++)
		for (d = 0; d < LRG_TREE_N_DETAILS; d++)
		{
			g_autoptr(GBytes)     part = NULL;
			g_autoptr(GHashTable) lists = NULL;
			guint64               length = 0;

			if (left - at < sizeof length)
				return FALSE;
			memcpy (&length, data + at, sizeof length);
			at += sizeof length;
			if (length > left - at)
				return FALSE;
			part = g_bytes_new_from_bytes (bytes, at, (gsize) length);
			at += (gsize) length;
			model->mesh[v][d] = _lrg_mesh_data_decode (part, NULL, &lists, NULL);
			if (model->mesh[v][d] == NULL || lrg_mesh_data_get_n_vertices (model->mesh[v][d]) > MOST_VERTICES || lrg_mesh_data_get_n_submeshes (model->mesh[v][d]) != 2 ||
			    lrg_mesh_data_get_uv2 (model->mesh[v][d], NULL) == NULL || lrg_mesh_data_get_colors (model->mesh[v][d], NULL) == NULL ||
			    lrg_mesh_data_get_normals (model->mesh[v][d], NULL) == NULL || lrg_mesh_data_get_uvs (model->mesh[v][d], NULL) == NULL)
				return FALSE;
			if (v + d == 0)
			{
				const GArray *color = (const GArray *) g_hash_table_lookup (lists, "color");
				const GArray *normal = (const GArray *) g_hash_table_lookup (lists, "normal");

				if (color == NULL || normal == NULL || color->len != n || normal->len != n)
					return FALSE;
				model->color = (guint8 *) g_memdup2 (color->data, n * 4);
				model->normal = (guint8 *) g_memdup2 (normal->data, n * 4);
			}
		}
	return TRUE;
}

TreeModel *
_lrg_tree_load_model (const gchar  *path,
                      GError      **error)
{
	LrgAssetCache          *cache = lrg_asset_cache_get_default ();
	g_autofree gchar       *contents = NULL;
	gsize                   length = 0;
	g_autoptr(LrgTree)      tree = g_file_get_contents (path, &contents, &length, error)
		? load_text (contents, (gssize) length, path, error) : NULL;
	g_autoptr(LrgAssetKey)  key = lrg_asset_key_new ("tree", TREE_VERSION);
	g_autoptr(GBytes)       bytes = NULL;
	g_autoptr(GBytes)       made = NULL;
	TreeModel              *model;
	Species                 s;
	guint                   v, d;

	if (tree == NULL)
		return NULL;
	s = settings_of (tree);
	model = g_new0 (TreeModel, 1);
	model->ref_count = 1;
	model->n_variants = MIN (tree->variants, TREE_MAX_VARIANTS);
	model->size = TEXTURE_SIZE;
	model->translucency = s.translucency;
	model->keep[0] = model->larger[0] = 1.0f;
	for (d = 1; d < LRG_TREE_N_DETAILS; d++)
	{
		model->keep[d] = s.keep[d - 1];
		model->larger[d] = larger_of (s.keep[d - 1]);
	}
	/* light through a leaf is yellower than light from it */
	model->glow[0] = 0.92f;
	model->glow[1] = 1.0f;
	model->glow[2] = 0.48f;
	/* the bytes that were parsed, whatever the file says by now */
	lrg_asset_key_add_data (key, contents, length);
	bytes = lrg_asset_cache_load (cache, key);
	model->name = lrg_asset_key_to_string (key);
	if (bytes != NULL && _lrg_tree_model_from_bytes (model, bytes))
		return model;
	g_clear_pointer (&model->color, g_free);
	g_clear_pointer (&model->normal, g_free);
	for (v = 0; v < model->n_variants; v++)
	{
		Skeleton k;

		grow (tree, v, &k);
		for (d = 0; d < LRG_TREE_N_DETAILS; d++)
		{
			g_clear_pointer (&model->mesh[v][d], lrg_mesh_data_free);
			model->mesh[v][d] = mesh_of (tree, &k, d);
		}
		skeleton_clear (&k);
	}
	paint (tree, model->size, &model->color, &model->normal);
	made = _lrg_tree_model_to_bytes (model);
	(void) lrg_asset_cache_store (cache, key, made);
	return model;
}
