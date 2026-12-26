/* lrg-wound-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "../graphics/lrg-material.h"
#include "../person/lrg-person-component.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-physics-layers.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-anatomy.h"
#include "lrg-condition-component.h"
#include "lrg-condition-private.h"
#include "lrg-layers.h"
#include "lrg-weight-component.h"
#include "lrg-wound-private.h"
#include "lrg-wound-component.h"
#include "lrg-wound-settings-private.h"
#include "lrg-wound-world-private.h"

#define DENSITY     (1060.0)
#define PICTURE     (512u)       /* pixels of a tile: 1.25 mm each */
#define VERTEX_BUFFERS (7u)      /* raylib's own number, the least a mesh has (rlgl.h, config.h) */
#define BALL        (26u)        /* corners of a drop */
#define BALL_FACES  (48u)
#define MOST_BALLS  (2048u)      /* that are drawn: more corners a mesh cannot count */
#define PAINTING    (4u)         /* pictures that are painted at a time */
#define MOST_FLOORS (64u)
#define MOST_TILES  (512u)       /* of all floors together */
#define TIDIES      (1.0)        /* s between two looks at how many there are */
#define KEEPS_FOR   (600u)       /* pictures that a tile is not looked at until its own is let go: ten seconds */
#define MOST_DUST   (64u)
#define MOST_LANDINGS (1024u)    /* that are told of at a time: more are one noise */
#define FALLS_FOR   (6.0f)       /* s until a drop that meets nothing is gone */
#define FLOATS_FOR  (600.0f)     /* the same without weight */
#define LOOKS_AGAIN (1.0)        /* s between two looks at the weather */
#define SAVE_DROP   "((ddd)(ddd)dd)"
#define SAVE_FORMAT "(yda((ddd)(ddd)say)a" SAVE_DROP ")"

typedef struct
{
	LrgBloodDrop drop;
	gfloat       age;
} Falling;

typedef struct
{
	gfloat  at[3];
	gfloat  way[3];
	gfloat  age;
	gfloat  life;
	gfloat  size;
	gfloat  thick;
} Dust;

/* A tile as it is drawn. */
/* A picture of a tile that a thread paints: nobody else touches it until @done. */
typedef struct _Paint
{
	BloodPicture *from;
	guint8       *pixels[3];
	guint         box[4];        /* of the picture that may have changed: left, top, right, bottom; its pixels
	                              * are packed at the start of each of @pixels */
	guint         full[4];       /* where there is anything now */
	gboolean      whole;
	gboolean      done;
	GMutex        lock;
	GCond         ended;
} Paint;

typedef struct
{
	GrlTexture  *textures[3];
	LrgMaterial *material;
	guint        version;       /* of what is on the card */
	guint        coming;
	guint        sent;          /* the turn it was sent to the card last, and was looked at */
	guint        seen;
	guint        full[4];       /* where there is anything on the card */
	struct _Paint *paint;       /* while it is being painted */
} View;

typedef struct
{
	LrgBloodFloor *floor;
	gfloat         point[3];
	gfloat         normal[3];
	gchar         *material;
	GHashTable    *views;        /* name of a tile -> View: its number may be another one's by now */
	guint64        used;         /* the turn somebody came to it last */
} Floor;

/* A drop that landed, until it is told. */
typedef struct
{
	gfloat  at[3];
	gdouble volume;
	gdouble speed;
} Landing;

struct _WoundWorld
{
	LrgWorld3D       *world;      /* it owns us */
	GPtrArray        *users;
	LrgWoundSettings *settings;
	gpointer          said_by;    /* the person the settings are of; only compared */
	gchar            *ground;
	gfloat            height;
	gfloat            joints[2];
	gfloat            joint_width;

	GArray           *falling;
	GArray           *dust;
	GPtrArray        *floors;
	gdouble           gone;       /* kg */
	gdouble           dried;      /* kg, on floors that are no longer kept */

	gfloat            gravity[3];
	gdouble           drying;     /* kg/(m2 s) */
	gdouble           rain;       /* m/s */
	gdouble           looked;     /* s of our clock when the weather was asked */
	gdouble           clock;
	gdouble           drawn_at;   /* on it; below 0: never */
	gdouble           rained;     /* m that the floors have not been told of */

	WoundLandedFunc   landed;
	gpointer          landed_data;
	GArray           *landings;   /* Landing: told when nobody goes through anything of ours */
	guint             telling;    /* somebody is being told now */
	gboolean          over;       /* the world let go of it meanwhile: free it after that */
	guint64           came;       /* counts who comes to floors, for Floor.used */
	gdouble           tidied;     /* on the clock */

	GrlModel         *square;
	LrgMaterial      *drop_look;
	gfloat           drop_color[3];
	guint            frame;
	guint            painting;   /* pictures of floors */
	guint            turn;       /* times they were asked for */
	gconstpointer    next;       /* the View that is sent to the card this time: who has waited longest */
	gint64           made;       /* the frame somebody got a whole picture last */
	GrlTexture       *puff;
	GrlModel         *balls;      /* for the drops that fall */
	guint             n_balls;
	gconstpointer     window;     /* whose all of these are, of _lrg_gpu_window_context() */
};

/* ==========================================================================
 * Making it
 * ========================================================================== */

/* Where there is anything to be seen, and that together with where there was: only this is
 * sent to the card. */
static void
find_box (Paint *paint)
{
	guint i;
	guint x;
	guint y;

	paint->full[0] = paint->full[1] = PICTURE;
	paint->full[2] = paint->full[3] = 0;
	for (y = 0; y < PICTURE; y++)
		for (x = 0; x < PICTURE; x++)
			if (paint->pixels[0][4 * (y * PICTURE + x) + 3] != 0)
			{
				paint->full[0] = MIN (paint->full[0], x);
				paint->full[1] = MIN (paint->full[1], y);
				paint->full[2] = MAX (paint->full[2], x + 1);
				paint->full[3] = MAX (paint->full[3], y + 1);
			}
	if (paint->whole)
	{
		paint->box[0] = paint->box[1] = 0;
		paint->box[2] = paint->box[3] = PICTURE;
		return;
	}
	for (i = 0; i < 2; i++)
	{
		/* and what the next smaller levels need beside it */
		const guint low = MIN (paint->box[i], paint->full[i]);
		const guint high = MAX (paint->box[2 + i], paint->full[2 + i]);

		paint->box[i] = low > 2 ? (low - 2) & ~1u : 0;
		paint->box[2 + i] = MIN ((high + 3) & ~1u, PICTURE);
	}
	for (i = 0; i < 3 && paint->box[2] > paint->box[0]; i++)
		for (y = paint->box[1]; y < paint->box[3]; y++)
			memmove (paint->pixels[i] + 4 * (y - paint->box[1]) * (paint->box[2] - paint->box[0]),
			         paint->pixels[i] + 4 * (y * PICTURE + paint->box[0]), 4 * (paint->box[2] - paint->box[0]));
}

static void
run_paint (gpointer data,
           gpointer user_data)
{
	Paint *paint = data;

	_lrg_blood_picture_paint (paint->from, PICTURE, 0, PICTURE, paint->pixels[0], paint->pixels[1], paint->pixels[2]);
	find_box (paint);
	g_mutex_lock (&paint->lock);
	paint->done = TRUE;
	g_cond_signal (&paint->ended);
	g_mutex_unlock (&paint->lock);
}

