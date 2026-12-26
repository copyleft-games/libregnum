/* lrg-surface-drops-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-make-level-private.h"
#include "lrg-surface-drops-component.h"
#include "lrg-surface-drops-private.h"
#include "lrg-surface-drops-join.h"
#include "lrg-condition-look-private.h"
#include "lrg-made-of.h"
#include "lrg-substance-parts.h"
#include "../air/lrg-air-flow-component.h"
#include "../air/lrg-air-gas.h"
#include "../air/lrg-air-share-private.h"
#include "../core/lrg-math3d.h"
#include "../liquid/lrg-liquid-air-private.h"
#include "../liquid/lrg-liquid-component.h"
#include "../liquid/lrg-liquid-component-private.h"
#include "../liquid/lrg-liquid-matter.h"
#include "../liquid/lrg-liquid-renderer.h"
#include "../physics/lrg-dynamics.h"
#include "../replay/lrg-sim-stateful.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/components/lrg-cloth-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/components/lrg-skinned-model-component.h"

#define SLOWEST (0.5f)        /* s between steps of what nobody sees */
#define REST    (120)         /* updates without anybody looking until a condition takes over */

static void lrg_surface_drops_component_saveable_init (LrgSaveableInterface *iface);

struct _LrgSurfaceDropsComponent
{
	LrgComponent             parent_instance;

	LrgSurfaceDrops         *drops;
	LrgSurfaceDropsRenderer *renderer;
	gboolean                 given;       /* @drops belong to somebody else */
	gboolean                 failed;      /* there is a mesh nothing can lie on */
	LrgComponent            *on;          /* what they lie on; weak */
	LrgWorld3D              *home;        /* weak */

	gchar                   *liquid;
	gfloat                   advancing;
	gfloat                   receding;
	gfloat                   unevenness;
	gfloat                   spacing;
	guint                    max;
	gint                     submesh;
	gfloat                   rain;        /* mm/h */
	gfloat                   sweat;       /* litres an hour from 1.8 m2 */
	gfloat                   film;        /* mm at the start */
	gfloat                   uptake;
	gfloat                   capacity;
	gfloat                   surface_temperature;
	gfloat                   air_temperature;
	gfloat                   humidity;
	gfloat                   transfer;
	gfloat                   smallest;
	gchar                   *material;    /* of the library */
	gfloat                   thickness;   /* m */
	gfloat                   solids;      /* kg/m3 */
	gfloat                   patches;
	gfloat                   patch_size;
	gboolean                 typed[2];    /* angles, drinking: they go before the material's */
	gboolean                 splashes;
	gboolean                 shelter;

	/* what of the part "drops" counts for this thing */
	guint                    generation;
	gboolean                 asked;
	gboolean                 off;

	LrgConditionStore       *store;
	guint32                  id;
	LrgConditionSurface     *shape;
	gchar                   *layer;
	gboolean                 found;       /* the condition3d beside it, not told by anybody */
	gboolean                 resting;     /* the condition has it all */

	GBytes                  *saved;       /* read before there was a mesh */
	gchar                   *save_id;
	gdouble                  carry;       /* m3 that did not make a particle yet */
	GPtrArray               *waters;      /* while it goes on: the floods and boxes of particles there are */
	GPtrArray               *boxes;
	gboolean                 bathed;      /* the bath they are in was found here */
	LiquidWind               wind;
	gboolean                 blown;
	gdouble                  dried;       /* m3 that the air of the room has had */
	gdouble                  dew;
	gfloat                   owed;        /* s that were not worked on, for want of a viewer */
	guint                    unseen;      /* updates since somebody looked */
	gboolean                 sleeps;
};

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSurfaceDropsComponent, lrg_surface_drops_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_surface_drops_component_saveable_init))

enum
{
	PROP_0,
	PROP_LIQUID,
	PROP_ADVANCING,
	PROP_RECEDING,
	PROP_UNEVENNESS,
	PROP_SPACING,
	PROP_MAX,
	PROP_SUBMESH,
	PROP_RAIN,
	PROP_SWEAT,
	PROP_FILM,
	PROP_UPTAKE,
	PROP_CAPACITY,
	PROP_SURFACE_TEMPERATURE,
	PROP_AIR_TEMPERATURE,
	PROP_HUMIDITY,
	PROP_TRANSFER,
	PROP_SMALLEST,
	PROP_SLEEPS,
	PROP_MATERIAL,
	PROP_THICKNESS,
	PROP_SOLIDS,
	PROP_SPLASHES,
	PROP_SHELTER,
	PROP_QUALITY,
	PROP_PATCHES,
	PROP_PATCH_SIZE,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

enum
{
	SIGNAL_LANDED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ==========================================================================
 * What they lie on
 * ========================================================================== */

static LrgMeshData *
take_submesh (LrgSurfaceDropsComponent *self,
              LrgMeshData              *mesh)
{
	LrgMeshData *part;

	if (mesh == NULL || self->submesh < 0 || (guint) self->submesh >= lrg_mesh_data_get_n_submeshes (mesh))
		return mesh;
	part = lrg_mesh_data_extract_submesh (mesh, (guint) self->submesh);
	if (part == NULL)
		return mesh;
	lrg_mesh_data_free (mesh);
	return part;
}

/* The mesh of the first thing beside it that has one; @out_on is that. */
static LrgMeshData *
find_mesh (LrgSurfaceDropsComponent  *self,
           LrgEntity3D               *entity,
           LrgComponent             **out_on)
{
	LrgComponent *c;

	c = lrg_entity3d_get_component (entity, LRG_TYPE_CLOTH_COMPONENT);
	if (c != NULL)
	{
		LrgCloth      *cloth = lrg_cloth_component_get_cloth (LRG_CLOTH_COMPONENT (c));
		guint          n;
		guint          m;
		const gfloat  *p = cloth != NULL ? lrg_cloth_get_rest_positions (cloth, &n) : NULL;
		const guint32 *t = cloth != NULL ? lrg_cloth_get_indices (cloth, &m) : NULL;

		*out_on = c;
		return p != NULL && t != NULL ? lrg_mesh_data_new_from_triangles (p, n, t, m, NULL) : NULL;
	}
	c = lrg_entity3d_get_component (entity, LRG_TYPE_SKINNED_MODEL_COMPONENT);
	if (c != NULL)
	{
		GrlModel *model = lrg_skinned_model_component_get_model (LRG_SKINNED_MODEL_COMPONENT (c));

		*out_on = c;
		return model != NULL ? take_submesh (self, lrg_mesh_data_new_from_model (model, NULL)) : NULL;
	}
	c = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	if (c != NULL)
	{
		const LrgMeshData *mesh = lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (c));
		GrlModel          *model;

		*out_on = c;
		if (mesh != NULL)
			return take_submesh (self, lrg_mesh_data_copy (mesh));
		model = lrg_mesh_renderer_component_get_model (LRG_MESH_RENDERER_COMPONENT (c));
		return model != NULL ? take_submesh (self, lrg_mesh_data_new_from_model (model, NULL)) : NULL;
	}
	return NULL;
}

static void
apply (LrgSurfaceDropsComponent *self)
{
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent          *condition = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_CONDITION_COMPONENT) : NULL;
	g_autofree gchar      *material = NULL;
	gdouble                thickness = self->thickness;
	const SurfaceDropsLaw *laws;
	gboolean               known = FALSE;
	guint                  n;
	guint                  i;

