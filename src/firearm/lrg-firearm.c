/* lrg-firearm.c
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
#include "lrg-cartridge-private.h"
#include "lrg-firearm.h"

#define ENDING ".firearm.yaml"
#define FITS   (0.15e-3)    /* m by which a cartridge may differ and still go in */

typedef struct
{
	gchar         *node;
	LrgFirearmPart part;
} Part;

struct _LrgFirearm
{
	GObject            parent_instance;
	gchar             *name;
	gchar             *sound;
	LrgCartridge      *cartridge;
	LrgActionSpec      action;
	LrgBarrelSpec      barrel;
	LrgTrajectoryBody  bullet;
	LrgFirearmHandling handling;
	guint              tracer_every;
	GArray            *parts;
};

G_DEFINE_FINAL_TYPE (LrgFirearm, lrg_firearm, G_TYPE_OBJECT)

GType
lrg_firearm_motion_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_FIREARM_MOTION_SLIDE, "LRG_FIREARM_MOTION_SLIDE", "slide" },
			{ LRG_FIREARM_MOTION_BARREL, "LRG_FIREARM_MOTION_BARREL", "barrel" },
			{ LRG_FIREARM_MOTION_UNLOCK, "LRG_FIREARM_MOTION_UNLOCK", "unlock" },
			{ LRG_FIREARM_MOTION_HAMMER, "LRG_FIREARM_MOTION_HAMMER", "hammer" },
			{ LRG_FIREARM_MOTION_TRIGGER, "LRG_FIREARM_MOTION_TRIGGER", "trigger" },
			{ LRG_FIREARM_MOTION_DRUM, "LRG_FIREARM_MOTION_DRUM", "drum" },
			{ LRG_FIREARM_MOTION_MAGAZINE, "LRG_FIREARM_MOTION_MAGAZINE", "magazine" },
			{ LRG_FIREARM_MOTION_CATCH, "LRG_FIREARM_MOTION_CATCH", "catch" },
			{ LRG_FIREARM_MOTION_HANDLE, "LRG_FIREARM_MOTION_HANDLE", "handle" },
			{ LRG_FIREARM_MOTION_COVER, "LRG_FIREARM_MOTION_COVER", "cover" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgFirearmMotion", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

/* a number of a file, where it goes, and between what it has to be */
typedef struct
{
	const gchar *key;
	gsize        offset;
	gdouble      least;
	gdouble      most;
} Number;

static const Number action_numbers[] = {
	{ "moving", G_STRUCT_OFFSET (LrgActionSpec, moving), 0.0, 50.0 }, { "along", G_STRUCT_OFFSET (LrgActionSpec, along), 0.0, 50.0 },
	{ "locked", G_STRUCT_OFFSET (LrgActionSpec, locked), 0.0, 0.1 }, { "travel", G_STRUCT_OFFSET (LrgActionSpec, travel), 0.0, 0.5 },
	{ "ejects", G_STRUCT_OFFSET (LrgActionSpec, ejects), 0.0, 0.5 }, { "feeds", G_STRUCT_OFFSET (LrgActionSpec, feeds), 0.0, 0.5 },
	{ "spring", G_STRUCT_OFFSET (LrgActionSpec, spring), 0.0, 1e5 }, { "preload", G_STRUCT_OFFSET (LrgActionSpec, preload), 0.0, 5e3 },
	{ "rubs", G_STRUCT_OFFSET (LrgActionSpec, rubs), 0.0, 1e3 }, { "port", G_STRUCT_OFFSET (LrgActionSpec, port), 0.0, 5.0 },
	{ "piston", G_STRUCT_OFFSET (LrgActionSpec, piston), 0.0, 1e-2 }, { "strips", G_STRUCT_OFFSET (LrgActionSpec, strips), 0.0, 1e3 },
	{ "closes", G_STRUCT_OFFSET (LrgActionSpec, closes), 0.0, 100.0 }, { "holds", G_STRUCT_OFFSET (LrgActionSpec, holds), 0.0, 1e4 },
	{ "hammer", G_STRUCT_OFFSET (LrgActionSpec, hammer), 0.0, 100.0 }, { "falls", G_STRUCT_OFFSET (LrgActionSpec, falls), 0.0, 1.0 },
	{ "hand", G_STRUCT_OFFSET (LrgActionSpec, hand), 0.05, 10.0 }, { "gap", G_STRUCT_OFFSET (LrgActionSpec, gap), 0.0, 1e-3 },
	{ "pulls", G_STRUCT_OFFSET (LrgActionSpec, pulls), 0.0, 1e3 }
};

static const Number barrel_numbers[] = {
	{ "length", G_STRUCT_OFFSET (LrgBarrelSpec, length), 0.02, 5.0 }, { "width", G_STRUCT_OFFSET (LrgBarrelSpec, width), 0.003, 0.3 },
	{ "twist", G_STRUCT_OFFSET (LrgBarrelSpec, twist), -10.0, 10.0 }, { "spread", G_STRUCT_OFFSET (LrgBarrelSpec, spread), 0.0, 0.5 },
	{ "free", G_STRUCT_OFFSET (LrgBarrelSpec, free), 0.0, 1.0 }
};

static const Number bullet_numbers[] = {
	{ "mass", G_STRUCT_OFFSET (LrgTrajectoryBody, mass), 1e-6, 1.0 }, { "diameter", G_STRUCT_OFFSET (LrgTrajectoryBody, diameter), 1e-4, 0.1 },
	{ "length", G_STRUCT_OFFSET (LrgTrajectoryBody, length), 0.0, 0.5 }, { "coefficient", G_STRUCT_OFFSET (LrgTrajectoryBody, coefficient), 0.0, 10.0 },
	{ "tracer", G_STRUCT_OFFSET (LrgTrajectoryBody, tracer), 0.0, 0.1 }, { "burns", G_STRUCT_OFFSET (LrgTrajectoryBody, burns), 0.0, 30.0 },
	{ "dark", G_STRUCT_OFFSET (LrgTrajectoryBody, dark), 0.0, 10.0 }
};

static const Number handling_numbers[] = {
	{ "mass", G_STRUCT_OFFSET (LrgFirearmHandling, mass), 0.05, 100.0 }, { "above", G_STRUCT_OFFSET (LrgFirearmHandling, above), -0.5, 0.5 },
	{ "behind", G_STRUCT_OFFSET (LrgFirearmHandling, behind), -1.0, 2.0 }, { "inertia", G_STRUCT_OFFSET (LrgFirearmHandling, inertia), 1e-5, 100.0 },
	{ "sight", G_STRUCT_OFFSET (LrgFirearmHandling, sight), 0.0, 0.3 }, { "zero", G_STRUCT_OFFSET (LrgFirearmHandling, zero), 1.0, 2000.0 },
	{ "butt", G_STRUCT_OFFSET (LrgFirearmHandling, butt), 0.05, 1.0 }
};

/* @key into @what when it is one of @numbers; FALSE with no error: it is none of them */
static gboolean
read_number (TerrainReader *rd,
             const Number  *numbers,
             guint          n,
             gpointer       what,
             const gchar   *key,
             const gchar   *path,
             YamlNode      *node,
             gboolean      *good)
{
	gfloat number;
	guint  i;

	for (i = 0; i < n; i++)
	{
		if (!g_str_equal (key, numbers[i].key))
			continue;
		*good = _lrg_terrain_rd_number (rd, node, path, numbers[i].least, numbers[i].most, &number);
		if (*good)
			G_STRUCT_MEMBER (gdouble, what, numbers[i].offset) = (gdouble) number;
		return TRUE;
	}
	return FALSE;
}

/* goes through the keys of the mapping at @path */
typedef gboolean (*ReadKey) (LrgFirearm    *self,
                             TerrainReader *rd,
                             const gchar   *key,
                             const gchar   *path,
                             YamlNode      *node);

static gboolean
read_block (LrgFirearm    *self,
            TerrainReader *rd,
            const gchar   *path,
            YamlNode      *node,
            ReadKey        func)
{
	YamlMapping *map;
	guint        i;

	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		g_autofree gchar *full = g_strconcat (path, "/", key, NULL);

		if (!func (self, rd, key, full, yaml_mapping_get_value (map, i)))
			return FALSE;
	}
	return TRUE;
}

