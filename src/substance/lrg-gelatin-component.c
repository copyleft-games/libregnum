/* lrg-gelatin-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is seen are five meshes: the block, whose skin follows the hollows; the hollows while
 * they are open; the torn tracks that stay; the bullets, and the pieces of them.  All that is
 * inside is drawn as solid, for glass shows only what is solid behind it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-surface-component.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "../graphics/lrg-material.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../replay/lrg-sim-stateful.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-gelatin-component.h"

#define ROUND  (36u)       /* corners of a hollow */
#define FINS   (5u)        /* tears that go out from a track */
#define SKIN   (0.012)     /* m between two points of the skin of the block */
#define SEEN   (0.0035)    /* m that a hollow has to be wide */

enum { LOOK_BLOCK, LOOK_HOLLOWS, LOOK_TRACKS, LOOK_BULLETS, LOOK_LEAD, N_LOOKS };

struct _LrgGelatinComponent
{
	LrgComponent              parent_instance;
	gfloat                    size[3];
	gboolean                  swells;
	LrgGelatin               *gelatin;
	LrgEntity3D              *looks[N_LOOKS];
	LrgMeshRendererComponent *meshes[N_LOOKS];
	guint                     shown;        /* tracks that are drawn */
	gboolean                  moved;        /* it was swollen the last time */
	gboolean                  stale;
	gchar                    *save_id;
};

static void lrg_gelatin_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGelatinComponent, lrg_gelatin_component, LRG_TYPE_COMPONENT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_gelatin_component_saveable_init))

enum { PROP_0, PROP_SIZE_X, PROP_SIZE_Y, PROP_SIZE_Z, PROP_SWELLS, PROP_TRACKS, N_PROPS };
enum { SIGNAL_SHOT, N_SIGNALS };

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

/* ==========================================================================
 * Meshes
 * ========================================================================== */

typedef struct
{
	GArray *points;       /* gfloat */
	GArray *corners;      /* guint32 */
} Build;

static void
build_init (Build *build)
{
	build->points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	build->corners = g_array_new (FALSE, FALSE, sizeof (guint32));
}

static guint32
add_point (Build        *build,
           const gfloat *at)
{
	g_array_append_vals (build->points, at, 3);
	return build->points->len / 3u - 1u;
}

static void
add_triangle (Build  *build,
              guint32 a,
              guint32 b,
              guint32 c)
{
	const guint32 all[3] = { a, b, c };

	g_array_append_vals (build->corners, all, 3);
}

/* the mesh of @build, which is freed; NULL when there is nothing in it */
static LrgMeshData *
build_end (Build   *build,
           gboolean smooth)
{
	LrgMeshData *mesh = NULL;

	if (build->corners->len > 0)
		mesh = lrg_mesh_data_new_from_triangles ((const gfloat *) (gpointer) build->points->data, build->points->len, (const guint32 *) (gpointer) build->corners->data,
		                                         build->corners->len, NULL);
	if (mesh != NULL)
		lrg_mesh_data_compute_normals (mesh, smooth ? 60.0f : 0.0f);
	g_array_unref (build->points);
	g_array_unref (build->corners);
	return mesh;
}

