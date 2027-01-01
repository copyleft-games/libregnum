/* lrg-template-level-private.h - a player of a template who is somebody in a level
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgFPSTemplate and LrgThirdPersonTemplate share once they are bound to an LrgWorld3D:
 * feet by a walker3d, a gun by a firearm3d and a shooter3d, grenades by grenade3d.  A template
 * says where somebody wants to go and look; this asks the level what comes of it.
 */

#pragma once

#include "../firearm/lrg-firearm-component.h"
#include "../firearm/lrg-shooter-component.h"
#include "../foot/lrg-walker-component.h"
#include "../graphics/lrg-camera3d.h"
#include "../input/lrg-input-map.h"
#include "../person/lrg-person-component.h"
#include "../physics/lrg-character-controller.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/* What a template is told.  A handler may do anything, also bind another level. */
typedef struct
{
	void (*slipped) (gpointer owner, guint side);
	void (*fell)    (gpointer owner);
	void (*fired)   (gpointer owner);
	void (*jammed)  (gpointer owner, LrgActionJam jam);
	void (*thrown)  (gpointer owner, LrgEntity3D *grenade);
} LrgTemplateLevelHooks;

typedef struct
{
	gfloat   ahead;          /* -1 to 1 */
	gfloat   right;
	gboolean jump;           /* just now, as reload, dodge and shoulder */
	gboolean sprint;
	gboolean crouch;
	gboolean sneak;
	gboolean dodge;
	gboolean fire;
	gboolean aim;
	gboolean breath;
	gboolean reload;
	gboolean grenade;
} LrgTemplateLevelInput;

typedef enum
{
	LRG_TEMPLATE_RELOAD_NONE,
	LRG_TEMPLATE_RELOAD_DROP,       /* the old magazine goes */
	LRG_TEMPLATE_RELOAD_INSERT,
	LRG_TEMPLATE_RELOAD_REMEDY      /* what the action still asks for */
} LrgTemplateReload;

typedef struct
{
	/* what the game asked for */
	LrgWorld3D                  *world;
	gchar                       *player_name;
	gchar                       *gun_name;
	gboolean                     steps;
	gboolean                     guns;
	gboolean                     grenades;
	gboolean                     body;
	gboolean                     steps_level;    /* the template runs the level */
	gfloat                       view_kick;

	gpointer                     owner;
	const LrgTemplateLevelHooks *hooks;
	gboolean                     rolls;          /* a third person template: has a dodge */

	LrgCamera3D                 *camera;         /* what the level is seen and heard from */

	/* what was found, all weak */
	LrgEntity3D                 *player;
	LrgWalkerComponent          *walker;
	LrgPersonComponent          *person;
	LrgShooterComponent         *shooter;
	LrgFirearmComponent         *gun;
	gulong                       on_slipped;
	gulong                       on_fell;
	gulong                       on_fired;
	gulong                       on_jammed;
	gboolean                     moved_in;       /* the player was found just now */

	/* feet */
	LrgCharacterController      *controller;
	gfloat                       way[2];         /* m/s along x and z */
	gfloat                       grip;           /* m/s2 that the ground lets them push with */
	gfloat                       low;            /* 0 upright to 1 crouched */
	gfloat                       climbs;         /* m that the body is still below its feet's step */
	gfloat                       lies;           /* s that they have lain, over 0 after a fall */
	gdouble                      stepped;        /* s of this frame that the level has had */

	/* gun */
	gboolean                     fire_was;
	gboolean                     wants_shot;     /* a click that came before the sights were up */
	gfloat                       pulls;          /* s that the finger stays */
	gfloat                       lingers;        /* s that the gun stays up after a shot */
	gboolean                     raised;
	LrgTemplateReload            reload;
	guint                        tries;          /* things that hands did for it so far */

	/* grenade */
	LrgEntity3D                 *in_hand;        /* weak */
	gboolean                     grenade_was;
	gfloat                       takes;          /* s since it was taken */
	gfloat                       throws;         /* s until the arm comes back */
	guint                        n_grenades;
} LrgTemplateLevel;

G_GNUC_INTERNAL void         _lrg_template_level_init         (LrgTemplateLevel            *self,
                                                               gpointer                     owner,
                                                               const LrgTemplateLevelHooks *hooks,
                                                               gboolean                     rolls);
