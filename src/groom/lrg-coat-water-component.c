/* lrg-coat-water-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-coat-water-component.h"
#include "lrg-groom-component.h"
#include "../air/lrg-air-flow-component.h"
#include "../core/lrg-math3d.h"
#include "../liquid/lrg-liquid-component.h"
#include "../scene/lrg-mesh-data.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-condition-component.h"
#include "../substance/lrg-make-level-private.h"
#include "../substance/lrg-substance-parts.h"
#include "../substance/lrg-surface-drops-component.h"
#include "../substance/lrg-weight-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"

#define SLOWEST (0.25f)   /* s, the longest step of a frame */
#define EVERY   (0.05f)   /* s between two looks at it */

struct _LrgCoatWaterComponent
{
	LrgComponent             parent_instance;
	gchar                   *material;
	guint                    spots;
	gdouble                  body_mass;
	gdouble                  rain;            /* mm an hour on top of the weather's */

	LrgCoatWater            *water;
	guint                    corners, faces;  /* of the mesh it was made for */
	gboolean                 failed;
	guint                    generation;      /* of the parts, when they were asked */
	gboolean                 is_on;
	gfloat                   owed;
	gfloat                   last[3];
	gboolean                 has_last;
	gdouble                  dried;           /* that the air knows of */
	gdouble                  weighs;          /* that the weight knows of */
	GBytes                  *past;            /* a save that waits for its mesh */
	gchar                   *save_id;
};

static void lrg_coat_water_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCoatWaterComponent, lrg_coat_water_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_coat_water_component_saveable_init))

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_SPOTS,
	PROP_BODY_MASS,
	PROP_RAIN,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static LrgGroomComponent *
get_groom (LrgEntity3D *entity)
{
	LrgComponent *groom = lrg_entity3d_get_component (entity, LRG_TYPE_GROOM_COMPONENT);

	return groom != NULL ? LRG_GROOM_COMPONENT (groom) : NULL;
}

/* the coat is as if nothing had ever been */
static void
forget (LrgCoatWaterComponent *self,
        LrgEntity3D           *entity)
{
	LrgGroomComponent *groom = entity != NULL ? get_groom (entity) : NULL;
	LrgComponent      *weight = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT) : NULL;

	if (self->water != NULL && groom != NULL && lrg_groom_component_get_water (groom) == self->water)
		lrg_groom_component_set_water (groom, NULL);
	if (weight != NULL && self->weighs != 0.0)
	{
		gdouble load = 0.0;

		g_object_get (weight, "load", &load, NULL);
		g_object_set (weight, "load", MAX (load - self->weighs, 0.0), NULL);
	}
	self->weighs = self->dried = 0.0;
	if (self->water != NULL)
		lrg_coat_water_set_drops (self->water, NULL);
	g_clear_object (&self->water);
}

/* a save that came before there was a coat */
static void
take_past (LrgCoatWaterComponent *self)
{
	g_autoptr(GBytes) past = g_steal_pointer (&self->past);
	g_autoptr(GError) error = NULL;
	LrgCoatTotals     t;

	if (past == NULL)
		return;
	if (!lrg_coat_water_load (self->water, past, &error))
	{
		g_message ("coat-water3d: a coat was saved otherwise than it is described now, and is dry: %s", error->message);
		return;
	}
	/* what had dried by then is in the air of the save already */
	lrg_coat_water_get_totals (self->water, &t);
	self->dried = t.dried;
}

