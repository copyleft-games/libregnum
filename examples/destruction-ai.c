/* destruction-ai.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * AI that reacts to destruction. A walled compound: concrete wall
 * sections with one wooden door-wall in the south side, a guard hut and
 * three pieces of cover inside. Two attackers stand outside, three
 * defenders inside.
 *
 *   - The first attacker plans a breach (LrgBTBreach over
 *     lrg_breach_planner_plan()): straight ahead is concrete, the wooden
 *     door-wall a few metres to the side is far cheaper, the gate round
 *     the back is far away. The overlay shows every candidate with its
 *     cost and the chosen breach point. It then blows the door-wall open
 *     with charges queued into the destruction world.
 *   - The defenders hear the charges (LrgDestructionSense writes the
 *     threat to their blackboards; LrgBTHeardBlast raises the alert
 *     mark). The one hiding behind the door-wall loses its cover
 *     (LrgBTCoverIntact fails) and moves to the best cover left
 *     (lrg_destruction_sense_evaluate_cover()). The one in the hut
 *     leaves it when the blasts damage it (LrgBTIsUnsafe).
 *   - The second attacker waits on a line through the door-wall; when
 *     the wall changes state the sense raises its path-changed fact, it
 *     checks the opening with lrg_breach_planner_trace() and goes in.
 *
 * The walls are simple one-piece box destructibles defined in this file
 * (health = toughness x volume), so the example stays short; every
 * decision comes from the library's sense, planner and leaves.
 *
 * A second, small scene (--hole) shows what the AI sees of a real
 * fractured wall (LrgDestructibleMesh): two sight lines from a watcher
 * through the wall, a charge that blows a hole on one of them, and the
 * line through the hole turning clear while the wall's bounds box (drawn
 * as a wire frame) still spans it. The answers come from the wall's own
 * matter (lrg_destructible_get_occupancy() behind
 * lrg_destruction_sense_line_blocked() and _evaluate_cover()).
 *
 * Keys: R restarts, Space pauses, Esc quits.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

static const gchar *license_text =
	"destruction-ai - AI that reacts to destruction (libregnum example)\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published\n"
	"by the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n"
	"\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n"
	"\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define STEP          (1.0 / 60.0)
#define WALK_SPEED    (2.5)     /* m/s, everyone */
#define PLAN_SECONDS  (2.0f)    /* the attacker studies the wall this long */
#define HEARING       (30.0)    /* m */
#define N_DEFENDERS   (3)
#define N_ATTACKERS   (2)
#define N_SPOTS       (4)
#define MAX_FLASHES   (16)

/* ==========================================================================
 * Panel: a one-piece box destructible
 * ========================================================================== */

#define DEMO_TYPE_PANEL (demo_panel_get_type ())
G_DECLARE_FINAL_TYPE (DemoPanel, demo_panel, DEMO, PANEL, GObject)

struct _DemoPanel
{
	GObject                 parent_instance;

	gchar                  *id;
	gdouble                 lo[3];
	gdouble                 hi[3];
	LrgDestructionMaterial *material;
	gdouble                 health;
	gdouble                 max_health;
	LrgDestructibleState    state;
	gboolean                hollow;   /* drawn as a frame agents can stand in (the hut) */
};

static void demo_panel_destructible_init (LrgDestructibleInterface *iface);
static void demo_panel_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (DemoPanel, demo_panel, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, demo_panel_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE, demo_panel_destructible_init))

static void
demo_panel_finalize (GObject *object)
{
	DemoPanel *self = DEMO_PANEL (object);

	g_free (self->id);
	g_clear_object (&self->material);
	G_OBJECT_CLASS (demo_panel_parent_class)->finalize (object);
}

static void
demo_panel_class_init (DemoPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = demo_panel_finalize;
}

static void
demo_panel_init (DemoPanel *self)
{
}

/* demo_panel_new:
 * A box @lo .. @hi of a preset material, at full health. */
static DemoPanel *
demo_panel_new (const gchar *id,
                gdouble      x0,
                gdouble      y0,
                gdouble      z0,
                gdouble      x1,
                gdouble      y1,
                gdouble      z1,
                const gchar *material)
{
	DemoPanel *self = g_object_new (DEMO_TYPE_PANEL, NULL);

	self->id = g_strdup (id);
	self->lo[0] = x0; self->lo[1] = y0; self->lo[2] = z0;
	self->hi[0] = x1; self->hi[1] = y1; self->hi[2] = z1;
	self->material = lrg_destruction_material_new_preset (material, NULL);
	self->max_health = lrg_destruction_material_health_for_volume (self->material,
	                                                                (x1 - x0) * (y1 - y0) * (z1 - z0));
	self->health = self->max_health;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	return self;
}

static const gchar *
panel_get_id (LrgDestructible *d)
{
	return DEMO_PANEL (d)->id;
}

static LrgDestructionDimension
panel_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_3D;
}

static void
panel_get_bounds (LrgDestructible *d,
                  gdouble         *min,
                  gdouble         *max)
{
	DemoPanel *self = DEMO_PANEL (d);

	memcpy (min, self->lo, sizeof (self->lo));
	memcpy (max, self->hi, sizeof (self->hi));
}

static LrgDestructionMaterial *
panel_get_material (LrgDestructible *d)
{
	return DEMO_PANEL (d)->material;
}

static LrgDestructibleState
panel_get_state (LrgDestructible *d)
{
	return DEMO_PANEL (d)->state;
}

/* panel_apply_damage:
 * The event's energy where it meets the box (its centre pulled into the
 * box), scaled by the material, comes off the health; at zero the panel
 * is destroyed. */
static gboolean
panel_apply_damage (LrgDestructible       *d,
                    const LrgDamageEvent  *event,
                    LrgDamageResult       *result,
                    GError               **error)
{
	DemoPanel *self = DEMO_PANEL (d);
	gdouble    p[3];
	gdouble    damage;
	guint      k;

	if (self->state == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return TRUE;
	for (k = 0; k < 3; k++)
		p[k] = CLAMP (event->position[k], self->lo[k], self->hi[k]);
	damage = lrg_destruction_material_effective_damage (self->material, event->type,
	                                                    lrg_damage_event_energy_at (event, p));
	if (damage <= 0.0)
		return TRUE;

	result->energy_absorbed = MIN (damage, self->health);
	result->hit = TRUE;
	memcpy (result->hit_point, p, sizeof (p));
	result->hit_normal[1] = 1.0;
	self->health -= damage;
	if (self->health <= 0.0)
	{
		self->health = 0.0;
		self->state = LRG_DESTRUCTIBLE_STATE_DESTROYED;
		result->pieces_broken = 1;
		result->volume_removed = (self->hi[0] - self->lo[0]) * (self->hi[1] - self->lo[1]) *
		                         (self->hi[2] - self->lo[2]);
	}
	else
	{
		self->state = LRG_DESTRUCTIBLE_STATE_DAMAGED;
		result->pieces_damaged = 1;
	}
	return TRUE;
}

static void
panel_restore (LrgDestructible *d)
{
	DemoPanel *self = DEMO_PANEL (d);

	self->health = self->max_health;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
}

static void
demo_panel_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = panel_get_id;
	iface->get_dimension = panel_get_dimension;
	iface->get_bounds = panel_get_bounds;
	iface->get_material = panel_get_material;
	iface->get_state = panel_get_state;
	iface->apply_damage = panel_apply_damage;
	iface->restore = panel_restore;
}

static const gchar *
panel_state_id (LrgSimStateful *s)
{
	return DEMO_PANEL (s)->id;
}

static void
panel_save_state (LrgSimStateful *s,
                  LrgStateBuffer *b)
{
	lrg_state_buffer_write_double (b, DEMO_PANEL (s)->health);
	lrg_state_buffer_write_uint32 (b, (guint32) DEMO_PANEL (s)->state);
}

static gboolean
panel_load_state (LrgSimStateful  *s,
                  LrgStateBuffer  *b,
                  GError         **error)
{
	gdouble health = lrg_state_buffer_read_double (b);
	guint32 state = lrg_state_buffer_read_uint32 (b);

	if (!lrg_state_buffer_check (b, error))
		return FALSE;
	if (!isfinite (health) || state > LRG_DESTRUCTIBLE_STATE_DESTROYED)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT, "bad panel state");
		return FALSE;
	}
	DEMO_PANEL (s)->health = health;
	DEMO_PANEL (s)->state = (LrgDestructibleState) state;
	return TRUE;
}

static void
demo_panel_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = panel_state_id;
	iface->save_state = panel_save_state;
	iface->load_state = panel_load_state;
}

/* ==========================================================================
 * The scene
 * ========================================================================== */

typedef struct _Game Game;

/* a place to hide: behind which destructible, standing where */
typedef struct
{
	const gchar *cover_id;
	gdouble      position[3];
	gint         owner;        /* defender index, or -1 */
} Spot;

