/* lrg-wound-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "../animation/lrg-rig-private.h"
#include "../person/lrg-flesh-component.h"
#include "../person/lrg-living-component.h"
#include "../person/lrg-person-component-private.h"
#include "../person/lrg-person-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "lrg-substance-library.h"
#include "lrg-substance-parts.h"
#include "lrg-surface-drops-private.h"
#include "lrg-surface-drops-renderer.h"
#include "lrg-surface-drops.h"
#include "lrg-wound-cloth-private.h"
#include "lrg-wound-component.h"
#include "lrg-wound-private.h"
#include "lrg-wound-settings-private.h"
#include "lrg-wound-world-private.h"

#define DENSITY      (1060.0)
#define MOST_SKINS   (4u)
#define LONGEST      (0.5)            /* s: a step of drops on skin */
#define MOST_OVER    (8u)
#define TILES_A_TIME (64u)            /* of a picture that are painted at a time */
#define NEAR_SKIN    (0.035f)         /* m from a hem to the skin below it */
#define SAVE_DROP    "((ddd)(ddd)d)"
#define SAVE_CLOTH   "(ydddayay)"
#define SAVE_FORMAT  "(yayddduada(dd(ddd)u)a(ud(ddd)i)a(u" SAVE_CLOTH ")a(udd" SAVE_CLOTH "a" SAVE_DROP "))"

/* Blood that gathers at a place until it is a drop. */
typedef struct
{
	gdouble mass;         /* kg */
	gfloat  at[3];        /* on the body as it was made */
	gint    bone;
} Gather;

typedef struct
{
	WoundCloth *cloth;    /* nullable: nothing on it yet, or no shape for it */
	gint        part;     /* of the person, -1 */
	gboolean    tried;
	gboolean    put;      /* the person wears our picture of it now */
	Gather      hem;
} Garment;

/* A bare part of the body. */
typedef struct
{
	guint                    part;
	gboolean                 put;         /* the person wears our picture of it now */
	WoundCloth              *stain;       /* what dries on it */
	LrgSurfaceDrops         *drops;
	LrgSurfaceDropsRenderer *renderer;
	gdouble                  given;       /* kg that came */
	gdouble                  idle;        /* s since */
} Skin;

/* An end of a way through the body. */
typedef struct
{
	guint    wound;
	gboolean back;
	gint     bone;
	gchar    region[LRG_WOUND_NAME_SIZE];
	gfloat   at[3];       /* as it was made */
	gfloat   normal[3];
	Gather   gather;
	gdouble  came;        /* kg into cloth so far */
	gfloat   along[3];    /* of a graze: to the middle of its furrow; else nothing */
	guint    turn;        /* drops that came out of it */
} Mouth;

/* A drop of a save, until the body it runs on stands there again. */
typedef struct
{
	guint  skin;
	gfloat at[3];         /* from the entity, turned with it */
	gfloat way[3];
	gfloat volume;
} Waiting;

typedef struct
{
	gint     bone;
	gboolean down;
	gfloat   last[3];
	gboolean has_last;
	gdouble  carried;
} Sole;

/* One cloth of a ClothJob. */
typedef struct
{
	WoundCloth *cloth;           /* nobody else touches it but by _add() and _add_hole() */
	guint       garment;         /* its number; G_MAXUINT for skin */
	WoundCloth *over[MOST_OVER]; /* what lies on it, from the inside out */
	guint       n_over;
	gboolean    outside;         /* rain falls on it */
	gboolean    shown;
	/* what came of it */
	gdouble     drip;
	gdouble     washed;
	gfloat      at[3];
} ClothWork;

/*
 * What a person's cloth does for a while, on a thread of its own: the soaking, running,
 * drying and painting of all their garments and skin.  All it needs is in here, and it
 * writes only here and into those cloths; the thread of the level puts blood and holes
 * into them meanwhile, which wait there (lrg-wound-cloth.c), and reads the results when it
 * has seen under @lock that @running is over.
 */
typedef struct
{
	GArray  *work;         /* ClothWork */
	gdouble  dt;
	gdouble  drying;
	gdouble  rain;
	gfloat   gravity[3];
	gfloat  *pose;         /* 16 a bone; nullable */
	guint    n_bones;
	guint    side;         /* of a picture, 0: nothing is drawn */
	guint    tiles;        /* that may be painted */
	gboolean running;
	GMutex   lock;
	GCond    done;
} ClothJob;

/* A hand that is held on a wound. */
typedef struct
{
	gint    wound;        /* -1: on none */
	gdouble pressure;
	gdouble there;        /* s until it is there */
	gdouble on_it;        /* kg of blood on the palm */
	gfloat  last[3];
	gfloat  since_print;  /* m it went since */
	gboolean touches;
} Hand;

#define N_BODY     (6)
#define HAND_THERE (0.7)      /* s until a hand is where it was sent */

struct _LrgWoundComponent
{
	LrgComponent      parent_instance;

	LrgWoundSettings *own;
	LrgWoundSettings *rules;          /* what holds */
	guint             serials[4];

	gchar            *anatomy_path;
	gchar            *outfit_path;
	gfloat            flinch;
	gfloat            body_mass;      /* kg; 0: as the anatomy has it */
	gboolean          falls;
	gfloat            strength;       /* as the person has it, eased */
	LrgAnatomy       *anatomy;
	LrgOutfit        *outfit;
	LrgBleeding      *bleeding;
	gboolean          fitted;
	guint32           seed;

	LrgWorld3D       *home;           /* weak */
	WoundWorld       *world;
	LrgPersonComponent *person;       /* beside us; looked for each time */
	LrgPerson        *look;           /* whose parts and bones all of this is about */

	GArray           *garments;       /* Garment, one for each of the outfit */
	GPtrArray        *skins;
	gboolean          looked_for_skin;
	GArray           *mouths;
	Sole              soles[2];
	Sole              body[N_BODY];   /* hips, hands, back and knees */
	Hand              hands[2];
	GArray           *waiting;        /* Waiting: drops of a save that have no skin yet */
	gdouble           hit_at;         /* s of the last hit, on our clock */
	gdouble           clock;

	gdouble           unseen;         /* kg */

	ClothJob         *job;            /* nullable: cloth that is worked out beside us */
	gdouble           coarse;         /* 1: as near as can be .. 0: nobody looks */
	gconstpointer     window;         /* the pictures are of, of _lrg_gpu_window_context() */
	gdouble           real_clock;     /* s, whatever the speed of the blood */
	gdouble           seen_at;        /* the same when it was drawn last, below 0: never */
	gboolean          warm;           /* shapes were asked for */
	gdouble           owed;           /* s of cloth that the job has not had */
	gdouble           owed_rain;
};

G_DEFINE_FINAL_TYPE (LrgWoundComponent, lrg_wound_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_ANATOMY = N_WOUND_SETTINGS_PROPS + 1,
	PROP_OUTFIT,
	PROP_FLINCH,
	PROP_MASS,
	PROP_FALLS,
	N_PROPS
};

enum { SIGNAL_HIT, N_SIGNALS };
static guint signals[N_SIGNALS];

/* ==========================================================================
 * What holds for somebody
 * ========================================================================== */

static void wait_for_cloth (LrgWoundComponent *self);
static void hide_looks (LrgWoundComponent *self);

/* Tells a cloth what holds.  Where blood on clothes and skin is switched off, what had
 * soaked in is no longer painted, and holes still are. */
static void
tell_cloth (LrgWoundComponent *self,
            WoundCloth        *cloth)
{
	if (cloth == NULL)
		return;
	_lrg_wound_cloth_set_settings (cloth, self->rules);
	_lrg_wound_cloth_set_bloody (cloth, lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_SOAKING));
}

static LrgWoundSettings *
get_rules (LrgWoundComponent *self)
{
	LrgWorld3D       *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgWoundSettings *level = world != NULL ? lrg_wound_settings_get_level_of (world) : NULL;
	LrgWoundSettings *project = world != NULL ? lrg_wound_settings_get_project_of (world) : NULL;
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const guint       now[4] = { _lrg_wound_settings_serial (self->own), _lrg_wound_settings_serial (level), _lrg_wound_settings_serial (project),
	                             lrg_substance_parts_get_generation () };

	if (self->rules == NULL || memcmp (now, self->serials, sizeof now) != 0)
	{
		guint i;

		wait_for_cloth (self);
		g_clear_object (&self->rules);
		self->rules = lrg_wound_settings_new_resolved (entity != NULL ? G_OBJECT (entity) : G_OBJECT (world), self->own, level, project);
		memcpy (self->serials, now, sizeof now);
		lrg_bleeding_set_settings (self->bleeding, self->rules);
		for (i = 0; i < self->garments->len; i++)
			tell_cloth (self, g_array_index (self->garments, Garment, i).cloth);
		for (i = 0; i < self->skins->len; i++)
			tell_cloth (self, ((Skin *) g_ptr_array_index (self->skins, i))->stain);
	}
	return self->rules;
}

static LrgPersonComponent *
get_person (LrgWoundComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *person = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT) : NULL;

	self->person = person != NULL ? LRG_PERSON_COMPONENT (person) : NULL;
	return self->person;
}

static LrgPerson *
get_look (LrgWoundComponent *self)
{
	return self->person != NULL ? lrg_person_component_get_person (self->person) : NULL;
}

/* From the body as it was made to the world, by bone.  Free it.  A body without a person
 * stands as the entity does: one matrix, and @out_n is 0. */
static gfloat *
make_pose (LrgWoundComponent *self,
           guint             *out_n)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gfloat *m = lrg_entity3d_peek_world_matrix (entity);
	const gfloat *palette = self->person != NULL ? _lrg_person_component_get_palette (self->person, out_n) : NULL;
	gfloat       *out;
	guint         i;
	guint         r;
	guint         c;
	guint         k;

	if (self->person == NULL)
	{
		*out_n = 0;
		return g_memdup2 (m, 16 * sizeof (gfloat));
	}
	if (palette == NULL)
		return NULL;
	out = g_new (gfloat, 16 * *out_n);
	for (i = 0; i < *out_n; i++)
		for (c = 0; c < 4; c++)
			for (r = 0; r < 4; r++)
			{
				gfloat v = 0.0f;

				for (k = 0; k < 4; k++)
					v += m[4 * k + r] * palette[16 * i + 4 * c + k];
				out[16 * i + 4 * c + r] = v;
			}
	return out;
}

static void
to_world (const gfloat *pose,
          guint         n,
          gint          bone,
          const gfloat *p,
          gboolean      is_way,
          gfloat       *out)
{
	const gfloat *m = pose != NULL && bone >= 0 && (guint) bone < n ? pose + 16 * bone : pose;
	guint         r;

	for (r = 0; r < 3; r++)
		out[r] = m != NULL ? m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + (is_way ? 0.0f : m[12 + r]) : p[r];
}

static LrgOutfit *
get_outfit (LrgWoundComponent *self)
{
	if (self->outfit == NULL)
	{
		g_autoptr(GError) error = NULL;

		if (self->outfit_path != NULL)
		{
			self->outfit = lrg_outfit_new_from_file (self->outfit_path, &error);
			if (self->outfit == NULL)
				g_warning ("wound3d: %s", error->message);
		}
		if (self->outfit == NULL)
			self->outfit = lrg_outfit_new ();
		g_array_set_size (self->garments, 0);
	}
	/* others have it too, and may put something on over what is there */
	if (self->garments->len < lrg_outfit_get_n (self->outfit))
		g_array_set_size (self->garments, lrg_outfit_get_n (self->outfit));
	return self->outfit;
}

static LrgAnatomy *
get_anatomy (LrgWoundComponent *self)
{
	if (self->anatomy == NULL)
	{
		g_autoptr(GError) error = NULL;

		if (self->anatomy_path != NULL)
		{
			self->anatomy = lrg_anatomy_new_from_file (self->anatomy_path, &error);
			if (self->anatomy == NULL)
				g_warning ("wound3d: %s", error->message);
		}
		if (self->anatomy == NULL)
			self->anatomy = lrg_anatomy_new ();
		self->fitted = FALSE;
	}
	(void) get_person (self);
	if (!self->fitted && get_look (self) != NULL)
	{
		(void) lrg_anatomy_fit (self->anatomy, lrg_person_get_rig (get_look (self)));
		self->fitted = TRUE;
	}
	_lrg_bleeding_set_mass (self->bleeding, self->body_mass > 0.0f ? self->body_mass : lrg_anatomy_get_mass (self->anatomy));
	return self->anatomy;
}

/* ==========================================================================
 * Clothes and skin
 * ========================================================================== */

static gint
find_part (LrgPerson   *person,
           const gchar *name)
{
	guint i;

	for (i = 0; person != NULL && name != NULL && i < lrg_person_get_n_parts (person); i++)
		if (g_strcmp0 (lrg_person_get_part_name (person, i), name) == 0)
			return (gint) i;
	return -1;
}

/* What of the outfit soaks, made when the first blood comes to it.  One that is not
 * seen takes the shape of what is worn over it. */
static WoundCloth *
get_cloth (LrgWoundComponent *self,
           guint              i)
{
	LrgPerson *person = get_look (self);
	Garment   *garment;
	gint       shape = -1;
	guint      k;

	if (i >= self->garments->len)
		return NULL;
	garment = &g_array_index (self->garments, Garment, i);
	if (garment->cloth != NULL || garment->tried || person == NULL)
		return garment->cloth;
	garment->tried = TRUE;
	garment->part = find_part (person, lrg_outfit_get_part (self->outfit, i));
	garment->hem.bone = -1;
	for (k = i; k < self->garments->len && shape < 0; k++)
		shape = find_part (person, lrg_outfit_get_part (self->outfit, k));
	if (shape >= 0)
		garment->cloth = _lrg_wound_cloth_new (person, (guint) shape, lrg_outfit_get_layers (self->outfit, i), self->rules);
	tell_cloth (self, garment->cloth);
	if (garment->cloth != NULL)
		_lrg_wound_cloth_find_inside (garment->cloth, get_anatomy (self));
	return garment->cloth;
}

/* kg of blood that are in it. */
static gdouble
mass_in (WoundCloth *cloth)
{
	WoundClothTotals t;

	if (cloth == NULL)
		return 0.0;
	_lrg_wound_cloth_get_totals (cloth, &t);
	return t.wet + t.solid;
}

static void
skin_free (gpointer data)
{
	Skin *skin = data;

	_lrg_wound_cloth_free (skin->stain);
	g_clear_object (&skin->drops);
	g_clear_object (&skin->renderer);
	g_free (skin);
}

/* What a drop leaves on skin is there to stay. */
static gdouble
skin_keeps (const gfloat *rest,
            gdouble       radius,
            gdouble       amount,
            gpointer      data)
{
	Skin *skin = data;

	return _lrg_wound_cloth_add (skin->stain, rest, radius, amount);
}

/* Blood that runs leaves a line behind it: a film some 0.06 mm thick, four fifths as wide
 * as the drop (guesses): it wets skin and hardly draws back. */