static gboolean
ensure_water (LrgCoatWaterComponent *self,
              LrgEntity3D           *entity)
{
	LrgComponent                  *renderer = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	const LrgMeshData             *mesh = renderer != NULL ? lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer)) : NULL;
	LrgGroomComponent             *groom = get_groom (entity);
	g_autoptr(LrgConditionSurface) skin = NULL;
	g_autoptr(GError)              error = NULL;
	LrgCoatTraits                  traits;
	const gfloat                  *positions;
	const guint32                 *indices;
	gsize                          n_floats, n_indices;

	/* another mesh has its spots elsewhere: the coat begins anew.  One that is only bent has as many corners. */
	if (self->water != NULL && mesh != NULL && lrg_mesh_data_get_n_triangles (mesh) > 0 &&
	    (lrg_mesh_data_get_n_vertices (mesh) != self->corners || lrg_mesh_data_get_n_triangles (mesh) != self->faces))
		forget (self, entity);
	if (self->water != NULL)
	{
		if (groom != NULL && lrg_groom_component_get_water (groom) != self->water)
			lrg_groom_component_set_water (groom, self->water);
		return TRUE;
	}
	if (self->failed || mesh == NULL || lrg_mesh_data_get_n_triangles (mesh) == 0)
		return FALSE;
	if (!lrg_coat_traits_init (&traits, NULL, self->material))
	{
		g_warning ("coat-water3d: \"%s\" is no material of a coat (it has no fibre-radius and coat-depth); there are dog-coat, otter-fur, duck-feathers, sheep-fleece, human-hair",
		           self->material != NULL ? self->material : "");
		self->failed = TRUE;
		return FALSE;
	}
	positions = lrg_mesh_data_get_positions (mesh, &n_floats);
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	/* by place, not by texture: the spots of a coat are where its roots are */
	skin = lrg_condition_surface_new_mesh (positions, n_floats, NULL, indices, n_indices, self->spots, &error);
	if (skin == NULL)
	{
		g_warning ("coat-water3d: %s", error->message);
		self->failed = TRUE;
		return FALSE;
	}
	self->water = lrg_coat_water_new (skin, &traits);
	lrg_coat_water_set_owner (self->water, G_OBJECT (entity));
	self->corners = lrg_mesh_data_get_n_vertices (mesh);
	self->faces = lrg_mesh_data_get_n_triangles (mesh);
	if (groom != NULL)
		lrg_groom_component_set_water (groom, self->water);
	take_past (self);
	return TRUE;
}

/* the water it hangs into, and how fast that goes past it */
static void
follow_bath (LrgCoatWaterComponent *self,
             LrgWorld3D            *world,
             const gfloat          *at,
             const gfloat          *moves)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	gdouble              level = -G_MAXDOUBLE, speed = 0.0;
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgLiquidFlow  *flow = lrg_liquid_component_get_flow (g_ptr_array_index (all, i));
		LrgLiquidSample s;

		if (flow == NULL || !lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), at, &s) || !(s.surface > level) || !(s.surface > s.floor))
			continue;
		level = s.surface;
		speed = sqrt ((s.velocity[0] - moves[0]) * (s.velocity[0] - moves[0]) + (s.velocity[1] - moves[1]) * (s.velocity[1] - moves[1]) +
		              (s.velocity[2] - moves[2]) * (s.velocity[2] - moves[2]));
	}
	lrg_coat_water_set_bath (self->water, level, speed);
}

