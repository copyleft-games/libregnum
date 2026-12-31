/* lrg-firearm-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../flame/lrg-shimmer-private.h"
#include "../flame/lrg-wisp-component.h"
#include "../air/lrg-air-gun-component-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-material.h"
#include "../replay/lrg-sim-stateful.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-world3d.h"
#include "../liquid/lrg-liquid-component-private.h"
#include "lrg-firearm-belt-private.h"
#include "lrg-firearm-component-private.h"
#include "lrg-firearm-look-private.h"
#include "lrg-firearm-systems.h"
#include "lrg-muzzle-flash-private.h"
#include "lrg-shooter-component.h"

#define MOMENT (5.0e-4)     /* s: how finely it is known when it fires and throws */
#define AMBIENT (293.15)
#define STATE_VERSION (2u)

/* An entity that a part of the file moves. */
typedef struct
{
	LrgFirearmPart part;
	LrgEntity3D   *entity;     /* of our own tree */
	gfloat         at[3];      /* where it rests */
	gfloat         turn[4];
} Moves;

/* A cartridge, or what is left of one, that is seen in the gun. */
typedef struct
{
	LrgEntity3D *entity;
	LrgEntity3D *whole;        /* case and bullet */
	LrgEntity3D *spent;        /* the empty case */
	LrgEntity3D *tip;          /* paint of a tracer out of a belt, or NULL */
} Shown;

enum { SHOWN_CASE, SHOWN_ROUND, SHOWN_TOP, N_SHOWN };

struct _LrgFirearmComponent
{
	LrgComponent         parent_instance;
	gchar               *name;
	LrgFirearm          *firearm;
	LrgAction           *action;
	LrgBarrelHeat        heat;
	LrgFirearmDirt       dirt;
	gboolean             stale;
	gboolean             trigger;
	gboolean             hands;
	gboolean             chambered;     /* the first cartridge was brought up */
	gdouble              cooks;         /* s that a cartridge has lain in a chamber that is too hot */

	GArray              *moves;         /* Moves */
	Shown                shown[N_SHOWN];
	gboolean             bound;
	LrgAirGunComponent  *muzzle;        /* weak */
	gfloat               chamber[3];    /* in our frame */
	gfloat               port[3];
	gfloat               port_turn[4];  /* which way it throws, and whether that is another than to the right */
	gboolean             port_turned;
	gfloat               link_port[3];
	gfloat               slot[3];       /* where the head of the next cartridge of a belt lies */
	FirearmBelt         *belt;          /* or NULL */
	LrgMeshData         *pieces[4];     /* by LrgCartridgePiece */
	LrgMaterial         *metal;
	LrgMaterial         *copper;
	LrgMaterial         *plastic;

	guint                said;
	gboolean             asked;
	gboolean             on_trajectory;
	gboolean             on_heat;
	gboolean             on_fouling;
	gboolean             on_projectiles;
	gboolean             traces;        /* its bullets are tracers */
	LrgFirearmPreset     systems;
	gchar               *cartridge;     /* another than the gun says, or NULL */
	gfloat               grains;        /* that its bullet weighs, or 0 */
	gfloat               bullet_speed;  /* m/s out of the test barrel, or 0 */
	gfloat               suppressor;    /* dB; 0 for none */
	LrgEntity3D         *tube;          /* of it, below the muzzle */
	LrgEntity3D         *rod;           /* that is pushed through the barrel */
	LrgWispComponent    *wisp;
	gdouble              cleaned;       /* s that it is being cleaned, of */
	gdouble              cleans;        /* s that that takes; 0: it is not */
	FirearmLook         *look;
	GBytes              *saved;         /* to be put in with the first step */
	gboolean             theirs;        /* on a guest: the trigger as the host said */
	gboolean             case_out;      /* and that the case of the last shot has been thrown out */
	gchar               *save_id;
};

static void lrg_firearm_component_stateful_init (LrgSimStatefulInterface *iface);
static void lrg_firearm_component_saveable_init (LrgSaveableInterface    *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgFirearmComponent, lrg_firearm_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_firearm_component_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_firearm_component_saveable_init))

enum
{
	PROP_0,
	PROP_FIREARM,
	PROP_TRIGGER,
	PROP_HANDS,
	PROP_CHAMBERED,
	PROP_SYSTEMS,
	PROP_SUPPRESSOR,
	PROP_CARTRIDGE,
	PROP_BULLET_GRAINS,
	PROP_BULLET_SPEED,
	PROP_APART,
	PROP_ROUNDS,
	PROP_JAM,
	N_PROPS
};

enum
{
	SIGNAL_FIRED,
	SIGNAL_CLICKED,
	SIGNAL_THROWN,
	SIGNAL_JAMMED,
	SIGNAL_HANDLED,
	SIGNAL_UNLINKED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

/* ==========================================================================
 * Its model
 * ========================================================================== */

static void
forget_model (LrgFirearmComponent *self)
{
	guint i;

	g_clear_pointer (&self->look, _lrg_firearm_look_free);
	if (self->tube != NULL && lrg_entity3d_get_parent (self->tube) != NULL)
		lrg_entity3d_remove_child (lrg_entity3d_get_parent (self->tube), self->tube);
	g_clear_object (&self->tube);
	if (self->rod != NULL && lrg_entity3d_get_parent (self->rod) != NULL)
		lrg_entity3d_remove_child (lrg_entity3d_get_parent (self->rod), self->rod);
	g_clear_object (&self->rod);
	g_clear_object (&self->wisp);
	g_clear_pointer (&self->belt, _lrg_firearm_belt_free);

	for (i = 0; i < N_SHOWN; i++)
	{
		if (self->shown[i].entity != NULL && lrg_entity3d_get_parent (self->shown[i].entity) != NULL)
			lrg_entity3d_remove_child (lrg_entity3d_get_parent (self->shown[i].entity), self->shown[i].entity);
		g_clear_object (&self->shown[i].entity);
		self->shown[i].whole = self->shown[i].spent = self->shown[i].tip = NULL;
	}
	for (i = 0; i < G_N_ELEMENTS (self->pieces); i++)
		g_clear_pointer (&self->pieces[i], lrg_mesh_data_free);
	g_array_set_size (self->moves, 0);
	if (self->muzzle != NULL)
		_lrg_air_gun_component_set_driven (self->muzzle, FALSE);
	g_clear_weak_pointer (&self->muzzle);
	self->bound = FALSE;
}

/* the first entity of that name below @from */
static LrgEntity3D *
find_named (LrgEntity3D *from,
            const gchar *name)
{
	guint i;

	for (i = 0; i < lrg_entity3d_get_n_children (from); i++)
	{
		LrgEntity3D *child = lrg_entity3d_get_child (from, i);
		LrgEntity3D *below;

		if (g_strcmp0 (lrg_entity3d_get_name (child), name) == 0)
			return child;
		below = find_named (child, name);
		if (below != NULL)
			return below;
	}
	return NULL;
}

static LrgAirGunComponent *
find_muzzle (LrgEntity3D *from)
{
	LrgComponent *own = lrg_entity3d_get_component (from, LRG_TYPE_AIR_GUN_COMPONENT);
	guint         i;

	for (i = 0; own == NULL && i < lrg_entity3d_get_n_children (from); i++)
		own = (LrgComponent *) find_muzzle (lrg_entity3d_get_child (from, i));
	return (LrgAirGunComponent *) own;
}

/* where @entity is in the frame of @root */
static void
place_in (LrgEntity3D *root,
          LrgEntity3D *entity,
          gfloat      *out)
{
	gfloat at[3];
	gfloat turn[4];
	gfloat back[4];
	gfloat m[16];
	guint  k;

	lrg_entity3d_get_world_position (entity, out);
	lrg_entity3d_get_world_position (root, at);
	lrg_entity3d_get_world_rotation (root, turn);
	lrg_math3d_quat_invert (turn, back);
	lrg_math3d_quat_to_matrix (back, m);
	for (k = 0; k < 3; k++)
		at[k] = out[k] - at[k];
	for (k = 0; k < 3; k++)
		out[k] = m[k] * at[0] + m[4 + k] * at[1] + m[8 + k] * at[2];
}

static LrgMaterial *
make_metal (gfloat r,
            gfloat g,
            gfloat b,
            gfloat metallic,
            gfloat roughness)
{
	LrgMaterial *made = lrg_material_new ();

	lrg_material_set_base_color (made, r, g, b, 1.0f);
	lrg_material_set_metallic (made, metallic);
	lrg_material_set_roughness (made, roughness);
	return made;
}

/* an entity with pieces of a cartridge */
static LrgEntity3D *
make_look (LrgFirearmComponent *self,
           gboolean             spent)
{
	LrgEntity3D *look = lrg_entity3d_new_with_name (spent ? "Empty case" : "Cartridge");
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (self->pieces); i++)
	{
		g_autoptr(LrgMeshRendererComponent) mesh = NULL;
		g_autoptr(LrgEntity3D)              piece = NULL;

		if (self->pieces[i] == NULL || (spent && (i == LRG_CARTRIDGE_PIECE_BULLET || i == LRG_CARTRIDGE_PIECE_HULL)) || (!spent && i == LRG_CARTRIDGE_PIECE_OPEN))
			continue;
		piece = lrg_entity3d_new_with_name ("Piece");
		mesh = lrg_mesh_renderer_component_new_mesh_data (self->pieces[i]);
		lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (i == LRG_CARTRIDGE_PIECE_CASE ? self->metal : i == LRG_CARTRIDGE_PIECE_BULLET ? self->copper : self->plastic));
		lrg_entity3d_add_component (piece, LRG_COMPONENT (mesh));
		lrg_entity3d_add_child (look, piece);
	}
	return look;
}

