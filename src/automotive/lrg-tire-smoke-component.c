/* lrg-tire-smoke-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Before each step it looks how hard each wheel is dragged and lets the tire get hot with
 * some delay.  Hot ones put puffs into the one particle system of the vehicle, which moves
 * them; how large and how thin a puff is follows from its age when it is drawn.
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

#include "../air/lrg-air-flow-component-private.h"
#include "../core/lrg-math3d.h"
#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../graphics/lrg-glsl-private.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-light-set-private.h"
#include "../graphics/lrg-scene-copy-private.h"
#include "../lighting/lrg-environment.h"
#include "../particles/lrg-particle-asset.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-tire-smoke-component.h"
#include "lrg-tire-smoke-private.h"
#include "lrg-vehicle-part-private.h"
#include "lrg-vehicle-sound-private.h"

#define SIDES    2
#define DELAY    0.25f          /* s until a tire smokes, and goes on after */
#define BEGINS   8.0e3f         /* W: less than this does not smoke */
#define ALL      4.5e4f         /* W: as much as there is */
#define RATE     48.0f          /* puffs a second of one wheel */
#define CATCHES  1.4f           /* 1/s: how fast a puff goes with the air */
#define FIRST    0.20f          /* m, the radius of a new puff */
#define GROWS    0.85f          /* m in the first second */

struct _LrgTireSmokeComponent
{
	LrgComponent       parent_instance;

	gfloat             density;
	guint              max_puffs;
	gfloat             reach;

	LrgParticleSystem *system;
	LrgParticleModule *wind;
	gfloat             heat[LRG_MOTOR_VEHICLE_AXLES][SIDES];
	gfloat             due[LRG_MOTOR_VEHICLE_AXLES][SIDES];    /* parts of a puff */
	gfloat             was[LRG_MOTOR_VEHICLE_AXLES][SIDES][3];
	gboolean           stood[LRG_MOTOR_VEHICLE_AXLES][SIDES];
	gboolean           seeded;
	GWeakRef           air;
	guint              wait;

	/* to be drawn */
	GArray            *puffs;
	guint64            clouds;             /* that there were */
	guint64            ready;              /* the cloud in the buffer */
	guint              ready_source;       /* and what it was made for */
	Matrix             ready_view;
	gboolean           deep;               /* there is a depth */
	gboolean           tried;
	gboolean           ok;
	Shader             shader;
	guint              vao;
	guint              vbo;
	guint              vbo_room;
	SceneCopy          scene;
};

static void lrg_tire_smoke_component_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTireSmokeComponent, lrg_tire_smoke_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_tire_smoke_component_prewarmable_init))

