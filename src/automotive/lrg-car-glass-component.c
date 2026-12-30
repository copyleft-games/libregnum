/* lrg-car-glass-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * It finds out how the pane lies in its mesh: which way is out, where up is, how wide and
 * high it is.  With that every vertex knows where on the grid of the LrgGlassPane it is, and
 * the same mesh is drawn once more over the glass with what is there.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "../core/lrg-asset-manager.h"
#include "../core/lrg-math3d.h"
#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-light-set-private.h"
#include "../graphics/lrg-scene-copy-private.h"
#include "../life/lrg-life-component.h"
#include "../life/lrg-outdoors.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-mesh-renderer-component-private.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-renderer-private.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-car-glass-component.h"
#include "lrg-car-glass-shader-private.h"
#include "lrg-car-glass.h"
#include "lrg-car-system-private.h"
#include "lrg-glass-pane-private.h"
#include "lrg-humid-air-private.h"
#include "lrg-motor-vehicle-component.h"
#include "lrg-vehicle-part-private.h"

#define AIRING     15           /* steps between two looks at the weather */
#define PRESSURE   101325.0     /* Pa at sea level */
#define WATER      1000.0       /* kg/m3: rain is in m/s */
#define JETS       2            /* of the washer */
#define JET_PARTS  20
#define NOZZLE     0.05f        /* m below the pane that they are */
#define FACE       0.5f         /* cosine: a vertex that leans further is on the rim */

/* The pane in the frame of its entity. */
typedef struct
{
	gboolean ok;
	gfloat   middle[3];         /* of its lower edge */
	gfloat   right[3];          /* seen from inside */
	gfloat   up[3];
	gfloat   out[3];
	gfloat   width;
	gfloat   height;
	gfloat   top;               /* width of the upper edge by that of the lower one */
	gboolean sheet;             /* one face for both sides */
	LrgBoundingBox3D box;
} PaneFrame;

struct _LrgCarGlassComponent
{
	LrgComponent parent_instance;

	LrgGlassPlace place;
	gchar        *wipers;       /* names, with spaces between them */
	gfloat        inside_temperature;
	gfloat        inside_humidity;
	gfloat        wire_watts;
	gboolean      flip;

	LrgGlassPane *pane;
	gboolean      own;          /* it is worked out here */
	LrgConditions air;
	guint         aired;
	gfloat        flowed;       /* m that running water has come */

	/* the arms */
	LrgWiper     *stand_in;     /* while glass is switched off */
	gboolean      looked;
	LrgEntity3D  *arms[LRG_WIPER_ARMS];       /* weak */
	gfloat        rest[LRG_WIPER_ARMS][4];
	gdouble       turned[LRG_WIPER_ARMS][2];  /* rad from where they park: before the last step, now */
	gfloat        ahead;        /* s that the picture is behind the last step */
	gfloat        step;
	gboolean      sprays;

	PaneFrame     frame;
	gconstpointer fitted;       /* the model or mesh that the frame is of */

	/* on the graphics chip */
	gconstpointer context;
	gboolean      tried;
	gboolean      ok;
	GrlShader    *shader;
	guint         vao;
	guint         vbo;
	gint          n_corners;
	guint         texture;
	guint         wide;         /* cells of the texture */
	guint         high;
	guint         drawn;        /* revision that it has */
	guint8       *cells;
	gboolean      wet;
	SceneCopy     scene;
};

static void lrg_car_glass_component_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCarGlassComponent, lrg_car_glass_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_car_glass_component_prewarmable_init))

