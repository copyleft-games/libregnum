/* hike.c - a trail in tennis shoes, and the same trail in hiking boots
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody walks uphill over grass, gravel, earth, mud, a slab of wet rock and snow, first in tennis
 * shoes. Then the trail is made whole again and they go once more in boots with lugs. In the
 * end both go side by side. All they do is want to go at one speed: what they get, where they
 * slip, what they leave behind and what is heard follow from soles, ground and weight.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define WANTS      1.35         /* m/s */
#define ON_ROCK    1.2          /* on a wet slab people mind their feet a little */
#define FROM       232.0f       /* m along the trail, which lies along X */
#define TO         281.0f
#define BOTH_FROM  251.5f
#define BOTH_TO    274.0f
#define SIDE       60.0f        /* m, where it lies across */
#define FIRST      3.5          /* s: the first walk begins */
#define LONGEST    75.0         /* s that a walk may take */
#define LANE       0.75f        /* m from the middle, when there are two */
#define ROCK_FROM  264.6f        /* m where the slab lies */
#define ROCK_TO    270.4f

typedef struct
{
	LrgEntity3D        *entity;
	LrgWalkerComponent *walker;
	LrgLivingComponent *living;
	gfloat              at[3];
	gfloat              lane;
	gfloat              lies[3];    /* where the hips are, seen from where they stood */
	gdouble             since;      /* s that this walk has taken */
	gdouble             speed;
	guint               slips;      /* of this walk */
	guint               falls;      /* and really lay there */
	gboolean            trips;      /* a foot went too far: they catch themselves, or not */
	gdouble             level;      /* dB of the last step */
	gboolean            held;       /* physics had them */
	gboolean            goes;
} Person;

typedef struct
{
	Person     who[2];              /* in tennis shoes, in boots */
	LrgEntity3D *field;
	guint       part;               /* 0, 1: alone, 2: both */
	gdouble     began;              /* s when this part began */
	gboolean    walking;
	gfloat      eye[3];
	guint       shot;
	gdouble     took[2];            /* s */
	guint       slipped[3];
	guint       fell[3];
	gfloat      both[2];
} Hike;

static void
on_slipped (LrgWalkerComponent *walker,
            guint               side,
            Person             *who)
{
	(void) walker;
	(void) side;
	who->slips++;
}

static void
on_fell (LrgWalkerComponent *walker,
         Person             *who)
{
	(void) walker;
	who->trips = TRUE;
}

/* how loud the step is that was just taken, 1 m away */
static void
on_stepped (LrgWalkerComponent *walker,
            guint               side,
            Person             *who)
{
	LrgFootstep        step;
	guint              n;
	g_autofree gfloat *samples = NULL;

	(void) side;
	if (!lrg_walker_component_get_step (walker, &step))
		return;
	samples = lrg_footstep_synthesize (&step, 24000, &n);
	who->level = lrg_footstep_get_level (samples, n, 24000);
}

/* the trail under a place, a little evened out: a body does not follow each stone */
static gfloat
find_trail (ExampleDrive *drive,
            gfloat        x,
            gfloat        z)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (drive->world);
	const gfloat      down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat            sum = 0.0f;
	guint             n = 0;
	gint              i;

	for (i = -3; i <= 3; i++)
	{
		const gfloat from[3] = { x + 0.1f * (gfloat) i, 200.0f, z };
		LrgRayHit    hit;

		/* people have no bodies of their own but while they fall */
		if (!lrg_dynamics_world_raycast (physics, from, down, 400.0f, 1u, G_MAXUINT, &hit))
			continue;
		sum += 200.0f - hit.fraction;
		n++;
	}
	return n > 0 ? sum / (gfloat) n : 0.0f;
}

