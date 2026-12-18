/* lrg-fire-profile.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFireProfile: how one material burns and carries heat; the built-in
 * profiles of the nine destruction material presets and the `rfire` YAML
 * form.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <yaml-glib.h>

#include "lrg-fire-profile.h"

G_DEFINE_BOXED_TYPE (LrgFireProfile, lrg_fire_profile, lrg_fire_profile_copy, lrg_fire_profile_free)

/* ==========================================================================
 * Defaults and presets
 * ========================================================================== */

/* one preset row */
typedef struct
{
	const gchar *name;
	gdouble      flammability;
	gdouble      ignition;
	gdouble      fuel_density;
	gdouble      burn_rate;
	gdouble      heat_release;
	gdouble      conductivity;
} Preset;

/* Only wood burns. The others differ in how they pass heat on: a steel
 * beam carries a fire's heat along its length, a stone or earth wall
 * holds it back. Ice does not burn either; it melts through its material's
 * thermal damage multiplier (4x), which is the destruction side. */
static const Preset presets[] = {
	{ "concrete", 0.0, 0.0,   0.0,   0.0,  0.0, 0.15 },
	{ "brick",    0.0, 0.0,   0.0,   0.0,  0.0, 0.15 },
	{ "stone",    0.0, 0.0,   0.0,   0.0,  0.0, 0.12 },
	{ "wood",     0.8, 573.0, 2.0e8, 0.05, 0.3, 1.0  },
	{ "glass",    0.0, 0.0,   0.0,   0.0,  0.0, 0.3  },
	{ "metal",    0.0, 0.0,   0.0,   0.0,  0.0, 3.0  },
	{ "ice",      0.0, 0.0,   0.0,   0.0,  0.0, 0.3  },
	{ "dirt",     0.0, 0.0,   0.0,   0.0,  0.0, 0.1  },
	{ "plaster",  0.0, 0.0,   0.0,   0.0,  0.0, 0.2  },
};

/* profile_default:
 * The documented defaults of lrg_fire_profile_new(): does not burn. */
static void
profile_default (LrgFireProfile *p)
{
	memset (p, 0, sizeof (*p));
	p->conductivity = 0.2;
	p->flame_color[0] = 255; p->flame_color[1] = 140; p->flame_color[2] = 40; p->flame_color[3] = 255;
	p->smoke_color[0] = 60; p->smoke_color[1] = 56; p->smoke_color[2] = 52; p->smoke_color[3] = 200;
}

/* profile_preset:
 * The defaults with the preset row of @name on top; just the defaults
 * for an unknown name. */
static void
profile_preset (LrgFireProfile *p,
                const gchar    *name)
{
	guint i;

	profile_default (p);
	for (i = 0; name != NULL && i < G_N_ELEMENTS (presets); i++)
	{
		if (strcmp (presets[i].name, name) != 0)
			continue;
		p->flammability = presets[i].flammability;
		p->ignition_temperature = presets[i].ignition;
		p->fuel_density = presets[i].fuel_density;
		p->burn_rate = presets[i].burn_rate;
		p->heat_release = presets[i].heat_release;
		p->conductivity = presets[i].conductivity;
		return;
	}
}

/* ==========================================================================
 * Boxed
 * ========================================================================== */

LrgFireProfile *
lrg_fire_profile_new (void)
{
	LrgFireProfile *p = g_new (LrgFireProfile, 1);

	profile_default (p);
	return p;
}

LrgFireProfile *
lrg_fire_profile_new_preset (const gchar *material_name)
{
	LrgFireProfile *p = g_new (LrgFireProfile, 1);

	profile_preset (p, material_name);
	return p;
}

LrgFireProfile *
lrg_fire_profile_copy (const LrgFireProfile *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return (LrgFireProfile *) g_memdup2 (self, sizeof (*self));
}

void
lrg_fire_profile_free (LrgFireProfile *self)
{
	g_free (self);
}

gboolean
lrg_fire_profile_equal (const LrgFireProfile *a,
                        const LrgFireProfile *b)
{
	g_return_val_if_fail (a != NULL, FALSE);
	g_return_val_if_fail (b != NULL, FALSE);

	/* field by field: the struct has padding after the colours, so a
	 * memcmp of the whole would compare bytes nobody set */
	return memcmp (&a->flammability, &b->flammability, sizeof (gdouble)) == 0 &&
	       memcmp (&a->ignition_temperature, &b->ignition_temperature, sizeof (gdouble)) == 0 &&
	       memcmp (&a->fuel_density, &b->fuel_density, sizeof (gdouble)) == 0 &&
	       memcmp (&a->burn_rate, &b->burn_rate, sizeof (gdouble)) == 0 &&
	       memcmp (&a->heat_release, &b->heat_release, sizeof (gdouble)) == 0 &&
	       memcmp (&a->conductivity, &b->conductivity, sizeof (gdouble)) == 0 &&
	       memcmp (a->flame_color, b->flame_color, 4) == 0 &&
	       memcmp (a->smoke_color, b->smoke_color, 4) == 0;
}

