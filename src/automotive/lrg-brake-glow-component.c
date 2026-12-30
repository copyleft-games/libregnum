/* lrg-brake-glow-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The discs are found once, by their names.  All cars share one material, so a disc gets an
 * instance of it the first time that it glows, and what it had when this component goes.
 */

#include "config.h"

#include <string.h>

#include "../graphics/lrg-material.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-mesh-renderer-component-private.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-brake-glow-component.h"
#include "lrg-brakes.h"
#include "lrg-motor-vehicle-component.h"
#include "lrg-vehicle-part-private.h"
#include "lrg-vehicle-systems.h"

#define DISC_NAME "brake-disc-"

typedef struct
{
	guint                     wheel;
	LrgMeshRendererComponent *mesh;      /* ref */
	GObject                  *before;    /* ref: the material that it was given, nullable */
	LrgMaterial              *material;  /* ref: ours, NULL when the mesh glows by itself */
	gboolean                  ruled;
	gdouble                   shown;
} Disc;

struct _LrgBrakeGlowComponent
{
	LrgComponent parent_instance;

	gfloat       strength;
	GArray      *discs;       /* Disc */
	gboolean     found;
};

G_DEFINE_FINAL_TYPE (LrgBrakeGlowComponent, lrg_brake_glow_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_STRENGTH,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
disc_clear (gpointer data)
{
	Disc *disc = (Disc *) data;

	g_clear_object (&disc->mesh);
	g_clear_object (&disc->before);
	g_clear_object (&disc->material);
}

static void
find_in (LrgBrakeGlowComponent *self,
         LrgEntity3D           *entity,
         LrgBrakes             *brakes)
{
	const gchar *name = lrg_entity3d_get_name (entity);
	guint        i;

	if (name != NULL && g_str_has_prefix (name, DISC_NAME))
	{
		const gint    line = lrg_brakes_find_line (brakes, name + strlen (DISC_NAME));
		LrgComponent *mesh = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);

		if (line >= 2 && mesh != NULL)
		{
			Disc disc = { 0 };

			disc.wheel = (guint) line - 2;
			disc.mesh = (LrgMeshRendererComponent *) g_object_ref (mesh);
			g_array_append_val (self->discs, disc);
		}
	}
	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
		find_in (self, lrg_entity3d_get_child (entity, i), brakes);
}

/* The colour is that of a black body in linear sRGB: green is 1.4 % of the red at 650 degrees
 * and 7 % at 900, and there is no blue. How bright is by eye: iron at 900 degrees shines 300
 * times as much as at 650, and a camera shows one of them at a time. */
static void
show (LrgBrakeGlowComponent *self,
      Disc                  *disc,
      gdouble                glow)
{
	const gfloat red[3] = { 1.0f, (gfloat) (0.004 + 0.066 * glow), 0.0f };
	const gfloat strength = (gfloat) (glow * glow) * self->strength;

	if (glow == disc->shown)
		return;
	if (!disc->ruled)
	{
		GObject *material = lrg_mesh_renderer_component_get_effective_material (disc->mesh);

		disc->ruled = TRUE;
		if (material != NULL && LRG_IS_MATERIAL (material))
		{
			disc->before = lrg_mesh_renderer_component_get_material (disc->mesh);
			if (disc->before != NULL)
				g_object_ref (disc->before);
			disc->material = lrg_material_new_instance (LRG_MATERIAL (material));
			lrg_mesh_renderer_component_set_material (disc->mesh, G_OBJECT (disc->material));
		}
		else
			_lrg_mesh_renderer_component_set_ruled (disc->mesh, TRUE);
	}
	disc->shown = glow;
	if (disc->material != NULL)
	{
		lrg_material_set_emission_color (disc->material, red[0], red[1], red[2]);
		lrg_material_set_emission_strength (disc->material, strength);
	}
	else
		lrg_mesh_renderer_component_set_emission (disc->mesh, red[0], red[1], red[2], strength);
}

static void
let_go (LrgBrakeGlowComponent *self)
{
	guint i;

	for (i = 0; i < self->discs->len; i++)
	{
		Disc *disc = &g_array_index (self->discs, Disc, i);

		if (!disc->ruled)
			continue;
		if (disc->material == NULL)
		{
			lrg_mesh_renderer_component_set_emission (disc->mesh, 0.0f, 0.0f, 0.0f, 0.0f);
			_lrg_mesh_renderer_component_set_ruled (disc->mesh, FALSE);
		}
		/* unless somebody gave it another one since */
		else if (lrg_mesh_renderer_component_get_material (disc->mesh) == G_OBJECT (disc->material))
			lrg_mesh_renderer_component_set_material (disc->mesh, disc->before);
	}
	g_array_set_size (self->discs, 0);
	self->found = FALSE;
}

