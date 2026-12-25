/* lrg-made-of.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMadeOf: what a thing is made of, and the older descriptions filled from it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../lrg-log.h"
#include "lrg-failure-component.h"
#include "lrg-failure-coupling-private.h"
#include "lrg-layers.h"
#include "lrg-made-of-private.h"
#include "lrg-make-level-private.h"
#include "lrg-substance-bridge-private.h"
#include "lrg-substance-library.h"
#include "lrg-substance-private.h"
#include "lrg-substance-parts.h"
#include "lrg-weight-component.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"

/* m: how thick a layer is taken for that fills a thing whose size nobody knows (a guess) */
#define SOME_WALL   0.1
/* Pa, kg/m3: what is softer and lighter than this fills a hollow and is no leaf of a wall:
 * mineral wool, down, foam (a guess) */
#define SOFT        2e7
#define LIGHT       250.0
/* rho c of air at 20 C, and its speed of sound */
#define AIR_RESISTS 413.0
#define AIR_SPEED   343.0

struct _LrgMadeOf
{
	gatomicrefcount refs;
	gchar          *text;
	GArray         *coats;       /* FailureCoat, from the front to the back; at least one */
	gdouble         through;     /* m of the whole thing with the air in it; 0: not known */
	gfloat          size[3];     /* m of the thing, 0 when it is not known */
	gboolean        all_round;   /* the layers lie round it, as weight has them, not only one behind the other */
	gdouble         temperature;
	gdouble         wetness;
	gdouble         lost;
};

G_DEFINE_BOXED_TYPE (LrgMadeOf, lrg_made_of, lrg_made_of_ref, lrg_made_of_unref)

static const FailureCoat *
coat_of (LrgMadeOf *self,
         guint      i)
{
	return &g_array_index (self->coats, FailureCoat, i);
}

static LrgMadeOf *
made_of_words (const gchar *words,
               gboolean     from_front,
               gdouble      through)
{
	LrgMadeOf *self;
	GArray    *coats;
	gboolean   hollow = FALSE;
	guint      i;

	through = isfinite (through) && through > 0.0 ? through : 0.0;
	coats = _lrg_failure_coupling_coats_of (words, from_front, through, &hollow);
	if (coats->len == 0)
	{
		g_array_unref (coats);
		return NULL;
	}
	for (i = 0; i < coats->len; i++)
	{
		FailureCoat *coat = &g_array_index (coats, FailureCoat, i);

		if (!(coat->thickness > 0.0))
			coat->thickness = SOME_WALL;
		/* a mile of stone is as good as ten */
		coat->thickness = MIN (coat->thickness, 1e4);
		coat->gap = CLAMP (coat->gap, 0.0, 1e4);
	}
	self = g_new0 (LrgMadeOf, 1);
	g_atomic_ref_count_init (&self->refs);
	self->text = g_strdup (words);
	self->coats = coats;
	self->through = through;
	self->all_round = !from_front;
	self->temperature = LRG_SUBSTANCE_USUAL_TEMPERATURE;
	return self;
}

LrgMadeOf *
lrg_made_of_new (const gchar  *text,
                 gdouble       through,
                 GError      **error)
{
	g_autofree gchar     *first = NULL;
	g_autoptr(LrgLayers)  layers = NULL;
	LrgMadeOf            *self;

	g_return_val_if_fail (text != NULL, NULL);
	/* one list for each collider: the first is the thing itself */
	first = g_strndup (text, strcspn (text, ";"));
	layers = lrg_layers_new_from_text (first, error);
	if (layers == NULL)
		return NULL;
	self = made_of_words (text, FALSE, through);
	if (self == NULL)
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "\"%s\": none of these is a material of the library", text);
	return self;
}

LrgMadeOf *
lrg_made_of_ref (LrgMadeOf *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	g_atomic_ref_count_inc (&self->refs);
	return self;
}

void
lrg_made_of_unref (LrgMadeOf *self)
{
	if (self == NULL || !g_atomic_ref_count_dec (&self->refs))
		return;
	g_free (self->text);
	g_array_unref (self->coats);
	g_free (self);
}

/* ==========================================================================
 * Things of a level
 * ========================================================================== */

/* What the entity itself says; @from_front as a panel says it. */
static gchar *
words_of (LrgEntity3D *entity,
          gboolean    *from_front)
{
	static const struct
	{
		GType (*type) (void);
		gboolean from_front;
	} sayers[] = { { lrg_weight_component_get_type, FALSE }, { lrg_failure_component_get_type, TRUE } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (sayers); i++)
	{
		LrgComponent *it = lrg_entity3d_get_component (entity, sayers[i].type ());
		gchar        *words = NULL;

		if (it == NULL || !lrg_component_get_enabled (it))
			continue;
		g_object_get (it, "made-of", &words, NULL);
		if (words != NULL && *words != '\0')
		{
			*from_front = sayers[i].from_front;
			return words;
		}
		g_free (words);
	}
	return NULL;
}

gchar *
_lrg_made_of_find_words (LrgEntity3D *entity,
                         gboolean    *from_front)
{
	gchar *words = NULL;

	for (; entity != NULL && words == NULL; entity = lrg_entity3d_get_parent (entity))
		words = words_of (entity, from_front);
	return words;
}

