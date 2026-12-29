/* lrg-headwear.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-headwear-private.h"
#include "../core/lrg-detmath-private.h"
#include "../core/lrg-data-loader.h"
#include "../core/lrg-math3d.h"
#include "../core/lrg-registry.h"
#include "../groom/lrg-groom-coat.h"
#include "../groom/lrg-groom-private.h"
#include "../groom/lrg-hair-style-private.h"
#include "../modelling/lrg-mesh-recipe.h"
#include "../substance/lrg-layers.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-private.h"

#define DEG (0.017453292519943295f)
#define GRAVITY (9.81)
#define AIR     (1.2)        /* kg/m3 */

/* ---- the head, for blows ----
 *
 * HEAD_MASS: of a man of 75 kg (6.9 %, Dempster 1955 has 8.1 % with the neck).
 * SKULL: N/m of scalp and bone together under something hard.  Skulls that were pressed fast
 * gave some 4 MN/m, slowly 0.8 MN/m; the scalp is in series with that.  From memory, a guess.
 * FAINTS, FAINTS_BY: m/s2 at which half of all lose consciousness, and how sharp that is.  A
 * guess round the 98 g that was the mean of concussed football players. */
#define HEAD_MASS  (4.6)
#define SKULL      (0.8e6)
#define FAINTS     (98.0 * GRAVITY)
#define FAINTS_BY  (16.0 * GRAVITY)
/* a crushed foam gets hard from this share of its thickness on, and has none left at that */
#define HARDENS    (0.55)
#define FLAT       (0.85)
#define HEAD_ROUND (0.09)    /* m */

#define F(member) G_STRUCT_OFFSET (LrgHeadwear, member)

/* middle, length and width are those of data/hair/head.mesh.yaml */
static const GroomField fields[] = {
	{ "name", GROOM_FIELD_STRING, F (name), 0, 0, 0, 0, 0, NULL, "What it is asked for by" },
	{ "title", GROOM_FIELD_STRING, F (title), 0, 0, 0, 0, 0, NULL, "What it is called" },
	{ "mesh", GROOM_FIELD_STRING, F (mesh), 0, 0, 0, 0, 0, NULL, "Mesh file, beside this one" },
	{ "strap-mesh", GROOM_FIELD_STRING, F (strap_mesh), 0, 0, 0, 0, 0, NULL, "Mesh file of what hangs from it and presses no hair" },
	{ "material", GROOM_FIELD_STRING, F (material), 0, 0, 0, 0, 0, NULL, "How it looks: an .rmat" },
	{ "texture", GROOM_FIELD_STRING, F (texture), 0, 0, 0, 0, 0, NULL, "A .texture.yaml that is painted on it" },
	{ "texture-size", GROOM_FIELD_UINT, F (texture_size), 16, 8192, 512, 0, 0, NULL, "Pixels of that" },
	{ "roughness", GROOM_FIELD_FLOAT, F (roughness), 0, 1, 0.8, 0, 0, NULL, "Without a material" },
	{ "metallic", GROOM_FIELD_FLOAT, F (metallic), 0, 1, 0, 0, 0, NULL, "Without a material" },
	{ "made-of", GROOM_FIELD_STRING, F (made_of), 0, 0, 0, 0, 0, NULL, "Its layers from the outside in: \"abs 4 mm, helmet-foam 30 mm\"" },
	{ "mass", GROOM_FIELD_FLOAT, F (mass), 0, 50, 0, 0, 0, NULL, "kg; 0: by its layers" },
	{ "middle", GROOM_FIELD_VEC3, F (middle), -10, 10, -0.0095, 1.6455, 0, NULL, "Middle of the skull it was made for" },
	{ "length", GROOM_FIELD_FLOAT, F (length), 0.05, 1, 0.195, 0, 0, NULL, "m from the forehead of that to the back" },
	{ "width", GROOM_FIELD_FLOAT, F (width), 0.05, 1, 0.150, 0, 0, NULL, "m across that above the ears" },
	{ "presses", GROOM_FIELD_BOOLEAN, F (presses), 0, 1, 1, 0, 0, NULL, "Hair lies under it" },
	{ "tucks", GROOM_FIELD_BOOLEAN, F (tucks), 0, 1, 0, 0, 0, NULL, "And does not come out below, as from a hood" },
	{ "grip", GROOM_FIELD_FLOAT, F (grip), 0, 10000, 2, 0, 0, NULL, "N by which its fit holds it" },
	{ "sits", GROOM_FIELD_FLOAT, F (sits), 0.001, 0.5, 0.03, 0, 0, NULL, "m it has to slide to be off" },
	{ "strap", GROOM_FIELD_FLOAT, F (strap), 0, 100000, 0, 0, 0, NULL, "N its strap bears; 0: it has none" },
	{ "sail", GROOM_FIELD_FLOAT, F (sail), 0, 10, 0.02, 0, 0, NULL, "m2 the wind takes hold of, with its drag" },
};