enum
{
	PROP_0,
	PROP_DENSITY,
	PROP_MAX_PUFFS,
	PROP_DISTANCE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * Making it
 * ========================================================================== */

static void
set_vector (LrgParticleModule *module,
            const gchar       *name,
            gfloat             x,
            gfloat             y,
            gfloat             z)
{
	GrlVector3 v;

	v.x = x;
	v.y = y;
	v.z = z;
	g_object_set (module, name, &v, NULL);
}

static void
set_range (LrgParticleModule *module,
           const gchar       *name,
           gfloat             low,
           gfloat             high)
{
	GrlVector2 v;

	v.x = low;
	v.y = high;
	g_object_set (module, name, &v, NULL);
}

static void
make_system (LrgTireSmokeComponent *self)
{
	g_autoptr(LrgParticleModule) shape = lrg_particle_module_new ("shape");
	g_autoptr(LrgParticleModule) speed = lrg_particle_module_new ("velocity");
	g_autoptr(LrgParticleModule) life = lrg_particle_module_new ("lifetime");
	g_autoptr(LrgParticleModule) size = lrg_particle_module_new ("size");
	g_autoptr(LrgParticleModule) rises = lrg_particle_module_new ("gravity");
	g_autoptr(LrgParticleModule) swirls = lrg_particle_module_new ("turbulence");

	g_clear_object (&self->wind);
	g_clear_object (&self->system);
	self->seeded = FALSE;
	self->system = lrg_particle_system_new (self->max_puffs);
	self->wind = lrg_particle_module_new ("wind");
	g_object_set (shape, "radius", 0.10f, NULL);
	set_range (speed, "speed", 0.1f, 0.7f);
	set_range (life, "lifetime", 1.4f, 3.2f);
	/* each a little larger or smaller than the other */
	set_range (size, "size", 0.8f, 1.25f);
	/* warm, but not by much: it ends at some 0.25 m/s */
	set_vector (rises, "gravity", 0.0f, 0.35f, 0.0f);
	g_object_set (swirls, "amplitude", 1.1f, "frequency", 0.7f, "scroll-speed", 0.35f, "octaves", 2u, NULL);
	set_vector (self->wind, "velocity", 0.0f, 0.0f, 0.0f);
	g_object_set (self->wind, "strength", CATCHES, NULL);
	lrg_particle_system_add_module (self->system, shape);
	lrg_particle_system_add_module (self->system, speed);
	lrg_particle_system_add_module (self->system, life);
	lrg_particle_system_add_module (self->system, size);
	lrg_particle_system_add_module (self->system, rises);
	lrg_particle_system_add_module (self->system, swirls);
	lrg_particle_system_add_module (self->system, self->wind);
	lrg_particle_system_play (self->system);
}

static void
forget (LrgTireSmokeComponent *self)
{
	memset (self->heat, 0, sizeof self->heat);
	memset (self->due, 0, sizeof self->due);
	memset (self->stood, 0, sizeof self->stood);
}

/* How much of a tire's heat is to be seen, 0 to 1: a guess. */
static gfloat
get_amount (gfloat heat)
{
	return sound_ease ((heat - BEGINS) / (ALL - BEGINS));
}

static void
smoke_wheel (LrgTireSmokeComponent     *self,
             LrgMotorVehicle           *vehicle,
             const LrgMotorVehicleSpec *spec,
             guint                      axle,
             guint                      side,
             gfloat                     dt)
{
	gfloat       *heat = &self->heat[axle][side];
	gfloat       *was = self->was[axle][side];
	const gfloat  keep = expf (-dt / DELAY);
	VehicleFoot   foot;
	LrgMotorWheel wheel;
	gfloat        makes, goes[3], from[3], amount, back;
	guint         k;

	if (!_lrg_vehicle_part_get_foot (vehicle, spec, axle, side, &foot))
	{
		*heat *= keep;
		self->stood[axle][side] = FALSE;
		return;
	}
	/* stones and snow roll away under it, water cools it */
	makes = foot.load * (foot.twin > 0.0f ? 2.0f : 1.0f) * foot.slide * (1.0f - foot.ground.looseness) * (1.0f - 0.9f * foot.ground.wetness);
	makes *= sound_ease (foot.ground.roughness / 0.2f);
	*heat = makes + (*heat - makes) * keep;
	for (k = 0; k < 3; k++)
	{
		goes[k] = self->stood[axle][side] ? (foot.at[k] - was[k]) / dt : 0.0f;
		/* put somewhere else */
		if (!(fabsf (goes[k]) < 200.0f))
			goes[k] = 0.0f;
		was[k] = foot.at[k];
	}
	self->stood[axle][side] = TRUE;
	amount = get_amount (*heat);
	if (!(amount > 0.0f))
	{
		self->due[axle][side] = 0.0f;
		return;
	}
	(void) lrg_motor_vehicle_get_wheel (vehicle, axle, side, &wheel);
	/* a tread that spins throws it back, one that is locked drags it along */
	back = (gfloat) CLAMP ((wheel.spin * lrg_tire_get_radius (lrg_motor_vehicle_get_tire (vehicle, axle, side)) -
	                        (gdouble) (goes[0] * foot.ahead[0] + goes[1] * foot.ahead[1] + goes[2] * foot.ahead[2])), -20.0, 20.0);
	for (k = 0; k < 3; k++)
	{
		/* behind the tire, where it leaves the ground */
		from[k] = foot.at[k] + 0.10f * foot.normal[k] - (back > 0.0f ? 0.14f : -0.05f) * foot.ahead[k];
		goes[k] = 0.35f * goes[k] - 0.13f * back * foot.ahead[k] + 0.35f * foot.normal[k];
	}
	self->due[axle][side] += dt * RATE * (0.2f + 0.8f * amount);
	while (self->due[axle][side] >= 1.0f)
	{
		self->due[axle][side] -= 1.0f;
		(void) lrg_particle_system_spawn (self->system, from, goes, 1);
	}
}

static void
lrg_tire_smoke_component_fixed_update (LrgComponent *component,
                                       gfloat        dt)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (component);
	LrgEntity3D           *car = NULL;
	LrgMotorVehicle       *vehicle = _lrg_vehicle_part_find (component, &car);
	LrgWorld3D            *world = lrg_component_get_world3d (component);
	LrgMotorVehicleSpec    spec;
	guint                  axle, side;