enum
{
	PROP_0,
	PROP_PANE,
	PROP_WIPERS,
	PROP_INSIDE_TEMPERATURE,
	PROP_INSIDE_HUMIDITY,
	PROP_WIRE_WATTS,
	PROP_FLIP,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

GType
lrg_glass_place_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GLASS_PLACE_OWN, "LRG_GLASS_PLACE_OWN", "own" },
			{ LRG_GLASS_PLACE_WINDSCREEN, "LRG_GLASS_PLACE_WINDSCREEN", "windscreen" },
			{ LRG_GLASS_PLACE_REAR, "LRG_GLASS_PLACE_REAR", "rear" },
			{ LRG_GLASS_PLACE_LEFT, "LRG_GLASS_PLACE_LEFT", "left" },
			{ LRG_GLASS_PLACE_RIGHT, "LRG_GLASS_PLACE_RIGHT", "right" },
			{ 0, NULL, NULL }
		};
		GType made = g_enum_register_static (g_intern_static_string ("LrgGlassPlace"), values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==========================================================================
 * How the pane lies
 * ========================================================================== */

static gfloat
dot (const gfloat *a,
     const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void
cross (const gfloat *a,
       const gfloat *b,
       gfloat       *out)
{
	const gfloat c[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };

	memcpy (out, c, sizeof c);
}

static gboolean
make_unit (gfloat *a)
{
	const gfloat size = sqrtf (dot (a, a));
	guint        k;

	if (!(size > 1e-6f))
		return FALSE;
	for (k = 0; k < 3; k++)
		a[k] /= size;
	return TRUE;
}

/* A box with the bounds of what is drawn, for a pane without a mesh that can be read. */
static LrgMeshData *
make_box (const LrgBoundingBox3D *box)
{
	static const guint32 faces[36] = {
		0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3
	};
	gfloat  at[36 * 3];
	guint32 order[36];
	guint   i;

	for (i = 0; i < 36; i++)
	{
		const guint c = faces[i];

		at[i * 3] = (c & 4) != 0 ? box->max.x : box->min.x;
		at[i * 3 + 1] = (c & 2) != 0 ? box->max.y : box->min.y;
		at[i * 3 + 2] = (c & 1) != 0 ? box->max.z : box->min.z;
		order[i] = i;
	}
	return lrg_mesh_data_new_from_triangles (at, G_N_ELEMENTS (at), order, 36, NULL);
}

/* The triangles of the pane, and what they are of. */
static LrgMeshData *
get_triangles (LrgCarGlassComponent *self,
               gconstpointer        *out_of)
{
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgMeshRendererComponent *looks;
	const LrgMeshData        *data;
	GrlModel                 *model = NULL;
	LrgBoundingBox3D          box;

	*out_of = NULL;
	looks = entity != NULL ? (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	if (looks == NULL)
		return NULL;
	data = lrg_mesh_renderer_component_get_mesh_data (looks);
	if (data != NULL)
	{
		*out_of = data;
		return self->fitted == data ? NULL : lrg_mesh_data_copy (data);
	}
	if (IsWindowReady ())
		model = lrg_mesh_renderer_component_get_model (looks);
	if (model != NULL)
	{
		*out_of = model;
		return self->fitted == model ? NULL : lrg_mesh_data_new_from_model (model, NULL);
	}
	/* of a mesh that is not there yet the bounds are a guess of the renderer */
	if (lrg_mesh_renderer_component_get_mesh_asset (looks) != NULL && *lrg_mesh_renderer_component_get_mesh_asset (looks) != '\0')
		return NULL;
	if (!lrg_component_get_bounds (LRG_COMPONENT (looks), &box))
		return NULL;
	*out_of = looks;
	return self->fitted == looks ? NULL : make_box (&box);
}

/* The way that most of its surface looks, one or the other: the strongest direction of the
 * sum of n n' over all triangles. */
static gboolean
find_normal (const LrgMeshData *mesh,
             gfloat            *normal,
             gfloat            *one_sided)
{
	gsize          n_floats = 0, n = 0, i;
	const gfloat  *at = lrg_mesh_data_get_positions (mesh, &n_floats);
	const guint32 *index = lrg_mesh_data_get_indices (mesh, &n);
	gdouble        sum[3][3], v[3] = { 0.36, 0.48, 0.80 }, all = 0.0, whole[3] = { 0.0, 0.0, 0.0 };
	guint          round, j, k;

	if (at == NULL || index == NULL || n < 3)
		return FALSE;
	memset (sum, 0, sizeof sum);
	for (i = 0; i + 2 < n; i += 3)
	{
		const gfloat *a = at + index[i] * 3u, *b = at + index[i + 1] * 3u, *c = at + index[i + 2] * 3u;
		const gfloat  u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, w[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		gfloat        o[3];
		gdouble       size;

		cross (u, w, o);
		size = sqrt ((gdouble) dot (o, o));
		if (!(size > 1e-12))
			continue;
		all += size;
		for (j = 0; j < 3; j++)
		{
			whole[j] += (gdouble) o[j];
			for (k = 0; k < 3; k++)
				sum[j][k] += (gdouble) o[j] * (gdouble) o[k] / size;
		}
	}
	if (!(all > 0.0))
		return FALSE;
	for (round = 0; round < 60; round++)
	{
		gdouble w[3], size = 0.0;

		for (j = 0; j < 3; j++)
		{
			w[j] = sum[j][0] * v[0] + sum[j][1] * v[1] + sum[j][2] * v[2];
			size += w[j] * w[j];
		}
		size = sqrt (size);
		if (!(size > 0.0))
			break;
		for (j = 0; j < 3; j++)
			v[j] = w[j] / size;
	}
	for (j = 0; j < 3; j++)
		normal[j] = (gfloat) v[j];
	*one_sided = (gfloat) (fabs (whole[0] * v[0] + whole[1] * v[1] + whole[2] * v[2]) / all);
	return make_unit (normal);
}

static void
fit_frame (LrgCarGlassComponent *self,
           const LrgMeshData    *mesh,
           PaneFrame            *f)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D  *car = NULL;
	gsize         n_floats = 0, i;
	const gfloat *at = lrg_mesh_data_get_positions (mesh, &n_floats);
	const gsize   n = n_floats / 3;
	gfloat        low[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT }, high[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat        up[3] = { 0.0f, 1.0f, 0.0f }, one = 0.0f, side, wide[2][2];
	guint         k;

	memset (f, 0, sizeof *f);
	if (at == NULL || n < 3 || !find_normal (mesh, f->out, &one))
		return;
	f->sheet = one > 0.5f;
	for (k = 0; k < 3; k++)
	{
		gfloat least = G_MAXFLOAT, most = -G_MAXFLOAT;

		for (i = 0; i < n; i++)
		{
			least = MIN (least, at[i * 3 + k]);
			most = MAX (most, at[i * 3 + k]);
		}
		f->middle[k] = 0.5f * (least + most);
		if (k == 0)
		{
			f->box.min.x = least;
			f->box.max.x = most;
		}
		else if (k == 1)
		{
			f->box.min.y = least;
			f->box.max.y = most;
		}
		else
		{
			f->box.min.z = least;
			f->box.max.z = most;
		}
	}
	if (self->place != LRG_GLASS_PLACE_OWN)
		(void) _lrg_vehicle_part_find (LRG_COMPONENT (self), &car);
	if (car != NULL)
	{
		/* away from the middle of the cabin */
		static const gfloat cabin[3] = { 0.0f, 0.7f, 0.0f }, above[3] = { 0.0f, 1.0f, 0.0f };
		gfloat              back[16], place[3];

		if (!lrg_math3d_invert (lrg_entity3d_peek_world_matrix (entity), back))
			return;
		lrg_math3d_transform_point (lrg_entity3d_peek_world_matrix (car), cabin, place);
		lrg_math3d_transform_point (back, place, place);
		lrg_math3d_transform_direction (lrg_entity3d_peek_world_matrix (car), above, up);
		lrg_math3d_transform_direction (back, up, up);
		side = 0.0f;
		for (k = 0; k < 3; k++)
			side += (f->middle[k] - place[k]) * f->out[k];
	}
	else
		/* a wall looks along +Z, or else along +X, or up */
		side = fabsf (f->out[2]) > 0.3f ? f->out[2] : fabsf (f->out[0]) > 0.3f ? f->out[0] : f->out[1];
	if ((side < 0.0f) != self->flip)
		for (k = 0; k < 3; k++)
			f->out[k] = -f->out[k];
	side = dot (up, f->out);
	for (k = 0; k < 3; k++)
		f->up[k] = up[k] - side * f->out[k];
	if (!make_unit (f->up))
	{
		/* it lies flat: up is where +X is */
		f->up[0] = 1.0f;
		f->up[1] = f->up[2] = 0.0f;
	}
	cross (f->out, f->up, f->right);
	if (!make_unit (f->right))
		return;
	for (i = 0; i < n; i++)
	{
		const gfloat *p = at + i * 3;
		const gfloat  is[3] = { dot (p, f->right), dot (p, f->up), dot (p, f->out) };

		for (k = 0; k < 3; k++)
		{
			low[k] = MIN (low[k], is[k]);
			high[k] = MAX (high[k], is[k]);
		}
	}
	f->width = high[0] - low[0];
	f->height = high[1] - low[1];
	if (!(f->width > 1e-3f && f->height > 1e-3f))
		return;
	/* how wide it is in its lowest and in its highest sixth */
	wide[0][0] = wide[1][0] = G_MAXFLOAT;
	wide[0][1] = wide[1][1] = -G_MAXFLOAT;
	for (i = 0; i < n; i++)
	{
		const gfloat x = dot (at + i * 3, f->right), y = (dot (at + i * 3, f->up) - low[1]) / f->height;

		if (y > 1.0f / 6.0f && y < 5.0f / 6.0f)
			continue;
		k = y < 0.5f ? 0 : 1;
		wide[k][0] = MIN (wide[k][0], x);
		wide[k][1] = MAX (wide[k][1], x);
	}
	f->top = wide[0][1] > wide[0][0] && wide[1][1] > wide[1][0] ? CLAMP ((wide[1][1] - wide[1][0]) / (wide[0][1] - wide[0][0]), 0.1f, 2.0f) : 1.0f;
	for (k = 0; k < 3; k++)
		f->middle[k] = 0.5f * (low[0] + high[0]) * f->right[k] + low[1] * f->up[k] + 0.5f * (low[2] + high[2]) * f->out[k];
	f->ok = TRUE;
}

/* Brings the frame up to date.  @out_mesh: the triangles, when they are others than before. */
static gboolean
ensure_frame (LrgCarGlassComponent  *self,
              LrgMeshData          **out_mesh)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	gconstpointer          of;

	mesh = get_triangles (self, &of);
	if (mesh != NULL)
	{
		fit_frame (self, mesh, &self->frame);
		self->fitted = of;
		if (out_mesh != NULL)
			*out_mesh = g_steal_pointer (&mesh);
		else
			/* whoever draws needs them */
			self->n_corners = 0;
	}
	return self->frame.ok;
}

/* m on the grid for m on the mesh: the pane of a vehicle has the size that its file says. */
static void
get_scale (LrgCarGlassComponent *self,
           gdouble              *across,
           gdouble              *up)
{
	LrgGlassSpec spec;

	*across = *up = 1.0;
	if (self->pane == NULL || !self->frame.ok)
		return;
	lrg_glass_pane_get_spec (self->pane, &spec);
	*across = spec.width / (gdouble) self->frame.width;
	*up = spec.height / (gdouble) self->frame.height;
}

gboolean
lrg_car_glass_component_find_point (LrgCarGlassComponent *self,
                                    const gfloat         *point,
                                    gdouble              *x,
                                    gdouble              *y)
{
	LrgEntity3D *entity;
	gfloat       back[16], at[3];
	gdouble      scale[2], is[2];
	guint        k;

	g_return_val_if_fail (LRG_IS_CAR_GLASS_COMPONENT (self), FALSE);
	g_return_val_if_fail (point != NULL, FALSE);

	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (entity == NULL || !ensure_frame (self, NULL) || !lrg_math3d_invert (lrg_entity3d_peek_world_matrix (entity), back))
		return FALSE;
	lrg_math3d_transform_point (back, point, at);
	for (k = 0; k < 3; k++)
		at[k] -= self->frame.middle[k];
	is[0] = (gdouble) dot (at, self->frame.right);
	is[1] = (gdouble) dot (at, self->frame.up);
	get_scale (self, &scale[0], &scale[1]);
	if (x != NULL)
		*x = is[0] * scale[0];
	if (y != NULL)
		*y = is[1] * scale[1];
	return fabs (is[0]) <= 0.5 * (gdouble) self->frame.width && is[1] >= 0.0 && is[1] <= (gdouble) self->frame.height;
}

gboolean
lrg_car_glass_component_get_point (LrgCarGlassComponent *self,
                                   gdouble               x,
                                   gdouble               y,
                                   gfloat               *point)
{
	LrgEntity3D *entity;
	gdouble      scale[2];
	gfloat       at[3];
	guint        k;

	g_return_val_if_fail (LRG_IS_CAR_GLASS_COMPONENT (self), FALSE);
	g_return_val_if_fail (point != NULL, FALSE);

	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (entity == NULL || !ensure_frame (self, NULL))
		return FALSE;
	get_scale (self, &scale[0], &scale[1]);
	for (k = 0; k < 3; k++)
		at[k] = self->frame.middle[k] + (gfloat) (x / scale[0]) * self->frame.right[k] + (gfloat) (y / scale[1]) * self->frame.up[k];
	lrg_math3d_transform_point (lrg_entity3d_peek_world_matrix (entity), at, point);
	return TRUE;
}

/* ==========================================================================
 * What is on it
 * ========================================================================== */

/* The renderer draws rain of its own on glass; where there is a pane that is ours to do. */
static void
take_pane (LrgCarGlassComponent *self,
           LrgGlassPane         *pane,
           gboolean              own)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	if (g_set_object (&self->pane, pane))
		self->drawn = 0;
	self->own = own && pane != NULL;
	if (entity != NULL)
		_lrg_world3d_renderer_set_dry (entity, self->pane != NULL && lrg_component_get_enabled (LRG_COMPONENT (self)));
}

/* The weather in front of the pane. */
static void
feel_air (LrgCarGlassComponent *self,
          const gfloat         *out)
{
	LrgWorld3D       *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgLifeComponent *life;
	LrgOutdoors      *outdoors;
	gdouble           at[3];
	gfloat            middle[3];
	guint             k;

	if (self->aired > 0)
	{
		self->aired--;
		return;
	}
	self->aired = AIRING - 1;
	lrg_conditions_init (&self->air);
	life = world != NULL ? lrg_life_component_find (world) : NULL;
	outdoors = life != NULL && lrg_life_component_get_life (life) != NULL ? lrg_life_get_outdoors (lrg_life_component_get_life (life)) : NULL;
	if (outdoors == NULL)
		return;
	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (self)), middle);
	for (k = 0; k < 3; k++)
		at[k] = (gdouble) middle[k] + 0.6 * (gdouble) out[k];
	lrg_outdoors_sample (outdoors, at, 1.0, &self->air);
}