G_GNUC_INTERNAL void         _lrg_template_level_clear        (LrgTemplateLevel            *self);
G_GNUC_INTERNAL void         _lrg_template_level_bind         (LrgTemplateLevel            *self,
                                                               LrgWorld3D                  *world,
                                                               const gchar                 *player,
                                                               const gchar                 *gun);
/* Whether anything was asked for and the player is there; looks for all of it.  @camera is
 * the one of the template: the active one of the level from then on. */
G_GNUC_INTERNAL gboolean     _lrg_template_level_find         (LrgTemplateLevel            *self,
                                                               LrgCamera3D                 *camera);
/* The same without looking: whether the last frame was played in the level. */
G_GNUC_INTERNAL gboolean     _lrg_template_level_is_on        (LrgTemplateLevel            *self);
G_GNUC_INTERNAL gboolean     _lrg_template_level_has_gun      (LrgTemplateLevel            *self);
G_GNUC_INTERNAL void         _lrg_template_level_add_actions  (LrgTemplateLevel            *self,
                                                               LrgInputMap                 *map);
G_GNUC_INTERNAL void         _lrg_template_level_read_input   (LrgTemplateLevel            *self,
                                                               LrgInputMap                 *map,
                                                               LrgTemplateLevelInput       *out);
/* Hands: aim, trigger, magazine and grenade. @eye and @ahead are of who looks. */
G_GNUC_INTERNAL void         _lrg_template_level_handle       (LrgTemplateLevel            *self,
                                                               const LrgTemplateLevelInput *input,
                                                               const gfloat                *eye,
                                                               const gfloat                *ahead,
                                                               const gfloat                *aim_at,
                                                               LrgAimStance                 stance,
                                                               gfloat                       delta);
/* Feet: moves @pos for @delta s and runs the level along with it.  @wish is m/s along x and z.
 * Returns how fast they landed, 0 when they did not. */
G_GNUC_INTERNAL gfloat       _lrg_template_level_walk         (LrgTemplateLevel            *self,
                                                               gfloat                      *pos,
                                                               gfloat                      *fall,
                                                               gboolean                    *grounded,
                                                               const gfloat                *wish,
                                                               gfloat                       turn,
                                                               gboolean                     crouch,
                                                               gboolean                     sneak,
                                                               gfloat                       gravity,
                                                               gfloat                       delta);
/* What the level has not had yet of a frame of @delta s. */
G_GNUC_INTERNAL void         _lrg_template_level_finish       (LrgTemplateLevel            *self,
                                                               gfloat                       delta);
G_GNUC_INTERNAL gboolean     _lrg_template_level_can_stand    (LrgTemplateLevel            *self,
                                                               const gfloat                *pos);
G_GNUC_INTERNAL gboolean     _lrg_template_level_get_eye      (LrgTemplateLevel            *self,
                                                               gfloat                      *out);
/* What @from sees along @ahead, from @skip m on: a place on it, or one 200 m away. */
G_GNUC_INTERNAL gboolean     _lrg_template_level_look         (LrgTemplateLevel            *self,
                                                               const gfloat                *from,
                                                               const gfloat                *ahead,
                                                               gfloat                       skip,
                                                               gfloat                       far,
                                                               gfloat                      *out);
/* Degrees that the kick of the gun turns the view: to the left, and up. */
G_GNUC_INTERNAL void         _lrg_template_level_get_kick     (LrgTemplateLevel            *self,
                                                               gfloat                      *out_left,
                                                               gfloat                      *out_up);
G_GNUC_INTERNAL gboolean     _lrg_template_level_start_reload (LrgTemplateLevel            *self);
G_GNUC_INTERNAL gint         _lrg_template_level_get_rounds   (LrgTemplateLevel            *self);
G_GNUC_INTERNAL void         _lrg_template_level_set_rounds   (LrgTemplateLevel            *self,
                                                               gint                         rounds);
G_GNUC_INTERNAL LrgActionJam _lrg_template_level_get_jam      (LrgTemplateLevel            *self);
G_GNUC_INTERNAL gboolean     _lrg_template_level_throw        (LrgTemplateLevel            *self,
                                                               const gfloat                *eye,
                                                               const gfloat                *ahead,
                                                               gfloat                       speed);
/* A line of what is in the hands, at the lower right. */
G_GNUC_INTERNAL void         _lrg_template_level_draw_hands   (LrgTemplateLevel            *self,
                                                               gboolean                     rounds);

G_END_DECLS
