/* test-cutscene.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Live cutscenes: LrgCutscene, LrgCutsceneDirector, LrgCutsceneComponent,
 * and what they add to LrgSequencePlayer, LrgWorld3D and LrgInputMap.
 * Only /gpu needs a display; LRG_TEST_CUTSCENE_OUT=DIR keeps its pictures.
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <raylib.h>
#include <string.h>

#define EPS (1e-3f)
#define DT (1.0f / 60.0f)

/* ==========================================================================
 * A small game
 * ========================================================================== */

typedef struct
{
	LrgWorld3D          *world;
	LrgCutsceneDirector *director;
	LrgEntity3D         *player;     /* dynamic body, AI */
	LrgEntity3D         *car;        /* dynamic body, rolling along X */
	LrgEntity3D         *eye;        /* the gameplay camera */
	GString             *log;        /* events and ends */
} Game;

static LrgEntity3D *
add_entity (LrgWorld3D  *world,
            const gchar *name,
            gfloat       x,
            gfloat       y,
            gfloat       z)
{
	LrgEntity3D  *e = lrg_entity3d_new_with_name (name);
	const gfloat  p[3] = { x, y, z };

	lrg_entity3d_set_guid (e, name);
	lrg_entity3d_set_position (e, p);
	lrg_world3d_add_entity (world, e);
	g_object_unref (e);
	return e;
}

static gpointer
add_component (LrgEntity3D *e,
               gpointer     c)
{
	g_assert_true (lrg_entity3d_add_component (e, LRG_COMPONENT (c)));
	g_object_unref (c);
	return c;
}

static gpointer
component (LrgEntity3D *e,
           GType        type)
{
	return lrg_entity3d_get_component (e, type);
}

static LrgEntity3D *
add_body (LrgWorld3D  *world,
          const gchar *name,
          gfloat       x,
          gfloat       y,
          gfloat       z)
{
	LrgEntity3D *e = add_entity (world, name, x, y, z);

	add_component (e, lrg_collider_component3d_new_sphere (0.5f));
	add_component (e, lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC));
	return e;
}

static void
on_event (LrgCutsceneDirector *director,
          const gchar         *name,
          const gchar         *payload,
          gfloat               time,
          gpointer             user_data)
{
	Game *g = user_data;

	g_string_append_printf (g->log, "%s%s%s@%.2f ", name, payload != NULL ? "=" : "", payload != NULL ? payload : "",
	                        (gdouble) time);
}

static void
on_finished (LrgCutsceneDirector *director,
             LrgCutscene         *cutscene,
             guint                id,
             LrgCutsceneEnd       reason,
             gpointer             user_data)
{
	Game                  *g = user_data;
	g_autoptr(GEnumClass)  klass = g_type_class_ref (LRG_TYPE_CUTSCENE_END);
	const gchar           *name = lrg_cutscene_get_name (cutscene);

	/* everything is back when this is heard */
	g_assert_false (lrg_cutscene_director_is_input_blocked (director) && !lrg_cutscene_director_is_playing (director));
	g_string_append_printf (g->log, "%s:%s ", name != NULL ? name : "?", g_enum_get_value (klass, reason)->value_nick);
}

static void
game_setup (Game *g)
{
	const gfloat roll[3] = { 3.0f, 0.0f, 0.0f };

	g->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (g->world);
	{
		LrgEntity3D *ground = add_entity (g->world, "ground", 0.0f, -0.5f, 0.0f);

		add_component (ground, lrg_collider_component3d_new_box (100.0f, 0.5f, 100.0f));
		add_component (ground, lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_STATIC));
	}
	g->player = add_body (g->world, "hero", 1.0f, 0.5f, 2.0f);
	add_component (g->player, lrg_ai_component_new ());
	g->car = add_body (g->world, "taxi", -10.0f, 0.5f, 5.0f);
	lrg_rigid_body_component_set_linear_velocity (component (g->car, LRG_TYPE_RIGID_BODY_COMPONENT), roll);
	g->eye = add_entity (g->world, "eye", 0.0f, 3.0f, 10.0f);
	add_component (g->eye, lrg_camera_component_new ());
	lrg_camera_component_set_priority (component (g->eye, LRG_TYPE_CAMERA_COMPONENT), 10);

	g->director = lrg_cutscene_director_new (g->world);
	lrg_cutscene_director_set_view_size (g->director, 320, 180);
	lrg_cutscene_director_set_role (g->director, "player", g->player);
	g->log = g_string_new (NULL);
	g_signal_connect (g->director, "event", G_CALLBACK (on_event), g);
	g_signal_connect (g->director, "finished", G_CALLBACK (on_finished), g);
	lrg_world3d_step (g->world, DT);
}

static void
game_teardown (Game *g)
{
	g_object_unref (g->director);
	g_object_unref (g->world);
	g_string_free (g->log, TRUE);
}

static void
frame (Game   *g,
       gfloat  delta)
{
	lrg_cutscene_director_update (g->director, delta);
	lrg_world3d_step (g->world, delta);
}

static void
frames (Game  *g,
        guint  n)
{
	while (n-- > 0)
		frame (g, DT);
}

static void
position_of (LrgEntity3D *e,
             gfloat      *out)
{
	lrg_entity3d_get_world_position (e, out);
}

static void
assert_at (LrgEntity3D *e,
           gfloat       x,
           gfloat       y,
           gfloat       z)
{
	gfloat p[3];

	position_of (e, p);
	g_assert_cmpfloat_with_epsilon (p[0], x, EPS);
	g_assert_cmpfloat_with_epsilon (p[1], y, EPS);
	g_assert_cmpfloat_with_epsilon (p[2], z, EPS);
}

static void
shot_of (Game          *g,
         LrgCameraShot *shot)
{
	g_assert_true (lrg_cutscene_director_get_shot (g->director, shot));
}

/* The x of the picture's camera, which most tests tell cameras apart by. */
static gfloat
view_x (Game *g)
{
	LrgCameraShot shot;

	shot_of (g, &shot);
	return shot.view.position[0];
}

/* ==========================================================================
 * Small sequences
 * ========================================================================== */

static void
key (LrgSequence                 *seq,
     const gchar                 *binding,
     LrgSequenceTransformChannel  channel,
     gfloat                       t,
     gfloat                       v)
{
	LrgSequenceTrack *track = NULL;
	guint             i;

	for (i = 0; i < lrg_sequence_get_n_tracks (seq); i++)
	{
		LrgSequenceTrack *one = lrg_sequence_get_track (seq, i);

		if (lrg_sequence_track_get_kind (one) == LRG_SEQUENCE_TRACK_TRANSFORM &&
		    g_strcmp0 (lrg_sequence_track_get_binding (one), binding) == 0)
			track = one;
	}
	if (track == NULL)
	{
		g_autoptr(LrgSequenceTrack) made = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_TRANSFORM, binding);

		lrg_sequence_track_set_binding (made, binding);
		lrg_sequence_add_track (seq, made);
		track = made;
	}
	lrg_sequence_curve_set_key (lrg_sequence_track_ensure_channel_curve (track, channel), t, v,
	                            LRG_SEQUENCE_TANGENT_LINEAR);
}

static void
key_at (LrgSequence *seq,
        const gchar *binding,
        gfloat       t,
        gfloat       x,
        gfloat       y,
        gfloat       z)
{
	key (seq, binding, LRG_SEQUENCE_CHANNEL_LOCATION_X, t, x);
	key (seq, binding, LRG_SEQUENCE_CHANNEL_LOCATION_Y, t, y);
	key (seq, binding, LRG_SEQUENCE_CHANNEL_LOCATION_Z, t, z);
}

static LrgSequenceTrack *
add_track (LrgSequence          *seq,
           LrgSequenceTrackKind  kind,
           const gchar          *binding)
{
	g_autoptr(LrgSequenceTrack) t = lrg_sequence_track_new (kind, binding != NULL ? binding : "track");

	lrg_sequence_track_set_binding (t, binding);
	lrg_sequence_add_track (seq, t);
	return t;
}

/* @duration: 0 for "until the next one" */
static void
add_cut (LrgSequenceTrack *track,
         gfloat            start,
         const gchar      *camera,
         gfloat            duration)
{
	g_autoptr(LrgSequenceSection) s = lrg_sequence_section_new (start, camera);

	s->duration = duration;
	lrg_sequence_track_add_section (track, s);
}

/* Two seconds: the hero walks from x = 0 to 4, camera one looks from x = 20
 * and camera two, from one second on, from x = 40.  Events at 0, 0.5, 1.5
 * and at the end. */
static LrgCutscene *
make_scene (void)
{
	g_autoptr(LrgSequence)  seq = lrg_sequence_new ();
	LrgSequenceTrack       *cuts, *events;
	LrgCutscene            *c;

	lrg_sequence_set_length (seq, 2.0f);
	lrg_sequence_set_fps (seq, 30.0f);
	lrg_sequence_add_binding (seq, "actor-1", "player");
	key_at (seq, "actor-1", 0.0f, 0.0f, 0.5f, 0.0f);
	key_at (seq, "actor-1", 2.0f, 4.0f, 0.5f, 0.0f);
	key_at (seq, "cam-1", 0.0f, 20.0f, 2.0f, 8.0f);
	key_at (seq, "cam-2", 0.0f, 40.0f, 2.0f, 8.0f);
	cuts = add_track (seq, LRG_SEQUENCE_TRACK_CAMERA_CUT, NULL);
	add_cut (cuts, 0.0f, "cam-1", 0.0f);
	add_cut (cuts, 1.0f, "cam-2", 0.0f);
	events = add_track (seq, LRG_SEQUENCE_TRACK_EVENT, NULL);
	lrg_sequence_track_add_event (events, 0.0f, "begin", NULL);
	lrg_sequence_track_add_event (events, 0.5f, "door", "open");
	lrg_sequence_track_add_event (events, 1.5f, "key", "gold");
	lrg_sequence_track_add_event (events, 2.0f, "end", NULL);
	c = lrg_cutscene_new (seq);
	g_object_set (c, "name", "scene", NULL);
	return c;
}

static LrgSequenceTrack *
events_of (LrgCutscene *c)
{
	LrgSequence *seq = lrg_cutscene_get_sequence (c);
	guint        i;

	for (i = 0; i < lrg_sequence_get_n_tracks (seq); i++)
	{
		if (lrg_sequence_track_get_kind (lrg_sequence_get_track (seq, i)) == LRG_SEQUENCE_TRACK_EVENT)
			return lrg_sequence_get_track (seq, i);
	}
	g_assert_not_reached ();
}

/* ==========================================================================
 * Playing
 * ========================================================================== */

/* Everything is in place when play() returns, and the world's own camera is
 * the cutscene's, so any game shows it. */
static void
test_instant (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	LrgCameraShot           shot;
	LrgWorld3DView          view;
	guint                   n;

	game_setup (&g);
	n = lrg_world3d_get_entity_count (g.world);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 0.0f, EPS);
	g_assert_cmpint (lrg_cutscene_director_get_state (g.director), ==, LRG_CUTSCENE_STATE_IDLE);

	g_assert_cmpuint (lrg_cutscene_director_play (g.director, c), !=, 0);
	g_assert_true (lrg_cutscene_director_is_playing (g.director));
	assert_at (g.player, 0.0f, 0.5f, 0.0f);
	g_assert_true (lrg_cutscene_director_get_actor (g.director, "player") == g.player);
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 ");
	shot_of (&g, &shot);
	g_assert_cmpfloat_with_epsilon (shot.view.position[0], 20.0f, EPS);
	g_assert_cmpfloat_with_epsilon (shot.view.width, 320.0f, EPS);
	g_assert_true (lrg_cutscene_director_get_cut (g.director));
	lrg_world3d_view_init_from_camera (&view, LRG_CAMERA3D (lrg_world3d_get_active_camera (g.world)), 320, 180);
	g_assert_cmpfloat_with_epsilon (view.position[0], 20.0f, EPS);
	g_assert_cmpfloat_with_epsilon (view.fovy, shot.view.fovy, EPS);
	g_assert_cmpfloat_with_epsilon (view.near_plane, shot.view.near_plane, 1e-6f);

	/* The cut is this frame's, not the next one's */
	frame (&g, DT);
	g_assert_true (lrg_cutscene_director_get_cut (g.director));
	frame (&g, DT);
	g_assert_false (lrg_cutscene_director_get_cut (g.director));

	/* The cut in the middle */
	frames (&g, 56);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 20.0f, EPS);
	g_assert_false (lrg_cutscene_director_get_cut (g.director));
	frames (&g, 3);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 40.0f, EPS);

	/* The end: a cut back, the cameras it brought are gone */
	frames (&g, 60);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 scene:finished ");
	g_assert_cmpfloat_with_epsilon (view_x (&g), 0.0f, EPS);
	g_assert_true (lrg_world3d_get_active_camera (g.world) ==
	               LRG_CAMERA (lrg_camera_component_get_camera (component (g.eye, LRG_TYPE_CAMERA_COMPONENT))));
	g_assert_cmpuint (lrg_world3d_get_entity_count (g.world), ==, n);

	/* A camera the game had forced is forced again */
	{
		g_autoptr(LrgCamera3D) mine = lrg_camera3d_new ();

		lrg_camera3d_set_position_xyz (mine, -7.0f, 1.0f, 0.0f);
		lrg_world3d_set_active_camera (g.world, LRG_CAMERA (mine));
		lrg_cutscene_director_play (g.director, c);
		frame (&g, DT);
		g_assert_true (lrg_world3d_get_active_camera (g.world) != LRG_CAMERA (mine));
		lrg_cutscene_director_stop (g.director);
		g_assert_true (lrg_world3d_get_active_camera (g.world) == LRG_CAMERA (mine));
		g_assert_cmpfloat_with_epsilon (view_x (&g), -7.0f, EPS);
	}
	game_teardown (&g);
}

/* From the gameplay camera, between shots, and back to where the gameplay
 * camera is by then, without a jump. */
static void
test_blends (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	LrgSequence            *seq = lrg_cutscene_get_sequence (c);
	LrgSequenceTrack       *cuts;
	gfloat                  last, x;
	guint                   i;

	game_setup (&g);
	for (i = 0; i < lrg_sequence_get_n_tracks (seq); i++)
	{
		cuts = lrg_sequence_get_track (seq, i);
		if (lrg_sequence_track_get_kind (cuts) != LRG_SEQUENCE_TRACK_CAMERA_CUT)
			continue;
		/* the first shot runs until 1.5 while the second starts at 1 */
		lrg_sequence_track_remove_section (cuts, 0);
		lrg_sequence_track_remove_section (cuts, 0);
		add_cut (cuts, 0.0f, "cam-1", 1.5f);
		add_cut (cuts, 1.0f, "cam-2", 0.0f);
	}
	g_object_set (c, "blend-in", 0.5f, "blend-out", 0.5f, NULL);
	lrg_cutscene_director_play (g.director, c);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 0.0f, EPS);
	last = 0.0f;
	for (i = 1; i <= 90; i++)   /* 1.5 s: both blends in */
	{
		frame (&g, DT);
		g_assert_false (lrg_cutscene_director_get_cut (g.director));
		x = view_x (&g);
		g_assert_cmpfloat (x, >=, last - EPS);
		g_assert_cmpfloat (x - last, <, 2.0f);
		if (i == 15)
			g_assert_cmpfloat_with_epsilon (x, 10.0f, 0.01f);
		if (i == 45)
			g_assert_cmpfloat_with_epsilon (x, 20.0f, EPS);
		if (i == 75)
			g_assert_cmpfloat_with_epsilon (x, 30.0f, 0.01f);
		last = x;
	}
	g_assert_cmpfloat_with_epsilon (x, 40.0f, EPS);

	/* The way back: the gameplay camera moves on meanwhile */
	while (lrg_cutscene_director_is_playing (g.director))
		frame (&g, DT);
	g_assert_cmpint (lrg_cutscene_director_get_state (g.director), ==, LRG_CUTSCENE_STATE_RETURNING);
	g_assert_false (lrg_cutscene_director_is_input_blocked (g.director));
	last = view_x (&g);
	g_assert_cmpfloat_with_epsilon (last, 40.0f, EPS);
	for (i = 0; i < 40; i++)
	{
		const gfloat p[3] = { -0.1f * (gfloat) i, 3.0f, 10.0f };

		lrg_entity3d_set_position (g.eye, p);
		frame (&g, DT);
		x = view_x (&g);
		g_assert_cmpfloat (fabsf (x - last), <, 2.2f);
		g_assert_false (lrg_cutscene_director_get_cut (g.director));
		last = x;
	}
	g_assert_cmpint (lrg_cutscene_director_get_state (g.director), ==, LRG_CUTSCENE_STATE_IDLE);
	g_assert_cmpfloat_with_epsilon (view_x (&g), -3.9f, EPS);

	/* Without camera-blends the same sections cut */
	g_object_set (c, "blend-in", 0.0f, "camera-blends", FALSE, NULL);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 62);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 40.0f, EPS);
	game_teardown (&g);
}

static gboolean
my_camera (LrgCutsceneDirector *director,
           gint                 width,
           gint                 height,
           LrgCameraShot       *out,
           gpointer             user_data)
{
	gfloat *x = user_data;

	g_assert_cmpfloat (out->view.width, ==, (gfloat) width);
	out->view.position[0] = *x;
	return isfinite (*x);
}

/* The gameplay camera may be any 3D camera, or none of the engine's. */
static void
test_gameplay_camera (void)
{
	Game                             g;
	g_autoptr(LrgCutscene)           c = make_scene ();
	g_autoptr(LrgCameraThirdPerson)  third = lrg_camera_thirdperson_new ();
	gfloat                           x = -3.0f;
	LrgCameraShot                    shot;

	game_setup (&g);
	g_object_set (c, "blend-in", 1.0f, NULL);
	lrg_camera3d_set_position_xyz (LRG_CAMERA3D (third), 5.0f, 0.0f, 0.0f);
	lrg_cutscene_director_set_gameplay_camera (g.director, LRG_CAMERA3D (third));
	g_assert_cmpfloat_with_epsilon (view_x (&g), 5.0f, EPS);
	lrg_cutscene_director_set_gameplay_camera_func (g.director, my_camera, &x, NULL);
	g_assert_cmpfloat_with_epsilon (view_x (&g), -3.0f, EPS);
	lrg_cutscene_director_play (g.director, c);
	x = -4.0f;
	frame (&g, 0.5f);
	/* half way from where it is now */
	g_assert_cmpfloat_with_epsilon (view_x (&g), 8.0f, EPS);
	x = NAN;   /* no camera for a moment: the cutscene's alone */
	frame (&g, DT);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 20.0f, EPS);
	lrg_cutscene_director_stop (g.director);
	g_assert_false (lrg_cutscene_director_get_shot (g.director, &shot));
	game_teardown (&g);
}

/* ==========================================================================
 * The world goes on, and gets everything back
 * ========================================================================== */

static void
test_world_goes_on (void)
{
	Game                    with, without;
	g_autoptr(LrgCutscene)  c = make_scene ();
	LrgEntity3D            *stone[2];
	gfloat                  a[3], b[3];

	game_setup (&with);
	game_setup (&without);
	stone[0] = add_body (with.world, "stone", 30.0f, 8.0f, 0.0f);
	stone[1] = add_body (without.world, "stone", 30.0f, 8.0f, 0.0f);
	lrg_cutscene_director_play (with.director, c);
	frames (&with, 60);
	frames (&without, 60);
	g_assert_true (lrg_cutscene_director_is_playing (with.director));
	position_of (stone[0], a);
	position_of (stone[1], b);
	g_assert_cmpfloat (a[1], <, 4.0f);
	g_assert_cmpmem (a, sizeof a, b, sizeof b);
	position_of (with.car, a);
	position_of (without.car, b);
	g_assert_cmpfloat (a[0], >, -8.0f);
	g_assert_cmpmem (a, sizeof a, b, sizeof b);
	game_teardown (&with);
	game_teardown (&without);
}

static void
velocity_of (LrgEntity3D *e,
             gfloat      *out)
{
	lrg_rigid_body_component_get_linear_velocity (component (e, LRG_TYPE_RIGID_BODY_COMPONENT), out);
}

static void
test_handback (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	LrgRigidBodyComponent  *body;
	LrgComponent           *ai;
	gfloat                  p[3], q[4], v[3], p2[3], q2[4];

	/* Left where the sequence left it, and moving on as it moved there */
	game_setup (&g);
	body = component (g.player, LRG_TYPE_RIGID_BODY_COMPONENT);
	ai = component (g.player, LRG_TYPE_AI_COMPONENT);
	lrg_cutscene_director_play (g.director, c);
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (body), ==, LRG_DYNAMICS_BODY_KINEMATIC);
	g_assert_false (lrg_component_get_enabled (ai));
	frames (&g, 60);
	assert_at (g.player, 2.0f, 0.5f, 0.0f);
	while (lrg_cutscene_director_is_playing (g.director))
		lrg_cutscene_director_update (g.director, DT);
	assert_at (g.player, 4.0f, 0.5f, 0.0f);
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (body), ==, LRG_DYNAMICS_BODY_DYNAMIC);
	g_assert_true (lrg_component_get_enabled (ai));
	lrg_world3d_step (g.world, DT);
	velocity_of (g.player, v);
	g_assert_cmpfloat_with_epsilon (v[0], 2.0f, 0.1f);

	/* Restored: place, turn and speed as they were; what was off stays off */
	g_object_set (c, "handback", LRG_CUTSCENE_HANDBACK_RESTORE, NULL);
	lrg_component_set_enabled (ai, FALSE);
	position_of (g.car, p);
	lrg_entity3d_get_rotation (g.car, q);
	velocity_of (g.car, v);
	g_assert_cmpfloat (v[0], >, 1.0f);
	lrg_cutscene_director_set_role (g.director, "player", g.car);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 30);
	assert_at (g.car, 1.0f, 0.5f, 0.0f);
	lrg_cutscene_director_stop (g.director);
	position_of (g.car, p2);
	lrg_entity3d_get_rotation (g.car, q2);
	g_assert_cmpmem (p, sizeof p, p2, sizeof p2);
	g_assert_cmpmem (q, sizeof q, q2, sizeof q2);
	lrg_world3d_step (g.world, DT);
	velocity_of (g.car, p2);
	g_assert_cmpfloat_with_epsilon (p2[0], v[0], 0.1f);
	g_assert_false (lrg_component_get_enabled (ai));

	/* One role left, the other restored; one not held at all */
	lrg_component_set_enabled (ai, TRUE);
	lrg_cutscene_director_set_role (g.director, "player", g.player);
	key_at (lrg_cutscene_get_sequence (c), "taxi", 0.0f, 9.0f, 0.5f, 9.0f);
	g_object_set (c, "handback", LRG_CUTSCENE_HANDBACK_LEAVE, NULL);
	lrg_cutscene_set_role_handback (c, "player", LRG_CUTSCENE_HANDBACK_RESTORE);
	lrg_cutscene_set_role_hold (c, "player", LRG_CUTSCENE_HOLD_PHYSICS);
	position_of (g.player, p);
	lrg_cutscene_director_play (g.director, c);
	g_assert_true (lrg_component_get_enabled (ai));
	g_assert_true (lrg_cutscene_director_is_actor (g.director, g.car));
	frames (&g, 10);
	lrg_cutscene_director_stop (g.director);
	assert_at (g.player, p[0], p[1], p[2]);
	assert_at (g.car, 9.0f, 0.5f, 9.0f);

	/* What the game changes meanwhile is the game's */
	lrg_cutscene_set_role_hold (c, "player", LRG_CUTSCENE_HOLD_ALL);
	lrg_cutscene_director_play (g.director, c);
	lrg_rigid_body_component_set_body_kind (body, LRG_DYNAMICS_BODY_STATIC);
	lrg_cutscene_director_stop (g.director);
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (body), ==, LRG_DYNAMICS_BODY_STATIC);
	game_teardown (&g);
}

