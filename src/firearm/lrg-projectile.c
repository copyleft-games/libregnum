/* lrg-projectile.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-data-folders-private.h"
#include "../graphics/lrg-terrain-asset-private.h"
#include "../core/lrg-detmath-private.h"
#include "../substance/lrg-substance-library.h"
#include "lrg-cartridge.h"
#include "lrg-projectile.h"

#define ENDING ".projectile.yaml"
#define LEAD   (1e8)       /* Pa at which a jacketed core of lead flows, as elsewhere in the engine */
#define BURNS  (8.0e6)     /* J/kg of an incendiary, the oxygen with it; metal alone has three times that: a guess */
#define BURSTS (5.0e6)     /* J/kg, of explosives in general */
#define AGREES (0.03)      /* by which the parts may weigh more or less than the whole */

struct _LrgProjectile
{
	GObject           parent_instance;
	gchar            *name;
	LrgTrajectoryBody body;
	GArray           *parts;      /* LrgProjectilePart, whose material is owned */
};

G_DEFINE_FINAL_TYPE (LrgProjectile, lrg_projectile, G_TYPE_OBJECT)

GType
lrg_projectile_piece_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_PROJECTILE_PIECE_CORE, "LRG_PROJECTILE_PIECE_CORE", "core" },
			{ LRG_PROJECTILE_PIECE_JACKET, "LRG_PROJECTILE_PIECE_JACKET", "jacket" },
			{ LRG_PROJECTILE_PIECE_PENETRATOR, "LRG_PROJECTILE_PIECE_PENETRATOR", "penetrator" },
			{ LRG_PROJECTILE_PIECE_TIP, "LRG_PROJECTILE_PIECE_TIP", "tip" },
			{ LRG_PROJECTILE_PIECE_HOLLOW, "LRG_PROJECTILE_PIECE_HOLLOW", "hollow" },
			{ LRG_PROJECTILE_PIECE_PAYLOAD, "LRG_PROJECTILE_PIECE_PAYLOAD", "payload" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgProjectilePiece", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_projectile_acts_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_PROJECTILE_ACTS_NONE, "LRG_PROJECTILE_ACTS_NONE", "none" },
			{ LRG_PROJECTILE_ACTS_BURNS, "LRG_PROJECTILE_ACTS_BURNS", "burns" },
			{ LRG_PROJECTILE_ACTS_BURSTS, "LRG_PROJECTILE_ACTS_BURSTS", "bursts" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgProjectileActs", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static const struct { const gchar *key; gsize offset; gdouble least; gdouble most; } numbers[] = {
	{ "mass", G_STRUCT_OFFSET (LrgTrajectoryBody, mass), 1e-6, 1.0 },
	{ "diameter", G_STRUCT_OFFSET (LrgTrajectoryBody, diameter), 1e-4, 0.1 },
	{ "length", G_STRUCT_OFFSET (LrgTrajectoryBody, length), 0.0, 0.5 },
	{ "coefficient", G_STRUCT_OFFSET (LrgTrajectoryBody, coefficient), 0.0, 10.0 },
	{ "tracer", G_STRUCT_OFFSET (LrgTrajectoryBody, tracer), 0.0, 0.1 },
	{ "burns", G_STRUCT_OFFSET (LrgTrajectoryBody, burns), 0.0, 30.0 },
	{ "dark", G_STRUCT_OFFSET (LrgTrajectoryBody, dark), 0.0, 10.0 }
};

/* the mapping at @path as one part; @one is empty at first and owns its material */
static gboolean
read_part (TerrainReader     *rd,
           YamlNode          *node,
           const gchar       *path,
           LrgProjectilePart *one)
{
	YamlMapping *map;
	gboolean     said = FALSE;
	guint        i;

	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *value = yaml_mapping_get_value (map, i);
		g_autofree gchar *full = g_strconcat (path, "/", key, NULL);
		const gchar      *text;
		gfloat            number;
		gint              piece;

		if (g_str_equal (key, "part"))
		{
			if (!_lrg_terrain_rd_enum (rd, value, full, LRG_TYPE_PROJECTILE_PIECE, &piece))
				return FALSE;
			one->piece = (LrgProjectilePiece) piece;
			said = TRUE;
		}
		else if (g_str_equal (key, "acts"))
		{
			if (!_lrg_terrain_rd_enum (rd, value, full, LRG_TYPE_PROJECTILE_ACTS, &piece))
				return FALSE;
			one->acts = (LrgProjectileActs) piece;
		}
		else if (g_str_equal (key, "material"))
		{
			if (!_lrg_terrain_rd_string (rd, value, full, &text))
				return FALSE;
			g_free ((gpointer) one->material);
			one->material = g_strdup (text);
		}
		else if (g_str_equal (key, "mass") || g_str_equal (key, "grains") || g_str_equal (key, "width") || g_str_equal (key, "length"))
		{
			const gboolean grains = key[0] == 'g';

			if (!_lrg_terrain_rd_number (rd, value, full, 0.0, grains ? 15432.0f : 1.0f, &number))
				return FALSE;
			if ((grains || key[0] == 'm') && one->mass > 0.0)
				return _lrg_terrain_rd_fail (rd, full, "its weight is said twice");
			if (grains)
				one->mass = (gdouble) number * LRG_GRAIN;
			else
				*(key[0] == 'm' ? &one->mass : key[0] == 'w' ? &one->width : &one->length) = (gdouble) number;
		}
		else
			return _lrg_terrain_rd_fail (rd, full, "unknown key");
	}
	if (!said)
		return _lrg_terrain_rd_fail (rd, path, "it has to say which part it is");
	if (one->acts != LRG_PROJECTILE_ACTS_NONE && one->piece != LRG_PROJECTILE_PIECE_PAYLOAD)
		return _lrg_terrain_rd_fail (rd, path, "only a payload acts");
	if (one->piece == LRG_PROJECTILE_PIECE_HOLLOW)
	{
		if (one->material != NULL || one->mass > 0.0)
			return _lrg_terrain_rd_fail (rd, path, "a hollow has neither material nor mass");
		if (!(one->width > 0.0) || !(one->length > 0.0))
			return _lrg_terrain_rd_fail (rd, path, "a hollow has a width and a length");
	}
	else if (one->material == NULL || !(one->mass > 0.0))
		return _lrg_terrain_rd_fail (rd, path, "a part has a material and a mass");
	return TRUE;
}

