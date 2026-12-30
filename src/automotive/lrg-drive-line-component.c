/* lrg-drive-line-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `drive-line3d`, see docs/modules/automotive/ai.org.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../ground/lrg-ground-component.h"
#include "../physics/lrg-dynamics.h"
#include "../replay/lrg-sim-stateful.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-make-level-private.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-drive-line-component.h"
#include "lrg-drive-route.h"

#define STATE_VERSION 1
#define MOST_PLACES   65536u
#define ABOVE         200.0f    /* m over its places that it looks down from */

struct _LrgDriveLineComponent
{
	LrgComponent parent_instance;

	gchar        *points;
	GArray       *own;            /* of gfloat, from @points */
	gboolean      closed, racing, finds_way;
	gfloat        width, margin, cell, clearance, around, pressure;

	GArray       *places;         /* of gfloat: what the line was made of */
	GArray       *found;          /* of gfloat; nullable: the way between them */
	gboolean      tried, stale;
	LrgDriveLine *line;
	gchar        *save_id;
};

static void lrg_drive_line_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_drive_line_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDriveLineComponent, lrg_drive_line_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_drive_line_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_drive_line_component_stateful_init))

enum
{
	PROP_0,
	PROP_POINTS,
	PROP_CLOSED,
	PROP_WIDTH,
	PROP_RACING,
	PROP_MARGIN,
	PROP_FINDS_WAY,
	PROP_CELL,
	PROP_CLEARANCE,
	PROP_AROUND,
	PROP_PRESSURE,
	PROP_LENGTH,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==== its places ==== */

/* "x y z; x y z": three numbers for each; FALSE when that is not what it says */
static gboolean
read_points (const gchar *text,
             GArray      *out)
{
	g_auto(GStrv) places = g_strsplit (text != NULL ? text : "", ";", -1);
	guint         i;

	for (i = 0; places[i] != NULL; i++)
	{
		const gchar *at = g_strstrip (places[i]);
		gfloat       is[3];
		guint        k;

		if (*at == '\0')
			continue;
		for (k = 0; k < 3; k++)
		{
			gchar         *end;
			const gdouble  number = g_ascii_strtod (at, &end);

			if (end == at || !(fabs (number) <= 1e7))
				return FALSE;
			is[k] = (gfloat) number;
			while (*end == ',' || g_ascii_isspace (*end))
				end++;
			at = end;
		}
		if (*at != '\0' || out->len / 3u >= MOST_PLACES)
			return FALSE;
		g_array_append_vals (out, is, 3);
	}
	return TRUE;
}

/* all of them, as they are now, in the space of the level */
static GArray *
gather (LrgDriveLineComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	GArray      *all = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint        i;

	if (entity == NULL)
		return all;
	if (self->own->len > 0)
	{
		for (i = 0; i < self->own->len; i += 3u)
		{
			gfloat at[3];

			lrg_entity3d_transform_point (entity, &g_array_index (self->own, gfloat, i), at);
			g_array_append_vals (all, at, 3);
		}
	}
	else
	{
		g_autoptr(GPtrArray) below = lrg_entity3d_get_children (entity);

		for (i = 0; below != NULL && i < below->len; i++)
		{
			gfloat at[3];

			lrg_entity3d_get_world_position (LRG_ENTITY3D (g_ptr_array_index (below, i)), at);
			g_array_append_vals (all, at, 3);
		}
	}
	return all;
}

/* ==== the way between them ==== */

typedef struct
{
	LrgDriveLineComponent *self;
	LrgDynamicsWorld      *physics;
	LrgPhysicsShape       *probe;
	GPtrArray             *grounds;         /* nullable */
	gdouble                top;
} Country;

/* the first thing below that does not move by itself */
static gboolean
find_floor (Country *country,
            gdouble  x,
            gdouble  z,
            gdouble *height)
{
	const gfloat from[3] = { (gfloat) x, (gfloat) country->top, (gfloat) z }, down[3] = { 0.0f, -4.0f * ABOVE, 0.0f };
	const gfloat radius = 0.5f * country->self->cell;
	LrgRayHit    hit;

	if (!lrg_dynamics_world_shape_cast (country->physics, country->probe, from, NULL, down, 1.0f, G_MAXUINT32, G_MAXUINT, &hit))
		return FALSE;
	*height = country->top + (gdouble) (hit.fraction * down[1]) - (gdouble) radius;
	if (lrg_dynamics_world_get_mass (country->physics, hit.body) > 0.0f)
	{
		/* a car stands there: what is below it */
		g_autoptr(GArray) all = lrg_dynamics_world_raycast_all (country->physics, from, down, 1.0f, G_MAXUINT32, G_MAXUINT);
		guint             i;

		for (i = 0; i < all->len; i++)
		{
			const LrgRayHit *is = &g_array_index (all, LrgRayHit, i);

			if (lrg_dynamics_world_get_mass (country->physics, is->body) > 0.0f)
				continue;
			*height = country->top + (gdouble) (is->fraction * down[1]);
			return TRUE;
		}
		return FALSE;
	}
	return TRUE;
}

static gdouble
ask_country (gdouble   x,
             gdouble   z,
             gdouble  *height,
             gpointer  user_data)
{
	Country  *country = (Country *) user_data;
	gdouble   cost = 1.0;
	gboolean  there = find_floor (country, x, z, height);
	guint     i;

	for (i = 0; country->grounds != NULL && i < country->grounds->len; i++)
	{
		LrgGroundComponent *of = LRG_GROUND_COMPONENT (g_ptr_array_index (country->grounds, i));
		LrgGround          *ground = lrg_ground_component_get_ground (of);
		gdouble             low[2], high[2], is;

		if (ground == NULL || !lrg_ground_component_get_area (of, &low[0], &low[1], &high[0], &high[1]) || x < low[0] || x > high[0] || z < low[1] || z > high[1])
			continue;
		/* what stands on it counts, and else its own surface */
		is = lrg_ground_get_height (ground, x, z);
		if (!there || is > *height)
			*height = is;
		there = TRUE;
		is = lrg_ground_get_drive_cost (ground, x, z, 1000.0 * (gdouble) country->self->pressure, 0.25);
		if (is < 0.0)
			return -1.0;
		cost = MAX (cost, is);
	}
	return there ? cost : -1.0;
}

/* from each place to the next one */
static GArray *
find_way (LrgDriveLineComponent  *self,
          GArray                 *places,
          GError                **error)
{
	LrgWorld3D                 *world = lrg_entity3d_get_world (lrg_component_get_entity (LRG_COMPONENT (self)));
	const guint                 n = places->len / 3u;
	g_autoptr(GArray)           way = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(LrgPhysicsShape)  probe = lrg_physics_shape_new_sphere (0.5f * self->cell);
	g_autoptr(GPtrArray)        grounds = NULL;
	Country                     country;
	guint                       i, k;

	memset (&country, 0, sizeof country);
	country.self = self;
	country.probe = probe;
	country.physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	if (country.physics == NULL)
	{
		g_set_error_literal (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_NO_WAY, "There is no country to look at yet");
		return NULL;
	}
	grounds = lrg_world3d_get_components_of_type (world, LRG_TYPE_GROUND_COMPONENT);
	country.grounds = grounds;
	country.top = -1e9;
	for (i = 0; i < n; i++)
		country.top = MAX (country.top, (gdouble) (g_array_index (places, gfloat, 3u * i + 1u) + ABOVE));
	for (i = 0; i + (self->closed ? 0u : 1u) < n; i++)
	{
		g_autoptr(LrgDriveLine) leg = NULL;
		gdouble                 ends[2][3], length;
		guint                   steps, j;

		for (k = 0; k < 3; k++)
		{
			ends[0][k] = (gdouble) g_array_index (places, gfloat, 3u * i + k);
			ends[1][k] = (gdouble) g_array_index (places, gfloat, 3u * ((i + 1u) % n) + k);
		}
		leg = lrg_drive_line_new_route (ends[0], ends[1], (gdouble) self->cell, (gdouble) self->around, (gdouble) self->clearance, ask_country, &country, error);
		if (leg == NULL)
			return NULL;
		length = lrg_drive_line_get_length (leg);
		steps = MAX ((guint) ceil (length / (2.0 * (gdouble) self->cell)), 1u);
		/* the end of one is the beginning of the next */
		for (j = 0; j < steps + (i + 2u == n && !self->closed ? 1u : 0u); j++)
		{
			LrgDriveLinePoint at;
			gfloat            is[3];

			lrg_drive_line_sample (leg, length * j / steps, &at);
			for (k = 0; k < 3; k++)
				is[k] = (gfloat) at.position[k];
			g_array_append_vals (way, is, 3);
		}
	}
	return (GArray *) g_steal_pointer (&way);
}

static void
make_line (LrgDriveLineComponent *self)
{
	GArray                  *of = self->finds_way ? self->found : self->places;
	g_autoptr(LrgDriveLine)  line = NULL;
	g_autoptr(GError)        error = NULL;

	g_clear_object (&self->line);
	self->stale = FALSE;
	if (of == NULL || of->len < 6u)
		return;
	line = lrg_drive_line_new ((const gfloat *) (gconstpointer) of->data, of->len, self->closed && of->len >= 9u, (gdouble) self->width, &error);
	if (line == NULL)
	{
		g_warning ("drive-line3d: %s", error->message);
		return;
	}
	self->line = self->racing ? lrg_drive_line_new_racing (line, (gdouble) self->margin) : (LrgDriveLine *) g_steal_pointer (&line);
}

gboolean
lrg_drive_line_component_search (LrgDriveLineComponent  *self,
                                 GError                **error)
{
	g_autoptr(GArray) places = NULL, found = NULL;

	g_return_val_if_fail (LRG_IS_DRIVE_LINE_COMPONENT (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!self->finds_way)
		return TRUE;
	places = gather (self);
	if (places->len < 6u)
	{
		g_set_error_literal (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_BOUNDS, "There are no two places to find a way between");
		return FALSE;
	}
	self->tried = TRUE;
	found = find_way (self, places, error);
	if (found == NULL)
		return FALSE;
	g_array_unref (self->places);
	self->places = (GArray *) g_steal_pointer (&places);
	g_clear_pointer (&self->found, g_array_unref);
	self->found = (GArray *) g_steal_pointer (&found);
	self->stale = TRUE;
	return TRUE;
}

LrgDriveLine *
lrg_drive_line_component_get_line (LrgDriveLineComponent *self)
{
	g_autoptr(GArray) now = NULL;

	g_return_val_if_fail (LRG_IS_DRIVE_LINE_COMPONENT (self), NULL);

	now = gather (self);
	if (now->len != self->places->len || (now->len > 0 && memcmp (now->data, self->places->data, now->len * sizeof (gfloat)) != 0))
	{
		g_array_unref (self->places);
		self->places = (GArray *) g_steal_pointer (&now);
		g_clear_pointer (&self->found, g_array_unref);
		self->tried = FALSE;
		self->stale = TRUE;
	}
	if (self->finds_way && self->found == NULL && !self->tried && self->places->len >= 6u)
	{
		g_autoptr(GError) error = NULL;

		/* once; who wants it again says so */
		if (!lrg_drive_line_component_search (self, &error))
			g_message ("drive-line3d: %s", error->message);
	}
	if (self->stale)
		make_line (self);
	return self->line;
}

/* ==== saving ==== */

static void
lrg_drive_line_component_save_state (LrgSimStateful *stateful,
                                     LrgStateBuffer *buffer)
{
	LrgDriveLineComponent *self = LRG_DRIVE_LINE_COMPONENT (stateful);
	guint                  i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	/* only what was searched is not in the level */
	lrg_state_buffer_write_uint32 (buffer, self->tried ? 1u : 0u);
	lrg_state_buffer_write_uint32 (buffer, self->tried ? self->places->len : 0u);
	for (i = 0; self->tried && i < self->places->len; i++)
		lrg_state_buffer_write_float (buffer, g_array_index (self->places, gfloat, i));
	lrg_state_buffer_write_uint32 (buffer, self->found != NULL ? self->found->len : 0u);
	for (i = 0; self->found != NULL && i < self->found->len; i++)
		lrg_state_buffer_write_float (buffer, g_array_index (self->found, gfloat, i));
}

/* NULL when that is no list of places */
static GArray *
read_places (LrgStateBuffer *buffer)
{
	const guint32      n = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(GArray)  out = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint32            i;

	if (n % 3u != 0 || (gsize) n * sizeof (gfloat) > lrg_state_buffer_get_remaining (buffer))
		return NULL;
	for (i = 0; i < n; i++)
	{
		const gfloat is = lrg_state_buffer_read_float (buffer);

		if (!(fabsf (is) <= 1e7f))
			return NULL;
		g_array_append_val (out, is);
	}
	return (GArray *) g_steal_pointer (&out);
}

static gboolean
lrg_drive_line_component_load_state (LrgSimStateful  *stateful,
                                     LrgStateBuffer  *buffer,
                                     GError         **error)
{
	LrgDriveLineComponent *self = LRG_DRIVE_LINE_COMPONENT (stateful);
	const guint32          version = lrg_state_buffer_read_uint32 (buffer);
	const guint32          tried = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(GArray)      places = read_places (buffer), found = places != NULL ? read_places (buffer) : NULL;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || tried > 1u || places == NULL || found == NULL || (found->len > 0 && (tried == 0 || found->len < 6u)))
	{
		g_set_error_literal (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_BOUNDS, "This is not the state of a line to drive along");
		return FALSE;
	}
	if (tried == 0)
	{
		if (self->found != NULL)
			self->stale = TRUE;
		self->tried = FALSE;
		g_clear_pointer (&self->found, g_array_unref);
		return TRUE;
	}
	/* the same one stays the same object */
	if (self->tried && self->places->len == places->len && (places->len == 0 || memcmp (self->places->data, places->data, places->len * sizeof (gfloat)) == 0) &&
	    (self->found != NULL ? self->found->len : 0u) == found->len && (found->len == 0 || memcmp (self->found->data, found->data, found->len * sizeof (gfloat)) == 0))
		return TRUE;
	self->tried = self->stale = TRUE;
	g_array_unref (self->places);
	self->places = (GArray *) g_steal_pointer (&places);
	g_clear_pointer (&self->found, g_array_unref);
	if (found->len > 0)
		self->found = (GArray *) g_steal_pointer (&found);
	return TRUE;
}

static const gchar *
lrg_drive_line_component_get_state_id (LrgSimStateful *stateful)
{
	LrgDriveLineComponent *self = LRG_DRIVE_LINE_COMPONENT (stateful);

	return _lrg_make_save_id (LRG_COMPONENT (self), "drive-line", &self->save_id);
}

static void
lrg_drive_line_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_drive_line_component_get_state_id;
	iface->save_state = lrg_drive_line_component_save_state;
	iface->load_state = lrg_drive_line_component_load_state;
}