	if (self->drops == NULL || self->given)
		return;
	/* what it is made of, by itself or by the condition3d beside it */
	if (self->material != NULL && *self->material != '\0')
		material = g_strdup (self->material);
	else if (condition != NULL)
		g_object_get (condition, "material", &material, "thickness", &thickness, NULL);
	if ((material == NULL || *material == '\0') && entity != NULL)
	{
		/* or by its made-of: the outermost of it */
		g_autoptr(LrgMadeOf) made = lrg_made_of_find_for (entity, "drops");
		gdouble              first = 0.0;

		if (made != NULL)
		{
			g_free (material);
			material = g_strdup (lrg_substance_get_name (lrg_made_of_get_outside (made)));
			(void) lrg_made_of_get_layer (made, 0, &first, NULL);
			thickness = first > 0.0 ? first : thickness;
		}
	}
	if (material != NULL && *material != '\0')
	{
		known = lrg_surface_drops_set_material (self->drops, material, self->liquid, thickness);
		if (!known)
			g_warning ("surface-drops3d: there is no material \"%s\"", material);
	}
	/* a number that was typed in goes before that of the material */
	if (!known || self->typed[0])
		lrg_surface_drops_set_angles (self->drops, self->advancing, self->receding);
	if (!known || self->typed[1])
		lrg_surface_drops_set_soaking (self->drops, self->uptake, self->capacity);
	lrg_surface_drops_set_unevenness (self->drops, self->unevenness);
	lrg_surface_drops_set_patches (self->drops, self->patch_size, self->patches);
	lrg_surface_drops_set_solids (self->drops, self->solids);
	if (self->solids > 0.0f)
	{
		/* what stays is of its own colour */
		const LrgLiquid           *l = lrg_surface_drops_get_liquid (self->drops);
		g_autoptr(LrgLiquidMatter) own = lrg_liquid_matter_new_preset ("mud");

		for (i = 0; i < 3; i++)
		{
			own->absorption[i] = l->absorption[i] / self->solids;
			own->color[i] = l->color[i];
		}
		lrg_surface_drops_renderer_set_stain (self->renderer, own);
	}
	laws = _lrg_surface_drops_list_laws (&n);
	for (i = 0; i < n; i++)
	{
		gdouble value = lrg_substance_part_get_setting (G_OBJECT (entity), "drops", laws[i].name);

		/* the factor of the part is how fast they run */
		if (i == 0)
			value *= lrg_substance_part_get_factor (G_OBJECT (entity), "drops");
		(void) lrg_surface_drops_set_constant (self->drops, laws[i].name, value);
	}
}

/* The part "drops": a thing that has this component is on, unless somebody said
 * that it is off. */
static gboolean
is_on (LrgSurfaceDropsComponent *self,
       LrgEntity3D              *entity)
{
	const guint generation = lrg_substance_parts_get_generation ();

	if (!self->asked || self->generation != generation)
	{
		self->asked = TRUE;
		self->generation = generation;
		self->off = lrg_substance_part_get_state (G_OBJECT (entity), "drops") == LRG_SUBSTANCE_SWITCH_OFF;
		apply (self);
	}
	return !self->off;
}

static void
join (LrgSurfaceDropsComponent *self)
{
	if (self->drops != NULL)
		lrg_surface_drops_set_condition (self->drops, self->store, self->id, self->shape, self->layer);
}

static void
take_condition (LrgSurfaceDropsComponent *self,
                LrgConditionStore        *store,
                guint32                   id,
                LrgConditionSurface      *surface,
                const gchar              *layer)
{
	if (self->resting && self->drops != NULL)
		(void) lrg_surface_drops_wake_from_condition (self->drops);
	self->resting = FALSE;
	g_set_object (&self->store, store);
	g_set_object (&self->shape, surface);
	self->id = id;
	if (layer != self->layer)
	{
		g_free (self->layer);
		self->layer = g_strdup (layer);
	}
	join (self);
}

/* The condition3d beside it, when nobody said another. */
static void
find_condition (LrgSurfaceDropsComponent *self,
                LrgEntity3D              *entity)
{
	LrgComponent        *c;
	LrgConditionSurface *surface = NULL;
	LrgConditionStore   *store;

	if (self->given || (self->store != NULL && !self->found))
		return;
	c = lrg_entity3d_get_component (entity, LRG_TYPE_CONDITION_COMPONENT);
	store = c != NULL ? _lrg_condition_component_get_place (LRG_CONDITION_COMPONENT (c), &surface) : NULL;
	if (store == self->store)
		return;
	self->found = store != NULL;
	/* its dry matter is a layer of its name, if there is one: blood */
	take_condition (self, store, store != NULL ? lrg_condition_component_get_id (LRG_CONDITION_COMPONENT (c)) : 0, surface,
	                store != NULL && lrg_condition_kinds_find_layer (lrg_condition_store_get_kinds (store), self->liquid) >= 0 ? self->liquid : NULL);
}

/* Drops that are no longer its own must not call it, whoever still holds them. */
static void
let_drops_go (LrgSurfaceDropsComponent *self)
{
	if (self->drops != NULL && !self->given)
	{
		lrg_surface_drops_set_wind (self->drops, NULL, NULL, NULL);
		lrg_surface_drops_set_land (self->drops, NULL, NULL, NULL);
		lrg_surface_drops_set_shelter (self->drops, NULL, NULL, NULL);
	}
	self->blown = FALSE;
	self->bathed = FALSE;
	g_clear_object (&self->drops);
}

