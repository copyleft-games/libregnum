/* lrg-liquid-bubbles-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A bubble is a ball that light passes in the middle and that is a mirror
 * outside of 0.75 of its radius, where water sends all of it back.  Steam is
 * what is seen of vapour: droplets, until the air around has taken them up.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-liquid-bubbles-component.h"
#include "lrg-liquid-private.h"
#include "lrg-liquid-component-private.h"
#include "lrg-liquid-air-private.h"
#include "lrg-liquid-sound.h"
#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-sound-private.h"
#include "../graphics/lrg-glsl-private.h"
#include "../graphics/lrg-light-set-private.h"
#include "../lighting/lrg-environment-glsl-private.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"

#define PUFFS       (192u)
#define PUFF_TIME   (0.04)        /* s between two */
#define MOST_AGE    (12.0f)       /* s */
#define DRY_AIR     (8.6e-3f)     /* kg/m3 that air of 20 degrees, half saturated, still takes */
#define DROPS       (300.0f)      /* m2/kg: what droplets of 5 um hide, 3 / (2 rho r) */
#define ONE_PASCAL  (93.9794f)    /* dB */
#define RATE        (48000u)

/* ==========================================================================
 * Every liquid of the level
 * ========================================================================== */

#define LRG_TYPE_LIQUID_ALL (_lrg_liquid_all_get_type ())
G_GNUC_INTERNAL G_DECLARE_FINAL_TYPE (LrgLiquidAll, _lrg_liquid_all, LRG, LIQUID_ALL, GObject)

struct _LrgLiquidAll
{
	GObject      parent_instance;
	LrgBuoyancy *buoyancy;       /* ref, or NULL when the level has gone */
};

static gboolean
all_sample (LrgLiquidField  *field,
            const gfloat    *point,
            LrgLiquidSample *out)
{
	LrgLiquidAll *self = LRG_LIQUID_ALL (field);

	return self->buoyancy != NULL && _lrg_buoyancy_sample (self->buoyancy, point, out);
}

static void
all_field_init (LrgLiquidFieldInterface *iface)
{
	iface->sample = all_sample;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLiquidAll, _lrg_liquid_all, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_LIQUID_FIELD, all_field_init))

static void
_lrg_liquid_all_dispose (GObject *object)
{
	g_clear_object (&LRG_LIQUID_ALL (object)->buoyancy);
	G_OBJECT_CLASS (_lrg_liquid_all_parent_class)->dispose (object);
}

static void
_lrg_liquid_all_class_init (LrgLiquidAllClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = _lrg_liquid_all_dispose;
}

static void
_lrg_liquid_all_init (LrgLiquidAll *self)
{
}

/* ==========================================================================
 * The component
 * ========================================================================== */

typedef struct
{
	gfloat p[3];
	gfloat v[3];
	gfloat mass;        /* kg of vapour, 0: none */
	gfloat radius;
	gfloat age;
	gfloat seed;
} Puff;

struct _LrgLiquidBubblesComponent
{
	LrgComponent       parent_instance;

	gchar             *liquid;
	gfloat             rate;
	gfloat             diameter;
	gfloat             radius;
	gfloat             power;
	gfloat             mass;
	gfloat             temperature;
	guint              max;

	LrgLiquidBubbles  *bubbles;
	LrgLiquidAll      *all;
	LrgLiquidFloating *floats;
	LrgLiquidSound    *sound;
	LrgAirSound       *plays_in;    /* ref */
	guint              playing;     /* its number there */
	gdouble            owed;        /* m3 of air */
	gdouble            steam;       /* kg so far */
	gdouble            hanging;     /* of it in no puff yet */
	gdouble            since;       /* s since the last puff */
	gdouble            flow;        /* m3/s of vapour, smoothed */
	Puff               puffs[PUFFS];
	guint              next;
	GRand             *rand;
	LiquidWind         wind;
	guint              wait;
	GWeakRef           air;

	gboolean           tried;
	gboolean           ok;
	Shader             shader;
	guint              vao;
	guint              vbo;
	guint              vbo_room;
	GArray            *quads;       /* 8 floats each */
	guint              drawn;       /* quads of the last picture */
};