static const gchar *
lrg_drive_line_component_get_save_id (LrgSaveable *saveable)
{
	return lrg_drive_line_component_get_state_id (LRG_SIM_STATEFUL (saveable));
}

static gboolean
lrg_drive_line_component_save (LrgSaveable     *saveable,
                               LrgSaveContext  *context,
                               GError         **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autofree gchar         *text = NULL;

	(void) error;
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (saveable), buffer);
	text = _lrg_make_to_text (buffer);
	lrg_save_context_write_string (context, "line", text);
	return TRUE;
}

static gboolean
lrg_drive_line_component_load (LrgSaveable     *saveable,
                               LrgSaveContext  *context,
                               GError         **error)
{
	const gchar              *text = lrg_save_context_read_string (context, "line", NULL);
	g_autoptr(LrgStateBuffer) buffer = NULL;

	if (text == NULL)
		return TRUE;
	buffer = _lrg_make_from_text (text);
	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (saveable), buffer, error);
}

static void
lrg_drive_line_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_drive_line_component_get_save_id;
	iface->save = lrg_drive_line_component_save;
	iface->load = lrg_drive_line_component_load;
}

/* ==== the object ==== */

LrgDriveLineComponent *
lrg_drive_line_component_new (void)
{
	return g_object_new (LRG_TYPE_DRIVE_LINE_COMPONENT, NULL);
}

