/* lrg-camera-rigs.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The camera rigs.  They differ only in their settings and in apply(), so
 * the settings are tables and the #GObject plumbing is shared.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-camera-rigs.h"
#include "lrg-camera-rig-private.h"
#include "../core/lrg-math3d.h"
#include "../shading/lrg-noise.h"
#include "../world3d/lrg-entity3d.h"

#define DEG ((gfloat) G_PI / 180.0f)

/* ==========================================================================
 * Shared plumbing: settings from tables
 * ========================================================================== */

typedef enum
{
	KIND_FLOAT,
	KIND_BOOL,
	KIND_UINT,
	KIND_STRING
} SettingKind;

typedef struct
{
	const gchar *name;
	const gchar *blurb;
	SettingKind  kind;
	gfloat       min;
	gfloat       max;
	gfloat       def;
} SettingDef;

typedef union
{
	gfloat    f;
	gboolean  b;
	guint     u;
	gchar    *s;
} Setting;

static void
settings_install (GObjectClass     *klass,
                  const SettingDef *defs,
                  guint             n)
{
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;
	guint             i;

	for (i = 0; i < n; i++)
	{
		const SettingDef *d = &defs[i];
		GParamSpec       *spec;

		switch (d->kind)
		{
		case KIND_BOOL:
			spec = g_param_spec_boolean (d->name, NULL, d->blurb, d->def != 0.0f, rw);
			break;
		case KIND_UINT:
			spec = g_param_spec_uint (d->name, NULL, d->blurb, 0, G_MAXUINT, (guint) d->def, rw);
			break;
		case KIND_STRING:
			spec = g_param_spec_string (d->name, NULL, d->blurb, NULL, rw);
			break;
		case KIND_FLOAT:
		default:
			spec = g_param_spec_float (d->name, NULL, d->blurb, d->min, d->max, d->def, rw);
			break;
		}
		g_object_class_install_property (klass, i + 1, spec);
	}
}

static void
settings_init (Setting          *v,
               const SettingDef *defs,
               guint             n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		switch (defs[i].kind)
		{
		case KIND_BOOL:   v[i].b = (defs[i].def != 0.0f); break;
		case KIND_UINT:   v[i].u = (guint) defs[i].def; break;
		case KIND_STRING: v[i].s = NULL; break;
		case KIND_FLOAT:
		default:          v[i].f = defs[i].def; break;
		}
	}
}

static void
settings_clear (Setting          *v,
                const SettingDef *defs,
                guint             n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		if (defs[i].kind == KIND_STRING)
			g_clear_pointer (&v[i].s, g_free);
	}
}

static void
settings_get (GObject          *object,
              const Setting    *v,
              const SettingDef *defs,
              guint             n,
              guint             prop_id,
              GValue           *value,
              GParamSpec       *pspec)
{
	if (prop_id < 1 || prop_id > n)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	switch (defs[prop_id - 1].kind)
	{
	case KIND_BOOL:   g_value_set_boolean (value, v[prop_id - 1].b); break;
	case KIND_UINT:   g_value_set_uint (value, v[prop_id - 1].u); break;
	case KIND_STRING: g_value_set_string (value, v[prop_id - 1].s); break;
	case KIND_FLOAT:
	default:          g_value_set_float (value, v[prop_id - 1].f); break;
	}
}

static void
settings_set (GObject          *object,
              Setting          *v,
              const SettingDef *defs,
              guint             n,
              guint             prop_id,
              const GValue     *value,
              GParamSpec       *pspec)
{
	Setting *slot;

	if (prop_id < 1 || prop_id > n)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	slot = &v[prop_id - 1];
	switch (defs[prop_id - 1].kind)
	{
	case KIND_BOOL:
		if (slot->b == g_value_get_boolean (value))
			return;
		slot->b = g_value_get_boolean (value);
		break;
	case KIND_UINT:
		if (slot->u == g_value_get_uint (value))
			return;
		slot->u = g_value_get_uint (value);
		break;
	case KIND_STRING:
		if (g_strcmp0 (slot->s, g_value_get_string (value)) == 0)
			return;
		g_free (slot->s);
		slot->s = g_value_dup_string (value);
		break;
	case KIND_FLOAT:
	default:
		if (!isfinite (g_value_get_float (value)) || slot->f == g_value_get_float (value))
			return;
		slot->f = g_value_get_float (value);
		break;
	}
	g_object_notify_by_pspec (object, pspec);
}

