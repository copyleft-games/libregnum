/* lrg-smoke-draw.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A puff is drawn as a ball of thin smoke: how much of the ball lies before what is behind
 * it decides how dense it is, so that no puff ends with a line at the ground or at the car.
 *
 * Glass, lamps and other smoke must come before and after it in the order from far to near,
 * so puffs that lie together are an item of their own.  What all items need, that is light,
 * the buffer and the depth of the picture, is made by the first that is drawn in a view.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "../core/lrg-math3d.h"
#include "../graphics/lrg-glsl-private.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-light-set-private.h"
#include "../graphics/lrg-scene-copy-private.h"
#include "../lighting/lrg-environment.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-smoke-draw-private.h"
#include "lrg-vehicle-sound-private.h"

struct _SmokeDraw
{
	gfloat    reach;
	gfloat    lamps;              /* how much they count, less 1: 0 as made */
	gboolean        as_surfaces;   /* light is read as the shaders of surfaces read it */
	gboolean       hard;          /* it ends where something is, and not before */
	GArray   *puffs;
	guint64   clouds;             /* that there were */
	guint64   ready;              /* the cloud in the buffer */
	guint     ready_source;       /* and what it was made for */
	Matrix    ready_view;
	gboolean  deep;               /* there is a depth */
	gboolean  tried;
	gboolean  ok;
	Shader    shader;
	guint     vao;
	guint     vbo;
	guint     vbo_room;
	SceneCopy scene;
};

static const gchar smoke_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec4 place;\n"
	"layout(location = 1) in vec4 light;\n"
	"layout(location = 2) in vec3 seed;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"out vec2 corner;\n"
	"out vec3 world;\n"
	"flat out vec4 lit;\n"
	"flat out vec4 ball;\n"                     /* how far it is, radius, seed */
	"flat out vec2 tint;\n"                     /* how dark, how blue */
	"void main() {\n"
	"    int k = gl_VertexID;\n"
	"    corner = vec2(k == 1 || k == 2 || k == 4 ? 1.0 : -1.0, k == 2 || k == 4 || k == 5 ? 1.0 : -1.0);\n"
	"    vec3 c = (view * vec4(place.xyz, 1.0)).xyz;\n"
	"    lit = light;\n"
	"    ball = vec4(-c.z, place.w, seed.x, 0.0);\n"
	"    tint = seed.yz;\n"
	"    world = place.xyz;\n"
	"    vec3 q = c + vec3(corner * place.w, 0.0);\n"
	/* where the ball begins, at the same place in the picture: what is within it is found
	 * in the depth of the picture */
	"    if (projection[3][3] > 0.5) q.z += place.w;\n"
	"    else q *= max(-c.z - place.w, 0.1) / max(-c.z, 0.1);\n"
	"    gl_Position = projection * vec4(q, 1.0);\n"
	"}\n";