/* Metres along its axes; FALSE when that is not known.  Sets @solid when the thing is a
 * body and no shell that somebody drew. */
static gboolean
size_of (LrgEntity3D *entity,
         gfloat      *size,
         gboolean    *solid)
{
	LrgComponent *collider = lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
	LrgComponent *drawn = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	gfloat        scale[3];
	guint         k;

	lrg_entity3d_get_world_scale (entity, scale);
	*solid = TRUE;
	if (collider != NULL && !lrg_collider_component3d_get_trigger (LRG_COLLIDER_COMPONENT3D (collider)))
	{
		const LrgCollider3DKind    kind = lrg_collider_component3d_get_kind (LRG_COLLIDER_COMPONENT3D (collider));
		g_autoptr(LrgPhysicsShape) shape = NULL;
		gfloat                     low[3];
		gfloat                     high[3];

		if (kind != LRG_COLLIDER3D_MESH && kind != LRG_COLLIDER3D_CONVEX && kind != LRG_COLLIDER3D_PLANE)
			shape = lrg_collider_component3d_build_shape (LRG_COLLIDER_COMPONENT3D (collider), scale);
		if (shape != NULL)
		{
			lrg_physics_shape_get_local_bounds (shape, low, high);
			for (k = 0; k < 3; k++)
				size[k] = high[k] - low[k];
			return size[0] > 0.0f && size[1] > 0.0f && size[2] > 0.0f && isfinite (size[0] + size[1] + size[2]);
		}
	}
	if (drawn != NULL)
	{
		LrgMeshRendererComponent *mr = LRG_MESH_RENDERER_COMPONENT (drawn);
		LrgBoundingBox3D          box;

		*solid = lrg_mesh_renderer_component_get_mesh_asset (mr) == NULL && lrg_mesh_renderer_component_get_mesh_data (mr) == NULL &&
		         lrg_mesh_renderer_component_get_primitive (mr) != LRG_PRIMITIVE_MESH;
		if (*solid && lrg_mesh_renderer_component_get_primitive (mr) == LRG_PRIMITIVE_CUBE)
			lrg_mesh_renderer_component_get_size (mr, size);
		else if (lrg_component_get_bounds (drawn, &box))
		{
			size[0] = box.max.x - box.min.x;
			size[1] = box.max.y - box.min.y;
			size[2] = box.max.z - box.min.z;
		}
		else
			return FALSE;
		for (k = 0; k < 3; k++)
			size[k] *= fabsf (scale[k]);
		return size[0] > 0.0f && size[1] > 0.0f && size[2] > 0.0f && isfinite (size[0] + size[1] + size[2]);
	}
	return FALSE;
}

LrgMadeOf *
lrg_made_of_find (LrgEntity3D *entity)
{
	g_autofree gchar *words = NULL;
	LrgMadeOf        *self;
	gfloat            size[3] = { 0.0f, 0.0f, 0.0f };
	gdouble           state[4];
	gboolean          from_front = FALSE;
	gboolean          solid = TRUE;
	gboolean          known;

	g_return_val_if_fail (LRG_IS_ENTITY3D (entity), NULL);
	words = _lrg_made_of_find_words (entity, &from_front);
	if (words == NULL)
		return NULL;
	known = size_of (entity, size, &solid);
	self = made_of_words (words, from_front, known && solid ? MIN (MIN (size[0], size[1]), size[2]) : 0.0);
	if (self == NULL)
	{
		static GMutex      lock;
		static GHashTable *told;
		gboolean           news;

		/* once for each of them, or a game with a slip of the pen wonders for long */
		g_mutex_lock (&lock);
		if (told == NULL)
			told = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
		news = g_hash_table_size (told) < 1000u && g_hash_table_add (told, g_strdup (words));
		g_mutex_unlock (&lock);
		if (news)
			lrg_message (LRG_LOG_DOMAIN_CORE, "made-of: \"%s\" of \"%s\" is no material of the library", words, lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "?");
		return NULL;
	}
	if (known)
		memcpy (self->size, size, sizeof size);
	if (_lrg_make_read_condition (entity, &state[0], &state[1], &state[2], &state[3]))
		lrg_made_of_set_state (self, state[0], state[1], state[2]);
	return self;
}

LrgMadeOf *
lrg_made_of_find_for (LrgEntity3D *entity,
                      const gchar *part)
{
	g_return_val_if_fail (entity == NULL || LRG_IS_ENTITY3D (entity), NULL);
	g_return_val_if_fail (part != NULL, NULL);
	/* nobody has said a word about materials */
	if (entity == NULL || lrg_substance_parts_get_generation () == 0 || !lrg_substance_part_is_on (G_OBJECT (entity), part))
		return NULL;
	return lrg_made_of_find (entity);
}

gchar *
_lrg_made_of_mark (LrgMadeOf *self)
{
	/* in steps: a wall that dries is not another one at every look */
	return g_strdup_printf ("%s@%.3g,%.0f,%.2f,%.4f,%u", self->text, self->through, self->temperature / 50.0, self->wetness, self->lost,
	                        _lrg_substance_get_changes ());
}

/* ==========================================================================
 * Answers
 * ========================================================================== */

const gchar *
lrg_made_of_get_text (LrgMadeOf *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return self->text;
}