/* A window of a house. */
static void
step_own (LrgCarGlassComponent *self,
          gdouble               seconds)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgGlassInput in;
	gfloat        out[3] = { 0.0f, 0.0f, 1.0f };

	(void) ensure_frame (self, NULL);
	if (self->frame.ok)
	{
		lrg_math3d_transform_direction (lrg_entity3d_peek_world_matrix (entity), self->frame.out, out);
		(void) make_unit (out);
	}
	if (self->pane == NULL || !self->own)
	{
		g_autoptr(LrgGlassPane) made = NULL;
		LrgGlassSpec            spec;

		if (!lrg_glass_spec_init (&spec, self->frame.ok ? CLAMP ((gdouble) self->frame.width, 0.05, 20.0) : 1.0,
		                          self->frame.ok ? CLAMP ((gdouble) self->frame.height, 0.05, 20.0) : 1.0))
			return;
		spec.top = self->frame.ok ? (gdouble) self->frame.top : 1.0;
		spec.tilt = acos (CLAMP ((gdouble) fabsf (out[1]), 0.0, 1.0));
		/* double glazing is not worked out: a pane as thick as both */
		spec.vents = 0;
		spec.wires = self->wire_watts > 0.0f ? 8 : 0;
		self->aired = 0;
		feel_air (self, out);
		made = lrg_glass_pane_new (&spec, 0.5 * (self->air.temperature + (gdouble) self->inside_temperature + HUMID_ZERO), NULL);
		if (made == NULL)
			return;
		take_pane (self, made, TRUE);
	}
	feel_air (self, out);
	lrg_glass_input_init (&in);
	in.temperature = self->air.temperature;
	in.humidity = self->air.humidity;
	in.pressure = PRESSURE;
	in.wind = sqrt (self->air.wind[0] * self->air.wind[0] + self->air.wind[1] * self->air.wind[1] + self->air.wind[2] * self->air.wind[2]);
	/* rain that the wind drives against it */
	in.drive = MAX (-(self->air.wind[0] * (gdouble) out[0] + self->air.wind[2] * (gdouble) out[2]), 0.0);
	in.rain = WATER * self->air.rain;
	in.sun = self->air.sun;
	in.clouds = MAX (self->air.clouds, self->air.indoors);
	in.inside = (gdouble) self->inside_temperature + HUMID_ZERO;
	in.vapour = (gdouble) self->inside_humidity * _lrg_humid_over_water (in.inside);
	in.vent_temperature = in.inside;
	in.vent_vapour = in.vapour;
	in.wire_watts = (gdouble) self->wire_watts;
	lrg_glass_pane_step (self->pane, &in, seconds, NULL);
	self->flowed += (gfloat) (0.05 * seconds);
}