static void
lrg_brake_glow_component_late_update (LrgComponent *component,
                                      gfloat        delta)
{
	LrgBrakeGlowComponent *self = LRG_BRAKE_GLOW_COMPONENT (component);
	LrgEntity3D           *entity = NULL;
	LrgComponent          *car;
	GObject               *brakes = NULL;
	LrgBrakesOutput        now;
	guint                  i;

	(void) delta;
	if (_lrg_vehicle_part_find (component, &entity) != NULL && entity != NULL)
	{
		car = lrg_entity3d_get_component (entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
		if (car != NULL)
			brakes = lrg_motor_vehicle_component_get_system (LRG_MOTOR_VEHICLE_COMPONENT (car), LRG_VEHICLE_SYSTEM_BRAKE_HEAT);
	}
	if (brakes == NULL || !LRG_IS_BRAKES (brakes))
	{
		let_go (self);
		return;
	}
	if (!self->found)
	{
		self->found = TRUE;
		find_in (self, entity, LRG_BRAKES (brakes));
	}
	lrg_brakes_read (LRG_BRAKES (brakes), &now);
	for (i = 0; i < self->discs->len; i++)
	{
		Disc *disc = &g_array_index (self->discs, Disc, i);

		/* in 256 steps: less is not seen, and a material that changes costs */
		show (self, disc, (gdouble) (guint) (now.glow[disc->wheel] * 256.0) / 256.0);
	}
}

guint
lrg_brake_glow_component_get_n_discs (LrgBrakeGlowComponent *self)
{
	g_return_val_if_fail (LRG_IS_BRAKE_GLOW_COMPONENT (self), 0);
	return self->discs->len;
}

static void
lrg_brake_glow_component_world_exited (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	(void) world;
	let_go (LRG_BRAKE_GLOW_COMPONENT (component));
}

static void
lrg_brake_glow_component_detached_entity (LrgComponent *component,
                                          LrgEntity3D  *entity)
{
	(void) entity;
	let_go (LRG_BRAKE_GLOW_COMPONENT (component));
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_brake_glow_component_finalize (GObject *object)
{
	LrgBrakeGlowComponent *self = LRG_BRAKE_GLOW_COMPONENT (object);

	g_clear_pointer (&self->discs, g_array_unref);
	G_OBJECT_CLASS (lrg_brake_glow_component_parent_class)->finalize (object);
}

static void
lrg_brake_glow_component_get_property (GObject    *object,
                                       guint       id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	if (id == PROP_STRENGTH)
		g_value_set_float (value, LRG_BRAKE_GLOW_COMPONENT (object)->strength);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
lrg_brake_glow_component_set_property (GObject      *object,
                                       guint         id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgBrakeGlowComponent *self = LRG_BRAKE_GLOW_COMPONENT (object);
	guint                  i;

	if (id == PROP_STRENGTH)
	{
		self->strength = g_value_get_float (value);
		/* shown again with the next frame, if they glow at all */
		for (i = 0; i < self->discs->len; i++)
			if (g_array_index (self->discs, Disc, i).ruled)
				g_array_index (self->discs, Disc, i).shown = -1.0;
	}
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
lrg_brake_glow_component_class_init (LrgBrakeGlowComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->finalize = lrg_brake_glow_component_finalize;
	object_class->get_property = lrg_brake_glow_component_get_property;
	object_class->set_property = lrg_brake_glow_component_set_property;
	component_class->late_update = lrg_brake_glow_component_late_update;
	component_class->world_exited = lrg_brake_glow_component_world_exited;
	component_class->detached_entity = lrg_brake_glow_component_detached_entity;

	/**
	 * LrgBrakeGlowComponent:strength:
	 *
	 * The strength of the emission of a disc that glows orange.
	 *
	 * Since: 0.48
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "Strength of the emission of a disc that glows orange", 0.0f, 100.0f, 1.5f,
	                                                G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_brake_glow_component_init (LrgBrakeGlowComponent *self)
{
	self->discs = g_array_new (FALSE, FALSE, sizeof (Disc));
	g_array_set_clear_func (self->discs, disc_clear);
}

LrgBrakeGlowComponent *
lrg_brake_glow_component_new (void)
{
	return (LrgBrakeGlowComponent *) g_object_new (LRG_TYPE_BRAKE_GLOW_COMPONENT, NULL);
}