	if (!(dt > 0.0f))
		return;
	if (vehicle == NULL)
		forget (self);
	else
	{
		if (!self->seeded)
			lrg_particle_system_set_seed (self->system, _lrg_vehicle_part_get_seed (car, 1));
		self->seeded = TRUE;
		lrg_motor_vehicle_get_spec (vehicle, &spec);
		for (axle = 0; axle < spec.n_axles; axle++)
			for (side = 0; side < SIDES; side++)
				smoke_wheel (self, vehicle, &spec, axle, side, dt);
	}
	if (lrg_particle_system_get_active_count (self->system) == 0)
		return;
	if (world != NULL && lrg_component_get_entity (component) != NULL)
	{
		LrgAirFlowComponent *air = _lrg_air_flow_component_seek (&self->air, &self->wait, world);
		LrgAirSample         there;
		gfloat               at[3];

		memset (&there, 0, sizeof there);
		lrg_entity3d_get_world_position (lrg_component_get_entity (component), at);
		at[1] += 0.5f;
		if (air != NULL)
			lrg_air_flow_sample (lrg_air_flow_component_get_flow (air), at, &there);
		set_vector (self->wind, "velocity", (gfloat) there.velocity[0], (gfloat) there.velocity[1], (gfloat) there.velocity[2]);
	}
	lrg_particle_system_update (self->system, dt);
}

/* ==========================================================================
 * How it looks
 * ========================================================================== */

static const gchar smoke_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec4 place;\n"
	"layout(location = 1) in vec4 light;\n"
	"layout(location = 2) in float seed;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"out vec2 corner;\n"
	"out vec3 world;\n"
	"flat out vec4 lit;\n"
	"flat out vec4 ball;\n"                     /* how far it is, radius, seed */
	"void main() {\n"
	"    int k = gl_VertexID;\n"
	"    corner = vec2(k == 1 || k == 2 || k == 4 ? 1.0 : -1.0, k == 2 || k == 4 || k == 5 ? 1.0 : -1.0);\n"
	"    vec3 c = (view * vec4(place.xyz, 1.0)).xyz;\n"
	"    lit = light;\n"
	"    ball = vec4(-c.z, place.w, seed, 0.0);\n"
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
	"    vec3 c = 0.60 * (lit.rgb * (0.45 + 0.55 * up) + sunColor * (0.05 + 0.27 * side * side + 0.5 * glow));\n"
	"    c = mix(c, fogColor.rgb, lrg_fog_amount(world));\n"
	"    if (a < 0.002) discard;\n"
	"    finalColor = vec4(screen.w > 0.5 ? c : pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)), a);\n"
	"}\n";

static gboolean
ensure_shader (LrgTireSmokeComponent *self)
{
	if (self->tried)
		return self->ok;
	if (!IsWindowReady ())
		return FALSE;
	self->tried = TRUE;
	self->shader = lrg_glsl_load_shader (smoke_vs, smoke_fs);
	self->ok = self->shader.id != rlGetShaderIdDefault ();
	if (!self->ok)
		g_warning ("tire-smoke3d: its shader did not compile");
	self->vao = rlLoadVertexArray ();
	return self->ok;
}

