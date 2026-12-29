/* lrg-editor-hair-head.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "lrg-editor-hair-head-private.h"
#include "../core/lrg-math3d.h"
#include "../groom/lrg-groom-coat.h"
#include "../groom/lrg-groom-component.h"
#include "../groom/lrg-groom-component-private.h"
#include "../groom/lrg-groom-motion.h"
#include "../groom/lrg-hair-style-private.h"
#include "../postprocess/effects/lrg-fxaa.h"
#include "../postprocess/lrg-post-processor.h"
#include "../graphics/lrg-material.h"
#include "../scene/lrg-mesh-data.h"
#include "../modelling/lrg-mesh-recipe.h"
#include "../substance/lrg-coat-water.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/components/lrg-light-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"

/* as a person in a level has them (lrg-person-hair.c) */
#define GUIDES   (120u)
#define SHORTEST (0.04f)
/* a head full takes a second to grow: while a slider moves one has a part of the hairs, wider */
#define DRAFT_PART  (7u)
#define DRAFT_WIDER (2.3f)
#define DRAFT_REST  (0.25f)     /* s without a change until all of it grows */
/* m/s of a look to the side is what a head does without haste: 60 degrees to and fro in 5 s */
#define TURN_ANGLE  (0.55f)
#define TURN_PERIOD (5.0f)
/* where the middle of a head is that belongs to a person of the engine */
#define MIDDLE_Y (1.60f)

/* What a thread makes; it is its own until it is done. */
typedef struct
{
	LrgHairStyle   *style;
	gchar          *mesh;       /* nullable */
	gboolean        draft;
	LrgMeshData    *skin;
	LrgMeshData    *bust;       /* nullable, as are the eyes */
	LrgMeshData    *eyes;
	LrgGroomCoat   *coat;
	LrgGroomMotion *motion;     /* nullable: hair that stands by itself */
	guint           moves;      /* the layer */
} Growth;

struct _EditorHairHead
{
	LrgHairStyle          *wanted;     /* comes after the one that grows; nullable */
	LrgHairStyle          *last;
	gchar                 *mesh;
	GCancellable          *growing;
	gchar                 *error;
	guint                  count;
	guint                  strands;    /* of what is shown */
	gint64                 begun;
	gboolean               quick;      /* what is wanted next is a draft */
	gboolean               drafted;    /* what is shown is one */
	gfloat                 rested;     /* s since the last change */
	gdouble                took;       /* s the last one grew */

	LrgWorld3D            *world;
	LrgEntity3D           *head;
	GPtrArray             *furs;       /* LrgGroomComponent, borrowed from head's children */
	GPtrArray             *entities;   /* of them */
	LrgGroomMotion        *motion;
	LrgCoatWater          *water;
	gfloat                 time;
	gfloat                 wind;
	gboolean               turns;
	gboolean               wet;

	LrgWorld3DRenderer    *renderer;
};

static void
growth_free (gpointer data)
{
	Growth *g = data;

	g_clear_object (&g->style);
	g_free (g->mesh);
	g_clear_pointer (&g->skin, lrg_mesh_data_free);
	g_clear_pointer (&g->bust, lrg_mesh_data_free);
	g_clear_pointer (&g->eyes, lrg_mesh_data_free);
	g_clear_object (&g->coat);
	g_clear_object (&g->motion);
	g_free (g);
}