static Paint *
paint_new (LrgBloodFloor *floor,
           guint          tile,
           gboolean       whole,
           const guint   *box)
{
	static gsize        once = 0;
	static GThreadPool *pool = NULL;
	Paint              *paint = g_new0 (Paint, 1);
	guint               i;

	if (g_once_init_enter (&once))
	{
		/* threads of its own: whether there are any is known from the start */
		pool = g_thread_pool_new (run_paint, NULL, 2, TRUE, NULL);
		g_once_init_leave (&once, 1);
	}
	paint->from = _lrg_blood_picture_new (floor, tile);
	paint->whole = whole;
	memcpy (paint->box, box, sizeof paint->box);
	for (i = 0; i < 3; i++)
		paint->pixels[i] = g_malloc (4 * PICTURE * PICTURE);
	g_mutex_init (&paint->lock);
	g_cond_init (&paint->ended);
	/* told of an error GLib has the job all the same: it must not run here as well */
	if (g_thread_pool_get_num_threads (pool) > 0)
		(void) g_thread_pool_push (pool, paint, NULL);
	else
		run_paint (paint, NULL);
	return paint;
}

static gboolean
paint_is_done (Paint *paint)
{
	gboolean done;

	g_mutex_lock (&paint->lock);
	done = paint->done;
	g_mutex_unlock (&paint->lock);
	return done;
}

/* Waits for the thread, if it is not done. */
static void
paint_free (Paint *paint)
{
	guint i;

	g_mutex_lock (&paint->lock);
	while (!paint->done)
		g_cond_wait (&paint->ended, &paint->lock);
	g_mutex_unlock (&paint->lock);
	g_mutex_clear (&paint->lock);
	g_cond_clear (&paint->ended);
	_lrg_blood_picture_free (paint->from);
	for (i = 0; i < 3; i++)
		g_free (paint->pixels[i]);
	g_free (paint);
}

static void
view_free (gpointer data)
{
	View *view = data;
	guint i;

	if (view == NULL)
		return;
	g_clear_pointer (&view->paint, paint_free);
	for (i = 0; i < 3; i++)
		g_clear_object (&view->textures[i]);
	g_clear_object (&view->material);
	g_free (view);
}

static void
floor_free (gpointer data)
{
	Floor *floor = data;

	g_object_unref (floor->floor);
	g_free (floor->material);
	g_hash_table_unref (floor->views);
	g_free (floor);
}

static void
forget_texture (GrlTexture *texture)
{
	if (texture != NULL)
		((Texture2D *) grl_texture_get_handle (texture))->id = 0;
}

/* The names of pictures of a window that is gone may be somebody else's by now. */
static void
forget_views (Floor *floor)
{
	GHashTableIter iter;
	gpointer       view;
	guint          k;

	g_hash_table_iter_init (&iter, floor->views);
	while (g_hash_table_iter_next (&iter, NULL, &view))
		for (k = 0; k < 3; k++)
			forget_texture (((View *) view)->textures[k]);
}

/* A floor with its pictures, when no window or another one may be there by now. */
static void
let_go_of_floor (WoundWorld *self,
                 guint       number)
{
	if (self->window != _lrg_gpu_window_context ())
		forget_views (g_ptr_array_index (self->floors, number));
	g_ptr_array_remove_index (self->floors, number);
}

/* Lets go of all that is on the card.  When the window it was made in is gone, it went with
 * it, and its names may be somebody else's by now: those are forgotten, not deleted. */
static void
drop_pictures (WoundWorld *self)
{
	const gboolean gone = self->window != _lrg_gpu_window_context ();
	guint          i;
	guint          j;
	guint          k;

	for (i = 0; i < self->floors->len; i++)
	{
		Floor *floor = g_ptr_array_index (self->floors, i);

		if (gone)
			forget_views (floor);
		g_hash_table_remove_all (floor->views);
	}
	if (gone)
	{
		GrlModel *mine[2] = { self->square, self->balls };

		forget_texture (self->puff);
		for (j = 0; j < 2; j++)
		{
			Model *model = mine[j] != NULL ? grl_model_get_handle (mine[j]) : NULL;

			for (i = 0; model != NULL && i < (guint) model->meshCount; i++)
			{
				model->meshes[i].vaoId = 0;
				for (k = 0; model->meshes[i].vboId != NULL && k < VERTEX_BUFFERS; k++)
					model->meshes[i].vboId[k] = 0;
			}
		}
	}
	g_clear_object (&self->square);
	g_clear_object (&self->balls);
	g_clear_object (&self->puff);
	self->window = NULL;
}

static void
world_free (gpointer data)
{
	WoundWorld *self = data;

	/* who is told of a drop took all away: whoever tells comes back to this */
	if (self->telling > 0)
	{
		self->over = TRUE;
		return;
	}
	drop_pictures (self);
	g_array_unref (self->landings);
	g_ptr_array_unref (self->users);
	g_ptr_array_unref (self->floors);
	g_array_unref (self->falling);
	g_array_unref (self->dust);
	g_clear_object (&self->settings);
	g_clear_object (&self->drop_look);
	g_free (self->ground);
	g_free (self);
}

/* The body somebody has in physics, upright or fallen, is no floor. */
static gboolean
is_somebodys (WoundWorld  *self,
              guint        body,
              LrgEntity3D *entity)
{
	guint i;

	if (entity != NULL)
		return lrg_entity3d_get_component (entity, LRG_TYPE_WOUND_COMPONENT) != NULL;
	for (i = 0; i < self->users->len; i++)
	{
		LrgComponent *user = g_ptr_array_index (self->users, i);
		LrgEntity3D  *who = LRG_IS_WOUND_COMPONENT (user) ? lrg_component_get_entity (user) : NULL;
		LrgComponent *person = who != NULL ? lrg_entity3d_get_component (who, LRG_TYPE_PERSON_COMPONENT) : NULL;
		LrgRagdoll   *fallen = person != NULL ? lrg_person_component_get_ragdoll (LRG_PERSON_COMPONENT (person)) : NULL;
		guint         k;

		for (k = 0; fallen != NULL && k < lrg_ragdoll_get_part_count (fallen); k++)
			if (lrg_ragdoll_get_body (fallen, k) == body)
				return TRUE;
	}
	return FALSE;
}

WoundWorld *
_lrg_wound_world_peek (LrgWorld3D *world)
{
	return g_object_get_data (G_OBJECT (world), "lrg-wound-world");
}

/* What the level says of its weight and its weather. */
static void
look_at_world (WoundWorld *self)
{
	const LrgPhysicsSettings *physics = lrg_world3d_get_physics_settings (self->world);
	g_autoptr(GPtrArray)      said = NULL;
	LrgConditionWeather       weather;
	gdouble                   drying = 2.9e-5;      /* 22 degrees, half as damp as it can be, a still room */
	guint                     i;

	self->gravity[0] = physics != NULL ? physics->gravity[0] : 0.0f;
	self->gravity[1] = physics != NULL ? physics->gravity[1] : -9.81f;
	self->gravity[2] = physics != NULL ? physics->gravity[2] : 0.0f;
	if (self->clock - self->looked < LOOKS_AGAIN)
		return;
	self->looked = self->clock;
	self->rain = 0.0;
	said = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_CONDITION_WORLD_COMPONENT);
	if (said->len > 0)
	{
		gdouble warm = 0.0;
		gdouble rain = 0.0;

		lrg_condition_weather_init (&weather);
		g_object_get (g_ptr_array_index (said, 0), "temperature", &warm, "humidity", &weather.humidity, "wind", &weather.wind, "rain", &rain, NULL);
		weather.temperature = warm + 273.15;
		self->rain = MAX (rain, 0.0) / 3.6e6;
		drying = _lrg_condition_drying_of (&weather, 0.3);
	}
	if (drying != self->drying)
	{
		self->drying = drying;
		for (i = 0; i < self->floors->len; i++)
			lrg_blood_floor_set_air (((Floor *) g_ptr_array_index (self->floors, i))->floor, drying, 1.0);
	}
}