static gdouble
leaves_a_line (LrgSurfaceDrops      *drops,
               const LrgSurfaceDrop *drop,
               const gfloat         *rest,
               gdouble               dt,
               gfloat               *force,
               gfloat               *grip,
               gfloat               *drag,
               gpointer              data)
{
	Skin         *skin = data;
	const gdouble v = sqrt (drop->velocity[0] * drop->velocity[0] + drop->velocity[1] * drop->velocity[1] + drop->velocity[2] * drop->velocity[2]);
	gdouble       volume;

	if (v < 1e-4)
		return 0.0;
	/* where one ran before there is one already */
	volume = MIN ((6e-5 - _lrg_wound_cloth_get_at (skin->stain, rest) / DENSITY) * 1.6 * drop->radius * v * dt, 0.3 * drop->volume);
	if (!(volume > 0.0))
		return 0.0;
	(void) _lrg_wound_cloth_add (skin->stain, rest, 0.0, volume * DENSITY);
	return volume;
}

static gboolean
falls_off (const gfloat *from,
           const gfloat *to,
           gdouble       volume,
           const gfloat *velocity,
           gpointer      data)
{
	LrgWoundComponent *self = data;

	return self->world != NULL && _lrg_wound_world_land (self->world, from, to, velocity, volume, NULL, NULL);
}

/* The parts of the person that no garment says it is: with "skin" in their material. */
static void
find_skins (LrgWoundComponent *self)
{
	LrgPerson *person = get_look (self);
	guint      i;

	if (self->looked_for_skin || person == NULL)
		return;
	self->looked_for_skin = TRUE;
	for (i = 0; i < lrg_person_get_n_parts (person) && self->skins->len < MOST_SKINS; i++)
	{
		LrgMaterial       *material = lrg_person_get_part_material (person, i);
		const LrgMeshData *mesh = lrg_person_get_part_mesh (person, i, 0);
		Skin              *skin;

		if (material == NULL || mesh == NULL || g_strcmp0 (lrg_material_get_name (material), "skin") != 0)
			continue;
		skin = g_new0 (Skin, 1);
		skin->part = i;
		skin->stain = _lrg_wound_cloth_new (person, i, NULL, self->rules);
		if (skin->stain == NULL)
		{
			g_free (skin);
			continue;
		}
		tell_cloth (self, skin->stain);
		g_ptr_array_add (self->skins, skin);
	}
}

static gboolean
start_drops (LrgWoundComponent *self,
             Skin              *skin)
{
	g_autoptr(LrgLiquid) blood = NULL;
	g_autoptr(GError)    error = NULL;
	LrgSubstance        *substance;

	if (skin->drops != NULL)
		return TRUE;
	blood = lrg_liquid_new_preset ("blood");
	skin->drops = lrg_surface_drops_new (lrg_person_get_part_mesh (get_look (self), skin->part, 0), blood, 0.0035f, 256, &error);
	if (skin->drops == NULL)
	{
		g_warning ("wound3d: %s", error->message);
		return FALSE;
	}
	substance = lrg_substance_library_get (lrg_substance_library_get_default (), "skin", NULL);
	if (substance != NULL)
		lrg_surface_drops_set_substance (skin->drops, lrg_substance_ask, substance, 1e-3);
	/* blood wets skin better than water does, and hardly draws back: a guess */
	lrg_surface_drops_set_angles (skin->drops, 62.0, 12.0);
	lrg_surface_drops_set_unevenness (skin->drops, 0.4);
	lrg_surface_drops_set_soaking (skin->drops, 0.010, 0.45);
	lrg_surface_drops_set_drink (skin->drops, skin_keeps, skin, NULL);
	lrg_surface_drops_set_land (skin->drops, falls_off, self, NULL);
	lrg_surface_drops_add_rule (skin->drops, "line", leaves_a_line, skin, NULL);
	skin->renderer = lrg_surface_drops_renderer_new ();
	return TRUE;
}

static void
pose_drops (LrgWoundComponent *self,
            Skin              *skin)
{
	guint         n = 0;
	const gfloat *palette = self->person != NULL ? _lrg_person_component_get_palette (self->person, &n) : NULL;

	if (palette != NULL)
		lrg_surface_drops_set_skin (skin->drops, palette, n);
	lrg_surface_drops_set_matrix (skin->drops, lrg_entity3d_peek_world_matrix (lrg_component_get_entity (LRG_COMPONENT (self))));
}

/* A drop onto the skin within @reach of a place in the world, which is @rest on the body
 * as it was made. */
static gboolean
onto_skin (LrgWoundComponent *self,
           const gfloat      *rest,
           const gfloat      *at,
           gfloat             reach,
           gdouble            mass)
{
	guint i;

	if (!lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_SOAKING) || get_look (self) == NULL)
		return FALSE;
	find_skins (self);
	for (i = 0; i < self->skins->len; i++)
	{
		Skin    *skin = g_ptr_array_index (self->skins, i);
		gboolean fresh = skin->drops == NULL;

		if (!_lrg_wound_cloth_is_near (skin->stain, rest, reach) || !start_drops (self, skin))
			continue;
		if (fresh)
		{
			pose_drops (self, skin);
			lrg_surface_drops_jump (skin->drops);
			lrg_surface_drops_advance (skin->drops, 1e-4);
		}
		if (lrg_surface_drops_add (skin->drops, at, reach, mass / DENSITY, NULL, 0.0f))
		{
			skin->given += mass;
			skin->idle = 0.0;
			return TRUE;
		}
	}
	return FALSE;
}

/* ==========================================================================
 * Where it goes
 * ========================================================================== */

/* Blood that hangs at a place of the world: on skin that is near, onto the floor when
 * it lies there, else in drops. */
static void
let_go (LrgWoundComponent *self,
        Gather            *gather,
        const gfloat      *pose,
        guint              n,
        gdouble            hangs_on,
        gboolean           try_skin)
{
	const gdouble drop = lrg_blood_get_drop_volume (hangs_on) * DENSITY;
	gfloat        at[3];
	gfloat        below[3];
	gfloat        hit[3];
	LrgBloodFloor *floor = NULL;
	guint         most = 8;
	static const gfloat still[3] = { 0.0f, 0.0f, 0.0f };

	if (!(gather->mass > 0.2 * drop))
		return;
	to_world (pose, n, gather->bone, gather->at, FALSE, at);
	if (_lrg_wound_world_is_weightless (self->world))
	{
		/* nothing pulls at it: it stays on the wound as a dome, and lets go when it is so
		 * large that the least movement of the body leaves it behind (how large: a guess) */
		LrgBloodDrop ball;
		gfloat       out[3];
		gfloat       way[3];
		guint        k;

		if (gather->mass < 6e-6 * DENSITY || !lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_DROPS))
			return;
		_lrg_anatomy_get_outward (self->anatomy, gather->at, out);
		to_world (pose, n, gather->bone, out, TRUE, way);
		for (k = 0; k < 3; k++)
		{
			self->seed = self->seed * 1664525u + 1013904223u;
			ball.position[k] = at[k] + 0.016f * way[k];
			ball.velocity[k] = 0.05f * way[k] + 0.02f * ((gfloat) (self->seed >> 24) / 255.0f - 0.5f);
		}
		ball.volume = (gfloat) (gather->mass / DENSITY);
		_lrg_wound_world_add_drop (self->world, &ball);
		gather->mass = 0.0;
		return;
	}
	memcpy (below, at, sizeof below);
	below[1] -= 0.05f;
	at[1] += 0.02f;
	if (lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_POOLS) && _lrg_wound_world_land (self->world, at, below, still, 0.0, hit, &floor)
	    && floor != NULL)
	{
		/* it lies there: nothing falls */
		lrg_blood_floor_pour (floor, hit, 0.008, gather->mass / DENSITY);
		gather->mass = 0.0;
		return;
	}
	at[1] -= 0.02f;
	if (try_skin && onto_skin (self, gather->at, at, NEAR_SKIN, MIN (gather->mass, 2.0 * drop)))
	{
		gather->mass -= MIN (gather->mass, 2.0 * drop);
		return;
	}
	while (gather->mass >= drop && most-- > 0)
	{
		LrgBloodDrop  falling;
		/* a stream breaks up into larger pieces than what hangs */
		const gdouble mass = most == 0 ? gather->mass : MIN (gather->mass, drop * (gather->mass > 6.0 * drop ? 1.8 : 1.0));
		guint         k;

		if (!lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_DROPS))
		{
			self->unseen += mass;
			gather->mass -= mass;
			continue;
		}
		self->seed = self->seed * 1664525u + 1013904223u;
		for (k = 0; k < 3; k++)
		{
			falling.position[k] = at[k] + (k == 1 ? -0.012f * (gfloat) most : 0.004f * ((gfloat) (self->seed >> (8 * k) & 255) / 255.0f - 0.5f));
			falling.velocity[k] = 0.0f;
		}
		falling.volume = (gfloat) (mass / DENSITY);
		_lrg_wound_world_add_drop (self->world, &falling);
		gather->mass -= mass;
	}
}

/* Blood out of one end of a wound, into the innermost thing over it. */
static void
come_out (LrgWoundComponent *self,
          Mouth             *mouth,
          gdouble            mass,
          const gfloat      *pose,
          guint              n)
{
	const guint n_garments = lrg_outfit_get_n (get_outfit (self));
	guint       i;

	/* a palm that is pressed on it gets its share first, some 2 g of it at most (guesses) */
	for (i = 0; i < 2; i++)
		if (self->hands[i].wound == (gint) mouth->wound && self->hands[i].there > HAND_THERE)
		{
			const gdouble takes = MIN (0.3 * mass, MAX (2e-3 - self->hands[i].on_it, 0.0));

			self->hands[i].on_it += takes;
			mass -= takes;
		}

	if (!lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_SOAKING))
	{
		mouth->gather.mass += mass;
		let_go (self, &mouth->gather, pose, n, 0.0024, FALSE);
		return;
	}
	for (i = 0; i < n_garments; i++)
	{
		WoundCloth *cloth;

		if (!lrg_outfit_covers (self->outfit, i, mouth->region))
			continue;
		cloth = get_cloth (self, i);
		if (cloth == NULL || !_lrg_wound_cloth_drinks (cloth))
			continue;
		/* without weight what is full does not hand it down */
		if (_lrg_wound_world_is_weightless (self->world) && _lrg_wound_cloth_get_at (cloth, mouth->at) > 0.9 * _lrg_wound_cloth_get_hold (cloth))
			continue;
		/* it is a film between cloth and skin that grows with what there is: some a
		 * third of what it will wet, no further than the cloth lies on (guesses): so it goes
		 * round an arm */
		mouth->came += mass;
		mass -= _lrg_wound_cloth_add (cloth, mouth->at, CLAMP (0.6 * sqrt (mouth->came / (G_PI * _lrg_wound_cloth_get_hold (cloth))), 0.006, 0.080), mass);
		if (mass <= 0.0)
			return;
	}
	mouth->gather.mass += mass;
	mass = mouth->gather.mass;
	let_go (self, &mouth->gather, pose, n, 0.0015, TRUE);
	if (mouth->gather.mass < mass)
	{
		/* a furrow seeps now here, now there */
		const gfloat t = fmodf (0.618034f * (gfloat) ++mouth->turn, 1.0f);
		guint        k;

		for (k = 0; k < 3; k++)
			mouth->gather.at[k] = mouth->at[k] + t * mouth->along[k];
	}
}

/* kg/m2 of rain on clothes that stand upright, since the last time. */
static gdouble
get_rain (LrgWoundComponent *self,
          gdouble            dt,
          const gfloat      *pose,
          guint              n)
{
	const gdouble rain = _lrg_wound_world_get_rain (self->world);
	gfloat        middle[3];
	gfloat        radius = 0.0f;

	if (!(rain > 0.0))
		return 0.0;
	_lrg_anatomy_get_ball (self->anatomy, pose, n, middle, &radius);
	middle[1] += 0.5f * radius;
	/* what falls straight down hits a wall of cloth by a third (a guess) */
	return _lrg_wound_world_is_sheltered (self->world, middle) ? 0.0 : 1000.0 * rain * dt / 3.0;
}

/* Whether garment @over lies over garment @i somewhere that both are. */
static gboolean
lies_over (LrgWoundComponent *self,
           guint              over,
           guint              i)
{
	guint k;

	for (k = 0; k < self->mouths->len; k++)
	{
		const gchar *region = g_array_index (self->mouths, Mouth, k).region;

		if (lrg_outfit_covers (self->outfit, i, region) && lrg_outfit_covers (self->outfit, over, region))
			return TRUE;
	}
	return FALSE;
}

/* Of all who are wounded: how many were hit after this one. */
static guint
hit_after (LrgWoundComponent *self)
{
	gpointer const *users;
	guint           n_users = 0;
	guint           n = 0;
	guint           i;

	users = _lrg_wound_world_get_users (self->world, &n_users);
	for (i = 0; i < n_users; i++)
	{
		const LrgWoundComponent *other = LRG_IS_WOUND_COMPONENT (users[i]) ? users[i] : NULL;

		n += other != NULL && other != self && other->mouths->len > 0 && other->clock - other->hit_at < self->clock - self->hit_at;
	}
	return n;
}

static void
run_cloth (gpointer data,
           gpointer user_data)
{
	ClothJob *job = data;
	guint     i;
	guint     k;

	for (i = 0; i < job->work->len; i++)
	{
		ClothWork *work = &g_array_index (job->work, ClothWork, i);

		_lrg_wound_cloth_set_gravity (work->cloth, job->gravity);
		if (job->n_bones > 0 && work->garment != G_MAXUINT)
			_lrg_wound_cloth_set_pose (work->cloth, job->pose, job->n_bones);
		if (job->rain > 0.0 && work->outside)
			work->washed = _lrg_wound_cloth_rain (work->cloth, job->rain);
		_lrg_wound_cloth_advance (work->cloth, job->dt, job->drying, &work->drip, work->at);
		for (k = 0; k < work->n_over; k++)
			_lrg_wound_cloth_pass (work->cloth, work->over[k], job->dt);
	}
	for (i = 0; i < job->work->len; i++)
	{
		ClothWork *work = &g_array_index (job->work, ClothWork, i);

		if (work->shown)
			(void) _lrg_wound_cloth_prepare (work->cloth, job->side, job->tiles);
	}
	g_mutex_lock (&job->lock);
	job->running = FALSE;
	g_cond_signal (&job->done);
	g_mutex_unlock (&job->lock);
}

/* Whether nobody works on the cloths. */
static gboolean
cloth_rests (LrgWoundComponent *self)
{
	gboolean running;

	if (self->job == NULL)
		return TRUE;
	g_mutex_lock (&self->job->lock);
	running = self->job->running;
	g_mutex_unlock (&self->job->lock);
	return !running;
}