/* the ranges validate() and the YAML reader share */
#define MAX_TEMPERATURE (100000.0)
#define MAX_FUEL        (1.0e15)
#define MAX_RATE        (1000.0)

/* check_range:
 * One field of validate(): finite and inside [lo, hi]. */
static gboolean
check_range (const gchar  *field,
             gdouble       v,
             gdouble       lo,
             gdouble       hi,
             GError      **error)
{
	if (isfinite (v) && v >= lo && v <= hi)
		return TRUE;
	g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
	             "fire profile: %s is out of range", field);
	return FALSE;
}

gboolean
lrg_fire_profile_validate (const LrgFireProfile  *self,
                           GError               **error)
{
	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	return check_range ("flammability", self->flammability, 0.0, 1.0, error) &&
	       check_range ("ignition_temperature", self->ignition_temperature, 0.0, MAX_TEMPERATURE, error) &&
	       check_range ("fuel_density", self->fuel_density, 0.0, MAX_FUEL, error) &&
	       check_range ("burn_rate", self->burn_rate, 0.0, MAX_RATE, error) &&
	       check_range ("heat_release", self->heat_release, 0.0, 1.0, error) &&
	       check_range ("conductivity", self->conductivity, 0.0, MAX_RATE, error);
}

gboolean
lrg_fire_profile_burns (const LrgFireProfile *self)
{
	g_return_val_if_fail (self != NULL, FALSE);
	return self->flammability > 0.0 && self->fuel_density > 0.0 && self->burn_rate > 0.0;
}

/* ==========================================================================
 * rfire writer
 * ========================================================================== */

/* append_kv:
 * "<key>: <number>\n" with a number that reads back bit for bit
 * ("%.17g" in the C locale). */
static void
append_kv (GString     *s,
           const gchar *key,
           gdouble      v)
{
	gchar buf[G_ASCII_DTOSTR_BUF_SIZE];

	g_ascii_formatd (buf, sizeof (buf), "%.17g", v);
	g_string_append_printf (s, "%s: %s\n", key, buf);
}

gchar *
lrg_fire_profile_to_data (const LrgFireProfile *self)
{
	GString *s;

	g_return_val_if_fail (self != NULL, NULL);

	s = g_string_new ("# libregnum fire profile\n");
	g_string_append (s, "format: rfire\n");
	g_string_append_printf (s, "version: %d\n", LRG_DESTRUCTION_FORMAT_VERSION);
	append_kv (s, "flammability", self->flammability);
	append_kv (s, "ignition_temperature", self->ignition_temperature);
	append_kv (s, "fuel_density", self->fuel_density);
	append_kv (s, "burn_rate", self->burn_rate);
	append_kv (s, "heat_release", self->heat_release);
	append_kv (s, "conductivity", self->conductivity);
	g_string_append_printf (s, "flame_color: \"#%02x%02x%02x%02x\"\n", self->flame_color[0],
	                        self->flame_color[1], self->flame_color[2], self->flame_color[3]);
	g_string_append_printf (s, "smoke_color: \"#%02x%02x%02x%02x\"\n", self->smoke_color[0],
	                        self->smoke_color[1], self->smoke_color[2], self->smoke_color[3]);
	return g_string_free (s, FALSE);
}

/* ==========================================================================
 * rfire reader
 * ========================================================================== */

/* scalar_of:
 * The text of scalar member @key of @m, or NULL when it is missing or
 * not a scalar. */
static const gchar *
scalar_of (YamlMapping *m,
           const gchar *key)
{
	YamlNode *node;

	if (!yaml_mapping_has_member (m, key))
		return NULL;
	node = yaml_mapping_get_member (m, key);
	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SCALAR)
		return NULL;
	return yaml_node_get_scalar (node);
}

/* read_double:
 * Reads number @key of @m into @out when the key is present (@out keeps
 * its value otherwise): the whole scalar must be a finite number in
 * [lo, hi]. */
static gboolean
read_double (YamlMapping  *m,
             const gchar  *key,
             gdouble       lo,
             gdouble       hi,
             gdouble      *out,
             GError      **error)
{
	const gchar *text;
	gchar       *end = NULL;
	gdouble      v;

	if (!yaml_mapping_has_member (m, key))
		return TRUE;
	text = scalar_of (m, key);
	v = text != NULL ? g_ascii_strtod (text, &end) : 0.0;
	if (text == NULL || *text == '\0' || end == text || *end != '\0' || !isfinite (v) || v < lo || v > hi)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
		             "fire profile: %s: expected a number in [%g, %g]", key, lo, hi);
		return FALSE;
	}
	*out = v;
	return TRUE;
}

