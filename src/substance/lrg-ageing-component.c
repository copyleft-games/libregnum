/* lrg-ageing-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-make-level-private.h"
#include "lrg-ageing-component-private.h"
#include "lrg-ageing-join.h"
#include "lrg-ageing-private.h"
#include "lrg-heating-join.h"
#include "lrg-made-of.h"
#include "lrg-substance-library.h"
#include "../air/lrg-air-component-private.h"
#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-gas-private.h"
#include "../graphics/lrg-material.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"

static void lrg_ageing_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgAgeingComponent, lrg_ageing_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_ageing_component_saveable_init))

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_THICKNESS,
	PROP_FACES,
	PROP_AREA,
	PROP_CLIMATE,
	PROP_YEARS,
	PROP_YEARS_PER_SECOND,
	PROP_COAT,
	PROP_COAT_THICKNESS,
	PROP_TINTS,
	PROP_FALL
};

static LrgSubstance *
substance_of (const gchar *name)
{
	return name != NULL && *name != '\0' ? lrg_substance_library_get (lrg_substance_library_get_default (), name, NULL) : NULL;
}

static LrgMeshRendererComponent *
drawn_beside (LrgAgeingComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	return entity != NULL ? (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
}

static void
untint (LrgAgeingComponent *self)
{
	LrgMeshRendererComponent *drawn = self->tinted != NULL ? drawn_beside (self) : NULL;

	if (drawn != NULL && lrg_mesh_renderer_component_get_material (drawn) == G_OBJECT (self->tinted))
		lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (self->before));
	g_clear_object (&self->tinted);
	g_clear_object (&self->before);
}

static void
forget (LrgAgeingComponent *self)
{
	untint (self);
	_lrg_ageing_level_leave (self);
	self->fire_took = self->told[1] = 0.0;
	g_clear_pointer (&self->pool_waits, g_free);
	g_clear_object (&self->ageing);
	g_clear_object (&self->heating);
	g_clear_object (&self->settings);
	g_clear_object (&self->stuff);
}

/* Its material and, in m, how thick it was when it was new: as somebody said, else as the
 * layer that bears of what its entity is made of, else 5 mm of mild steel. */
static void
find_stuff (LrgAgeingComponent *self,
            gdouble            *out_thickness)
{
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(LrgMadeOf) made = !self->material_given && entity != NULL ? lrg_made_of_find (entity) : NULL;
	guint                i;

	*out_thickness = self->thickness;
	if (made == NULL)
	{
		g_set_object (&self->stuff, substance_of (self->material));
		return;
	}
	/* what a weight3d has lost was taken by this one */
	lrg_made_of_set_state (made, NAN, NAN, 0.0);
	g_set_object (&self->stuff, lrg_made_of_get_main (made));
	for (i = 0; i < lrg_made_of_get_n_layers (made) && !self->thickness_given; i++)
		if (lrg_made_of_get_layer (made, i, NULL, NULL) == self->stuff)
		{
			(void) lrg_made_of_get_layer (made, i, out_thickness, NULL);
			break;
		}
}

/* the thing takes the colour that years or a fire gave it */
static void
tint (LrgAgeingComponent *self)
{
	static const gchar * const names[] = { "red", "green", "blue" };
	LrgMeshRendererComponent  *drawn = self->tints ? drawn_beside (self) : NULL;
	gfloat                     color[3];
	guint                      c;

	if (drawn == NULL || (self->ageing == NULL && self->heating == NULL))
	{
		untint (self);
		return;
	}
	if (self->tinted == NULL)
	{
		GObject *has = lrg_mesh_renderer_component_get_material (drawn);

		if (!LRG_IS_MATERIAL (has))
			return;
		self->before = g_object_ref (LRG_MATERIAL (has));
		self->tinted = lrg_material_new_instance (self->before);
		lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (self->tinted));
	}
	for (c = 0; c < 3; c++)
		color[c] = (gfloat) (self->heating != NULL ? lrg_heating_ask (self->heating, names[c], 293.15, 0.0, 0.0) :
		                                             lrg_ageing_ask (self->ageing, names[c], 293.15, 0.0, 0.0));
	lrg_material_set_base_color (self->tinted, color[0], color[1], color[2], 1.0f);
}