/* Lets what is being worked out beside us come to its end, and takes what came of it. */
static void
wait_for_cloth (LrgWoundComponent *self)
{
	ClothJob *job = self->job;
	guint     i;

	if (job == NULL)
		return;
	g_mutex_lock (&job->lock);
	while (job->running)
		g_cond_wait (&job->done, &job->lock);
	g_mutex_unlock (&job->lock);
	self->job = NULL;
	for (i = 0; i < job->work->len; i++)
	{
		const ClothWork *work = &g_array_index (job->work, ClothWork, i);

		_lrg_wound_cloth_hand_out (work->cloth);
		self->unseen += work->washed;
		if (work->garment == G_MAXUINT)
			self->unseen += work->drip;
		else if (work->drip > 0.0)
		{
			Gather *hem = &g_array_index (self->garments, Garment, work->garment).hem;

			memcpy (hem->at, work->at, sizeof hem->at);
			hem->bone = _lrg_anatomy_find_bone (self->anatomy, work->at);
			hem->mass += work->drip;
		}
	}
	g_mutex_clear (&job->lock);
	g_cond_clear (&job->done);
	g_array_unref (job->work);
	g_free (job->pose);
	g_free (job);
}

/* The threads for cloth, of all levels. */
static GThreadPool *
cloth_pool (void)
{
	static gsize        once = 0;
	static GThreadPool *pool = NULL;

	if (g_once_init_enter (&once))
	{
		/* threads of its own: whether there are any is known from the start */
		pool = g_thread_pool_new (run_cloth, NULL, 3, TRUE, NULL);
		g_once_init_leave (&once, 1);
	}
	return pool;
}

/* Hands the cloth to a thread, when its time has come.  What came of the last time is
 * taken then and not before, however fast that thread was: the level goes the same way on
 * each machine. */
static void
soak_on (LrgWoundComponent *self,
         gdouble            dt,
         const gfloat      *pose,
         guint              n)
{
	/* near: as often as a second in twenty, many who bleed less often; one that nobody
	 * sees each second */
	const gdouble near_by = CLAMP (0.05 * _lrg_wound_world_get_n_users (self->world) / 4.0, 0.05, 0.5);
	const gdouble each = near_by + (1.0 - self->coarse) * (1.0 - near_by);
	ClothJob     *job;
	guint         i;
	guint         k;

	self->owed += dt;
	self->owed_rain += get_rain (self, dt, pose, n);
	if (self->owed < each - 1e-4)
		return;
	wait_for_cloth (self);
	job = g_new0 (ClothJob, 1);
	job->work = g_array_new (FALSE, TRUE, sizeof (ClothWork));
	for (i = 0; i < self->garments->len + self->skins->len; i++)
	{
		const gboolean is_skin = i >= self->garments->len;
		Garment       *garment = is_skin ? NULL : &g_array_index (self->garments, Garment, i);
		ClothWork      work;

		memset (&work, 0, sizeof work);
		work.cloth = is_skin ? ((Skin *) g_ptr_array_index (self->skins, i - self->garments->len))->stain : garment->cloth;
		if (work.cloth == NULL)
			continue;
		work.garment = is_skin ? G_MAXUINT : i;
		work.shown = is_skin || garment->part >= 0;
		work.outside = TRUE;
		for (k = i + 1; !is_skin && k < self->garments->len; k++)
		{
			WoundCloth *over = get_cloth (self, k);

			if (lies_over (self, k, i))
				work.outside = FALSE;
			if (over == NULL || work.n_over == MOST_OVER)
				continue;
			work.over[work.n_over++] = over;
			/* through wax nothing goes on */
			if (!_lrg_wound_cloth_drinks (over))
				break;
		}
		_lrg_wound_cloth_set_apart (work.cloth);
		_lrg_wound_cloth_hand_over (work.cloth);
		g_array_append_val (job->work, work);
	}
	if (job->work->len == 0)
	{
		g_array_unref (job->work);
		g_free (job);
		self->owed = self->owed_rain = 0.0;
		return;
	}
	job->dt = self->owed;
	job->rain = self->owed_rain;
	job->drying = _lrg_wound_world_get_drying (self->world) * _lrg_wound_settings_k (self->rules, WOUND_K_POOL_DRYING);
	memcpy (job->gravity, _lrg_wound_world_get_gravity (self->world), sizeof job->gravity);
	if (pose != NULL && n > 0)
	{
		job->pose = g_memdup2 (pose, 16 * sizeof (gfloat) * n);
		job->n_bones = n;
	}
	/* near and seen: all of the picture; far or unseen: a coarse one */
	if (self->seen_at >= 0.0 && lrg_wound_settings_get_level (self->rules) != LRG_WOUND_LEVEL_NONE)
	{
		job->side = self->coarse > 0.5 && hit_after (self) < _lrg_wound_settings_limit (self->rules, WOUND_LIMIT_PEOPLE) ? 4096 : 512;
		job->tiles = TILES_A_TIME;
	}
	self->owed = self->owed_rain = 0.0;
	job->running = TRUE;
	g_mutex_init (&job->lock);
	g_cond_init (&job->done);
	self->job = job;
	/* told of an error GLib has the job all the same: it must not run here as well */
	if (g_thread_pool_get_num_threads (cloth_pool ()) > 0)
		(void) g_thread_pool_push (cloth_pool (), job, NULL);
	else
		run_cloth (job, NULL);
}

/* Drops on skin, and what hangs at a hem: on the thread of the level, after the cloth. */
static void
after_cloth (LrgWoundComponent *self,
             gdouble            dt,
             const gfloat      *pose,
             guint              n)
{
	const gfloat *gravity = _lrg_wound_world_get_gravity (self->world);
	guint         i;

	for (i = 0; i < self->garments->len; i++)
	{
		Garment *garment = &g_array_index (self->garments, Garment, i);

		if (garment->hem.mass > 0.0)
			let_go (self, &garment->hem, pose, n, 0.0020, TRUE);
	}
	for (i = 0; i < self->skins->len; i++)
	{
		Skin   *skin = g_ptr_array_index (self->skins, i);
		gdouble left = MIN (dt, 6.0 * LONGEST);

		if (skin->drops == NULL)
			continue;
		skin->idle += dt;
		/* what stands still sets */
		lrg_surface_drops_set_soaking (skin->drops, 0.010 * (1.0 + pow (skin->idle / 60.0, 2.0)), 0.45);
		pose_drops (self, skin);
		lrg_surface_drops_set_gravity (skin->drops, gravity);
		/* drops of somebody nobody sees go in long steps */
		while (left > 1e-6)
		{
			const gdouble step = MIN (left, self->coarse > 0.0 ? LONGEST : 6.0 * LONGEST);

			lrg_surface_drops_advance (skin->drops, step);
			left -= step;
		}
	}
}

/* FALSE when who was told of a stage or of a wound that stopped took them out of the level. */
static gboolean
bleed_on (LrgWoundComponent *self,
          LrgEntity3D       *entity,
          gdouble            dt,
          const gfloat      *pose,
          guint              n)
{
	const gdouble amount = _lrg_wound_settings_amount (self->rules);
	guint         i;

	if (!_lrg_wound_settings_bleeds (self->rules))
		return TRUE;
	lrg_bleeding_advance (self->bleeding, dt);
	if (self->world == NULL || lrg_component_get_entity (LRG_COMPONENT (self)) != entity)
		return FALSE;
	/* or gave them another body, or other clothes */
	(void) get_anatomy (self);
	(void) get_outfit (self);
	for (i = 0; i < self->mouths->len; i++)
	{
		Mouth          *mouth = &g_array_index (self->mouths, Mouth, i);
		LrgBleedingFlow flow;
		gdouble         mass;

		if (!lrg_bleeding_get_flow (self->bleeding, mouth->wound, &flow))
			continue;
		mass = (mouth->back ? flow.back : flow.front) * DENSITY * amount;
		if (mass > 0.0)
			come_out (self, mouth, mass, pose, n);
	}
	return TRUE;
}

/* ==========================================================================
 * Soles, hands, a body on the floor
 * ========================================================================== */

static void
touch_floor (LrgWoundComponent *self,
             Sole              *sole,
             LrgBloodPrint      print,
             const gfloat      *pose,
             guint              n,
             const LrgRigBone  *bones,
             gdouble            real_dt)
{
	const gfloat  high = print == LRG_BLOOD_PRINT_SOLE ? 0.115f : 0.16f;
	gfloat        at[3];
	gfloat        tip[3];
	gfloat        below[3];
	gfloat        hit[3];
	gfloat        moved = 0.0f;
	gfloat        way[3];
	LrgBloodFloor *floor = NULL;
	guint         k;
	static const gfloat still[3] = { 0.0f, 0.0f, 0.0f };

	if (sole->bone < 0 || (guint) sole->bone >= n)
		return;
	to_world (pose, n, sole->bone, bones[sole->bone].at, FALSE, at);
	to_world (pose, n, sole->bone, bones[sole->bone].to, FALSE, tip);
	for (k = 0; k < 3; k++)
	{
		moved += sole->has_last ? (at[k] - sole->last[k]) * (at[k] - sole->last[k]) : 0.0f;
		way[k] = print == LRG_BLOOD_PRINT_SOLE || !sole->has_last ? tip[k] - at[k] : at[k] - sole->last[k];
		below[k] = at[k] - (k == 1 ? high : 0.0f);
	}
	moved = sqrtf (moved);
	if (print == LRG_BLOOD_PRINT_SOLE)
	{
		const gboolean quiet = moved < 0.25f * (gfloat) MAX (real_dt, 1e-4);
		gboolean       rests;
		static const gfloat size[2] = { 0.285f, 0.105f };

		/* one that stands goes on standing; one that lies on its side is no sole */
		if (quiet && sole->down)
			return;
		rests = quiet && at[1] > tip[1] - 0.01f && _lrg_wound_world_land (self->world, at, below, still, 0.0, hit, &floor);

		if (rests && !sole->down && floor != NULL)
		{
			/* the ball of the foot is ahead of the ankle */
			for (k = 0; k < 3; k += 2)
				hit[k] += 0.55f * (tip[k] - at[k]);
			lrg_blood_floor_press (floor, print, hit, way, size, &sole->carried);
		}
		sole->down = rests;
		memcpy (sole->last, at, sizeof at);
		sole->has_last = TRUE;
		return;
	}
	/* one that slides leaves a mark for each stretch of its way */
	if (!sole->has_last || moved > 0.07f)
	{
		const gfloat size[2] = { moved * 1.25f, print == LRG_BLOOD_PRINT_SMEAR && bones[sole->bone].radius > 0.08f ? 0.26f : 0.09f };

		if (sole->has_last && moved < 0.5f && _lrg_wound_world_land (self->world, at, below, still, 0.0, hit, &floor) && floor != NULL)
		{
			for (k = 0; k < 3; k += 2)
				hit[k] -= 0.5f * way[k];
			lrg_blood_floor_press (floor, LRG_BLOOD_PRINT_SMEAR, hit, way, size, &sole->carried);
		}
		memcpy (sole->last, at, sizeof at);
		sole->has_last = TRUE;
	}
}

static void
smear_on (LrgWoundComponent *self,
          gdouble            real_dt,
          const gfloat      *pose,
          guint              n)
{
	static const gchar *const names[2 + N_BODY] = { "foot.L", "foot.R", "hips", "hand.L", "hand.R", "chest", "lower_leg.L", "lower_leg.R" };
	const LrgRigBone         *bones;
	guint                     n_bones = 0;
	guint                     i;

	if (!lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_SMEARS) || pose == NULL || get_look (self) == NULL
	    || _lrg_wound_world_get_n_floors (self->world) == 0)
		return;
	bones = _lrg_rig_get_bones (lrg_person_get_rig (get_look (self)), &n_bones);
	for (i = 0; i < 2 + N_BODY; i++)
	{
		Sole *sole = i < 2 ? &self->soles[i] : &self->body[i - 2];

		if (sole->bone == -2)
			sole->bone = lrg_rig_find_bone (lrg_person_get_rig (get_look (self)), names[i]);
		/* knees, back and hips of somebody who stands touch no floor */
		if (i >= 2 && self->strength >= 1.0f && sole->carried <= 0.0)
			continue;
		touch_floor (self, sole, i < 2 ? LRG_BLOOD_PRINT_SOLE : LRG_BLOOD_PRINT_SMEAR, pose, MIN (n, n_bones), bones, real_dt);
	}
}

/* ==========================================================================
 * Hands on a wound
 * ========================================================================== */

static const gchar *const hand_names[2] = { "hand.L", "hand.R" };

static const Mouth *
mouth_of (LrgWoundComponent *self,
          gint               wound)
{
	guint i;

	for (i = 0; wound >= 0 && i < self->mouths->len; i++)
		if (g_array_index (self->mouths, Mouth, i).wound == (guint) wound)
			return &g_array_index (self->mouths, Mouth, i);
	return NULL;
}

gboolean
lrg_wound_component_hold (LrgWoundComponent *self,
                          const gchar       *hand,
                          gint               wound,
                          gdouble            pressure)
{
	guint h;

	g_return_val_if_fail (LRG_IS_WOUND_COMPONENT (self) && hand != NULL, FALSE);

	for (h = 0; h < 2 && !g_str_equal (hand, hand_names[h]); h++)
		;
	if (h == 2 || !isfinite (pressure) || (wound >= 0 && mouth_of (self, wound) == NULL))
		return FALSE;
	if (self->hands[h].wound >= 0)
		lrg_bleeding_press (self->bleeding, (guint) self->hands[h].wound, 0.0);
	self->hands[h].wound = MAX (wound, -1);
	self->hands[h].pressure = MAX (pressure, 0.0);
	self->hands[h].there = 0.0;
	if (wound < 0 && get_person (self) != NULL)
		(void) lrg_person_component_reach (self->person, hand_names[h], NULL, 0.8f);
	return TRUE;
}

/* Another person stands there now: parts and bones of the one before are nobody's.  The
 * wounds are the same; blood on what they had on went with it. */
static void
become (LrgWoundComponent *self)
{
	guint i;

	wait_for_cloth (self);
	for (i = 0; i < self->garments->len; i++)
	{
		Garment *garment = &g_array_index (self->garments, Garment, i);

		self->unseen += garment->hem.mass + mass_in (garment->cloth);
		g_clear_pointer (&garment->cloth, _lrg_wound_cloth_free);
		memset (garment, 0, sizeof *garment);
	}
	for (i = 0; i < self->skins->len; i++)
	{
		const Skin *skin = g_ptr_array_index (self->skins, i);

		self->unseen += mass_in (skin->stain);
		if (skin->drops != NULL)
		{
			LrgSurfaceDropsTotals t;

			lrg_surface_drops_get_totals (skin->drops, &t);
			self->unseen += (t.drops + t.film + t.falling) * DENSITY;
		}
	}
	for (i = 0; i < self->waiting->len; i++)
		self->unseen += g_array_index (self->waiting, Waiting, i).volume * DENSITY;
	g_array_set_size (self->waiting, 0);
	g_ptr_array_set_size (self->skins, 0);
	self->looked_for_skin = FALSE;
	self->warm = FALSE;
	for (i = 0; i < 2 + N_BODY; i++)
	{
		Sole *sole = i < 2 ? &self->soles[i] : &self->body[i - 2];

		sole->bone = -2;
		sole->down = sole->has_last = FALSE;
	}
	/* fitting takes from it what a rig has no bone for: begin with all of it */
	g_clear_object (&self->anatomy);
	(void) get_anatomy (self);
	for (i = 0; i < self->mouths->len; i++)
	{
		Mouth *mouth = &g_array_index (self->mouths, Mouth, i);

		mouth->bone = _lrg_anatomy_find_bone (self->anatomy, mouth->at);
		mouth->gather.bone = mouth->bone;
	}
}