const gfloat *
_lrg_wound_world_get_gravity (WoundWorld *self)
{
	return self->gravity;
}

gboolean
_lrg_wound_world_is_weightless (WoundWorld *self)
{
	const gfloat *g = self->gravity;

	return g[0] * g[0] + g[1] * g[1] + g[2] * g[2] < 0.09f;
}

gdouble
_lrg_wound_world_get_drying (WoundWorld *self)
{
	return self->drying;
}

gdouble
_lrg_wound_world_get_rain (WoundWorld *self)
{
	return self->rain;
}

gboolean
_lrg_wound_world_is_sheltered (WoundWorld   *self,
                               const gfloat *at)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (self->world);
	const gfloat      way[3] = { 0.0f, 40.0f, 0.0f };
	guint             i;
	g_autoptr(GArray) hits = physics != NULL ? lrg_dynamics_world_raycast_all (physics, at, way, 1.0f, G_MAXUINT32, G_MAXUINT) : NULL;

	for (i = 0; hits != NULL && i < hits->len; i++)
	{
		LrgEntity3D *entity = lrg_world3d_find_body_entity (self->world, g_array_index (hits, LrgRayHit, i).body);

		if (!is_somebodys (self, g_array_index (hits, LrgRayHit, i).body, entity))
			return TRUE;
	}
	return FALSE;
}

WoundWorld *
_lrg_wound_world_join (LrgWorld3D *world,
                       gpointer    user)
{
	WoundWorld *self = _lrg_wound_world_peek (world);

	if (self == NULL)
	{
		self = g_new0 (WoundWorld, 1);
		self->world = world;
		self->users = g_ptr_array_new ();
		self->floors = g_ptr_array_new_with_free_func (floor_free);
		self->falling = g_array_new (FALSE, FALSE, sizeof (Falling));
		self->dust = g_array_new (FALSE, FALSE, sizeof (Dust));
		self->landings = g_array_new (FALSE, FALSE, sizeof (Landing));
		self->ground = g_strdup ("concrete");
		self->looked = -1e9;
		self->drawn_at = -1.0;
		look_at_world (self);
		g_object_set_data_full (G_OBJECT (world), "lrg-wound-world", self, world_free);
	}
	if (!g_ptr_array_find (self->users, user, NULL))
		g_ptr_array_add (self->users, user);
	return self;
}

void
_lrg_wound_world_leave (WoundWorld *self,
                        gpointer    user)
{
	(void) g_ptr_array_remove (self->users, user);
	if (self->said_by == user)
		self->said_by = NULL;
	if (self->users->len == 0)
		g_object_set_data (G_OBJECT (self->world), "lrg-wound-world", NULL);
}

/* The first who can: one that is switched off, or is no longer asked, would hold up the
 * blood of all others. */
gboolean
_lrg_wound_world_is_led_by (WoundWorld *self,
                            gpointer    user,
                            gboolean    draws)
{
	guint i;

	for (i = 0; i < self->users->len; i++)
	{
		const gpointer one = g_ptr_array_index (self->users, i);

		if (_lrg_wound_can_lead (one, draws))
			return one == user;
	}
	return FALSE;
}

/* Whether anybody here may show it: what lies on floors is of all of them. */
static gboolean
is_shown_to_any (WoundWorld   *self,
                 LrgWoundPart  part)
{
	guint i;

	for (i = 0; i < self->users->len; i++)
	{
		const gpointer one = g_ptr_array_index (self->users, i);

		if (_lrg_wound_can_lead (one, TRUE) && lrg_wound_settings_is_shown (_lrg_wound_get_rules_of (one), part))
			return TRUE;
	}
	return FALSE;
}

void
_lrg_wound_world_set_settings (WoundWorld       *self,
                               LrgWoundSettings *settings,
                               gpointer          whose)
{
	guint i;

	if (self->said_by != NULL && self->said_by != whose)
		return;
	self->said_by = whose;
	if (!g_set_object (&self->settings, settings))
		return;
	for (i = 0; i < self->floors->len; i++)
		lrg_blood_floor_set_settings (((Floor *) g_ptr_array_index (self->floors, i))->floor, settings);
	g_clear_object (&self->drop_look);
}

void
_lrg_wound_world_set_ground (WoundWorld   *self,
                             const gchar  *material,
                             gfloat        height,
                             const gfloat *joints,
                             gfloat        joint_width)
{
	g_free (self->ground);
	self->ground = g_strdup (material != NULL && *material != '\0' ? material : "concrete");
	self->height = height;
	self->joints[0] = joints[0];
	self->joints[1] = joints[1];
	self->joint_width = joint_width;
}

void
_lrg_wound_world_was_drawn (WoundWorld *self)
{
	self->drawn_at = self->clock;
}

/* One whole picture a frame for all of them: the others wait for their turn. */
gboolean
_lrg_wound_world_may_make (WoundWorld *self)
{
	if (self->made == (gint64) self->frame + 1)
		return FALSE;
	self->made = (gint64) self->frame + 1;
	return TRUE;
}

gboolean
_lrg_wound_world_is_drawn (WoundWorld *self)
{
	return self->drawn_at >= 0.0 && self->clock - self->drawn_at < 1.0;
}

gpointer const *
_lrg_wound_world_get_users (WoundWorld *self,
                            guint      *out_n)
{
	*out_n = self->users->len;
	return (gpointer const *) self->users->pdata;
}

guint
_lrg_wound_world_get_n_users (WoundWorld *self)
{
	return self->users->len;
}

void
_lrg_wound_world_set_landed (WoundWorld      *self,
                             WoundLandedFunc  func,
                             gpointer         user_data)
{
	self->landed = func;
	self->landed_data = user_data;
}

/* ==========================================================================
 * Floors
 * ========================================================================== */

/* What a thing is made of on top, or the ground of the level. */
static gchar *
material_of (WoundWorld  *self,
             LrgEntity3D *entity)
{
	LrgComponent         *weight = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT) : NULL;
	g_autofree gchar     *words = NULL;
	g_autofree gchar     *first = NULL;
	g_autoptr(LrgLayers)  layers = NULL;

	if (weight != NULL)
		g_object_get (weight, "made-of", &words, NULL);
	if (words != NULL && *words != '\0')
	{
		first = g_strndup (words, strcspn (words, ";"));
		layers = lrg_layers_new_from_text (first, NULL);
	}
	return g_strdup (layers != NULL && lrg_layers_get_n (layers) > 0 ? lrg_layers_get_name (layers, 0) : self->ground);
}

/* Room for one more floor: of one with nothing on it, else of the one nobody came to for
 * longest. */
static void
make_room (WoundWorld *self)
{
	guint oldest = 0;
	guint i;

	for (i = 0; i < self->floors->len; i++)
	{
		const Floor *floor = g_ptr_array_index (self->floors, i);

		_lrg_blood_floor_tidy (floor->floor);
		if (lrg_blood_floor_get_n_tiles (floor->floor) == 0 && lrg_blood_floor_get_n_stains (floor->floor) == 0)
		{
			oldest = i;
			break;
		}
		if (floor->used < ((const Floor *) g_ptr_array_index (self->floors, oldest))->used)
			oldest = i;
	}
	{
		LrgBloodTotals t;

		/* what is gone with it is told among what is not seen */
		lrg_blood_floor_get_totals (((const Floor *) g_ptr_array_index (self->floors, oldest))->floor, &t);
		self->gone += t.pools + t.stains + t.sunk + t.taken;
		self->dried += t.dried;
	}
	let_go_of_floor (self, oldest);
}