static void
grow (GTask        *task,
      gpointer      source,
      gpointer      data,
      GCancellable *cancellable)
{
	Growth           *g = data;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *file = g->mesh != NULL ? g_strdup (g->mesh) : _lrg_hair_style_find_data ("head.mesh.yaml");
	guint             i, k;

	g->skin = file != NULL ? lrg_mesh_recipe_load_mesh (file, &error) : NULL;
	if (g->skin == NULL)
	{
		g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_FAILED, "no head to show hair on: %s", error != NULL ? error->message : "data/hair/head.mesh.yaml is not there");
		return;
	}
	if (g->mesh == NULL)
	{
		g_autofree gchar *bust = _lrg_hair_style_find_data ("bust.mesh.yaml"), *eyes = _lrg_hair_style_find_data ("eyes.mesh.yaml");

		g->bust = bust != NULL ? lrg_mesh_recipe_load_mesh (bust, NULL) : NULL;
		g->eyes = eyes != NULL ? lrg_mesh_recipe_load_mesh (eyes, NULL) : NULL;
	}
	if (g_task_return_error_if_cancelled (task))
		return;
	g->coat = lrg_hair_style_grow (g->style, g->skin, &error);
	if (g->coat == NULL)
	{
		g_task_return_error (task, g_steal_pointer (&error));
		return;
	}
	for (i = 0; i < lrg_groom_coat_get_n_layers (g->coat) && g->motion == NULL; i++)
	{
		const GroomCoatLayer *l = _lrg_groom_coat_peek_layer (g->coat, i);
		gfloat                longest = 0.0f;

		if (l->kind != LRG_GROOM_KIND_HAIR)
			continue;
		for (k = 0; k < MIN (l->n_strands, 200u); k++)
			longest = MAX (longest, l->strands[k].length);
		if (longest < SHORTEST)
			continue;
		g->motion = lrg_groom_motion_new (g->coat, i, GUIDES, "human-hair", NULL);
		g->moves = i;
		if (g->motion != NULL)
			lrg_groom_motion_set_skin (g->motion, g->skin);
	}
	lrg_groom_coat_tint_skin (g->coat, g->skin);
	g_task_return_boolean (task, TRUE);
}

/* the shoulders of bust.shape.yaml, for hair to lie on */
static void
add_shoulders (EditorHairHead *self)
{
	static const struct { gfloat radius, from[3], to[3]; } bodies[] = {
		{ 0.055f, { -0.045f, 1.383f, 0.02f }, { -0.045f, 1.333f, 0.175f } },
		{ 0.055f, { -0.045f, 1.383f, -0.02f }, { -0.045f, 1.333f, -0.175f } },
		{ 0.105f, { -0.030f, 1.27f, -0.06f }, { -0.030f, 1.27f, 0.06f } }
	};
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (bodies); i++)
	{
		static const gfloat       one[3] = { 1.0f, 1.0f, 1.0f };
		gfloat                    along[3], middle[3], axis[3], q[4], m[16], length = 0.0f;
		g_autoptr(LrgPhysicsShape) shape = NULL;

		for (k = 0; k < 3; k++)
		{
			along[k] = bodies[i].to[k] - bodies[i].from[k];
			middle[k] = 0.5f * (bodies[i].to[k] + bodies[i].from[k]);
			length += along[k] * along[k];
		}
		length = sqrtf (length);
		/* a capsule stands along y */
		axis[0] = along[2] / length;
		axis[1] = 0.0f;
		axis[2] = -along[0] / length;
		lrg_math3d_quat_from_axis_angle (axis, acosf (CLAMP (along[1] / length, -1.0f, 1.0f)), q);
		lrg_math3d_compose_quat (middle, q, one, m);
		shape = lrg_physics_shape_new_capsule (bodies[i].radius, 0.5f * length);
		(void) lrg_groom_motion_add_collider (self->motion, shape, m);
	}
}