LrgProjectile *
lrg_projectile_new_from_data (const gchar  *data,
                              gssize        length,
                              const gchar  *source,
                              GError      **error)
{
	g_autoptr(YamlParser)    parser = yaml_parser_new ();
	g_autoptr(LrgProjectile) self = NULL;
	g_autoptr(GError)        wrong = NULL;
	TerrainReader            rd;
	YamlMapping             *map;
	gdouble                  sum = 0.0;
	guint                    i, k;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	rd.source = source != NULL ? source : "<data>";
	rd.domain = LRG_FIREARM_ERROR;
	rd.code = LRG_FIREARM_ERROR_FILE;
	rd.error = error;
	if (!yaml_parser_load_from_data (parser, data, length, &wrong))
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "%s: %s", rd.source, wrong->message);
		return NULL;
	}
	if (!_lrg_terrain_rd_mapping (&rd, yaml_parser_get_root (parser), "", &map))
		return NULL;
	self = g_object_new (LRG_TYPE_PROJECTILE, NULL);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *node = yaml_mapping_get_value (map, i);
		g_autofree gchar *path = g_strconcat ("/", key, NULL);
		const gchar      *text;
		gfloat            number;
		gint              curve;

		if (g_str_equal (key, "name"))
		{
			if (!_lrg_terrain_rd_string (&rd, node, path, &text))
				return NULL;
			g_free (self->name);
			self->name = g_strdup (text);
			continue;
		}
		if (g_str_equal (key, "curve"))
		{
			if (!_lrg_terrain_rd_enum (&rd, node, path, LRG_TYPE_DRAG_CURVE, &curve))
				return NULL;
			self->body.curve = (LrgDragCurve) curve;
			continue;
		}
		if (g_str_equal (key, "parts"))
		{
			YamlSequence *all;

			if (!_lrg_terrain_rd_sequence (&rd, node, path, &all))
				return NULL;
			for (k = 0; k < yaml_sequence_get_length (all); k++)
			{
				g_autofree gchar *full = g_strdup_printf ("/parts/%u", k);
				LrgProjectilePart one;
				gboolean          good;

				memset (&one, 0, sizeof one);
				good = read_part (&rd, yaml_sequence_get_element (all, k), full, &one);
				/* the array frees what it says, also when it is no good */
				g_array_append_val (self->parts, one);
				if (!good)
					return NULL;
				sum += one.mass;
			}
			continue;
		}
		if ((g_str_equal (key, "grains") || g_str_equal (key, "mass")) && self->body.mass > 0.0)
		{
			(void) _lrg_terrain_rd_fail (&rd, path, "its weight is said twice");
			return NULL;
		}
		if (g_str_equal (key, "grains"))
		{
			if (!_lrg_terrain_rd_number (&rd, node, path, 0.0155f, 15432.0f, &number))
				return NULL;
			self->body.mass = (gdouble) number * LRG_GRAIN;
			continue;
		}
		for (k = 0; k < G_N_ELEMENTS (numbers); k++)
			if (g_str_equal (key, numbers[k].key))
				break;
		if (k == G_N_ELEMENTS (numbers))
		{
			(void) _lrg_terrain_rd_fail (&rd, path, "unknown key");
			return NULL;
		}
		if (!_lrg_terrain_rd_number (&rd, node, path, numbers[k].least, numbers[k].most, &number))
			return NULL;
		G_STRUCT_MEMBER (gdouble, &self->body, numbers[k].offset) = (gdouble) number;
	}
	/* it weighs what its parts do */
	if (!(self->body.mass > 0.0))
		self->body.mass = sum;
	if (!(self->body.mass > 0.0) || !(self->body.diameter > 0.0))
	{
		(void) _lrg_terrain_rd_fail (&rd, self->body.mass > 0.0 ? "/diameter" : "/mass", "a projectile has a mass, or parts that have one, and a diameter");
		return NULL;
	}
	if (sum > 0.0 && fabs (sum - self->body.mass) > AGREES * self->body.mass)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "%s: /mass: its parts weigh %g kg and it %g", rd.source, sum, self->body.mass);
		return NULL;
	}
	for (i = 0; i < self->parts->len; i++)
	{
		const LrgProjectilePart *one = &g_array_index (self->parts, LrgProjectilePart, i);

		if (one->width > self->body.diameter || (self->body.length > 0.0 && one->length > self->body.length))
		{
			g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "%s: /parts/%u: it is larger than the whole", rd.source, i);
			return NULL;
		}
	}
	return g_steal_pointer (&self);
}