/* All floors together have so many tiles: the floor nobody came to for longest gives. */
static void
keep_tiles (WoundWorld *self)
{
	guint n = 0;
	guint i;

	for (i = 0; i < self->floors->len; i++)
		n += lrg_blood_floor_get_n_tiles (((const Floor *) g_ptr_array_index (self->floors, i))->floor);
	while (n > MOST_TILES)
	{
		Floor *oldest = NULL;

		for (i = 0; i < self->floors->len; i++)
		{
			Floor *floor = g_ptr_array_index (self->floors, i);

			if (lrg_blood_floor_get_n_tiles (floor->floor) > 0 && (oldest == NULL || floor->used < oldest->used))
				oldest = floor;
		}
		if (oldest == NULL || !_lrg_blood_floor_let_go_oldest (oldest->floor))
			return;
		n--;
	}
}

static Floor *
floor_at (WoundWorld   *self,
          const gfloat *at,
          const gfloat *normal,
          const gchar  *material)
{
	Floor *floor;
	guint  i;
	guint  k;

	for (i = 0; i < self->floors->len; i++)
	{
		gfloat turn = 0.0f;
		gfloat far = 0.0f;

		floor = g_ptr_array_index (self->floors, i);
		for (k = 0; k < 3; k++)
		{
			turn += floor->normal[k] * normal[k];
			far += floor->normal[k] * (at[k] - floor->point[k]);
		}
		if (turn > 0.996f && fabsf (far) < 0.006f && strcmp (floor->material, material) == 0)
		{
			floor->used = ++self->came;
			return floor;
		}
	}
	if (self->floors->len >= MOST_FLOORS)
		make_room (self);
	floor = g_new0 (Floor, 1);
	floor->used = ++self->came;
	memcpy (floor->point, at, sizeof floor->point);
	memcpy (floor->normal, normal, sizeof floor->normal);
	/* tiles count from the middle of the world */
	{
		gfloat origin[3];
		gfloat d = 0.0f;

		for (k = 0; k < 3; k++)
			d += at[k] * normal[k];
		for (k = 0; k < 3; k++)
			origin[k] = d * normal[k];
		floor->floor = lrg_blood_floor_new (origin, normal);
	}
	floor->material = g_strdup (material);
	floor->views = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, view_free);
	lrg_blood_floor_set_settings (floor->floor, self->settings);
	(void) lrg_blood_floor_set_material (floor->floor, material);
	lrg_blood_floor_set_air (floor->floor, self->drying, 1.0);
	if (normal[1] > 0.9f && (self->joints[0] > 0.0f || self->joints[1] > 0.0f) && strcmp (material, self->ground) == 0)
		lrg_blood_floor_set_joints (floor->floor, self->joints, self->joint_width, 2e-3);
	g_ptr_array_add (self->floors, floor);
	return floor;
}

gboolean
_lrg_wound_world_land (WoundWorld     *self,
                       const gfloat   *from,
                       const gfloat   *to,
                       const gfloat   *velocity,
                       gdouble         volume,
                       gfloat         *out_at,
                       LrgBloodFloor **out_floor)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (self->world);
	const gfloat      way[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	gfloat            at[3];
	gfloat            normal[3] = { 0.0f, 1.0f, 0.0f };
	g_autofree gchar *material = NULL;
	gboolean          met = FALSE;
	Floor            *floor;
	guint             k;

	if (physics != NULL)
	{
		g_autoptr(GArray) hits = lrg_dynamics_world_raycast_all (physics, from, way, 1.0f, G_MAXUINT32, G_MAXUINT);
		guint             i;

		/* the body somebody has in physics is no floor */
		for (i = 0; i < hits->len && !met; i++)
		{
			const LrgRayHit *hit = &g_array_index (hits, LrgRayHit, i);
			LrgEntity3D     *entity = lrg_world3d_find_body_entity (self->world, hit->body);

			if (is_somebodys (self, hit->body, entity))
				continue;
			for (k = 0; k < 3; k++)
				at[k] = from[k] + hit->fraction * way[k];
			memcpy (normal, hit->normal, sizeof normal);
			material = material_of (self, entity);
			met = TRUE;
		}
	}
	if (!met && from[1] >= self->height && to[1] <= self->height && way[1] < 0.0f)
	{
		const gfloat t = (self->height - from[1]) / way[1];

		for (k = 0; k < 3; k++)
			at[k] = from[k] + t * way[k];
		material = g_strdup (self->ground);
		met = TRUE;
	}
	if (!met)
		return FALSE;
	if (out_at != NULL)
		memcpy (out_at, at, sizeof at);
	floor = volume > 0.0 || out_floor != NULL ? floor_at (self, at, normal, material) : NULL;
	if (out_floor != NULL)
		*out_floor = floor != NULL ? floor->floor : NULL;
	if (volume > 0.0)
	{
		const gdouble speed = sqrt ((gdouble) velocity[0] * velocity[0] + (gdouble) velocity[1] * velocity[1] + (gdouble) velocity[2] * velocity[2]);

		if (floor != NULL && lrg_wound_settings_is_shown (self->settings, LRG_WOUND_PART_POOLS))
			lrg_blood_floor_add_drop (floor->floor, at, velocity, volume);
		else
			self->gone += volume * DENSITY;
		/* told later: who hears of it may shoot, load or clear the level */
		if (self->landed != NULL && self->landings->len < MOST_LANDINGS)
		{
			Landing landing;

			memcpy (landing.at, at, sizeof at);
			landing.volume = volume;
			landing.speed = speed;
			g_array_append_val (self->landings, landing);
		}
	}
	return TRUE;
}

/* ==========================================================================
 * In the air
 * ========================================================================== */

void
_lrg_wound_world_add_drop (WoundWorld         *self,
                           const LrgBloodDrop *drop)
{
	Falling falling;

	while (self->falling->len > 0 && self->falling->len >= _lrg_wound_settings_limit (self->settings, WOUND_LIMIT_DROPS))
	{
		/* the one that has been in the air for longest */
		self->gone += g_array_index (self->falling, Falling, 0).drop.volume * DENSITY;
		g_array_remove_index (self->falling, 0);
	}
	falling.drop = *drop;
	falling.age = 0.0f;
	g_array_append_val (self->falling, falling);
}

void
_lrg_wound_world_add_dust (WoundWorld   *self,
                           const gfloat *at,
                           const gfloat *way,
                           gfloat        much,
                           guint32       seed)
{
	guint i;
	guint k;

	for (i = 0; i < 7 && self->dust->len < MOST_DUST; i++)
	{
		Dust dust;

		for (k = 0; k < 3; k++)
		{
			dust.at[k] = at[k] + 0.01f * way[k];
			dust.way[k] = (0.4f + 1.3f * lrg_hash_unit (lrg_hash_2d (seed, i, 0))) * way[k] + 0.7f * (lrg_hash_unit (lrg_hash_2d (seed, i, 1 + k)) - 0.5f);
		}
		dust.age = 0.0f;
		dust.life = 0.7f + 1.2f * lrg_hash_unit (lrg_hash_2d (seed, i, 7));
		dust.size = 0.012f + 0.015f * lrg_hash_unit (lrg_hash_2d (seed, i, 8));
		dust.thick = 0.30f * much;
		g_array_append_val (self->dust, dust);
	}
}

