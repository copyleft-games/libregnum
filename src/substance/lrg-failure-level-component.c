/* lrg-failure-level-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include "lrg-failure-level-component.h"
#include "lrg-failure-settings-private.h"

struct _LrgFailureLevelComponent
{
	LrgComponent        parent_instance;
	LrgFailureSettings *settings;
};

G_DEFINE_FINAL_TYPE (LrgFailureLevelComponent, lrg_failure_level_component, LRG_TYPE_COMPONENT)

static void
lrg_failure_level_component_world_entered (LrgComponent *component,
                                           LrgWorld3D   *world)
{
	if (world != NULL)
		lrg_failure_settings_set_level (world, LRG_FAILURE_LEVEL_COMPONENT (component)->settings);
}

static void
lrg_failure_level_component_world_exited (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	/* another one may have come in its place */
	if (world != NULL && lrg_failure_settings_get_level (world) == LRG_FAILURE_LEVEL_COMPONENT (component)->settings)
		lrg_failure_settings_set_level (world, NULL);
}

static void
lrg_failure_level_component_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	g_object_get_property (G_OBJECT (LRG_FAILURE_LEVEL_COMPONENT (object)->settings), pspec->name, value);
}

static void
lrg_failure_level_component_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	g_object_set_property (G_OBJECT (LRG_FAILURE_LEVEL_COMPONENT (object)->settings), pspec->name, value);
}

static void
lrg_failure_level_component_finalize (GObject *object)
{
	g_clear_object (&LRG_FAILURE_LEVEL_COMPONENT (object)->settings);
	G_OBJECT_CLASS (lrg_failure_level_component_parent_class)->finalize (object);
}

static void
lrg_failure_level_component_class_init (LrgFailureLevelComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->finalize = lrg_failure_level_component_finalize;
	object_class->get_property = lrg_failure_level_component_get_property;
	object_class->set_property = lrg_failure_level_component_set_property;
	component_class->world_entered = lrg_failure_level_component_world_entered;
	component_class->world_exited = lrg_failure_level_component_world_exited;
	_lrg_failure_settings_install (object_class, 1);
}

static void
lrg_failure_level_component_init (LrgFailureLevelComponent *self)
{
	self->settings = lrg_failure_settings_new ();
}

LrgFailureLevelComponent *
lrg_failure_level_component_new (void)
{
	return g_object_new (LRG_TYPE_FAILURE_LEVEL_COMPONENT, NULL);
}

LrgFailureSettings *
lrg_failure_level_component_get_settings (LrgFailureLevelComponent *self)
{
	g_return_val_if_fail (LRG_IS_FAILURE_LEVEL_COMPONENT (self), NULL);
	return self->settings;
}