/* two directions across @way */
static void
find_sides (const gdouble *way,
            gdouble       *a,
            gdouble       *b)
{
	const gdouble any[3] = { fabs (way[1]) < 0.9 ? 0.0 : 1.0, fabs (way[1]) < 0.9 ? 1.0 : 0.0, 0.0 };
	gdouble       size;
	guint         k;

	a[0] = way[1] * any[2] - way[2] * any[1];
	a[1] = way[2] * any[0] - way[0] * any[2];
	a[2] = way[0] * any[1] - way[1] * any[0];
	size = sqrt (a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
	for (k = 0; k < 3; k++)
		a[k] /= size;
	b[0] = way[1] * a[2] - way[2] * a[1];
	b[1] = way[2] * a[0] - way[0] * a[2];
	b[2] = way[0] * a[1] - way[1] * a[0];
}

/* the skin of the block at @time: each of its points where the hollows push it */
static LrgMeshData *
make_block (LrgGelatinComponent *self,
            gdouble              time)
{
	Build build;
	guint axis, side, i, k, c;

	build_init (&build);
	for (axis = 0; axis < 3u; axis++)
		for (side = 0; side < 2u; side++)
		{
			const guint   u = (axis + 1u) % 3u, v = (axis + 2u) % 3u;
			const guint   nu = self->swells ? MAX ((guint) ((gdouble) self->size[u] / SKIN), 1u) : 1u;
			const guint   nv = self->swells ? MAX ((guint) ((gdouble) self->size[v] / SKIN), 1u) : 1u;
			const guint32 first = build.points->len / 3u;

			for (i = 0; i <= nu; i++)
				for (k = 0; k <= nv; k++)
				{
					gdouble p[3];
					gfloat  at[3];

					p[axis] = (side == 0 ? -0.5 : 0.5) * (gdouble) self->size[axis];
					p[u] = ((gdouble) i / nu - 0.5) * (gdouble) self->size[u];
					p[v] = ((gdouble) k / nv - 0.5) * (gdouble) self->size[v];
					lrg_gelatin_displace (self->gelatin, time, p);
					for (c = 0; c < 3; c++)
						at[c] = (gfloat) p[c];
					(void) add_point (&build, at);
				}
			for (i = 0; i < nu; i++)
				for (k = 0; k < nv; k++)
				{
					const guint32 a = first + i * (nv + 1u) + k, b = a + nv + 1u;

					if (side == 1)
					{
						add_triangle (&build, a, b, b + 1u);
						add_triangle (&build, a, b + 1u, a + 1u);
					}
					else
					{
						add_triangle (&build, a, b + 1u, b);
						add_triangle (&build, a, a + 1u, b + 1u);
					}
				}
		}
	return build_end (&build, TRUE);
}

/* a tube with ends, of @n rings about the way of @track */
static void
add_tube (Build                 *build,
          const LrgGelatinTrack *track,
          const gdouble         *depth,
          const gdouble         *radius,
          guint                  n,
          guint                  seed,
          gdouble                rough,
          gdouble                petals,
          gboolean               open)
{
	gdouble a[3], b[3];
	guint32 first = build->points->len / 3u;
	guint   i, r, k;

	if (n < 2u)
		return;
	find_sides (track->way, a, b);
	for (i = 0; i < n; i++)
		for (r = 0; r < ROUND; r++)
		{
			const gdouble angle = 2.0 * G_PI * r / ROUND;
			const gdouble wave = 1.0 + rough * ((gdouble) lrg_hash_unit (lrg_hash_2d (seed, (gint64) (i / 2u), (gint64) r)) - 0.5);
			/* six petals: the further out, the deeper the gaps between them */
			const gdouble gap = petals > 0.0 ? 1.0 - 0.42 * CLAMP (radius[i] / petals - 1.0, 0.0, 1.0) * pow (0.5 - 0.5 * cos (6.0 * angle), 3.0) : 1.0;
			gfloat        at[3];

			for (k = 0; k < 3; k++)
				at[k] = (gfloat) (track->from[k] + depth[i] * track->way[k] + radius[i] * wave * gap * (cos (angle) * a[k] + sin (angle) * b[k]));
			(void) add_point (build, at);
		}
	for (i = 0; i + 1u < n; i++)
		for (r = 0; r < ROUND; r++)
		{
			const guint32 p = first + i * ROUND + r, q = first + i * ROUND + (r + 1u) % ROUND;

			add_triangle (build, p, q, p + ROUND);
			add_triangle (build, q, q + ROUND, p + ROUND);
		}
	for (r = 1; r + 1u < ROUND; r++)
	{
		if (!open)
			add_triangle (build, first, first + r + 1u, first + r);
		add_triangle (build, first + (n - 1u) * ROUND, first + (n - 1u) * ROUND + r, first + (n - 1u) * ROUND + r + 1u);
	}
}

static LrgMeshData *
make_hollows (LrgGelatinComponent *self,
              gdouble              time)
{
	const guint n = lrg_gelatin_get_n_tracks (self->gelatin);
	Build       build;
	guint       t, i;

	build_init (&build);
	for (t = 0; t < n; t++)
	{
		g_autofree gdouble *depth = NULL;
		g_autofree gdouble *radius = NULL;
		LrgGelatinTrack     track;
		guint               some = 0;

		(void) lrg_gelatin_get_track (self->gelatin, t, &track);
		if (track.piece || track.n_samples == 0)
			continue;
		depth = g_new (gdouble, track.n_samples + 2u);
		radius = g_new (gdouble, track.n_samples + 2u);
		for (i = 0; i < track.n_samples; i++)
		{
			LrgGelatinSample sample;
			const gdouble    wide = lrg_gelatin_get_hollow (self->gelatin, t, i, time);

			(void) lrg_gelatin_get_sample (self->gelatin, t, i, &sample);
			depth[i + 1u] = sample.depth;
			radius[i + 1u] = wide > SEEN ? wide : 0.0;
			some += wide > SEEN;
		}
		if (some < 2u)
			continue;
		/* it is open to the outside in front */
		depth[0] = 0.0;
		radius[0] = radius[1];
		depth[track.n_samples + 1u] = track.depth;
		radius[track.n_samples + 1u] = track.through ? radius[track.n_samples] : 0.0;
		add_tube (&build, &track, depth, radius, track.n_samples + 2u, t, 0.10, 0.0, TRUE);
	}
	return build_end (&build, TRUE);
}

/* what stays: a way as wide as the bullet, and tears out from it where it was wide open */
static LrgMeshData *
make_tracks (LrgGelatinComponent *self,
             gdouble              time)
{
	const guint n = lrg_gelatin_get_n_tracks (self->gelatin);
	Build       build;
	guint       t, i, f, k;

	build_init (&build);
	for (t = 0; t < n; t++)
	{
		g_autofree gdouble *depth = NULL;
		g_autofree gdouble *radius = NULL;
		LrgGelatinTrack     track;
		gdouble             a[3], b[3];

		LrgGelatinSample    now;

		(void) lrg_gelatin_get_track (self->gelatin, t, &track);
		if (track.n_samples == 0 || time < track.time)
			continue;
		/* no further than the bullet is by now */
		if (lrg_gelatin_get_bullet (self->gelatin, t, time, &now) && now.depth < track.depth)
		{
			track.depth = now.depth;
			track.through = FALSE;
			for (i = 0; i < track.n_samples; i++)
			{
				LrgGelatinSample sample;

				(void) lrg_gelatin_get_sample (self->gelatin, t, i, &sample);
				if (sample.depth >= now.depth)
					break;
			}
			track.n_samples = i;
			if (i < 2u)
				continue;
		}
		find_sides (track.way, a, b);
		depth = g_new (gdouble, track.n_samples + 2u);
		radius = g_new (gdouble, track.n_samples + 2u);
		for (i = 0; i < track.n_samples; i++)
		{
			LrgGelatinSample sample;

			(void) lrg_gelatin_get_sample (self->gelatin, t, i, &sample);
			depth[i + 1u] = sample.depth;
			/* it closes behind the bullet but for a little */
			radius[i + 1u] = MAX (0.45 * sample.cut, 0.0004);
		}
		depth[0] = 0.0;
		radius[0] = 1.2 * radius[1];
		depth[track.n_samples + 1u] = track.depth;
		radius[track.n_samples + 1u] = track.through ? 1.3 * radius[track.n_samples] : 0.3 * radius[track.n_samples];
		add_tube (&build, &track, depth, radius, track.n_samples + 2u, t, 0.7, 0.0, FALSE);
		if (track.piece)
			continue;
		for (f = 0; f < FINS; f++)
		{
			const gdouble round = 2.0 * G_PI * (f + 0.7 * (gdouble) lrg_hash_unit (lrg_hash_2d (t, f, 5))) / FINS;
			guint32       before[2] = { 0, 0 };

			for (i = 0; i < track.n_samples; i++)
			{
				LrgGelatinSample sample;
				const gdouble    turn = round + 0.35 * ((gdouble) lrg_hash_unit (lrg_hash_2d (t * 31u + f, i / 3u, 9)) - 0.5);
				gfloat           near[3], far[3];
				guint32          now[2];
				gdouble          reach;

				(void) lrg_gelatin_get_sample (self->gelatin, t, i, &sample);
				reach = MAX (sample.hollow - 0.012, 0.0) * (0.35 + 0.5 * (gdouble) lrg_hash_unit (lrg_hash_2d (t * 31u + f, i, 11)));
				for (k = 0; k < 3; k++)
				{
					const gdouble out = cos (turn) * a[k] + sin (turn) * b[k];

					near[k] = (gfloat) (track.from[k] + sample.depth * track.way[k]);
					far[k] = (gfloat) (track.from[k] + sample.depth * track.way[k] + out * reach);
				}
				now[0] = add_point (&build, near);
				now[1] = add_point (&build, far);
				if (i > 0 && reach > 0.0)
				{
					add_triangle (&build, before[0], before[1], now[0]);
					add_triangle (&build, now[0], before[1], now[1]);
				}
				before[0] = now[0];
				before[1] = now[1];
			}
		}
	}
	return build_end (&build, FALSE);
}

/* a round body of @n rings, by how far each is along and out, at the end of @track and turned as it is */
static void
add_body (Build                 *build,
          const LrgGelatinTrack *track,
          const gdouble        (*rings)[2],
          guint                  n,
          gdouble                petals)
{
	/* the nose is half a length before its middle, and that does not leave its way */
	LrgGelatinTrack lies = *track;
	gdouble         a[3], b[3], depth[12], radius[12];
	guint           i, k;

	find_sides (track->way, a, b);
	for (k = 0; k < 3; k++)
		lies.way[k] = cos (track->yaw) * track->way[k] + sin (track->yaw) * a[k];
	for (k = 0; k < 3; k++)
		lies.from[k] = track->from[k] + (track->depth - 0.5 * track->length) * track->way[k] - 0.5 * track->length * lies.way[k];
	for (i = 0; i < n; i++)
	{
		depth[i] = rings[i][0] * track->length;
		radius[i] = 0.5 * rings[i][1];
	}
	add_tube (build, &lies, depth, radius, n, 0, 0.0, petals, FALSE);
}

/* @soft: what is lead, else what is copper */
static LrgMeshData *
make_bullets (LrgGelatinComponent *self,
              gdouble              time,
              gboolean             soft)
{
	const guint n = lrg_gelatin_get_n_tracks (self->gelatin);
	Build       build;
	guint       t;

	build_init (&build);
	for (t = 0; t < n; t++)
	{
		LrgGelatinTrack track;

		LrgGelatinSample now;

		(void) lrg_gelatin_get_track (self->gelatin, t, &track);
		if (!lrg_gelatin_get_bullet (self->gelatin, t, time, &now) || !(now.length > 0.0))
			continue;
		/* where it is, and what it is like there */
		track.depth = now.depth;
		track.diameter = now.diameter;
		track.length = now.length;
		track.yaw = now.yaw;
		if (track.piece)
		{
			const gdouble rings[4][2] = { { 0.0, 0.5 * track.diameter }, { 0.3, 1.1 * track.diameter }, { 0.7, 0.9 * track.diameter }, { 1.0, 0.4 * track.diameter } };

			if (soft)
				add_body (&build, &track, rings, 4u, 0.0);
		}
		else if (track.diameter > 1.12 * track.diameter_in)
		{
			/* a mushroom: petals of copper that are bent back round a head of lead */
			const gdouble w = track.diameter, d = track.diameter_in;
			const gdouble shank[5][2] = { { 0.0, 0.92 * d }, { 0.08, d }, { 0.62, d }, { 0.40, 0.95 * w }, { 0.60, w } };
			const gdouble head[5][2] = { { 0.58, 0.97 * w }, { 0.78, 0.86 * w }, { 0.98, 0.60 * w }, { 1.04, 0.38 * w }, { 0.96, 0.05 * w } };

			add_body (&build, &track, soft ? head : shank, 5u, 0.5 * d);
		}
		else if (!soft)
		{
			const gboolean slender = track.length > 2.5 * track.diameter;
			const gdouble  d = track.diameter;
			const gdouble  round[7][2] = { { 0.0, 0.9 * d }, { 0.05, d }, { 0.5, d }, { 0.68, 0.93 * d }, { 0.84, 0.74 * d }, { 0.95, 0.44 * d }, { 1.0, 0.1 * d } };
			const gdouble  sharp[7][2] = { { 0.0, 0.8 * d }, { 0.12, d }, { 0.42, d }, { 0.60, 0.88 * d }, { 0.78, 0.62 * d }, { 0.92, 0.30 * d }, { 1.0, 0.06 * d } };

			add_body (&build, &track, slender ? sharp : round, 7u, 0.0);
		}
	}
	return build_end (&build, TRUE);
}

/* ==========================================================================
 * Its looks
 * ========================================================================== */

static void
show (LrgGelatinComponent *self,
      guint                which,
      LrgMeshData         *mesh)
{
	lrg_entity3d_set_visible (self->looks[which], mesh != NULL);
	if (mesh != NULL)
		lrg_mesh_renderer_component_set_mesh_data (self->meshes[which], mesh);
	g_clear_pointer (&mesh, lrg_mesh_data_free);
}

static void
make_looks (LrgGelatinComponent *self,
            LrgEntity3D         *entity)
{
	static const struct { const gchar *name; gfloat color[3]; gfloat metallic, roughness; } looks[N_LOOKS] = {
		{ "Gelatine", { 0.98f, 0.94f, 0.83f }, 0.0f, 0.05f }, { "Hollows", { 0.62f, 0.60f, 0.55f }, 0.55f, 0.16f }, { "Tracks", { 0.52f, 0.47f, 0.36f }, 0.0f, 0.85f },
		{ "Bullets", { 0.80f, 0.45f, 0.27f }, 0.95f, 0.35f }, { "Lead", { 0.36f, 0.37f, 0.39f }, 0.6f, 0.55f }
	};
	guint i;

	for (i = 0; i < N_LOOKS; i++)
	{
		g_autoptr(LrgMaterial)            material = lrg_material_new ();
		g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new (NULL);

		self->looks[i] = lrg_entity3d_new_with_name (looks[i].name);
		self->meshes[i] = lrg_mesh_renderer_component_new ();
		lrg_material_set_base_color (material, looks[i].color[0], looks[i].color[1], looks[i].color[2], 1.0f);
		lrg_material_set_metallic (material, looks[i].metallic);
		lrg_material_set_roughness (material, looks[i].roughness);
		if (i == LOOK_BLOCK)
		{
			lrg_material_set_transmission (material, 1.0f);
			lrg_material_set_ior (material, 1.34f);
			lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_ALPHA);
		}
		else
			lrg_material_set_double_sided (material, TRUE);
		lrg_mesh_renderer_component_set_material (self->meshes[i], G_OBJECT (material));
		if (i == LOOK_BLOCK)
			g_object_set (self->meshes[i], "cast-shadows", FALSE, NULL);
		/* the block is what sound meets, by its own body */
		lrg_air_surface_component_set_solid (surface, FALSE);
		lrg_entity3d_add_component (self->looks[i], LRG_COMPONENT (self->meshes[i]));
		lrg_entity3d_add_component (self->looks[i], LRG_COMPONENT (surface));
		lrg_entity3d_add_child (entity, self->looks[i]);
	}
}