/* get_person(), and whether that is still who all of this is about.  Only where nothing of
 * it is being gone through. */
static LrgPersonComponent *
meet_person (LrgWoundComponent *self)
{
	LrgPersonComponent *person = get_person (self);
	LrgPerson          *look = get_look (self);

	/* while the next one is read from its files there is none */
	if (look != NULL && look != self->look)
	{
		const gboolean another = self->look != NULL;

		g_set_object (&self->look, look);
		if (another)
			become (self);
	}
	return person;
}

/* A palm with blood on it that meets something leaves a print there, and a smear when it
 * goes on along it. */
static void
print_hand (LrgWoundComponent *self,
            Hand              *hand,
            gint               bone,
            const LrgRigBone  *bones,
            const gfloat      *pose,
            guint              n)
{
	static const gfloat still[3] = { 0.0f, 0.0f, 0.0f };
	LrgBloodFloor *floor = NULL;
	gfloat         at[3];
	gfloat         tip[3];
	gfloat         hit[3];
	gfloat         way[3];
	gfloat         moved = 0.0f;
	gboolean       touches;
	guint          k;

	if (bone < 0 || (guint) bone >= n || !(hand->on_it > 1e-6))
		return;
	to_world (pose, n, bone, bones[bone].at, FALSE, at);
	to_world (pose, n, bone, bones[bone].to, FALSE, tip);
	for (k = 0; k < 3; k++)
	{
		way[k] = tip[k] - at[k];
		moved += (tip[k] - hand->last[k]) * (tip[k] - hand->last[k]);
		/* fingers go on for as long again */
		tip[k] += 1.1f * way[k];
	}
	moved = sqrtf (moved);
	if (hand->touches && moved < 0.05f)
		return;
	touches = _lrg_wound_world_land (self->world, at, tip, still, 0.0, hit, &floor) && floor != NULL;
	if (!touches)
	{
		/* or it lies flat on something: at rest a palm looks to the thigh */
		const gfloat rest[3] = { 0.0f, 0.0f, bones[bone].at[2] < 0.0f ? 1.0f : -1.0f };
		gfloat       palm[3];
		gfloat       into[3];

		to_world (pose, n, bone, rest, TRUE, palm);
		for (k = 0; k < 3; k++)
		{
			palm[k] = 0.06f * palm[k];
			into[k] = at[k] + way[k] + palm[k];
			palm[k] = at[k] + way[k];
		}
		touches = _lrg_wound_world_land (self->world, palm, into, still, 0.0, hit, &floor) && floor != NULL;
	}
	if (touches)
	{
		const gfloat size[2] = { hand->touches ? 1.3f * moved : 0.185f, 0.095f };

		for (k = 0; k < 3 && hand->touches; k++)
			way[k] = (at[k] + (tip[k] - at[k]) / 2.1f) - hand->last[k];
		if (!hand->touches && fabsf (way[1]) < 0.8f * hypotf (way[0], way[2]))
		{
			/* an arm held out to a wall: fingers point up on it */
			way[0] = way[2] = 0.0f;
			way[1] = 1.0f;
		}
		lrg_blood_floor_press (floor, hand->touches ? LRG_BLOOD_PRINT_SMEAR : LRG_BLOOD_PRINT_HAND, hit, way, size, &hand->on_it);
	}
	hand->touches = touches;
	for (k = 0; k < 3; k++)
		hand->last[k] = at[k] + (tip[k] - at[k]) / 2.1f;
}

static void
use_hands (LrgWoundComponent *self,
           gdouble            real_dt,
           const gfloat      *pose,
           guint              n)
{
	const LrgRigBone *bones = NULL;
	guint             n_bones = 0;
	guint             h;
	guint             k;

	if (self->person == NULL || get_look (self) == NULL || pose == NULL)
		return;
	for (h = 0; h < 2; h++)
	{
		Hand        *hand = &self->hands[h];
		const Mouth *mouth = mouth_of (self, hand->wound);
		gfloat       at[3];
		gfloat       out[3];

		if (mouth == NULL)
		{
			if (hand->on_it > 0.0 && lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_SMEARS))
			{
				if (bones == NULL)
					bones = _lrg_rig_get_bones (lrg_person_get_rig (get_look (self)), &n_bones);
				print_hand (self, hand, lrg_rig_find_bone (lrg_person_get_rig (get_look (self)), hand_names[h]), bones, pose, MIN (n, n_bones));
			}
			continue;
		}
		to_world (pose, n, mouth->bone, mouth->at, FALSE, at);
		to_world (pose, n, mouth->bone, mouth->normal, TRUE, out);
		for (k = 0; k < 3; k++)
		{
			at[k] += 0.02f * out[k];
			out[k] = -out[k];
		}
		(void) lrg_person_component_lay_hand (self->person, hand_names[h], at, out, 0.8f);
		hand->there += real_dt;
		if (hand->there > HAND_THERE)
			lrg_bleeding_press (self->bleeding, (guint) hand->wound, hand->pressure * self->strength);
	}
}

/* Who has lost much sinks down: no faster than somebody whose legs give way, whatever the
 * speed of the blood is.  Nobody gets up by themselves. */
static void
sink_down (LrgWoundComponent *self,
           gdouble            real_dt)
{
	const gfloat left = (gfloat) lrg_bleeding_get_strength (self->bleeding);

	if (!self->falls || self->person == NULL || left >= self->strength)
		return;
	self->strength = MAX (left, self->strength - 0.25f * (gfloat) real_dt);
	g_object_set (self->person, "strength", self->strength, "body-mass", MAX (1.0f, self->body_mass > 0.0f ? self->body_mass : (gfloat) lrg_anatomy_get_mass (get_anatomy (self))), NULL);
}

/* ==========================================================================
 * A hit
 * ========================================================================== */

static void
add_mouth (LrgWoundComponent   *self,
           const LrgWoundTrack *track,
           guint                wound,
           gboolean             back)
{
	Mouth mouth;

	memset (&mouth, 0, sizeof mouth);
	mouth.wound = wound;
	mouth.back = back;
	mouth.bone = back ? track->bone_out : track->bone_in;
	memcpy (mouth.at, back ? track->exit_rest : track->entry_rest, sizeof mouth.at);
	memcpy (mouth.normal, back ? track->exit_normal : track->entry_normal, sizeof mouth.normal);
	{
		/* it may come out of another part than it went into */
		const gchar *region = back ? _lrg_anatomy_find_region (get_anatomy (self), track->exit_rest) : NULL;

		g_strlcpy (mouth.region, region != NULL ? region : track->region, sizeof mouth.region);
	}
	if (track->outcome == LRG_WOUND_OUTCOME_GRAZE)
	{
		guint k;

		for (k = 0; k < 3; k++)
			mouth.along[k] = 0.5f * (back ? track->entry_rest[k] - track->exit_rest[k] : track->exit_rest[k] - track->entry_rest[k]);
	}
	mouth.gather.bone = mouth.bone;
	memcpy (mouth.gather.at, mouth.at, sizeof mouth.at);
	g_array_append_val (self->mouths, mouth);
}

/* Holes in what is worn: @stop: only up to that garment, from the outside. */
static void
make_holes (LrgWoundComponent   *self,
            const LrgWoundTrack *track,
            gboolean             back,
            guint32              seed)
{
	const guint  n = lrg_outfit_get_n (get_outfit (self));
	const gchar *other = back ? _lrg_anatomy_find_region (get_anatomy (self), track->exit_rest) : NULL;
	const gchar *region = other != NULL ? other : track->region;
	const gfloat *lie = back ? track->lie_out : track->lie_in;
	const gboolean lies = lie[0] != 0.0f || lie[1] != 0.0f || lie[2] != 0.0f;
	guint        i;

	for (i = 0; i < n; i++)
	{
		WoundCloth *cloth;

		if (!lrg_outfit_covers (self->outfit, i, region) || (track->stopped_by >= 0 && (gint) i < track->stopped_by))
			continue;
		cloth = get_cloth (self, i);
		if (cloth == NULL)
			continue;
		_lrg_wound_cloth_add_hole (cloth, back ? track->exit_rest : track->entry_rest,
		                           back ? 0.8 * track->hole_out : track->hole_in > 0.0 ? track->hole_in : 0.0042, back, seed + i);
		if (lies)
			_lrg_wound_cloth_lengthen_hole (cloth, back ? track->exit_rest : track->entry_rest, lie, back ? 0.8 : 1.0);
		/* what held is pressed in, three times as wide as deep (by eye) */
		if ((gint) i == track->stopped_by && !back)
			_lrg_wound_cloth_add_dent (cloth, track->dent, 3.0 * track->dent + 0.008);
	}
	for (i = 0; i < n; i++)
		if (lrg_outfit_covers (self->outfit, i, region))
			return;
	/* bare skin; a graze is one furrow, made when it goes in */
	find_skins (self);
	for (i = 0; i < self->skins->len; i++)
	{
		WoundCloth *stain = ((Skin *) g_ptr_array_index (self->skins, i))->stain;

		if (!_lrg_wound_cloth_is_near (stain, back ? track->exit_rest : track->entry_rest, 0.03f))
			continue;
		if (track->outcome != LRG_WOUND_OUTCOME_GRAZE)
		{
			_lrg_wound_cloth_add_hole (stain, back ? track->exit_rest : track->entry_rest, back ? track->hole_out : track->hole_in, back, seed);
			if (lies)
				_lrg_wound_cloth_lengthen_hole (stain, back ? track->exit_rest : track->entry_rest, lie, 0.9);
		}
		else if (!back)
			_lrg_wound_cloth_add_graze (stain, track->entry_rest, track->exit_rest, 0.8 * track->hole_in, seed);
	}
}

/* The body gives way a little.  An animation: a bullet has the push of a hand, and what
 * a person does then no formula knows. */
static void
give_way (LrgWoundComponent   *self,
          const LrgWoundTrack *track,
          const gfloat        *way)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gfloat *m = lrg_entity3d_peek_world_matrix (entity);
	LrgPerson    *person = get_look (self);
	const gint    chest = person != NULL ? lrg_rig_find_bone (lrg_person_get_rig (person), "chest") : -1;
	gfloat        d[3];
	gfloat        spin[3];
	LrgComponent *living = lrg_entity3d_get_component (entity, LRG_TYPE_LIVING_COMPONENT);
	const gfloat  hard = self->flinch * (gfloat) CLAMP ((track->energy_body + track->energy_worn) / 150.0, 0.3, 1.6);
	guint         k;

	if (self->person == NULL || !(hard > 0.0f) || track->bone_in < 0)
		return;
	/* a blow (lrg_anatomy_injure()) comes from what has thrown them already */
	if (!(track->energy_body + track->energy_worn > 0.0))
		return;
	/* one who lives does so by themselves */
	if (living != NULL && lrg_living_component_get_body ((LrgLivingComponent *) living) != NULL)
		return;
	for (k = 0; k < 3; k++)
		d[k] = m[4 * k] * way[0] + m[4 * k + 1] * way[1] + m[4 * k + 2] * way[2];
	/* a limb hangs down, a trunk stands up */
	spin[0] = (track->trunk ? 1.0f : -1.0f) * d[2] * 3.2f * hard;
	spin[1] = 0.0f;
	spin[2] = (track->trunk ? -1.0f : 1.0f) * d[0] * 3.2f * hard;
	_lrg_person_component_push_bone (self->person, (guint) track->bone_in, spin);
	if (chest >= 0 && chest != track->bone_in)
	{
		spin[0] = d[2] * 1.1f * hard;
		spin[1] = (track->entry_rest[2] > 0.0f ? -1.0f : 1.0f) * d[0] * -1.4f * hard;
		spin[2] = -d[0] * 1.1f * hard;
		_lrg_person_component_push_bone (self->person, (guint) chest, spin);
	}
}

static gboolean
is_covered (LrgWoundComponent *self,
            const gchar       *region)
{
	guint i;

	for (i = 0; i < lrg_outfit_get_n (self->outfit); i++)
		if (lrg_outfit_covers (self->outfit, i, region))
			return TRUE;
	return FALSE;
}

void
lrg_wound_component_add_track (LrgWoundComponent   *self,
                               const LrgWoundTrack *track,
                               guint32              seed)
{
	g_autofree gfloat *pose = NULL;
	guint              n = 0;
	gint               wound;
	gfloat             in[3];
	gfloat             out[3];
	gfloat             way[3];

	g_return_if_fail (LRG_IS_WOUND_COMPONENT (self) && track != NULL);

	(void) get_rules (self);
	if (!_lrg_wound_settings_wounds (self->rules) || self->world == NULL)
		return;
	(void) meet_person (self);
	(void) get_anatomy (self);
	(void) get_outfit (self);
	pose = make_pose (self, &n);
	to_world (pose, n, track->bone_in, track->entry_normal, TRUE, in);
	to_world (pose, n, track->bone_out, track->exit_normal, TRUE, out);
	to_world (pose, n, track->bone_in, track->direction, TRUE, way);
	self->hit_at = self->clock;
	wound = lrg_bleeding_add_wound (self->bleeding, track);
	if (wound >= 0 && track->outcome != LRG_WOUND_OUTCOME_CLOSED)
	{
		add_mouth (self, track, (guint) wound, FALSE);
		if (track->hole_out > 0.0)
			add_mouth (self, track, (guint) wound, TRUE);
	}
	if (lrg_wound_settings_get_level (self->rules) != LRG_WOUND_LEVEL_NONE && track->outcome != LRG_WOUND_OUTCOME_CLOSED)
	{
		if (track->outcome != LRG_WOUND_OUTCOME_BRUISE)
			make_holes (self, track, FALSE, seed);
		if (track->hole_out > 0.0)
			make_holes (self, track, TRUE, seed ^ 0x5bd1e995u);
	}
	/* only what flies through somebody throws drops and dust */
	if (track->speed_in > 0.0 && lrg_wound_settings_is_on (self->rules, LRG_WOUND_PART_DROPS) && lrg_wound_settings_get_level (self->rules) != LRG_WOUND_LEVEL_NONE)
	{
		if (_lrg_wound_settings_dusty (self->rules) || track->outcome == LRG_WOUND_OUTCOME_STOPPED)
			_lrg_wound_world_add_dust (self->world, track->entry, in, track->outcome == LRG_WOUND_OUTCOME_STOPPED ? 1.0f : 0.8f, seed);
		if (wound >= 0 && lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_DROPS) && _lrg_wound_settings_bleeds (self->rules)
		    && lrg_wound_settings_get_level (self->rules) == LRG_WOUND_LEVEL_FULL)
		{
			g_autoptr(GArray) drops = lrg_blood_make_spatter (self->rules, track, in, out, seed, 60);
			/* what is worn keeps all but the finest */
			const gboolean    covered = is_covered (self, track->region);
			guint             i;

			for (i = 0; i < drops->len; i++)
				if (!covered || i % 3 == 0)
					_lrg_wound_world_add_drop (self->world, &g_array_index (drops, LrgBloodDrop, i));
		}
	}
	give_way (self, track, way);
	g_signal_emit (self, signals[SIGNAL_HIT], 0, track, seed);
}