static void
wet_through (EditorHairHead *self)
{
	const LrgMeshData *skin;
	LrgComponent      *renderer = self->head != NULL ? lrg_entity3d_get_component (self->head, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	const gfloat      *p;
	const guint32     *indices;
	gsize              n, n_indices;
	guint              k;

	g_clear_object (&self->water);
	if (self->wet && renderer != NULL && self->furs->len > 0)
	{
		g_autoptr(LrgConditionSurface) surface = NULL;
		LrgCoatTraits                  traits;

		skin = lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer));
		p = lrg_mesh_data_get_positions (skin, &n);
		indices = lrg_mesh_data_get_indices (skin, &n_indices);
		if (lrg_coat_traits_init (&traits, NULL, "human-hair"))
			surface = lrg_condition_surface_new_mesh (p, n, NULL, indices, n_indices, 600, NULL);
		if (surface != NULL)
		{
			self->water = lrg_coat_water_new (surface, &traits);
			/* a shower: what is poured on greasy hair runs off it */
			lrg_coat_water_wash (self->water, NULL, 0.0, 1.0);
			(void) lrg_coat_water_splash (self->water, NULL, 0.0, 0.08, 3.0);
		}
	}
	for (k = 0; k < self->furs->len; k++)
		lrg_groom_component_set_water (g_ptr_array_index (self->furs, k), self->water);
	if (self->motion != NULL)
		lrg_groom_motion_set_water (self->motion, self->water);
}

static LrgMaterial *
skin_material (gfloat roughness)
{
	LrgMaterial *m = lrg_material_new ();

	lrg_material_set_base_color (m, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_material_set_roughness (m, roughness);
	lrg_material_set_metallic (m, 0.0f);
	return m;
}

static void
clear_world (EditorHairHead *self)
{
	g_clear_object (&self->motion);
	g_clear_object (&self->water);
	g_ptr_array_set_size (self->furs, 0);
	g_ptr_array_set_size (self->entities, 0);
	g_clear_object (&self->head);
	g_clear_object (&self->world);
}

/* a lamp from a side; where it is does not matter, only which way it shines */
static void
add_light (LrgWorld3D   *world,
           const gfloat *turn,
           gfloat        strength,
           gfloat        r,
           gfloat        g,
           gfloat        b,
           gboolean      shadows)
{
	g_autoptr(LrgEntity3D) entity = lrg_entity3d_new ();
	LrgLightComponent     *light = lrg_light_component_new_with_kind (LRG_LIGHT3D_DIRECTIONAL);
	gfloat                 q[4];

	lrg_math3d_euler_to_quat (turn, q);
	lrg_entity3d_set_rotation (entity, q);
	lrg_light_component_set_color (light, r, g, b);
	lrg_light_component_set_intensity (light, strength);
	lrg_light_component_set_cast_shadows (light, shadows);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (light));
	g_object_unref (light);            /* the entity has it */
	lrg_world3d_add_entity (world, entity);
}

static void
show (EditorHairHead *self,
      Growth         *g)
{
	static const gfloat       from_front[3] = { -0.75f, 1.05f, 0.0f }, from_behind[3] = { -0.45f, -1.9f, 0.0f };
	LrgMeshRendererComponent *body;
	g_autoptr(LrgMaterial)    skin = skin_material (0.5f);

	clear_world (self);
	self->world = lrg_world3d_new ();
	add_light (self->world, from_front, 2.6f, 1.0f, 0.97f, 0.93f, TRUE);
	add_light (self->world, from_behind, 1.3f, 0.86f, 0.92f, 1.0f, FALSE);
	self->head = lrg_entity3d_new_with_name ("head");
	body = lrg_mesh_renderer_component_new_mesh_data (g->skin);
	lrg_mesh_renderer_component_set_material (body, G_OBJECT (skin));
	lrg_entity3d_add_component (self->head, LRG_COMPONENT (body));
	g_object_unref (body);            /* the entity has it */
	lrg_world3d_add_entity (self->world, self->head);
	if (g->bust != NULL)
	{
		g_autoptr(LrgEntity3D) bust = lrg_entity3d_new_with_name ("bust");
		g_autoptr(LrgMaterial) cloth = skin_material (0.85f);

		body = lrg_mesh_renderer_component_new_mesh_data (g->bust);
		lrg_mesh_renderer_component_set_material (body, G_OBJECT (cloth));
		lrg_entity3d_add_component (bust, LRG_COMPONENT (body));
		g_object_unref (body);            /* the entity has it */
		lrg_world3d_add_entity (self->world, bust);
	}
	if (g->eyes != NULL)
	{
		g_autoptr(LrgEntity3D) eyes = lrg_entity3d_new_with_name ("eyes");
		g_autoptr(LrgMaterial) wet = skin_material (0.12f);

		body = lrg_mesh_renderer_component_new_mesh_data (g->eyes);
		lrg_mesh_renderer_component_set_material (body, G_OBJECT (wet));
		lrg_entity3d_add_component (eyes, LRG_COMPONENT (body));
		g_object_unref (body);            /* the entity has it */
		(void) lrg_entity3d_set_parent (eyes, self->head, FALSE);
	}
	{
		LrgGroomComponent      *fur = lrg_groom_component_new (g->coat);
		g_autoptr(LrgEntity3D)  entity = lrg_entity3d_new_with_name ("hair");

		g_object_set (fur, "best-detail", LRG_GROOM_DETAIL_FULL, "card-distance", 1000.0f, "simple-distance", 2000.0f, "motion-distance", 1000.0f,
		              "motion-response", 0.0f, NULL);
		if (g->motion != NULL)
		{
			self->motion = g_object_ref (g->motion);
			if (g->bust != NULL)
				add_shoulders (self);
			lrg_groom_component_set_motion (fur, g->motion);
		}
		lrg_entity3d_add_component (entity, LRG_COMPONENT (fur));
		g_object_unref (fur);
		(void) lrg_entity3d_set_parent (entity, self->head, FALSE);
		g_ptr_array_add (self->furs, g_object_ref (fur));
		g_ptr_array_add (self->entities, g_steal_pointer (&entity));
	}
	if (self->wet)
		wet_through (self);
	self->count++;
}

