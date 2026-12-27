/* lrg-lamp-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the lamp rules is found once, in the first update in a world, with the
 * brightness each light and material has by itself; from then on they get
 * that times the lamp's.  Materials are replaced by instances, so other
 * things that share them do not light up.  When the lamp leaves its entity
 * they get back what they had.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#ifndef LIBREGNUM_COMPILATION
#define LIBREGNUM_COMPILATION
#endif
#include "lrg-lamp-component.h"
#include "lrg-light-component.h"
#include "lrg-mesh-renderer-component.h"
#include "lrg-mesh-renderer-component-private.h"
#include "../lrg-entity3d.h"
#include "../lrg-world3d.h"
#include "../../graphics/lrg-material.h"
#include "../../lighting/lrg-environment.h"
#include "../../electric/lrg-powered.h"

typedef struct
{
	LrgLightComponent        *light;       /* ref, or */
	LrgMeshRendererComponent *mesh;        /* ref */
	GObject                  *before;      /* ref: the material it was given, nullable */
	LrgMaterial              *material;    /* ref: an instance of ours, NULL: the mesh glows by itself */
	gfloat                    own;         /* intensity or emission strength */
	gfloat                    color[3];    /* of the light, or the glow, by itself */
	gboolean                  enabled;     /* so was the light */
} Ruled;

struct _LrgLampComponent
{
	LrgComponent parent_instance;

	gboolean     on;
	gboolean     automatic;
	gfloat       color[3];
	gfloat       brightness;
	gfloat       glow;
	gfloat       fade;
	gfloat       darkness;

	gfloat       level;
	gfloat       shown;       /* the level last given on, below 0: none yet */
	gfloat       light;       /* by its current: 1 is what it is made for */
	gfloat       tint[3];
	GArray      *ruled;       /* Ruled */
	gboolean     found;
};

static void lrg_lamp_component_powered_init (LrgPoweredInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLampComponent, lrg_lamp_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_POWERED, lrg_lamp_component_powered_init))

enum
{
	PROP_0,
	PROP_ON,
	PROP_AUTOMATIC,
	PROP_COLOR_R,
	PROP_COLOR_G,
	PROP_COLOR_B,
	PROP_BRIGHTNESS,
	PROP_GLOW,
	PROP_FADE,
	PROP_DARKNESS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * What it rules
 * ========================================================================== */

static void
ruled_clear (gpointer data)
{
	Ruled *r = (Ruled *) data;

	g_clear_object (&r->light);
	g_clear_object (&r->mesh);
	g_clear_object (&r->before);
	g_clear_object (&r->material);
}

static void
find_in (LrgLampComponent *self,
         LrgEntity3D      *entity,
         gboolean          own)
{
	LrgComponent *light = lrg_entity3d_get_component (entity, LRG_TYPE_LIGHT_COMPONENT);
	LrgComponent *mesh = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	guint         i;

	/* a lamp below this one rules itself */
	if (!own && lrg_entity3d_get_component (entity, LRG_TYPE_LAMP_COMPONENT) != NULL)
		return;
	if (light != NULL)
	{
		Ruled r = { 0 };

		r.light = (LrgLightComponent *) g_object_ref (light);
		r.own = lrg_light_component_get_intensity (r.light);
		lrg_light_component_get_color (r.light, r.color);
		r.enabled = lrg_component_get_enabled (light);
		g_array_append_val (self->ruled, r);
	}
	if (mesh != NULL)
	{
		GObject *material = lrg_mesh_renderer_component_get_effective_material (LRG_MESH_RENDERER_COMPONENT (mesh));

		if (material != NULL && LRG_IS_MATERIAL (material) &&
		    (own || lrg_material_get_emission_strength (LRG_MATERIAL (material)) > 0.0f))
		{
			Ruled r = { 0 };

			r.mesh = (LrgMeshRendererComponent *) g_object_ref (mesh);
			r.before = lrg_mesh_renderer_component_get_material (r.mesh);
			if (r.before != NULL)
				g_object_ref (r.before);
			r.own = lrg_material_get_emission_strength (LRG_MATERIAL (material));
			r.material = lrg_material_new_instance (LRG_MATERIAL (material));
			/* a glow without a colour of its own is white */
			if (r.own <= 0.0f)
				r.own = 1.0f;
			lrg_mesh_renderer_component_set_material (LRG_MESH_RENDERER_COMPONENT (mesh), G_OBJECT (r.material));
			g_array_append_val (self->ruled, r);
		}
		else if (lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (mesh)) == NULL)
		{
			/* the material: block of a level, whose emission is the mesh's own */
			Ruled r = { 0 };

			g_object_get (mesh, "emission-strength", &r.own, "emission-r", &r.color[0], "emission-g", &r.color[1], "emission-b", &r.color[2], NULL);
			if (r.own > 0.0f)
			{
				r.mesh = (LrgMeshRendererComponent *) g_object_ref (mesh);
				_lrg_mesh_renderer_component_set_ruled (r.mesh, TRUE);
				g_array_append_val (self->ruled, r);
			}
		}
	}
	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
		find_in (self, lrg_entity3d_get_child (entity, i), FALSE);
}