static gboolean
read_action (LrgFirearm    *self,
             TerrainReader *rd,
             const gchar   *key,
             const gchar   *path,
             YamlNode      *node)
{
	gboolean good = FALSE;

	/* read before all others */
	if (g_str_equal (key, "kind"))
		return TRUE;
	if (g_str_equal (key, "capacity"))
		return _lrg_terrain_rd_uint (rd, node, path, 1, 200, &self->action.capacity);
	if (g_str_equal (key, "holds-open"))
		return _lrg_terrain_rd_boolean (rd, node, path, &self->action.holds_open);
	if (g_str_equal (key, "full-auto"))
		return _lrg_terrain_rd_boolean (rd, node, path, &self->action.full_auto);
	if (g_str_equal (key, "open-bolt"))
		return _lrg_terrain_rd_boolean (rd, node, path, &self->action.open_bolt);
	if (g_str_equal (key, "belt"))
		return _lrg_terrain_rd_boolean (rd, node, path, &self->action.belt);
	if (read_number (rd, action_numbers, G_N_ELEMENTS (action_numbers), &self->action, key, path, node, &good))
		return good;
	return _lrg_terrain_rd_fail (rd, path, "unknown key");
}

static gboolean
read_barrel (LrgFirearm    *self,
             TerrainReader *rd,
             const gchar   *key,
             const gchar   *path,
             YamlNode      *node)
{
	gboolean good = FALSE;

	if (read_number (rd, barrel_numbers, G_N_ELEMENTS (barrel_numbers), &self->barrel, key, path, node, &good))
		return good;
	return _lrg_terrain_rd_fail (rd, path, "unknown key");
}