static void
place (ExampleDrive *drive,
       Person       *who,
       gfloat        x,
       gfloat        lane)
{
	const gfloat ahead[3] = { 0.0f, 0.0f, 0.0f };

	who->at[0] = x;
	who->at[2] = who->lane = SIDE + lane;
	who->at[1] = find_trail (drive, x, who->at[2]);
	who->slips = who->falls = 0;
	who->trips = who->held = FALSE;
	who->since = who->speed = 0.0;
	who->lies[0] = who->lies[1] = who->lies[2] = 0.0f;
	who->goes = FALSE;
	lrg_entity3d_set_position (who->entity, who->at);
	lrg_entity3d_set_rotation_euler (who->entity, ahead);
	lrg_walker_component_get_up (who->walker);
}

/* What is seen of the slab is what feet meet, also when nothing is drawn. */
static void
harden_slab (ExampleDrive *drive)
{
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *path = g_build_filename (drive->data, "..", "examples", "data", "hike", "slab.mesh.yaml", NULL);
	g_autoptr(LrgMeshData) mesh = lrg_mesh_recipe_load_mesh (path, &error);
	LrgEntity3D           *slab = lrg_world3d_find_by_name (drive->world, "Slab");
	const gfloat          *points;
	const guint32         *triangles;
	gsize                  n_points = 0, n_triangles = 0;

	if (mesh == NULL || slab == NULL)
		g_error ("the slab: %s", error != NULL ? error->message : "not in the level");
	points = lrg_mesh_data_get_positions (mesh, &n_points);
	triangles = lrg_mesh_data_get_indices (mesh, &n_triangles);
	lrg_collider_component3d_set_mesh_data (LRG_COLLIDER_COMPONENT3D (lrg_entity3d_get_component (slab, LRG_TYPE_COLLIDER_COMPONENT3D)), points, n_points,
	                                        triangles, n_triangles);
}

static void
open_hike (ExampleDrive *drive)
{
	static const gchar *const names[2] = { "Tennis", "Hiker" };
	Hike                     *hike = (Hike *) drive->own;
	guint                     i;

	harden_slab (drive);
	hike->field = lrg_world3d_find_by_name (drive->world, "Trail");
	for (i = 0; i < 2; i++)
	{
		Person *who = &hike->who[i];

		who->entity = lrg_world3d_find_by_name (drive->world, names[i]);
		who->walker = LRG_WALKER_COMPONENT (lrg_entity3d_get_component (who->entity, LRG_TYPE_WALKER_COMPONENT));
		who->living = LRG_LIVING_COMPONENT (lrg_entity3d_get_component (who->entity, LRG_TYPE_LIVING_COMPONENT));
		g_signal_connect (who->walker, "slipped", G_CALLBACK (on_slipped), who);
		g_signal_connect (who->walker, "fell", G_CALLBACK (on_fell), who);
		g_signal_connect (who->walker, "stepped", G_CALLBACK (on_stepped), who);
	}
}

