/* lrg-motion.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A clip is a set of tracks.  A track is a list of keys, [time, values...,
 * how], through which a curve goes that never leaves the range between two
 * keys: what stands still in the file stands still on the screen.  The
 * tracks are sampled at an even rate; at each sample the bones are turned,
 * then the limbs reach for their targets.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-motion.h"
#include "lrg-rig-private.h"
#include "lrg-animation-event.h"
#include "../graphics/lrg-terrain-asset-private.h"

#define DEFAULT_RATE (30)

/* all clips of a file have at most this many samples of a bone: more than ten
 * minutes of sixty bones at 100 a second */
#define MAX_SAMPLES (1u << 22)

/* What a key says about the way to the next one. */
typedef enum
{
	WAY_SMOOTH,
	WAY_LINEAR,
	WAY_HOLD
} Way;

typedef struct
{
	gfloat time;
	gfloat v[3];
	gfloat slope[3];
	Way    way;
} Key;

typedef struct
{
	GArray *keys;     /* NULL: not in the file */
	guint   n;        /* values per key */
} Track;

typedef struct
{
	gint  bone;
	Track turn;
	Track move;
} BoneTracks;

typedef struct
{
	gint     limb;
	Track    at;
	Track    by;
	Track    turn;
	Track    pole;
	Track    roll;
	Track    weight;
	gint     with;         /* targets are in the space of this bone, or -1 */
} LimbTracks;

typedef struct
{
	gchar    *name;
	gfloat    length;
	gboolean  loop;
	gboolean  mirror;      /* the right side does what the left does, half a clip later */
	gfloat    mirror_shift;
	GArray   *bones;       /* BoneTracks */
	GArray   *limbs;       /* LimbTracks */
	GPtrArray *events;     /* LrgAnimationEvent */
} Clip;

static void
track_clear (Track *track)
{
	g_clear_pointer (&track->keys, g_array_unref);
}

static void
bone_tracks_clear (gpointer data)
{
	BoneTracks *t = (BoneTracks *) data;

	track_clear (&t->turn);
	track_clear (&t->move);
}

static void
limb_tracks_clear (gpointer data)
{
	LimbTracks *t = (LimbTracks *) data;

	track_clear (&t->at);
	track_clear (&t->by);
	track_clear (&t->turn);
	track_clear (&t->pole);
	track_clear (&t->roll);
	track_clear (&t->weight);
}

static void
clip_free (gpointer data)
{
	Clip *clip = (Clip *) data;

	g_free (clip->name);
	g_array_unref (clip->bones);
	g_array_unref (clip->limbs);
	g_ptr_array_unref (clip->events);
	g_free (clip);
}

/* ==========================================================================
 * Curves
 * ========================================================================== */

/* Slopes that make no overshoot (Fritsch and Carlson).  @keys of a loop
 * begin and end with the same values, at 0 and at its length. */
static void
prepare_track (Track    *track,
               gfloat    length,
               gboolean  loop)
{
	Key   *k;
	guint  n, i, c;

	if (track->keys == NULL)
		return;
	if (loop)
	{
		/* close the circle with the keys around the seam */
		const Key first = g_array_index (track->keys, Key, 0);
		const Key last = g_array_index (track->keys, Key, track->keys->len - 1);

		if (first.time > 0.0f)
		{
			Key before = last;

			before.time -= length;
			g_array_prepend_val (track->keys, before);
		}
		if (last.time < length)
		{
			Key after = first;

			after.time += length;
			g_array_append_val (track->keys, after);
		}
	}
	k = (Key *) (gpointer) track->keys->data;
	n = track->keys->len;
	for (c = 0; c < track->n; c++)
	{
		for (i = 0; i < n; i++)
		{
			guint  p = i > 0 ? i - 1 : 0, q = i + 1 < n ? i : (n > 1 ? n - 2 : 0);
			gfloat before, after;

			if (n < 2)
			{
				k[i].slope[c] = 0.0f;
				continue;
			}
			if (loop && i == 0)
				p = n - 2;
			if (loop && i + 1 == n)
				q = 0;
			before = (k[p + 1].v[c] - k[p].v[c]) / MAX (k[p + 1].time - k[p].time, 1e-6f);
			after = (k[q + 1].v[c] - k[q].v[c]) / MAX (k[q + 1].time - k[q].time, 1e-6f);
			if (!loop && (i == 0 || i + 1 == n))
				k[i].slope[c] = 0.0f;   /* begins and ends at rest */
			else if (before * after <= 0.0f)
				k[i].slope[c] = 0.0f;
			else
				k[i].slope[c] = 2.0f * before * after / (before + after);
		}
	}
}