static const gchar smoke_fs[] =
	LRG_GLSL_HEADER
	LRG_FOG_GLSL
	"in vec2 corner;\n"
	"in vec3 world;\n"
	"flat in vec4 lit;\n"
	"flat in vec4 ball;\n"
	"flat in vec2 tint;\n"
	"uniform mat4 projection;\n"
	"uniform mat4 view;\n"
	"uniform sampler2D sceneDepth;\n"
	"uniform vec4 screen;\n"                    /* size, whether there is a depth, linear out */
	"uniform vec3 sunWay;\n"                    /* to it, as the eye sees it */
	"uniform vec3 sunColor;\n"
	"out vec4 finalColor;\n"
	"float hash(vec3 p) { return fract(sin(dot(p, vec3(12.9898, 78.233, 37.719))) * 43758.5453); }\n"
	"float noise(vec3 p) {\n"
	"    vec3 i = floor(p);\n"
	"    vec3 f = fract(p);\n"
	"    f = f * f * (3.0 - 2.0 * f);\n"
	"    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),\n"
	"               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);\n"
	"}\n"
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return projection[3][3] > 0.5 ? (projection[3][2] - z) / projection[2][2] : projection[3][2] / (z + projection[2][2]);\n"
	"}\n"
	"void main() {\n"
	"    float r2 = dot(corner, corner);\n"
	"    if (r2 > 1.0) discard;\n"
	"    float half_way = sqrt(1.0 - r2);\n"
	/* how much of the way through the ball is before what stands there */
	"    float seen = 1.0;\n"
	"    if (screen.z > 0.5) {\n"
	"        float deep = view_dist(texture(sceneDepth, gl_FragCoord.xy / screen.xy).r);\n"
	"        seen = clamp((deep - ball.x) / max(2.0 * half_way * ball.y, 1e-3) + 0.5, 0.0, 1.0);\n"
	"    }\n"
	"    vec3 p = vec3(corner * 1.6, ball.z);\n"
	"    p.xy += 0.7 * (vec2(noise(p + 21.0), noise(p + 47.0)) - 0.5);\n"
	"    float rags = 0.50 * noise(p) + 0.30 * noise(p * 2.3 + 5.0) + 0.20 * noise(p * 5.2 + 9.0);\n"
	"    float body = half_way * (1.0 - r2) * smoothstep(0.30, 0.78, rags + 0.16 * (1.0 - r2));\n"
	"    float a = 1.0 - exp(-lit.a * body * seen * 1.7);\n"
	/* what is at the eye is not seen as something */
	"    a *= smoothstep(0.2, 1.4, ball.x);\n"
	/* the side to the sun is lighter, and against the sun it glows a little */
	"    vec3 n = normalize(vec3(corner + 0.5 * (rags - 0.5), half_way + 0.15));\n"
	"    float side = 0.5 + 0.5 * dot(n, sunWay);\n"
	"    float glow = pow(max(-sunWay.z, 0.0), 4.0) * 0.35;\n"
	/* below there is less sky, and what lies above it takes light */
	"    float up = 0.5 + 0.5 * dot(n, (view * vec4(0.0, 1.0, 0.0, 0.0)).xyz);\n"
	"    vec3 c = 0.60 * (lit.rgb * (0.45 + 0.55 * up) + sunColor * (0.05 + 0.27 * side * side + 0.5 * glow + 0.85 * max(-tint.x, 0.0)));\n"
	/* drops of water give the light of the sun on from one to the other until it comes out
	 * on all sides; soot gives back a twentieth of it; drops of oil give back more of the blue */
	"    c *= (1.0 - 0.95 * max(tint.x, 0.0)) * mix(vec3(1.0), vec3(0.62, 0.74, 1.0), tint.y);\n"
	"    c = mix(c, fogColor.rgb, lrg_fog_amount(world));\n"
	"    if (a < 0.002) discard;\n"
	"    finalColor = vec4(screen.w > 0.5 ? c : pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)), a);\n"
	"}\n";

static gboolean
ensure_shader (SmokeDraw *self)
{
	if (self->tried)
		return self->ok;
	if (!IsWindowReady ())
		return FALSE;
	self->tried = TRUE;
	self->shader = lrg_glsl_load_shader (smoke_vs, smoke_fs);
	self->ok = self->shader.id != rlGetShaderIdDefault ();
	if (!self->ok)
		g_warning ("The shader of smoke did not compile");
	self->vao = rlLoadVertexArray ();
	return self->ok;
}

static void
release (SmokeDraw *self)
{
	if (self->tried && IsWindowReady ())
	{
		if (self->ok)
			UnloadShader (self->shader);
		rlUnloadVertexArray (self->vao);
		if (self->vbo != 0)
			rlUnloadVertexBuffer (self->vbo);
		_lrg_scene_copy_free (&self->scene);
	}
	self->tried = self->ok = FALSE;
	self->vao = self->vbo = self->vbo_room = 0;
}

void
_lrg_smoke_draw_set_lamps (SmokeDraw *self,
                           gfloat     lamps)
{
	self->lamps = lamps - 1.0f;
}

void
_lrg_smoke_draw_set_soft (SmokeDraw *self,
                          gboolean   soft)
{
	self->hard = !soft;
}

void
_lrg_smoke_draw_set_as_surfaces (SmokeDraw *self)
{
	self->as_surfaces = TRUE;
}