#undef F

G_DEFINE_FINAL_TYPE (LrgHeadwear, lrg_headwear, G_TYPE_OBJECT)

static void
lrg_headwear_get_property (GObject    *object,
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
lrg_headwear_set_property (GObject      *object,
                           guint         prop_id,
                           const GValue *value,
                           GParamSpec   *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
	{
		_lrg_groom_field_set (object, &fields[prop_id - 1], value, pspec);
		LRG_HEADWEAR (object)->weighs = -1.0;
	}
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_headwear_finalize (GObject *object)
{
	g_free (LRG_HEADWEAR (object)->folder);
	_lrg_groom_fields_clear (object, fields, G_N_ELEMENTS (fields));
	G_OBJECT_CLASS (lrg_headwear_parent_class)->finalize (object);
}

static void
lrg_headwear_class_init (LrgHeadwearClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_headwear_get_property;
	object_class->set_property = lrg_headwear_set_property;
	object_class->finalize = lrg_headwear_finalize;
	_lrg_groom_fields_install (object_class, fields, G_N_ELEMENTS (fields), 1);
}

static void
lrg_headwear_init (LrgHeadwear *self)
{
	_lrg_groom_fields_init (self, fields, G_N_ELEMENTS (fields));
	self->weighs = -1.0;
}

LrgHeadwear *
lrg_headwear_new (void)
{
	return (LrgHeadwear *) g_object_new (LRG_TYPE_HEADWEAR, NULL);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

#define HEADWEAR_TYPE_LIST (headwear_list_get_type ())
G_DECLARE_FINAL_TYPE (HeadwearList, headwear_list, HEADWEAR, LIST, GObject)

struct _HeadwearList
{
	GObject     parent_instance;
	GListStore *worn;
};

G_DEFINE_FINAL_TYPE (HeadwearList, headwear_list, G_TYPE_OBJECT)

static void
headwear_list_get_property (GObject    *object,
                            guint       prop_id,
                            GValue     *value,
                            GParamSpec *pspec)
{
	g_value_set_object (value, HEADWEAR_LIST (object)->worn);
}

static void
headwear_list_finalize (GObject *object)
{
	g_object_unref (HEADWEAR_LIST (object)->worn);
	G_OBJECT_CLASS (headwear_list_parent_class)->finalize (object);
}

static void
headwear_list_class_init (HeadwearListClass *klass)
{
	GParamSpec *spec = g_param_spec_object ("headwear", NULL, NULL, G_TYPE_LIST_MODEL, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	G_OBJECT_CLASS (klass)->get_property = headwear_list_get_property;
	G_OBJECT_CLASS (klass)->finalize = headwear_list_finalize;
	lrg_data_loader_set_param_item_type (spec, LRG_TYPE_HEADWEAR);
	g_object_class_install_property (G_OBJECT_CLASS (klass), 1, spec);
}

static void
headwear_list_init (HeadwearList *self)
{
	self->worn = g_list_store_new (LRG_TYPE_HEADWEAR);
}

static HeadwearList *
load_list (const gchar  *path,
           GError      **error)
{
	g_autoptr(LrgRegistry)   registry = lrg_registry_new ();
	g_autoptr(LrgDataLoader) loader = lrg_data_loader_new ();

	lrg_registry_register (registry, "headwear-list", HEADWEAR_TYPE_LIST);
	lrg_registry_register (registry, "headwear", LRG_TYPE_HEADWEAR);
	lrg_data_loader_set_registry (loader, registry);
	return (HeadwearList *) lrg_data_loader_load_composite_file (loader, path, HEADWEAR_TYPE_LIST, error);
}

static void
resolve (gchar       **file,
         const gchar  *folder)
{
	gchar *full;

	if (*file == NULL || **file == '\0' || g_path_is_absolute (*file))
		return;
	full = g_build_filename (folder, *file, NULL);
	g_free (*file);
	*file = full;
}

LrgHeadwear *
lrg_headwear_new_from_file (const gchar  *path,
                            const gchar  *name,
                            GError      **error)
{
	g_autoptr(HeadwearList) all = NULL;
	g_autofree gchar       *folder = NULL;
	guint                   i;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	all = load_list (path, error);
	if (all == NULL)
		return NULL;
	folder = g_path_get_dirname (path);
	for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (all->worn)); i++)
	{
		g_autoptr(LrgHeadwear) one = (LrgHeadwear *) g_list_model_get_item (G_LIST_MODEL (all->worn), i);
		const gchar           *problem = _lrg_groom_fields_problem (one);

		if (problem != NULL)
		{
			g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: /headwear/%u/%s", path, i, problem);
			return NULL;
		}
		if (name != NULL && g_strcmp0 (one->name, name) != 0)
			continue;
		if (one->mesh == NULL || *one->mesh == '\0')
		{
			g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: \"%s\" has no mesh", path, one->name != NULL ? one->name : "");
			return NULL;
		}
		resolve (&one->mesh, folder);
		resolve (&one->strap_mesh, folder);
		resolve (&one->material, folder);
		resolve (&one->texture, folder);
		return (LrgHeadwear *) g_steal_pointer (&one);
	}
	g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: there is nothing to wear called \"%s\"", path, name != NULL ? name : "");
	return NULL;
}

