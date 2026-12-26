/* lrg-rig.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>
#include <yaml-glib.h>

#include "lrg-rig-private.h"
#include "../graphics/lrg-terrain-asset-private.h"

/* bones a mesh for the graphics card can name */
#define MAX_BONES (256)

G_DEFINE_FINAL_TYPE (LrgRig, lrg_rig, G_TYPE_OBJECT)

static void
bone_clear (gpointer data)
{
	LrgRigBone *bone = (LrgRigBone *) data;

	g_free (bone->name);
	g_clear_pointer (&bone->areas, g_array_unref);
}

static void
limb_clear (gpointer data)
{
	g_free (((LrgRigLimb *) data)->name);
}

static void
chain_clear (gpointer data)
{
	LrgRigChain *chain = (LrgRigChain *) data;

	g_free (chain->name);
	g_clear_pointer (&chain->bones, g_array_unref);
}

static void
lrg_rig_finalize (GObject *object)
{
	LrgRig *self = LRG_RIG (object);

	g_free (self->name);
	g_array_unref (self->bones);
	g_array_unref (self->limbs);
	g_array_unref (self->chains);
	g_array_unref (self->colliders);

	G_OBJECT_CLASS (lrg_rig_parent_class)->finalize (object);
}

static void
lrg_rig_class_init (LrgRigClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_rig_finalize;
}

static void
lrg_rig_init (LrgRig *self)
{
	self->bones = g_array_new (FALSE, TRUE, sizeof (LrgRigBone));
	g_array_set_clear_func (self->bones, bone_clear);
	self->limbs = g_array_new (FALSE, TRUE, sizeof (LrgRigLimb));
	g_array_set_clear_func (self->limbs, limb_clear);
	self->chains = g_array_new (FALSE, TRUE, sizeof (LrgRigChain));
	g_array_set_clear_func (self->chains, chain_clear);
	self->colliders = g_array_new (FALSE, TRUE, sizeof (gint));
}

static void
scale_numbers (gfloat *numbers,
               guint   n,
               gfloat  scale)
{
	guint i;

	for (i = 0; i < n; i++)
		numbers[i] *= scale;
}

LrgRig *
lrg_rig_new_scaled (LrgRig  *self,
                    gdouble  scale)
{
	const gfloat s = (gfloat) scale;
	LrgRig      *rig;
	guint        i;
	guint        k;

	g_return_val_if_fail (LRG_IS_RIG (self), NULL);
	g_return_val_if_fail (isfinite (scale) && scale > 0.0, NULL);
	rig = g_object_new (LRG_TYPE_RIG, NULL);
	rig->name = g_strdup (self->name);
	for (i = 0; i < self->bones->len; i++)
	{
		LrgRigBone bone = g_array_index (self->bones, LrgRigBone, i);

		bone.name = g_strdup (bone.name);
		scale_numbers (bone.at, 3, s);
		scale_numbers (bone.to, 3, s);
		bone.radius *= s;
		if (bone.areas != NULL)
		{
			bone.areas = g_array_copy (bone.areas);
			for (k = 0; k < bone.areas->len; k++)
			{
				LrgRigArea *area = &g_array_index (bone.areas, LrgRigArea, k);

				scale_numbers (area->at, 3, s);
				scale_numbers (area->radii, 3, s);
				area->edge *= s;
			}
		}
		g_array_append_val (rig->bones, bone);
	}
	for (i = 0; i < self->limbs->len; i++)
	{
		LrgRigLimb limb = g_array_index (self->limbs, LrgRigLimb, i);

		limb.name = g_strdup (limb.name);
		scale_numbers (limb.heel, 3, s);
		scale_numbers (limb.ball, 3, s);
		g_array_append_val (rig->limbs, limb);
	}
	for (i = 0; i < self->chains->len; i++)
	{
		LrgRigChain chain = g_array_index (self->chains, LrgRigChain, i);

		chain.name = g_strdup (chain.name);
		chain.bones = g_array_copy (chain.bones);
		chain.radius *= s;
		g_array_append_val (rig->chains, chain);
	}
	if (self->colliders->len > 0)
		g_array_append_vals (rig->colliders, self->colliders->data, self->colliders->len);
	return rig;
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

#define BONE(self, i) (&g_array_index ((self)->bones, LrgRigBone, (i)))

static gboolean
read_vector (TerrainReader *rd,
             YamlNode      *node,
             const gchar   *path,
             gfloat        *out)
{
	return _lrg_terrain_rd_numbers (rd, node, path, 3, 3, out, NULL);
}

static gboolean
read_bone_name (LrgRig        *self,
                TerrainReader *rd,
                YamlNode      *node,
                const gchar   *path,
                gint          *out)
{
	const gchar *name;

	if (!_lrg_terrain_rd_string (rd, node, path, &name))
		return FALSE;
	*out = lrg_rig_find_bone (self, name);
	return *out >= 0 || _lrg_terrain_rd_fail (rd, path, "no bone \"%s\" before this", name);
}

static gboolean
read_area (TerrainReader *rd,
           YamlNode      *node,
           const gchar   *path,
           LrgRigArea    *area)
{
	YamlMapping *map;
	guint        i;

	memset (area, 0, sizeof *area);
	area->soft = 0.7f;
	area->weight = 1.0f;
	area->edge = 0.002f;
	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("%s/%s", path, key);
		gboolean          good;

		if (g_str_equal (key, "at"))
			good = read_vector (rd, member, p, area->at);
		else if (g_str_equal (key, "radii"))
		{
			/* one number for a ball */
			if (yaml_node_get_node_type (member) == YAML_NODE_SCALAR)
			{
				good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1e6, &area->radii[0]);
				area->radii[1] = area->radii[2] = area->radii[0];
			}
			else
				good = read_vector (rd, member, p, area->radii);
		}
		else if (g_str_equal (key, "soft"))
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1.0, &area->soft);
		else if (g_str_equal (key, "weight"))
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1.0, &area->weight);
		else if (g_str_equal (key, "side"))
			good = read_vector (rd, member, p, area->side);
		else if (g_str_equal (key, "edge"))
			good = _lrg_terrain_rd_number (rd, member, p, 1e-6, 1e6, &area->edge);
		else
			good = _lrg_terrain_rd_fail (rd, p, "unknown key");
		if (!good)
			return FALSE;
	}
	for (i = 0; i < 3; i++)
		if (!(area->radii[i] > 0.0f))
		{
			g_autofree gchar *p = g_strdup_printf ("%s/radii", path);

			return _lrg_terrain_rd_fail (rd, p, "missing, or not above 0");
		}
	return TRUE;
}