/* Lamps near it.  The sun is seen to for each pixel. */
static void
light_puff (GPtrArray    *lights,
            const gfloat *ambient,
            gfloat        lamps,
            SmokePuff    *puff)
{
	guint i, k;

	memcpy (puff->light, ambient, sizeof puff->light);
	for (i = 0; lights != NULL && i < lights->len; i++)
	{
		const LrgLight3DDesc *lamp = g_ptr_array_index (lights, i);
		gfloat                away[3], r2 = 0.0f, edge, fade, strong;

		if (!lamp->enabled || lamp->kind == LRG_LIGHT3D_DIRECTIONAL)
			continue;
		for (k = 0; k < 3; k++)
		{
			away[k] = puff->place[k] - lamp->position[k];
			r2 += away[k] * away[k];
		}
		edge = r2 / MAX (lamp->range * lamp->range, 1e-6f);
		fade = MAX (1.0f - edge * edge, 0.0f);
		strong = 0.6f * lamp->intensity * fade * fade / (r2 + 0.25f);
		if (lamp->kind == LRG_LIGHT3D_SPOT)
		{
			const gfloat along = (away[0] * lamp->direction[0] + away[1] * lamp->direction[1] + away[2] * lamp->direction[2]) / sqrtf (MAX (r2, 1e-9f));

			strong *= CLAMP ((along - cosf (lamp->outer_angle)) / MAX (cosf (lamp->inner_angle) - cosf (lamp->outer_angle), 1e-3f), 0.0f, 1.0f);
		}
		for (k = 0; k < 3; k++)
			puff->light[k] += lamps * strong * lamp->color[k];
	}
}

static gint
by_distance (gconstpointer a,
             gconstpointer b)
{
	const gfloat x = ((const SmokePuff *) a)->away;
	const gfloat y = ((const SmokePuff *) b)->away;

	return x > y ? -1 : x < y;
}

/* All that the items of a cloud share in one view.  A mirror or another window has another
 * view, and then it is made anew. */
static void
make_ready (SmokeDraw    *self,
            SmokeCloud   *cloud,
            LrgWorld3D   *world,
            GPtrArray    *lights,
            const Matrix *view,
            guint         source)
{
	LrgEnvironment *environment = lrg_world3d_get_environment (world);
	gfloat          ambient[3] = { 0.03f, 0.03f, 0.03f };
	guint           i, k;

	if (self->ready == cloud->number && self->ready_source == source && memcmp (&self->ready_view, view, sizeof *view) == 0)
		return;
	self->ready = cloud->number;
	self->ready_source = source;
	self->ready_view = *view;
	if (self->lamps < 0.0f)
		ambient[0] = ambient[1] = ambient[2] = 0.0f;
	if (environment != NULL)
	{
		gfloat color[3], strong;

		lrg_environment_get_ambient (environment, color, &strong);
		for (k = 0; k < 3; k++)
			ambient[k] += color[k] * strong;
	}
	g_array_set_size (self->puffs, 0);
	g_array_append_vals (self->puffs, cloud->puffs, cloud->n_puffs);
	for (i = 0; i < cloud->n_puffs; i++)
	{
		SmokePuff *puff = &g_array_index (self->puffs, SmokePuff, i);

		puff->away = -(view->m2 * puff->place[0] + view->m6 * puff->place[1] + view->m10 * puff->place[2] + view->m14);
		puff->thick *= 1.0f - sound_ease ((puff->away / self->reach - 0.8f) / 0.2f);
		if (puff->thick < 0.003f || puff->away + puff->radius < 0.05f)
			/* no pixel of it is drawn */
			puff->thick = puff->radius = 0.0f;
		else
			light_puff (lights, ambient, 1.0f + self->lamps, puff);
		for (k = 0; self->as_surfaces && puff->thick > 0.0f && k < 3; k++)
			puff->light[k] = powf (MAX (puff->light[k], 0.0f), 2.2f);
	}
	for (i = 0; i < cloud->n_groups; i++)
		qsort (&g_array_index (self->puffs, SmokePuff, cloud->groups[i].first), cloud->groups[i].n, sizeof (SmokePuff), by_distance);
	if (self->vbo_room < cloud->n_puffs)
	{
		if (self->vbo != 0)
			rlUnloadVertexBuffer (self->vbo);
		self->vbo_room = cloud->n_puffs + cloud->n_puffs / 2;
		self->vbo = rlLoadVertexBuffer (NULL, (gint) (self->vbo_room * sizeof (SmokePuff)), TRUE);
	}
	rlUpdateVertexBuffer (self->vbo, self->puffs->data, (gint) (cloud->n_puffs * sizeof (SmokePuff)), 0);
	self->scene.only_depth = TRUE;
	self->deep = !self->hard && _lrg_scene_copy_take (&self->scene, source, MAX (rlGetFramebufferWidth (), 1), MAX (rlGetFramebufferHeight (), 1)) && self->scene.depth != 0;
	rlEnableFramebuffer (source);
	rlBindFramebuffer (0x8D40, source);
}

