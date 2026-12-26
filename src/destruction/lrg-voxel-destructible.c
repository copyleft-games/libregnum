/* lrg-voxel-destructible.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelDestructible.
 *
 * Damage: a sparse map, voxel key -> damage taken. A voxel's health is
 * its block material's toughness x the voxel's volume; at its health it
 * becomes air (density 0 too, so smooth blocks lose their surface).
 *
 * Blasts: rays from the event's position in a Fibonacci-sphere of
 * directions (enough that every voxel on the reach sphere is crossed),
 * walked voxel by voxel (Amanatides-Woo, so no diagonal gap lets it
 * through). A ray carries an intensity, 1 at the
 * start. At each solid voxel it first meets it offers intensity x the
 * event's energy there; the voxel takes the largest offer of all rays
 * (rays do not add up, so their count does not change the damage) after
 * its material's hardness and multipliers, and the ray loses the voxel's
 * blast resistance (blast-resistance x health joules): a thick or
 * resistant wall ends the rays and shields what is behind it. Bedrock
 * ends them outright.
 *
 * Structure: after an edit, a box round it (the reach plus a margin,
 * at most max-bricks bricks a side) is cut into bricks of brick-size^3
 * voxels. A brick with solid voxels is a stress-solver node at its
 * centre (y up), mass = its voxels' density x volume; face-adjacent
 * bricks are bonded over the solid voxel pairs that straddle their face
 * (area = pairs x voxel face), with the weaker material's limits scaled
 * by how sound those voxels are (damage weakens a face). A brick is an
 * anchor when it holds bedrock, a voxel at or below floor-y, or a voxel
 * standing on an unbroken column of solid down to the floor (or out of
 * the box's bottom), unless that voxel is over the edit (within a voxel
 * of its footprint) and not below its lowest voxel: load carried straight
 * down in compression is taken as held, so the graph judges what
 * overhangs, spans, has lost its column or stands on what is left of an
 * edited foot (bridges, arms, undercut towers), not the ground round it. A
 * brick on the box's border whose structure goes on outside the box is
 * an anchor too: whatever reaches beyond the box is assumed held. The solver breaks the overloaded bonds and every island
 * left without an anchor comes loose: small ones turn to dust, others
 * become LrgVoxelBody debris pushed by the events that freed them. A
 * piece at rest for settle-time seconds goes back into the world as
 * voxels.
 *
 * Snapshots (0.18.1): the object keeps the set of chunks it has edited
 * itself, each with its content from before the first edit, and a
 * snapshot carries those chunks and no others (see "Edited chunks" and
 * the snapshot block at the end of the file).
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-voxel-destructible.h"
#include "lrg-destructible.h"
#include "lrg-destructible-private.h"
#include "lrg-destruction-world.h"
#include "lrg-damage-event.h"
#include "lrg-stress-solver.h"
#include "../voxel/lrg-voxel-volume.h"
#include "../voxel/lrg-voxel-chunk-snapshot-private.h"
#include "../voxel/lrg-voxel-physics-private.h"
#include "../voxel/lrg-voxel-mesh-data.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-dynamics-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../core/lrg-detmath-private.h"
#include "../lrg-log.h"
#include "../substance/lrg-made-of-private.h"
#include "../substance/lrg-substance-parts.h"

#define STATE_MAGIC   (0x4c524456u)   /* "LRDV" */

typedef struct
{
	LrgVoxelBody *body;
	gint          origin[3];
	gdouble       age;
	gdouble       rest;
	GPtrArray    *models;     /* GrlModel*, built on first draw */
} Debris;

typedef struct
{
	gint            min[3];
	gint            max[3];
	LrgDamageEvent *event;     /* nullable: what pushes the pieces */
} Check;

/* Edited:
 * One chunk this destructible has changed (0.18.1; see "Edited chunks"
 * below). */
typedef struct
{
	GBytes        *baseline;        /* the chunk's content before this object's first edit
	                                 * of it, encoded; NULL: not known */
	LrgVoxelChunk *cache_chunk;     /* the chunk @cache_bytes was encoded from (a reference,
	                                 * so the pointer cannot come back as another chunk);
	                                 * NULL: there was no chunk */
	guint64        cache_revision;  /* ... and its revision then */
	GBytes        *cache_bytes;     /* its content then, encoded; NULL: nothing cached */
} Edited;

struct _LrgVoxelDestructible
{
	GObject                 parent_instance;

	gchar                  *id;
	LrgVoxelWorld          *world;
	LrgDestructionMaterial *material;
	GHashTable             *block_material;   /* GUINT_TO_POINTER (id) -> material */
	GHashTable             *made;             /* the same, of what a block is made of */
	guint                   said;             /* of the parts of materials, when @made was filled */
	GHashTable             *bedrock;          /* GUINT_TO_POINTER (id) -> TRUE */
	GHashTable             *damage;           /* gint64* key -> gdouble* */
	GArray                 *checks;           /* Check */
	GArray                 *debris;           /* Debris */
	LrgDynamicsWorld       *dynamics;
	GrlShader              *shader;
	LrgDestructibleState    state;
	guint                   fallen;

	/* the chunks this object has edited (0.18.1): chunk key -> Edited.
	 * Not rollback state; a snapshot carries it */
	GHashTable             *edited;           /* gint64* key -> Edited* */
	gint64                  edited_last;      /* the key track_voxel() saw last ... */
	gboolean                edited_last_valid; /* ... when this is set */
	gboolean                widen;            /* the next snapshot adopts the world's modified chunks */

	guint                   rays;
	gboolean                structural;
	guint                   brick_size;
	guint                   margin;
	guint                   max_bricks;
	gdouble                 strength_scale;
	guint                   min_debris;
	guint                   max_debris;
	gdouble                 debris_lifetime;
	gdouble                 settle_time;
	gint                    floor_y;
	gboolean                exact_snapshots;  /* see the property; not state */
};

enum
{
	PROP_0,
	PROP_RAYS,
	PROP_STRUCTURAL,
	PROP_BRICK_SIZE,
	PROP_MARGIN,
	PROP_MAX_BRICKS,
	PROP_STRENGTH_SCALE,
	PROP_MIN_DEBRIS,
	PROP_MAX_DEBRIS,
	PROP_DEBRIS_LIFETIME,
	PROP_SETTLE_TIME,
	PROP_FLOOR_Y,
	PROP_EXACT_SNAPSHOTS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void lrg_voxel_destructible_destructible_init (LrgDestructibleInterface *iface);
static void lrg_voxel_destructible_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgVoxelDestructible, lrg_voxel_destructible, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_voxel_destructible_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE, lrg_voxel_destructible_destructible_init))

/* ==========================================================================
 * Keys, materials, health
 * ========================================================================== */

static gint64
vkey (gint x,
      gint y,
      gint z)
{
	return (gint64) ((((guint64) (x & 0x1fffff)) << 42) | (((guint64) (y & 0x1fffff)) << 21) | ((guint64) (z & 0x1fffff)));
}

static void
vunkey (gint64  k,
        gint   *x,
        gint   *y,
        gint   *z)
{
	/* sign-extend 21-bit fields */
	*x = (gint) (((gint64) ((guint64) k << 1)) >> 43);
	*y = (gint) (((gint64) ((guint64) k << 22)) >> 43);
	*z = (gint) (((gint64) ((guint64) k << 43)) >> 43);
}

static gint
compare_int64 (gconstpointer a,
               gconstpointer b)
{
	gint64 x = *(const gint64 *) a;
	gint64 y = *(const gint64 *) b;

	return x < y ? -1 : (x > y ? 1 : 0);
}

static LrgDestructionMaterial *
mat_of (LrgVoxelDestructible *self,
        guint16               id)
{
	LrgDestructionMaterial *m = g_hash_table_lookup (self->block_material, GUINT_TO_POINTER ((guint) id));
	gpointer                known;

	if (m != NULL || lrg_substance_parts_get_generation () == 0)
		return m != NULL ? m : self->material;
	/* what the block is made of, looked up once until something is switched */
	if (self->said != lrg_substance_parts_get_generation ())
	{
		g_hash_table_remove_all (self->made);
		self->said = lrg_substance_parts_get_generation ();
	}
	if (!g_hash_table_lookup_extended (self->made, GUINT_TO_POINTER ((guint) id), NULL, &known))
	{
		known = _lrg_made_of_make_block (self->world, id, self->material);
		if (known == NULL)
			known = g_object_ref (self->material);
		g_hash_table_insert (self->made, GUINT_TO_POINTER ((guint) id), known);
	}
	return known;
}

static gboolean
is_bedrock (LrgVoxelDestructible *self,
            guint16               id)
{
	return id != 0 && g_hash_table_contains (self->bedrock, GUINT_TO_POINTER ((guint) id));
}

static gdouble
voxel_volume (LrgVoxelDestructible *self)
{
	gdouble s = lrg_voxel_world_get_voxel_size (self->world);

	return s * s * s;
}

static gdouble
health_of (LrgVoxelDestructible *self,
           guint16               id)
{
	if (id == 0 || is_bedrock (self, id))
		return 0.0;
	return MAX (lrg_destruction_material_health_for_volume (mat_of (self, id), voxel_volume (self)), 1e-9);
}

static gdouble
damage_of (LrgVoxelDestructible *self,
           gint64                key)
{
	gdouble *d = g_hash_table_lookup (self->damage, &key);

	return d != NULL ? *d : 0.0;
}

/* wear:
 * The share of its health a voxel has lost (0 for bedrock, which has
 * none to lose). */
static gdouble
wear (LrgVoxelDestructible *self,
      const gint           *v,
      guint16               id)
{
	gdouble hp = health_of (self, id);

	if (hp <= 0.0)
		return 0.0;
	return MIN (damage_of (self, vkey (v[0], v[1], v[2])) / hp, 1.0);
}

/* ==========================================================================
 * Edited chunks (0.18.1)
 *
 * The holes are edits of the LrgVoxelWorld, and a voxel world is edited
 * by more than this object (the level's own construction, a player
 * digging, another system). What a snapshot must carry is what THIS
 * object changed, so it keeps the set of chunks it has edited, through
 * every path it edits by:
 *
 *   - remove_voxel(): blasts, cracks that reach a voxel's health, the
 *     faces a structural check breaks and the islands it lets go;
 *   - settle_body(): a piece that comes to rest writes its voxels back,
 *     wherever it lies by then;
 *   - lrg_voxel_destructible_restore_voxels(): the chunks stay in the
 *     set, at their baseline, so that a snapshot says "whole again";
 *   - loading a snapshot (the set becomes the snapshot's).
 *
 * With each chunk goes its baseline: its content just before this
 * object's first edit of it, in the compact form of
 * lrg-voxel-chunk-snapshot-private.h (a few hundred bytes for a chunk of
 * a level). The baseline is what "back to baseline" means, on both
 * sides: a snapshot names a chunk that is at its baseline without its
 * content, and the receiver puts its own baseline back.
 *
 * The set is not part of the LrgSimStateful state (its layout and
 * checksum are 0.16's). A rollback keeps the set: it may then name
 * chunks the rolled-back world no longer shows edited, which costs a
 * "baseline" record each and is otherwise harmless. A state loaded into
 * an object that has edited nothing (a saved game loaded into a new
 * process) cannot say which of the world's edits were this object's:
 * @widen then makes the next snapshot adopt every chunk the world marks
 * modified, with no baseline, which is exactly what a 0.18.0 snapshot
 * carried.
 * ========================================================================== */

static void
edited_free (gpointer data)
{
	Edited *e = data;

	g_clear_pointer (&e->baseline, g_bytes_unref);
	g_clear_pointer (&e->cache_bytes, g_bytes_unref);
	g_clear_object (&e->cache_chunk);
	g_free (e);
}

/* compare_chunk_keys:
 * Orders packed chunk keys by (z, y, x), as the voxel world lists its
 * chunks. */
static gint
compare_chunk_keys (gconstpointer a,
                    gconstpointer b)
{
	gint p[3];
	gint q[3];
	gint k;

	lrg_voxel_chunk_key_unpack (*(const gint64 *) a, &p[0], &p[1], &p[2]);
	lrg_voxel_chunk_key_unpack (*(const gint64 *) b, &q[0], &q[1], &q[2]);
	for (k = 2; k >= 0; k--)
		if (p[k] != q[k])
			return p[k] < q[k] ? -1 : 1;
	return 0;
}

/* edited_keys:
 * The edited chunks' keys, sorted. */
static GArray *
edited_keys (LrgVoxelDestructible *self)
{
	GArray        *keys = g_array_sized_new (FALSE, FALSE, sizeof (gint64), g_hash_table_size (self->edited));
	GHashTableIter it;
	gpointer       k;

	g_hash_table_iter_init (&it, self->edited);
	while (g_hash_table_iter_next (&it, &k, NULL))
		g_array_append_val (keys, *(gint64 *) k);
	g_array_sort (keys, compare_chunk_keys);
	return keys;
}

/* edited_add:
 * Puts a chunk into the set with @baseline (transfer full, nullable). */
static Edited *
edited_add (LrgVoxelDestructible *self,
            gint64                key,
            GBytes               *baseline)
{
	Edited *e = g_new0 (Edited, 1);
	gint64 *k = g_new (gint64, 1);

	*k = key;
	e->baseline = baseline;
	g_hash_table_insert (self->edited, k, e);
	return e;
}

/* chunk_bytes:
 * The content of a chunk as it is now, encoded (%NULL @chunk: air). */
static GBytes *
chunk_bytes (LrgVoxelChunk *chunk)
{
	g_autofree LrgVoxelChunkContent *content = g_new (LrgVoxelChunkContent, 1);

	lrg_voxel_chunk_content_read (chunk, content);
	return lrg_voxel_chunk_content_encode (content);
}

/* edited_now:
 * The content of an edited chunk as it is now, encoded. Kept until the
 * chunk changes (its revision moves, or the world holds another chunk
 * there), so that snapshot after snapshot of a quiet world encodes
 * nothing. Returns: (transfer none). */
static GBytes *
edited_now (LrgVoxelDestructible *self,
            gint64                key,
            Edited               *e)
{
	LrgVoxelChunk *chunk;
	gint           c[3];

	lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
	chunk = lrg_voxel_world_get_chunk (self->world, c[0], c[1], c[2]);
	if (e->cache_bytes != NULL && e->cache_chunk == chunk &&
	    (chunk == NULL || e->cache_revision == lrg_voxel_chunk_get_revision (chunk)))
		return e->cache_bytes;
	g_clear_pointer (&e->cache_bytes, g_bytes_unref);
	g_set_object (&e->cache_chunk, chunk);
	e->cache_revision = chunk != NULL ? lrg_voxel_chunk_get_revision (chunk) : 0;
	e->cache_bytes = chunk_bytes (chunk);
	return e->cache_bytes;
}

/* track_chunk:
 * Called BEFORE this object edits a chunk: the first time, the chunk
 * joins the set with what it holds now as its baseline. */
static Edited *
track_chunk (LrgVoxelDestructible *self,
             gint64                key)
{
	Edited *e = g_hash_table_lookup (self->edited, &key);
	gint    c[3];

	if (e != NULL)
		return e;
	lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
	return edited_add (self, key, chunk_bytes (lrg_voxel_world_get_chunk (self->world, c[0], c[1], c[2])));
}

/* track_voxel:
 * track_chunk() for the chunk of a voxel about to be edited. A blast
 * edits thousands of voxels of a few chunks: the last chunk seen is
 * remembered, so most calls are one comparison. */
static void
track_voxel (LrgVoxelDestructible *self,
             gint                  x,
             gint                  y,
             gint                  z)
{
	gint   c[3];
	gint64 key;

	lrg_voxel_world_to_chunk (x, y, z, &c[0], &c[1], &c[2], NULL, NULL, NULL);
	key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
	if (self->edited_last_valid && self->edited_last == key)
		return;
	track_chunk (self, key);
	self->edited_last = key;
	self->edited_last_valid = TRUE;
}

/* on_settle_voxel:
 * The world's voxel-changed while a piece settles (see settle_body()).
 * The voxel has already changed, so a chunk seen for the first time gets
 * its baseline from its content of now with this one cell put back. */
static void
on_settle_voxel (LrgVoxelWorld *world,
                 gint           x,
                 gint           y,
                 gint           z,
                 guint          old_id,
                 guint          new_id,
                 gpointer       user_data)
{
	LrgVoxelDestructible            *self = user_data;
	g_autofree LrgVoxelChunkContent *content = NULL;
	gint                             c[3];
	gint                             l[3];
	gint64                           key;
	guint                            i;

	lrg_voxel_world_to_chunk (x, y, z, &c[0], &c[1], &c[2], &l[0], &l[1], &l[2]);
	key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
	if (g_hash_table_contains (self->edited, &key))
		return;
	content = g_new (LrgVoxelChunkContent, 1);
	lrg_voxel_chunk_content_read (lrg_voxel_world_get_chunk (world, c[0], c[1], c[2]), content);
	i = lrg_voxel_chunk_index ((guint) l[0], (guint) l[1], (guint) l[2]);
	content->ids[i] = (guint16) old_id;
	/* without a channel the density follows the id; a channel is not
	 * touched by an id edit */
	if (!content->has_density)
		content->density[i] = old_id != 0 ? 255 : 0;
	edited_add (self, key, lrg_voxel_chunk_content_encode (content));
}

/* settle_body:
 * A piece goes back into the world as voxels. Where it writes depends on
 * where it came to rest, so the chunks are learnt from the world's
 * voxel-changed signal, which is only emitted (and only costs) while a
 * handler is connected. */
static void
settle_body (LrgVoxelDestructible *self,
             LrgVoxelBody         *body)
{
	gulong handler = g_signal_connect (self->world, "voxel-changed", G_CALLBACK (on_settle_voxel), self);

	lrg_voxel_body_settle_into_world (body, self->world);
	g_signal_handler_disconnect (self->world, handler);
}