LrgProjectile *
lrg_projectile_new_from_file (const gchar  *path,
                              GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             length;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &length, error))
		return NULL;
	return lrg_projectile_new_from_data (data, (gssize) length, path, error);
}

LrgProjectile *
lrg_projectile_find (const gchar  *name,
                     GError      **error)
{
	g_autofree gchar *path = NULL;

	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (g_str_has_suffix (name, ".yaml"))
		return lrg_projectile_new_from_file (name, error);
	path = _lrg_data_find ("LRG_PROJECTILE_PATH", "projectiles", name, ENDING);
	if (path == NULL)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "there is no projectile \"%s\"", name);
		return NULL;
	}
	return lrg_projectile_new_from_file (path, error);
}

gchar **
lrg_projectile_list (void)
{
	return _lrg_data_list ("LRG_PROJECTILE_PATH", "projectiles", ENDING);
}

/* ==========================================================================
 * Asking
 * ========================================================================== */

const gchar *
lrg_projectile_get_name (LrgProjectile *self)
{
	g_return_val_if_fail (LRG_IS_PROJECTILE (self), NULL);
	return self->name;
}

void
lrg_projectile_get_body (LrgProjectile     *self,
                         LrgTrajectoryBody *out)
{
	g_return_if_fail (LRG_IS_PROJECTILE (self));
	g_return_if_fail (out != NULL);
	*out = self->body;
}