static gboolean
read_bullet (LrgFirearm    *self,
             TerrainReader *rd,
             const gchar   *key,
             const gchar   *path,
             YamlNode      *node)
{
	gboolean good = FALSE;
	gint     curve;

	if (g_str_equal (key, "curve"))
	{
		if (!_lrg_terrain_rd_enum (rd, node, path, LRG_TYPE_DRAG_CURVE, &curve))
			return FALSE;
		self->bullet.curve = (LrgDragCurve) curve;
		return TRUE;
	}
	if (g_str_equal (key, "tracer-every"))
		return _lrg_terrain_rd_uint (rd, node, path, 1, 200, &self->tracer_every);
	if (read_number (rd, bullet_numbers, G_N_ELEMENTS (bullet_numbers), &self->bullet, key, path, node, &good))
		return good;
	return _lrg_terrain_rd_fail (rd, path, "unknown key");
}

static gboolean
read_handling (LrgFirearm    *self,
               TerrainReader *rd,
               const gchar   *key,
               const gchar   *path,
               YamlNode      *node)
{
	gboolean good = FALSE;

	if (g_str_equal (key, "hands"))
		return _lrg_terrain_rd_uint (rd, node, path, 1, 2, &self->handling.hands);
	if (g_str_equal (key, "stock"))
		return _lrg_terrain_rd_boolean (rd, node, path, &self->handling.stock);
	if (read_number (rd, handling_numbers, G_N_ELEMENTS (handling_numbers), &self->handling, key, path, node, &good))
		return good;
	return _lrg_terrain_rd_fail (rd, path, "unknown key");
}