/* Hangs the belt on the line that "Belt0", "Belt1" and so on give, or over the left side. */
static void
bind_belt (LrgFirearmComponent    *self,
           LrgEntity3D            *entity,
           const LrgActionSpec    *action,
           const LrgCartridgeSpec *round)
{
	gfloat       points[3u * FIREARM_BELT_POINTS];
	LrgEntity3D *named;
	guint        n = 0;

	for (n = 0; n < FIREARM_BELT_POINTS; n++)
	{
		g_autofree gchar *name = g_strdup_printf ("Belt%u", n);

		named = find_named (entity, name);
		if (named == NULL)
			break;
		place_in (entity, named, points + 3u * n);
	}
	if (n < 2u)
	{
		static const gfloat by[4][2] = { { 0.0f, 0.0f }, { -0.045f, 0.0f }, { -0.075f, -0.025f }, { -0.08f, -0.28f } };

		for (n = 0; n < G_N_ELEMENTS (by); n++)
		{
			points[3u * n] = self->chamber[0] + by[n][0];
			points[3u * n + 1u] = self->chamber[1] + (gfloat) (1.9 * round->case_width) + by[n][1];
			points[3u * n + 2u] = self->chamber[2] + (gfloat) MIN (action->feeds - 0.002, 1.25 * round->case_length + 0.012);
		}
	}
	memcpy (self->slot, points, sizeof self->slot);
	memcpy (self->link_port, points, sizeof self->link_port);
	self->link_port[0] += (gfloat) (2.5 * round->case_width);
	self->link_port[2] -= (gfloat) (0.25 * round->case_length);
	named = find_named (entity, "LinkPort");
	if (named != NULL)
		place_in (entity, named, self->link_port);
	self->belt = _lrg_firearm_belt_new (entity, self->firearm, points, n, self->metal, self->copper);
}

/* Finds the muzzle and all that moves. */
static void
bind_model (LrgFirearmComponent *self,
            LrgEntity3D         *entity)
{
	LrgFirearmPart     part;
	LrgActionSpec      action;
	LrgBarrelSpec      barrel;
	LrgCartridgeSpec   round;
	LrgEntity3D       *named;
	LrgAirGunComponent *muzzle;
	gfloat             at[3] = { 0.0f, 0.0f, 0.0f };
	guint              i;

	forget_model (self);
	self->bound = TRUE;
	lrg_firearm_get_action (self->firearm, &action);
	lrg_firearm_get_barrel (self->firearm, &barrel);
	lrg_cartridge_get_spec (lrg_firearm_get_cartridge (self->firearm), &round);
	muzzle = find_muzzle (entity);
	if (muzzle == NULL)
		g_warning ("firearm3d: \"%s\" has no air-gun3d for its muzzle: it moves and does not shoot", lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "");
	else
	{
		const gchar    *sound = lrg_firearm_get_sound (self->firearm);
		LrgShotProfile *profile;

		g_set_weak_pointer (&self->muzzle, muzzle);
		_lrg_air_gun_component_set_driven (muzzle, TRUE);
		g_object_set (muzzle, g_str_has_suffix (sound, ".yaml") ? "profile-path" : "profile", sound, NULL);
		profile = lrg_air_gun_component_get_shot_profile (muzzle);
		lrg_shot_profile_set (profile, "casing-mass", round.case_mass * 1e3);
		lrg_shot_profile_set (profile, "casing-diameter", round.case_width * 1e3);
		lrg_shot_profile_set (profile, "casing-length", round.case_length * 1e3);
		lrg_shot_profile_set (profile, "action-mass", action.kind <= LRG_ACTION_KIND_GAS ? action.moving : 0.0);
		lrg_shot_profile_set (profile, "twist", barrel.twist * 1e3);
		place_in (entity, lrg_component_get_entity (LRG_COMPONENT (muzzle)), at);
	}
	/* the breech face is a barrel behind the muzzle, unless the model says it */
	memcpy (self->chamber, at, sizeof at);
	self->chamber[2] += (gfloat) barrel.length;
	named = find_named (entity, "Chamber");
	if (named != NULL)
		place_in (entity, named, self->chamber);
	memcpy (self->port, self->chamber, sizeof self->port);
	self->port[0] += (gfloat) (0.8 * round.case_width);
	self->port[1] += (gfloat) (0.5 * round.case_width);
	named = find_named (entity, "Port");
	self->port_turned = FALSE;
	if (named != NULL)
	{
		gfloat turn[4], back[4], own[4];

		place_in (entity, named, self->port);
		lrg_entity3d_get_world_rotation (entity, turn);
		lrg_entity3d_get_world_rotation (named, own);
		lrg_math3d_quat_invert (turn, back);
		lrg_math3d_quat_multiply (back, own, self->port_turn);
		self->port_turned = fabsf (self->port_turn[0]) + fabsf (self->port_turn[1]) + fabsf (self->port_turn[2]) > 1e-3f;
	}
	for (i = 0; lrg_firearm_get_part (self->firearm, i, &part); i++)
	{
		Moves one;

		memset (&one, 0, sizeof one);
		one.part = part;
		one.entity = find_named (entity, part.node);
		if (one.entity == NULL)
			continue;
		lrg_entity3d_get_position (one.entity, one.at);
		lrg_entity3d_get_rotation (one.entity, one.turn);
		g_array_append_val (self->moves, one);
	}
	{
		LrgTrajectoryBody bullet;

		lrg_firearm_get_bullet (self->firearm, &bullet);
		self->traces = bullet.tracer > 0.0;
	}
	for (i = 0; i < G_N_ELEMENTS (self->pieces); i++)
		self->pieces[i] = lrg_cartridge_make_mesh (lrg_firearm_get_cartridge (self->firearm), (LrgCartridgePiece) i);
	if (self->metal == NULL)
	{
		self->metal = make_metal (0.83f, 0.60f, 0.25f, 0.95f, 0.28f);
		self->copper = make_metal (0.80f, 0.45f, 0.27f, 0.95f, 0.30f);
		self->plastic = make_metal (0.55f, 0.03f, 0.03f, 0.0f, 0.45f);
	}
	for (i = 0; i < N_SHOWN; i++)
	{
		Shown                 *shown = &self->shown[i];
		g_autoptr(LrgEntity3D) whole = make_look (self, FALSE);
		g_autoptr(LrgEntity3D) spent = make_look (self, TRUE);

		shown->entity = lrg_entity3d_new_with_name ("Shown");
		shown->whole = whole;
		shown->spent = spent;
		lrg_entity3d_add_child (shown->entity, whole);
		lrg_entity3d_add_child (shown->entity, spent);
		lrg_entity3d_set_visible (shown->entity, FALSE);
		lrg_entity3d_add_child (entity, shown->entity);
	}
	if (!action.belt)
		return;
	bind_belt (self, entity, &action, &round);
	for (i = 0; i < SHOWN_TOP; i++)
	{
		g_autoptr(LrgEntity3D) tip = _lrg_firearm_belt_make_tip (self->belt);

		if (tip != NULL)
			lrg_entity3d_add_child (self->shown[i].whole, tip);
		self->shown[i].tip = tip;
	}
}

/* Puts one of the cartridges there, @pitch radians nose up, or takes it away. */
static void
show (Shown   *shown,
      gboolean there,
      gboolean spent,
      gfloat   x,
      gfloat   y,
      gfloat   z,
      gfloat   pitch,
      gfloat   roll)
{
	const gfloat at[3] = { x, y, z };
	const gfloat turn[3] = { pitch, 0.0f, roll };

	lrg_entity3d_set_visible (shown->entity, there);
	if (!there)
		return;
	lrg_entity3d_set_visible (shown->whole, !spent);
	lrg_entity3d_set_visible (shown->spent, spent);
	lrg_entity3d_set_position (shown->entity, at);
	lrg_entity3d_set_rotation_euler (shown->entity, turn);
}

/* how far it is taken apart, 0 to 1: a third of the time for that, and one to put it together */
static gdouble
find_apart (LrgFirearmComponent *self)
{
	const gdouble by = self->cleans > 0.0 ? self->cleaned / self->cleans : 0.0;

	return CLAMP (3.0 * MIN (by, 1.0 - by), 0.0, 1.0);
}

