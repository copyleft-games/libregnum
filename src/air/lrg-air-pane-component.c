/* lrg-air-pane-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirPaneComponent.
 */

#include "config.h"

#include <math.h>

#include "lrg-air-flow-component-private.h"
#include "lrg-air-pane-component-private.h"
#include "lrg-air-sound-bus.h"
#include "lrg-air-synth-private.h"
#include "lrg-contact-sounds.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "lrg-air-net-private.h"
#include "lrg-air-flow-private.h"
#include "lrg-air-save-private.h"
#include "../flame/lrg-flame-level-private.h"
#include "../flame/lrg-room-fire-private.h"
#include "lrg-air-surface-component.h"
#include "../substance/lrg-made-of.h"
#include "../substance/lrg-substance-parts.h"

#define POISSON 0.22        /* glass */
#define TERMS   60u

struct _LrgAirPaneComponent
{
	LrgComponent  parent_instance;

	gfloat        size[3];
	gfloat        thickness;
	gfloat        strength;         /* MPa */
	gboolean      thickness_given;  /* somebody said it */
	gboolean      strength_given;
	guint         said;             /* of the parts of materials, when these were looked up: */
	gfloat        by_thickness;     /* what counts, m */
	gfloat        by_strength;      /* MPa */
	gfloat        by_density;       /* kg/m3 */
	guint         shards;
	GPtrArray    *unknown;          /* LrgEntity3D: shards the contact sounds do not know yet */
	GPtrArray    *pieces;           /* LrgEntity3D: all of its shards */
	gulong        stepped;
	gboolean      broken;
	gdouble       holds;            /* Pa, < 0: not worked out */
	gfloat        held[2];          /* m, the sides that is for */
	gdouble       load;
	gdouble       warm;          /* K that it is hotter than its edge in the frame */
	GWeakRef      air;              /* the LrgAirFlowComponent found last */
	guint         wait;
};

G_DEFINE_FINAL_TYPE (LrgAirPaneComponent, lrg_air_pane_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_THICKNESS,
	PROP_STRENGTH,
	PROP_SHARDS,
	PROP_BROKEN,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_BROKE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* The stress in the middle of the plate across its shorter side b is
 * beta q b^2 / t^2: 6 / t^2 times the moment of Navier's series
 *   16 q / pi^4 sum of +- (n^2 + nu m^2 / r^2) / (m n (m^2 / r^2 + n^2)^2) b^2,
 * m and n odd, r the longer side against the shorter. */
gdouble
lrg_air_pane_get_strength (gdouble width,
                           gdouble height,
                           gdouble thickness,
                           gdouble strength)
{
	const gdouble b = MIN (width, height);
	gdouble       ratio;
	gdouble       sum = 0.0;
	guint         m;
	guint         n;

	g_return_val_if_fail (width > 0.0 && height > 0.0 && thickness > 0.0 && strength > 0.0, 0.0);

	/* beyond that it is a strip */
	ratio = MIN (MAX (width, height) / b, 10.0);
	for (m = 1; m < 2u * TERMS; m += 2)
		for (n = 1; n < 2u * TERMS; n += 2)
		{
			gdouble along = (gdouble) m * m / (ratio * ratio);
			gdouble all = along + (gdouble) n * n;
			gdouble sign = ((m / 2u + n / 2u) & 1u) ? -1.0 : 1.0;

			sum += sign * ((gdouble) n * n + POISSON * along) / ((gdouble) m * n * all * all);
		}
	return strength * thickness * thickness / (96.0 / pow (G_PI, 4.0) * sum * b * b);
}


/* How thick, strong and heavy it is: as somebody said, else, while breaking is on for it, as
 * what it is made of, else a pane of float glass. */
static void
look_up (LrgAirPaneComponent *self)
{
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(LrgMadeOf) made = NULL;

	if (self->by_thickness > 0.0f && self->said == lrg_substance_parts_get_generation ())
		return;
	self->said = lrg_substance_parts_get_generation ();
	self->by_thickness = self->thickness;
	self->by_strength = self->strength;
	self->by_density = 2500.0f;
	made = entity != NULL ? lrg_made_of_find_for (entity, "breaking") : NULL;
	if (made != NULL)
	{
		LrgSubstance *of = lrg_made_of_get_main (made);
		const gdouble thick = lrg_made_of_get_thickness (made);
		const gdouble holds = lrg_substance_get (of, lrg_substance_property_find ("bending-strength"));
		const gdouble mass = lrg_made_of_get_area_mass (made);

		if (!self->thickness_given && thick > 0.0)
			self->by_thickness = (gfloat) CLAMP (thick, 1e-4, 1.0);
		if (!self->strength_given && holds > 0.0 && isfinite (holds))
			self->by_strength = (gfloat) CLAMP (1e-6 * holds, 0.01, 10000.0);
		if (mass > 0.0 && thick > 0.0)
			self->by_density = (gfloat) (mass / thick);
	}
	self->holds = -1.0;
}

/* The middle, the axes with their lengths, which of them goes through, and the
 * sizes in metres. */
static gboolean
measure (LrgAirPaneComponent *self,
         gfloat              *m,
         gfloat              *size,
         guint               *out_thin)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	guint        k;

	if (entity == NULL)
		return FALSE;
	look_up (self);
	lrg_entity3d_get_world_matrix (entity, m);
	*out_thin = 0;
	for (k = 0; k < 3; k++)
	{
		const gfloat scale = sqrtf (m[4u * k] * m[4u * k] + m[4u * k + 1u] * m[4u * k + 1u] + m[4u * k + 2u] * m[4u * k + 2u]);
		guint        j;

		size[k] = self->size[k] * scale;
		/* nothing, or no number: such an entity has no pane */
		if (!(size[k] >= 1e-5f && size[k] <= 1e4f) || !isfinite (m[12u + k]))
			return FALSE;
		for (j = 0; j < 3; j++)
			m[4u * k + j] /= scale;
		if (size[k] < size[*out_thin])
			*out_thin = k;
	}
	return TRUE;
}