static void
restore (LrgSurfaceDropsComponent *self)
{
	g_autoptr(LrgStateBuffer) state = NULL;
	g_autoptr(GError)         error = NULL;
	LrgSurfaceDropsTotals     t;
	const guint8             *data;
	gsize                     size;

	if (self->saved == NULL || self->drops == NULL)
		return;
	data = g_bytes_get_data (self->saved, &size);
	state = lrg_state_buffer_new_from_data (data, size);
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->drops), state, &error))
		g_warning ("surface-drops3d: %s", error->message);
	g_clear_pointer (&self->saved, g_bytes_unref);
	/* what had dried before it was saved is in the air of then: the room gets only
	 * what dries from now on */
	lrg_surface_drops_get_totals (self->drops, &t);
	self->dried = t.dried;
	self->dew = t.dew;
}

static void
ensure_drops (LrgSurfaceDropsComponent *self,
              LrgEntity3D              *entity)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(LrgLiquid)   liquid = NULL;
	g_autoptr(GError)      error = NULL;
	LrgComponent          *on = NULL;

	if (self->given || self->failed)
		return;
	if (self->drops != NULL && self->on != NULL)
		return;
	/* what they lay on is gone, and they with it */
	let_drops_go (self);
	mesh = find_mesh (self, entity, &on);
	if (mesh == NULL)
		return;
	liquid = lrg_liquid_new_preset (self->liquid);
	if (liquid == NULL)
		g_warning ("surface-drops3d: there is no liquid \"%s\"; it is water", self->liquid);
	self->drops = lrg_surface_drops_new (mesh, liquid, self->spacing, self->max, &error);
	if (self->drops == NULL)
	{
		g_warning ("surface-drops3d: %s", error->message);
		self->failed = TRUE;
		return;
	}
	g_set_weak_pointer (&self->on, on);
	self->blown = FALSE;
	self->dried = self->dew = 0.0;
	apply (self);
	if (self->film > 0.0f)
		lrg_surface_drops_add_film (self->drops, NULL, 0.0f, 1e-3 * self->film, 0.0f);
	restore (self);
	join (self);
}

static void
follow_pose (LrgSurfaceDropsComponent *self,
             LrgEntity3D              *entity)
{
	if (self->given || self->on == NULL)
		return;
	if (LRG_IS_CLOTH_COMPONENT (self->on))
	{
		LrgCloth     *cloth = lrg_cloth_component_get_cloth (LRG_CLOTH_COMPONENT (self->on));
		guint         n = 0;
		const gfloat *p = cloth != NULL ? lrg_cloth_get_positions (cloth, &n) : NULL;

		/* they are in the world already */
		if (p != NULL)
			(void) lrg_surface_drops_set_positions (self->drops, p, n / 3);
		return;
	}
	if (LRG_IS_SKINNED_MODEL_COMPONENT (self->on))
	{
		guint         n = 0;
		const gfloat *p = lrg_skinned_model_component_get_palette (LRG_SKINNED_MODEL_COMPONENT (self->on), &n);

		lrg_surface_drops_set_skin (self->drops, p, p != NULL ? n : 0);
	}
	lrg_surface_drops_set_matrix (self->drops, lrg_entity3d_peek_world_matrix (entity));
}

/* ==========================================================================
 * Where they fall
 * ========================================================================== */

/* A drop that falls into a box of particles of its liquid becomes some of them,
 * when it is large enough to be; the rest waits for the next. */
static gboolean
into_particles (LrgSurfaceDropsComponent *self,
                const gfloat             *from,
                const gfloat             *to,
                gdouble                   volume,
                const gfloat             *velocity)
{
	GPtrArray *all = self->boxes;
	guint      i;

	for (i = 0; all != NULL && i < all->len; i++)
	{
		LrgLiquidParticlesComponent *c = g_ptr_array_index (all, i);
		LrgLiquidParticles          *p = lrg_liquid_particles_component_get_particles (c);
		g_autofree gchar            *liquid = NULL;
		gdouble                      went;

		g_object_get (c, "liquid", &liquid, NULL);
		if (p == NULL || g_strcmp0 (liquid, self->liquid) != 0 || volume < 2.0 * lrg_liquid_particles_get_particle_volume (p))
			continue;
		went = lrg_liquid_particles_add_drop (p, 0, to, volume + self->carry, velocity);
		if (went <= 0.0)
			continue;
		self->carry += volume - went;
		return TRUE;
	}
	return FALSE;
}

static gboolean
on_splash (const gfloat *from,
           const gfloat *to,
           gdouble       volume,
           const gfloat *velocity,
           gpointer      data)
{
	return lrg_surface_drops_add_shot (data, from, to, volume, velocity, 0.0f);
}

/* What splashes out of a box of particles against the mesh stays on it. */
static void
catch_splashes (LrgSurfaceDropsComponent *self,
                gfloat                    delta)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_LIQUID_PARTICLES_COMPONENT);
	gfloat               lo[3];
	gfloat               hi[3];
	guint                i;
	guint                k;

	if (all->len == 0)
		return;
	_lrg_surface_drops_get_extent (self->drops, lo, hi);
	for (i = 0; i < all->len; i++)
	{
		LrgLiquidParticles *p = lrg_liquid_particles_component_get_particles (g_ptr_array_index (all, i));
		g_autofree gchar   *liquid = NULL;
		gfloat              a[3];
		gfloat              b[3];
		gboolean            apart = FALSE;

		g_object_get (g_ptr_array_index (all, i), "liquid", &liquid, NULL);
		if (p == NULL || g_strcmp0 (liquid, self->liquid) != 0 || lrg_liquid_particles_get_count (p) == 0 || !_lrg_liquid_particles_get_box (p, a, b))
			continue;
		for (k = 0; k < 3; k++)
			apart |= a[k] > hi[k] || b[k] < lo[k];
		if (!apart)
			(void) lrg_liquid_particles_take (p, lo, hi, 1.5 * delta, on_splash, self->drops);
	}
}