/* apply_bytes:
 * Puts encoded content (our own: a baseline) into a chunk. */
static guint
apply_bytes (LrgVoxelDestructible *self,
             gint64                key,
             GBytes               *bytes)
{
	g_autofree LrgVoxelChunkContent *content = g_new (LrgVoxelChunkContent, 1);
	gsize                            size = 0;
	const guint8                    *data = g_bytes_get_data (bytes, &size);
	gint                             c[3];

	/* ids are not checked against the registry: these bytes were made
	 * here, from this world */
	if (!lrg_voxel_chunk_content_decode (data, size, LRG_VOXEL_MAX_ID + 1, content))
		return 0;
	lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
	return lrg_voxel_chunk_content_apply (self->world, c[0], c[1], c[2], content);
}

/* remove_voxel:
 * A voxel goes to air (density too); its damage entry goes with it. */
static void
remove_voxel (LrgVoxelDestructible *self,
              gint                  x,
              gint                  y,
              gint                  z)
{
	gint64 k = vkey (x, y, z);

	track_voxel (self, x, y, z);
	lrg_voxel_world_set_voxel (self->world, x, y, z, 0);
	lrg_voxel_world_set_density (self->world, x, y, z, 0);
	g_hash_table_remove (self->damage, &k);
}

/* hurt:
 * Adds damage to a voxel; removes it at its health. */
static gboolean
hurt (LrgVoxelDestructible *self,
      gint                  x,
      gint                  y,
      gint                  z,
      gdouble               amount)
{
	guint16  id = lrg_voxel_world_get_voxel (self->world, x, y, z);
	gdouble  hp = health_of (self, id);
	gint64   k;
	gdouble *d;

	if (id == 0 || hp <= 0.0 || !(amount > 0.0))
		return FALSE;
	k = vkey (x, y, z);
	d = g_hash_table_lookup (self->damage, &k);
	if (d == NULL)
	{
		gint64 *kk = g_new (gint64, 1);

		*kk = k;
		d = g_new0 (gdouble, 1);
		g_hash_table_insert (self->damage, kk, d);
	}
	*d += amount;
	self->state = LRG_DESTRUCTIBLE_STATE_DAMAGED;
	if (*d >= hp)
	{
		remove_voxel (self, x, y, z);
		return TRUE;
	}
	return FALSE;
}

static void
queue_check (LrgVoxelDestructible *self,
             const gint           *min,
             const gint           *max,
             const LrgDamageEvent *event)
{
	Check c;

	if (!self->structural)
		return;
	memcpy (c.min, min, sizeof (c.min));
	memcpy (c.max, max, sizeof (c.max));
	c.event = event != NULL ? lrg_damage_event_copy (event) : NULL;
	g_array_append_val (self->checks, c);
}

static void
check_clear (gpointer data)
{
	Check *c = data;

	g_clear_pointer (&c->event, lrg_damage_event_free);
}

/* ==========================================================================
 * Debris
 * ========================================================================== */

static void
debris_release (LrgVoxelDestructible *self,
                Debris               *d)
{
	if (d->body != NULL)
		lrg_voxel_body_remove_from_dynamics (d->body);
	g_clear_object (&d->body);
	g_clear_pointer (&d->models, g_ptr_array_unref);
}

static void
clear_debris (LrgVoxelDestructible *self)
{
	guint i;

	for (i = 0; i < self->debris->len; i++)
		debris_release (self, &g_array_index (self->debris, Debris, i));
	g_array_set_size (self->debris, 0);
}

/* spawn_body:
 * Voxels already taken out of the world (in @volume at @origin) become a
 * falling piece with the push of @event. */
static void
spawn_body (LrgVoxelDestructible *self,
            LrgVoxelVolume       *volume,
            const gint           *origin,
            gdouble               density,
            const LrgDamageEvent *event)
{
	Debris  d;
	gfloat  vs = lrg_voxel_world_get_voxel_size (self->world);
	gfloat  mass_per_voxel = (gfloat) MAX (density * voxel_volume (self), 1e-3);

	memset (&d, 0, sizeof d);
	d.body = lrg_voxel_body_new (volume, origin, vs);
	memcpy (d.origin, origin, sizeof (d.origin));
	if (d.body == NULL || self->dynamics == NULL ||
	    !lrg_voxel_body_add_to_dynamics (d.body, self->dynamics, mass_per_voxel, NULL))
	{
		/* nowhere to fall: they are gone */
		g_clear_object (&d.body);
		return;
	}
	if (event != NULL)
	{
		gfloat  p[3];
		gdouble at[3];
		gdouble imp[3];
		gfloat  v[3];
		gdouble m = mass_per_voxel * (gdouble) lrg_voxel_body_get_voxel_count (d.body);

		lrg_voxel_body_get_pose (d.body, p, NULL);
		at[0] = p[0];
		at[1] = p[1];
		at[2] = p[2];
		lrg_damage_event_impulse_at (event, at, imp);
		v[0] = (gfloat) (imp[0] / m);
		v[1] = (gfloat) (imp[1] / m);
		v[2] = (gfloat) (imp[2] / m);
		lrg_dynamics_world_set_linear_velocity (self->dynamics, lrg_voxel_body_get_body_id (d.body), v, NULL);

		/* spin: the blast pushes the piece's near side harder than its
		 * middle; that difference, at the near point's lever, turns it
		 * (a tower whose foot is blown out tips away from the blast).
		 * The piece is taken as a solid box for its inertia. */
		{
			guint   sx;
			guint   sy;
			guint   sz;
			gdouble lo[3];
			gdouble hi[3];
			gdouble near[3];
			gdouble jn[3];
			gdouble r[3];
			gdouble dj[3];
			gdouble ext;
			gdouble inertia;
			gfloat  w[3];
			gint    a;

			lrg_voxel_volume_get_size (volume, &sx, &sy, &sz);
			lo[0] = origin[0] * (gdouble) vs;
			lo[1] = origin[1] * (gdouble) vs;
			lo[2] = origin[2] * (gdouble) vs;
			hi[0] = lo[0] + sx * (gdouble) vs;
			hi[1] = lo[1] + sy * (gdouble) vs;
			hi[2] = lo[2] + sz * (gdouble) vs;
			for (a = 0; a < 3; a++)
			{
				near[a] = CLAMP (event->position[a], lo[a], hi[a]);
				r[a] = near[a] - at[a];
			}
			lrg_damage_event_impulse_at (event, near, jn);
			for (a = 0; a < 3; a++)
				dj[a] = jn[a] - imp[a];
			ext = MAX (MAX (hi[0] - lo[0], hi[1] - lo[1]), hi[2] - lo[2]);
			inertia = MAX (m * ext * ext / 12.0, 1e-9);
			w[0] = (gfloat) ((r[1] * dj[2] - r[2] * dj[1]) / inertia);
			w[1] = (gfloat) ((r[2] * dj[0] - r[0] * dj[2]) / inertia);
			w[2] = (gfloat) ((r[0] * dj[1] - r[1] * dj[0]) / inertia);
			lrg_dynamics_world_set_angular_velocity (self->dynamics, lrg_voxel_body_get_body_id (d.body), w, NULL);
		}
	}
	g_array_append_val (self->debris, d);
	while (self->debris->len > self->max_debris && self->debris->len > 0)
	{
		/* over budget: the oldest piece settles where it is */
		Debris *old = &g_array_index (self->debris, Debris, 0);

		lrg_voxel_body_remove_from_dynamics (old->body);
		settle_body (self, old->body);
		debris_release (self, old);
		g_array_remove_index (self->debris, 0);
	}
}

/* ==========================================================================
 * Structure
 * ========================================================================== */

/* analyse:
 * One structural check of a box (see the file comment). */
static void
analyse (LrgVoxelDestructible *self,
         const Check          *c)
{
	g_autoptr(LrgStressSolver) solver = lrg_stress_solver_new ();
	g_autofree guint          *node_of = NULL;
	g_autofree guint16        *brick_id = NULL;
	g_autofree guint          *brick_count = NULL;
	g_autofree gint           *top = NULL;
	gint                       bs = (gint) MAX (self->brick_size, 1u);
	gint                       lo[3];
	gint                       nb[3];
	gint                       a;
	gint                       bx;
	gint                       by;
	gint                       bz;
	gdouble                    vs = lrg_voxel_world_get_voxel_size (self->world);
	gdouble                    gravity[3] = { 0.0, -9.81, 0.0 };
	g_autoptr(GArray)          broken = g_array_new (FALSE, FALSE, sizeof (guint));
	guint                      round;
	guint                      nodes;

	/* the box, grown by the margin, capped round its centre */
	for (a = 0; a < 3; a++)
	{
		/* 64-bit: a box near the integer limits must not wrap */
		gint64 lo_a = (gint64) MIN (c->min[a], c->max[a]) - (gint64) self->margin;
		gint64 hi_a = (gint64) MAX (c->min[a], c->max[a]) + (gint64) self->margin;
		gint64 span = hi_a - lo_a + 1;
		gint64 cap = (gint64) self->max_bricks * bs;

		if (span > cap)
		{
			gint64 mid = (lo_a + hi_a) / 2;

			lo_a = mid - cap / 2;
			span = cap;
		}
		span = MAX (span, (gint64) 1);
		lo_a = CLAMP (lo_a, (gint64) G_MININT / 2, (gint64) G_MAXINT / 2);
		nb[a] = (gint) ((span + bs - 1) / bs);
		lo[a] = (gint) lo_a;
	}
	/* columns: per (x, z) of the box, the highest y the solid reaches
	 * unbroken from the box's bottom, where it must stand on the floor or
	 * on more solid below the box (G_MININT: no such column) */
	top = g_new (gint, (gsize) nb[0] * bs * nb[2] * bs);
	for (bz = 0; bz < nb[2] * bs; bz++)
		for (bx = 0; bx < nb[0] * bs; bx++)
		{
			gint wx = lo[0] + bx;
			gint wz = lo[2] + bz;
			/* a box reaching below the floor starts at the floor */
			gint wy = (self->floor_y > lo[1] && self->floor_y < lo[1] + nb[1] * bs) ? self->floor_y : lo[1];
			gint t = G_MININT;

			if (lrg_voxel_world_get_voxel (self->world, wx, wy, wz) != 0 &&
			    (wy <= self->floor_y || lrg_voxel_world_get_voxel (self->world, wx, wy - 1, wz) != 0))
			{
				while (wy < lo[1] + nb[1] * bs && lrg_voxel_world_get_voxel (self->world, wx, wy, wz) != 0)
					wy++;
				t = wy - 1;
			}
			top[(gsize) bz * nb[0] * bs + bx] = t;
		}
	node_of = g_new (guint, (gsize) nb[0] * nb[1] * nb[2]);
	brick_id = g_new0 (guint16, (gsize) nb[0] * nb[1] * nb[2]);
	brick_count = g_new0 (guint, (gsize) nb[0] * nb[1] * nb[2]);
	lrg_stress_solver_set_gravity (solver, gravity);
	g_object_set (solver, "strength-scale", self->strength_scale, "max-breaks", 32u, NULL);

#define BI(x, y, z) (((gsize) (z) * nb[1] + (gsize) (y)) * nb[0] + (gsize) (x))

	/* nodes */
	for (bz = 0; bz < nb[2]; bz++)
		for (by = 0; by < nb[1]; by++)
			for (bx = 0; bx < nb[0]; bx++)
			{
				gint     x;
				gint     y;
				gint     z;
				guint    count = 0;
				gdouble  mass = 0.0;
				gboolean anchored = FALSE;
				guint16  first = 0;
				gdouble  pos[3] = { 0.0, 0.0, 0.0 };
				gdouble  msum = 0.0;

				node_of[BI (bx, by, bz)] = G_MAXUINT;
				for (z = 0; z < bs; z++)
					for (y = 0; y < bs; y++)
						for (x = 0; x < bs; x++)
						{
							gint    wx = lo[0] + bx * bs + x;
							gint    wy = lo[1] + by * bs + y;
							gint    wz = lo[2] + bz * bs + z;
							guint16 id = lrg_voxel_world_get_voxel (self->world, wx, wy, wz);

							if (id == 0)
								continue;
							count++;
							if (first == 0)
								first = id;
							{
								gdouble m = lrg_destruction_material_get_density (mat_of (self, id)) * vs * vs * vs;

								/* the node sits at its voxels' mass centre, so
								 * levers are true to the shape, not the grid */
								mass += m;
								msum += m;
								pos[0] += m * (wx + 0.5) * vs;
								pos[1] += m * (wy + 0.5) * vs;
								pos[2] += m * (wz + 0.5) * vs;
							}
							/* bedrock, the floor, and what stands on an unbroken
							 * column hold (in compression), except the columns
							 * over the edit above its lowest voxel: those the
							 * graph judges (a tower with most of its foot gone) */
							if (is_bedrock (self, id) || wy <= self->floor_y ||
							    (wy <= top[(gsize) (bz * bs + z) * nb[0] * bs + (bx * bs + x)] &&
							     (wy < c->min[1] || wx < c->min[0] - 1 || wx > c->max[0] + 1 || wz < c->min[2] - 1 ||
							      wz > c->max[2] + 1)))
								anchored = TRUE;
							/* the structure goes on outside the box: held */
							if ((bx == 0 && x == 0 && lrg_voxel_world_get_voxel (self->world, wx - 1, wy, wz) != 0) ||
							    (bx == nb[0] - 1 && x == bs - 1 &&
							     lrg_voxel_world_get_voxel (self->world, wx + 1, wy, wz) != 0) ||
							    (by == 0 && y == 0 && lrg_voxel_world_get_voxel (self->world, wx, wy - 1, wz) != 0) ||
							    (by == nb[1] - 1 && y == bs - 1 &&
							     lrg_voxel_world_get_voxel (self->world, wx, wy + 1, wz) != 0) ||
							    (bz == 0 && z == 0 && lrg_voxel_world_get_voxel (self->world, wx, wy, wz - 1) != 0) ||
							    (bz == nb[2] - 1 && z == bs - 1 &&
							     lrg_voxel_world_get_voxel (self->world, wx, wy, wz + 1) != 0))
								anchored = TRUE;
						}
				if (count == 0)
					continue;
				pos[0] /= MAX (msum, 1e-12);
				pos[1] /= MAX (msum, 1e-12);
				pos[2] /= MAX (msum, 1e-12);
				brick_id[BI (bx, by, bz)] = first;
				brick_count[BI (bx, by, bz)] = count;
				node_of[BI (bx, by, bz)] = lrg_stress_solver_add_node (solver, pos, MAX (mass, 1e-6),
				                                                       MAX (mass, 1e-6) * (bs * vs) * (bs * vs) / 6.0,
				                                                       anchored);
			}
	nodes = lrg_stress_solver_get_node_count (solver);
	if (nodes == 0)
		return;
	/* conjugate gradients need about as many iterations as the graph is
	 * long; they stop early once converged */
	g_object_set (solver, "iterations", (guint) CLAMP (2 * nodes, 64u, 4000u), NULL);

	/* bonds: +x, +y, +z neighbours over the voxel pairs across the face */
	for (bz = 0; bz < nb[2]; bz++)
		for (by = 0; by < nb[1]; by++)
			for (bx = 0; bx < nb[0]; bx++)
			{
				gint ax;

				if (node_of[BI (bx, by, bz)] == G_MAXUINT)
					continue;
				for (ax = 0; ax < 3; ax++)
				{
					gint                    n[3] = { bx, by, bz };
					gint                    u;
					gint                    v;
					guint                   pairs = 0;
					gdouble                 sound = 0.0;
					gdouble                 cen[3] = { 0.0, 0.0, 0.0 };
					gdouble                 nrm[3] = { 0.0, 0.0, 0.0 };
					LrgDestructionMaterial *ma;
					LrgDestructionMaterial *mb;
					gdouble                 scale;

					n[ax]++;
					if (n[ax] >= nb[ax] || node_of[BI (n[0], n[1], n[2])] == G_MAXUINT)
						continue;
					for (u = 0; u < bs; u++)
						for (v = 0; v < bs; v++)
						{
							gint    p[3];
							gint    q[3];
							guint16 ia;
							guint16 ib;
							gint    k0 = (ax + 1) % 3;
							gint    k1 = (ax + 2) % 3;

							p[ax] = lo[ax] + (n[ax] * bs) - 1;
							q[ax] = p[ax] + 1;
							p[k0] = q[k0] = lo[k0] + (k0 == 0 ? bx : (k0 == 1 ? by : bz)) * bs + u;
							p[k1] = q[k1] = lo[k1] + (k1 == 0 ? bx : (k1 == 1 ? by : bz)) * bs + v;
							ia = lrg_voxel_world_get_voxel (self->world, p[0], p[1], p[2]);
							ib = lrg_voxel_world_get_voxel (self->world, q[0], q[1], q[2]);
							if (ia == 0 || ib == 0)
								continue;
							pairs++;
							/* the bond sits at the middle of the faces it
							 * carries */
							cen[ax] += q[ax] * vs;
							cen[k0] += (p[k0] + 0.5) * vs;
							cen[k1] += (p[k1] + 0.5) * vs;
							/* damage weakens the face */
							sound += 0.5 * (2.0 - wear (self, p, ia) - wear (self, q, ib));
						}
					if (pairs == 0)
						continue;
					cen[0] /= pairs;
					cen[1] /= pairs;
					cen[2] /= pairs;
					nrm[ax] = 1.0;
					ma = mat_of (self, brick_id[BI (bx, by, bz)]);
					mb = mat_of (self, brick_id[BI (n[0], n[1], n[2])]);
					scale = MAX (sound / pairs, 0.05);
					lrg_stress_solver_add_bond (solver, node_of[BI (bx, by, bz)], node_of[BI (n[0], n[1], n[2])], cen, nrm,
					                            pairs * vs * vs,
					                            scale * MIN (lrg_destruction_material_get_tensile_strength (ma),
					                                         lrg_destruction_material_get_tensile_strength (mb)),
					                            scale * MIN (lrg_destruction_material_get_compressive_strength (ma),
					                                         lrg_destruction_material_get_compressive_strength (mb)),
					                            scale * MIN (lrg_destruction_material_get_shear_strength (ma),
					                                         lrg_destruction_material_get_shear_strength (mb)));
				}
			}

	/* solve, break, until nothing more breaks (a few rounds) */
	for (round = 0; round < 8; round++)
	{
		lrg_stress_solver_solve (solver);
		g_array_set_size (broken, 0);
		if (lrg_stress_solver_break_overloaded (solver, broken) == 0)
			break;
		/* the broken faces show as cracks on both sides */
		{
			guint i;

			for (i = 0; i < broken->len; i++)
			{
				guint   bond = g_array_index (broken, guint, i);
				gdouble cn[3];
				gdouble nn[3];
				gint    cx;
				gint    cy;
				gint    cz;

				if (!lrg_stress_solver_get_bond_frame (solver, bond, cn, nn, NULL))
					continue;
				/* the voxels either side of the face's middle */
				cx = (gint) floor (cn[0] / vs - (nn[0] > 0.5 ? 0.5 : 0.0));
				cy = (gint) floor (cn[1] / vs - (nn[1] > 0.5 ? 0.5 : 0.0));
				cz = (gint) floor (cn[2] / vs - (nn[2] > 0.5 ? 0.5 : 0.0));
				hurt (self, cx, cy, cz, 0.5 * health_of (self, lrg_voxel_world_get_voxel (self->world, cx, cy, cz)));
				cx += nn[0] > 0.5 ? 1 : 0;
				cy += nn[1] > 0.5 ? 1 : 0;
				cz += nn[2] > 0.5 ? 1 : 0;
				hurt (self, cx, cy, cz, 0.5 * health_of (self, lrg_voxel_world_get_voxel (self->world, cx, cy, cz)));
			}
		}
	}
	lrg_stress_solver_update_islands (solver);

	/* islands without an anchor come loose, one body each */
	{
		g_autofree guint *island_of = g_new (guint, nodes);
		g_autoptr(GHashTable) done = g_hash_table_new (g_direct_hash, g_direct_equal);
		guint  i;

		for (i = 0; i < nodes; i++)
			island_of[i] = lrg_stress_solver_get_island (solver, i);
		for (i = 0; i < nodes; i++)
		{
			guint                     island = island_of[i];
			gint                      mn[3] = { G_MAXINT, G_MAXINT, G_MAXINT };
			gint                      mx[3] = { G_MININT, G_MININT, G_MININT };
			guint                     count = 0;
			gdouble                   density = 0.0;
			g_autoptr(LrgVoxelVolume) volume = NULL;
			guint                     j;

			if (g_hash_table_contains (done, GUINT_TO_POINTER (island + 1)) ||
			    lrg_stress_solver_is_island_supported (solver, island))
				continue;
			g_hash_table_add (done, GUINT_TO_POINTER (island + 1));
			/* the island's voxels: its bricks' solid cells */
			for (bz = 0; bz < nb[2]; bz++)
				for (by = 0; by < nb[1]; by++)
					for (bx = 0; bx < nb[0]; bx++)
					{
						guint nd = node_of[BI (bx, by, bz)];

						if (nd == G_MAXUINT || island_of[nd] != island)
							continue;
						for (j = 0; j < 3; j++)
						{
							gint b = j == 0 ? bx : (j == 1 ? by : bz);

							mn[j] = MIN (mn[j], lo[j] + b * bs);
							mx[j] = MAX (mx[j], lo[j] + b * bs + bs - 1);
						}
						count += brick_count[BI (bx, by, bz)];
						density += lrg_destruction_material_get_density (mat_of (self, brick_id[BI (bx, by, bz)])) *
						           brick_count[BI (bx, by, bz)];
					}
			if (count == 0)
				continue;
			density /= count;
			volume = lrg_voxel_volume_new ((guint) (mx[0] - mn[0] + 1), (guint) (mx[1] - mn[1] + 1),
			                               (guint) (mx[2] - mn[2] + 1));
			for (bz = 0; bz < nb[2]; bz++)
				for (by = 0; by < nb[1]; by++)
					for (bx = 0; bx < nb[0]; bx++)
					{
						guint nd = node_of[BI (bx, by, bz)];
						gint  x;
						gint  y;
						gint  z;

						if (nd == G_MAXUINT || island_of[nd] != island)
							continue;
						for (z = 0; z < bs; z++)
							for (y = 0; y < bs; y++)
								for (x = 0; x < bs; x++)
								{
									gint    wx = lo[0] + bx * bs + x;
									gint    wy = lo[1] + by * bs + y;
									gint    wz = lo[2] + bz * bs + z;
									guint16 id = lrg_voxel_world_get_voxel (self->world, wx, wy, wz);

									if (id == 0)
										continue;
									lrg_voxel_volume_set (volume, wx - mn[0], wy - mn[1], wz - mn[2], id);
									remove_voxel (self, wx, wy, wz);
								}
					}
			self->fallen += count;
			/* max-debris 0: no pieces at all, everything loose is dust */
			if (count >= self->min_debris && self->max_debris > 0)
				spawn_body (self, volume, mn, density, c->event);
		}
	}
#undef BI
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_destructible_dispose (GObject *object)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (object);

	if (self->debris != NULL)
		clear_debris (self);
	g_clear_object (&self->dynamics);
	g_clear_object (&self->shader);
	g_clear_object (&self->world);
	G_OBJECT_CLASS (lrg_voxel_destructible_parent_class)->dispose (object);
}