gboolean
_lrg_air_pane_component_describe (LrgAirPaneComponent *self,
                                  gfloat              *out_middle,
                                  gfloat              *out_normal,
                                  gdouble             *out_area,
                                  gdouble             *out_weaker)
{
	gfloat  m[16];
	gfloat  size[3];
	gdouble width;
	gdouble height;
	guint   thin;

	if (self->broken || !measure (self, m, size, &thin))
		return FALSE;
	memcpy (out_middle, m + 12, 3 * sizeof (gfloat));
	memcpy (out_normal, m + 4u * thin, 3 * sizeof (gfloat));
	width = size[(thin + 1u) % 3u];
	height = size[(thin + 2u) % 3u];
	*out_area = width * height;
	*out_weaker = lrg_air_pane_get_strength (width, height, 0.004, 45e6)
	              / lrg_air_pane_get_strength (width, height, self->by_thickness, 1e6 * self->by_strength);
	return TRUE;
}

/* Two panes of a level differ, and the same level is the same each time and on
 * each machine: by name and place, for the GUID may be a new one every time. */
static guint
own_number (LrgAirPaneComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gchar *name = entity != NULL ? lrg_entity3d_get_name (entity) : NULL;
	gfloat       at[3] = { 0.0f, 0.0f, 0.0f };

	if (entity != NULL)
		lrg_entity3d_get_world_position (entity, at);
	return (name != NULL ? g_str_hash (name) : 0u) + (guint) (gint) floorf (at[0] * 100.0f + 0.5f) * 7919u
	       + (guint) (gint) floorf (at[1] * 100.0f + 0.5f) * 104729u + (guint) (gint) floorf (at[2] * 100.0f + 0.5f) * 1299709u;
}

#define CRACK 48000u          /* samples */

/* The crack: pieces that part and knock together within a tenth of a second.
 * How many and how fast are estimates; what falls is heard when it lands. */
static gfloat *
make_crack (gdouble area,
            gdouble thickness,
            guint64 seed)
{
	guint64       rng = lrg_dsp_rng_seed (seed);
	const gdouble mass = 2500.0 * area * thickness;
	const guint   blows = 16;
	gfloat       *all = g_new0 (gfloat, CRACK);
	guint         i;
	guint         k;

	for (i = 0; i < blows; i++)
	{
		const guint        from = i == 0 ? 0u : (guint) (-0.03 * log (1.0 - 0.95 * lrg_dsp_rng_unit (&rng)) * LRG_AIR_PULSE_RATE);
		LrgImpact          blow;
		g_autofree gfloat *one = NULL;
		guint              m;

		lrg_impact_init (&blow, LRG_IMPACT_BODY_SHARD, LRG_IMPACT_MATERIAL_GLASS, LRG_IMPACT_MATERIAL_GLASS);
		blow.mass = mass / blows * exp (0.8 * lrg_synth_gauss (&rng));
		blow.wall = thickness;
		blow.size = sqrt (blow.mass / (2500.0 * thickness));
		blow.speed = 1.5 * exp (0.5 * lrg_synth_gauss (&rng));
		blow.seed = lrg_dsp_rng_next (&rng);
		one = lrg_impact_synthesize (&blow, &m);
		for (k = 0; one != NULL && k < m && from + k < CRACK; k++)
			all[from + k] += one[k];
	}
	/* what rings on after a second goes out softly */
	for (k = 0; k < 4800; k++)
		all[CRACK - 1u - k] *= (gfloat) k / 4800.0f;
	return all;
}