/* Lights and meshes get back what they had before the lamp. */
static void
let_go (LrgLampComponent *self)
{
	guint i;

	for (i = 0; i < self->ruled->len; i++)
	{
		Ruled *r = &g_array_index (self->ruled, Ruled, i);

		if (r->light != NULL)
		{
			lrg_light_component_set_intensity (r->light, r->own);
			lrg_light_component_set_color (r->light, r->color[0], r->color[1], r->color[2]);
			lrg_component_set_enabled (LRG_COMPONENT (r->light), r->enabled);
		}
		else if (r->material == NULL)
		{
			lrg_mesh_renderer_component_set_emission (r->mesh, r->color[0], r->color[1], r->color[2], r->own);
			_lrg_mesh_renderer_component_set_ruled (r->mesh, FALSE);
		}
		/* unless somebody gave it another one since */
		else if (lrg_mesh_renderer_component_get_material (r->mesh) == G_OBJECT (r->material))
			lrg_mesh_renderer_component_set_material (r->mesh, r->before);
	}
	g_array_set_size (self->ruled, 0);
	self->found = FALSE;
}

static void
find (LrgLampComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	if (self->found || entity == NULL)
		return;
	self->found = TRUE;
	find_in (self, entity, TRUE);
}

/* Gives lights and materials the level there is now. */
static void
give (LrgLampComponent *self)
{
	const gfloat level = self->level * self->light;
	gfloat       color[3];
	guint        i;

	if (self->shown == self->level)
		return;
	self->shown = self->level;
	for (i = 0; i < 3; i++)
		color[i] = self->color[i] * self->tint[i];
	for (i = 0; i < self->ruled->len; i++)
	{
		Ruled *r = &g_array_index (self->ruled, Ruled, i);

		if (r->light != NULL)
		{
			/* the intensity is a display value, the light it gives its 2.2th
			 * power: half on is half the light */
			lrg_light_component_set_intensity (r->light, r->own * self->brightness * powf (level, 1.0f / 2.2f));
			lrg_light_component_set_color (r->light, color[0], color[1], color[2]);
			lrg_component_set_enabled (LRG_COMPONENT (r->light), level > 0.001f);
		}
		else if (r->material == NULL)
			lrg_mesh_renderer_component_set_emission (r->mesh, color[0], color[1], color[2], r->own * self->glow * level);
		else
		{
			lrg_material_set_emission_color (r->material, color[0], color[1], color[2]);
			lrg_material_set_emission_strength (r->material, r->own * self->glow * level);
		}
	}
}

/* Whether the sky over the lamp is dark. */
static gboolean
is_dark (LrgLampComponent *self)
{
	const gfloat    up[3] = { 0.0f, 1.0f, 0.0f };
	LrgEntity3D    *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D     *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	LrgEnvironment *env = world != NULL ? lrg_world3d_get_environment (world) : NULL;
	gfloat          light[3] = { 0.0f, 0.0f, 0.0f };

	if (env == NULL)
		return FALSE;
	lrg_environment_sample_diffuse (env, up, light);
	if (light[0] + light[1] + light[2] <= 0.0f && !lrg_environment_is_baked (env))
	{
		/* before the first picture: a rough look at the sky will do */
		lrg_environment_compute_sh (env, 8, NULL);
		lrg_environment_sample_diffuse (env, up, light);
	}
	/* nothing at all: a black night, or a sky nobody has seen yet */
	if (light[0] + light[1] + light[2] <= 0.0f)
		return lrg_environment_is_baked (env);
	return 0.2126f * light[0] + 0.7152f * light[1] + 0.0722f * light[2] < self->darkness;
}