static void
lrg_voxel_destructible_finalize (GObject *object)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (object);

	g_clear_pointer (&self->debris, g_array_unref);
	g_clear_pointer (&self->checks, g_array_unref);
	g_clear_pointer (&self->damage, g_hash_table_unref);
	g_clear_pointer (&self->edited, g_hash_table_unref);
	g_clear_pointer (&self->bedrock, g_hash_table_unref);
	g_clear_pointer (&self->block_material, g_hash_table_unref);
	g_clear_pointer (&self->made, g_hash_table_unref);
	g_clear_object (&self->material);
	g_free (self->id);
	G_OBJECT_CLASS (lrg_voxel_destructible_parent_class)->finalize (object);
}

static void
lrg_voxel_destructible_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (object);

	switch (prop_id)
	{
	case PROP_RAYS:
		g_value_set_uint (value, self->rays);
		break;
	case PROP_STRUCTURAL:
		g_value_set_boolean (value, self->structural);
		break;
	case PROP_BRICK_SIZE:
		g_value_set_uint (value, self->brick_size);
		break;
	case PROP_MARGIN:
		g_value_set_uint (value, self->margin);
		break;
	case PROP_MAX_BRICKS:
		g_value_set_uint (value, self->max_bricks);
		break;
	case PROP_STRENGTH_SCALE:
		g_value_set_double (value, self->strength_scale);
		break;
	case PROP_MIN_DEBRIS:
		g_value_set_uint (value, self->min_debris);
		break;
	case PROP_MAX_DEBRIS:
		g_value_set_uint (value, self->max_debris);
		break;
	case PROP_DEBRIS_LIFETIME:
		g_value_set_double (value, self->debris_lifetime);
		break;
	case PROP_SETTLE_TIME:
		g_value_set_double (value, self->settle_time);
		break;
	case PROP_FLOOR_Y:
		g_value_set_int (value, self->floor_y);
		break;
	case PROP_EXACT_SNAPSHOTS:
		g_value_set_boolean (value, self->exact_snapshots);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_voxel_destructible_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (object);

	switch (prop_id)
	{
	case PROP_RAYS:
		self->rays = g_value_get_uint (value);
		break;
	case PROP_STRUCTURAL:
		self->structural = g_value_get_boolean (value);
		break;
	case PROP_BRICK_SIZE:
		self->brick_size = g_value_get_uint (value);
		break;
	case PROP_MARGIN:
		self->margin = g_value_get_uint (value);
		break;
	case PROP_MAX_BRICKS:
		self->max_bricks = g_value_get_uint (value);
		break;
	case PROP_STRENGTH_SCALE:
		self->strength_scale = g_value_get_double (value);
		break;
	case PROP_MIN_DEBRIS:
		self->min_debris = g_value_get_uint (value);
		break;
	case PROP_MAX_DEBRIS:
		self->max_debris = g_value_get_uint (value);
		break;
	case PROP_DEBRIS_LIFETIME:
		self->debris_lifetime = g_value_get_double (value);
		break;
	case PROP_SETTLE_TIME:
		self->settle_time = g_value_get_double (value);
		break;
	case PROP_FLOOR_Y:
		self->floor_y = g_value_get_int (value);
		break;
	case PROP_EXACT_SNAPSHOTS:
		self->exact_snapshots = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_voxel_destructible_class_init (LrgVoxelDestructibleClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_voxel_destructible_dispose;
	object_class->finalize = lrg_voxel_destructible_finalize;
	object_class->get_property = lrg_voxel_destructible_get_property;
	object_class->set_property = lrg_voxel_destructible_set_property;

	/**
	 * LrgVoxelDestructible:rays:
	 *
	 * Blast rays per event (0: enough to cross every voxel on the reach
	 * sphere twice, 64 to 16384).
	 *
	 * Since: 0.16
	 */
	properties[PROP_RAYS] = g_param_spec_uint ("rays", NULL, NULL, 0, 65536, 0, rw);
	/**
	 * LrgVoxelDestructible:structural:
	 *
	 * Whether edits are followed by a structural check (off: only
	 * floating voxels never fall).
	 *
	 * Since: 0.16
	 */
	properties[PROP_STRUCTURAL] = g_param_spec_boolean ("structural", NULL, NULL, TRUE, rw);
	/**
	 * LrgVoxelDestructible:brick-size:
	 *
	 * Voxels along a brick's edge in the stress graph.
	 *
	 * Since: 0.16
	 */
	properties[PROP_BRICK_SIZE] = g_param_spec_uint ("brick-size", NULL, NULL, 1, 32, 4, rw);
	/**
	 * LrgVoxelDestructible:margin:
	 *
	 * Voxels added round an edit's box for the structural check.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MARGIN] = g_param_spec_uint ("margin", NULL, NULL, 0, 1024, 16, rw);
	/**
	 * LrgVoxelDestructible:max-bricks:
	 *
	 * The most bricks a side of a structural check (its cost).
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_BRICKS] = g_param_spec_uint ("max-bricks", NULL, NULL, 1, 256, 24, rw);
	/**
	 * LrgVoxelDestructible:strength-scale:
	 *
	 * Multiplies every bond limit (below 1 collapses sooner).
	 *
	 * Since: 0.16
	 */
	properties[PROP_STRENGTH_SCALE] = g_param_spec_double ("strength-scale", NULL, NULL, 1e-12, 1e12, 1.0, rw);
	/**
	 * LrgVoxelDestructible:min-debris:
	 *
	 * Loose pieces with fewer voxels turn to dust.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MIN_DEBRIS] = g_param_spec_uint ("min-debris", NULL, NULL, 1, G_MAXUINT, 8, rw);
	/**
	 * LrgVoxelDestructible:max-debris:
	 *
	 * The most pieces in flight; the oldest settles where it is.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_DEBRIS] = g_param_spec_uint ("max-debris", NULL, NULL, 0, 10000, 32, rw);
	/**
	 * LrgVoxelDestructible:debris-lifetime:
	 *
	 * Seconds a piece may fly before it settles where it is (0: no
	 * limit).
	 *
	 * Since: 0.16
	 */
	properties[PROP_DEBRIS_LIFETIME] = g_param_spec_double ("debris-lifetime", NULL, NULL, 0.0, 1e6, 30.0, rw);
	/**
	 * LrgVoxelDestructible:settle-time:
	 *
	 * Seconds at rest before a piece goes back into the world.
	 *
	 * Since: 0.16
	 */
	properties[PROP_SETTLE_TIME] = g_param_spec_double ("settle-time", NULL, NULL, 0.0, 1e6, 1.0, rw);
	/**
	 * LrgVoxelDestructible:floor-y:
	 *
	 * Voxels at or below this height hold what rests on them: the floor
	 * of the world (0 for a world that starts at y = 0; G_MININT for a
	 * world of floating islands).
	 *
	 * Since: 0.16
	 */
	properties[PROP_FLOOR_Y] = g_param_spec_int ("floor-y", NULL, NULL, G_MININT, G_MAXINT, 0, rw);
	/**
	 * LrgVoxelDestructible:exact-snapshots:
	 *
	 * What lrg_destructible_save_snapshot() writes about the solver.
	 *
	 * %FALSE (the default): exactly what 0.24.1 wrote. Version 2 with
	 * nothing in flight; version 3 with a piece in flight in a dynamics
	 * world that holds anything else, listing the chunk bodies of
	 * immediate-mode colliders only. Saving touches no collider.
	 *
	 * %TRUE: a late joiner equals this side also when it joins at rest,
	 * and also when both ends' #LrgVoxelCollider are in the default
	 * mode. The block then carries the solver order whenever the
	 * dynamics world holds anything besides this object's pieces
	 * (version 3 with no pose when nothing is in flight); with a
	 * collider in the default mode over the same voxel world it is
	 * version 4, which lists that collider's chunk bodies, and saving
	 * rebuilds what that collider has waiting and makes it keep
	 * unchanged bodies from then on. Clients older than 0.24.1 refuse
	 * version 3, clients older than 0.25.1 refuse version 4: set it
	 * when every client can read what it writes.
	 *
	 * Loading does not depend on it: every version is read whatever
	 * the receiver's own setting. Not part of the state.
	 *
	 * Since: 0.25
	 */
	properties[PROP_EXACT_SNAPSHOTS] = g_param_spec_boolean ("exact-snapshots", NULL, NULL, FALSE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_voxel_destructible_init (LrgVoxelDestructible *self)
{
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	self->block_material = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_object_unref);
	self->made = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_object_unref);
	self->bedrock = g_hash_table_new (g_direct_hash, g_direct_equal);
	self->damage = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
	self->edited = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, edited_free);
	self->checks = g_array_new (FALSE, FALSE, sizeof (Check));
	g_array_set_clear_func (self->checks, check_clear);
	self->debris = g_array_new (FALSE, FALSE, sizeof (Debris));
	self->structural = TRUE;
	self->brick_size = 4;
	self->margin = 16;
	self->max_bricks = 24;
	self->strength_scale = 1.0;
	self->min_debris = 8;
	self->max_debris = 32;
	self->debris_lifetime = 30.0;
	self->settle_time = 1.0;
}

LrgVoxelDestructible *
lrg_voxel_destructible_new (const gchar            *id,
                            LrgVoxelWorld          *world,
                            LrgDestructionMaterial *material)
{
	LrgVoxelDestructible *self;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);
	g_return_val_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_DESTRUCTIBLE, NULL);
	self->id = g_strdup (id);
	self->world = g_object_ref (world);
	self->material = material != NULL ? g_object_ref (material) : lrg_destruction_material_new_preset ("stone", NULL);
	return self;
}

LrgVoxelWorld *
lrg_voxel_destructible_get_world (LrgVoxelDestructible *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), NULL);
	return self->world;
}

void
lrg_voxel_destructible_set_block_material (LrgVoxelDestructible   *self,
                                           guint16                 block,
                                           LrgDestructionMaterial *material)
{
	g_return_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self));
	g_return_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material));
	if (block == 0)
		return;
	if (material == NULL)
		g_hash_table_remove (self->block_material, GUINT_TO_POINTER ((guint) block));
	else
		g_hash_table_replace (self->block_material, GUINT_TO_POINTER ((guint) block), g_object_ref (material));
}

LrgDestructionMaterial *
lrg_voxel_destructible_get_block_material (LrgVoxelDestructible *self,
                                           guint16               block)
{
	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), NULL);
	return mat_of (self, block);
}

void
lrg_voxel_destructible_set_block_indestructible (LrgVoxelDestructible *self,
                                                 guint16               block,
                                                 gboolean              indestructible)
{
	g_return_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self));
	if (block == 0)
		return;
	if (indestructible)
		g_hash_table_add (self->bedrock, GUINT_TO_POINTER ((guint) block));
	else
		g_hash_table_remove (self->bedrock, GUINT_TO_POINTER ((guint) block));
}

gdouble
lrg_voxel_destructible_get_health (LrgVoxelDestructible *self,
                                   gint                  x,
                                   gint                  y,
                                   gint                  z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), 0.0);
	return health_of (self, lrg_voxel_world_get_voxel (self->world, x, y, z));
}

gdouble
lrg_voxel_destructible_get_damage (LrgVoxelDestructible *self,
                                   gint                  x,
                                   gint                  y,
                                   gint                  z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), 0.0);
	return damage_of (self, vkey (x, y, z));
}

guint
lrg_voxel_destructible_get_crack_stage (LrgVoxelDestructible *self,
                                        gint                  x,
                                        gint                  y,
                                        gint                  z)
{
	gdouble hp;
	gdouble d;

	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), 0);
	hp = health_of (self, lrg_voxel_world_get_voxel (self->world, x, y, z));
	d = damage_of (self, vkey (x, y, z));
	if (hp <= 0.0 || d <= 0.0)
		return 0;
	return (guint) CLAMP (floor (4.0 * d / hp), 0.0, 3.0);
}

guint
lrg_voxel_destructible_get_damaged_count (LrgVoxelDestructible *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), 0);
	return g_hash_table_size (self->damage);
}