/* TRUE at once when @node is no list. */
static gboolean
read_bone (LrgRig        *self,
           TerrainReader *rd,
           YamlNode      *node,
           const gchar   *path,
           gboolean      *out_has_to)
{
	LrgRigBone   bone = { 0 };
	YamlMapping *map;
	gboolean     has_at = FALSE, good = TRUE;
	guint        i, k;

	bone.parent = -1;
	bone.twist_of = -1;
	bone.twist_share = 0.5f;
	bone.follows = -1;
	bone.follow_share = 1.0f;
	*out_has_to = FALSE;
	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return FALSE;
	for (i = 0; good && i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("%s/%s", path, key);
		const gchar      *text;

		if (g_str_equal (key, "name"))
		{
			good = _lrg_terrain_rd_string (rd, member, p, &text);
			if (good && lrg_rig_find_bone (self, text) >= 0)
				good = _lrg_terrain_rd_fail (rd, p, "there is a \"%s\" already", text);
			else if (good)
				g_set_str (&bone.name, text);
		}
		else if (g_str_equal (key, "parent"))
			good = read_bone_name (self, rd, member, p, &bone.parent);
		else if (g_str_equal (key, "at"))
			has_at = good = read_vector (rd, member, p, bone.at);
		else if (g_str_equal (key, "to"))
			*out_has_to = good = read_vector (rd, member, p, bone.to);
		else if (g_str_equal (key, "radius"))
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1e6, &bone.radius);
		else if (g_str_equal (key, "twist_of"))
			good = read_bone_name (self, rd, member, p, &bone.twist_of);
		else if (g_str_equal (key, "twist_share"))
			good = _lrg_terrain_rd_number (rd, member, p, -1.0, 1.0, &bone.twist_share);
		else if (g_str_equal (key, "follows"))
			good = read_bone_name (self, rd, member, p, &bone.follows);
		else if (g_str_equal (key, "follow_share"))
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1.0, &bone.follow_share);
		else if (g_str_equal (key, "areas"))
		{
			YamlSequence *list;

			good = _lrg_terrain_rd_sequence (rd, member, p, &list);
			bone.areas = g_array_new (FALSE, FALSE, sizeof (LrgRigArea));
			for (k = 0; good && k < yaml_sequence_get_length (list); k++)
			{
				g_autofree gchar *q = g_strdup_printf ("%s[%u]", p, k);
				LrgRigArea        area;

				good = read_area (rd, yaml_sequence_get_element (list, k), q, &area);
				if (good)
					g_array_append_val (bone.areas, area);
			}
		}
		else
			good = _lrg_terrain_rd_fail (rd, p, "unknown key");
	}
	if (good && (bone.name == NULL || !has_at))
		good = _lrg_terrain_rd_fail (rd, path, "a bone needs a name and a place (at)");
	if (good && self->bones->len >= MAX_BONES)
		good = _lrg_terrain_rd_fail (rd, path, "more than %d bones", MAX_BONES);
	if (!good)
	{
		bone_clear (&bone);
		return FALSE;
	}
	g_array_append_val (self->bones, bone);
	return TRUE;
}

/* "hand.L" gives "hand.R"; NULL for names of no side. */
static gchar *
other_side (const gchar *name)
{
	gsize n = name != NULL ? strlen (name) : 0;

	if (n < 3 || !g_str_has_suffix (name, ".L"))
		return NULL;
	return g_strdup_printf ("%.*s.R", (gint) (n - 2), name);
}

static gint
mirrored_bone (LrgRig *self,
               gint    bone)
{
	g_autofree gchar *name = bone >= 0 ? other_side (BONE (self, bone)->name) : NULL;
	gint              other = name != NULL ? lrg_rig_find_bone (self, name) : -1;

	return other >= 0 ? other : bone;
}

/* The bone read last once more, for the right side. */
static void
mirror_bone (LrgRig   *self,
             GArray   *has_to)
{
	const LrgRigBone *from = BONE (self, self->bones->len - 1);
	LrgRigBone        bone = *from;
	gchar            *name = other_side (from->name);
	const gboolean    to = g_array_index (has_to, gboolean, has_to->len - 1);
	guint             i;

	if (name == NULL || lrg_rig_find_bone (self, name) >= 0 || self->bones->len >= MAX_BONES)
	{
		g_free (name);
		return;
	}
	bone.name = name;
	bone.parent = mirrored_bone (self, from->parent);
	bone.twist_of = mirrored_bone (self, from->twist_of);
	bone.follows = mirrored_bone (self, from->follows);
	bone.at[2] = -bone.at[2];
	bone.to[2] = -bone.to[2];
	if (from->areas != NULL)
	{
		bone.areas = g_array_new (FALSE, FALSE, sizeof (LrgRigArea));
		g_array_append_vals (bone.areas, from->areas->data, from->areas->len);
		for (i = 0; i < bone.areas->len; i++)
		{
			LrgRigArea *area = &g_array_index (bone.areas, LrgRigArea, i);

			area->at[2] = -area->at[2];
			area->side[2] = -area->side[2];
		}
	}
	g_array_append_val (self->bones, bone);
	/* a copy: the array may move when it grows */
	g_array_append_val (has_to, to);
}