typedef struct
{
	Game           *game;
	guint           index;
	guint64         id;           /* its id in the sense */
	LrgBlackboard  *blackboard;
	LrgBTNode      *tree;
	gdouble         position[3];
	gdouble         target[3];
	gint            spot;         /* index into game->spots, or -1 */
	gboolean        alert;        /* this tick: heard a blast recently */
	gboolean        was_unsafe;   /* it left an unsafe place at least once */
	guint           relocations;
} Defender;

typedef struct
{
	Game           *game;
	guint           index;
	guint64         id;
	LrgBlackboard  *blackboard;
	LrgBTNode      *tree;
	LrgBTBreach    *breach;       /* the breacher's leaf (borrowed from the tree), or NULL */
	gdouble         position[3];
	gdouble         waypoints[4][3];
	guint           n_waypoints;
	guint           next_waypoint;
	gboolean        advancing;
	gboolean        arrived;
} Attacker;

/* one blast to draw (drawing only, never read by the simulation) */
typedef struct
{
	gdouble position[3];
	guint   age;       /* frames */
	gboolean live;
} Flash;

struct _Game
{
	LrgDestructionWorld *world;
	LrgDestructionSense *sense;
	GPtrArray           *panels;       /* DemoPanel, borrowed (the world owns them) */
	Spot                 spots[N_SPOTS];
	Defender             defenders[N_DEFENDERS];
	Attacker             attackers[N_ATTACKERS];
	LrgBreachAttacker    weapon;
	gdouble              goal[3];
	gdouble              around[5][3];  /* the walking path through the back gate */
	gdouble              around_length;
	guint                frame;
	Flash                flashes[MAX_FLASHES];
	guint                next_flash;
};

/* add_panel:
 * Adds a box to the world; the world keeps the only reference. */
static DemoPanel *
add_panel (Game        *g,
           const gchar *id,
           gdouble      x0,
           gdouble      y0,
           gdouble      z0,
           gdouble      x1,
           gdouble      y1,
           gdouble      z1,
           const gchar *material)
{
	g_autoptr(GError) error = NULL;
	DemoPanel *p = demo_panel_new (id, x0, y0, z0, x1, y1, z1, material);

	if (!lrg_destruction_world_add (g->world, LRG_DESTRUCTIBLE (p), &error))
		g_error ("add %s: %s", id, error->message);
	g_ptr_array_add (g->panels, p);
	g_object_unref (p);
	return p;
}

static void
set3 (gdouble *v,
      gdouble  x,
      gdouble  y,
      gdouble  z)
{
	v[0] = x;
	v[1] = y;
	v[2] = z;
}