static void
lrg_drive_line_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgDriveLineComponent *self = LRG_DRIVE_LINE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_POINTS: g_value_set_string (value, self->points); break;
	case PROP_CLOSED: g_value_set_boolean (value, self->closed); break;
	case PROP_WIDTH: g_value_set_float (value, self->width); break;
	case PROP_RACING: g_value_set_boolean (value, self->racing); break;
	case PROP_MARGIN: g_value_set_float (value, self->margin); break;
	case PROP_FINDS_WAY: g_value_set_boolean (value, self->finds_way); break;
	case PROP_CELL: g_value_set_float (value, self->cell); break;
	case PROP_CLEARANCE: g_value_set_float (value, self->clearance); break;
	case PROP_AROUND: g_value_set_float (value, self->around); break;
	case PROP_PRESSURE: g_value_set_float (value, self->pressure); break;
	case PROP_LENGTH: g_value_set_float (value, self->line != NULL ? (gfloat) lrg_drive_line_get_length (self->line) : 0.0f); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
search_anew (LrgDriveLineComponent *self)
{
	g_clear_pointer (&self->found, g_array_unref);
	self->tried = FALSE;
	self->stale = TRUE;
}

static void
lrg_drive_line_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgDriveLineComponent *self = LRG_DRIVE_LINE_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_POINTS:
		g_free (self->points);
		self->points = g_value_dup_string (value);
		g_array_set_size (self->own, 0);
		if (!read_points (self->points, self->own))
		{
			g_array_set_size (self->own, 0);
			g_warning ("drive-line3d: \"%s\" are no places: three numbers each, with ; between them", self->points);
		}
		break;
	case PROP_CLOSED: self->closed = g_value_get_boolean (value); search_anew (self); break;
	case PROP_WIDTH: self->width = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_RACING: self->racing = g_value_get_boolean (value); self->stale = TRUE; break;
	case PROP_MARGIN: self->margin = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_FINDS_WAY: self->finds_way = g_value_get_boolean (value); search_anew (self); break;
	case PROP_CELL: self->cell = g_value_get_float (value); search_anew (self); break;
	case PROP_CLEARANCE: self->clearance = g_value_get_float (value); search_anew (self); break;
	case PROP_AROUND: self->around = g_value_get_float (value); search_anew (self); break;
	case PROP_PRESSURE: self->pressure = g_value_get_float (value); search_anew (self); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_drive_line_component_finalize (GObject *object)
{
	LrgDriveLineComponent *self = LRG_DRIVE_LINE_COMPONENT (object);

	g_clear_object (&self->line);
	g_clear_pointer (&self->points, g_free);
	g_clear_pointer (&self->own, g_array_unref);
	g_clear_pointer (&self->places, g_array_unref);
	g_clear_pointer (&self->found, g_array_unref);
	g_clear_pointer (&self->save_id, g_free);
	G_OBJECT_CLASS (lrg_drive_line_component_parent_class)->finalize (object);
}