static void
sample_track (const Track *track,
              gfloat       time,
              gfloat      *out)
{
	const Key *k = (const Key *) (gpointer) track->keys->data;
	guint      n = track->keys->len, i, c;
	gfloat     t, h;

	if (time <= k[0].time || n == 1)
	{
		memcpy (out, k[0].v, track->n * sizeof (gfloat));
		return;
	}
	for (i = 0; i + 2 < n && time >= k[i + 1].time; i++)
		;
	if (time >= k[i + 1].time)
	{
		memcpy (out, k[i + 1].v, track->n * sizeof (gfloat));
		return;
	}
	h = k[i + 1].time - k[i].time;
	t = (time - k[i].time) / MAX (h, 1e-6f);
	for (c = 0; c < track->n; c++)
	{
		const gfloat a = k[i].v[c], b = k[i + 1].v[c];

		if (k[i].way == WAY_HOLD)
			out[c] = a;
		else if (k[i].way == WAY_LINEAR)
			out[c] = a + (b - a) * t;
		else
			out[c] = a * (1.0f + 2.0f * t) * (1.0f - t) * (1.0f - t) + b * t * t * (3.0f - 2.0f * t) +
			         h * (k[i].slope[c] * t * (1.0f - t) * (1.0f - t) - k[i + 1].slope[c] * t * t * (1.0f - t));
	}
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

/* [[time, a, b, c, how], ...], or [a, b, c] for the whole clip, or a number. */
static gboolean
read_track (TerrainReader *rd,
            YamlNode      *node,
            const gchar   *path,
            guint          n_values,
            gfloat         length,
            Track         *track)
{
	YamlSequence *list;
	guint         i, k;
	gfloat        last = -1.0f;

	track_clear (track);
	track->n = n_values;
	track->keys = g_array_new (FALSE, TRUE, sizeof (Key));
	if (yaml_node_get_node_type (node) == YAML_NODE_SCALAR && n_values == 1)
	{
		Key key = { 0 };

		if (!_lrg_terrain_rd_number (rd, node, path, -1e6, 1e6, &key.v[0]))
			return FALSE;
		g_array_append_val (track->keys, key);
		return TRUE;
	}
	if (!_lrg_terrain_rd_sequence (rd, node, path, &list))
		return FALSE;
	if (yaml_sequence_get_length (list) == 0)
		return _lrg_terrain_rd_fail (rd, path, "a track without keys");
	if (yaml_node_get_node_type (yaml_sequence_get_element (list, 0)) == YAML_NODE_SCALAR)
	{
		Key key = { 0 };

		if (!_lrg_terrain_rd_numbers (rd, node, path, n_values, n_values, key.v, NULL))
			return FALSE;
		g_array_append_val (track->keys, key);
		return TRUE;
	}
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		g_autofree gchar *p = g_strdup_printf ("%s[%u]", path, i);
		YamlSequence     *row;
		Key               key = { 0 };

		if (!_lrg_terrain_rd_sequence (rd, yaml_sequence_get_element (list, i), p, &row))
			return FALSE;
		k = yaml_sequence_get_length (row);
		if (k != n_values + 1 && k != n_values + 2)
			return _lrg_terrain_rd_fail (rd, p, "a key is a time, %u value%s and perhaps \"linear\" or \"hold\"",
			                             n_values, n_values == 1 ? "" : "s");
		if (!_lrg_terrain_rd_number (rd, yaml_sequence_get_element (row, 0), p, 0.0, (gdouble) length + 1e-4, &key.time))
			return FALSE;
		if (key.time <= last)
			return _lrg_terrain_rd_fail (rd, p, "keys must be in the order of their times");
		last = key.time;
		for (k = 0; k < n_values; k++)
			if (!_lrg_terrain_rd_number (rd, yaml_sequence_get_element (row, k + 1), p, -1e6, 1e6, &key.v[k]))
				return FALSE;
		if (yaml_sequence_get_length (row) == n_values + 2)
		{
			const gchar *way;

			if (!_lrg_terrain_rd_string (rd, yaml_sequence_get_element (row, n_values + 1), p, &way))
				return FALSE;
			if (g_str_equal (way, "linear"))
				key.way = WAY_LINEAR;
			else if (g_str_equal (way, "hold"))
				key.way = WAY_HOLD;
			else if (!g_str_equal (way, "smooth"))
				return _lrg_terrain_rd_fail (rd, p, "\"%s\" is not smooth, linear or hold", way);
		}
		g_array_append_val (track->keys, key);
	}
	return TRUE;
}