/* Makes what is switched on, and lets go of what is not. */
static void
make (LrgAgeingComponent *self)
{
	LrgAgeingSettings *settings;
	const gdouble     *on;
	gdouble            thick;
	gboolean           ages;

	if (self->settings == NULL)
		self->settings = lrg_ageing_settings_new ((GObject *) lrg_component_get_entity (LRG_COMPONENT (self)));
	settings = self->settings;
	on = _lrg_ageing_settings_get_values (settings);
	ages = _lrg_ageing_settings_ages (settings);

	if (isnan (self->time))
		self->time = self->years;
	if (!ages && self->ageing != NULL && self->heating == NULL)
		untint (self);
	if (!(on[SET_HEAT] > 0.0) && self->heating != NULL)
	{
		untint (self);
		_lrg_ageing_level_leave (self);
		self->fire_took = self->told[1] = 0.0;
		g_clear_object (&self->heating);
	}
	if (!ages)
		g_clear_object (&self->ageing);
	if ((!ages || self->ageing != NULL) && (!(on[SET_HEAT] > 0.0) || self->heating != NULL))
		return;
	find_stuff (self, &thick);
	if (self->stuff == NULL)
		return;
	if (ages && self->ageing == NULL)
	{
		g_autoptr(LrgClimate) climate = lrg_climate_new (self->climate);
		LrgSubstance         *coat = substance_of (self->coat);

		self->ageing = lrg_ageing_new_of (self->stuff, thick, self->faces);
		/* a new one knows nothing of a fire before it */
		self->fire_took = 0.0;
		lrg_ageing_set_settings (self->ageing, settings);
		if (climate != NULL)
			lrg_ageing_set_climate (self->ageing, climate);
		if (coat != NULL && self->coat_thickness > 0.0)
		{
			g_autoptr(LrgAgeing) layer = lrg_ageing_new_of (coat, self->coat_thickness, 1);

			lrg_ageing_set_settings (layer, settings);
			(void) lrg_ageing_add_coat (self->ageing, layer);
		}
		/* its past was spent here */
		lrg_ageing_look (self->ageing, self->time * LRG_YEAR);
	}
	if (on[SET_HEAT] > 0.0 && self->heating == NULL)
	{
		self->heating = lrg_heating_new_of (self->stuff, LRG_HEAT_PLATE, self->ageing != NULL ? lrg_ageing_get_thickness (self->ageing) : thick, 0.0, 293.15);
		lrg_heating_set_settings (self->heating, settings);
		self->cold_moment = NAN;
	}
}

LrgAgeing *
lrg_ageing_component_get_ageing (LrgAgeingComponent *self)
{
	g_return_val_if_fail (LRG_IS_AGEING_COMPONENT (self), NULL);
	make (self);
	return self->ageing;
}

LrgHeating *
lrg_ageing_component_get_heating (LrgAgeingComponent *self)
{
	g_return_val_if_fail (LRG_IS_AGEING_COMPONENT (self), NULL);
	make (self);
	return self->heating;
}

