/* lrg-gauge-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gauges are painted into a texture, and only when their picture has changed.  That is
 * done after all updates and never while a view is drawn, which has a target of its own.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "../core/lrg-data-folders-private.h"
#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-material.h"
#include "../machine/lrg-hydraulics-component.h"
#include "../paint/lrg-paint-renderer.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-gauge-component.h"
#include "lrg-track-drive-component.h"
#include "lrg-vehicle-part-private.h"

#define SEGMENTS 48u
#define DAY      0.55f          /* of the light that its lamps give when it is a screen */

enum
{
	N_LEAST,
	N_MOST,
	N_RED_BELOW,
	N_RED_ABOVE,
	N_MAJOR,
	N_SCALE,
	N_WIDTH,
	N_HEIGHT,
	N_LIFT,
	N_GLOW,
	N_NUMBERS
};

struct _LrgGaugeComponent
{
	LrgComponent      parent_instance;

	gchar            *file;
	gchar            *gauge;
	gchar            *unit;
	LrgGaugeShows     shows;
	LrgGaugeStyle     style;
	LrgGaugeShape     shape;
	gboolean          shaped;       /* somebody chose the shape */
	gfloat            f[N_NUMBERS];
	guint             pixels;

	LrgGaugeSet      *set;
	gboolean          tried;        /* to make it */
	gboolean          fitted;       /* to the vehicle that there is */
	gboolean          fresh;        /* it has not shown anything yet */
	gboolean          stale;        /* the texture is not what the set shows */
	gboolean          seen;         /* it was to be drawn since the last picture */
	gboolean          screen;       /* shines by itself */

	LrgPaintList     *list;
	GrlRenderTexture *target;
	GrlMesh          *mesh;
	gboolean          mesh_round;
	LrgMaterial      *material;
};

static void lrg_gauge_component_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGaugeComponent, lrg_gauge_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_gauge_component_prewarmable_init))