static gboolean
read_bones (TerrainReader *rd,
            YamlNode      *node,
            const gchar   *path,
            LrgRig        *rig,
            Clip          *clip)
{
	YamlMapping *map;
	guint        i, k;

	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *name = yaml_mapping_get_key (map, i);
		g_autofree gchar *p = g_strdup_printf ("%s/%s", path, name);
		BoneTracks        tracks = { 0 };
		YamlMapping      *inner;

		tracks.bone = lrg_rig_find_bone (rig, name);
		if (tracks.bone < 0)
			return _lrg_terrain_rd_fail (rd, p, "the rig has no such bone");
		if (!_lrg_terrain_rd_mapping (rd, yaml_mapping_get_value (map, i), p, &inner))
			return FALSE;
		for (k = 0; k < yaml_mapping_get_size (inner); k++)
		{
			const gchar      *key = yaml_mapping_get_key (inner, k);
			g_autofree gchar *q = g_strdup_printf ("%s/%s", p, key);
			Track            *track = g_str_equal (key, "turn") ? &tracks.turn : g_str_equal (key, "move") ? &tracks.move : NULL;

			if (track == NULL ? !_lrg_terrain_rd_fail (rd, q, "unknown key")
			                  : !read_track (rd, yaml_mapping_get_value (inner, k), q, 3, clip->length, track))
			{
				bone_tracks_clear (&tracks);
				return FALSE;
			}
		}
		g_array_append_val (clip->bones, tracks);
	}
	return TRUE;
}

static gboolean
read_limbs (TerrainReader *rd,
            YamlNode      *node,
            const gchar   *path,
            LrgRig        *rig,
            Clip          *clip)
{
	YamlMapping *map;
	guint        i, k;

	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *name = yaml_mapping_get_key (map, i);
		g_autofree gchar *p = g_strdup_printf ("%s/%s", path, name);
		LimbTracks        tracks = { 0 };
		YamlMapping      *inner;

		tracks.limb = _lrg_rig_find_limb (rig, name);
		tracks.with = -1;
		if (tracks.limb < 0)
			return _lrg_terrain_rd_fail (rd, p, "the rig has no such limb");
		if (!_lrg_terrain_rd_mapping (rd, yaml_mapping_get_value (map, i), p, &inner))
			return FALSE;
		for (k = 0; k < yaml_mapping_get_size (inner); k++)
		{
			const gchar      *key = yaml_mapping_get_key (inner, k);
			YamlNode         *member = yaml_mapping_get_value (inner, k);
			g_autofree gchar *q = g_strdup_printf ("%s/%s", p, key);
			gboolean          good;

			if (g_str_equal (key, "at"))
				good = read_track (rd, member, q, 3, clip->length, &tracks.at);
			else if (g_str_equal (key, "by"))
				good = read_track (rd, member, q, 3, clip->length, &tracks.by);
			else if (g_str_equal (key, "turn"))
				good = read_track (rd, member, q, 3, clip->length, &tracks.turn);
			else if (g_str_equal (key, "pole"))
				good = read_track (rd, member, q, 3, clip->length, &tracks.pole);
			else if (g_str_equal (key, "roll"))
				good = read_track (rd, member, q, 1, clip->length, &tracks.roll);
			else if (g_str_equal (key, "weight"))
				good = read_track (rd, member, q, 1, clip->length, &tracks.weight);
			else if (g_str_equal (key, "with"))
			{
				const gchar *bone;

				good = _lrg_terrain_rd_string (rd, member, q, &bone);
				if (good && (tracks.with = lrg_rig_find_bone (rig, bone)) < 0)
					good = _lrg_terrain_rd_fail (rd, q, "the rig has no such bone");
			}
			else
				good = _lrg_terrain_rd_fail (rd, q, "unknown key");
			if (!good)
			{
				limb_tracks_clear (&tracks);
				return FALSE;
			}
		}
		if ((tracks.at.keys == NULL) == (tracks.by.keys == NULL))
		{
			limb_tracks_clear (&tracks);
			return _lrg_terrain_rd_fail (rd, p, "a limb needs either \"at\" or \"by\"");
		}
		g_array_append_val (clip->limbs, tracks);
	}
	return TRUE;
}