static void
draw_smoke (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	const SmokeItem        *part = item->user_data;
	const SmokeGroup       *group = &part->cloud->groups[part->group];
	SmokeDraw              *self = part->cloud->draw;
	LrgWorld3DRenderer     *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgWorld3D             *world = lrg_component_get_world3d (LRG_COMPONENT (part->cloud->owner));
	g_autoptr(GPtrArray)    lights = NULL;
	LrgLightSet            *set;
	LrgLightSetFogLocations fog;
	const Matrix            view = rlGetMatrixModelview ();
	const Matrix            projection = rlGetMatrixProjection ();
	gfloat                  sun[3] = { 0.0f, -1.0f, 0.0f }, way[3], bright[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                  screen[4];
	guint                   i, k;
	gint                    unit = 0;

	if (renderer == NULL || category != LRG_RENDER_CATEGORY_TRANSPARENT || lrg_world3d_renderer_is_depth_pass (renderer) || world == NULL || !ensure_shader (self))
		return;
	lights = lrg_world3d_get_lights (world);
	rlDrawRenderBatchActive ();
	make_ready (self, part->cloud, world, lights, &view, rlGetActiveFramebuffer ());
	for (i = 0; lights != NULL && i < lights->len; i++)
	{
		const LrgLight3DDesc *is = g_ptr_array_index (lights, i);

		if (!is->enabled || is->kind != LRG_LIGHT3D_DIRECTIONAL)
			continue;
		for (k = 0; k < 3; k++)
		{
			sun[k] = is->direction[k];
			bright[k] = is->intensity * is->color[k];
			if (self->as_surfaces)
				bright[k] = powf (MAX (bright[k], 0.0f), 2.2f);
		}
		break;
	}
	way[0] = -(view.m0 * sun[0] + view.m4 * sun[1] + view.m8 * sun[2]);
	way[1] = -(view.m1 * sun[0] + view.m5 * sun[1] + view.m9 * sun[2]);
	way[2] = -(view.m2 * sun[0] + view.m6 * sun[1] + view.m10 * sun[2]);

	set = lrg_world3d_renderer_get_light_set (renderer);
	screen[0] = (gfloat) MAX (rlGetFramebufferWidth (), 1);
	screen[1] = (gfloat) MAX (rlGetFramebufferHeight (), 1);
	screen[2] = self->deep ? 1.0f : 0.0f;
	screen[3] = set != NULL && lrg_light_set_get_output_linear (set) ? 1.0f : 0.0f;
	rlEnableVertexArray (self->vao);
	rlEnableVertexBuffer (self->vbo);
	for (i = 0; i < 3; i++)
	{
		rlSetVertexAttribute (i, i < 2 ? 4 : 3, RL_FLOAT, FALSE, sizeof (SmokePuff), (gint) (group->first * sizeof (SmokePuff) + i * 16));
		rlEnableVertexAttribute (i);
		rlSetVertexAttributeDivisor (i, 1);
	}
	rlDisableVertexBuffer ();
	rlSetBlendMode (RL_BLEND_ALPHA);
	rlEnableShader (self->shader.id);
	rlSetUniformMatrix (GetShaderLocation (self->shader, "view"), view);
	rlSetUniformMatrix (GetShaderLocation (self->shader, "projection"), projection);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "screen"), screen, SHADER_UNIFORM_VEC4);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "sunWay"), way, SHADER_UNIFORM_VEC3);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "sunColor"), bright, SHADER_UNIFORM_VEC3);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "sceneDepth"), &unit, SHADER_UNIFORM_INT);
	lrg_light_set_fog_locations (self->shader, &fog);
	lrg_light_set_upload_fog (set, self->shader, &fog);
	rlEnableShader (self->shader.id);
	rlActiveTextureSlot (0);
	rlEnableTexture (self->scene.depth);
	rlEnableDepthTest ();
	rlDisableDepthMask ();
	rlEnableColorBlend ();
	rlDisableBackfaceCulling ();
	rlEnableVertexArray (self->vao);
	rlDrawVertexArrayInstanced (0, 6, (gint) group->n);
	rlDisableVertexArray ();
	rlDisableTexture ();
	rlEnableBackfaceCulling ();
	rlDisableShader ();
}