static gdouble
distance3 (const gdouble *a,
           const gdouble *b)
{
	gdouble d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };

	return sqrt (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

/* move_towards:
 * Walks @position straight towards @target; TRUE when it is there. */
static gboolean
move_towards (gdouble       *position,
              const gdouble *target)
{
	gdouble d = distance3 (position, target);
	gdouble step = WALK_SPEED * STEP;
	guint   k;

	if (d <= step)
	{
		memcpy (position, target, sizeof (gdouble) * 3);
		return TRUE;
	}
	for (k = 0; k < 3; k++)
		position[k] += (target[k] - position[k]) / d * step;
	return FALSE;
}

/* ==========================================================================
 * Defenders
 * ========================================================================== */

/* defender_relocate:
 * Action: go to the best cover that is free. Every free spot whose cover
 * still stands is scored against where the last blast came from with
 * lrg_destruction_sense_evaluate_cover(); the best one becomes the
 * defender's registered cover (which also clears its cover-lost fact). */
static LrgBTStatus
defender_relocate (LrgBlackboard *blackboard,
                   gfloat         delta_time,
                   gpointer       user_data)
{
	Defender *d = user_data;
	Game     *g = d->game;
	gdouble   threat[3];
	gdouble   best_score = -1.0;
	gint      best = -1;
	guint     i;

	/* where the danger is: the last blast heard, else the attackers' side */
	if (lrg_blackboard_get_int (blackboard, LRG_DESTRUCTION_KEY_BLAST_KIND, -1) >= 0)
		set3 (threat, lrg_blackboard_get_float (blackboard, LRG_DESTRUCTION_KEY_BLAST_X, 0.0f), 1.0,
		      lrg_blackboard_get_float (blackboard, LRG_DESTRUCTION_KEY_BLAST_Z, 0.0f));
	else
		set3 (threat, 0.0, 1.0, 13.0);

	for (i = 0; i < N_SPOTS; i++)
	{
		const Spot      *s = &g->spots[i];
		LrgDestructible *cover = lrg_destruction_world_lookup (g->world, s->cover_id);
		gdouble          chest[3];
		gdouble          score;

		if ((s->owner >= 0 && s->owner != (gint) d->index) || cover == NULL ||
		    lrg_destructible_get_state (cover) == LRG_DESTRUCTIBLE_STATE_DESTROYED)
			continue;
		set3 (chest, s->position[0], 0.6, s->position[2]);
		threat[1] = 0.6;
		score = lrg_destruction_sense_evaluate_cover (g->sense, chest, threat, NULL, NULL);
		if (score > best_score)
		{
			best_score = score;
			best = (gint) i;
		}
	}
	if (best < 0)
		return LRG_BT_STATUS_FAILURE;   /* nowhere to go: stay */
	if (best == d->spot)
		return LRG_BT_STATUS_SUCCESS;   /* already going there */

	if (d->spot >= 0)
		g->spots[d->spot].owner = -1;
	d->spot = best;
	g->spots[best].owner = (gint) d->index;
	memcpy (d->target, g->spots[best].position, sizeof (d->target));
	lrg_destruction_sense_set_cover (g->sense, d->id, g->spots[best].cover_id, g->spots[best].position);
	d->relocations++;
	return LRG_BT_STATUS_SUCCESS;
}

/* defender_note_unsafe:
 * Action: remembers that this defender was told to leave (for the HUD
 * and the self-test), then relocates. */
static LrgBTStatus
defender_flee (LrgBlackboard *blackboard,
               gfloat         delta_time,
               gpointer       user_data)
{
	Defender *d = user_data;

	d->was_unsafe = TRUE;
	return defender_relocate (blackboard, delta_time, user_data);
}

static LrgBTStatus
defender_alert (LrgBlackboard *blackboard,
                gfloat         delta_time,
                gpointer       user_data)
{
	((Defender *) user_data)->alert = TRUE;
	return LRG_BT_STATUS_SUCCESS;
}

/* add_child:
 * Adds a node to a composite and drops our reference. */
static void
add_child (gpointer composite,
           gpointer child)
{
	lrg_bt_composite_add_child (LRG_BT_COMPOSITE (composite), LRG_BT_NODE (child));
	g_object_unref (child);
}

/* pair:
 * A sequence of a condition and an action. */
static LrgBTNode *
pair (gpointer condition,
      gpointer action)
{
	LrgBTSequence *seq = lrg_bt_sequence_new ();

	add_child (seq, condition);
	add_child (seq, action);
	return LRG_BT_NODE (seq);
}

/* defender_tree:
 *
 *   selector
 *     sequence  [is_unsafe]              -> flee to cover outside
 *     sequence  [not cover_intact]       -> relocate to the best cover left
 *     sequence  [heard_blast >= 0.2]     -> alert
 *
 * The first two also run for a defender without cover, which sends it
 * to one. */
static LrgBTNode *
defender_tree (Defender *d)
{
	LrgBTSelector *root = lrg_bt_selector_new ();
	LrgBTNode     *intact = LRG_BT_NODE (lrg_bt_cover_intact_new ());
	LrgBTInverter *exposed = lrg_bt_inverter_new (intact);

	g_object_unref (intact);
	add_child (root, pair (lrg_bt_is_unsafe_new (), lrg_bt_action_new (defender_flee, d, NULL)));
	add_child (root, pair (exposed, lrg_bt_action_new (defender_relocate, d, NULL)));
	add_child (root, pair (lrg_bt_heard_blast_new (0.2f), lrg_bt_action_new (defender_alert, d, NULL)));
	return LRG_BT_NODE (root);
}

/* ==========================================================================
 * Attackers
 * ========================================================================== */

static gboolean
way_is_open (LrgBlackboard *blackboard,
             gpointer       user_data)
{
	return ((Attacker *) user_data)->advancing;
}

/* breacher_advance:
 * Action after a successful breach: through the opening, then the goal. */
static LrgBTStatus
breacher_advance (LrgBlackboard *blackboard,
                  gfloat         delta_time,
                  gpointer       user_data)
{
	Attacker *a = user_data;

	if (!a->advancing)
	{
		gdouble via[3];

		a->n_waypoints = 0;
		if (lrg_bt_destruction_get_vector (blackboard, LRG_BREACH_KEY_VIA, via))
			set3 (a->waypoints[a->n_waypoints++], via[0], 0.0, via[2]);
		memcpy (a->waypoints[a->n_waypoints++], a->game->goal, sizeof (gdouble) * 3);
		a->next_waypoint = 0;
		a->advancing = TRUE;
	}
	return LRG_BT_STATUS_SUCCESS;
}

/* breacher_walk_round:
 * Fallback when the breach action fails (walking is quicker, or the
 * weapon cannot open anything): the path through the back gate. */
static LrgBTStatus
breacher_walk_round (LrgBlackboard *blackboard,
                     gfloat         delta_time,
                     gpointer       user_data)
{
	Attacker *a = user_data;
	guint     i;

	if (!a->advancing)
	{
		a->n_waypoints = 0;
		for (i = 1; i < 5 && a->n_waypoints < 4; i++)
			memcpy (a->waypoints[a->n_waypoints++], a->game->around[i], sizeof (gdouble) * 3);
		a->next_waypoint = 0;
		a->advancing = TRUE;
	}
	return LRG_BT_STATUS_SUCCESS;
}

/* breacher_tree:
 *
 *   selector
 *     sequence  [way open]  -> (walking: nothing to decide)
 *     sequence  wait 2 s, breach, advance
 *     walk round
 */
static LrgBTNode *
breacher_tree (Attacker *a)
{
	LrgBTSelector *root = lrg_bt_selector_new ();
	LrgBTSequence *assault = lrg_bt_sequence_new ();
	LrgBTBreach   *breach = lrg_bt_breach_new ();

	a->breach = breach;   /* the tree keeps it alive */
	add_child (root, lrg_bt_condition_new (way_is_open, a, NULL));
	add_child (assault, lrg_bt_wait_new (PLAN_SECONDS));
	add_child (assault, breach);
	add_child (assault, lrg_bt_action_new (breacher_advance, a, NULL));
	add_child (root, assault);
	add_child (root, lrg_bt_action_new (breacher_walk_round, a, NULL));
	return LRG_BT_NODE (root);
}

static gboolean
path_changed (LrgBlackboard *blackboard,
              gpointer       user_data)
{
	return lrg_blackboard_get_bool (blackboard, LRG_DESTRUCTION_KEY_PATH_CHANGED, FALSE);
}

/* follower_take_opening:
 * Action when something on the follower's line changed: if it left an
 * opening (the changed destructible is destroyed and the way to its
 * middle and on to the goal is clear of standing destructibles), go
 * through it. Either way the goal is set again, which re-arms the
 * path-changed fact. */
static LrgBTStatus
follower_take_opening (LrgBlackboard *blackboard,
                       gfloat         delta_time,
                       gpointer       user_data)
{
	Attacker        *a = user_data;
	Game            *g = a->game;
	const gchar     *id = lrg_blackboard_get_string (blackboard, LRG_DESTRUCTION_KEY_PATH_CHANGED_ID);
	LrgDestructible *changed = id != NULL ? lrg_destruction_world_lookup (g->world, id) : NULL;

	if (!a->advancing && changed != NULL &&
	    lrg_destructible_get_state (changed) == LRG_DESTRUCTIBLE_STATE_DESTROYED)
	{
		gdouble lo[3];
		gdouble hi[3];
		gdouble opening[3];
		gdouble from[3];
		gdouble to[3];

		lrg_destructible_get_bounds (changed, lo, hi);
		set3 (opening, 0.5 * (lo[0] + hi[0]), 1.0, 0.5 * (lo[2] + hi[2]));
		set3 (from, a->position[0], 1.0, a->position[2]);
		set3 (to, g->goal[0], 1.0, g->goal[2]);
		if (lrg_breach_planner_trace (g->world, from, opening, g->weapon.corridor_radius, NULL, 0) == 0 &&
		    lrg_breach_planner_trace (g->world, opening, to, g->weapon.corridor_radius, NULL, 0) == 0)
		{
			set3 (a->waypoints[0], opening[0], 0.0, opening[2]);
			memcpy (a->waypoints[1], g->goal, sizeof (gdouble) * 3);
			/* stop beside the breacher, not on it */
			a->waypoints[1][0] += 3.0;
			a->waypoints[1][2] += 2.5;
			a->n_waypoints = 2;
			a->next_waypoint = 0;
			a->advancing = TRUE;
		}
	}
	lrg_destruction_sense_set_agent_goal (g->sense, a->id, g->goal);
	return LRG_BT_STATUS_SUCCESS;
}

static LrgBTNode *
follower_tree (Attacker *a)
{
	return pair (lrg_bt_condition_new (path_changed, a, NULL),
	             lrg_bt_action_new (follower_take_opening, a, NULL));
}

/* ==========================================================================
 * Setting up, stepping, tearing down
 * ========================================================================== */

/* on_event_applied:
 * Remembers where a blast went off, for drawing only. */
static void
on_event_applied (LrgDestructionWorld  *world,
                  const LrgDamageEvent *event,
                  guint                 changed,
                  gpointer              user_data)
{
	Game  *g = user_data;
	Flash *f = &g->flashes[g->next_flash];

	memcpy (f->position, event->position, sizeof (f->position));
	f->age = 0;
	f->live = TRUE;
	g->next_flash = (g->next_flash + 1) % MAX_FLASHES;
}

static void
game_init (Game *g)
{
	static const gdouble defender_start[N_DEFENDERS][3] = {
		{ 4.0, 0.0, 5.0 },     /* behind the wooden door-wall */
		{ 1.0, 0.0, -1.8 },    /* behind block-b */
		{ 6.5, 0.0, 4.0 },     /* in the hut */
	};
	static const gdouble attacker_start[N_ATTACKERS][3] = {
		{ -2.0, 0.0, 13.0 },   /* straight ahead: concrete */
		{ 9.5, 0.0, 13.3 },    /* its line to the goal runs through the door-wall */
	};
	guint i;

	memset (g, 0, sizeof (*g));
	g->world = lrg_destruction_world_new ();
	g->panels = g_ptr_array_new ();

	/* the compound: x -8 .. 8, z -6 .. 6.4, walls 0.4 m thick, 2.5 m high.
	 * South side (towards the attackers): concrete, the wooden door-wall,
	 * concrete. The north side has an open gate between x -2 and 2. */
	add_panel (g, "south-west", -8.0, 0.0, 6.0, -3.0, 2.5, 6.4, "concrete");
	add_panel (g, "south-mid", -3.0, 0.0, 6.0, 2.0, 2.5, 6.4, "concrete");
	add_panel (g, "door-wall", 2.0, 0.0, 6.0, 6.0, 2.5, 6.4, "wood");
	add_panel (g, "south-east", 6.0, 0.0, 6.0, 8.4, 2.5, 6.4, "concrete");
	add_panel (g, "east", 8.0, 0.0, -6.0, 8.4, 2.5, 6.0, "concrete");
	add_panel (g, "west", -8.4, 0.0, -6.0, -8.0, 2.5, 6.4, "concrete");
	add_panel (g, "north-west", -8.4, 0.0, -6.4, -2.0, 2.5, -6.0, "concrete");
	add_panel (g, "north-east", 2.0, 0.0, -6.4, 8.4, 2.5, -6.0, "concrete");
	/* cover inside */
	add_panel (g, "block-a", -5.0, 0.0, 1.0, -3.0, 1.2, 2.2, "concrete");
	add_panel (g, "block-b", 0.0, 0.0, -1.0, 2.0, 1.2, -0.5, "concrete");
	add_panel (g, "crate", -6.5, 0.0, -2.2, -5.0, 1.2, -1.2, "wood");
	/* the guard hut beside the door-wall: a structure agents stand in */
	add_panel (g, "hut", 5.0, 0.0, 2.5, 7.8, 2.5, 5.5, "concrete")->hollow = TRUE;

	/* hiding places, each on the far side of its cover from the door-wall */
	g->spots[0].cover_id = "door-wall";
	set3 (g->spots[0].position, 4.0, 0.0, 5.0);
	g->spots[1].cover_id = "block-b";
	set3 (g->spots[1].position, 1.0, 0.0, -1.8);
	g->spots[2].cover_id = "block-a";
	set3 (g->spots[2].position, -4.8, 0.0, 0.2);
	g->spots[3].cover_id = "crate";
	set3 (g->spots[3].position, -6.4, 0.0, -3.0);
	for (i = 0; i < N_SPOTS; i++)
		g->spots[i].owner = -1;

	/* the sense: one charge of the attackers' weapon is as loud as it gets */
	g->sense = g_object_new (LRG_TYPE_DESTRUCTION_SENSE, "world", g->world,
	                         "reference-energy", 6.0e4, "threat-decay", 0.2, NULL);
	g_signal_connect (g->world, "event-applied", G_CALLBACK (on_event_applied), g);

	/* the weapon: 60 kJ blast charges, 2.5 m reach, two a second; the
	 * planner may look 8 m to either side of the straight line */
	{
		g_autoptr(LrgBreachAttacker) w = lrg_breach_attacker_new (LRG_DAMAGE_KIND_EXPLOSION,
		                                                          LRG_DAMAGE_TYPE_BLAST, 6.0e4, 2.5, 2.0);

		g->weapon = *w;
		g->weapon.walk_speed = WALK_SPEED;
		g->weapon.detour = 8.0;
		g->weapon.instigator = 11;
	}
	set3 (g->goal, -2.0, 0.0, 0.0);

	/* the way round, as a pathfinder would return it: east of the
	 * compound, in through the north gate */
	set3 (g->around[0], attacker_start[0][0], 0.0, attacker_start[0][2]);
	set3 (g->around[1], 10.5, 0.0, 8.5);
	set3 (g->around[2], 10.5, 0.0, -8.5);
	set3 (g->around[3], 0.0, 0.0, -8.5);
	set3 (g->around[4], g->goal[0], 0.0, g->goal[2]);
	for (i = 0; i + 1 < 5; i++)
		g->around_length += distance3 (g->around[i], g->around[i + 1]);

	for (i = 0; i < N_DEFENDERS; i++)
	{
		Defender *d = &g->defenders[i];

		d->game = g;
		d->index = i;
		d->id = 1 + i;
		d->blackboard = lrg_blackboard_new ();
		memcpy (d->position, defender_start[i], sizeof (d->position));
		memcpy (d->target, defender_start[i], sizeof (d->target));
		d->spot = -1;
		lrg_destruction_sense_add_agent (g->sense, d->id, d->blackboard, HEARING, NULL);
		lrg_destruction_sense_set_agent_position (g->sense, d->id, d->position);
		d->tree = defender_tree (d);
	}
	/* two start behind cover; the third stands in the hut (its cover
	 * until the sense says the hut is unsafe) */
	g->defenders[0].spot = 0;
	g->spots[0].owner = 0;
	lrg_destruction_sense_set_cover (g->sense, 1, "door-wall", g->spots[0].position);
	g->defenders[1].spot = 1;
	g->spots[1].owner = 1;
	lrg_destruction_sense_set_cover (g->sense, 2, "block-b", g->spots[1].position);
	lrg_destruction_sense_set_cover (g->sense, 3, "hut", defender_start[2]);

	for (i = 0; i < N_ATTACKERS; i++)
	{
		Attacker *a = &g->attackers[i];
		gdouble   chest[3];
		gdouble   goal[3];

		a->game = g;
		a->index = i;
		a->id = 11 + i;
		a->blackboard = lrg_blackboard_new ();
		memcpy (a->position, attacker_start[i], sizeof (a->position));
		lrg_destruction_sense_add_agent (g->sense, a->id, a->blackboard, HEARING, NULL);
		set3 (chest, a->position[0], 1.0, a->position[2]);
		set3 (goal, g->goal[0], 1.0, g->goal[2]);
		lrg_destruction_sense_set_agent_position (g->sense, a->id, chest);
		lrg_destruction_sense_set_agent_goal (g->sense, a->id, goal);
		if (i == 0)
		{
			/* everything the breach action reads */
			lrg_blackboard_set_object (a->blackboard, LRG_BREACH_KEY_WORLD, G_OBJECT (g->world));
			lrg_bt_destruction_set_vector (a->blackboard, LRG_BREACH_KEY_START, chest);
			lrg_bt_destruction_set_vector (a->blackboard, LRG_BREACH_KEY_GOAL, goal);
			lrg_bt_destruction_set_attacker (a->blackboard, &g->weapon);
			lrg_blackboard_set_float (a->blackboard, LRG_BREACH_KEY_AROUND_LENGTH, (gfloat) g->around_length);
			a->tree = breacher_tree (a);
		}
		else
			a->tree = follower_tree (a);
	}

	/* a first sense step publishes everybody's baseline facts (cover
	 * standing, safe, calm), so the trees' first tick reads real values */
	lrg_destruction_sense_step (g->sense, 0.0);
}

static void
game_clear (Game *g)
{
	guint i;

	for (i = 0; i < N_DEFENDERS; i++)
	{
		g_clear_object (&g->defenders[i].tree);
		g_clear_object (&g->defenders[i].blackboard);
	}
	for (i = 0; i < N_ATTACKERS; i++)
	{
		g_clear_object (&g->attackers[i].tree);
		g_clear_object (&g->attackers[i].blackboard);
	}
	g_clear_object (&g->sense);
	if (g->world != NULL)
		g_signal_handlers_disconnect_by_data (g->world, g);
	g_clear_object (&g->world);
	g_clear_pointer (&g->panels, g_ptr_array_unref);
}

/* game_step:
 * One fixed step. The order matters and is always the same: the trees
 * think (and may queue damage), the world applies it, the sense turns
 * what happened into facts for the next tick's thinking, bodies move. */
static void
game_step (Game *g)
{
	guint i;

	for (i = 0; i < N_ATTACKERS; i++)
	{
		Attacker *a = &g->attackers[i];

		if (!a->arrived)
			lrg_bt_node_tick (a->tree, a->blackboard, (gfloat) STEP);
	}
	for (i = 0; i < N_DEFENDERS; i++)
	{
		Defender *d = &g->defenders[i];

		d->alert = FALSE;
		lrg_bt_node_tick (d->tree, d->blackboard, (gfloat) STEP);
	}

	lrg_destruction_world_step (g->world, STEP);
	lrg_destruction_sense_step (g->sense, STEP);

	for (i = 0; i < N_ATTACKERS; i++)
	{
		Attacker *a = &g->attackers[i];
		gdouble   chest[3];

		if (a->advancing && !a->arrived && move_towards (a->position, a->waypoints[a->next_waypoint]))
		{
			a->next_waypoint++;
			if (a->next_waypoint >= a->n_waypoints)
				a->arrived = TRUE;
		}
		set3 (chest, a->position[0], 1.0, a->position[2]);
		lrg_destruction_sense_set_agent_position (g->sense, a->id, chest);
	}
	for (i = 0; i < N_DEFENDERS; i++)
	{
		Defender *d = &g->defenders[i];
		gdouble   chest[3];

		move_towards (d->position, d->target);
		set3 (chest, d->position[0], 1.0, d->position[2]);
		lrg_destruction_sense_set_agent_position (g->sense, d->id, chest);
	}
	for (i = 0; i < MAX_FLASHES; i++)
	{
		if (g->flashes[i].live && ++g->flashes[i].age > 45)
			g->flashes[i].live = FALSE;
	}
	g->frame++;
}

/* game_checksum:
 * The simulation state that matters, for the self-test's determinism
 * check: the world, the sense and where everybody is. */
static guint64
game_checksum (Game *g)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();
	guint i;
	guint k;

	lrg_state_buffer_write_uint64 (b, lrg_destruction_world_checksum (g->world));
	lrg_state_buffer_write_uint64 (b, lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (g->sense)));
	for (i = 0; i < N_DEFENDERS; i++)
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (b, g->defenders[i].position[k]);
	for (i = 0; i < N_ATTACKERS; i++)
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (b, g->attackers[i].position[k]);
	return lrg_state_buffer_checksum (b);
}