/* Controls, HUD, speed of the world and sound. */
static void
test_controls (void)
{
	Game                       g;
	g_autoptr(LrgCutscene)     c = make_scene ();
	g_autoptr(LrgInputMap)     map = lrg_input_map_new ();
	g_autoptr(LrgInputMap)     off = lrg_input_map_new ();
	g_autoptr(LrgLabel)        hud = lrg_label_new ("health");
	g_autoptr(LrgAudioMixer)   mixer = lrg_audio_mixer_new (48000, 2);
	guint                      i;

	game_setup (&g);
	g_assert_true (lrg_input_map_get_enabled (map));
	lrg_input_map_set_enabled (off, FALSE);
	lrg_cutscene_director_add_input (g.director, G_OBJECT (map));
	lrg_cutscene_director_add_input (g.director, G_OBJECT (off));
	lrg_cutscene_director_add_hud (g.director, G_OBJECT (hud));
	lrg_audio_mixer_add_bus (mixer, "music", "master");
	lrg_audio_mixer_set_bus (mixer, "music", 0.8, FALSE);
	lrg_cutscene_director_set_mixer (g.director, mixer);
	g_object_set (c, "time-scale", 0.5f, "duck-buses", "music, nothing", "duck-gain", 0.25f, "duck-time", 0.0f, NULL);

	lrg_cutscene_director_play (g.director, c);
	g_assert_true (lrg_cutscene_director_is_input_blocked (g.director));
	g_assert_false (lrg_input_map_get_enabled (map));
	g_assert_true (lrg_cutscene_director_is_hud_hidden (g.director));
	g_assert_false (lrg_widget_get_visible (LRG_WIDGET (hud)));
	g_assert_cmpfloat (lrg_world3d_get_time_scale (g.world), ==, 0.5f);
	g_assert_cmpfloat_with_epsilon (lrg_audio_mixer_get_bus_gain (mixer, "music"), 0.2, 1e-6);
	for (i = 0; i < 60; i++)
		frame (&g, DT);
	/* the cutscene runs in real time, the world at half speed */
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (g.director), 1.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (lrg_world3d_get_time (g.world), (gdouble) (DT + 30.0f * DT), 1e-3);

	lrg_cutscene_director_stop (g.director);
	g_assert_false (lrg_cutscene_director_is_input_blocked (g.director));
	g_assert_true (lrg_input_map_get_enabled (map));
	g_assert_false (lrg_input_map_get_enabled (off));
	g_assert_true (lrg_widget_get_visible (LRG_WIDGET (hud)));
	g_assert_cmpfloat (lrg_world3d_get_time_scale (g.world), ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (lrg_audio_mixer_get_bus_gain (mixer, "music"), 0.8, 1e-6);

	/* Nothing of it when the cutscene does not ask */
	g_object_set (c, "time-scale", 1.0f, "block-input", FALSE, "hide-hud", FALSE, "duck-gain", 1.0f, NULL);
	lrg_cutscene_director_play (g.director, c);
	g_assert_false (lrg_cutscene_director_is_input_blocked (g.director));
	g_assert_true (lrg_input_map_get_enabled (map));
	g_assert_true (lrg_widget_get_visible (LRG_WIDGET (hud)));
	game_teardown (&g);
}

/* Rigs work live, in real time also when the world is slow or stands. */
static void
test_rigs_live (void)
{
	const gfloat scales[3] = { 1.0f, 0.25f, 0.0f };
	gfloat       seen[3][3];
	guint        i;

	for (i = 0; i < 3; i++)
	{
		Game                    g;
		g_autoptr(LrgCutscene)  c = make_scene ();
		LrgEntity3D            *cam;
		LrgFramingRig          *aim;
		LrgCameraShot           shot;
		gfloat                  before[3], after[3];

		game_setup (&g);
		cam = add_entity (g.world, "cam-1", 0.0f, 2.0f, 8.0f);
		add_component (cam, lrg_camera_component_new ());
		add_component (cam, lrg_physical_camera_new ());
		aim = add_component (cam, lrg_framing_rig_new ());
		/* follows whoever plays the part */
		lrg_camera_rig_set_target (LRG_CAMERA_RIG (aim), "player", 0.0f, 0.0f, 0.0f);
		add_component (cam, lrg_handheld_rig_new (7));
		position_of (cam, before);
		g_object_set (c, "time-scale", scales[i], NULL);
		lrg_cutscene_director_play (g.director, c);
		frames (&g, 30);
		shot_of (&g, &shot);
		/* a lens: the picture has a depth of field */
		g_assert_cmpfloat (shot.f_number, >, 0.0f);
		g_assert_cmpfloat (shot.view.target[0], <, shot.view.position[0]);
		memcpy (seen[i], shot.view.target, sizeof seen[i]);
		lrg_cutscene_director_stop (g.director);
		g_assert_cmpstr (lrg_camera_rig_get_target (LRG_CAMERA_RIG (aim)), ==, "player");
		position_of (cam, after);
		g_assert_cmpmem (before, sizeof before, after, sizeof after);
		game_teardown (&g);
	}
	for (i = 1; i < 3; i++)
	{
		g_assert_cmpfloat_with_epsilon (seen[i][0], seen[0][0], 0.01f);
		g_assert_cmpfloat_with_epsilon (seen[i][1], seen[0][1], 0.01f);
	}
}

/* ==========================================================================
 * Ending early
 * ========================================================================== */

static void
test_skip (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();

	game_setup (&g);
	g_assert_false (lrg_cutscene_director_skip (g.director));
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 40);
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 ");
	g_assert_true (lrg_cutscene_director_skip (g.director));
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 scene:skipped ");
	assert_at (g.player, 4.0f, 0.5f, 0.0f);
	g_assert_true (lrg_cutscene_director_get_cut (g.director));
	g_assert_cmpfloat_with_epsilon (view_x (&g), 0.0f, EPS);
	frames (&g, 5);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));

	/* Not before its time, not when it must be seen */
	g_string_truncate (g.log, 0);
	g_object_set (c, "skip-after", 0.5f, NULL);
	lrg_cutscene_director_play (g.director, c);
	g_assert_false (lrg_cutscene_director_skip (g.director));
	frames (&g, 31);
	g_object_set (c, "skippable", FALSE, NULL);
	g_assert_false (lrg_cutscene_director_skip (g.director));
	g_object_set (c, "skippable", TRUE, "skip-fade", 0.25f, NULL);

	/* Behind black: closes, jumps, opens */
	g_assert_true (lrg_cutscene_director_skip (g.director));
	g_assert_true (lrg_cutscene_director_is_playing (g.director));
	frames (&g, 16);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	g_assert_cmpfloat (lrg_cutscene_director_get_fade (g.director, NULL), >, 0.8f);
	frames (&g, 20);
	g_assert_cmpfloat (lrg_cutscene_director_get_fade (g.director, NULL), ==, 0.0f);
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 scene:skipped ");
	game_teardown (&g);
}

static void
skip_on_door (LrgCutsceneDirector *director,
              const gchar         *name,
              const gchar         *payload,
              gfloat               time,
              gpointer             user_data)
{
	g_assert_true (lrg_cutscene_director_skip (director));
}

static void
stop_on_door (LrgCutsceneDirector *director,
              const gchar         *name,
              const gchar         *payload,
              gfloat               time,
              gpointer             user_data)
{
	lrg_cutscene_director_stop (director);
}

/* Handlers may do anything with the director. */
static void
test_handlers (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	gulong                  id;

	game_setup (&g);
	id = g_signal_connect (g.director, "event::door", G_CALLBACK (skip_on_door), NULL);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 35);
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 scene:skipped ");
	g_signal_handler_disconnect (g.director, id);

	/* One long frame passes everything; stopping at the door does not
	 * swallow the two events that were passed with it */
	g_string_truncate (g.log, 0);
	g_signal_connect (g.director, "event::door", G_CALLBACK (stop_on_door), NULL);
	lrg_cutscene_director_play (g.director, c);
	frame (&g, 5.0f);
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 scene:stopped key=gold@1.50 end@2.00 ");
	g_assert_false (lrg_cutscene_director_is_playing (g.director));

	/* Dropped in the middle: the world gets everything back */
	lrg_cutscene_director_play (g.director, c);
	frame (&g, DT);
	g_object_ref (g.world);
	g_object_unref (g.director);
	g_assert_null (lrg_cutscene_director_get_for_world (g.world));
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (component (g.player, LRG_TYPE_RIGID_BODY_COMPONENT)), ==,
	                 LRG_DYNAMICS_BODY_DYNAMIC);
	g_assert_true (lrg_world3d_get_active_camera (g.world) ==
	               LRG_CAMERA (lrg_camera_component_get_camera (component (g.eye, LRG_TYPE_CAMERA_COMPONENT))));
	lrg_world3d_step (g.world, DT);
	g_object_unref (g.world);
	g_object_unref (g.world);
	g_string_free (g.log, TRUE);
}

static void
test_queue (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  a = make_scene ();
	g_autoptr(LrgCutscene)  b = make_scene ();
	g_autoptr(LrgCutscene)  high = make_scene ();
	guint                   first, second;

	game_setup (&g);
	g_object_set (b, "name", "second", NULL);
	g_object_set (high, "name", "high", "priority", 5, "blend-in", 1.0f, NULL);
	first = lrg_cutscene_director_play (g.director, a);
	second = lrg_cutscene_director_play (g.director, b);
	g_assert_cmpuint (second, !=, 0);
	g_assert_cmpuint (second, !=, first);
	g_assert_true (lrg_cutscene_director_get_cutscene (g.director) == a);
	frames (&g, 121);
	/* the next one follows at once */
	g_assert_true (lrg_cutscene_director_get_cutscene (g.director) == b);

	/* One of the same importance that will not wait is refused */
	g_object_set (a, "queue", FALSE, NULL);
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, a), ==, 0);

	/* A more important one takes over, from the picture there is */
	frames (&g, 30);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 20.0f, EPS);
	g_string_truncate (g.log, 0);
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, high), !=, 0);
	g_assert_cmpstr (g.log->str, ==, "second:interrupted begin@0.00 ");
	assert_at (g.player, 0.0f, 0.5f, 0.0f);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 20.0f, EPS);
	g_assert_false (lrg_cutscene_director_get_cut (g.director));
	g_assert_false (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
	lrg_cutscene_director_stop (g.director);
	g_assert_true (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (component (g.player, LRG_TYPE_RIGID_BODY_COMPONENT)), ==,
	                 LRG_DYNAMICS_BODY_DYNAMIC);
	game_teardown (&g);
}

/* Actors that die or leave, and worlds that go away. */
static void
test_lost (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	g_autoptr(LrgEntity3D)  player = NULL;
	g_autoptr(LrgWorld3D)   other = NULL;
	LrgComponent           *ai;

	game_setup (&g);
	player = g_object_ref (g.player);
	ai = component (player, LRG_TYPE_AI_COMPONENT);

	/* It leaves: whole again, and the cutscene goes on without it */
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 10);
	lrg_world3d_remove_entity (g.world, player);
	g_assert_true (lrg_component_get_enabled (ai));
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (component (player, LRG_TYPE_RIGID_BODY_COMPONENT)), ==,
	                 LRG_DYNAMICS_BODY_DYNAMIC);
	g_assert_null (lrg_cutscene_director_get_actor (g.director, "player"));
	frames (&g, 10);
	g_assert_true (lrg_cutscene_director_is_playing (g.director));
	lrg_cutscene_director_stop (g.director);
	lrg_world3d_add_entity (g.world, player);

	/* The same when it was required: over at the next frame */
	lrg_cutscene_set_role_required (c, "player", TRUE);
	g_string_truncate (g.log, 0);
	lrg_cutscene_director_play (g.director, c);
	lrg_world3d_remove_entity (g.world, player);
	frame (&g, DT);
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 scene:lost ");
	/* and it does not start without */
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, c), ==, 0);
	g_assert_false (lrg_cutscene_director_is_input_blocked (g.director));
	lrg_cutscene_set_role_required (c, "player", FALSE);
	lrg_world3d_add_entity (g.world, player);

	/* It dies: the game takes it, where it is, and it falls */
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 30);
	g_assert_true (lrg_cutscene_director_is_protected (g.director, player));
	g_assert_false (lrg_cutscene_director_is_protected (g.director, g.car));
	g_assert_true (lrg_cutscene_director_release_actor (g.director, player));
	g_assert_false (lrg_cutscene_director_release_actor (g.director, player));
	g_assert_false (lrg_cutscene_director_is_protected (g.director, player));
	assert_at (player, 1.0f, 0.5f, 0.0f);
	frames (&g, 20);
	assert_at (player, 1.0f, 0.5f, 0.0f);

	/* The level is emptied under it */
	g_string_truncate (g.log, 0);
	lrg_world3d_clear (g.world);
	frame (&g, DT);
	g_assert_cmpstr (g.log->str, ==, "scene:lost ");

	/* Another world: over at once */
	lrg_world3d_add_entity (g.world, player);
	lrg_cutscene_director_play (g.director, c);
	other = lrg_world3d_new ();
	g_string_truncate (g.log, 0);
	lrg_cutscene_director_set_world (g.director, other);
	g_assert_cmpstr (g.log->str, ==, "scene:lost ");
	g_assert_true (lrg_component_get_enabled (ai));
	g_assert_true (lrg_cutscene_director_get_for_world (other) == g.director);
	g_assert_null (lrg_cutscene_director_get_for_world (g.world));

	/* The world itself is dropped, slow motion or not */
	lrg_cutscene_director_set_world (g.director, g.world);
	g_object_set (c, "time-scale", 0.5f, NULL);
	lrg_cutscene_director_play (g.director, c);
	g_string_truncate (g.log, 0);
	g_object_add_weak_pointer (G_OBJECT (g.world), (gpointer *) &g.world);
	g_object_unref (g.world);
	g_assert_null (g.world);
	g_assert_null (lrg_cutscene_director_get_world (g.director));
	g_assert_cmpstr (g.log->str, ==, "scene:lost ");
	g_assert_true (lrg_component_get_enabled (ai));
	lrg_cutscene_director_update (g.director, DT);
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, c), ==, 0);
	g_object_unref (g.director);
	g_string_free (g.log, TRUE);
}

/* ==========================================================================
 * The cast
 * ========================================================================== */

static LrgEntity3D *
answer (LrgCutsceneDirector *director,
        LrgCutscene         *cutscene,
        const gchar         *binding,
        const gchar         *name,
        gpointer             user_data)
{
	return g_strcmp0 (binding, "asked") == 0 ? g_object_ref (LRG_ENTITY3D (user_data)) : NULL;
}

static void
test_cast (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	LrgSequence            *seq = lrg_cutscene_get_sequence (c);
	LrgEntity3D            *guard[3];
	guint                   i;

	game_setup (&g);
	for (i = 0; i < 3; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("guard-%u", i);

		guard[i] = add_entity (g.world, name, 10.0f - 3.0f * (gfloat) i, 0.0f, 2.0f);
		lrg_entity3d_add_tag (guard[i], "guard");
	}
	key_at (seq, "one", 0.0f, 0.0f, 0.0f, 50.0f);
	key_at (seq, "two", 0.0f, 0.0f, 0.0f, 51.0f);
	key_at (seq, "asked", 0.0f, 0.0f, 0.0f, 52.0f);
	key_at (seq, "nobody", 0.0f, 0.0f, 0.0f, 53.0f);
	key_at (seq, "vehicle", 0.0f, 0.0f, 0.5f, 54.0f);
	lrg_cutscene_bind (c, "one", "nearest:guard");
	lrg_cutscene_bind (c, "two", "nearest:guard");
	lrg_cutscene_bind (c, "nobody", "none");
	lrg_cutscene_director_set_role (g.director, "vehicle", g.car);
	g_signal_connect (g.director, "resolve-binding", G_CALLBACK (answer), guard[0]);
	lrg_cutscene_director_play (g.director, c);
	/* the player is at x = 1: the third guard is nearest, then the second */
	g_assert_true (lrg_cutscene_director_get_actor (g.director, "one") == guard[2]);
	g_assert_true (lrg_cutscene_director_get_actor (g.director, "two") == guard[1]);
	g_assert_true (lrg_cutscene_director_get_actor (g.director, "asked") == guard[0]);
	g_assert_null (lrg_cutscene_director_get_actor (g.director, "nobody"));
	assert_at (g.car, 0.0f, 0.5f, 54.0f);
	assert_at (guard[2], 0.0f, 0.0f, 50.0f);
	lrg_cutscene_director_stop (g.director);

	/* Another body, the same scene */
	lrg_cutscene_director_set_role (g.director, "player", guard[1]);
	lrg_cutscene_bind (c, "one", "name:guard-0");
	lrg_cutscene_bind (c, "two", "tag:guard");
	lrg_cutscene_bind (c, "vehicle", "guid:hero");
	lrg_cutscene_director_play (g.director, c);
	assert_at (guard[1], 0.0f, 0.5f, 0.0f);
	g_assert_true (lrg_cutscene_director_get_actor (g.director, "one") == guard[0]);
	assert_at (g.player, 0.0f, 0.5f, 54.0f);
	game_teardown (&g);
}

/* Anywhere: relative to an entity, or to a place. */
static void
test_anchor (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	const gfloat            place[3] = { 100.0f, 10.0f, 0.0f };
	const gfloat            up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                  q[4], p[3], ahead[3];
	LrgCameraShot           shot;
	LrgEntity3D            *spot;
	guint                   i;

	game_setup (&g);
	/* turned by 90 degrees: +X becomes -Z, +Z becomes +X */
	g_assert_cmpuint (lrg_cutscene_director_play_at (g.director, c, place, 90.0f), !=, 0);
	assert_at (g.player, 100.0f, 10.5f, 0.0f);
	shot_of (&g, &shot);
	g_assert_cmpfloat_with_epsilon (shot.view.position[0], 108.0f, EPS);
	g_assert_cmpfloat_with_epsilon (shot.view.position[2], -20.0f, EPS);
	/* the camera has no turn of its own: it looks along the anchor's -Z */
	g_assert_cmpfloat_with_epsilon (shot.view.target[0] - shot.view.position[0], -1.0f, 0.01f);
	for (i = 0; i < 60; i++)
		frame (&g, DT);
	assert_at (g.player, 100.0f, 10.5f, -2.0f);
	lrg_entity3d_get_forward (g.player, ahead);
	lrg_cutscene_director_stop (g.director);

	/* The query of an entity; children ride along unanchored */
	spot = add_entity (g.world, "spot", -50.0f, 0.0f, 30.0f);
	lrg_math3d_quat_from_axis_angle (up, (gfloat) G_PI, q);
	lrg_entity3d_set_rotation (spot, q);
	g_object_set (c, "anchor", "name:spot", NULL);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 60);
	assert_at (g.player, -52.0f, 0.5f, 30.0f);
	lrg_cutscene_director_stop (g.director);

	/* Exactly the origin: the same as without */
	memset (p, 0, sizeof p);
	g_object_set (c, "anchor", NULL, NULL);
	lrg_cutscene_director_play_at (g.director, c, p, 0.0f);
	frames (&g, 60);
	assert_at (g.player, 2.0f, 0.5f, 0.0f);
	game_teardown (&g);
}

/* ==========================================================================
 * Marks and poses
 * ========================================================================== */

static void
test_marks (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	gfloat                  p[3], last;
	guint                   i;

	/* Glides from (1, 0.5, 2) while the sequence plays */
	game_setup (&g);
	g_object_set (c, "mark", LRG_CUTSCENE_MARK_BLEND, "mark-time", 0.5f, NULL);
	lrg_cutscene_director_play (g.director, c);
	assert_at (g.player, 1.0f, 0.5f, 2.0f);
	frames (&g, 15);
	position_of (g.player, p);
	g_assert_cmpfloat_with_epsilon (p[0], 0.75f, 0.01f);   /* half of 1 and 0.5 */
	g_assert_cmpfloat_with_epsilon (p[2], 1.0f, 0.01f);
	frames (&g, 15);
	assert_at (g.player, 1.0f, 0.5f, 0.0f);
	lrg_cutscene_director_stop (g.director);

	/* Hidden: a cut hides it, so it may jump */
	g_object_set (c, "mark", LRG_CUTSCENE_MARK_HIDDEN, NULL);
	lrg_cutscene_director_play (g.director, c);
	assert_at (g.player, 0.0f, 0.5f, 0.0f);
	lrg_cutscene_director_stop (g.director);
	/* in full view of a camera that blends it may not */
	g_object_set (c, "blend-in", 0.5f, NULL);
	position_of (g.player, p);
	lrg_entity3d_set_position_xyz (g.player, 2.0f, 0.5f, 1.0f);
	lrg_cutscene_director_play (g.director, c);
	assert_at (g.player, 2.0f, 0.5f, 1.0f);
	lrg_cutscene_director_stop (g.director);

	/* Walks there first; the view stays the game's, the controls do not */
	g_string_truncate (g.log, 0);
	lrg_entity3d_set_position_xyz (g.player, 0.0f, 0.5f, 3.0f);
	g_object_set (c, "mark", LRG_CUTSCENE_MARK_WALK, "walk-speed", 2.0f, "blend-in", 0.0f, NULL);
	lrg_cutscene_director_play (g.director, c);
	g_assert_cmpint (lrg_cutscene_director_get_state (g.director), ==, LRG_CUTSCENE_STATE_GATHERING);
	g_assert_true (lrg_cutscene_director_is_input_blocked (g.director));
	assert_at (g.player, 0.0f, 0.5f, 3.0f);
	last = 3.0f;
	for (i = 0; lrg_cutscene_director_get_state (g.director) == LRG_CUTSCENE_STATE_GATHERING; i++)
	{
		g_assert_cmpfloat_with_epsilon (view_x (&g), 0.0f, EPS);
		frame (&g, DT);
		position_of (g.player, p);
		g_assert_cmpfloat (p[2], <=, last);
		g_assert_cmpfloat (last - p[2], <, 0.05f);
		last = p[2];
		g_assert_cmpuint (i, <, 200);
	}
	g_assert_cmpuint (i, >, 80);   /* 3 units at 2 per second */
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 ");
	g_assert_cmpfloat_with_epsilon (view_x (&g), 20.0f, EPS);
	lrg_cutscene_director_stop (g.director);

	/* Skipping while they walk still plays every event */
	g_string_truncate (g.log, 0);
	lrg_entity3d_set_position_xyz (g.player, 0.0f, 0.5f, 30.0f);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 5);
	g_assert_true (lrg_cutscene_director_skip (g.director));
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 scene:skipped ");
	assert_at (g.player, 4.0f, 0.5f, 0.0f);

	/* and nobody waits for ever */
	lrg_entity3d_set_position_xyz (g.player, 0.0f, 0.5f, 60.0f);
	g_object_set (c, "walk-timeout", 0.5f, NULL);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 32);
	g_assert_cmpint (lrg_cutscene_director_get_state (g.director), ==, LRG_CUTSCENE_STATE_PLAYING);
	game_teardown (&g);
}

static void
add_bone (LrgSkeleton *sk,
          const gchar *name,
          gint         index,
          gint         parent)
{
	g_autoptr(LrgBone)     bone = lrg_bone_new (name, index);
	g_autoptr(LrgBonePose) pose = lrg_bone_pose_new ();

	lrg_bone_set_parent_index (bone, parent);
	pose->position_y = 1.0f;
	lrg_bone_set_bind_pose (bone, pose);
	lrg_bone_reset_to_bind (bone);
	lrg_skeleton_add_bone (sk, bone);
}

/* A clip that holds the arm at height @y. */
static LrgAnimationClip *
hold_clip (const gchar *name,
           gfloat       y)
{
	LrgAnimationClip  *clip = lrg_animation_clip_new (name);
	const gfloat       times[1] = { 0.0f };
	const gfloat       values[3] = { 0.0f, y, 0.0f };
	g_autoptr(GError)  error = NULL;
	guint              t = lrg_animation_clip_add_track (clip, "arm");

	lrg_animation_clip_set_duration (clip, 1.0f);
	lrg_animation_clip_set_track_channel (clip, t, LRG_ANIMATION_CHANNEL_TRANSLATION, LRG_ANIMATION_INTERPOLATION_LINEAR,
	                                      1, times, values, &error);
	g_assert_no_error (error);
	return clip;
}

static gfloat
arm_height (LrgSkeleton *sk)
{
	return lrg_bone_get_local_pose (lrg_skeleton_get_bone_by_name (sk, "arm"))->position_y;
}

/* From the pose the game's animation graph shows into the cutscene's, and
 * back into whatever it shows then. */