static void begin (EditorHairHead *self);

static void
on_grown (GObject      *source,
          GAsyncResult *result,
          gpointer      user_data)
{
	GTask            *task = G_TASK (result);
	GCancellable     *cancellable = g_task_get_cancellable (task);
	EditorHairHead   *self = g_object_get_data (G_OBJECT (cancellable), "head");
	g_autoptr(GError) error = NULL;
	const gboolean    good = g_task_propagate_boolean (task, &error);

	/* the head has gone meanwhile */
	if (self == NULL)
		return;
	g_clear_object (&self->growing);
	self->took = (gdouble) (g_get_monotonic_time () - self->begun) / G_USEC_PER_SEC;
	g_free (self->error);
	self->error = g_strdup (good ? "" : error->message);
	if (good)
	{
		Growth *g = g_task_get_task_data (task);

		show (self, g);
		self->drafted = g->draft;
		g_object_get (g->style, "strands", &self->strands, NULL);
	}
	begin (self);
}

/* what is wanted, when nothing else grows */
static void
begin (EditorHairHead *self)
{
	g_autoptr(GTask) task = NULL;
	Growth          *g;

	if (self->growing != NULL || self->wanted == NULL)
		return;
	self->growing = g_cancellable_new ();
	self->begun = g_get_monotonic_time ();
	g_object_set_data (G_OBJECT (self->growing), "head", self);
	g = g_new0 (Growth, 1);
	/* a draft changes it, and @last may be the same one */
	g->style = lrg_hair_style_copy (self->wanted);
	g_clear_object (&self->wanted);
	g->mesh = g_strdup (self->mesh);
	g->draft = self->quick;
	if (g->draft)
	{
		guint  strands;
		gfloat width;

		g_object_get (g->style, "strands", &strands, "width", &width, NULL);
		if (strands / DRAFT_PART >= 1000u)
			g_object_set (g->style, "strands", strands / DRAFT_PART, "width", MIN (width * DRAFT_WIDER, 0.01f), NULL);
		else
			g->draft = FALSE;
	}
	task = g_task_new (NULL, self->growing, on_grown, NULL);
	g_task_set_task_data (task, g, growth_free);
	g_task_run_in_thread (task, grow);
}