static gboolean
read_events (TerrainReader *rd,
             YamlNode      *node,
             const gchar   *path,
             Clip          *clip)
{
	YamlSequence *list;
	guint         i;

	if (!_lrg_terrain_rd_sequence (rd, node, path, &list))
		return FALSE;
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		g_autofree gchar *p = g_strdup_printf ("%s[%u]", path, i);
		YamlSequence     *row;
		const gchar      *name;
		gfloat            time;

		if (!_lrg_terrain_rd_sequence (rd, yaml_sequence_get_element (list, i), p, &row))
			return FALSE;
		if (yaml_sequence_get_length (row) != 2)
			return _lrg_terrain_rd_fail (rd, p, "an event is [time, name]");
		if (!_lrg_terrain_rd_number (rd, yaml_sequence_get_element (row, 0), p, 0.0, (gdouble) clip->length, &time) ||
		    !_lrg_terrain_rd_string (rd, yaml_sequence_get_element (row, 1), p, &name))
			return FALSE;
		g_ptr_array_add (clip->events, lrg_animation_event_new (time, name));
	}
	return TRUE;
}

/* "x.L" to "x.R" and back; NULL without a side. */
static gchar *
other_side (const gchar *name)
{
	gsize n = strlen (name);

	if (n > 2 && name[n - 2] == '.' && (name[n - 1] == 'L' || name[n - 1] == 'R'))
		return g_strdup_printf ("%.*s.%c", (gint) (n - 2), name, name[n - 1] == 'L' ? 'R' : 'L');
	return NULL;
}

/* The other side's track: later by @shift, with some values turned round. */
static void
mirror_track (const Track *from,
              Track       *to,
              gfloat       shift,
              gfloat       length,
              gboolean     turn)
{
	guint i, k;

	if (from->keys == NULL)
		return;
	to->n = from->n;
	to->keys = g_array_new (FALSE, TRUE, sizeof (Key));
	/* a whole clip later is not later: a clip that does not go round keeps its end */
	if (shift >= length - 1e-5f)
		shift = 0.0f;
	/* begin with the first key that is past the end now */
	for (k = 0; shift > 0.0f && k < from->keys->len; k++)
		if (g_array_index (from->keys, Key, k).time + shift >= length - 1e-5f)
			break;
	for (i = 0; i < from->keys->len; i++)
	{
		Key key = g_array_index (from->keys, Key, (k + i) % from->keys->len);

		key.time += shift;
		if (shift > 0.0f && key.time >= length - 1e-5f)
			key.time = MAX (key.time - length, 0.0f);
		/* a key at the end and one at the beginning are the same place, and the
		 * way on from there is that of the beginning */
		if (to->keys->len > 0 && key.time - g_array_index (to->keys, Key, to->keys->len - 1).time < 1e-5f)
		{
			g_array_index (to->keys, Key, to->keys->len - 1).way = key.way;
			continue;
		}
		if (turn)
		{
			key.v[0] = -key.v[0];
			key.v[1] = -key.v[1];
		}
		else if (from->n == 3)
			key.v[2] = -key.v[2];
		g_array_append_val (to->keys, key);
	}
}

/* The bone of the other side, or @bone itself when it has no side. */
static gint
mirror_of (LrgRig *rig,
           gint    bone)
{
	g_autofree gchar *name = bone >= 0 ? other_side (lrg_rig_get_bone_name (rig, (guint) bone)) : NULL;
	const gint        other = name != NULL ? lrg_rig_find_bone (rig, name) : -1;

	return other >= 0 ? other : bone;
}