/* ==========================================================================
 * Self-test
 * ========================================================================== */

#define CHECK(condition, message) \
	G_STMT_START { \
		if (!(condition)) \
		{ \
			g_printerr ("self-test: %s\n", message); \
			failed = TRUE; \
		} \
	} G_STMT_END

/* the hole scene's own checks, defined with that scene below */
static gboolean hole_self_test (void);

static gint
self_test (void)
{
	Game     one;
	Game     two;
	gboolean failed = FALSE;
	gboolean d2_heard = FALSE;
	gboolean d3_unsafe_seen = FALSE;
	guint    t;
	const LrgBreachPlan *plan;

	game_init (&one);
	game_init (&two);
	for (t = 0; t < 1500; t++)
	{
		game_step (&one);
		game_step (&two);
		if (lrg_blackboard_get_float (one.defenders[1].blackboard, LRG_DESTRUCTION_KEY_THREAT, 0.0f) > 0.2f)
			d2_heard = TRUE;
		if (lrg_blackboard_get_bool (one.defenders[2].blackboard, LRG_DESTRUCTION_KEY_UNSAFE, FALSE))
			d3_unsafe_seen = TRUE;
		if (game_checksum (&one) != game_checksum (&two))
		{
			g_printerr ("self-test: two runs differ at step %u\n", t);
			failed = TRUE;
			break;
		}
	}

	plan = lrg_bt_breach_get_plan (one.attackers[0].breach);
	CHECK (plan != NULL && plan->decision == LRG_BREACH_DECISION_BREACH, "the breacher did not plan a breach");
	CHECK (plan != NULL && g_strcmp0 (plan->obstacle_id, "door-wall") == 0,
	       "the planner did not choose the wooden door-wall");
	CHECK (lrg_destructible_get_state (lrg_destruction_world_lookup (one.world, "door-wall")) ==
	       LRG_DESTRUCTIBLE_STATE_DESTROYED, "the door-wall still stands");
	CHECK (lrg_destructible_get_state (lrg_destruction_world_lookup (one.world, "south-mid")) !=
	       LRG_DESTRUCTIBLE_STATE_DESTROYED, "the concrete wall was destroyed");
	CHECK (plan != NULL && lrg_bt_breach_get_hits_fired (one.attackers[0].breach) == plan->hits,
	       "the breach took a different number of hits than planned");
	CHECK (one.attackers[0].arrived, "the breacher did not reach the goal");
	CHECK (one.attackers[1].arrived, "the follower did not take the opening");
	CHECK (d2_heard, "the defender behind block-b never heard a blast");
	/* the hut is hit by the first charge, the door-wall falls with the
	 * last: the hut's defender gets the better cover (block-a), the
	 * door-wall's the crate */
	CHECK (one.defenders[0].spot == 3 && distance3 (one.defenders[0].position, one.spots[3].position) < 0.01,
	       "the defender behind the door-wall did not relocate to the crate");
	CHECK (!lrg_blackboard_get_bool (one.defenders[0].blackboard, LRG_DESTRUCTION_KEY_COVER_LOST, TRUE),
	       "the relocated defender still counts its cover as lost");
	CHECK (d3_unsafe_seen && one.defenders[2].was_unsafe, "the defender in the hut was never told it is unsafe");
	CHECK (one.defenders[2].spot == 2 &&
	       !lrg_blackboard_get_bool (one.defenders[2].blackboard, LRG_DESTRUCTION_KEY_UNSAFE, TRUE),
	       "the defender in the hut did not leave it for block-a");
	CHECK (one.defenders[1].spot == 1 && one.defenders[1].relocations == 0,
	       "the defender behind block-b moved though its cover stands");

	game_clear (&one);
	game_clear (&two);
	if (!hole_self_test ())
		failed = TRUE;
	if (failed)
		return 1;
	g_print ("self-test: ok\n");
	return 0;
}