/* all parts to where the action has them */
static void
pose (LrgFirearmComponent *self)
{
	LrgActionReading now;
	LrgActionSpec    action;
	LrgCartridgeSpec round;
	const gfloat    *c = self->chamber;
	const gdouble    apart = find_apart (self);
	guint            steps = 1;
	guint            i;
	guint            k;

	lrg_action_read (self->action, &now);
	lrg_firearm_get_action (self->firearm, &action);
	lrg_cartridge_get_spec (lrg_firearm_get_cartridge (self->firearm), &round);
	for (i = 0; i < self->moves->len; i++)
		steps = MAX (steps, g_array_index (self->moves, Moves, i).part.step);
	for (i = 0; i < self->moves->len; i++)
	{
		const Moves  *one = &g_array_index (self->moves, Moves, i);
		/* what lies on the bench is at rest */
		const gdouble much = (1.0 - apart) * lrg_firearm_get_motion (self->firearm, one->part.motion, &now);
		gdouble       off = one->part.step > 0u ? CLAMP (apart * steps - (one->part.step - 1.0), 0.0, 1.0) : 0.0;
		gfloat        at[3];
		gfloat        q[4];
		gfloat        by[4];

		for (k = 0; k < 3; k++)
			at[k] = one->at[k] + (gfloat) (one->part.move[k] * much + one->part.strip[k] * off * off * (3.0 - 2.0 * off));
		lrg_entity3d_set_position (one->entity, at);
		/* a magazine that nobody has in a hand is in a pocket */
		if (one->part.motion == LRG_FIREARM_MOTION_MAGAZINE)
			lrg_entity3d_set_visible (one->entity, apart > 0.0 || now.magazine || now.hand == LRG_ACTION_HAND_DROP || now.hand == LRG_ACTION_HAND_INSERT);
		if (one->part.turn[0] != 0.0 || one->part.turn[1] != 0.0 || one->part.turn[2] != 0.0)
		{
			const gdouble size = sqrt (one->part.turn[0] * one->part.turn[0] + one->part.turn[1] * one->part.turn[1] + one->part.turn[2] * one->part.turn[2]);
			const gfloat  axis[3] = { (gfloat) (one->part.turn[0] / size), (gfloat) (one->part.turn[1] / size), (gfloat) (one->part.turn[2] / size) };

			lrg_math3d_quat_from_axis_angle (axis, (gfloat) (size * much), by);
			lrg_math3d_quat_multiply (one->turn, by, q);
			lrg_entity3d_set_rotation (one->entity, q);
		}
	}
	if (action.kind == LRG_ACTION_KIND_REVOLVER)
		return;
	if (apart > 0.0)
	{
		for (i = 0; i < N_SHOWN; i++)
			lrg_entity3d_set_visible (self->shown[i].entity, FALSE);
		if (self->belt != NULL)
			_lrg_firearm_belt_pose (self->belt, &now, TRUE);
		return;
	}
	{
		const gfloat width = (gfloat) round.case_width;
		const gfloat length = (gfloat) round.case_length;
		/* the magazine holds the next one just below the way of the bolt */
		const gfloat low = 0.92f * width;
		const gfloat feeds = (gfloat) MIN (action.feeds - 0.002, 1.25 * round.case_length + 0.012);
		const gfloat up = (gfloat) now.round_up;

		if (now.jam == LRG_ACTION_JAM_STOVEPIPE && self->port_turned)
			show (&self->shown[SHOWN_CASE], TRUE, TRUE, self->port[0], self->port[1] + 0.4f * width, self->port[2], -1.25f, 0.2f);
		else if (now.jam == LRG_ACTION_JAM_STOVEPIPE)
			show (&self->shown[SHOWN_CASE], TRUE, TRUE, self->port[0] - 0.3f * width, c[1] + 0.35f * width, c[2] - 0.25f * length, 1.25f, -0.35f);
		else
			show (&self->shown[SHOWN_CASE], now.case_back > 0.0 || now.loaded || now.spent, now.spent || (now.case_back > 0.0 && !now.loaded), c[0], c[1], c[2] + (gfloat) now.case_back, 0.0f, 0.0f);
		if (self->belt != NULL)
		{
			/* out of its link, and with its nose down to the chamber */
			const gfloat down = MIN (up * 1.4f, 1.0f);
			const gfloat start = self->slot[2] - c[2];

			show (&self->shown[SHOWN_ROUND], up > 0.0f, FALSE, c[0] + (self->slot[0] - c[0]) * (1.0f - down), c[1] + (self->slot[1] - c[1]) * (1.0f - down),
			      c[2] + (gfloat) now.slide * MIN (start / (gfloat) action.feeds, 1.0f), -0.22f * sinf ((gfloat) G_PI * down), 0.0f);
			show (&self->shown[SHOWN_TOP], FALSE, FALSE, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
			for (i = 0; i < SHOWN_TOP; i++)
				if (self->shown[i].tip != NULL)
					lrg_entity3d_set_visible (self->shown[i].tip, lrg_firearm_is_tracer (self->firearm, now.left));
			_lrg_firearm_belt_pose (self->belt, &now, FALSE);
			return;
		}
		/* up the ramp with its nose first, and flat again as it goes in */
		show (&self->shown[SHOWN_ROUND], up > 0.0f, FALSE, c[0], c[1] - low * (1.0f - MIN (up * 1.6f, 1.0f)), c[2] + (gfloat) now.slide * MIN (feeds / (gfloat) action.feeds, 1.0f),
		      0.42f * sinf ((gfloat) G_PI * MIN (up * 1.15f, 1.0f)), 0.0f);
		show (&self->shown[SHOWN_TOP], now.magazine && now.left > 0, FALSE, c[0], c[1] - low - (now.slide < action.feeds ? 0.25f * width : 0.0f), c[2] + feeds, 0.03f, 0.0f);
	}
}

/* ==========================================================================
 * Shots
 * ========================================================================== */

static gboolean
ensure_firearm (LrgFirearmComponent *self)
{
	g_autoptr(GError) error = NULL;
	LrgActionSpec     parts;

	if (!self->stale)
		return self->firearm != NULL;
	self->stale = FALSE;
	forget_model (self);
	g_clear_object (&self->action);
	g_clear_object (&self->firearm);
	if (self->name == NULL || *self->name == '\0')
		return FALSE;
	self->firearm = lrg_firearm_find (self->name, &error);
	if (self->firearm == NULL)
	{
		g_warning ("firearm3d: %s", error->message);
		return FALSE;
	}
	if (self->cartridge != NULL && *self->cartridge != '\0')
	{
		g_autoptr(LrgCartridge) other = lrg_cartridge_find (self->cartridge, &error);
		LrgFirearm             *loaded = other != NULL ? lrg_firearm_with_cartridge (self->firearm, other, &error) : NULL;

		if (loaded == NULL)
		{
			/* its own ones, then */
			g_warning ("firearm3d: %s", error->message);
			g_clear_error (&error);
		}
		else
		{
			g_object_unref (self->firearm);
			self->firearm = loaded;
		}
	}
	if (self->grains > 0.0f || self->bullet_speed > 0.0f)
	{
		g_autoptr(LrgCartridge) other = lrg_cartridge_with_bullet (lrg_firearm_get_cartridge (self->firearm), (gdouble) self->grains, (gdouble) self->bullet_speed, &error);
		LrgFirearm             *loaded = other != NULL ? lrg_firearm_with_cartridge (self->firearm, other, &error) : NULL;

		if (loaded == NULL)
		{
			g_warning ("firearm3d: %s", error->message);
			g_clear_error (&error);
		}
		else
		{
			g_object_unref (self->firearm);
			self->firearm = loaded;
		}
	}
	lrg_firearm_get_action (self->firearm, &parts);
	self->action = lrg_action_new (&parts, lrg_firearm_get_cartridge (self->firearm), &error);
	if (self->action == NULL)
	{
		g_warning ("firearm3d: %s", error->message);
		g_clear_object (&self->firearm);
		return FALSE;
	}
	self->cleans = 0.0;
	{
		/* two guns of a level differ, and the same level is the same each time */
		LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
		const gchar *called = entity != NULL ? lrg_entity3d_get_name (entity) : NULL;

		lrg_action_set_seed (self->action, called != NULL ? g_str_hash (called) : 0u);
		lrg_action_load (self->action, NULL, parts.capacity);
	}
	if (self->chambered && parts.kind != LRG_ACTION_KIND_REVOLVER)
	{
		/* somebody has done that before the level began */
		(void) lrg_action_do (self->action, LRG_ACTION_HAND_RACK);
		(void) lrg_action_step (self->action, 1.0);
		(void) lrg_action_step (self->action, 1.0);
	}
	return TRUE;
}

/* a thread of smoke from a muzzle that has fired some rounds */
static void
show_wisp (LrgFirearmComponent *self)
{
	LrgEntity3D *muzzle = self->muzzle != NULL ? lrg_component_get_entity (LRG_COMPONENT (self->muzzle)) : NULL;
	const gdouble over = self->heat.kelvin[0] - AMBIENT;

	if (muzzle == NULL || !self->on_heat || !(over > 40.0))
		return;
	if (self->wisp == NULL)
	{
		self->wisp = lrg_wisp_component_new (0.0f);
		g_object_set (self->wisp, "radius", 0.004f, NULL);
	}
	if (lrg_component_get_entity (LRG_COMPONENT (self->wisp)) != muzzle)
	{
		if (lrg_component_get_entity (LRG_COMPONENT (self->wisp)) != NULL)
			lrg_entity3d_remove_component (lrg_component_get_entity (LRG_COMPONENT (self->wisp)), LRG_COMPONENT (self->wisp));
		lrg_entity3d_add_component (muzzle, LRG_COMPONENT (self->wisp));
	}
	g_object_set (self->wisp, "strength", (gfloat) CLAMP (over / 250.0, 0.15, 0.7), "lasts", (gfloat) CLAMP (over / 40.0, 1.0, 6.0), NULL);
}

static void
fire (LrgFirearmComponent *self,
      gdouble              time,
      const AirNetShot    *told)
{
	LrgInteriorShot  shot;
	LrgActionSpec    parts;
	LrgBarrelSpec    barrel;
	LrgCartridgeSpec round;

	(void) lrg_action_get_shot (self->action, &shot);
	lrg_firearm_get_action (self->firearm, &parts);
	lrg_firearm_get_barrel (self->firearm, &barrel);
	lrg_cartridge_get_spec (lrg_firearm_get_cartridge (self->firearm), &round);
	if (self->on_heat)
		lrg_barrel_heat_fire (&self->heat, &barrel, &shot);
	show_wisp (self);
	if (self->on_fouling)
		lrg_firearm_dirt_fire (&self->dirt, &parts, &round, &shot);
	if (shot.stuck)
		/* a pop, and nothing comes out */
		return;
	if (self->muzzle != NULL)
	{
		LrgFirearmHandling handling;
		LrgTrajectoryAir   air;
		AirGunRound        out;
		LrgLoad            made;
		LrgProjectile     *projectile = lrg_cartridge_get_projectile (lrg_firearm_get_cartridge (self->firearm));

		memset (&out, 0, sizeof out);
		lrg_firearm_get_bullet (self->firearm, &out.body);
		if (lrg_firearm_get_tracer_every (self->firearm) > 1u)
		{
			LrgActionReading now;

			/* those that come after it are still where they were */
			lrg_action_read (self->action, &now);
			if (!lrg_firearm_is_tracer (self->firearm, now.left))
				out.body.tracer = 0.0;
		}
		lrg_firearm_get_handling (self->firearm, &handling);
		out.speed = shot.speed;
		out.pellets = round.n_pellets;
		/* within the farthest circle lie half of them where the spread says it */
		out.spread = 1.4142 * (self->on_heat ? lrg_barrel_heat_get_spread (&self->heat, &barrel) : barrel.spread);
		out.up = self->on_heat ? lrg_barrel_heat_get_bend (&self->heat, &barrel) : 0.0;
		out.twist = barrel.twist;
		out.flies = self->on_trajectory;
		out.told = told;
		if (self->on_projectiles && projectile != NULL)
		{
			lrg_projectile_make_load (projectile, shot.speed, &made);
			out.load = &made;
		}
		out.flash = _lrg_muzzle_flash_get_length (round.gas, shot.muzzle);
		if (self->suppressor > 0.0f)
		{
			/* what still burns does so inside the tube */
			out.flash *= 0.12;
			out.quiet = (gdouble) self->suppressor;
		}
		if (self->on_trajectory)
		{
			gdouble aside = 0.0;
			gdouble zero;

			/* the muzzle looks where the sight does: the barrel a little above that */
			lrg_trajectory_air_init (&air);
			zero = lrg_trajectory_find_elevation (&out.body, &air, shot.speed, barrel.twist, handling.sight, handling.zero, &aside);
			if (isfinite (zero))
			{
				out.up += zero;
				out.left += aside;
			}
		}
		if (!_lrg_air_gun_component_shoot (self->muzzle, &out, time))
			return;
	}
	g_signal_emit (self, signals[SIGNAL_FIRED], 0, shot.speed, time);
}

/* 0 to 1, another for each cartridge: what comes out of a belt one after the other does not fly
 * all the same way */
static gfloat
find_luck (guint left,
           guint which)
{
	guint32 x = (left * 4u + which) * 2654435761u;

	x ^= x >> 15;
	x *= 2246822519u;
	return (gfloat) ((x >> 8) & 0xffffu) / 65535.0f;
}

/* the link that the belt has pushed out of the tray: it falls to the right */
static void
throw_link (LrgFirearmComponent *self,
            LrgEntity3D         *entity)
{
	g_autoptr(LrgEntity3D) look = NULL;
	LrgActionReading       now;
	AirGunCase             what;
	gfloat                 m[16], root[3], turn[4], way[3];
	guint                  k;

	if (self->muzzle == NULL || self->belt == NULL)
		return;
	lrg_action_read (self->action, &now);
	lrg_entity3d_get_world_position (entity, root);
	lrg_entity3d_get_world_rotation (entity, turn);
	lrg_math3d_quat_to_matrix (turn, m);
	memset (&what, 0, sizeof what);
	look = _lrg_firearm_belt_make_link (self->belt, &what.radius, &what.length);
	what.radius *= 0.5f;
	what.look = look;
	what.link = TRUE;
	what.mass = 0.0042f;      /* 100 of the common ones weigh some 420 g */
	/* a guess: a little faster than the belt that pushes it */
	way[0] = 0.9f + 0.18f * (gfloat) fabs (now.speed) + 0.5f * find_luck (now.left, 0u);
	way[1] = 0.1f + 0.4f * find_luck (now.left, 1u);
	way[2] = 0.5f * (find_luck (now.left, 2u) - 0.3f);
	for (k = 0; k < 3u; k++)
	{
		what.at[k] = root[k] + m[k] * self->link_port[0] + m[4 + k] * self->link_port[1] + m[8 + k] * self->link_port[2];
		what.velocity[k] = m[k] * way[0] + m[4 + k] * way[1] + m[8 + k] * way[2];
		what.spin[k] = -m[8 + k] * (15.0f + 25.0f * find_luck (now.left, 3u)) + m[4 + k] * 12.0f * (find_luck (now.left, 1u) - 0.5f);
	}
	memcpy (what.turn, turn, sizeof what.turn);
	_lrg_air_gun_component_throw (self->muzzle, &what);
}

/* a case, or a cartridge, out of the port */
static void
throw_out (LrgFirearmComponent *self,
           LrgEntity3D         *entity)
{
	LrgActionThrown        thrown;
	LrgCartridgeSpec       round;
	g_autoptr(LrgEntity3D) look = NULL;
	AirGunCase             what;
	gfloat                 turn[4];
	gfloat                 m[16];
	gfloat                 root[3];
	guint                  k;

	if (!lrg_action_get_thrown (self->action, &thrown))
		return;
	if (self->muzzle != NULL)
	{
		const gfloat fast = (gfloat) thrown.speed;

		lrg_cartridge_get_spec (lrg_firearm_get_cartridge (self->firearm), &round);
		lrg_entity3d_get_world_position (entity, root);
		lrg_entity3d_get_world_rotation (entity, turn);
		lrg_math3d_quat_to_matrix (turn, m);
		memset (&what, 0, sizeof what);
		for (k = 0; k < 3; k++)
		{
			what.at[k] = root[k] + m[k] * self->port[0] + m[4 + k] * self->port[1] + m[8 + k] * self->port[2];
			/* the ejector strikes it low on the left: to the right, up, and with the slide */
			what.velocity[k] = m[k] * 0.72f * fast + m[4 + k] * 0.62f * fast + m[8 + k] * 0.30f * fast;
			/* it tumbles end over end, and a little about itself */
			what.spin[k] = -m[4 + k] * (gfloat) thrown.spin * 0.6f + m[k] * (gfloat) thrown.spin * 0.25f + m[8 + k] * 9.0f;
		}
		if (self->port_turned || self->belt != NULL)
		{
			gfloat           p[16];
			gfloat           way[3];
			gfloat           own[3] = { 0.72f * fast, 0.62f * fast, 0.30f * fast };
			LrgActionReading now;

			if (self->belt != NULL)
			{
				lrg_action_read (self->action, &now);
				for (k = 0; k < 3; k++)
					own[k] *= 0.8f + 0.4f * find_luck (now.left, k);
			}
			if (self->port_turned)
				lrg_math3d_quat_to_matrix (self->port_turn, p);
			else
				lrg_math3d_identity (p);
			for (k = 0; k < 3; k++)
				way[k] = p[k] * own[0] + p[4 + k] * own[1] + p[8 + k] * own[2];
			for (k = 0; k < 3; k++)
				what.velocity[k] = m[k] * way[0] + m[4 + k] * way[1] + m[8 + k] * way[2];
		}
		memcpy (what.turn, turn, sizeof what.turn);
		what.mass = (gfloat) (round.case_mass + (thrown.live ? round.bullet_mass + round.gas : 0.0));
		what.radius = 0.5f * (gfloat) round.case_width;
		what.length = (gfloat) round.case_length;
		look = make_look (self, !thrown.live);
		what.look = look;
		/* the last of the powder smoulders in an empty case */
		what.smokes = self->on_heat && !thrown.live ? 1.6f : 0.0f;
		_lrg_air_gun_component_throw (self->muzzle, &what);
	}
	g_signal_emit (self, signals[SIGNAL_THROWN], 0, thrown.live, thrown.speed);
}

/* kg of water in the barrel while the muzzle is under water, else 0: it runs out at once */
static gdouble
find_water_in_barrel (LrgFirearmComponent *self)
{
	LrgEntity3D     *muzzle = self->muzzle != NULL ? lrg_component_get_entity (LRG_COMPONENT (self->muzzle)) : NULL;
	LrgWorld3D      *world = muzzle != NULL ? lrg_entity3d_get_world (muzzle) : NULL;
	LrgBuoyancy     *water = world != NULL ? _lrg_liquid_floating_peek (lrg_world3d_ensure_physics (world)) : NULL;
	LrgLiquidSample  sample;
	LrgBarrelSpec    barrel;
	gfloat           at[3];

	if (water == NULL)
		return 0.0;
	lrg_entity3d_get_world_position (muzzle, at);
	if (!_lrg_buoyancy_sample (water, at, &sample) || at[1] > sample.surface || at[1] < sample.floor)
		return 0.0;
	lrg_firearm_get_barrel (self->firearm, &barrel);
	return (gdouble) sample.density * 0.25 * G_PI * barrel.bore * barrel.bore * barrel.length;
}

/* what dirt and heat do to its parts now */
static void
tell_state (LrgFirearmComponent *self)
{
	LrgActionState   state;
	LrgActionSpec    parts;
	LrgCartridgeSpec round;

	lrg_action_state_init (&state);
	lrg_firearm_get_action (self->firearm, &parts);
	lrg_cartridge_get_spec (lrg_firearm_get_cartridge (self->firearm), &round);
	if (self->on_fouling)
		lrg_firearm_dirt_get_state (&self->dirt, self->on_heat ? &self->heat : NULL, &parts, &round, &state);
	else if (self->on_heat)
		state.wall = self->heat.kelvin[0];
	if (self->on_projectiles)
	{
		/* a barrel under water is full of it, all has to go out before the bullet, and the
		 * slide swims: 6 N s/m at some 4 m/s (a guess) */
		const gdouble full = find_water_in_barrel (self);

		if (full > 0.0)
		{
			state.block += full;
			state.drag += 25.0 * sqrt (MAX (parts.moving, 0.05) / 0.5);
		}
	}
	lrg_action_set_state (self->action, &state);
}

/* air that rises from a hot barrel moves what the sights show */
static void
show_mirage (LrgFirearmComponent *self,
             const LrgBarrelSpec *barrel)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D  *muzzle = self->muzzle != NULL ? lrg_component_get_entity (LRG_COMPONENT (self->muzzle)) : NULL;
	LrgWorld3D   *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	ShimmerColumn column;
	gfloat        m[16];
	guint         k;

	if (entity == NULL || muzzle == NULL || world == NULL || !(self->heat.kelvin[LRG_BARREL_LAYERS - 1] > AMBIENT + 15.0))
		return;
	memset (&column, 0, sizeof column);
	lrg_entity3d_get_world_matrix (entity, m);
	lrg_entity3d_get_world_position (muzzle, column.at);
	for (k = 0; k < 3; k++)
	{
		column.along[k] = 0.5f * (gfloat) barrel->length * m[8 + k];
		column.at[k] += column.along[k];
	}
	column.radius = 0.5f * (gfloat) barrel->width;
	column.kelvin = (gfloat) (self->heat.kelvin[LRG_BARREL_LAYERS - 1] - AMBIENT);
	column.strength = 1.0f;
	_lrg_shimmer_give (world, self, &column);
}