/* ==========================================================================
 * The arms
 * ========================================================================== */

static void
drop_arms (LrgCarGlassComponent *self)
{
	guint i;

	for (i = 0; i < LRG_WIPER_ARMS; i++)
	{
		if (self->arms[i] != NULL)
			lrg_entity3d_set_rotation (self->arms[i], self->rest[i]);
		g_clear_weak_pointer (&self->arms[i]);
	}
	self->looked = FALSE;
}

static void
find_arms (LrgCarGlassComponent *self,
           LrgEntity3D          *car)
{
	g_auto(GStrv) names = NULL;
	guint         i, n = 0;

	if (self->looked)
		return;
	self->looked = TRUE;
	if (self->wipers == NULL)
		return;
	names = g_strsplit_set (self->wipers, " ,", -1);
	for (i = 0; names[i] != NULL && n < LRG_WIPER_ARMS; i++)
	{
		LrgEntity3D *arm;

		if (*names[i] == '\0')
			continue;
		arm = lrg_entity3d_find_child (car, names[i], TRUE);
		if (arm != NULL)
		{
			g_set_weak_pointer (&self->arms[n], arm);
			lrg_entity3d_get_rotation (arm, self->rest[n]);
		}
		n++;
	}
}

/* Its blade lies on the glass and +Y goes out of that: seen from there it turns with the
 * clock, for from inside it is against it. */
static void
put_arms (LrgCarGlassComponent *self,
          gfloat                alpha)
{
	static const gfloat axis[3] = { 0.0f, 1.0f, 0.0f };
	guint               i;

	for (i = 0; i < LRG_WIPER_ARMS; i++)
	{
		gfloat turn[4], whole[4];

		if (self->arms[i] == NULL)
			continue;
		lrg_math3d_quat_from_axis_angle (axis, (gfloat) -(self->turned[i][0] + (self->turned[i][1] - self->turned[i][0]) * (gdouble) alpha), turn);
		lrg_math3d_quat_multiply (self->rest[i], turn, whole);
		lrg_entity3d_set_rotation (self->arms[i], whole);
	}
}

/* The wipers that its file describes, for a vehicle without the system. */
static LrgWiper *
ensure_stand_in (LrgCarGlassComponent     *self,
                 LrgMotorVehicleComponent *is)
{
	LrgMotorVehicleDef              *def = lrg_motor_vehicle_component_get_def (is);
	const LrgCarSystemClass *const  *rows;
	const LrgCarGlassSpec           *part = NULL;
	guint                            i, n;

	if (self->stand_in != NULL)
		return self->stand_in;
	rows = _lrg_car_system_list (&n);
	for (i = 0; def != NULL && i < n; i++)
		if (rows[i] == &_lrg_car_glass_class)
			part = _lrg_motor_vehicle_def_get_part (def, i);
	if (part != NULL && part->wipers.n_arms > 0)
		self->stand_in = lrg_wiper_new (&part->wipers, NULL);
	return self->stand_in;
}

static void
step_arms (LrgCarGlassComponent     *self,
           LrgMotorVehicleComponent *is,
           LrgCarGlass              *glass,
           const LrgCarReading      *now,
           gfloat                    dt)
{
	LrgWiper    *wiper;
	LrgWiperSpec spec;
	guint        i;

	if (glass != NULL)
	{
		g_clear_object (&self->stand_in);
		wiper = lrg_car_glass_get_wiper (glass);
	}
	else
	{
		LrgCarSwitches   by;
		LrgMotorControls controls;

		wiper = ensure_stand_in (self, is);
		if (wiper == NULL)
			return;
		lrg_motor_vehicle_component_get_switches (is, &by);
		lrg_motor_vehicle_get_controls (lrg_motor_vehicle_component_get_vehicle (is), &controls);
		lrg_wiper_step (wiper, NULL, controls.ignition ? by.wipers : 0, controls.ignition ? MAX (now->lit[LRG_CAR_LOAD_WIPERS], 0.65) : 0.0, (gdouble) dt, NULL);
	}
	if (wiper == NULL)
		return;
	lrg_wiper_get_spec (wiper, &spec);
	for (i = 0; i < LRG_WIPER_ARMS; i++)
	{
		self->turned[i][0] = self->turned[i][1];
		self->turned[i][1] = i < spec.n_arms ? lrg_wiper_get_angle (wiper, i) - spec.arms[i].park : 0.0;
	}
	self->step = dt;
	self->ahead = MAX (self->ahead - dt, 0.0f);
	put_arms (self, 1.0f);
}

/* ==========================================================================
 * Each step
 * ========================================================================== */

static LrgMotorVehicleComponent *
find_car (LrgCarGlassComponent  *self,
          LrgEntity3D          **out_entity)
{
	LrgEntity3D *car = NULL;

	if (_lrg_vehicle_part_find (LRG_COMPONENT (self), &car) == NULL || car == NULL)
		return NULL;
	*out_entity = car;
	return (LrgMotorVehicleComponent *) lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
}