static void
test_poses (void)
{
	static const gchar *text =
		"version: 1\n"
		"name: hero\n"
		"clips:\n"
		"  idle: {}\n"
		"  act: {}\n"
		"layers:\n"
		"  - name: base\n"
		"    default: idle\n"
		"    states:\n"
		"      - {name: idle, clip: idle}\n";
	Game                          g;
	g_autoptr(LrgCutscene)        c = make_scene ();
	g_autoptr(LrgSkeleton)        sk = lrg_skeleton_new ();
	g_autoptr(LrgAnimGraph)       graph = NULL;
	g_autoptr(LrgAnimationClip)   idle = hold_clip ("idle", 1.0f);
	g_autoptr(LrgAnimationClip)   act = hold_clip ("act", 5.0f);
	g_autoptr(GError)             error = NULL;
	LrgAnimatorComponent3D       *anim;
	LrgSequenceTrack             *track;
	guint                         i;

	game_setup (&g);
	graph = lrg_anim_graph_new_from_data (text, -1, &error);
	g_assert_no_error (error);
	lrg_anim_graph_set_clip (graph, "idle", idle);
	lrg_anim_graph_set_clip (graph, "act", act);
	add_bone (sk, "root", 0, -1);
	add_bone (sk, "arm", 1, 0);
	anim = add_component (g.player, lrg_animator_component3d_new_with_graph (graph));
	lrg_animator_component3d_set_skeleton (anim, sk);
	lrg_world3d_step (g.world, DT);
	g_assert_cmpfloat_with_epsilon (arm_height (sk), 1.0f, EPS);
	/* a pose from elsewhere reaches the palette without the graph */
	{
		LrgBonePose   pose = *lrg_bone_get_local_pose (lrg_skeleton_get_bone (sk, 1));
		const gfloat *palette;
		guint         n = 0;

		pose.position_y = 9.0f;
		lrg_skeleton_set_pose (sk, 1, &pose);
		lrg_skeleton_calculate_world_poses (sk);
		g_assert_true (lrg_animator_component3d_refresh_palette (anim));
		palette = lrg_animator_component3d_get_palette (anim, &n);
		g_assert_cmpuint (n, ==, 2);
		g_assert_cmpfloat_with_epsilon (palette[16 + 13], 8.0f, EPS);   /* 8 above the bind pose */
		lrg_world3d_step (g.world, DT);
	}

	track = add_track (lrg_cutscene_get_sequence (c), LRG_SEQUENCE_TRACK_ANIMATION, "actor-1");
	lrg_sequence_track_add_clip (track, 0.0f, 0.0f, "act", 0.0f, 1.0f, TRUE, 1.0f);
	g_object_set (c, "pose-blend-in", 0.5f, "pose-blend-out", 0.5f, NULL);
	lrg_cutscene_director_play (g.director, c);
	g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (anim)));
	g_assert_cmpfloat_with_epsilon (arm_height (sk), 1.0f, EPS);
	frames (&g, 15);
	g_assert_cmpfloat_with_epsilon (arm_height (sk), 3.0f, 0.02f);
	frames (&g, 16);
	g_assert_cmpfloat_with_epsilon (arm_height (sk), 5.0f, EPS);
	lrg_cutscene_director_stop (g.director);
	g_assert_true (lrg_component_get_enabled (LRG_COMPONENT (anim)));
	for (i = 0; i < 15; i++)
		frame (&g, DT);
	g_assert_cmpfloat_with_epsilon (arm_height (sk), 3.0f, 0.02f);
	frames (&g, 16);
	g_assert_cmpfloat_with_epsilon (arm_height (sk), 1.0f, EPS);
	game_teardown (&g);
}

/* A model that plays clips by itself does so in the cutscene too, and goes
 * on with its own clip where it was. */
static void
test_clips (void)
{
	const gchar *const           names[] = { "Idle", "Wave" };
	const gint                   counts[] = { 60, 120 };
	Game                         g;
	g_autoptr(LrgCutscene)       c = make_scene ();
	g_autoptr(LrgModelAnimator)  animator = lrg_model_animator_new_headless (names, counts, 2);
	LrgSkinnedModelComponent    *model;
	const LrgModelAnimState     *state;
	LrgSequenceTrack            *track;
	gdouble                      before;

	game_setup (&g);
	model = add_component (g.player, lrg_skinned_model_component_new ());
	lrg_skinned_model_component_set_animator (model, animator);
	lrg_skinned_model_component_set_clip (model, "Idle");
	track = add_track (lrg_cutscene_get_sequence (c), LRG_SEQUENCE_TRACK_ANIMATION, "actor-1");
	lrg_sequence_track_add_clip (track, 0.0f, 0.0f, "Wave", 0.0f, 1.0f, TRUE, 1.0f);
	g_object_set (c, "pose-blend-in", 0.2f, "pose-blend-out", 0.2f, NULL);

	/* asked for in this very frame, before any update */
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 30);
	state = lrg_skinned_model_component_get_state (model);
	g_assert_cmpint (state->clip, ==, 1);
	g_assert_cmpint (state->previous_clip, ==, -1);
	g_assert_cmpfloat_with_epsilon (state->time, 0.5, 1e-3);
	lrg_cutscene_director_stop (g.director);
	state = lrg_skinned_model_component_get_state (model);
	g_assert_cmpint (state->clip, ==, 0);
	g_assert_cmpint (state->previous_clip, ==, 1);
	frames (&g, 20);
	g_assert_cmpint (state->previous_clip, ==, -1);
	before = state->time;
	g_assert_cmpfloat (before, >, 0.2);

	/* any moment can be shown */
	{
		LrgModelAnimState moment;

		lrg_model_anim_state_reset (&moment);
		moment.clip = 1;
		moment.time = 1.5;
		lrg_skinned_model_component_set_state (model, &moment);
		g_assert_cmpint (lrg_skinned_model_component_get_state (model)->clip, ==, 1);
		g_assert_cmpfloat (lrg_skinned_model_component_get_state (model)->time, ==, 1.5);
		g_assert_cmpstr (lrg_skinned_model_component_get_clip (model), ==, "Idle");
	}
	game_teardown (&g);
}

/* ==========================================================================
 * The same everywhere
 * ========================================================================== */

#define TEST_TYPE_WITNESS (test_witness_get_type ())
G_DECLARE_FINAL_TYPE (TestWitness, test_witness, TEST, WITNESS, GObject)

typedef struct
{
	gdouble       time;
	LrgCameraShot shot;
	gfloat        at[2][3];
} Seen;

struct _TestWitness
{
	GObject  parent_instance;
	GArray  *seen;     /* Seen */
};

static void
look (LrgWorld3D          *world,
      const LrgCameraShot *shot,
      gdouble              time,
      GArray              *out)
{
	Seen s;

	memset (&s, 0, sizeof s);
	s.time = time;
	s.shot = *shot;
	position_of (lrg_world3d_find_by_name (world, "hero"), s.at[0]);
	position_of (lrg_world3d_find_by_name (world, "taxi"), s.at[1]);
	g_array_append_val (out, s);
}

static gboolean
witness_begin (LrgFrameRenderer  *iface,
               gint               width,
               gint               height,
               GError           **error)
{
	return TRUE;
}

static gboolean
witness_render (LrgFrameRenderer      *iface,
                LrgWorld3D            *world,
                const LrgCameraShot   *shot,
                const LrgFrameSample  *sample,
                LrgHdrImage           *out,
                GError               **error)
{
	look (world, shot, sample->time, TEST_WITNESS (iface)->seen);
	return TRUE;
}

static void
witness_end (LrgFrameRenderer *iface)
{
}

static void
witness_iface_init (LrgFrameRendererInterface *iface)
{
	iface->begin = witness_begin;
	iface->render = witness_render;
	iface->end = witness_end;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (TestWitness, test_witness, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_FRAME_RENDERER, witness_iface_init))

static void
test_witness_finalize (GObject *object)
{
	g_array_unref (TEST_WITNESS (object)->seen);
	G_OBJECT_CLASS (test_witness_parent_class)->finalize (object);
}

static void
test_witness_class_init (TestWitnessClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = test_witness_finalize;
}

static void
test_witness_init (TestWitness *self)
{
	self->seen = g_array_new (FALSE, FALSE, sizeof (Seen));
}

/* The scene with everything a shot can have: moving cameras that blend,
 * lenses, rigs with lag, a shaking hand, a focus pull. */
static void
dress (Game        *g,
       LrgCutscene *c)
{
	LrgSequence      *seq = lrg_cutscene_get_sequence (c);
	LrgSequenceTrack *zoom;
	LrgEntity3D      *cam;
	LrgFramingRig    *aim;
	guint             i;

	for (i = 0; i < 2; i++)
	{
		cam = add_entity (g->world, i == 0 ? "cam-1" : "cam-2", 0.0f, 2.0f, 8.0f);
		add_component (cam, lrg_camera_component_new ());
		add_component (cam, lrg_physical_camera_new ());
		aim = add_component (cam, lrg_framing_rig_new ());
		lrg_camera_rig_set_target (LRG_CAMERA_RIG (aim), "hero", 0.0f, 0.0f, 0.0f);
		lrg_camera_rig_set_damping (LRG_CAMERA_RIG (aim), 0.2f);
		add_component (cam, lrg_handheld_rig_new (3 + i));
	}
	key_at (seq, "cam-1", 2.0f, 10.0f, 4.0f, 9.0f);
	zoom = add_track (seq, LRG_SEQUENCE_TRACK_PROPERTY, "cam-1");
	lrg_sequence_track_set_component_type (zoom, "LrgPhysicalCamera");
	lrg_sequence_track_set_property_name (zoom, "focal-length");
	lrg_sequence_curve_set_key (lrg_sequence_track_get_curve (zoom), 0.0f, 35.0f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_curve_set_key (lrg_sequence_track_get_curve (zoom), 2.0f, 85.0f, LRG_SEQUENCE_TANGENT_LINEAR);
	for (i = 0; i < lrg_sequence_get_n_tracks (seq); i++)
	{
		LrgSequenceTrack *t = lrg_sequence_get_track (seq, i);

		if (lrg_sequence_track_get_kind (t) != LRG_SEQUENCE_TRACK_CAMERA_CUT)
			continue;
		lrg_sequence_track_remove_section (t, 0);
		add_cut (t, 0.0f, "cam-1", 1.4f);
	}
}

static void
assert_same_view (const LrgCameraShot *a,
                  const LrgCameraShot *b,
                  gfloat               eps)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		g_assert_cmpfloat_with_epsilon (a->view.position[k], b->view.position[k], eps);
		g_assert_cmpfloat_with_epsilon (a->view.target[k], b->view.target[k], eps);
		g_assert_cmpfloat_with_epsilon (a->view.up[k], b->view.up[k], eps);
	}
	g_assert_cmpfloat_with_epsilon (a->view.fovy, b->view.fovy, eps * 10.0f);
	g_assert_cmpfloat_with_epsilon (a->focal_length, b->focal_length, eps * 10.0f);
	g_assert_cmpfloat_with_epsilon (a->focus_distance, b->focus_distance, eps * 10.0f);
	g_assert_cmpfloat_with_epsilon (a->f_number, b->f_number, eps);
	g_assert_cmpfloat_with_epsilon (a->shutter_angle, b->shutter_angle, eps);
	g_assert_cmpfloat_with_epsilon (a->exposure, b->exposure, eps);
}

/* What is filmed is what was played: cameras, lens, actors and the bodies
 * that only live in the world. */
static void
test_like_film (void)
{
	Game                             live, film;
	g_autoptr(LrgCutscene)           a = make_scene ();
	g_autoptr(LrgCutscene)           b = make_scene ();
	g_autoptr(TestWitness)           witness = g_object_new (TEST_TYPE_WITNESS, NULL);
	g_autoptr(LrgCinematicRenderer)  renderer = NULL;
	g_autoptr(GArray)                seen = g_array_new (FALSE, FALSE, sizeof (Seen));
	g_autoptr(GError)                error = NULL;
	LrgCameraShot                    shot;
	guint                            i;

	game_setup (&live);
	game_setup (&film);
	dress (&live, a);
	dress (&film, b);

	lrg_cutscene_director_play (live.director, a);
	shot_of (&live, &shot);
	look (live.world, &shot, 0.0, seen);
	for (i = 1; i < 60; i++)
	{
		frame (&live, 1.0f / 30.0f);
		shot_of (&live, &shot);
		look (live.world, &shot, lrg_cutscene_director_get_time (live.director), seen);
	}

	/* A film has no taking of actors: the same entity, moved by hand */
	lrg_rigid_body_component_set_body_kind (component (film.player, LRG_TYPE_RIGID_BODY_COMPONENT),
	                                        LRG_DYNAMICS_BODY_KINEMATIC);
	renderer = lrg_cinematic_renderer_new (film.world, lrg_cutscene_get_sequence (b), LRG_FRAME_RENDERER (witness));
	lrg_cinematic_renderer_set_size (renderer, 320, 180);
	lrg_sequence_player_set_binding_override (lrg_cinematic_renderer_get_player (renderer), "actor-1", film.player);
	g_assert_true (lrg_cinematic_renderer_begin (renderer, NULL, &error));
	while (lrg_cinematic_renderer_step (renderer, &error))
		;
	g_assert_no_error (error);
	lrg_cinematic_renderer_finish (renderer, NULL);

	g_assert_cmpuint (witness->seen->len, ==, 60);
	for (i = 0; i < 60; i++)
	{
		const Seen *x = &g_array_index (seen, Seen, i);
		const Seen *y = &g_array_index (witness->seen, Seen, i);
		guint       k;

		g_assert_cmpfloat_with_epsilon (x->time, y->time, 1e-5);
		assert_same_view (&x->shot, &y->shot, 2e-3f);
		for (k = 0; k < 3; k++)
		{
			g_assert_cmpfloat_with_epsilon (x->at[0][k], y->at[0][k], 1e-4f);
			g_assert_cmpfloat_with_epsilon (x->at[1][k], y->at[1][k], 5e-3f);
		}
	}
	game_teardown (&live);
	game_teardown (&film);
}

/* 1.25 seconds in steps of any size are 1.25 seconds. */
static void
test_frame_rate (void)
{
	LrgCameraShot shots[4];
	gfloat        at[4][3];
	guint         i;

	for (i = 0; i < 4; i++)
	{
		Game                    g;
		g_autoptr(LrgCutscene)  c = make_scene ();
		g_autoptr(GRand)        dice = g_rand_new_with_seed (i);
		gdouble                 t = 0.0;

		game_setup (&g);
		key_at (lrg_cutscene_get_sequence (c), "cam-2", 2.0f, 60.0f, 9.0f, 1.0f);
		key (lrg_cutscene_get_sequence (c), "cam-2", LRG_SEQUENCE_CHANNEL_ROTATION_Y, 0.0f, 0.0f);
		key (lrg_cutscene_get_sequence (c), "cam-2", LRG_SEQUENCE_CHANNEL_ROTATION_Y, 2.0f, 1.0f);
		g_object_set (c, "blend-in", 0.3f, NULL);
		lrg_cutscene_director_play (g.director, c);
		while (t < 1.25)
		{
			gdouble d = (i == 0) ? 1.0 / 60.0 : (i == 1) ? 1.0 / 144.0 : (i == 2) ? 0.07
			            : g_rand_double_range (dice, 0.001, 0.05);

			d = MIN (d, 1.25 - t);
			frame (&g, (gfloat) d);
			t += d;
		}
		g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (g.director), 1.25, 1e-5);
		g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 ");
		shot_of (&g, &shots[i]);
		position_of (g.player, at[i]);
		game_teardown (&g);
		if (i == 0)
			continue;
		assert_same_view (&shots[0], &shots[i], 1e-3f);
		g_assert_cmpfloat_with_epsilon (at[0][0], at[i][0], 1e-4f);
	}
}

/* ==========================================================================
 * On the screen
 * ========================================================================== */

static void
test_presentation (void)
{
	Game                                 g;
	g_autoptr(LrgCutscene)               c = make_scene ();
	LrgLocale                           *german = lrg_locale_new ("de", "Deutsch");
	g_autoptr(LrgAccessibilitySettings)  settings = lrg_accessibility_settings_new ();
	LrgLocalization                     *words = lrg_localization_get_default ();
	LrgSequenceTrack                    *events = events_of (c);
	const gchar                         *speaker = NULL;
	gfloat                               x, y, rgb[3];

	game_setup (&g);
	lrg_locale_set_string (german, "hello", "Guten Tag");
	lrg_localization_add_locale (words, german);
	lrg_localization_set_current (words, "de");

	lrg_sequence_track_add_event (events, 0.0f, "cutscene.subtitle", "0.4|Ada|hello");
	lrg_sequence_track_add_event (events, 0.6f, "cutscene.subtitle", "Words, not a key");
	lrg_sequence_track_add_event (events, 0.8f, "cutscene.fade", "out 0.2 #ff0000");
	lrg_sequence_track_add_event (events, 1.2f, "cutscene.fade", "in 0.1");
	lrg_sequence_track_add_event (events, 1.2f, "cutscene.hud", "show");
	lrg_sequence_track_add_event (events, 1.4f, "cutscene.time-scale", "0.1");
	g_object_set (c, "letterbox", 2.0f, "letterbox-time", 0.25f, "fade-out", 0.3f, NULL);

	lrg_cutscene_director_play (g.director, c);
	g_assert_cmpstr (lrg_cutscene_director_get_subtitle (g.director, &speaker), ==, "Guten Tag");
	g_assert_cmpstr (speaker, ==, "Ada");
	g_assert_false (lrg_cutscene_director_get_bars (g.director, 1600, 900, NULL, NULL));
	frames (&g, 6);
	g_assert_true (lrg_cutscene_director_get_bars (g.director, 1600, 900, &x, &y));
	g_assert_cmpfloat (x, ==, 0.0f);
	g_assert_cmpfloat (y, >, 5.0f);
	g_assert_cmpfloat (y, <, 45.0f);
	frames (&g, 12);
	lrg_cutscene_director_get_bars (g.director, 1600, 900, &x, &y);
	g_assert_cmpfloat_with_epsilon (y, 50.0f, EPS);
	lrg_cutscene_director_get_bars (g.director, 3000, 1000, &x, &y);
	g_assert_cmpfloat_with_epsilon (x, 500.0f, EPS);
	frames (&g, 10);
	g_assert_null (lrg_cutscene_director_get_subtitle (g.director, &speaker));
	g_assert_null (speaker);
	frames (&g, 10);   /* 0.63 */
	g_assert_cmpstr (lrg_cutscene_director_get_subtitle (g.director, &speaker), ==, "Words, not a key");
	g_assert_null (speaker);
	lrg_accessibility_settings_set_subtitles_enabled (settings, FALSE);
	lrg_cutscene_director_set_accessibility (g.director, settings);
	g_assert_null (lrg_cutscene_director_get_subtitle (g.director, NULL));
	frames (&g, 25);   /* 1.05 */
	g_assert_cmpfloat (lrg_cutscene_director_get_fade (g.director, rgb), ==, 1.0f);
	g_assert_cmpfloat (rgb[0], ==, 1.0f);
	g_assert_cmpfloat (rgb[1], ==, 0.0f);
	g_assert_true (lrg_cutscene_director_is_hud_hidden (g.director));
	frames (&g, 18);   /* 1.35 */
	g_assert_cmpfloat (lrg_cutscene_director_get_fade (g.director, NULL), ==, 0.0f);
	g_assert_false (lrg_cutscene_director_is_hud_hidden (g.director));
	frames (&g, 6);
	g_assert_cmpfloat (lrg_world3d_get_time_scale (g.world), ==, 0.1f);

	/* Closes over the last third of a second, the game opens again */
	while (lrg_cutscene_director_is_playing (g.director))
		frame (&g, DT);
	g_assert_cmpfloat (lrg_world3d_get_time_scale (g.world), ==, 1.0f);
	g_assert_cmpfloat (lrg_cutscene_director_get_fade (g.director, rgb), >, 0.9f);
	g_assert_cmpfloat (rgb[0], ==, 0.0f);
	frames (&g, 25);
	g_assert_cmpfloat (lrg_cutscene_director_get_fade (g.director, NULL), ==, 0.0f);
	g_assert_false (lrg_cutscene_director_get_bars (g.director, 1600, 900, NULL, NULL));
	lrg_localization_remove_locale (words, "de");
	game_teardown (&g);
}

static void
test_pause (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	gfloat                  car[3], later[3];

	game_setup (&g);
	lrg_cutscene_director_set_paused (g.director, TRUE);
	g_assert_false (lrg_cutscene_director_get_paused (g.director));
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 15);
	lrg_cutscene_director_set_paused (g.director, TRUE);
	position_of (g.car, car);
	frames (&g, 30);
	position_of (g.car, later);
	g_assert_cmpfloat (later[0], >, car[0] + 0.5f);
	assert_at (g.player, 0.5f, 0.5f, 0.0f);
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (g.director), 0.25, 1e-4);
	lrg_cutscene_director_set_paused (g.director, FALSE);

	/* A world that stands still does not stop the pictures */
	lrg_world3d_set_paused (g.world, TRUE);
	frames (&g, 60);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 40.0f, EPS);
	game_teardown (&g);
}

/* ==========================================================================
 * The player takes part
 * ========================================================================== */

static LrgCutscene *
make_choice (gboolean hold)
{
	LrgCutscene *c = make_scene ();

	lrg_sequence_track_add_event (events_of (c), 0.75f, "cutscene.choice", "shoot");
	lrg_cutscene_add_choice (c, "shoot", "Who?", 2.0f, hold);
	g_assert_cmpint (lrg_cutscene_add_option (c, "shoot", "Him", "fire", "after"), ==, 0);
	g_assert_cmpint (lrg_cutscene_add_option (c, "shoot", "Nobody", NULL, NULL), ==, 1);
	g_assert_cmpint (lrg_cutscene_add_option (c, "unknown", "x", NULL, NULL), ==, -1);
	return c;
}

/* The sequence an option leads to: the hero goes on from x = 100. */
static LrgCutscene *
make_after (void)
{
	g_autoptr(LrgSequence)  seq = lrg_sequence_new ();
	LrgSequenceTrack       *cuts;
	LrgCutscene            *c;

	lrg_sequence_set_length (seq, 1.0f);
	lrg_sequence_add_binding (seq, "other-guid", "player");
	key_at (seq, "other-guid", 0.0f, 100.0f, 0.5f, 0.0f);
	key_at (seq, "cam-9", 0.0f, 90.0f, 0.0f, 0.0f);
	cuts = add_track (seq, LRG_SEQUENCE_TRACK_CAMERA_CUT, NULL);
	add_cut (cuts, 0.0f, "cam-9", 0.0f);
	lrg_sequence_track_add_event (add_track (seq, LRG_SEQUENCE_TRACK_EVENT, NULL), 0.5f, "shot", NULL);
	c = lrg_cutscene_new (seq);
	g_object_set (c, "name", "after", NULL);
	return c;
}

static void
count_ids (LrgCutsceneDirector *director,
           LrgEntity3D         *entity,
           gpointer             user_data)
{
	(*(guint *) user_data)++;
}

static void
test_choice (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_choice (TRUE);
	g_autoptr(LrgCutscene)  after = make_after ();
	const gchar            *prompt = NULL, *action = NULL;
	gfloat                  left = 0.0f, p[3], rates[3] = { DT, 0.031f, 0.2f };
	guint                   i, released = 0;

	/* The clock waits at the question, at any frame rate */
	for (i = 0; i < 3; i++)
	{
		guint tries = 0;

		game_setup (&g);
		lrg_cutscene_director_play (g.director, c);
		while (lrg_cutscene_director_get_choice (g.director, NULL, NULL) == NULL && tries++ < 1000)
			frame (&g, rates[i]);
		frame (&g, rates[i]);
		g_assert_cmpfloat (lrg_cutscene_director_get_time (g.director), ==, 0.75);
		assert_at (g.player, 1.5f, 0.5f, 0.0f);
		if (i < 2)
			game_teardown (&g);
	}
	g_assert_cmpstr (lrg_cutscene_director_get_choice (g.director, &prompt, &left), ==, "shoot");
	g_assert_cmpstr (prompt, ==, "Who?");
	g_assert_cmpfloat (left, <, 2.0f);
	g_assert_cmpuint (lrg_cutscene_director_get_n_options (g.director), ==, 2);
	g_assert_cmpstr (lrg_cutscene_director_get_option (g.director, 0, &action), ==, "Him");
	g_assert_cmpstr (action, ==, "fire");
	g_assert_null (lrg_cutscene_director_get_option (g.director, 2, NULL));
	g_assert_false (lrg_cutscene_director_skip (g.director));

	/* An answer that goes somewhere else: no gap, the same hero */
	g_signal_connect (g.director, "actor-released", G_CALLBACK (count_ids), &released);
	lrg_cutscene_director_register (g.director, NULL, after);
	g_assert_false (lrg_cutscene_director_handle_action (g.director, "jump"));
	g_assert_true (lrg_cutscene_director_handle_action (g.director, "fire"));
	g_assert_true (lrg_cutscene_director_get_cutscene (g.director) == after);
	assert_at (g.player, 100.0f, 0.5f, 0.0f);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 90.0f, EPS);
	g_assert_true (lrg_cutscene_director_get_cut (g.director));
	g_assert_cmpuint (released, ==, 2);   /* the two cameras */
	g_assert_false (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
	g_string_truncate (g.log, 0);
	frames (&g, 62);
	g_assert_cmpstr (g.log->str, ==, "shot@0.50 after:finished ");
	g_assert_true (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (component (g.player, LRG_TYPE_RIGID_BODY_COMPONENT)), ==,
	                 LRG_DYNAMICS_BODY_DYNAMIC);

	/* One that goes on */
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 50);
	g_assert_true (lrg_cutscene_director_choose (g.director, 1));
	g_assert_false (lrg_cutscene_director_choose (g.director, 1));
	frames (&g, 30);
	position_of (g.player, p);
	g_assert_cmpfloat_with_epsilon (p[0], 2.5f, 0.01f);
	lrg_cutscene_director_stop (g.director);

	/* Skipping goes to the question, and from there to the end */
	g_string_truncate (g.log, 0);
	lrg_cutscene_director_play (g.director, c);
	g_assert_true (lrg_cutscene_director_skip (g.director));
	g_assert_cmpstr (lrg_cutscene_director_get_choice (g.director, NULL, NULL), ==, "shoot");
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 ");
	lrg_cutscene_director_choose (g.director, 1);
	g_assert_true (lrg_cutscene_director_skip (g.director));
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 scene:skipped ");

	/* No answer: the default, when the time is up */
	lrg_cutscene_set_choice_default (c, "shoot", 0);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 45 + 118);
	g_assert_true (lrg_cutscene_director_get_cutscene (g.director) == c);
	frames (&g, 6);
	g_assert_true (lrg_cutscene_director_get_cutscene (g.director) == after);
	game_teardown (&g);
}