/* the weather of the level, or the air of the room; what dries is in it */
static void
follow_air (LrgCoatWaterComponent *self,
            LrgWorld3D            *world,
            const gfloat          *at,
            const gfloat          *moves)
{
	LrgAirFlowComponent *air = lrg_air_flow_component_find (world);
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	g_autoptr(GPtrArray) levels = lrg_world3d_get_components_of_type (world, LRG_TYPE_CONDITION_WORLD_COMPONENT);
	LrgConditionWeather  weather;
	LrgAirSample         s;
	LrgCoatTotals        t;

	lrg_condition_weather_init (&weather);
	if (levels->len > 0)
	{
		gdouble rain = 0.0, warm = 20.0;

		g_object_get (g_ptr_array_index (levels, 0), "temperature", &warm, "humidity", &weather.humidity, "wind", &weather.wind, "rain", &rain, NULL);
		weather.temperature = warm + 273.15;
		weather.rain = rain / 3600.0;
	}
	if (flow != NULL && lrg_air_flow_sample (flow, at, &s) && s.temperature > 100.0f)
	{
		const gfloat w[3] = { s.velocity[0] - moves[0], s.velocity[1] - moves[1], s.velocity[2] - moves[2] };
		const gdouble rain = s.outside ? weather.rain : 0.0;

		lrg_condition_weather_init_air (&weather, &s, sqrt (w[0] * w[0] + w[1] * w[1] + w[2] * w[2]));
		weather.rain = rain;
		lrg_coat_water_get_totals (self->water, &t);
		if (!s.outside && fabs (t.dried - self->dried) > 1e-9)
			(void) lrg_air_gas_release (lrg_air_flow_get_gas (flow), s.room, LRG_AIR_WATER_VAPOUR, t.dried - self->dried, s.temperature);
		self->dried = t.dried;
	}
	else
		weather.wind = MAX (weather.wind, sqrt (moves[0] * moves[0] + moves[1] * moves[1] + moves[2] * moves[2]));
	weather.rain += self->rain / 3600.0;
	lrg_coat_water_set_weather (self->water, &weather);
}

static void
lrg_coat_water_component_late_update (LrgComponent *component,
                                      gfloat        delta)
{
	LrgCoatWaterComponent *self = LRG_COAT_WATER_COMPONENT (component);
	LrgEntity3D           *entity = lrg_component_get_entity (component);
	LrgWorld3D            *world = lrg_component_get_world3d (component);
	const gfloat          *m;
	gfloat                 moves[3] = { 0.0f, 0.0f, 0.0f };
	LrgComponent          *other;
	guint                  k;

	if (entity == NULL || world == NULL || !(delta > 0.0f))
		return;
	if (self->generation != lrg_substance_parts_get_generation () || self->generation == 0)
	{
		self->generation = lrg_substance_parts_get_generation ();
		self->is_on = lrg_substance_part_is_on (G_OBJECT (entity), "coats");
		if (self->water != NULL)
			lrg_coat_water_set_owner (self->water, G_OBJECT (entity));
	}
	if (!self->is_on)
	{
		forget (self, entity);
		return;
	}
	if (!ensure_water (self, entity))
		return;
	self->owed += MIN (delta, SLOWEST);
	if (self->owed < EVERY)
		return;
	delta = self->owed;
	self->owed = 0.0f;
	m = lrg_entity3d_peek_world_matrix (entity);
	for (k = 0; k < 3; k++)
	{
		if (self->has_last)
			moves[k] = (m[12 + k] - self->last[k]) / delta;
		self->last[k] = m[12 + k];
	}
	/* one that was put somewhere else did not swim there */
	if (moves[0] * moves[0] + moves[1] * moves[1] + moves[2] * moves[2] > 900.0f)
		memset (moves, 0, sizeof moves);
	self->has_last = TRUE;
	lrg_coat_water_set_pose (self->water, m, NULL);
	follow_bath (self, world, m + 12, moves);
	follow_air (self, world, m + 12, moves);
	other = lrg_entity3d_get_component (entity, LRG_TYPE_SURFACE_DROPS_COMPONENT);
	if (other != NULL && lrg_surface_drops_component_get_drops (LRG_SURFACE_DROPS_COMPONENT (other)) != NULL)
		lrg_coat_water_set_drops (self->water, lrg_surface_drops_component_get_drops (LRG_SURFACE_DROPS_COMPONENT (other)));
	else
		lrg_coat_water_set_drops (self->water, NULL);
	lrg_coat_water_advance (self->water, delta);
	other = lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT);
	if (other != NULL)
	{
		LrgCoatTotals t;

		lrg_coat_water_get_totals (self->water, &t);
		/* a gram is not worth the work */
		if (fabs (t.mass - self->weighs) > 1e-3)
		{
			gdouble load = 0.0;

			g_object_get (other, "load", &load, NULL);
			g_object_set (other, "load", MAX (load + t.mass - self->weighs, 0.0), NULL);
			self->weighs = t.mass;
		}
	}
}