gboolean
lrg_wound_component_injure (LrgWoundComponent *self,
                            const gchar       *region,
                            gdouble            severity,
                            guint32            seed)
{
	LrgWoundTrack track;

	g_return_val_if_fail (LRG_IS_WOUND_COMPONENT (self) && region != NULL, FALSE);

	(void) get_rules (self);
	if (!_lrg_wound_settings_wounds (self->rules) || self->world == NULL)
		return FALSE;
	(void) meet_person (self);
	if (!lrg_anatomy_injure (get_anatomy (self), region, severity, &track))
		return FALSE;
	lrg_wound_component_add_track (self, &track, seed);
	return TRUE;
}

/* a wave through the soft parts, with the momentum that stayed */
static void
shake_flesh (LrgEntity3D         *entity,
             const LrgWoundTrack *track,
             gdouble              mass,
             const gfloat        *direction)
{
	LrgComponent *flesh = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_FLESH_COMPONENT) : NULL;
	const gdouble stays = MAX (mass * track->speed_in - track->mass_out * track->speed_out, 0.0);
	const gdouble size = sqrt (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	gfloat        push[3];
	guint         k;

	if (flesh == NULL || !(size > 0.0))
		return;
	for (k = 0; k < 3; k++)
		push[k] = (gfloat) (direction[k] / size * stays);
	(void) lrg_flesh_component_hit ((LrgFleshComponent *) flesh, track->entry, push);
}

static guint
strike_within (LrgWoundComponent *self,
               const gfloat      *from,
               const gfloat      *direction,
               gdouble            within,
               LrgLoad           *load)
{
	g_autoptr(GArray)  tracks = NULL;
	g_autofree gfloat *pose = NULL;
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgLivingComponent *living = entity != NULL ? (LrgLivingComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_LIVING_COMPONENT) : NULL;
	guint              n = 0;
	guint              i;
	guint              k;

	if (entity == NULL || self->world == NULL || !_lrg_wound_settings_wounds (get_rules (self)))
		return 0;
	(void) meet_person (self);
	(void) get_anatomy (self);
	pose = make_pose (self, &n);
	if (pose == NULL)
		return 0;
	if (n == 0)
	{
		/* a body without a person: into its own space, which may be larger, and out */
		gfloat  p[3];
		gfloat  d[3];
		gfloat  length = 0.0f;
		gfloat  whole = 0.0f;

		for (k = 0; k < 3; k++)
		{
			const gfloat *axis = pose + 4 * k;
			const gfloat  square = MAX (axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2], 1e-12f);

			p[k] = (axis[0] * (from[0] - pose[12]) + axis[1] * (from[1] - pose[13]) + axis[2] * (from[2] - pose[14])) / square;
			d[k] = (axis[0] * direction[0] + axis[1] * direction[1] + axis[2] * direction[2]) / square;
			length += d[k] * d[k];
			whole += direction[k] * direction[k];
		}
		tracks = _lrg_anatomy_shoot_within (self->anatomy, get_outfit (self), self->rules, NULL, 0, p, d,
		                                    whole > 0.0f ? within * sqrt (length / whole) : within, load);
		for (i = 0; i < tracks->len; i++)
		{
			LrgWoundTrack *track = &g_array_index (tracks, LrgWoundTrack, i);

			to_world (pose, 0, -1, track->entry_rest, FALSE, track->entry);
			to_world (pose, 0, -1, track->exit_rest, FALSE, track->exit);
		}
	}
	else
		tracks = _lrg_anatomy_shoot_within (self->anatomy, get_outfit (self), self->rules, pose, n, from, direction, within, load);
	/* who hears of a hit may let go of them */
	g_object_ref (self);
	for (i = 0; i < tracks->len; i++)
	{
		const LrgWoundTrack *track = &g_array_index (tracks, LrgWoundTrack, i);

		self->seed = self->seed * 1664525u + 1013904223u;
		if (living != NULL)
			(void) lrg_living_component_strike (living, track, load->mass, direction, self->seed);
		shake_flesh (entity, track, load->mass, direction);
		lrg_wound_component_add_track (self, track, self->seed);
		load->speed = track->speed_out;
		if (track->broke && load->mass > 0.0)
		{
			/* a piece of it goes on, without a nose */
			load->length *= track->mass_out / load->mass;
			load->nose = LRG_LOAD_NOSE_FLAT;
		}
		load->mass = track->mass_out;
		if (load->yaw > 0.0)
			load->yaw = MAX (track->yaw_out, 1e-4);
		/* the armour held, and what is behind it did not: 25 mm in clay is a bruise, 44 is what is
		 * just allowed, and from some 60 on it is a serious injury (guesses) */
		if (track->outcome == LRG_WOUND_OUTCOME_STOPPED && track->dent > 0.025 && lrg_wound_settings_get_constant (get_rules (self), "behind-armour") > 0.0)
			(void) lrg_wound_component_injure (self, track->region, CLAMP ((track->dent - 0.025) / 0.035, 0.05, 1.0), self->seed ^ 0x5bd1e995u);
	}
	g_object_unref (self);
	return tracks->len;
}

guint
lrg_wound_component_strike (LrgWoundComponent *self,
                            const gfloat      *from,
                            const gfloat      *direction,
                            LrgLoad           *load)
{
	g_return_val_if_fail (LRG_IS_WOUND_COMPONENT (self) && from != NULL && direction != NULL && load != NULL, 0);
	return strike_within (self, from, direction, G_MAXDOUBLE, load);
}

gboolean
_lrg_wound_is_somebody (LrgEntity3D *entity)
{
	LrgComponent *wounds = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_WOUND_COMPONENT) : NULL;

	return wounds != NULL && lrg_component_get_enabled (wounds)
	       && _lrg_wound_settings_wounds (get_rules (LRG_WOUND_COMPONENT (wounds)));
}

/* Somebody a bullet comes by. */
typedef struct
{
	LrgWoundComponent *who;
	gdouble            along;     /* m */
} Met;

static void
met_clear (gpointer data)
{
	g_object_unref (((Met *) data)->who);
}

gboolean
_lrg_wound_find_near (LrgWorld3D   *world,
                      const gfloat *from,
                      const gfloat *way,
                      gdouble       length,
                      gdouble      *out_along,
                      gdouble      *out_radius)
{
	g_autoptr(GPtrArray) all = NULL;
	gboolean             found = FALSE;
	guint                i;

	if (_lrg_wound_world_peek (world) == NULL)
		return FALSE;
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_WOUND_COMPONENT);
	for (i = 0; i < all->len; i++)
	{
		LrgWoundComponent *self = g_ptr_array_index (all, i);
		g_autofree gfloat *pose = NULL;
		gfloat             middle[3];
		gfloat             radius = 0.0f;
		gdouble            along = 0.0;
		gdouble            far = 0.0;
		guint              n = 0;
		guint              k;

		if (!_lrg_wound_is_somebody (lrg_component_get_entity (LRG_COMPONENT (self))))
			continue;
		(void) get_anatomy (self);
		pose = make_pose (self, &n);
		if (pose == NULL)
			continue;
		_lrg_anatomy_get_ball (self->anatomy, pose, n, middle, &radius);
		for (k = 0; k < 3; k++)
			along += (middle[k] - from[k]) * way[k];
		for (k = 0; k < 3; k++)
			far += pow (middle[k] - from[k] - along * way[k], 2.0);
		if (far > radius * radius || along < -radius || along > length + radius || (found && along >= *out_along))
			continue;
		found = TRUE;
		*out_along = along;
		*out_radius = radius;
	}
	return found;
}

gboolean
_lrg_wound_meet (LrgWorld3D   *world,
                 const gfloat *from,
                 const gfloat *way,
                 gdouble       length,
                 gdouble       reach,
                 LrgLoad      *load)
{
	g_autoptr(GPtrArray)  all = NULL;
	g_autoptr(GArray)     met = g_array_new (FALSE, FALSE, sizeof (Met));
	guint                 i;

	g_array_set_clear_func (met, met_clear);
	/* nobody in this level can be wounded */
	if (_lrg_wound_world_peek (world) == NULL)
		return FALSE;
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_WOUND_COMPONENT);
	/* those the way goes through a ball of, the first one first */
	for (i = 0; i < all->len; i++)
	{
		LrgWoundComponent *self = g_ptr_array_index (all, i);
		g_autofree gfloat *pose = NULL;
		Met                one = { NULL, 0.0 };
		gfloat             middle[3];
		gfloat             radius = 0.0f;
		gdouble            far = 0.0;
		guint              n = 0;
		guint              k;

		if (!_lrg_wound_is_somebody (lrg_component_get_entity (LRG_COMPONENT (self))))
			continue;
		(void) get_anatomy (self);
		pose = make_pose (self, &n);
		if (pose == NULL)
			continue;
		_lrg_anatomy_get_ball (self->anatomy, pose, n, middle, &radius);
		for (k = 0; k < 3; k++)
			one.along += (middle[k] - from[k]) * way[k];
		for (k = 0; k < 3; k++)
			far += pow (middle[k] - from[k] - one.along * way[k], 2.0);
		if (far > radius * radius || one.along < -radius || one.along > length + radius)
			continue;
		one.who = g_object_ref (self);
		for (k = 0; k < met->len && g_array_index (met, Met, k).along < one.along; k++)
			;
		g_array_insert_val (met, k, one);
	}
	for (i = 0; i < met->len; i++)
	{
		const Met    *one = &g_array_index (met, Met, i);
		const gdouble left = reach > 0.0 ? exp (-MAX (one->along, 0.0) / reach) : 1.0;

		load->speed *= left;
		if (strike_within (one->who, from, way, length, load) > 0 && !(load->speed > 1.0 && load->mass > 0.0))
			return TRUE;
		load->speed /= left;
	}
	return FALSE;
}

/* ==========================================================================
 * Component
 * ========================================================================== */

/* The person looks as they were made: nothing of ours is seen on them any more. */
static void
hide_looks (LrgWoundComponent *self)
{
	gboolean same;
	guint    i;

	if (self->garments->len == 0 && self->skins->len == 0)
		return;
	/* one who became somebody else meanwhile wears nothing of ours */
	same = get_person (self) != NULL && get_look (self) != NULL && get_look (self) == self->look;
	for (i = 0; i < self->garments->len; i++)
	{
		Garment *garment = &g_array_index (self->garments, Garment, i);

		if (garment->put && same)
			_lrg_person_component_set_part_material (self->person, (guint) garment->part, NULL);
		garment->put = FALSE;
	}
	for (i = 0; i < self->skins->len; i++)
	{
		Skin *skin = g_ptr_array_index (self->skins, i);

		if (skin->put && same)
			_lrg_person_component_set_part_material (self->person, skin->part, NULL);
		skin->put = FALSE;
	}
}

/* Whether anything of ours may be seen on the body: holes at least. */
static gboolean
shows_body (LrgWoundComponent *self)
{
	return _lrg_wound_settings_wounds (self->rules) && lrg_wound_settings_get_level (self->rules) != LRG_WOUND_LEVEL_NONE;
}

static void
clear_clothes (LrgWoundComponent *self)
{
	guint i;

	wait_for_cloth (self);
	hide_looks (self);
	for (i = 0; i < self->garments->len; i++)
		g_clear_pointer (&g_array_index (self->garments, Garment, i).cloth, _lrg_wound_cloth_free);
	g_array_set_size (self->garments, 0);
}

static void
clear_all (LrgWoundComponent *self)
{
	clear_clothes (self);
	g_ptr_array_set_size (self->skins, 0);
	self->looked_for_skin = FALSE;
	g_array_set_size (self->mouths, 0);
	g_array_set_size (self->waiting, 0);
	self->hands[0].wound = self->hands[1].wound = -1;
}

static void
lrg_wound_component_world_entered (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	LrgWoundComponent *self = LRG_WOUND_COMPONENT (component);

	self->home = world;
	/* what was found out without a world, or in another, is no longer so */
	memset (self->serials, 0xff, sizeof self->serials);
	if (world != NULL)
		self->world = _lrg_wound_world_join (world, self);
}

static void
lrg_wound_component_world_exited (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	LrgWoundComponent *self = LRG_WOUND_COMPONENT (component);

	hide_looks (self);
	if (self->world != NULL)
		_lrg_wound_world_leave (self->world, self);
	self->world = NULL;
	self->home = NULL;
	memset (self->serials, 0xff, sizeof self->serials);
}

typedef struct
{
	guint    part;
	gboolean worn;
} WarmPart;

/* The shapes of what a bullet may hit, before one does. */
typedef struct
{
	LrgPerson  *person;
	LrgAnatomy *anatomy;
	GArray     *parts;       /* WarmPart */
	gboolean    pictures;
} Warmth;

static void
run_warmth (gpointer data,
            gpointer user_data)
{
	Warmth *warmth = data;
	guint   i;

	for (i = 0; i < warmth->parts->len; i++)
	{
		const WarmPart *part = &g_array_index (warmth->parts, WarmPart, i);

		_lrg_wound_cloth_prewarm (warmth->person, part->part, part->worn ? warmth->anatomy : NULL, warmth->pictures);
	}
	g_object_unref (warmth->person);
	g_object_unref (warmth->anatomy);
	g_array_unref (warmth->parts);
	g_free (warmth);
}

/* Once for each person, on a thread: all who look the same share it. */
static void
prewarm (LrgWoundComponent *self)
{
	static gsize        once = 0;
	static GThreadPool *pool = NULL;
	LrgPerson          *person = get_look (self);
	Warmth             *warmth;
	guint               i;

	if (self->warm || person == NULL || !lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_SOAKING))
		return;
	self->warm = TRUE;
	if (g_once_init_enter (&once))
	{
		pool = g_thread_pool_new (run_warmth, NULL, 1, TRUE, NULL);
		g_once_init_leave (&once, 1);
	}
	warmth = g_new0 (Warmth, 1);
	warmth->person = g_object_ref (person);
	warmth->anatomy = g_object_ref (get_anatomy (self));
	warmth->parts = g_array_new (FALSE, FALSE, sizeof (WarmPart));
	warmth->pictures = IsWindowReady ();
	for (i = 0; i < lrg_person_get_n_parts (person); i++)
	{
		LrgMaterial *material = lrg_person_get_part_material (person, i);
		WarmPart     part = { i, FALSE };
		guint        k;

		for (k = 0; k < lrg_outfit_get_n (get_outfit (self)); k++)
			part.worn |= find_part (person, lrg_outfit_get_part (self->outfit, k)) == (gint) i;
		if (part.worn || (material != NULL && g_strcmp0 (lrg_material_get_name (material), "skin") == 0))
			g_array_append_val (warmth->parts, part);
	}
	if (g_thread_pool_get_num_threads (pool) > 0)
		(void) g_thread_pool_push (pool, warmth, NULL);
	else
		run_warmth (warmth, NULL);
}