/* beside the hair of the engine */
static gchar *
preset_file (void)
{
	g_autofree gchar *hair = _lrg_hair_style_find_data ("styles.hair.yaml");
	g_autofree gchar *folder = hair != NULL ? g_path_get_dirname (hair) : NULL;
	g_autofree gchar *data = folder != NULL ? g_path_get_dirname (folder) : NULL;

	return data != NULL ? g_build_filename (data, "headwear", "headwear.headwear.yaml", NULL) : NULL;
}

LrgHeadwear *
lrg_headwear_new_for_name (const gchar  *name,
                           const gchar  *folder,
                           GError      **error)
{
	const gchar      *hash;
	g_autofree gchar *file = NULL, *path = NULL;

	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	if (g_str_has_prefix (name, "hat:"))
	{
		path = preset_file ();
		if (path == NULL)
		{
			g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "What the engine has to wear is not there (data/headwear/headwear.headwear.yaml)");
			return NULL;
		}
		return lrg_headwear_new_from_file (path, name + strlen ("hat:"), error);
	}
	hash = strrchr (name, '#');
	file = hash != NULL ? g_strndup (name, (gsize) (hash - name)) : g_strdup (name);
	path = folder != NULL && !g_path_is_absolute (file) ? g_build_filename (folder, file, NULL) : g_strdup (file);
	return lrg_headwear_new_from_file (path, hash != NULL ? hash + 1 : NULL, error);
}

gchar **
lrg_headwear_list_presets (void)
{
	g_autofree gchar       *path = preset_file ();
	g_autoptr(HeadwearList) all = path != NULL ? load_list (path, NULL) : NULL;
	GPtrArray              *names = g_ptr_array_new ();
	guint                   i;

	for (i = 0; all != NULL && i < g_list_model_get_n_items (G_LIST_MODEL (all->worn)); i++)
	{
		g_autoptr(LrgHeadwear) one = (LrgHeadwear *) g_list_model_get_item (G_LIST_MODEL (all->worn), i);

		g_ptr_array_add (names, g_strdup (one->name != NULL ? one->name : ""));
	}
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (names, FALSE);
}

/* ==========================================================================
 * On a head
 * ========================================================================== */

gboolean
_lrg_headwear_add_strap (LrgHeadwear  *self,
                         LrgMeshData  *mesh,
                         GError      **error)
{
	g_autoptr(LrgMeshData) strap = NULL;

	if (self->strap_mesh == NULL || *self->strap_mesh == '\0')
		return TRUE;
	strap = lrg_mesh_recipe_load_mesh (self->strap_mesh, error);
	if (strap == NULL)
		return FALSE;
	lrg_mesh_data_clear_submeshes (strap);
	lrg_mesh_data_set_material_slot_name (strap, 0, LRG_GROOM_STRAP_SLOT);
	lrg_mesh_data_append (mesh, strap, NULL);
	return TRUE;
}