static void
lrg_ageing_component_fixed_update (LrgComponent *component,
                                   gfloat        step)
{
	LrgAgeingComponent *self = LRG_AGEING_COMPONENT (component);

	if (!(step > 0.0f) || !lrg_component_get_enabled (component))
		return;
	make (self);
	self->time += self->pace * step;
	/* a day is soon enough for rust */
	if (self->ageing != NULL && self->time * LRG_YEAR - lrg_ageing_get_time (self->ageing) >= 86400.0)
	{
		_lrg_ageing_level_look (self, self->time * LRG_YEAR);
		tint (self);
	}
	if (self->heating != NULL)
	{
		LrgWorld3D          *world = lrg_component_get_world3d (component);
		LrgAirFlowComponent *air = world != NULL ? _lrg_air_flow_component_seek (&self->air, &self->air_wait, world) : NULL;
		LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
		g_autoptr(LrgAirGas)  gas = flow != NULL && lrg_air_flow_get_gas (flow) != NULL ? g_object_ref (lrg_air_flow_get_gas (flow)) : NULL;
		g_autoptr(LrgHeating) heating = g_object_ref (self->heating);
		guint                room = 0;
		gboolean             roomy = FALSE;

		if (gas != NULL)
		{
			g_autoptr(LrgAirSnapshot) snap = _lrg_air_gas_ref_snapshot (gas);
			gfloat                    at[3];

			lrg_entity3d_get_world_position (lrg_component_get_entity (component), at);
			if (snap != NULL)
			{
				room = lrg_air_snapshot_get_room_at (snap, at);
				roomy = TRUE;
			}
		}
		_lrg_ageing_level_before (self, world, step);
		lrg_heating_advance (self->heating, step);
		/* who heard that it is lit or cracked may have taken it away or changed it */
		if (self->heating != heating || lrg_component_get_world3d (component) != world)
			return;
		if (roomy)
			(void) lrg_heating_join_air (self->heating, gas, room, _lrg_ageing_level_get_area (self));
		_lrg_ageing_level_after (self, world, roomy ? gas : NULL, room, step);
		tint (self);
	}
	_lrg_ageing_level_weigh (self);
}

/* another entity may have other parts on */
static void
lrg_ageing_component_attached (LrgComponent *component,
                               LrgEntity3D  *entity)
{
	forget (LRG_AGEING_COMPONENT (component));
}

static void
lrg_ageing_component_world_entered (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgAgeingComponent *self = LRG_AGEING_COMPONENT (component);

	/* who asked for its heat before it was in here heard that all is off */
	if (self->settings != NULL)
		_lrg_ageing_settings_ask_again (self->settings);
	if (self->pool_waits == NULL)
		return;
	make (self);
	_lrg_ageing_level_load_pool (self, self->pool_waits);
}

static void
lrg_ageing_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	untint (LRG_AGEING_COMPONENT (component));
	_lrg_ageing_level_leave (LRG_AGEING_COMPONENT (component));
}

static void
lrg_ageing_component_dispose (GObject *object)
{
	forget (LRG_AGEING_COMPONENT (object));
	G_OBJECT_CLASS (lrg_ageing_component_parent_class)->dispose (object);
}

static void
lrg_ageing_component_finalize (GObject *object)
{
	LrgAgeingComponent *self = LRG_AGEING_COMPONENT (object);

	g_free (self->material);
	g_free (self->climate);
	g_free (self->coat);
	g_free (self->save_id);
	g_weak_ref_clear (&self->air);
	g_weak_ref_clear (&self->liquid);
	G_OBJECT_CLASS (lrg_ageing_component_parent_class)->finalize (object);
}

static void
lrg_ageing_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgAgeingComponent *self = LRG_AGEING_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL:         g_value_set_string (value, self->material); break;
	case PROP_THICKNESS:        g_value_set_double (value, self->thickness); break;
	case PROP_FACES:            g_value_set_uint (value, self->faces); break;
	case PROP_AREA:             g_value_set_double (value, self->area); break;
	case PROP_CLIMATE:          g_value_set_string (value, self->climate); break;
	case PROP_YEARS:            g_value_set_double (value, isnan (self->time) ? self->years : self->time); break;
	case PROP_YEARS_PER_SECOND: g_value_set_double (value, self->pace); break;
	case PROP_COAT:             g_value_set_string (value, self->coat); break;
	case PROP_COAT_THICKNESS:   g_value_set_double (value, self->coat_thickness); break;
	case PROP_TINTS:            g_value_set_boolean (value, self->tints); break;
	case PROP_FALL:             g_value_set_double (value, self->fall); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_ageing_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgAgeingComponent *self = LRG_AGEING_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_YEARS_PER_SECOND: self->pace = g_value_get_double (value); return;
	case PROP_TINTS:            self->tints = g_value_get_boolean (value); return;
	case PROP_AREA:             self->area = g_value_get_double (value); return;
	case PROP_FALL:             self->fall = g_value_get_double (value); return;
	case PROP_MATERIAL:
		g_free (self->material);
		self->material = g_value_dup_string (value);
		self->material_given = self->material != NULL && *self->material != '\0';
		break;
	case PROP_THICKNESS:        self->thickness = g_value_get_double (value); self->thickness_given = TRUE; break;
	case PROP_FACES:            self->faces = g_value_get_uint (value); break;
	case PROP_CLIMATE:          g_free (self->climate); self->climate = g_value_dup_string (value); break;
	case PROP_YEARS:            self->years = g_value_get_double (value); self->time = NAN; break;
	case PROP_COAT:             g_free (self->coat); self->coat = g_value_dup_string (value); break;
	case PROP_COAT_THICKNESS:   self->coat_thickness = g_value_get_double (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	/* it is another thing now, and made anew when it is asked for */
	forget (self);
}