/* ==========================================================================
 * The hole scene: lines of sight through a real fractured wall
 * ========================================================================== */

#define HOLE_BLAST_STEP (90)    /* the charge goes off after 1.5 s */
#define HOLE_LINES      (2)

typedef struct
{
	LrgDestructionWorld *world;
	LrgDestructionSense *sense;
	LrgDestructibleMesh *wall;      /* owned by the world */
	gdouble              watcher[3];
	gdouble              targets[HOLE_LINES][3];
	gdouble              charge[3];
	guint                step;
	gboolean             blown;
	/* what the sense says now, per line */
	gboolean             blocked[HOLE_LINES];
	gdouble              hit_t[HOLE_LINES];
	gdouble              cover[HOLE_LINES];
} HoleScene;

/* hole_look:
 * Asks the sense about every line: blocked or clear, how good the cover
 * at the target is, and (from the wall itself) where the line meets
 * matter. */
static void
hole_look (HoleScene *h)
{
	guint i;

	for (i = 0; i < HOLE_LINES; i++)
	{
		h->blocked[i] = lrg_destruction_sense_line_blocked (h->sense, h->watcher, h->targets[i]);
		h->cover[i] = lrg_destruction_sense_evaluate_cover (h->sense, h->targets[i], h->watcher, NULL, NULL);
		h->hit_t[i] = 0.0;
		lrg_destructible_segment_blocked (LRG_DESTRUCTIBLE (h->wall), h->watcher, h->targets[i], 0.0, &h->hit_t[i]);
	}
}