static void
mirror_clip (LrgRig *rig,
             Clip   *clip)
{
	const guint n_bones = clip->bones->len, n_limbs = clip->limbs->len;
	guint       i, k;

	for (i = 0; i < n_bones; i++)
	{
		const BoneTracks  from = g_array_index (clip->bones, BoneTracks, i);
		g_autofree gchar *name = other_side (lrg_rig_get_bone_name (rig, (guint) from.bone));
		BoneTracks        to = { 0 };

		to.bone = name != NULL ? lrg_rig_find_bone (rig, name) : -1;
		for (k = 0; to.bone >= 0 && k < n_bones; k++)
			if (g_array_index (clip->bones, BoneTracks, k).bone == to.bone)
				to.bone = -1;
		if (to.bone < 0)
			continue;
		mirror_track (&from.turn, &to.turn, clip->mirror_shift, clip->length, TRUE);
		mirror_track (&from.move, &to.move, clip->mirror_shift, clip->length, FALSE);
		g_array_append_val (clip->bones, to);
	}
	for (i = 0; i < n_limbs; i++)
	{
		const LimbTracks  from = g_array_index (clip->limbs, LimbTracks, i);
		g_autofree gchar *name = other_side (g_array_index (rig->limbs, LrgRigLimb, (guint) from.limb).name);
		LimbTracks        to = { 0 };

		to.limb = name != NULL ? _lrg_rig_find_limb (rig, name) : -1;
		to.with = mirror_of (rig, from.with);
		for (k = 0; to.limb >= 0 && k < n_limbs; k++)
			if (g_array_index (clip->limbs, LimbTracks, k).limb == to.limb)
				to.limb = -1;
		if (to.limb < 0)
			continue;
		mirror_track (&from.at, &to.at, clip->mirror_shift, clip->length, FALSE);
		mirror_track (&from.by, &to.by, clip->mirror_shift, clip->length, FALSE);
		mirror_track (&from.turn, &to.turn, clip->mirror_shift, clip->length, TRUE);
		mirror_track (&from.pole, &to.pole, clip->mirror_shift, clip->length, FALSE);
		mirror_track (&from.roll, &to.roll, clip->mirror_shift, clip->length, FALSE);
		mirror_track (&from.weight, &to.weight, clip->mirror_shift, clip->length, FALSE);
		g_array_append_val (clip->limbs, to);
	}
}

static Clip *
read_clip (TerrainReader *rd,
           YamlNode      *node,
           const gchar   *path,
           LrgRig        *rig)
{
	Clip        *clip = g_new0 (Clip, 1);
	YamlMapping *map;
	YamlNode    *parts[3] = { NULL };
	guint        i, k;
	gboolean     good;

	clip->length = 1.0f;
	clip->bones = g_array_new (FALSE, TRUE, sizeof (BoneTracks));
	g_array_set_clear_func (clip->bones, bone_tracks_clear);
	clip->limbs = g_array_new (FALSE, TRUE, sizeof (LimbTracks));
	g_array_set_clear_func (clip->limbs, limb_tracks_clear);
	clip->events = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_animation_event_free);
	good = _lrg_terrain_rd_mapping (rd, node, path, &map);
	for (i = 0; good && i < yaml_mapping_get_size (map); i++)
	{
		static const gchar *const names[3] = { "bones", "limbs", "events" };
		const gchar              *key = yaml_mapping_get_key (map, i);
		YamlNode                 *member = yaml_mapping_get_value (map, i);
		g_autofree gchar         *p = g_strdup_printf ("%s/%s", path, key);
		const gchar              *text;

		for (k = 0; k < 3; k++)
			if (g_str_equal (key, names[k]))
				break;
		if (k < 3)
			parts[k] = member;
		else if (g_str_equal (key, "name"))
		{
			good = _lrg_terrain_rd_string (rd, member, p, &text);
			if (good)
				g_set_str (&clip->name, text);
		}
		else if (g_str_equal (key, "length"))
			good = _lrg_terrain_rd_number (rd, member, p, 0.01, 3600.0, &clip->length);
		else if (g_str_equal (key, "loop"))
			good = _lrg_terrain_rd_boolean (rd, member, p, &clip->loop);
		else if (g_str_equal (key, "mirror"))
		{
			/* the part of the clip the other side is behind */
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1.0, &clip->mirror_shift);
			clip->mirror = TRUE;
		}
		else
			good = _lrg_terrain_rd_fail (rd, p, "unknown key");
	}
	if (good && clip->name == NULL)
		good = _lrg_terrain_rd_fail (rd, path, "a clip needs a name");
	clip->mirror_shift *= clip->length;
	for (k = 0; good && k < 3; k++)
	{
		static const gchar *const names[3] = { "bones", "limbs", "events" };
		g_autofree gchar         *p = g_strdup_printf ("%s/%s", path, names[k]);

		if (parts[k] == NULL)
			continue;
		good = k == 0 ? read_bones (rd, parts[k], p, rig, clip) :
		       k == 1 ? read_limbs (rd, parts[k], p, rig, clip) : read_events (rd, parts[k], p, clip);
	}
	if (!good)
	{
		clip_free (clip);
		return NULL;
	}
	if (clip->mirror)
		mirror_clip (rig, clip);
	for (i = 0; i < clip->bones->len; i++)
	{
		BoneTracks *t = &g_array_index (clip->bones, BoneTracks, i);

		prepare_track (&t->turn, clip->length, clip->loop);
		prepare_track (&t->move, clip->length, clip->loop);
	}
	for (i = 0; i < clip->limbs->len; i++)
	{
		LimbTracks *t = &g_array_index (clip->limbs, LimbTracks, i);

		prepare_track (&t->at, clip->length, clip->loop);
		prepare_track (&t->by, clip->length, clip->loop);
		prepare_track (&t->turn, clip->length, clip->loop);
		prepare_track (&t->pole, clip->length, clip->loop);
		prepare_track (&t->roll, clip->length, clip->loop);
		prepare_track (&t->weight, clip->length, clip->loop);
	}
	return clip;
}