static void
get_warm (LrgFirearmComponent *self,
          gdouble              seconds)
{
	const LrgBarrelAir air = { AMBIENT, 0.0, 0.0 };
	LrgBarrelSpec      barrel;
	LrgActionReading   now;

	lrg_firearm_get_barrel (self->firearm, &barrel);
	(void) lrg_barrel_heat_step (&self->heat, &barrel, &air, seconds);
	show_mirage (self, &barrel);
	lrg_action_read (self->action, &now);
	/* a cartridge that lies in it takes up its heat */
	if (now.loaded && now.slide <= 0.0)
		self->cooks += seconds / lrg_barrel_heat_get_cook_off (&self->heat);
	else
		self->cooks = 0.0;
	if (self->cooks >= 1.0)
	{
		self->cooks = 0.0;
		lrg_action_cook_off (self->action);
	}
}

static void
ask_switches (LrgFirearmComponent *self,
              LrgEntity3D         *entity)
{
	if (self->asked && self->said == lrg_substance_parts_get_generation ())
		return;
	self->asked = TRUE;
	self->said = lrg_substance_parts_get_generation ();
	self->on_trajectory = lrg_firearm_system_is_on (G_OBJECT (entity), self->systems, LRG_FIREARM_SYSTEM_TRAJECTORY);
	self->on_heat = lrg_firearm_system_is_on (G_OBJECT (entity), self->systems, LRG_FIREARM_SYSTEM_BARREL_HEAT);
	self->on_fouling = lrg_firearm_system_is_on (G_OBJECT (entity), self->systems, LRG_FIREARM_SYSTEM_FOULING);
	self->on_projectiles = lrg_firearm_system_is_on (G_OBJECT (entity), self->systems, LRG_FIREARM_SYSTEM_PROJECTILES);
	if (!self->on_heat)
		lrg_barrel_heat_init (&self->heat, AMBIENT);
}