static void
on_choice (LrgCutsceneDirector *director,
           const gchar         *id,
           gint                 option,
           gpointer             user_data)
{
	g_string_append_printf (user_data, "%s=%d ", id, option);
}

/* A quick-time event: the sequence does not wait. */
static void
test_quick_time (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_choice (FALSE);

	game_setup (&g);
	g_signal_connect (g.director, "choice-made", G_CALLBACK (on_choice), g.log);
	lrg_cutscene_add_choice (c, "shoot", NULL, 0.5f, FALSE);
	lrg_cutscene_add_option (c, "shoot", "Duck!", "crouch", NULL);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 60);
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (g.director), 1.0, 1e-3);
	g_assert_nonnull (lrg_cutscene_director_get_choice (g.director, NULL, NULL));
	frames (&g, 20);
	g_assert_null (lrg_cutscene_director_get_choice (g.director, NULL, NULL));
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 shoot=-1 ");
	g_assert_false (lrg_cutscene_director_handle_action (g.director, "crouch"));
	/* nobody is asked to react to what is skipped */
	lrg_cutscene_director_stop (g.director);
	lrg_cutscene_director_play (g.director, c);
	g_assert_true (lrg_cutscene_director_skip (g.director));
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	game_teardown (&g);
}

/* A part in which the player looks around and walks. */
static void
test_control (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	g_autoptr(LrgInputMap)  map = lrg_input_map_new ();
	LrgRigidBodyComponent  *body;

	game_setup (&g);
	body = component (g.player, LRG_TYPE_RIGID_BODY_COMPONENT);
	lrg_cutscene_director_add_input (g.director, G_OBJECT (map));
	lrg_sequence_track_add_event (events_of (c), 0.25f, "cutscene.control", "both 1.0");
	g_object_set (c, "mark-time", 0.25f, NULL);
	lrg_cutscene_director_play (g.director, c);
	g_assert_false (lrg_input_map_get_enabled (map));
	frames (&g, 16);
	g_assert_cmpint (lrg_cutscene_director_get_control (g.director), ==,
	                 LRG_CUTSCENE_CONTROL_CAMERA | LRG_CUTSCENE_CONTROL_MOVE);
	g_assert_true (lrg_input_map_get_enabled (map));
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (body), ==, LRG_DYNAMICS_BODY_DYNAMIC);
	g_assert_true (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));

	/* the player goes elsewhere, and the sequence does not mind */
	lrg_entity3d_set_position_xyz (g.player, -5.0f, 0.5f, -5.0f);
	frames (&g, 40);
	assert_at (g.player, -5.0f, 0.5f, -5.0f);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 0.0f, EPS);   /* the gameplay camera */
	g_assert_true (lrg_cutscene_director_is_playing (g.director));

	/* and is fetched back into the part, without a jump */
	frames (&g, 21);
	g_assert_cmpint (lrg_cutscene_director_get_control (g.director), ==, LRG_CUTSCENE_CONTROL_NONE);
	g_assert_false (lrg_input_map_get_enabled (map));
	{
		gfloat p[3];

		position_of (g.player, p);
		g_assert_cmpfloat (p[0], <, -2.0f);
	}
	frames (&g, 20);
	g_assert_cmpfloat (fabs (lrg_cutscene_director_get_time (g.director) - 97.0 / 60.0), <, 1e-3);
	assert_at (g.player, 2.0f * 97.0f / 60.0f, 0.5f, 0.0f);
	lrg_cutscene_director_stop (g.director);
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (body), ==, LRG_DYNAMICS_BODY_DYNAMIC);
	g_assert_true (lrg_input_map_get_enabled (map));
	game_teardown (&g);
}

/* Bystanders leave the stage; guards who are not in it freeze. */
static void
test_groups (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	LrgEntity3D            *walker, *ball, *far_away, *guard;
	gfloat                  p[3];

	game_setup (&g);
	walker = add_entity (g.world, "walker", 1.0f, 0.0f, 1.0f);
	ball = add_body (g.world, "ball", 2.0f, 0.5f, -1.0f);
	far_away = add_entity (g.world, "far", 50.0f, 0.0f, 0.0f);
	guard = add_entity (g.world, "guard", 30.0f, 0.0f, 0.0f);
	add_component (guard, lrg_ai_component_new ());
	lrg_entity3d_add_tag (walker, "crowd");
	lrg_entity3d_add_tag (ball, "crowd");
	lrg_entity3d_add_tag (far_away, "crowd");
	lrg_entity3d_add_tag (guard, "guard");
	g_object_set (c, "clear-tag", "crowd", "clear-radius", 6.0f, "walk-speed", 8.0f, "freeze-tags", "guard",
	              "protect-tags", "guard,crowd", NULL);
	lrg_cutscene_director_play (g.director, c);
	g_assert_false (lrg_component_get_enabled (component (guard, LRG_TYPE_AI_COMPONENT)));
	g_assert_true (lrg_cutscene_director_is_protected (g.director, guard));
	frames (&g, 100);
	position_of (walker, p);
	g_assert_cmpfloat (hypotf (p[0] - 3.33f, p[2]), >, 5.5f);
	position_of (ball, p);
	g_assert_cmpfloat (hypotf (p[0] - 3.33f, p[2]), >, 5.5f);
	assert_at (far_away, 50.0f, 0.0f, 0.0f);
	lrg_cutscene_director_stop (g.director);
	g_assert_true (lrg_component_get_enabled (component (guard, LRG_TYPE_AI_COMPONENT)));
	g_assert_false (lrg_cutscene_director_is_protected (g.director, guard));
	game_teardown (&g);
}

/* On a navigation mesh actors walk by themselves to their marks, bystanders
 * out of the way, and everybody goes on to where they were going. */
static void
test_navigation (void)
{
	const gfloat               floor[18] = {
		-20, 0, -20,  20, 0, -20,  20, 0, 20,
		-20, 0, -20,  20, 0, 20,  -20, 0, 20
	};
	Game                       g;
	g_autoptr(LrgCutscene)     c = make_scene ();
	g_autoptr(LrgNavBake)      bake = lrg_nav_bake_new ();
	g_autoptr(LrgNavPolyMesh)  mesh = NULL;
	g_autoptr(GError)          error = NULL;
	LrgEntity3D               *guard, *walker;
	LrgNavAgentComponent      *agent, *other;
	const gfloat               goal[3] = { 10.0f, 0.0f, 10.0f };
	const gfloat               far_goal[3] = { 3.0f, 0.0f, 0.0f };
	gfloat                     p[3], to[3], last[3];
	guint                      i;

	game_setup (&g);
	lrg_nav_bake_set_agent (bake, 0.3f, 1.8f, 50.0f, 0.45f);
	lrg_nav_bake_add_triangles (bake, floor, G_N_ELEMENTS (floor), TRUE);
	mesh = lrg_nav_bake_bake (bake, NULL, NULL, &error);
	g_assert_no_error (error);
	lrg_world3d_set_navigation (g.world, mesh);
	guard = add_entity (g.world, "guard", 0.0f, 0.0f, 5.0f);
	agent = add_component (guard, lrg_nav_agent_component_new ());
	lrg_nav_agent_component_set_speed (agent, 4.0f);
	walker = add_entity (g.world, "walker", 1.0f, 0.0f, 1.0f);
	lrg_entity3d_add_tag (walker, "crowd");
	other = add_component (walker, lrg_nav_agent_component_new ());
	lrg_nav_agent_component_set_speed (other, 6.0f);
	g_assert_true (lrg_nav_agent_component_set_destination (agent, goal));
	lrg_nav_agent_component_set_destination (other, far_goal);
	frames (&g, 20);

	lrg_cutscene_director_set_role (g.director, "player", guard);
	for (i = 0; i < 2; i++)
		key (lrg_cutscene_get_sequence (c), "actor-1", LRG_SEQUENCE_CHANNEL_LOCATION_Y, 2.0f * (gfloat) i, 0.0f);
	g_object_set (c, "mark", LRG_CUTSCENE_MARK_WALK, "clear-tag", "crowd", "clear-radius", 5.0f, NULL);
	lrg_cutscene_director_play (g.director, c);
	g_assert_cmpint (lrg_cutscene_director_get_state (g.director), ==, LRG_CUTSCENE_STATE_GATHERING);
	position_of (guard, last);
	for (i = 0; lrg_cutscene_director_get_state (g.director) == LRG_CUTSCENE_STATE_GATHERING; i++)
	{
		g_assert_cmpuint (i, <, 280);   /* it arrives, not the time runs out */
		frame (&g, DT);
		position_of (guard, p);
		g_assert_cmpfloat (hypotf (p[0] - last[0], p[2] - last[2]), <, 0.12f);
		memcpy (last, p, sizeof p);
	}
	g_assert_cmpfloat (hypotf (p[0], p[2]), <, 0.3f);
	g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (agent)));
	frames (&g, 60);
	position_of (guard, p);
	g_assert_cmpfloat_with_epsilon (p[0], (gfloat) lrg_cutscene_director_get_time (g.director) * 2.0f, 0.01f);
	position_of (walker, to);
	g_assert_cmpfloat (hypotf (to[0] - p[0], to[2] - p[2]), >, 4.5f);

	/* Free again: on to where it was going, from where it is */
	lrg_cutscene_director_stop (g.director);
	g_assert_true (lrg_component_get_enabled (LRG_COMPONENT (agent)));
	g_assert_true (lrg_nav_agent_component_get_destination (agent, to));
	g_assert_cmpfloat_with_epsilon (to[0], 10.0f, 0.2f);
	g_assert_cmpfloat_with_epsilon (to[2], 10.0f, 0.2f);
	frame (&g, DT);
	position_of (guard, last);
	g_assert_cmpfloat (hypotf (last[0] - p[0], last[2] - p[2]), <, 0.12f);
	frames (&g, 300);
	position_of (guard, p);
	g_assert_cmpfloat (hypotf (p[0] - 10.0f, p[2] - 10.0f), <, 0.5f);
	game_teardown (&g);
}

/* ==========================================================================
 * Save games, other machines
 * ========================================================================== */

static void
test_save (void)
{
	Game                       g, loaded;
	g_autoptr(LrgCutscene)     c = make_scene ();
	g_autoptr(LrgInputMap)     map = lrg_input_map_new ();
	g_autoptr(LrgSaveContext)  out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext)  in = NULL;
	g_autofree gchar          *text = NULL;
	g_autoptr(GError)          error = NULL;
	LrgRigidBodyComponent     *body;
	LrgComponent              *ai;
	gfloat                     p[3];

	game_setup (&g);
	body = component (g.player, LRG_TYPE_RIGID_BODY_COMPONENT);
	ai = component (g.player, LRG_TYPE_AI_COMPONENT);
	lrg_cutscene_director_add_input (g.director, G_OBJECT (map));
	g_object_set (c, "handback", LRG_CUTSCENE_HANDBACK_RESTORE, "time-scale", 0.5f, NULL);
	position_of (g.player, p);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 30);

	/* While it is saved the world is the game's */
	lrg_cutscene_director_begin_save (g.director);
	g_assert_true (lrg_component_get_enabled (ai));
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (body), ==, LRG_DYNAMICS_BODY_DYNAMIC);
	g_assert_true (lrg_input_map_get_enabled (map));
	g_assert_cmpfloat (lrg_world3d_get_time_scale (g.world), ==, 1.0f);
	assert_at (g.player, p[0], p[1], p[2]);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (g.director), out, &error));
	lrg_cutscene_director_end_save (g.director);
	g_assert_false (lrg_component_get_enabled (ai));
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (body), ==, LRG_DYNAMICS_BODY_KINEMATIC);
	g_assert_false (lrg_input_map_get_enabled (map));
	assert_at (g.player, 1.0f, 0.5f, 0.0f);
	frames (&g, 30);
	assert_at (g.player, 2.0f, 0.5f, 0.0f);
	lrg_cutscene_director_stop (g.director);
	assert_at (g.player, p[0], p[1], p[2]);
	g_assert_true (lrg_component_get_enabled (ai));

	/* Loaded into a new game it goes on from there */
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	game_setup (&loaded);
	lrg_cutscene_director_register (loaded.director, NULL, c);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (loaded.director), in, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_cutscene_director_is_playing (loaded.director));
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (loaded.director), 0.5, 1e-4);
	assert_at (loaded.player, 1.0f, 0.5f, 0.0f);
	g_string_truncate (loaded.log, 0);
	frames (&loaded, 91);
	g_assert_cmpstr (loaded.log->str, ==, "key=gold@1.50 end@2.00 scene:finished ");
	game_teardown (&loaded);
	game_teardown (&g);
}

static void
test_sync (void)
{
	Game                    a, b;
	g_autoptr(LrgCutscene)  c = make_scene ();
	g_autoptr(GVariant)     sync = NULL;
	g_autoptr(GVariant)     nothing = NULL;
	g_autoptr(GVariant)     junk = g_variant_ref_sink (g_variant_new_parsed ("{'cutscene': <1>, 'time': <'x'>}"));
	g_autoptr(GVariant)     nan = g_variant_ref_sink (g_variant_new_parsed ("{'cutscene': <'scene'>, 'time': <-1.0>}"));
	const gfloat            place[3] = { 10.0f, 0.0f, 0.0f };
	LrgEntity3D            *guard;

	game_setup (&a);
	game_setup (&b);
	lrg_cutscene_director_register (a.director, NULL, c);
	lrg_cutscene_director_register (b.director, NULL, c);
	/* over there somebody else is "nearest" */
	lrg_cutscene_bind (c, "player", "nearest:guard");
	guard = add_entity (a.world, "guard-1", 10.0f, 0.0f, 0.0f);
	lrg_entity3d_add_tag (guard, "guard");
	guard = add_entity (b.world, "guard-2", 10.0f, 0.0f, 0.0f);
	lrg_entity3d_add_tag (guard, "guard");
	guard = add_entity (b.world, "guard-1", 90.0f, 0.0f, 0.0f);
	lrg_entity3d_add_tag (guard, "guard");

	g_assert_false (lrg_cutscene_director_apply_sync (b.director, junk, 0.0f));
	g_assert_false (lrg_cutscene_director_apply_sync (b.director, nan, 0.0f));
	lrg_cutscene_director_play_at (a.director, c, place, 0.0f);
	frames (&a, 30);
	sync = lrg_cutscene_director_get_sync (a.director);
	g_assert_true (lrg_cutscene_director_apply_sync (b.director, sync, 0.1f));
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (b.director), 0.6, 1e-4);
	assert_at (guard, 11.2f, 0.5f, 0.0f);
	g_assert_cmpstr (b.log->str, ==, "");   /* what is past is past */
	g_assert_cmpfloat_with_epsilon (view_x (&b), 30.0f, EPS);

	/* Close enough is left alone; a late one catches up */
	g_assert_true (lrg_cutscene_director_apply_sync (b.director, sync, 0.15f));
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (b.director), 0.6, 1e-4);
	g_assert_true (lrg_cutscene_director_apply_sync (b.director, sync, 1.2f));
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (b.director), 1.7, 1e-4);
	g_assert_cmpstr (b.log->str, ==, "key=gold@1.50 ");

	lrg_cutscene_director_stop (a.director);
	nothing = lrg_cutscene_director_get_sync (a.director);
	g_assert_true (lrg_cutscene_director_apply_sync (b.director, nothing, 0.0f));
	g_assert_false (lrg_cutscene_director_is_playing (b.director));
	game_teardown (&a);
	game_teardown (&b);
}

/* ==========================================================================
 * Where cutscenes come from
 * ========================================================================== */

static void
test_file (void)
{
	g_autofree gchar       *dir = g_dir_make_tmp ("lrg-cutscene-XXXXXX", NULL);
	g_autofree gchar       *seq_path = g_build_filename (dir, "shot.rseq", NULL);
	g_autofree gchar       *path = g_build_filename (dir, "scene.rcutscene", NULL);
	g_autofree gchar       *level_path = g_build_filename (dir, "town.rlevel", NULL);
	g_autofree gchar       *first = NULL;
	g_autofree gchar       *second = NULL;
	g_autoptr(LrgCutscene)  c = make_choice (TRUE);
	g_autoptr(LrgCutscene)  back = NULL;
	g_autoptr(LrgCutscene)  bare = NULL;
	g_autoptr(LrgCutscene)  bad = NULL;
	g_autoptr(GError)       error = NULL;
	gfloat                  blend = 0.0f;
	gint                    mark = 0;
	gboolean                hud = TRUE;

	g_assert_true (lrg_sequence_save_to_file (lrg_cutscene_get_sequence (c), seq_path, &error));
	g_object_set (c, "sequence-path", "shot.rseq", "blend-in", 0.35f, "hide-hud", FALSE, "mark",
	              LRG_CUTSCENE_MARK_WALK, "priority", 3, NULL);
	lrg_cutscene_bind (c, "player", "role:player");
	lrg_cutscene_set_role_hold (c, "player", LRG_CUTSCENE_HOLD_AI | LRG_CUTSCENE_HOLD_PHYSICS);
	lrg_cutscene_set_role_handback (c, "player", LRG_CUTSCENE_HANDBACK_RESTORE);
	lrg_cutscene_set_role_required (c, "player", TRUE);
	lrg_cutscene_set_choice_default (c, "shoot", 1);
	g_assert_true (lrg_cutscene_save_to_file (c, path, &error));
	g_assert_no_error (error);

	back = lrg_cutscene_new_from_file (path, &error);
	g_assert_no_error (error);
	g_object_get (back, "blend-in", &blend, "hide-hud", &hud, "mark", &mark, NULL);
	g_assert_cmpfloat (blend, ==, 0.35f);
	g_assert_false (hud);
	g_assert_cmpint (mark, ==, LRG_CUTSCENE_MARK_WALK);
	g_assert_cmpstr (lrg_cutscene_get_name (back), ==, "scene");
	g_assert_true (lrg_sequence_equal (lrg_cutscene_get_sequence (c), lrg_cutscene_get_sequence (back)));
	first = lrg_cutscene_to_data (c, NULL);
	second = lrg_cutscene_to_data (back, NULL);
	g_assert_cmpstr (first, ==, second);
	g_assert_nonnull (strstr (first, "ai,physics"));

	/* A sequence alone will do */
	bare = lrg_cutscene_new_from_file (seq_path, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_cutscene_get_name (bare), ==, seq_path);

	bad = lrg_cutscene_new_from_data ("type: sequence\n", -1, NULL, &error);
	g_assert_null (bad);
	g_assert_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_INVALID);
	g_clear_error (&error);
	bad = lrg_cutscene_new_from_data ("type: cutscene\nversion: 9\n", -1, NULL, &error);
	g_assert_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_VERSION);
	g_clear_error (&error);
	bad = lrg_cutscene_new_from_file ("/nonexistent.rcutscene", &error);
	g_assert_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_IO);
	g_clear_error (&error);

	/* A branch by path: the settings of the first one, another sequence */
	{
		Game g;

		game_setup (&g);
		lrg_cutscene_add_option (back, "shoot", "Again", "again", "shot.rseq");
		g_object_set (back, "mark", LRG_CUTSCENE_MARK_WARP, NULL);
		lrg_cutscene_director_play (g.director, back);
		frames (&g, 50);
		g_assert_true (lrg_cutscene_director_handle_action (g.director, "again"));
		assert_at (g.player, 0.0f, 0.5f, 0.0f);
		g_assert_false (lrg_cutscene_director_is_hud_hidden (g.director));
		frames (&g, 50);
		g_assert_cmpstr (lrg_cutscene_director_get_choice (g.director, NULL, NULL), ==, "shoot");
		game_teardown (&g);
	}

	/* From a level file: a trigger with a cutscene next to it */
	{
		static const gchar *text =
			"version: 1\n"
			"name: town\n"
			"nodes:\n"
			"  - name: Gate\n"
			"    transform: {location: [0, 0, 0], rotation: [0, 0, 0], scale: [1, 1, 1]}\n"
			"    components:\n"
			"      - type: trigger\n"
			"        props:\n"
			"          shape: sphere\n"
			"          radius: 2.0\n"
			"          filter-tag: hero\n"
			"      - type: cutscene\n"
			"        props:\n"
			"          cutscene-path: shot.rseq\n";
		Game                     g;
		g_autoptr(LrgLevel)      level = NULL;
		LrgCutsceneComponent    *start;

		game_setup (&g);
		lrg_engine_startup (lrg_engine_get_default (), NULL);
		lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
		g_assert_true (g_file_set_contents (level_path, text, -1, &error));
		level = lrg_level_load_world3d (level_path, g.world, &error);
		g_assert_no_error (error);
		start = component (lrg_world3d_find_by_name (g.world, "Gate"), LRG_TYPE_CUTSCENE_COMPONENT);
		g_assert_nonnull (start);
		g_assert_nonnull (lrg_cutscene_component_get_cutscene (start));
		lrg_entity3d_add_tag (g.player, "hero");
		lrg_entity3d_set_position_xyz (g.player, 0.0f, 0.5f, 6.0f);
		frames (&g, 3);
		g_assert_false (lrg_cutscene_director_is_playing (g.director));
		lrg_entity3d_set_position_xyz (g.player, 0.0f, 0.5f, 1.0f);
		frames (&g, 2);
		g_assert_true (lrg_cutscene_director_is_playing (g.director));
		game_teardown (&g);
	}

	g_unlink (seq_path);
	g_unlink (path);
	g_unlink (level_path);
	g_rmdir (dir);
}