static void
lrg_coat_water_component_dispose (GObject *object)
{
	LrgCoatWaterComponent *self = LRG_COAT_WATER_COMPONENT (object);

	if (self->water != NULL)
		lrg_coat_water_set_drops (self->water, NULL);
	g_clear_object (&self->water);
	G_OBJECT_CLASS (lrg_coat_water_component_parent_class)->dispose (object);
}

static void
lrg_coat_water_component_finalize (GObject *object)
{
	LrgCoatWaterComponent *self = LRG_COAT_WATER_COMPONENT (object);

	g_free (self->material);
	g_free (self->save_id);
	g_clear_pointer (&self->past, g_bytes_unref);
	G_OBJECT_CLASS (lrg_coat_water_component_parent_class)->finalize (object);
}

static void
lrg_coat_water_component_get_property (GObject    *object,
                                       guint       id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgCoatWaterComponent *self = LRG_COAT_WATER_COMPONENT (object);

	switch (id)
	{
	case PROP_MATERIAL:  g_value_set_string (value, self->material); break;
	case PROP_SPOTS:     g_value_set_uint (value, self->spots); break;
	case PROP_BODY_MASS: g_value_set_double (value, self->body_mass); break;
	case PROP_RAIN:      g_value_set_double (value, self->rain); break;
	default:             G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec); break;
	}
}