/* Whether the bones of a limb hang on each other, directly or by others. */
static gboolean
check_limb (LrgRig           *self,
            TerrainReader    *rd,
            const gchar      *path,
            const LrgRigLimb *limb)
{
	guint i;

	for (i = 1; i < 3; i++)
	{
		gint up = BONE (self, limb->bones[i])->parent;

		while (up >= 0 && up != limb->bones[i - 1])
			up = BONE (self, up)->parent;
		if (up < 0)
			return _lrg_terrain_rd_fail (rd, path, "\"%s\" does not hang on \"%s\"",
			                             BONE (self, limb->bones[i])->name, BONE (self, limb->bones[i - 1])->name);
	}
	return TRUE;
}

static gboolean
read_limb (LrgRig        *self,
           TerrainReader *rd,
           YamlNode      *node,
           const gchar   *path,
           gboolean       mirror)
{
	LrgRigLimb        limb = { 0 };
	YamlMapping      *map;
	YamlSequence     *list;
	g_autofree gchar *name = NULL;
	guint             i, k;
	gboolean          has_bones = FALSE, has_heel = FALSE, has_ball = FALSE;

	limb.pole[0] = 1.0f;
	limb.toes = -1;
	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("%s/%s", path, key);

		if (g_str_equal (key, "name"))
		{
			const gchar *text;

			if (!_lrg_terrain_rd_string (rd, member, p, &text))
				return FALSE;
			g_set_str (&name, text);
		}
		else if (g_str_equal (key, "bones"))
		{
			if (!_lrg_terrain_rd_sequence (rd, member, p, &list))
				return FALSE;
			if (yaml_sequence_get_length (list) != 3)
				return _lrg_terrain_rd_fail (rd, p, "a limb has an upper, a lower and an end bone");
			for (k = 0; k < 3; k++)
				if (!read_bone_name (self, rd, yaml_sequence_get_element (list, k), p, &limb.bones[k]))
					return FALSE;
			has_bones = TRUE;
		}
		else if (g_str_equal (key, "pole"))
		{
			if (!read_vector (rd, member, p, limb.pole))
				return FALSE;
		}
		else if (g_str_equal (key, "heel") || g_str_equal (key, "ball"))
		{
			if (!read_vector (rd, member, p, key[0] == 'h' ? limb.heel : limb.ball))
				return FALSE;
			has_heel = has_heel || key[0] == 'h';
			has_ball = has_ball || key[0] == 'b';
		}
		else if (g_str_equal (key, "toes"))
		{
			if (!read_bone_name (self, rd, member, p, &limb.toes))
				return FALSE;
		}
		else
			return _lrg_terrain_rd_fail (rd, p, "unknown key");
	}
	if (name == NULL || !has_bones)
		return _lrg_terrain_rd_fail (rd, path, "a limb needs a name and bones");
	if (has_heel != has_ball)
		return _lrg_terrain_rd_fail (rd, path, "a foot needs both a heel and a ball");
	limb.is_foot = has_heel;
	if (!check_limb (self, rd, path, &limb))
		return FALSE;
	limb.name = g_strdup (name);
	g_array_append_val (self->limbs, limb);
	if (mirror && (limb.name = other_side (name)) != NULL)
	{
		for (k = 0; k < 3; k++)
			limb.bones[k] = mirrored_bone (self, limb.bones[k]);
		limb.pole[2] = -limb.pole[2];
		limb.heel[2] = -limb.heel[2];
		limb.ball[2] = -limb.ball[2];
		limb.toes = mirrored_bone (self, limb.toes);
		if (!check_limb (self, rd, path, &limb))
		{
			g_free (limb.name);
			return FALSE;
		}
		g_array_append_val (self->limbs, limb);
	}
	return TRUE;
}

static gboolean
read_chain (LrgRig        *self,
            TerrainReader *rd,
            YamlNode      *node,
            const gchar   *path,
            gboolean       mirror)
{
	LrgRigChain  chain = { 0 };
	YamlMapping *map;
	guint        i, k;
	gboolean     good = TRUE;

	chain.stiffness = 60.0f;
	chain.damping = 6.0f;
	chain.gravity = 4.0f;
	chain.radius = 0.01f;
	chain.limit = 60.0f;
	chain.bones = g_array_new (FALSE, FALSE, sizeof (gint));
	good = _lrg_terrain_rd_mapping (rd, node, path, &map);
	for (i = 0; good && i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("%s/%s", path, key);
		YamlSequence     *list;
		const gchar      *text;

		if (g_str_equal (key, "name"))
		{
			good = _lrg_terrain_rd_string (rd, member, p, &text);
			if (good)
				g_set_str (&chain.name, text);
		}
		else if (g_str_equal (key, "bones"))
		{
			good = _lrg_terrain_rd_sequence (rd, member, p, &list);
			for (k = 0; good && k < yaml_sequence_get_length (list); k++)
			{
				gint bone;

				good = read_bone_name (self, rd, yaml_sequence_get_element (list, k), p, &bone);
				if (good)
					g_array_append_val (chain.bones, bone);
			}
		}
		else if (g_str_equal (key, "stiffness"))
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1e5, &chain.stiffness);
		else if (g_str_equal (key, "damping"))
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1e4, &chain.damping);
		else if (g_str_equal (key, "gravity"))
			good = _lrg_terrain_rd_number (rd, member, p, -1e3, 1e3, &chain.gravity);
		else if (g_str_equal (key, "radius"))
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1e3, &chain.radius);
		else if (g_str_equal (key, "limit"))
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 180.0, &chain.limit);
		else
			good = _lrg_terrain_rd_fail (rd, p, "unknown key");
	}
	if (good && chain.bones->len == 0)
		good = _lrg_terrain_rd_fail (rd, path, "a chain needs bones");
	if (!good)
	{
		chain_clear (&chain);
		return FALSE;
	}
	g_array_append_val (self->chains, chain);
	if (mirror)
	{
		LrgRigChain other = chain;
		gboolean    sided = FALSE;

		other.name = other_side (chain.name);
		other.bones = g_array_new (FALSE, FALSE, sizeof (gint));
		for (k = 0; k < chain.bones->len; k++)
		{
			const gint a = g_array_index (chain.bones, gint, k);
			const gint b = mirrored_bone (self, a);

			sided = sided || a != b;
			g_array_append_val (other.bones, b);
		}
		if (sided)
			g_array_append_val (self->chains, other);
		else
			chain_clear (&other);
	}
	return TRUE;
}