LrgMeshData *
lrg_headwear_build_mesh (LrgHeadwear  *self,
                         GError      **error)
{
	g_return_val_if_fail (LRG_IS_HEADWEAR (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	if (self->mesh == NULL || *self->mesh == '\0')
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING, "\"%s\" has no mesh", self->name != NULL ? self->name : "headwear");
		return NULL;
	}
	{
		g_autoptr(LrgMeshData) mesh = lrg_mesh_recipe_load_mesh (self->mesh, error);

		return mesh != NULL && _lrg_headwear_add_strap (self, mesh, error) ? (LrgMeshData *) g_steal_pointer (&mesh) : NULL;
	}
}

gboolean
_lrg_headwear_fit (LrgHeadwear        *self,
                   const LrgMeshData  *head,
                   gfloat              spare,
                   const gfloat       *tilt,
                   const gfloat       *place,
                   gfloat             *at,
                   gfloat             *scale,
                   GError            **error)
{
	gfloat middle[3], length, width, turn[3], q[4], from[3];
	guint  k;

	if (!_lrg_hair_style_find_skull (head, middle, &length, &width, error))
		return FALSE;
	scale[0] = (length + 2.0f * spare) / self->length;
	scale[2] = (width + 2.0f * spare) / self->width;
	/* how high it is goes with how long the head is, and room on top is asked for once */
	scale[1] = (length + spare) / self->length;
	for (k = 0; k < 3; k++)
	{
		turn[k] = tilt != NULL ? tilt[k] * DEG : 0.0f;
		from[k] = self->middle[k] * scale[k];
	}
	lrg_math3d_euler_to_quat (turn, q);
	lrg_math3d_quat_rotate_vector (q, from, from);
	for (k = 0; k < 3; k++)
		at[k] = middle[k] + (place != NULL ? place[k] : 0.0f) - from[k];
	return TRUE;
}