/* ==========================================================================
 * Baking
 * ========================================================================== */

static void
pose_at (LrgRig            *rig,
         const Clip        *clip,
         const LrgBonePose *rest,
         gfloat             time,
         LrgBonePose       *local,
         LrgBonePose       *world)
{
	const guint n = rig->bones->len;
	guint       i;

	memcpy (local, rest, n * sizeof (LrgBonePose));
	for (i = 0; i < clip->bones->len; i++)
	{
		const BoneTracks *t = &g_array_index (clip->bones, BoneTracks, i);
		LrgBonePose      *bone = &local[t->bone];
		gfloat            v[3];

		if (t->turn.keys != NULL)
		{
			sample_track (&t->turn, time, v);
			quat_from_turn (v, &bone->rotation_x);
		}
		if (t->move.keys != NULL)
		{
			sample_track (&t->move, time, v);
			bone->position_x += v[0];
			bone->position_y += v[1];
			bone->position_z += v[2];
		}
	}
	_lrg_rig_to_world (rig, local, world, 0);
	for (i = 0; i < clip->limbs->len; i++)
	{
		const LimbTracks *t = &g_array_index (clip->limbs, LimbTracks, i);
		const LrgRigLimb *limb = &g_array_index (rig->limbs, LrgRigLimb, (guint) t->limb);
		const LrgRigBone *end = &g_array_index (rig->bones, LrgRigBone, (guint) limb->bones[2]);
		gfloat            target[3], pole[3], v[3], roll = 0.0f, weight = 1.0f;
		gfloat            turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		guint             k;

		sample_track (t->at.keys != NULL ? &t->at : &t->by, time, target);
		if (t->at.keys == NULL)
			for (k = 0; k < 3; k++)
				target[k] += end->at[k];
		if (t->turn.keys != NULL)
		{
			sample_track (&t->turn, time, v);
			quat_from_turn (v, turn);
		}
		if (t->roll.keys != NULL)
			sample_track (&t->roll, time, &roll);
		if (t->weight.keys != NULL)
			sample_track (&t->weight, time, &weight);
		if (t->pole.keys != NULL)
			sample_track (&t->pole, time, pole);
		_lrg_rig_roll_foot (rig, (guint) t->limb, roll, target, turn);
		if (t->with >= 0)
		{
			/* as if the bone had not moved: its rest place is the origin of nothing */
			const LrgRigBone  *bone = &g_array_index (rig->bones, LrgRigBone, (guint) t->with);
			const LrgBonePose *now = &world[t->with];

			for (k = 0; k < 3; k++)
				v[k] = target[k] - bone->at[k];
			quat_rotate (&now->rotation_x, v, target);
			target[0] += now->position_x;
			target[1] += now->position_y;
			target[2] += now->position_z;
			quat_mul (&now->rotation_x, turn, turn);
			if (t->pole.keys != NULL)
				quat_rotate (&now->rotation_x, pole, pole);
		}
		_lrg_rig_reach (rig, (guint) t->limb, target, t->pole.keys != NULL ? pole : NULL, turn, weight, local, world);
		if (roll > 0.0f && limb->toes >= 0)
		{
			const gfloat up[3] = { 0.0f, 0.0f, roll * weight };
			gfloat       q[4];

			quat_from_turn (up, q);
			quat_mul (&local[limb->toes].rotation_x, q, &local[limb->toes].rotation_x);
			_lrg_rig_to_world (rig, local, world, (guint) limb->toes);
		}
	}
}