/* The crack of a pane, one of four for its size, in steps of half as much
 * again.  Making it takes tens of milliseconds, so panes ask for theirs when
 * a level begins, and they are kept. */
static const gfloat *
crack_of (LrgAirPaneComponent *self,
          gdouble              area)
{
	static GMutex       lock;
	static GHashTable  *all = NULL;
	const gint          large = (gint) floor (log (CLAMP (area, 1e-4, 1e4)) / log (1.5) + 0.5);
	const gint          thick = (gint) floor (log (self->by_thickness) / log (1.5) + 0.5);
	const guint         which = own_number (self) & 3u;
	const guint         key = ((guint) (large + 64) & 0xffu) << 16 | ((guint) (thick + 64) & 0xffu) << 8 | which;
	gfloat             *crack;

	g_mutex_lock (&lock);
	if (all == NULL)
		all = g_hash_table_new (NULL, NULL);
	crack = g_hash_table_lookup (all, GUINT_TO_POINTER (key));
	if (crack == NULL)
	{
		crack = make_crack (pow (1.5, large), pow (1.5, thick), 0x676c6173u + key);
		g_hash_table_insert (all, GUINT_TO_POINTER (key), crack);
	}
	g_mutex_unlock (&lock);
	return crack;
}

static void
sound_of_breaking (LrgAirPaneComponent *self,
                   LrgWorld3D          *world,
                   const gfloat        *at,
                   gdouble              area)
{
	g_autoptr(LrgAirPulse) pulse = lrg_air_pulse_new (LRG_AIR_PULSE_HIT, crack_of (self, area), CRACK, at,
	                                                  lrg_world3d_get_fixed_time (world)
	                                                  - (gdouble) LRG_AIR_PULSE_LEAD / LRG_AIR_PULSE_RATE);

	lrg_air_sound_bus_emit (lrg_air_sound_bus_get (world), pulse);
}

/* Once they have a body, the contact sounds hear what shards are. */
static void
on_stepped (LrgWorld3D          *world,
            gfloat               delta,
            LrgAirPaneComponent *self)
{
	guint i;

	(void) delta;
	look_up (self);
	for (i = self->unknown->len; i > 0; i--)
	{
		LrgEntity3D  *shard = g_ptr_array_index (self->unknown, i - 1u);
		LrgComponent *body = lrg_entity3d_get_component (shard, LRG_TYPE_RIGID_BODY_COMPONENT);
		LrgImpact     as;

		if (body == NULL || lrg_entity3d_get_world (shard) == NULL)
		{
			g_ptr_array_remove_index_fast (self->unknown, i - 1u);
			continue;
		}
		if (lrg_rigid_body_component_get_physics (LRG_RIGID_BODY_COMPONENT (body)) == NULL)
			continue;
		lrg_impact_init (&as, LRG_IMPACT_BODY_SHARD, LRG_IMPACT_MATERIAL_GLASS, LRG_IMPACT_MATERIAL_CONCRETE);
		as.wall = self->by_thickness;
		as.size = sqrt (lrg_rigid_body_component_get_mass (LRG_RIGID_BODY_COMPONENT (body)) / ((gdouble) self->by_density * self->by_thickness));
		lrg_contact_sounds_set_body (lrg_contact_sounds_get (world), lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)),
		                             &as);
		g_ptr_array_remove_index_fast (self->unknown, i - 1u);
	}
	if (self->unknown->len == 0)
		g_clear_signal_handler (&self->stepped, world);
}