static void
test_component (void)
{
	Game                         g;
	g_autoptr(LrgCutscene)       c = make_scene ();
	LrgEntity3D                 *gate;
	LrgCutsceneComponent        *start;
	LrgTriggerComponent         *trigger;
	gboolean                     played = FALSE;
	const gfloat                 up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                       q[4];

	game_setup (&g);
	gate = add_entity (g.world, "gate", 0.0f, 0.0f, -20.0f);
	lrg_math3d_quat_from_axis_angle (up, (gfloat) G_PI * 0.5f, q);
	lrg_entity3d_set_rotation (gate, q);
	start = add_component (gate, lrg_cutscene_component_new ());
	trigger = add_component (gate, lrg_trigger_component_new_sphere (3.0f));
	lrg_trigger_component_set_filter_tag (trigger, "hero");
	lrg_cutscene_component_set_cutscene (start, c);
	g_object_set (start, "anchored", TRUE, "visitor-role", "player", NULL);
	frames (&g, 2);

	/* The car may pass */
	lrg_entity3d_set_position_xyz (g.car, 0.0f, 0.5f, -20.0f);
	frames (&g, 2);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	lrg_entity3d_set_position_xyz (g.car, 40.0f, 0.5f, 0.0f);

	/* Whoever has the tag plays the hero */
	lrg_cutscene_director_set_role (g.director, "player", NULL);
	lrg_entity3d_add_tag (g.player, "hero");
	lrg_entity3d_set_position_xyz (g.player, 1.0f, 0.5f, -20.0f);
	frame (&g, DT);
	g_assert_true (lrg_cutscene_director_is_playing (g.director));
	g_assert_true (lrg_cutscene_director_get_role (g.director, "player") == g.player);
	assert_at (g.player, 0.0f, 0.5f, -20.0f);
	g_object_get (start, "played", &played, NULL);
	g_assert_true (played);
	frames (&g, 30);
	assert_at (g.player, 0.0f, 0.5f, -21.0f);
	lrg_cutscene_director_stop (g.director);

	/* Once is once, for the trigger */
	lrg_entity3d_set_position_xyz (g.player, 30.0f, 0.5f, 0.0f);
	frames (&g, 3);
	lrg_entity3d_set_position_xyz (g.player, 0.0f, 0.5f, -20.0f);
	frames (&g, 3);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	g_assert_cmpuint (lrg_cutscene_component_play (start), !=, 0);
	game_teardown (&g);

	/* With the level, and before there is a director */
	{
		g_autoptr(LrgWorld3D)           world = lrg_world3d_new ();
		g_autoptr(LrgCutsceneDirector)  director = NULL;

		gate = add_entity (world, "gate", 0.0f, 0.0f, 0.0f);
		start = lrg_cutscene_component_new ();
		g_object_set (start, "autoplay", TRUE, "cutscene", c, NULL);
		add_component (gate, start);
		g_test_expect_message (NULL, G_LOG_LEVEL_MESSAGE, "*no LrgCutsceneDirector*");
		lrg_world3d_step (world, DT);
		g_test_assert_expected_messages ();
		director = lrg_cutscene_director_new (world);
		lrg_world3d_step (world, DT);
		g_assert_true (lrg_cutscene_director_is_playing (director));
	}
}

static void
test_story (void)
{
	Game                       g;
	g_autoptr(LrgCutscene)     c = make_scene ();
	g_autoptr(LrgDialogTree)   tree = lrg_dialog_tree_new ("talk");
	g_autoptr(LrgDialogRunner) runner = lrg_dialog_runner_new ();
	LrgDialogNode             *n1 = lrg_dialog_node_new ("a");
	LrgDialogNode             *n2 = lrg_dialog_node_new ("b");
	g_autoptr(LrgQuestDef)     quest = lrg_quest_def_new ("bank");
	g_autoptr(LrgQuestLog)     log = lrg_quest_log_new ();
	g_autoptr(GError)          error = NULL;

	game_setup (&g);
	lrg_cutscene_director_register (g.director, "robbery", c);
	lrg_dialog_node_set_metadata_value (n1, "cutscene", "robbery");
	lrg_dialog_node_set_metadata_value (n1, "cutscene-then", "advance");
	lrg_dialog_node_set_next_node_id (n1, "b");
	lrg_dialog_tree_add_node (tree, n1);
	lrg_dialog_tree_add_node (tree, n2);
	lrg_dialog_tree_set_start_node_id (tree, "a");
	lrg_dialog_runner_set_tree (runner, tree);
	lrg_cutscene_director_watch_dialog (g.director, runner);
	lrg_cutscene_director_watch_dialog (g.director, runner);
	g_assert_true (lrg_dialog_runner_start (runner, &error));
	g_assert_true (lrg_cutscene_director_is_playing (g.director));
	g_assert_true (lrg_dialog_runner_get_current_node (runner) == n1);
	frames (&g, 121);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	g_assert_true (lrg_dialog_runner_get_current_node (runner) == n2);

	lrg_cutscene_director_watch_quests (g.director, log);
	lrg_cutscene_director_register (g.director, "quest:bank:started", c);
	lrg_quest_log_start_quest (log, quest);
	g_assert_true (lrg_cutscene_director_is_playing (g.director));

	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*nowhere*");
	lrg_dialog_node_set_metadata_value (n1, "cutscene", "nowhere");
	lrg_dialog_runner_start (runner, NULL);
	g_test_assert_expected_messages ();
	game_teardown (&g);
}

static void
on_hint (LrgCutsceneDirector *director,
         const gchar         *camera,
         gdouble              seconds,
         gdouble              x,
         gdouble              y,
         gdouble              z,
         gpointer             user_data)
{
	g_string_append_printf (user_data, "%s:%.1f:%.0f ", camera, seconds, x);
}

static void
on_voice (LrgCutsceneDirector *director,
          LrgEntity3D         *entity,
          const gchar         *sound,
          gdouble              time,
          gpointer             user_data)
{
	gdouble *last = user_data;

	g_assert_cmpstr (sound, ==, "voice:hello");
	g_assert_cmpstr (lrg_entity3d_get_name (entity), ==, "hero");
	g_assert_cmpfloat (time, >, *last);
	*last = time;
}

static void
test_hints (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	g_autoptr(GString)      hints = g_string_new (NULL);
	LrgSequenceTrack       *voice;
	gdouble                 last = -1.0;

	game_setup (&g);
	g_signal_connect (g.director, "preload-hint", G_CALLBACK (on_hint), hints);
	lrg_cutscene_director_prepare (g.director, c);
	g_assert_cmpstr (hints->str, ==, "cam-1:0.0:20 cam-2:1.0:40 ");
	g_string_truncate (hints, 0);
	g_object_set (c, "preload-lead", 0.5f, NULL);
	voice = add_track (lrg_cutscene_get_sequence (c), LRG_SEQUENCE_TRACK_AUDIO, "actor-1");
	lrg_sequence_track_add_audio (voice, 0.25f, "voice:hello", 1.0f, 0.5f);
	g_signal_connect (g.director, "lip-sync", G_CALLBACK (on_voice), &last);
	lrg_cutscene_director_play (g.director, c);
	g_assert_cmpstr (hints->str, ==, "cam-1:0.0:20 ");
	frames (&g, 28);
	g_assert_cmpstr (hints->str, ==, "cam-1:0.0:20 ");
	frames (&g, 3);
	g_assert_cmpstr (hints->str, ==, "cam-1:0.0:20 cam-2:0.5:40 ");
	frames (&g, 40);
	g_assert_cmpfloat (last, >, 0.45);
	g_assert_cmpfloat (last, <, 0.5);
	game_teardown (&g);
}

/* A visual script starts one with a plain call node. */
static void
test_visual_script (void)
{
	Game                          g;
	g_autoptr(LrgCutscene)        c = make_scene ();
	g_autoptr(LrgVscriptProgram)  program = lrg_vscript_program_new ();
	g_autoptr(LrgScriptingGraph)  script = lrg_scripting_graph_new ();
	LrgVscriptGraph              *main_graph = lrg_vscript_program_get_main (program);
	LrgVscriptNode               *call;
	LrgCutsceneComponent         *start;
	g_autofree gchar             *text = NULL;
	g_autoptr(GError)             error = NULL;
	GValue                        self = G_VALUE_INIT;

#ifdef G_OS_WIN32
	g_test_skip ("the typelib names the library of Linux");
	return;
#endif
	/* The typelib of this build, as the scripting tests find it */
	if (g_getenv ("GI_TYPELIB_PATH") == NULL)
	{
		g_autofree gchar *dir = (g_getenv ("LRG_TYPELIB_PATH") != NULL)
		                        ? g_strdup (g_getenv ("LRG_TYPELIB_PATH"))
		                        : g_test_build_filename (G_TEST_BUILT, "..", "..", "..", "..", "build", "release", "gir", NULL);

		g_setenv ("GI_TYPELIB_PATH", dir, TRUE);
	}
	{
		g_autofree gchar *typelib = g_build_filename (g_getenv ("GI_TYPELIB_PATH"), "Libregnum-1.typelib", NULL);

		if (!g_file_test (typelib, G_FILE_TEST_EXISTS))
		{
			g_test_skip ("No Libregnum typelib in this build");
			return;
		}
	}

	game_setup (&g);
	start = add_component (add_entity (g.world, "gate", 0.0f, 0.0f, 0.0f), lrg_cutscene_component_new ());
	lrg_cutscene_component_set_cutscene (start, c);

	lrg_vscript_graph_create_node (main_graph, "event.start", "start", 0.0, 0.0, &error);
	lrg_vscript_graph_create_node (main_graph, "value.self", "me", 0.0, 0.0, &error);
	call = lrg_vscript_graph_create_node (main_graph, "gi.call", "play", 0.0, 0.0, &error);
	g_assert_no_error (error);
	lrg_vscript_node_set_param (call, "function", g_variant_new_string ("Libregnum.CutsceneComponent.play"));
	g_assert_true (lrg_vscript_program_connect (program, NULL, "me", "value", "play", "object", &error));
	g_assert_true (lrg_vscript_program_connect (program, NULL, "start", "then", "play", "exec", &error));
	text = lrg_vscript_program_to_data (program, &error);
	g_assert_no_error (error);

	g_value_init (&self, G_TYPE_OBJECT);
	g_value_set_object (&self, start);
	lrg_scripting_set_global (LRG_SCRIPTING (script), "self", &self, NULL);
	g_value_unset (&self);
	g_assert_true (lrg_scripting_load_string (LRG_SCRIPTING (script), "gate", text, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_cutscene_director_is_playing (g.director));
	game_teardown (&g);
}

/* A sequence that goes round plays until somebody ends it. */
static void
test_loop (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();

	game_setup (&g);
	lrg_sequence_set_play_mode (lrg_cutscene_get_sequence (c), LRG_SEQUENCE_PLAY_LOOP);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 150);
	g_assert_true (lrg_cutscene_director_is_playing (g.director));
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (g.director), 0.5, 0.01);
	g_assert_true (lrg_cutscene_director_skip (g.director));
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	game_teardown (&g);
}

/* What the engine classes got for this, on their own. */
static void
count_event (LrgSequencePlayer *player,
             LrgSequenceTrack  *track,
             const gchar       *name,
             const gchar       *payload,
             gfloat             time,
             gboolean           reverse,
             gpointer           user_data)
{
	(*(guint *) user_data)++;
}

static void
count_late (LrgWorld3D *world,
            gfloat      delta,
            gpointer    user_data)
{
	*(gfloat *) user_data += delta;
}

static void
test_hooks (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgCutscene)        c = make_scene ();
	g_autoptr(LrgSequencePlayer)  player = lrg_sequence_player_new (lrg_cutscene_get_sequence (c));
	g_autoptr(GPtrArray)          cuts = NULL;
	LrgEntity3D                  *e = add_entity (world, "actor-1", 0.0f, 0.0f, 0.0f);
	LrgEntity3D                  *cam = add_entity (world, "cam-1", 0.0f, 0.0f, 0.0f);
	const gfloat                  place[3] = { 0.0f, 0.0f, 7.0f };
	gfloat                        late = 0.0f;
	guint                         n = 0;

	/* The clock of the caller; the world's camera is not touched */
	add_component (cam, lrg_camera_component_new ());
	lrg_sequence_player_set_world (player, world);
	g_assert_true (lrg_sequence_player_get_drives_camera (player));
	lrg_sequence_player_set_drives_camera (player, FALSE);
	g_signal_connect (player, "event", G_CALLBACK (count_event), &n);
	lrg_sequence_player_advance_to (player, 0.0f);
	g_assert_cmpuint (n, ==, 1);
	lrg_sequence_player_advance_to (player, 1.0f);
	g_assert_cmpuint (n, ==, 2);
	g_assert_cmpfloat (lrg_sequence_player_get_time (player), ==, 1.0f);
	g_assert_null (lrg_sequence_player_get_camera_binding (player));
	assert_at (e, 2.0f, 0.5f, 0.0f);
	lrg_sequence_player_advance_to (player, 0.5f);   /* not backwards */
	g_assert_cmpfloat (lrg_sequence_player_get_time (player), ==, 1.0f);
	lrg_sequence_player_advance_to (player, 99.0f);
	g_assert_cmpfloat (lrg_sequence_player_get_time (player), ==, 2.0f);
	g_assert_cmpuint (n, ==, 4);

	lrg_sequence_player_set_binding_enabled (player, "actor-1", FALSE);
	lrg_sequence_player_set_time (player, 0.0f);
	assert_at (e, 4.0f, 0.5f, 0.0f);
	lrg_sequence_player_set_binding_enabled (player, "actor-1", TRUE);
	lrg_sequence_player_set_anchor (player, place, NULL);
	lrg_sequence_player_set_time (player, 1.0f);
	assert_at (e, 2.0f, 0.5f, 7.0f);
	lrg_sequence_player_set_anchor (player, NULL, NULL);
	lrg_sequence_player_set_time (player, 1.0f);
	assert_at (e, 2.0f, 0.5f, 0.0f);

	cuts = lrg_sequence_player_get_camera_cuts (player);
	g_assert_cmpuint (cuts->len, ==, 2);
	g_assert_cmpstr (((LrgSequenceSection *) g_ptr_array_index (cuts, 1))->name, ==, "cam-2");

	g_signal_connect (world, "late-updated", G_CALLBACK (count_late), &late);
	lrg_world3d_set_time_scale (world, 0.25f);
	lrg_world3d_step (world, 1.0f);
	g_assert_cmpfloat (late, ==, 0.25f);
	lrg_world3d_set_time_scale (world, -3.0f);
	g_assert_cmpfloat (lrg_world3d_get_time_scale (world), ==, 0.0f);
}

/* A game's own controller stops like the engine's do, late comers too. */
static void
test_controllers (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = lrg_cutscene_new (NULL);
	g_autoptr(LrgCutscene)  scene = make_scene ();
	g_autoptr(LrgInputMap)  map = lrg_input_map_new ();
	g_autoptr(LrgLabel)     hud = lrg_label_new ("x");
	g_autoptr(GError)       error = NULL;
	LrgComponent           *own;

	game_setup (&g);
	own = add_component (g.player, lrg_spawn_component_new ());
	lrg_cutscene_director_add_controller_type (g.director, LRG_TYPE_SPAWN_COMPONENT);
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, c), ==, 0);   /* no sequence */
	lrg_cutscene_set_sequence (c, lrg_cutscene_get_sequence (scene));
	lrg_cutscene_set_role_mark (c, "player", LRG_CUTSCENE_MARK_BLEND);
	lrg_cutscene_director_register (g.director, "own", c);
	g_assert_true (lrg_cutscene_director_lookup (g.director, "own") == c);
	g_assert_null (lrg_cutscene_director_lookup (g.director, "other"));
	g_assert_cmpuint (lrg_cutscene_director_play_name (g.director, "other.rcutscene", &error), ==, 0);
	g_assert_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_IO);
	g_assert_cmpuint (lrg_cutscene_director_play_name (g.director, "own", NULL), !=, 0);
	assert_at (g.player, 1.0f, 0.5f, 2.0f);   /* the role's mark: it glides */
	g_assert_false (lrg_component_get_enabled (own));
	g_assert_true (lrg_sequence_player_get_sequence (lrg_cutscene_director_get_player (g.director)) ==
	               lrg_cutscene_get_sequence (c));

	lrg_cutscene_director_add_input (g.director, G_OBJECT (map));
	lrg_cutscene_director_add_hud (g.director, G_OBJECT (hud));
	g_assert_false (lrg_input_map_get_enabled (map));
	g_assert_false (lrg_widget_get_visible (LRG_WIDGET (hud)));
	lrg_cutscene_director_remove_input (g.director, G_OBJECT (map));
	lrg_cutscene_director_remove_hud (g.director, G_OBJECT (hud));
	g_assert_true (lrg_input_map_get_enabled (map));
	g_assert_true (lrg_widget_get_visible (LRG_WIDGET (hud)));

	/* From code, without a blend: a cut to the game's camera and back */
	lrg_cutscene_director_set_control (g.director, LRG_CUTSCENE_CONTROL_CAMERA, 0.0f);
	g_assert_true (lrg_cutscene_director_get_cut (g.director));
	frame (&g, DT);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 0.0f, EPS);
	lrg_cutscene_director_set_control (g.director, LRG_CUTSCENE_CONTROL_NONE, 0.0f);
	frame (&g, DT);
	g_assert_cmpfloat_with_epsilon (view_x (&g), 20.0f, EPS);
	lrg_cutscene_director_stop (g.director);
	g_assert_true (lrg_component_get_enabled (own));
	game_teardown (&g);
}

/* ==========================================================================
 * Hard cases
 * ========================================================================== */

typedef struct
{
	LrgCutscene *next;
	guint        done;
	guint        id;
} Follow;

/* The event that ends one cutscene and starts another */
static void
replace_on_key (LrgCutsceneDirector *director,
                const gchar         *name,
                const gchar         *payload,
                gfloat               time,
                gpointer             user_data)
{
	Follow *f = user_data;

	if (f->done++ > 0)
		return;
	lrg_cutscene_director_stop (director);
	f->id = lrg_cutscene_director_play (director, f->next);
}

/* A cutscene an event of another one starts is not taken for the first:
 * not ended by its skip, and its own orders count. */
static void
test_replaced (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  a = make_scene ();
	g_autoptr(LrgCutscene)  b = make_scene ();
	Follow                  f = { NULL, 0, 0 };
	guint                   way;

	g_object_set (b, "name", "b", NULL);
	lrg_sequence_track_add_event (events_of (b), 0.0f, "cutscene.subtitle", "5|Hello");
	f.next = b;
	for (way = 0; way < 2; way++)
	{
		game_setup (&g);
		f.done = 0;
		g_signal_connect (g.director, "event::key", G_CALLBACK (replace_on_key), &f);
		lrg_cutscene_director_play (g.director, a);
		frames (&g, 30);
		if (way == 0)
			g_assert_true (lrg_cutscene_director_skip (g.director));
		else
			frame (&g, 1.2f);
		g_assert_cmpuint (f.done, ==, 1);
		g_assert_true (lrg_cutscene_director_is_playing (g.director));
		g_assert_true (lrg_cutscene_director_get_cutscene (g.director) == b);
		g_assert_cmpstr (lrg_cutscene_director_get_subtitle (g.director, NULL), ==, "Hello");
		g_assert_cmpfloat (lrg_cutscene_director_get_time (g.director), <, 0.01);
		g_string_truncate (g.log, 0);
		frames (&g, 121);
		g_assert_nonnull (strstr (g.log->str, "b:finished"));
		game_teardown (&g);
	}
}

static void
stop_on_taken (LrgCutsceneDirector *director,
               LrgEntity3D         *entity,
               gpointer             user_data)
{
	(*(guint *) user_data)++;
	lrg_cutscene_director_stop (director);
}

static void
play_on_released (LrgCutsceneDirector *director,
                  LrgEntity3D         *entity,
                  gpointer             user_data)
{
	Follow *f = user_data;

	if (f->done++ == 0)
		f->id = lrg_cutscene_director_play (director, f->next);
}

static LrgEntity3D *
meddle (LrgCutsceneDirector *director,
        LrgCutscene         *cutscene,
        const gchar         *binding,
        const gchar         *name,
        gpointer             user_data)
{
	lrg_cutscene_director_stop (director);
	return NULL;
}

/* Handlers that hear of actors come when everything is done, and may do
 * anything as well. */
static void
test_actor_handlers (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  a = make_scene ();
	g_autoptr(LrgCutscene)  b = make_scene ();
	Follow                  f = { NULL, 0, 0 };
	guint                   taken = 0;
	gulong                  id;

	game_setup (&g);
	g_object_set (b, "name", "b", NULL);
	id = g_signal_connect (g.director, "actor-taken", G_CALLBACK (stop_on_taken), &taken);
	g_object_set (a, "blend-out", 0.5f, "freeze-tags", "guard", NULL);
	lrg_cutscene_director_play (g.director, a);
	g_assert_cmpuint (taken, ==, 3);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	g_assert_true (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
	g_assert_false (lrg_cutscene_director_is_input_blocked (g.director));
	g_signal_handler_disconnect (g.director, id);

	/* The next one begins while the first is given back */
	f.next = b;
	id = g_signal_connect (g.director, "actor-released", G_CALLBACK (play_on_released), &f);
	lrg_cutscene_director_play (g.director, a);
	frames (&g, 10);
	lrg_cutscene_director_stop (g.director);
	g_assert_cmpuint (f.id, !=, 0);
	g_assert_cmpint (lrg_cutscene_director_get_state (g.director), ==, LRG_CUTSCENE_STATE_PLAYING);
	g_assert_true (lrg_cutscene_director_get_cutscene (g.director) == b);
	g_assert_true (lrg_cutscene_director_is_actor (g.director, g.player));
	frames (&g, 60);
	assert_at (g.player, 2.0f, 0.5f, 0.0f);
	lrg_cutscene_director_stop (g.director);
	g_signal_handler_disconnect (g.director, id);
	g_assert_true (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
	g_assert_cmpint (lrg_rigid_body_component_get_body_kind (component (g.player, LRG_TYPE_RIGID_BODY_COMPONENT)), ==,
	                 LRG_DYNAMICS_BODY_DYNAMIC);

	/* Stopped before it began */
	lrg_cutscene_director_stop (g.director);
	g_string_truncate (g.log, 0);
	id = g_signal_connect (g.director, "resolve-binding", G_CALLBACK (meddle), NULL);
	lrg_cutscene_director_play (g.director, b);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 b:stopped ");
	g_signal_handler_disconnect (g.director, id);
	lrg_cutscene_director_play (g.director, b);
	g_assert_true (lrg_cutscene_director_is_playing (g.director));

	/* Leaving the world nothing new starts */
	f.done = 0;
	g_signal_connect (g.director, "actor-released", G_CALLBACK (play_on_released), &f);
	lrg_cutscene_director_set_world (g.director, NULL);
	g_assert_cmpuint (f.id, ==, 0);
	g_assert_cmpint (lrg_cutscene_director_get_state (g.director), ==, LRG_CUTSCENE_STATE_IDLE);
	game_teardown (&g);
}

/* One that cannot play interrupts nothing. */
static void
test_no_vain_interruption (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  a = make_scene ();
	g_autoptr(LrgCutscene)  high = make_scene ();

	game_setup (&g);
	g_object_set (high, "priority", 5, NULL);
	lrg_cutscene_bind (high, "player", "role:princess");
	lrg_cutscene_set_role_required (high, "player", TRUE);
	lrg_cutscene_director_play (g.director, a);
	frames (&g, 10);
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, high), ==, 0);
	g_assert_true (lrg_cutscene_director_get_cutscene (g.director) == a);
	lrg_cutscene_director_set_role (g.director, "princess", g.car);
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, high), !=, 0);
	g_assert_true (lrg_cutscene_director_get_cutscene (g.director) == high);
	game_teardown (&g);
}

/* The time to answer does not depend on the frame rate either. */
static void
test_choice_clock (void)
{
	const gfloat steps[4] = { 0.001f, 1.0f / 60.0f, 0.07f, 0.4f };
	guint        i;

	for (i = 0; i < 4; i++)
	{
		Game                    g;
		g_autoptr(LrgCutscene)  c = make_choice (TRUE);
		gdouble                 t = 0.0;

		game_setup (&g);
		lrg_cutscene_add_choice (c, "shoot", NULL, 0.5f, TRUE);
		lrg_cutscene_add_option (c, "shoot", "a", NULL, NULL);
		lrg_cutscene_director_play (g.director, c);
		/* 0.75 until the question, 0.5 to answer, 0.35 after it */
		while (t < 1.6 - 1e-9)
		{
			gdouble d = MIN ((gdouble) steps[i], 1.6 - t);

			frame (&g, (gfloat) d);
			t += d;
		}
		g_assert_null (lrg_cutscene_director_get_choice (g.director, NULL, NULL));
		g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (g.director), 1.1, 1e-3);
		game_teardown (&g);
	}
}

/* An open question that is written anew. */
static void
test_choice_replaced (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_choice (TRUE);
	const gchar            *prompt = NULL;

	game_setup (&g);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 50);
	lrg_cutscene_add_choice (c, "shoot", "Really?", 1.0f, TRUE);
	g_assert_cmpstr (lrg_cutscene_director_get_choice (g.director, &prompt, NULL), ==, "shoot");
	g_assert_cmpstr (prompt, ==, "Really?");
	g_assert_cmpuint (lrg_cutscene_director_get_n_options (g.director), ==, 0);
	g_assert_false (lrg_cutscene_director_choose (g.director, 0));
	lrg_cutscene_add_option (c, "shoot", "Yes", NULL, NULL);
	g_assert_true (lrg_cutscene_director_choose (g.director, 0));
	game_teardown (&g);
}