static void
lrg_ageing_component_class_init (LrgAgeingComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_ageing_component_dispose;
	object_class->finalize = lrg_ageing_component_finalize;
	object_class->get_property = lrg_ageing_component_get_property;
	object_class->set_property = lrg_ageing_component_set_property;
	component_class->fixed_update = lrg_ageing_component_fixed_update;
	component_class->attached_entity = lrg_ageing_component_attached;
	component_class->world_entered = lrg_ageing_component_world_entered;
	component_class->world_exited = lrg_ageing_component_world_exited;

	/**
	 * LrgAgeingComponent:material:
	 *
	 * What it is made of, a name of the library of #LrgSubstance.  When nobody sets it, it
	 * is what #LrgWeightComponent:made-of says, the layer of it that bears; mild steel
	 * without that.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_MATERIAL, g_param_spec_string ("material", NULL, "Name of a material", "mild-steel", flags));
	/**
	 * LrgAgeingComponent:thickness:
	 *
	 * Metres, when it was new.  When nobody sets it, that of the layer it goes by.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_THICKNESS, g_param_spec_double ("thickness", NULL, "Metres", 1e-6, 100.0, 0.005, flags));
	/**
	 * LrgAgeingComponent:faces:
	 *
	 * From how many sides it is attacked.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_FACES, g_param_spec_uint ("faces", NULL, "Sides that are attacked", 1, 2, 2, flags));
	/**
	 * LrgAgeingComponent:area:
	 *
	 * Square metres that give their smoke and heat to the air and to what is near; 0 for
	 * the largest side of what is drawn or stands there, a square metre without that.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_AREA, g_param_spec_double ("area", NULL, "Square metres", 0.0, 1e6, 0.0, flags));
	/**
	 * LrgAgeingComponent:climate:
	 *
	 * One of lrg_climate_list_names().
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_CLIMATE, g_param_spec_string ("climate", NULL, "Name of a climate", "country", flags));
	/**
	 * LrgAgeingComponent:years:
	 *
	 * How old it is; what is set is how old it is when the level begins.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_YEARS, g_param_spec_double ("years", NULL, "Years it is old", 0.0, 1e5, 0.0, flags));
	/**
	 * LrgAgeingComponent:years-per-second:
	 *
	 * How fast time goes for it; as in life when not set.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_YEARS_PER_SECOND, g_param_spec_double ("years-per-second", NULL, "Years that go by in a second", 0.0, 1e4, 1.0 / LRG_YEAR, flags));
	/**
	 * LrgAgeingComponent:coat:
	 *
	 * What it is painted with: a name of the library, "paint" or "zinc".
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_COAT, g_param_spec_string ("coat", NULL, "Name of the material of its coat", NULL, flags));
	/**
	 * LrgAgeingComponent:coat-thickness:
	 *
	 * Metres.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_COAT_THICKNESS, g_param_spec_double ("coat-thickness", NULL, "Metres", 0.0, 1.0, 1.6e-4, flags));
	/**
	 * LrgAgeingComponent:tints:
	 *
	 * Whether what is drawn beside it takes its colour.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_TINTS, g_param_spec_boolean ("tints", NULL, "Colours what is drawn", FALSE, flags));
	/**
	 * LrgAgeingComponent:fall:
	 *
	 * How far what melts has to run until it is off it, metres: half the width of a board
	 * that lies, the height of a sheet that stands.  0: it stays, as in a pan.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_FALL, g_param_spec_double ("fall", NULL, "Metres until melt runs off", 0.0, 1000.0, 0.0, flags));
}

static void
lrg_ageing_component_init (LrgAgeingComponent *self)
{
	self->material = g_strdup ("mild-steel");
	self->climate = g_strdup ("country");
	self->thickness = 0.005;
	self->coat_thickness = 1.6e-4;
	self->faces = 2;
	self->pace = 1.0 / LRG_YEAR;
	self->time = NAN;
	self->cold_moment = NAN;
	g_weak_ref_init (&self->air, NULL);
	g_weak_ref_init (&self->liquid, NULL);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
lrg_ageing_component_get_save_id (LrgSaveable *saveable)
{
	return _lrg_make_save_id (LRG_COMPONENT (saveable), "ageing", &LRG_AGEING_COMPONENT (saveable)->save_id);
}

static gboolean
lrg_ageing_component_save (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgAgeingComponent *self = LRG_AGEING_COMPONENT (saveable);
	gchar               number[G_ASCII_DTOSTR_BUF_SIZE];

	(void) error;
	/* what is off has nothing to tell */
	if (self->ageing == NULL && self->heating == NULL)
		return TRUE;
	lrg_save_context_write_string (context, "time", g_ascii_dtostr (number, sizeof number, self->time));
	if (self->ageing != NULL)
	{
		g_autofree gchar *text = lrg_ageing_save (self->ageing);

		lrg_save_context_write_string (context, "ageing", text);
	}
	if (self->heating != NULL)
	{
		g_autofree gchar *text = lrg_heating_save (self->heating);

		lrg_save_context_write_string (context, "heating", text);
		/* what of it the thing that ages knows already */
		lrg_save_context_write_string (context, "fire-took", g_ascii_dtostr (number, sizeof number, self->fire_took));
	}
	if (self->pool != NULL)
	{
		g_autofree gchar *text = lrg_melt_pool_save (self->pool);

		lrg_save_context_write_string (context, "pool", text);
	}
	else if (self->pool_waits != NULL)
		lrg_save_context_write_string (context, "pool", self->pool_waits);
	return TRUE;
}