/* One piece of glass of @size at @turned, which moves with @v and @w. */
static void
add_shard (LrgAirPaneComponent *self,
           LrgWorld3D          *world,
           const gfloat        *turned,
           const gfloat        *size,
           gfloat               mass,
           const gfloat        *v,
           const gfloat        *w)
{
	g_autoptr(LrgEntity3D)              shard = lrg_entity3d_new_with_name ("Glass shard");
	g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgColliderComponent3D)   collider = lrg_collider_component3d_new (LRG_COLLIDER3D_BOX);
	g_autoptr(LrgRigidBodyComponent)    body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgAirSurfaceComponent)   surface = lrg_air_surface_component_new ("glass");
	LrgEntity3D                        *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent                       *looks = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	gfloat                              color[4] = { 0.75f, 0.87f, 0.92f, 0.45f };

	if (looks != NULL)
		lrg_mesh_renderer_component_get_color (LRG_MESH_RENDERER_COMPONENT (looks), color);
	lrg_entity3d_set_local_matrix (shard, turned);
	g_object_set (mesh, "size-x", size[0], "size-y", size[1], "size-z", size[2], "roughness", 0.05f, NULL);
	lrg_mesh_renderer_component_set_color (mesh, color[0], color[1], color[2], color[3]);
	lrg_collider_component3d_set_half_extents (collider, 0.5f * size[0], 0.5f * size[1], 0.5f * size[2]);
	lrg_rigid_body_component_set_mass (body, mass);
	lrg_rigid_body_component_set_friction (body, 0.5f);
	lrg_rigid_body_component_set_restitution (body, 0.2f);
	g_object_set (surface, "solid", FALSE, NULL);
	lrg_entity3d_add_component (shard, LRG_COMPONENT (surface));
	lrg_entity3d_add_component (shard, LRG_COMPONENT (mesh));
	lrg_entity3d_add_component (shard, LRG_COMPONENT (collider));
	lrg_entity3d_add_component (shard, LRG_COMPONENT (body));
	lrg_world3d_add_entity (world, shard);
	if (v != NULL)
		lrg_rigid_body_component_set_linear_velocity (body, v);
	lrg_rigid_body_component_set_angular_velocity (body, w);
	g_ptr_array_add (self->unknown, g_object_ref (shard));
	g_ptr_array_add (self->pieces, g_object_ref (shard));
	if (self->stepped == 0)
		self->stepped = g_signal_connect_object (world, "late-updated", G_CALLBACK (on_stepped), self, 0);
}

/* The pieces take the place of the pane, in rows of uneven ones. */
static void
make_shards (LrgAirPaneComponent *self,
             LrgWorld3D          *world,
             const gfloat        *m,
             const gfloat        *size,
             guint                thin,
             const gfloat        *velocity,
             guint64             *rng)
{
	const guint a = (thin + 1u) % 3u;
	const guint b = (thin + 2u) % 3u;
	/* a strip has one column of them, not more pieces */
	const guint rows = (guint) CLAMP (sqrtf ((gfloat) self->shards * size[b] / size[a]) + 0.5f, 1.0f, (gfloat) self->shards);
	const guint columns = MAX (self->shards / rows, 1u);
	guint       r;
	guint       c;
	guint       k;

	for (r = 0; r < rows; r++)
	{
		gfloat edge = -0.5f;

		for (c = 0; c < columns; c++)
		{
			const gfloat end = c + 1u == columns ? 0.5f : ((gfloat) c + 1.0f + 0.3f * (gfloat) lrg_dsp_rng_noise (rng))
			                                              / (gfloat) columns - 0.5f;
			const gfloat along = 0.5f * (edge + end) * size[a];
			const gfloat up = (((gfloat) r + 0.5f) / (gfloat) rows - 0.5f) * size[b];
			gfloat       piece[3];
			gfloat       v[3];
			gfloat       w[3];
			gfloat       turned[16];

			piece[thin] = MAX (self->by_thickness, 0.004f);
			piece[a] = MAX ((end - edge) * size[a] * 0.97f, 0.01f);
			piece[b] = size[b] / (gfloat) rows * 0.97f;
			edge = end;
			memcpy (turned, m, sizeof turned);
			for (k = 0; k < 3; k++)
			{
				turned[12u + k] = m[12u + k] + m[4u * a + k] * along + m[4u * b + k] * up;
				w[k] = 1.5f * (gfloat) lrg_dsp_rng_noise (rng);
			}
			for (k = 0; k < 3 && velocity != NULL; k++)
				v[k] = velocity[k] * (0.7f + 0.6f * (gfloat) lrg_dsp_rng_unit (rng));
			add_shard (self, world, turned, piece, self->by_density * piece[a] * piece[b] * self->by_thickness, velocity != NULL ? v : NULL, w);
		}
	}
}