/* by name, in the state it is in */
static gdouble
ask (LrgMadeOf    *self,
     LrgSubstance *substance,
     const gchar  *name,
     gdouble       otherwise)
{
	const gdouble v = lrg_substance_get_at (substance, lrg_substance_property_find (name), self->temperature, self->wetness, LRG_SUBSTANCE_USUAL_RATE);

	return isfinite (v) ? v : otherwise;
}

/* What is left of a layer: the outermost lose first, on both sides. */
static gdouble
left_of (LrgMadeOf *self,
         guint      index)
{
	gdouble thick = coat_of (self, index)->thickness;
	guint   side;
	guint   i;

	for (side = 0; side < 2 && self->lost > 0.0; side++)
	{
		gdouble before = 0.0;

		/* what lies further out on that side went before it */
		for (i = side == 0 ? 0u : index + 1u; i < (side == 0 ? index : self->coats->len); i++)
			before += coat_of (self, i)->thickness;
		thick -= CLAMP (self->lost - before, 0.0, coat_of (self, index)->thickness);
	}
	return MAX (thick, 0.0);
}

LrgSubstance *
lrg_made_of_get_outside (LrgMadeOf *self)
{
	guint i;

	g_return_val_if_fail (self != NULL, NULL);
	for (i = 0; i + 1u < self->coats->len && !(left_of (self, i) > 0.0); i++)
		;
	return coat_of (self, i)->substance;
}

static guint
main_of (LrgMadeOf *self)
{
	gdouble most = -1.0;
	guint   best = 0;
	guint   i;

	for (i = 0; i < self->coats->len; i++)
	{
		const gdouble holds = left_of (self, i) * ask (self, coat_of (self, i)->substance, "tensile-strength", 0.0);

		if (holds > most)
		{
			most = holds;
			best = i;
		}
	}
	return best;
}

LrgSubstance *
lrg_made_of_get_main (LrgMadeOf *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return coat_of (self, main_of (self))->substance;
}

guint
lrg_made_of_get_n_layers (LrgMadeOf *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->coats->len;
}

LrgSubstance *
lrg_made_of_get_layer (LrgMadeOf *self,
                       guint      index,
                       gdouble   *out_thickness,
                       gdouble   *out_gap)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (index >= self->coats->len)
		return NULL;
	if (out_thickness != NULL)
		*out_thickness = left_of (self, index);
	if (out_gap != NULL)
		*out_gap = coat_of (self, index)->gap;
	return coat_of (self, index)->substance;
}

gdouble
lrg_made_of_get_thickness (LrgMadeOf *self)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);
	for (i = 0; i < self->coats->len; i++)
		sum += left_of (self, i);
	return sum;
}

static gdouble
mass_of (LrgMadeOf *self,
         guint      i)
{
	const gdouble density = lrg_substance_get_wet_density (coat_of (self, i)->substance, self->wetness);

	return isfinite (density) ? density * left_of (self, i) : 0.0;
}

gdouble
lrg_made_of_get_area_mass (LrgMadeOf *self)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);
	for (i = 0; i < self->coats->len; i++)
		sum += mass_of (self, i);
	return sum;
}

void
lrg_made_of_set_state (LrgMadeOf *self,
                       gdouble    temperature,
                       gdouble    wetness,
                       gdouble    lost)
{
	g_return_if_fail (self != NULL);
	if (isfinite (temperature) && temperature >= 0.0)
		self->temperature = MIN (temperature, 1e4);
	if (isfinite (wetness) && wetness >= 0.0)
		self->wetness = MIN (wetness, 100.0);
	if (isfinite (lost) && lost >= 0.0)
		self->lost = lost;
}

void
lrg_made_of_get_state (LrgMadeOf *self,
                       gdouble   *out_temperature,
                       gdouble   *out_wetness,
                       gdouble   *out_lost)
{
	g_return_if_fail (self != NULL);
	if (out_temperature != NULL)
		*out_temperature = self->temperature;
	if (out_wetness != NULL)
		*out_wetness = self->wetness;
	if (out_lost != NULL)
		*out_lost = self->lost;
}

const gfloat *
_lrg_made_of_get_size (LrgMadeOf *self)
{
	return self->size;
}

gdouble
_lrg_made_of_get_through (LrgMadeOf *self)
{
	return self->through;
}

gdouble
_lrg_made_of_get_wall (LrgMadeOf *self,
                       gboolean  *out_hollow)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < self->coats->len && (i == 0 || !(coat_of (self, i)->gap > 0.0)); i++)
		sum += left_of (self, i);
	*out_hollow = i < self->coats->len;
	return sum;
}

/* ==========================================================================
 * Sound through it
 * ========================================================================== */

/* Layers that lie on each other and move as one. */
typedef struct
{
	gdouble mass;                /* kg/m2 */
	gdouble bends;               /* N m */
	gdouble loss;
	gdouble gap;                 /* m of air or wool before it */
	gboolean filled;             /* there is wool in it */
} Leaf;