gboolean
lrg_voxel_destructible_damage_voxel (LrgVoxelDestructible *self,
                                     gint                  x,
                                     gint                  y,
                                     gint                  z,
                                     gdouble               amount)
{
	gint lo[3] = { x, y, z };

	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), FALSE);
	if (!isfinite (amount) || !hurt (self, x, y, z, amount))
		return FALSE;
	queue_check (self, lo, lo, NULL);
	return TRUE;
}

void
lrg_voxel_destructible_check_structure (LrgVoxelDestructible *self,
                                        const gint           *min,
                                        const gint           *max)
{
	g_return_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self));
	g_return_if_fail (min != NULL && max != NULL);
	g_return_if_fail (min[0] <= max[0] && min[1] <= max[1] && min[2] <= max[2]);
	queue_check (self, min, max, NULL);
}

guint
lrg_voxel_destructible_get_body_count (LrgVoxelDestructible *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), 0);
	return self->debris->len;
}

LrgVoxelBody *
lrg_voxel_destructible_get_body (LrgVoxelDestructible *self,
                                 guint                 index)
{
	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), NULL);
	if (index >= self->debris->len)
		return NULL;
	return g_array_index (self->debris, Debris, index).body;
}

guint
lrg_voxel_destructible_get_fallen_count (LrgVoxelDestructible *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), 0);
	return self->fallen;
}

void
lrg_voxel_destructible_set_debris_shader (LrgVoxelDestructible *self,
                                          GrlShader            *shader)
{
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self));
	g_return_if_fail (shader == NULL || GRL_IS_SHADER (shader));
	g_set_object (&self->shader, shader);
	/* models pick the shader up when they are rebuilt */
	for (i = 0; i < self->debris->len; i++)
		g_clear_pointer (&g_array_index (self->debris, Debris, i).models, g_ptr_array_unref);
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

void
lrg_voxel_destructible_draw_debris (LrgVoxelDestructible *self,
                                    LrgVoxelMesher       *mesher)
{
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self));
	g_return_if_fail (LRG_IS_VOXEL_MESHER (mesher));
	if (!IsWindowReady ())
		return;
	for (i = 0; i < self->debris->len; i++)
	{
		Debris *d = &g_array_index (self->debris, Debris, i);
		gfloat  m[16];
		guint   k;

		if (d->models == NULL)
		{
			g_autoptr(LrgVoxelMeshData) mesh = lrg_voxel_mesh_data_new ();
			g_autoptr(GPtrArray)        parts = NULL;

			lrg_voxel_body_mesh (d->body, mesher, mesh, mesh);
			parts = lrg_voxel_mesh_data_split (mesh, 65535);
			d->models = g_ptr_array_new_with_free_func (g_object_unref);
			for (k = 0; parts != NULL && k < parts->len; k++)
			{
				g_autoptr(GrlMesh) gm = lrg_voxel_mesh_data_create_grl_mesh (g_ptr_array_index (parts, k));
				GrlModel          *model;
				Model             *mh;

				if (gm == NULL)
					continue;
				model = grl_model_new_from_mesh (gm);
				mh = grl_model_get_handle (model);
				if (self->shader != NULL && mh->materialCount > 0)
					mh->materials[0].shader = *(Shader *) grl_shader_get_handle (self->shader);
				g_ptr_array_add (d->models, model);
			}
		}
		lrg_voxel_body_get_transform (d->body, m);
		rlDrawRenderBatchActive ();
		rlPushMatrix ();
		rlMultMatrixf (m);
		for (k = 0; k < d->models->len; k++)
		{
			GrlVector3 at = { 0.0f, 0.0f, 0.0f };
			GrlColor   white = { 255, 255, 255, 255 };

			grl_model_draw (g_ptr_array_index (d->models, k), &at, 1.0f, &white);
		}
		rlDrawRenderBatchActive ();
		rlPopMatrix ();
	}
}

void
lrg_voxel_destructible_draw_cracks (LrgVoxelDestructible *self)
{
	GHashTableIter it;
	gpointer       key;
	gpointer       value;
	gfloat         vs;

	g_return_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self));
	if (!IsWindowReady () || g_hash_table_size (self->damage) == 0)
		return;
	vs = lrg_voxel_world_get_voxel_size (self->world);
	rlDrawRenderBatchActive ();
	rlDisableBackfaceCulling ();
	g_hash_table_iter_init (&it, self->damage);
	while (g_hash_table_iter_next (&it, &key, &value))
	{
		static const gint dirs[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		gint              x;
		gint              y;
		gint              z;
		guint             stage;
		gint              f;
		gfloat            eps = vs * 0.004f;

		vunkey (*(gint64 *) key, &x, &y, &z);
		stage = lrg_voxel_destructible_get_crack_stage (self, x, y, z);
		for (f = 0; f < 6; f++)
		{
			gfloat c[3];
			gfloat u[3] = { 0.0f, 0.0f, 0.0f };
			gfloat v[3] = { 0.0f, 0.0f, 0.0f };
			gint   ax;
			gint   k;
			gfloat corner[4][3];

			if (lrg_voxel_world_get_voxel (self->world, x + dirs[f][0], y + dirs[f][1], z + dirs[f][2]) != 0)
				continue;
			ax = dirs[f][0] != 0 ? 0 : (dirs[f][1] != 0 ? 1 : 2);
			c[0] = (x + 0.5f) * vs + dirs[f][0] * (0.5f * vs + eps);
			c[1] = (y + 0.5f) * vs + dirs[f][1] * (0.5f * vs + eps);
			c[2] = (z + 0.5f) * vs + dirs[f][2] * (0.5f * vs + eps);
			u[(ax + 1) % 3] = 0.5f * vs;
			v[(ax + 2) % 3] = 0.5f * vs;
			for (k = 0; k < 3; k++)
			{
				corner[0][k] = c[k] - u[k] - v[k];
				corner[1][k] = c[k] + u[k] - v[k];
				corner[2][k] = c[k] + u[k] + v[k];
				corner[3][k] = c[k] - u[k] + v[k];
			}
			/* darkening */
			rlBegin (RL_QUADS);
			rlColor4ub (20, 14, 10, (guint8) (40 + 45 * stage));
			for (k = 0; k < 4; k++)
				rlVertex3f (corner[k][0], corner[k][1], corner[k][2]);
			rlEnd ();
			/* crack lines from stage 2: a zigzag across the face */
			if (stage >= 2)
			{
				guint32 h = (guint32) (x * 73856093) ^ (guint32) (y * 19349663) ^ (guint32) (z * 83492791) ^ (guint32) f;
				gfloat  t0 = (h % 100) / 100.0f;
				gfloat  t1 = ((h >> 8) % 100) / 100.0f;

				rlBegin (RL_LINES);
				rlColor4ub (10, 8, 6, 230);
				/* three segments, alternating between two heights */
				for (k = 0; k < 3; k++)
				{
					gfloat a0 = -0.9f + 0.6f * k;
					gfloat a1 = a0 + 0.6f;
					gfloat b0 = (k % 2 == 0 ? t0 : t1) * 1.4f - 0.7f;
					gfloat b1 = (k % 2 == 0 ? t1 : t0) * 1.4f - 0.7f;

					rlVertex3f (c[0] + u[0] * a0 + v[0] * b0, c[1] + u[1] * a0 + v[1] * b0, c[2] + u[2] * a0 + v[2] * b0);
					rlVertex3f (c[0] + u[0] * a1 + v[0] * b1, c[1] + u[1] * a1 + v[1] * b1, c[2] + u[2] * a1 + v[2] * b1);
				}
				rlEnd ();
			}
		}
	}
	rlDrawRenderBatchActive ();
	rlEnableBackfaceCulling ();
}

void
lrg_voxel_destructible_release_gpu (LrgVoxelDestructible *self)
{
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self));
	for (i = 0; i < self->debris->len; i++)
		g_clear_pointer (&g_array_index (self->debris, Debris, i).models, g_ptr_array_unref);
}

/* ==========================================================================
 * LrgDestructible
 * ========================================================================== */

static const gchar *
vd_get_id (LrgDestructible *d)
{
	return LRG_VOXEL_DESTRUCTIBLE (d)->id;
}

static LrgDestructionDimension
vd_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_3D;
}

/* the world is unbounded: report a huge box (every 3D event reaches it) */
static void
vd_get_bounds (LrgDestructible *d,
               gdouble         *min,
               gdouble         *max)
{
	min[0] = min[1] = min[2] = -1.0e9;
	max[0] = max[1] = max[2] = 1.0e9;
}

static LrgDestructionMaterial *
vd_get_material (LrgDestructible *d)
{
	return LRG_VOXEL_DESTRUCTIBLE (d)->material;
}

static LrgDestructibleState
vd_get_state (LrgDestructible *d)
{
	return LRG_VOXEL_DESTRUCTIBLE (d)->state;
}

/* fibonacci:
 * Direction @i of @n spread evenly on the sphere. */
static void
fibonacci (guint    i,
           guint    n,
           gdouble *dir)
{
	gdouble golden = G_PI * (3.0 - sqrt (5.0));
	gdouble y = 1.0 - 2.0 * (i + 0.5) / n;
	gdouble r = sqrt (MAX (1.0 - y * y, 0.0));
	gdouble t = golden * i;

	dir[0] = lrg_det_cos (t) * r;
	dir[1] = y;
	dir[2] = lrg_det_sin (t) * r;
}

static gboolean
vd_apply_damage (LrgDestructible       *d,
                 const LrgDamageEvent  *event,
                 LrgDamageResult       *result,
                 GError               **error)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (d);
	g_autoptr(GHashTable) offer = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
	gdouble               vs = lrg_voxel_world_get_voxel_size (self->world);
	gdouble               reach = MAX (event->radius, vs);
	guint                 n = self->rays;
	guint                 i;
	gint                  mn[3] = { G_MAXINT, G_MAXINT, G_MAXINT };
	gint                  mx[3] = { G_MININT, G_MININT, G_MININT };
	guint                 removed = 0;
	g_autoptr(GArray)     keys = NULL;
	GHashTableIter        it;
	gpointer              k;

	if (n == 0)
		n = (guint) CLAMP (ceil (8.0 * G_PI * (reach / vs) * (reach / vs)), 64.0, 16384.0);

	/* march every ray; each voxel keeps the largest offer */
	for (i = 0; i < n; i++)
	{
		gdouble dir[3];
		gdouble org[3];
		gdouble tmax[3];
		gdouble tdelta[3];
		gint    v[3];
		gint    stp[3];
		gdouble t = 0.0;
		gdouble reach_v = reach / vs;
		gdouble intensity = 1.0;
		gint    a;

		fibonacci (i, n, dir);
		/* walk every voxel the ray crosses (Amanatides-Woo), in voxel
		 * units, so no corner between two voxels lets it slip through */
		for (a = 0; a < 3; a++)
		{
			org[a] = event->position[a] / vs;
			v[a] = (gint) floor (org[a]);
			if (dir[a] > 1e-12)
			{
				stp[a] = 1;
				tmax[a] = (v[a] + 1.0 - org[a]) / dir[a];
				tdelta[a] = 1.0 / dir[a];
			}
			else if (dir[a] < -1e-12)
			{
				stp[a] = -1;
				tmax[a] = (v[a] - org[a]) / dir[a];
				tdelta[a] = -1.0 / dir[a];
			}
			else
			{
				stp[a] = 0;
				tmax[a] = G_MAXDOUBLE;
				tdelta[a] = G_MAXDOUBLE;
			}
		}
		while (t <= reach_v && intensity > 0.0)
		{
			guint16 id = lrg_voxel_world_get_voxel (self->world, v[0], v[1], v[2]);
			gint    ax;

			if (id != 0)
			{
				gdouble                 p[3];
				gdouble                 at;
				gdouble                 offered;
				gdouble                 eff;
				gdouble                 absorb;
				LrgDestructionMaterial *m;

				if (is_bedrock (self, id))
					break;
				p[0] = (v[0] + 0.5) * vs;
				p[1] = (v[1] + 0.5) * vs;
				p[2] = (v[2] + 0.5) * vs;
				at = lrg_damage_event_energy_at (event, p);
				if (at <= 0.0)
					break;
				m = mat_of (self, id);
				offered = intensity * at;
				eff = lrg_destruction_material_effective_damage (m, event->type, offered);
				if (eff > 0.0)
				{
					gint64   key = vkey (v[0], v[1], v[2]);
					gdouble *o = g_hash_table_lookup (offer, &key);

					if (o == NULL)
					{
						gint64 *kk = g_new (gint64, 1);

						*kk = key;
						o = g_new0 (gdouble, 1);
						g_hash_table_insert (offer, kk, o);
					}
					*o = MAX (*o, eff);
				}
				absorb = lrg_destruction_material_get_blast_resistance (m) * health_of (self, id);
				intensity = MAX (offered - absorb, 0.0) / at;
			}
			/* the next voxel: across the nearest face */
			ax = (tmax[0] < tmax[1]) ? (tmax[0] < tmax[2] ? 0 : 2) : (tmax[1] < tmax[2] ? 1 : 2);
			t = tmax[ax];
			v[ax] += stp[ax];
			tmax[ax] += tdelta[ax];
		}
	}

	/* apply in key order (deterministic) */
	keys = g_array_sized_new (FALSE, FALSE, sizeof (gint64), g_hash_table_size (offer));
	g_hash_table_iter_init (&it, offer);
	while (g_hash_table_iter_next (&it, &k, NULL))
		g_array_append_val (keys, *(gint64 *) k);
	g_array_sort (keys, compare_int64);
	lrg_voxel_world_begin_batch (self->world);
	for (i = 0; i < keys->len; i++)
	{
		gint64  key = g_array_index (keys, gint64, i);
		gdouble eff = *(gdouble *) g_hash_table_lookup (offer, &key);
		gint    x;
		gint    y;
		gint    z;

		vunkey (key, &x, &y, &z);
		result->hit = TRUE;
		result->pieces_damaged++;
		result->energy_absorbed += MIN (eff, health_of (self, lrg_voxel_world_get_voxel (self->world, x, y, z)));
		if (hurt (self, x, y, z, eff))
		{
			removed++;
			mn[0] = MIN (mn[0], x);
			mn[1] = MIN (mn[1], y);
			mn[2] = MIN (mn[2], z);
			mx[0] = MAX (mx[0], x);
			mx[1] = MAX (mx[1], y);
			mx[2] = MAX (mx[2], z);
		}
	}
	lrg_voxel_world_end_batch (self->world);
	if (keys->len > 0)
	{
		memcpy (result->hit_point, event->position, sizeof (result->hit_point));
		result->hit_normal[1] = 1.0;
	}
	result->pieces_broken += removed;
	result->volume_removed += removed * voxel_volume (self);
	if (removed > 0)
		queue_check (self, mn, mx, event);
	return TRUE;
}

static void
vd_step (LrgDestructible *d,
         gdouble          dt)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (d);
	guint                 i;

	/* the queued structural checks, in order */
	if (self->checks->len > 0)
	{
		g_autoptr(GArray) checks = self->checks;

		self->checks = g_array_new (FALSE, FALSE, sizeof (Check));
		g_array_set_clear_func (self->checks, check_clear);
		lrg_voxel_world_begin_batch (self->world);
		for (i = 0; i < checks->len; i++)
			analyse (self, &g_array_index (checks, Check, i));
		lrg_voxel_world_end_batch (self->world);
	}
	/* pieces: at rest for settle-time, or too old, go back as voxels */
	i = 0;
	while (i < self->debris->len)
	{
		Debris  *db = &g_array_index (self->debris, Debris, i);
		gboolean asleep;

		asleep = lrg_voxel_body_sync (db->body);
		db->rest = asleep ? db->rest + dt : 0.0;
		db->age += dt;
		if (db->rest >= self->settle_time || (self->debris_lifetime > 0.0 && db->age >= self->debris_lifetime))
		{
			lrg_voxel_body_remove_from_dynamics (db->body);
			settle_body (self, db->body);
			debris_release (self, db);
			g_array_remove_index (self->debris, i);
			continue;
		}
		i++;
	}
}

/* restore: the damage map, the queued checks and the pieces in flight
 * are dropped. The voxels removed are the voxel world's own edits and
 * are left alone here (as since 0.16): put them back with
 * lrg_voxel_destructible_restore_voxels(), with the world's own state
 * (LrgVoxelWorld is LrgSimStateful) or by reloading it. The edited set
 * stays, so that the next snapshot says which chunks are whole again. */
static void
vd_restore (LrgDestructible *d)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (d);

	clear_debris (self);
	g_array_set_size (self->checks, 0);
	g_hash_table_remove_all (self->damage);
	self->fallen = 0;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
}

static void
vd_attach (LrgDestructible     *d,
           LrgDestructionWorld *world)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (d);

	g_set_object (&self->dynamics, lrg_destruction_world_get_dynamics (world));
}

static void
vd_detach (LrgDestructible     *d,
           LrgDestructionWorld *world)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (d);

	clear_debris (self);
	g_clear_object (&self->dynamics);
}

/* --- snapshot (0.17; version 2 in 0.18.1, version 3 in 0.24.1, version 4 in 0.25.1): defined in the snapshot block at the end of the file --- */
static GBytes  *vd_save_snapshot (LrgDestructible *d);
static gboolean vd_load_snapshot (LrgDestructible *d, GBytes *bytes, GError **error);

/* --- occupancy (0.17) --- */

/* a box up to this many voxels a side is read voxel by voxel */
#define OCCUPANCY_EXACT_SPAN   (64)
/* a larger one at this many points a side */
#define OCCUPANCY_SAMPLE_SPAN  (32)
/* block ids told apart when choosing the material */
#define OCCUPANCY_MATERIALS    (8)

/* occupancy_tally:
 * Adds @amount of block @id to a small table of the ids seen. */