EditorHairHead *
editor_hair_head_new (void)
{
	EditorHairHead *self = g_new0 (EditorHairHead, 1);

	self->error = g_strdup ("");
	self->furs = g_ptr_array_new_with_free_func (g_object_unref);
	self->entities = g_ptr_array_new_with_free_func (g_object_unref);
	return self;
}

void
editor_hair_head_free (EditorHairHead *self)
{
	if (self == NULL)
		return;
	if (self->growing != NULL)
	{
		g_object_set_data (G_OBJECT (self->growing), "head", NULL);
		g_cancellable_cancel (self->growing);
		g_clear_object (&self->growing);
	}
	clear_world (self);
	g_clear_object (&self->renderer);
	g_ptr_array_unref (self->furs);
	g_ptr_array_unref (self->entities);
	g_clear_object (&self->wanted);
	g_clear_object (&self->last);
	g_free (self->mesh);
	g_free (self->error);
	g_free (self);
}

void
editor_hair_head_set_style (EditorHairHead *self,
                            LrgHairStyle   *style)
{
	g_clear_object (&self->wanted);
	self->wanted = lrg_hair_style_copy (style);
	g_clear_object (&self->last);
	self->last = g_object_ref (self->wanted);
	/* the first is not waited for with less than all of it */
	self->quick = self->count > 0;
	self->rested = 0.0f;
	begin (self);
}

void
editor_hair_head_set_mesh (EditorHairHead *self,
                           const gchar    *path)
{
	if (!g_set_str (&self->mesh, path) || self->last == NULL)
		return;
	self->quick = FALSE;
	g_clear_object (&self->wanted);
	self->wanted = lrg_hair_style_copy (self->last);
	begin (self);
}

gboolean
editor_hair_head_is_busy (EditorHairHead *self)
{
	return self->growing != NULL || self->wanted != NULL || self->drafted;
}

guint
editor_hair_head_get_count (EditorHairHead *self)
{
	return self->count;
}

guint
editor_hair_head_get_strands (EditorHairHead *self)
{
	return self->strands;
}

gdouble
editor_hair_head_get_took (EditorHairHead *self)
{
	return self->took;
}

const gchar *
editor_hair_head_get_error (EditorHairHead *self)
{
	return self->error;
}

void
editor_hair_head_set_wind (EditorHairHead *self,
                           gfloat          speed)
{
	self->wind = speed;
}

void
editor_hair_head_set_turns (EditorHairHead *self,
                            gboolean        turns)
{
	if (self->turns == turns)
		return;
	self->turns = turns;
	self->time = 0.0f;
}

void
editor_hair_head_set_wet (EditorHairHead *self,
                          gboolean        wet)
{
	if (self->wet == wet)
		return;
	self->wet = wet;
	wet_through (self);
}

gdouble
editor_hair_head_get_water (EditorHairHead *self)
{
	LrgCoatTotals t;

	if (self->water == NULL)
		return 0.0;
	lrg_coat_water_get_totals (self->water, &t);
	return t.mass;
}

gdouble
editor_hair_head_get_sway (EditorHairHead *self)
{
	guint         n = 0, nodes = 0, i;
	const gfloat *s = self->motion != NULL ? lrg_groom_motion_get_shifts (self->motion, &n, &nodes) : NULL;
	gdouble       sum = 0.0;

	for (i = 0; s != NULL && i < n; i++)
	{
		const gfloat *end = s + 4 * ((i + 1) * nodes - 1);

		sum += sqrt (end[0] * end[0] + end[1] * end[1] + end[2] * end[2]);
	}
	return n > 0 ? sum / n : 0.0;
}