static void
rain_on (WoundWorld *self,
         Floor      *floor,
         gdouble     depth)
{
	const gfloat half = 0.5f * (gfloat) LRG_BLOOD_TILE;
	const guint  n = lrg_blood_floor_get_n_tiles (floor->floor);
	guint        i;
	guint        k;

	/* how much of it falls on a wall is a matter of the wind: a tenth */
	depth *= MAX (floor->normal[1], 0.1f);
	for (i = 0; i < n; i++)
	{
		gfloat at[3];
		gfloat along[3];
		gfloat across[3];

		if (!lrg_blood_floor_get_tile (floor->floor, i, at, along, NULL))
			break;
		across[0] = along[1] * floor->normal[2] - along[2] * floor->normal[1];
		across[1] = along[2] * floor->normal[0] - along[0] * floor->normal[2];
		across[2] = along[0] * floor->normal[1] - along[1] * floor->normal[0];
		for (k = 0; k < 3; k++)
			at[k] += half * (along[k] + across[k]) + 0.03f * floor->normal[k];
		if (!_lrg_wound_world_is_sheltered (self, at))
			lrg_blood_floor_rain (floor->floor, at, half, depth);
	}
}

/* Tells of the drops that landed, when nothing of ours is being gone through.  Whoever is
 * told may do anything, also take the last user away and all of this with them: @self may
 * be gone after it. */
static void
tell_landings (WoundWorld *self)
{
	g_autoptr(GArray) landings = NULL;
	guint             i;

	if (self->landings->len == 0)
		return;
	landings = self->landings;
	self->landings = g_array_new (FALSE, FALSE, sizeof (Landing));
	self->telling++;
	for (i = 0; i < landings->len && self->landed != NULL && !self->over; i++)
	{
		const Landing *one = &g_array_index (landings, Landing, i);

		self->landed (one->at, one->volume, one->speed, self->landed_data);
	}
	self->telling--;
	if (self->over && self->telling == 0)
		world_free (self);
}

void
_lrg_wound_world_advance (WoundWorld *self,
                          gdouble     dt,
                          gdouble     real_dt)
{
	guint i;
	guint k;

	if (!(dt > 0.0))
		return;
	self->frame++;
	self->clock += real_dt;
	look_at_world (self);
	for (i = self->falling->len; i-- > 0;)
	{
		Falling *f = &g_array_index (self->falling, Falling, i);
		const gfloat lasts = _lrg_wound_world_is_weightless (self) ? FLOATS_FOR : FALLS_FOR;
		gdouble  left = MIN (dt, FALLS_FOR);
		gboolean done = FALSE;

		while (left > 0.0 && !done)
		{
			const gdouble step = MIN (left, 1.0 / 60.0);
			LrgBloodDrop  next = f->drop;

			lrg_blood_drop_advance (&next, self->gravity, step);
			done = _lrg_wound_world_land (self, f->drop.position, next.position, next.velocity, f->drop.volume, NULL, NULL);
			f->drop = next;
			f->age += (gfloat) step;
			left -= step;
			if (!done && f->age > lasts)
			{
				self->gone += f->drop.volume * DENSITY;
				done = TRUE;
			}
		}
		if (done)
			g_array_remove_index (self->falling, i);
	}
	for (i = self->dust->len; i-- > 0;)
	{
		Dust        *dust = &g_array_index (self->dust, Dust, i);
		const gfloat keep = expf (-6.0f * (gfloat) real_dt);

		dust->age += (gfloat) real_dt;
		for (k = 0; k < 3; k++)
		{
			dust->way[k] *= keep;
			dust->at[k] += (dust->way[k] + (k == 1 ? -0.03f : 0.0f)) * (gfloat) real_dt;
		}
		dust->size += 0.05f * (gfloat) real_dt;
		if (dust->age > dust->life)
			g_array_remove_index_fast (self->dust, i);
	}
	for (i = 0; i < self->floors->len; i++)
		lrg_blood_floor_advance (((Floor *) g_ptr_array_index (self->floors, i))->floor, dt);
	/* rain comes to them now and then, a tile at a time as far as no roof is over it */
	self->rained += self->rain * dt;
	if (self->rained > 2e-5)
	{
		for (i = 0; i < self->floors->len; i++)
			rain_on (self, g_ptr_array_index (self->floors, i), self->rained);
		self->rained = 0.0;
	}
	if (self->clock - self->tidied > TIDIES)
	{
		self->tidied = self->clock;
		keep_tiles (self);
	}
	tell_landings (self);
}

void
_lrg_wound_world_get_sums (WoundWorld *self,
                           gdouble    *air,
                           gdouble    *floor,
                           gdouble    *dried,
                           gdouble    *gone)
{
	guint i;

	*air = *floor = 0.0;
	*dried = self->dried;
	*gone = self->gone;
	for (i = 0; i < self->falling->len; i++)
		*air += g_array_index (self->falling, Falling, i).drop.volume * DENSITY;
	for (i = 0; i < self->floors->len; i++)
	{
		LrgBloodTotals t;

		lrg_blood_floor_get_totals (((Floor *) g_ptr_array_index (self->floors, i))->floor, &t);
		*floor += t.pools + t.stains + t.sunk;
		*dried += t.dried;
		*gone += t.taken;
	}
}

guint
_lrg_wound_world_get_n_floors (WoundWorld *self)
{
	return self->floors->len;
}

LrgBloodFloor *
_lrg_wound_world_get_floor (WoundWorld *self,
                            guint       i)
{
	return i < self->floors->len ? ((Floor *) g_ptr_array_index (self->floors, i))->floor : NULL;
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

/* One metre in x and z, facing y. */
static GrlModel *
make_square (void)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	gfloat                *uvs;
	guint                  i;

	for (i = 0; i < 4; i++)
		(void) lrg_mesh_data_add_vertex (mesh, i == 1 || i == 2 ? 1.0f : 0.0f, 0.0f, i >= 2 ? 1.0f : 0.0f);
	lrg_mesh_data_add_triangle (mesh, 0, 2, 1);
	lrg_mesh_data_add_triangle (mesh, 0, 3, 2);
	uvs = lrg_mesh_data_edit_uvs (mesh);
	for (i = 0; i < 4; i++)
	{
		uvs[2 * i] = i == 1 || i == 2 ? 1.0f : 0.0f;
		uvs[2 * i + 1] = i >= 2 ? 1.0f : 0.0f;
	}
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	(void) lrg_mesh_data_compute_tangents (mesh, NULL);
	return lrg_mesh_data_to_model (mesh, NULL);
}

static View *
view_new (void)
{
	View *view = g_new0 (View, 1);

	view->material = lrg_material_new ();
	lrg_material_set_roughness (view->material, 1.0f);
	lrg_material_set_metallic (view->material, 1.0f);
	lrg_material_set_blend_mode (view->material, LRG_MATERIAL_BLEND_ALPHA);
	return view;
}

/* Has a tile that changed painted, and brings it to the card when that is done: one picture
 * a frame, so that many who bleed do not come all at once. */