static void
drop_looks (LrgGelatinComponent *self)
{
	guint i;

	for (i = 0; i < N_LOOKS; i++)
	{
		if (self->looks[i] != NULL && lrg_entity3d_get_parent (self->looks[i]) != NULL)
			lrg_entity3d_remove_child (lrg_entity3d_get_parent (self->looks[i]), self->looks[i]);
		g_clear_object (&self->looks[i]);
		g_clear_object (&self->meshes[i]);
	}
	self->stale = TRUE;
}

static void
ensure_gelatin (LrgGelatinComponent *self)
{
	if (self->gelatin == NULL)
		self->gelatin = lrg_gelatin_new ((gdouble) self->size[0], (gdouble) self->size[1], (gdouble) self->size[2]);
}

static void
lrg_gelatin_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgGelatinComponent *self = LRG_GELATIN_COMPONENT (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	LrgWorld3D          *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	gdouble              time;
	gboolean             moves;
	guint                n;

	(void) step;
	if (world == NULL)
		return;
	ensure_gelatin (self);
	if (self->looks[0] == NULL)
		make_looks (self, entity);
	time = lrg_world3d_get_fixed_time (world);
	n = lrg_gelatin_get_n_tracks (self->gelatin);
	moves = lrg_gelatin_is_moving (self->gelatin, time);
	if (self->stale || n != self->shown)
	{
		self->shown = n;
		self->moved = TRUE;
	}
	if (moves || self->moved || self->stale)
	{
		show (self, LOOK_TRACKS, make_tracks (self, time));
		show (self, LOOK_BULLETS, make_bullets (self, time, FALSE));
		show (self, LOOK_LEAD, make_bullets (self, time, TRUE));
		show (self, LOOK_HOLLOWS, moves ? make_hollows (self, time) : NULL);
		if (self->swells || self->stale)
			show (self, LOOK_BLOCK, make_block (self, time));
	}
	self->moved = moves;
	self->stale = FALSE;
}