static void
lrg_car_glass_component_fixed_update (LrgComponent *component,
                                      gfloat        dt)
{
	static const LrgCarPane   panes[] = { LRG_CAR_PANE_LAST, LRG_CAR_PANE_WINDSCREEN, LRG_CAR_PANE_REAR, LRG_CAR_PANE_LEFT, LRG_CAR_PANE_RIGHT };
	LrgCarGlassComponent     *self = LRG_CAR_GLASS_COMPONENT (component);
	LrgMotorVehicleComponent *is;
	LrgCarGlass              *glass;
	LrgCarReading             now;
	LrgEntity3D              *car = NULL;
	gdouble                   speed, goes;

	if (!(dt > 0.0f))
		return;
	if (self->place == LRG_GLASS_PLACE_OWN)
	{
		step_own (self, (gdouble) dt);
		return;
	}
	is = find_car (self, &car);
	if (is == NULL)
	{
		take_pane (self, NULL, FALSE);
		self->sprays = FALSE;
		return;
	}
	glass = (LrgCarGlass *) lrg_motor_vehicle_component_get_system (is, "glass");
	take_pane (self, glass != NULL ? lrg_car_glass_get_pane (glass, panes[self->place]) : NULL, FALSE);
	(void) lrg_motor_vehicle_component_read_car (is, &now);
	if (self->wipers != NULL && *self->wipers != '\0')
	{
		find_arms (self, car);
		step_arms (self, is, glass, &now, dt);
		self->sprays = now.lit[LRG_CAR_LOAD_WASHER] > 0.0 && (glass == NULL || lrg_car_glass_get_washer (glass) > 0.0);
	}
	/* how fast drops run: down by their weight, back and up by the wind of driving; the
	 * numbers are a guess after films of side windows */
	speed = fabs (now.motor.speed);
	goes = 0.05 + 0.0006 * speed * speed;
	if (self->place == LRG_GLASS_PLACE_WINDSCREEN)
		goes = fabs (0.05 - 0.05 * speed * speed / 144.0);
	self->flowed += (gfloat) (MIN (goes, 1.5) * (gdouble) dt);
}

static void
lrg_car_glass_component_late_update (LrgComponent *component,
                                     gfloat        delta)
{
	LrgCarGlassComponent *self = LRG_CAR_GLASS_COMPONENT (component);

	if (!self->looked || !(self->step > 0.0f))
		return;
	/* the picture is one step behind, between the last two */
	self->ahead = CLAMP (self->ahead + delta, 0.0f, self->step);
	put_arms (self, self->ahead / self->step);
}

/* ==========================================================================
 * On the graphics chip
 * ========================================================================== */

/* What it had in a window that was closed went with that. */
static void
forget (LrgCarGlassComponent *self)
{
	if (self->shader != NULL)
		((Shader *) grl_shader_get_handle (self->shader))->id = 0;
	g_clear_object (&self->shader);
	self->vao = self->vbo = self->texture = 0;
	memset (&self->scene, 0, sizeof self->scene);
}

static void
release (LrgCarGlassComponent *self)
{
	if (self->tried && self->context == _lrg_gpu_window_context ())
	{
		g_clear_object (&self->shader);
		if (self->vao != 0)
			rlUnloadVertexArray (self->vao);
		if (self->vbo != 0)
			rlUnloadVertexBuffer (self->vbo);
		if (self->texture != 0)
			rlUnloadTexture (self->texture);
		_lrg_scene_copy_free (&self->scene);
		self->vao = self->vbo = self->texture = 0;
	}
	else
		forget (self);
	self->tried = self->ok = FALSE;
	self->n_corners = 0;
	self->wide = self->high = self->drawn = 0;
	self->fitted = NULL;
	g_clear_pointer (&self->cells, g_free);
}

static gboolean
ensure_shader (LrgCarGlassComponent *self)
{
	const gconstpointer now = _lrg_gpu_window_context ();
	g_autofree gchar   *fs = NULL;

	if (now == NULL)
		return FALSE;
	if (self->tried && self->context != now)
		release (self);
	if (self->tried)
		return self->ok;
	self->tried = TRUE;
	self->context = now;
	fs = g_strconcat (LRG_GLSL_HEADER, lrg_light_set_get_glsl_library (), glass_fs, NULL);
	self->shader = grl_shader_new_from_memory (glass_vs, fs, NULL);
	if (self->shader != NULL && ((Shader *) grl_shader_get_handle (self->shader))->id == rlGetShaderIdDefault ())
		g_clear_object (&self->shader);
	self->ok = self->shader != NULL;
	if (!self->ok)
		g_warning ("car-glass3d: its shader did not compile");
	return self->ok;
}

static gboolean
lrg_car_glass_component_prewarm (LrgPrewarmable *prewarmable)
{
	return ensure_shader (LRG_CAR_GLASS_COMPONENT (prewarmable));
}

static void
lrg_car_glass_component_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = lrg_car_glass_component_prewarm;
}

/* The mesh, each corner with its place on the pane. */
static gboolean
ensure_mesh (LrgCarGlassComponent *self)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autofree gfloat     *all = NULL;
	const PaneFrame       *f = &self->frame;
	const gfloat          *at, *normals;
	const guint32         *index;
	gsize                  n_floats = 0, n_normals = 0, n = 0, i;
	guint                  k;

	if (self->n_corners == 0)
		self->fitted = NULL;
	if (!ensure_frame (self, &mesh))
		return FALSE;
	if (mesh == NULL)
		return self->n_corners > 0;
	at = lrg_mesh_data_get_positions (mesh, &n_floats);
	normals = lrg_mesh_data_get_normals (mesh, &n_normals);
	index = lrg_mesh_data_get_indices (mesh, &n);
	n -= n % 3;
	if (n == 0 || n > 3000000)
		return FALSE;
	all = g_new (gfloat, n * 9);
	for (i = 0; i < n; i++)
	{
		const guint32 *tri = index + i - i % 3;
		const gfloat  *p = at + index[i] * 3u;
		gfloat        *to = all + i * 9;
		gfloat         from[3], way;

		for (k = 0; k < 3; k++)
		{
			to[k] = p[k];
			from[k] = p[k] - f->middle[k];
		}
		if (normals != NULL && n_normals == n_floats)
			memcpy (to + 3, normals + index[i] * 3u, 3 * sizeof *to);
		else
		{
			const gfloat *a = at + tri[0] * 3u, *b = at + tri[1] * 3u, *c = at + tri[2] * 3u;
			const gfloat  u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, w[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };

			cross (u, w, to + 3);
			(void) make_unit (to + 3);
		}
		to[6] = dot (from, f->right);
		to[7] = dot (from, f->up);
		way = dot (to + 3, f->out);
		to[8] = way > FACE ? 1.0f : way < -FACE ? -1.0f : 0.0f;
	}
	if (self->vao != 0)
		rlUnloadVertexArray (self->vao);
	if (self->vbo != 0)
		rlUnloadVertexBuffer (self->vbo);
	self->vao = rlLoadVertexArray ();
	rlEnableVertexArray (self->vao);
	self->vbo = rlLoadVertexBuffer (all, (gint) (n * 9 * sizeof *all), FALSE);
	for (k = 0; k < 3; k++)
	{
		rlSetVertexAttribute (k, 3, RL_FLOAT, FALSE, 9 * sizeof *all, (gint) (k * 3 * sizeof *all));
		rlEnableVertexAttribute (k);
	}
	rlDisableVertexBuffer ();
	rlDisableVertexArray ();
	self->n_corners = (gint) n;
	return TRUE;
}