static void
lrg_drive_line_component_class_init (LrgDriveLineComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_drive_line_component_finalize;
	object_class->get_property = lrg_drive_line_component_get_property;
	object_class->set_property = lrg_drive_line_component_set_property;

	/**
	 * LrgDriveLineComponent:points:
	 *
	 * Its places in the space of its entity: `x y z; x y z; ...`. Empty: the entities below
	 * its own are its places, in their order.
	 *
	 * Since: 0.50
	 */
	properties[PROP_POINTS] = g_param_spec_string ("points", NULL, "Its places, x y z; x y z; empty: the entities below", NULL, rw);

	/**
	 * LrgDriveLineComponent:closed:
	 *
	 * Whether it goes on from its last place to the first.
	 *
	 * Since: 0.50
	 */
	properties[PROP_CLOSED] = g_param_spec_boolean ("closed", NULL, "It goes round", FALSE, rw);

	/**
	 * LrgDriveLineComponent:width:
	 *
	 * How wide the way is, in metres.
	 *
	 * Since: 0.50
	 */
	properties[PROP_WIDTH] = g_param_spec_float ("width", NULL, "How wide the way is (m)", 0.5f, 1000.0f, 7.0f, rw);

	/**
	 * LrgDriveLineComponent:racing:
	 *
	 * Whether it uses that width to go as straight as it can.
	 *
	 * Since: 0.50
	 */
	properties[PROP_RACING] = g_param_spec_boolean ("racing", NULL, "It cuts the bends, as in a race", FALSE, rw);

	/**
	 * LrgDriveLineComponent:margin:
	 *
	 * Metres that a racing line keeps from each edge: half of the car and something for
	 * safety.
	 *
	 * Since: 0.50
	 */
	properties[PROP_MARGIN] = g_param_spec_float ("margin", NULL, "Kept from the edges by a racing line (m)", 0.0f, 500.0f, 1.5f, rw);

	/**
	 * LrgDriveLineComponent:finds-way:
	 *
	 * Whether it looks for the way between its places: around what stands there and where a
	 * `ground3d` bears. It does so once, when somebody first asks for it.
	 *
	 * Since: 0.50
	 */
	properties[PROP_FINDS_WAY] = g_param_spec_boolean ("finds-way", NULL, "It looks for the way between its places", FALSE, rw);

	/**
	 * LrgDriveLineComponent:cell:
	 *
	 * How finely it looks for a way, in metres. Smaller cells take longer by their square.
	 *
	 * Since: 0.50
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "How finely it looks for a way (m)", 0.25f, 50.0f, 1.0f, rw);

	/**
	 * LrgDriveLineComponent:clearance:
	 *
	 * Metres that a way it finds keeps from what blocks it: half of the vehicle and
	 * something more.
	 *
	 * Since: 0.50
	 */
	properties[PROP_CLEARANCE] = g_param_spec_float ("clearance", NULL, "Kept from what blocks the way (m)", 0.0f, 100.0f, 2.0f, rw);

	/**
	 * LrgDriveLineComponent:around:
	 *
	 * How far beside its places it looks for a way, in metres.
	 *
	 * Since: 0.50
	 */
	properties[PROP_AROUND] = g_param_spec_float ("around", NULL, "How far beside its places it looks (m)", 0.0f, 10000.0f, 30.0f, rw);

	/**
	 * LrgDriveLineComponent:pressure:
	 *
	 * kPa that the tires press the ground with, which is about their air pressure: hard
	 * tires have to go round mud that soft ones go through.
	 *
	 * Since: 0.50
	 */
	properties[PROP_PRESSURE] = g_param_spec_float ("pressure", NULL, "The tires press with (kPa)", 10.0f, 2000.0f, 200.0f, rw);

	/**
	 * LrgDriveLineComponent:length:
	 *
	 * Metres from its beginning to its end; 0 before anybody asked for the line.
	 *
	 * Since: 0.50
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "How long it is (m)", 0.0f, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_drive_line_component_init (LrgDriveLineComponent *self)
{
	self->own = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->places = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->width = 7.0f;
	self->margin = 1.5f;
	self->cell = 1.0f;
	self->clearance = 2.0f;
	self->around = 30.0f;
	self->pressure = 200.0f;
}