static gboolean
read_parts (LrgFirearm    *self,
            TerrainReader *rd,
            YamlNode      *node)
{
	YamlSequence *all;
	guint         i;
	guint         k;

	if (!_lrg_terrain_rd_sequence (rd, node, "/parts", &all))
		return FALSE;
	for (i = 0; i < yaml_sequence_get_length (all); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/parts/%u", i);
		YamlMapping      *map;
		Part              one;

		memset (&one, 0, sizeof one);
		if (!_lrg_terrain_rd_mapping (rd, yaml_sequence_get_element (all, i), path, &map))
			return FALSE;
		for (k = 0; k < yaml_mapping_get_size (map); k++)
		{
			const gchar      *key = yaml_mapping_get_key (map, k);
			YamlNode         *value = yaml_mapping_get_value (map, k);
			g_autofree gchar *full = g_strconcat (path, "/", key, NULL);
			const gchar      *text;
			gfloat            three[3];
			gint              motion;
			guint             c;
			gboolean          good = TRUE;

			if (g_str_equal (key, "node"))
			{
				good = _lrg_terrain_rd_string (rd, value, full, &text);
				if (good)
				{
					g_free (one.node);
					one.node = g_strdup (text);
				}
			}
			else if (g_str_equal (key, "motion"))
			{
				good = _lrg_terrain_rd_enum (rd, value, full, LRG_TYPE_FIREARM_MOTION, &motion);
				if (good)
					one.part.motion = (LrgFirearmMotion) motion;
			}
			else if (g_str_equal (key, "move") || g_str_equal (key, "turn"))
			{
				good = _lrg_terrain_rd_numbers (rd, value, full, 3, 3, three, NULL);
				for (c = 0; good && c < 3u; c++)
					(key[0] == 'm' ? one.part.move : one.part.turn)[c] = (gdouble) three[c];
			}
			else if (g_str_equal (key, "strip"))
			{
				good = _lrg_terrain_rd_numbers (rd, value, full, 3, 3, three, NULL);
				for (c = 0; good && c < 3u; c++)
					one.part.strip[c] = (gdouble) three[c];
				one.part.step = MAX (one.part.step, 1u);
			}
			else if (g_str_equal (key, "step"))
				good = _lrg_terrain_rd_uint (rd, value, full, 1, 16, &one.part.step);
			else
				good = _lrg_terrain_rd_fail (rd, full, "unknown key");
			if (!good)
			{
				g_free (one.node);
				return FALSE;
			}
		}
		if (one.node == NULL)
			return _lrg_terrain_rd_fail (rd, path, "a part needs a node");
		one.part.node = one.node;
		g_array_append_val (self->parts, one);
	}
	return TRUE;
}

/* what its cartridge shoots: as its file says, else what is common for the size */
static void
set_bullet (LrgFirearm *self)
{
	LrgProjectile   *projectile = lrg_cartridge_get_projectile (self->cartridge);
	LrgCartridgeSpec round;

	if (projectile != NULL)
	{
		lrg_projectile_get_body (projectile, &self->bullet);
		return;
	}
	lrg_cartridge_get_spec (self->cartridge, &round);
	memset (&self->bullet, 0, sizeof self->bullet);
	self->bullet.mass = round.bullet_mass / round.n_pellets;
	self->bullet.diameter = round.n_pellets > 1u ? 8.4e-3 : round.bore;
	self->bullet.length = round.n_pellets > 1u ? 0.0 : 1.5 * round.bore;
	self->bullet.curve = round.n_pellets > 1u ? LRG_DRAG_CURVE_BALL : LRG_DRAG_CURVE_G1;
}

/* what a gun of that action and cartridge is like when its file does not say more */
static void
set_usual (LrgFirearm *self)
{
	const gboolean   drum = self->action.kind == LRG_ACTION_KIND_REVOLVER;
	LrgCartridgeSpec round;

	lrg_cartridge_get_spec (self->cartridge, &round);
	self->barrel.length = self->action.barrel;
	self->barrel.bore = round.bore;
	self->barrel.width = 2.2 * round.bore;
	self->barrel.twist = round.n_pellets > 1u ? 0.0 : 35.0 * round.bore;
	self->barrel.spread = round.n_pellets > 1u ? 0.02 : 5e-4;
	self->barrel.free = 0.5;
	set_bullet (self);
	self->handling.mass = 1.0;
	self->handling.above = 0.04;
	self->handling.behind = 0.03;
	self->handling.inertia = 0.006;
	self->handling.sight = 0.02;
	self->handling.zero = 25.0;
	self->handling.hands = 2;
	self->handling.butt = 0.28;
	self->handling.stock = !drum && self->action.kind != LRG_ACTION_KIND_RECOIL;
}