GArray *
_lrg_air_pane_component_get_shards (LrgAirPaneComponent *self)
{
	GArray *out = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint   i;
	guint   k;

	for (i = 0; i < self->pieces->len; i++)
	{
		LrgEntity3D  *shard = g_ptr_array_index (self->pieces, i);
		LrgComponent *body = lrg_entity3d_get_component (shard, LRG_TYPE_RIGID_BODY_COMPONENT);
		LrgComponent *box = lrg_entity3d_get_component (shard, LRG_TYPE_COLLIDER_COMPONENT3D);
		gfloat        n[AIR_SHARD_FLOATS];
		gfloat        m[16];

		/* a game may have swept it up */
		if (body == NULL || box == NULL || lrg_entity3d_get_world (shard) == NULL)
			continue;
		lrg_entity3d_get_world_matrix (shard, m);
		for (k = 0; k < 9; k++)
			n[k] = m[4u * (k / 3u) + k % 3u];
		memcpy (n + 9, m + 12, 3 * sizeof (gfloat));
		lrg_rigid_body_component_get_linear_velocity (LRG_RIGID_BODY_COMPONENT (body), n + 12);
		lrg_rigid_body_component_get_angular_velocity (LRG_RIGID_BODY_COMPONENT (body), n + 15);
		lrg_collider_component3d_get_half_extents (LRG_COLLIDER_COMPONENT3D (box), n + 18);
		for (k = 18; k < 21; k++)
			n[k] *= 2.0f;
		n[21] = lrg_rigid_body_component_get_mass (LRG_RIGID_BODY_COMPONENT (body));
		g_array_append_vals (out, n, AIR_SHARD_FLOATS);
	}
	return out;
}

void
_lrg_air_pane_component_set_shards (LrgAirPaneComponent *self,
                                    const gfloat        *numbers,
                                    guint                n_shards)
{
	LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	guint       i;
	guint       k;

	for (i = 0; i < self->pieces->len; i++)
	{
		LrgWorld3D *in = lrg_entity3d_get_world (g_ptr_array_index (self->pieces, i));

		if (in != NULL)
			(void) lrg_world3d_remove_entity (in, g_ptr_array_index (self->pieces, i));
	}
	g_ptr_array_set_size (self->pieces, 0);
	g_ptr_array_set_size (self->unknown, 0);
	for (i = 0; world != NULL && i < MIN (n_shards, 4096u); i++)
	{
		const gfloat *n = numbers + i * AIR_SHARD_FLOATS;
		gfloat        m[16] = { 0.0f };
		gboolean      right = TRUE;

		for (k = 0; k < AIR_SHARD_FLOATS; k++)
			right = right && isfinite (n[k]) && fabsf (n[k]) < 1e7f;
		for (k = 18; k < AIR_SHARD_FLOATS; k++)
			right = right && n[k] > 0.0f;
		if (!right)
			continue;
		for (k = 0; k < 9; k++)
			m[4u * (k / 3u) + k % 3u] = n[k];
		memcpy (m + 12, n + 9, 3 * sizeof (gfloat));
		m[15] = 1.0f;
		add_shard (self, world, m, n + 18, n[21], n + 12, n + 15);
	}
}

/* @luck: of the pieces, 0 for one of its own. */
static void
shatter (LrgAirPaneComponent *self,
         gdouble              pressure,
         const gfloat        *velocity,
         guint64              luck)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D  *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	gfloat       m[16];
	gfloat       size[3];
	guint        thin = 0;
	gboolean     whole;

	if (self->broken)
		return;
	g_object_ref (self);
	self->broken = TRUE;
	self->load = 1.0;
	whole = world != NULL && measure (self, m, size, &thin);
	if (entity != NULL)
		lrg_entity3d_set_active (entity, FALSE);
	if (whole)
	{
		AirNetPane how;

		if (luck == 0)
			luck = lrg_dsp_rng_seed ((guint64) (lrg_world3d_get_fixed_time (world) * 1000.0) + own_number (self));
		memset (&how, 0, sizeof how);
		how.time = lrg_world3d_get_fixed_time (world);
		how.pressure = pressure;
		how.luck = luck;
		how.pushed = velocity != NULL;
		if (velocity != NULL)
			memcpy (how.velocity, velocity, sizeof how.velocity);
		_lrg_air_net_tell_pane (world, entity, &how);
		sound_of_breaking (self, world, m + 12, (gdouble) size[(thin + 1u) % 3u] * size[(thin + 2u) % 3u]);
		if (self->shards > 0)
			make_shards (self, world, m, size, thin, velocity, &luck);
	}
	g_signal_emit (self, signals[SIGNAL_BROKE], 0, pressure);
	g_object_unref (self);
}