/*
 * The #GObject side of a rig: its struct has a "Setting v[]", its table is
 * @defs.  class_init and init are the type's own work, done by
 * setup_class and setup.
 */
#define DEFINE_RIG(TypeName, type_name, defs, rig_stage) \
G_DEFINE_FINAL_TYPE (TypeName, type_name, LRG_TYPE_CAMERA_RIG) \
static void \
type_name##_get_property (GObject *object, guint id, GValue *value, GParamSpec *pspec) \
{ \
	settings_get (object, ((TypeName *) object)->v, defs, G_N_ELEMENTS (defs), id, value, pspec); \
} \
static void \
type_name##_set_property (GObject *object, guint id, const GValue *value, GParamSpec *pspec) \
{ \
	settings_set (object, ((TypeName *) object)->v, defs, G_N_ELEMENTS (defs), id, value, pspec); \
} \
static void \
type_name##_finalize (GObject *object) \
{ \
	type_name##_clear ((TypeName *) object); \
	settings_clear (((TypeName *) object)->v, defs, G_N_ELEMENTS (defs)); \
	G_OBJECT_CLASS (type_name##_parent_class)->finalize (object); \
} \
static void \
type_name##_class_init (TypeName##Class *klass) \
{ \
	GObjectClass *object_class = G_OBJECT_CLASS (klass); \
	object_class->get_property = type_name##_get_property; \
	object_class->set_property = type_name##_set_property; \
	object_class->finalize = type_name##_finalize; \
	LRG_CAMERA_RIG_CLASS (klass)->stage = rig_stage; \
	LRG_CAMERA_RIG_CLASS (klass)->apply = type_name##_apply; \
	LRG_CAMERA_RIG_CLASS (klass)->reset = type_name##_reset; \
	settings_install (object_class, defs, G_N_ELEMENTS (defs)); \
} \
static void \
type_name##_init (TypeName *self) \
{ \
	settings_init (self->v, defs, G_N_ELEMENTS (defs)); \
	type_name##_reset (LRG_CAMERA_RIG (self)); \
}

/* A level rotation: yaw, then pitch, then roll about the view axis. */
static void
level_rotation (gfloat  yaw,
                gfloat  pitch,
                gfloat  roll,
                gfloat *out)
{
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat z[3] = { 0.0f, 0.0f, 1.0f };
	gfloat       qx[4], qy[4], qz[4];

	lrg_math3d_quat_from_axis_angle (y, yaw, qy);
	lrg_math3d_quat_from_axis_angle (x, pitch, qx);
	lrg_math3d_quat_from_axis_angle (z, roll, qz);
	lrg_math3d_quat_multiply (qy, qx, out);
	lrg_math3d_quat_multiply (out, qz, out);
}

/* The way from angle @from to @to, the short way round. */
static gfloat
angle_between (gfloat from,
               gfloat to)
{
	return remainderf (to - from, 2.0f * (gfloat) G_PI);
}

/* How far @point is in front of the camera. */
static gfloat
depth_of (const LrgCameraRigPose *pose,
          const gfloat           *point)
{
	const gfloat ahead[3] = { 0.0f, 0.0f, -1.0f };
	gfloat       f[3];

	lrg_math3d_quat_rotate_vector (pose->rotation, ahead, f);
	return (point[0] - pose->position[0]) * f[0] +
	       (point[1] - pose->position[1]) * f[1] +
	       (point[2] - pose->position[2]) * f[2];
}

/* ==========================================================================
 * Dolly
 * ========================================================================== */

enum { DOLLY_PATH, DOLLY_PROGRESS, DOLLY_SPEED, DOLLY_CLOSED, DOLLY_FOLLOW, DOLLY_HEIGHT, DOLLY_N };

static const SettingDef dolly_defs[DOLLY_N] = {
	{ "path", "GUID or name of the entity whose children are the track", KIND_STRING, 0.0f, 0.0f, 0.0f },
	{ "progress", "Place on the track, 0 to 1", KIND_FLOAT, 0.0f, 1.0f, 0.0f },
	{ "speed", "Even drive in units per second", KIND_FLOAT, -G_MAXFLOAT, G_MAXFLOAT, 0.0f },
	{ "closed", "Whether the track is a loop", KIND_BOOL, 0.0f, 0.0f, 0.0f },
	{ "follow", "Whether to look along the track", KIND_BOOL, 0.0f, 0.0f, 0.0f },
	{ "height", "Height above the track", KIND_FLOAT, -G_MAXFLOAT, G_MAXFLOAT, 0.0f }
};

struct _LrgDollyRig
{
	LrgCameraRig   parent_instance;
	Setting        v[DOLLY_N];

	LrgCameraPath *track;       /* set in code */
	LrgCameraPath *read;        /* read from the path entity */
	GArray        *points;      /* what @read was made from */
	gdouble        driven;      /* distance the speed has covered */
	gfloat         distance;    /* where the cart is, unwrapped */
	gboolean       settled;
};

static void
lrg_dolly_rig_clear (LrgDollyRig *self)
{
	g_clear_object (&self->track);
	g_clear_object (&self->read);
	g_clear_pointer (&self->points, g_array_unref);
}

static void
lrg_dolly_rig_reset (LrgCameraRig *rig)
{
	LrgDollyRig *self = (LrgDollyRig *) rig;

	self->driven = 0.0;
	self->settled = FALSE;
}

/* The track of the path entity, rebuilt when a point moved. */
static LrgCameraPath *
dolly_read_track (LrgDollyRig *self)
{
	LrgEntity3D          *entity = lrg_camera_rig_find_entity (LRG_CAMERA_RIG (self), self->v[DOLLY_PATH].s);
	g_autoptr(GPtrArray)  children = NULL;
	g_autoptr(GArray)     points = NULL;
	guint                 i;

	if (entity == NULL)
		return NULL;
	children = lrg_entity3d_get_children (entity);
	points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	for (i = 0; i < children->len; i++)
	{
		gfloat p[3];

		lrg_entity3d_get_world_position (g_ptr_array_index (children, i), p);
		g_array_append_vals (points, p, 3);
	}
	if (self->read == NULL)
		self->read = lrg_camera_path_new ();
	if (self->points == NULL || self->points->len != points->len ||
	    (points->len > 0 && memcmp (self->points->data, points->data, points->len * sizeof (gfloat)) != 0))
	{
		lrg_camera_path_set_points (self->read, (const gfloat *) (gpointer) points->data, points->len / 3);
		g_clear_pointer (&self->points, g_array_unref);
		self->points = g_steal_pointer (&points);
	}
	lrg_camera_path_set_closed (self->read, self->v[DOLLY_CLOSED].b);
	return self->read;
}

static void
lrg_dolly_rig_apply (LrgCameraRig     *rig,
                     LrgEntity3D      *entity,
                     LrgCameraRigPose *pose,
                     gfloat            delta)
{
	LrgDollyRig   *self = (LrgDollyRig *) rig;
	LrgCameraPath *track = (self->track != NULL) ? self->track : dolly_read_track (self);
	gfloat         goal, length, tangent[3];
	gdouble        start;

	(void) entity;
	if (track == NULL || lrg_camera_path_get_n_points (track) == 0)
		return;

	length = lrg_camera_path_get_length (track);
	self->driven += (gdouble) self->v[DOLLY_SPEED].f * (gdouble) delta;
	start = (gdouble) self->v[DOLLY_PROGRESS].f * (gdouble) length;
	/* An open track ends: do not wind up past it (two points make no loop) */
	if (!lrg_camera_path_get_closed (track) || lrg_camera_path_get_n_points (track) < 3)
		self->driven = CLAMP (self->driven, -start, (gdouble) length - start);
	goal = (gfloat) (start + self->driven);
	if (self->settled)
		self->distance += (goal - self->distance) * lrg_camera_rig_get_damping_factor (rig, delta);
	else
		self->distance = goal;
	self->settled = TRUE;

	lrg_camera_path_evaluate (track, self->distance, pose->position, tangent);
	pose->position[1] += self->v[DOLLY_HEIGHT].f;
	if (self->v[DOLLY_FOLLOW].b)
	{
		gfloat yaw, pitch;

		lrg_camera_rig_solve_aim (tangent, 0.0f, 0.0f, &yaw, &pitch);
		level_rotation (yaw, pitch, 0.0f, pose->rotation);
	}
}

DEFINE_RIG (LrgDollyRig, lrg_dolly_rig, dolly_defs, LRG_CAMERA_RIG_STAGE_BODY)

LrgDollyRig *
lrg_dolly_rig_new (const gchar *path)
{
	return (LrgDollyRig *) g_object_new (LRG_TYPE_DOLLY_RIG, "path", path, NULL);
}

void
lrg_dolly_rig_set_track (LrgDollyRig   *self,
                         LrgCameraPath *track)
{
	g_return_if_fail (LRG_IS_DOLLY_RIG (self));
	g_return_if_fail (track == NULL || LRG_IS_CAMERA_PATH (track));

	g_set_object (&self->track, track);
}

LrgCameraPath *
lrg_dolly_rig_get_track (LrgDollyRig *self)
{
	g_return_val_if_fail (LRG_IS_DOLLY_RIG (self), NULL);

	return (self->track != NULL) ? self->track : self->read;
}

/* ==========================================================================
 * Crane
 * ========================================================================== */

enum { CRANE_COLUMN, CRANE_LENGTH, CRANE_YAW, CRANE_PITCH, CRANE_AIM, CRANE_HEAD_YAW, CRANE_HEAD_PITCH, CRANE_N };

static const SettingDef crane_defs[CRANE_N] = {
	{ "column-height", "Height of the arm's pivot over the base", KIND_FLOAT, -G_MAXFLOAT, G_MAXFLOAT, 1.0f },
	{ "arm-length", "Length of the arm", KIND_FLOAT, 0.0f, G_MAXFLOAT, 4.0f },
	{ "arm-yaw", "Swing of the arm in degrees", KIND_FLOAT, -G_MAXFLOAT, G_MAXFLOAT, 0.0f },
	{ "arm-pitch", "Rise of the arm in degrees", KIND_FLOAT, -90.0f, 90.0f, 0.0f },
	{ "aim", "Whether the head turns the camera", KIND_BOOL, 0.0f, 0.0f, 1.0f },
	{ "head-yaw", "Pan of the head from the arm in degrees", KIND_FLOAT, -G_MAXFLOAT, G_MAXFLOAT, 0.0f },
	{ "head-pitch", "Tilt of the head in degrees", KIND_FLOAT, -90.0f, 90.0f, 0.0f }
};

struct _LrgCraneRig
{
	LrgCameraRig parent_instance;
	Setting      v[CRANE_N];

	gfloat       arm[3];       /* yaw, pitch, length after damping */
	gboolean     settled;
};

static void
lrg_crane_rig_clear (LrgCraneRig *self)
{
	(void) self;
}

static void
lrg_crane_rig_reset (LrgCameraRig *rig)
{
	((LrgCraneRig *) rig)->settled = FALSE;
}

static void
lrg_crane_rig_apply (LrgCameraRig     *rig,
                     LrgEntity3D      *entity,
                     LrgCameraRigPose *pose,
                     gfloat            delta)
{
	LrgCraneRig  *self = (LrgCraneRig *) rig;
	const gfloat  goal[3] = { self->v[CRANE_YAW].f * DEG, self->v[CRANE_PITCH].f * DEG, self->v[CRANE_LENGTH].f };
	const gfloat  turn = _lrg_camera_rig_get_anchor_yaw (rig);
	gfloat        base[3], c;
	guint         i;

	(void) entity;
	if (!lrg_camera_rig_get_target_position (rig, base))
		return;

	c = self->settled ? lrg_camera_rig_get_damping_factor (rig, delta) : 1.0f;
	for (i = 0; i < 3; i++)
		self->arm[i] = self->settled ? self->arm[i] + (goal[i] - self->arm[i]) * c : goal[i];
	self->settled = TRUE;

	pose->position[0] = base[0] - sinf (self->arm[0] + turn) * cosf (self->arm[1]) * self->arm[2];
	pose->position[1] = base[1] + self->v[CRANE_COLUMN].f + sinf (self->arm[1]) * self->arm[2];
	pose->position[2] = base[2] - cosf (self->arm[0] + turn) * cosf (self->arm[1]) * self->arm[2];
	if (self->v[CRANE_AIM].b)
		level_rotation (self->arm[0] + turn + self->v[CRANE_HEAD_YAW].f * DEG, self->v[CRANE_HEAD_PITCH].f * DEG,
		                0.0f, pose->rotation);
}

DEFINE_RIG (LrgCraneRig, lrg_crane_rig, crane_defs, LRG_CAMERA_RIG_STAGE_BODY)

LrgCraneRig *
lrg_crane_rig_new (void)
{
	return (LrgCraneRig *) g_object_new (LRG_TYPE_CRANE_RIG, NULL);
}

/* ==========================================================================
 * Orbit
 * ========================================================================== */

enum { ORBIT_YAW, ORBIT_PITCH, ORBIT_DISTANCE, ORBIT_SPEED, ORBIT_N };

static const SettingDef orbit_defs[ORBIT_N] = {
	{ "yaw", "Angle around the target in degrees, 0 from +Z", KIND_FLOAT, -G_MAXFLOAT, G_MAXFLOAT, 0.0f },
	{ "pitch", "Angle above the target in degrees", KIND_FLOAT, -89.9f, 89.9f, 15.0f },
	{ "distance", "Distance from the target", KIND_FLOAT, 0.0f, G_MAXFLOAT, 5.0f },
	{ "yaw-speed", "Even turn in degrees per second", KIND_FLOAT, -G_MAXFLOAT, G_MAXFLOAT, 0.0f }
};

struct _LrgOrbitRig
{
	LrgCameraRig parent_instance;
	Setting      v[ORBIT_N];

	gdouble      turned;       /* degrees the speed has added */
	gfloat       centre[3];    /* the target after damping */
	gboolean     settled;
};

static void
lrg_orbit_rig_clear (LrgOrbitRig *self)
{
	(void) self;
}

static void
lrg_orbit_rig_reset (LrgCameraRig *rig)
{
	LrgOrbitRig *self = (LrgOrbitRig *) rig;

	self->turned = 0.0;
	self->settled = FALSE;
}

static void
lrg_orbit_rig_apply (LrgCameraRig     *rig,
                     LrgEntity3D      *entity,
                     LrgCameraRigPose *pose,
                     gfloat            delta)
{
	LrgOrbitRig *self = (LrgOrbitRig *) rig;
	gfloat       target[3], c, yaw, pitch, dist;
	guint        i;

	(void) entity;
	if (!lrg_camera_rig_get_target_position (rig, target))
		return;

	c = lrg_camera_rig_get_damping_factor (rig, delta);
	for (i = 0; i < 3; i++)
		self->centre[i] = self->settled ? self->centre[i] + (target[i] - self->centre[i]) * c : target[i];
	self->settled = TRUE;
	self->turned = fmod (self->turned + (gdouble) self->v[ORBIT_SPEED].f * (gdouble) delta, 360.0);

	yaw = (gfloat) fmod ((gdouble) self->v[ORBIT_YAW].f + self->turned, 360.0) * DEG +
	      _lrg_camera_rig_get_anchor_yaw (rig);
	pitch = self->v[ORBIT_PITCH].f * DEG;
	dist = self->v[ORBIT_DISTANCE].f;
	pose->position[0] = self->centre[0] + sinf (yaw) * cosf (pitch) * dist;
	pose->position[1] = self->centre[1] + sinf (pitch) * dist;
	pose->position[2] = self->centre[2] + cosf (yaw) * cosf (pitch) * dist;
	level_rotation (yaw, -pitch, 0.0f, pose->rotation);
}

DEFINE_RIG (LrgOrbitRig, lrg_orbit_rig, orbit_defs, LRG_CAMERA_RIG_STAGE_BODY)

LrgOrbitRig *
lrg_orbit_rig_new (void)
{
	return (LrgOrbitRig *) g_object_new (LRG_TYPE_ORBIT_RIG, NULL);
}

/* ==========================================================================
 * Dolly zoom
 * ========================================================================== */

enum { ZOOM_FOCAL, ZOOM_DISTANCE, ZOOM_N };

static const SettingDef zoom_defs[ZOOM_N] = {
	{ "reference-focal-length", "Focal length at the reference distance, 0 for the first step's",
	  KIND_FLOAT, 0.0f, 5000.0f, 0.0f },
	{ "reference-distance", "Distance the size is taken at, 0 for the first step's",
	  KIND_FLOAT, 0.0f, G_MAXFLOAT, 0.0f }
};

struct _LrgDollyZoomRig
{
	LrgCameraRig parent_instance;
	Setting      v[ZOOM_N];

	gfloat       first_focal;
	gfloat       first_distance;
	gboolean     settled;
};

static void
lrg_dolly_zoom_rig_clear (LrgDollyZoomRig *self)
{
	(void) self;
}

static void
lrg_dolly_zoom_rig_reset (LrgCameraRig *rig)
{
	((LrgDollyZoomRig *) rig)->settled = FALSE;
}

/* The focal length that keeps the size at @distance, for a lens of @given. */
static gfloat
zoom_focal (LrgDollyZoomRig *self,
            gfloat           distance,
            gfloat           given)
{
	gfloat focal = self->v[ZOOM_FOCAL].f, reference = self->v[ZOOM_DISTANCE].f;

	if (!(focal > 0.0f))
		focal = self->settled ? self->first_focal : given;
	if (!(reference > 0.0f))
		reference = self->settled ? self->first_distance : distance;
	return CLAMP (focal * distance / reference, 1.0f, 5000.0f);
}

static void
lrg_dolly_zoom_rig_apply (LrgCameraRig     *rig,
                          LrgEntity3D      *entity,
                          LrgCameraRigPose *pose,
                          gfloat            delta)
{
	LrgDollyZoomRig *self = (LrgDollyZoomRig *) rig;
	gfloat           p[3], distance;

	(void) entity;
	(void) delta;
	if (!lrg_camera_rig_get_target_position (rig, p))
		return;
	distance = MAX (depth_of (pose, p), 0.01f);
	if (!self->settled)
	{
		self->first_focal = pose->focal_length;
		self->first_distance = distance;
		self->settled = TRUE;
	}
	pose->focal_length = zoom_focal (self, distance, pose->focal_length);
}

DEFINE_RIG (LrgDollyZoomRig, lrg_dolly_zoom_rig, zoom_defs, LRG_CAMERA_RIG_STAGE_LENS)

LrgDollyZoomRig *
lrg_dolly_zoom_rig_new (void)
{
	return (LrgDollyZoomRig *) g_object_new (LRG_TYPE_DOLLY_ZOOM_RIG, NULL);
}

/* ==========================================================================
 * Framing
 * ========================================================================== */

enum { FRAMING_X, FRAMING_Y, FRAMING_DEAD_X, FRAMING_DEAD_Y, FRAMING_ROLL, FRAMING_N };

static const SettingDef framing_defs[FRAMING_N] = {
	{ "screen-x", "Place of the target, -1 left to 1 right", KIND_FLOAT, -1.0f, 1.0f, 0.0f },
	{ "screen-y", "Place of the target, -1 bottom to 1 top", KIND_FLOAT, -1.0f, 1.0f, 0.0f },
	{ "dead-zone-x", "Half width in which the camera does not react", KIND_FLOAT, 0.0f, 1.0f, 0.0f },
	{ "dead-zone-y", "Half height in which the camera does not react", KIND_FLOAT, 0.0f, 1.0f, 0.0f },
	{ "roll", "Tilt of the horizon in degrees", KIND_FLOAT, -180.0f, 180.0f, 0.0f }
};

struct _LrgFramingRig
{
	LrgCameraRig parent_instance;
	Setting      v[FRAMING_N];

	gfloat       yaw;
	gfloat       pitch;
	gboolean     settled;
};

static void
lrg_framing_rig_clear (LrgFramingRig *self)
{
	(void) self;
}

static void
lrg_framing_rig_reset (LrgCameraRig *rig)
{
	((LrgFramingRig *) rig)->settled = FALSE;
}

/*
 * The focal length the picture will have.  Dolly zooms run after the aim,
 * because they need the depth it gives, and the aim needs the lens they
 * choose: go round until both agree.
 */
static gfloat
framing_focal (LrgFramingRig          *self,
               LrgEntity3D            *entity,
               const LrgCameraRigPose *pose,
               const gfloat           *dir,
               gfloat                  roll)
{
	g_autoptr(GPtrArray) zooms = lrg_entity3d_get_components_of_type (entity, LRG_TYPE_DOLLY_ZOOM_RIG);
	LrgCameraRigPose     aimed = *pose;
	guint                round, i;

	for (round = 0; zooms->len > 0 && round < 6; round++)
	{
		gfloat tan_y = pose->picture_height / (2.0f * aimed.focal_length);
		gfloat x = self->v[FRAMING_X].f * tan_y * pose->aspect, y = self->v[FRAMING_Y].f * tan_y;
		gfloat focal = pose->focal_length, yaw, pitch;

		lrg_camera_rig_solve_aim (dir, x * cosf (roll) - y * sinf (roll), x * sinf (roll) + y * cosf (roll),
		                          &yaw, &pitch);
		level_rotation (yaw, pitch, roll, aimed.rotation);
		for (i = 0; i < zooms->len; i++)
		{
			LrgCameraRig *zoom = g_ptr_array_index (zooms, i);
			gfloat        p[3], zoomed;

			if (!lrg_component_get_enabled (LRG_COMPONENT (zoom)) || !lrg_camera_rig_get_target_position (zoom, p))
				continue;
			zoomed = zoom_focal ((LrgDollyZoomRig *) zoom, MAX (depth_of (&aimed, p), 0.01f), focal);
			focal *= powf (zoomed / focal, lrg_camera_rig_get_weight (zoom));
		}
		aimed.focal_length = focal;
	}
	return aimed.focal_length;
}

static void
lrg_framing_rig_apply (LrgCameraRig     *rig,
                       LrgEntity3D      *entity,
                       LrgCameraRigPose *pose,
                       gfloat            delta)
{
	LrgFramingRig *self = (LrgFramingRig *) rig;
	gfloat         target[3], dir[3];
	gfloat         tan_x, tan_y;
	gfloat         roll = self->v[FRAMING_ROLL].f * DEG;
	gfloat         x = self->v[FRAMING_X].f, y = self->v[FRAMING_Y].f;
	gfloat         vx, vy, yaw, pitch;
	guint          i;

	if (!lrg_camera_rig_get_target_position (rig, target))
		return;
	for (i = 0; i < 3; i++)
		dir[i] = target[i] - pose->position[i];
	if (dir[0] == 0.0f && dir[1] == 0.0f && dir[2] == 0.0f)
		return;
	tan_y = pose->picture_height / (2.0f * framing_focal (self, entity, pose, dir, roll));
	tan_x = tan_y * pose->aspect;

	/* Where the target is in the picture now; inside the dead zone that
	 * place is good enough */
	if (self->settled)
	{
		gfloat q[4], inv[4], seen[3];

		level_rotation (self->yaw, self->pitch, roll, q);
		lrg_math3d_quat_invert (q, inv);
		lrg_math3d_quat_rotate_vector (inv, dir, seen);
		if (seen[2] < 0.0f)
		{
			x = CLAMP (seen[0] / -seen[2] / tan_x, x - self->v[FRAMING_DEAD_X].f, x + self->v[FRAMING_DEAD_X].f);
			y = CLAMP (seen[1] / -seen[2] / tan_y, y - self->v[FRAMING_DEAD_Y].f, y + self->v[FRAMING_DEAD_Y].f);
		}
	}

	/* The rolled picture's place, in the level picture */
	vx = x * tan_x * cosf (roll) - y * tan_y * sinf (roll);
	vy = x * tan_x * sinf (roll) + y * tan_y * cosf (roll);
	lrg_camera_rig_solve_aim (dir, vx, vy, &yaw, &pitch);
	if (self->settled)
	{
		gfloat c = lrg_camera_rig_get_damping_factor (rig, delta);

		self->yaw += angle_between (self->yaw, yaw) * c;
		self->pitch += angle_between (self->pitch, pitch) * c;
	}
	else
	{
		self->yaw = yaw;
		self->pitch = pitch;
	}
	self->settled = TRUE;
	level_rotation (self->yaw, self->pitch, roll, pose->rotation);
}

DEFINE_RIG (LrgFramingRig, lrg_framing_rig, framing_defs, LRG_CAMERA_RIG_STAGE_AIM)

LrgFramingRig *
lrg_framing_rig_new (void)
{
	return (LrgFramingRig *) g_object_new (LRG_TYPE_FRAMING_RIG, NULL);
}

/* ==========================================================================
 * Focus
 * ========================================================================== */

enum { FOCUS_TARGET_B, FOCUS_PULL, FOCUS_OFFSET, FOCUS_N };

static const SettingDef focus_defs[FOCUS_N] = {
	{ "target-b", "GUID or name of the entity to pull to", KIND_STRING, 0.0f, 0.0f, 0.0f },
	{ "pull", "Focus between the target (0) and target-b (1)", KIND_FLOAT, 0.0f, 1.0f, 0.0f },
	{ "offset", "Distance to focus behind the target", KIND_FLOAT, -G_MAXFLOAT, G_MAXFLOAT, 0.0f }
};

struct _LrgFocusRig
{
	LrgCameraRig parent_instance;
	Setting      v[FOCUS_N];

	gfloat       dioptres;     /* 1 / distance after damping */
	gboolean     settled;
};

static void
lrg_focus_rig_clear (LrgFocusRig *self)
{
	(void) self;
}

static void
lrg_focus_rig_reset (LrgCameraRig *rig)
{
	((LrgFocusRig *) rig)->settled = FALSE;
}

static void
lrg_focus_rig_apply (LrgCameraRig     *rig,
                     LrgEntity3D      *entity,
                     LrgCameraRigPose *pose,
                     gfloat            delta)
{
	LrgFocusRig *self = (LrgFocusRig *) rig;
	LrgEntity3D *other = lrg_camera_rig_find_entity (rig, self->v[FOCUS_TARGET_B].s);
	gfloat       p[3], pull = self->v[FOCUS_PULL].f;
	gfloat       goal;

	(void) entity;
	if (!lrg_camera_rig_get_target_position (rig, p))
		return;
	goal = 1.0f / MAX (depth_of (pose, p) + self->v[FOCUS_OFFSET].f, 0.01f);
	if (other != NULL && pull > 0.0f)
	{
		lrg_entity3d_get_world_position (other, p);
		goal += (1.0f / MAX (depth_of (pose, p) + self->v[FOCUS_OFFSET].f, 0.01f) - goal) * pull;
	}
	if (self->settled)
		self->dioptres += (goal - self->dioptres) * lrg_camera_rig_get_damping_factor (rig, delta);
	else
		self->dioptres = goal;
	self->settled = TRUE;
	pose->focus_distance = 1.0f / self->dioptres;
}

DEFINE_RIG (LrgFocusRig, lrg_focus_rig, focus_defs, LRG_CAMERA_RIG_STAGE_LENS)

LrgFocusRig *
lrg_focus_rig_new (void)
{
	return (LrgFocusRig *) g_object_new (LRG_TYPE_FOCUS_RIG, NULL);
}

/* ==========================================================================
 * Handheld
 * ========================================================================== */

enum { SHAKE_POSITION, SHAKE_ROTATION, SHAKE_FREQUENCY, SHAKE_ROUGHNESS, SHAKE_SEED, SHAKE_N };

static const SettingDef shake_defs[SHAKE_N] = {
	{ "position-amount", "Largest shift in units", KIND_FLOAT, 0.0f, G_MAXFLOAT, 0.02f },
	{ "rotation-amount", "Largest turn in degrees", KIND_FLOAT, 0.0f, 90.0f, 0.6f },
	{ "frequency", "Wobbles per second", KIND_FLOAT, 0.0f, 100.0f, 0.7f },
	{ "roughness", "Share of finer tremor", KIND_FLOAT, 0.0f, 1.0f, 0.4f },
	{ "seed", "Seed of the shake", KIND_UINT, 0.0f, 0.0f, 0.0f }
};

struct _LrgHandheldRig
{
	LrgCameraRig parent_instance;
	Setting      v[SHAKE_N];

	gdouble      phase;        /* wobbles so far */
};

static void
lrg_handheld_rig_clear (LrgHandheldRig *self)
{
	(void) self;
}

static void
lrg_handheld_rig_reset (LrgCameraRig *rig)
{
	((LrgHandheldRig *) rig)->phase = 0.0;
}

/* One channel of shake in -1 .. 1: three octaves of smooth noise. */
static gfloat
shake (LrgHandheldRig *self,
       guint           channel)
{
	gfloat  sum = 0.0f, amplitude = 1.0f, total = 0.0f;
	gdouble t = self->phase;
	guint   i;

	for (i = 0; i < 3; i++)
	{
		/* Rows of the noise far apart are unrelated curves */
		sum += amplitude * lrg_noise_simplex2 ((gfloat) t, 31.7f * (gfloat) (channel * 3 + i) + 0.35f,
		                                       self->v[SHAKE_SEED].u);
		total += amplitude;
		amplitude *= self->v[SHAKE_ROUGHNESS].f;
		t *= 2.3;
	}
	return sum / total;
}

static void
lrg_handheld_rig_apply (LrgCameraRig     *rig,
                        LrgEntity3D      *entity,
                        LrgCameraRigPose *pose,
                        gfloat            delta)
{
	LrgHandheldRig *self = (LrgHandheldRig *) rig;
	gfloat          shift[3], turn[4], a;
	guint           i;

	(void) entity;
	self->phase += (gdouble) self->v[SHAKE_FREQUENCY].f * (gdouble) delta;

	for (i = 0; i < 3; i++)
		shift[i] = shake (self, i) * self->v[SHAKE_POSITION].f;
	lrg_math3d_quat_rotate_vector (pose->rotation, shift, shift);
	for (i = 0; i < 3; i++)
		pose->position[i] += shift[i];

	a = self->v[SHAKE_ROTATION].f * DEG;
	level_rotation (shake (self, 3) * a, shake (self, 4) * a, shake (self, 5) * a * 0.5f, turn);
	lrg_math3d_quat_multiply (pose->rotation, turn, pose->rotation);
}

DEFINE_RIG (LrgHandheldRig, lrg_handheld_rig, shake_defs, LRG_CAMERA_RIG_STAGE_NOISE)

LrgHandheldRig *
lrg_handheld_rig_new (guint seed)
{
	return (LrgHandheldRig *) g_object_new (LRG_TYPE_HANDHELD_RIG, "seed", seed, NULL);
}