static gboolean
lrg_ageing_component_load (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgAgeingComponent *self = LRG_AGEING_COMPONENT (saveable);
	const gchar        *time = lrg_save_context_read_string (context, "time", NULL);
	const gchar        *ageing = lrg_save_context_read_string (context, "ageing", NULL);
	const gchar        *heating = lrg_save_context_read_string (context, "heating", NULL);
	const gchar        *pool = lrg_save_context_read_string (context, "pool", NULL);
	const gchar        *took = lrg_save_context_read_string (context, "fire-took", NULL);

	(void) error;
	/* as it was made, then what it has been through */
	forget (self);
	self->time = NAN;
	if (time == NULL)
		return TRUE;
	make (self);
	self->time = ageing_within (g_ascii_strtod (time, NULL), 0.0, 1e9);
	if (self->ageing != NULL && ageing != NULL && !lrg_ageing_load (self->ageing, ageing))
		g_warning ("ageing3d: what was saved is of another thing");
	if (self->heating != NULL && heating != NULL && !lrg_heating_load (self->heating, heating))
		g_warning ("ageing3d: what was saved of its heat is of another thing");
	if (took != NULL)
		self->fire_took = self->told[1] = ageing_within (g_ascii_strtod (took, NULL), 0.0, 1e3);
	_lrg_ageing_level_load_pool (self, pool);
	tint (self);
	return TRUE;
}

static void
lrg_ageing_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_ageing_component_get_save_id;
	iface->save = lrg_ageing_component_save;
	iface->load = lrg_ageing_component_load;
}

LrgAgeingComponent *
lrg_ageing_component_new (void)
{
	return g_object_new (LRG_TYPE_AGEING_COMPONENT, NULL);
}