/* the tube before the muzzle, when there is one */
static void
fit_tube (LrgFirearmComponent *self)
{
	LrgEntity3D *muzzle = self->muzzle != NULL ? lrg_component_get_entity (LRG_COMPONENT (self->muzzle)) : NULL;

	if (self->tube == NULL && self->suppressor > 0.0f && muzzle != NULL)
	{
		g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CYLINDER);
		const gfloat                        turn[3] = { (gfloat) (0.5 * G_PI), 0.0f, 0.0f };
		/* over the last bit of the barrel, and further */
		const gfloat                        at[3] = { 0.0f, 0.0f, -0.075f };
		LrgBarrelSpec                       barrel;

		lrg_firearm_get_barrel (self->firearm, &barrel);
		self->tube = lrg_entity3d_new_with_name ("Suppressor");
		g_object_set (mesh, "radius", (gfloat) MAX (1.4 * barrel.bore + 0.009, 0.5 * barrel.width + 0.004), "height", 0.17f, "metallic", 0.6f, "roughness", 0.55f, NULL);
		lrg_mesh_renderer_component_set_color (mesh, 0.05f, 0.05f, 0.055f, 1.0f);
		lrg_entity3d_add_component (self->tube, LRG_COMPONENT (mesh));
		lrg_entity3d_set_position (self->tube, at);
		lrg_entity3d_set_rotation_euler (self->tube, turn);
		lrg_entity3d_add_child (muzzle, self->tube);
	}
	if (self->tube != NULL)
		lrg_entity3d_set_visible (self->tube, self->suppressor > 0.0f);
}

/* a brass rod from the muzzle to the chamber and back, while hands push one through */
static void
show_rod (LrgFirearmComponent *self,
          LrgEntity3D         *entity)
{
	LrgActionReading now;
	LrgBarrelSpec    barrel;
	gfloat           at[3];
	gdouble          length;

	lrg_action_read (self->action, &now);
	if (now.hand != LRG_ACTION_HAND_ROD)
	{
		if (self->rod != NULL)
			lrg_entity3d_set_visible (self->rod, FALSE);
		return;
	}
	lrg_firearm_get_barrel (self->firearm, &barrel);
	length = barrel.length + 0.12;
	if (self->rod == NULL)
	{
		g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CYLINDER);
		const gfloat                        turn[3] = { (gfloat) (0.5 * G_PI), 0.0f, 0.0f };

		self->rod = lrg_entity3d_new_with_name ("Rod");
		g_object_set (mesh, "radius", (gfloat) (0.33 * barrel.bore), "height", (gfloat) length, NULL);
		lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (self->metal));
		lrg_entity3d_add_component (self->rod, LRG_COMPONENT (mesh));
		lrg_entity3d_set_rotation_euler (self->rod, turn);
		lrg_entity3d_add_child (entity, self->rod);
	}
	memcpy (at, self->chamber, sizeof at);
	at[2] -= (gfloat) (barrel.length * (1.0 - sin (G_PI * now.hand_part)) + 0.5 * length);
	lrg_entity3d_set_position (self->rod, at);
	lrg_entity3d_set_visible (self->rod, TRUE);
}

/* It lies in pieces on the bench, or is on its way there or back. */
static void
clean_on (LrgFirearmComponent *self,
          gdouble              seconds)
{
	const gdouble before = self->cleaned;
	const gdouble middle = 0.5 * self->cleans;

	self->cleaned += seconds;
	if (before < middle && self->cleaned >= middle)
	{
		LrgActionReading     now;
		LrgActionSpec        parts;
		g_autoptr(LrgAction) fresh = NULL;

		lrg_firearm_dirt_clean (&self->dirt, 1.0, TRUE);
		/* what was in the chamber goes back into the magazine */
		lrg_action_read (self->action, &now);
		lrg_firearm_get_action (self->firearm, &parts);
		fresh = lrg_action_new (&parts, lrg_firearm_get_cartridge (self->firearm), NULL);
		lrg_action_set_seed (fresh, (guint64) now.left + 1u);
		lrg_action_load (fresh, NULL, now.left + (now.loaded ? 1u : 0u));
		g_set_object (&self->action, fresh);
	}
	if (self->cleaned >= self->cleans - 1e-9)
	{
		self->cleans = 0.0;
		self->cleaned = 0.0;
		g_signal_emit (self, signals[SIGNAL_HANDLED], 0);
	}
}

/* what shines: tracers on their way, and a barrel that is hot enough */
static void
shine (LrgFirearmComponent *self,
       LrgEntity3D         *entity,
       LrgWorld3D          *world,
       gdouble              step)
{
	/* who looks at a thousandth of a second sees the bullets themselves */
	const gboolean slow = step <= 1e-3 && self->pieces[LRG_CARTRIDGE_PIECE_BULLET] != NULL;
	const gboolean hot = self->on_heat && self->heat.kelvin[LRG_BARREL_LAYERS - 1] > 700.0;
	guint          i, n;

	n = self->on_trajectory && (self->traces || slow) && self->muzzle != NULL ? _lrg_air_gun_component_get_flying (self->muzzle, 0, NULL) : 0u;
	if (self->look == NULL && !hot && n == 0)
		return;
	if (self->look == NULL)
		self->look = _lrg_firearm_look_new ();
	_lrg_firearm_look_begin (self->look);
	for (i = 0; i < n; i++)
	{
		AirGunFlying one;

		if (i < _lrg_air_gun_component_get_flying (self->muzzle, i, &one) && (one.glows || slow))
		{
			const gfloat to[3] = { (gfloat) one.now.position[0], (gfloat) one.now.position[1], (gfloat) one.now.position[2] };

			if (slow)
			{
				const gdouble    fast = sqrt (one.now.velocity[0] * one.now.velocity[0] + one.now.velocity[1] * one.now.velocity[1] + one.now.velocity[2] * one.now.velocity[2]);
				const gfloat     way[3] = { (gfloat) (one.now.velocity[0] / MAX (fast, 1e-9)), (gfloat) (one.now.velocity[1] / MAX (fast, 1e-9)), (gfloat) (one.now.velocity[2] / MAX (fast, 1e-9)) };
				LrgCartridgeSpec round;

				lrg_cartridge_get_spec (lrg_firearm_get_cartridge (self->firearm), &round);
				_lrg_firearm_look_bullet (self->look, world, self->pieces[LRG_CARTRIDGE_PIECE_BULLET], self->copper, (gfloat) round.case_length, to, way);
			}
			if (!one.glows)
				continue;

			_lrg_firearm_look_trace (self->look, world, one.was, to);
		}
	}
	_lrg_firearm_look_end (self->look);
	if (self->on_heat)
	{
		LrgBarrelSpec barrel;

		lrg_firearm_get_barrel (self->firearm, &barrel);
		_lrg_firearm_look_glow (self->look, entity, self->chamber, &barrel, self->heat.kelvin[LRG_BARREL_LAYERS - 1]);
	}
}