static guint
find_leaves (LrgMadeOf *self,
             Leaf      *leaves,
             guint      most)
{
	guint    n = 0;
	gdouble  gap = 0.0;
	gboolean filled = FALSE;
	guint    i = 0;

	while (i < self->coats->len && n < most)
	{
		gdouble stretch = 0.0;
		gdouble middle = 0.0;
		gdouble at = 0.0;
		guint   from;
		guint   end;
		guint   k;
		Leaf   *leaf;

		/* wool in a wall is part of the hollow, unless it is all there is */
		if (self->coats->len > 1 && ask (self, coat_of (self, i)->substance, "stiffness", 1e9) < SOFT &&
		    ask (self, coat_of (self, i)->substance, "density", 1e3) < LIGHT)
		{
			gap += coat_of (self, i)->gap + left_of (self, i);
			filled = TRUE;
			i++;
			continue;
		}
		from = i;
		gap += coat_of (self, i)->gap;
		leaf = &leaves[n];
		memset (leaf, 0, sizeof *leaf);
		leaf->gap = gap;
		leaf->filled = filled;
		gap = 0.0;
		filled = FALSE;
		/* the plane in the middle that neither stretches nor shortens */
		for (end = from; end < self->coats->len; end++)
		{
			const gdouble thick = left_of (self, end);
			gdouble       plate;

			if (end > from && (coat_of (self, end)->gap > 0.0 || (ask (self, coat_of (self, end)->substance, "stiffness", 1e9) < SOFT &&
			                                                       ask (self, coat_of (self, end)->substance, "density", 1e3) < LIGHT)))
				break;
			plate = ask (self, coat_of (self, end)->substance, "stiffness", 1e9) /
			        (1.0 - pow (CLAMP (ask (self, coat_of (self, end)->substance, "poisson-ratio", 0.3), 0.0, 0.5), 2.0));
			stretch += plate * thick;
			middle += plate * thick * (at + 0.5 * thick);
			at += thick;
			leaf->mass += mass_of (self, end);
		}
		middle = stretch > 0.0 ? middle / stretch : 0.0;
		at = 0.0;
		for (k = from; k < end; k++)
		{
			const gdouble thick = left_of (self, k);
			const gdouble plate = ask (self, coat_of (self, k)->substance, "stiffness", 1e9) /
			                      (1.0 - pow (CLAMP (ask (self, coat_of (self, k)->substance, "poisson-ratio", 0.3), 0.0, 0.5), 2.0));
			const gdouble bends = plate * (thick * thick * thick / 12.0 + thick * (at + 0.5 * thick - middle) * (at + 0.5 * thick - middle));

			leaf->bends += bends;
			leaf->loss += bends * CLAMP (ask (self, coat_of (self, k)->substance, "damping", 0.01), 0.0, 1.0);
			at += thick;
		}
		leaf->loss = leaf->bends > 0.0 ? leaf->loss / leaf->bends : 0.0;
		i = end;
		if (leaf->mass > 0.0)
			n++;
		else
			gap = leaf->gap;
	}
	return n;
}

/* The law of mass for sound that comes from everywhere, in octaves. */
static gdouble
by_mass (gdouble mass,
         gdouble hz)
{
	const gdouble x = G_PI * hz * mass / AIR_RESISTS;

	return MAX (10.0 * log10 (1.0 + x * x) - 4.0, 0.0);
}

/* above the pitch @critical */
static gdouble
by_stiffness (const Leaf *leaf,
              gdouble     critical,
              gdouble     hz)
{
	const gdouble x = G_PI * hz * leaf->mass / AIR_RESISTS;
	/* its own, a hundredth at its edges, and what it hands on there (EN 12354-1, C.1) */
	const gdouble loss = leaf->loss + 0.01 + leaf->mass / (485.0 * sqrt (hz));

	return MAX (10.0 * log10 (1.0 + x * x) + MIN (10.0 * log10 (2.0 * loss * hz / (G_PI * critical)), 0.0), 0.0);
}

static gdouble
leaf_loss (const Leaf *leaf,
           gdouble     hz)
{
	const gdouble critical = leaf->bends > 0.0 ? AIR_SPEED * AIR_SPEED / (2.0 * G_PI) * sqrt (leaf->mass / leaf->bends) : INFINITY;
	gdouble       low;

	if (hz <= 0.5 * critical || !isfinite (critical))
		return by_mass (leaf->mass, hz);
	if (hz >= critical)
		return by_stiffness (leaf, critical, hz);
	low = by_mass (leaf->mass, 0.5 * critical);
	return low + (by_stiffness (leaf, critical, critical) - low) * log2 (2.0 * hz / critical);
}

gdouble
lrg_made_of_get_sound_loss (LrgMadeOf *self,
                            gdouble    frequency)
{
	Leaf    leaves[16];
	guint   n;
	gdouble sum;
	gdouble mass;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);
	if (!(frequency > 0.0) || !isfinite (frequency))
		return 0.0;
	frequency = CLAMP (frequency, 0.1, 1e6);
	n = find_leaves (self, leaves, G_N_ELEMENTS (leaves));
	if (n == 0)
		return 0.0;
	sum = leaf_loss (&leaves[0], frequency);
	mass = leaves[0].mass;
	for (i = 1; i < n; i++)
	{
		const Leaf   *leaf = &leaves[i];
		const gdouble last = leaves[i - 1u].mass;
		const gdouble gap = MAX (leaf->gap, 1e-4);
		/* where both swing against the air between them, and where a wave fits in there */
		const gdouble swings = 60.0 * sqrt ((last + leaf->mass) / (last * leaf->mass * gap));
		const gdouble fits = AIR_SPEED / (2.0 * G_PI * gap);

		mass += leaf->mass;
		/* an empty box: nothing in there swallows what goes to and fro, and the walls are
		 * joined at their edges: as if both lay on each other */
		if (!leaf->filled)
			sum = MAX (sum, leaf_loss (leaf, frequency)) + 20.0 * log10 (mass / MAX (last, leaf->mass));
		else if (frequency <= swings)
			sum = by_mass (mass, frequency);
		else
			sum = MAX (sum + leaf_loss (leaf, frequency) + 20.0 * log10 (2.0 * MIN (frequency / fits, 1.0)), by_mass (mass, swings));
	}
	return sum;
}