/* A branch written as a sequence plays where the cutscene does, even when
 * what it was anchored to has moved. */
static void
test_branch_anchor (void)
{
	Game                    g;
	g_autofree gchar       *dir = g_dir_make_tmp ("cutscene-XXXXXX", NULL);
	g_autofree gchar       *path = g_build_filename (dir, "walk.rseq", NULL);
	g_autoptr(LrgCutscene)  walk = make_scene ();
	g_autoptr(LrgCutscene)  c = make_scene ();
	g_autoptr(LrgCutscene)  loaded = NULL;
	g_autofree gchar       *text = NULL;
	g_autofree gchar       *file = g_build_filename (dir, "first.rcutscene", NULL);
	g_autofree gchar       *first = g_build_filename (dir, "first.rseq", NULL);
	g_autoptr(GError)       error = NULL;
	g_autoptr(GVariant)     sync = NULL;
	const gchar            *name = NULL;

	lrg_sequence_track_add_event (events_of (c), 1.0f, "cutscene.choice", "where");
	g_assert_true (lrg_sequence_save_to_file (lrg_cutscene_get_sequence (walk), path, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_sequence_save_to_file (lrg_cutscene_get_sequence (c), first, &error));
	g_assert_no_error (error);
	g_object_set (c, "name", "first", "sequence-path", "first.rseq", "anchor", "role:player", NULL);
	lrg_cutscene_add_choice (c, "where", NULL, 0.0f, TRUE);
	lrg_cutscene_add_option (c, "where", "On", NULL, "walk.rseq");
	g_assert_true (lrg_cutscene_save_to_file (c, file, &error));
	g_assert_no_error (error);
	loaded = lrg_cutscene_new_from_file (file, &error);
	g_assert_no_error (error);

	game_setup (&g);
	lrg_cutscene_director_register (g.director, NULL, loaded);
	{
		gfloat p[3], q[3];

		position_of (g.player, p);
		lrg_cutscene_director_play (g.director, loaded);
		frames (&g, 70);
		position_of (g.player, q);
		g_assert_cmpfloat_with_epsilon (q[0], p[0] + 2.0f, EPS);
		g_assert_true (lrg_cutscene_director_choose (g.director, 0));
		position_of (g.player, q);
		g_assert_cmpfloat_with_epsilon (q[0], p[0], EPS);
	}

	/* Other machines know the branch by the word of the option, and may
	 * not make us open anything else */
	sync = lrg_cutscene_director_get_sync (g.director);
	g_assert_true (g_variant_lookup (sync, "cutscene", "&s", &name));
	g_assert_cmpstr (name, ==, "walk.rseq");
	{
		Game                 b;
		g_autoptr(GVariant)  file_state = NULL;

		game_setup (&b);
		file_state = g_variant_ref_sink (g_variant_new_parsed ("{'cutscene': <%s>, 'time': <0.0>}", path));
		g_assert_false (lrg_cutscene_director_apply_sync (b.director, sync, 0.0f));
		lrg_cutscene_director_register (b.director, NULL, loaded);
		g_assert_false (lrg_cutscene_director_apply_sync (b.director, file_state, 0.0f));
		g_assert_true (lrg_cutscene_director_apply_sync (b.director, sync, 0.0f));
		g_assert_true (lrg_cutscene_director_apply_sync (b.director, sync, 0.0f));
		g_assert_cmpstr (lrg_cutscene_get_name (lrg_cutscene_director_get_cutscene (b.director)), ==, "walk.rseq");
		game_teardown (&b);
	}
	game_teardown (&g);
	g_unlink (path);
	g_unlink (first);
	g_unlink (file);
	g_rmdir (dir);
}

/* States that wait, went on, or make no sense. */
static void
test_sync_choice (void)
{
	Game                    a, b;
	g_autoptr(LrgCutscene)  c = make_choice (TRUE);
	g_autoptr(GVariant)     before = NULL;
	g_autoptr(GVariant)     later = NULL;
	g_autoptr(GVariant)     nowhere = NULL;

	game_setup (&a);
	game_setup (&b);
	lrg_cutscene_director_register (a.director, NULL, c);
	lrg_cutscene_director_register (b.director, NULL, c);
	nowhere = g_variant_ref_sink (g_variant_new_parsed (
		"{'cutscene': <'scene'>, 'time': <0.0>, 'anchor': <(0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0)>}"));
	g_assert_false (lrg_cutscene_director_apply_sync (b.director, nowhere, 0.0f));

	/* registered by another name than its own: that one travels */
	g_object_set (c, "name", NULL, NULL);
	lrg_cutscene_director_play (a.director, c);
	frames (&a, 30);
	before = lrg_cutscene_director_get_sync (a.director);
	lrg_cutscene_director_play (b.director, c);
	/* late, but nobody can know the answer: it waits at the question */
	g_assert_true (lrg_cutscene_director_apply_sync (b.director, before, 0.9f));
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (b.director), 0.75, 1e-4);
	g_assert_nonnull (lrg_cutscene_director_get_choice (b.director, NULL, NULL));

	/* answered there: it goes on here */
	frames (&a, 30);
	lrg_cutscene_director_choose (a.director, 1);
	frames (&a, 20);
	later = lrg_cutscene_director_get_sync (a.director);
	g_assert_true (lrg_cutscene_director_apply_sync (b.director, later, 0.0f));
	g_assert_null (lrg_cutscene_director_get_choice (b.director, NULL, NULL));
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (b.director),
	                                lrg_cutscene_director_get_time (a.director), 1e-4);
	frames (&b, 5);
	g_assert_cmpfloat (lrg_cutscene_director_get_time (b.director), >, lrg_cutscene_director_get_time (a.director));
	game_teardown (&a);
	game_teardown (&b);
}

static void
on_place (LrgCutsceneDirector *director,
          const gchar         *camera,
          gdouble              seconds,
          gdouble              x,
          gdouble              y,
          gdouble              z,
          gpointer             user_data)
{
	g_string_append_printf (user_data, "%s:%.2f:%.0f ", camera, seconds, x);
}

/* Everything of a sub-sequence happens at its time in the whole. */
static void
test_subsequence (void)
{
	Game                    g;
	g_autoptr(LrgSequence)  top = lrg_sequence_new ();
	g_autoptr(LrgCutscene)  inner = make_choice (TRUE);
	g_autoptr(LrgCutscene)  c = NULL;
	g_autoptr(GString)      hints = g_string_new (NULL);
	LrgSequenceTrack       *subs;
	gdouble                 last = -1.0;
	guint                   i;

	lrg_sequence_set_length (top, 6.0f);
	subs = add_track (top, LRG_SEQUENCE_TRACK_SUBSEQUENCE, NULL);
	{
		g_autoptr(LrgSequenceSection) s = lrg_sequence_section_new (3.0f, "inner");

		s->duration = 2.0f;
		lrg_sequence_track_add_section (subs, s);
	}
	key_at (lrg_cutscene_get_sequence (inner), "cam-2", 2.0f, 60.0f, 2.0f, 8.0f);
	lrg_sequence_track_add_audio (add_track (lrg_cutscene_get_sequence (inner), LRG_SEQUENCE_TRACK_AUDIO, "actor-1"),
	                              0.25f, "voice:hello", 1.0f, 0.4f);
	c = lrg_cutscene_new (top);
	lrg_cutscene_add_choice (c, "shoot", NULL, 0.0f, TRUE);
	lrg_cutscene_add_option (c, "shoot", "go on", NULL, NULL);

	game_setup (&g);
	lrg_sequence_player_add_sequence (lrg_cutscene_director_get_player (g.director), "inner",
	                                  lrg_cutscene_get_sequence (inner));
	g_signal_connect (g.director, "preload-hint", G_CALLBACK (on_place), hints);
	g_signal_connect (g.director, "lip-sync", G_CALLBACK (on_voice), &last);
	lrg_cutscene_director_prepare (g.director, c);
	/* the second camera's keys begin at 40 and are at 50 half way */
	g_assert_cmpstr (hints->str, ==, "cam-1:3.00:20 cam-2:4.00:50 ");
	lrg_cutscene_director_play (g.director, c);
	for (i = 0; i < 100 && lrg_cutscene_director_get_choice (g.director, NULL, NULL) == NULL; i++)
		frame (&g, 0.2f);
	/* not beside the question by a part of a frame */
	g_assert_cmpfloat (lrg_cutscene_director_get_time (g.director), ==, 3.75);
	g_assert_cmpfloat (last, >, 0.1);
	g_assert_cmpfloat (last, <, 0.4);
	/* and its people are cast by their names in it */
	g_assert_true (lrg_cutscene_director_get_actor (g.director, "player") == g.player);
	assert_at (g.player, 1.5f, 0.5f, 0.0f);
	game_teardown (&g);
}

/* The cells a shot needs are asked for before the cut, and those of the
 * game stay for the way back. */
static void
test_stream (void)
{
	Game                       g;
	g_autoptr(LrgCutscene)     c = make_scene ();
	g_autoptr(LrgLevelStream)  stream = lrg_level_stream_new ();
	g_autoptr(GString)         log = g_string_new (NULL);
	guint                      i, k;

	game_setup (&g);
	g_object_set (c, "preload-lead", 0.5f, NULL);
	lrg_level_stream_add_cell (stream, "home", "home.rlevel", -5, -5, 0, 5, 9, 20);
	lrg_level_stream_add_cell (stream, "one", "one.rlevel", 15, -5, 0, 25, 9, 20);
	lrg_level_stream_add_cell (stream, "two", "two.rlevel", 35, -5, 0, 45, 9, 20);
	for (i = 0; i < 130; i++)
	{
		g_auto(GStrv) load = NULL;
		g_auto(GStrv) unload = NULL;

		if (i == 2)
			lrg_cutscene_director_play (g.director, c);
		if (i > 0)
			frame (&g, DT);
		g_assert_true (lrg_cutscene_director_update_stream (g.director, stream, 0.0f, &load, &unload));
		for (k = 0; load[k] != NULL; k++)
			g_string_append_printf (log, "+%s@%.1f ", load[k], lrg_cutscene_director_get_time (g.director));
		for (k = 0; unload[k] != NULL; k++)
			g_string_append_printf (log, "-%s@%.1f ", unload[k], lrg_cutscene_director_get_time (g.director));
	}
	g_assert_cmpstr (log->str, ==, "+home@0.0 +one@0.0 +two@0.5 -one@1.0 -two@0.0 ");
	game_teardown (&g);
}

/* Somebody with a "wave" of their own */
static LrgSkeleton *
add_waver (LrgEntity3D *e,
           gfloat       height)
{
	static const gchar *text =
		"version: 1\nname: waver\nclips:\n  idle: {}\n  wave: {}\n"
		"layers:\n  - name: base\n    default: idle\n    states:\n      - {name: idle, clip: idle}\n";
	g_autoptr(LrgSkeleton)       sk = lrg_skeleton_new ();
	g_autoptr(LrgAnimationClip)  idle = hold_clip ("idle", 0.0f);
	g_autoptr(LrgAnimationClip)  wave = hold_clip ("wave", height);
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgAnimGraph)      graph = lrg_anim_graph_new_from_data (text, -1, &error);
	LrgAnimatorComponent3D      *anim;

	g_assert_no_error (error);
	lrg_anim_graph_set_clip (graph, "idle", idle);
	lrg_anim_graph_set_clip (graph, "wave", wave);
	add_bone (sk, "root", 0, -1);
	add_bone (sk, "arm", 1, 0);
	anim = add_component (e, lrg_animator_component3d_new_with_graph (graph));
	lrg_animator_component3d_set_skeleton (anim, sk);
	return lrg_animator_component3d_get_skeleton (anim);
}

/* Two people with clips of one name, and then another hero with a third. */
static void
test_own_clips (void)
{
	Game                    g;
	g_autoptr(LrgSequence)  seq = lrg_sequence_new ();
	g_autoptr(LrgCutscene)  c = NULL;
	LrgSkeleton            *one, *two, *three;
	const gchar            *who[2] = { "player", "friend" };
	LrgEntity3D            *other, *third;
	guint                   i;

	game_setup (&g);
	other = add_entity (g.world, "friend", 5.0f, 0.0f, 0.0f);
	third = add_entity (g.world, "stand-in", 6.0f, 0.0f, 0.0f);
	one = add_waver (g.player, 1.0f);
	two = add_waver (other, 2.0f);
	three = add_waver (third, 3.0f);
	lrg_sequence_set_length (seq, 1.0f);
	for (i = 0; i < 2; i++)
		add_cut (add_track (seq, LRG_SEQUENCE_TRACK_ANIMATION, who[i]), 0.0f, "wave", 0.0f);
	c = lrg_cutscene_new (seq);
	lrg_cutscene_director_play (g.director, c);
	frame (&g, DT);
	g_assert_cmpfloat_with_epsilon (arm_height (one), 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon (arm_height (two), 2.0f, EPS);
	lrg_cutscene_director_stop (g.director);
	lrg_cutscene_director_set_role (g.director, "player", third);
	lrg_cutscene_director_play (g.director, c);
	frame (&g, DT);
	g_assert_cmpfloat_with_epsilon (arm_height (three), 3.0f, EPS);
	game_teardown (&g);
}

/* Rigs that work on a point of the world, or go round something, belong to
 * the anchor like everything else: turned and moved, the picture is the
 * same picture. */
static void
test_rig_anchor (void)
{
	const gfloat  place[3] = { 100.0f, 10.0f, -30.0f };
	LrgCameraShot shot[2];
	guint         kind, turn, k;

	for (kind = 0; kind < 3; kind++)
	{
		gfloat q[4], p[3];
		const gfloat up[3] = { 0.0f, 1.0f, 0.0f };

		for (turn = 0; turn < 2; turn++)
		{
			Game                    g;
			g_autoptr(LrgCutscene)  c = make_scene ();
			LrgEntity3D            *cam;
			LrgCameraRig           *rig;
			const gfloat            origin[3] = { 0.0f, 0.0f, 0.0f };

			game_setup (&g);
			cam = add_entity (g.world, "cam-1", 0.0f, 0.0f, 0.0f);
			add_component (cam, lrg_camera_component_new ());
			if (kind == 0)
				rig = add_component (cam, lrg_framing_rig_new ());
			else if (kind == 1)
				rig = add_component (cam, lrg_orbit_rig_new ());
			else
				rig = add_component (cam, lrg_crane_rig_new ());
			if (kind == 1)
				g_object_set (rig, "yaw", 30.0f, NULL);
			if (kind == 2)
				g_object_set (rig, "arm-yaw", 30.0f, "arm-pitch", 20.0f, NULL);
			lrg_camera_rig_set_target (rig, kind == 2 ? "player" : NULL, 3.0f, 1.0f, 2.0f);
			lrg_cutscene_director_play_at (g.director, c, turn == 0 ? origin : place, turn == 0 ? 0.0f : 90.0f);
			frames (&g, 10);
			shot_of (&g, &shot[turn]);
			lrg_cutscene_director_stop (g.director);
			lrg_camera_rig_get_target_position (rig, p);
			if (kind != 2)
				g_assert_cmpfloat (p[0], ==, 3.0f);   /* the game's own again */
			game_teardown (&g);
		}
		lrg_math3d_quat_from_axis_angle (up, (gfloat) G_PI * 0.5f, q);
		lrg_math3d_quat_rotate_vector (q, shot[0].view.position, p);
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat_with_epsilon (p[k] + place[k], shot[1].view.position[k], 2e-3f);
		lrg_math3d_quat_rotate_vector (q, shot[0].view.target, p);
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat_with_epsilon (p[k] + place[k], shot[1].view.target[k], 2e-3f);
	}
}

/* Sound is heard from the camera when asked for, and from the game's ears
 * again afterwards. */
static void
test_listener (void)
{
	Game                         g;
	g_autoptr(LrgCutscene)       c = make_scene ();
	g_autoptr(LrgAudioManager)   manager = g_object_new (LRG_TYPE_AUDIO_MANAGER, NULL);
	LrgAudioListenerComponent   *ears;
	gfloat                       p[3], ahead[3];

	game_setup (&g);
	ears = lrg_audio_listener_component_new ();
	lrg_audio_listener_component_set_audio_manager (ears, manager);
	add_component (g.player, ears);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 30);
	lrg_audio_manager_get_listener (manager, p, NULL, NULL);
	g_assert_cmpfloat_with_epsilon (p[0], 1.0f, EPS);
	lrg_cutscene_director_stop (g.director);

	g_object_set (c, "camera-hears", TRUE, NULL);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 30);
	lrg_audio_manager_get_listener (manager, p, ahead, NULL);
	g_assert_cmpfloat_with_epsilon (p[0], 20.0f, EPS);
	g_assert_cmpfloat (ahead[2], <, -0.9f);
	lrg_cutscene_director_stop (g.director);
	frame (&g, DT);
	lrg_audio_manager_get_listener (manager, p, NULL, NULL);
	g_assert_cmpfloat_with_epsilon (p[0], 1.0f, 0.1f);
	game_teardown (&g);
}

/* A setting the game changed itself is not forced back by a save. */
static void
test_save_keeps (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	g_autoptr(LrgInputMap)  map = lrg_input_map_new ();

	game_setup (&g);
	lrg_cutscene_director_add_input (g.director, G_OBJECT (map));
	lrg_cutscene_director_play (g.director, c);
	lrg_input_map_set_enabled (map, TRUE);
	lrg_cutscene_director_begin_save (g.director);
	lrg_cutscene_director_end_save (g.director);
	g_assert_true (lrg_input_map_get_enabled (map));
	game_teardown (&g);
}

/* ==========================================================================
 * Calls from inside the player's signals
 * ========================================================================== */

typedef struct
{
	Game        *game;
	LrgCutscene *next;       /* to play, or NULL to stop */
	guint        in;         /* events until then */
	guint        id;
	gboolean     drop;       /* let go of the director, too */
} Meddler;

static void
on_player_event (LrgSequencePlayer *player,
                 LrgSequenceTrack  *track,
                 const gchar       *name,
                 const gchar       *payload,
                 gfloat             time,
                 gboolean           reverse,
                 gpointer           user_data)
{
	Meddler *m = user_data;

	if (m->in == 0 || --m->in > 0)
		return;
	if (m->next != NULL)
		m->id = lrg_cutscene_director_play (m->game->director, m->next);
	else
		lrg_cutscene_director_stop (m->game->director);
	if (m->drop)
		g_object_unref (m->game->director);
}

/* Stopping, playing something else and dropping the director while the
 * sequence player is at work: at the first event, which play() emits or, when
 * the actors walk to their marks, update(), and later ones. */
static void
test_player_handlers (void)
{
	g_autoptr(LrgCutscene) c = make_scene ();
	g_autoptr(LrgCutscene) after = make_after ();
	guint                  i;

	g_object_set (after, "priority", 5, NULL);
	g_object_set (c, "clear-tag", "crowd", "clear-radius", 3.0f, NULL);
	for (i = 0; i < 24; i++)
	{
		Game               g;
		Meddler            m = { NULL, (i & 1) ? after : NULL, 1 + (i % 12) / 4, 0, (i & 2) != 0 };
		LrgComponent      *ai;
		LrgSequencePlayer *player;

		g_object_set (c, "mark", (i < 12) ? LRG_CUTSCENE_MARK_WARP : LRG_CUTSCENE_MARK_WALK, "walk-speed", 5.0f, NULL);
		game_setup (&g);
		m.game = &g;
		ai = component (g.player, LRG_TYPE_AI_COMPONENT);
		player = g_object_ref (lrg_cutscene_director_get_player (g.director));
		g_signal_connect (player, "event", G_CALLBACK (on_player_event), &m);
		if (m.drop)
			g_object_add_weak_pointer (G_OBJECT (g.director), (gpointer *) &g.director);
		lrg_cutscene_director_play (g.director, c);
		while (g.director != NULL && m.in > 0)
			frame (&g, DT);
		if (m.drop)
		{
			g_assert_null (g.director);
			g_assert_true (lrg_component_get_enabled (ai));
			g_object_unref (g.world);
			g_string_free (g.log, TRUE);
		}
		else if (m.next != NULL)
		{
			g_assert_cmpuint (m.id, !=, 0);
			g_assert_true (lrg_cutscene_director_get_cutscene (g.director) == after);
			frames (&g, 61);
			g_assert_nonnull (strstr (g.log->str, "scene:interrupted "));
			g_assert_nonnull (strstr (g.log->str, "shot@0.50 after:finished "));
			game_teardown (&g);
		}
		else
		{
			g_assert_false (lrg_cutscene_director_is_playing (g.director));
			g_assert_nonnull (strstr (g.log->str, "scene:stopped "));
			g_assert_true (lrg_component_get_enabled (ai));
			frames (&g, 5);
			game_teardown (&g);
		}
		g_object_unref (player);
	}
}

/* ==========================================================================
 * Skipping up to a question
 * ========================================================================== */

/* Whoever skips has still to answer, with a fade and without. */
static void
test_skip_choice (void)
{
	guint i;

	for (i = 0; i < 4; i++)
	{
		Game                    g;
		g_autoptr(LrgCutscene)  c = make_choice (TRUE);

		game_setup (&g);
		g_object_set (c, "skip-fade", (i & 1) ? 0.25f : 0.0f, NULL);
		lrg_cutscene_add_choice (c, "shoot", "Who?", 0.0f, TRUE);
		lrg_cutscene_add_option (c, "shoot", "Nobody", NULL, NULL);
		lrg_cutscene_director_play (g.director, c);
		/* well before it, or so close that the fade reaches it */
		frames (&g, (i & 2) ? 40 : 10);
		g_assert_true (lrg_cutscene_director_skip (g.director));
		frames (&g, 60);
		g_assert_cmpstr (lrg_cutscene_director_get_choice (g.director, NULL, NULL), ==, "shoot");
		g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (g.director), 0.75, 1e-4);
		g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 ");
		g_assert_cmpfloat (lrg_cutscene_director_get_fade (g.director, NULL), ==, 0.0f);
		/* and goes on from there */
		g_assert_true (lrg_cutscene_director_choose (g.director, 0));
		frames (&g, 80);
		g_assert_nonnull (strstr (g.log->str, "key=gold@1.50 end@2.00 scene:finished "));
		game_teardown (&g);
	}
}

/* ==========================================================================
 * Taking things back
 * ========================================================================== */

static void
test_undo (void)
{
	Game                       g;
	g_autoptr(LrgCutscene)     c = make_scene ();
	g_autoptr(LrgDialogTree)   tree = lrg_dialog_tree_new ("chat");
	g_autoptr(LrgDialogRunner) runner = lrg_dialog_runner_new ();
	LrgDialogNode             *node = lrg_dialog_node_new ("a");
	g_autoptr(LrgQuestDef)     quest = lrg_quest_def_new ("bank");
	g_autoptr(LrgQuestLog)     log = lrg_quest_log_new ();
	LrgComponent              *spawn;

	game_setup (&g);
	spawn = add_component (g.player, lrg_spawn_component_new ());
	lrg_cutscene_director_register (g.director, "robbery", c);
	lrg_cutscene_director_register (g.director, "quest:bank:started", c);
	lrg_dialog_node_set_metadata_value (node, "cutscene", "robbery");
	lrg_dialog_tree_add_node (tree, node);
	lrg_dialog_tree_set_start_node_id (tree, "a");
	lrg_dialog_runner_set_tree (runner, tree);

	g_assert_false (lrg_cutscene_director_unwatch_dialog (g.director, runner));
	lrg_cutscene_director_watch_dialog (g.director, runner);
	g_assert_true (lrg_cutscene_director_unwatch_dialog (g.director, runner));
	g_assert_true (lrg_dialog_runner_start (runner, NULL));
	g_assert_false (lrg_cutscene_director_is_playing (g.director));

	g_assert_false (lrg_cutscene_director_unwatch_quests (g.director, log));
	lrg_cutscene_director_watch_quests (g.director, log);
	g_assert_true (lrg_cutscene_director_unwatch_quests (g.director, log));
	lrg_quest_log_start_quest (log, quest);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));

	/* and again: watched once more it works */
	lrg_cutscene_director_watch_dialog (g.director, runner);
	g_assert_true (lrg_dialog_runner_start (runner, NULL));
	g_assert_true (lrg_cutscene_director_is_playing (g.director));

	/* the name goes, the running cutscene stays */
	g_assert_true (lrg_cutscene_director_unregister (g.director, "robbery"));
	g_assert_false (lrg_cutscene_director_unregister (g.director, "robbery"));
	g_assert_null (lrg_cutscene_director_lookup (g.director, "robbery"));
	g_assert_true (lrg_cutscene_director_is_playing (g.director));
	lrg_cutscene_director_stop (g.director);

	g_assert_false (lrg_cutscene_director_remove_controller_type (g.director, LRG_TYPE_SPAWN_COMPONENT));
	lrg_cutscene_director_add_controller_type (g.director, LRG_TYPE_SPAWN_COMPONENT);
	lrg_cutscene_director_play (g.director, c);
	g_assert_false (lrg_component_get_enabled (spawn));
	lrg_cutscene_director_stop (g.director);
	g_assert_true (lrg_component_get_enabled (spawn));
	g_assert_true (lrg_cutscene_director_remove_controller_type (g.director, LRG_TYPE_SPAWN_COMPONENT));
	lrg_cutscene_director_play (g.director, c);
	g_assert_true (lrg_component_get_enabled (spawn));
	game_teardown (&g);
}