static void
occupancy_tally (guint16 *ids,
                 gdouble *amounts,
                 guint   *n,
                 guint16  id,
                 gdouble  amount)
{
	guint i;

	for (i = 0; i < *n; i++)
	{
		if (ids[i] == id)
		{
			amounts[i] += amount;
			return;
		}
	}
	if (*n < OCCUPANCY_MATERIALS)
	{
		ids[*n] = id;
		amounts[*n] = amount;
		(*n)++;
	}
}

/* vd_occupancy:
 * The matter of a voxel world is its solid voxels (id != 0, bedrock
 * included) in loaded chunks. Pieces in flight are bodies and are not
 * counted; they count again once they settle back into the world.
 *
 * The bounds of a voxel world are "everywhere", so this is the only
 * thing that says where it really is. A box of at most 64 voxels a side
 * is exact: every voxel it touches counts by the part of it inside the
 * box. A larger box is sampled at 32 x 32 x 32 points (the middles of
 * its cells). The material is the block material with the most volume
 * in the box (the first seen on ties; at most 8 block ids are told
 * apart, enough for a probe). */
static gdouble
vd_occupancy (LrgDestructible         *d,
              const gdouble           *min,
              const gdouble           *max,
              LrgDestructionMaterial **material)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (d);
	gdouble               vs = lrg_voxel_world_get_voxel_size (self->world);
	gdouble               filled = 0.0;
	gdouble               whole;
	gdouble               amounts[OCCUPANCY_MATERIALS];
	guint16               ids[OCCUPANCY_MATERIALS];
	guint                 n_ids = 0;
	gdouble               span[3];
	gint                  lo[3];
	gint                  hi[3];
	gboolean              exact = TRUE;
	guint                 best = 0;
	guint                 i;
	guint                 k;

	*material = NULL;
	if (!(vs > 0.0))
		return 0.0;
	for (k = 0; k < 3; k++)
	{
		/* the voxels the box touches; far-off boxes cannot overflow */
		gdouble a = CLAMP (floor (min[k] / vs), -2.0e9, 2.0e9);
		gdouble b = CLAMP (floor (max[k] / vs), -2.0e9, 2.0e9);

		lo[k] = (gint) a;
		hi[k] = (gint) b;
		span[k] = b - a + 1.0;
		if (span[k] > (gdouble) OCCUPANCY_EXACT_SPAN)
			exact = FALSE;
	}

	if (exact)
	{
		gint x;
		gint y;
		gint z;

		whole = (max[0] - min[0]) * (max[1] - min[1]) * (max[2] - min[2]);
		for (y = lo[1]; y <= hi[1]; y++)
		{
			gdouble sy = MIN (max[1], ((gdouble) y + 1.0) * vs) - MAX (min[1], (gdouble) y * vs);

			if (!(sy > 0.0))
				continue;
			for (z = lo[2]; z <= hi[2]; z++)
			{
				gdouble sz = MIN (max[2], ((gdouble) z + 1.0) * vs) - MAX (min[2], (gdouble) z * vs);

				if (!(sz > 0.0))
					continue;
				for (x = lo[0]; x <= hi[0]; x++)
				{
					guint16 id = lrg_voxel_world_get_voxel (self->world, x, y, z);
					gdouble sx;

					if (id == 0)
						continue;
					sx = MIN (max[0], ((gdouble) x + 1.0) * vs) - MAX (min[0], (gdouble) x * vs);
					if (!(sx > 0.0))
						continue;
					filled += sx * sy * sz;
					occupancy_tally (ids, amounts, &n_ids, id, sx * sy * sz);
				}
			}
		}
	}
	else
	{
		guint ix;
		guint iy;
		guint iz;

		whole = (gdouble) OCCUPANCY_SAMPLE_SPAN * OCCUPANCY_SAMPLE_SPAN * OCCUPANCY_SAMPLE_SPAN;
		for (iy = 0; iy < OCCUPANCY_SAMPLE_SPAN; iy++)
			for (iz = 0; iz < OCCUPANCY_SAMPLE_SPAN; iz++)
				for (ix = 0; ix < OCCUPANCY_SAMPLE_SPAN; ix++)
				{
					gdouble p[3];
					gint    v[3];
					guint16 id;

					p[0] = min[0] + (max[0] - min[0]) * ((gdouble) ix + 0.5) / (gdouble) OCCUPANCY_SAMPLE_SPAN;
					p[1] = min[1] + (max[1] - min[1]) * ((gdouble) iy + 0.5) / (gdouble) OCCUPANCY_SAMPLE_SPAN;
					p[2] = min[2] + (max[2] - min[2]) * ((gdouble) iz + 0.5) / (gdouble) OCCUPANCY_SAMPLE_SPAN;
					for (k = 0; k < 3; k++)
						v[k] = (gint) CLAMP (floor (p[k] / vs), -2.0e9, 2.0e9);
					id = lrg_voxel_world_get_voxel (self->world, v[0], v[1], v[2]);
					if (id == 0)
						continue;
					filled += 1.0;
					occupancy_tally (ids, amounts, &n_ids, id, 1.0);
				}
	}

	if (!(filled > 0.0) || !(whole > 0.0))
		return 0.0;
	for (i = 1; i < n_ids; i++)
	{
		if (amounts[i] > amounts[best])
			best = i;
	}
	if (n_ids > 0)
		*material = mat_of (self, ids[best]);
	return filled / whole;
}

static void
lrg_voxel_destructible_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = vd_get_id;
	iface->get_dimension = vd_get_dimension;
	iface->get_bounds = vd_get_bounds;
	iface->get_material = vd_get_material;
	iface->get_state = vd_get_state;
	iface->apply_damage = vd_apply_damage;
	iface->step = vd_step;
	iface->restore = vd_restore;
	iface->attach = vd_attach;
	iface->detach = vd_detach;
	iface->save_snapshot = vd_save_snapshot;
	iface->load_snapshot = vd_load_snapshot;
	iface->occupancy = vd_occupancy;
}

/* ==========================================================================
 * LrgSimStateful: the damage map (sorted), the counters, and every piece
 * in flight (its voxels, pose and velocities); the world's voxels are
 * the voxel world's own state
 * ========================================================================== */

static const gchar *
vd_state_id (LrgSimStateful *s)
{
	return LRG_VOXEL_DESTRUCTIBLE (s)->id;
}

static void
vd_save_state (LrgSimStateful *s,
               LrgStateBuffer *buf)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (s);
	g_autoptr(GArray)     keys = g_array_new (FALSE, FALSE, sizeof (gint64));
	GHashTableIter        it;
	gpointer              k;
	guint                 i;

	g_hash_table_iter_init (&it, self->damage);
	while (g_hash_table_iter_next (&it, &k, NULL))
		g_array_append_val (keys, *(gint64 *) k);
	g_array_sort (keys, compare_int64);
	lrg_state_buffer_write_uint32 (buf, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->state);
	lrg_state_buffer_write_uint32 (buf, self->fallen);
	lrg_state_buffer_write_uint32 (buf, keys->len);
	for (i = 0; i < keys->len; i++)
	{
		gint64 key = g_array_index (keys, gint64, i);

		lrg_state_buffer_write_int64 (buf, key);
		lrg_state_buffer_write_double (buf, damage_of (self, key));
	}
	lrg_state_buffer_write_uint32 (buf, self->debris->len);
	for (i = 0; i < self->debris->len; i++)
	{
		Debris         *db = &g_array_index (self->debris, Debris, i);
		LrgVoxelVolume *vol = lrg_voxel_body_get_volume (db->body);
		guint           sx;
		guint           sy;
		guint           sz;
		gsize           len;
		guint16        *data;
		gsize           j;
		gfloat          f[14];
		guint           id = lrg_voxel_body_get_body_id (db->body);
		guint           q;

		lrg_voxel_volume_get_size (vol, &sx, &sy, &sz);
		data = lrg_voxel_volume_get_data (vol, &len);
		lrg_state_buffer_write_int32 (buf, db->origin[0]);
		lrg_state_buffer_write_int32 (buf, db->origin[1]);
		lrg_state_buffer_write_int32 (buf, db->origin[2]);
		lrg_state_buffer_write_uint32 (buf, sx);
		lrg_state_buffer_write_uint32 (buf, sy);
		lrg_state_buffer_write_uint32 (buf, sz);
		/* runs of (length, block) */
		{
			guint32 runs = 0;

			for (j = 0; j < len; runs++)
			{
				guint16 b = data[j];

				while (j < len && data[j] == b)
					j++;
			}
			lrg_state_buffer_write_uint32 (buf, runs);
			for (j = 0; j < len;)
			{
				guint16 b = data[j];
				guint32 run = 0;

				while (j < len && data[j] == b)
				{
					j++;
					run++;
				}
				lrg_state_buffer_write_uint32 (buf, run);
				lrg_state_buffer_write_uint32 (buf, b);
			}
		}
		memset (f, 0, sizeof f);
		if (self->dynamics != NULL)
		{
			lrg_dynamics_world_get_position (self->dynamics, id, f, NULL);
			lrg_dynamics_world_get_orientation (self->dynamics, id, f + 3, NULL);
			lrg_dynamics_world_get_linear_velocity (self->dynamics, id, f + 7, NULL);
			lrg_dynamics_world_get_angular_velocity (self->dynamics, id, f + 10, NULL);
			f[13] = lrg_dynamics_world_get_mass (self->dynamics, id);
		}
		for (q = 0; q < 14; q++)
			lrg_state_buffer_write_float (buf, f[q]);
		/* the body's rest in the dynamics world (quiet substeps, asleep,
		 * frozen): the rebuilt body falls asleep when this one would */
		{
			guint    quiet = 0;
			gboolean sleeping = FALSE;
			gboolean frozen = FALSE;

			if (self->dynamics != NULL)
				lrg_dyn_get_body_rest (self->dynamics, id, &quiet, &sleeping, &frozen);
			lrg_state_buffer_write_uint32 (buf, quiet);
			lrg_state_buffer_write_boolean (buf, sleeping);
			lrg_state_buffer_write_boolean (buf, frozen);
		}
		lrg_state_buffer_write_double (buf, db->age);
		lrg_state_buffer_write_double (buf, db->rest);
	}
	/* the structural checks still queued (an edit this tick checks at
	 * the next step), with the events that push their pieces */
	lrg_state_buffer_write_uint32 (buf, self->checks->len);
	for (i = 0; i < self->checks->len; i++)
	{
		Check *c = &g_array_index (self->checks, Check, i);
		guint  a;

		for (a = 0; a < 3; a++)
		{
			lrg_state_buffer_write_int32 (buf, c->min[a]);
			lrg_state_buffer_write_int32 (buf, c->max[a]);
		}
		lrg_state_buffer_write_uint32 (buf, c->event != NULL ? 1u : 0u);
		if (c->event != NULL)
		{
			g_autoptr(GBytes) bytes = lrg_damage_event_to_bytes (c->event);
			gsize             len = 0;
			const guint8     *data = g_bytes_get_data (bytes, &len);
			gsize             b;

			for (b = 0; b < LRG_DAMAGE_EVENT_BYTES; b++)
				lrg_state_buffer_write_uint8 (buf, b < len ? data[b] : 0);
		}
	}
}

/* load_state_core:
 * The state loader itself (also the own-state part of a snapshot). */
static gboolean
load_state_core (LrgVoxelDestructible  *self,
                 LrgStateBuffer        *buf,
                 GError               **error)
{
	g_autoptr(GHashTable) damage = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
	g_autoptr(GPtrArray)  volumes = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(GArray)     poses = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)     origins = g_array_new (FALSE, FALSE, sizeof (gint));
	g_autoptr(GArray)     times = g_array_new (FALSE, FALSE, sizeof (gdouble));
	g_autoptr(GArray)     rests = g_array_new (FALSE, FALSE, sizeof (guint));
	guint32               magic = lrg_state_buffer_read_uint32 (buf);
	guint32               state = lrg_state_buffer_read_uint32 (buf);
	guint32               fallen = lrg_state_buffer_read_uint32 (buf);
	guint32               n = lrg_state_buffer_read_uint32 (buf);
	guint32               nb;
	guint32               n_checks;
	g_autoptr(GArray)     checks = NULL;
	guint                 i;

	if (!lrg_state_buffer_check (buf, NULL) || magic != STATE_MAGIC || state > LRG_DESTRUCTIBLE_STATE_DESTROYED ||
	    n > lrg_state_buffer_get_size (buf))
		goto corrupt;
	for (i = 0; i < n; i++)
	{
		gint64   key = lrg_state_buffer_read_int64 (buf);
		gdouble  dv = lrg_state_buffer_read_double (buf);
		gint64  *kk;
		gdouble *vv;

		if (!lrg_state_buffer_check (buf, NULL) || !isfinite (dv) || dv < 0.0 || g_hash_table_contains (damage, &key))
			goto corrupt;
		kk = g_new (gint64, 1);
		vv = g_new (gdouble, 1);
		*kk = key;
		*vv = dv;
		g_hash_table_insert (damage, kk, vv);
	}
	nb = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || nb > 100000)
		goto corrupt;
	for (i = 0; i < nb; i++)
	{
		gint                      o[3];
		guint32                   sx;
		guint32                   sy;
		guint32                   sz;
		g_autoptr(LrgVoxelVolume) vol = NULL;
		guint                     q;
		gdouble                   t[2];

		o[0] = lrg_state_buffer_read_int32 (buf);
		o[1] = lrg_state_buffer_read_int32 (buf);
		o[2] = lrg_state_buffer_read_int32 (buf);
		sx = lrg_state_buffer_read_uint32 (buf);
		sy = lrg_state_buffer_read_uint32 (buf);
		sz = lrg_state_buffer_read_uint32 (buf);
		/* a piece is at most a check's box: max-bricks x brick-size a side
		 * (8192); and at most 2^26 voxels before anything is allocated */
		if (!lrg_state_buffer_check (buf, NULL) || sx == 0 || sy == 0 || sz == 0 || sx > 8192 || sy > 8192 ||
		    sz > 8192 || (guint64) sx * sy * sz > ((guint64) 1 << 26))
			goto corrupt;
		vol = lrg_voxel_volume_new (sx, sy, sz);
		/* runs of (length, block), in the order get_data () gives */
		{
			gsize    len;
			guint16 *data = lrg_voxel_volume_get_data (vol, &len);
			gsize    at = 0;
			guint32  runs = lrg_state_buffer_read_uint32 (buf);
			guint32  r;

			if (!lrg_state_buffer_check (buf, NULL) || runs > len)
				goto corrupt;
			for (r = 0; r < runs; r++)
			{
				guint32 run = lrg_state_buffer_read_uint32 (buf);
				guint32 b = lrg_state_buffer_read_uint32 (buf);
				guint32 j;

				if (!lrg_state_buffer_check (buf, NULL) || run == 0 || run > len - at || b > G_MAXUINT16)
					goto corrupt;
				for (j = 0; j < run; j++)
					data[at++] = (guint16) b;
			}
			if (at != len)
				goto corrupt;
		}
		for (q = 0; q < 14; q++)
		{
			gfloat f = lrg_state_buffer_read_float (buf);

			if (!isfinite (f))
				goto corrupt;
			g_array_append_val (poses, f);
		}
		if (lrg_voxel_volume_count_non_air (vol) == 0)
			goto corrupt;
		{
			guint r[3];

			r[0] = lrg_state_buffer_read_uint32 (buf);
			r[1] = lrg_state_buffer_read_boolean (buf);
			r[2] = lrg_state_buffer_read_boolean (buf);
			g_array_append_vals (rests, r, 3);
		}
		t[0] = lrg_state_buffer_read_double (buf);
		t[1] = lrg_state_buffer_read_double (buf);
		if (!lrg_state_buffer_check (buf, NULL) || !isfinite (t[0]) || !isfinite (t[1]))
			goto corrupt;
		g_array_append_vals (times, t, 2);
		g_array_append_vals (origins, o, 3);
		g_ptr_array_add (volumes, g_steal_pointer (&vol));
	}
	n_checks = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || n_checks > 100000)
		goto corrupt;
	checks = g_array_new (FALSE, FALSE, sizeof (Check));
	g_array_set_clear_func (checks, check_clear);
	for (i = 0; i < n_checks; i++)
	{
		Check   c;
		guint32 has_event;
		guint   a;

		memset (&c, 0, sizeof c);
		for (a = 0; a < 3; a++)
		{
			c.min[a] = lrg_state_buffer_read_int32 (buf);
			c.max[a] = lrg_state_buffer_read_int32 (buf);
		}
		has_event = lrg_state_buffer_read_uint32 (buf);
		if (!lrg_state_buffer_check (buf, NULL) || has_event > 1)
			goto corrupt;
		for (a = 0; a < 3; a++)
			if (c.min[a] > c.max[a])
				goto corrupt;
		if (has_event)
		{
			guint8            raw[LRG_DAMAGE_EVENT_BYTES];
			g_autoptr(GBytes) bytes = NULL;
			gsize             b;

			for (b = 0; b < LRG_DAMAGE_EVENT_BYTES; b++)
				raw[b] = lrg_state_buffer_read_uint8 (buf);
			if (!lrg_state_buffer_check (buf, NULL))
				goto corrupt;
			bytes = g_bytes_new (raw, sizeof raw);
			c.event = lrg_damage_event_new_from_bytes (bytes, NULL);
			if (c.event == NULL)
				goto corrupt;
		}
		g_array_append_val (checks, c);
	}

	/* apply: the damage map, then the pieces respawned at their poses */
	clear_debris (self);
	g_array_unref (self->checks);
	self->checks = g_steal_pointer (&checks);
	g_hash_table_unref (self->damage);
	self->damage = g_steal_pointer (&damage);
	for (i = 0; i < volumes->len; i++)
	{
		const gfloat   *f = &g_array_index (poses, gfloat, 14 * i);
		LrgVoxelVolume *vol = g_ptr_array_index (volumes, i);
		guint           before = self->debris->len;
		gdouble         density = f[13] / MAX ((gdouble) lrg_voxel_volume_count_non_air (vol) * voxel_volume (self), 1e-12);

		spawn_body (self, vol, &g_array_index (origins, gint, 3 * i), density, NULL);
		if (self->debris->len > before)
		{
			Debris *db = &g_array_index (self->debris, Debris, self->debris->len - 1);
			guint   id = lrg_voxel_body_get_body_id (db->body);

			/* the saved mass came back through the density; the pose wins */
			lrg_dynamics_world_set_pose (self->dynamics, id, f, f + 3, NULL);
			lrg_dynamics_world_set_linear_velocity (self->dynamics, id, f + 7, NULL);
			lrg_dynamics_world_set_angular_velocity (self->dynamics, id, f + 10, NULL);
			lrg_dyn_set_body_rest (self->dynamics, id, g_array_index (rests, guint, 3 * i),
			                       g_array_index (rests, guint, 3 * i + 1), g_array_index (rests, guint, 3 * i + 2));
			lrg_voxel_body_sync (db->body);
			db->age = g_array_index (times, gdouble, 2 * i);
			db->rest = g_array_index (times, gdouble, 2 * i + 1);
		}
	}
	self->state = (LrgDestructibleState) state;
	self->fallen = fallen;
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "voxel destruction state is invalid or truncated");
	return FALSE;
}