gboolean
lrg_projectile_get_part (LrgProjectile     *self,
                         guint              index,
                         LrgProjectilePart *out)
{
	g_return_val_if_fail (LRG_IS_PROJECTILE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (index >= self->parts->len)
		return FALSE;
	*out = g_array_index (self->parts, LrgProjectilePart, index);
	return TRUE;
}

gdouble
lrg_projectile_get_grains (LrgProjectile *self)
{
	g_return_val_if_fail (LRG_IS_PROJECTILE (self), 0.0);
	return self->body.mass / LRG_GRAIN;
}

LrgProjectile *
lrg_projectile_with_grains (LrgProjectile  *self,
                            gdouble         grains,
                            GError        **error)
{
	g_autoptr(LrgProjectile) made = NULL;
	gdouble                  by, gives = 0.0, stays = 0.0, scale;
	guint                    i;

	g_return_val_if_fail (LRG_IS_PROJECTILE (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	by = grains * LRG_GRAIN / self->body.mass;
	for (i = 0; i < self->parts->len; i++)
	{
		const LrgProjectilePart *one = &g_array_index (self->parts, LrgProjectilePart, i);

		if (one->piece == LRG_PROJECTILE_PIECE_PENETRATOR || one->piece == LRG_PROJECTILE_PIECE_PAYLOAD)
			stays += one->mass;
		else
			gives += one->mass;
	}
	scale = gives > 0.0 ? (by * (gives + stays) - stays) / gives : by;
	if (!(by >= 0.5 && by <= 2.0) || !(scale > 0.1))
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "a bullet of %.0f grains cannot be made one of %g", self->body.mass / LRG_GRAIN, grains);
		return NULL;
	}
	made = g_object_new (LRG_TYPE_PROJECTILE, NULL);
	made->name = self->name != NULL ? g_strdup_printf ("%s, made %.0f gr", self->name, grains) : NULL;
	made->body = self->body;
	made->body.mass *= by;
	made->body.length *= by;
	made->body.coefficient *= by;
	for (i = 0; i < self->parts->len; i++)
	{
		LrgProjectilePart one = g_array_index (self->parts, LrgProjectilePart, i);

		one.material = g_strdup (one.material);
		if (one.piece != LRG_PROJECTILE_PIECE_PENETRATOR && one.piece != LRG_PROJECTILE_PIECE_PAYLOAD)
			one.mass *= scale;
		if (made->body.length > 0.0)
			one.length = MIN (one.length, made->body.length);
		g_array_append_val (made->parts, one);
	}
	return g_steal_pointer (&made);
}

/* a number of @material, or @otherwise when nobody knows it */
static gdouble
ask_material (const gchar *material,
              const gchar *property,
              gdouble      otherwise)
{
	LrgSubstance *made = lrg_substance_library_get (lrg_substance_library_get_default (), material, NULL);
	const gdouble value = made != NULL ? lrg_substance_ask (made, property, NAN, NAN, NAN) : NAN;

	return value > 0.0 ? value : otherwise;
}

void
lrg_projectile_make_load (LrgProjectile *self,
                          gdouble        speed,
                          LrgLoad       *out)
{
	const LrgTrajectoryBody *body;
	gdouble                  heaviest = 0.0;
	const gchar             *brittle = NULL;
	guint                    i;

	g_return_if_fail (LRG_IS_PROJECTILE (self));
	g_return_if_fail (out != NULL);

	body = &self->body;
	lrg_load_init_projectile (out, body->curve == LRG_DRAG_CURVE_G7 ? LRG_LOAD_NOSE_POINTED : LRG_LOAD_NOSE_ROUND, body->mass, body->diameter, speed, LEAD);
	out->length = body->length;
	for (i = 0; i < self->parts->len; i++)
	{
		const LrgProjectilePart *one = &g_array_index (self->parts, LrgProjectilePart, i);

		switch (one->piece)
		{
		case LRG_PROJECTILE_PIECE_CORE:
			/* what most of it is gives way or does not */
			if (one->mass > heaviest)
			{
				const gdouble yields = ask_material (one->material, "yield-strength", LEAD);

				heaviest = one->mass;
				out->strength = MAX (yields, LEAD);
				brittle = ask_material (one->material, "toughness", G_MAXDOUBLE) < 1e7 ? one->material : NULL;
			}
			break;
		case LRG_PROJECTILE_PIECE_PENETRATOR:
		{
			const gdouble density = ask_material (one->material, "density", 7800.0);
			const gdouble hard = ask_material (one->material, "hardness", 5e9);

			out->core_mass = one->mass;
			out->core_hardness = hard;
			out->core_strength = ask_material (one->material, "compressive-strength", ask_material (one->material, "yield-strength", hard / 3.0));
			/* a bar as long as three times its width, when nobody says more */
			out->core_diameter = one->width > 0.0 ? one->width : lrg_det_cbrt (one->mass / (density * 0.25 * G_PI * 3.0));
			out->core_length = one->length > 0.0 ? one->length : one->mass / (density * 0.25 * G_PI * out->core_diameter * out->core_diameter);
			break;
		}
		case LRG_PROJECTILE_PIECE_HOLLOW:
			out->hollow = one->width;
			break;
		case LRG_PROJECTILE_PIECE_PAYLOAD:
			if (one->acts == LRG_PROJECTILE_ACTS_BURNS)
				out->heat += BURNS * one->mass;
			else if (one->acts == LRG_PROJECTILE_ACTS_BURSTS)
				out->blast += BURSTS * one->mass;
			break;
		case LRG_PROJECTILE_PIECE_JACKET:
		case LRG_PROJECTILE_PIECE_TIP:
		default:
			break;
		}
	}
	/* pressed powder: whole in what is soft, and dust on what is harder than itself */
	if (brittle != NULL && !(out->core_mass > 0.0))
	{
		out->core_mass = out->mass;
		out->core_diameter = out->diameter;
		out->core_length = out->length;
		out->core_hardness = ask_material (brittle, "hardness", 5e8);
		out->core_strength = ask_material (brittle, "compressive-strength", 2e8);
	}
}

static void
clear_part (gpointer data)
{
	g_free ((gpointer) ((LrgProjectilePart *) data)->material);
}

static void
lrg_projectile_finalize (GObject *object)
{
	LrgProjectile *self = LRG_PROJECTILE (object);

	g_free (self->name);
	g_array_unref (self->parts);
	G_OBJECT_CLASS (lrg_projectile_parent_class)->finalize (object);
}

static void
lrg_projectile_class_init (LrgProjectileClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_projectile_finalize;
}

static void
lrg_projectile_init (LrgProjectile *self)
{
	self->parts = g_array_new (FALSE, TRUE, sizeof (LrgProjectilePart));
	g_array_set_clear_func (self->parts, clear_part);
}