LrgFirearm *
lrg_firearm_new_from_data (const gchar  *data,
                           gssize        length,
                           const gchar  *source,
                           GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(LrgFirearm) self = NULL;
	g_autoptr(GError)     wrong = NULL;
	const gchar          *round = "9x19";
	const gchar          *text;
	TerrainReader         rd;
	YamlMapping          *map;
	gint                  kind = LRG_ACTION_KIND_RECOIL;
	guint                 i;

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
	self = g_object_new (LRG_TYPE_FIREARM, NULL);
	/* what all else is measured by comes first */
	if (yaml_mapping_has_member (map, "cartridge") && !_lrg_terrain_rd_string (&rd, yaml_mapping_get_member (map, "cartridge"), "/cartridge", &round))
		return NULL;
	self->cartridge = _lrg_cartridge_find_beside (round, source, &wrong);
	if (self->cartridge == NULL)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "%s: /cartridge: %s", rd.source, wrong->message);
		return NULL;
	}
	if (yaml_mapping_has_member (map, "action"))
	{
		YamlMapping *action;

		if (!_lrg_terrain_rd_mapping (&rd, yaml_mapping_get_member (map, "action"), "/action", &action))
			return NULL;
		if (yaml_mapping_has_member (action, "kind") &&
		    !_lrg_terrain_rd_enum (&rd, yaml_mapping_get_member (action, "kind"), "/action/kind", LRG_TYPE_ACTION_KIND, &kind))
			return NULL;
	}
	lrg_action_spec_init (&self->action, (LrgActionKind) kind);
	set_usual (self);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *node = yaml_mapping_get_value (map, i);
		g_autofree gchar *path = g_strconcat ("/", key, NULL);
		gboolean          good = TRUE;

		if (g_str_equal (key, "cartridge"))
			continue;
		if (g_str_equal (key, "name") || g_str_equal (key, "sound"))
		{
			good = _lrg_terrain_rd_string (&rd, node, path, &text);
			if (good && key[0] == 'n')
			{
				g_free (self->name);
				self->name = g_strdup (text);
			}
			else if (good)
			{
				g_free (self->sound);
				self->sound = g_strdup (text);
			}
		}
		else if (g_str_equal (key, "action"))
			good = read_block (self, &rd, path, node, read_action);
		else if (g_str_equal (key, "barrel"))
			good = read_block (self, &rd, path, node, read_barrel);
		else if (g_str_equal (key, "bullet"))
			good = read_block (self, &rd, path, node, read_bullet);
		else if (g_str_equal (key, "handling"))
			good = read_block (self, &rd, path, node, read_handling);
		else if (g_str_equal (key, "parts"))
			good = read_parts (self, &rd, node);
		else
			good = _lrg_terrain_rd_fail (&rd, path, "unknown key");
		if (!good)
			return NULL;
	}
	self->action.barrel = self->barrel.length;
	if (!lrg_action_spec_check (&self->action, &wrong))
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "%s: /action: %s", rd.source, wrong->message);
		return NULL;
	}
	if (self->barrel.width <= self->barrel.bore)
	{
		(void) _lrg_terrain_rd_fail (&rd, "/barrel/width", "a barrel is wider than its bore");
		return NULL;
	}
	if (self->sound == NULL)
		self->sound = g_strdup ("pistol-9mm");
	return g_steal_pointer (&self);
}

LrgFirearm *
lrg_firearm_new_from_file (const gchar  *path,
                           GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             length;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &length, error))
		return NULL;
	return lrg_firearm_new_from_data (data, (gssize) length, path, error);
}