G_DEFINE_FINAL_TYPE (LrgLiquidBubblesComponent, lrg_liquid_bubbles_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_LIQUID,
	PROP_RATE,
	PROP_DIAMETER,
	PROP_RADIUS,
	PROP_POWER,
	PROP_MASS,
	PROP_TEMPERATURE,
	PROP_MAX,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

static void
fall_silent (LrgLiquidBubblesComponent *self)
{
	if (self->plays_in != NULL && self->playing != 0)
		lrg_air_sound_stop (self->plays_in, self->playing);
	self->playing = 0;
	g_clear_object (&self->plays_in);
}

static void
let_go (LrgLiquidBubblesComponent *self)
{
	fall_silent (self);
	if (self->all != NULL)
		g_clear_object (&self->all->buoyancy);
	g_clear_object (&self->all);
	g_clear_object (&self->bubbles);
	g_clear_object (&self->sound);
	g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
	self->owed = 0.0;
}

static void
heat (LrgLiquidBubblesComponent *self,
      const gfloat              *at)
{
	lrg_liquid_bubbles_set_boiling (self->bubbles, at, self->radius, self->mass, self->temperature, self->power);
}

static gboolean
ensure_bubbles (LrgLiquidBubblesComponent *self,
                LrgWorld3D                *world,
                const gfloat              *at)
{
	LrgDynamicsWorld    *physics = lrg_world3d_get_physics (world);
	g_autoptr(LrgLiquid) liquid = NULL;

	if (self->floats != NULL && self->floats->physics != physics)
		let_go (self);
	if (physics == NULL)
		return FALSE;
	if (self->bubbles != NULL)
		return TRUE;
	self->floats = _lrg_liquid_floating_join (physics);
	self->all = g_object_new (LRG_TYPE_LIQUID_ALL, NULL);
	self->all->buoyancy = g_object_ref (self->floats->buoyancy);
	liquid = lrg_liquid_new_preset (self->liquid);
	if (liquid == NULL)
	{
		g_warning ("LrgLiquidBubblesComponent: there is no liquid '%s'", self->liquid);
		liquid = lrg_liquid_new_preset (NULL);
	}
	self->bubbles = lrg_liquid_bubbles_new (liquid, LRG_LIQUID_FIELD (self->all), self->max, g_rand_int (self->rand));
	self->sound = lrg_liquid_sound_new (liquid, RATE, g_rand_int (self->rand));
	lrg_liquid_bubbles_set_sound (self->bubbles, self->sound);
	heat (self, at);
	return TRUE;
}

/* Heard where they burst, while there is an air-sound3d. */
static void
play (LrgLiquidBubblesComponent *self,
      LrgWorld3D                *world,
      const gfloat              *at)
{
	LrgAirSoundComponent *listens = lrg_air_sound_component_find (world);
	LrgAirSound          *system = listens != NULL ? lrg_air_sound_component_get_sound (listens) : NULL;
	const gboolean        below = listens != NULL && _lrg_air_sound_component_is_under (listens);
	LrgLiquidSample       s;
	gfloat                top[3] = { at[0], at[1], at[2] };

	if (system != self->plays_in)
	{
		fall_silent (self);
		if (system != NULL)
			self->plays_in = g_object_ref (system);
	}
	if (system == NULL || !_lrg_buoyancy_sample (self->floats->buoyancy, at, &s))
		return;
	top[1] = s.surface + 0.02f;
	lrg_liquid_sound_set_below (self->sound, below);
	if (self->playing == 0 || !lrg_air_sound_is_playing (system, self->playing))
		self->playing = lrg_air_sound_play_source (system, LRG_AUDIO_SOURCE (self->sound), ONE_PASCAL, top);
	else
		lrg_air_sound_move (system, self->playing, top, NULL);
	if (self->playing != 0)
		lrg_air_sound_set_gain (system, self->playing, below ? 0.5f : 1.0f);
}

/* ==========================================================================
 * Steam
 * ========================================================================== */

/* Vapour rises over the liquid as a plume does: w = 4.7 (B / z)^(1/3) in the
 * middle (Morton, Taylor and Turner 1956, with the numbers of Shabbir and
 * George 1994), and gets wider by a ninth of the way. */
static void
move_steam (LrgLiquidBubblesComponent *self,
            LrgWorld3D                *world,
            const gfloat              *at,
            gdouble                    made,
            gfloat                     dt)
{
	LrgLiquidSample s;
	gfloat          surface = at[1];
	gfloat          weather;
	gboolean        blows;
	guint           i;

	self->hanging += made;
	self->since += dt;
	self->flow += (made / 0.598 / dt - self->flow) * (1.0 - exp (-dt / 0.5));
	if (_lrg_buoyancy_sample (self->floats->buoyancy, at, &s))
		surface = s.surface;
	if (self->since >= PUFF_TIME && self->hanging > 1e-7)
	{
		Puff         *q = &self->puffs[self->next++ % PUFFS];
		const gdouble r = self->radius * sqrt (g_rand_double (self->rand));
		const gdouble a = 2.0 * G_PI * g_rand_double (self->rand);

		memset (q, 0, sizeof *q);
		q->p[0] = at[0] + (gfloat) (r * cos (a));
		q->p[1] = surface + 0.02f;
		q->p[2] = at[2] + (gfloat) (r * sin (a));
		q->mass = (gfloat) self->hanging;
		q->radius = MAX (0.5f * self->radius, 0.03f);
		q->seed = (gfloat) g_rand_double_range (self->rand, 0.0, 100.0);
		self->hanging = 0.0;
		self->since = 0.0;
	}
	blows = _lrg_liquid_wind_take (&self->wind, world, &weather);
	for (i = 0; i < PUFFS; i++)
	{
		Puff         *q = &self->puffs[i];
		const gdouble z = MAX (q->p[1] - surface, 0.05f) + 4.0 * self->radius;
		const gdouble rise = 4.7 * cbrt (9.81 * 0.4 * self->flow / z);
		gfloat        wind[3] = { 0.0f, 0.0f, 0.0f };
		gfloat        way;

		if (q->mass <= 0.0f)
			continue;
		q->age += dt;
		if (blows)
			_lrg_liquid_wind_at (q->p, wind, &self->wind);
		if (!liquid_is_finite3 (wind))
			memset (wind, 0, sizeof wind);
		q->v[0] += (wind[0] - q->v[0]) * (1.0f - expf (-dt / 0.3f));
		q->v[1] = (gfloat) MIN (rise, 3.0) + wind[1];
		q->v[2] += (wind[2] - q->v[2]) * (1.0f - expf (-dt / 0.3f));
		way = sqrtf (q->v[0] * q->v[0] + q->v[1] * q->v[1] + q->v[2] * q->v[2]) * dt;
		q->p[0] += q->v[0] * dt;
		q->p[1] += q->v[1] * dt;
		q->p[2] += q->v[2] * dt;
		q->radius += 0.11f * way + 0.01f * dt;
		if (q->age > MOST_AGE || q->mass < DRY_AIR * 4.18879f * q->radius * q->radius * q->radius)
			q->mass = 0.0f;
	}
}

/* And is in the air of the room. */
static void
wet_the_room (LrgLiquidBubblesComponent *self,
              LrgWorld3D                *world,
              const gfloat              *at,
              gdouble                    made)
{
	LrgAirFlowComponent *air;
	LrgAirFlow          *flow;
	LrgAirSample         here;

	if (!(made > 0.0))
		return;
	air = _lrg_air_flow_component_seek (&self->air, &self->wait, world);
	flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	if (flow == NULL || !lrg_air_flow_sample (flow, at, &here) || here.outside || here.room == 0)
		return;
	(void) lrg_air_gas_release (lrg_air_flow_get_gas (flow), here.room, LRG_AIR_WATER_VAPOUR, made, 373.15);
}

static void
lrg_liquid_bubbles_component_fixed_update (LrgComponent *component,
                                           gfloat        step)
{
	LrgLiquidBubblesComponent *self = LRG_LIQUID_BUBBLES_COMPONENT (component);
	LrgEntity3D               *entity = lrg_component_get_entity (component);
	LrgWorld3D                *world = lrg_component_get_world3d (component);
	const gdouble              one = G_PI / 6.0 * self->diameter * self->diameter * self->diameter;
	gfloat                     at[3];
	gfloat                     above[3];
	LrgLiquidSample            s;
	gdouble                    gas;
	gdouble                    steam;

	if (entity == NULL || world == NULL || !(step > 0.0f))
		return;
	lrg_entity3d_get_world_position (entity, at);
	if (!liquid_is_finite3 (at) || !ensure_bubbles (self, world, at))
		return;
	self->owed += (gdouble) self->rate * step;
	if (self->owed >= one)
	{
		/* no liquid, no bubbles; and what cannot be shown does not come later
		 * all at once */
		if (lrg_liquid_bubbles_add (self->bubbles, at, self->radius, (gfloat) (floor (self->owed / one) * one), self->diameter) > 0)
			self->owed -= floor (self->owed / one) * one;
		else
			self->owed = fmod (self->owed, one);
	}
	_lrg_liquid_bubbles_move_fire (self->bubbles, at);
	lrg_liquid_bubbles_advance (self->bubbles, step, 101325.0f, &gas, &steam);
	self->steam += steam;
	move_steam (self, world, at, steam, step);
	memcpy (above, at, sizeof above);
	if (_lrg_buoyancy_sample (self->floats->buoyancy, at, &s))
		above[1] = s.surface + 0.1f;
	wet_the_room (self, world, above, steam);
	play (self, world, at);
}

/* ==========================================================================
 * How it looks
 * ========================================================================== */

static const gchar quad_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec4 place;\n"      /* and the radius */
	"layout(location = 1) in vec4 what;\n"       /* 0 a bubble, 1 steam; how thick; -, - */
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"uniform float height;\n"                    /* of the picture, pixels */
	"out vec2 corner;\n"
	"out vec3 middle;\n"
	"flat out vec4 how;\n"
	"void main() {\n"
	"    int k = gl_VertexID;\n"
	"    corner = vec2(k == 1 || k == 2 || k == 4 ? 1.0 : -1.0, k == 2 || k == 4 || k == 5 ? 1.0 : -1.0);\n"
	"    vec4 c = view * vec4(place.xyz, 1.0);\n"
	"    middle = c.xyz;\n"
	"    float w = projection[2][3] * c.z + projection[3][3];\n"
	/* smaller than a pixel it covers less of one, and does not vanish */
	"    float pixel = max(w, 1e-4) / (projection[1][1] * 0.5 * height);\n"
	"    float r = max(place.w, 0.7 * pixel);\n"
	"    how = vec4(what.x, what.y, min(place.w * place.w / (r * r), 1.0), what.z);\n"
	"    gl_Position = projection * vec4(c.xy + corner * r, c.z, 1.0);\n"
	"}\n";

static const gchar quad_fs[] =
	LRG_GLSL_HEADER
	"in vec2 corner;\n"
	"in vec3 middle;\n"
	"flat in vec4 how;\n"
	"uniform mat4 toWorld;\n"
	"uniform vec3 sunDir;\n"
	"uniform float linearOut;\n"
	"const float LRG_PI = 3.14159265;\n"
	LRG_ENV_GLSL
	"out vec4 finalColor;\n"
	"float hash(vec3 p) { return fract(sin(dot(p, vec3(12.9898, 78.233, 37.719))) * 43758.5453); }\n"
	"float noise(vec3 p) {\n"
	"    vec3 i = floor(p);\n"
	"    vec3 f = fract(p);\n"
	"    f = f * f * (3.0 - 2.0 * f);\n"
	"    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),\n"
	"               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);\n"
	"}\n"
	"vec3 to_display(vec3 c) { return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)); }\n"
	"void main() {\n"
	"    float r2 = dot(corner, corner);\n"
	"    if (r2 > 1.0) discard;\n"
	"    vec3 n = vec3(corner, sqrt(1.0 - r2));\n"
	"    vec3 wn = normalize(mat3(toWorld) * n);\n"
	"    vec3 light = mix(vec3(0.35, 0.38, 0.42), vec3(0.75, 0.80, 0.85), wn.y * 0.5 + 0.5);\n"
	"    if (lrg_env_active()) {\n"
	"        lrg_env_set_point((toWorld * vec4(middle, 1.0)).xyz);\n"
	"        light = lrg_env_diffuse(wn) + 0.05;\n"
	"    }\n"
	"    float sun = max(dot(wn, -normalize(sunDir)), 0.0);\n"
	"    vec4 c;\n"
	"    if (how.x > 0.5) {\n"
	/* through the middle there is most of it, and none at the rim; and it is
	 * in rags, as what is mixed with air is */
	"        vec3 p = vec3(corner * 1.7, how.w);\n"
	"        float rags = 0.65 * noise(p) + 0.35 * noise(p * 2.7 + 5.0);\n"
	"        float t = how.y * (1.0 - r2) * (1.0 - r2) * smoothstep(0.15, 0.85, rags + 0.35 * (1.0 - r2)) * 1.4;\n"
	"        c = vec4(light * (0.9 + 0.3 * sun), 1.0 - exp(-t));\n"
	"    } else {\n"
	"        float mirror = smoothstep(0.68, 0.80, sqrt(r2));\n"
	"        vec3 v = normalize(mat3(toWorld) * vec3(0.0, 0.0, 1.0));\n"
	"        vec3 back = reflect(-v, wn);\n"
	"        vec3 sky = lrg_env_active() ? lrg_env_specular(back, back, 0.1)\n"
	"                                    : mix(vec3(0.25, 0.32, 0.36), vec3(0.75, 0.85, 0.9), back.y * 0.5 + 0.5);\n"
	"        float glint = pow(max(dot(back, -normalize(sunDir)), 0.0), 60.0);\n"
	"        c = vec4(sky + glint * 2.0, (0.10 + 0.75 * mirror) * how.z);\n"
	"        c.a = max(c.a, min(glint, 1.0) * how.z);\n"
	"    }\n"
	"    finalColor = vec4(linearOut > 0.5 ? c.rgb : to_display(c.rgb), c.a);\n"
	"}\n";

static gboolean
ensure_shader (LrgLiquidBubblesComponent *self)
{
	if (self->tried)
		return self->ok;
	if (!IsWindowReady ())
		return FALSE;
	self->tried = TRUE;
	self->shader = lrg_glsl_load_shader (quad_vs, quad_fs);
	self->ok = self->shader.id != rlGetShaderIdDefault ();
	if (!self->ok)
		g_warning ("LrgLiquidBubblesComponent: a shader did not compile");
	self->vao = rlLoadVertexArray ();
	return self->ok;
}

static void
release_gpu (LrgLiquidBubblesComponent *self)
{
	if (!self->tried || !IsWindowReady ())
		return;
	UnloadShader (self->shader);
	rlUnloadVertexArray (self->vao);
	if (self->vbo != 0)
		rlUnloadVertexBuffer (self->vbo);
	self->vbo = self->vbo_room = 0;
	self->tried = self->ok = FALSE;
}

typedef struct
{
	gfloat quad[8];
	gfloat away;
} Far;

static gint
compare_far (gconstpointer a,
             gconstpointer b)
{
	const gfloat x = ((const Far *) a)->away;
	const gfloat y = ((const Far *) b)->away;

	return x > y ? -1 : x < y;
}

/* Bubbles (@steam FALSE) or puffs, the furthest first. */
static guint
collect_quads (LrgLiquidBubblesComponent *self,
               gboolean                   steam,
               Matrix                     view)
{
	g_autoptr(GArray) far = g_array_new (FALSE, FALSE, sizeof (Far));
	guint             n = 0;
	guint             i;

	if (steam)
	{
		for (i = 0; i < PUFFS; i++)
		{
			const Puff *q = &self->puffs[i];
			gfloat      volume;
			gfloat      wet;
			Far         f;

			if (q->mass <= 0.0f)
				continue;
			volume = 4.18879f * q->radius * q->radius * q->radius;
			/* what the air of the puff has not taken yet hangs in it as drops */
			wet = MAX (q->mass - DRY_AIR * volume, 0.0f);
			memset (&f, 0, sizeof f);
			memcpy (f.quad, q->p, 3 * sizeof (gfloat));
			f.quad[3] = q->radius;
			f.quad[4] = 1.0f;
			/* at first it is vapour, and is not seen */
			f.quad[6] = q->seed + 0.3f * q->age;
			f.quad[5] = MIN (DROPS * wet / volume * 2.0f * q->radius, 6.0f) * CLAMP (q->age / 0.25f, 0.0f, 1.0f);
			g_array_append_val (far, f);
		}
	}
	else if (self->bubbles != NULL)
	{
		const gfloat *b = lrg_liquid_bubbles_get (self->bubbles, &n);

		for (i = 0; i + 3 < n; i += 4)
		{
			Far f;

			memset (&f, 0, sizeof f);
			memcpy (f.quad, &b[i], 3 * sizeof (gfloat));
			f.quad[3] = 0.5f * b[i + 3];
			g_array_append_val (far, f);
		}
	}
	for (i = 0; i < far->len; i++)
	{
		Far *f = &g_array_index (far, Far, i);

		f->away = -(view.m2 * f->quad[0] + view.m6 * f->quad[1] + view.m10 * f->quad[2] + view.m14);
	}
	g_array_sort (far, compare_far);
	g_array_set_size (self->quads, 0);
	for (i = 0; i < far->len; i++)
		g_array_append_vals (self->quads, g_array_index (far, Far, i).quad, 8);
	return far->len;
}

typedef struct
{
	LrgLiquidBubblesComponent *self;
	gboolean                   steam;
} BubblesDraw;

static void
bubbles_draw_free (gpointer data)
{
	g_object_unref (((BubblesDraw *) data)->self);
	g_free (data);
}

static void
draw_quads (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	const BubblesDraw         *d = item->user_data;
	LrgLiquidBubblesComponent *self = d->self;
	LrgWorld3DRenderer        *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet               *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;
	const Matrix               view = rlGetMatrixModelview ();
	const Matrix               projection = rlGetMatrixProjection ();
	const gfloat               height = (gfloat) MAX (rlGetFramebufferHeight (), 1);
	const gfloat               linear = lights != NULL && lrg_light_set_get_output_linear (lights) ? 1.0f : 0.0f;
	gfloat                     sun[3] = { -0.4f, -0.8f, -0.4f };
	Matrix                     back = view;
	guint                      n;
	guint                      i;
	gint                       unit;

	if (category != LRG_RENDER_CATEGORY_TRANSPARENT || (renderer != NULL && lrg_world3d_renderer_is_depth_pass (renderer)) ||
	    !ensure_shader (self))
		return;
	n = collect_quads (self, d->steam, view);
	if (n == 0)
		return;
	self->drawn += n;
	if (renderer != NULL)
		lrg_world3d_renderer_get_sun_direction (renderer, sun);
	rlDrawRenderBatchActive ();
	if (self->vbo_room < n)
	{
		if (self->vbo != 0)
			rlUnloadVertexBuffer (self->vbo);
		self->vbo_room = n + n / 2;
		self->vbo = rlLoadVertexBuffer (NULL, (gint) (self->vbo_room * 32), TRUE);
	}
	rlUpdateVertexBuffer (self->vbo, self->quads->data, (gint) (n * 32), 0);
	rlEnableVertexArray (self->vao);
	rlEnableVertexBuffer (self->vbo);
	for (i = 0; i < 2; i++)
	{
		rlSetVertexAttribute (i, 4, RL_FLOAT, FALSE, 32, (gint) i * 16);
		rlEnableVertexAttribute (i);
		rlSetVertexAttributeDivisor (i, 1);
	}
	rlDisableVertexBuffer ();
	/* the way back of a view that only turns and moves */
	back.m0 = view.m0;  back.m1 = view.m4;  back.m2 = view.m8;
	back.m4 = view.m1;  back.m5 = view.m5;  back.m6 = view.m9;
	back.m8 = view.m2;  back.m9 = view.m6;  back.m10 = view.m10;
	back.m12 = -(view.m0 * view.m12 + view.m1 * view.m13 + view.m2 * view.m14);
	back.m13 = -(view.m4 * view.m12 + view.m5 * view.m13 + view.m6 * view.m14);
	back.m14 = -(view.m8 * view.m12 + view.m9 * view.m13 + view.m10 * view.m14);
	rlEnableShader (self->shader.id);
	rlSetUniformMatrix (GetShaderLocation (self->shader, "view"), view);
	rlSetUniformMatrix (GetShaderLocation (self->shader, "projection"), projection);
	rlSetUniformMatrix (GetShaderLocation (self->shader, "toWorld"), back);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "height"), &height, SHADER_UNIFORM_FLOAT);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "linearOut"), &linear, SHADER_UNIFORM_FLOAT);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "sunDir"), sun, SHADER_UNIFORM_VEC3);
	rlEnableShader (self->shader.id);
	unit = lrg_light_set_hook_unit_first ();
	lrg_environment_bind_private (lights != NULL ? lrg_light_set_get_environment (lights) : NULL, self->shader.id, &unit);
	rlActiveTextureSlot (0);
	rlEnableDepthTest ();
	rlDisableDepthMask ();
	rlEnableColorBlend ();
	rlSetBlendMode (RL_BLEND_ALPHA);
	rlDisableBackfaceCulling ();
	rlEnableVertexArray (self->vao);
	rlDrawVertexArrayInstanced (0, 6, (gint) n);
	rlDisableVertexArray ();
	rlEnableBackfaceCulling ();
	rlEnableDepthMask ();
	rlDisableShader ();
}