static void
hole_init (HoleScene *h)
{
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	g_autoptr(LrgFracture)            f = lrg_fracture_new ();
	const gfloat                      half[3] = { 3.0f, 1.5f, 0.15f };
	const guint8                      face[4] = { 168, 92, 70, 255 };
	const guint8                      inside[4] = { 110, 58, 46, 255 };
	gfloat                            at[16];

	memset (h, 0, sizeof (*h));
	h->world = lrg_destruction_world_new ();
	h->sense = lrg_destruction_sense_new (h->world);

	/* a brick wall 6 m wide, 3 m high and 0.3 m thick along X at z = 0 */
	lrg_fracture_set_box (f, half, NULL);
	g_object_set (f, "chunk-count", 72u, "seed", 7u, "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.35f, NULL);
	lrg_fracture_build (f, NULL);
	h->wall = lrg_destructible_mesh_new ("wall");
	lrg_math3d_identity (at);
	at[13] = 1.5f;
	lrg_destructible_mesh_add_part (h->wall, f, brick, at, NULL);
	lrg_destructible_mesh_set_colors (h->wall, 0, face, inside);
	lrg_destructible_mesh_prepare (h->wall, NULL);
	lrg_destruction_world_add (h->world, LRG_DESTRUCTIBLE (h->wall), NULL);
	g_object_unref (h->wall);

	/* the watcher in front, one target straight behind the wall's middle
	 * and one behind its right part */
	set3 (h->watcher, 0.0, 1.5, 5.0);
	set3 (h->targets[0], 0.0, 1.5, -5.0);
	set3 (h->targets[1], 4.2, 1.5, -5.0);
	set3 (h->charge, 0.0, 1.5, 0.0);
	hole_look (h);
}

static void
hole_clear (HoleScene *h)
{
	g_clear_object (&h->sense);
	g_clear_object (&h->world);
}

/* hole_step:
 * One fixed step: the charge at its time (queued, applied by the world's
 * step), then the sense and the lines. */
static void
hole_step (HoleScene *h)
{
	if (h->step == HOLE_BLAST_STEP)
	{
		g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_explosion (h->charge, 0.9, 1.0e8);

		lrg_destruction_world_queue_damage (h->world, e, NULL);
		h->blown = TRUE;
	}
	lrg_destruction_world_step (h->world, STEP);
	lrg_destruction_sense_step (h->sense, STEP);
	hole_look (h);
	h->step++;
}

/* hole_self_test:
 * The scene headless, twice: both lines blocked before the charge, the
 * line through the hole clear after it though the bounds still span it,
 * the other line still blocked, and both runs agree. */
static gboolean
hole_self_test (void)
{
	HoleScene one;
	HoleScene two;
	gboolean  failed = FALSE;
	gdouble   lo[3];
	gdouble   hi[3];
	guint     t;

	hole_init (&one);
	hole_init (&two);
	CHECK (one.blocked[0] && one.blocked[1], "hole scene: a line through the intact wall is not blocked");
	CHECK (one.cover[0] > 0.0 && one.cover[1] > 0.0, "hole scene: the intact wall is no cover");
	for (t = 0; t < HOLE_BLAST_STEP + 30; t++)
	{
		hole_step (&one);
		hole_step (&two);
		if (one.blocked[0] != two.blocked[0] || one.blocked[1] != two.blocked[1] ||
		    one.hit_t[0] != two.hit_t[0] || one.hit_t[1] != two.hit_t[1] ||
		    one.cover[0] != two.cover[0] || one.cover[1] != two.cover[1])
		{
			g_printerr ("self-test: hole scene: two runs differ at step %u\n", t);
			failed = TRUE;
			break;
		}
	}
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (one.wall), lo, hi);
	CHECK (lo[0] < -1.0 && hi[0] > 1.0 && lo[1] < 1.0 && hi[1] > 2.0,
	       "hole scene: the wall's bounds no longer span the hole");
	CHECK (lrg_destructible_get_state (LRG_DESTRUCTIBLE (one.wall)) == LRG_DESTRUCTIBLE_STATE_BROKEN,
	       "hole scene: the wall is not broken (or is gone)");
	CHECK (!one.blocked[0], "hole scene: the line through the hole is still blocked");
	CHECK (one.cover[0] == 0.0, "hole scene: the position behind the hole still counts as covered");
	CHECK (one.blocked[1], "hole scene: the line through the standing wall is clear");
	CHECK (one.cover[1] > 0.0, "hole scene: the standing wall is no cover");
	hole_clear (&one);
	hole_clear (&two);
	return !failed;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

static const Color col_attacker = { 214, 64, 54, 255 };
static const Color col_defender = { 58, 120, 214, 255 };
static const Color col_concrete = { 150, 150, 143, 255 };
static const Color col_wood     = { 150, 104, 60, 255 };
static const Color col_unsafe   = { 240, 140, 30, 255 };
static const Color col_plan     = { 250, 214, 60, 255 };
static const Color col_cover    = { 80, 220, 220, 255 };
static const Color col_around   = { 120, 150, 255, 255 };

static Vector3
v3 (const gdouble *p)
{
	Vector3 v = { (float) p[0], (float) p[1], (float) p[2] };

	return v;
}

/* draw_tube:
 * A line thick enough to see from above. */
static void
draw_tube (const gdouble *a,
           const gdouble *b,
           gfloat         radius,
           Color          color)
{
	DrawCylinderEx (v3 (a), v3 (b), radius, radius, 6, color);
}

/* draw_ring:
 * A flat circle on the ground. */
static void
draw_ring (const gdouble *centre,
           gfloat         radius,
           Color          color)
{
	Vector3 c = { (float) centre[0], 0.06f, (float) centre[2] };
	Vector3 axis = { 1.0f, 0.0f, 0.0f };

	DrawCircle3D (c, radius, axis, 90.0f, color);
	DrawCircle3D (c, radius * 0.985f, axis, 90.0f, color);
	DrawCircle3D (c, radius * 0.97f, axis, 90.0f, color);
}

/* draw_panel:
 * A wall section: solid while it stands (darker when damaged), rubble
 * once destroyed; the hut as a frame with a roof. */
static void
draw_panel (const DemoPanel *p,
            gboolean         unsafe)
{
	gboolean wood = g_strcmp0 (lrg_destruction_material_get_name (p->material), "wood") == 0;
	Color    base = wood ? col_wood : col_concrete;
	Vector3  centre = { (float) (0.5 * (p->lo[0] + p->hi[0])), (float) (0.5 * (p->lo[1] + p->hi[1])),
	                    (float) (0.5 * (p->lo[2] + p->hi[2])) };
	Vector3  size = { (float) (p->hi[0] - p->lo[0]), (float) (p->hi[1] - p->lo[1]),
	                  (float) (p->hi[2] - p->lo[2]) };
	guint    i;

	if (p->state == LRG_DESTRUCTIBLE_STATE_DESTROYED)
	{
		/* rubble: a fixed scatter of low pieces over the footprint */
		for (i = 0; i < 14; i++)
		{
			gfloat  fx = (gfloat) ((i * 37u) % 100u) / 100.0f - 0.5f;
			gfloat  fz = (gfloat) ((i * 61u + 13u) % 100u) / 100.0f - 0.5f;
			gfloat  s = 0.18f + (gfloat) ((i * 17u) % 10u) * 0.03f;
			Vector3 c = { centre.x + fx * (size.x + 0.8f), s * 0.5f, centre.z + fz * (size.z + 1.6f) };

			DrawCube (c, s * 1.6f, s, s * 1.2f, ColorBrightness (base, -0.35f));
		}
		return;
	}
	if (p->state != LRG_DESTRUCTIBLE_STATE_INTACT)
		base = ColorBrightness (base, -0.3f);

	if (p->hollow)
	{
		Vector3 roof = { centre.x, (float) p->hi[1], centre.z };

		DrawCubeWiresV (centre, size, unsafe ? col_unsafe : base);
		DrawCube (roof, size.x, 0.08f, size.z, Fade (unsafe ? col_unsafe : base, 0.35f));
		for (i = 0; i < 4; i++)
		{
			Vector3 post = { (float) (i & 1 ? p->hi[0] : p->lo[0]), centre.y,
			                 (float) (i & 2 ? p->hi[2] : p->lo[2]) };

			DrawCube (post, 0.2f, size.y, 0.2f, unsafe ? col_unsafe : base);
		}
		return;
	}
	DrawCubeV (centre, size, base);
	DrawCubeWiresV (centre, size, ColorBrightness (base, -0.5f));
}

static void
draw_agent (const gdouble *position,
            Color          color)
{
	Vector3 feet = { (float) position[0], 0.35f, (float) position[2] };
	Vector3 head = { (float) position[0], 1.45f, (float) position[2] };

	Vector3 ground = { (float) position[0], 0.03f, (float) position[2] };
	Vector3 axis = { 1.0f, 0.0f, 0.0f };

	/* a dark disc under the feet reads as a shadow from above */
	DrawCylinder (ground, 0.55f, 0.55f, 0.02f, 16, (Color) { 0, 0, 0, 90 });
	DrawCircle3D (ground, 0.55f, axis, 90.0f, ColorBrightness (color, -0.5f));
	DrawCapsule (feet, head, 0.38f, 12, 8, color);
	DrawSphere (head, 0.3f, ColorBrightness (color, 0.35f));
}

/* label:
 * Text on a dark plate, centred on a screen point. */
static void
label (Vector2      at,
       const gchar *text,
       gint         size,
       Color        color)
{
	gint w = MeasureText (text, size);

	DrawRectangle ((gint) at.x - w / 2 - 6, (gint) at.y - 4, w + 12, size + 8, (Color) { 0, 0, 0, 170 });
	DrawText (text, (gint) at.x - w / 2, (gint) at.y, size, color);
}

/* candidate_shown:
 * Whether the overlay shows a candidate: the walls a single breach gets
 * through (and whatever the straight line crosses). A route through two
 * obstacles is never the answer here and would only clutter the picture. */
static gboolean
candidate_shown (const LrgBreachCandidate *c,
                 const LrgBreachPlan      *plan)
{
	return c->on_direct_line || c->route_obstacles == 1 ||
	       (plan != NULL && g_strcmp0 (plan->obstacle_id, c->obstacle_id) == 0);
}

/* draw_world:
 * Everything in 3D. */
static void
draw_world (Game                *g,
            const LrgBreachPlan *plan,
            GPtrArray           *candidates,
            gboolean             planning)
{
	const gchar *unsafe_id = lrg_blackboard_get_string (g->defenders[2].blackboard, LRG_DESTRUCTION_KEY_UNSAFE_ID);
	guint i;

	DrawPlane ((Vector3) { 0.0f, 0.0f, 0.0f }, (Vector2) { 400.0f, 400.0f }, (Color) { 92, 110, 78, 255 });
	/* the yard */
	DrawPlane ((Vector3) { 0.0f, 0.01f, 0.2f }, (Vector2) { 16.0f, 12.0f }, (Color) { 122, 116, 100, 255 });

	for (i = 0; i < g->panels->len; i++)
	{
		const DemoPanel *p = g_ptr_array_index (g->panels, i);
		/* orange while it is damaged and a structure someone could stand in */
		gboolean         unsafe = p->state == LRG_DESTRUCTIBLE_STATE_DAMAGED &&
		                          (p->hollow || g_strcmp0 (unsafe_id, p->id) == 0);

		draw_panel (p, unsafe);
	}

	/* the plan: straight line (thin, grey), the way round (blue), the
	 * chosen route (yellow), a marker on every candidate */
	if (plan != NULL && (planning || !g->attackers[0].arrived))
	{
		gdouble start[3];
		gdouble goal[3];
		gdouble via[3];

		set3 (start, g->attackers[0].position[0], 0.12, g->attackers[0].position[2]);
		set3 (goal, g->goal[0], 0.12, g->goal[2]);
		set3 (via, plan->via[0], 0.12, plan->via[2]);
		if (planning)
		{
			draw_tube (start, goal, 0.04f, (Color) { 200, 200, 200, 255 });
			for (i = 0; i + 1 < 5; i++)
			{
				gdouble a[3];
				gdouble b[3];

				set3 (a, g->around[i][0], 0.12, g->around[i][2]);
				set3 (b, g->around[i + 1][0], 0.12, g->around[i + 1][2]);
				draw_tube (a, b, 0.06f, col_around);
			}
		}
		if (plan->decision == LRG_BREACH_DECISION_BREACH)
		{
			gdouble mark[3];

			draw_tube (start, via, 0.09f, col_plan);
			draw_tube (via, goal, 0.09f, col_plan);
			set3 (mark, plan->point[0], 1.0, plan->point[2]);
			DrawSphere (v3 (mark), 0.32f, col_plan);
			draw_ring (mark, (gfloat) g->weapon.radius, col_plan);
		}
	}
	for (i = 0; planning && candidates != NULL && i < candidates->len; i++)
	{
		const LrgBreachCandidate *c = g_ptr_array_index (candidates, i);
		gdouble                   mark[3];

		if (!candidate_shown (c, plan))
			continue;
		set3 (mark, c->point[0], 2.7, c->point[2]);
		DrawSphere (v3 (mark), 0.22f, c->passable ? (Color) { 255, 150, 40, 255 } : (Color) { 200, 40, 40, 255 });
	}

	/* blasts: a flash and a ring running out to the hearing radius */
	for (i = 0; i < MAX_FLASHES; i++)
	{
		const Flash *f = &g->flashes[i];
		gfloat       t;

		if (!f->live)
			continue;
		t = (gfloat) f->age / 45.0f;
		if (f->age < 8)
			DrawSphere (v3 (f->position), 0.5f + 0.25f * (gfloat) f->age, Fade ((Color) { 255, 200, 90, 255 }, 0.8f));
		/* the bang travelling outwards (drawn out to 14 m; it is heard to HEARING) */
		draw_ring (f->position, 1.0f + t * 14.0f, Fade ((Color) { 255, 235, 150, 255 }, 1.0f - t));
	}

	for (i = 0; i < N_DEFENDERS; i++)
	{
		const Defender *d = &g->defenders[i];

		draw_agent (d->position, col_defender);
		/* a line to the cover it holds */
		if (d->spot >= 0)
		{
			LrgDestructible *cover = lrg_destruction_world_lookup (g->world, g->spots[d->spot].cover_id);
			gdouble          lo[3];
			gdouble          hi[3];
			gdouble          a[3];
			gdouble          b[3];

			if (cover != NULL && lrg_destructible_get_state (cover) != LRG_DESTRUCTIBLE_STATE_DESTROYED)
			{
				lrg_destructible_get_bounds (cover, lo, hi);
				set3 (a, d->position[0], 0.9, d->position[2]);
				set3 (b, CLAMP (d->position[0], lo[0], hi[0]), 0.9, CLAMP (d->position[2], lo[2], hi[2]));
				draw_tube (a, b, 0.05f, col_cover);
			}
		}
	}
	for (i = 0; i < N_ATTACKERS; i++)
		draw_agent (g->attackers[i].position, col_attacker);

	/* the goal */
	{
		gdouble goal[3];

		set3 (goal, g->goal[0], 0.0, g->goal[2]);
		draw_ring (goal, 0.6f, col_attacker);
	}
}

/* draw_hud:
 * Labels in screen space, the legend and the caption. */
static void
draw_hud (Game                *g,
          Camera3D             camera,
          gint                 view_width,
          gint                 view_height,
          const LrgBreachPlan *plan,
          GPtrArray           *candidates,
          gboolean             planning)
{
	const gchar *phase;
	gint         y;
	guint        shown = 0;
	guint        i;

	/* candidate costs */
	for (i = 0; planning && candidates != NULL && i < candidates->len; i++)
	{
		const LrgBreachCandidate *c = g_ptr_array_index (candidates, i);
		gdouble                   mark[3];
		Vector2                   at;
		gboolean                  chosen = plan != NULL && plan->decision == LRG_BREACH_DECISION_BREACH &&
		                                   g_strcmp0 (plan->obstacle_id, c->obstacle_id) == 0;

		if (!candidate_shown (c, plan))
			continue;
		set3 (mark, c->point[0], 2.7, c->point[2]);
		at = GetWorldToScreenEx (v3 (mark), camera, view_width, view_height);
		/* the plates go on the open ground in front of the wall, every
		 * one on a row of its own (they are wider than the walls are
		 * apart), tied to its marker by a thin line */
		DrawLine ((gint) at.x, (gint) at.y, (gint) at.x, (gint) at.y + 110 + (gint) shown * 66,
		          (Color) { 255, 255, 255, 200 });
		at.y += 110.0f + (gfloat) shown * 66.0f;
		shown++;
		if (c->passable)
			label (at, TextFormat ("%s: %u hits, %.1f s to open", c->obstacle_id, c->hits, c->time), 20,
			       chosen ? col_plan : RAYWHITE);
		else
			label (at, TextFormat ("%s: cannot be opened", c->obstacle_id), 20, (Color) { 255, 120, 120, 255 });
		at.y += 28.0f;
		if (c->passable)
			label (at, TextFormat ("route %.1f s%s", c->route_time, chosen ? "  <- BREACH HERE" : ""), 20,
			       chosen ? col_plan : RAYWHITE);
	}
	if (planning && plan != NULL)
	{
		gdouble mid[3];
		Vector2 at;

		set3 (mid, g->around[1][0], 0.5, 0.5 * (g->around[1][2] + g->around[2][2]));
		at = GetWorldToScreenEx (v3 (mid), camera, view_width, view_height);
		at.x += 150.0f;
		label (at, TextFormat ("walk round: %.0f m, %.1f s", g->around_length, plan->around_time), 20, col_around);
	}

	/* marks over the defenders */
	for (i = 0; i < N_DEFENDERS; i++)
	{
		const Defender *d = &g->defenders[i];
		gdouble         top[3];
		Vector2         at;
		gboolean        lost = lrg_blackboard_get_bool (d->blackboard, LRG_DESTRUCTION_KEY_COVER_LOST, FALSE);
		gboolean        unsafe = lrg_blackboard_get_bool (d->blackboard, LRG_DESTRUCTION_KEY_UNSAFE, FALSE);
		gboolean        moving = distance3 (d->position, d->target) > 0.05;

		set3 (top, d->position[0], 2.3, d->position[2]);
		at = GetWorldToScreenEx (v3 (top), camera, view_width, view_height);
		at.y -= 30.0f;
		/* its number (the table on the left), then what it is doing */
		label (at, TextFormat ("%u", i + 1), 20, RAYWHITE);
		at.y -= 34.0f;
		if (unsafe)
			label (at, "UNSAFE: leaving", 22, col_unsafe);
		else if (lost)
			label (at, "COVER LOST", 22, (Color) { 255, 120, 120, 255 });
		else if (moving)
			label (at, TextFormat ("to %s", d->spot >= 0 ? g->spots[d->spot].cover_id : "?"), 22, col_cover);
		else if (d->alert)
			label (at, "!", 30, col_plan);
	}

	/* the legend */
	if (planning)
		phase = "planning the breach";
	else if (plan != NULL && plan->decision == LRG_BREACH_DECISION_BREACH && !g->attackers[0].advancing)
		phase = TextFormat ("breaching %s: charge %u of %u", plan->obstacle_id,
		                    lrg_bt_breach_get_hits_fired (g->attackers[0].breach), plan->hits);
	else if (!g->attackers[0].arrived)
		phase = "through: attackers advance, defenders relocate";
	else
		phase = "done (R restarts)";

	DrawRectangle (16, 16, 640, 330, (Color) { 0, 0, 0, 170 });
	DrawText ("AI that reacts to destruction", 32, 28, 28, RAYWHITE);
	DrawText (phase, 32, 64, 22, col_plan);
	y = 100;
#define LEGEND(color, text) \
	G_STMT_START { \
		DrawRectangle (32, y + 3, 18, 18, color); \
		DrawText (text, 62, y, 22, RAYWHITE); \
		y += 28; \
	} G_STMT_END
	LEGEND (col_attacker, "attackers (breach planner, LrgBTBreach)");
	LEGEND (col_defender, "defenders (LrgDestructionSense facts)");
	LEGEND (col_concrete, "concrete wall, cover blocks");
	LEGEND (col_wood, "wooden door-wall, crate");
	LEGEND (col_plan, "chosen route and breach point");
	LEGEND (col_around, "walking path round (rejected)");
	LEGEND (col_cover, "defender -> the cover it holds");
	LEGEND (col_unsafe, "damaged structure: unsafe to stand in");
#undef LEGEND

	/* what the defenders' blackboards say */
	DrawRectangle (16, 356, 640, 112, (Color) { 0, 0, 0, 170 });
	for (i = 0; i < N_DEFENDERS; i++)
	{
		const Defender *d = &g->defenders[i];

		DrawText (TextFormat ("defender %u  threat %.2f  cover %s%s%s", i + 1,
		                      (gdouble) lrg_blackboard_get_float (d->blackboard, LRG_DESTRUCTION_KEY_THREAT, 0.0f),
		                      d->spot >= 0 ? g->spots[d->spot].cover_id : "hut",
		                      lrg_blackboard_get_bool (d->blackboard, LRG_DESTRUCTION_KEY_COVER_LOST, FALSE)
		                      ? "  LOST" : "",
		                      lrg_blackboard_get_bool (d->blackboard, LRG_DESTRUCTION_KEY_UNSAFE, FALSE)
		                      ? "  UNSAFE" : ""),
		          32, 368 + (gint) i * 32, 22, RAYWHITE);
	}

	/* the caption, in the same column */
	DrawRectangle (16, 478, 640, 112, (Color) { 0, 0, 0, 170 });
	DrawText ("Attackers pick the cheapest way in.", 32, 490, 22, RAYWHITE);
	DrawText ("Defenders hear the charges, leave lost cover", 32, 522, 22, RAYWHITE);
	DrawText ("and leave what became unsafe.", 32, 554, 22, RAYWHITE);
}

/* ==========================================================================
 * Drawing the hole scene
 * ========================================================================== */

static const Color col_blocked = { 235, 70, 60, 255 };
static const Color col_clear   = { 90, 220, 110, 255 };

static void
hole_draw_world (HoleScene *h)
{
	gdouble lo[3];
	gdouble hi[3];
	guint   i;

	DrawPlane ((Vector3) { 0.0f, 0.0f, 0.0f }, (Vector2) { 30.0f, 30.0f }, (Color) { 92, 110, 88, 255 });
	lrg_destructible_mesh_draw (h->wall);

	/* the wall's bounds: what an obstacle was before the AI could ask
	 * where the matter is */
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (h->wall), lo, hi);
	DrawCubeWiresV ((Vector3) { (float) (0.5 * (lo[0] + hi[0])), (float) (0.5 * (lo[1] + hi[1])),
	                            (float) (0.5 * (lo[2] + hi[2])) },
	                (Vector3) { (float) (hi[0] - lo[0]) + 0.06f, (float) (hi[1] - lo[1]) + 0.06f,
	                            (float) (hi[2] - lo[2]) + 0.06f },
	                col_plan);

	draw_agent (h->watcher, col_attacker);
	for (i = 0; i < HOLE_LINES; i++)
	{
		draw_agent (h->targets[i], col_defender);
		if (h->blocked[i])
		{
			/* up to where the line meets matter, then a faint rest */
			gdouble hit[3];
			guint   k;

			for (k = 0; k < 3; k++)
				hit[k] = h->watcher[k] + (h->targets[i][k] - h->watcher[k]) * h->hit_t[i];
			draw_tube (h->watcher, hit, 0.05f, col_blocked);
			draw_tube (hit, h->targets[i], 0.02f, Fade (col_blocked, 0.35f));
			DrawSphere (v3 (hit), 0.14f, col_blocked);
		}
		else
			draw_tube (h->watcher, h->targets[i], 0.05f, col_clear);
	}
	/* the charge: a satchel on the wall, thicker than the wall so it
	 * shows on both faces */
	if (!h->blown)
		DrawCubeV (v3 (h->charge), (Vector3) { 0.5f, 0.5f, 0.5f }, col_unsafe);
}