static gboolean
read_colliders (LrgRig        *self,
                TerrainReader *rd,
                YamlNode      *node,
                const gchar   *path)
{
	YamlSequence *list;
	guint         i;

	if (!_lrg_terrain_rd_sequence (rd, node, path, &list))
		return FALSE;
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		gint bone;

		if (!read_bone_name (self, rd, yaml_sequence_get_element (list, i), path, &bone))
			return FALSE;
		g_array_append_val (self->colliders, bone);
	}
	return TRUE;
}

/* A bone without a far end reaches to its first child, or to half as far
 * again as its parent's. */
static void
complete_ends (LrgRig *self,
               GArray *has_to)
{
	guint i, k, a;

	for (i = 0; i < self->bones->len; i++)
	{
		LrgRigBone *bone = BONE (self, i);

		if (g_array_index (has_to, gboolean, i))
			continue;
		memcpy (bone->to, bone->at, sizeof bone->to);
		for (k = i + 1; k < self->bones->len; k++)
			if (BONE (self, k)->parent == (gint) i && BONE (self, k)->radius > 0.0f)
				break;
		if (k < self->bones->len)
			memcpy (bone->to, BONE (self, k)->at, sizeof bone->to);
		else if (bone->parent >= 0)
			for (a = 0; a < 3; a++)
				bone->to[a] = bone->at[a] + 0.5f * (bone->at[a] - BONE (self, bone->parent)->at[a]);
	}
}

static LrgRig *
load_text (const gchar  *data,
           gssize        length,
           const gchar  *source,
           GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(LrgRig)     self = (LrgRig *) g_object_new (LRG_TYPE_RIG, NULL);
	g_autoptr(GArray)     has_to = g_array_new (FALSE, FALSE, sizeof (gboolean));
	g_autoptr(GError)     local = NULL;
	TerrainReader         rd;
	YamlMapping          *map;
	YamlNode             *lists[4] = { NULL };
	YamlSequence         *list;
	gboolean              mirror = FALSE;
	guint                 i, k;

	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "%s: %s", source, local->message);
		return NULL;
	}
	rd.source = source;
	rd.domain = LRG_MESH_DATA_ERROR;
	rd.code = LRG_MESH_DATA_ERROR_INVALID;
	rd.error = error;
	if (!_lrg_terrain_rd_mapping (&rd, yaml_parser_get_root (parser), "/", &map))
		return NULL;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		static const gchar *const names[4] = { "bones", "limbs", "chains", "colliders" };
		const gchar              *key = yaml_mapping_get_key (map, i);
		YamlNode                 *member = yaml_mapping_get_value (map, i);
		g_autofree gchar         *p = g_strdup_printf ("/%s", key);
		const gchar              *text;
		guint                     version;
		gboolean                  good = TRUE;

		for (k = 0; k < 4; k++)
			if (g_str_equal (key, names[k]))
				break;
		if (k < 4)
			lists[k] = member;
		else if (g_str_equal (key, "version"))
			good = _lrg_terrain_rd_uint (&rd, member, p, 1, LRG_RIG_FORMAT_VERSION, &version);
		else if (g_str_equal (key, "name"))
		{
			good = _lrg_terrain_rd_string (&rd, member, p, &text);
			if (good)
				g_set_str (&self->name, text);
		}
		else if (g_str_equal (key, "mirror"))
			good = _lrg_terrain_rd_boolean (&rd, member, p, &mirror);
		else
			good = _lrg_terrain_rd_fail (&rd, p, "unknown key");
		if (!good)
			return NULL;
	}
	if (lists[0] == NULL)
	{
		_lrg_terrain_rd_fail (&rd, "/bones", "missing");
		return NULL;
	}
	if (!_lrg_terrain_rd_sequence (&rd, lists[0], "/bones", &list))
		return NULL;
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		g_autofree gchar *p = g_strdup_printf ("/bones[%u]", i);
		gboolean          to;

		if (!read_bone (self, &rd, yaml_sequence_get_element (list, i), p, &to))
			return NULL;
		g_array_append_val (has_to, to);
		if (mirror)
			mirror_bone (self, has_to);
	}
	if (self->bones->len == 0)
	{
		_lrg_terrain_rd_fail (&rd, "/bones", "empty");
		return NULL;
	}
	complete_ends (self, has_to);
	for (k = 1; k <= 2; k++)
	{
		static const gchar *const names[3] = { NULL, "/limbs", "/chains" };

		if (lists[k] == NULL)
			continue;
		if (!_lrg_terrain_rd_sequence (&rd, lists[k], names[k], &list))
			return NULL;
		for (i = 0; i < yaml_sequence_get_length (list); i++)
		{
			g_autofree gchar *p = g_strdup_printf ("%s[%u]", names[k], i);
			YamlNode         *one = yaml_sequence_get_element (list, i);

			if (!(k == 1 ? read_limb (self, &rd, one, p, mirror) : read_chain (self, &rd, one, p, mirror)))
				return NULL;
		}
	}
	if (lists[3] != NULL && !read_colliders (self, &rd, lists[3], "/colliders"))
		return NULL;
	return (LrgRig *) g_steal_pointer (&self);
}

