/* lrg-appliance-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include "lrg-appliance-component.h"
#include "lrg-electric-part-private.h"
#include "../world3d/lrg-entity3d.h"

struct _LrgApplianceComponent
{
	LrgElectricPartComponent parent_instance;

	LrgApplianceKind kind;
	gboolean         fed;
	LrgPower         power;
	GPtrArray       *takers;       /* that were told, and have to be told when it ends */
};

G_DEFINE_FINAL_TYPE (LrgApplianceComponent, lrg_appliance_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)

enum
{
	APPLIANCE_KIND = ELECTRIC_OWN_PROPS
};

GType
lrg_appliance_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_APPLIANCE_KIND_DEVICE, "LRG_APPLIANCE_KIND_DEVICE", "device" },
			{ LRG_APPLIANCE_KIND_LAMP, "LRG_APPLIANCE_KIND_LAMP", "lamp" },
			{ LRG_APPLIANCE_KIND_HEATER, "LRG_APPLIANCE_KIND_HEATER", "heater" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgApplianceKind", values));
	}
	return (GType) type;
}

/* Tells everything on the entity that wants to know; who has left it runs by itself. */
static void
give (LrgApplianceComponent *self)
{
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(GPtrArray) before = g_steal_pointer (&self->takers);
	LrgPower             left = self->power;
	g_autoptr(GPtrArray) now = g_ptr_array_new_with_free_func (g_object_unref);
	guint                i;

	self->takers = g_ptr_array_ref (now);
	if (entity != NULL && self->fed)
	{
		g_autoptr(GPtrArray) all = lrg_entity3d_get_components (entity);

		for (i = 0; i < all->len; i++)
			if (LRG_IS_POWERED (g_ptr_array_index (all, i)))
				g_ptr_array_add (now, g_object_ref (g_ptr_array_index (all, i)));
	}
	for (i = 0; before != NULL && i < before->len; i++)
		if (!g_ptr_array_find (now, g_ptr_array_index (before, i), NULL))
			(void) lrg_powered_set_power (g_ptr_array_index (before, i), NULL);
	/* a joule warms one thing only.  One of them may have taken this away: then all
	 * have been told that it is over */
	for (i = 0; i < now->len && self->takers == now; i++)
		left.watts -= lrg_powered_set_power (g_ptr_array_index (now, i), &left);
}

void
_lrg_appliance_put_power (LrgApplianceComponent *self,
                          const LrgPower        *power)
{
	self->fed = TRUE;
	self->power = *power;
	give (self);
}

static void
lrg_appliance_component_stepped (LrgElectricPartComponent *part,
                                 LrgWiring                *wiring)
{
	const LrgWiringPart *is = _lrg_electric_part_get_part (part);
	LrgWiringReading     now;
	LrgPower             power;

	if (!lrg_wiring_read (wiring, lrg_electric_part_component_get_id (part), &now))
		return;
	lrg_power_init (&power, now.volts / is->volts, now.watts, is->watts, is->kind == LRG_WIRING_KIND_LAMP ? now.kelvin : 0.0);
	_lrg_appliance_put_power (LRG_APPLIANCE_COMPONENT (part), &power);
}

static void
lrg_appliance_component_released (LrgElectricPartComponent *part)
{
	LrgApplianceComponent *self = LRG_APPLIANCE_COMPONENT (part);

	if (!self->fed)
		return;
	self->fed = FALSE;
	memset (&self->power, 0, sizeof self->power);
	give (self);
}

static void
lrg_appliance_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	if (prop_id == APPLIANCE_KIND)
		g_value_set_enum (value, (gint) LRG_APPLIANCE_COMPONENT (object)->kind);
	else
		_lrg_electric_part_get_property (object, prop_id, value, pspec);
}

static void
lrg_appliance_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	static const LrgWiringKind    kinds[] = { LRG_WIRING_KIND_LOAD, LRG_WIRING_KIND_LAMP, LRG_WIRING_KIND_HEATER };
	LrgApplianceComponent        *self = LRG_APPLIANCE_COMPONENT (object);

	if (prop_id != APPLIANCE_KIND)
	{
		_lrg_electric_part_set_property (object, prop_id, value, pspec);
		return;
	}
	if (self->kind == (LrgApplianceKind) g_value_get_enum (value))
		return;
	self->kind = (LrgApplianceKind) g_value_get_enum (value);
	_lrg_electric_part_changed (LRG_ELECTRIC_PART_COMPONENT (self));
	_lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self))->kind = kinds[self->kind];
}

static void
lrg_appliance_component_finalize (GObject *object)
{
	LrgApplianceComponent *self = LRG_APPLIANCE_COMPONENT (object);
	guint                  i;

	for (i = 0; self->takers != NULL && i < self->takers->len; i++)
		(void) lrg_powered_set_power (g_ptr_array_index (self->takers, i), NULL);
	g_clear_pointer (&self->takers, g_ptr_array_unref);
	G_OBJECT_CLASS (lrg_appliance_component_parent_class)->finalize (object);
}

static void
lrg_appliance_component_class_init (LrgApplianceComponentClass *klass)
{
	GObjectClass                  *object_class = G_OBJECT_CLASS (klass);
	LrgElectricPartComponentClass *part_class = LRG_ELECTRIC_PART_COMPONENT_CLASS (klass);

	_lrg_electric_part_install (object_class, LRG_WIRING_KIND_LOAD, ELECTRIC_CLOSED | ELECTRIC_VOLTS | ELECTRIC_WATTS | ELECTRIC_POWER_FACTOR);
	object_class->get_property = lrg_appliance_component_get_property;
	object_class->set_property = lrg_appliance_component_set_property;
	object_class->finalize = lrg_appliance_component_finalize;
	part_class->stepped = lrg_appliance_component_stepped;
	part_class->released = lrg_appliance_component_released;

	/**
	 * LrgApplianceComponent:kind:
	 *
	 * How it takes its current.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, APPLIANCE_KIND,
	                                 g_param_spec_enum ("kind", NULL, "Device, lamp or heater", LRG_TYPE_APPLIANCE_KIND, LRG_APPLIANCE_KIND_DEVICE,
	                                                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
lrg_appliance_component_init (LrgApplianceComponent *self)
{
	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_LOAD);
}

LrgApplianceComponent *
lrg_appliance_component_new (LrgApplianceKind kind,
                             gfloat           watts)
{
	return g_object_new (LRG_TYPE_APPLIANCE_COMPONENT, "kind", kind, "watts", watts, NULL);
}

gboolean
lrg_appliance_component_get_power (LrgApplianceComponent *self,
                                   LrgPower              *out_power)
{
	g_return_val_if_fail (LRG_IS_APPLIANCE_COMPONENT (self), FALSE);
	g_return_val_if_fail (out_power != NULL, FALSE);

	*out_power = self->power;
	return self->fed;
}