static void
send_cells (LrgCarGlassComponent *self)
{
	const guint  revision = lrg_glass_pane_get_revision (self->pane);
	LrgGlassSpec spec;
	guint        n, i;

	if (self->drawn == revision && self->texture != 0)
		return;
	lrg_glass_pane_get_spec (self->pane, &spec);
	n = spec.columns * spec.rows * 4;
	if (self->texture == 0 || self->wide != spec.columns || self->high != spec.rows)
	{
		g_free (self->cells);
		self->cells = g_new0 (guint8, n * 2);
		if (self->texture != 0)
			rlUnloadTexture (self->texture);
		self->wide = spec.columns;
		self->high = spec.rows;
		self->texture = rlLoadTexture (self->cells, (gint) spec.columns, (gint) spec.rows * 2, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
		rlTextureParameters (self->texture, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
		rlTextureParameters (self->texture, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
		rlTextureParameters (self->texture, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
		rlTextureParameters (self->texture, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	}
	_lrg_glass_pane_fill_picture (self->pane, self->cells, self->cells + n);
	rlUpdateTexture (self->texture, 0, 0, (gint) spec.columns, (gint) spec.rows * 2, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, self->cells);
	/* water and ice bend what is behind them, and only they need a picture of that */
	self->wet = FALSE;
	for (i = 0; i < n && !self->wet; i += 4)
		self->wet = self->cells[i + 2] > 2 || self->cells[n + i] > 2;
	self->drawn = revision;
}

static void
set_floats (guint         program,
            const gchar  *name,
            const gfloat *v,
            gint          kind)
{
	const gint at = rlGetLocationUniform (program, name);

	if (at >= 0)
		rlSetUniform (at, v, kind, 1);
}

static void
set_texture (guint        program,
             const gchar *name,
             guint        texture,
             gint         unit)
{
	const gint at = rlGetLocationUniform (program, name);

	rlActiveTextureSlot (unit);
	rlEnableTexture (texture);
	if (at >= 0)
		rlSetUniform (at, &unit, RL_SHADER_UNIFORM_INT, 1);
	rlActiveTextureSlot (0);
}

/* Two jets of the washer, as thin bands that look at the eye. */
static void
draw_jets (LrgCarGlassComponent *self,
           const gfloat         *world,
           const Matrix         *view,
           LrgLightSet          *lights)
{
	const PaneFrame *f = &self->frame;
	const gfloat     eye[3] = { -(view->m0 * view->m12 + view->m1 * view->m13 + view->m2 * view->m14),
		                        -(view->m4 * view->m12 + view->m5 * view->m13 + view->m6 * view->m14),
		                        -(view->m8 * view->m12 + view->m9 * view->m13 + view->m10 * view->m14) };
	gfloat           sun[3], tint[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
	guint            j, i, k;

	if (lrg_light_set_get_directional (lights, sun, tint))
		for (k = 0; k < 3; k++)
			tint[k] = CLAMP (0.35f + 0.5f * tint[k], 0.0f, 1.0f);
	rlSetBlendMode (RL_BLEND_ALPHA);
	rlDisableBackfaceCulling ();
	rlDisableDepthMask ();
	rlBegin (RL_TRIANGLES);
	for (j = 0; j < JETS; j++)
	{
		const gfloat x = (j == 0 ? -0.225f : 0.225f) * f->width;
		gfloat       was[3][3], thick = 0.0f;

		for (i = 0; i <= JET_PARTS; i++)
		{
			const gfloat s = (gfloat) i / JET_PARTS;
			const gfloat up = -NOZZLE + s * (0.6f * f->height + NOZZLE), off = 0.02f + 0.16f * f->height * 4.0f * s * (1.0f - s) * (1.0f - 0.35f * s);
			const gfloat wide = 0.0018f + 0.016f * s * s, now = 0.6f * (1.0f - s) * (1.0f - s) + 0.18f * (1.0f - s);
			gfloat       at[3], here[3], way[3], look[3], aside[3], is[3][3];

			for (k = 0; k < 3; k++)
				at[k] = f->middle[k] + x * f->right[k] + up * f->up[k] + off * (1.0f - s * s * s) * f->out[k];
			lrg_math3d_transform_point (world, at, here);
			lrg_math3d_transform_direction (world, f->up, way);
			for (k = 0; k < 3; k++)
				look[k] = eye[k] - here[k];
			cross (way, look, aside);
			(void) make_unit (aside);
			for (k = 0; k < 3; k++)
			{
				is[0][k] = here[k] - wide * aside[k];
				is[1][k] = here[k];
				is[2][k] = here[k] + wide * aside[k];
			}
			/* full in its middle, nothing at both edges and where it has spread */
			for (k = 0; i > 0 && k < 2; k++)
			{
				const gfloat a = k == 0 ? 0.0f : 1.0f, b = 1.0f - a;

				rlColor4f (tint[0], tint[1], tint[2], a * thick);
				rlVertex3f (was[k][0], was[k][1], was[k][2]);
				rlColor4f (tint[0], tint[1], tint[2], b * thick);
				rlVertex3f (was[k + 1][0], was[k + 1][1], was[k + 1][2]);
				rlColor4f (tint[0], tint[1], tint[2], b * now);
				rlVertex3f (is[k + 1][0], is[k + 1][1], is[k + 1][2]);
				rlColor4f (tint[0], tint[1], tint[2], a * thick);
				rlVertex3f (was[k][0], was[k][1], was[k][2]);
				rlColor4f (tint[0], tint[1], tint[2], b * now);
				rlVertex3f (is[k + 1][0], is[k + 1][1], is[k + 1][2]);
				rlColor4f (tint[0], tint[1], tint[2], a * now);
				rlVertex3f (is[k][0], is[k][1], is[k][2]);
			}
			memcpy (was, is, sizeof was);
			thick = now;
		}
	}
	rlEnd ();
	rlDrawRenderBatchActive ();
	rlEnableDepthMask ();
	rlEnableBackfaceCulling ();
}

static void
draw_pane (LrgCarGlassComponent *self,
           const gfloat         *world,
           const Matrix         *view,
           LrgLightSet          *lights)
{
	const PaneFrame *f = &self->frame;
	const Matrix     projection = rlGetMatrixProjection ();
	const gint       w = rlGetFramebufferWidth (), h = rlGetFramebufferHeight ();
	const guint      source = rlGetActiveFramebuffer ();
	const guint      id = ((Shader *) grl_shader_get_handle (self->shader))->id;
	LrgGlassSpec     spec;
	Matrix           model;
	gfloat           axes[3][3], eye[3], to_eye[3], origin[3], grid[4], pane[4], flow[4], side;
	gdouble          o[3];
	gboolean         see;
	gint             unit;
	guint            k;

	see = self->wet && w > 0 && h > 0 && _lrg_scene_copy_take (&self->scene, source, w, h);
	if (self->wet && w > 0 && h > 0)
	{
		rlEnableFramebuffer (source);
		rlBindFramebuffer (RL_DRAW_FRAMEBUFFER, source);
	}
	lrg_glass_pane_get_spec (self->pane, &spec);
	memset (&model, 0, sizeof model);
	model.m0 = world[0];
	model.m1 = world[1];
	model.m2 = world[2];
	model.m4 = world[4];
	model.m5 = world[5];
	model.m6 = world[6];
	model.m8 = world[8];
	model.m9 = world[9];
	model.m10 = world[10];
	model.m12 = world[12];
	model.m13 = world[13];
	model.m14 = world[14];
	model.m15 = 1.0f;
	lrg_math3d_transform_direction (world, f->right, axes[0]);
	lrg_math3d_transform_direction (world, f->up, axes[1]);
	lrg_math3d_transform_direction (world, f->out, axes[2]);
	for (k = 0; k < 3; k++)
		(void) make_unit (axes[k]);
	eye[0] = -(view->m0 * view->m12 + view->m1 * view->m13 + view->m2 * view->m14);
	eye[1] = -(view->m4 * view->m12 + view->m5 * view->m13 + view->m6 * view->m14);
	eye[2] = -(view->m8 * view->m12 + view->m9 * view->m13 + view->m10 * view->m14);
	to_eye[0] = view->m2;
	to_eye[1] = view->m6;
	to_eye[2] = view->m10;
	lrg_light_set_get_origin (lights, &o[0], &o[1], &o[2]);
	for (k = 0; k < 3; k++)
		origin[k] = (gfloat) o[k];
	grid[0] = (gfloat) spec.columns;
	grid[1] = (gfloat) spec.rows;
	grid[2] = f->width;
	grid[3] = f->height;
	pane[0] = f->top;
	pane[1] = see ? 1.0f : 0.0f;
	pane[2] = 0.9f;
	/* no two panes have the same drops */
	pane[3] = (gfloat) ((guint) self->place * 13u);
	/* down, and on the sides of a car backward as well */
	side = self->place == LRG_GLASS_PLACE_LEFT ? -1.0f : self->place == LRG_GLASS_PLACE_RIGHT ? 1.0f : 0.0f;
	flow[0] = -0.35f * side;
	flow[1] = -1.0f;
	side = sqrtf (flow[0] * flow[0] + 1.0f);
	flow[0] /= side;
	flow[1] /= side;
	flow[2] = self->flowed;
	flow[3] = f->sheet ? 1.0f : 0.0f;

	lrg_light_set_bind_shader (lights, self->shader);
	unit = lrg_light_set_get_next_unit_private (lights);
	rlSetBlendMode (RL_BLEND_ALPHA_PREMULTIPLY);
	rlEnableShader (id);
	rlSetUniformMatrix (rlGetLocationUniform (id, "model"), model);
	rlSetUniformMatrix (rlGetLocationUniform (id, "view"), *view);
	rlSetUniformMatrix (rlGetLocationUniform (id, "projection"), projection);
	set_floats (id, "eye", eye, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "toEye", to_eye, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "lightOrigin", origin, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "axisX", axes[0], RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "axisY", axes[1], RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "axisN", axes[2], RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "grid", grid, RL_SHADER_UNIFORM_VEC4);
	set_floats (id, "pane", pane, RL_SHADER_UNIFORM_VEC4);
	set_floats (id, "flow", flow, RL_SHADER_UNIFORM_VEC4);
	set_texture (id, "paneTex", self->texture, unit);
	set_texture (id, "sceneTex", see ? self->scene.color : self->texture, unit + 1);
	rlEnableDepthTest ();
	rlDisableDepthMask ();
	if (f->sheet)
		rlDisableBackfaceCulling ();
	else
		rlEnableBackfaceCulling ();
	rlEnableVertexArray (self->vao);
	rlDrawVertexArray (0, self->n_corners);
	rlDisableVertexArray ();
	for (k = 0; k < 2; k++)
	{
		rlActiveTextureSlot (unit + (gint) k);
		rlDisableTexture ();
	}
	rlActiveTextureSlot (0);
	rlDisableShader ();
	rlEnableBackfaceCulling ();
	rlEnableDepthMask ();
	rlSetBlendMode (RL_BLEND_ALPHA);
}

static void
draw_item (const LrgRenderItem *item,
           LrgRenderCategory    category,
           gpointer             pass_data)
{
	LrgCarGlassComponent *self = item->user_data;
	LrgWorld3DRenderer   *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet          *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;
	Matrix                view;

	if (lights == NULL || category != LRG_RENDER_CATEGORY_TRANSPARENT || lrg_world3d_renderer_is_depth_pass (renderer) || !ensure_shader (self))
		return;
	rlDrawRenderBatchActive ();
	if (!ensure_mesh (self))
		return;
	view = rlGetMatrixModelview ();
	if (self->pane != NULL)
	{
		send_cells (self);
		draw_pane (self, item->world_matrix, &view, lights);
	}
	if (self->sprays)
		draw_jets (self, item->world_matrix, &view, lights);
}

static void
lrg_car_glass_component_collect_render (LrgComponent  *component,
                                        LrgRenderList *list)
{
	LrgCarGlassComponent *self = LRG_CAR_GLASS_COMPONENT (component);
	LrgEntity3D          *entity = lrg_component_get_entity (component);
	LrgRenderItem         item;
	gfloat                eye[3], way[3];

	if (entity == NULL || (self->pane == NULL && !self->sprays) || !ensure_frame (self, NULL))
		return;
	lrg_render_item_init_for_entity (&item, entity, component);
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = LRG_RENDER_ITEM_FLAG_TRANSPARENT;
	lrg_render_item_set_local_bounds (&item, &self->frame.box);
	if (!lrg_render_list_accepts (list, &item))
		return;
	/* right after the glass that it is on: a little nearer */
	lrg_render_list_get_eye (list, eye);
	way[0] = eye[0] - 0.5f * (item.bounds.min.x + item.bounds.max.x);
	way[1] = eye[1] - 0.5f * (item.bounds.min.y + item.bounds.max.y);
	way[2] = eye[2] - 0.5f * (item.bounds.min.z + item.bounds.max.z);
	if (make_unit (way))
	{
		item.bounds.min.x += 0.004f * way[0];
		item.bounds.max.x += 0.004f * way[0];
		item.bounds.min.y += 0.004f * way[1];
		item.bounds.max.y += 0.004f * way[1];
		item.bounds.min.z += 0.004f * way[2];
		item.bounds.max.z += 0.004f * way[2];
	}
	item.draw_func = draw_item;
	item.user_data = g_object_ref (self);
	item.user_data_destroy = g_object_unref;
	lrg_render_list_add (list, &item);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_car_glass_component_world_exited (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgCarGlassComponent *self = LRG_CAR_GLASS_COMPONENT (component);

	(void) world;
	take_pane (self, NULL, FALSE);
	drop_arms (self);
	g_clear_object (&self->stand_in);
	memset (self->turned, 0, sizeof self->turned);
	self->sprays = FALSE;
	self->step = self->ahead = 0.0f;
}

static void
lrg_car_glass_component_finalize (GObject *object)
{
	LrgCarGlassComponent *self = LRG_CAR_GLASS_COMPONENT (object);
	guint                 i;

	release (self);
	for (i = 0; i < LRG_WIPER_ARMS; i++)
		g_clear_weak_pointer (&self->arms[i]);
	g_clear_object (&self->pane);
	g_clear_object (&self->stand_in);
	g_free (self->wipers);
	G_OBJECT_CLASS (lrg_car_glass_component_parent_class)->finalize (object);
}

static void
lrg_car_glass_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgCarGlassComponent *self = LRG_CAR_GLASS_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_PANE:
		g_value_set_enum (value, (gint) self->place);
		break;
	case PROP_WIPERS:
		g_value_set_string (value, self->wipers);
		break;
	case PROP_INSIDE_TEMPERATURE:
		g_value_set_float (value, self->inside_temperature);
		break;
	case PROP_INSIDE_HUMIDITY:
		g_value_set_float (value, self->inside_humidity);
		break;
	case PROP_WIRE_WATTS:
		g_value_set_float (value, self->wire_watts);
		break;
	case PROP_FLIP:
		g_value_set_boolean (value, self->flip);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_car_glass_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgCarGlassComponent *self = LRG_CAR_GLASS_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_PANE:
		if (self->place == (LrgGlassPlace) g_value_get_enum (value))
			break;
		self->place = (LrgGlassPlace) g_value_get_enum (value);
		/* which way is out may be another one */
		self->fitted = NULL;
		take_pane (self, NULL, FALSE);
		break;
	case PROP_WIPERS:
		drop_arms (self);
		g_free (self->wipers);
		self->wipers = g_value_dup_string (value);
		break;
	case PROP_INSIDE_TEMPERATURE:
		self->inside_temperature = g_value_get_float (value);
		break;
	case PROP_INSIDE_HUMIDITY:
		self->inside_humidity = g_value_get_float (value);
		break;
	case PROP_WIRE_WATTS:
		self->wire_watts = g_value_get_float (value);
		break;
	case PROP_FLIP:
		self->flip = g_value_get_boolean (value);
		self->fitted = NULL;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_car_glass_component_class_init (LrgCarGlassComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_car_glass_component_finalize;
	object_class->get_property = lrg_car_glass_component_get_property;
	object_class->set_property = lrg_car_glass_component_set_property;
	component_class->fixed_update = lrg_car_glass_component_fixed_update;
	component_class->late_update = lrg_car_glass_component_late_update;
	component_class->collect_render = lrg_car_glass_component_collect_render;
	component_class->world_exited = lrg_car_glass_component_world_exited;

	/**
	 * LrgCarGlassComponent:pane:
	 *
	 * Which pane of the vehicle this is, or one of its own.
	 *
	 * Since: 0.48
	 */
	properties[PROP_PANE] = g_param_spec_enum ("pane", NULL, "Which pane of the vehicle it is, or its own", LRG_TYPE_GLASS_PLACE, LRG_GLASS_PLACE_OWN, rw);
	/**
	 * LrgCarGlassComponent:wipers:
	 *
	 * The entities of the vehicle that are its wiper arms, with spaces between them, in the
	 * order that its file has them. The +Y of an arm goes out of the glass, and as it is
	 * placed it is parked.
	 *
	 * Since: 0.48
	 */
	properties[PROP_WIPERS] = g_param_spec_string ("wipers", NULL, "The entities that are its wiper arms, with spaces between them", NULL, rw);
	/**
	 * LrgCarGlassComponent:inside-temperature:
	 *
	 * °C of the room behind a pane of its own.
	 *
	 * Since: 0.48
	 */
	properties[PROP_INSIDE_TEMPERATURE] = g_param_spec_float ("inside-temperature", NULL, "Degrees Celsius of the room behind a pane of its own", -50.0f, 100.0f, 20.0f, rw);
	/**
	 * LrgCarGlassComponent:inside-humidity:
	 *
	 * How humid the room behind a pane of its own is, 0 to 1.
	 *
	 * Since: 0.48
	 */
	properties[PROP_INSIDE_HUMIDITY] = g_param_spec_float ("inside-humidity", NULL, "Humidity of the room behind a pane of its own", 0.0f, 1.0f, 0.5f, rw);
	/**
	 * LrgCarGlassComponent:wire-watts:
	 *
	 * W of the wires in a pane of its own. Say it before the first step: then it has some.
	 *
	 * Since: 0.48
	 */
	properties[PROP_WIRE_WATTS] = g_param_spec_float ("wire-watts", NULL, "Watts of the wires in a pane of its own", 0.0f, 100000.0f, 0.0f, rw);
	/**
	 * LrgCarGlassComponent:flip:
	 *
	 * Outside is the other side. On a vehicle that is away from the middle of its cabin,
	 * elsewhere where the +Z of the entity looks, or its +X when that is along the glass.
	 *
	 * Since: 0.48
	 */
	properties[PROP_FLIP] = g_param_spec_boolean ("flip", NULL, "Outside is the other side of it", FALSE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_car_glass_component_init (LrgCarGlassComponent *self)
{
	self->inside_temperature = 20.0f;
	self->inside_humidity = 0.5f;
	lrg_conditions_init (&self->air);
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgCarGlassComponent *
lrg_car_glass_component_new (void)
{
	return g_object_new (LRG_TYPE_CAR_GLASS_COMPONENT, NULL);
}

LrgGlassPane *
lrg_car_glass_component_get_pane (LrgCarGlassComponent *self)
{
	g_return_val_if_fail (LRG_IS_CAR_GLASS_COMPONENT (self), NULL);

	return self->pane;
}

gdouble
lrg_car_glass_component_get_wiper_angle (LrgCarGlassComponent *self,
                                         guint                 arm)
{
	g_return_val_if_fail (LRG_IS_CAR_GLASS_COMPONENT (self), 0.0);

	return arm < LRG_WIPER_ARMS ? self->turned[arm][1] : 0.0;
}