/* vd_load_state:
 * LrgSimStateful::load_state. The bytes do not say which chunks this
 * object has edited (see "Edited chunks"): an object that has edited
 * some keeps its set (a rollback); one that has edited none is being
 * given a state from elsewhere and adopts the world's modified chunks
 * at its next snapshot. */
static gboolean
vd_load_state (LrgSimStateful  *s,
               LrgStateBuffer  *buf,
               GError         **error)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (s);

	if (!load_state_core (self, buf, error))
		return FALSE;
	if (g_hash_table_size (self->edited) == 0)
		self->widen = TRUE;
	return TRUE;
}

static void
lrg_voxel_destructible_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = vd_state_id;
	iface->save_state = vd_save_state;
	iface->load_state = vd_load_state;
}

/* ==========================================================================
 * Snapshot: LrgDestructible::save_snapshot / load_snapshot
 *
 * The destructible's own state (above) says which voxels are cracked and
 * which pieces fly; the holes themselves are edits of the LrgVoxelWorld.
 * A process that only loaded the own state (a late joiner in an MMO)
 * would show the wall whole. The snapshot therefore carries both, and
 * the flying pieces' poses to the bit (the own state holds their public
 * pose, from which a body can be rebuilt one ulp beside the original,
 * see lrg_dyn_get_body_exact_pose()).
 *
 * Version 2 (0.18.1), what is written:
 *
 *   magic "LRVS" (u32), version 2 (u32),
 *   own state    (u32 length + the LrgSimStateful bytes of this object),
 *   chunks       (u32 length + a block:
 *                   u32 count, then per chunk THIS OBJECT has edited,
 *                   sorted by (z, y, x):
 *                     i32 x, i32 y, i32 z (chunk coordinates),
 *                     u8 kind:
 *                       0 "baseline": the chunk is as it was before this
 *                         object's first edit of it; nothing follows
 *                       1 "content":  u32 length + its content now
 *                       2 "content, no baseline": the same, for a chunk
 *                         adopted from the world's modified marks after
 *                         a state load),
 *   exact poses  (u32 count, then per piece in flight, in order, its
 *                 centre of mass (3 f32) and orientation (4 f32) as the
 *                 dynamics world stores them),
 *   FNV-1a 64 of everything before it.
 *
 * Content is the block of lrg-voxel-chunk-snapshot-private.h: runs of
 * palette indices (or bit-packed indices where runs would be longer),
 * and the density channel only where it says more than the ids do. A
 * chunk of a built level with a crater in it is some hundreds of bytes
 * to a few KiB; the storage form 0.18.0 sent is 4 KiB at best and over
 * 36 KiB once a chunk has a density channel, which every chunk this
 * object removes a voxel from gets.
 *
 * Why whole chunks and not the changed voxels against the baseline: a
 * difference is only right on a receiver whose baseline is the sender's,
 * and nothing in the block could prove that; content is right whatever
 * the receiver held. Runs make it nearly as small.
 *
 * Loading (version 2) touches the chunks this object has edited on the
 * two sides and no others:
 *
 *   - a chunk the snapshot names with content gets that content;
 *   - a chunk it names "baseline" goes back to the receiver's own
 *     baseline, when the receiver had edited it (else it is whole
 *     already);
 *   - a chunk the receiver had edited and the snapshot does not name
 *     goes back to its baseline and leaves the set (this is what makes
 *     a snapshot taken before an edit a rollback of that edit);
 *   - every other chunk of the world is left alone: the level as it was
 *     built (its modified marks need not be cleared any more) and
 *     whatever other code has edited.
 *
 * Chunks get their content cell by cell, as edits inside one batch: the
 * world keeps its first-edit copies, voxel-changed reaches the lighting
 * and each touched chunk (and the neighbours of an edited border cell)
 * is reported once at the end, exactly as after an LrgVoxelEditBatch. A
 * chunk that already holds the content is not touched at all. The
 * world's edit counter counts these edits; it is not set to the
 * sender's (the two worlds differ outside the set anyway).
 *
 * Version 1 (0.18.0) carried the whole LrgSimStateful state of the voxel
 * world in place of the chunk block (its edit counter and every chunk
 * marked modified, whoever edited it) and loaded it as such; it still
 * loads exactly so. After it the edits of the world cannot be told
 * apart, so the next snapshot adopts the world's modified chunks (kind
 * 2).
 *
 * Version 3 (0.24.1) is version 2 with one more block between the poses
 * and the checksum:
 *
 *   contacts     (u32 length + a block:
 *                   u32 count, then i32 x, y, z of each chunk whose
 *                   static body is listed, in the order of the chunk
 *                   block (see snapshot_contact_bodies(); none unless an
 *                   immediate-mode LrgVoxelCollider keeps them),
 *                   lrg_dyn_save_contact_state() of the pieces in
 *                   flight, in the order of the pose list, then those
 *                   chunk bodies),
 *
 * what was still missing for pieces that are moving in contact when the
 * snapshot is taken: the dynamics world's persistent manifolds with
 * their warm-start impulses, which body of a pair is A, the order the
 * pairs are solved in, sleep groups, the broadphase boxes of resting
 * pieces, the allocator state and the remainder of the step clock (see
 * lrg-dynamics-private.h). Without it the receiver's pieces are the
 * same bodies in the same places, solved from a cold start in another
 * order: equal on the tick of the snapshot, off in the low bits from
 * the next step that has a contact until everything has settled.
 *
 * The listed bodies are this object's pieces and, when an
 * LrgVoxelCollider in immediate mode keeps them, the chunk bodies of
 * the chunks this object edited and of their neighbours. Whatever else
 * the pieces touch (another collider's chunk bodies, a ground plane,
 * another owner's rubble) is named by its state (the built-in name), so
 * the static world and every body that is in step on the receiving side
 * are found and take the rank they have on the sending side; a contact
 * with a body that is not found starts cold. The block is checked with the rest before
 * anything is touched and loaded last, when every piece is where it was
 * and rests as it did.
 *
 * Version 3 is written (LrgVoxelDestructible:exact-snapshots off, the
 * default) exactly when there is a contact state of pieces to carry: a
 * piece in flight in a dynamics world that holds anything else (a
 * collider's chunks, a ground, another owner's bodies) or any manifold.
 * A snapshot without one (no piece in flight, or pieces alone in a
 * world with nothing to land on) is the version 2 block, byte for byte
 * what 0.18.1 to 0.24.0 wrote, and versions 1 and 2 load as they always
 * did (their pieces start cold). Saving and loading these touch no
 * collider.
 *
 * With exact-snapshots on (0.25.1) two things 0.24.1 left open are
 * carried:
 *
 *   - the order at rest. A snapshot taken with nothing in flight
 *     carried no solver order, and a piece the same event made on both
 *     sides afterwards got each side's own slot: other pairs' A and B,
 *     another solve order. The contacts block is now written whenever
 *     the dynamics world holds anything besides this object's pieces,
 *     or any manifold; with nothing in flight it is the chunk list and
 *     the contact state of the listed chunk bodies: their ranks, the
 *     slot allocator, the sleep group counter and the step clock. A
 *     world that holds nothing else still writes version 2;
 *   - colliders in the default (queued) mode. Saving brings every such
 *     collider of this voxel world in this dynamics world up to date
 *     (what is pending is rebuilt now) and makes it keep unchanged
 *     bodies from then on (lrg_voxel_collider_prepare_snapshot()), and
 *     the block is version 4: version 3 whose contacts block starts
 *     with a mark (u32 "LRVQ") and lists that collider's chunk bodies.
 *     Loading a version 4 block does the same to the receiver's
 *     collider, before the chunks go in and again after, before the
 *     contact state does. That is what 0.24.1 asked hosts to do by
 *     hand. A version 4 block on a side whose collider is not in the
 *     default mode loads without its contact state, as a version 3
 *     block with listed chunks does on a side whose collider is.
 *
 * Loading does not look at the property: a receiver reads versions 1 to
 * 4 whatever its own setting, and only a version 4 block touches a
 * collider.
 * ========================================================================== */

#define SNAPSHOT_MAGIC       (0x5356524cu)   /* "LRVS", little-endian */
#define SNAPSHOT_VERSION_1   (1u)            /* 0.18.0: the whole voxel world state */
#define SNAPSHOT_VERSION     (2u)            /* 0.18.1: the chunks this object edited */
#define SNAPSHOT_VERSION_3   (3u)            /* 0.24.1: version 2 + the pieces' contact state */
#define SNAPSHOT_VERSION_4   (4u)            /* 0.25.1: version 3 with the chunk bodies of a queued collider */
/* what a version 4 contacts block starts with: the chunk bodies it lists
 * are those of an LrgVoxelCollider in the default (queued) mode */
#define SNAPSHOT_QUEUED_MARK (0x5156524cu)   /* "LRVQ", little-endian */
#define SNAPSHOT_POSE_BYTES  (28u)           /* 7 floats */
/* the most chunks a snapshot may name (2^31 voxels of edited world) */
#define SNAPSHOT_MAX_CHUNKS  (65536u)
/* a chunk record is at least its coordinates and its kind */
#define SNAPSHOT_CHUNK_MIN_BYTES (13u)

#define CHUNK_KIND_BASELINE     (0u)
#define CHUNK_KIND_CONTENT      (1u)
#define CHUNK_KIND_NO_BASELINE  (2u)

/* snapshot_fnv1a:
 * 64-bit FNV-1a: catches truncation and damage, not forgery. */