LrgRig *
lrg_rig_new_from_data (const gchar  *data,
                       gssize        length,
                       GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return load_text (data, length, "<data>", error);
}

LrgRig *
_lrg_rig_load (const gchar  *path,
               GBytes      **out_text,
               GError      **error)
{
	g_autofree gchar *contents = NULL;
	gsize             length = 0;
	LrgRig           *self;

	if (!g_file_get_contents (path, &contents, &length, error))
		return NULL;
	self = load_text (contents, (gssize) length, path, error);
	if (self != NULL && out_text != NULL)
		*out_text = g_bytes_new_take (g_steal_pointer (&contents), length);
	return self;
}

LrgRig *
lrg_rig_new_from_file (const gchar  *path,
                       GError      **error)
{
	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return _lrg_rig_load (path, NULL, error);
}

const gchar *
lrg_rig_get_name (LrgRig *self)
{
	g_return_val_if_fail (LRG_IS_RIG (self), NULL);
	return self->name;
}

guint
lrg_rig_get_n_bones (LrgRig *self)
{
	g_return_val_if_fail (LRG_IS_RIG (self), 0);
	return self->bones->len;
}

const gchar *
lrg_rig_get_bone_name (LrgRig *self,
                       guint   bone)
{
	g_return_val_if_fail (LRG_IS_RIG (self), NULL);
	return bone < self->bones->len ? BONE (self, bone)->name : NULL;
}

gint
lrg_rig_find_bone (LrgRig      *self,
                   const gchar *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_RIG (self), -1);
	g_return_val_if_fail (name != NULL, -1);

	for (i = 0; i < self->bones->len; i++)
		if (g_str_equal (BONE (self, i)->name, name))
			return (gint) i;
	return -1;
}

const LrgRigBone *
_lrg_rig_get_bones (LrgRig *self,
                    guint  *n_bones)
{
	*n_bones = self->bones->len;
	return (const LrgRigBone *) (gpointer) self->bones->data;
}

gint
_lrg_rig_find_limb (LrgRig      *self,
                    const gchar *name)
{
	guint i;

	for (i = 0; i < self->limbs->len; i++)
		if (g_str_equal (g_array_index (self->limbs, LrgRigLimb, i).name, name))
			return (gint) i;
	return -1;
}

/* ==========================================================================
 * Poses
 * ========================================================================== */

void
_lrg_rig_rest (LrgRig      *self,
               LrgBonePose *local)
{
	guint i;

	for (i = 0; i < self->bones->len; i++)
	{
		const LrgRigBone *bone = BONE (self, i);
		const gfloat     *from = bone->parent >= 0 ? BONE (self, bone->parent)->at : NULL;

		lrg_bone_pose_set_identity (&local[i]);
		local[i].position_x = bone->at[0] - (from != NULL ? from[0] : 0.0f);
		local[i].position_y = bone->at[1] - (from != NULL ? from[1] : 0.0f);
		local[i].position_z = bone->at[2] - (from != NULL ? from[2] : 0.0f);
	}
}

void
_lrg_rig_to_world (LrgRig            *self,
                   const LrgBonePose *local,
                   LrgBonePose       *world,
                   guint              first)
{
	guint i;

	for (i = first; i < self->bones->len; i++)
	{
		const gint         parent = BONE (self, i)->parent;
		const LrgBonePose *p;
		gfloat             offset[3];

		world[i] = local[i];
		if (parent < 0)
			continue;
		p = &world[parent];
		offset[0] = local[i].position_x * p->scale_x;
		offset[1] = local[i].position_y * p->scale_y;
		offset[2] = local[i].position_z * p->scale_z;
		quat_rotate (&p->rotation_x, offset, &world[i].position_x);
		world[i].position_x += p->position_x;
		world[i].position_y += p->position_y;
		world[i].position_z += p->position_z;
		quat_mul (&p->rotation_x, &local[i].rotation_x, &world[i].rotation_x);
		world[i].scale_x *= p->scale_x;
		world[i].scale_y *= p->scale_y;
		world[i].scale_z *= p->scale_z;
	}
}

static gfloat
normalize (gfloat *v)
{
	const gfloat len = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

	if (len > 1e-9f)
	{
		v[0] /= len;
		v[1] /= len;
		v[2] /= len;
	}
	return len;
}

