/* lrg-heating.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHeating: a plate, a bar or a ball that is heated and cooled: how hot it is all
 * through, what dries, melts, chars, burns and cracks of it, and what goes off as
 * liquid, slag, steam, smoke and gas, with books of every gram and joule.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-ageing-settings.h"
#include "lrg-substance-ask.h"

G_BEGIN_DECLS

/**
 * LrgHeatShape:
 * @LRG_HEAT_PLATE: a plate, heated from both faces; all numbers are for a square
 *   metre of it
 * @LRG_HEAT_BAR: a round bar, heated all around; for a metre of it
 * @LRG_HEAT_BALL: a ball; for the whole
 *
 * Shapes that heat goes through in one direction.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_HEAT_PLATE,
	LRG_HEAT_BAR,
	LRG_HEAT_BALL
} LrgHeatShape;

LRG_AVAILABLE_IN_ALL
GType lrg_heat_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HEAT_SHAPE (lrg_heat_shape_get_type ())

typedef struct _LrgHeatFace  LrgHeatFace;
typedef struct _LrgHeatBooks LrgHeatBooks;

/**
 * LrgHeatFace:
 * @temperature: of the air or water at the face, in kelvin
 * @transfer: W/(m2 K) between them: 5 in a still room, 25 in a fire, 35 in the hot
 *   gas over burning oil, 1000 and more in water
 * @radiant: temperature of what it sees and is shone at by, in kelvin
 * @flux: more heat that falls on it: a sun, a fire at some distance, W/m2
 * @touching: temperature of a solid it touches, in kelvin
 * @touch: W/(m2 K) to that; 0: it touches nothing
 * @oxygen: by that of fresh air, 0 to 1
 * @fall: how far what melts has to run until it is off, in metres; 0: it stays, as
 *   in a pan
 * @flame: whether there is a flame or a spark that lights what comes off
 *
 * What is at a face of a heated thing.
 *
 * Since: 0.38
 */
struct _LrgHeatFace
{
	gdouble  temperature;
	gdouble  transfer;
	gdouble  radiant;
	gdouble  flux;
	gdouble  touching;
	gdouble  touch;
	gdouble  oxygen;
	gdouble  fall;
	gboolean flame;
};

LRG_AVAILABLE_IN_ALL
GType lrg_heat_face_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HEAT_FACE (lrg_heat_face_get_type ())

/**
 * lrg_heat_face_init:
 * @self: (out caller-allocates): what to fill
 * @temperature: of the air and all there is to be seen, in kelvin
 * @transfer: W/(m2 K)
 *
 * Fresh air, no flame, nothing touches it, and what melts stays.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heat_face_init (LrgHeatFace *self,
                         gdouble      temperature,
                         gdouble      transfer);

/**
 * lrg_heat_face_copy:
 * @self: (nullable): an #LrgHeatFace
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_heat_face_free()
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgHeatFace * lrg_heat_face_copy (const LrgHeatFace *self);

/**
 * lrg_heat_face_free:
 * @self: (transfer full) (nullable): an #LrgHeatFace
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heat_face_free (LrgHeatFace *self);

/**
 * LrgHeatBooks:
 * @solid: kg of the material that are there, molten or not
 * @char_left: kg of char on it
 * @ash: kg of ash
 * @water: kg of water in it
 * @melt: kg that have run off
 * @slag: kg of slag that have run off
 * @steam: kg of water that went off as steam
 * @smoke: kg of gas and tar that came out of it and did not burn
 * @burnt: kg of that which did burn
 * @char_burnt: kg of char that glowed away
 * @oxygen: kg of oxygen both took
 * @carbon_dioxide: kg that came of it
 * @carbon_monoxide: kg
 * @vapour: kg of water that came of burning
 * @soot: kg
 * @heat_in: J that came in through its faces
 * @heat_shone: J of @heat_in that came from elsewhere than the air at the face and the
 *   flames of its own: shone at it (less what it shines itself), touched or given
 * @heat_glow: J that its char gave it by glowing
 * @heat_split: J it took to take the material apart
 * @heat_off: J that left it with steam, smoke and melt
 * @heat_melt: J of @heat_off that went with melt and slag, with what melting took
 * @heat_flame: J the flames gave off in all; some of it is in @heat_in
 * @heat_stored: J in it now, against room temperature and dry, solid material
 * @oxide: kg of oxide that burning metal left on it, with the oxygen that is in it
 * @oxide_smoke: kg of oxide that went off as white smoke
 *
 * What there is and what became of the rest since the beginning, for a square metre
 * of a plate, a metre of a bar or a whole ball.  @solid, @char_left, @ash, @water,
 * @melt, @slag, @steam, @smoke, @burnt and @char_burnt are what was there;
 * @burnt, @char_burnt and @oxygen are the gases, the soot and the oxide; and what is stored now
 * is what was, with @heat_in and @heat_glow, less @heat_split and @heat_off.
 *
 * Since: 0.38
 */