static void
follow (WoundWorld *self,
        Floor      *floor,
        guint       tile,
        View       *view)
{
	static const LrgMaterialSlot slots[3] = { LRG_MATERIAL_SLOT_ALBEDO, LRG_MATERIAL_SLOT_NORMAL, LRG_MATERIAL_SLOT_ORM };
	guint                        version = 0;
	guint                        i;

	view->seen = self->turn;
	if (view->paint == NULL)
	{
		(void) lrg_blood_floor_get_tile (floor->floor, tile, NULL, NULL, &version);
		if (version == view->version || self->painting >= PAINTING)
			return;
		view->coming = version;
		view->paint = paint_new (floor->floor, tile, view->textures[0] == NULL, view->full);
		self->painting++;
		return;
	}
	if (self->next != view)
		return;
	for (i = 0; i < 3; i++)
	{
		if (view->textures[i] == NULL)
		{
			g_autoptr(GrlImage) made = grl_image_new_from_pixels (PICTURE, PICTURE, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, view->paint->pixels[i]);

			view->textures[i] = grl_texture_new_from_image (made);
			if (view->textures[i] == NULL)
				continue;
			grl_texture_gen_mipmaps (view->textures[i]);
			grl_texture_set_filter (view->textures[i], GRL_TEXTURE_FILTER_ANISOTROPIC_8X);
			lrg_material_set_texture (view->material, slots[i], view->textures[i]);
			continue;
		}
		if (view->paint->box[2] <= view->paint->box[0] || view->paint->box[3] <= view->paint->box[1])
			continue;
		rlUpdateTexture (((Texture2D *) grl_texture_get_handle (view->textures[i]))->id, (gint) view->paint->box[0], (gint) view->paint->box[1],
		                 (gint) (view->paint->box[2] - view->paint->box[0]), (gint) (view->paint->box[3] - view->paint->box[1]), RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
		                 view->paint->pixels[i]);
		grl_texture_gen_mipmaps (view->textures[i]);
	}
	memcpy (view->full, view->paint->full, sizeof view->full);
	g_clear_pointer (&view->paint, paint_free);
	view->version = view->coming;
	view->sent = self->turn;
}

static void
collect_floor (WoundWorld    *self,
               Floor         *floor,
               guint          number,
               LrgComponent  *component,
               LrgRenderList *list)
{
	const gfloat side = (gfloat) LRG_BLOOD_TILE;
	guint        i;
	guint        k;

	for (i = 0; i < lrg_blood_floor_get_n_tiles (floor->floor); i++)
	{
		LrgRenderItem item;
		gfloat        corner[3];
		gfloat        along[3];
		gfloat        across[3];
		gfloat        eye[3];
		gfloat        far = 0.0f;
		gfloat        lift;
		guint64       name;
		View         *view;

		if (!lrg_blood_floor_get_tile (floor->floor, i, corner, along, NULL))
			break;
		across[0] = along[1] * floor->normal[2] - along[2] * floor->normal[1];
		across[1] = along[2] * floor->normal[0] - along[0] * floor->normal[2];
		across[2] = along[0] * floor->normal[1] - along[1] * floor->normal[0];
		lrg_render_item_init (&item);
		lrg_render_list_get_eye (list, eye);
		for (k = 0; k < 3; k++)
		{
			const gfloat middle = corner[k] + 0.5f * side * (along[k] + across[k]);
			const gfloat reach = 0.5f * side * (fabsf (along[k]) + fabsf (across[k])) + 0.01f;

			(&item.bounds.min.x)[k] = middle - reach;
			(&item.bounds.max.x)[k] = middle + reach;
			far += (eye[k] - middle) * (eye[k] - middle);
		}
		/* as thick as it is, and more from afar, or it flickers with the floor */
		lift = 0.0004f + 0.0006f * sqrtf (far);
		for (k = 0; k < 3; k++)
		{
			item.world_matrix[k] = along[k] * side;
			item.world_matrix[4 + k] = floor->normal[k];
			item.world_matrix[8 + k] = across[k] * side;
			item.world_matrix[12 + k] = corner[k] + lift * floor->normal[k];
		}
		item.world_matrix[15] = 1.0f;
		item.kind = LRG_RENDER_ITEM_MODEL;
		item.model = self->square;
		item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED);
		item.component = component;
		item.sort_key = ((guint64) LRG_RENDER_ITEM_MODEL << 56) | ((guint64) number << 16) | i;
		if (!lrg_render_list_accepts (list, &item))
			continue;
		name = _lrg_blood_floor_get_tile_name (floor->floor, i);
		view = g_hash_table_lookup (floor->views, &name);
		if (view == NULL)
		{
			view = view_new ();
			g_hash_table_insert (floor->views, g_memdup2 (&name, sizeof name), view);
		}
		follow (self, floor, i, view);
		if (view->version == 0)
			continue;
		item.material = view->material;
		lrg_render_list_add (list, &item);
	}
}

static void make_drop_look (WoundWorld *self);

/* A ball of 26 corners and 48 triangles, for each of @most drops. */
static GrlModel *
make_balls (guint most)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	guint                  i;
	guint                  row;
	guint                  k;

	for (i = 0; i < most; i++)
	{
		const guint32 at = i * BALL;

		for (k = 0; k < BALL; k++)
			(void) lrg_mesh_data_add_vertex (mesh, 0.0f, 0.0f, 0.0f);
		for (k = 0; k < 8; k++)
		{
			const guint next = (k + 1) % 8;

			lrg_mesh_data_add_triangle (mesh, at, at + 1 + next, at + 1 + k);
			for (row = 0; row < 2; row++)
			{
				const guint32 high = at + 1 + 8 * row;

				lrg_mesh_data_add_triangle (mesh, high + k, high + next, high + 8 + k);
				lrg_mesh_data_add_triangle (mesh, high + next, high + 8 + next, high + 8 + k);
			}
			lrg_mesh_data_add_triangle (mesh, at + 25, at + 17 + k, at + 17 + next);
		}
	}
	(void) lrg_mesh_data_edit_uvs (mesh);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return lrg_mesh_data_to_model (mesh, NULL);
}

/* The corners of that ball: which way each is from the middle, along x, y and z. */
static void
ball_corner (guint   k,
             gfloat *out)
{
	if (k == 0 || k == BALL - 1)
	{
		out[0] = out[2] = 0.0f;
		out[1] = k == 0 ? 1.0f : -1.0f;
	}
	else
	{
		const gfloat down = (gfloat) G_PI_4 * (gfloat) (1 + (k - 1) / 8);
		const gfloat turn = (gfloat) G_PI_4 * (gfloat) ((k - 1) % 8);

		out[0] = sinf (down) * cosf (turn);
		out[1] = cosf (down);
		out[2] = sinf (down) * sinf (turn);
	}
}