/* ==========================================================================
 * The older descriptions
 * ========================================================================== */

LrgAirMaterial *
lrg_made_of_make_air_material (LrgMadeOf      *self,
                               LrgAirMaterial *otherwise,
                               gboolean        sound,
                               gboolean        warmth)
{
	LrgSubstance             *outside;
	g_autoptr(LrgAirMaterial) mine = NULL;
	LrgAirMaterial           *out;
	gfloat                    bands[3][LRG_AIR_N_BANDS];
	guint                     i;

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (otherwise == NULL || LRG_IS_AIR_MATERIAL (otherwise), NULL);
	outside = lrg_made_of_get_outside (self);
	mine = lrg_substance_make_air_material (outside, MAX (left_of (self, 0), 1e-5));
	out = lrg_air_material_new (lrg_substance_get_name (outside));
	if (otherwise != NULL && !(sound && warmth))
	{
		gfloat heat[3];

		for (i = 0; i < LRG_AIR_N_BANDS; i++)
		{
			bands[0][i] = lrg_air_material_get_absorption (otherwise, i);
			bands[1][i] = lrg_air_material_get_scattering (otherwise, i);
		}
		lrg_air_material_set_absorption (out, bands[0]);
		lrg_air_material_set_scattering (out, bands[1]);
		lrg_air_material_set_wall_mass (out, lrg_air_material_get_wall_mass (otherwise));
		lrg_air_material_get_thermal (otherwise, &heat[0], &heat[1], &heat[2]);
		lrg_air_material_set_thermal (out, heat[0], heat[1], heat[2]);
	}
	/* cracks are the thing's, not the material's */
	if (otherwise != NULL)
		lrg_air_material_set_leakage (out, lrg_air_material_get_leakage (otherwise));
	if (sound)
	{
		for (i = 0; i < LRG_AIR_N_BANDS; i++)
		{
			bands[0][i] = lrg_air_material_get_absorption (mine, i);
			bands[1][i] = lrg_air_material_get_scattering (mine, i);
			bands[2][i] = (gfloat) pow (10.0, -0.1 * lrg_made_of_get_sound_loss (self, lrg_air_band_frequency (i)));
		}
		lrg_air_material_set_absorption (out, bands[0]);
		lrg_air_material_set_scattering (out, bands[1]);
		lrg_air_material_set_transmission (out, bands[2]);
		lrg_air_material_set_wall_mass (out, (gfloat) CLAMP (lrg_made_of_get_area_mass (self), 1e-4, 1e7));
	}
	if (warmth)
	{
		gdouble resists = 0.0;
		gdouble mass = 0.0;
		gdouble holds = 0.0;
		gdouble thick = 0.0;

		for (i = 0; i < self->coats->len; i++)
		{
			const gdouble gap = coat_of (self, i)->gap;
			const gdouble m = mass_of (self, i);

			resists += left_of (self, i) / MAX (ask (self, coat_of (self, i)->substance, "conductivity", 1.0), 1e-4);
			/* EN ISO 6946: air that stands in a gap of 25 mm or more, 0.18 m2 K/W; in
			 * thinner ones it conducts */
			resists += MIN (gap / 0.14, 0.18);
			mass += m;
			holds += m * MAX (ask (self, coat_of (self, i)->substance, "heat-capacity", 1000.0), 1.0);
			thick += left_of (self, i) + gap;
		}
		if (self->through > 0.0)
			thick = self->through;
		if (thick > 0.0 && resists > 0.0 && mass > 0.0)
			lrg_air_material_set_thermal (out, (gfloat) (thick / resists), (gfloat) (mass / thick), (gfloat) (holds / mass));
	}
	return out;
}

void
_lrg_made_of_fill_impact (LrgMadeOf   *self,
                          ImpactStuff *out)
{
	LrgSubstance *outside = lrg_made_of_get_outside (self);
	const gdouble along = ask (self, outside, "stiffness", 3e10);
	/* one presses on a board, and hits it, across its grain */
	const gdouble across = CLAMP (ask (self, outside, "grain-stiffness", 1.0), 1e-3, 1.0);
	Leaf          leaves[2];
	guint         n = find_leaves (self, leaves, G_N_ELEMENTS (leaves));
	guint         i;
	guint         k;

	memset (out, 0, sizeof *out);
	out->nearest = lrg_substance_get_impact_material (outside);
	out->along = along;
	out->stiffness = along * across;
	out->density = lrg_substance_get_wet_density (outside, self->wetness);
	out->hardness = ask (self, outside, "hardness", 1e8);
	out->loss = n > 0 ? leaves[0].loss : 0.01;
	out->sheet = n > 0 ? leaves[0].mass : 100.0;
	/* a plate of it bends both ways: the mean of the two */
	out->bends = (n > 0 ? leaves[0].bends : 1e3) * sqrt (across);
	for (k = 0; k < 3; k++)
		out->side[k] = self->size[k];
	/* the longest first */
	for (i = 0; i < 2; i++)
		for (k = 0; k < 2; k++)
			if (out->side[k] < out->side[k + 1u])
			{
				const gdouble x = out->side[k];

				out->side[k] = out->side[k + 1u];
				out->side[k + 1u] = x;
			}
	/* what has a hollow in it, or is a shell whose inside nobody spoke of */
	if (n > 1 || (self->through <= 0.0 && self->size[0] > 0.0f))
		for (i = 0; i < self->coats->len && (i == 0 || !(coat_of (self, i)->gap > 0.0)); i++)
			out->wall += left_of (self, i);
}