static void
lrg_liquid_bubbles_component_collect_render (LrgComponent  *component,
                                             LrgRenderList *list)
{
	LrgLiquidBubblesComponent *self = LRG_LIQUID_BUBBLES_COMPONENT (component);
	LrgEntity3D               *entity = lrg_component_get_entity (component);
	guint                      pass;

	if (entity == NULL || self->bubbles == NULL)
		return;
	for (pass = 0; pass < 2; pass++)
	{
		LrgRenderItem    item;
		LrgBoundingBox3D local;
		BubblesDraw     *d;
		gfloat           lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
		gfloat           hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
		guint            n = 0;
		guint            i;
		guint            k;

		if (pass == 0)
		{
			const gfloat *b = lrg_liquid_bubbles_get (self->bubbles, &n);

			for (i = 0; i + 3 < n; i += 4)
				for (k = 0; k < 3; k++)
				{
					lo[k] = MIN (lo[k], b[i + k] - b[i + 3]);
					hi[k] = MAX (hi[k], b[i + k] + b[i + 3]);
				}
		}
		else
			for (i = 0; i < PUFFS; i++)
				for (k = 0; k < 3 && self->puffs[i].mass > 0.0f; k++)
				{
					lo[k] = MIN (lo[k], self->puffs[i].p[k] - self->puffs[i].radius);
					hi[k] = MAX (hi[k], self->puffs[i].p[k] + self->puffs[i].radius);
				}
		if (lo[0] > hi[0])
			continue;
		lrg_render_item_init_for_entity (&item, entity, component);
		memset (item.world_matrix, 0, sizeof item.world_matrix);
		item.world_matrix[0] = item.world_matrix[5] = item.world_matrix[10] = item.world_matrix[15] = 1.0f;
		local.min.x = lo[0];
		local.min.y = lo[1];
		local.min.z = lo[2];
		local.max.x = hi[0];
		local.max.y = hi[1];
		local.max.z = hi[2];
		item.kind = LRG_RENDER_ITEM_CUSTOM;
		item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED);
		/* bubbles before the liquid, which is looked through; steam after it */
		item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | (pass == 0 ? 0x200u : 0x203u);
		lrg_render_item_set_local_bounds (&item, &local);
		if (!lrg_render_list_accepts (list, &item))
			continue;
		d = g_new0 (BubblesDraw, 1);
		d->self = g_object_ref (self);
		d->steam = pass == 1;
		item.draw_func = draw_quads;
		item.user_data = d;
		item.user_data_destroy = bubbles_draw_free;
		lrg_render_list_add (list, &item);
	}
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
on_enabled (LrgLiquidBubblesComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		let_go (self);
}