static void
place_drop (const Falling    *f,
            const gfloat    (*corners)[3],
            gfloat           *positions,
            gfloat           *normals,
            LrgBoundingBox3D *box)
{
	const gfloat  r = 0.5f * cbrtf (6.0f * f->drop.volume / (gfloat) G_PI);
	const gfloat *v = f->drop.velocity;
	const gfloat  fast = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	/* as an open shutter sees it: half of a sixtieth of a second */
	const gfloat  drawn_out = MIN (1.0f + fast / 240.0f / r, 12.0f);
	gfloat        axis[3][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
	guint         i;
	guint         k;

	if (fast > 0.1f)
	{
		gfloat length;

		for (k = 0; k < 3; k++)
			axis[1][k] = v[k] / fast;
		axis[0][0] = fabsf (axis[1][1]) < 0.9f ? -axis[1][2] : 0.0f;
		axis[0][1] = fabsf (axis[1][1]) < 0.9f ? 0.0f : axis[1][2];
		axis[0][2] = fabsf (axis[1][1]) < 0.9f ? axis[1][0] : -axis[1][1];
		length = sqrtf (axis[0][0] * axis[0][0] + axis[0][1] * axis[0][1] + axis[0][2] * axis[0][2]);
		for (k = 0; k < 3; k++)
			axis[0][k] /= length;
		axis[2][0] = axis[0][1] * axis[1][2] - axis[0][2] * axis[1][1];
		axis[2][1] = axis[0][2] * axis[1][0] - axis[0][0] * axis[1][2];
		axis[2][2] = axis[0][0] * axis[1][1] - axis[0][1] * axis[1][0];
	}
	for (i = 0; i < BALL; i++)
	{
		const gfloat *c = corners[i];
		gfloat        n[3];
		gfloat        length = 0.0f;

		for (k = 0; k < 3; k++)
		{
			positions[3 * i + k] = f->drop.position[k] + r * (c[0] * axis[0][k] + drawn_out * c[1] * axis[1][k] + c[2] * axis[2][k]);
			n[k] = c[0] * axis[0][k] + c[1] / drawn_out * axis[1][k] + c[2] * axis[2][k];
			length += n[k] * n[k];
		}
		length = sqrtf (length);
		for (k = 0; k < 3; k++)
			normals[3 * i + k] = n[k] / length;
	}
	for (k = 0; k < 3; k++)
	{
		(&box->min.x)[k] = MIN ((&box->min.x)[k], f->drop.position[k] - r * drawn_out);
		(&box->max.x)[k] = MAX ((&box->max.x)[k], f->drop.position[k] + r * drawn_out);
	}
}

/* All drops that fall are one thing to draw: hundreds of them, some millimetres large, were
 * each as dear as a wall, and rays were sent at them. */
static void
collect_drops (WoundWorld    *self,
               LrgComponent  *component,
               LrgRenderList *list)
{
	const guint         most = MIN (_lrg_wound_settings_limit (self->settings, WOUND_LIMIT_DROPS), MOST_BALLS);
	const guint         n = MIN (self->falling->len, most);
	g_autofree gfloat  *positions = NULL;
	g_autofree gfloat  *normals = NULL;
	gfloat              corners[BALL][3];
	LrgRenderItem       item;
	Mesh               *mesh;
	guint               i;

	if (n == 0)
		return;
	if (self->drop_look == NULL)
		make_drop_look (self);
	if (self->balls == NULL || self->n_balls != most)
	{
		g_clear_object (&self->balls);
		self->balls = make_balls (most);
		self->n_balls = most;
	}
	if (self->balls == NULL)
		return;
	lrg_render_item_init (&item);
	item.kind = LRG_RENDER_ITEM_MODEL;
	item.model = self->balls;
	/* rays pass them */
	item.flags = LRG_RENDER_ITEM_FLAG_TRANSPARENT;
	item.component = component;
	item.material = self->drop_look;
	memcpy (item.color, self->drop_color, sizeof self->drop_color);
	item.bounds.min.x = item.bounds.min.y = item.bounds.min.z = G_MAXFLOAT;
	item.bounds.max.x = item.bounds.max.y = item.bounds.max.z = -G_MAXFLOAT;
	for (i = 0; i < BALL; i++)
		ball_corner (i, corners[i]);
	positions = g_new (gfloat, 3 * BALL * n);
	normals = g_new (gfloat, 3 * BALL * n);
	for (i = 0; i < n; i++)
		place_drop (&g_array_index (self->falling, Falling, i), corners, positions + 3 * BALL * i, normals + 3 * BALL * i, &item.bounds);
	if (!lrg_render_list_accepts (list, &item))
		return;
	mesh = ((Model *) grl_model_get_handle (self->balls))->meshes;
	UpdateMeshBuffer (*mesh, 0, positions, (gint) (3 * BALL * n * sizeof (gfloat)), 0);
	UpdateMeshBuffer (*mesh, 2, normals, (gint) (3 * BALL * n * sizeof (gfloat)), 0);
	mesh->triangleCount = (gint) (BALL_FACES * n);
	lrg_render_list_add (list, &item);
}

static GrlTexture *
make_puff (void)
{
	const guint side = 64;
	guint8      pixels[4 * 64 * 64];
	guint       x;
	guint       y;

	for (y = 0; y < side; y++)
		for (x = 0; x < side; x++)
		{
			const gfloat u = ((gfloat) x + 0.5f) / (gfloat) side * 2.0f - 1.0f;
			const gfloat v = ((gfloat) y + 0.5f) / (gfloat) side * 2.0f - 1.0f;
			const gfloat f = MAX (1.0f - u * u - v * v, 0.0f);
			const gfloat n = 0.6f + 0.4f * lrg_hash_unit (lrg_hash_2d (5, x / 9, y / 9));
			guint8      *p = pixels + 4 * (y * side + x);

			p[0] = p[1] = p[2] = 255;
			p[3] = (guint8) (255.0f * f * f * n);
		}
	{
		g_autoptr(GrlImage) made = grl_image_new_from_pixels ((gint) side, (gint) side, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);

		return grl_texture_new_from_image (made);
	}
}

static void
make_drop_look (WoundWorld *self)
{
	static const gfloat dark[3] = { 0.02f, 0.02f, 0.02f };
	gfloat             *rgb = self->drop_color;
	guint               k;

	self->drop_look = lrg_material_new ();
	/* a drop is some millimetres thick */
	lrg_blood_get_color (self->settings, 0.6, 1.0, 0.0, dark, rgb);
	for (k = 0; k < 3; k++)
		rgb[k] = rgb[k] <= 0.0031308f ? 12.92f * rgb[k] : 1.055f * powf (rgb[k], 1.0f / 2.4f) - 0.055f;
	/* a plain shape has the colour of its item, times that of the material */
	lrg_material_set_base_color (self->drop_look, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_material_set_metallic (self->drop_look, 0.0f);
	/* smoother it would be, but the sun in a ball of three pixels is a white dot */
	lrg_material_set_roughness (self->drop_look, 0.60f);
}

void
_lrg_wound_world_collect_dome (WoundWorld    *self,
                               const gfloat  *at,
                               const gfloat  *normal,
                               gdouble        mass,
                               LrgComponent  *component,
                               LrgRenderList *list)
{
	LrgRenderItem item;
	gfloat        r;
	guint         k;

	if (!IsWindowReady () || !(mass > 2e-6))
		return;
	if (self->drop_look == NULL)
		make_drop_look (self);
	r = 0.5f * cbrtf (6.0f * (gfloat) (mass / DENSITY) / (gfloat) G_PI);
	lrg_render_item_init (&item);
	item.kind = LRG_RENDER_ITEM_PRIMITIVE;
	item.primitive = LRG_PRIMITIVE_UV_SPHERE;
	/* as large as it is, and not by its matrix: normals of one shrunk to a millimetre are none */
	item.params[0] = r;
	item.component = component;
	item.material = self->drop_look;
	memcpy (item.color, self->drop_color, sizeof self->drop_color);
	/* most of a ball stands out of the wound */
	for (k = 0; k < 3; k++)
	{
		item.world_matrix[12 + k] = at[k] + 0.55f * r * normal[k];
		(&item.bounds.min.x)[k] = item.world_matrix[12 + k] - r;
		(&item.bounds.max.x)[k] = item.world_matrix[12 + k] + r;
	}
	if (lrg_render_list_accepts (list, &item))
		lrg_render_list_add (list, &item);
}

void
_lrg_wound_world_collect (WoundWorld    *self,
                          LrgComponent  *component,
                          LrgRenderList *list)
{
	guint i;
	guint k;
	guint longest;

	if (!IsWindowReady () || _lrg_gpu_window_context () == NULL)
		return;
	if (self->window != _lrg_gpu_window_context ())
		drop_pictures (self);
	self->window = _lrg_gpu_window_context ();
	/* one picture of a floor each second time: thirty a second */
	self->turn++;
	self->next = NULL;
	longest = 0;
	self->made = 0;
	/* also those that are done and not looked at now: they hold up nobody */
	self->painting = 0;
	for (i = 0; i < self->floors->len; i++)
	{
		const Floor   *floor = g_ptr_array_index (self->floors, i);
		GHashTableIter iter;
		gpointer       one;

		g_hash_table_iter_init (&iter, floor->views);
		while (g_hash_table_iter_next (&iter, NULL, &one))
		{
			const View *view = one;

			/* three pictures of a tile are four megabytes: they go when nobody looks, or
			 * when the tile is gone */
			if (self->turn - view->seen > KEEPS_FOR && (view->paint == NULL || paint_is_done (view->paint)))
			{
				g_hash_table_iter_remove (&iter);
				continue;
			}
			if (view->paint == NULL)
				continue;
			if (!paint_is_done (view->paint))
				self->painting++;
			else if (self->turn % 2 == 0 && view->seen + 1 == self->turn && self->turn - view->sent > longest)
			{
				longest = self->turn - view->sent;
				self->next = view;
			}
		}
	}
	if (self->floors->len > 0 && self->square == NULL)
		self->square = make_square ();
	/* also what is there already is gone from sight once it is switched off */
	if (is_shown_to_any (self, LRG_WOUND_PART_POOLS))
		for (i = 0; i < self->floors->len && self->square != NULL; i++)
			collect_floor (self, g_ptr_array_index (self->floors, i), i, component, list);
	if (is_shown_to_any (self, LRG_WOUND_PART_DROPS))
		collect_drops (self, component, list);
	if (self->dust->len > 0 && self->puff == NULL)
		self->puff = make_puff ();
	for (i = 0; i < self->dust->len; i++)
	{
		const Dust   *dust = &g_array_index (self->dust, Dust, i);
		const gfloat  t = dust->age / dust->life;
		LrgRenderItem item;

		lrg_render_item_init (&item);
		item.kind = LRG_RENDER_ITEM_BILLBOARD;
		item.flags = LRG_RENDER_ITEM_FLAG_TRANSPARENT;
		item.params[0] = item.params[1] = 2.0f * dust->size;
		item.texture = self->puff;
		item.component = component;
		item.color[0] = 0.62f;
		item.color[1] = 0.58f;
		item.color[2] = 0.52f;
		item.color[3] = dust->thick * (1.0f - t) * (1.0f - t) * MIN (dust->age / 0.02f, 1.0f);
		for (k = 0; k < 3; k++)
		{
			item.world_matrix[12 + k] = dust->at[k];
			(&item.bounds.min.x)[k] = dust->at[k] - dust->size;
			(&item.bounds.max.x)[k] = dust->at[k] + dust->size;
		}
		if (lrg_render_list_accepts (list, &item))
			lrg_render_list_add (list, &item);
	}
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

GBytes *
_lrg_wound_world_save (WoundWorld *self)
{
	GVariantBuilder     floors;
	GVariantBuilder     drops;
	g_autoptr(GVariant) all = NULL;
	guint               i;

	g_variant_builder_init (&floors, G_VARIANT_TYPE ("a((ddd)(ddd)say)"));
	for (i = 0; self != NULL && i < self->floors->len; i++)
	{
		const Floor      *f = g_ptr_array_index (self->floors, i);
		g_autoptr(GBytes) bytes = lrg_blood_floor_save (f->floor);
		gsize             n = 0;
		gconstpointer     data = g_bytes_get_data (bytes, &n);

		g_variant_builder_add (&floors, "((ddd)(ddd)s@ay)", (gdouble) f->point[0], (gdouble) f->point[1], (gdouble) f->point[2], (gdouble) f->normal[0],
		                       (gdouble) f->normal[1], (gdouble) f->normal[2], f->material, g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, data, n, 1));
	}
	g_variant_builder_init (&drops, G_VARIANT_TYPE ("a" SAVE_DROP));
	for (i = 0; self != NULL && i < self->falling->len; i++)
	{
		const Falling *f = &g_array_index (self->falling, Falling, i);

		g_variant_builder_add (&drops, SAVE_DROP, (gdouble) f->drop.position[0], (gdouble) f->drop.position[1], (gdouble) f->drop.position[2],
		                       (gdouble) f->drop.velocity[0], (gdouble) f->drop.velocity[1], (gdouble) f->drop.velocity[2], (gdouble) f->drop.volume,
		                       (gdouble) f->age);
	}
	all = g_variant_ref_sink (g_variant_new (SAVE_FORMAT, (guchar) 1, self != NULL ? self->gone : 0.0, &floors, &drops));
	return g_variant_get_data_as_bytes (all);
}

gboolean
_lrg_wound_world_load (WoundWorld *self,
                       GBytes     *bytes,
                       GError    **error)
{
	g_autoptr(GVariant)     all = g_variant_ref_sink (g_variant_new_from_bytes (G_VARIANT_TYPE (SAVE_FORMAT), bytes, FALSE));
	g_autoptr(GVariantIter) iter = NULL;
	g_autoptr(GVariantIter) drops = NULL;
	g_autoptr(GArray)       falling = g_array_new (FALSE, FALSE, sizeof (Falling));
	g_autoptr(GPtrArray)    before = NULL;
	GVariant               *data;
	const gchar            *material;
	gdouble                 v[8];
	gdouble                 gone = 0.0;
	guchar                  version = 0;
	gboolean                good = g_variant_is_normal_form (all);
	guint                   i;

	if (good)
		g_variant_get (all, SAVE_FORMAT, &version, &gone, &iter, &drops);
	good = good && version == 1 && isfinite (gone) && gone >= 0.0;
	before = self->floors;
	self->floors = g_ptr_array_new_with_free_func (floor_free);
	while (good && g_variant_iter_next (iter, "((ddd)(ddd)&s@ay)", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &material, &data))
	{
		g_autoptr(GBytes) one = g_variant_get_data_as_bytes (data);
		gfloat            at[3];
		gfloat            normal[3];
		Floor            *floor;

		for (i = 0; i < 6; i++)
			good = good && isfinite (v[i]) && fabs (v[i]) < 1e6;
		for (i = 0; i < 3; i++)
		{
			at[i] = (gfloat) v[i];
			normal[i] = (gfloat) v[3 + i];
		}
		/* no save has more, and none makes room by what it brought itself */
		floor = good && self->floors->len < MOST_FLOORS ? floor_at (self, at, normal, material) : NULL;
		good = floor != NULL && lrg_blood_floor_load (floor->floor, one, error);
		g_variant_unref (data);
	}
	while (good && g_variant_iter_next (drops, SAVE_DROP, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]))
	{
		Falling f;

		for (i = 0; i < 8; i++)
			good = good && isfinite (v[i]) && fabs (v[i]) < 1e6;
		good = good && v[6] > 0.0 && v[6] < 1.0 && falling->len < 65536;
		for (i = 0; i < 3; i++)
		{
			f.drop.position[i] = (gfloat) v[i];
			f.drop.velocity[i] = (gfloat) v[3 + i];
		}
		f.drop.volume = (gfloat) v[6];
		f.age = (gfloat) v[7];
		g_array_append_val (falling, f);
	}
	{
		/* those in the air for longest go first, as with drops that come */
		const guint most = _lrg_wound_settings_limit (self->settings, WOUND_LIMIT_DROPS);

		for (i = 0; good && i + most < falling->len; i++)
			gone += g_array_index (falling, Falling, i).drop.volume * DENSITY;
		if (good && falling->len > most)
			g_array_remove_range (falling, 0, falling->len - most);
	}
	if (!good)
	{
		GPtrArray *made = self->floors;

		self->floors = g_steal_pointer (&before);
		g_ptr_array_unref (made);
		if (error != NULL && *error == NULL)
			g_set_error_literal (error, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE, "these are no floors with blood on them");
		return FALSE;
	}
	if (self->window != _lrg_gpu_window_context ())
		for (i = 0; i < before->len; i++)
			forget_views (g_ptr_array_index (before, i));
	g_array_unref (self->falling);
	self->falling = g_steal_pointer (&falling);
	g_array_set_size (self->landings, 0);
	self->gone = gone;
	self->dried = 0.0;
	return TRUE;
}