/* A clip of @n_keys samples of every bone, evenly over its length. */
static LrgAnimationClip *
bake (LrgRig      *rig,
      const Clip  *from,
      guint        n_keys,
      GError     **error)
{
	const guint                 n = rig->bones->len;
	g_autofree LrgBonePose     *rest = g_new0 (LrgBonePose, n);
	g_autofree LrgBonePose     *poses = g_new0 (LrgBonePose, (gsize) n * n_keys);
	g_autofree LrgBonePose     *world = g_new0 (LrgBonePose, n);
	g_autofree gfloat          *times = g_new (gfloat, n_keys);
	g_autofree gfloat          *values = g_new (gfloat, (gsize) n_keys * 4);
	g_autoptr(LrgAnimationClip) clip = lrg_animation_clip_new (from->name);
	guint                       i, k, c;

	_lrg_rig_rest (rig, rest);
	for (k = 0; k < n_keys; k++)
	{
		times[k] = from->length * (gfloat) k / (gfloat) (n_keys - 1);
		pose_at (rig, from, rest, times[k], poses + (gsize) k * n, world);
	}
	lrg_animation_clip_set_duration (clip, from->length);
	lrg_animation_clip_set_loop_mode (clip, from->loop ? LRG_ANIMATION_LOOP_REPEAT : LRG_ANIMATION_LOOP_NONE);
	for (i = 0; i < n; i++)
	{
		gboolean turns = FALSE, moves = FALSE;
		guint    track;

		for (k = 0; k < n_keys; k++)
		{
			LrgBonePose *p = &poses[(gsize) k * n + i];

			turns = turns || fabsf (p->rotation_x) + fabsf (p->rotation_y) + fabsf (p->rotation_z) > 1e-6f;
			moves = moves || fabsf (p->position_x - rest[i].position_x) + fabsf (p->position_y - rest[i].position_y) +
			                 fabsf (p->position_z - rest[i].position_z) > 1e-7f;
			if (k > 0)
			{
				/* the shorter way round between two keys */
				const gfloat *a = &p[-(gssize) n].rotation_x;
				gfloat       *b = &p->rotation_x;

				if (a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0.0f)
					for (c = 0; c < 4; c++)
						b[c] = -b[c];
			}
		}
		if (!turns && !moves)
			continue;
		track = lrg_animation_clip_add_track (clip, lrg_rig_get_bone_name (rig, i));
		lrg_animation_clip_set_track_base_pose (clip, track, &rest[i]);
		if (turns)
		{
			for (k = 0; k < n_keys; k++)
				memcpy (values + 4 * (gsize) k, &poses[(gsize) k * n + i].rotation_x, 4 * sizeof (gfloat));
			if (!lrg_animation_clip_set_track_channel (clip, track, LRG_ANIMATION_CHANNEL_ROTATION,
			                                           LRG_ANIMATION_INTERPOLATION_LINEAR, n_keys, times, values, error))
				return NULL;
		}
		if (moves)
		{
			for (k = 0; k < n_keys; k++)
				memcpy (values + 3 * (gsize) k, &poses[(gsize) k * n + i].position_x, 3 * sizeof (gfloat));
			if (!lrg_animation_clip_set_track_channel (clip, track, LRG_ANIMATION_CHANNEL_TRANSLATION,
			                                           LRG_ANIMATION_INTERPOLATION_LINEAR, n_keys, times, values, error))
				return NULL;
		}
	}
	/* channels may have shortened it to their last key */
	lrg_animation_clip_set_duration (clip, from->length);
	for (i = 0; i < from->events->len; i++)
		lrg_animation_clip_add_event (clip, (const LrgAnimationEvent *) g_ptr_array_index (from->events, i));
	return (LrgAnimationClip *) g_steal_pointer (&clip);
}