/* m3 of a layer by m3 of the whole thing: a box of boards has six walls.  With @section
 * m2 by m2 where it is cut across its longest side, which is what bears a load. */
static gdouble
volume_of (LrgMadeOf *self,
           guint      index,
           gboolean   section)
{
	const gdouble thick = left_of (self, index);
	gdouble       before = 0.0;
	gdouble       after = 0.0;
	gdouble       a;
	gdouble       b;
	gdouble       outer = 1.0;
	gdouble       inner = 1.0;
	guint         longest = self->size[0] >= self->size[1] && self->size[0] >= self->size[2] ? 0u : self->size[1] >= self->size[2] ? 1u : 2u;
	guint         i;

	if (!(self->through > 0.0))
		return 1.0 / self->coats->len;
	if (!self->all_round || !(self->size[0] > 0.0f && self->size[1] > 0.0f && self->size[2] > 0.0f))
		return CLAMP (thick / self->through, 0.0, 1.0);
	for (i = 0; i < self->coats->len; i++)
		if (i < index)
			before += coat_of (self, i)->thickness + coat_of (self, i)->gap;
		else if (i > index)
			after += coat_of (self, i)->thickness + coat_of (self, i)->gap;
	before += coat_of (self, index)->gap;
	/* what is lost is gone from its outer face */
	a = MIN (before, after);
	b = i == 1 || fabs (before - after) < 1e-9 * self->through ? 0.5 * self->through : a + coat_of (self, index)->thickness;
	a = MIN (b, a + MAX (coat_of (self, index)->thickness - thick, 0.0) * (b < 0.5 * self->through ? 1.0 : 0.5));
	for (i = 0; i < 3; i++)
	{
		if (section && i == longest)
			continue;
		outer *= MAX (1.0 - 2.0 * a / self->size[i], 0.0);
		inner *= MAX (1.0 - 2.0 * b / self->size[i], 0.0);
	}
	/* those on both sides are one, which counts twice in the list */
	return (outer - inner) * (b < 0.5 * self->through * (1.0 - 1e-9) ? 0.5 : 1.0);
}

LrgDestructionMaterial *
lrg_made_of_make_destruction_material (LrgMadeOf *self)
{
	BridgeState             state;
	LrgDestructionMaterial *out;
	const gchar            *bears[] = { "tensile-strength", "compressive-strength", "shear-strength", "toughness", "yield-strength" };
	gdouble                 share;
	guint                   main;
	guint                   i;

	g_return_val_if_fail (self != NULL, NULL);
	main = main_of (self);
	state.temperature = self->temperature;
	state.wetness = self->wetness;
	out = _lrg_substance_make_destruction_material_in (coat_of (self, main)->substance, &state);
	if (self->through > 0.0)
	{
		gdouble sum = 0.0;

		for (i = 0; i < self->coats->len; i++)
		{
			const gdouble density = lrg_substance_get_wet_density (coat_of (self, i)->substance, self->wetness);

			sum += isfinite (density) ? density * volume_of (self, i, FALSE) : 0.0;
		}
		g_object_set (out, "density", CLAMP (sum, 1.0, 1e5), NULL);
	}
	if (self->size[0] > 0.0f && self->size[1] > 0.0f && self->size[2] > 0.0f)
	{
		/* That number is metres, and a material has only a stretch.  A sheet that is pushed in
		 * by w over a patch of radius a is stretched by 2/3 (w / a)^2; a dent is taken to be
		 * half as wide as the thing (a guess). */
		const gdouble low = MIN (self->size[0], MIN (self->size[1], self->size[2]));
		const gdouble high = MAX (self->size[0], MAX (self->size[1], self->size[2]));
		const gdouble across = (gdouble) self->size[0] + self->size[1] + self->size[2] - low - high;
		gdouble       deep;

		g_object_get (out, "max-deformation", &deep, NULL);
		g_object_set (out, "max-deformation", MIN (deep, 0.25 * across * sqrt (1.5 * deep)), NULL);
	}
	/* what is one with it, a coat of plaster, does not count for what it bears */
	share = 0.0;
	for (i = 0; i < self->coats->len; i++)
		if (coat_of (self, i)->substance == coat_of (self, main)->substance)
			share += volume_of (self, i, TRUE);
	share = self->through > 0.0 ? CLAMP (share, 1e-3, 1.0) : 1.0;
	for (i = 0; i < G_N_ELEMENTS (bears) && share < 0.999; i++)
	{
		gdouble value;

		g_object_get (out, bears[i], &value, NULL);
		g_object_set (out, bears[i], value * share, NULL);
	}
	return out;
}