static void
lrg_coat_water_component_set_property (GObject      *object,
                                       guint         id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgCoatWaterComponent *self = LRG_COAT_WATER_COMPONENT (object);

	switch (id)
	{
	case PROP_MATERIAL:
		if (!g_set_str (&self->material, g_value_get_string (value)))
			return;
		break;
	case PROP_SPOTS:     self->spots = g_value_get_uint (value); break;
	case PROP_BODY_MASS: self->body_mass = g_value_get_double (value); break;
	case PROP_RAIN:      self->rain = g_value_get_double (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
		return;
	}
	/* another coat is a dry one */
	if (id == PROP_MATERIAL || id == PROP_SPOTS)
	{
		forget (self, lrg_component_get_entity (LRG_COMPONENT (self)));
		self->failed = FALSE;
	}
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_coat_water_component_class_init (LrgCoatWaterComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = lrg_coat_water_component_dispose;
	object_class->finalize = lrg_coat_water_component_finalize;
	object_class->get_property = lrg_coat_water_component_get_property;
	object_class->set_property = lrg_coat_water_component_set_property;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_coat_water_component_late_update;

	/**
	 * LrgCoatWaterComponent:material:
	 *
	 * What the coat is made of, such as `dog-coat`: a material with `fibre-radius` and
	 * `coat-depth`.
	 *
	 * Since: 0.45
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "What the coat is made of", "dog-coat", rw);

	/**
	 * LrgCoatWaterComponent:spots:
	 *
	 * In how many spots the coat is kept.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SPOTS] = g_param_spec_uint ("spots", NULL, "In how many spots", 16, 16384, 512, rw);

	/**
	 * LrgCoatWaterComponent:body-mass:
	 *
	 * Of the animal, kg: how fast it shakes itself.
	 *
	 * Since: 0.45
	 */
	properties[PROP_BODY_MASS] = g_param_spec_double ("body-mass", NULL, "Of the animal (kg)", 0.001, 1e5, 30.0, rw);

	/**
	 * LrgCoatWaterComponent:rain:
	 *
	 * On all of it that faces up, mm an hour, on top of what the weather of the level
	 * has.
	 *
	 * Since: 0.45
	 */
	properties[PROP_RAIN] = g_param_spec_double ("rain", NULL, "Rain (mm an hour)", 0.0, 10000.0, 0.0, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_coat_water_component_init (LrgCoatWaterComponent *self)
{
	self->material = g_strdup ("dog-coat");
	self->spots = 512;
	self->body_mass = 30.0;
}

LrgCoatWaterComponent *
lrg_coat_water_component_new (const gchar *material)
{
	LrgCoatWaterComponent *self = (LrgCoatWaterComponent *) g_object_new (LRG_TYPE_COAT_WATER_COMPONENT, NULL);

	if (material != NULL)
		g_object_set (self, "material", material, NULL);
	return self;
}

LrgCoatWater *
lrg_coat_water_component_get_water (LrgCoatWaterComponent *self)
{
	g_return_val_if_fail (LRG_IS_COAT_WATER_COMPONENT (self), NULL);
	return self->water;
}

gdouble
lrg_coat_water_component_splash (LrgCoatWaterComponent *self,
                                 const gfloat          *position,
                                 gdouble                radius,
                                 gdouble                amount,
                                 gdouble                speed)
{
	LrgEntity3D *entity;
	gfloat       inverse[16], at[3];

	g_return_val_if_fail (LRG_IS_COAT_WATER_COMPONENT (self) && position != NULL, 0.0);
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (self->water == NULL || entity == NULL || !lrg_math3d_invert (lrg_entity3d_peek_world_matrix (entity), inverse))
		return 0.0;
	lrg_math3d_transform_point (inverse, position, at);
	return lrg_coat_water_splash (self->water, at, radius, amount, speed);
}

gdouble
lrg_coat_water_component_shake (LrgCoatWaterComponent *self)
{
	gdouble acceleration;

	g_return_val_if_fail (LRG_IS_COAT_WATER_COMPONENT (self), 0.0);
	if (self->water == NULL)
		return 0.0;
	(void) lrg_coat_law_get_shake (self->body_mass, &acceleration);
	return lrg_coat_water_shake (self->water, acceleration);
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

static const gchar *
lrg_coat_water_component_get_save_id (LrgSaveable *saveable)
{
	return _lrg_make_save_id (LRG_COMPONENT (saveable), "coat-water", &LRG_COAT_WATER_COMPONENT (saveable)->save_id);
}

static gboolean
lrg_coat_water_component_save (LrgSaveable     *saveable,
                               LrgSaveContext  *context,
                               GError         **error)
{
	LrgCoatWaterComponent *self = LRG_COAT_WATER_COMPONENT (saveable);
	g_autoptr(GBytes)      bytes = self->water != NULL ? lrg_coat_water_save (self->water) : self->past != NULL ? g_bytes_ref (self->past) : NULL;

	(void) error;
	if (bytes != NULL)
	{
		gsize             size;
		const guchar     *data = g_bytes_get_data (bytes, &size);
		g_autofree gchar *text = g_base64_encode (data, size);

		lrg_save_context_write_string (context, "past", text);
		/* of the load of the weight3d beside it, which is saved with it */
		lrg_save_context_write_double (context, "weighs", self->weighs);
	}
	return TRUE;
}

static gboolean
lrg_coat_water_component_load (LrgSaveable     *saveable,
                               LrgSaveContext  *context,
                               GError         **error)
{
	LrgCoatWaterComponent *self = LRG_COAT_WATER_COMPONENT (saveable);
	const gchar           *text = lrg_save_context_read_string (context, "past", NULL);
	gsize                  size = 0;
	guchar                *data = text != NULL ? g_base64_decode (text, &size) : NULL;
	gdouble                weighs;

	(void) error;
	g_clear_pointer (&self->past, g_bytes_unref);
	/* as new, and then as it was; what has no mesh yet waits for that */
	self->weighs = 0.0;
	forget (self, lrg_component_get_entity (LRG_COMPONENT (self)));
	weighs = lrg_save_context_read_double (context, "weighs", 0.0);
	self->weighs = isfinite (weighs) && weighs > 0.0 ? weighs : 0.0;
	if (data != NULL)
		self->past = g_bytes_new_take (data, size);
	return TRUE;
}

static void
lrg_coat_water_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_coat_water_component_get_save_id;
	iface->save = lrg_coat_water_component_save;
	iface->load = lrg_coat_water_component_load;
}
