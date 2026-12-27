/* lrg-destruction-types.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Error domain, enum GTypes and the private helpers of the destruction
 * module.
 */

#include "config.h"

#include <math.h>

#include "lrg-destruction-types.h"
#include "lrg-destruction-private.h"

GQuark
lrg_destruction_error_quark (void)
{
	return g_quark_from_static_string ("lrg-destruction-error-quark");
}

/* register_enum:
 * Registers @values as an enum GType named @name exactly once. */
static GType
register_enum (gsize            *once,
               const gchar      *name,
               const GEnumValue *values)
{
	if (g_once_init_enter (once))
	{
		GType type;

		type = g_enum_register_static (g_intern_static_string (name), values);
		g_once_init_leave (once, type);
	}
	return (GType) *once;
}

GType
lrg_destruction_error_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_DESTRUCTION_ERROR_FAILED, "LRG_DESTRUCTION_ERROR_FAILED", "failed" },
		{ LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT, "LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT", "invalid-argument" },
		{ LRG_DESTRUCTION_ERROR_PARSE, "LRG_DESTRUCTION_ERROR_PARSE", "parse" },
		{ LRG_DESTRUCTION_ERROR_CORRUPT, "LRG_DESTRUCTION_ERROR_CORRUPT", "corrupt" },
		{ LRG_DESTRUCTION_ERROR_VERSION, "LRG_DESTRUCTION_ERROR_VERSION", "version" },
		{ LRG_DESTRUCTION_ERROR_IO, "LRG_DESTRUCTION_ERROR_IO", "io" },
		{ LRG_DESTRUCTION_ERROR_NOT_FOUND, "LRG_DESTRUCTION_ERROR_NOT_FOUND", "not-found" },
		{ LRG_DESTRUCTION_ERROR_DUPLICATE, "LRG_DESTRUCTION_ERROR_DUPLICATE", "duplicate" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgDestructionError", values);
}

GType
lrg_damage_kind_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_DAMAGE_KIND_IMPACT, "LRG_DAMAGE_KIND_IMPACT", "impact" },
		{ LRG_DAMAGE_KIND_EXPLOSION, "LRG_DAMAGE_KIND_EXPLOSION", "explosion" },
		{ LRG_DAMAGE_KIND_PROJECTILE, "LRG_DAMAGE_KIND_PROJECTILE", "projectile" },
		{ LRG_DAMAGE_KIND_CRUSH, "LRG_DAMAGE_KIND_CRUSH", "crush" },
		{ LRG_DAMAGE_KIND_SLICE, "LRG_DAMAGE_KIND_SLICE", "slice" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgDamageKind", values);
}

GType
lrg_damage_type_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_DAMAGE_TYPE_BLUNT, "LRG_DAMAGE_TYPE_BLUNT", "blunt" },
		{ LRG_DAMAGE_TYPE_PIERCE, "LRG_DAMAGE_TYPE_PIERCE", "pierce" },
		{ LRG_DAMAGE_TYPE_BLAST, "LRG_DAMAGE_TYPE_BLAST", "blast" },
		{ LRG_DAMAGE_TYPE_CUT, "LRG_DAMAGE_TYPE_CUT", "cut" },
		{ LRG_DAMAGE_TYPE_THERMAL, "LRG_DAMAGE_TYPE_THERMAL", "thermal" },
		{ LRG_DAMAGE_TYPE_CRUSH, "LRG_DAMAGE_TYPE_CRUSH", "crush" },
		{ LRG_DAMAGE_TYPE_ELECTRIC, "LRG_DAMAGE_TYPE_ELECTRIC", "electric" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgDamageType", values);
}

GType
lrg_damage_falloff_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_DAMAGE_FALLOFF_CONSTANT, "LRG_DAMAGE_FALLOFF_CONSTANT", "constant" },
		{ LRG_DAMAGE_FALLOFF_LINEAR, "LRG_DAMAGE_FALLOFF_LINEAR", "linear" },
		{ LRG_DAMAGE_FALLOFF_QUADRATIC, "LRG_DAMAGE_FALLOFF_QUADRATIC", "quadratic" },
		{ LRG_DAMAGE_FALLOFF_INVERSE_SQUARE, "LRG_DAMAGE_FALLOFF_INVERSE_SQUARE", "inverse-square" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgDamageFalloff", values);
}

GType
lrg_destruction_dimension_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_DESTRUCTION_DIMENSION_2D, "LRG_DESTRUCTION_DIMENSION_2D", "2d" },
		{ LRG_DESTRUCTION_DIMENSION_3D, "LRG_DESTRUCTION_DIMENSION_3D", "3d" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgDestructionDimension", values);
}

GType
lrg_destructible_state_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_DESTRUCTIBLE_STATE_INTACT, "LRG_DESTRUCTIBLE_STATE_INTACT", "intact" },
		{ LRG_DESTRUCTIBLE_STATE_DAMAGED, "LRG_DESTRUCTIBLE_STATE_DAMAGED", "damaged" },
		{ LRG_DESTRUCTIBLE_STATE_BROKEN, "LRG_DESTRUCTIBLE_STATE_BROKEN", "broken" },
		{ LRG_DESTRUCTIBLE_STATE_DESTROYED, "LRG_DESTRUCTIBLE_STATE_DESTROYED", "destroyed" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgDestructibleState", values);
}