/* before each shot: what it comes of, and where the muzzle is */
static void
tell_shot (LrgFirearmComponent *self,
           gdouble              time)
{
	LrgEntity3D *muzzle = self->muzzle != NULL ? lrg_component_get_entity (LRG_COMPONENT (self->muzzle)) : NULL;
	AirNetShot   shot;

	if (!_lrg_air_net_tells (lrg_component_get_world3d (LRG_COMPONENT (self))))
		return;
	memset (&shot, 0, sizeof shot);
	if (muzzle != NULL)
	{
		lrg_entity3d_get_world_position (muzzle, shot.at);
		lrg_entity3d_get_forward (muzzle, shot.ahead);
		lrg_entity3d_get_up (muzzle, shot.up);
	}
	_lrg_air_net_tell_thing (LRG_COMPONENT (self), time, &shot);
}

/* What the host of a match said of it.  FALSE: it is not in the level any more, or another gun. */
static gboolean
hear (LrgFirearmComponent *self,
      LrgEntity3D         *entity,
      LrgWorld3D          *world,
      gfloat               step)
{
	AirNetTold told;

	while (_lrg_air_net_next_thing (LRG_COMPONENT (self), step, &told))
	{
		LrgActionReading was, now;

		lrg_action_read (self->action, &was);
		if (_lrg_air_net_load (self, told.state))
		{
			self->theirs = self->trigger;
			lrg_action_read (self->action, &now);
			if (told.how == AIR_NET_THING_DOES)
			{
				self->case_out = FALSE;
				fire (self, told.time, &told.shot);
			}
			else
			{
				/* what this gun has not come to by itself */
				if (now.jam != was.jam && now.jam != LRG_ACTION_JAM_NONE)
					g_signal_emit (self, signals[SIGNAL_JAMMED], 0, now.jam);
				if (now.hand == LRG_ACTION_HAND_NONE && was.hand != LRG_ACTION_HAND_NONE)
					g_signal_emit (self, signals[SIGNAL_HANDLED], 0);
			}
		}
		_lrg_air_net_told_clear (&told);
		if (lrg_component_get_entity (LRG_COMPONENT (self)) != entity || lrg_entity3d_get_world (entity) != world || self->stale || self->action == NULL)
			return FALSE;
	}
	return TRUE;
}

static void
lrg_firearm_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgFirearmComponent           *self = LRG_FIREARM_COMPONENT (component);
	LrgEntity3D                   *entity = lrg_component_get_entity (component);
	LrgWorld3D                    *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	g_autoptr(LrgFirearmComponent) keep = NULL;
	g_autoptr(LrgEntity3D)         keep_entity = NULL;
	gdouble                        time;
	gdouble                        at;
	gboolean                       told;

	if (world == NULL || !(step > 0.0f) || !ensure_firearm (self))
		return;
	keep = g_object_ref (self);
	keep_entity = g_object_ref (entity);
	ask_switches (self, entity);
	if (!self->bound)
		bind_model (self, entity);
	if (self->saved != NULL)
	{
		g_autoptr(GBytes)         bytes = g_steal_pointer (&self->saved);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
		g_autoptr(GError)         error = NULL;

		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), buffer, &error))
			g_warning ("firearm3d: what was saved does not fit: %s", error->message);
	}
	/* whose finger it is, and whose hands, are the host's: only the parts move by themselves here */
	told = _lrg_air_net_is_told (component);
	if (told)
	{
		if (!hear (self, entity, world, step))
			return;
		self->trigger = self->theirs;
	}
	tell_state (self);
	lrg_action_set_trigger (self->action, self->trigger);
	if (!told && self->hands && !self->trigger && !(self->cleans > 0.0))
	{
		const LrgActionHand next = lrg_action_get_remedy (self->action);

		if (next != LRG_ACTION_HAND_NONE)
			(void) lrg_action_do (self->action, next);
	}
	time = lrg_world3d_get_fixed_time (world);
	/* nobody shoots what is in pieces */
	if (self->cleans > 0.0)
	{
		clean_on (self, (gdouble) step);
		if (lrg_component_get_entity (component) != entity || lrg_entity3d_get_world (entity) != world || self->stale || self->action == NULL)
			return;
		time = G_MAXDOUBLE;
	}
	for (at = 0.0; time < G_MAXDOUBLE && at < (gdouble) step - 1e-9; at += MOMENT)
	{
		const LrgActionEvent events = lrg_action_step (self->action, MIN (MOMENT, (gdouble) step - at));

		if (events == 0)
			continue;
		if ((events & LRG_ACTION_EVENT_FIRED) && !told)
		{
			tell_shot (self, time + at);
			fire (self, time + at, NULL);
		}
		if (events & LRG_ACTION_EVENT_CLICK)
			g_signal_emit (self, signals[SIGNAL_CLICKED], 0);
		if (events & LRG_ACTION_EVENT_EJECTED)
		{
			LrgActionReading now;

			lrg_action_read (self->action, &now);
			/* a guest that was put back by a moment has thrown that case out already */
			if (!told || !self->case_out || now.hand != LRG_ACTION_HAND_NONE)
				throw_out (self, entity);
			self->case_out = TRUE;
		}
		if (events & LRG_ACTION_EVENT_LINK)
		{
			throw_link (self, entity);
			g_signal_emit (self, signals[SIGNAL_UNLINKED], 0);
		}
		if (events & LRG_ACTION_EVENT_JAMMED)
		{
			LrgActionReading now;

			lrg_action_read (self->action, &now);
			g_signal_emit (self, signals[SIGNAL_JAMMED], 0, now.jam);
		}
		if (events & LRG_ACTION_EVENT_HAND)
			g_signal_emit (self, signals[SIGNAL_HANDLED], 0);
		/* a handler may have taken it out of the level, or made it another gun */
		if (lrg_component_get_entity (component) != entity || lrg_entity3d_get_world (entity) != world || self->stale || self->action == NULL)
			return;
	}
	if (self->on_heat)
		get_warm (self, (gdouble) step);
	if (self->on_fouling)
		lrg_firearm_dirt_step (&self->dirt, self->on_heat ? self->heat.kelvin[LRG_BARREL_LAYERS - 1] : AMBIENT, (gdouble) step);
	pose (self);
	fit_tube (self);
	show_rod (self, entity);
	shine (self, entity, world, (gdouble) step);
}

/* ==========================================================================
 * Asking
 * ========================================================================== */

LrgFirearm *
lrg_firearm_component_get_firearm (LrgFirearmComponent *self)
{
	g_return_val_if_fail (LRG_IS_FIREARM_COMPONENT (self), NULL);
	return ensure_firearm (self) ? self->firearm : NULL;
}

LrgAction *
lrg_firearm_component_get_action (LrgFirearmComponent *self)
{
	g_return_val_if_fail (LRG_IS_FIREARM_COMPONENT (self), NULL);
	return ensure_firearm (self) ? self->action : NULL;
}

void
lrg_firearm_component_set_trigger (LrgFirearmComponent *self,
                                   gboolean             pulled)
{
	g_return_if_fail (LRG_IS_FIREARM_COMPONENT (self));
	pulled = !!pulled;
	if (self->trigger == pulled)
		return;
	self->trigger = pulled;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_TRIGGER]);
}

void
lrg_firearm_component_get_heat (LrgFirearmComponent *self,
                                LrgBarrelHeat       *out)
{
	g_return_if_fail (LRG_IS_FIREARM_COMPONENT (self));
	g_return_if_fail (out != NULL);
	*out = self->heat;
}

void
lrg_firearm_component_set_heat (LrgFirearmComponent *self,
                                const LrgBarrelHeat *heat)
{
	g_return_if_fail (LRG_IS_FIREARM_COMPONENT (self));
	g_return_if_fail (heat != NULL);
	self->heat = *heat;
}

void
lrg_firearm_component_get_dirt (LrgFirearmComponent *self,
                                LrgFirearmDirt      *out)
{
	g_return_if_fail (LRG_IS_FIREARM_COMPONENT (self));
	g_return_if_fail (out != NULL);
	*out = self->dirt;
}

void
lrg_firearm_component_set_dirt (LrgFirearmComponent  *self,
                                const LrgFirearmDirt *dirt)
{
	g_return_if_fail (LRG_IS_FIREARM_COMPONENT (self));
	g_return_if_fail (dirt != NULL);
	self->dirt = *dirt;
}