void
_lrg_air_pane_component_shatter (LrgAirPaneComponent *self,
                                 gdouble              pressure,
                                 const gfloat        *velocity)
{
	shatter (self, pressure, velocity, 0);
}

/* What it holds, and its crack, the slow part. */
static void
find_strength (LrgAirPaneComponent *self,
               const gfloat        *size,
               guint                thin)
{
	const gfloat width = size[(thin + 1u) % 3u];
	const gfloat height = size[(thin + 2u) % 3u];

	/* an entity may be scaled while the level runs */
	if (self->holds >= 0.0 && self->held[0] == width && self->held[1] == height)
		return;
	self->held[0] = width;
	self->held[1] = height;
	(void) crack_of (self, (gdouble) width * height);
	self->holds = lrg_air_pane_get_strength (width, height, self->by_thickness, 1e6 * self->by_strength);
}

void
_lrg_air_pane_component_prepare (LrgAirPaneComponent *self)
{
	gfloat m[16];
	gfloat size[3];
	guint  thin;

	if (!self->broken && measure (self, m, size, &thin))
		find_strength (self, size, thin);
}

#define AMBIENT (293.15)

/* Glass beside a fire: its middle gets hot, its edge in the frame stays cold and is pulled apart.
 * It cracks from there when the middle is strength / (E alpha) warmer, some 70 K for a usual
 * pane (Keski-Rahkonen 1988; measured 60 to 110). */
static gboolean
get_warm (LrgAirPaneComponent *self,
          LrgAirFlow          *flow,
          const gfloat        *m,
          const gfloat        *size,
          guint                thin,
          gdouble              dt)
{
	/* float glass: 72 GPa, 9e-6 by K, 2500 kg/m3 and 840 J/kg K (EN 572-1) */
	const gdouble holds = 1e6 * (gdouble) self->by_strength / (72e9 * 9e-6);
	const gdouble heavy = (gdouble) (self->by_thickness * self->by_density) * 840.0;
	const gdouble hot = AMBIENT + self->warm;
	gdouble       in = 0.0;
	guint         side, k;

	for (side = 0; side < 2; side++)
	{
		const gfloat away = (side == 0 ? 1.0f : -1.0f) * (0.5f * size[thin] + 0.3f);
		gfloat       at[3];
		LrgAirSample air;
		gdouble      kelvin = AMBIENT;

		/* its upper part, where the hot smoke is first */
		for (k = 0; k < 3; k++)
			at[k] = m[12u + k] + away * m[4u * thin + k];
		at[1] += 0.3f * size[1];
		if (_lrg_air_flow_sample_coarse (flow, at, &air))
		{
			kelvin = (gdouble) air.temperature;
			if (!air.outside && air.room != 0)
				in += 0.85 * _lrg_room_fire_get_flux (flow, at);
		}
		/* 25 W/m2 K beside hot smoke that moves, 10 in still air */
		in += (kelvin > AMBIENT + 60.0 ? 25.0 : 10.0) * (kelvin - hot);
	}
	/* and it shines itself, on both sides */
	in -= 2.0 * 0.85 * 5.67e-8 * (hot * hot * hot * hot - AMBIENT * AMBIENT * AMBIENT * AMBIENT);
	self->warm = CLAMP (self->warm + in * dt / MAX (heavy, 100.0), 0.0, 1500.0);
	return self->warm >= holds;
}