LrgFirearm *
lrg_firearm_find (const gchar  *name,
                  GError      **error)
{
	g_autofree gchar *path = NULL;

	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (g_str_has_suffix (name, ".yaml"))
		return lrg_firearm_new_from_file (name, error);
	path = _lrg_data_find ("LRG_FIREARM_PATH", "firearms", name, ENDING);
	if (path == NULL)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "there is no firearm \"%s\"", name);
		return NULL;
	}
	return lrg_firearm_new_from_file (path, error);
}

gchar **
lrg_firearm_list (void)
{
	return _lrg_data_list ("LRG_FIREARM_PATH", "firearms", ENDING);
}

LrgFirearm *
lrg_firearm_with_cartridge (LrgFirearm    *self,
                            LrgCartridge  *cartridge,
                            GError       **error)
{
	g_autoptr(LrgFirearm) made = NULL;
	LrgCartridgeSpec      own, other;
	guint                 i;

	g_return_val_if_fail (LRG_IS_FIREARM (self), NULL);
	g_return_val_if_fail (LRG_IS_CARTRIDGE (cartridge), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	lrg_cartridge_get_spec (self->cartridge, &own);
	lrg_cartridge_get_spec (cartridge, &other);
	if (fabs (own.bore - other.bore) > FITS || fabs (own.case_width - other.case_width) > FITS || fabs (own.case_length - other.case_length) > FITS)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "a cartridge of %.2f by %.1f mm does not go into a chamber for %.2f by %.1f mm",
		             other.bore * 1e3, other.case_length * 1e3, own.bore * 1e3, own.case_length * 1e3);
		return NULL;
	}
	made = g_object_new (LRG_TYPE_FIREARM, NULL);
	made->name = g_strdup (self->name);
	made->sound = g_strdup (self->sound);
	made->cartridge = g_object_ref (cartridge);
	made->action = self->action;
	made->barrel = self->barrel;
	made->handling = self->handling;
	set_bullet (made);
	for (i = 0; i < self->parts->len; i++)
	{
		Part one = g_array_index (self->parts, Part, i);

		one.node = g_strdup (one.node);
		one.part.node = one.node;
		g_array_append_val (made->parts, one);
	}
	return g_steal_pointer (&made);
}

/* ==========================================================================
 * Asking
 * ========================================================================== */

const gchar *
lrg_firearm_get_name (LrgFirearm *self)
{
	g_return_val_if_fail (LRG_IS_FIREARM (self), NULL);
	return self->name;
}

LrgCartridge *
lrg_firearm_get_cartridge (LrgFirearm *self)
{
	g_return_val_if_fail (LRG_IS_FIREARM (self), NULL);
	return self->cartridge;
}

void
lrg_firearm_get_action (LrgFirearm    *self,
                        LrgActionSpec *out)
{
	g_return_if_fail (LRG_IS_FIREARM (self));
	g_return_if_fail (out != NULL);
	*out = self->action;
}

void
lrg_firearm_get_barrel (LrgFirearm    *self,
                        LrgBarrelSpec *out)
{
	g_return_if_fail (LRG_IS_FIREARM (self));
	g_return_if_fail (out != NULL);
	*out = self->barrel;
}

void
lrg_firearm_get_bullet (LrgFirearm        *self,
                        LrgTrajectoryBody *out)
{
	g_return_if_fail (LRG_IS_FIREARM (self));
	g_return_if_fail (out != NULL);
	*out = self->bullet;
}

void
lrg_firearm_get_handling (LrgFirearm         *self,
                          LrgFirearmHandling *out)
{
	g_return_if_fail (LRG_IS_FIREARM (self));
	g_return_if_fail (out != NULL);
	*out = self->handling;
}

const gchar *
lrg_firearm_get_sound (LrgFirearm *self)
{
	g_return_val_if_fail (LRG_IS_FIREARM (self), NULL);
	return self->sound;
}