gboolean
lrg_firearm_component_clean (LrgFirearmComponent *self,
                             gdouble              seconds)
{
	g_return_val_if_fail (LRG_IS_FIREARM_COMPONENT (self), FALSE);
	g_return_val_if_fail (seconds >= 1.0, FALSE);
	if (self->cleans > 0.0 || !ensure_firearm (self) || _lrg_air_net_is_told (LRG_COMPONENT (self)))
		return FALSE;
	self->cleaned = 0.0;
	self->cleans = seconds;
	return TRUE;
}

guint
lrg_firearm_component_get_n_flying (LrgFirearmComponent *self)
{
	g_return_val_if_fail (LRG_IS_FIREARM_COMPONENT (self), 0);
	return self->muzzle != NULL ? _lrg_air_gun_component_get_flying (self->muzzle, 0, NULL) : 0u;
}

gboolean
lrg_firearm_component_get_flying (LrgFirearmComponent *self,
                                  guint                index,
                                  LrgTrajectory       *out)
{
	AirGunFlying one;

	g_return_val_if_fail (LRG_IS_FIREARM_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (self->muzzle == NULL || index >= _lrg_air_gun_component_get_flying (self->muzzle, index, &one))
		return FALSE;
	*out = one.now;
	return TRUE;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
lrg_firearm_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "firearm3d";
}

/* the numbers of its barrel and its dirt, in one order */
static void
list_numbers (LrgFirearmComponent *self,
              gdouble            **out)
{
	guint i;

	for (i = 0; i < LRG_BARREL_LAYERS; i++)
		*out++ = &self->heat.kelvin[i];
	*out++ = &self->heat.worn;
	*out++ = &self->cooks;
	*out++ = &self->dirt.carbon;
	*out++ = &self->dirt.copper;
	*out++ = &self->dirt.sand;
	*out++ = &self->dirt.mud;
	*out++ = &self->dirt.water;
	*out++ = &self->dirt.oil;
	*out++ = &self->cleaned;
	*out = &self->cleans;
}

#define NUMBERS (LRG_BARREL_LAYERS + 10)

/* A state is of a gun with its muzzle, and a level may be told of one before its first step. */
static gboolean
ensure_bound (LrgFirearmComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	if (!ensure_firearm (self))
		return FALSE;
	if (!self->bound && entity != NULL && lrg_entity3d_get_world (entity) != NULL)
		bind_model (self, entity);
	return TRUE;
}

/* flags: 1 it is a gun, 2 it has a muzzle, 4 the trigger is pulled, 8 without the bullets in the air */
static void
write_state (LrgFirearmComponent *self,
             LrgStateBuffer      *buffer,
             gboolean             flying)
{
	gdouble             *numbers[NUMBERS];
	const gboolean       there = ensure_bound (self);
	guint                i;

	list_numbers (self, numbers);
	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, (there ? 1u : 0u) | (self->muzzle != NULL ? 2u : 0u) | (self->trigger ? 4u : 0u) | (self->muzzle != NULL && !flying ? 8u : 0u));
	for (i = 0; i < NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	if (there)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->action), buffer);
	if (self->muzzle == NULL)
		return;
	if (flying)
		_lrg_air_gun_component_save_flying (self->muzzle, buffer);
	else
		_lrg_air_gun_component_save_dice (self->muzzle, buffer);
}

static void
lrg_firearm_component_save_state (LrgSimStateful *stateful,
                                  LrgStateBuffer *buffer)
{
	write_state (LRG_FIREARM_COMPONENT (stateful), buffer, TRUE);
}

void
_lrg_firearm_component_save_short (LrgFirearmComponent *self,
                                   LrgStateBuffer      *buffer)
{
	write_state (self, buffer, FALSE);
}

guint32
_lrg_firearm_component_get_word (LrgFirearmComponent *self)
{
	LrgActionReading now;

	if (!ensure_firearm (self))
		return 0;
	lrg_action_read (self->action, &now);
	return (guint32) now.jam | (guint32) now.hand << 8u | (self->trigger ? 1u << 16u : 0u) | (self->cleans > 0.0 ? 1u << 17u : 0u) | (now.magazine ? 1u << 18u : 0u);
}

/* reads it; what it changed before something was wrong is changed */
static gboolean
read_state (LrgFirearmComponent  *self,
            LrgStateBuffer       *buffer,
            GError              **error)
{
	const guint32 version = lrg_state_buffer_read_uint32 (buffer);
	const guint8  flags = lrg_state_buffer_read_uint8 (buffer);
	const gboolean there = ensure_bound (self);
	gdouble       values[NUMBERS];
	gdouble      *numbers[NUMBERS];
	gboolean      good = version == STATE_VERSION && (flags & 0xf0u) == 0 && ((flags & 1u) != 0) == there && ((flags & 2u) != 0) == (self->muzzle != NULL) && (flags & 10u) != 8u;
	guint         i;

	for (i = 0; i < NUMBERS; i++)
		good = (values[i] = lrg_state_buffer_read_double (buffer)) >= 0.0 && values[i] <= 1e6 && good;
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (good && there && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->action), buffer, error))
		return FALSE;
	if (good && (flags & 8u) != 0)
	{
		_lrg_air_gun_component_load_dice (self->muzzle, buffer);
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
	}
	else
		good = good && (self->muzzle == NULL || _lrg_air_gun_component_load_flying (self->muzzle, buffer));
	if (!good)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "this is no state of such a gun");
		return FALSE;
	}
	list_numbers (self, numbers);
	for (i = 0; i < NUMBERS; i++)
		*numbers[i] = values[i];
	self->trigger = (flags & 4u) != 0;
	return TRUE;
}

static gboolean
lrg_firearm_component_load_state (LrgSimStateful  *stateful,
                                  LrgStateBuffer  *buffer,
                                  GError         **error)
{
	LrgFirearmComponent      *self = LRG_FIREARM_COMPONENT (stateful);
	g_autoptr(LrgStateBuffer) before = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) back = NULL;
	g_autoptr(GBytes)         bytes = NULL;

	lrg_firearm_component_save_state (stateful, before);
	if (read_state (self, buffer, error))
		return TRUE;
	/* as if nothing had been */
	bytes = lrg_state_buffer_to_bytes (before);
	back = lrg_state_buffer_new_from_bytes (bytes);
	(void) read_state (self, back, NULL);
	return FALSE;
}

static void
lrg_firearm_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_firearm_component_get_state_id;
	iface->save_state = lrg_firearm_component_save_state;
	iface->load_state = lrg_firearm_component_load_state;
}

static const gchar *
lrg_firearm_component_get_save_id (LrgSaveable *saveable)
{
	LrgFirearmComponent *self = LRG_FIREARM_COMPONENT (saveable);
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "firearm";
	g_free (self->save_id);
	self->save_id = g_strconcat ("firearm-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_firearm_component_save (LrgSaveable     *saveable,
                            LrgSaveContext  *context,
                            GError         **error)
{
	LrgFirearmComponent *self = LRG_FIREARM_COMPONENT (saveable);
	g_autoptr(GBytes)    bytes = NULL;
	g_autofree gchar    *text = NULL;
	gconstpointer        data;
	gsize                size;

	(void) error;
	if (self->saved != NULL)
		bytes = g_bytes_ref (self->saved);
	else
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_firearm_component_save_state (LRG_SIM_STATEFUL (self), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
	}
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "firearm", text);
	return TRUE;
}

static gboolean
lrg_firearm_component_load (LrgSaveable     *saveable,
                            LrgSaveContext  *context,
                            GError         **error)
{
	LrgFirearmComponent *self = LRG_FIREARM_COMPONENT (saveable);
	const gchar         *text = lrg_save_context_read_string (context, "firearm", NULL);
	guchar              *data;
	gsize                size;

	(void) error;
	if (text == NULL)
		return TRUE;
	data = g_base64_decode (text, &size);
	g_clear_pointer (&self->saved, g_bytes_unref);
	/* its muzzle is only known when it is in the level */
	self->saved = g_bytes_new_take (data, size);
	return TRUE;
}

static void
lrg_firearm_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_firearm_component_get_save_id;
	iface->save = lrg_firearm_component_save;
	iface->load = lrg_firearm_component_load;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_firearm_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	(void) world;
	forget_model (LRG_FIREARM_COMPONENT (component));
}

static void
lrg_firearm_component_dispose (GObject *object)
{
	forget_model (LRG_FIREARM_COMPONENT (object));
	G_OBJECT_CLASS (lrg_firearm_component_parent_class)->dispose (object);
}

static void
lrg_firearm_component_finalize (GObject *object)
{
	LrgFirearmComponent *self = LRG_FIREARM_COMPONENT (object);

	g_clear_object (&self->action);
	g_clear_object (&self->firearm);
	g_clear_object (&self->metal);
	g_clear_object (&self->copper);
	g_clear_object (&self->plastic);
	g_array_unref (self->moves);
	g_clear_pointer (&self->saved, g_bytes_unref);
	g_free (self->save_id);
	g_free (self->cartridge);
	g_free (self->name);
	G_OBJECT_CLASS (lrg_firearm_component_parent_class)->finalize (object);
}