static void
lrg_air_pane_component_fixed_update (LrgComponent *component,
                                     gfloat        step)
{
	LrgAirPaneComponent *self = LRG_AIR_PANE_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	LrgAirFlowComponent *air;
	LrgAirFlow          *flow;
	gfloat               m[16];
	gfloat               size[3];
	gdouble              drop;
	guint                thin;

	if (self->broken || world == NULL || entity == NULL || !lrg_component_get_enabled (component))
		return;
	if (_lrg_air_net_is_guest (world))
	{
		AirNetPane told;

		if (_lrg_air_net_next_pane (world, entity, lrg_world3d_get_fixed_time (world) + step, &told))
		{
			shatter (self, told.pressure, told.pushed ? told.velocity : NULL, told.luck);
			return;
		}
	}
	air = _lrg_air_flow_component_seek (&self->air, &self->wait, world);
	flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	if (flow == NULL)
		return;
	if (!measure (self, m, size, &thin))
		return;
	find_strength (self, size, thin);
	if (_lrg_flames_are_on (G_OBJECT (entity)) && get_warm (self, flow, m, size, thin, (gdouble) step) && !_lrg_air_net_is_guest (world))
	{
		_lrg_air_pane_component_shatter (self, 0.0, NULL);
		return;
	}
	if (!lrg_air_flow_get_pressure_drop (flow, m + 12, m + 4u * thin, 0.5f * size[thin], &drop))
	{
		self->load = 0.0;
		return;
	}
	self->load = fabs (drop) / self->holds;
	if (self->load >= 1.0 && !_lrg_air_net_is_guest (world))
		_lrg_air_pane_component_shatter (self, drop, NULL);
}

/* What waits for the shards of this level ends with it. */
static void
lrg_air_pane_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	LrgAirPaneComponent *self = LRG_AIR_PANE_COMPONENT (component);

	g_clear_signal_handler (&self->stepped, world);
	g_ptr_array_set_size (self->unknown, 0);
}

static void
lrg_air_pane_component_world_entered (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	(void) world;
	if (LRG_AIR_PANE_COMPONENT (component)->broken && lrg_component_get_entity (component) != NULL)
		lrg_entity3d_set_active (lrg_component_get_entity (component), FALSE);
}

static void
lrg_air_pane_component_finalize (GObject *object)
{
	g_weak_ref_clear (&LRG_AIR_PANE_COMPONENT (object)->air);
	g_ptr_array_unref (LRG_AIR_PANE_COMPONENT (object)->unknown);
	g_ptr_array_unref (LRG_AIR_PANE_COMPONENT (object)->pieces);
	G_OBJECT_CLASS (lrg_air_pane_component_parent_class)->finalize (object);
}