LrgDestructionMaterial *
_lrg_made_of_breaks_as (LrgEntity3D *entity)
{
	g_autoptr(LrgMadeOf) self = lrg_made_of_find_for (entity, "breaking");

	return self != NULL ? lrg_made_of_make_destruction_material (self) : NULL;
}

gdouble
_lrg_made_of_find_threshold (LrgDestructionMaterial *material,
                             gdouble                 volume)
{
	return sqrt (2.0 * lrg_destruction_material_get_density (material) * volume *
	             MAX (lrg_destruction_material_health_for_volume (material, volume), 0.0));
}

/* Whether what does not burn lies before what does, on both sides, and keeps the heat from
 * it: x^2 / (4 a) of a minute.  12.5 mm of gypsum board have two and a half by that, and
 * behind them wood begins to char after 21 minutes (EN 1995-1-2, 3.4.3.3): what is let
 * off here is covered for some eight, and then for good. */
static gboolean
is_covered (LrgMadeOf *self)
{
	guint side;
	guint i;

	for (side = 0; side < 2; side++)
	{
		gdouble waits = 0.0;

		for (i = 0; i < self->coats->len; i++)
		{
			const guint   at = side == 0 ? i : self->coats->len - 1u - i;
			LrgSubstance *of = coat_of (self, at)->substance;
			const gdouble thick = left_of (self, at);

			if (isfinite (ask (self, of, "ignition-point", NAN)) && thick > 0.0)
				break;
			waits += thick * thick / (4.0 * MAX (ask (self, of, "heat-diffusivity", 1e-6), 1e-9));
		}
		/* nothing burns, or it is met too soon */
		if (i == self->coats->len || waits < 60.0)
			return FALSE;
	}
	return TRUE;
}

/* The layer that feeds a fire: the one with most to burn that the heat gets to. */
static guint
burning_layer (LrgMadeOf       *self,
               LrgFireProfile **out_profile)
{
	BridgeState     state;
	LrgFireProfile *out;
	gdouble         fuel;
	guint           best = 0;
	guint           i;

	state.temperature = self->temperature;
	state.wetness = self->wetness;
	out = _lrg_substance_make_fire_profile_in (coat_of (self, 0)->substance, &state);
	fuel = out->fuel_density * left_of (self, 0);
	for (i = 1; i < self->coats->len && !is_covered (self); i++)
	{
		g_autoptr(LrgFireProfile) one = _lrg_substance_make_fire_profile_in (coat_of (self, i)->substance, &state);
		const gdouble             holds = one->fuel_density * left_of (self, i);

		if (holds <= fuel)
			continue;
		lrg_fire_profile_free (out);
		fuel = holds;
		out = g_steal_pointer (&one);
		best = i;
	}
	*out_profile = out;
	return best;
}

LrgFireProfile *
lrg_made_of_make_fire_profile (LrgMadeOf *self)
{
	LrgFireProfile *out;

	g_return_val_if_fail (self != NULL, NULL);
	(void) burning_layer (self, &out);
	return out;
}

/* What Quintiere and Harkleroad (NBSIR 84-2943, 1984, table 2) measured of boards, by
 * k rho c of the same boards at rest: k and c rise with heat, and what is on its way to
 * burning takes heat too.  Fitted to their plywood of 6 and 13 mm, 0.46 and 0.54
 * (kW/(m2 K))^2 s, with the water of the wood counted apart. */
#define INERTIA_HOT 2.6
/* J/kg: warming water to its boiling point, and boiling it */
#define BOILS       2.59e6

gboolean
_lrg_made_of_fill_solid (LrgMadeOf   *self,
                         MadeOfSolid *out)
{
	g_autoptr(LrgFireProfile) profile = NULL;
	LrgSubstance             *of;
	gdouble                   thick;
	gdouble                   density;
	gdouble                   heat;
	gdouble                   rise;
	guint                     at;

	memset (out, 0, sizeof *out);
	at = burning_layer (self, &profile);
	of = coat_of (self, at)->substance;
	thick = MAX (left_of (self, at), 1e-5);
	/* the wet weight; the water is counted by itself below */
	density = MAX (ask (self, of, "density", 1000.0), 1.0);
	heat = MAX (lrg_substance_get (of, lrg_substance_property_find ("heat-capacity")), 100.0);
	if (!isfinite (heat))
		heat = 1000.0;
	out->inertia = 1.0;
	if (lrg_fire_profile_burns (profile))
	{
		const gdouble water = CLAMP (ask (self, of, "bound-water", 0.0), 0.0, 1.0) + self->wetness;

		/* water has to boil away before it is hot enough to burn */
		rise = MAX (profile->ignition_temperature - LRG_SUBSTANCE_USUAL_TEMPERATURE, 50.0);
		heat += water * BOILS / rise;
		out->inertia = INERTIA_HOT;
		/* the speed at which it is eaten, m/s: softwood's 0.65 mm a minute stand for 0.05 in
		 * a profile.  A sheet that stands free burns from both sides. */
		out->eaten = profile->burn_rate / 0.05 * 1.1e-5;
		out->sides = self->coats->len == 1 && self->through > 0.0 && !(coat_of (self, 0)->thickness < 0.99 * self->through) ? 2.0 : 1.0;
		out->burns = out->sides * out->eaten / thick;
		out->fuel = profile->fuel_density;
	}
	out->inertia *= MAX (ask (self, of, "conductivity", 1.0), 1e-3) * density * heat;
	out->holds = density * heat * thick;
	return TRUE;
}