static guint64
snapshot_fnv1a (const guint8 *data,
                gsize         size)
{
	guint64 h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	gsize   i;

	for (i = 0; i < size; i++)
	{
		h ^= data[i];
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	return h;
}

/* stateful_bytes:
 * An object's LrgSimStateful state as bytes. */
static GBytes *
stateful_bytes (LrgSimStateful *stateful)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (stateful, buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

/* snapshot_contact_bodies:
 * The bodies whose contact state travels, in the order both sides list
 * them (each side's own dynamics ids): every piece in flight, in the
 * order the own state and the pose list have them; then the static
 * bodies an immediate-mode LrgVoxelCollider keeps for the chunks this
 * object has edited and for their six neighbours (an edit at a border
 * changes the neighbour's faces too), sorted like the edited set. Those
 * chunks' keys go to @statics (gint64).
 *
 * Why the chunk bodies, which are not this object's: a body that is not
 * listed keeps the receiver's own rank, and the rank of a chunk body is
 * the slot it happened to get. A chunk that got its first geometry late
 * on the sender (a piece that settled into an empty chunk) has it in a
 * slot some piece gave back; the receiver made it before any piece. A
 * pair with such a body would then be collided the other way round on
 * the two sides. Listed, it has the sender's rank. Only chunks this
 * object changed can be in that case, and only an immediate-mode
 * collider's bodies are a function of the voxels alone, hence the same
 * list on both sides.
 *
 * With @queued (version 4, 0.25.1) the chunk bodies are those of a
 * collider in the default mode that lrg_voxel_collider_prepare_snapshot()
 * brought up to date: from then on its bodies too are a function of the
 * voxels, replaced only when their triangles change. */
static GArray *
snapshot_contact_bodies (LrgVoxelDestructible *self,
                         GArray               *statics,
                         gboolean              queued)
{
	static const gint  offsets[7][3] = {
		{ 0, 0, 0 }, { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }
	};
	GArray            *ids = g_array_sized_new (FALSE, FALSE, sizeof (guint), self->debris->len);
	g_autoptr(GArray)  keys = g_array_new (FALSE, FALSE, sizeof (gint64));
	GHashTableIter     it;
	gpointer           k;
	guint              i;
	guint              n;

	for (i = 0; i < self->debris->len; i++)
	{
		guint id = lrg_voxel_body_get_body_id (g_array_index (self->debris, Debris, i).body);

		g_array_append_val (ids, id);
	}
	if (self->dynamics == NULL)
		return ids;
	g_hash_table_iter_init (&it, self->edited);
	while (g_hash_table_iter_next (&it, &k, NULL))
	{
		gint c[3];

		lrg_voxel_chunk_key_unpack (*(gint64 *) k, &c[0], &c[1], &c[2]);
		for (n = 0; n < 7; n++)
		{
			gint64 key;

			if (!lrg_voxel_chunk_coord_is_valid (c[0] + offsets[n][0], c[1] + offsets[n][1], c[2] + offsets[n][2]))
				continue;
			key = lrg_voxel_chunk_key (c[0] + offsets[n][0], c[1] + offsets[n][1], c[2] + offsets[n][2]);
			g_array_append_val (keys, key);
		}
	}
	/* sorted, each once (the hash table's order is nobody's business) */
	g_array_sort (keys, compare_chunk_keys);
	for (i = 0; i < keys->len; i++)
	{
		gint64 key = g_array_index (keys, gint64, i);
		guint  id = 0;

		if (i > 0 && key == g_array_index (keys, gint64, i - 1))
			continue;
		if (queued ? !lrg_voxel_collider_find_queued_chunk_body (self->dynamics, self->world, key, &id)
		           : !lrg_voxel_collider_find_chunk_body (self->dynamics, self->world, key, &id))
			continue;
		g_array_append_val (ids, id);
		g_array_append_val (statics, key);
	}
	return ids;
}

/* snapshot_save_contacts:
 * The contacts block (versions 3 and 4), or an empty array when the
 * snapshot is the version 2 block; *@version says which.
 *
 * Without @exact (LrgVoxelDestructible:exact-snapshots off, and every
 * copy kept to undo a load): exactly what 0.24.1 wrote. No block
 * without a dynamics world, with nothing in flight, or with pieces that
 * are alone in their dynamics world and touch nothing. Otherwise
 * version 3: the chunks whose static bodies are listed (u32 count, then
 * i32 x, y, z each, in the order of the edited set; those of
 * immediate-mode colliders only), then the dynamics world's contact
 * state of the pieces in flight and those bodies. No collider is
 * touched.
 *
 * With @exact (0.25.1):
 *
 *   - the block is written whenever the dynamics world holds anything
 *     besides this object's pieces, or any manifold, also with nothing
 *     in flight. The contact state of no piece is still the order: the
 *     listed chunk bodies' ranks, the slot allocator that ranks every
 *     body made later, the sleep group counter and the remainder of
 *     the step clock, without which a piece the same event makes on
 *     both sides afterwards is solved in another order on each;
 *   - colliders in the default mode are brought up to date first
 *     (lrg_voxel_collider_prepare_snapshot()), and when there is one
 *     the block is version 4: it starts with SNAPSHOT_QUEUED_MARK and
 *     lists that collider's chunk bodies. The mark is what tells a
 *     receiver to bring its own collider into the same state; a
 *     version 3 block never touches one. */
static GByteArray *
snapshot_save_contacts (LrgVoxelDestructible *self,
                        gboolean              exact,
                        guint32              *version)
{
	GByteArray                *contacts = g_byte_array_new ();
	g_autoptr(LrgStateBuffer)  head = NULL;
	g_autoptr(GArray)          statics = NULL;
	g_autoptr(GArray)          ids = NULL;
	gboolean                   queued = FALSE;
	const guint8              *data;
	gsize                      size = 0;
	guint                      i;

	*version = SNAPSHOT_VERSION;
	if (self->dynamics == NULL || (!exact && self->debris->len == 0))
		return contacts;
	/* before the world is looked at: a queued collider that has not
	 * built its bodies yet holds none, and the world would look empty */
	if (exact)
		queued = lrg_voxel_collider_prepare_snapshot (self->dynamics, self->world, TRUE) ==
		         LRG_VOXEL_COLLIDER_BODIES_QUEUED;
	if (lrg_dynamics_world_get_body_count (self->dynamics) == self->debris->len &&
	    lrg_dynamics_world_get_manifold_count (self->dynamics) == 0)
		return contacts;
	statics = g_array_new (FALSE, FALSE, sizeof (gint64));
	ids = snapshot_contact_bodies (self, statics, queued);
	head = lrg_state_buffer_new ();
	if (queued)
		lrg_state_buffer_write_uint32 (head, SNAPSHOT_QUEUED_MARK);
	lrg_state_buffer_write_uint32 (head, statics->len);
	for (i = 0; i < statics->len; i++)
	{
		gint c[3];

		lrg_voxel_chunk_key_unpack (g_array_index (statics, gint64, i), &c[0], &c[1], &c[2]);
		lrg_state_buffer_write_int32 (head, c[0]);
		lrg_state_buffer_write_int32 (head, c[1]);
		lrg_state_buffer_write_int32 (head, c[2]);
	}
	data = lrg_state_buffer_get_data (head, &size);
	g_byte_array_append (contacts, data, (guint) size);
	/* partners that are not listed are named by their state (name
	 * function NULL): the host's or another owner's bodies, a ground */
	if (!lrg_dyn_save_contact_state (self->dynamics, (const guint *) (gpointer) ids->data, ids->len, NULL, NULL,
	                                 contacts))
	{
		g_byte_array_set_size (contacts, 0);
		return contacts;
	}
	*version = queued ? SNAPSHOT_VERSION_4 : SNAPSHOT_VERSION_3;
	return contacts;
}

/* contacts_split:
 * Reads a contacts block's own part: the listed chunks, valid chunk
 * coordinates in strictly rising order (so none twice), as keys into
 * @statics (gint64, nullable); what follows is the dynamics world's
 * contact state (@state, @state_size). %FALSE when it does not add up. */
static gboolean
contacts_split (const guint8  *data,
                gsize          size,
                GArray        *statics,
                const guint8 **state,
                gsize         *state_size)
{
	guint32 count;
	gint64  last = 0;
	guint32 i;

	if (size < 4)
		return FALSE;
	count = (guint32) data[0] | ((guint32) data[1] << 8) | ((guint32) data[2] << 16) | ((guint32) data[3] << 24);
	if ((size - 4) / 12 < count)
		return FALSE;
	for (i = 0; i < count; i++)
	{
		const guint8 *p = data + 4 + (gsize) i * 12;
		gint32        c[3];
		gint64        key;
		guint         a;

		for (a = 0; a < 3; a++)
			c[a] = (gint32) ((guint32) p[4 * a] | ((guint32) p[4 * a + 1] << 8) | ((guint32) p[4 * a + 2] << 16) |
			                 ((guint32) p[4 * a + 3] << 24));
		if (!lrg_voxel_chunk_coord_is_valid (c[0], c[1], c[2]))
			return FALSE;
		key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
		if (i > 0 && compare_chunk_keys (&last, &key) >= 0)
			return FALSE;
		last = key;
		if (statics != NULL)
			g_array_append_val (statics, key);
	}
	*state = data + 4 + (gsize) count * 12;
	*state_size = size - 4 - (gsize) count * 12;
	return TRUE;
}

/* contacts_mark:
 * The first u32 of a block of at least four bytes. */
static guint32
contacts_mark (const guint8 *data)
{
	return (guint32) data[0] | ((guint32) data[1] << 8) | ((guint32) data[2] << 16) | ((guint32) data[3] << 24);
}

/* contacts_check:
 * Whether a contacts block is well formed for @n_pieces pieces: with
 * @queued (version 4) its mark, then its chunk list, and the contact
 * state by the dynamics world's own checker for the pieces and the
 * listed chunk bodies. Touches nothing. */
static gboolean
contacts_check (const guint8 *data,
                gsize         size,
                guint         n_pieces,
                gboolean      queued)
{
	g_autoptr(GArray)  statics = g_array_new (FALSE, FALSE, sizeof (gint64));
	const guint8      *state = NULL;
	gsize              state_size = 0;

	if (queued)
	{
		/* version 4: the mark, then the version 3 layout */
		if (size < 4 || contacts_mark (data) != SNAPSHOT_QUEUED_MARK)
			return FALSE;
		data += 4;
		size -= 4;
	}
	return contacts_split (data, size, statics, &state, &state_size) &&
	       lrg_dyn_check_contact_state (state, state_size, n_pieces + statics->len);
}

/* snapshot_load_contacts:
 * Puts a checked contacts block on the pieces in flight; they must be
 * the @n_pieces pieces it was saved for, at their exact poses, with
 * their velocities and rest. This side's list is made the way the
 * sender made its own; when the two do not name the same chunk bodies
 * the snapshot is still good and the pieces start cold, as after a
 * version 2 block: one side's collider is in immediate mode and the
 * other's is not, or a chunk has geometry on one side only. %TRUE too
 * when there is nothing to do (no bytes, no dynamics world).
 *
 * @queued: the block is version 4 (it starts with the mark and lists a
 * queued collider's bodies); the caller has brought this side's queued
 * colliders up to date and says with @mine_queued whether there is one. */
static gboolean
snapshot_load_contacts (LrgVoxelDestructible *self,
                        const guint8         *data,
                        gsize                 size,
                        guint                 n_pieces,
                        gboolean              queued,
                        gboolean              mine_queued)
{
	g_autoptr(GArray)  theirs = g_array_new (FALSE, FALSE, sizeof (gint64));
	g_autoptr(GArray)  mine = g_array_new (FALSE, FALSE, sizeof (gint64));
	g_autoptr(GArray)  ids = NULL;
	const guint8      *state = NULL;
	gsize              state_size = 0;

	if (self->dynamics == NULL || data == NULL || size == 0)
		return TRUE;
	if (queued)
	{
		if (size < 4 || contacts_mark (data) != SNAPSHOT_QUEUED_MARK)
			return FALSE;
		data += 4;
		size -= 4;
	}
	if (self->debris->len != n_pieces || !contacts_split (data, size, theirs, &state, &state_size))
		return FALSE;
	if (queued && !mine_queued)
	{
		lrg_debug (LRG_LOG_DOMAIN_DESTRUCTION, "voxel destruction snapshot: the sender's collider is in the default mode "
		           "and this side's is not; the pieces start without their contact state");
		return TRUE;
	}
	ids = snapshot_contact_bodies (self, mine, queued);
	if (mine->len != theirs->len ||
	    (mine->len > 0 && memcmp (mine->data, theirs->data, (gsize) mine->len * sizeof (gint64)) != 0))
	{
		lrg_debug (LRG_LOG_DOMAIN_DESTRUCTION, "voxel destruction snapshot: the chunk bodies differ (%u here, %u there); "
		           "the pieces start without their contact state", mine->len, theirs->len);
		return TRUE;
	}
	return lrg_dyn_load_contact_state (self->dynamics, (const guint *) (gpointer) ids->data, ids->len, state, state_size,
	                                   NULL, NULL, NULL, NULL);
}

/* snapshot_write_tail:
 * The pieces in flight, in the order the own state lists them, the
 * contacts block when the version has one (@contacts not %NULL: version
 * 3), and the checksum that ends every version of the block. */
static void
snapshot_write_tail (LrgVoxelDestructible *self,
                     LrgStateBuffer       *buffer,
                     GByteArray           *contacts)
{
	const guint8 *data;
	gsize         size = 0;
	guint         i;
	guint         k;

	lrg_state_buffer_write_uint32 (buffer, self->dynamics != NULL ? self->debris->len : 0);
	for (i = 0; self->dynamics != NULL && i < self->debris->len; i++)
	{
		Debris *db = &g_array_index (self->debris, Debris, i);
		gfloat  pose[7] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };

		lrg_dyn_get_body_exact_pose (self->dynamics, lrg_voxel_body_get_body_id (db->body), pose, pose + 3);
		for (k = 0; k < 7; k++)
			lrg_state_buffer_write_float (buffer, pose[k]);
	}
	if (contacts != NULL)
		lrg_state_buffer_write_data (buffer, contacts->data, contacts->len);
	data = lrg_state_buffer_get_data (buffer, &size);
	lrg_state_buffer_write_uint64 (buffer, snapshot_fnv1a (data, size));
}

/* snapshot_save_v1:
 * The 0.18.0 block: the own state and the voxel world's whole state.
 * Only written now to undo a refused version 1 load, which replaces
 * chunks all over the world. */
static GBytes *
snapshot_save_v1 (LrgVoxelDestructible *self)
{
	g_autoptr(LrgStateBuffer)  buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)          own = stateful_bytes (LRG_SIM_STATEFUL (self));
	g_autoptr(GBytes)          voxels = stateful_bytes (LRG_SIM_STATEFUL (self->world));
	const guint8              *data;
	gsize                      size = 0;

	lrg_state_buffer_write_uint32 (buffer, SNAPSHOT_MAGIC);
	lrg_state_buffer_write_uint32 (buffer, SNAPSHOT_VERSION_1);
	data = g_bytes_get_data (own, &size);
	lrg_state_buffer_write_data (buffer, data, size);
	data = g_bytes_get_data (voxels, &size);
	lrg_state_buffer_write_data (buffer, data, size);
	snapshot_write_tail (self, buffer, NULL);
	return lrg_state_buffer_to_bytes (buffer);
}

/* adopt_modified:
 * After a state load the world's edits cannot be told apart (see "Edited
 * chunks"): every chunk the world marks modified joins the set, without
 * a baseline. Once, at the next snapshot, when the world's state is
 * surely loaded too (the two are loaded in no fixed order). */
static void
adopt_modified (LrgVoxelDestructible *self)
{
	g_autoptr(GArray) coords = NULL;
	guint             i;

	if (!self->widen)
		return;
	self->widen = FALSE;
	coords = lrg_voxel_world_get_modified_chunks (self->world);
	for (i = 0; i + 2 < coords->len; i += 3)
	{
		gint64 key = lrg_voxel_chunk_key (g_array_index (coords, gint, i), g_array_index (coords, gint, i + 1),
		                                  g_array_index (coords, gint, i + 2));

		if (!g_hash_table_contains (self->edited, &key))
			edited_add (self, key, NULL);
	}
	self->edited_last_valid = FALSE;
}

/* snapshot_save:
 * The block as it is written now: version 2, 3 or 4 (see
 * snapshot_save_contacts(), also for @exact). */
static GBytes *
snapshot_save (LrgVoxelDestructible *self,
               gboolean              exact)
{
	g_autoptr(LrgStateBuffer)  buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)  chunks = lrg_state_buffer_new ();
	g_autoptr(GBytes)          own = stateful_bytes (LRG_SIM_STATEFUL (self));
	g_autoptr(GByteArray)      contacts = NULL;
	g_autoptr(GArray)          keys = NULL;
	const guint8              *data;
	gsize                      size = 0;
	guint32                    version = SNAPSHOT_VERSION;
	guint                      i;

	adopt_modified (self);
	/* after the set is what it will be saved as: the block lists chunk
	 * bodies by it */
	contacts = snapshot_save_contacts (self, exact, &version);
	lrg_state_buffer_write_uint32 (buffer, SNAPSHOT_MAGIC);
	/* version 3 or 4 exactly when there is a contact state to carry;
	 * without one the block is the version 2 block, byte for byte */
	lrg_state_buffer_write_uint32 (buffer, version);
	data = g_bytes_get_data (own, &size);
	lrg_state_buffer_write_data (buffer, data, size);

	/* the chunks this object has edited: at their baseline, or as they
	 * are now */
	keys = edited_keys (self);
	lrg_state_buffer_write_uint32 (chunks, keys->len);
	for (i = 0; i < keys->len; i++)
	{
		gint64  key = g_array_index (keys, gint64, i);
		Edited *e = g_hash_table_lookup (self->edited, &key);
		GBytes *now = edited_now (self, key, e);
		gint    c[3];

		lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
		lrg_state_buffer_write_int32 (chunks, c[0]);
		lrg_state_buffer_write_int32 (chunks, c[1]);
		lrg_state_buffer_write_int32 (chunks, c[2]);
		if (e->baseline != NULL && g_bytes_equal (e->baseline, now))
			lrg_state_buffer_write_uint8 (chunks, CHUNK_KIND_BASELINE);
		else
		{
			lrg_state_buffer_write_uint8 (chunks, e->baseline != NULL ? CHUNK_KIND_CONTENT : CHUNK_KIND_NO_BASELINE);
			data = g_bytes_get_data (now, &size);
			lrg_state_buffer_write_data (chunks, data, size);
		}
	}
	data = lrg_state_buffer_get_data (chunks, &size);
	lrg_state_buffer_write_data (buffer, data, size);
	snapshot_write_tail (self, buffer, version != SNAPSHOT_VERSION ? contacts : NULL);
	return lrg_state_buffer_to_bytes (buffer);
}

static GBytes *
vd_save_snapshot (LrgDestructible *d)
{
	LrgVoxelDestructible *self = LRG_VOXEL_DESTRUCTIBLE (d);

	return snapshot_save (self, self->exact_snapshots);
}

/* SetCopy:
 * The edited set as it was before a load, to put back exactly when the
 * load is refused after it began (baselines are shared, not copied). */
typedef struct
{
	GArray    *keys;        /* gint64 */
	GPtrArray *baselines;   /* GBytes* or NULL */
	gboolean   widen;
} SetCopy;

static SetCopy *
set_copy_new (LrgVoxelDestructible *self)
{
	SetCopy *copy = g_new0 (SetCopy, 1);
	guint    i;

	copy->keys = edited_keys (self);
	copy->baselines = g_ptr_array_new ();
	copy->widen = self->widen;
	for (i = 0; i < copy->keys->len; i++)
	{
		Edited *e = g_hash_table_lookup (self->edited, &g_array_index (copy->keys, gint64, i));

		g_ptr_array_add (copy->baselines, e->baseline != NULL ? g_bytes_ref (e->baseline) : NULL);
	}
	return copy;
}

static void
set_copy_free (SetCopy *copy)
{
	guint i;

	if (copy == NULL)
		return;
	for (i = 0; i < copy->baselines->len; i++)
		if (g_ptr_array_index (copy->baselines, i) != NULL)
			g_bytes_unref (g_ptr_array_index (copy->baselines, i));
	g_ptr_array_unref (copy->baselines);
	g_array_unref (copy->keys);
	g_free (copy);
}

/* set_copy_restore:
 * The set is again what it was (the chunks' content is the undo
 * snapshot's business). */
static void
set_copy_restore (LrgVoxelDestructible *self,
                  SetCopy              *copy)
{
	guint i;

	g_hash_table_remove_all (self->edited);
	for (i = 0; i < copy->keys->len; i++)
	{
		GBytes *baseline = g_ptr_array_index (copy->baselines, i);

		edited_add (self, g_array_index (copy->keys, gint64, i), baseline != NULL ? g_bytes_ref (baseline) : NULL);
	}
	self->widen = copy->widen;
	self->edited_last_valid = FALSE;
}

static gboolean snapshot_load (LrgVoxelDestructible *self, GBytes *bytes, gboolean guarded, GError **error);

/* snapshot_undo:
 * Puts back what a refused load changed: the voxels, state, poses (and,
 * in a version 3 block, the pieces' contact state) from the snapshot
 * taken before it (loaded unguarded), then the set. @contacts is the
 * contact state taken beside an undo block that has none of its own
 * (version 1), or %NULL. */
static void
snapshot_undo (LrgVoxelDestructible *self,
               GBytes               *undo,
               SetCopy              *copy,
               GByteArray           *contacts)
{
	if (undo == NULL)
		return;
	snapshot_load (self, undo, FALSE, NULL);
	set_copy_restore (self, copy);
	/* with the set back: the block lists chunk bodies by it */
	if (contacts != NULL && contacts->len > 0)
		snapshot_load_contacts (self, contacts->data, contacts->len, self->debris->len, FALSE, FALSE);
}

/* snapshot_read_poses:
 * The pose list and what follows it to the end of the block: a count
 * that fits what is left (exactly, before version 3), finite centres,
 * rotations up to rounding; with @contacts (version 3) the contacts
 * block, checked by the dynamics world's own checker for that many
 * bodies, so that a block that passes cannot fail to load later (an
 * empty one is "no contact state"); then the checksum field and nothing
 * after it. Returns the poses (7 floats each; never %NULL on success). */
static gfloat *
snapshot_read_poses (LrgStateBuffer  *buffer,
                     guint32         *n_poses,
                     GBytes         **contacts,
                     gboolean         queued)
{
	g_autofree gfloat *poses = NULL;
	guint              i;
	guint              k;

	*n_poses = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, NULL))
		return NULL;
	if (contacts == NULL
	        ? lrg_state_buffer_get_remaining (buffer) != (gsize) *n_poses * SNAPSHOT_POSE_BYTES + 8
	        : (lrg_state_buffer_get_remaining (buffer) < 4 + 8 ||
	           (lrg_state_buffer_get_remaining (buffer) - 4 - 8) / SNAPSHOT_POSE_BYTES < *n_poses))
		return NULL;
	poses = g_new0 (gfloat, 7 * (gsize) MAX (*n_poses, 1u));
	for (i = 0; i < *n_poses; i++)
	{
		gdouble length2 = 0.0;

		for (k = 0; k < 7; k++)
			poses[7 * i + k] = lrg_state_buffer_read_float (buffer);
		for (k = 3; k < 7; k++)
			length2 += (gdouble) poses[7 * i + k] * poses[7 * i + k];
		/* finite, and a rotation up to rounding (NaN fails both tests) */
		if (!isfinite (poses[7 * i]) || !isfinite (poses[7 * i + 1]) || !isfinite (poses[7 * i + 2]) ||
		    !(length2 > 0.9995 && length2 < 1.0005))
			return NULL;
	}
	if (contacts != NULL)
	{
		g_autoptr(GBytes) block = lrg_state_buffer_read_data (buffer);
		const guint8     *data;
		gsize             size = 0;

		if (block == NULL || !lrg_state_buffer_check (buffer, NULL))
			return NULL;
		data = g_bytes_get_data (block, &size);
		/* a version 4 block always has its mark; an empty version 3 block
		 * is "no contact state" */
		if (queued ? !contacts_check (data, size, *n_poses, TRUE)
		           : (size > 0 && !contacts_check (data, size, *n_poses, FALSE)))
			return NULL;
		*contacts = g_steal_pointer (&block);
	}
	(void) lrg_state_buffer_read_uint64 (buffer);
	if (!lrg_state_buffer_check (buffer, NULL) || lrg_state_buffer_get_remaining (buffer) != 0)
		return NULL;
	return g_steal_pointer (&poses);
}