/* The drops of a save, onto the skin they ran on. */
static void
put_back (LrgWoundComponent *self,
          const gfloat      *pose,
          guint              n)
{
	const gfloat *m = lrg_entity3d_peek_world_matrix (lrg_component_get_entity (LRG_COMPONENT (self)));
	guint         i;
	guint         r;

	for (i = 0; i < self->waiting->len; i++)
	{
		const Waiting *drop = &g_array_index (self->waiting, Waiting, i);
		Skin          *skin = drop->skin < self->skins->len ? g_ptr_array_index (self->skins, drop->skin) : NULL;
		const gboolean fresh = skin != NULL && skin->drops == NULL;
		gfloat         at[3];
		gfloat         way[3];

		if (skin == NULL || !start_drops (self, skin))
		{
			self->unseen += drop->volume * DENSITY;
			continue;
		}
		if (fresh)
		{
			pose_drops (self, skin);
			lrg_surface_drops_jump (skin->drops);
			lrg_surface_drops_advance (skin->drops, 1e-4);
		}
		for (r = 0; r < 3; r++)
		{
			at[r] = m[r] * drop->at[0] + m[4 + r] * drop->at[1] + m[8 + r] * drop->at[2] + m[12 + r];
			way[r] = m[r] * drop->way[0] + m[4 + r] * drop->way[1] + m[8 + r] * drop->way[2];
		}
		if (!lrg_surface_drops_add (skin->drops, at, 0.15f, drop->volume, way, 0.0f))
			self->unseen += drop->volume * DENSITY;
	}
	g_array_set_size (self->waiting, 0);
}

static void
lrg_wound_component_late_update (LrgComponent *component,
                                 gfloat        delta)
{
	LrgWoundComponent *self = LRG_WOUND_COMPONENT (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	g_autofree gfloat *pose = NULL;
	gdouble            dt;
	guint              n = 0;

	if (entity == NULL || self->world == NULL || !(delta > 0.0f) || !isfinite (delta))
		return;
	(void) get_rules (self);
	if (!shows_body (self))
		hide_looks (self);
	if (!_lrg_wound_settings_wounds (self->rules))
		return;
	(void) meet_person (self);
	prewarm (self);
	dt = delta * _lrg_wound_settings_speed (self->rules);
	self->clock += dt;
	self->real_clock += delta;
	/* others are drawn, and this one has not been for a while */
	if (_lrg_wound_world_is_drawn (self->world) && self->real_clock - self->seen_at > 1.0)
		self->coarse = 0.0;
	{
		const gboolean leads = _lrg_wound_world_is_led_by (self->world, self, FALSE);

		if (self->mouths->len > 0 || leads)
			_lrg_wound_world_set_settings (self->world, self->rules, self);
		if (leads)
			_lrg_wound_world_advance (self->world, dt, delta);
		/* who was told of a drop that landed may have taken them out of the level, or
		 * given them another body */
		if (self->world == NULL || lrg_component_get_entity (component) != entity)
			return;
		(void) meet_person (self);
	}
	if (self->mouths->len == 0 && lrg_bleeding_get_n_wounds (self->bleeding) == 0)
	{
		if (lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_SMEARS) && get_look (self) != NULL && _lrg_wound_world_get_n_floors (self->world) > 0)
		{
			pose = make_pose (self, &n);
			smear_on (self, delta, pose, n);
		}
		return;
	}
	(void) get_anatomy (self);
	(void) get_outfit (self);
	pose = make_pose (self, &n);
	/* a person whose body is still being made */
	if (pose == NULL)
		return;
	put_back (self, pose, n);
	{
		/* a long step in parts: what comes out has to be able to spread */
		const guint parts = (guint) CLAMP (ceil (dt / 1.0), 1.0, 30.0);
		guint       i;

		for (i = 0; i < parts; i++)
		{
			if (!bleed_on (self, entity, dt / parts, pose, n))
				return;
			soak_on (self, dt / parts, pose, n);
			if (i + 1 < parts)
				wait_for_cloth (self);
			after_cloth (self, dt / parts, pose, n);
		}
	}
	smear_on (self, delta, pose, n);
	use_hands (self, delta, pose, n);
	sink_down (self, delta);
}

static void
draw_drops (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	Skin               *skin = item->user_data;
	LrgWorld3DRenderer *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet        *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;

	if (category != LRG_RENDER_CATEGORY_TRANSPARENT || lights == NULL)
		return;
	if (lrg_world3d_renderer_is_depth_pass (renderer))
		_lrg_surface_drops_renderer_draw_depth (skin->renderer, skin->drops, lights);
	else
		(void) lrg_surface_drops_renderer_draw (skin->renderer, skin->drops, lights);
}

static void
lrg_wound_component_collect_render (LrgComponent  *component,
                                    LrgRenderList *list)
{
	LrgWoundComponent *self = LRG_WOUND_COMPONENT (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	const gfloat      *entity_at = entity != NULL ? lrg_entity3d_peek_world_matrix (entity) + 12 : NULL;
	gboolean           soaks;
	guint              i;
	guint              k;

	if (self->world == NULL || entity == NULL)
		return;
	/* also when time stands still: what is switched off is gone with the next picture */
	(void) get_rules (self);
	if (!shows_body (self))
	{
		hide_looks (self);
		return;
	}
	soaks = lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_SOAKING);
	(void) meet_person (self);
	if (_lrg_wound_world_is_led_by (self->world, self, TRUE))
		_lrg_wound_world_collect (self->world, component, list);
	if (lrg_wound_settings_is_shown (self->rules, LRG_WOUND_PART_DROPS) && _lrg_wound_world_is_weightless (self->world) && self->anatomy != NULL && self->mouths->len > 0)
	{
		guint              n = 0;
		g_autofree gfloat *pose = NULL;

		pose = make_pose (self, &n);
		for (i = 0; pose != NULL && i < self->mouths->len; i++)
		{
			const Mouth *mouth = &g_array_index (self->mouths, Mouth, i);
			gfloat       at[3];
			gfloat       out[3];

			to_world (pose, n, mouth->gather.bone, mouth->gather.at, FALSE, at);
			to_world (pose, n, mouth->gather.bone, mouth->normal, TRUE, out);
			_lrg_wound_world_collect_dome (self->world, at, out, mouth->gather.mass, component, list);
		}
	}
	if (self->person == NULL || get_look (self) == NULL)
		return;
	{
		/* how near it is and whether it is in the picture at all, for how finely it is
		 * worked out and painted */
		LrgRenderItem item;
		gfloat        eye[3];
		gdouble       far = 0.0;

		lrg_render_item_init (&item);
		for (k = 0; k < 3; k++)
		{
			(&item.bounds.min.x)[k] = entity_at[k] - (k == 1 ? 0.5f : 1.2f);
			(&item.bounds.max.x)[k] = entity_at[k] + (k == 1 ? 2.2f : 1.2f);
		}
		_lrg_wound_world_was_drawn (self->world);
		if (lrg_render_list_accepts (list, &item))
		{
			lrg_render_list_get_eye (list, eye);
			for (k = 0; k < 3; k++)
				far += pow ((gdouble) eye[k] - entity_at[k], 2.0);
			self->coarse = CLAMP (2.0 - sqrt (far) / 12.0, 0.0, 1.0);
			self->seen_at = self->real_clock;
		}
	}
	if (self->window != _lrg_gpu_window_context ())
		wait_for_cloth (self);
	self->window = _lrg_gpu_window_context ();
	/* what is painted is there already, before its drops are asked for */
	if (cloth_rests (self))
		for (i = 0; self->job != NULL && i < self->job->work->len; i++)
			_lrg_wound_cloth_hand_out (g_array_index (self->job->work, ClothWork, i).cloth);
	for (i = 0; i < self->garments->len + self->skins->len; i++)
	{
		Garment     *garment = i < self->garments->len ? &g_array_index (self->garments, Garment, i) : NULL;
		Skin        *skin = garment == NULL ? g_ptr_array_index (self->skins, i - self->garments->len) : NULL;
		WoundCloth  *cloth = garment != NULL ? garment->cloth : skin->stain;
		LrgMaterial *material;

		if (cloth == NULL || (garment != NULL && garment->part < 0))
			continue;
		if (_lrg_wound_cloth_has_news (cloth) && (!_lrg_wound_cloth_is_new (cloth) || _lrg_wound_world_may_make (self->world)))
		{
			/* its picture went with a window: drawing throws away what a thread paints on */
			if (_lrg_wound_cloth_is_lost (cloth))
				wait_for_cloth (self);
			material = _lrg_wound_cloth_draw (cloth);
		}
		else
			material = _lrg_wound_cloth_get_material (cloth);
		if (material != NULL)
		{
			_lrg_person_component_set_part_material (self->person, garment != NULL ? (guint) garment->part : skin->part, material);
			*(garment != NULL ? &garment->put : &skin->put) = TRUE;
		}
		else if (garment != NULL ? garment->put : skin->put)
		{
			/* what they wear is of a window that is gone */
			_lrg_person_component_set_part_material (self->person, garment != NULL ? (guint) garment->part : skin->part, NULL);
			*(garment != NULL ? &garment->put : &skin->put) = FALSE;
		}
	}
	for (i = 0; soaks && i < self->skins->len; i++)
	{
		Skin         *skin = g_ptr_array_index (self->skins, i);
		LrgRenderItem item;
		gfloat        lo[3];
		gfloat        hi[3];

		if (skin->drops == NULL || !_lrg_surface_drops_get_bounds (skin->drops, lo, hi))
			continue;
		lrg_render_item_init (&item);
		item.component = component;
		item.entity = entity;
		memcpy (&item.bounds.min.x, lo, sizeof lo);
		memcpy (&item.bounds.max.x, hi, sizeof hi);
		item.kind = LRG_RENDER_ITEM_CUSTOM;
		item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED | LRG_RENDER_ITEM_FLAG_DRAWS_DEPTH);
		item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x204u;
		if (!lrg_render_list_accepts (list, &item))
			continue;
		item.draw_func = draw_drops;
		item.user_data = skin;
		lrg_render_list_add (list, &item);
	}
}

static void
lrg_wound_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgWoundComponent *self = LRG_WOUND_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_ANATOMY:
		g_value_set_string (value, self->anatomy_path);
		break;
	case PROP_OUTFIT:
		g_value_set_string (value, self->outfit_path);
		break;
	case PROP_FLINCH:
		g_value_set_float (value, self->flinch);
		break;
	case PROP_MASS:
		g_value_set_float (value, self->body_mass);
		break;
	case PROP_FALLS:
		g_value_set_boolean (value, self->falls);
		break;
	default:
		g_object_get_property (G_OBJECT (self->own), pspec->name, value);
		break;
	}
}

static void
lrg_wound_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgWoundComponent *self = LRG_WOUND_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_ANATOMY:
		/* what drips from a hem is given to a bone of it */
		wait_for_cloth (self);
		g_free (self->anatomy_path);
		self->anatomy_path = g_value_dup_string (value);
		g_clear_object (&self->anatomy);
		break;
	case PROP_OUTFIT:
		g_free (self->outfit_path);
		self->outfit_path = g_value_dup_string (value);
		clear_clothes (self);
		g_clear_object (&self->outfit);
		break;
	case PROP_FLINCH:
		self->flinch = g_value_get_float (value);
		break;
	case PROP_MASS:
		self->body_mass = g_value_get_float (value);
		break;
	case PROP_FALLS:
		self->falls = g_value_get_boolean (value);
		/* the person beside us has what we left them */
		if (self->strength < 1.0f && get_person (self) != NULL)
			g_object_set (self->person, "strength", 1.0f, NULL);
		self->strength = 1.0f;
		break;
	default:
		g_object_set_property (G_OBJECT (self->own), pspec->name, value);
		break;
	}
}

static void
lrg_wound_component_finalize (GObject *object)
{
	LrgWoundComponent *self = LRG_WOUND_COMPONENT (object);
	guint              i;

	wait_for_cloth (self);
	for (i = 0; i < self->garments->len; i++)
		_lrg_wound_cloth_free (g_array_index (self->garments, Garment, i).cloth);
	g_array_unref (self->garments);
	g_ptr_array_unref (self->skins);
	g_array_unref (self->mouths);
	g_array_unref (self->waiting);
	g_clear_object (&self->own);
	g_clear_object (&self->rules);
	g_clear_object (&self->anatomy);
	g_clear_object (&self->outfit);
	g_clear_object (&self->look);
	g_clear_object (&self->bleeding);
	g_free (self->anatomy_path);
	g_free (self->outfit_path);
	G_OBJECT_CLASS (lrg_wound_component_parent_class)->finalize (object);
}