/* ==========================================================================
 * Documents
 * ========================================================================== */

/* @rig is borrowed; without one the file it names, beside @directory. */
static GPtrArray *
load_text (const gchar  *data,
           gssize        length,
           const gchar  *source,
           const gchar  *directory,
           LrgRig       *rig,
           GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(GPtrArray)  clips = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(LrgRig)     own = NULL;
	g_autoptr(GError)     local = NULL;
	TerrainReader         rd;
	YamlMapping          *map;
	YamlSequence         *list;
	YamlNode             *all = NULL;
	guint                 i, rate = DEFAULT_RATE, samples = 0;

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
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("/%s", key);
		const gchar      *text;
		guint             version;
		gboolean          good = TRUE;

		if (g_str_equal (key, "version"))
			good = _lrg_terrain_rd_uint (&rd, member, p, 1, LRG_MOTION_FORMAT_VERSION, &version);
		else if (g_str_equal (key, "rate"))
			good = _lrg_terrain_rd_uint (&rd, member, p, 1, 240, &rate);
		else if (g_str_equal (key, "rig"))
		{
			good = _lrg_terrain_rd_string (&rd, member, p, &text);
			if (good && rig == NULL)
			{
				g_autofree gchar *path = directory != NULL && !g_path_is_absolute (text)
				                         ? g_build_filename (directory, text, NULL) : g_strdup (text);

				own = lrg_rig_new_from_file (path, error);
				if (own == NULL)
					return NULL;
				rig = own;
			}
		}
		else if (g_str_equal (key, "clips"))
			all = member;
		else
			good = _lrg_terrain_rd_fail (&rd, p, "unknown key");
		if (!good)
			return NULL;
	}
	if (rig == NULL || all == NULL)
	{
		_lrg_terrain_rd_fail (&rd, rig == NULL ? "/rig" : "/clips", "missing");
		return NULL;
	}
	if (!_lrg_terrain_rd_sequence (&rd, all, "/clips", &list))
		return NULL;
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		g_autofree gchar *p = g_strdup_printf ("/clips[%u]", i);
		Clip             *one = read_clip (&rd, yaml_sequence_get_element (list, i), p, rig);
		LrgAnimationClip *clip;
		guint             n_keys;

		if (one == NULL)
			return NULL;
		n_keys = MAX ((guint) ceilf (one->length * (gfloat) rate - 1e-3f), 1) + 1;
		if (n_keys > (MAX_SAMPLES - samples) / rig->bones->len)
		{
			_lrg_terrain_rd_fail (&rd, p, "\"%s\" has %u samples of %u bones; all clips of a file may have %u together",
			                      one->name, n_keys, rig->bones->len, MAX_SAMPLES);
			clip_free (one);
			return NULL;
		}
		samples += n_keys * rig->bones->len;
		clip = bake (rig, one, n_keys, error);
		clip_free (one);
		if (clip == NULL)
			return NULL;
		g_ptr_array_add (clips, clip);
	}
	return (GPtrArray *) g_steal_pointer (&clips);
}

GPtrArray *
lrg_motion_read_clips (const gchar  *data,
                       gssize        length,
                       LrgRig       *rig,
                       GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (LRG_IS_RIG (rig), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return load_text (data, length, "<data>", NULL, rig, error);
}

GPtrArray *
lrg_motion_load_clips (const gchar  *path,
                       GError      **error)
{
	g_autofree gchar *contents = NULL;
	g_autofree gchar *directory = NULL;
	gsize             length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &contents, &length, error))
		return NULL;
	directory = g_path_get_dirname (path);
	return load_text (contents, (gssize) length, path, directory, NULL, error);
}

gboolean
lrg_motion_is_motion_file (const gchar *path)
{
	return path != NULL && g_str_has_suffix (path, ".motion.yaml");
}