enum
{
	PROP_0,
	PROP_FILE,
	PROP_GAUGE,
	PROP_SHOWS,
	PROP_STYLE,
	PROP_SHAPE,
	PROP_UNIT,
	PROP_PIXELS,
	/* numbers, in the order of f[] */
	PROP_LEAST,
	PROP_MOST,
	PROP_RED_BELOW,
	PROP_RED_ABOVE,
	PROP_MAJOR,
	PROP_SCALE,
	PROP_WIDTH,
	PROP_HEIGHT,
	PROP_LIFT,
	PROP_GLOW,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==== the gauges ==== */

static void
forget_set (LrgGaugeComponent *self)
{
	g_clear_object (&self->set);
	self->tried = FALSE;
	self->fitted = FALSE;
	self->fresh = self->stale = TRUE;
}

static LrgGaugeSet *
read_file (LrgGaugeComponent *self,
           GError           **error)
{
	g_autofree gchar *path = NULL;
	LrgGaugeSet      *set;

	/* a name is one of those that come with the engine or the game, beside the vehicles */
	if (strpbrk (self->file, "./\\") == NULL)
	{
		g_autoptr(GPtrArray) folders = _lrg_data_folders ("LRG_VEHICLE_PATH", "vehicles");
		g_autofree gchar    *name = g_strconcat (self->file, ".gauges.yaml", NULL);
		guint                i;

		for (i = 0; i < folders->len && path == NULL; i++)
		{
			path = g_build_filename (g_ptr_array_index (folders, i), "gauges", name, NULL);
			if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
				g_clear_pointer (&path, g_free);
		}
	}
	set = lrg_gauge_set_new_from_file (path != NULL ? path : self->file, error);
	if (set == NULL || self->gauge == NULL || *self->gauge == '\0')
		return set;
	/* one of them alone */
	{
		LrgGauge    *only = lrg_gauge_set_find (set, self->gauge);
		LrgGaugeSet *of = NULL;

		if (only == NULL)
			g_set_error (error, LRG_GAUGE_ERROR, LRG_GAUGE_ERROR_FILE, "%s: no gauge is called \"%s\"", self->file, self->gauge);
		else
		{
			of = lrg_gauge_set_new ((gdouble) self->f[N_WIDTH], (gdouble) self->f[N_HEIGHT]);
			lrg_gauge_set_add (of, self->gauge, only, 0.0, 0.0, (gdouble) self->f[N_WIDTH], (gdouble) self->f[N_HEIGHT]);
		}
		g_object_unref (set);
		return of;
	}
}

static LrgGaugeSet *
make_one (LrgGaugeComponent         *self,
          const LrgMotorVehicleSpec *vehicle,
          GError                   **error)
{
	g_autoptr(LrgGauge) gauge = NULL;
	LrgGaugeSpec        spec;
	LrgGaugeSet        *set;

	lrg_gauge_spec_init (&spec, self->shows, self->style);
	if (self->shaped)
		spec.shape = self->shape;
	if (self->f[N_SCALE] != 0.0f)
	{
		spec.scale = (gdouble) self->f[N_SCALE];
	}
	if (vehicle != NULL)
		lrg_gauge_spec_fit (&spec, vehicle);
	if (self->f[N_MOST] > self->f[N_LEAST])
	{
		spec.least = (gdouble) self->f[N_LEAST];
		spec.most = (gdouble) self->f[N_MOST];
		spec.major = (spec.most - spec.least) / 8.0;
	}
	if (self->f[N_MAJOR] > 0.0f)
		spec.major = (gdouble) self->f[N_MAJOR];
	if (self->f[N_RED_BELOW] != 0.0f)
		spec.red_below = (gdouble) self->f[N_RED_BELOW];
	if (self->f[N_RED_ABOVE] != 0.0f)
		spec.red_above = (gdouble) self->f[N_RED_ABOVE];
	if (self->unit != NULL)
		g_strlcpy (spec.unit, self->unit, sizeof spec.unit);
	gauge = lrg_gauge_new (&spec, error);
	if (gauge == NULL)
		return NULL;
	set = lrg_gauge_set_new ((gdouble) self->f[N_WIDTH], (gdouble) self->f[N_HEIGHT]);
	lrg_gauge_set_add (set, NULL, gauge, 0.0, 0.0, (gdouble) self->f[N_WIDTH], (gdouble) self->f[N_HEIGHT]);
	return set;
}

/* Makes them, once more when there is a vehicle at last */
static LrgGaugeSet *
ensure_set (LrgGaugeComponent *self,
            LrgMotorVehicle   *vehicle)
{
	g_autoptr(GError)   error = NULL;
	LrgMotorVehicleSpec spec;
	guint               i;

	if (self->tried && (self->fitted || vehicle == NULL))
		return self->set;
	if (self->tried && self->file != NULL)
	{
		/* a file says all that there is to say */
		self->fitted = TRUE;
		return self->set;
	}
	g_clear_object (&self->set);
	self->tried = TRUE;
	self->fitted = vehicle != NULL;
	self->fresh = self->stale = TRUE;
	if (vehicle != NULL)
		lrg_motor_vehicle_get_spec (vehicle, &spec);
	self->set = self->file != NULL ? read_file (self, &error) : make_one (self, vehicle != NULL ? &spec : NULL, &error);
	if (self->set == NULL)
	{
		g_message ("gauge3d: %s", error != NULL ? error->message : "no gauge");
		return NULL;
	}
	self->screen = TRUE;
	for (i = 0; i < lrg_gauge_set_get_n_gauges (self->set); i++)
	{
		LrgGaugeSpec is;

		lrg_gauge_get_spec (lrg_gauge_set_get_gauge (self->set, i), &is);
		if (is.style != LRG_GAUGE_STYLE_DIGITAL && is.style != LRG_GAUGE_STYLE_MODERN)
			self->screen = FALSE;
	}
	return self->set;
}

/* ==== the picture ==== */

/* A disc when there is one round gauge, else a rectangle: 1 m wide and high.  The texture
 * of a target begins at its lower edge, as do these. */
static GrlMesh *
make_mesh (gboolean is_round)
{
	const guint  n = is_round ? SEGMENTS : 4u;
	const gfloat corner[4][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
	gfloat       three[9] = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
	guint16      order[3] = { 0, 1, 2 };
	GrlMesh     *wrapper;
	Mesh        *held;
	Mesh         m;
	guint        i;

	memset (&m, 0, sizeof m);
	m.vertexCount = (int) n;
	m.triangleCount = (int) n - 2;
	m.vertices = RL_MALLOC (3 * sizeof (float) * n);
	m.normals = RL_MALLOC (3 * sizeof (float) * n);
	m.texcoords = RL_MALLOC (2 * sizeof (float) * n);
	m.tangents = RL_MALLOC (4 * sizeof (float) * n);
	m.indices = RL_MALLOC (3 * sizeof (unsigned short) * (n - 2));
	for (i = 0; i < n; i++)
	{
		const gfloat angle = 2.0f * (gfloat) G_PI * (gfloat) i / (gfloat) n;
		const gfloat right = is_round ? 0.5f * cosf (angle) : corner[i][0];
		const gfloat up = is_round ? 0.5f * sinf (angle) : corner[i][1];

		m.vertices[3 * i] = up;
		m.vertices[3 * i + 1] = 0.0f;
		m.vertices[3 * i + 2] = right;
		m.normals[3 * i] = 0.0f;
		m.normals[3 * i + 1] = 1.0f;
		m.normals[3 * i + 2] = 0.0f;
		m.tangents[4 * i] = 0.0f;
		m.tangents[4 * i + 1] = 0.0f;
		m.tangents[4 * i + 2] = 1.0f;
		m.tangents[4 * i + 3] = 1.0f;
		m.texcoords[2 * i] = 0.5f + right;
		m.texcoords[2 * i + 1] = 0.5f + up;
	}
	for (i = 0; i + 2 < n; i++)
	{
		m.indices[3 * i] = 0;
		m.indices[3 * i + 1] = (unsigned short) (i + 1);
		m.indices[3 * i + 2] = (unsigned short) (i + 2);
	}
	/* graylib takes no mesh of raylib, so it gets this one in place of its own */
	wrapper = grl_mesh_new_custom (three, 3, NULL, order, 3);
	if (wrapper == NULL)
	{
		UnloadMesh (m);
		return NULL;
	}
	held = (Mesh *) grl_mesh_get_handle (wrapper);
	UnloadMesh (*held);
	*held = m;
	UploadMesh (held, false);
	return wrapper;
}

static gboolean
is_round (LrgGaugeComponent *self)
{
	LrgGaugeSpec spec;

	if (lrg_gauge_set_get_n_gauges (self->set) != 1 || fabsf (self->f[N_WIDTH] - self->f[N_HEIGHT]) > 1e-4f * self->f[N_WIDTH])
		return FALSE;
	lrg_gauge_get_spec (lrg_gauge_set_get_gauge (self->set, 0), &spec);
	return spec.shape == LRG_GAUGE_SHAPE_ROUND && self->file == NULL;
}

/* Paints the texture anew.  Not while a view is drawn. */
static gboolean
paint (LrgGaugeComponent *self)
{
	const gfloat ratio = self->f[N_HEIGHT] / self->f[N_WIDTH];
	const gint   wide = ratio > 1.0f ? MAX ((gint) ((gfloat) self->pixels / ratio), 8) : (gint) self->pixels;
	const gint   high = ratio > 1.0f ? (gint) self->pixels : MAX ((gint) ((gfloat) self->pixels * ratio), 8);
	const Color  none = { 0, 0, 0, 0 };
	g_autoptr(GrlTexture) texture = NULL;

	if (self->set == NULL || !IsWindowReady ())
		return FALSE;
	if (self->target != NULL)
	{
		g_autoptr(GrlTexture) was = grl_render_texture_get_texture (self->target);

		if (grl_texture_get_width (was) != wide || grl_texture_get_height (was) != high)
			g_clear_object (&self->target);
	}
	if (self->target == NULL)
	{
		self->target = grl_render_texture_new (wide, high);
		if (self->target == NULL)
			return FALSE;
	}
	if (self->list == NULL)
		self->list = lrg_paint_list_new ();
	lrg_paint_list_clear (self->list);
	lrg_gauge_set_paint (self->set, self->list, 0.0f, 0.0f, (gfloat) wide, (gfloat) high);
	grl_render_texture_begin (self->target);
	ClearBackground (none);
	(void) lrg_paint_renderer_render (lrg_paint_renderer_get_default (), self->list);
	grl_render_texture_end (self->target);
	/* a dial is small in the picture nearly always */
	texture = grl_render_texture_get_texture (self->target);
	grl_texture_gen_mipmaps (texture);
	grl_texture_set_filter (texture, GRL_TEXTURE_FILTER_TRILINEAR);

	if (self->mesh == NULL || self->mesh_round != is_round (self))
	{
		g_clear_object (&self->mesh);
		self->mesh_round = is_round (self);
		self->mesh = make_mesh (self->mesh_round);
	}
	if (self->material == NULL)
	{
		self->material = lrg_material_new ();
		lrg_material_set_roughness (self->material, 0.55f);
		lrg_material_set_emission_color (self->material, 1.0f, 1.0f, 1.0f);
		lrg_material_set_emission_strength (self->material, 0.0f);
	}
	lrg_material_set_texture (self->material, LRG_MATERIAL_SLOT_ALBEDO, texture);
	lrg_material_set_texture (self->material, LRG_MATERIAL_SLOT_EMISSION, texture);
	self->stale = FALSE;
	return self->mesh != NULL;
}

/* A machine has no motor-vehicle3d: its tracks tell the speed, its pump the pressure, and
 * how it leans is that of the entity that has them.  FALSE when nothing above has any. */
static gboolean
read_machine (LrgComponent  *component,
              LrgCarReading *out)
{
	LrgEntity3D *entity;

	for (entity = lrg_component_get_entity (component); entity != NULL; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *tracks = lrg_entity3d_get_component (entity, LRG_TYPE_TRACK_DRIVE_COMPONENT);
		LrgComponent *pump = lrg_entity3d_get_component (entity, LRG_TYPE_HYDRAULICS_COMPONENT);
		gfloat        at[16], value = 0.0f;

		if (tracks == NULL && pump == NULL)
			continue;
		memset (out, 0, sizeof *out);
		out->volts = 27.6;
		if (tracks != NULL)
		{
			g_object_get (tracks, "speed", &value, NULL);
			out->motor.speed = out->motor.dial_speed = (gdouble) value;
		}
		if (pump != NULL)
		{
			g_object_get (pump, "feed", &value, NULL);
			out->hydraulics = 100.0 * MAX ((gdouble) value, 0.0);
			g_object_get (pump, "running", &out->motor.running, NULL);
		}
		lrg_entity3d_get_world_matrix (entity, at);
		out->pitch = asin (CLAMP ((gdouble) at[1], -1.0, 1.0)) * (180.0 / G_PI);
		out->roll = asin (CLAMP (-(gdouble) at[9], -1.0, 1.0)) * (180.0 / G_PI);
		return TRUE;
	}
	return FALSE;
}

/* ==== the component ==== */

static void
lrg_gauge_component_late_update (LrgComponent *component,
                                 gfloat        seconds)
{
	LrgGaugeComponent *self = LRG_GAUGE_COMPONENT (component);
	LrgEntity3D       *carrier = NULL;
	LrgMotorVehicle   *vehicle = _lrg_vehicle_part_find (component, &carrier);
	LrgComponent      *car = carrier != NULL ? lrg_entity3d_get_component (carrier, LRG_TYPE_MOTOR_VEHICLE_COMPONENT) : NULL;
	LrgCarReading      reading;
	gfloat             lamps = 1.0f;       /* behind the dial, or of the screen */

	if (ensure_set (self, vehicle) == NULL)
		return;
	if (car != NULL && lrg_motor_vehicle_component_read_car (LRG_MOTOR_VEHICLE_COMPONENT (car), &reading))
	{
		gboolean key = TRUE;

		g_object_get (car, "ignition", &key, NULL);
		/* a screen wants 7 V at least; a lamp is as bright as its volts let it */
		if (self->screen)
			lamps = key ? CLAMP (((gfloat) reading.volts - 7.0f) / 3.0f, 0.0f, 1.0f) * (reading.lit[LRG_CAR_LOAD_SIDE] > 0.0 ? 0.6f : 1.0f) : 0.0f;
		else
			lamps = 0.35f * CLAMP ((gfloat) reading.lit[LRG_CAR_LOAD_SIDE], 0.0f, 1.0f);
		/* without current needles fall back, but the speedometer hangs on a wire that turns */
		if (key || reading.motor.running)
			lrg_gauge_set_set_reading (self->set, &reading);
		else
		{
			LrgCarReading nothing;

			memset (&nothing, 0, sizeof nothing);
			nothing.motor.dial_speed = reading.motor.dial_speed;
			nothing.odometer = reading.odometer;
			nothing.warnings = 0;
			nothing.pitch = reading.pitch;
			nothing.roll = reading.roll;
			nothing.coolant = nothing.oil_temperature = nothing.brake_heat = -273.0;
			lrg_gauge_set_set_reading (self->set, &nothing);
		}
	}
	else if (carrier == NULL && read_machine (component, &reading))
		lrg_gauge_set_set_reading (self->set, &reading);
	/* a printed dial keeps its colours: the light around it does the rest */
	lrg_gauge_set_set_light (self->set, self->screen ? (gdouble) lamps : 1.0);
	if (self->fresh)
	{
		lrg_gauge_set_jump (self->set);
		self->fresh = FALSE;
	}
	if (lrg_gauge_set_step (self->set, (gdouble) seconds))
		self->stale = TRUE;
	/* nobody looks: the needles go on, the picture waits */
	if (self->stale && (self->seen || self->target == NULL))
		(void) paint (self);
	self->seen = FALSE;
	if (self->material != NULL)
		lrg_material_set_emission_strength (self->material, self->f[N_GLOW] * (self->screen ? DAY : lamps));
}

static gboolean
lrg_gauge_component_get_bounds (LrgComponent     *component,
                                LrgBoundingBox3D *out)
{
	LrgGaugeComponent *self = LRG_GAUGE_COMPONENT (component);

	out->min.x = -0.5f * self->f[N_HEIGHT];
	out->max.x = 0.5f * self->f[N_HEIGHT];
	out->min.y = 0.0f;
	out->max.y = self->f[N_LIFT];
	out->min.z = -0.5f * self->f[N_WIDTH];
	out->max.z = 0.5f * self->f[N_WIDTH];
	return TRUE;
}

static void
lrg_gauge_component_collect_render (LrgComponent  *component,
                                    LrgRenderList *list)
{
	LrgGaugeComponent *self = LRG_GAUGE_COMPONENT (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	LrgRenderItem      item;
	LrgBoundingBox3D   local;
	guint              i;

	if (entity == NULL || self->mesh == NULL || self->material == NULL || self->set == NULL)
		return;
	lrg_render_item_init_for_entity (&item, entity, component);
	lrg_gauge_component_get_bounds (component, &local);
	lrg_render_item_set_local_bounds (&item, &local);
	/* up is X, and as long as it is high */
	for (i = 0; i < 3; i++)
	{
		item.world_matrix[12 + i] += self->f[N_LIFT] * item.world_matrix[4 + i];
		item.world_matrix[i] *= self->f[N_HEIGHT];
		item.world_matrix[8 + i] *= self->f[N_WIDTH];
	}
	item.kind = LRG_RENDER_ITEM_MESH;
	item.mesh = self->mesh;
	item.material = self->material;
	item.color[0] = item.color[1] = item.color[2] = item.color[3] = 1.0f;
	item.flags = LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW;
	item.sort_key = ((guint64) item.kind << 56) | ((guint64) (guintptr) self->mesh & G_GUINT64_CONSTANT (0x00ffffffffffffff));
	if (lrg_render_list_accepts (list, &item))
	{
		lrg_render_list_add (list, &item);
		self->seen = TRUE;
	}
}

static gboolean
lrg_gauge_component_prewarm (LrgPrewarmable *prewarmable)
{
	LrgGaugeComponent *self = LRG_GAUGE_COMPONENT (prewarmable);

	return self->target != NULL || (ensure_set (self, _lrg_vehicle_part_find (LRG_COMPONENT (self), NULL)) != NULL && paint (self));
}

static void
lrg_gauge_component_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = lrg_gauge_component_prewarm;
}

static void
lrg_gauge_component_get_property (GObject    *object,
                                  guint       id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgGaugeComponent *self = LRG_GAUGE_COMPONENT (object);

	switch (id)
	{
	case PROP_FILE:
		g_value_set_string (value, self->file);
		break;
	case PROP_GAUGE:
		g_value_set_string (value, self->gauge);
		break;
	case PROP_SHOWS:
		g_value_set_enum (value, self->shows);
		break;
	case PROP_STYLE:
		g_value_set_enum (value, self->style);
		break;
	case PROP_SHAPE:
		g_value_set_enum (value, self->shape);
		break;
	case PROP_UNIT:
		g_value_set_string (value, self->unit);
		break;
	case PROP_PIXELS:
		g_value_set_uint (value, self->pixels);
		break;
	default:
		if (id >= PROP_LEAST && id < N_PROPS)
			g_value_set_float (value, self->f[id - PROP_LEAST]);
		else
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
		break;
	}
}

static void
lrg_gauge_component_set_property (GObject      *object,
                                  guint         id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgGaugeComponent *self = LRG_GAUGE_COMPONENT (object);
	const gchar       *text;

	switch (id)
	{
	case PROP_FILE:
		text = g_value_get_string (value);
		g_free (self->file);
		self->file = text != NULL && *text != '\0' ? g_strdup (text) : NULL;
		break;
	case PROP_GAUGE:
		g_free (self->gauge);
		self->gauge = g_value_dup_string (value);
		break;
	case PROP_SHOWS:
		self->shows = (LrgGaugeShows) g_value_get_enum (value);
		break;
	case PROP_STYLE:
		self->style = (LrgGaugeStyle) g_value_get_enum (value);
		break;
	case PROP_SHAPE:
		self->shape = (LrgGaugeShape) g_value_get_enum (value);
		self->shaped = self->shape != LRG_GAUGE_SHAPE_ROUND;
		break;
	case PROP_UNIT:
		g_free (self->unit);
		self->unit = g_value_dup_string (value);
		break;
	case PROP_PIXELS:
		self->pixels = g_value_get_uint (value);
		break;
	default:
		if (id < PROP_LEAST || id >= N_PROPS)
		{
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
			return;
		}
		self->f[id - PROP_LEAST] = g_value_get_float (value);
		break;
	}
	if (id != PROP_GLOW && id != PROP_LIFT)
		forget_set (self);
}

static void
lrg_gauge_component_finalize (GObject *object)
{
	LrgGaugeComponent *self = LRG_GAUGE_COMPONENT (object);

	g_clear_object (&self->material);
	g_clear_object (&self->mesh);
	g_clear_object (&self->target);
	g_clear_object (&self->list);
	g_clear_object (&self->set);
	g_free (self->file);
	g_free (self->gauge);
	g_free (self->unit);
	G_OBJECT_CLASS (lrg_gauge_component_parent_class)->finalize (object);
}

static void
lrg_gauge_component_class_init (LrgGaugeComponentClass *klass)
{
	static const struct
	{
		const gchar *name;
		const gchar *blurb;
		gfloat       least;
		gfloat       most;
		gfloat       usual;
	} numbers[N_NUMBERS] = {
		{ "least", "Where the scale begins, as shown", -1e6f, 1e6f, 0.0f },
		{ "most", "Where it ends; not above least takes what is usual", -1e6f, 1e6f, 0.0f },
		{ "red-below", "Red from here down; 0 takes what is usual", -1e6f, 1e6f, 0.0f },
		{ "red-above", "Red from here up; 0 takes what is usual", -1e6f, 1e6f, 0.0f },
		{ "major", "From number to number; 0 takes what is usual", 0.0f, 1e6f, 0.0f },
		{ "scale", "Times the reading; 0 takes what is usual", -1e6f, 1e6f, 0.0f },
		{ "width", "m", 0.001f, 100.0f, 0.1f },
		{ "height", "m", 0.001f, 100.0f, 0.1f },
		{ "lift", "m above the origin of the entity", -1.0f, 1.0f, 0.0f },
		{ "glow", "How brightly its lamps shine", 0.0f, 20.0f, 1.0f }
	};
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	guint              i;

	object_class->get_property = lrg_gauge_component_get_property;
	object_class->set_property = lrg_gauge_component_set_property;
	object_class->finalize = lrg_gauge_component_finalize;
	component_class->late_update = lrg_gauge_component_late_update;
	component_class->collect_render = lrg_gauge_component_collect_render;
	component_class->get_bounds = lrg_gauge_component_get_bounds;

	/**
	 * LrgGaugeComponent:file:
	 *
	 * A `.gauges.yaml`, or the name of one in the folder `vehicles/gauges` of the engine or the
	 * game: `street`, `modern`, `digital`, `rally`, `truck` or `offroad`.
	 * It says all about the gauges; without one the properties do, about a single gauge.
	 *
	 * Since: 0.48
	 */
	properties[PROP_FILE] = g_param_spec_string ("file", NULL, "A .gauges.yaml", NULL, rw);
	/**
	 * LrgGaugeComponent:gauge:
	 *
	 * The one gauge of the file that is shown; empty for all of them.
	 *
	 * Since: 0.48
	 */
	properties[PROP_GAUGE] = g_param_spec_string ("gauge", NULL, "One gauge of the file", NULL, rw);
	/**
	 * LrgGaugeComponent:shows:
	 *
	 * What it is about.
	 *
	 * Since: 0.48
	 */
	properties[PROP_SHOWS] = g_param_spec_enum ("shows", NULL, "What it is about", LRG_TYPE_GAUGE_SHOWS, LRG_GAUGE_SHOWS_SPEED, rw);
	/**
	 * LrgGaugeComponent:style:
	 *
	 * How it looks.
	 *
	 * Since: 0.48
	 */
	properties[PROP_STYLE] = g_param_spec_enum ("style", NULL, "How it looks", LRG_TYPE_GAUGE_STYLE, LRG_GAUGE_STYLE_CLASSIC, rw);
	/**
	 * LrgGaugeComponent:shape:
	 *
	 * A bar, a number or icons; `round` takes what is usual for what it shows.
	 *
	 * Since: 0.48
	 */
	properties[PROP_SHAPE] = g_param_spec_enum ("shape", NULL, "Dial, bar, number or icons", LRG_TYPE_GAUGE_SHAPE, LRG_GAUGE_SHAPE_ROUND, rw);
	/**
	 * LrgGaugeComponent:unit:
	 *
	 * The word on it; unset takes what is usual.
	 *
	 * Since: 0.48
	 */
	properties[PROP_UNIT] = g_param_spec_string ("unit", NULL, "The word on it", NULL, rw);
	/**
	 * LrgGaugeComponent:pixels:
	 *
	 * Of the longer side of its picture.
	 *
	 * Since: 0.48
	 */
	properties[PROP_PIXELS] = g_param_spec_uint ("pixels", NULL, "Of its longer side", 16, 4096, 512, rw);
	for (i = 0; i < N_NUMBERS; i++)
		properties[PROP_LEAST + i] = g_param_spec_float (numbers[i].name, NULL, numbers[i].blurb, numbers[i].least, numbers[i].most, numbers[i].usual, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_gauge_component_init (LrgGaugeComponent *self)
{
	self->shows = LRG_GAUGE_SHOWS_SPEED;
	self->f[N_WIDTH] = self->f[N_HEIGHT] = 0.1f;
	self->f[N_GLOW] = 1.0f;
	self->pixels = 512;
	self->fresh = self->stale = TRUE;
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgGaugeComponent *
lrg_gauge_component_new (LrgGaugeShows shows,
                         LrgGaugeStyle style)
{
	return g_object_new (LRG_TYPE_GAUGE_COMPONENT, "shows", shows, "style", style, NULL);
}

LrgGaugeSet *
lrg_gauge_component_get_set (LrgGaugeComponent *self)
{
	g_return_val_if_fail (LRG_IS_GAUGE_COMPONENT (self), NULL);

	return ensure_set (self, _lrg_vehicle_part_find (LRG_COMPONENT (self), NULL));
}