/* One step of somebody who wants to go on. */
static void
go (ExampleDrive *drive,
    Person       *who,
    gfloat        to)
{
	/* whom physics has lies where they fell, and gets up there */
	if (who->living != NULL && lrg_living_component_get_body (who->living) != NULL)
	{
		LrgPersonComponent *person = LRG_PERSON_COMPONENT (lrg_entity3d_get_component (who->entity, LRG_TYPE_PERSON_COMPONENT));
		gfloat              hips[3];

		who->since += who->goes ? DRIVE_STEP : 0.0;
		who->speed = 0.0;
		if (who->trips && lrg_person_component_get_bone_position (person, "hips", hips) && hips[1] - find_trail (drive, hips[0], hips[2]) < 0.6f)
		{
			who->falls++;
			who->trips = FALSE;
		}
		who->held = TRUE;
		if (lrg_person_component_get_bone_position (person, "hips", hips))
		{
			who->lies[0] += (hips[0] - who->at[0] - who->lies[0]) * 0.04f;
			who->lies[1] += (hips[1] - who->at[1] - 0.95f - who->lies[1]) * 0.04f;
			who->lies[2] += (hips[2] - who->at[2] - who->lies[2]) * 0.04f;
		}
		return;
	}
	if (who->held)
	{
		lrg_entity3d_get_position (who->entity, who->at);
		who->lies[0] = who->lies[2] = 0.0f;
	}
	who->lies[1] *= 0.96f;
	who->held = who->trips = FALSE;
	if (who->goes)
	{
		const gfloat y = who->at[1];
		gfloat       turn[3];
		gdouble      wants = who->at[0] < to ? lrg_walker_component_get_speed (who->walker, who->at[0] > ROCK_FROM - 0.8f && who->at[0] < ROCK_TO ? ON_ROCK : WANTS) : 0.0;

		who->since += who->at[0] < to ? DRIVE_STEP : 0.0;
		/* nobody is at once as fast as they want */
		who->speed += CLAMP (wants - who->speed, -3.0 * DRIVE_STEP, 1.5 * DRIVE_STEP);
		who->at[0] += (gfloat) (who->speed * DRIVE_STEP);
		who->at[2] += (who->lane - who->at[2]) * 0.02f;
		/* who got up looks somewhere else, and turns back to the trail */
		lrg_entity3d_get_rotation_euler (who->entity, turn);
		turn[1] -= CLAMP (remainderf (turn[1], 2.0f * (gfloat) G_PI), -2.5f * DRIVE_STEP, 2.5f * DRIVE_STEP);
		lrg_entity3d_set_rotation_euler (who->entity, turn);
		who->at[1] = y + (find_trail (drive, who->at[0], who->at[2]) - y) * 0.15f;
	}
	lrg_entity3d_set_position (who->entity, who->at);
}

static void
begin (ExampleDrive *drive,
       guint         part)
{
	Hike *hike = (Hike *) drive->own;

	if (part > 0)
		lrg_ground_component_reset (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (hike->field, LRG_TYPE_GROUND_COMPONENT)));
	hike->part = part;
	hike->began = drive->time;
	hike->walking = FALSE;
	hike->shot = G_MAXUINT;
	if (part < 2)
	{
		place (drive, &hike->who[part], FROM, 0.0f);
		/* the other one waits out of sight */
		place (drive, &hike->who[1 - part], FROM - 150.0f, 0.0f);
	}
	else
	{
		place (drive, &hike->who[0], BOTH_FROM, -LANE);
		place (drive, &hike->who[1], BOTH_FROM, LANE);
	}
}

static void
step_hike (ExampleDrive *drive)
{
	Hike        *hike = (Hike *) drive->own;
	const gdouble t = drive->time - hike->began;
	guint         i;

	if (drive->frame == 1)
		begin (drive, 0);
	if (drive->frame < 2)
		return;
	if (!hike->walking && t > FIRST)
	{
		hike->walking = TRUE;
		for (i = 0; i < 2; i++)
			hike->who[i].goes = hike->part == 2 || hike->part == i;
	}
	for (i = 0; i < 2; i++)
		go (drive, &hike->who[i], hike->part < 2 ? TO : BOTH_TO);
	if (hike->part < 2)
	{
		Person *who = &hike->who[hike->part];

		if (hike->walking && (who->at[0] >= TO || t > FIRST + LONGEST))
		{
			hike->took[hike->part] = who->since;
			hike->slipped[hike->part] = who->slips;
			hike->fell[hike->part] = who->falls;
			begin (drive, hike->part + 1);
		}
	}
	else
		for (i = 0; i < 2; i++)
			hike->both[i] = hike->who[i].at[0];
}

/* a place beside somebody: @ahead, @up and @aside of them */
static void
beside (const Person *who,
        gfloat        ahead,
        gfloat        up,
        gfloat        aside,
        gfloat       *out)
{
	out[0] = who->at[0] + ahead;
	out[1] = who->at[1] + up;
	out[2] = who->at[2] + aside;
}