/* Whether a roof, a wall or somebody else stands where the rain comes from. */
static gboolean
is_sheltered (const gfloat *point,
              const gfloat *way,
              gpointer      data)
{
	LrgSurfaceDropsComponent *self = data;
	LrgDynamicsWorld         *physics = self->home != NULL ? lrg_world3d_get_physics (self->home) : NULL;
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent             *body = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;
	const gfloat              up[3] = { -way[0], -way[1], -way[2] };
	const gfloat              from[3] = { point[0] + 0.05f * up[0], point[1] + 0.05f * up[1], point[2] + 0.05f * up[2] };
	LrgRayHit                 hit;

	return physics != NULL && lrg_dynamics_world_raycast (physics, from, up, 60.0f, G_MAXUINT32,
	                                                      body != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)) : G_MAXUINT, &hit);
}

static gboolean
on_fall (const gfloat *from,
         const gfloat *to,
         gdouble       volume,
         const gfloat *velocity,
         gpointer      data)
{
	LrgSurfaceDropsComponent *self = data;
	const gfloat              way[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	LrgDynamicsWorld         *physics = self->home != NULL ? lrg_world3d_get_physics (self->home) : NULL;
	LrgLiquidFlow            *flow = NULL;
	gfloat                    at[3] = { to[0], to[1], to[2] };
	gboolean                  met = FALSE;
	LrgRayHit                 hit;
	guint                     k;

	if (self->splashes && into_particles (self, from, to, volume, velocity))
		return TRUE;
	if (physics != NULL && lrg_dynamics_world_raycast (physics, from, way, 1.0f, G_MAXUINT32, G_MAXUINT, &hit))
	{
		for (k = 0; k < 3; k++)
			at[k] = from[k] + hit.fraction * way[k];
		met = TRUE;
	}
	if (self->waters != NULL && self->waters->len > 0)
	{
		GPtrArray *all = self->waters;
		guint      i;

		for (i = 0; i < all->len && flow == NULL; i++)
		{
			LrgLiquidFlow  *f = lrg_liquid_component_get_flow (g_ptr_array_index (all, i));
			LrgLiquidSample s;

			if (f == NULL || g_strcmp0 (self->liquid, "water") != 0)
				continue;
			/* onto the liquid there, or the floor it can stand on */
			if ((lrg_liquid_field_sample (LRG_LIQUID_FIELD (f), at, &s) && at[1] <= s.surface) || met)
				flow = f;
		}
		if (flow != NULL && lrg_liquid_flow_add_volume (flow, at, 0.0f, (gfloat) volume, NULL) > 0.0f)
			met = TRUE;
	}
	if (met)
		g_signal_emit (self, signals[SIGNAL_LANDED], 0, (gdouble) at[0], (gdouble) at[1], (gdouble) at[2], volume,
		               (gdouble) sqrtf (velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]));
	return met;
}

/* Whether it hangs into a liquid, and how high that stands. */
static void
follow_bath (LrgSurfaceDropsComponent *self)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_LIQUID_COMPONENT);
	gfloat               level = -G_MAXFLOAT;
	gfloat               places[8][3];
	guint                n;
	guint                i;
	guint                k;

	if (all->len == 0)
	{
		/* the liquid is gone; a bath that a game has set itself stays */
		if (self->bathed)
			lrg_surface_drops_set_bath (self->drops, -G_MAXFLOAT);
		self->bathed = FALSE;
		return;
	}
	self->bathed = TRUE;
	n = _lrg_surface_drops_get_places (self->drops, places);
	for (i = 0; i < all->len; i++)
	{
		LrgLiquidFlow *flow = lrg_liquid_component_get_flow (g_ptr_array_index (all, i));

		for (k = 0; k < n && flow != NULL; k++)
		{
			LrgLiquidSample s;

			if (lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), places[k], &s))
				level = MAX (level, s.surface);
		}
	}
	lrg_surface_drops_set_bath (self->drops, level);
}

/* ==========================================================================
 * The air round it
 * ========================================================================== */

/* How dry the air is: of the room when somebody works that out, else as the
 * properties say. */
static void
follow_air (LrgSurfaceDropsComponent *self,
            LrgEntity3D              *entity,
            LrgAirGas               **out_gas,
            guint                    *out_room)
{
	LrgAirFlowComponent *air = lrg_air_flow_component_find (self->home);
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	LrgAirGas           *gas = flow != NULL ? lrg_air_flow_get_gas (flow) : NULL;
	const gfloat        *m = lrg_entity3d_peek_world_matrix (entity);
	gdouble              warm = self->air_temperature;
	gdouble              own = self->surface_temperature;
	gdouble              difference;
	gfloat               speed;

	*out_gas = NULL;
	/* what is not typed in, the condition of the thing may know */
	if (own <= 0.0)
		own = lrg_surface_drops_get_condition_temperature (self->drops);
	if (_lrg_liquid_wind_take (&self->wind, self->home, &speed) != self->blown)
	{
		self->blown = !self->blown;
		lrg_surface_drops_set_wind (self->drops, self->blown ? _lrg_liquid_wind_at : NULL, &self->wind, NULL);
	}
	if (self->transfer <= 0.0f)
	{
		lrg_surface_drops_set_air (self->drops, 0.0, 0.0);
		return;
	}
	difference = lrg_surface_drops_get_vapour_difference (own > 0.0 ? own : warm, warm, self->humidity);
	if (gas != NULL)
	{
		LrgAirSample s;

		if (lrg_air_flow_sample (flow, m + 12, &s) && s.temperature > 100.0f)
		{
			warm = s.temperature;
			difference = lrg_surface_drops_get_vapour_difference (own > 0.0 ? own : warm, warm, 0.0) -
			             s.content[LRG_AIR_WATER_VAPOUR];
			if (!s.outside)
			{
				*out_gas = gas;
				*out_room = s.room;
			}
		}
	}
	lrg_surface_drops_set_air (self->drops, difference, self->transfer);
}

/* What dried is in the air, and dew is out of it. */
static void
settle_steam (LrgSurfaceDropsComponent *self,
              LrgAirGas                *gas,
              guint                     room)
{
	const LrgLiquid      *l = lrg_surface_drops_get_liquid (self->drops);
	LrgSurfaceDropsTotals t;
	gdouble               mass;

	lrg_surface_drops_get_totals (self->drops, &t);
	/* dew is water; of what dries the dry matter stays */
	mass = (t.dried - self->dried) * (l->density - self->solids) - (t.dew - self->dew) * l->density;
	if (gas != NULL && fabs (mass) > 0.0)
		(void) lrg_air_gas_release (gas, room, LRG_AIR_WATER_VAPOUR, mass,
		                            self->surface_temperature > 0.0f ? self->surface_temperature : self->air_temperature);
	self->dried = t.dried;
	self->dew = t.dew;
}