/* ==========================================================================
 * Being shot at
 * ========================================================================== */

LrgGelatin *
lrg_gelatin_component_get_gelatin (LrgGelatinComponent *self)
{
	g_return_val_if_fail (LRG_IS_GELATIN_COMPONENT (self), NULL);
	ensure_gelatin (self);
	return self->gelatin;
}

gint
lrg_gelatin_component_strike (LrgGelatinComponent *self,
                              const gfloat        *from,
                              const gfloat        *way,
                              LrgLoad             *load,
                              gdouble             *yaw)
{
	LrgEntity3D *entity;
	LrgWorld3D  *world;
	gfloat       turn[4], m[16], at[3];
	gdouble      p[3], d[3];
	gint         track;
	guint        k;

	g_return_val_if_fail (LRG_IS_GELATIN_COMPONENT (self), -1);
	g_return_val_if_fail (from != NULL && way != NULL && load != NULL, -1);

	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	if (world == NULL)
		return -1;
	ensure_gelatin (self);
	/* a block has a size, not a scale */
	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_world_rotation (entity, turn);
	lrg_math3d_quat_to_matrix (turn, m);
	for (k = 0; k < 3; k++)
	{
		p[k] = (gdouble) (m[4 * k] * (from[0] - at[0]) + m[4 * k + 1] * (from[1] - at[1]) + m[4 * k + 2] * (from[2] - at[2]));
		d[k] = (gdouble) (m[4 * k] * way[0] + m[4 * k + 1] * way[1] + m[4 * k + 2] * way[2]);
	}
	track = lrg_gelatin_shoot (self->gelatin, NULL, p, d, lrg_world3d_get_fixed_time (world), load, yaw);
	if (track >= 0)
		g_signal_emit (self, signals[SIGNAL_SHOT], 0, (guint) track);
	return track;
}