gboolean
lrg_headwear_fit (LrgHeadwear        *self,
                  const LrgMeshData  *head,
                  gfloat              spare,
                  const gfloat       *tilt,
                  const gfloat       *place,
                  gfloat             *matrix,
                  GError            **error)
{
	gfloat at[3], scale[3], turn[3], q[4];
	guint  k;

	g_return_val_if_fail (LRG_IS_HEADWEAR (self), FALSE);
	g_return_val_if_fail (head != NULL && matrix != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	if (!_lrg_headwear_fit (self, head, spare, tilt, place, at, scale, error))
		return FALSE;
	for (k = 0; k < 3; k++)
		turn[k] = tilt != NULL ? tilt[k] * DEG : 0.0f;
	lrg_math3d_euler_to_quat (turn, q);
	lrg_math3d_compose_quat (at, q, scale, matrix);
	return TRUE;
}

/* ==========================================================================
 * A thing of the world
 * ========================================================================== */

gdouble
lrg_headwear_get_mass (LrgHeadwear *self)
{
	g_return_val_if_fail (LRG_IS_HEADWEAR (self), 0.0);
	if (self->mass > 0.0f)
		return self->mass;
	if (self->weighs < 0.0)
	{
		g_autoptr(LrgLayers)   layers = self->made_of != NULL && *self->made_of != '\0' ? lrg_layers_new_from_text (self->made_of, NULL) : NULL;
		g_autoptr(LrgMeshData) mesh = layers != NULL ? lrg_headwear_build_mesh (self, NULL) : NULL;

		/* a shell has two sides */
		self->weighs = mesh != NULL ? 0.5 * lrg_mesh_data_get_surface_area (mesh) * lrg_layers_get_area_mass (layers) : 0.0;
	}
	/* something that weighs nothing falls like nothing else */
	return MAX (self->weighs, 0.001);
}

gdouble
lrg_headwear_get_hold (LrgHeadwear *self)
{
	g_return_val_if_fail (LRG_IS_HEADWEAR (self), 0.0);
	return self->grip + self->strap + GRAVITY * lrg_headwear_get_mass (self);
}

gdouble
lrg_headwear_get_pull (LrgHeadwear *self,
                       gdouble      speed)
{
	g_return_val_if_fail (LRG_IS_HEADWEAR (self), 0.0);
	return isfinite (speed) ? 0.5 * AIR * speed * speed * self->sail : 0.0;
}

/* the hard shell and the soft layer under it */
static void
look_at_layers (LrgHeadwear *self,
                gdouble     *thick,       /* m of what is crushed */
                gdouble     *crush,       /* Pa */
                gdouble     *spread)      /* m round the blow that the shell takes along */
{
	const guint          strength = lrg_substance_property_find ("compressive-strength"), stiffness = lrg_substance_property_find ("stiffness");
	g_autoptr(LrgLayers) layers = NULL;
	gdouble              bends = 0.0, soft_stiff = 0.0;
	guint                i;

	*thick = *crush = *spread = 0.0;
	if (self == NULL || self->made_of == NULL || *self->made_of == '\0')
		return;
	layers = lrg_layers_new_from_text (self->made_of, NULL);
	for (i = 0; layers != NULL && i < lrg_layers_get_n (layers); i++)
	{
		LrgSubstance *s = lrg_layers_get_substance (layers, i);
		const gdouble t = lrg_layers_get_thickness (layers, i);
		gdouble       bears, stiff;

		if (s == NULL || !(t > 0.0))
			continue;
		bears = lrg_substance_get (s, strength);
		stiff = lrg_substance_get (s, stiffness);
		if (!isfinite (stiff))
			stiff = 0.0;
		/* what gives before bone does is what saves it: 5 MPa is a hard wood across */
		if (isfinite (bears) && bears > 0.0 && bears < 5e6 && t > *thick)
		{
			*thick = t;
			*crush = bears;
			soft_stiff = stiff;
		}
		else
			bends += stiff * t * t * t / 12.0;
	}
	/* a plate on a soft bed carries a load this far to all sides (Hetenyi) */
	if (*thick > 0.0 && bends > 0.0 && soft_stiff > 0.0)
		*spread = MIN (lrg_det_pow (bends / (soft_stiff / *thick), 0.25), HEAD_ROUND);
}

void
lrg_headwear_take_blow (LrgHeadwear *self,
                        gdouble      mass,
                        gdouble      speed,
                        gdouble      radius,
                        LrgHeadBlow *blow)
{
	const gdouble head = HEAD_MASS + (self != NULL ? lrg_headwear_get_mass (self) : 0.0);
	gdouble       meets, energy, done = 0.0, force = 0.0, thick, crush, spread, x = 0.0, round, middle = 0.0;
	guint         i;

	g_return_if_fail (self == NULL || LRG_IS_HEADWEAR (self));
	g_return_if_fail (blow != NULL);
	memset (blow, 0, sizeof *blow);
	if (!(mass > 0.0) || !isfinite (mass) || !isfinite (speed) || speed == 0.0)
		return;
	speed = fabs (speed);
	meets = mass * head / (mass + head);
	energy = 0.5 * meets * speed * speed;
	look_at_layers (self, &thick, &crush, &spread);
	round = 1.0 / (1.0 / HEAD_ROUND + 1.0 / CLAMP (isfinite (radius) ? radius : 1.0, 0.001, 1.0));
	/* foam first, by steps of its thickness, with the bone as a spring behind it */
	for (i = 1; thick > 0.0 && i <= 400; i++)
	{
		const gdouble at = FLAT * thick * i / 400.0, share = at / thick, dx = FLAT * thick / 400.0;
		const gdouble wide = MIN (G_PI * (2.0 * round * at + spread * spread), G_PI * HEAD_ROUND * HEAD_ROUND);
		const gdouble hard = share > HARDENS ? 1.0 + 8.0 * lrg_det_square ((share - HARDENS) / (FLAT - HARDENS)) : 1.0;
		const gdouble next = crush * hard * wide;

		if (done + 0.5 * (force + next) * dx + next * next / (2.0 * SKULL) >= energy)
			break;
		done += 0.5 * (force + next) * dx;
		force = next;
		x = at;
	}
	if (thick > 0.0)
	{
		blow->pressed = x;
		blow->is_through = i > 400;
		blow->taken = done;
	}
	if (thick > 0.0 && !blow->is_through)
		middle = force > 0.0 ? done / MAX (x, 1e-9) : 0.0;
	else
	{
		/* the rest of it goes into the bone, on top of what the foam handed on already */
		force = sqrt (2.0 * SKULL * MAX (energy - done, 0.0));
		middle = 0.5 * force;
	}
	/* less than the bone feels in the first step of a thick helmet */
	if (!(force > 0.0))
	{
		force = sqrt (2.0 * SKULL * energy);
		middle = 0.5 * force;
	}
	blow->force = force;
	blow->acceleration = force / head;
	blow->speed = meets * speed / head;
	blow->time = middle > 0.0 ? meets * speed / middle : 0.0;
	blow->dazes = 1.0 / (1.0 + lrg_det_exp (-(blow->acceleration - FAINTS) / FAINTS_BY));
	/* a tap does nothing at all */
	if (blow->acceleration < 0.3 * FAINTS)
		blow->dazes = 0.0;
}
