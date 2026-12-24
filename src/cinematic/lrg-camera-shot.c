/* lrg-camera-shot.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCameraShot: reading cameras, blending them, and the lens arithmetic
 * the frame renderers share.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-camera-shot.h"
#include "lrg-physical-camera.h"
#include "../core/lrg-math3d.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-camera-component.h"

/* LrgPhotoDof's sensor */
#define DOF_SENSOR_MM (24.0f)

G_DEFINE_BOXED_TYPE (LrgCameraShot, lrg_camera_shot, lrg_camera_shot_copy, lrg_camera_shot_free)

LrgCameraShot *
lrg_camera_shot_copy (const LrgCameraShot *shot)
{
	g_return_val_if_fail (shot != NULL, NULL);

	return (LrgCameraShot *) g_memdup2 (shot, sizeof *shot);
}

void
lrg_camera_shot_free (LrgCameraShot *shot)
{
	g_free (shot);
}

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static gfloat
fov_to_tan (gfloat fovy)
{
	return tanf (CLAMP (fovy, 0.01f, 179.5f) * (gfloat) G_PI / 360.0f);
}

static gfloat
tan_to_fov (gfloat t)
{
	return 2.0f * atanf (t) * 180.0f / (gfloat) G_PI;
}

static void
cross3 (const gfloat *a,
        const gfloat *b,
        gfloat       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

static gfloat
normalize3 (gfloat *v)
{
	gfloat len = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

	if (len > 1e-12f)
	{
		v[0] /= len;
		v[1] /= len;
		v[2] /= len;
	}
	return len;
}

/* The view's right, up and forward unit vectors. */
static void
view_axes (const LrgWorld3DView *view,
           gfloat               *right,
           gfloat               *up,
           gfloat               *fwd)
{
	guint i;

	for (i = 0; i < 3; i++)
		fwd[i] = view->target[i] - view->position[i];
	if (normalize3 (fwd) <= 1e-12f)
	{
		fwd[0] = fwd[1] = 0.0f;
		fwd[2] = -1.0f;
	}
	cross3 (fwd, view->up, right);
	if (normalize3 (right) <= 1e-6f)
	{
		/* Looking along the up vector: any right will do */
		const gfloat other[3] = { fabsf (fwd[0]) < 0.9f ? 1.0f : 0.0f, 0.0f, fabsf (fwd[0]) < 0.9f ? 0.0f : 1.0f };

		cross3 (fwd, other, right);
		normalize3 (right);
	}
	cross3 (right, fwd, up);
}

/* Points the view along @rotation from @position. */
static void
view_set_pose (LrgWorld3DView *view,
               const gfloat   *position,
               const gfloat   *rotation,
               gfloat          distance)
{
	const gfloat fwd[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       f[3];
	guint        i;

	lrg_math3d_quat_rotate_vector (rotation, fwd, f);
	lrg_math3d_quat_rotate_vector (rotation, up, view->up);
	for (i = 0; i < 3; i++)
	{
		view->position[i] = position[i];
		view->target[i] = position[i] + f[i] * distance;
	}
}

/* Geometric blend of two positive numbers. */
static gfloat
blend_ratio (gfloat a,
             gfloat b,
             gfloat t)
{
	return a * powf (b / a, t);
}

static gfloat
mix (gfloat a,
     gfloat b,
     gfloat t)
{
	return a + (b - a) * t;
}

/* ==========================================================================
 * Reading cameras
 * ========================================================================== */

/* The focal length that goes with the view's fovy. */
static void
focal_from_view (LrgCameraShot *shot)
{
	shot->focal_length = shot->picture_height / (2.0f * fov_to_tan (shot->view.fovy));
}

void
lrg_camera_shot_init (LrgCameraShot *shot,
                      gint           width,
                      gint           height)
{
	g_return_if_fail (shot != NULL);

	memset (shot, 0, sizeof *shot);
	lrg_world3d_view_init (&shot->view, (gfloat) MAX (width, 1), (gfloat) MAX (height, 1));
	shot->picture_height = DOF_SENSOR_MM;
	shot->focus_distance = 10.0f;
	shot->squeeze = 1.0f;
	shot->meters_per_unit = 1.0f;
	focal_from_view (shot);
}

gboolean
lrg_camera_shot_init_from_entity (LrgCameraShot *shot,
                                  LrgEntity3D   *entity,
                                  gint           width,
                                  gint           height,
                                  gfloat         fps)
{
	LrgCameraComponent *camera;
	LrgPhysicalCamera  *lens;
	gfloat              position[3], rotation[4];

	g_return_val_if_fail (shot != NULL, FALSE);
	g_return_val_if_fail (LRG_IS_ENTITY3D (entity), FALSE);

	lrg_camera_shot_init (shot, width, height);
	lrg_entity3d_get_world_position (entity, position);
	lrg_entity3d_get_world_rotation (entity, rotation);
	view_set_pose (&shot->view, position, rotation, 1.0f);

	camera = (LrgCameraComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_CAMERA_COMPONENT);
	if (camera != NULL)
	{
		gfloat ortho = 10.0f;
		guint  mask = 0;

		g_object_get (camera, "ortho-size", &ortho, "cull-mask", &mask, NULL);
		shot->view.fovy = lrg_camera_component_get_fov (camera);
		shot->view.orthographic = lrg_camera_component_get_orthographic (camera);
		shot->view.ortho_height = ortho;
		shot->view.near_plane = lrg_camera_component_get_near (camera);
		shot->view.far_plane = lrg_camera_component_get_far (camera);
		shot->view.cull_mask = mask;
		focal_from_view (shot);
	}

	lens = lrg_physical_camera_from_entity (entity);
	if (lens != NULL)
	{
		gfloat aspect = shot->view.width / shot->view.height;

		shot->focal_length = lrg_physical_camera_get_focal_length (lens);
		shot->picture_height = lrg_physical_camera_get_picture_height (lens, aspect);
		shot->f_number = lrg_physical_camera_get_f_number (lens);
		shot->focus_distance = lrg_physical_camera_get_focus_distance (lens);
		shot->shutter_angle = lrg_physical_camera_get_shutter_angle (lens);
		shot->exposure = lrg_physical_camera_get_exposure (lens, fps);
		g_object_get (lens, "squeeze", &shot->squeeze, "meters-per-unit", &shot->meters_per_unit, NULL);
		shot->view.fovy = lrg_physical_camera_get_fov (lens, aspect);
	}
	return camera != NULL || lens != NULL;
}

void
lrg_camera_shot_init_from_camera (LrgCameraShot *shot,
                                  LrgCamera3D   *camera,
                                  gint           width,
                                  gint           height,
                                  gfloat         fps)
{
	LrgCameraComponent *component;

	g_return_if_fail (shot != NULL);
	g_return_if_fail (LRG_IS_CAMERA3D (camera));

	component = lrg_camera_component_from_camera (LRG_CAMERA (camera));
	if (component != NULL && lrg_component_get_entity (LRG_COMPONENT (component)) != NULL)
	{
		lrg_camera_shot_init_from_entity (shot, lrg_component_get_entity (LRG_COMPONENT (component)),
		                                  width, height, fps);
		return;
	}
	lrg_camera_shot_init (shot, width, height);
	lrg_world3d_view_init_from_camera (&shot->view, camera, shot->view.width, shot->view.height);
	focal_from_view (shot);
}

/* ==========================================================================
 * Using shots
 * ========================================================================== */

void
lrg_camera_shot_get_rotation (const LrgCameraShot *shot,
                              gfloat              *out)
{
	gfloat m[16];
	gfloat right[3], up[3], fwd[3];
	guint  i;

	g_return_if_fail (shot != NULL);
	g_return_if_fail (out != NULL);

	view_axes (&shot->view, right, up, fwd);
	lrg_math3d_identity (m);
	for (i = 0; i < 3; i++)
	{
		m[i] = right[i];
		m[4 + i] = up[i];
		m[8 + i] = -fwd[i];
	}
	lrg_math3d_matrix_to_quat (m, out);
}

void
lrg_camera_shot_blend (const LrgCameraShot *a,
                       const LrgCameraShot *b,
                       gfloat               t,
                       LrgCameraShot       *out)
{
	LrgCameraShot r;
	gfloat        qa[4], qb[4], q[4], position[3];
	guint         i;

	g_return_if_fail (a != NULL && b != NULL && out != NULL);

	t = CLAMP (t, 0.0f, 1.0f);
	r = (t < 0.5f) ? *a : *b;

	lrg_camera_shot_get_rotation (a, qa);
	lrg_camera_shot_get_rotation (b, qb);
	lrg_math3d_quat_slerp (qa, qb, t, q);
	for (i = 0; i < 3; i++)
		position[i] = mix (a->view.position[i], b->view.position[i], t);
	view_set_pose (&r.view, position, q, 1.0f);

	r.picture_height = mix (a->picture_height, b->picture_height, t);
	r.focal_length = blend_ratio (a->focal_length, b->focal_length, t);
	r.view.fovy = tan_to_fov (r.picture_height / (2.0f * r.focal_length));
	r.view.ortho_height = mix (a->view.ortho_height, b->view.ortho_height, t);
	r.view.near_plane = mix (a->view.near_plane, b->view.near_plane, t);
	r.view.far_plane = mix (a->view.far_plane, b->view.far_plane, t);
	if (a->f_number > 0.0f && b->f_number > 0.0f)
	{
		r.f_number = blend_ratio (a->f_number, b->f_number, t);
		r.focus_distance = 1.0f / mix (1.0f / a->focus_distance, 1.0f / b->focus_distance, t);
	}
	else
	{
		const LrgCameraShot *lens = (a->f_number > 0.0f) ? a : b;

		r.f_number = lens->f_number;
		r.focus_distance = lens->focus_distance;
	}
	r.squeeze = mix (a->squeeze, b->squeeze, t);
	r.meters_per_unit = blend_ratio (a->meters_per_unit, b->meters_per_unit, t);
	r.shutter_angle = mix (a->shutter_angle, b->shutter_angle, t);
	r.exposure = mix (a->exposure, b->exposure, t);
	*out = r;
}

void
lrg_camera_shot_apply (const LrgCameraShot *shot,
                       LrgCamera3D         *camera)
{
	const LrgWorld3DView *v;

	g_return_if_fail (shot != NULL);
	g_return_if_fail (LRG_IS_CAMERA3D (camera));

	v = &shot->view;
	lrg_camera3d_set_position_xyz (camera, v->position[0], v->position[1], v->position[2]);
	lrg_camera3d_set_target_xyz (camera, v->target[0], v->target[1], v->target[2]);
	lrg_camera3d_set_up_xyz (camera, v->up[0], v->up[1], v->up[2]);
	lrg_camera3d_set_projection (camera, v->orthographic ? LRG_PROJECTION_ORTHOGRAPHIC
	                                                     : LRG_PROJECTION_PERSPECTIVE);
	lrg_camera3d_set_fovy (camera, v->orthographic ? v->ortho_height : v->fovy);
	lrg_camera_set_cull_mask (LRG_CAMERA (camera), v->cull_mask);
}

gfloat
lrg_camera_shot_get_lens_radius (const LrgCameraShot *shot)
{
	g_return_val_if_fail (shot != NULL, 0.0f);

	if (!(shot->f_number > 0.0f) || shot->view.orthographic || !(shot->meters_per_unit > 0.0f))
		return 0.0f;
	return shot->focal_length * 0.001f / (2.0f * shot->f_number) / shot->meters_per_unit;
}

gfloat
lrg_camera_shot_get_blur (const LrgCameraShot *shot,
                          gfloat               distance)
{
	gfloat radius, half_picture;

	g_return_val_if_fail (shot != NULL, 0.0f);

	radius = lrg_camera_shot_get_lens_radius (shot);
	if (radius <= 0.0f || !(distance > 0.0f) || !(shot->focus_distance > 0.0f))
		return 0.0f;

	/* The cone from the lens opening through the point meets the plane in
	 * focus in a disc; the picture is 2 tan (fovy / 2) focus tall there. */
	half_picture = fov_to_tan (shot->view.fovy) * shot->focus_distance;
	return radius * fabsf (distance - shot->focus_distance) / distance /
	       half_picture * shot->view.height * 0.5f;
}

void
lrg_camera_shot_jitter (const LrgCameraShot *shot,
                        gfloat               lens_x,
                        gfloat               lens_y,
                        gfloat               pixel_x,
                        gfloat               pixel_y,
                        LrgWorld3DView      *out)
{
	gfloat right[3], up[3], fwd[3];
	gfloat radius, reach, px, py, dx, dy;
	guint  i;

	g_return_if_fail (shot != NULL);
	g_return_if_fail (out != NULL);

	*out = shot->view;
	view_axes (&shot->view, right, up, fwd);
	radius = lrg_camera_shot_get_lens_radius (shot);
	reach = MAX (shot->focus_distance, 0.001f);
	px = lens_x * radius / MAX (shot->squeeze, 0.001f);
	py = lens_y * radius;

	/* A picture shifted right is a view turned left */
	if (shot->view.orthographic)
	{
		dx = -pixel_x * shot->view.ortho_height / shot->view.height;
		dy = pixel_y * shot->view.ortho_height / shot->view.height;
		px += dx;
		py += dy;
	}
	else
	{
		dx = -pixel_x * 2.0f * fov_to_tan (shot->view.fovy) * reach / shot->view.height;
		dy = pixel_y * 2.0f * fov_to_tan (shot->view.fovy) * reach / shot->view.height;
	}
	for (i = 0; i < 3; i++)
	{
		out->position[i] = shot->view.position[i] + right[i] * px + up[i] * py;
		out->target[i] = shot->view.position[i] + fwd[i] * reach + right[i] * dx + up[i] * dy;
		out->up[i] = up[i];
	}
}

void
lrg_camera_shot_configure_dof (const LrgCameraShot *shot,
                               LrgPhotoDof         *dof)
{
	gfloat n, clamped;

	g_return_if_fail (shot != NULL);
	g_return_if_fail (LRG_IS_PHOTO_DOF (dof));

	lrg_photo_dof_set_enabled (dof, shot->f_number > 0.0f && !shot->view.orthographic);
	if (!(shot->f_number > 0.0f))
		return;

	/* The same angle of view on a 24 mm sensor has a lens 24 / height as
	 * long; the f-number scales with it to keep the opening's size */
	n = shot->f_number * DOF_SENSOR_MM / shot->picture_height;
	clamped = CLAMP (n, 1.0f, 32.0f);
	lrg_photo_dof_set_aperture (dof, clamped);
	lrg_photo_dof_set_strength (dof, clamped / n);
	lrg_photo_dof_set_fov (dof, shot->view.fovy);
	lrg_photo_dof_set_focus_distance (dof, shot->focus_distance);
	lrg_photo_dof_set_meters_per_unit (dof, shot->meters_per_unit);
	lrg_photo_dof_set_clip (dof, shot->view.near_plane, shot->view.far_plane);
}