void
lrg_gelatin_component_clear (LrgGelatinComponent *self)
{
	g_return_if_fail (LRG_IS_GELATIN_COMPONENT (self));
	ensure_gelatin (self);
	lrg_gelatin_clear (self->gelatin);
	self->stale = TRUE;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
lrg_gelatin_component_get_save_id (LrgSaveable *saveable)
{
	LrgGelatinComponent *self = LRG_GELATIN_COMPONENT (saveable);
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "gelatin";
	g_free (self->save_id);
	self->save_id = g_strconcat ("gelatin-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_gelatin_component_save (LrgSaveable     *saveable,
                            LrgSaveContext  *context,
                            GError         **error)
{
	LrgGelatinComponent      *self = LRG_GELATIN_COMPONENT (saveable);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)         bytes = NULL;
	g_autofree gchar         *text = NULL;
	gconstpointer             data;
	gsize                     size;

	(void) error;
	ensure_gelatin (self);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->gelatin), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "gelatin", text);
	return TRUE;
}

static gboolean
lrg_gelatin_component_load (LrgSaveable     *saveable,
                            LrgSaveContext  *context,
                            GError         **error)
{
	LrgGelatinComponent      *self = LRG_GELATIN_COMPONENT (saveable);
	const gchar              *text = lrg_save_context_read_string (context, "gelatin", NULL);
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	guchar                   *data;
	gsize                     size;

	if (text == NULL)
		return TRUE;
	ensure_gelatin (self);
	data = g_base64_decode (text, &size);
	bytes = g_bytes_new_take (data, size);
	buffer = lrg_state_buffer_new_from_bytes (bytes);
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->gelatin), buffer, error))
		return FALSE;
	self->stale = TRUE;
	return TRUE;
}