static void
hole_draw_hud (HoleScene *h,
               Camera3D   camera,
               gint       width,
               gint       height)
{
	guint i;

	DrawRectangle (16, 16, 760, 250, (Color) { 0, 0, 0, 170 });
	DrawText ("Line of sight through a real fractured wall", 32, 28, 28, RAYWHITE);
	DrawText (h->blown ? "The charge blew a hole. The bounds box (yellow) still spans it:"
	                   : "A charge sits on the wall (orange). Both lines cross the wall:",
	          32, 72, 22, RAYWHITE);
	for (i = 0; i < HOLE_LINES; i++)
	{
		DrawText (TextFormat ("line %u: %s   cover behind it %.2f", i + 1, h->blocked[i] ? "BLOCKED" : "CLEAR",
		                      h->cover[i]),
		          32, 108 + (gint) i * 32, 24, h->blocked[i] ? col_blocked : col_clear);
	}
	DrawText ("The sense asks the wall where its matter is,", 32, 184, 22, RAYWHITE);
	DrawText ("not whether its bounds box is in the way.", 32, 216, 22, RAYWHITE);

	for (i = 0; i < HOLE_LINES; i++)
	{
		gdouble head[3];
		Vector2 at;

		set3 (head, h->targets[i][0], 2.3, h->targets[i][2]);
		at = GetWorldToScreenEx (v3 (head), camera, width, height);
		label (at, TextFormat ("target %u", i + 1), 22, RAYWHITE);
	}
	{
		gdouble head[3];

		set3 (head, h->watcher[0], 2.3, h->watcher[2]);
		label (GetWorldToScreenEx (v3 (head), camera, width, height), "watcher", 22, RAYWHITE);
	}
}