gdouble
_lrg_made_of_get_solid_share (LrgMadeOf *self)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 1.0);
	for (i = 0; i < self->coats->len && self->through > 0.0; i++)
		sum += volume_of (self, i, FALSE);
	return self->through > 0.0 ? CLAMP (sum, 1e-3, 1.0) : 1.0;
}

gboolean
lrg_made_of_fill_hull_material (LrgMadeOf       *self,
                                LrgHullMaterial *out)
{
	BridgeState state;

	g_return_val_if_fail (self != NULL && out != NULL, FALSE);
	state.temperature = self->temperature;
	state.wetness = self->wetness;
	return _lrg_substance_fill_hull_material_in (lrg_made_of_get_main (self), &state, out);
}

LrgMaterial *
lrg_made_of_make_look (LrgMadeOf *self)
{
	/* what surfaces of a class look like to the eye: a guess for each */
	static const struct
	{
		const gchar *name;
		gfloat       rough;
	} usual[] = { { "metal", 0.38f }, { "wood", 0.6f }, { "stone", 0.88f }, { "glass", 0.04f }, { "ceramic", 0.2f }, { "plastic", 0.4f },
		          { "rubber", 0.75f }, { "composite", 0.35f }, { "cloth", 0.95f }, { "fibre", 0.9f }, { "tissue", 0.5f }, { "food", 0.7f },
		          { "ice", 0.15f }, { "loose", 0.95f } };
	LrgSubstance *outside;
	const gchar  *class_name;
	LrgMaterial  *out;
	gfloat        color[4];
	gfloat        rough = 0.6f;
	guint         i;

	g_return_val_if_fail (self != NULL, NULL);
	outside = lrg_made_of_get_outside (self);
	class_name = lrg_substance_get_class_name (outside);
	out = lrg_material_new ();
	for (i = 0; class_name != NULL && i < G_N_ELEMENTS (usual); i++)
		if (g_str_equal (class_name, usual[i].name))
			rough = usual[i].rough;
	if (!lrg_substance_get_color (outside, lrg_substance_property_find ("color"), color))
		color[0] = color[1] = color[2] = 0.6f;
	/* what is wet is darker and shines: a guess of how much */
	if (self->wetness > 0.0)
	{
		const gdouble most = ask (self, outside, "water-capacity", 0.0);
		const gfloat  wet = most > 0.0 ? (gfloat) MIN (self->wetness / most, 1.0) : 0.0f;

		for (i = 0; i < 3; i++)
			color[i] *= 1.0f - 0.4f * wet;
		rough *= 1.0f - 0.5f * wet;
	}
	lrg_material_set_name (out, lrg_substance_get_name (outside));
	lrg_material_set_base_color (out, color[0], color[1], color[2], 1.0f);
	lrg_material_set_roughness (out, rough);
	lrg_material_set_metallic (out, g_strcmp0 (class_name, "metal") == 0 ? 1.0f : 0.0f);
	if (g_strcmp0 (class_name, "glass") == 0)
	{
		lrg_material_set_transmission (out, 0.92f);
		lrg_material_set_ior (out, (gfloat) CLAMP (ask (self, outside, "refraction", 1.52), 1.0, 2.5));
	}
	return out;
}

LrgFoleyKind
lrg_made_of_get_footstep (LrgMadeOf *self)
{
	LrgSubstance *outside;
	const gchar  *class_name;
	gdouble       most;

	g_return_val_if_fail (self != NULL, LRG_FOLEY_FOOTSTEP_STONE);
	outside = lrg_made_of_get_outside (self);
	class_name = lrg_substance_get_class_name (outside);
	most = ask (self, outside, "water-capacity", 0.0);
	/* ice that lies in heaps is snow */
	if (g_strcmp0 (class_name, "loose") == 0 || (g_strcmp0 (class_name, "ice") == 0 && isfinite (ask (self, outside, "rest-angle", NAN))))
	{
		/* snow melts, what is wet to the brim is mud, coarse grains crunch */
		if (ask (self, outside, "melting-point", 1e4) < 280.0)
			return LRG_FOLEY_FOOTSTEP_SNOW;
		if (most > 0.0 && self->wetness > 0.8 * most)
			return LRG_FOLEY_FOOTSTEP_MUD;
		return ask (self, outside, "grain-size", 0.0) >= 2e-3 ? LRG_FOLEY_FOOTSTEP_GRAVEL : LRG_FOLEY_FOOTSTEP_DIRT;
	}
	if (g_strcmp0 (class_name, "wood") == 0)
		return LRG_FOLEY_FOOTSTEP_WOOD;
	/* no heel rings on carpet and hide */
	if (g_strcmp0 (class_name, "cloth") == 0 || g_strcmp0 (class_name, "fibre") == 0 || g_strcmp0 (class_name, "tissue") == 0 ||
	    g_strcmp0 (class_name, "food") == 0 || g_strcmp0 (class_name, "rubber") == 0)
		return LRG_FOLEY_FOOTSTEP_DIRT;
	return LRG_FOLEY_FOOTSTEP_STONE;
}