static void
lrg_gelatin_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_gelatin_component_get_save_id;
	iface->save = lrg_gelatin_component_save;
	iface->load = lrg_gelatin_component_load;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_gelatin_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	(void) world;
	drop_looks (LRG_GELATIN_COMPONENT (component));
}

static void
lrg_gelatin_component_dispose (GObject *object)
{
	drop_looks (LRG_GELATIN_COMPONENT (object));
	G_OBJECT_CLASS (lrg_gelatin_component_parent_class)->dispose (object);
}

static void
lrg_gelatin_component_finalize (GObject *object)
{
	LrgGelatinComponent *self = LRG_GELATIN_COMPONENT (object);

	g_clear_object (&self->gelatin);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_gelatin_component_parent_class)->finalize (object);
}

static void
lrg_gelatin_component_get_property (GObject    *object,
                                    guint       id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgGelatinComponent *self = LRG_GELATIN_COMPONENT (object);

	switch (id)
	{
	case PROP_SIZE_X:
	case PROP_SIZE_Y:
	case PROP_SIZE_Z: g_value_set_float (value, self->size[id - PROP_SIZE_X]); break;
	case PROP_SWELLS: g_value_set_boolean (value, self->swells); break;
	case PROP_TRACKS: g_value_set_uint (value, self->gelatin != NULL ? lrg_gelatin_get_n_tracks (self->gelatin) : 0u); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_gelatin_component_set_property (GObject      *object,
                                    guint         id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgGelatinComponent *self = LRG_GELATIN_COMPONENT (object);

	switch (id)
	{
	case PROP_SIZE_X:
	case PROP_SIZE_Y:
	case PROP_SIZE_Z:
		self->size[id - PROP_SIZE_X] = g_value_get_float (value);
		/* another size is another block */
		g_clear_object (&self->gelatin);
		self->stale = TRUE;
		break;
	case PROP_SWELLS:
		self->swells = g_value_get_boolean (value);
		self->stale = TRUE;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_gelatin_component_class_init (LrgGelatinComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_gelatin_component_dispose;
	object_class->finalize = lrg_gelatin_component_finalize;
	object_class->get_property = lrg_gelatin_component_get_property;
	object_class->set_property = lrg_gelatin_component_set_property;
	component_class->fixed_update = lrg_gelatin_component_fixed_update;
	component_class->world_exited = lrg_gelatin_component_world_exited;

	/**
	 * LrgGelatinComponent:size-x:
	 *
	 * Its width, in m.  Another size is another block, with nothing in it.
	 *
	 * Since: 0.53
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Width, in m", 0.01f, 10.0f, 0.15f, rw);
	/**
	 * LrgGelatinComponent:size-y:
	 *
	 * Its height, in m.
	 *
	 * Since: 0.53
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Height, in m", 0.01f, 10.0f, 0.15f, rw);
	/**
	 * LrgGelatinComponent:size-z:
	 *
	 * Its length, in m.
	 *
	 * Since: 0.53
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Length, in m", 0.01f, 10.0f, 0.40f, rw);
	/**
	 * LrgGelatinComponent:swells:
	 *
	 * Whether its skin is seen to swell.  Off: only the hollow within it.
	 *
	 * Since: 0.53
	 */
	properties[PROP_SWELLS] = g_param_spec_boolean ("swells", NULL, "Whether its skin is seen to swell", TRUE, rw);
	/**
	 * LrgGelatinComponent:tracks:
	 *
	 * How many tracks are in it, with those of pieces.
	 *
	 * Since: 0.53
	 */
	properties[PROP_TRACKS] = g_param_spec_uint ("tracks", NULL, "Tracks in it", 0, G_MAXUINT, 0, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgGelatinComponent::shot:
	 * @self: the block
	 * @track: which, for lrg_gelatin_get_track()
	 *
	 * Something went in.
	 *
	 * Since: 0.53
	 */
	signals[SIGNAL_SHOT] = g_signal_new ("shot", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
}

static void
lrg_gelatin_component_init (LrgGelatinComponent *self)
{
	self->size[0] = self->size[1] = 0.15f;
	self->size[2] = 0.40f;
	self->swells = TRUE;
	self->stale = TRUE;
}

LrgGelatinComponent *
lrg_gelatin_component_new (void)
{
	return g_object_new (LRG_TYPE_GELATIN_COMPONENT, NULL);
}