static void
lrg_wound_component_class_init (LrgWoundComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_wound_component_finalize;
	object_class->get_property = lrg_wound_component_get_property;
	object_class->set_property = lrg_wound_component_set_property;
	component_class->world_entered = lrg_wound_component_world_entered;
	component_class->world_exited = lrg_wound_component_world_exited;
	component_class->late_update = lrg_wound_component_late_update;
	component_class->collect_render = lrg_wound_component_collect_render;
	_lrg_wound_settings_install (object_class, 1);
	_lrg_wound_settings_register ();

	/**
	 * LrgWoundComponent:anatomy-path:
	 *
	 * An `.anatomy.yaml`; without one the engine's own grown up person.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_ANATOMY, g_param_spec_string ("anatomy-path", NULL, "What the body is like inside", NULL, rw));
	/**
	 * LrgWoundComponent:outfit-path:
	 *
	 * An `.outfit.yaml`: what is worn, from the skin outwards.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_OUTFIT, g_param_spec_string ("outfit-path", NULL, "What is worn", NULL, rw));
	/**
	 * LrgWoundComponent:flinch:
	 *
	 * How much the body gives way at a hit: an animation, not physics; 0 for a game that
	 * has its own.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_FLINCH, g_param_spec_float ("flinch", NULL, "How much the body gives way at a hit", 0.0f, 10.0f, 1.0f, rw));
	/**
	 * LrgWoundComponent:body-mass:
	 *
	 * Kilograms; 7 % of them are blood.  0: as the anatomy has it, for somebody larger or
	 * smaller by the cube of their size.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_MASS, g_param_spec_float ("body-mass", NULL, "Kilograms; 0: as the anatomy has it", 0.0f, 1e5f, 0.0f, rw));
	/**
	 * LrgWoundComponent:falls:
	 *
	 * Whether somebody who has lost much blood sinks down: by lrg_bleeding_get_strength(),
	 * with #LrgPersonComponent:strength of the person beside it.  Setting it begins with all
	 * of the strength.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_FALLS, g_param_spec_boolean ("falls", NULL, "Who has lost much blood sinks down", FALSE, rw));
	/**
	 * LrgWoundComponent::hit:
	 * @self: an #LrgWoundComponent
	 * @track: the way of the bullet
	 * @seed: for lrg_wound_component_add_track() of the other players
	 *
	 * Somebody was hit, also when what is worn stopped it.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_HIT] = g_signal_new ("hit", LRG_TYPE_WOUND_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2,
	                                    LRG_TYPE_WOUND_TRACK | G_SIGNAL_TYPE_STATIC_SCOPE, G_TYPE_UINT);
}

static void
lrg_wound_component_init (LrgWoundComponent *self)
{
	guint i;

	self->own = lrg_wound_settings_new ();
	self->bleeding = lrg_bleeding_new (75.0);
	self->garments = g_array_new (FALSE, TRUE, sizeof (Garment));
	self->skins = g_ptr_array_new_with_free_func (skin_free);
	self->mouths = g_array_new (FALSE, TRUE, sizeof (Mouth));
	self->flinch = 1.0f;
	self->strength = 1.0f;
	self->coarse = 1.0;
	self->seen_at = -1.0;
	self->waiting = g_array_new (FALSE, FALSE, sizeof (Waiting));
	self->hands[0].wound = self->hands[1].wound = -1;
	self->seed = 20261225u;
	for (i = 0; i < 2; i++)
		self->soles[i].bone = -2;
	for (i = 0; i < N_BODY; i++)
		self->body[i].bone = -2;
}

LrgWoundComponent *
lrg_wound_component_new (void)
{
	return g_object_new (LRG_TYPE_WOUND_COMPONENT, NULL);
}

void
lrg_wound_component_wet (LrgWoundComponent *self,
                         guint              garment,
                         gdouble            share)
{
	WoundCloth *cloth;

	g_return_if_fail (LRG_IS_WOUND_COMPONENT (self));

	(void) get_rules (self);
	(void) meet_person (self);
	if (!isfinite (share) || !_lrg_wound_settings_wounds (self->rules) || garment >= lrg_outfit_get_n (get_outfit (self)))
		return;
	wait_for_cloth (self);
	cloth = get_cloth (self, garment);
	if (cloth != NULL)
		_lrg_wound_cloth_wet (cloth, CLAMP (share, 0.0, 1.0) * _lrg_wound_cloth_get_hold (cloth) - _lrg_wound_cloth_get_damp (cloth));
}

LrgBleeding *
lrg_wound_component_get_bleeding (LrgWoundComponent *self)
{
	g_return_val_if_fail (LRG_IS_WOUND_COMPONENT (self), NULL);
	return self->bleeding;
}

LrgAnatomy *
lrg_wound_component_get_anatomy (LrgWoundComponent *self)
{
	g_return_val_if_fail (LRG_IS_WOUND_COMPONENT (self), NULL);
	return get_anatomy (self);
}

LrgOutfit *
lrg_wound_component_get_outfit (LrgWoundComponent *self)
{
	g_return_val_if_fail (LRG_IS_WOUND_COMPONENT (self), NULL);
	return get_outfit (self);
}

void
lrg_wound_component_set_outfit (LrgWoundComponent *self,
                                LrgOutfit         *outfit)
{
	g_return_if_fail (LRG_IS_WOUND_COMPONENT (self));

	if (outfit != NULL && outfit == self->outfit)
		return;
	clear_clothes (self);
	g_set_object (&self->outfit, outfit);
	if (outfit != NULL)
		g_array_set_size (self->garments, lrg_outfit_get_n (outfit));
}

LrgWoundSettings *
lrg_wound_component_get_settings (LrgWoundComponent *self)
{
	g_return_val_if_fail (LRG_IS_WOUND_COMPONENT (self), NULL);
	return self->own;
}

void
lrg_wound_component_get_ledger (LrgWoundComponent *self,
                                LrgWoundLedger    *ledger)
{
	gdouble amount;
	guint   i;

	g_return_if_fail (LRG_IS_WOUND_COMPONENT (self) && ledger != NULL);
	wait_for_cloth (self);

	memset (ledger, 0, sizeof *ledger);
	amount = _lrg_wound_settings_amount (get_rules (self));
	for (i = 0; i < lrg_bleeding_get_n_wounds (self->bleeding); i++)
	{
		LrgBleedingFlow flow;

		(void) lrg_bleeding_get_flow (self->bleeding, i, &flow);
		ledger->lost += flow.lost * DENSITY;
		ledger->inside += flow.kept * DENSITY;
	}
	ledger->lost *= amount;
	ledger->inside *= amount;
	for (i = 0; i < self->garments->len; i++)
	{
		const Garment   *garment = &g_array_index (self->garments, Garment, i);
		WoundClothTotals t;

		ledger->clothes += garment->hem.mass;
		if (garment->cloth == NULL)
			continue;
		_lrg_wound_cloth_get_totals (garment->cloth, &t);
		ledger->clothes += t.wet + t.solid;
		ledger->dried += t.dried;
	}
	for (i = 0; i < self->skins->len; i++)
	{
		const Skin      *skin = g_ptr_array_index (self->skins, i);
		WoundClothTotals t;

		_lrg_wound_cloth_get_totals (skin->stain, &t);
		ledger->skin += t.wet + t.solid;
		ledger->dried += t.dried;
		if (skin->drops != NULL)
		{
			LrgSurfaceDropsTotals d;

			lrg_surface_drops_get_totals (skin->drops, &d);
			ledger->skin += (d.drops + d.film) * DENSITY;
			ledger->air += d.falling * DENSITY;
			ledger->dried += d.dried * DENSITY;
		}
	}
	for (i = 0; i < self->mouths->len; i++)
		ledger->skin += g_array_index (self->mouths, Mouth, i).gather.mass;
	for (i = 0; i < 2; i++)
		ledger->skin += self->hands[i].on_it;
	for (i = 0; i < self->waiting->len; i++)
		ledger->skin += g_array_index (self->waiting, Waiting, i).volume * DENSITY;
	if (self->world != NULL)
	{
		gdouble air;
		gdouble floor;
		gdouble dried;
		gdouble gone;

		_lrg_wound_world_get_sums (self->world, &air, &floor, &dried, &gone);
		ledger->air += air;
		ledger->floor = floor;
		ledger->dried += dried;
		ledger->unseen = gone;
	}
	ledger->unseen += self->unseen;
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

/* The running drops of a skin; what is a film or falls off it goes along with them. */
static void
save_drops (LrgWoundComponent *self,
            const Skin        *skin,
            GVariantBuilder   *out)
{
	LrgEntity3D          *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gfloat         *m;
	LrgSurfaceDropsTotals t;
	const LrgSurfaceDrop *drops;
	gdouble               by;
	guint                 n = 0;
	guint                 i;
	guint                 k;

	/* they are written from where the body stands: one that was taken away stands nowhere */
	if (skin->drops == NULL || entity == NULL)
		return;
	m = lrg_entity3d_peek_world_matrix (entity);
	lrg_surface_drops_get_totals (skin->drops, &t);
	drops = lrg_surface_drops_get_drops (skin->drops, &n);
	by = t.drops > 0.0 ? (t.drops + t.film + t.falling) / t.drops : 0.0;
	for (i = 0; i < n; i++)
	{
		gdouble at[3];
		gdouble way[3];

		for (k = 0; k < 3; k++)
		{
			const gfloat *axis = m + 4 * k;
			const gfloat  square = MAX (axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2], 1e-12f);

			at[k] = (axis[0] * (drops[i].position[0] - m[12]) + axis[1] * (drops[i].position[1] - m[13]) + axis[2] * (drops[i].position[2] - m[14])) / square;
			way[k] = (axis[0] * drops[i].velocity[0] + axis[1] * drops[i].velocity[1] + axis[2] * drops[i].velocity[2]) / square;
		}
		g_variant_builder_add (out, SAVE_DROP, at[0], at[1], at[2], way[0], way[1], way[2], drops[i].volume * by);
	}
}

GBytes *
lrg_wound_component_save (LrgWoundComponent *self)
{
	g_autoptr(GBytes)   blood = NULL;
	g_autoptr(GVariant) all = NULL;
	GVariantBuilder     carried;
	GVariantBuilder     mouths;
	GVariantBuilder     hems;
	GVariantBuilder     clothes;
	GVariantBuilder     skins;
	gconstpointer       data;
	gsize               n = 0;
	guint               i;

	g_return_val_if_fail (LRG_IS_WOUND_COMPONENT (self), NULL);
	wait_for_cloth (self);

	blood = lrg_bleeding_save (self->bleeding);
	data = g_bytes_get_data (blood, &n);
	g_variant_builder_init (&carried, G_VARIANT_TYPE ("ad"));
	for (i = 0; i < 2; i++)
		g_variant_builder_add (&carried, "d", self->soles[i].carried);
	for (i = 0; i < N_BODY; i++)
		g_variant_builder_add (&carried, "d", self->body[i].carried);
	for (i = 0; i < 2; i++)
		g_variant_builder_add (&carried, "d", self->hands[i].on_it);
	g_variant_builder_init (&mouths, G_VARIANT_TYPE ("a(dd(ddd)u)"));
	for (i = 0; i < self->mouths->len; i++)
	{
		const Mouth *m = &g_array_index (self->mouths, Mouth, i);

		g_variant_builder_add (&mouths, "(dd(ddd)u)", m->gather.mass, m->came, (gdouble) m->gather.at[0], (gdouble) m->gather.at[1], (gdouble) m->gather.at[2],
		                       m->turn);
	}
	g_variant_builder_init (&hems, G_VARIANT_TYPE ("a(ud(ddd)i)"));
	g_variant_builder_init (&clothes, G_VARIANT_TYPE ("a(u" SAVE_CLOTH ")"));
	for (i = 0; i < self->garments->len; i++)
	{
		const Garment *g = &g_array_index (self->garments, Garment, i);

		if (g->cloth == NULL)
			continue;
		g_variant_builder_add (&clothes, "(u@" SAVE_CLOTH ")", i, _lrg_wound_cloth_save (g->cloth));
		g_variant_builder_add (&hems, "(ud(ddd)i)", i, g->hem.mass, (gdouble) g->hem.at[0], (gdouble) g->hem.at[1], (gdouble) g->hem.at[2], g->hem.bone);
	}
	g_variant_builder_init (&skins, G_VARIANT_TYPE ("a(udd" SAVE_CLOTH "a" SAVE_DROP ")"));
	for (i = 0; i < self->skins->len; i++)
	{
		const Skin     *skin = g_ptr_array_index (self->skins, i);
		GVariantBuilder drops;

		g_variant_builder_init (&drops, G_VARIANT_TYPE ("a" SAVE_DROP));
		save_drops (self, skin, &drops);
		g_variant_builder_add (&skins, "(udd@" SAVE_CLOTH "a" SAVE_DROP ")", i, skin->given, skin->idle, _lrg_wound_cloth_save (skin->stain), &drops);
	}
	all = g_variant_ref_sink (g_variant_new ("(y@ayddduada(dd(ddd)u)a(ud(ddd)i)a(u" SAVE_CLOTH ")a(udd" SAVE_CLOTH "a" SAVE_DROP "))", (guchar) 1,
	                                         g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, data, n, 1), self->clock, self->hit_at, self->unseen,
	                                         self->seed, &carried, &mouths, &hems, &clothes, &skins));
	return g_variant_get_data_as_bytes (all);
}

/* Numbers of a save: whether each is one that can be. */
static gboolean
all_sane (const gdouble *v,
          guint          n,
          gdouble        most)
{
	guint i;

	for (i = 0; i < n; i++)
		if (!isfinite (v[i]) || fabs (v[i]) > most)
			return FALSE;
	return TRUE;
}

gboolean
lrg_wound_component_load (LrgWoundComponent  *self,
                          GBytes             *bytes,
                          GError            **error)
{
	g_autoptr(GVariant)     all = NULL;
	g_autoptr(GVariant)     blood = NULL;
	g_autoptr(GVariantIter) carried = NULL;
	g_autoptr(GVariantIter) mouths = NULL;
	g_autoptr(GVariantIter) hems = NULL;
	g_autoptr(GVariantIter) clothes = NULL;
	g_autoptr(GVariantIter) skins = NULL;
	g_autoptr(GBytes)       inner = NULL;
	GVariant               *one;
	GVariantIter           *drops;
	gdouble                 v[7];
	gdouble                 clock = 0.0;
	gdouble                 hit_at = 0.0;
	gdouble                 unseen = 0.0;
	guint32                 seed = 0;
	guint32                 turn = 0;
	gint                    bone = -1;
	guchar                  version = 0;
	guint                   i;
	guint                   k;
	gboolean                good;

	g_return_val_if_fail (LRG_IS_WOUND_COMPONENT (self) && bytes != NULL, FALSE);

	all = g_variant_ref_sink (g_variant_new_from_bytes (G_VARIANT_TYPE (SAVE_FORMAT), bytes, FALSE));
	good = g_variant_is_normal_form (all);
	if (good)
	{
		g_variant_get (all, "(y@ayddduada(dd(ddd)u)a(ud(ddd)i)a(u" SAVE_CLOTH ")a(udd" SAVE_CLOTH "a" SAVE_DROP "))", &version, &blood, &clock, &hit_at, &unseen, &seed,
		               &carried, &mouths, &hems, &clothes, &skins);
		inner = g_variant_get_data_as_bytes (blood);
	}
	if (!good || version != 1 || !isfinite (clock) || !isfinite (hit_at) || !isfinite (unseen) || unseen < 0.0)
	{
		g_set_error_literal (error, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE, "these are no wounds");
		return FALSE;
	}
	if (!lrg_bleeding_load (self->bleeding, inner, error))
		return FALSE;
	(void) get_rules (self);
	(void) meet_person (self);
	clear_all (self);
	(void) get_anatomy (self);
	g_array_set_size (self->garments, 0);
	g_array_set_size (self->garments, lrg_outfit_get_n (get_outfit (self)));
	self->clock = clock;
	self->hit_at = hit_at;
	self->unseen = unseen;
	self->seed = seed;
	for (i = 0; g_variant_iter_next (carried, "d", &v[0]); i++)
	{
		v[0] = isfinite (v[0]) ? CLAMP (v[0], 0.0, 10.0) : 0.0;
		if (i < 2)
			self->soles[i].carried = v[0];
		else if (i < 2 + N_BODY)
			self->body[i - 2].carried = v[0];
		else if (i < 4 + N_BODY)
			self->hands[i - 2 - N_BODY].on_it = v[0];
	}
	for (i = 0; i < lrg_bleeding_get_n_wounds (self->bleeding); i++)
	{
		const LrgWoundTrack *track = lrg_bleeding_get_track (self->bleeding, i);

		add_mouth (self, track, i, FALSE);
		if (track->hole_out > 0.0)
			add_mouth (self, track, i, TRUE);
	}
	for (i = 0; g_variant_iter_next (mouths, "(dd(ddd)u)", &v[0], &v[1], &v[2], &v[3], &v[4], &turn); i++)
	{
		Mouth *m = i < self->mouths->len ? &g_array_index (self->mouths, Mouth, i) : NULL;

		if (m == NULL || !all_sane (v, 5, 1e4) || v[0] < 0.0 || v[1] < 0.0)
			continue;
		m->gather.mass = v[0];
		m->came = v[1];
		for (k = 0; k < 3; k++)
			m->gather.at[k] = (gfloat) v[2 + k];
		m->turn = turn;
	}
	while (g_variant_iter_next (clothes, "(u@" SAVE_CLOTH ")", &i, &one))
	{
		WoundCloth *cloth = i < self->garments->len ? get_cloth (self, i) : NULL;

		/* clothes that are no longer worn are gone */
		if (cloth != NULL && !_lrg_wound_cloth_load (cloth, one))
			g_warning ("wound3d: the stains of %s could not be read", lrg_outfit_get_name (self->outfit, i));
		g_variant_unref (one);
	}
	while (g_variant_iter_next (hems, "(ud(ddd)i)", &i, &v[0], &v[1], &v[2], &v[3], &bone))
	{
		Garment *g = i < self->garments->len ? &g_array_index (self->garments, Garment, i) : NULL;

		if (g == NULL || g->cloth == NULL || !all_sane (v, 4, 1e4) || v[0] < 0.0)
			continue;
		g->hem.mass = v[0];
		for (k = 0; k < 3; k++)
			g->hem.at[k] = (gfloat) v[1 + k];
		g->hem.bone = bone;
	}
	find_skins (self);
	while (g_variant_iter_next (skins, "(udd@" SAVE_CLOTH "a" SAVE_DROP ")", &i, &v[0], &v[1], &one, &drops))
	{
		Skin   *skin = i < self->skins->len ? g_ptr_array_index (self->skins, i) : NULL;
		Waiting drop;

		if (skin != NULL && all_sane (v, 2, 1e9))
		{
			(void) _lrg_wound_cloth_load (skin->stain, one);
			skin->given = MAX (v[0], 0.0);
			skin->idle = MAX (v[1], 0.0);
		}
		while (g_variant_iter_next (drops, SAVE_DROP, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]))
			if (all_sane (v, 7, 1e4) && v[6] > 0.0 && v[6] < 0.01 && self->waiting->len < 4096)
			{
				drop.skin = i;
				for (k = 0; k < 3; k++)
				{
					drop.at[k] = (gfloat) v[k];
					drop.way[k] = (gfloat) v[3 + k];
				}
				drop.volume = (gfloat) v[6];
				g_array_append_val (self->waiting, drop);
			}
		g_variant_iter_free (drops);
		g_variant_unref (one);
	}
	return TRUE;
}