static void
look_hike (ExampleDrive *drive,
           gfloat       *eye,
           gfloat       *target,
           gfloat       *fov)
{
	/* m along the trail where a shot begins; how it stands to them; and where it looks */
	static const struct { gfloat from; gfloat eye[3]; gfloat at[3]; gfloat fov; gboolean stays; } shots[] = {
		{ -99.0f, { 2.6f, 1.25f, 2.4f }, { 0.1f, 0.75f, 0.0f }, 42.0f, FALSE },      /* over the gravel */
		{ 238.6f, { 0.45f, 0.22f, 1.25f }, { 0.05f, 0.10f, 0.0f }, 38.0f, FALSE },     /* what they wear */
		{ 242.0f, { -1.5f, 0.55f, 1.15f }, { -0.1f, 0.12f, 0.0f }, 45.0f, FALSE },     /* feet, from behind */
		{ 249.0f, { 6.0f, 1.7f, 1.6f }, { 0.0f, 0.8f, 0.0f }, 40.0f, TRUE },           /* they come */
		{ 254.5f, { -1.45f, 0.75f, 1.05f }, { -0.35f, 0.02f, 0.0f }, 46.0f, FALSE },  /* prints in the mud */
		{ 259.5f, { 1.2f, 0.65f, 2.3f }, { -0.1f, 0.45f, 0.0f }, 44.0f, FALSE },      /* the mud from the side */
		{ 263.6f, { 6.4f, 1.5f, 2.2f }, { 0.0f, 0.7f, 0.0f }, 46.0f, TRUE },          /* the slab */
		{ 270.8f, { -2.2f, 1.2f, 1.7f }, { 0.3f, 0.5f, 0.0f }, 46.0f, FALSE },        /* into the snow */
		{ 276.0f, { 3.4f, 1.6f, -2.3f }, { -0.6f, 0.6f, 0.0f }, 44.0f, FALSE },       /* and what lies behind */
	};
	Hike         *hike = (Hike *) drive->own;
	const Person *who = &hike->who[MIN (hike->part, 1u)];
	const gdouble t = drive->time - hike->began;
	guint         shot = 0;

	if (hike->part < 2 && t < FIRST - 0.3)
	{
		/* who it is */
		beside (who, 2.3f, 1.3f, 2.0f, eye);
		beside (who, 0.0f, 0.85f, 0.0f, target);
		*fov = 46.0f;
		return;
	}
	if (hike->part == 2)
	{
		const gfloat ahead = 0.5f * (hike->who[0].at[0] + hike->who[1].at[0]);
		const gfloat up = 0.5f * (hike->who[0].at[1] + hike->who[1].at[1]);
		const gfloat apart = fabsf (hike->who[0].at[0] - hike->who[1].at[0]);

		eye[0] = ahead + 4.2f + 0.7f * apart;
		eye[1] = up + 1.7f + 0.15f * apart;
		eye[2] = SIDE + 1.9f;
		target[0] = ahead - 0.2f;
		target[1] = up + 0.65f;
		target[2] = SIDE;
		*fov = 44.0f;
		return;
	}
	while (shot + 1u < G_N_ELEMENTS (shots) && who->at[0] >= shots[shot + 1u].from)
		shot++;
	if (shot != hike->shot || !shots[shot].stays)
		beside (who, shots[shot].eye[0], shots[shot].eye[1], shots[shot].eye[2], hike->eye);
	hike->shot = shot;
	/* over the ground there */
	hike->eye[1] = MAX (hike->eye[1], find_trail (drive, hike->eye[0], hike->eye[2]) + 0.3f);
	eye[0] = hike->eye[0];
	eye[1] = hike->eye[1];
	eye[2] = hike->eye[2];
	beside (who, shots[shot].at[0] + who->lies[0], shots[shot].at[1] + 0.5f * who->lies[1], shots[shot].at[2] + who->lies[2], target);
	*fov = shots[shot].fov;
}