struct _LrgHeatBooks
{
	gdouble solid;
	gdouble char_left;
	gdouble ash;
	gdouble water;
	gdouble melt;
	gdouble slag;
	gdouble steam;
	gdouble smoke;
	gdouble burnt;
	gdouble char_burnt;
	gdouble oxygen;
	gdouble carbon_dioxide;
	gdouble carbon_monoxide;
	gdouble vapour;
	gdouble soot;
	gdouble heat_in;
	gdouble heat_shone;
	gdouble heat_glow;
	gdouble heat_split;
	gdouble heat_off;
	gdouble heat_melt;
	gdouble heat_flame;
	gdouble heat_stored;
	gdouble oxide;
	gdouble oxide_smoke;
};

LRG_AVAILABLE_IN_ALL
GType lrg_heat_books_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HEAT_BOOKS (lrg_heat_books_get_type ())

/**
 * lrg_heat_books_copy:
 * @self: (nullable): an #LrgHeatBooks
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_heat_books_free()
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgHeatBooks * lrg_heat_books_copy (const LrgHeatBooks *self);

/**
 * lrg_heat_books_free:
 * @self: (transfer full) (nullable): an #LrgHeatBooks
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heat_books_free (LrgHeatBooks *self);

#define LRG_TYPE_HEATING (lrg_heating_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHeating, lrg_heating, LRG, HEATING, GObject)

/**
 * lrg_heating_new:
 * @ask: (scope notified) (closure substance) (destroy destroy): tells the numbers
 *   of its material; an old thing answers with lrg_ageing_ask()
 * @substance: (nullable): what @ask belongs to
 * @destroy: (nullable): frees @substance
 * @shape: a plate, a bar or a ball
 * @thickness: of the plate, or the diameter, in metres
 * @wetness: kg of water by kg of dry material in it
 * @temperature: it has now, in kelvin
 * @cells: into how many layers it is cut, 4 to 256; 0: as many as it needs
 *
 * It has the default settings, in which all that heat does is off: see
 * lrg_heating_set_settings().
 *
 * Returns: (transfer full): a new #LrgHeating in air of its own temperature
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgHeating * lrg_heating_new (LrgSubstanceAskFunc ask,
                              gpointer            substance,
                              GDestroyNotify      destroy,
                              LrgHeatShape        shape,
                              gdouble             thickness,
                              gdouble             wetness,
                              gdouble             temperature,
                              guint               cells);

/**
 * lrg_heating_set_settings:
 * @self: an #LrgHeating
 * @settings: (nullable): what heat does to it, and how fast; %NULL for the default ones,
 *   which is what a new thing has
 *
 * "heat" lets heat go through it; "melting", "charring", "burning", "glowing",
 * "heat-cracks" and "scale" are what may come of that, each by itself.  Switched off while
 * something is molten or alight, that is solid again as warm as it is, and goes out.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heating_set_settings (LrgHeating        *self,
                               LrgAgeingSettings *settings);

/**
 * lrg_heating_set_face:
 * @self: an #LrgHeating
 * @face: 0, or 1 for the back of a plate
 * @around: what is there from now on
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heating_set_face (LrgHeating        *self,
                           guint              face,
                           const LrgHeatFace *around);

/**
 * lrg_heating_get_face:
 * @self: an #LrgHeating
 * @face: 0 or 1
 * @out: (out caller-allocates): what is there
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heating_get_face (LrgHeating  *self,
                           guint        face,
                           LrgHeatFace *out);

/**
 * lrg_heating_advance:
 * @self: an #LrgHeating
 * @dt: seconds; any
 *
 * Lets heat go through it, and all that comes of it.  A thing that has the
 * temperature of its surroundings costs next to nothing.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heating_advance (LrgHeating *self,
                          gdouble     dt);

/**
 * lrg_heating_touch:
 * @self: an #LrgHeating
 * @face: its face
 * @other: another that touches it there
 * @other_face: the face of that
 * @touch: W/(m2 K) between them: 200 to 5000 for metal that lies on metal
 * @dt: seconds; call it with each step, before lrg_heating_advance() of both
 *
 * Lets heat go from one to the other: what one loses the other gets.
 *
 * Returns: J/m2 that went to @self
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_touch (LrgHeating *self,
                           guint       face,
                           LrgHeating *other,
                           guint       other_face,
                           gdouble     touch,
                           gdouble     dt);

/**
 * lrg_heating_give_heat:
 * @self: an #LrgHeating
 * @face: 0 or 1
 * @joules: for a square metre of the face; below 0 takes heat away
 *
 * Gives it heat with the next lrg_heating_advance(): a laser, a splash that boils
 * off.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heating_give_heat (LrgHeating *self,
                            guint       face,
                            gdouble     joules);

/**
 * lrg_heating_add:
 * @self: an #LrgHeating of a plate
 * @face: 0, or 1 for the back
 * @mass: kg more of the same material for a square metre
 * @temperature: of that, in kelvin; molten when it is above the melting point
 *
 * Puts more on it: drops that fall into a pool, a log on another.  It is entered into the
 * books as if it had been there.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heating_add (LrgHeating *self,
                      guint       face,
                      gdouble     mass,
                      gdouble     temperature);

/**
 * lrg_heating_wet:
 * @self: an #LrgHeating
 * @wetness: kg of water by kg of dry material, evenly in all that is not char
 *
 * Soaks it, with water of its own temperature.  It is entered into the books as if
 * it had been there.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heating_wet (LrgHeating *self,
                      gdouble     wetness);

/**
 * lrg_heating_splash:
 * @self: an #LrgHeating
 * @face: 0, or 1 for the back of a plate
 * @water: kg on a square metre of it that stay there
 * @temperature: of that, in kelvin
 *
 * Pours water on a face.  It takes heat as fast as water that boils can: up to a megawatt
 * for a square metre at some 30 degrees over its boiling point, and fifty times less on
 * what is so hot that it floats on its steam, until it is gone.  Glass cracks, steel hisses;
 * metal that burns takes the oxygen of the water and burns the brighter.  It is entered
 * into the books as if it had been there.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heating_splash (LrgHeating *self,
                         guint       face,
                         gdouble     water,
                         gdouble     temperature);

/**
 * lrg_heating_get_film:
 * @self: an #LrgHeating
 * @face: 0 or 1
 *
 * Returns: kg of water on a square metre of the face that have not boiled away
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_film (LrgHeating *self,
                              guint       face);

/**
 * lrg_heating_get_temperature:
 * @self: an #LrgHeating
 * @depth: metres below face 0, as it is now; %NAN for the mean of all
 *
 * Returns: K
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_temperature (LrgHeating *self,
                                     gdouble     depth);

/**
 * lrg_heating_get_face_temperature:
 * @self: an #LrgHeating
 * @face: 0 or 1
 *
 * Returns: K, of its skin
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_face_temperature (LrgHeating *self,
                                          guint       face);

/**
 * lrg_heating_get_thickness:
 * @self: an #LrgHeating
 *
 * Returns: metres of the plate, or of the diameter, that are there, with char and
 *   what is molten and has not run off
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_thickness (LrgHeating *self);

/**
 * lrg_heating_get_sound_thickness:
 * @self: an #LrgHeating
 *
 * Returns: metres that are neither char nor molten: what can carry
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_sound_thickness (LrgHeating *self);

/**
 * lrg_heating_get_char_depth:
 * @self: an #LrgHeating
 * @face: 0 or 1
 *
 * How deep it is charred, against where the face was in the beginning, to where it
 * is half char; 300 °C or so for wood (EN 1995-1-2).
 *
 * Returns: metres
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_char_depth (LrgHeating *self,
                                    guint       face);

/**
 * lrg_heating_get_molten_share:
 * @self: an #LrgHeating
 *
 * Returns: how much of what is there is liquid, 0 to 1
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_molten_share (LrgHeating *self);

/**
 * lrg_heating_is_burning:
 * @self: an #LrgHeating
 * @face: 0 or 1
 * @out_watts: (out) (optional): that the flames there give off for a square metre
 *
 * Returns: whether there are flames of its own on the face
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_heating_is_burning (LrgHeating *self,
                                 guint       face,
                                 gdouble    *out_watts);

/**
 * lrg_heating_get_stress:
 * @self: an #LrgHeating
 * @out_depth: (out) (optional): where, metres below face 0
 *
 * The largest pull that uneven warmth makes in it when nothing holds it: a plate
 * free to bend, a bar or a ball (Timoshenko and Goodier).
 *
 * Returns: Pa; 0 when its stiffness or expansion is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_stress (LrgHeating *self,
                                gdouble    *out_depth);

/**
 * lrg_heating_is_cracked:
 * @self: an #LrgHeating
 *
 * Returns: whether that has ever been more than it holds, for one that is brittle
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_heating_is_cracked (LrgHeating *self);

/**
 * lrg_heating_get_bow:
 * @self: an #LrgHeating, a plate
 * @moment: Nm for a metre of its width that bend it
 *
 * How much a hot plate or beam bends under a load, layer by layer with the stress
 * and strain of EN 1993-1-2 (figure 3.1), in which slow creep in a fire is
 * included.
 *
 * Returns: 1/m; %HUGE_VAL when it does not hold that
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_bow (LrgHeating *self,
                             gdouble     moment);

/**
 * lrg_heating_get_moment:
 * @self: an #LrgHeating, a plate
 *
 * Returns: Nm for a metre of its width that it bears as hot as it is
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_moment (LrgHeating *self);

/**
 * lrg_heating_ask:
 * @self: (type LrgHeating): an #LrgHeating
 * @property: a common name; also "thickness", "temperature", "red", "green" and
 *   "blue"
 * @temperature: is not looked at: it has its own
 * @wetness: kg/kg
 * @rate: 1/s
 *
 * What it has of a property as hot as it is, on the mean of what is sound of it. It
 * is an #LrgSubstanceAskFunc.
 *
 * Returns: the number, %NAN when it is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_ask (gpointer     self,
                         const gchar *property,
                         gdouble      temperature,
                         gdouble      wetness,
                         gdouble      rate);

/**
 * lrg_heating_get_tint:
 * @self: an #LrgHeating
 * @face: 0 or 1
 * @out_color: (out caller-allocates) (array fixed-size=3) (nullable): what it makes
 *   of white, 0 to 1
 *
 * The oxide that heat grows on a bare metal ("oxide-growth"), and the colour that
 * light has from its two faces: straw, purple and blue on steel.
 *
 * Returns: metres of oxide
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_get_tint (LrgHeating *self,
                              guint       face,
                              gdouble    *out_color);

/**
 * lrg_heating_take_melt:
 * @self: an #LrgHeating
 * @out_slag: (out) (optional): kg of slag that came with it
 * @out_temperature: (out) (optional): of both, in kelvin
 *
 * What has run off since this was last asked, to be poured somewhere.
 *
 * Returns: kg
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_take_melt (LrgHeating *self,
                               gdouble    *out_slag,
                               gdouble    *out_temperature);

/**
 * lrg_heating_get_books:
 * @self: an #LrgHeating
 * @out: (out caller-allocates): what there is and what went where
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_heating_get_books (LrgHeating   *self,
                            LrgHeatBooks *out);

/**
 * lrg_heating_save:
 * @self: an #LrgHeating
 *
 * Returns: (transfer full): its state as a text for lrg_heating_load()
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_heating_save (LrgHeating *self);

/**
 * lrg_heating_load:
 * @self: an #LrgHeating of the same material and shape
 * @text: what lrg_heating_save() gave
 *
 * It is as thick then, and has as many layers, as the one that was saved.
 *
 * Returns: %FALSE, and nothing is changed, when @text is no such text
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_heating_load (LrgHeating  *self,
                           const gchar *text);

G_END_DECLS