static void
release (LrgTireSmokeComponent *self)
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

static gboolean
lrg_tire_smoke_component_prewarm (LrgPrewarmable *prewarmable)
{
	return ensure_shader (LRG_TIRE_SMOKE_COMPONENT (prewarmable));
}

static void
lrg_tire_smoke_component_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = lrg_tire_smoke_component_prewarm;
}

/* The radius of a puff: it grows fast at first and then slower, as what mixes with the air
 * around it does. */
static gfloat
get_radius (const LrgParticle *particle)
{
	return particle->start_size * (FIRST + GROWS * powf (MAX (particle->age, 0.0f), 0.7f));
}

static void
thin_out (const LrgParticle *particle,
          gpointer           user_data)
{
	LrgTireSmokeComponent *self = user_data;
	const gfloat           left = particle->max_life > 0.0f ? 1.0f - particle->age / particle->max_life : 0.0f;
	const gfloat           radius = get_radius (particle);
	SmokePuff              puff;

	memset (&puff, 0, sizeof puff);
	puff.place[0] = particle->position_x;
	puff.place[1] = particle->position_y;
	puff.place[2] = particle->position_z;
	puff.radius = radius;
	/* the same smoke in a larger ball lets more light through; and it falls out of sight */
	puff.thick = self->density * 0.85f * powf (FIRST / radius, 1.0f) * sound_ease (left / 0.6f) * sound_ease (particle->age / 0.05f + 0.25f);
	puff.seed = 64.0f * particle->random + 0.35f * particle->age;
	if (isfinite (puff.place[0] + puff.place[1] + puff.place[2] + puff.radius))
		g_array_append_val (self->puffs, puff);
}