/* What the sequence animates on the player is the game's again after a
 * window of control, not what the sequence made of it. */
static void
test_control_restores (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	LrgSequenceTrack       *mass;
	LrgComponent           *body;
	gfloat                  before = 0.0f, now = 0.0f;

	game_setup (&g);
	body = component (g.player, LRG_TYPE_RIGID_BODY_COMPONENT);
	g_object_get (body, "linear-damping", &before, NULL);
	mass = add_track (lrg_cutscene_get_sequence (c), LRG_SEQUENCE_TRACK_PROPERTY, "actor-1");
	lrg_sequence_track_set_component_type (mass, "LrgRigidBodyComponent");
	lrg_sequence_track_set_property_name (mass, "linear-damping");
	lrg_sequence_curve_set_key (lrg_sequence_track_get_curve (mass), 0.0f, before + 3.0f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_curve_set_key (lrg_sequence_track_get_curve (mass), 2.0f, before + 5.0f, LRG_SEQUENCE_TANGENT_LINEAR);
	g_object_set (c, "handback", LRG_CUTSCENE_HANDBACK_RESTORE, NULL);
	lrg_sequence_track_add_event (events_of (c), 0.25f, "cutscene.control", "both 0.5");
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 10);
	g_object_get (body, "linear-damping", &now, NULL);
	g_assert_cmpfloat (now, >, before + 2.9f);
	frames (&g, 60);
	g_assert_cmpint (lrg_cutscene_director_get_control (g.director), ==, LRG_CUTSCENE_CONTROL_NONE);
	g_object_get (body, "linear-damping", &now, NULL);
	g_assert_cmpfloat (now, >, before + 2.9f);
	lrg_cutscene_director_stop (g.director);
	g_object_get (body, "linear-damping", &now, NULL);
	g_assert_cmpfloat_with_epsilon (now, before, EPS);
	game_teardown (&g);
}

/* The renderer does not keep the lens of a world that is gone. */
static void
test_world_gone_blending (void)
{
	Game                          g;
	g_autoptr(LrgCutscene)        c = make_scene ();
	g_autoptr(LrgWorld3DRenderer) renderer = lrg_world3d_renderer_new ();

	game_setup (&g);
	g_object_set (c, "blend-out", 1.0f, NULL);
	lrg_cutscene_director_set_renderer (g.director, renderer);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 125);
	g_assert_cmpint (lrg_cutscene_director_get_state (g.director), ==, LRG_CUTSCENE_STATE_RETURNING);
	g_assert_nonnull (lrg_world3d_renderer_get_camera_shot (renderer));
	g_clear_object (&g.world);
	g_assert_null (lrg_world3d_renderer_get_camera_shot (renderer));
	lrg_cutscene_director_update (g.director, DT);
	g_object_unref (g.director);
	g_string_free (g.log, TRUE);
}

/* ==========================================================================
 * Save games
 * ========================================================================== */

/* Where an entity is, as a game would save it. */
#define TEST_TYPE_PLACE (test_place_get_type ())
G_DECLARE_FINAL_TYPE (TestPlace, test_place, TEST, PLACE, GObject)

struct _TestPlace
{
	GObject      parent_instance;
	LrgEntity3D *entity;
	gchar       *id;
};

static const gchar *
test_place_get_save_id (LrgSaveable *saveable)
{
	return TEST_PLACE (saveable)->id;
}

static gboolean
test_place_save (LrgSaveable     *saveable,
                 LrgSaveContext  *context,
                 GError         **error)
{
	gfloat p[3];

	position_of (TEST_PLACE (saveable)->entity, p);
	lrg_save_context_write_double (context, "x", (gdouble) p[0]);
	lrg_save_context_write_double (context, "z", (gdouble) p[2]);
	return TRUE;
}

static gboolean
test_place_load (LrgSaveable     *saveable,
                 LrgSaveContext  *context,
                 GError         **error)
{
	const gfloat p[3] = {
		(gfloat) lrg_save_context_read_double (context, "x", 0.0), 0.5f,
		(gfloat) lrg_save_context_read_double (context, "z", 0.0)
	};

	lrg_entity3d_set_world_position (TEST_PLACE (saveable)->entity, p);
	return TRUE;
}

static void
test_place_iface_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = test_place_get_save_id;
	iface->save = test_place_save;
	iface->load = test_place_load;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (TestPlace, test_place, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, test_place_iface_init))

static void
test_place_finalize (GObject *object)
{
	g_free (TEST_PLACE (object)->id);
	G_OBJECT_CLASS (test_place_parent_class)->finalize (object);
}

static void
test_place_class_init (TestPlaceClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = test_place_finalize;
}

static void
test_place_init (TestPlace *self)
{
	(void) self;
}

/* A game with a save manager for the director and the place of the player.
 * @id: decides who is loaded first. */
static LrgSaveManager *
saves_new (Game        *g,
           const gchar *dir,
           const gchar *id,
           gboolean     with_director)
{
	LrgSaveManager       *saves = lrg_save_manager_new ();
	g_autoptr(TestPlace)  place = g_object_new (TEST_TYPE_PLACE, NULL);

	place->entity = g->player;
	place->id = g_strdup (id);
	lrg_save_manager_set_save_directory (saves, dir);
	lrg_save_manager_register (saves, LRG_SAVEABLE (place));
	if (with_director)
		lrg_save_manager_register (saves, LRG_SAVEABLE (g->director));
	return saves;
}

static void
remove_saves (const gchar *path)
{
	g_autoptr(GDir)  dir = g_dir_open (path, 0, NULL);
	const gchar     *name;

	while ((name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *file = g_build_filename (path, name, NULL);

		g_unlink (file);
	}
	g_rmdir (path);
}

/* A save game loaded over a running cutscene: everybody is where the save
 * game says, whoever is loaded first, and nothing plays that did not. */
static void
test_load_over (void)
{
	guint i;

	for (i = 0; i < 24; i++)
	{
		Game                      g;
		g_autofree gchar         *dir = g_dir_make_tmp ("cutscene-XXXXXX", NULL);
		g_autofree gchar         *id = g_strdup_printf ("place-%u", i);
		g_autoptr(LrgCutscene)    c = make_scene ();
		g_autoptr(LrgSaveManager) before = NULL;
		g_autoptr(LrgSaveManager) saves = NULL;
		g_autoptr(GError)         error = NULL;
		GLogLevelFlags            fatal;
		gfloat                    v[3];

		game_setup (&g);
		if (i & 1)
			g_object_set (c, "handback", LRG_CUTSCENE_HANDBACK_RESTORE, NULL);
		lrg_cutscene_director_register (g.director, NULL, c);
		saves = saves_new (&g, dir, id, TRUE);
		/* a save game from before there were cutscenes */
		before = saves_new (&g, dir, id, FALSE);
		lrg_entity3d_set_position_xyz (g.player, 30.0f, 0.5f, 40.0f);
		g_assert_true (lrg_save_manager_save ((i & 2) ? before : saves, "slot", &error));
		g_assert_no_error (error);

		lrg_entity3d_set_position_xyz (g.player, 1.0f, 0.5f, 2.0f);
		lrg_cutscene_director_play (g.director, c);
		frames (&g, 30);
		/* the manager warns about what is not in the save game */
		fatal = g_log_set_always_fatal (G_LOG_FATAL_MASK);
		g_assert_true (lrg_save_manager_load (saves, "slot", &error));
		g_log_set_always_fatal (fatal);
		g_assert_no_error (error);
		g_assert_false (lrg_cutscene_director_is_playing (g.director));
		assert_at (g.player, 30.0f, 0.5f, 40.0f);
		g_assert_true (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
		g_assert_cmpfloat_with_epsilon (view_x (&g), 0.0f, EPS);
		frame (&g, DT);
		assert_at (g.player, 30.0f, 0.5f, 40.0f);
		lrg_rigid_body_component_get_linear_velocity (component (g.player, LRG_TYPE_RIGID_BODY_COMPONENT), v);
		g_assert_cmpfloat (fabsf (v[0]), <, 0.01f);

		/* and it plays when asked */
		g_assert_cmpuint (lrg_cutscene_director_play (g.director, c), !=, 0);
		remove_saves (dir);
		game_teardown (&g);
	}
}

/* Without a manager that tells when: what is loaded already stays. */
static void
test_load_alone (void)
{
	guint i;

	static const gchar *const texts[] = {
		"other: 1\n", "cutscene: '@a{sv} {}'\n", "cutscene: 'no {such thing'\n",
		"cutscene: '{\"cutscene\": <\"scene\">, \"time\": <-1.0>}'\n",
		"cutscene: '{\"version\": <uint32 99>, \"cutscene\": <\"scene\">, \"time\": <0.5>}'\n"
	};

	for (i = 0; i < 2 * G_N_ELEMENTS (texts); i++)
	{
		Game                      g;
		g_autoptr(LrgCutscene)    c = make_scene ();
		g_autoptr(LrgSaveContext) in = NULL;
		g_autoptr(GError)         error = NULL;

		game_setup (&g);
		if (i & 1)
			g_object_set (c, "handback", LRG_CUTSCENE_HANDBACK_RESTORE, NULL);
		lrg_cutscene_director_register (g.director, NULL, c);
		in = lrg_save_context_new_for_load (texts[i / 2], &error);
		g_assert_no_error (error);
		lrg_cutscene_director_play (g.director, c);
		frames (&g, 30);
		lrg_entity3d_set_position_xyz (g.player, 30.0f, 0.5f, 40.0f);
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (g.director), in, &error));
		g_assert_no_error (error);
		g_assert_false (lrg_cutscene_director_is_playing (g.director));
		assert_at (g.player, 30.0f, 0.5f, 40.0f);
		g_assert_true (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
		game_teardown (&g);
	}
}

/* Saves @from and loads that into @to, by the calls the save manager makes. */
static void
hand_over (Game *from,
           Game *to)
{
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autofree gchar         *text = NULL;
	g_autoptr(GError)         error = NULL;

	lrg_cutscene_director_begin_save (from->director);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (from->director), out, &error));
	lrg_cutscene_director_end_save (from->director);
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	g_assert_nonnull (strstr (text, "version"));
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (to->director), in, &error));
	g_assert_no_error (error);
}

/* The picture, the speed, the HUD, control and those that wait are as they
 * were, and all of it ends as it would have. */
static void
test_save_stage (void)
{
	Game                    g, h;
	g_autoptr(LrgCutscene)  c = make_scene ();
	g_autoptr(LrgCutscene)  after = make_after ();
	g_autoptr(LrgInputMap)  map = lrg_input_map_new ();
	LrgSequenceTrack       *events = events_of (c);

	lrg_sequence_track_add_event (events, 0.25f, "cutscene.control", "both 1.0");
	lrg_sequence_track_add_event (events, 0.3f, "cutscene.fade", "out 0");
	lrg_sequence_track_add_event (events, 0.3f, "cutscene.letterbox", "2.0");
	lrg_sequence_track_add_event (events, 0.3f, "cutscene.time-scale", "0.25");
	game_setup (&g);
	game_setup (&h);
	lrg_cutscene_director_register (g.director, NULL, c);
	lrg_cutscene_director_register (g.director, NULL, after);
	lrg_cutscene_director_register (h.director, NULL, c);
	lrg_cutscene_director_register (h.director, NULL, after);
	lrg_cutscene_director_add_input (h.director, G_OBJECT (map));
	lrg_cutscene_director_play (g.director, c);
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, after), !=, 0);
	frames (&g, 60);
	g_assert_cmpfloat (lrg_cutscene_director_get_fade (g.director, NULL), ==, 1.0f);
	lrg_entity3d_set_position_xyz (h.player, -7.0f, 0.5f, -7.0f);
	hand_over (&g, &h);

	g_assert_cmpstr (h.log->str, ==, "");
	g_assert_cmpint (lrg_cutscene_director_get_control (h.director), ==,
	                 LRG_CUTSCENE_CONTROL_CAMERA | LRG_CUTSCENE_CONTROL_MOVE);
	assert_at (h.player, -7.0f, 0.5f, -7.0f);
	g_assert_true (lrg_input_map_get_enabled (map));
	g_assert_true (lrg_component_get_enabled (component (h.player, LRG_TYPE_AI_COMPONENT)));
	g_assert_cmpfloat (lrg_cutscene_director_get_fade (h.director, NULL), ==, 1.0f);
	g_assert_cmpfloat (lrg_world3d_get_time_scale (h.world), ==, 0.25f);
	{
		gfloat bars = 0.0f, loaded = 0.0f;

		g_assert_true (lrg_cutscene_director_get_bars (g.director, 320, 180, NULL, &bars));
		g_assert_true (lrg_cutscene_director_get_bars (h.director, 320, 180, NULL, &loaded));
		g_assert_cmpfloat_with_epsilon (loaded, bars, 0.01f);
	}

	/* the window closes when it would have: 1.25 s, a quarter of one to go */
	frames (&h, 17);
	g_assert_cmpint (lrg_cutscene_director_get_control (h.director), ==, LRG_CUTSCENE_CONTROL_NONE);
	g_assert_false (lrg_input_map_get_enabled (map));
	frames (&h, 110);
	g_assert_cmpstr (h.log->str, ==, "key=gold@1.50 end@2.00 scene:finished shot@0.50 after:finished ");
	g_assert_cmpfloat (lrg_world3d_get_time_scale (h.world), ==, 1.0f);
	g_assert_true (lrg_input_map_get_enabled (map));
	game_teardown (&g);
	game_teardown (&h);
}

/* On the way to the marks, and at a question with the clock running. */
static void
test_save_moments (void)
{
	Game                    g, h;
	g_autoptr(LrgCutscene)  c = make_scene ();
	g_autoptr(LrgCutscene)  asks = make_choice (TRUE);
	gfloat                  left = 0.0f, back = 0.0f;

	/* gathering */
	g_object_set (c, "mark", LRG_CUTSCENE_MARK_WALK, "walk-speed", 1.0f, NULL);
	game_setup (&g);
	game_setup (&h);
	lrg_cutscene_director_register (g.director, NULL, c);
	lrg_cutscene_director_register (h.director, NULL, c);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 30);
	hand_over (&g, &h);
	g_assert_cmpint (lrg_cutscene_director_get_state (h.director), ==, LRG_CUTSCENE_STATE_GATHERING);
	frames (&h, 500);
	g_assert_cmpstr (h.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 scene:finished ");
	game_teardown (&h);

	/* loaded into the same game, which has gone on past the question */
	lrg_cutscene_director_stop (g.director);
	lrg_cutscene_director_register (g.director, NULL, asks);
	lrg_cutscene_director_play (g.director, asks);
	frames (&g, 90);
	g_assert_nonnull (lrg_cutscene_director_get_choice (g.director, NULL, &left));
	{
		g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
		g_autoptr(LrgSaveContext) in = NULL;
		g_autofree gchar         *text = NULL;

		g_assert_true (lrg_saveable_save (LRG_SAVEABLE (g.director), out, NULL));
		text = lrg_save_context_to_string (out, NULL);
		in = lrg_save_context_new_for_load (text, NULL);
		lrg_cutscene_director_choose (g.director, 1);
		frames (&g, 30);
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (g.director), in, NULL));
	}
	g_assert_nonnull (lrg_cutscene_director_get_choice (g.director, NULL, &back));
	g_assert_cmpfloat_with_epsilon (back, left, 1e-4);
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (g.director), 0.75, 1e-4);
	game_teardown (&g);
}

/* What is saved before a question does not find it open. */
static void
test_save_before_choice (void)
{
	Game                      g;
	g_autoptr(LrgCutscene)    c = make_choice (TRUE);
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autofree gchar         *text = NULL;

	game_setup (&g);
	lrg_cutscene_director_register (g.director, NULL, c);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 15);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (g.director), out, NULL));
	text = lrg_save_context_to_string (out, NULL);
	in = lrg_save_context_new_for_load (text, NULL);
	frames (&g, 45);
	g_assert_nonnull (lrg_cutscene_director_get_choice (g.director, NULL, NULL));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (g.director), in, NULL));
	g_assert_null (lrg_cutscene_director_get_choice (g.director, NULL, NULL));
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (g.director), 0.25, 1e-4);
	frames (&g, 45);
	g_assert_nonnull (lrg_cutscene_director_get_choice (g.director, NULL, NULL));
	game_teardown (&g);
}

/* A branch keeps the settings of the cutscene it came from, and one that
 * nobody registered is found by its file; both can be saved again. */
static void
test_save_branch (void)
{
	g_autofree gchar       *dir = g_dir_make_tmp ("cutscene-XXXXXX", NULL);
	g_autofree gchar       *walk_path = g_build_filename (dir, "walk.rseq", NULL);
	g_autofree gchar       *first_path = g_build_filename (dir, "first.rseq", NULL);
	g_autofree gchar       *file = g_build_filename (dir, "first.rcutscene", NULL);
	g_autoptr(LrgCutscene)  walk = make_scene ();
	g_autoptr(LrgCutscene)  c = make_scene ();
	guint                   i;

	lrg_sequence_track_add_event (events_of (c), 1.0f, "cutscene.choice", "where");
	g_assert_true (lrg_sequence_save_to_file (lrg_cutscene_get_sequence (walk), walk_path, NULL));
	g_assert_true (lrg_sequence_save_to_file (lrg_cutscene_get_sequence (c), first_path, NULL));
	g_object_set (c, "name", "first", "sequence-path", "first.rseq", "skippable", FALSE, "handback",
	              LRG_CUTSCENE_HANDBACK_RESTORE, NULL);
	lrg_cutscene_add_choice (c, "where", NULL, 0.0f, TRUE);
	lrg_cutscene_add_option (c, "where", "On", NULL, "walk.rseq");
	g_assert_true (lrg_cutscene_save_to_file (c, file, NULL));
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgCutscene) loaded = lrg_cutscene_new_from_file (file, NULL);
		Game                   g, h, k;
		gboolean               skippable = TRUE;

		game_setup (&g);
		game_setup (&h);
		game_setup (&k);
		if (i == 0)
		{
			lrg_cutscene_director_register (g.director, NULL, loaded);
			lrg_cutscene_director_register (h.director, NULL, loaded);
			lrg_cutscene_director_register (k.director, NULL, loaded);
		}
		lrg_cutscene_director_play (g.director, loaded);
		frames (&g, 70);
		g_assert_true (lrg_cutscene_director_choose (g.director, 0));
		frames (&g, 45);
		hand_over (&g, &h);
		g_assert_true (lrg_cutscene_director_is_playing (h.director));
		g_object_get (lrg_cutscene_director_get_cutscene (h.director), "skippable", &skippable, NULL);
		g_assert_false (skippable);
		g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (h.director), 0.75, 1e-3);
		hand_over (&h, &k);
		g_assert_true (lrg_cutscene_director_is_playing (k.director));
		g_object_get (lrg_cutscene_director_get_cutscene (k.director), "skippable", &skippable, NULL);
		g_assert_false (skippable);
		frames (&k, 80);
		g_assert_nonnull (strstr (k.log->str, "key=gold@1.50 end@2.00 "));
		assert_at (k.player, 1.0f, 0.5f, 2.0f);
		game_teardown (&g);
		game_teardown (&h);
		game_teardown (&k);
	}
	remove_saves (dir);
}

/* Walking on a navigation mesh goes on after an autosave. */
static void
test_save_walk (void)
{
	const gfloat              floor[18] = {
		-20, 0, -20,  20, 0, -20,  20, 0, 20,
		-20, 0, -20,  20, 0, 20,  -20, 0, 20
	};
	Game                      g;
	g_autoptr(LrgCutscene)    c = make_scene ();
	g_autoptr(LrgNavBake)     bake = lrg_nav_bake_new ();
	g_autoptr(LrgNavPolyMesh) mesh = NULL;
	LrgEntity3D              *guard;
	gfloat                    p[3];
	guint                     i;

	game_setup (&g);
	lrg_nav_bake_set_agent (bake, 0.3f, 1.8f, 50.0f, 0.45f);
	lrg_nav_bake_add_triangles (bake, floor, G_N_ELEMENTS (floor), TRUE);
	mesh = lrg_nav_bake_bake (bake, NULL, NULL, NULL);
	lrg_world3d_set_navigation (g.world, mesh);
	guard = add_entity (g.world, "guard", 0.0f, 0.0f, 5.0f);
	lrg_nav_agent_component_set_speed (add_component (guard, lrg_nav_agent_component_new ()), 4.0f);
	frames (&g, 20);
	lrg_cutscene_director_set_role (g.director, "player", guard);
	g_object_set (c, "mark", LRG_CUTSCENE_MARK_WALK, NULL);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 20);
	lrg_cutscene_director_begin_save (g.director);
	lrg_cutscene_director_end_save (g.director);
	for (i = 0; lrg_cutscene_director_get_state (g.director) == LRG_CUTSCENE_STATE_GATHERING; i++)
	{
		g_assert_cmpuint (i, <, 200);   /* it arrives, not the time runs out */
		frame (&g, DT);
	}
	position_of (guard, p);
	g_assert_cmpfloat (hypotf (p[0], p[2]), <, 0.3f);
	game_teardown (&g);
}

/* It may end while the game is being saved. */
static void
test_stop_while_saving (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		Game                   g;
		g_autoptr(LrgCutscene) c = make_scene ();
		LrgRigidBodyComponent *body;

		game_setup (&g);
		body = component (g.player, LRG_TYPE_RIGID_BODY_COMPONENT);
		if (i == 0)
			g_object_set (c, "handback", LRG_CUTSCENE_HANDBACK_RESTORE, NULL);
		lrg_cutscene_director_play (g.director, c);
		frames (&g, 60);
		/* they nest: the manager does it, and maybe the game as well */
		lrg_cutscene_director_begin_save (g.director);
		lrg_cutscene_director_begin_save (g.director);
		lrg_cutscene_director_end_save (g.director);
		g_assert_true (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
		lrg_cutscene_director_stop (g.director);
		lrg_cutscene_director_end_save (g.director);
		if (i == 0)
			assert_at (g.player, 1.0f, 0.5f, 2.0f);
		else
			assert_at (g.player, 2.0f, 0.5f, 0.0f);
		g_assert_true (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
		g_assert_cmpint (lrg_rigid_body_component_get_body_kind (body), ==, LRG_DYNAMICS_BODY_DYNAMIC);
		game_teardown (&g);
	}
}

/* While a save game is loaded nothing plays, however often it is begun. */
static void
test_load_pairs (void)
{
	Game                   g;
	g_autoptr(LrgCutscene) c = make_scene ();

	game_setup (&g);
	lrg_cutscene_director_play (g.director, c);
	frames (&g, 30);
	lrg_cutscene_director_begin_load (g.director);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	g_assert_true (lrg_component_get_enabled (component (g.player, LRG_TYPE_AI_COMPONENT)));
	lrg_cutscene_director_begin_load (g.director);
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, c), ==, 0);
	lrg_cutscene_director_end_load (g.director);
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, c), ==, 0);
	lrg_cutscene_director_end_load (g.director);
	/* one too many does no harm */
	lrg_cutscene_director_end_load (g.director);
	g_assert_false (lrg_cutscene_director_is_playing (g.director));
	g_assert_cmpuint (lrg_cutscene_director_play (g.director, c), !=, 0);
	g_assert_true (lrg_cutscene_director_is_playing (g.director));
	game_teardown (&g);
}

/* ==========================================================================
 * Following another machine
 * ========================================================================== */