static const gchar *
ground_at (gfloat x)
{
	return x < 238.0f ? "Grass" : x < 246.0f ? "Gravel" : x < 256.0f ? "Earth" : x < ROCK_FROM ? "Mud" : x < ROCK_TO ? "Wet rock" : x < 272.3f ? "Earth" : "Snow";
}

static void
write_hike (ExampleDrive *drive)
{
	static const gchar *const shoes[2] = { "Tennis shoes", "Hiking boots" };
	const Hike               *hike = (const Hike *) drive->own;
	const Color               white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	const guint               n = hike->part == 2 ? 2 : 1;
	guint                     i;

	if (drive->frame < 3)
		return;
	example_drive_panel (drive, 50.0f, n == 1 ? 900.0f : 836.0f, 1500.0f, n == 1 ? 116.0f : 182.0f);
	for (i = 0; i < n; i++)
	{
		const guint       which = n == 2 ? i : hike->part;
		const Person     *who = &hike->who[which];
		const gfloat      y = (n == 1 ? 940.0f : 872.0f) + 66.0f * (gfloat) i;
		const Color       color = which == 0 ? white : amber;
		LrgStride        *stride = lrg_walker_component_get_stride (who->walker);
		LrgEffort        *effort = lrg_walker_component_get_effort (who->walker);
		LrgEffortReading  tired;
		LrgSoleState      sole = { 0.0, 0.0, 0.0, 0.0 };
		g_autofree gchar *speed = g_strdup_printf ("%.1f km/h", 3.6 * who->speed);
		g_autofree gchar *slips = g_strdup_printf ("%u slip%s%s", who->slips, who->slips == 1 ? "" : "s", who->falls > 0 ? ", fell" : "");
		g_autofree gchar *steps = NULL, *pulse = NULL, *tread = NULL;

		if (stride == NULL)
			continue;
		(void) lrg_stride_get_sole (stride, 0, &sole);
		memset (&tired, 0, sizeof tired);
		if (effort != NULL)
			lrg_effort_read (effort, &tired);
		steps = g_strdup_printf ("steps %.0f dB", who->level);
		pulse = g_strdup_printf ("pulse %.0f", tired.pulse);
		tread = g_strdup_printf ("tread %.0f %% clogged", 100.0 * sole.packed);
		example_drive_write (drive, FALSE, 80.0f, y, color, shoes[which]);
		example_drive_write (drive, FALSE, 350.0f, y, color, ground_at (who->at[0]));
		example_drive_write (drive, FALSE, 520.0f, y, color, speed);
		example_drive_write (drive, FALSE, 690.0f, y, color, tread);
		example_drive_write (drive, FALSE, 1000.0f, y, color, slips);
		example_drive_write (drive, FALSE, 1210.0f, y, color, steps);
		example_drive_write (drive, FALSE, 1410.0f, y, color, pulse);
	}
}

static gboolean
check_hike (ExampleDrive *drive)
{
	const Hike *hike = (const Hike *) drive->own;
	guint       i;

	for (i = 0; i < 2; i++)
		g_print ("%s: %.1f s, %u slips, %u falls\n", i == 0 ? "tennis shoes" : "boots", hike->took[i], hike->slipped[i], hike->fell[i]);
	g_print ("side by side: %.1f m in tennis shoes, %.1f m in boots, part %u\n", (gdouble) hike->both[0], (gdouble) hike->both[1], hike->part);
	return hike->part == 2 && hike->slipped[0] >= hike->slipped[1] + 5 && hike->took[1] < hike->took[0] && hike->fell[1] == 0;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"hike", "A trail over grass, gravel, mud, wet rock and snow: once in tennis shoes, once in boots.",
		"hike.rlevel", 121.0, sizeof (Hike), open_hike, step_hike, look_hike, write_hike, check_hike
	};

	return example_drive_main (argc, argv, &show);
}