/* snapshot_apply_poses:
 * The exact poses: one per rebuilt piece, in order, within rounding of
 * the pose the state just gave it (a pose list that does not belong to
 * this state is refused). */
static gboolean
snapshot_apply_poses (LrgVoxelDestructible *self,
                      const gfloat         *poses,
                      guint32               n_poses)
{
	guint i;
	guint k;

	if (self->dynamics == NULL)
		return TRUE;
	if (n_poses != self->debris->len)
		return FALSE;
	for (i = 0; i < n_poses; i++)
	{
		Debris       *db = &g_array_index (self->debris, Debris, i);
		guint         id = lrg_voxel_body_get_body_id (db->body);
		const gfloat *want = poses + 7 * i;
		gfloat        now[7];
		gfloat        tolerance;
		guint         quiet = 0;
		gboolean      sleeping = FALSE;
		gboolean      frozen = FALSE;

		if (!lrg_dyn_get_body_exact_pose (self->dynamics, id, now, now + 3))
			return FALSE;
		tolerance = 1.0e-3f * (1.0f + fabsf (now[0]) + fabsf (now[1]) + fabsf (now[2]));
		for (k = 0; k < 3; k++)
			if (!(fabsf (want[k] - now[k]) <= tolerance))
				return FALSE;
		for (k = 3; k < 7; k++)
			if (!(fabsf (want[k] - now[k]) <= 1.0e-3f))
				return FALSE;
		/* the rest the state gave the body survives the exact pose */
		lrg_dyn_get_body_rest (self->dynamics, id, &quiet, &sleeping, &frozen);
		if (!lrg_dyn_set_body_exact_pose (self->dynamics, id, want, want + 3))
			return FALSE;
		lrg_dyn_set_body_rest (self->dynamics, id, quiet, sleeping, frozen);
		lrg_voxel_body_sync (db->body);
	}
	return TRUE;
}

/* snapshot_load_v1:
 * A 0.18.0 block, loaded as 0.18.0 loaded it: the voxel world's whole
 * state through the world's own loader (which puts every chunk this
 * side edited and the block does not have back to its original), then
 * the own state, then the poses. @buffer stands after the version. */
static gboolean
snapshot_load_v1 (LrgVoxelDestructible  *self,
                  LrgStateBuffer        *buffer,
                  gboolean               guarded,
                  GError               **error)
{
	g_autoptr(LrgStateBuffer)  own_buffer = NULL;
	g_autoptr(LrgStateBuffer)  voxel_buffer = NULL;
	g_autoptr(GBytes)          own = NULL;
	g_autoptr(GBytes)          voxels = NULL;
	g_autoptr(GBytes)          undo = NULL;
	g_autoptr(GByteArray)      undo_contacts = NULL;
	g_autofree gfloat         *poses = NULL;
	SetCopy                   *copy = NULL;
	guint32                    n_poses = 0;
	guint32                    undo_version = 0;

	own = lrg_state_buffer_read_data (buffer);
	voxels = lrg_state_buffer_read_data (buffer);
	if (own == NULL || voxels == NULL)
		goto corrupt;
	poses = snapshot_read_poses (buffer, &n_poses, NULL, FALSE);
	if (poses == NULL)
		goto corrupt;

	if (guarded)
	{
		/* the version 1 undo block has no contacts block: the contact
		 * state of the pieces of now is kept beside it */
		undo = snapshot_save_v1 (self);
		undo_contacts = snapshot_save_contacts (self, FALSE, &undo_version);
		copy = set_copy_new (self);
	}
	voxel_buffer = lrg_state_buffer_new_from_bytes (voxels);
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->world), voxel_buffer, error))
	{
		set_copy_free (copy);
		return FALSE;
	}
	own_buffer = lrg_state_buffer_new_from_bytes (own);
	if (!load_state_core (self, own_buffer, error))
	{
		snapshot_undo (self, undo, copy, undo_contacts);
		set_copy_free (copy);
		return FALSE;
	}
	if (!snapshot_apply_poses (self, poses, n_poses))
	{
		snapshot_undo (self, undo, copy, undo_contacts);
		set_copy_free (copy);
		goto corrupt;
	}
	/* whose edits the world's chunks are is no longer known */
	self->widen = TRUE;
	set_copy_free (copy);
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "voxel destruction snapshot is invalid or truncated");
	return FALSE;
}

/* ChunkRecord:
 * One validated record of a version 2 chunk block. */
typedef struct
{
	gint64  key;
	guint   kind;
	GBytes *content;   /* kinds 1 and 2 */
} ChunkRecord;

static void
chunk_record_clear (gpointer data)
{
	ChunkRecord *record = data;

	g_clear_pointer (&record->content, g_bytes_unref);
}

/* snapshot_read_chunks:
 * Reads and validates a whole chunk block before anything is touched:
 * a count that the block can hold, chunk coordinates the world can key,
 * in strictly rising (z, y, x) order (so none twice), a known kind, and
 * content that decodes against this world's block registry and fills a
 * chunk exactly. Nothing may follow the last record. */
static GArray *
snapshot_read_chunks (LrgVoxelDestructible *self,
                      GBytes               *block)
{
	g_autoptr(LrgStateBuffer)        buffer = lrg_state_buffer_new_from_bytes (block);
	g_autoptr(GArray)                records = g_array_new (FALSE, TRUE, sizeof (ChunkRecord));
	g_autofree LrgVoxelChunkContent *scratch = g_new (LrgVoxelChunkContent, 1);
	guint                            blocks = lrg_voxel_block_registry_get_count (lrg_voxel_world_get_registry (self->world));
	guint32                          count = lrg_state_buffer_read_uint32 (buffer);
	guint32                          i;

	g_array_set_clear_func (records, chunk_record_clear);
	if (!lrg_state_buffer_check (buffer, NULL) || count > SNAPSHOT_MAX_CHUNKS ||
	    (gsize) count * SNAPSHOT_CHUNK_MIN_BYTES > lrg_state_buffer_get_remaining (buffer))
		return NULL;
	for (i = 0; i < count; i++)
	{
		ChunkRecord record;
		gint32      c[3];

		memset (&record, 0, sizeof record);
		c[0] = lrg_state_buffer_read_int32 (buffer);
		c[1] = lrg_state_buffer_read_int32 (buffer);
		c[2] = lrg_state_buffer_read_int32 (buffer);
		record.kind = lrg_state_buffer_read_uint8 (buffer);
		if (!lrg_state_buffer_check (buffer, NULL) || !lrg_voxel_chunk_coord_is_valid (c[0], c[1], c[2]) ||
		    record.kind > CHUNK_KIND_NO_BASELINE)
			return NULL;
		record.key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
		if (i > 0 && compare_chunk_keys (&g_array_index (records, ChunkRecord, i - 1).key, &record.key) >= 0)
			return NULL;
		if (record.kind != CHUNK_KIND_BASELINE)
		{
			g_autoptr(GBytes) content = lrg_state_buffer_read_data (buffer);
			const guint8     *data;
			gsize             size = 0;

			if (content == NULL || !lrg_state_buffer_check (buffer, NULL))
				return NULL;
			data = g_bytes_get_data (content, &size);
			if (!lrg_voxel_chunk_content_decode (data, size, blocks, scratch))
				return NULL;
			record.content = g_steal_pointer (&content);
		}
		g_array_append_val (records, record);
	}
	if (lrg_state_buffer_get_remaining (buffer) != 0)
		return NULL;
	return g_steal_pointer (&records);
}

/* snapshot_apply_chunks:
 * The validated records go into the world, as one batch of edits (see
 * the block comment for the four cases). Returns the cells changed. */
static guint
snapshot_apply_chunks (LrgVoxelDestructible *self,
                       GArray               *records)
{
	g_autoptr(GHashTable) named = g_hash_table_new (g_int64_hash, g_int64_equal);
	g_autoptr(GArray)     mine = edited_keys (self);
	guint                 changed = 0;
	guint                 i;

	for (i = 0; i < records->len; i++)
		g_hash_table_add (named, &g_array_index (records, ChunkRecord, i).key);

	lrg_voxel_world_begin_batch (self->world);
	/* edited here, not named there: back to the baseline and out of the
	 * set (a chunk adopted without a baseline can only leave the set) */
	for (i = 0; i < mine->len; i++)
	{
		gint64  key = g_array_index (mine, gint64, i);
		Edited *e;

		if (g_hash_table_contains (named, &key))
			continue;
		e = g_hash_table_lookup (self->edited, &key);
		if (e->baseline != NULL)
			changed += apply_bytes (self, key, e->baseline);
		g_hash_table_remove (self->edited, &key);
	}
	/* the named chunks, in order */
	for (i = 0; i < records->len; i++)
	{
		ChunkRecord *record = &g_array_index (records, ChunkRecord, i);
		Edited      *e = g_hash_table_lookup (self->edited, &record->key);
		gboolean     had = e != NULL;

		if (!had)
		{
			/* joins the set as the sender has it: with what the chunk
			 * holds here as its baseline, or without one */
			if (record->kind == CHUNK_KIND_NO_BASELINE)
				e = edited_add (self, record->key, NULL);
			else
				e = track_chunk (self, record->key);
		}
		if (record->kind == CHUNK_KIND_BASELINE)
		{
			/* whole again; a chunk this side never edited already is */
			if (had && e->baseline != NULL)
				changed += apply_bytes (self, record->key, e->baseline);
		}
		else
		{
			g_autofree LrgVoxelChunkContent *content = g_new (LrgVoxelChunkContent, 1);
			gsize                            size = 0;
			const guint8                    *data = g_bytes_get_data (record->content, &size);
			gint                             c[3];

			/* validated by snapshot_read_chunks(); the registry bound was
			 * checked there */
			if (lrg_voxel_chunk_content_decode (data, size, LRG_VOXEL_MAX_ID + 1, content))
			{
				lrg_voxel_chunk_key_unpack (record->key, &c[0], &c[1], &c[2]);
				changed += lrg_voxel_chunk_content_apply (self->world, c[0], c[1], c[2], content);
			}
		}
	}
	lrg_voxel_world_end_batch (self->world);
	self->edited_last_valid = FALSE;
	return changed;
}

/* snapshot_load_v2:
 * A 0.18.1 block (@version 2), a 0.24.1 block (3: the same and a
 * contacts block) or a 0.25.1 block (4: the contacts block starts with
 * the queued mark). @buffer stands after the version. */
static gboolean
snapshot_load_v2 (LrgVoxelDestructible  *self,
                  LrgStateBuffer        *buffer,
                  guint32                version,
                  gboolean               guarded,
                  GError               **error)
{
	gboolean                   with_contacts = version >= SNAPSHOT_VERSION_3;
	gboolean                   queued = version == SNAPSHOT_VERSION_4 && self->dynamics != NULL;
	gboolean                   mine_queued = FALSE;
	g_autoptr(LrgStateBuffer)  own_buffer = NULL;
	g_autoptr(GBytes)          own = NULL;
	g_autoptr(GBytes)          block = NULL;
	g_autoptr(GBytes)          contacts = NULL;
	g_autoptr(GBytes)          undo = NULL;
	g_autoptr(GArray)          records = NULL;
	g_autofree gfloat         *poses = NULL;
	SetCopy                   *copy = NULL;
	guint32                    n_poses = 0;

	/* 1. everything is read and validated; nothing is touched yet */
	own = lrg_state_buffer_read_data (buffer);
	block = lrg_state_buffer_read_data (buffer);
	if (own == NULL || block == NULL)
		goto corrupt;
	poses = snapshot_read_poses (buffer, &n_poses, with_contacts ? &contacts : NULL, version == SNAPSHOT_VERSION_4);
	if (poses == NULL)
		goto corrupt;
	records = snapshot_read_chunks (self, block);
	if (records == NULL)
		goto corrupt;

	/* 2. the voxels first (the pieces in flight are already out of the
	 *    world in the chunks about to go in). A version 4 block (the
	 *    sender's collider is in the default mode and was brought up to
	 *    date by the save): this side's default-mode collider is brought
	 *    up to date before (what waits is built, and from here on it
	 *    keeps unchanged bodies) and again after the chunks went in, so
	 *    that the chunks this load changes have their new bodies, and
	 *    every other chunk the body it had, when the contact state goes
	 *    in. Versions 2 and 3 touch no collider, as ever. The copy kept
	 *    to undo is the 0.24.1 form, which touches none either. */
	if (queued)
		lrg_voxel_collider_prepare_snapshot (self->dynamics, self->world, TRUE);
	if (guarded)
	{
		undo = snapshot_save (self, FALSE);
		copy = set_copy_new (self);
	}
	snapshot_apply_chunks (self, records);
	if (queued)
		mine_queued = lrg_voxel_collider_prepare_snapshot (self->dynamics, self->world, TRUE) ==
		              LRG_VOXEL_COLLIDER_BODIES_QUEUED;

	/* 3. then the own state (damage map, pieces in flight). It is
	 *    all-or-nothing itself; when it refuses, everything goes back */
	own_buffer = lrg_state_buffer_new_from_bytes (own);
	if (!load_state_core (self, own_buffer, error))
	{
		snapshot_undo (self, undo, copy, NULL);
		set_copy_free (copy);
		return FALSE;
	}

	/* 4. the exact poses */
	if (!snapshot_apply_poses (self, poses, n_poses))
	{
		snapshot_undo (self, undo, copy, NULL);
		set_copy_free (copy);
		goto corrupt;
	}

	/* 5. the contact state (versions 3 and 4), last: every piece is where
	 *    it was and rests as it did, so the manifolds find the bodies
	 *    they were saved with. What the pieces lie on is in place too:
	 *    an immediate-mode collider rebuilt the chunks of step 2 inside
	 *    their notification, one in the default mode was brought up to
	 *    date right after them (a chunk body rebuilt after this would
	 *    drop the manifolds on it). The block passed the dynamics
	 *    world's checker in step 1; what can still refuse it is a list
	 *    that is not this state's (another number of pieces) */
	if (contacts != NULL)
	{
		gsize         size = 0;
		const guint8 *data = g_bytes_get_data (contacts, &size);

		if (!snapshot_load_contacts (self, data, size, n_poses, version == SNAPSHOT_VERSION_4, mine_queued))
		{
			snapshot_undo (self, undo, copy, NULL);
			set_copy_free (copy);
			goto corrupt;
		}
	}
	/* the set is the snapshot's now: nothing is left to adopt */
	self->widen = FALSE;
	set_copy_free (copy);
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "voxel destruction snapshot is invalid or truncated");
	return FALSE;
}

/* snapshot_load:
 * The loader. With @guarded the state of now is kept as a snapshot of
 * its own first and put back when the load fails after it began to
 * change things, so that a refused snapshot changes nothing; the undo
 * itself runs unguarded. */
static gboolean
snapshot_load (LrgVoxelDestructible  *self,
               GBytes                *bytes,
               gboolean               guarded,
               GError               **error)
{
	g_autoptr(LrgStateBuffer)  buffer = NULL;
	const guint8              *data;
	gsize                      size = 0;
	guint32                    magic;
	guint32                    version;
	guint64                    sum = 0;
	guint                      i;

	/* the checksum over all of it first: damage and truncation stop
	 * here, before a single field is believed */
	data = g_bytes_get_data (bytes, &size);
	if (data == NULL || size < 28)
		goto corrupt;
	for (i = 0; i < 8; i++)
		sum |= (guint64) data[size - 8 + i] << (8 * i);
	if (sum != snapshot_fnv1a (data, size - 8))
		goto corrupt;
	buffer = lrg_state_buffer_new_from_bytes (bytes);
	magic = lrg_state_buffer_read_uint32 (buffer);
	version = lrg_state_buffer_read_uint32 (buffer);
	if (magic != SNAPSHOT_MAGIC)
		goto corrupt;
	if (version == SNAPSHOT_VERSION_4 || version == SNAPSHOT_VERSION_3 || version == SNAPSHOT_VERSION)
		return snapshot_load_v2 (self, buffer, version, guarded, error);
	if (version == SNAPSHOT_VERSION_1)
		return snapshot_load_v1 (self, buffer, guarded, error);

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "voxel destruction snapshot is invalid or truncated");
	return FALSE;
}

static gboolean
vd_load_snapshot (LrgDestructible  *d,
                  GBytes           *bytes,
                  GError          **error)
{
	return snapshot_load (LRG_VOXEL_DESTRUCTIBLE (d), bytes, TRUE, error);
}

/* ==========================================================================
 * Edited chunks: public
 * ========================================================================== */

guint
lrg_voxel_destructible_get_edited_chunk_count (LrgVoxelDestructible *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), 0);
	return g_hash_table_size (self->edited);
}

GArray *
lrg_voxel_destructible_get_edited_chunks (LrgVoxelDestructible *self)
{
	g_autoptr(GArray) keys = NULL;
	GArray           *coords;
	guint             i;

	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), NULL);
	keys = edited_keys (self);
	coords = g_array_sized_new (FALSE, FALSE, sizeof (gint), keys->len * 3);
	for (i = 0; i < keys->len; i++)
	{
		gint c[3];

		lrg_voxel_chunk_key_unpack (g_array_index (keys, gint64, i), &c[0], &c[1], &c[2]);
		g_array_append_vals (coords, c, 3);
	}
	return coords;
}

guint
lrg_voxel_destructible_restore_voxels (LrgVoxelDestructible *self)
{
	g_autoptr(GArray) keys = NULL;
	guint             restored = 0;
	guint             i;

	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (self), 0);
	keys = edited_keys (self);
	lrg_voxel_world_begin_batch (self->world);
	for (i = 0; i < keys->len; i++)
	{
		gint64  key = g_array_index (keys, gint64, i);
		Edited *e = g_hash_table_lookup (self->edited, &key);

		if (e->baseline != NULL && apply_bytes (self, key, e->baseline) > 0)
			restored++;
	}
	lrg_voxel_world_end_batch (self->world);
	return restored;
}