/* ==========================================================================
 * The level
 * ========================================================================== */

struct _LrgWoundLevelComponent
{
	LrgComponent      parent_instance;

	LrgWoundSettings *settings;
	gchar            *ground;
	gfloat            height;
	gfloat            joints[3];      /* x, z, width */
	WoundWorld       *world;
	LrgWoundSettings *rules;          /* what holds for the level */
	guint             serials[3];
};

G_DEFINE_FINAL_TYPE (LrgWoundLevelComponent, lrg_wound_level_component, LRG_TYPE_COMPONENT)

enum
{
	LEVEL_PROP_0,
	LEVEL_PROP_GROUND = N_WOUND_SETTINGS_PROPS + 1,
	LEVEL_PROP_HEIGHT,
	LEVEL_PROP_JOINT_X,
	LEVEL_PROP_JOINT_Z,
	LEVEL_PROP_JOINT_WIDTH
};

enum { LEVEL_SIGNAL_LANDED, N_LEVEL_SIGNALS };
static guint level_signals[N_LEVEL_SIGNALS];

static void
tell_ground (LrgWoundLevelComponent *self)
{
	if (self->world != NULL)
		_lrg_wound_world_set_ground (self->world, self->ground, self->height, self->joints, self->joints[2]);
}

/* What the level says, with the project above it. */
static LrgWoundSettings *
get_level_rules (LrgWoundLevelComponent *self)
{
	LrgWorld3D       *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgWoundSettings *project = world != NULL ? lrg_wound_settings_get_project_of (world) : NULL;
	const guint       now[3] = { _lrg_wound_settings_serial (self->settings), _lrg_wound_settings_serial (project), lrg_substance_parts_get_generation () };

	if (self->rules == NULL || memcmp (now, self->serials, sizeof now) != 0)
	{
		g_clear_object (&self->rules);
		self->rules = lrg_wound_settings_new_resolved (G_OBJECT (world), NULL, self->settings, project);
		memcpy (self->serials, now, sizeof now);
	}
	return self->rules;
}

LrgWoundSettings *
_lrg_wound_get_rules_of (gpointer user)
{
	return LRG_IS_WOUND_COMPONENT (user) ? get_rules (LRG_WOUND_COMPONENT (user)) : get_level_rules (LRG_WOUND_LEVEL_COMPONENT (user));
}

gboolean
_lrg_wound_can_lead (gpointer user,
                     gboolean draws)
{
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (user));
	LrgWoundSettings *rules;

	if (entity == NULL || !lrg_component_get_enabled (LRG_COMPONENT (user)) || !lrg_entity3d_is_active_in_hierarchy (entity))
		return FALSE;
	/* the level goes on also for a single person who is switched on */
	if (!draws && LRG_IS_WOUND_LEVEL_COMPONENT (user))
		return TRUE;
	rules = _lrg_wound_get_rules_of (user);
	return _lrg_wound_settings_wounds (rules) && (!draws || lrg_wound_settings_get_level (rules) != LRG_WOUND_LEVEL_NONE);
}

static void
landed (const gfloat *at,
        gdouble       volume,
        gdouble       speed,
        gpointer      data)
{
	g_signal_emit (data, level_signals[LEVEL_SIGNAL_LANDED], 0, (gdouble) at[0], (gdouble) at[1], (gdouble) at[2], volume, speed);
}

static void
lrg_wound_level_component_world_entered (LrgComponent *component,
                                         LrgWorld3D   *world)
{
	LrgWoundLevelComponent *self = LRG_WOUND_LEVEL_COMPONENT (component);

	if (world == NULL)
		return;
	memset (self->serials, 0xff, sizeof self->serials);
	lrg_wound_settings_set_level_of (world, self->settings);
	self->world = _lrg_wound_world_join (world, self);
	_lrg_wound_world_set_landed (self->world, landed, self);
	tell_ground (self);
}

static void
lrg_wound_level_component_world_exited (LrgComponent *component,
                                        LrgWorld3D   *world)
{
	LrgWoundLevelComponent *self = LRG_WOUND_LEVEL_COMPONENT (component);

	/* another one may have come in its place */
	if (world != NULL && lrg_wound_settings_get_level_of (world) == self->settings)
		lrg_wound_settings_set_level_of (world, NULL);
	if (self->world != NULL)
	{
		_lrg_wound_world_set_landed (self->world, NULL, NULL);
		_lrg_wound_world_leave (self->world, self);
	}
	self->world = NULL;
}

/* When it is the first who joined, it lets the floors go on; people do otherwise. */
static void
lrg_wound_level_component_late_update (LrgComponent *component,
                                       gfloat        delta)
{
	LrgWoundLevelComponent *self = LRG_WOUND_LEVEL_COMPONENT (component);
	LrgWoundSettings       *rules;

	if (self->world == NULL || lrg_component_get_world3d (component) == NULL || !(delta > 0.0f) || !isfinite (delta)
	    || !_lrg_wound_world_is_led_by (self->world, self, FALSE))
		return;
	rules = get_level_rules (self);
	/* somebody who is wounded says it for the floors, else the level */
	_lrg_wound_world_set_settings (self->world, rules, NULL);
	_lrg_wound_world_advance (self->world, delta * _lrg_wound_settings_speed (rules), delta);
}

static void
lrg_wound_level_component_collect_render (LrgComponent  *component,
                                          LrgRenderList *list)
{
	LrgWoundLevelComponent *self = LRG_WOUND_LEVEL_COMPONENT (component);

	if (self->world != NULL && lrg_component_get_world3d (component) != NULL && _lrg_wound_world_is_led_by (self->world, self, TRUE))
		_lrg_wound_world_collect (self->world, component, list);
}

static void
lrg_wound_level_component_get_property (GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
	LrgWoundLevelComponent *self = LRG_WOUND_LEVEL_COMPONENT (object);

	if (prop_id == LEVEL_PROP_GROUND)
		g_value_set_string (value, self->ground);
	else if (prop_id == LEVEL_PROP_HEIGHT)
		g_value_set_float (value, self->height);
	else if (prop_id >= LEVEL_PROP_JOINT_X)
		g_value_set_float (value, self->joints[prop_id - LEVEL_PROP_JOINT_X]);
	else
		g_object_get_property (G_OBJECT (self->settings), pspec->name, value);
}

static void
lrg_wound_level_component_set_property (GObject      *object,
                                        guint         prop_id,
                                        const GValue *value,
                                        GParamSpec   *pspec)
{
	LrgWoundLevelComponent *self = LRG_WOUND_LEVEL_COMPONENT (object);

	if (prop_id == LEVEL_PROP_GROUND)
	{
		g_free (self->ground);
		self->ground = g_value_dup_string (value);
	}
	else if (prop_id == LEVEL_PROP_HEIGHT)
		self->height = g_value_get_float (value);
	else if (prop_id >= LEVEL_PROP_JOINT_X)
		self->joints[prop_id - LEVEL_PROP_JOINT_X] = g_value_get_float (value);
	else
	{
		g_object_set_property (G_OBJECT (self->settings), pspec->name, value);
		return;
	}
	tell_ground (self);
}

static void
lrg_wound_level_component_finalize (GObject *object)
{
	LrgWoundLevelComponent *self = LRG_WOUND_LEVEL_COMPONENT (object);

	g_clear_object (&self->settings);
	g_clear_object (&self->rules);
	g_free (self->ground);
	G_OBJECT_CLASS (lrg_wound_level_component_parent_class)->finalize (object);
}

static void
lrg_wound_level_component_class_init (LrgWoundLevelComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_wound_level_component_finalize;
	object_class->get_property = lrg_wound_level_component_get_property;
	object_class->set_property = lrg_wound_level_component_set_property;
	component_class->world_entered = lrg_wound_level_component_world_entered;
	component_class->world_exited = lrg_wound_level_component_world_exited;
	component_class->late_update = lrg_wound_level_component_late_update;
	component_class->collect_render = lrg_wound_level_component_collect_render;
	_lrg_wound_settings_install (object_class, 1);

	/**
	 * LrgWoundLevelComponent:ground:
	 *
	 * What floors are made of that do not say it with a `weight3d`: a material of the
	 * library.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, LEVEL_PROP_GROUND, g_param_spec_string ("ground", NULL, "What floors are made of that do not say it", "concrete", rw));
	/**
	 * LrgWoundLevelComponent:ground-height:
	 *
	 * How high the ground is where there is no body of the physics, m.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, LEVEL_PROP_HEIGHT, g_param_spec_float ("ground-height", NULL, "How high the ground is where no body is", -1e6f, 1e6f, 0.0f, rw));
	/**
	 * LrgWoundLevelComponent:joint-x:
	 *
	 * Metres between the joints of the ground along x, from the middle of the world; 0
	 * for none.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, LEVEL_PROP_JOINT_X, g_param_spec_float ("joint-x", NULL, "Metres between joints along x", 0.0f, 100.0f, 0.0f, rw));
	/**
	 * LrgWoundLevelComponent:joint-z:
	 *
	 * The same along z.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, LEVEL_PROP_JOINT_Z, g_param_spec_float ("joint-z", NULL, "Metres between joints along z", 0.0f, 100.0f, 0.0f, rw));
	/**
	 * LrgWoundLevelComponent:joint-width:
	 *
	 * How wide the joints are, m.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, LEVEL_PROP_JOINT_WIDTH, g_param_spec_float ("joint-width", NULL, "How wide joints are", 0.0f, 0.1f, 0.003f, rw));
	/**
	 * LrgWoundLevelComponent::landed:
	 * @self: an #LrgWoundLevelComponent
	 * @x: where
	 * @y: where
	 * @z: where
	 * @volume: m3
	 * @speed: m/s
	 *
	 * A drop landed: for its sound.  It is told when all drops of a frame have fallen, and
	 * of 1024 a frame at most; whoever hears of it may do anything with the level.
	 *
	 * Since: 0.38
	 */
	level_signals[LEVEL_SIGNAL_LANDED] = g_signal_new ("landed", LRG_TYPE_WOUND_LEVEL_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 5,
	                                                   G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lrg_wound_level_component_init (LrgWoundLevelComponent *self)
{
	self->settings = lrg_wound_settings_new ();
	self->ground = g_strdup ("concrete");
	self->joints[2] = 0.003f;
}

LrgWoundLevelComponent *
lrg_wound_level_component_new (void)
{
	return g_object_new (LRG_TYPE_WOUND_LEVEL_COMPONENT, NULL);
}

LrgWoundSettings *
lrg_wound_level_component_get_settings (LrgWoundLevelComponent *self)
{
	g_return_val_if_fail (LRG_IS_WOUND_LEVEL_COMPONENT (self), NULL);
	return self->settings;
}

guint
lrg_wound_level_component_get_n_floors (LrgWoundLevelComponent *self)
{
	g_return_val_if_fail (LRG_IS_WOUND_LEVEL_COMPONENT (self), 0);
	return self->world != NULL ? _lrg_wound_world_get_n_floors (self->world) : 0;
}

LrgBloodFloor *
lrg_wound_level_component_get_floor (LrgWoundLevelComponent *self,
                                     guint                   floor)
{
	g_return_val_if_fail (LRG_IS_WOUND_LEVEL_COMPONENT (self), NULL);
	return self->world != NULL ? _lrg_wound_world_get_floor (self->world, floor) : NULL;
}

GBytes *
lrg_wound_level_component_save (LrgWoundLevelComponent *self)
{
	g_return_val_if_fail (LRG_IS_WOUND_LEVEL_COMPONENT (self), NULL);
	return _lrg_wound_world_save (self->world);
}

gboolean
lrg_wound_level_component_load (LrgWoundLevelComponent  *self,
                                GBytes                  *bytes,
                                GError                 **error)
{
	g_return_val_if_fail (LRG_IS_WOUND_LEVEL_COMPONENT (self) && bytes != NULL, FALSE);
	if (self->world == NULL)
	{
		g_set_error_literal (error, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE, "it is in no level");
		return FALSE;
	}
	return _lrg_wound_world_load (self->world, bytes, error);
}