/* ==========================================================================
 * Component
 * ========================================================================== */

static void
lrg_surface_drops_component_late_update (LrgComponent *component,
                                         gfloat        delta)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (component);
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	LrgWorld3D               *world = lrg_component_get_world3d (component);
	LrgAirGas                *gas = NULL;
	guint                     room = 0;
	g_autoptr(LrgSurfaceDrops) drops = NULL;

	if (entity == NULL || world == NULL || !(delta > 0.0f))
		return;
	g_set_weak_pointer (&self->home, world);
	if (!is_on (self, entity))
		return;
	ensure_drops (self, entity);
	if (self->drops == NULL)
		return;
	find_condition (self, entity);
	if (self->resting)
	{
		if (self->unseen > REST)
			return;
		(void) lrg_surface_drops_wake_from_condition (self->drops);
		self->resting = FALSE;
	}
	/* nobody looks: a few long steps do */
	self->owed += MIN (delta, SLOWEST);
	if (++self->unseen > 30 && self->owed < 0.1f && self->sleeps && !_lrg_air_share_is_offline (world))
		return;
	if (self->unseen > REST && self->sleeps && self->store != NULL && !_lrg_air_share_is_offline (world))
	{
		(void) lrg_surface_drops_rest_in_condition (self->drops);
		self->resting = TRUE;
		return;
	}
	delta = self->owed;
	self->owed = 0.0f;
	follow_pose (self, entity);
	if (!self->given)
	{
		lrg_surface_drops_set_land (self->drops, on_fall, self, NULL);
		follow_air (self, entity, &gas, &room);
		follow_bath (self);
		if (self->rain > 0.0f)
		{
			gfloat way[3] = { 0.0f, -8.0f, 0.0f };

			if (self->blown)
			{
				gfloat w[3];

				_lrg_liquid_wind_at (lrg_entity3d_peek_world_matrix (entity) + 12, w, &self->wind);
				way[0] = w[0];
				way[2] = w[2];
			}
			lrg_surface_drops_set_shelter (self->drops, self->shelter ? is_sheltered : NULL, self, NULL);
			(void) lrg_surface_drops_add_rain (self->drops, way, self->rain / 3600.0, delta);
		}
		if (self->sweat > 0.0f)
			(void) lrg_surface_drops_add_sweat (self->drops, self->sweat / 3600.0 / 1.8, 2e5, delta);
		if (self->splashes)
			catch_splashes (self, delta);
	}
	/* once for all that fall in this step */
	self->waters = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	self->boxes = self->splashes ? lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_PARTICLES_COMPONENT) : NULL;
	/* who hears of a drop that lands may change what makes others of them */
	drops = g_object_ref (self->drops);
	lrg_surface_drops_advance (drops, MIN (delta, SLOWEST));
	g_clear_pointer (&self->waters, g_ptr_array_unref);
	g_clear_pointer (&self->boxes, g_ptr_array_unref);
	if (!self->given && self->drops == drops)
		settle_steam (self, gas, room);
}

typedef struct
{
	LrgSurfaceDropsComponent *self;
} DropsDraw;

static void
drops_draw_free (gpointer data)
{
	g_object_unref (((DropsDraw *) data)->self);
	g_free (data);
}

static void
draw_drops (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	LrgSurfaceDropsComponent *self = ((DropsDraw *) item->user_data)->self;
	LrgWorld3DRenderer       *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet              *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;

	if (category != LRG_RENDER_CATEGORY_TRANSPARENT || lights == NULL || self->drops == NULL)
		return;
	self->unseen = 0;
	if (lrg_world3d_renderer_is_depth_pass (renderer))
		_lrg_surface_drops_renderer_draw_depth (self->renderer, self->drops, lights);
	else
		(void) lrg_surface_drops_renderer_draw (self->renderer, self->drops, lights);
}

static void
lrg_surface_drops_component_collect_render (LrgComponent  *component,
                                            LrgRenderList *list)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (component);
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	LrgRenderItem             item;
	LrgBoundingBox3D          local;
	DropsDraw                *d;
	gfloat                    lo[3];
	gfloat                    hi[3];

	if (entity == NULL || self->drops == NULL || self->off)
		return;
	/* one that rests has nothing to draw: it is only told that somebody looks */
	if (self->resting)
		_lrg_surface_drops_get_extent (self->drops, lo, hi);
	else if (!_lrg_surface_drops_get_bounds (self->drops, lo, hi))
		return;
	lrg_render_item_init_for_entity (&item, entity, component);
	lrg_math3d_identity (item.world_matrix);
	local.min.x = lo[0];
	local.min.y = lo[1];
	local.min.z = lo[2];
	local.max.x = hi[0];
	local.max.y = hi[1];
	local.max.z = hi[2];
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED | LRG_RENDER_ITEM_FLAG_DRAWS_DEPTH);
	/* after the liquids, which it may stand in */
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x203u;
	lrg_render_item_set_local_bounds (&item, &local);
	if (!lrg_render_list_accepts (list, &item))
		return;
	{
		/* what is in the material is the condition's to show, where it does; and not twice */
		LrgComponent *condition = lrg_entity3d_get_component (entity, LRG_TYPE_CONDITION_COMPONENT);

		_lrg_surface_drops_set_soaked_shown (self->drops, condition != NULL && (_lrg_condition_component_get_shows (LRG_CONDITION_COMPONENT (condition)) & LRG_CONDITION_SHOWS_WATER) != 0);
	}
	d = g_new0 (DropsDraw, 1);
	d->self = g_object_ref (self);
	item.draw_func = draw_drops;
	item.user_data = d;
	item.user_data_destroy = drops_draw_free;
	lrg_render_list_add (list, &item);
}

static void
lrg_surface_drops_component_world_exited (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (component);

	if (self->drops != NULL && !self->given)
	{
		lrg_surface_drops_set_wind (self->drops, NULL, NULL, NULL);
		lrg_surface_drops_set_land (self->drops, NULL, NULL, NULL);
		lrg_surface_drops_set_shelter (self->drops, NULL, NULL, NULL);
	}
	self->blown = FALSE;
	g_clear_weak_pointer (&self->home);
}