/* Pulled back, a machine waits for the others without telling twice. */
static void
test_sync_back (void)
{
	Game                    g;
	g_autoptr(LrgCutscene)  c = make_scene ();
	g_autoptr(GVariant)     early = g_variant_ref_sink (g_variant_new_parsed ("{'cutscene': <'scene'>, 'time': <0.45>}"));
	g_autoptr(GVariant)     wrapped = g_variant_ref_sink (g_variant_new_parsed ("{'cutscene': <'scene'>, 'time': <1.9>}"));
	LrgCutsceneDirector    *d;

	game_setup (&g);
	d = g.director;
	lrg_cutscene_director_register (d, NULL, c);
	lrg_cutscene_director_play (d, c);
	frames (&g, 36);
	g_assert_true (lrg_cutscene_director_apply_sync (d, early, 0.0f));
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (d), 0.45, 1e-4);
	frames (&g, 5);
	/* and once more, before it has caught up */
	g_assert_true (lrg_cutscene_director_apply_sync (d, early, 0.0f));
	frames (&g, 100);
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 scene:finished ");

	/* round and round: 0.1 s into the second round, back into the first */
	lrg_sequence_set_play_mode (lrg_cutscene_get_sequence (c), LRG_SEQUENCE_PLAY_LOOP);
	g_string_truncate (g.log, 0);
	lrg_cutscene_director_play (d, c);
	frames (&g, 129);
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 begin@0.00 ");
	g_assert_true (lrg_cutscene_director_apply_sync (d, wrapped, 0.0f));
	g_assert_cmpfloat_with_epsilon (lrg_cutscene_director_get_time (d), 1.9, 1e-3);
	frames (&g, 45);
	g_assert_cmpstr (g.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 begin@0.00 door=open@0.50 ");
	game_teardown (&g);
}

/* While the host's actors walk to their marks nobody plays ahead. */
static void
test_sync_gathering (void)
{
	Game                    a, b;
	g_autoptr(LrgCutscene)  c = make_scene ();
	guint                   i;

	g_object_set (c, "mark", LRG_CUTSCENE_MARK_WALK, "walk-speed", 1.0f, NULL);
	game_setup (&a);
	game_setup (&b);
	lrg_cutscene_director_register (a.director, NULL, c);
	lrg_cutscene_director_register (b.director, NULL, c);
	/* over here the hero stands on the mark already */
	lrg_entity3d_set_position_xyz (b.player, 0.0f, 0.5f, 0.0f);
	lrg_cutscene_director_play (a.director, c);
	for (i = 0; lrg_cutscene_director_get_state (a.director) == LRG_CUTSCENE_STATE_GATHERING; i++)
	{
		g_autoptr(GVariant) sync = lrg_cutscene_director_get_sync (a.director);

		g_assert_cmpuint (i, <, 40);
		g_assert_true (lrg_cutscene_director_apply_sync (b.director, sync, 0.05f));
		g_assert_true (lrg_cutscene_director_is_playing (b.director));
		frames (&a, 15);
		frames (&b, 15);
		g_assert_cmpfloat (lrg_cutscene_director_get_time (b.director), <, 0.05);
	}
	g_assert_cmpuint (i, >, 4);
	{
		g_autoptr(GVariant) sync = lrg_cutscene_director_get_sync (a.director);

		g_assert_true (lrg_cutscene_director_apply_sync (b.director, sync, 0.0f));
	}
	g_assert_cmpint (lrg_cutscene_director_get_state (b.director), ==, LRG_CUTSCENE_STATE_PLAYING);
	frames (&a, 150);
	frames (&b, 150);
	g_assert_cmpstr (a.log->str, ==, "begin@0.00 door=open@0.50 key=gold@1.50 end@2.00 scene:finished ");
	g_assert_cmpstr (b.log->str, ==, a.log->str);
	game_teardown (&a);
	game_teardown (&b);
}

/* A question that is not asked yet over there closes, and one that is open
 * in both places has the same time left. */
static void
test_sync_question (void)
{
	Game                    a, b;
	g_autoptr(LrgCutscene)  c = make_choice (TRUE);
	g_autoptr(GVariant)     before = NULL;
	g_autoptr(GVariant)     open = NULL;
	gfloat                  here = 0.0f, there = 0.0f;

	game_setup (&a);
	game_setup (&b);
	lrg_cutscene_director_register (a.director, NULL, c);
	lrg_cutscene_director_register (b.director, NULL, c);
	lrg_cutscene_director_play (a.director, c);
	lrg_cutscene_director_play (b.director, c);
	frames (&a, 30);
	before = lrg_cutscene_director_get_sync (a.director);
	frames (&b, 60);
	g_assert_nonnull (lrg_cutscene_director_get_choice (b.director, NULL, NULL));
	g_assert_true (lrg_cutscene_director_apply_sync (b.director, before, 0.0f));
	g_assert_null (lrg_cutscene_director_get_choice (b.director, NULL, NULL));
	frames (&b, 20);
	g_assert_nonnull (lrg_cutscene_director_get_choice (b.director, NULL, NULL));

	frames (&a, 75);
	g_assert_nonnull (lrg_cutscene_director_get_choice (a.director, NULL, &there));
	open = lrg_cutscene_director_get_sync (a.director);
	g_assert_true (lrg_cutscene_director_apply_sync (b.director, open, 0.0f));
	g_assert_nonnull (lrg_cutscene_director_get_choice (b.director, NULL, &here));
	g_assert_cmpfloat_with_epsilon (here, there, 1e-4);
	game_teardown (&a);
	game_teardown (&b);
}

/* ==========================================================================
 * Files with mistakes
 * ========================================================================== */

/* Each mistake is told, with its file, and costs only that setting. */
static void
test_file_mistakes (void)
{
	static const gchar *const complaints[] = {
		"*(data): there is no key 'skipable'*",
		"*'mark: wakl' is not known*",
		"*'queue: treu' is neither true nor false*",
		"*'blend_in: fast' is not a number*",
		"*role 'b': 'hold' does not know 'anmation'*",
		"*choice 'x': there is no key 'promt'*"
	};
	static const gchar text[] =
		"type: cutscene\n"
		"version: 1\n"
		"mark: wakl\n"
		"queue: treu\n"
		"block_input: off\n"
		"hide_hud: on\n"
		"blend_in: fast\n"
		"skipable: false\n"
		"roles:\n"
		"- binding: a\n"
		"  hold: [ai, physics]\n"
		"- binding: b\n"
		"  hold: anmation\n"
		"- binding: c\n"
		"  hold: none\n"
		"choices:\n"
		"- id: x\n"
		"  promt: Who?\n"
		"  hold: off\n";
	g_autoptr(LrgCutscene)  c = NULL;
	g_autoptr(LrgCutscene)  bad = NULL;
	g_autoptr(GError)       error = NULL;
	g_autofree gchar       *back = NULL;
	gboolean                queue = FALSE, block = TRUE, hud = FALSE;
	gint                    mark = -1;
	gfloat                  blend = 1.0f;
	guint                   i;

	for (i = 0; i < G_N_ELEMENTS (complaints); i++)
		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, complaints[i]);
	c = lrg_cutscene_new_from_data (text, -1, NULL, &error);
	g_test_assert_expected_messages ();
	g_assert_no_error (error);
	g_object_get (c, "queue", &queue, "block-input", &block, "hide-hud", &hud, "mark", &mark, "blend-in", &blend, NULL);
	g_assert_true (queue);
	g_assert_false (block);
	g_assert_true (hud);
	g_assert_cmpint (mark, ==, LRG_CUTSCENE_MARK_WARP);
	g_assert_cmpfloat (blend, ==, 0.0f);
	back = lrg_cutscene_to_data (c, &error);
	g_assert_no_error (error);
	g_assert_nonnull (strstr (back, "ai,physics"));
	g_assert_nonnull (strstr (back, "hold: none"));
	g_assert_nonnull (strstr (back, "hold: false"));
	/* b holds everything, which is not written */
	g_assert_null (strstr (strstr (back, "binding: b"), "hold: ai"));

	bad = lrg_cutscene_new_from_data ("type: cutscene\nversion: abc\n", -1, NULL, &error);
	g_assert_null (bad);
	g_assert_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_INVALID);
}

/* Another file for the sequence is another sequence, and what is written
 * names the one that was read. */
static void
test_sequence_path (void)
{
	g_autofree gchar       *dir = g_dir_make_tmp ("cutscene-XXXXXX", NULL);
	g_autofree gchar       *one = g_build_filename (dir, "one.rseq", NULL);
	g_autofree gchar       *two = g_build_filename (dir, "two.rseq", NULL);
	g_autofree gchar       *file = g_build_filename (dir, "scene.rcutscene", NULL);
	g_autoptr(LrgCutscene)  scene = make_scene ();
	g_autoptr(LrgCutscene)  after = make_after ();
	g_autoptr(LrgCutscene)  c = NULL;
	g_autoptr(LrgCutscene)  back = NULL;
	g_autoptr(GError)       error = NULL;
	g_autofree gchar       *text = NULL;

	g_assert_true (lrg_sequence_save_to_file (lrg_cutscene_get_sequence (scene), one, NULL));
	g_assert_true (lrg_sequence_save_to_file (lrg_cutscene_get_sequence (after), two, NULL));
	c = lrg_cutscene_new_from_file (one, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_cutscene_save_to_file (c, file, &error));
	back = lrg_cutscene_new_from_file (file, &error);
	g_assert_no_error (error);
	g_assert_nonnull (lrg_cutscene_get_sequence (back));
	g_assert_cmpfloat (lrg_sequence_get_length (lrg_cutscene_get_sequence (back)), ==, 2.0f);
	g_object_set (back, "sequence-path", "two.rseq", NULL);
	g_assert_cmpfloat (lrg_sequence_get_length (lrg_cutscene_get_sequence (back)), ==, 1.0f);

	/* One that was set stays: it did not come from the path */
	g_object_set (scene, "sequence-path", "three.rseq", NULL);
	g_assert_nonnull (lrg_cutscene_get_sequence (scene));

	/* One that only is in memory cannot be written, which is told */
	g_test_expect_message (NULL, G_LOG_LEVEL_MESSAGE, "*'after' has no sequence-path*");
	text = lrg_cutscene_to_data (after, NULL);
	g_test_assert_expected_messages ();
	g_assert_nonnull (text);
	remove_saves (dir);
}

/* ==========================================================================
 * With a window: a car, falling bodies, a player
 * ========================================================================== */

#define GW (320)
#define GH (180)

static void
add_look (LrgEntity3D      *e,
          LrgPrimitiveType  shape,
          gfloat            size,
          gfloat            r,
          gfloat            g,
          gfloat            b)
{
	LrgMeshRendererComponent *mesh = lrg_mesh_renderer_component_new_primitive (shape);

	if (shape == LRG_PRIMITIVE_CUBE)
		lrg_mesh_renderer_component_set_size (mesh, size, size, size);
	else
		g_object_set (mesh, "radius", (gdouble) size, NULL);
	lrg_mesh_renderer_component_set_color (mesh, r, g, b, 1.0f);
	add_component (e, mesh);
}

/* Draws the frame the way a game does that knows nothing of cutscenes but
 * the overlay: through the world's active camera. */
static Image
draw_frame (Game               *g,
            LrgWorld3DRenderer *renderer,
            RenderTexture2D     target,
            gboolean            overlay,
            const gchar        *name)
{
	const gchar *dir = g_getenv ("LRG_TEST_CUTSCENE_OUT");
	Image        image;

	BeginTextureMode (target);
	g_assert_true (lrg_world3d_renderer_render (renderer, g->world, NULL, NULL, GW, GH));
	if (overlay)
		lrg_cutscene_director_draw (g->director, GW, GH);
	EndTextureMode ();
	image = LoadImageFromTexture (target.texture);
	ImageFlipVertical (&image);
	if (dir != NULL)
	{
		g_autofree gchar *path = g_strdup_printf ("%s/%s.png", dir, name);

		g_assert_true (ExportImage (image, path));
	}
	return image;
}

/* Pixels that differ by more than a rounding. */
static guint
differences (Image a,
             Image b)
{
	const guint8 *p = a.data, *q = b.data;
	guint         n = 0, i;

	g_assert_cmpint (a.format, ==, b.format);
	for (i = 0; i < GW * GH; i++)
	{
		if (ABS (p[4 * i] - q[4 * i]) + ABS (p[4 * i + 1] - q[4 * i + 1]) + ABS (p[4 * i + 2] - q[4 * i + 2]) > 6)
			n++;
	}
	return n;
}

/* Where the yellow car is in the picture, or -1. */
static gfloat
car_column (Image image)
{
	const guint8 *p = image.data;
	gdouble       sum = 0.0;
	guint         n = 0, i;

	for (i = 0; i < GW * GH; i++)
	{
		if (p[4 * i] > 60 && p[4 * i + 1] > 40 && p[4 * i + 2] * 3 < p[4 * i])
		{
			sum += i % GW;
			n++;
		}
	}
	g_test_message ("car: %u pixels", n);
	return (n > 40) ? (gfloat) (sum / n) : -1.0f;
}

static void
test_gpu (void)
{
	Game                           g;
	g_autoptr(LrgCutscene)         c = NULL;
	g_autoptr(LrgWorld3DRenderer)  renderer = NULL;
	RenderTexture2D                target;
	Image                          before, first, middle, direct, bars, blend, after, moving, still;
	LrgCameraShot                  shot;
	LrgEntity3D                   *ball;
	const guint8                  *p;
	guint                          i;

	if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL)
	{
		g_test_skip ("No display (run under build-aux/xrun.sh)");
		return;
	}
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	SetTraceLogLevel (LOG_WARNING);
	InitWindow (64, 64, "test-cutscene");
	if (!IsWindowReady ())
	{
		g_test_skip ("No GL context");
		return;
	}

	game_setup (&g);
	target = LoadRenderTexture (GW, GH);
	renderer = lrg_world3d_renderer_new ();
	add_look (lrg_world3d_find_by_name (g.world, "ground"), LRG_PRIMITIVE_CUBE, 1.0f, 0.4f, 0.5f, 0.35f);
	{
		const gfloat wide[3] = { 200.0f, 1.0f, 200.0f };

		lrg_entity3d_set_scale (lrg_world3d_find_by_name (g.world, "ground"), wide);
	}
	add_look (g.player, LRG_PRIMITIVE_UV_SPHERE, 0.5f, 0.2f, 0.4f, 0.9f);
	add_look (g.car, LRG_PRIMITIVE_CUBE, 1.0f, 0.9f, 0.7f, 0.1f);
	lrg_cutscene_director_set_view_size (g.director, GW, GH);

	/* A shot from the left, then one from the right of the hero */
	{
		g_autoptr(LrgSequence)  seq = lrg_sequence_new ();
		LrgSequenceTrack       *cuts;

		lrg_sequence_set_length (seq, 2.0f);
		lrg_sequence_add_binding (seq, "actor-1", "player");
		key_at (seq, "actor-1", 0.0f, 0.0f, 0.5f, 0.0f);
		key_at (seq, "actor-1", 2.0f, 2.0f, 0.5f, 0.0f);
		key_at (seq, "left", 0.0f, -1.0f, 1.0f, 4.0f);
		key_at (seq, "right", 0.0f, 3.0f, 1.5f, 6.0f);
		cuts = add_track (seq, LRG_SEQUENCE_TRACK_CAMERA_CUT, NULL);
		add_cut (cuts, 0.0f, "left", 0.0f);
		add_cut (cuts, 1.0f, "right", 0.0f);
		c = lrg_cutscene_new (seq);
		g_object_set (c, "handback", LRG_CUTSCENE_HANDBACK_RESTORE, "letterbox", 2.4f, "letterbox-time", 0.1f, NULL);
	}

	/* The first picture of the cutscene, in the frame it is asked for */
	lrg_world3d_set_paused (g.world, TRUE);   /* so that before and after can be the same */
	before = draw_frame (&g, renderer, target, TRUE, "1-before");
	lrg_cutscene_director_play (g.director, c);
	first = draw_frame (&g, renderer, target, TRUE, "2-first");
	g_assert_cmpuint (differences (before, first), >, 2000);
	/* the hero is where the lens says: at 1 right, 0.5 down, 4 away */
	shot_of (&g, &shot);
	{
		gfloat t = tanf (shot.view.fovy * (gfloat) G_PI / 360.0f);
		gint   x = (gint) (GW * 0.5f * (1.0f + 0.25f / t * (gfloat) GH / (gfloat) GW));
		gint   y = (gint) (GH * 0.5f * (1.0f + 0.125f / t));

		p = (const guint8 *) first.data + 4 * (y * GW + x);
		g_test_message ("hero at %d %d: %u %u %u", x, y, p[0], p[1], p[2]);
		g_assert_cmpuint (p[2], >, p[0] + 40);
	}

	/* The active camera and the shot are one picture */
	for (i = 0; i < 70; i++)
		lrg_cutscene_director_update (g.director, DT);
	middle = draw_frame (&g, renderer, target, FALSE, "3-middle");
	shot_of (&g, &shot);
	BeginTextureMode (target);
	lrg_world3d_renderer_render_view (renderer, g.world, &shot.view);
	EndTextureMode ();
	direct = LoadImageFromTexture (target.texture);
	ImageFlipVertical (&direct);
	g_assert_cmpuint (differences (middle, direct), ==, 0);
	/* bars: 23 rows of black at either end */
	bars = draw_frame (&g, renderer, target, TRUE, "4-bars");
	p = (const guint8 *) bars.data + 4 * (20 * GW + GW / 2);
	g_assert_cmpuint (p[0] + p[1] + p[2], ==, 0);
	p = (const guint8 *) bars.data + 4 * (26 * GW + GW / 2);
	g_assert_cmpuint (p[0] + p[1] + p[2], >, 100);

	/* Over: the same picture as before, bars and all gone */
	lrg_cutscene_director_stop (g.director);
	for (i = 0; i < 10; i++)
		lrg_cutscene_director_update (g.director, DT);
	after = draw_frame (&g, renderer, target, TRUE, "5-after");
	g_assert_cmpuint (differences (before, after), ==, 0);

	/* And with the world running: things fall and drive in the picture */
	lrg_world3d_set_paused (g.world, FALSE);
	ball = add_body (g.world, "ball", 1.0f, 6.0f, -1.0f);
	add_look (ball, LRG_PRIMITIVE_UV_SPHERE, 0.5f, 0.9f, 0.1f, 0.1f);
	{
		const gfloat roll[3] = { 3.0f, 0.0f, 0.0f };

		lrg_entity3d_set_position_xyz (g.car, -2.0f, 0.5f, 1.5f);
		lrg_rigid_body_component_set_linear_velocity (component (g.car, LRG_TYPE_RIGID_BODY_COMPONENT), roll);
	}
	g_object_set (c, "blend-in", 0.5f, "letterbox", 0.0f, NULL);
	lrg_cutscene_director_play (g.director, c);
	for (i = 0; i < 15; i++)
		frame (&g, DT);
	blend = draw_frame (&g, renderer, target, TRUE, "6-blend");
	g_assert_cmpuint (differences (blend, before), >, 1000);
	for (i = 0; i < 50; i++)
		frame (&g, DT);
	still = draw_frame (&g, renderer, target, TRUE, "7-running");
	for (i = 0; i < 25; i++)
		frame (&g, DT);
	moving = draw_frame (&g, renderer, target, TRUE, "8-running");
	g_assert_cmpuint (differences (still, moving), >, 100);
	/* the car drives through the picture, and nobody told it to stop */
	g_assert_cmpfloat (car_column (still), >, 0.0f);
	g_assert_cmpfloat (car_column (moving), >, car_column (still) + 15.0f);

	UnloadImage (before);
	UnloadImage (first);
	UnloadImage (middle);
	UnloadImage (direct);
	UnloadImage (bars);
	UnloadImage (blend);
	UnloadImage (after);
	UnloadImage (moving);
	UnloadImage (still);
	UnloadRenderTexture (target);
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	game_teardown (&g);
	CloseWindow ();
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/cutscene/instant", test_instant);
	g_test_add_func ("/cutscene/blends", test_blends);
	g_test_add_func ("/cutscene/gameplay-camera", test_gameplay_camera);
	g_test_add_func ("/cutscene/world-goes-on", test_world_goes_on);
	g_test_add_func ("/cutscene/handback", test_handback);
	g_test_add_func ("/cutscene/controls", test_controls);
	g_test_add_func ("/cutscene/rigs-live", test_rigs_live);
	g_test_add_func ("/cutscene/skip", test_skip);
	g_test_add_func ("/cutscene/handlers", test_handlers);
	g_test_add_func ("/cutscene/queue", test_queue);
	g_test_add_func ("/cutscene/lost", test_lost);
	g_test_add_func ("/cutscene/cast", test_cast);
	g_test_add_func ("/cutscene/anchor", test_anchor);
	g_test_add_func ("/cutscene/marks", test_marks);
	g_test_add_func ("/cutscene/poses", test_poses);
	g_test_add_func ("/cutscene/clips", test_clips);
	g_test_add_func ("/cutscene/like-film", test_like_film);
	g_test_add_func ("/cutscene/frame-rate", test_frame_rate);
	g_test_add_func ("/cutscene/presentation", test_presentation);
	g_test_add_func ("/cutscene/pause", test_pause);
	g_test_add_func ("/cutscene/choice", test_choice);
	g_test_add_func ("/cutscene/quick-time", test_quick_time);
	g_test_add_func ("/cutscene/control", test_control);
	g_test_add_func ("/cutscene/groups", test_groups);
	g_test_add_func ("/cutscene/navigation", test_navigation);
	g_test_add_func ("/cutscene/save", test_save);
	g_test_add_func ("/cutscene/sync", test_sync);
	g_test_add_func ("/cutscene/file", test_file);
	g_test_add_func ("/cutscene/component", test_component);
	g_test_add_func ("/cutscene/story", test_story);
	g_test_add_func ("/cutscene/hints", test_hints);
	g_test_add_func ("/cutscene/loop", test_loop);
	g_test_add_func ("/cutscene/visual-script", test_visual_script);
	g_test_add_func ("/cutscene/hooks", test_hooks);
	g_test_add_func ("/cutscene/controllers", test_controllers);
	g_test_add_func ("/cutscene/replaced", test_replaced);
	g_test_add_func ("/cutscene/actor-handlers", test_actor_handlers);
	g_test_add_func ("/cutscene/no-vain-interruption", test_no_vain_interruption);
	g_test_add_func ("/cutscene/choice-clock", test_choice_clock);
	g_test_add_func ("/cutscene/choice-replaced", test_choice_replaced);
	g_test_add_func ("/cutscene/branch-anchor", test_branch_anchor);
	g_test_add_func ("/cutscene/sync-choice", test_sync_choice);
	g_test_add_func ("/cutscene/subsequence", test_subsequence);
	g_test_add_func ("/cutscene/stream", test_stream);
	g_test_add_func ("/cutscene/own-clips", test_own_clips);
	g_test_add_func ("/cutscene/rig-anchor", test_rig_anchor);
	g_test_add_func ("/cutscene/listener", test_listener);
	g_test_add_func ("/cutscene/save-keeps", test_save_keeps);
	g_test_add_func ("/cutscene/player-handlers", test_player_handlers);
	g_test_add_func ("/cutscene/skip-choice", test_skip_choice);
	g_test_add_func ("/cutscene/undo", test_undo);
	g_test_add_func ("/cutscene/control-restores", test_control_restores);
	g_test_add_func ("/cutscene/world-gone-blending", test_world_gone_blending);
	g_test_add_func ("/cutscene/load-over", test_load_over);
	g_test_add_func ("/cutscene/load-alone", test_load_alone);
	g_test_add_func ("/cutscene/load-pairs", test_load_pairs);
	g_test_add_func ("/cutscene/save-stage", test_save_stage);
	g_test_add_func ("/cutscene/save-moments", test_save_moments);
	g_test_add_func ("/cutscene/save-before-choice", test_save_before_choice);
	g_test_add_func ("/cutscene/save-branch", test_save_branch);
	g_test_add_func ("/cutscene/save-walk", test_save_walk);
	g_test_add_func ("/cutscene/stop-while-saving", test_stop_while_saving);
	g_test_add_func ("/cutscene/sync-back", test_sync_back);
	g_test_add_func ("/cutscene/sync-gathering", test_sync_gathering);
	g_test_add_func ("/cutscene/sync-question", test_sync_question);
	g_test_add_func ("/cutscene/file-mistakes", test_file_mistakes);
	g_test_add_func ("/cutscene/sequence-path", test_sequence_path);
	g_test_add_func ("/cutscene/gpu", test_gpu);
	return g_test_run ();
}