static void
step (LrgLampComponent *self,
      gfloat            delta)
{
	const gfloat want = self->on && (!self->automatic || is_dark (self)) ? 1.0f : 0.0f;

	find (self);
	if (self->fade <= 0.0f || delta < 0.0f || self->shown < 0.0f)
		self->level = want;
	else
		self->level += CLAMP (want - self->level, -delta / self->fade, delta / self->fade);
	give (self);
}

static void
lrg_lamp_component_late_update (LrgComponent *component,
                                gfloat        delta)
{
	step (LRG_LAMP_COMPONENT (component), delta);
}

/* What an appliance on the same entity gives it; NULL: it runs by itself. */
static gdouble
lrg_lamp_component_set_power (LrgPowered     *powered,
                              const LrgPower *power)
{
	LrgLampComponent *self = LRG_LAMP_COMPONENT (powered);
	gfloat            tint[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat      light = power != NULL ? (gfloat) MIN (power->light, 100.0) : 1.0f;

	if (power != NULL)
		lrg_power_get_tint (power, tint);
	if (light != self->light || memcmp (tint, self->tint, sizeof tint) != 0)
	{
		self->light = light;
		memcpy (self->tint, tint, sizeof tint);
		if (self->shown >= 0.0f)
			self->shown = 2.0f;
	}
	/* its heat is for a heater on the same entity */
	return 0.0;
}

static void
lrg_lamp_component_powered_init (LrgPoweredInterface *iface)
{
	iface->set_power = lrg_lamp_component_set_power;
}

static void
lrg_lamp_component_detached_entity (LrgComponent *component,
                                    LrgEntity3D  *entity)
{
	LrgLampComponent *self = LRG_LAMP_COMPONENT (component);

	(void) entity;
	let_go (self);
	self->shown = -1.0f;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_lamp_component_finalize (GObject *object)
{
	LrgLampComponent *self = LRG_LAMP_COMPONENT (object);

	g_clear_pointer (&self->ruled, g_array_unref);

	G_OBJECT_CLASS (lrg_lamp_component_parent_class)->finalize (object);
}

static gfloat *
float_of (LrgLampComponent *self,
          guint             id)
{
	switch (id)
	{
	case PROP_COLOR_R:    return &self->color[0];
	case PROP_COLOR_G:    return &self->color[1];
	case PROP_COLOR_B:    return &self->color[2];
	case PROP_BRIGHTNESS: return &self->brightness;
	case PROP_GLOW:       return &self->glow;
	case PROP_FADE:       return &self->fade;
	case PROP_DARKNESS:   return &self->darkness;
	default:              return NULL;
	}
}

static void
lrg_lamp_component_get_property (GObject    *object,
                                 guint       id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgLampComponent *self = LRG_LAMP_COMPONENT (object);

	if (id == PROP_ON)
		g_value_set_boolean (value, self->on);
	else if (id == PROP_AUTOMATIC)
		g_value_set_boolean (value, self->automatic);
	else if (float_of (self, id) != NULL)
		g_value_set_float (value, *float_of (self, id));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
lrg_lamp_component_set_property (GObject      *object,
                                 guint         id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgLampComponent *self = LRG_LAMP_COMPONENT (object);
	gfloat           *f = float_of (self, id);

	if (id == PROP_ON)
	{
		lrg_lamp_component_set_on (self, g_value_get_boolean (value));
		return;
	}
	if (id == PROP_AUTOMATIC)
	{
		if (self->automatic == g_value_get_boolean (value))
			return;
		self->automatic = g_value_get_boolean (value);
	}
	else if (f != NULL)
	{
		if (*f == g_value_get_float (value))
			return;
		*f = g_value_get_float (value);
		/* the same level, but another lamp */
		if (self->shown >= 0.0f)
			self->shown = 2.0f;
	}
	else
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
		return;
	}
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_lamp_component_class_init (LrgLampComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = (GParamFlags) (G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	object_class->finalize = lrg_lamp_component_finalize;
	object_class->get_property = lrg_lamp_component_get_property;
	object_class->set_property = lrg_lamp_component_set_property;
	component_class->late_update = lrg_lamp_component_late_update;
	component_class->detached_entity = lrg_lamp_component_detached_entity;

	/**
	 * LrgLampComponent:on:
	 *
	 * The switch.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ON] = g_param_spec_boolean ("on", NULL, "Switched on", TRUE, rw);

	/**
	 * LrgLampComponent:automatic:
	 *
	 * Whether a lamp that is switched on only shines when the sky of the
	 * world's #LrgEnvironment is dark (#LrgLampComponent:darkness).
	 *
	 * Since: 0.34
	 */
	properties[PROP_AUTOMATIC] = g_param_spec_boolean ("automatic", NULL, "Only when it is dark", FALSE, rw);

	/**
	 * LrgLampComponent:color-r:
	 *
	 * Red of the glow and of the light, 0 .. 1.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COLOR_R] = g_param_spec_float ("color-r", NULL, "Red", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgLampComponent:color-g:
	 *
	 * Green.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COLOR_G] = g_param_spec_float ("color-g", NULL, "Green", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgLampComponent:color-b:
	 *
	 * Blue.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COLOR_B] = g_param_spec_float ("color-b", NULL, "Blue", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgLampComponent:brightness:
	 *
	 * Times the intensity each light has by itself.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BRIGHTNESS] = g_param_spec_float ("brightness", NULL, "Of the lights", 0.0f, 1000.0f, 1.0f, rw);

	/**
	 * LrgLampComponent:glow:
	 *
	 * Times the emission strength each material has by itself.
	 *
	 * Since: 0.34
	 */
	properties[PROP_GLOW] = g_param_spec_float ("glow", NULL, "Of the materials", 0.0f, 1000.0f, 1.0f, rw);

	/**
	 * LrgLampComponent:fade:
	 *
	 * Seconds until it is fully on or off.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FADE] = g_param_spec_float ("fade", NULL, "Seconds to full light", 0.0f, 3600.0f, 0.0f, rw);

	/**
	 * LrgLampComponent:darkness:
	 *
	 * With #LrgLampComponent:automatic: the light of the sky from above, linear,
	 * under which it is dark. A cloudy day has about 0.5, the time just after
	 * sunset 0.05.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DARKNESS] = g_param_spec_float ("darkness", NULL, "Light of the sky it comes on at", 0.0f, 100.0f,
	                                                0.12f, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_lamp_component_init (LrgLampComponent *self)
{
	self->light = self->tint[0] = self->tint[1] = self->tint[2] = 1.0f;
	self->on = TRUE;
	self->color[0] = self->color[1] = self->color[2] = 1.0f;
	self->brightness = self->glow = 1.0f;
	self->darkness = 0.12f;
	self->shown = -1.0f;
	self->ruled = g_array_new (FALSE, TRUE, sizeof (Ruled));
	g_array_set_clear_func (self->ruled, ruled_clear);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgLampComponent *
lrg_lamp_component_new (void)
{
	return (LrgLampComponent *) g_object_new (LRG_TYPE_LAMP_COMPONENT, NULL);
}

void
lrg_lamp_component_set_on (LrgLampComponent *self,
                           gboolean          on)
{
	g_return_if_fail (LRG_IS_LAMP_COMPONENT (self));

	on = !!on;
	if (self->on == on)
		return;
	self->on = on;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ON]);
}

gboolean
lrg_lamp_component_get_on (LrgLampComponent *self)
{
	g_return_val_if_fail (LRG_IS_LAMP_COMPONENT (self), FALSE);
	return self->on;
}

gfloat
lrg_lamp_component_get_level (LrgLampComponent *self)
{
	g_return_val_if_fail (LRG_IS_LAMP_COMPONENT (self), 0.0f);
	return self->level;
}

void
lrg_lamp_component_refresh (LrgLampComponent *self)
{
	g_return_if_fail (LRG_IS_LAMP_COMPONENT (self));

	/* to be found as it was; a fade goes on from where it is */
	let_go (self);
	if (self->shown >= 0.0f)
		self->shown = 2.0f;
	step (self, 0.0f);
}