/* read_color:
 * Reads colour @key ("#rrggbb" or "#rrggbbaa") of @m into @out when the
 * key is present. */
static gboolean
read_color (YamlMapping  *m,
            const gchar  *key,
            guint8       *out,
            GError      **error)
{
	const gchar *text;
	gsize        len;
	guint8       rgba[4] = { 0, 0, 0, 255 };
	guint        i;

	if (!yaml_mapping_has_member (m, key))
		return TRUE;
	text = scalar_of (m, key);
	len = text != NULL ? strlen (text) : 0;
	if (text == NULL || text[0] != '#' || (len != 7 && len != 9))
		goto bad;
	for (i = 0; i + 1 < len; i += 2)
	{
		gint hi = g_ascii_xdigit_value (text[1 + i]);
		gint lo = g_ascii_xdigit_value (text[2 + i]);

		if (hi < 0 || lo < 0)
			goto bad;
		rgba[i / 2] = (guint8) (hi * 16 + lo);
	}
	memcpy (out, rgba, 4);
	return TRUE;

bad:
	g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
	             "fire profile: %s: expected \"#rrggbb\" or \"#rrggbbaa\"", key);
	return FALSE;
}

LrgFireProfile *
lrg_fire_profile_new_from_data (const gchar  *data,
                                gssize        length,
                                GError      **error)
{
	static const gchar *const allowed[] = {
		"format", "version", "preset", "flammability", "ignition_temperature", "fuel_density",
		"burn_rate", "heat_release", "conductivity", "flame_color", "smoke_color", NULL
	};
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError)     local = NULL;
	g_autoptr(GList)      keys = NULL;
	YamlNode             *root;
	YamlMapping          *m;
	LrgFireProfile        p;
	const gchar          *text;
	gchar                *end = NULL;
	GList                *l;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	/* the document must be one mapping */
	parser = yaml_parser_new ();
	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
		             "fire profile: %s", local->message);
		return NULL;
	}
	root = yaml_parser_get_root (parser);
	if (root == NULL || yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
		                     "fire profile: expected a mapping");
		return NULL;
	}
	m = yaml_node_get_mapping (root);

	/* no unknown keys: a misspelt key must not be silently ignored */
	keys = yaml_mapping_get_members (m);
	for (l = keys; l != NULL; l = l->next)
	{
		if (!g_strv_contains (allowed, (const gchar *) l->data))
		{
			g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
			             "fire profile: unknown key '%s'", (const gchar *) l->data);
			return NULL;
		}
	}

	/* header: format and version are required */
	if (g_strcmp0 (scalar_of (m, "format"), "rfire") != 0)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
		                     "fire profile: format: expected 'rfire'");
		return NULL;
	}
	text = scalar_of (m, "version");
	if (text == NULL || *text == '\0' || !g_ascii_isdigit (*text))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
		                     "fire profile: version: expected a number");
		return NULL;
	}
	if (g_ascii_strtoull (text, &end, 10) != LRG_DESTRUCTION_FORMAT_VERSION || *end != '\0')
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_VERSION,
		             "fire profile: version %s is not supported (expected %d)", text,
		             LRG_DESTRUCTION_FORMAT_VERSION);
		return NULL;
	}

	/* a preset seeds every field before the document's own keys */
	if (yaml_mapping_has_member (m, "preset"))
	{
		text = scalar_of (m, "preset");
		if (text == NULL)
		{
			g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
			                     "fire profile: preset: expected a material name");
			return NULL;
		}
		profile_preset (&p, text);
	}
	else
		profile_default (&p);

	if (!read_double (m, "flammability", 0.0, 1.0, &p.flammability, error) ||
	    !read_double (m, "ignition_temperature", 0.0, MAX_TEMPERATURE, &p.ignition_temperature, error) ||
	    !read_double (m, "fuel_density", 0.0, MAX_FUEL, &p.fuel_density, error) ||
	    !read_double (m, "burn_rate", 0.0, MAX_RATE, &p.burn_rate, error) ||
	    !read_double (m, "heat_release", 0.0, 1.0, &p.heat_release, error) ||
	    !read_double (m, "conductivity", 0.0, MAX_RATE, &p.conductivity, error) ||
	    !read_color (m, "flame_color", p.flame_color, error) ||
	    !read_color (m, "smoke_color", p.smoke_color, error))
		return NULL;

	return lrg_fire_profile_copy (&p);
}