/* hole_run:
 * The window loop of the hole scene. */
static gint
hole_run (const gchar *screenshot,
          gint         frames,
          gint         width,
          gint         height)
{
	g_autoptr(GrlWindow) window = NULL;
	RenderTexture2D      target = { 0 };
	Camera3D             camera = { 0 };
	HoleScene            scene;
	gboolean             paused = FALSE;
	guint                frame = 0;

	hole_init (&scene);
	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (width, height, "libregnum - line of sight through a hole");
	grl_window_set_target_fps (window, 60);

	/* from the watcher's side, off to the right and above */
	camera.position = (Vector3) { 12.0f, 9.5f, 5.5f };
	camera.target = (Vector3) { 0.6f, 0.8f, -0.8f };
	camera.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	camera.fovy = 45.0f;
	camera.projection = CAMERA_PERSPECTIVE;
	if (screenshot != NULL)
		target = LoadRenderTexture (width, height);

	while (!grl_window_should_close (window))
	{
		gint view_width = screenshot != NULL ? width : GetScreenWidth ();
		gint view_height = screenshot != NULL ? height : GetScreenHeight ();

		if (screenshot == NULL)
		{
			if (IsKeyPressed (KEY_SPACE))
				paused = !paused;
			if (IsKeyPressed (KEY_R))
			{
				lrg_destructible_mesh_release_gpu (scene.wall);
				hole_clear (&scene);
				hole_init (&scene);
			}
		}
		if (!paused)
			hole_step (&scene);

		grl_window_begin_drawing (window);
		if (screenshot != NULL)
			BeginTextureMode (target);
		ClearBackground ((Color) { 60, 74, 60, 255 });
		BeginMode3D (camera);
		hole_draw_world (&scene);
		EndMode3D ();
		hole_draw_hud (&scene, camera, view_width, view_height);
		if (screenshot != NULL)
			EndTextureMode ();

		if (screenshot != NULL && (gint) frame + 1 >= frames)
		{
			/* a render texture is stored bottom row first */
			Image image = LoadImageFromTexture (target.texture);

			ImageFlipVertical (&image);
			if (!ExportImage (image, screenshot))
				g_printerr ("destruction-ai: could not write %s\n", screenshot);
			UnloadImage (image);
			grl_window_end_drawing (window);
			break;
		}
		grl_window_end_drawing (window);
		frame++;
	}

	if (screenshot != NULL)
		UnloadRenderTexture (target);
	/* GPU meshes go before the window does */
	lrg_destructible_mesh_release_gpu (scene.wall);
	hole_clear (&scene);
	return 0;
}

/* ==========================================================================
 * main
 * ========================================================================== */

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GrlWindow)      window = NULL;
	g_autofree gchar         *opt_screenshot = NULL;
	gint                      opt_frames = 120;
	gint                      opt_width = 1920;
	gint                      opt_height = 1080;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	gboolean                  opt_hole = FALSE;
	gboolean                  paused = FALSE;
	Camera3D                  camera = { 0 };
	RenderTexture2D           target = { 0 };
	Game                      game;
	guint                     frame = 0;
	GOptionEntry entries[] = {
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Run fixed steps, save a PNG after --frames frames and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 120)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "W" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "H" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test,
		  "Run the whole scene twice headless, check what the agents did and that both runs agree", NULL },
		{ "hole", 0, 0, G_OPTION_ARG_NONE, &opt_hole,
		  "Show the small scene instead: lines of sight through a real fractured wall, before and after a hole",
		  NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- AI that reacts to destruction");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  destruction-ai\n"
		"  destruction-ai --frames 90 --screenshot planning.png    (the planning overlay)\n"
		"  destruction-ai --frames 215 --screenshot breach.png     (charges going off)\n"
		"  destruction-ai --frames 620 --screenshot after.png      (defenders relocated)\n"
		"  destruction-ai --hole                                   (sight lines through a real wall)\n"
		"  destruction-ai --hole --frames 150 --screenshot hole.png\n"
		"  destruction-ai --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("%s\n", error->message);
		return 1;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (opt_self_test)
		return self_test ();
	if (opt_hole)
		return hole_run (opt_screenshot, opt_frames, opt_width, opt_height);

	game_init (&game);

	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (opt_width, opt_height, "libregnum - AI that reacts to destruction");
	grl_window_set_target_fps (window, 60);

	/* from above and behind the attackers, looking into the compound;
	 * aimed left of it so the scene sits right of the legend column */
	camera.position = (Vector3) { -5.0f, 24.0f, 21.5f };
	camera.target = (Vector3) { -5.0f, 0.0f, 3.0f };
	camera.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	camera.fovy = 45.0f;
	camera.projection = CAMERA_PERSPECTIVE;

	/* a screenshot is drawn off screen at exactly --width x --height: a
	 * headless display may hand out a smaller window than was asked for */
	if (opt_screenshot != NULL)
		target = LoadRenderTexture (opt_width, opt_height);

	while (!grl_window_should_close (window))
	{
		g_autoptr(GPtrArray)     candidates = NULL;
		g_autoptr(LrgBreachPlan) preview = NULL;
		const LrgBreachPlan     *plan;
		gboolean                 planning;
		gint                     view_width = opt_screenshot != NULL ? opt_width : GetScreenWidth ();
		gint                     view_height = opt_screenshot != NULL ? opt_height : GetScreenHeight ();

		if (opt_screenshot == NULL)
		{
			if (IsKeyPressed (KEY_SPACE))
				paused = !paused;
			if (IsKeyPressed (KEY_R))
			{
				game_clear (&game);
				game_init (&game);
			}
		}
		if (!paused)
			game_step (&game);

		/* the overlay: while the breacher is still thinking its leaf has
		 * no plan yet, so ask the planner the same question it will ask */
		plan = lrg_bt_breach_get_plan (game.attackers[0].breach);
		planning = plan == NULL;
		if (planning)
		{
			gdouble start[3];
			gdouble goal[3];

			set3 (start, game.attackers[0].position[0], 1.0, game.attackers[0].position[2]);
			set3 (goal, game.goal[0], 1.0, game.goal[2]);
			candidates = lrg_breach_planner_candidates (game.world, start, goal, &game.weapon, NULL);
			preview = lrg_breach_planner_plan (game.world, start, goal, &game.weapon, game.around_length, NULL);
			plan = preview;
		}

		grl_window_begin_drawing (window);
		if (opt_screenshot != NULL)
			BeginTextureMode (target);
		ClearBackground ((Color) { 60, 74, 60, 255 });
		BeginMode3D (camera);
		draw_world (&game, plan, candidates, planning);
		EndMode3D ();
		draw_hud (&game, camera, view_width, view_height, plan, candidates, planning);
		if (opt_screenshot != NULL)
			EndTextureMode ();

		if (opt_screenshot != NULL && (gint) frame + 1 >= opt_frames)
		{
			/* a render texture is stored bottom row first */
			Image image = LoadImageFromTexture (target.texture);

			ImageFlipVertical (&image);
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("destruction-ai: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			grl_window_end_drawing (window);
			break;
		}
		grl_window_end_drawing (window);
		frame++;
	}

	if (opt_screenshot != NULL)
		UnloadRenderTexture (target);
	game_clear (&game);
	return 0;
}