static void
lrg_air_pane_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgAirPaneComponent *self = LRG_AIR_PANE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X:    g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Y:    g_value_set_float (value, self->size[1]); break;
	case PROP_SIZE_Z:    g_value_set_float (value, self->size[2]); break;
	case PROP_THICKNESS: g_value_set_float (value, self->thickness); break;
	case PROP_STRENGTH:  g_value_set_float (value, self->strength); break;
	case PROP_SHARDS:    g_value_set_uint (value, self->shards); break;
	case PROP_BROKEN:    g_value_set_boolean (value, self->broken); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_pane_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgAirPaneComponent *self = LRG_AIR_PANE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X:    self->size[0] = g_value_get_float (value); break;
	case PROP_SIZE_Y:    self->size[1] = g_value_get_float (value); break;
	case PROP_SIZE_Z:    self->size[2] = g_value_get_float (value); break;
	case PROP_THICKNESS: self->thickness = g_value_get_float (value); self->thickness_given = TRUE; break;
	case PROP_STRENGTH:  self->strength = g_value_get_float (value); self->strength_given = TRUE; break;
	case PROP_SHARDS:    self->shards = g_value_get_uint (value); break;
	case PROP_BROKEN:
		/* one that is broken when a level begins has been so for long */
		if (g_value_get_boolean (value) && lrg_component_get_world3d (LRG_COMPONENT (self)) != NULL)
			lrg_air_pane_component_break (self);
		else
			_lrg_air_pane_component_set_broken (self, g_value_get_boolean (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
	self->holds = -1.0;
	self->by_thickness = 0.0f;
}

static void
lrg_air_pane_component_class_init (LrgAirPaneComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_pane_component_finalize;
	object_class->get_property = lrg_air_pane_component_get_property;
	object_class->set_property = lrg_air_pane_component_set_property;
	component_class->fixed_update = lrg_air_pane_component_fixed_update;
	component_class->world_exited = lrg_air_pane_component_world_exited;
	component_class->world_entered = lrg_air_pane_component_world_entered;

	/**
	 * LrgAirPaneComponent:size-x:
	 *
	 * Metres along x of its entity.  The smallest of the three is the way
	 * through the pane.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "m along x", 0.001f, 100.0f, 1.0f, flags);

	/**
	 * LrgAirPaneComponent:size-y:
	 *
	 * Metres along y.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "m along y", 0.001f, 100.0f, 1.0f, flags);

	/**
	 * LrgAirPaneComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "m along z", 0.001f, 100.0f, 0.01f, flags);

	/**
	 * LrgAirPaneComponent:thickness:
	 *
	 * Of the glass, in metres.  The pane may be drawn thicker than that.
	 *
	 * Since: 0.36
	 */
	properties[PROP_THICKNESS] = g_param_spec_float ("thickness", NULL, "m of glass", 0.0001f, 1.0f, 0.004f, flags);

	/**
	 * LrgAirPaneComponent:strength:
	 *
	 * The bending stress it holds, in MPa: 45 for new float glass (EN 572-1),
	 * 15 to 25 for old and scratched panes, 120 for toughened ones (EN 12150).
	 *
	 * Since: 0.36
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "Bending stress it holds, MPa", 0.01f, 10000.0f, 45.0f, flags);

	/**
	 * LrgAirPaneComponent:shards:
	 *
	 * In how many pieces it falls: bodies that the wind carries and that are
	 * heard when they land.  0 for none, when a game makes its own.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SHARDS] = g_param_spec_uint ("shards", NULL, "Pieces it breaks into", 0, 400, 20, flags);

	/**
	 * LrgAirPaneComponent:broken:
	 *
	 * Whether it is broken.  Setting it breaks it, with shards and sound; taking it
	 * back puts a new pane in.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BROKEN] = g_param_spec_boolean ("broken", NULL, "Whether it is broken", FALSE, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgAirPaneComponent::broke:
	 * @self: the pane
	 * @pressure: Pa that pressed on it, along the axis of its entity that goes
	 *   through it (below 0: against it); 0 for lrg_air_pane_component_break()
	 *
	 * It broke.  Its entity is switched off already: this is the time for
	 * shards and a sound.
	 *
	 * Since: 0.36
	 */
	signals[SIGNAL_BROKE] = g_signal_new ("broke", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                      G_TYPE_NONE, 1, G_TYPE_DOUBLE);
}

static void
lrg_air_pane_component_init (LrgAirPaneComponent *self)
{
	g_weak_ref_init (&self->air, NULL);
	self->size[0] = self->size[1] = 1.0f;
	self->size[2] = 0.01f;
	self->thickness = 0.004f;
	self->strength = 45.0f;
	self->holds = -1.0;
	self->shards = 20;
	self->unknown = g_ptr_array_new_with_free_func (g_object_unref);
	self->pieces = g_ptr_array_new_with_free_func (g_object_unref);
}

LrgAirPaneComponent *
lrg_air_pane_component_new (void)
{
	return g_object_new (LRG_TYPE_AIR_PANE_COMPONENT, NULL);
}

gdouble
lrg_air_pane_component_get_load (LrgAirPaneComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_PANE_COMPONENT (self), 0.0);
	return self->load;
}

void
lrg_air_pane_component_break (LrgAirPaneComponent *self)
{
	g_return_if_fail (LRG_IS_AIR_PANE_COMPONENT (self));
	if (_lrg_air_net_is_guest (lrg_component_get_world3d (LRG_COMPONENT (self))))
		return;
	_lrg_air_pane_component_shatter (self, 0.0, NULL);
}

gboolean
_lrg_air_pane_component_is_broken (LrgAirPaneComponent *self)
{
	return self->broken;
}

void
_lrg_air_pane_component_set_broken (LrgAirPaneComponent *self,
                                    gboolean             broken)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	guint        i;

	if (self->broken == broken)
		return;
	/* whole again, its shards do not lie about */
	for (i = 0; !broken && i < self->pieces->len; i++)
	{
		LrgEntity3D *piece = g_ptr_array_index (self->pieces, i);

		if (lrg_entity3d_get_world (piece) != NULL)
			(void) lrg_world3d_remove_entity (lrg_entity3d_get_world (piece), piece);
	}
	if (!broken)
	{
		g_ptr_array_set_size (self->pieces, 0);
		g_ptr_array_set_size (self->unknown, 0);
	}
	self->broken = broken;
	self->load = broken ? 1.0 : 0.0;
	if (entity != NULL)
		lrg_entity3d_set_active (entity, !broken);
}