static void
lrg_firearm_component_get_property (GObject    *object,
                                    guint       id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgFirearmComponent *self = LRG_FIREARM_COMPONENT (object);
	LrgActionReading     now;

	memset (&now, 0, sizeof now);
	if ((id == PROP_ROUNDS || id == PROP_JAM) && ensure_firearm (self))
		lrg_action_read (self->action, &now);
	switch (id)
	{
	case PROP_FIREARM:   g_value_set_string (value, self->name); break;
	case PROP_TRIGGER:   g_value_set_boolean (value, self->trigger); break;
	case PROP_HANDS:     g_value_set_boolean (value, self->hands); break;
	case PROP_CHAMBERED: g_value_set_boolean (value, self->chambered); break;
	case PROP_SYSTEMS:   g_value_set_enum (value, self->systems); break;
	case PROP_SUPPRESSOR: g_value_set_float (value, self->suppressor); break;
	case PROP_CARTRIDGE: g_value_set_string (value, self->cartridge); break;
	case PROP_BULLET_GRAINS: g_value_set_float (value, self->grains); break;
	case PROP_BULLET_SPEED: g_value_set_float (value, self->bullet_speed); break;
	case PROP_APART: g_value_set_float (value, (gfloat) find_apart (self)); break;
	case PROP_ROUNDS:    g_value_set_uint (value, now.left + (now.loaded ? 1u : 0u)); break;
	case PROP_JAM:       g_value_set_enum (value, now.jam); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_firearm_component_set_property (GObject      *object,
                                    guint         id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgFirearmComponent *self = LRG_FIREARM_COMPONENT (object);

	switch (id)
	{
	case PROP_FIREARM:
		g_free (self->name);
		self->name = g_value_dup_string (value);
		self->stale = TRUE;
		break;
	case PROP_TRIGGER:   lrg_firearm_component_set_trigger (self, g_value_get_boolean (value)); break;
	case PROP_HANDS:     self->hands = g_value_get_boolean (value); break;
	case PROP_SYSTEMS:
		self->systems = g_value_get_enum (value);
		self->asked = FALSE;
		break;
	case PROP_CARTRIDGE:
		g_free (self->cartridge);
		self->cartridge = g_value_dup_string (value);
		self->stale = TRUE;
		break;
	case PROP_BULLET_GRAINS:
		self->grains = g_value_get_float (value);
		self->stale = TRUE;
		break;
	case PROP_BULLET_SPEED:
		self->bullet_speed = g_value_get_float (value);
		self->stale = TRUE;
		break;
	case PROP_SUPPRESSOR:
		self->suppressor = g_value_get_float (value);
		break;
	case PROP_CHAMBERED:
		self->chambered = g_value_get_boolean (value);
		self->stale = TRUE;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_firearm_component_class_init (LrgFirearmComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_firearm_component_dispose;
	object_class->finalize = lrg_firearm_component_finalize;
	object_class->get_property = lrg_firearm_component_get_property;
	object_class->set_property = lrg_firearm_component_set_property;
	component_class->fixed_update = lrg_firearm_component_fixed_update;
	component_class->world_exited = lrg_firearm_component_world_exited;

	/**
	 * LrgFirearmComponent:firearm:
	 *
	 * What gun it is: a name as for lrg_firearm_find(), or a *.firearm.yaml.
	 *
	 * Since: 0.52
	 */
	properties[PROP_FIREARM] = g_param_spec_string ("firearm", NULL, "Name or file of the gun", NULL, rw);
	/**
	 * LrgFirearmComponent:trigger:
	 *
	 * Whether a finger pulls it.
	 *
	 * Since: 0.52
	 */
	properties[PROP_TRIGGER] = g_param_spec_boolean ("trigger", NULL, "Whether the trigger is pulled", FALSE, rw);
	/**
	 * LrgFirearmComponent:hands:
	 *
	 * Whether hands do by themselves what lrg_action_get_remedy() says, while the trigger
	 * is let go: work a bolt, clear a jam, change the magazine.  Off: the game does it.
	 *
	 * Since: 0.52
	 */
	properties[PROP_HANDS] = g_param_spec_boolean ("hands", NULL, "Whether jams are cleared and magazines changed", TRUE, rw);
	/**
	 * LrgFirearmComponent:chambered:
	 *
	 * Whether it is ready to fire when the level begins.
	 *
	 * Since: 0.52
	 */
	properties[PROP_CHAMBERED] = g_param_spec_boolean ("chambered", NULL, "Whether a cartridge is in the chamber at first", TRUE, rw);
	/**
	 * LrgFirearmComponent:systems:
	 *
	 * Which systems this one has, whatever the level says.
	 *
	 * Since: 0.52
	 */
	properties[PROP_SYSTEMS] = g_param_spec_enum ("systems", NULL, "A list of systems", LRG_TYPE_FIREARM_PRESET, LRG_FIREARM_PRESET_UNSAID, rw);
	/**
	 * LrgFirearmComponent:suppressor:
	 *
	 * What a suppressor on the muzzle takes from the blast, in dB: some 30, 0 for none.  It
	 * also takes most of the flame and a fifth of the push.  The crack of a bullet that is
	 * faster than sound is not its business.
	 *
	 * Since: 0.52
	 */
	properties[PROP_SUPPRESSOR] = g_param_spec_float ("suppressor", NULL, "Suppressor, in dB", 0.0f, 50.0f, 0.0f, rw);
	/**
	 * LrgFirearmComponent:cartridge:
	 *
	 * What it is loaded with instead of the cartridge that its file names: a name as for
	 * lrg_cartridge_find().  One that does not go into its chamber is told of and left out.
	 *
	 * Since: 0.52
	 */
	properties[PROP_CARTRIDGE] = g_param_spec_string ("cartridge", NULL, "Name or file of another cartridge", NULL, rw);
	/**
	 * LrgFirearmComponent:bullet-grains:
	 *
	 * What its bullet weighs, in grains; 0 for as much as that of its cartridge.  Its speed
	 * follows, unless #LrgFirearmComponent:bullet-speed says it: lrg_cartridge_with_bullet().
	 *
	 * Since: 0.53
	 */
	properties[PROP_BULLET_GRAINS] = g_param_spec_float ("bullet-grains", NULL, "Weight of its bullet, in grains", 0.0f, 15432.0f, 0.0f, rw);
	/**
	 * LrgFirearmComponent:bullet-speed:
	 *
	 * How fast its bullet leaves the barrel that its cartridge was measured with, in m/s; 0 for
	 * what follows.  Out of this gun it is faster or slower, by the length of the barrel.
	 *
	 * Since: 0.53
	 */
	properties[PROP_BULLET_SPEED] = g_param_spec_float ("bullet-speed", NULL, "Speed out of a test barrel, in m/s", 0.0f, 2000.0f, 0.0f, rw);
	/**
	 * LrgFirearmComponent:apart:
	 *
	 * How far it is taken apart for cleaning: 0 whole, 1 in pieces.
	 *
	 * Since: 0.52
	 */
	properties[PROP_APART] = g_param_spec_float ("apart", NULL, "How far it is taken apart", 0.0f, 1.0f, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgFirearmComponent:rounds:
	 *
	 * Cartridges in it.
	 *
	 * Since: 0.52
	 */
	properties[PROP_ROUNDS] = g_param_spec_uint ("rounds", NULL, "Cartridges in it", 0, G_MAXUINT, 0, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgFirearmComponent:jam:
	 *
	 * What is wrong with it.
	 *
	 * Since: 0.52
	 */
	properties[PROP_JAM] = g_param_spec_enum ("jam", NULL, "What is wrong", LRG_TYPE_ACTION_JAM, LRG_ACTION_JAM_NONE, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgFirearmComponent::fired:
	 * @self: the gun
	 * @speed: m/s of the bullet
	 * @time: s of the level
	 *
	 * Since: 0.52
	 */
	signals[SIGNAL_FIRED] = g_signal_new ("fired", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
	/**
	 * LrgFirearmComponent::clicked:
	 * @self: the gun
	 *
	 * The hammer fell and nothing came.
	 *
	 * Since: 0.52
	 */
	signals[SIGNAL_CLICKED] = g_signal_new ("clicked", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * LrgFirearmComponent::thrown:
	 * @self: the gun
	 * @live: whether it was a cartridge and not an empty case
	 * @speed: m/s out of the port
	 *
	 * Since: 0.52
	 */
	signals[SIGNAL_THROWN] = g_signal_new ("thrown", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_BOOLEAN, G_TYPE_DOUBLE);
	/**
	 * LrgFirearmComponent::jammed:
	 * @self: the gun
	 * @jam: what is wrong
	 *
	 * Since: 0.52
	 */
	signals[SIGNAL_JAMMED] = g_signal_new ("jammed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_ACTION_JAM);
	/**
	 * LrgFirearmComponent::handled:
	 * @self: the gun
	 *
	 * Hands are done with what they were told.
	 *
	 * Since: 0.52
	 */
	signals[SIGNAL_HANDLED] = g_signal_new ("handled", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * LrgFirearmComponent::unlinked:
	 * @self: the gun
	 *
	 * An empty link of its belt has fallen out of the feed tray.
	 *
	 * Since: 0.55
	 */
	signals[SIGNAL_UNLINKED] = g_signal_new ("unlinked", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_firearm_component_init (LrgFirearmComponent *self)
{
	self->moves = g_array_new (FALSE, FALSE, sizeof (Moves));
	self->hands = self->chambered = TRUE;
	lrg_barrel_heat_init (&self->heat, AMBIENT);
	lrg_firearm_dirt_init (&self->dirt);
}

LrgFirearmComponent *
lrg_firearm_component_new (const gchar *firearm)
{
	return g_object_new (LRG_TYPE_FIREARM_COMPONENT, "firearm", firearm, NULL);
}