static void
lrg_liquid_bubbles_component_world_exited (LrgComponent *component,
                                           LrgWorld3D   *world)
{
	let_go (LRG_LIQUID_BUBBLES_COMPONENT (component));
}

static void
lrg_liquid_bubbles_component_get_property (GObject    *object,
                                           guint       prop_id,
                                           GValue     *value,
                                           GParamSpec *pspec)
{
	LrgLiquidBubblesComponent *self = LRG_LIQUID_BUBBLES_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LIQUID: g_value_set_string (value, self->liquid); break;
	case PROP_RATE: g_value_set_float (value, self->rate); break;
	case PROP_DIAMETER: g_value_set_float (value, self->diameter); break;
	case PROP_RADIUS: g_value_set_float (value, self->radius); break;
	case PROP_POWER: g_value_set_float (value, self->power); break;
	case PROP_MASS: g_value_set_float (value, self->mass); break;
	case PROP_TEMPERATURE:
		g_value_set_float (value, self->bubbles != NULL ? lrg_liquid_bubbles_get_temperature (self->bubbles) : self->temperature);
		break;
	case PROP_MAX: g_value_set_uint (value, self->max); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_liquid_bubbles_component_set_property (GObject      *object,
                                           guint         prop_id,
                                           const GValue *value,
                                           GParamSpec   *pspec)
{
	LrgLiquidBubblesComponent *self = LRG_LIQUID_BUBBLES_COMPONENT (object);
	const gfloat               number = G_VALUE_HOLDS_FLOAT (value) ? g_value_get_float (value) : 0.0f;

	/* a range does not keep out what is no number */
	if (!isfinite (number))
		return;
	switch (prop_id)
	{
	case PROP_LIQUID:
		g_free (self->liquid);
		self->liquid = g_value_dup_string (value);
		let_go (self);
		break;
	case PROP_RATE: self->rate = number; break;
	case PROP_DIAMETER: self->diameter = number; break;
	case PROP_RADIUS: self->radius = number; break;
	case PROP_POWER:
		self->power = number;
		if (self->bubbles != NULL)
			_lrg_liquid_bubbles_set_power (self->bubbles, number);
		break;
	case PROP_MASS:
		self->mass = number;
		let_go (self);
		break;
	case PROP_TEMPERATURE:
		self->temperature = number;
		let_go (self);
		break;
	case PROP_MAX:
		self->max = g_value_get_uint (value);
		let_go (self);
		break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_liquid_bubbles_component_finalize (GObject *object)
{
	LrgLiquidBubblesComponent *self = LRG_LIQUID_BUBBLES_COMPONENT (object);

	let_go (self);
	release_gpu (self);
	_lrg_liquid_wind_clear (&self->wind);
	g_weak_ref_clear (&self->air);
	g_array_unref (self->quads);
	g_rand_free (self->rand);
	g_free (self->liquid);
	G_OBJECT_CLASS (lrg_liquid_bubbles_component_parent_class)->finalize (object);
}

static void
lrg_liquid_bubbles_component_class_init (LrgLiquidBubblesComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_liquid_bubbles_component_finalize;
	object_class->get_property = lrg_liquid_bubbles_component_get_property;
	object_class->set_property = lrg_liquid_bubbles_component_set_property;
	component_class->fixed_update = lrg_liquid_bubbles_component_fixed_update;
	component_class->collect_render = lrg_liquid_bubbles_component_collect_render;
	component_class->world_exited = lrg_liquid_bubbles_component_world_exited;

	/**
	 * LrgLiquidBubblesComponent:liquid:
	 *
	 * A preset of #LrgLiquid: how fast they rise and at what heat it boils.
	 *
	 * Since: 0.36
	 */
	props[PROP_LIQUID] = g_param_spec_string ("liquid", NULL, "What they rise in", "water", rw);

	/**
	 * LrgLiquidBubblesComponent:rate:
	 *
	 * Air that comes out at the entity, m3/s: a diver 0.0003, an aquarium pump
	 * 0.00005.
	 *
	 * Since: 0.36
	 */
	props[PROP_RATE] = g_param_spec_float ("rate", NULL, "Cubic metres of air a second (m3/s)", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgLiquidBubblesComponent:diameter:
	 *
	 * Of the bubbles of air as they come out, m.
	 *
	 * Since: 0.36
	 */
	props[PROP_DIAMETER] = g_param_spec_float ("diameter", NULL, "Of a bubble", 1e-4f, 1.0f, 0.005f, rw);

	/**
	 * LrgLiquidBubblesComponent:radius:
	 *
	 * Of the place they come from, m.
	 *
	 * Since: 0.36
	 */
	props[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "Of the place", 0.0f, 100.0f, 0.05f, rw);

	/**
	 * LrgLiquidBubblesComponent:power:
	 *
	 * What heats the liquid from below, in watts; a kitchen's stove 2000.
	 *
	 * Since: 0.36
	 */
	props[PROP_POWER] = g_param_spec_float ("power", NULL, "Watts", 0.0f, 1e9f, 0.0f, rw);

	/**
	 * LrgLiquidBubblesComponent:mass:
	 *
	 * How much liquid it heats, kg.  What boils away is taken from this, not
	 * from the flood.
	 *
	 * Since: 0.36
	 */
	props[PROP_MASS] = g_param_spec_float ("mass", NULL, "Kilograms over the fire", 0.0f, 1e9f, 1.0f, rw);

	/**
	 * LrgLiquidBubblesComponent:temperature:
	 *
	 * Of the liquid over the fire, in kelvin: set, how it begins; read, how
	 * warm it is.
	 *
	 * Since: 0.36
	 */
	props[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "Kelvin", 1.0f, 5000.0f, 293.15f, rw);

	/**
	 * LrgLiquidBubblesComponent:max-bubbles:
	 *
	 * The most there are at a time.
	 *
	 * Since: 0.36
	 */
	props[PROP_MAX] = g_param_spec_uint ("max-bubbles", NULL, "Most bubbles", 1, 100000, 2000, rw);
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_liquid_bubbles_component_init (LrgLiquidBubblesComponent *self)
{
	self->liquid = g_strdup ("water");
	self->diameter = 0.005f;
	self->radius = 0.05f;
	self->mass = 1.0f;
	self->temperature = 293.15f;
	self->max = 2000;
	self->rand = g_rand_new_with_seed (5);
	self->quads = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_weak_ref_init (&self->air, NULL);
	_lrg_liquid_wind_init (&self->wind);
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgLiquidBubblesComponent *
lrg_liquid_bubbles_component_new (gfloat rate,
                                  gfloat power)
{
	return g_object_new (LRG_TYPE_LIQUID_BUBBLES_COMPONENT, "rate", rate, "power", power, NULL);
}

LrgLiquidBubbles *
lrg_liquid_bubbles_component_get_bubbles (LrgLiquidBubblesComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_BUBBLES_COMPONENT (self), NULL);
	return self->bubbles;
}

gdouble
lrg_liquid_bubbles_component_get_steam (LrgLiquidBubblesComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_BUBBLES_COMPONENT (self), 0.0);
	return self->steam;
}