static gfloat *
place_of (LrgSurfaceDropsComponent *self,
          guint                     id)
{
	switch (id)
	{
	case PROP_ADVANCING: return &self->advancing;
	case PROP_RECEDING: return &self->receding;
	case PROP_UNEVENNESS: return &self->unevenness;
	case PROP_SPACING: return &self->spacing;
	case PROP_RAIN: return &self->rain;
	case PROP_SWEAT: return &self->sweat;
	case PROP_FILM: return &self->film;
	case PROP_UPTAKE: return &self->uptake;
	case PROP_CAPACITY: return &self->capacity;
	case PROP_SURFACE_TEMPERATURE: return &self->surface_temperature;
	case PROP_AIR_TEMPERATURE: return &self->air_temperature;
	case PROP_HUMIDITY: return &self->humidity;
	case PROP_TRANSFER: return &self->transfer;
	case PROP_SMALLEST: return &self->smallest;
	case PROP_THICKNESS: return &self->thickness;
	case PROP_SOLIDS: return &self->solids;
	case PROP_PATCHES: return &self->patches;
	case PROP_PATCH_SIZE: return &self->patch_size;
	default: return NULL;
	}
}

static void
lrg_surface_drops_component_get_property (GObject    *object,
                                          guint       id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (object);
	const gfloat             *f = place_of (self, id);

	if (f != NULL)
		g_value_set_float (value, *f);
	else if (id == PROP_LIQUID)
		g_value_set_string (value, self->liquid);
	else if (id == PROP_MAX)
		g_value_set_uint (value, self->max);
	else if (id == PROP_SUBMESH)
		g_value_set_int (value, self->submesh);
	else if (id == PROP_SLEEPS)
		g_value_set_boolean (value, self->sleeps);
	else if (id == PROP_MATERIAL)
		g_value_set_string (value, self->material);
	else if (id == PROP_SPLASHES)
		g_value_set_boolean (value, self->splashes);
	else if (id == PROP_SHELTER)
		g_value_set_boolean (value, self->shelter);
	else if (id == PROP_QUALITY)
		g_value_set_enum (value, lrg_surface_drops_renderer_get_quality (self->renderer));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
lrg_surface_drops_component_set_property (GObject      *object,
                                          guint         id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (object);
	gfloat                   *f = place_of (self, id);

	if (f != NULL)
		*f = g_value_get_float (value);
	else if (id == PROP_LIQUID)
	{
		g_free (self->liquid);
		self->liquid = g_value_dup_string (value);
	}
	else if (id == PROP_MAX)
		self->max = g_value_get_uint (value);
	else if (id == PROP_SUBMESH)
		self->submesh = g_value_get_int (value);
	else if (id == PROP_SLEEPS)
		self->sleeps = g_value_get_boolean (value);
	else if (id == PROP_MATERIAL)
	{
		g_free (self->material);
		self->material = g_value_dup_string (value);
	}
	else if (id == PROP_SPLASHES)
		self->splashes = g_value_get_boolean (value);
	else if (id == PROP_SHELTER)
		self->shelter = g_value_get_boolean (value);
	else if (id == PROP_QUALITY)
		lrg_surface_drops_renderer_set_quality (self->renderer, g_value_get_enum (value));
	else
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
		return;
	}
	if (id == PROP_SMALLEST)
		lrg_surface_drops_renderer_set_smallest (self->renderer, self->smallest);
	/* these are of how it is made */
	if (!self->given && (id == PROP_LIQUID || id == PROP_SPACING || id == PROP_MAX || id == PROP_SUBMESH || id == PROP_FILM))
	{
		let_drops_go (self);
		self->failed = FALSE;
	}
	else if (id == PROP_ADVANCING || id == PROP_RECEDING || id == PROP_UNEVENNESS || id == PROP_UPTAKE || id == PROP_CAPACITY ||
	         id == PROP_MATERIAL || id == PROP_THICKNESS || id == PROP_SOLIDS || id == PROP_PATCHES || id == PROP_PATCH_SIZE)
	{
		if (id == PROP_ADVANCING || id == PROP_RECEDING)
			self->typed[0] = TRUE;
		if (id == PROP_UPTAKE || id == PROP_CAPACITY)
			self->typed[1] = TRUE;
		apply (self);
	}
}

static void
lrg_surface_drops_component_finalize (GObject *object)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (object);

	let_drops_go (self);
	_lrg_liquid_wind_clear (&self->wind);
	g_clear_object (&self->renderer);
	g_clear_weak_pointer (&self->on);
	g_clear_weak_pointer (&self->home);
	g_free (self->liquid);
	g_free (self->material);
	g_free (self->layer);
	g_free (self->save_id);
	g_clear_object (&self->store);
	g_clear_object (&self->shape);
	g_clear_pointer (&self->saved, g_bytes_unref);
	G_OBJECT_CLASS (lrg_surface_drops_component_parent_class)->finalize (object);
}