/* Lamps near it.  The sun is seen to for each pixel. */
static void
light_puff (GPtrArray    *lights,
            const gfloat *ambient,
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
			puff->light[k] += strong * lamp->color[k];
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
make_ready (LrgTireSmokeComponent *self,
            SmokeCloud            *cloud,
            LrgWorld3D            *world,
            GPtrArray             *lights,
            const Matrix          *view,
            guint                  source)
{
	LrgEnvironment *environment = lrg_world3d_get_environment (world);
	gfloat          ambient[3] = { 0.03f, 0.03f, 0.03f };
	guint           i, k;

	if (self->ready == cloud->number && self->ready_source == source && memcmp (&self->ready_view, view, sizeof *view) == 0)
		return;
	self->ready = cloud->number;
	self->ready_source = source;
	self->ready_view = *view;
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
			light_puff (lights, ambient, puff);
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
	self->deep = _lrg_scene_copy_take (&self->scene, source, MAX (rlGetFramebufferWidth (), 1), MAX (rlGetFramebufferHeight (), 1)) && self->scene.depth != 0;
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
	LrgTireSmokeComponent  *self = part->cloud->owner;
	LrgWorld3DRenderer     *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgWorld3D             *world = lrg_component_get_world3d (LRG_COMPONENT (self));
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
		rlSetVertexAttribute (i, i < 2 ? 4 : 1, RL_FLOAT, FALSE, sizeof (SmokePuff), (gint) (group->first * sizeof (SmokePuff) + i * 16));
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

static void
lrg_tire_smoke_component_collect_render (LrgComponent  *component,
                                         LrgRenderList *list)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (component);
	LrgEntity3D           *entity = lrg_component_get_entity (component);
	SmokeItem             *all;
	SmokeCloud            *cloud;
	gfloat                 eye[3];
	guint                  i;

	if (entity == NULL || !(self->density > 0.0f) || lrg_particle_system_get_active_count (self->system) == 0)
		return;
	g_array_set_size (self->puffs, 0);
	self->ready = 0;
	lrg_particle_system_foreach_active (self->system, thin_out, self);
	if (self->puffs->len == 0)
		return;
	lrg_render_list_get_eye (list, eye);
	cloud = g_new0 (SmokeCloud, 1);
	cloud->held = 1;
	cloud->owner = g_object_ref (self);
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

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_tire_smoke_component_world_exited (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (component);

	(void) world;
	forget (self);
	lrg_particle_system_clear (self->system);
	g_weak_ref_set (&self->air, NULL);
	self->wait = 0;
}

static void
lrg_tire_smoke_component_finalize (GObject *object)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (object);

	release (self);
	g_clear_object (&self->wind);
	g_clear_object (&self->system);
	g_array_unref (self->puffs);
	g_weak_ref_clear (&self->air);
	G_OBJECT_CLASS (lrg_tire_smoke_component_parent_class)->finalize (object);
}

static void
lrg_tire_smoke_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_DENSITY:
		g_value_set_float (value, self->density);
		break;
	case PROP_MAX_PUFFS:
		g_value_set_uint (value, self->max_puffs);
		break;
	case PROP_DISTANCE:
		g_value_set_float (value, self->reach);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_tire_smoke_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_DENSITY:
		self->density = g_value_get_float (value);
		break;
	case PROP_MAX_PUFFS:
		if (g_value_get_uint (value) == self->max_puffs)
			break;
		self->max_puffs = g_value_get_uint (value);
		make_system (self);
		break;
	case PROP_DISTANCE:
		self->reach = g_value_get_float (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_tire_smoke_component_class_init (LrgTireSmokeComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_tire_smoke_component_finalize;
	object_class->get_property = lrg_tire_smoke_component_get_property;
	object_class->set_property = lrg_tire_smoke_component_set_property;
	component_class->fixed_update = lrg_tire_smoke_component_fixed_update;
	component_class->collect_render = lrg_tire_smoke_component_collect_render;
	component_class->world_exited = lrg_tire_smoke_component_world_exited;

	/**
	 * LrgTireSmokeComponent:density:
	 *
	 * How thick the smoke is: 1 is a common tire on asphalt, 0 draws none.
	 *
	 * Since: 0.46
	 */
	properties[PROP_DENSITY] = g_param_spec_float ("density", NULL, "How thick the smoke is, 1: as of a common tire", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgTireSmokeComponent:max-puffs:
	 *
	 * The most puffs that all wheels have together. When there are as many no new ones
	 * come. Setting it takes away what is there, and gives
	 * lrg_tire_smoke_component_get_system() a new system.
	 *
	 * Since: 0.46
	 */
	properties[PROP_MAX_PUFFS] = g_param_spec_uint ("max-puffs", NULL, "The most puffs that all wheels have together", 16, 10000, 600, rw);
	/**
	 * LrgTireSmokeComponent:distance:
	 *
	 * m from the eye from which on it is not drawn.
	 *
	 * Since: 0.46
	 */
	properties[PROP_DISTANCE] = g_param_spec_float ("distance", NULL, "Metres from the eye at which it is gone", 1.0f, 10000.0f, 300.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_tire_smoke_component_init (LrgTireSmokeComponent *self)
{
	self->density = 1.0f;
	self->max_puffs = 600;
	self->reach = 300.0f;
	self->puffs = g_array_new (FALSE, FALSE, sizeof (SmokePuff));
	g_weak_ref_init (&self->air, NULL);
	make_system (self);
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgTireSmokeComponent *
lrg_tire_smoke_component_new (void)
{
	return g_object_new (LRG_TYPE_TIRE_SMOKE_COMPONENT, NULL);
}

LrgParticleSystem *
lrg_tire_smoke_component_get_system (LrgTireSmokeComponent *self)
{
	g_return_val_if_fail (LRG_IS_TIRE_SMOKE_COMPONENT (self), NULL);

	return self->system;
}

gfloat
lrg_tire_smoke_component_get_heat (LrgTireSmokeComponent *self,
                                   guint                  axle,
                                   guint                  side)
{
	g_return_val_if_fail (LRG_IS_TIRE_SMOKE_COMPONENT (self), 0.0f);

	return axle < LRG_MOTOR_VEHICLE_AXLES && side < SIDES ? self->heat[axle][side] : 0.0f;
}