guint
lrg_firearm_get_tracer_every (LrgFirearm *self)
{
	g_return_val_if_fail (LRG_IS_FIREARM (self), 1);
	return self->tracer_every;
}

gboolean
lrg_firearm_is_tracer (LrgFirearm *self,
                       guint       left)
{
	g_return_val_if_fail (LRG_IS_FIREARM (self), FALSE);
	return self->bullet.tracer > 0.0 && (left + 1u) % self->tracer_every == 0;
}

gboolean
lrg_firearm_get_part (LrgFirearm     *self,
                      guint           index,
                      LrgFirearmPart *out)
{
	g_return_val_if_fail (LRG_IS_FIREARM (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (index >= self->parts->len)
		return FALSE;
	*out = g_array_index (self->parts, Part, index).part;
	return TRUE;
}

gdouble
lrg_firearm_get_motion (LrgFirearm             *self,
                        LrgFirearmMotion        motion,
                        const LrgActionReading *reading)
{
	g_return_val_if_fail (LRG_IS_FIREARM (self), 0.0);
	g_return_val_if_fail (reading != NULL, 0.0);

	switch (motion)
	{
	case LRG_FIREARM_MOTION_SLIDE:
		return self->action.travel > 0.0 ? reading->slide / self->action.travel : 0.0;
	case LRG_FIREARM_MOTION_BARREL:
		return self->action.locked > 0.0 ? CLAMP (reading->barrel / (1.6 * self->action.locked), 0.0, 1.0) : 0.0;
	case LRG_FIREARM_MOTION_UNLOCK:
		return reading->unlocked;
	case LRG_FIREARM_MOTION_HAMMER:
		return reading->hammer;
	case LRG_FIREARM_MOTION_TRIGGER:
		return reading->trigger;
	case LRG_FIREARM_MOTION_DRUM:
		return reading->drum;
	case LRG_FIREARM_MOTION_MAGAZINE:
		if (reading->hand == LRG_ACTION_HAND_DROP)
			return reading->hand_part;
		if (reading->hand == LRG_ACTION_HAND_INSERT)
			return 1.0 - reading->hand_part;
		return reading->magazine ? 0.0 : 1.0;
	case LRG_FIREARM_MOTION_CATCH:
		return reading->held_open ? 1.0 : 0.0;
	case LRG_FIREARM_MOTION_HANDLE:
		if (reading->hand != LRG_ACTION_HAND_RACK && reading->hand != LRG_ACTION_HAND_POUND)
			return 0.0;
		/* back with the bolt, and then forward by itself */
		if (reading->hand_part > 0.8)
			return (1.0 - reading->hand_part) / 0.2;
		return reading->hand_part / 0.8 * (reading->hand_part / 0.8) * (3.0 - 2.0 * reading->hand_part / 0.8);
	case LRG_FIREARM_MOTION_COVER:
		if (reading->hand != LRG_ACTION_HAND_DROP && reading->hand != LRG_ACTION_HAND_INSERT)
			return 0.0;
		return CLAMP (MIN (reading->hand_part, 1.0 - reading->hand_part) / 0.2, 0.0, 1.0);
	default:
		return 0.0;
	}
}

static void
clear_part (gpointer data)
{
	g_free (((Part *) data)->node);
}

static void
lrg_firearm_finalize (GObject *object)
{
	LrgFirearm *self = LRG_FIREARM (object);

	g_free (self->name);
	g_free (self->sound);
	g_clear_object (&self->cartridge);
	g_array_unref (self->parts);
	G_OBJECT_CLASS (lrg_firearm_parent_class)->finalize (object);
}

static void
lrg_firearm_class_init (LrgFirearmClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_firearm_finalize;
}

static void
lrg_firearm_init (LrgFirearm *self)
{
	self->tracer_every = 1u;
	self->parts = g_array_new (FALSE, TRUE, sizeof (Part));
	g_array_set_clear_func (self->parts, clear_part);
}