static void
lrg_surface_drops_component_class_init (LrgSurfaceDropsComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_surface_drops_component_get_property;
	object_class->set_property = lrg_surface_drops_component_set_property;
	object_class->finalize = lrg_surface_drops_component_finalize;
	component_class->late_update = lrg_surface_drops_component_late_update;
	component_class->collect_render = lrg_surface_drops_component_collect_render;
	component_class->world_exited = lrg_surface_drops_component_world_exited;

	/**
	 * LrgSurfaceDropsComponent:liquid:
	 *
	 * What the drops are of, a name of lrg_liquid_new_preset().
	 *
	 * Since: 0.38
	 */
	props[PROP_LIQUID] = g_param_spec_string ("liquid", NULL, "What the drops are of", "water", rw);

	/**
	 * LrgSurfaceDropsComponent:advancing-angle:
	 *
	 * lrg_surface_drops_set_angles().
	 *
	 * Since: 0.38
	 */
	props[PROP_ADVANCING] = g_param_spec_float ("advancing-angle", NULL, "Angle before a drop moves on", 0.0f, 178.0f, 70.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:receding-angle:
	 *
	 * lrg_surface_drops_set_angles().
	 *
	 * Since: 0.38
	 */
	props[PROP_RECEDING] = g_param_spec_float ("receding-angle", NULL, "Angle before a drop draws back", 0.0f, 178.0f, 40.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:unevenness:
	 *
	 * lrg_surface_drops_set_unevenness().
	 *
	 * Since: 0.38
	 */
	props[PROP_UNEVENNESS] = g_param_spec_float ("unevenness", NULL, "How much the grip differs from spot to spot", 0.0f, 1.0f, 0.25f, rw);

	/**
	 * LrgSurfaceDropsComponent:spacing:
	 *
	 * How far apart the points may be that keep the film, in metres; 0 leaves the
	 * mesh as it is.
	 *
	 * Since: 0.38
	 */
	props[PROP_SPACING] = g_param_spec_float ("spacing", NULL, "Between the points that keep the film", 0.0f, 1000.0f, 0.01f, rw);

	/**
	 * LrgSurfaceDropsComponent:max-drops:
	 *
	 * The most drops there will be.
	 *
	 * Since: 0.38
	 */
	props[PROP_MAX] = g_param_spec_uint ("max-drops", NULL, "The most drops", 1, LRG_SURFACE_DROPS_MAX, 4096, rw);

	/**
	 * LrgSurfaceDropsComponent:submesh:
	 *
	 * The part of the mesh they lie on, -1 for all of it.
	 *
	 * Since: 0.38
	 */
	props[PROP_SUBMESH] = g_param_spec_int ("submesh", NULL, "The part they lie on", -1, G_MAXINT, -1, rw);

	/**
	 * LrgSurfaceDropsComponent:rain:
	 *
	 * How hard it rains on it, in mm an hour: 2 is a drizzle, 10 rain, 50 a
	 * cloudburst.
	 *
	 * Since: 0.38
	 */
	props[PROP_RAIN] = g_param_spec_float ("rain", NULL, "Rain on it, mm an hour", 0.0f, 10000.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:sweat:
	 *
	 * How much it sweats, in litres an hour for all of a grown person: 0.5 at
	 * work, 1.5 in a race.
	 *
	 * Since: 0.38
	 */
	props[PROP_SWEAT] = g_param_spec_float ("sweat", NULL, "Sweat, litres an hour from a person", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:film:
	 *
	 * How wet it is at first, in millimetres.
	 *
	 * Since: 0.38
	 */
	props[PROP_FILM] = g_param_spec_float ("film", NULL, "Film on it at first, mm", 0.0f, 10.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:uptake:
	 *
	 * How fast it drinks, kg/(m2 s^1/2).
	 *
	 * Since: 0.38
	 */
	props[PROP_UPTAKE] = g_param_spec_float ("uptake", NULL, "How fast it drinks", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:capacity:
	 *
	 * How much it can hold, kg/m2.
	 *
	 * Since: 0.38
	 */
	props[PROP_CAPACITY] = g_param_spec_float ("capacity", NULL, "How much it holds, kg/m2", 0.0f, 10000.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:surface-temperature:
	 *
	 * Of what they lie on, in kelvin; colder than the dew point it sweats.  0: as
	 * warm as the air.
	 *
	 * Since: 0.38
	 */
	props[PROP_SURFACE_TEMPERATURE] = g_param_spec_float ("surface-temperature", NULL, "Of the surface, K", 0.0f, 5000.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:air-temperature:
	 *
	 * In kelvin, where no `air-flow3d` knows better.
	 *
	 * Since: 0.38
	 */
	props[PROP_AIR_TEMPERATURE] = g_param_spec_float ("air-temperature", NULL, "Of the air, K", 1.0f, 5000.0f, 293.15f, rw);

	/**
	 * LrgSurfaceDropsComponent:humidity:
	 *
	 * Of the air, 0 to 1, where no `air-flow3d` knows better.
	 *
	 * Since: 0.38
	 */
	props[PROP_HUMIDITY] = g_param_spec_float ("humidity", NULL, "Of the air", 0.0f, 1.0f, 0.5f, rw);

	/**
	 * LrgSurfaceDropsComponent:transfer:
	 *
	 * How fast air carries steam to and from it, m/s: 0.003 in a still room, 0.02 in
	 * wind; 0: it neither dries nor dews.
	 *
	 * Since: 0.38
	 */
	props[PROP_TRANSFER] = g_param_spec_float ("transfer", NULL, "How fast air carries steam, m/s", 0.0f, 10.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:smallest:
	 *
	 * lrg_surface_drops_renderer_set_smallest().
	 *
	 * Since: 0.38
	 */
	props[PROP_SMALLEST] = g_param_spec_float ("smallest", NULL, "Pixels a drop needs to be drawn as one", 0.1f, 1000.0f, 2.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:sleeps:
	 *
	 * Whether ten steps a second do while nobody has seen it for half a second.
	 *
	 * Since: 0.38
	 */
	props[PROP_SLEEPS] = g_param_spec_boolean ("sleeps", NULL, "Works less while nobody looks", TRUE, rw);

	/**
	 * LrgSurfaceDropsComponent:material:
	 *
	 * What it is made of, a name of the library: "skin", "waxed-cotton".  Says how it
	 * wets and drinks; angles, uptake and capacity that are set go before it.  See
	 * lrg_surface_drops_set_material().
	 *
	 * Since: 0.38
	 */
	props[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "What it is made of", NULL, rw);

	/**
	 * LrgSurfaceDropsComponent:thickness:
	 *
	 * Of the material, in metres: how much it can hold goes by that.
	 *
	 * Since: 0.38
	 */
	props[PROP_THICKNESS] = g_param_spec_float ("thickness", NULL, "Of the material, m", 0.0f, 1000.0f, 0.001f, rw);

	/**
	 * LrgSurfaceDropsComponent:solids:
	 *
	 * lrg_surface_drops_set_solids().
	 *
	 * Since: 0.38
	 */
	props[PROP_SOLIDS] = g_param_spec_float ("solids", NULL, "Dry matter of the liquid, kg/m3", 0.0f, 20000.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:splashes:
	 *
	 * Whether what splashes out of a `liquid-particles3d` of the same liquid stays on
	 * it, and what falls off goes back into one.  On the graphics card this waits for
	 * the card in each update in which the two are near each other.
	 *
	 * Since: 0.38
	 */
	props[PROP_SPLASHES] = g_param_spec_boolean ("splashes", NULL, "Takes splashes of particles", FALSE, rw);

	/**
	 * LrgSurfaceDropsComponent:shelter:
	 *
	 * Whether the bodies of the physics keep rain off it.
	 *
	 * Since: 0.38
	 */
	props[PROP_SHELTER] = g_param_spec_boolean ("shelter", NULL, "Roofs keep rain off", TRUE, rw);

	/**
	 * LrgSurfaceDropsComponent:patches:
	 *
	 * lrg_surface_drops_set_patches(): how much cleaner some places are.
	 *
	 * Since: 0.38
	 */
	props[PROP_PATCHES] = g_param_spec_float ("patches", NULL, "How much the angles differ from patch to patch", 0.0f, 1.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:patch-size:
	 *
	 * In metres.
	 *
	 * Since: 0.38
	 */
	props[PROP_PATCH_SIZE] = g_param_spec_float ("patch-size", NULL, "How large patches are, m", 1e-4f, 1000.0f, 0.02f, rw);

	/**
	 * LrgSurfaceDropsComponent:quality:
	 *
	 * lrg_surface_drops_renderer_set_quality(): low, high or full.
	 *
	 * Since: 0.38
	 */
	props[PROP_QUALITY] = g_param_spec_enum ("quality", NULL, "How they are drawn", LRG_TYPE_SURFACE_DROPS_QUALITY,
	                                         LRG_SURFACE_DROPS_QUALITY_HIGH, rw);

	g_object_class_install_properties (object_class, N_PROPS, props);
	{
		/* what the laws have as constants, for files and the editor */
		guint                  n;
		const SurfaceDropsLaw *laws = _lrg_surface_drops_list_laws (&n);
		guint                  i;

		for (i = 0; i < n; i++)
			lrg_substance_part_register_setting ("drops", laws[i].name, laws[i].unit, laws[i].real, laws[i].meaning);
	}

	/**
	 * LrgSurfaceDropsComponent::landed:
	 * @self: the component
	 * @x: where, in the world
	 * @y: where
	 * @z: where
	 * @volume: m3
	 * @speed: m/s
	 *
	 * A drop that fell off has landed on something.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_LANDED] = g_signal_new ("landed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 5,
	                                       G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lrg_surface_drops_component_init (LrgSurfaceDropsComponent *self)
{
	self->renderer = lrg_surface_drops_renderer_new ();
	self->liquid = g_strdup ("water");
	self->advancing = 70.0f;
	self->receding = 40.0f;
	self->unevenness = 0.25f;
	self->spacing = 0.01f;
	self->max = 4096;
	self->submesh = -1;
	self->air_temperature = 293.15f;
	self->humidity = 0.5f;
	self->smallest = 2.0f;
	self->sleeps = TRUE;
	self->thickness = 0.001f;
	self->shelter = TRUE;
	self->patch_size = 0.02f;
	_lrg_liquid_wind_init (&self->wind);
}

LrgSurfaceDropsComponent *
lrg_surface_drops_component_new (LrgSurfaceDrops *drops)
{
	LrgSurfaceDropsComponent *self = g_object_new (LRG_TYPE_SURFACE_DROPS_COMPONENT, NULL);

	g_return_val_if_fail (drops == NULL || LRG_IS_SURFACE_DROPS (drops), self);
	if (drops != NULL)
	{
		self->drops = g_object_ref (drops);
		self->given = TRUE;
	}
	return self;
}

LrgSurfaceDrops *
lrg_surface_drops_component_get_drops (LrgSurfaceDropsComponent *self)
{
	g_return_val_if_fail (LRG_IS_SURFACE_DROPS_COMPONENT (self), NULL);
	return self->drops;
}

LrgSurfaceDropsRenderer *
lrg_surface_drops_component_get_renderer (LrgSurfaceDropsComponent *self)
{
	g_return_val_if_fail (LRG_IS_SURFACE_DROPS_COMPONENT (self), NULL);
	return self->renderer;
}

gdouble
_lrg_surface_drops_component_get_load (LrgEntity3D *entity,
                                       gdouble     *out_area)
{
	LrgComponent             *c = lrg_entity3d_get_component (entity, LRG_TYPE_SURFACE_DROPS_COMPONENT);
	LrgSurfaceDropsComponent *self = c != NULL ? LRG_SURFACE_DROPS_COMPONENT (c) : NULL;

	*out_area = 1.0;
	if (self == NULL || self->drops == NULL || self->off || !lrg_component_get_enabled (c))
		return 0.0;
	*out_area = MAX (lrg_surface_drops_get_area (self->drops), 1e-9);
	return _lrg_surface_drops_get_mass (self->drops);
}

void
lrg_surface_drops_component_set_condition (LrgSurfaceDropsComponent *self,
                                           LrgConditionStore        *store,
                                           guint32                   id,
                                           LrgConditionSurface      *surface,
                                           const gchar              *layer)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS_COMPONENT (self));
	g_return_if_fail (store == NULL || LRG_IS_CONDITION_STORE (store));
	g_return_if_fail (surface == NULL || LRG_IS_CONDITION_SURFACE (surface));
	self->found = FALSE;
	take_condition (self, store, id, surface, layer);
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

static const gchar *
lrg_surface_drops_component_get_save_id (LrgSaveable *saveable)
{
	return _lrg_make_save_id (LRG_COMPONENT (saveable), "surface-drops", &LRG_SURFACE_DROPS_COMPONENT (saveable)->save_id);
}

static gboolean
lrg_surface_drops_component_save (LrgSaveable     *saveable,
                                  LrgSaveContext  *context,
                                  GError         **error)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (saveable);
	g_autoptr(LrgStateBuffer) state = NULL;
	g_autofree gchar         *text = NULL;
	const guint8             *data;
	gsize                     size;

	(void) error;
	if (self->saved != NULL)
	{
		data = g_bytes_get_data (self->saved, &size);
		text = g_base64_encode (data, size);
	}
	else if (self->drops != NULL && !self->given)
	{
		state = lrg_state_buffer_new ();
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->drops), state);
		data = lrg_state_buffer_get_data (state, &size);
		text = g_base64_encode (data, size);
	}
	if (text != NULL)
		lrg_save_context_write_string (context, "drops", text);
	return TRUE;
}

static gboolean
lrg_surface_drops_component_load (LrgSaveable     *saveable,
                                  LrgSaveContext  *context,
                                  GError         **error)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (saveable);
	const gchar              *text = lrg_save_context_read_string (context, "drops", NULL);

	(void) error;
	g_clear_pointer (&self->saved, g_bytes_unref);
	if (text != NULL)
	{
		gsize   size;
		guchar *data = g_base64_decode (text, &size);

		self->saved = g_bytes_new_take (data, size);
	}
	self->resting = FALSE;
	restore (self);
	return TRUE;
}

static void
lrg_surface_drops_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_surface_drops_component_get_save_id;
	iface->save = lrg_surface_drops_component_save;
	iface->load = lrg_surface_drops_component_load;
}