static void
drop_item (gpointer data)
{
	SmokeItem *item = data;

	if (g_atomic_int_dec_and_test (&item->cloud->held))
	{
		g_object_unref (item->cloud->owner);
		g_free (item->cloud->puffs);
		g_free (item->cloud);
	}
	g_free (item);
}

SmokeDraw *
_lrg_smoke_draw_new (void)
{
	SmokeDraw *self = g_new0 (SmokeDraw, 1);

	self->puffs = g_array_new (FALSE, FALSE, sizeof (SmokePuff));
	return self;
}

void
_lrg_smoke_draw_free (SmokeDraw *self)
{
	release (self);
	g_array_unref (self->puffs);
	g_free (self);
}

gboolean
_lrg_smoke_draw_prewarm (SmokeDraw *self)
{
	return ensure_shader (self);
}

void
_lrg_smoke_draw_begin (SmokeDraw *self)
{
	g_array_set_size (self->puffs, 0);
	self->ready = 0;
}

void
_lrg_smoke_draw_add (SmokeDraw       *self,
                     const SmokePuff *puff)
{
	if (isfinite (puff->place[0] + puff->place[1] + puff->place[2] + puff->radius))
		g_array_append_vals (self->puffs, puff, 1);
}

void
_lrg_smoke_draw_collect (SmokeDraw     *self,
                         LrgComponent  *component,
                         LrgRenderList *list,
                         gfloat         reach)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);
	SmokeItem   *all;
	SmokeCloud  *cloud;
	gfloat       eye[3];
	guint        i;

	if (entity == NULL || self->puffs->len == 0)
		return;
	self->reach = reach;
	lrg_render_list_get_eye (list, eye);
	cloud = g_new0 (SmokeCloud, 1);
	cloud->held = 1;
	cloud->owner = g_object_ref (component);
	cloud->draw = self;
	cloud->number = ++self->clouds;
	cloud->n_puffs = self->puffs->len;
	cloud->puffs = g_new (SmokePuff, cloud->n_puffs);
	cloud->n_groups = smoke_share_out ((const SmokePuff *) (gpointer) self->puffs->data, cloud->n_puffs, cloud->puffs, cloud->groups);
	for (i = 0; i < cloud->n_groups; i++)
	{
		SmokeGroup      *group = &cloud->groups[i];
		LrgBoundingBox3D box;
		LrgRenderItem    item;
		SmokeItem       *part;

		smoke_reach_out (group, eye);
		lrg_render_item_init_for_entity (&item, entity, component);
		lrg_math3d_identity (item.world_matrix);
		box.min.x = group->low[0];
		box.min.y = group->low[1];
		box.min.z = group->low[2];
		box.max.x = group->high[0];
		box.max.y = group->high[1];
		box.max.z = group->high[2];
		item.kind = LRG_RENDER_ITEM_CUSTOM;
		item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED);
		item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x206u;
		lrg_render_item_set_local_bounds (&item, &box);
		if (!lrg_render_list_accepts (list, &item))
			continue;
		part = g_new0 (SmokeItem, 1);
		part->cloud = cloud;
		part->group = i;
		g_atomic_int_inc (&cloud->held);
		item.draw_func = draw_smoke;
		item.user_data = part;
		item.user_data_destroy = drop_item;
		lrg_render_list_add (list, &item);
	}
	/* ours */
	all = g_new0 (SmokeItem, 1);
	all->cloud = cloud;
	drop_item (all);
}