GType
lrg_destruction_effect_kind_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_DESTRUCTION_EFFECT_DUST, "LRG_DESTRUCTION_EFFECT_DUST", "dust" },
		{ LRG_DESTRUCTION_EFFECT_SHARDS, "LRG_DESTRUCTION_EFFECT_SHARDS", "shards" },
		{ LRG_DESTRUCTION_EFFECT_CRACK, "LRG_DESTRUCTION_EFFECT_CRACK", "crack" },
		{ LRG_DESTRUCTION_EFFECT_SCORCH, "LRG_DESTRUCTION_EFFECT_SCORCH", "scorch" },
		{ LRG_DESTRUCTION_EFFECT_SOUND, "LRG_DESTRUCTION_EFFECT_SOUND", "sound" },
		{ LRG_DESTRUCTION_EFFECT_SHAKE, "LRG_DESTRUCTION_EFFECT_SHAKE", "shake" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgDestructionEffectKind", values);
}

GType
lrg_destruction_sound_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_DESTRUCTION_SOUND_NONE, "LRG_DESTRUCTION_SOUND_NONE", "none" },
		{ LRG_DESTRUCTION_SOUND_STONE, "LRG_DESTRUCTION_SOUND_STONE", "stone" },
		{ LRG_DESTRUCTION_SOUND_WOOD, "LRG_DESTRUCTION_SOUND_WOOD", "wood" },
		{ LRG_DESTRUCTION_SOUND_GLASS, "LRG_DESTRUCTION_SOUND_GLASS", "glass" },
		{ LRG_DESTRUCTION_SOUND_METAL, "LRG_DESTRUCTION_SOUND_METAL", "metal" },
		{ LRG_DESTRUCTION_SOUND_DIRT, "LRG_DESTRUCTION_SOUND_DIRT", "dirt" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgDestructionSound", values);
}

/* ==========================================================================
 * Private helpers
 * ========================================================================== */

void
lrg_destruction_rewrap_error (GError      **error,
                              gint          code,
                              const gchar  *what)
{
	GError *old;

	if (error == NULL || *error == NULL)
		return;
	if ((*error)->domain == LRG_DESTRUCTION_ERROR && what == NULL)
		return;

	/* replace the error with one in our domain, same text */
	old = *error;
	*error = NULL;
	if (what != NULL)
		g_set_error (error, LRG_DESTRUCTION_ERROR, code, "%s: %s", what, old->message);
	else
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, code, old->message);
	g_error_free (old);
}

void
lrg_destruction_append_double (GString *s,
                               gdouble  v)
{
	gchar buf[G_ASCII_DTOSTR_BUF_SIZE];

	g_string_append (s, g_ascii_formatd (buf, sizeof (buf), "%.17g", v));
}

void
lrg_destruction_append_yaml_string (GString     *s,
                                    const gchar *text)
{
	const guchar *p;

	g_string_append_c (s, '"');
	for (p = (const guchar *) text; *p != '\0'; p++)
	{
		switch (*p)
		{
		case '"':  g_string_append (s, "\\\""); break;
		case '\\': g_string_append (s, "\\\\"); break;
		case '\n': g_string_append (s, "\\n"); break;
		case '\t': g_string_append (s, "\\t"); break;
		case '\r': g_string_append (s, "\\r"); break;
		default:
			if (*p < 0x20 || *p == 0x7f)
				g_string_append_printf (s, "\\x%02x", (guint) *p);
			else
				g_string_append_c (s, (gchar) *p);
		}
	}
	g_string_append_c (s, '"');
}

gboolean
lrg_destruction_all_finite (const gdouble *v,
                            guint          n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		if (!isfinite (v[i]))
			return FALSE;
	}
	return TRUE;
}

guint64
lrg_destruction_fnv1a (guint64        hash,
                       gconstpointer  data,
                       gsize          len)
{
	const guint8 *p = data;
	gsize i;

	for (i = 0; i < len; i++)
	{
		hash ^= p[i];
		hash *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	return hash;
}

guint64
lrg_destruction_mix64 (guint64 x)
{
	/* splitmix64 finaliser */
	x += G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);
	x = (x ^ (x >> 30)) * G_GUINT64_CONSTANT (0xbf58476d1ce4e5b9);
	x = (x ^ (x >> 27)) * G_GUINT64_CONSTANT (0x94d049bb133111eb);
	return x ^ (x >> 31);
}

GType
lrg_destruction_chunk_state_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_DESTRUCTION_CHUNK_ATTACHED, "LRG_DESTRUCTION_CHUNK_ATTACHED", "attached" },
		{ LRG_DESTRUCTION_CHUNK_FALLING, "LRG_DESTRUCTION_CHUNK_FALLING", "falling" },
		{ LRG_DESTRUCTION_CHUNK_GONE, "LRG_DESTRUCTION_CHUNK_GONE", "gone" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgDestructionChunkState", values);
}