void
editor_hair_head_step (EditorHairHead *self,
                       gfloat          delta)
{
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat              q[4], gust;
	guint               i;

	self->rested += MAX (delta, 0.0f);
	if (self->drafted && self->growing == NULL && self->wanted == NULL && self->rested >= DRAFT_REST)
	{
		self->wanted = lrg_hair_style_copy (self->last);
		self->quick = FALSE;
		self->drafted = FALSE;
	}
	begin (self);
	if (self->world == NULL || !(delta > 0.0f))
		return;
	delta = MIN (delta, 0.05f);
	self->time += delta;
	lrg_math3d_quat_from_axis_angle (up, self->turns ? TURN_ANGLE * sinf (2.0f * (gfloat) G_PI * self->time / TURN_PERIOD) : 0.0f, q);
	lrg_entity3d_set_rotation (self->head, q);
	/* wind is never even; how it comes and goes is a guess, as the seconds are */
	gust = self->wind * (0.75f + 0.25f * sinf (2.1f * self->time) + 0.15f * sinf (5.3f * self->time));
	for (i = 0; i < self->furs->len; i++)
		lrg_groom_component_set_wind (g_ptr_array_index (self->furs, i), -0.35f * gust / 8.0f, 0.0f, -gust / 8.0f);
	if (self->motion != NULL)
		lrg_groom_motion_set_wind (self->motion, -0.35f * gust, 0.0f, -gust);
	if (self->water != NULL)
	{
		LrgConditionWeather weather;

		lrg_condition_weather_init (&weather);
		weather.wind = gust;
		lrg_coat_water_set_pose (self->water, lrg_entity3d_peek_world_matrix (self->head), NULL);
		lrg_coat_water_set_weather (self->water, &weather);
		lrg_coat_water_advance (self->water, delta);
	}
	lrg_world3d_step (self->world, delta);
}

void
editor_hair_head_draw (EditorHairHead *self,
                       gfloat          width,
                       gfloat          height,
                       gfloat          yaw,
                       gfloat          pitch,
                       gfloat          near,
                       const GrlColor *background)
{
	static const GrlColor ambient = { 128, 132, 142, 255 };
	LrgWorld3DView        view;
	const gfloat          away = 0.88f * near;

	if (!IsWindowReady ())
		return;
	if (self->renderer == NULL)
	{
		g_autoptr(LrgPostProcessor) post = lrg_post_processor_new (1, 1);
		g_autoptr(LrgFxaa)          fxaa = lrg_fxaa_new ();

		lrg_post_processor_add_effect (post, LRG_POST_EFFECT (fxaa));
		self->renderer = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_flags (self->renderer, LRG_WORLD3D_RENDER_FLAG_CLEAR | LRG_WORLD3D_RENDER_FLAG_SHADOWS | LRG_WORLD3D_RENDER_FLAG_POST);
		/* the ends of hairs are stairs without it */
		lrg_world3d_renderer_set_post_processor (self->renderer, post);
		lrg_world3d_renderer_set_fallback_sun (self->renderer, FALSE);
		lrg_world3d_renderer_set_ambient (self->renderer, &ambient);
	}
	lrg_world3d_renderer_set_background (self->renderer, background);
	if (self->world == NULL)
	{
		ClearBackground ((Color) { background->r, background->g, background->b, 255 });
		return;
	}
	lrg_world3d_view_init (&view, MAX (width, 1.0f), MAX (height, 1.0f));
	view.target[0] = -0.01f;
	view.target[1] = MIDDLE_Y - 0.045f;
	view.target[2] = 0.0f;
	view.position[0] = view.target[0] + cosf (yaw) * cosf (pitch) * away;
	view.position[1] = view.target[1] + sinf (pitch) * away;
	view.position[2] = view.target[2] + sinf (yaw) * cosf (pitch) * away;
	view.fovy = 34.0f;
	view.near_plane = 0.02f;
	view.far_plane = 20.0f;
	(void) lrg_world3d_renderer_render_view (self->renderer, self->world, &view);
}

void
editor_hair_head_drop_gpu (EditorHairHead *self)
{
	/* the hair has buffers on the card; it grows again when it is looked at */
	clear_world (self);
	g_clear_object (&self->renderer);
	if (self->last != NULL)
	{
		g_clear_object (&self->wanted);
		self->wanted = lrg_hair_style_copy (self->last);
		self->quick = FALSE;
		self->drafted = FALSE;
	}
}