static void
cross (const gfloat *a,
       const gfloat *b,
       gfloat       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

/* The turn that takes the direction @from and the hinge @hinge_from, both
 * unit length and square to each other, to @to and @hinge_to. */
static void
turn_with_hinge (const gfloat *from,
                 const gfloat *hinge_from,
                 const gfloat *to,
                 const gfloat *hinge_to,
                 gfloat       *out)
{
	gfloat first[4], second[4], moved[3], about[3], c, s;

	quat_between (from, to, first);
	quat_rotate (first, hinge_from, moved);
	cross (moved, hinge_to, about);
	s = about[0] * to[0] + about[1] * to[1] + about[2] * to[2];
	c = moved[0] * hinge_to[0] + moved[1] * hinge_to[1] + moved[2] * hinge_to[2];
	c = 0.5f * atan2f (s, c);
	second[0] = to[0] * sinf (c);
	second[1] = to[1] * sinf (c);
	second[2] = to[2] * sinf (c);
	second[3] = cosf (c);
	quat_mul (second, first, out);
}

void
_lrg_rig_reach (LrgRig       *self,
                guint         limb,
                const gfloat *target,
                const gfloat *pole,
                const gfloat *turn,
                gfloat        weight,
                LrgBonePose  *local,
                LrgBonePose  *world)
{
	const LrgRigLimb *l = &g_array_index (self->limbs, LrgRigLimb, limb);
	const LrgRigBone *bone[3];
	const gint        parent = BONE (self, l->bones[0])->parent;
	const gfloat      none[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const gfloat     *base = parent >= 0 ? &world[parent].rotation_x : none;
	gfloat            u0[3], u1[3], along0[3], hinge0[3];
	gfloat            towards[3], way[3], hinge[3], up[3], middle[3], v0[3], v1[3];
	gfloat            len0, len1, len, a, h, q[4], inverse[4], before[4], end[4];
	guint             i;

	for (i = 0; i < 3; i++)
		bone[i] = BONE (self, l->bones[i]);
	for (i = 0; i < 3; i++)
	{
		u0[i] = bone[1]->at[i] - bone[0]->at[i];
		u1[i] = bone[2]->at[i] - bone[1]->at[i];
		along0[i] = bone[2]->at[i] - bone[0]->at[i];
	}
	len0 = normalize (u0);
	len1 = normalize (u1);
	normalize (along0);
	/* the axis the limb bends about, at rest and now */
	cross (along0, l->pole, hinge0);
	if (len0 < 1e-6f || len1 < 1e-6f || normalize (hinge0) < 1e-6f)
		return;
	if (pole != NULL)
		memcpy (towards, pole, sizeof towards);
	else
		quat_rotate (base, l->pole, towards);

	way[0] = target[0] - world[l->bones[0]].position_x;
	way[1] = target[1] - world[l->bones[0]].position_y;
	way[2] = target[2] - world[l->bones[0]].position_z;
	len = normalize (way);
	cross (way, towards, hinge);
	if (len < 1e-6f || normalize (hinge) < 1e-6f)
		return;
	/* a limb never gets quite straight, nor folds into itself */
	len = CLAMP (len, fabsf (len0 - len1) + 0.05f * MIN (len0, len1), (len0 + len1) * 0.9995f);
	a = (len0 * len0 - len1 * len1 + len * len) / (2.0f * len);
	h = sqrtf (MAX (len0 * len0 - a * a, 0.0f));
	cross (hinge, way, up);
	for (i = 0; i < 3; i++)
	{
		middle[i] = way[i] * a + up[i] * h;
		v0[i] = middle[i] / len0;
		v1[i] = (way[i] * len - middle[i]) / len1;
	}
	memcpy (end, &world[l->bones[2]].rotation_x, sizeof end);

	/* the bones at rest need not lie in the plane of the pole exactly */
	for (i = 0; i < 2; i++)
	{
		const gfloat *rest = i == 0 ? u0 : u1;
		const gfloat *now = i == 0 ? v0 : v1;
		gfloat        square[3];
		const gfloat  d = rest[0] * hinge0[0] + rest[1] * hinge0[1] + rest[2] * hinge0[2];
		guint         k;

		for (k = 0; k < 3; k++)
			square[k] = hinge0[k] - rest[k] * d;
		normalize (square);
		turn_with_hinge (rest, square, now, hinge, q);
		/* relative to what it hangs on, which for the lower bone just moved */
		quat_conjugate (i == 0 ? base : &world[bone[1]->parent].rotation_x, inverse);
		quat_mul (inverse, q, q);
		memcpy (before, &local[l->bones[i]].rotation_x, sizeof before);
		quat_mix (before, q, weight, &local[l->bones[i]].rotation_x);
		_lrg_rig_to_world (self, local, world, (guint) l->bones[i]);
	}
	quat_conjugate (&world[bone[2]->parent].rotation_x, inverse);
	if (turn != NULL)
		quat_mix (end, turn, weight, end);
	quat_mul (inverse, end, &local[l->bones[2]].rotation_x);
	_lrg_rig_to_world (self, local, world, (guint) l->bones[2]);
}

void
_lrg_rig_roll_foot (LrgRig *self,
                    guint   limb,
                    gfloat  degrees,
                    gfloat *target,
                    gfloat *turn)
{
	const LrgRigLimb *l = &g_array_index (self->limbs, LrgRigLimb, limb);
	const gfloat     *ankle = BONE (self, l->bones[2])->at;
	const gfloat     *point = degrees > 0.0f ? l->ball : l->heel;
	const gfloat      roll[3] = { 0.0f, 0.0f, -degrees };
	gfloat            q[4], arm[3], a[3], b[3];
	guint             i;

	if (!l->is_foot || degrees == 0.0f)
		return;
	for (i = 0; i < 3; i++)
		arm[i] = point[i] - ankle[i];
	quat_rotate (turn, arm, a);
	quat_from_turn (roll, q);
	quat_mul (turn, q, turn);
	quat_rotate (turn, arm, b);
	for (i = 0; i < 3; i++)
		target[i] += a[i] - b[i];
}

void
_lrg_rig_twist (LrgRig      *self,
                LrgBonePose *local)
{
	const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	guint        i;

	for (i = 0; i < self->bones->len; i++)
	{
		const LrgRigBone *bone = BONE (self, i);
		const LrgRigBone *of;
		const gfloat     *q;
		gfloat            axis[3], twist[4], d, len;
		guint             k;

		if (bone->follows >= 0)
		{
			gfloat share[4];

			quat_mix (none, &local[bone->follows].rotation_x, bone->follow_share, share);
			quat_mul (share, &local[i].rotation_x, &local[i].rotation_x);
		}
		if (bone->twist_of < 0)
			continue;
		of = BONE (self, bone->twist_of);
		q = &local[bone->twist_of].rotation_x;
		for (k = 0; k < 3; k++)
			axis[k] = of->to[k] - of->at[k];
		if (of->parent >= 0)
			for (k = 0; k < 3; k++)
				axis[k] = of->at[k] - BONE (self, of->parent)->at[k];
		normalize (axis);
		d = q[0] * axis[0] + q[1] * axis[1] + q[2] * axis[2];
		len = sqrtf (d * d + q[3] * q[3]);
		if (len < 1e-6f)
			continue;
		for (k = 0; k < 3; k++)
			twist[k] = axis[k] * d / len;
		twist[3] = q[3] / len;
		quat_mix (none, twist, fabsf (bone->twist_share), &local[i].rotation_x);
		if (bone->twist_share < 0.0f)
			quat_conjugate (&local[i].rotation_x, &local[i].rotation_x);
	}
}

LrgSkeleton *
lrg_rig_create_skeleton (LrgRig *self)
{
	LrgSkeleton            *skeleton;
	g_autofree LrgBonePose *rest = NULL;
	guint                   i;

	g_return_val_if_fail (LRG_IS_RIG (self), NULL);

	skeleton = lrg_skeleton_new ();
	if (self->name != NULL)
		lrg_skeleton_set_name (skeleton, self->name);
	rest = g_new0 (LrgBonePose, self->bones->len);
	_lrg_rig_rest (self, rest);
	for (i = 0; i < self->bones->len; i++)
	{
		const LrgRigBone  *from = BONE (self, i);
		g_autoptr(LrgBone) bone = lrg_bone_new (from->name, (gint) i);

		lrg_bone_set_parent_index (bone, from->parent);
		lrg_bone_set_bind_pose (bone, &rest[i]);
		lrg_bone_set_local_pose (bone, &rest[i]);
		lrg_bone_set_length (bone, sqrtf ((from->to[0] - from->at[0]) * (from->to[0] - from->at[0]) +
		                                  (from->to[1] - from->at[1]) * (from->to[1] - from->at[1]) +
		                                  (from->to[2] - from->at[2]) * (from->to[2] - from->at[2])));
		lrg_skeleton_add_bone (skeleton, bone);
	}
	lrg_skeleton_calculate_world_poses (skeleton);
	lrg_skeleton_compute_inverse_bind_matrices (skeleton);
	return skeleton;
}

/* ==========================================================================
 * Skin weights
 * ========================================================================== */

static gfloat
segment_distance (const gfloat *p,
                  const gfloat *a,
                  const gfloat *b)
{
	gfloat ab[3], ap[3], t, len = 0.0f, d = 0.0f;
	guint  i;

	for (i = 0; i < 3; i++)
	{
		ab[i] = b[i] - a[i];
		ap[i] = p[i] - a[i];
		len += ab[i] * ab[i];
		d += ab[i] * ap[i];
	}
	t = len > 1e-12f ? CLAMP (d / len, 0.0f, 1.0f) : 0.0f;
	d = 0.0f;
	for (i = 0; i < 3; i++)
		d += (ap[i] - ab[i] * t) * (ap[i] - ab[i] * t);
	return sqrtf (d);
}

/* Steps over the tree from one bone to another, up to 3. */
static guint
kinship (LrgRig *self,
         gint    a,
         gint    b)
{
	guint i, k;

	for (i = 0; a >= 0 && i < 3; i++, a = BONE (self, a)->parent)
	{
		gint up = b;

		for (k = 0; up >= 0 && i + k < 3; k++, up = BONE (self, up)->parent)
			if (up == a)
				return i + k;
	}
	return 3;
}

static gfloat
area_weight (const LrgRigArea *area,
             const gfloat     *p)
{
	gfloat d = 0.0f, w, side = 0.0f, len;
	guint  i;

	for (i = 0; i < 3; i++)
	{
		const gfloat x = (p[i] - area->at[i]) / area->radii[i];

		d += x * x;
	}
	d = sqrtf (d);
	if (d >= 1.0f)
		return 0.0f;
	w = area->soft > 1e-3f ? CLAMP ((1.0f - d) / area->soft, 0.0f, 1.0f) : 1.0f;
	w = w * w * (3.0f - 2.0f * w) * area->weight;
	len = sqrtf (area->side[0] * area->side[0] + area->side[1] * area->side[1] + area->side[2] * area->side[2]);
	if (len > 1e-6f)
	{
		for (i = 0; i < 3; i++)
			side += (p[i] - area->at[i]) * area->side[i] / len;
		w *= CLAMP (0.5f + side / area->edge, 0.0f, 1.0f);
	}
	return w;
}

/* The bones @names allows, NULL when there is none. */
static gboolean *
choose_bones (LrgRig      *self,
              const gchar *names)
{
	g_autofree gboolean *use = g_new0 (gboolean, self->bones->len);
	g_auto(GStrv)        list = names != NULL ? g_strsplit_set (names, " ,\t\n", -1) : NULL;
	gboolean             any = FALSE;
	guint                i, k;

	for (i = 0; i < self->bones->len; i++)
	{
		const LrgRigBone *bone = BONE (self, i);

		if (!(bone->radius > 0.0f) && bone->areas == NULL)
			continue;
		use[i] = list == NULL;
		for (k = 0; list != NULL && list[k] != NULL && !use[i]; k++)
			use[i] = list[k][0] != '\0' && g_pattern_match_simple (list[k], bone->name);
		any = any || (use[i] && bone->radius > 0.0f);
	}
	return any ? (gboolean *) g_steal_pointer (&use) : NULL;
}

/* For each vertex the first one at its place. */
static guint32 *
weld (const gfloat *positions,
      guint         n)
{
	g_autofree gfloat     *places = NULL;
	g_autoptr(GHashTable)  seen = g_hash_table_new (g_bytes_hash, g_bytes_equal);
	g_autoptr(GPtrArray)   keys = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	guint32               *first = g_new (guint32, n);
	gsize                  k;
	guint                  i;

	/* a mirrored half has -0 where the other has 0 */
	places = g_new (gfloat, 3 * (gsize) n);
	for (k = 0; k < 3 * (gsize) n; k++)
		places[k] = positions[k] == 0.0f ? 0.0f : positions[k];
	for (i = 0; i < n; i++)
	{
		GBytes   *key = g_bytes_new_static (places + 3 * (gsize) i, 3 * sizeof (gfloat));
		gpointer  other;

		g_ptr_array_add (keys, key);
		if (g_hash_table_lookup_extended (seen, key, NULL, &other))
			first[i] = GPOINTER_TO_UINT (other);
		else
		{
			first[i] = i;
			g_hash_table_insert (seen, key, GUINT_TO_POINTER (i));
		}
	}
	return first;
}

gboolean
lrg_rig_bind (LrgRig       *self,
              LrgMeshData  *mesh,
              const gchar  *bones,
              GError      **error)
{
	enum { PASSES = 3 };
	g_autofree gboolean *use = NULL;
	g_autofree guint32  *first = NULL;
	g_autofree gfloat   *full = NULL;     /* a row of all bones per vertex */
	g_autofree gfloat   *next = NULL;
	g_autofree guint32  *links = NULL;
	const gfloat        *positions;
	const guint32       *indices;
	guint16             *joints;
	gfloat              *weights;
	gsize                n_indices = 0, t;
	guint                n, n_bones, i, b, k, pass;

	g_return_val_if_fail (LRG_IS_RIG (self), FALSE);
	g_return_val_if_fail (mesh != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	use = choose_bones (self, bones);
	if (use == NULL)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING, "no bone with a radius fits \"%s\"",
		             bones != NULL ? bones : "*");
		return FALSE;
	}
	n = lrg_mesh_data_get_n_vertices (mesh);
	n_bones = self->bones->len;
	if (n == 0)
		return TRUE;
	positions = lrg_mesh_data_get_positions (mesh, NULL);
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	first = weld (positions, n);
	full = g_new0 (gfloat, (gsize) n * n_bones);

	for (i = 0; i < n; i++)
	{
		const gfloat *p = positions + 3 * (gsize) i;
		gfloat       *row = full + (gsize) i * n_bones;
		gfloat        distance[MAX_BONES], sum = 0.0f;
		gint          nearest = -1;

		if (first[i] != i)
			continue;
		for (b = 0; b < n_bones; b++)
		{
			const LrgRigBone *bone = BONE (self, b);

			if (!use[b] || !(bone->radius > 0.0f))
				continue;
			distance[b] = segment_distance (p, bone->at, bone->to) - bone->radius;
			if (nearest < 0 || distance[b] < distance[nearest])
				nearest = (gint) b;
		}
		for (b = 0; b < n_bones; b++)
		{
			const LrgRigBone *bone = BONE (self, b);
			gfloat            x;

			if (!use[b] || !(bone->radius > 0.0f) || kinship (self, nearest, (gint) b) > 2)
				continue;
			x = (distance[b] - distance[nearest]) / (0.35f * MIN (bone->radius, BONE (self, nearest)->radius));
			row[b] = expf (-x * x);
			sum += row[b];
		}
		for (b = 0; b < n_bones; b++)
			row[b] /= sum;
	}

	/* a few passes of averaging along the edges make the bends round */
	next = g_new (gfloat, (gsize) n * n_bones);
	links = g_new (guint32, n);
	for (pass = 0; pass < PASSES; pass++)
	{
		memcpy (next, full, (gsize) n * n_bones * sizeof (gfloat));
		for (i = 0; i < n; i++)
			links[i] = 1;
		for (t = 0; t < n_indices; t++)
		{
			const guint32 a = first[indices[t]];
			const guint32 c = first[indices[t % 3 == 2 ? t - 2 : t + 1]];
			const gfloat *from = full + (gsize) c * n_bones;
			gfloat       *into = next + (gsize) a * n_bones;

			/* each edge is seen once from each side */
			for (b = 0; b < n_bones; b++)
				into[b] += from[b];
			links[a]++;
		}
		for (i = 0; i < n; i++)
			for (b = 0; b < n_bones; b++)
				full[(gsize) i * n_bones + b] = next[(gsize) i * n_bones + b] / (gfloat) links[i];
	}

	/* the areas take what they ask for from the rest */
	for (b = 0; b < n_bones; b++)
	{
		const LrgRigBone *bone = BONE (self, b);

		if (!use[b] || bone->areas == NULL)
			continue;
		for (i = 0; i < n; i++)
		{
			gfloat *row = full + (gsize) i * n_bones;
			gfloat  w = 0.0f;
			guint   c;

			if (first[i] != i)
				continue;
			for (k = 0; k < bone->areas->len; k++)
				w = MAX (w, area_weight (&g_array_index (bone->areas, LrgRigArea, k), positions + 3 * (gsize) i));
			if (!(w > 0.0f))
				continue;
			for (c = 0; c < n_bones; c++)
				row[c] *= 1.0f - w;
			row[b] += w;
		}
	}

	joints = lrg_mesh_data_edit_joints (mesh);
	weights = lrg_mesh_data_edit_weights (mesh);
	for (i = 0; i < n; i++)
	{
		gfloat *row = full + (gsize) first[i] * n_bones;
		gfloat  sum = 0.0f;
		guint16 four[4] = { 0 };
		gfloat  best[4] = { 0.0f };

		for (b = 0; b < n_bones; b++)
		{
			gfloat w = row[b];
			guint  at = 4;

			while (at > 0 && w > best[at - 1])
				at--;
			if (at == 4)
				continue;
			for (k = 3; k > at; k--)
			{
				best[k] = best[k - 1];
				four[k] = four[k - 1];
			}
			best[at] = w;
			four[at] = (guint16) b;
		}
		for (k = 0; k < 4; k++)
			sum += best[k];
		for (k = 0; k < 4; k++)
		{
			joints[4 * (gsize) i + k] = best[k] > 0.0f ? four[k] : 0;
			weights[4 * (gsize) i + k] = sum > 0.0f ? best[k] / sum : (k == 0 ? 1.0f : 0.0f);
		}
	}
	return TRUE;
}
