/* lrg-canvas-input.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One frame of input for an #LrgCanvas, plus the graylib poller and the
 * event latch that keeps clicks and chords shorter than a frame.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_UI

#include <string.h>

#include <raylib.h>

#include "lrg-canvas-input.h"
#include "lrg-canvas-private.h"
#include "../lrg-log.h"
#include "../core/lrg-platform.h"
#include "../core/lrg-platform-private.h"
#include "../graphics/lrg-gpu-thread-private.h"

/* Stick deflection that counts as a navigation push, and the
 * deflection it must fall back under before the next push fires */
#define NAV_STICK_PRESS   (0.6f)
#define NAV_STICK_RELEASE (0.3f)

/* Desktop raylib reports the mouse as touch 0; opt in for touch screens */
static gboolean poll_touch = FALSE;

/* ==========================================================================
 * Event latch state
 *
 * raylib samples the mouse buttons and the modifier keys once per frame
 * (in EndDrawing's event poll it only records the latest state), so a
 * press and release that both happen between two frames never show up
 * as edges, and a chord typed faster than a frame (Ctrl down, S, Ctrl
 * up) reaches the frame without its Ctrl. It keeps keys and characters in
 * two queues of 16, so nobody can tell which came first, and of several
 * wheel events it keeps the last. The latch records the events
 * themselves, as the platform delivered them, and
 * lrg_canvas_input_apply_latch() makes them the frame's.
 *
 * Everything is process-wide because raylib's input state is, and all
 * of it runs on the thread that polls events (the main thread).
 * ========================================================================== */

#define LATCH_BUTTONS      (3)     /* left, right, middle (GrlMouseButton 0..2) */
#define LATCH_KEY_LIMIT    (512)   /* raylib / GLFW key codes are below 350 */
#define LATCH_MAX_EVENTS   (256)   /* events kept between two polls; later ones are dropped */

/* What the right Alt key is on the user's layout, as far as events told */
typedef enum
{
	RIGHT_ALT_UNKNOWN,
	RIGHT_ALT_IS_ALT,      /* an Alt like the left one */
	RIGHT_ALT_IS_LEVEL3    /* AltGr: picks characters, no modifier of shortcuts */
} RightAlt;

/* Where the pointer was when a button went down or up */
typedef struct
{
	gboolean known;
	guint    button;
	gfloat   x;       /* before the pointer transform, as the device has it */
	gfloat   y;
} LatchEdge;

static gboolean            latch_enabled = TRUE;
static guint               latch_button_presses[LATCH_BUTTONS];
static LatchEdge           latch_first_press;      /* where the pointer was at the first press ... */
static LatchEdge           latch_first_release;    /* ... and at the first release since the last frame */
static LrgCanvasInputEvent latch_events[LATCH_MAX_EVENTS];   /* oldest first */
static guint               latch_n_events = 0;
static gboolean            latch_scrolled = FALSE;
static gfloat              latch_wheel_x = 0.0f;
static gfloat              latch_wheel_y = 0.0f;
static LrgInputModifiers   latch_last_mods = LRG_INPUT_MODIFIER_NONE;   /* of the last press */

/* These outlive the frame: keys stay down, and a layout is learnt once */
static gboolean            latch_left_alt_down = FALSE;
static gboolean            latch_right_alt_down = FALSE;
static RightAlt            latch_right_alt = RIGHT_ALT_UNKNOWN;

G_DEFINE_BOXED_TYPE (LrgCanvasInput, lrg_canvas_input,
                     lrg_canvas_input_copy, lrg_canvas_input_free)

LrgCanvasInput *
lrg_canvas_input_new (void)
{
    LrgCanvasInput *self;

    self = g_new (LrgCanvasInput, 1);
    lrg_canvas_input_init (self);

    return self;
}

LrgCanvasInput *
lrg_canvas_input_copy (const LrgCanvasInput *self)
{
    g_return_val_if_fail (self != NULL, NULL);

    return (LrgCanvasInput *) g_memdup2 (self, sizeof (LrgCanvasInput));
}

void
lrg_canvas_input_free (LrgCanvasInput *self)
{
    g_free (self);
}

void
lrg_canvas_input_init (LrgCanvasInput *self)
{
    g_return_if_fail (self != NULL);

    memset (self, 0, sizeof (LrgCanvasInput));
    self->modifiers = LRG_INPUT_MODIFIER_NONE;
    self->nav = LRG_NAV_DIRECTION_NONE;
}

/* ==========================================================================
 * The events of a frame in order
 *
 * @events is the truth when it holds anything; @keys, @keys_released and
 * @chars then show the first of each kind. A frame filled by hand has the
 * arrays only.
 * ========================================================================== */

#define N_EVENT_TYPES (3)

/* push_event: keeps an ordered frame ordered; does nothing to another one */
static void
push_event (LrgCanvasInput          *self,
            LrgCanvasInputEventType  type,
            GrlKey                   key,
            gunichar                 codepoint,
            gboolean                 repeat)
{
	LrgCanvasInputEvent *event;

	if (self->n_events == 0 || self->n_events >= LRG_CANVAS_INPUT_MAX_EVENTS)
		return;
	event = &self->events[self->n_events++];
	event->type = type;
	event->key = key;
	event->codepoint = codepoint;
	event->modifiers = self->modifiers;
	event->repeat = repeat;
}

/* array_length: how many entries the frame's array of a kind has */
static guint
array_length (const LrgCanvasInput    *self,
              LrgCanvasInputEventType  type)
{
	guint n = type == LRG_CANVAS_INPUT_EVENT_KEY ? self->n_keys
	          : type == LRG_CANVAS_INPUT_EVENT_KEY_RELEASE ? self->n_keys_released : self->n_chars;

	return MIN (n, (guint) LRG_CANVAS_INPUT_MAX_KEYS);
}

/* array_entry: one entry of an array as an event */
static void
array_entry (const LrgCanvasInput    *self,
             LrgCanvasInputEventType  type,
             guint                    index,
             LrgCanvasInputEvent     *event)
{
	event->type = type;
	event->key = GRL_KEY_NULL;
	event->codepoint = 0;
	event->modifiers = self->modifiers;
	event->repeat = FALSE;
	if (type == LRG_CANVAS_INPUT_EVENT_KEY)
	{
		event->key = self->keys[index];
		event->repeat = (self->keys_repeat & (1u << index)) != 0;
	}
	else if (type == LRG_CANVAS_INPUT_EVENT_KEY_RELEASE)
		event->key = self->keys_released[index];
	else
		event->codepoint = self->chars[index];
}

/* project_events: writes the arrays anew from the ordered events */
static void
project_events (LrgCanvasInput *self)
{
	guint i;

	self->n_keys = self->n_keys_released = self->n_chars = 0;
	self->keys_repeat = 0;
	for (i = 0; i < self->n_events; i++)
	{
		const LrgCanvasInputEvent *event = &self->events[i];

		switch (event->type)
		{
		case LRG_CANVAS_INPUT_EVENT_KEY:
			if (self->n_keys >= LRG_CANVAS_INPUT_MAX_KEYS)
				break;
			if (event->repeat)
				self->keys_repeat |= 1u << self->n_keys;
			self->keys[self->n_keys++] = event->key;
			break;
		case LRG_CANVAS_INPUT_EVENT_KEY_RELEASE:
			if (self->n_keys_released < LRG_CANVAS_INPUT_MAX_KEYS)
				self->keys_released[self->n_keys_released++] = event->key;
			break;
		case LRG_CANVAS_INPUT_EVENT_CHAR:
		default:
			if (self->n_chars < LRG_CANVAS_INPUT_MAX_KEYS)
				self->chars[self->n_chars++] = event->codepoint;
			break;
		}
	}
}

/*
 * fold_arrays:
 *
 * Takes over what was done to the arrays of an ordered frame since they
 * were written: programs older than the ordered events take keys they used
 * out of @keys, and scripts put some in. An event whose entry is gone goes
 * too, an entry without an event is appended. Events beyond the arrays'
 * room never had an entry and stay, unless the array was emptied.
 */
static void
fold_arrays (LrgCanvasInput *self)
{
	guint at[N_EVENT_TYPES] = { 0, 0, 0 };     /* next entry to be matched */
	guint seen[N_EVENT_TYPES] = { 0, 0, 0 };   /* events of the kind so far */
	guint kept = 0;
	guint i;
	guint t;

	for (i = 0; i < self->n_events; i++)
	{
		LrgCanvasInputEvent event = self->events[i];
		LrgCanvasInputEvent entry;
		guint               length;
		gboolean            keep = FALSE;

		t = (guint) event.type;
		if (t >= N_EVENT_TYPES)
			continue;
		length = array_length (self, event.type);
		if (at[t] < length)
		{
			array_entry (self, event.type, at[t], &entry);
			keep = entry.key == event.key && entry.codepoint == event.codepoint;
			at[t] += keep;
		}
		if (!keep)
			keep = seen[t] >= LRG_CANVAS_INPUT_MAX_KEYS && length > 0;
		seen[t]++;
		if (keep)
			self->events[kept++] = event;
	}
	self->n_events = kept;
	for (t = 0; t < N_EVENT_TYPES; t++)
	{
		guint length = array_length (self, (LrgCanvasInputEventType) t);

		for (; at[t] < length && self->n_events < LRG_CANVAS_INPUT_MAX_EVENTS; at[t]++)
			array_entry (self, (LrgCanvasInputEventType) t, at[t], &self->events[self->n_events++]);
	}
	project_events (self);
}

guint
lrg_canvas_input_get_n_events (LrgCanvasInput *self)
{
	g_return_val_if_fail (self != NULL, 0);

	if (self->n_events > 0)
	{
		fold_arrays (self);
		return self->n_events;
	}
	return array_length (self, LRG_CANVAS_INPUT_EVENT_KEY) +
	       array_length (self, LRG_CANVAS_INPUT_EVENT_KEY_RELEASE) +
	       array_length (self, LRG_CANVAS_INPUT_EVENT_CHAR);
}

/* array_at: which array, and where in it, an index of an unordered frame is */
static gboolean
array_at (const LrgCanvasInput    *self,
          guint                    index,
          LrgCanvasInputEventType *type,
          guint                   *at)
{
	guint t;

	for (t = 0; t < N_EVENT_TYPES; t++)
	{
		guint length = array_length (self, (LrgCanvasInputEventType) t);

		if (index < length)
		{
			*type = (LrgCanvasInputEventType) t;
			*at = index;
			return TRUE;
		}
		index -= length;
	}
	return FALSE;
}

gboolean
lrg_canvas_input_get_event (const LrgCanvasInput *self,
                            guint                 index,
                            LrgCanvasInputEvent  *event)
{
	LrgCanvasInputEventType type;
	guint                   at;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (event != NULL, FALSE);

	if (self->n_events > 0)
	{
		if (index >= self->n_events)
			return FALSE;
		*event = self->events[index];
		return TRUE;
	}
	if (!array_at (self, index, &type, &at))
		return FALSE;
	array_entry (self, type, at, event);
	return TRUE;
}

void
lrg_canvas_input_remove_event (LrgCanvasInput *self,
                               guint           index)
{
	LrgCanvasInputEventType type;
	guint                   at;
	guint                   below;

	g_return_if_fail (self != NULL);

	if (self->n_events > 0)
	{
		if (index >= self->n_events)
			return;
		self->n_events--;
		memmove (&self->events[index], &self->events[index + 1],
		         (self->n_events - index) * sizeof (self->events[0]));
		project_events (self);
		return;
	}
	if (!array_at (self, index, &type, &at))
		return;
	switch (type)
	{
	case LRG_CANVAS_INPUT_EVENT_KEY:
		self->n_keys--;
		memmove (&self->keys[at], &self->keys[at + 1], (self->n_keys - at) * sizeof (self->keys[0]));
		/* the repeat bits above it move down with their keys */
		below = (1u << at) - 1u;
		self->keys_repeat = (self->keys_repeat & below) | ((self->keys_repeat >> 1) & ~below);
		break;
	case LRG_CANVAS_INPUT_EVENT_KEY_RELEASE:
		self->n_keys_released--;
		memmove (&self->keys_released[at], &self->keys_released[at + 1],
		         (self->n_keys_released - at) * sizeof (self->keys_released[0]));
		break;
	case LRG_CANVAS_INPUT_EVENT_CHAR:
	default:
		self->n_chars--;
		memmove (&self->chars[at], &self->chars[at + 1], (self->n_chars - at) * sizeof (self->chars[0]));
		break;
	}
}

void
lrg_canvas_input_add_key (LrgCanvasInput *self,
                          GrlKey          key)
{
    g_return_if_fail (self != NULL);

    push_event (self, LRG_CANVAS_INPUT_EVENT_KEY, key, 0, FALSE);
    if (self->n_keys >= LRG_CANVAS_INPUT_MAX_KEYS)
        return;

    self->keys[self->n_keys++] = key;
}

void
lrg_canvas_input_add_key_repeat (LrgCanvasInput *self,
                                 GrlKey          key)
{
    g_return_if_fail (self != NULL);

    push_event (self, LRG_CANVAS_INPUT_EVENT_KEY, key, 0, TRUE);
    if (self->n_keys >= LRG_CANVAS_INPUT_MAX_KEYS)
        return;

    self->keys_repeat |= 1u << self->n_keys;
    self->keys[self->n_keys++] = key;
}

/* is_modifier_key: Shift / Ctrl / Alt / Super never auto-repeat */
static gboolean
is_modifier_key (gint key)
{
    return key == (gint) GRL_KEY_LEFT_SHIFT || key == (gint) GRL_KEY_RIGHT_SHIFT ||
           key == (gint) GRL_KEY_LEFT_CONTROL || key == (gint) GRL_KEY_RIGHT_CONTROL ||
           key == (gint) GRL_KEY_LEFT_ALT || key == (gint) GRL_KEY_RIGHT_ALT ||
           key == (gint) GRL_KEY_LEFT_SUPER || key == (gint) GRL_KEY_RIGHT_SUPER;
}

void
lrg_canvas_input_add_key_release (LrgCanvasInput *self,
                                  GrlKey          key)
{
    g_return_if_fail (self != NULL);

    push_event (self, LRG_CANVAS_INPUT_EVENT_KEY_RELEASE, key, 0, FALSE);
    if (self->n_keys_released >= LRG_CANVAS_INPUT_MAX_KEYS)
        return;

    self->keys_released[self->n_keys_released++] = key;
}

void
lrg_canvas_input_add_char (LrgCanvasInput *self,
                           gunichar        codepoint)
{
    g_return_if_fail (self != NULL);

    push_event (self, LRG_CANVAS_INPUT_EVENT_CHAR, GRL_KEY_NULL, codepoint, FALSE);
    if (self->n_chars >= LRG_CANVAS_INPUT_MAX_KEYS)
        return;

    self->chars[self->n_chars++] = codepoint;
}

void
lrg_canvas_input_add_touch (LrgCanvasInput *self,
                            gint            id,
                            gfloat          x,
                            gfloat          y)
{
	g_return_if_fail (self != NULL);

	if (self->n_touches >= LRG_CANVAS_INPUT_MAX_TOUCHES)
		return;

	self->touches[self->n_touches].id = id;
	self->touches[self->n_touches].x = x;
	self->touches[self->n_touches].y = y;
	self->n_touches++;
}

void
lrg_canvas_input_set_poll_touch (gboolean enabled)
{
	poll_touch = !!enabled;
}

gboolean
lrg_canvas_input_get_poll_touch (void)
{
	return poll_touch;
}

void
lrg_canvas_input_add_text (LrgCanvasInput *self,
                           const gchar    *utf8)
{
    const gchar *p;

    g_return_if_fail (self != NULL);
    g_return_if_fail (utf8 != NULL);
    g_return_if_fail (g_utf8_validate (utf8, -1, NULL));

    for (p = utf8; *p != '\0'; p = g_utf8_next_char (p))
        lrg_canvas_input_add_char (self, g_utf8_get_char (p));
}

/* ==========================================================================
 * Event latch
 * ========================================================================== */

void
lrg_canvas_input_latch_button (GrlMouseButton button,
                               gboolean       pressed)
{
	/* Releases need no bookkeeping: whether the button is still down is
	 * read from the frame's buttons_down when the latch is applied */
	if ((gint) button < 0 || (gint) button >= LATCH_BUTTONS || !pressed)
		return;
	latch_button_presses[button]++;
}

void
lrg_canvas_input_latch_button_at (GrlMouseButton button,
                                  gboolean       pressed,
                                  gfloat         x,
                                  gfloat         y)
{
	LatchEdge *edge = pressed ? &latch_first_press : &latch_first_release;

	if ((gint) button < 0 || (gint) button >= LATCH_BUTTONS)
		return;
	lrg_canvas_input_latch_button (button, pressed);
	if (edge->known)
		return;
	edge->known = TRUE;
	edge->button = (guint) button;
	edge->x = x;
	edge->y = y;
}

/* latch_push: one more event in the order the platform delivered them */
static void
latch_push (LrgCanvasInputEventType type,
            GrlKey                  key,
            gunichar                codepoint,
            LrgInputModifiers       modifiers,
            gboolean                repeat)
{
	LrgCanvasInputEvent *event;

	if (latch_n_events >= LATCH_MAX_EVENTS)
		return;
	event = &latch_events[latch_n_events++];
	event->type = type;
	event->key = key;
	event->codepoint = codepoint;
	event->modifiers = modifiers;
	event->repeat = repeat;
}

/*
 * learn_right_alt:
 *
 * A key code cannot tell an Alt on the right from an AltGr: both are
 * GRL_KEY_RIGHT_ALT. The modifiers of a press while it is held can, for
 * AltGr is not among them.
 */
static void
learn_right_alt (LrgInputModifiers modifiers)
{
	if (latch_right_alt_down && !latch_left_alt_down)
		latch_right_alt = (modifiers & LRG_INPUT_MODIFIER_ALT) ? RIGHT_ALT_IS_ALT : RIGHT_ALT_IS_LEVEL3;
}

gboolean
_lrg_canvas_input_alt_held (gboolean left,
                            gboolean right)
{
	return left || (right && latch_right_alt != RIGHT_ALT_IS_LEVEL3);
}

/* latch_press: a press or a repeat */
static void
latch_press (GrlKey            key,
             LrgInputModifiers modifiers,
             gboolean          repeat)
{
	if ((gint) key <= 0 || (gint) key >= LATCH_KEY_LIMIT)
		return;
	if (key == GRL_KEY_LEFT_ALT)
		latch_left_alt_down = TRUE;
	else if (key == GRL_KEY_RIGHT_ALT)
		latch_right_alt_down = TRUE;
	else
		learn_right_alt (modifiers);
	latch_last_mods = modifiers;
	latch_push (LRG_CANVAS_INPUT_EVENT_KEY, key, 0, modifiers, repeat);
}

void
lrg_canvas_input_latch_key (GrlKey            key,
                            gboolean          pressed,
                            LrgInputModifiers modifiers)
{
	if (pressed)
	{
		latch_press (key, modifiers, FALSE);
		return;
	}
	if ((gint) key <= 0 || (gint) key >= LATCH_KEY_LIMIT)
		return;
	if (key == GRL_KEY_LEFT_ALT)
		latch_left_alt_down = FALSE;
	else if (key == GRL_KEY_RIGHT_ALT)
		latch_right_alt_down = FALSE;
	latch_push (LRG_CANVAS_INPUT_EVENT_KEY_RELEASE, key, 0, modifiers, FALSE);
}

void
lrg_canvas_input_latch_key_repeat (GrlKey            key,
                                   LrgInputModifiers modifiers)
{
	/* a held Shift must not flood the frame */
	if (!is_modifier_key ((gint) key))
		latch_press (key, modifiers, TRUE);
}

void
lrg_canvas_input_latch_char (gunichar codepoint)
{
	/* The platform delivers no character for a shortcut, so one that came
	 * is text whatever is held: Ctrl and Alt made it, or are not involved */
	if (codepoint != 0)
		latch_push (LRG_CANVAS_INPUT_EVENT_CHAR, GRL_KEY_NULL, codepoint,
		            (LrgInputModifiers) (latch_last_mods & ~(LRG_INPUT_MODIFIER_CTRL | LRG_INPUT_MODIFIER_ALT)), FALSE);
}

void
lrg_canvas_input_latch_scroll (gfloat x,
                               gfloat y)
{
	latch_scrolled = TRUE;
	latch_wheel_x += x;
	latch_wheel_y += y;
}

void
lrg_canvas_input_clear_latch (void)
{
	memset (latch_button_presses, 0, sizeof latch_button_presses);
	latch_first_press.known = latch_first_release.known = FALSE;
	latch_n_events = 0;
	latch_scrolled = FALSE;
	latch_wheel_x = latch_wheel_y = 0.0f;
}

/* same_event: whether two are the same key or character */
static gboolean
same_event (const LrgCanvasInputEvent *a,
            const LrgCanvasInputEvent *b)
{
	return a->type == b->type && a->key == b->key && a->codepoint == b->codepoint && a->repeat == b->repeat;
}

/*
 * apply_events:
 * @whole: the latch saw everything the window did, so what only it has is
 *   real; else it was fed by hand for some of it
 *
 * Makes the latched events the frame's, in their order. What the arrays
 * hold and the latch did not see follows them.
 */
static void
apply_events (LrgCanvasInput *self,
              gboolean        whole)
{
	LrgCanvasInputEvent extra[LRG_CANVAS_INPUT_MAX_KEYS * N_EVENT_TYPES];
	LrgInputModifiers   chord = LRG_INPUT_MODIFIER_NONE;
	guint               n_extra = 0;
	guint               take;
	guint               i;
	guint               j;
	guint               t;

	if (latch_n_events == 0)
		return;

	for (t = 0; t < N_EVENT_TYPES; t++)
	{
		guint length = array_length (self, (LrgCanvasInputEventType) t);

		for (i = 0; i < length; i++)
		{
			LrgCanvasInputEvent entry;
			LrgCanvasInputEvent other;
			guint               have = 0;

			/* the nth of its kind is new when the latch has fewer */
			array_entry (self, (LrgCanvasInputEventType) t, i, &entry);
			for (j = 0; j <= i; j++)
			{
				array_entry (self, (LrgCanvasInputEventType) t, j, &other);
				have += same_event (&entry, &other);
			}
			for (j = 0; j < latch_n_events && have > 0; j++)
				have -= same_event (&entry, &latch_events[j]);
			if (have > 0)
				extra[n_extra++] = entry;
		}
	}

	/* A flood is spread over frames, never between a key and its character */
	take = latch_n_events;
	if (take > LRG_CANVAS_INPUT_MAX_EVENTS)
	{
		take = LRG_CANVAS_INPUT_MAX_EVENTS;
		while (take > 0 && latch_events[take].type != LRG_CANVAS_INPUT_EVENT_KEY)
			take--;
		if (take == 0)
			take = LRG_CANVAS_INPUT_MAX_EVENTS;
	}

	self->n_events = 0;
	for (i = 0; i < take; i++)
	{
		const LrgCanvasInputEvent *event = &latch_events[i];

		if (event->type == LRG_CANVAS_INPUT_EVENT_KEY)
			chord = (LrgInputModifiers) (chord | event->modifiers);
		else if (event->type == LRG_CANVAS_INPUT_EVENT_KEY_RELEASE && !whole)
		{
			gboolean known = FALSE;

			/* The release of a key that went down in an earlier frame is
			 * for the device to report */
			for (j = 0; j < i && !known; j++)
				known = latch_events[j].type == LRG_CANVAS_INPUT_EVENT_KEY && latch_events[j].key == event->key;
			for (j = 0; j < array_length (self, event->type) && !known; j++)
				known = self->keys_released[j] == event->key;
			if (!known)
				continue;
		}
		self->events[self->n_events++] = *event;
	}
	latch_n_events -= take;
	memmove (&latch_events[0], &latch_events[take], latch_n_events * sizeof (latch_events[0]));
	for (i = 0; i < n_extra && self->n_events < LRG_CANVAS_INPUT_MAX_EVENTS; i++)
		self->events[self->n_events++] = extra[i];
	project_events (self);

	/* Modifiers held when this frame's keys were pressed (a chord whose
	 * modifier was already released by the time the frame was sampled) */
	self->modifiers = (LrgInputModifiers) (self->modifiers | chord);
}

/*
 * apply_edge:
 *
 * A frame has one pointer position, and the canvas moves the pointer there
 * before it hands out presses and releases. So a frame with an edge says
 * where the pointer was at the edge: with the last position instead, a slow
 * frame drags a scrollbar along with motion from after its release, and
 * presses what the pointer reached by the end of the frame. Motion after the
 * edge is not lost: the next frame has the last position.
 *
 * With both a press and a release the press counts, so that a click shorter
 * than a frame is one where the button went down.
 */
static void
apply_edge (LrgCanvasInput *self)
{
	const LatchEdge *edge = NULL;

	if (latch_first_press.known && (self->buttons_pressed & LRG_CANVAS_BUTTON_MASK (latch_first_press.button)))
		edge = &latch_first_press;
	else if (latch_first_release.known && self->buttons_pressed == 0 &&
	         (self->buttons_released & LRG_CANVAS_BUTTON_MASK (latch_first_release.button)))
		edge = &latch_first_release;
	if (edge != NULL)
	{
		self->pointer_x = edge->x;
		self->pointer_y = edge->y;
		_lrg_canvas_apply_pointer_transform (&self->pointer_x, &self->pointer_y);
	}
	latch_first_press.known = latch_first_release.known = FALSE;
}

static void
apply_latch (LrgCanvasInput *self,
             gboolean        whole)
{
	static const GrlMouseButton buttons[LATCH_BUTTONS] = {
		GRL_MOUSE_BUTTON_LEFT, GRL_MOUSE_BUTTON_RIGHT, GRL_MOUSE_BUTTON_MIDDLE
	};
	guint i;

	/* Buttons: a latched press the frame did not see becomes a press
	 * edge, and a release edge too when the button is already up */
	for (i = 0; i < LATCH_BUTTONS; i++)
	{
		guint bit = LRG_CANVAS_BUTTON_MASK (buttons[i]);

		if (latch_button_presses[i] == 0 || (self->buttons_pressed & bit))
			continue;
		self->buttons_pressed |= bit;
		if (!(self->buttons_down & bit))
			self->buttons_released |= bit;
	}
	memset (latch_button_presses, 0, sizeof latch_button_presses);
	apply_edge (self);

	/* Wheel: the device's value is only the last of the events summed here */
	if (latch_scrolled)
	{
		self->wheel_x = latch_wheel_x;
		self->wheel_y = latch_wheel_y;
	}
	latch_scrolled = FALSE;
	latch_wheel_x = latch_wheel_y = 0.0f;

	apply_events (self, whole);
}

void
lrg_canvas_input_apply_latch (LrgCanvasInput *self)
{
	g_return_if_fail (self != NULL);

	apply_latch (self, FALSE);
}

/* --------------------------------------------------------------------------
 * GLFW feed (desktop raylib)
 *
 * GLFW is linked into libregnum through raylib's desktop platform; only
 * the entry points used here are declared. The callbacks are
 * chained in front of raylib's, which keep running unchanged. GLFW
 * numbers the mouse buttons left / right / middle 0 / 1 / 2 like
 * GrlMouseButton, and raylib's key codes are GLFW's.
 *
 * Android has no GLFW: raylib reads the NativeActivity's input queue
 * itself, once per frame, so there is nothing to chain in front of.
 * The latch is then never attached and lrg_canvas_input_poll() works
 * from raylib's per-frame state alone (what the latch adds is a press
 * and release inside one frame, which a touch screen does not produce
 * faster than a frame anyway).  docs/platforms/android.org, "Input".
 * -------------------------------------------------------------------------- */

#ifndef LRG_PLATFORM_ANDROID
typedef struct GLFWwindow GLFWwindow;
typedef void (*GLFWmousebuttonfun) (GLFWwindow *window, int button, int action, int mods);
typedef void (*GLFWkeyfun) (GLFWwindow *window, int key, int scancode, int action, int mods);
typedef void (*GLFWcharfun) (GLFWwindow *window, unsigned int codepoint);
typedef void (*GLFWscrollfun) (GLFWwindow *window, double x, double y);

GLFWwindow *       glfwGetCurrentContext      (void);
GLFWmousebuttonfun glfwSetMouseButtonCallback (GLFWwindow *window, GLFWmousebuttonfun callback);
GLFWkeyfun         glfwSetKeyCallback         (GLFWwindow *window, GLFWkeyfun callback);
GLFWcharfun        glfwSetCharCallback        (GLFWwindow *window, GLFWcharfun callback);
GLFWscrollfun      glfwSetScrollCallback      (GLFWwindow *window, GLFWscrollfun callback);

#define LATCH_GLFW_RELEASE   (0)
#define LATCH_GLFW_PRESS     (1)
#define LATCH_GLFW_REPEAT    (2)
#define LATCH_GLFW_MOD_SHIFT (0x0001)
#define LATCH_GLFW_MOD_CTRL  (0x0002)
#define LATCH_GLFW_MOD_ALT   (0x0004)
#define LATCH_GLFW_MOD_SUPER (0x0008)

static GLFWwindow         *latch_window = NULL;
static gconstpointer       latch_mark = NULL;     /* _lrg_gpu_window_context() of it */
static GLFWmousebuttonfun  latch_button_chain = NULL;
static GLFWkeyfun          latch_key_chain = NULL;
static GLFWcharfun         latch_char_chain = NULL;
static GLFWscrollfun       latch_scroll_chain = NULL;

/* from_glfw_mods: GLFW's modifier bits as ours */
static LrgInputModifiers
from_glfw_mods (int mods)
{
	LrgInputModifiers m = LRG_INPUT_MODIFIER_NONE;

	if (mods & LATCH_GLFW_MOD_SHIFT)
		m |= LRG_INPUT_MODIFIER_SHIFT;
	if (mods & LATCH_GLFW_MOD_CTRL)
		m |= LRG_INPUT_MODIFIER_CTRL;
	if (mods & LATCH_GLFW_MOD_ALT)
		m |= LRG_INPUT_MODIFIER_ALT;
	if (mods & LATCH_GLFW_MOD_SUPER)
		m |= LRG_INPUT_MODIFIER_SUPER;
#ifdef G_OS_WIN32
	/* Windows says Ctrl+Alt for AltGr, without a Ctrl key being pressed */
	if (latch_right_alt_down && !latch_left_alt_down && (m & LRG_INPUT_MODIFIER_CTRL) &&
	    !IsKeyDown (KEY_LEFT_CONTROL) && !IsKeyDown (KEY_RIGHT_CONTROL))
		m &= ~(LRG_INPUT_MODIFIER_CTRL | LRG_INPUT_MODIFIER_ALT);
#endif
	return m;
}

static void
latch_glfw_button (GLFWwindow *window,
                   int         button,
                   int         action,
                   int         mods)
{
	/* raylib's position is that of the last motion delivered before this
	 * event, in the scale the poll reads. glfwGetCursorPos() would ask an X
	 * server where the pointer is now, which is what it must not be. */
	if (action == LATCH_GLFW_PRESS || action == LATCH_GLFW_RELEASE)
		lrg_canvas_input_latch_button_at ((GrlMouseButton) button, action == LATCH_GLFW_PRESS,
		                                  (gfloat) grl_input_get_mouse_x (), (gfloat) grl_input_get_mouse_y ());
	if (action == LATCH_GLFW_PRESS)
		learn_right_alt (from_glfw_mods (mods));
	if (latch_button_chain != NULL)
		latch_button_chain (window, button, action, mods);
}

static void
latch_glfw_key (GLFWwindow *window,
                int         key,
                int         scancode,
                int         action,
                int         mods)
{
	LrgInputModifiers m = from_glfw_mods (mods);

	_lrg_platform_note_keyboard ();
	if (action == LATCH_GLFW_REPEAT)
		lrg_canvas_input_latch_key_repeat ((GrlKey) key, m);
	else if (action == LATCH_GLFW_PRESS || action == LATCH_GLFW_RELEASE)
		lrg_canvas_input_latch_key ((GrlKey) key, action == LATCH_GLFW_PRESS, m);
	if (latch_key_chain != NULL)
		latch_key_chain (window, key, scancode, action, mods);
}

static void
latch_glfw_char (GLFWwindow   *window,
                 unsigned int  codepoint)
{
	lrg_canvas_input_latch_char ((gunichar) codepoint);
	if (latch_char_chain != NULL)
		latch_char_chain (window, codepoint);
}

static void
latch_glfw_scroll (GLFWwindow *window,
                   double      x,
                   double      y)
{
	lrg_canvas_input_latch_scroll ((gfloat) x, (gfloat) y);
	if (latch_scroll_chain != NULL)
		latch_scroll_chain (window, x, y);
}

/*
 * latch_attach:
 *
 * Chains the callbacks in front of raylib's on the current window, once
 * per window. Events delivered before the first poll on a window are
 * raylib's alone, which is what raylib alone would have reported.
 */
static void
latch_attach (void)
{
	GLFWwindow *window;

	if (!latch_enabled || !IsWindowReady ())
		return;
	window = glfwGetCurrentContext ();
	/* by its mark: the next window often has the address of the last one */
	if (window == NULL || (latch_window != NULL && latch_mark == _lrg_gpu_window_context ()))
		return;
	latch_window = window;
	latch_mark = _lrg_gpu_window_context ();
	latch_button_chain = glfwSetMouseButtonCallback (window, latch_glfw_button);
	latch_key_chain = glfwSetKeyCallback (window, latch_glfw_key);
	latch_char_chain = glfwSetCharCallback (window, latch_glfw_char);
	latch_scroll_chain = glfwSetScrollCallback (window, latch_glfw_scroll);
	lrg_canvas_input_clear_latch ();
	latch_left_alt_down = IsKeyDown (KEY_LEFT_ALT);
	latch_right_alt_down = IsKeyDown (KEY_RIGHT_ALT);
	latch_right_alt = RIGHT_ALT_UNKNOWN;
}

void
lrg_canvas_input_detach_latch (void)
{
	if (latch_window != NULL && IsWindowReady () && _lrg_gpu_window_context () == latch_mark)
	{
		glfwSetMouseButtonCallback (latch_window, latch_button_chain);
		glfwSetKeyCallback (latch_window, latch_key_chain);
		glfwSetCharCallback (latch_window, latch_char_chain);
		glfwSetScrollCallback (latch_window, latch_scroll_chain);
	}
	latch_window = NULL;
	latch_mark = NULL;
	latch_button_chain = NULL;
	latch_key_chain = NULL;
	latch_char_chain = NULL;
	latch_scroll_chain = NULL;
	latch_left_alt_down = latch_right_alt_down = FALSE;
	latch_right_alt = RIGHT_ALT_UNKNOWN;
	lrg_canvas_input_clear_latch ();
}
#else /* LRG_PLATFORM_ANDROID */
/* never attached, so the poll never applies a latch */
static gpointer latch_window = NULL;

/* no GLFW to chain into: nothing to attach */
static void
latch_attach (void)
{
}

void
lrg_canvas_input_detach_latch (void)
{
	lrg_canvas_input_clear_latch ();
}
#endif /* LRG_PLATFORM_ANDROID */

void
lrg_canvas_input_set_latch_enabled (gboolean enabled)
{
	enabled = !!enabled;
	if (enabled == latch_enabled)
		return;
	latch_enabled = enabled;
	if (!enabled)
		lrg_canvas_input_detach_latch ();
}

gboolean
lrg_canvas_input_get_latch_enabled (void)
{
	return latch_enabled;
}

/*
 * poll_nav_stick:
 *
 * Turns the first gamepad's left stick into one-shot navigation
 * pushes with hysteresis, so holding the stick moves focus once rather
 * than every frame. The latch is process-wide because raylib's
 * gamepad state is too.
 */
static LrgNavDirection
poll_nav_stick (void)
{
    static gboolean latched = FALSE;
    gfloat          ax;
    gfloat          ay;
    gfloat          mag;

    if (!grl_input_is_gamepad_available (0))
    {
        latched = FALSE;
        return LRG_NAV_DIRECTION_NONE;
    }

    ax = grl_input_get_gamepad_axis_movement (0, GRL_GAMEPAD_AXIS_LEFT_X);
    ay = grl_input_get_gamepad_axis_movement (0, GRL_GAMEPAD_AXIS_LEFT_Y);
    mag = MAX (ABS (ax), ABS (ay));

    if (latched)
    {
        if (mag < NAV_STICK_RELEASE)
            latched = FALSE;
        return LRG_NAV_DIRECTION_NONE;
    }

    if (mag < NAV_STICK_PRESS)
        return LRG_NAV_DIRECTION_NONE;

    latched = TRUE;
    if (ABS (ax) > ABS (ay))
        return ax > 0.0f ? LRG_NAV_DIRECTION_RIGHT : LRG_NAV_DIRECTION_LEFT;
    return ay > 0.0f ? LRG_NAV_DIRECTION_DOWN : LRG_NAV_DIRECTION_UP;
}

void
lrg_canvas_input_poll (LrgCanvasInput *self,
                       gfloat          delta_time)
{
    static const GrlMouseButton buttons[] = {
        GRL_MOUSE_BUTTON_LEFT,
        GRL_MOUSE_BUTTON_RIGHT,
        GRL_MOUSE_BUTTON_MIDDLE
    };
    guint  i;
    GrlKey key;
    gint   ch;
    gint   k;

    g_return_if_fail (self != NULL);

    /* Chain the event latch in front of raylib on a new window */
    latch_attach ();

    lrg_canvas_input_init (self);
    self->delta_time = delta_time;

    /* Pointer, mapped into canvas space */
    self->pointer_x = (gfloat) grl_input_get_mouse_x ();
    self->pointer_y = (gfloat) grl_input_get_mouse_y ();
    _lrg_canvas_apply_pointer_transform (&self->pointer_x, &self->pointer_y);

    /* Buttons */
    for (i = 0; i < G_N_ELEMENTS (buttons); i++)
    {
        guint bit = LRG_CANVAS_BUTTON_MASK (buttons[i]);

        if (grl_input_is_mouse_button_down (buttons[i]))
            self->buttons_down |= bit;
        if (grl_input_is_mouse_button_pressed (buttons[i]))
            self->buttons_pressed |= bit;
        if (grl_input_is_mouse_button_released (buttons[i]))
            self->buttons_released |= bit;
    }

    /* Wheel */
    {
        g_autoptr(GrlVector2) wheel = grl_input_get_mouse_wheel_move_v ();

        self->wheel_x = wheel->x;
        self->wheel_y = wheel->y;
    }

    /* Modifiers */
    if (grl_input_is_key_down (GRL_KEY_LEFT_SHIFT) ||
        grl_input_is_key_down (GRL_KEY_RIGHT_SHIFT))
        self->modifiers |= LRG_INPUT_MODIFIER_SHIFT;
    if (grl_input_is_key_down (GRL_KEY_LEFT_CONTROL) ||
        grl_input_is_key_down (GRL_KEY_RIGHT_CONTROL))
        self->modifiers |= LRG_INPUT_MODIFIER_CTRL;
    if (_lrg_canvas_input_alt_held (grl_input_is_key_down (GRL_KEY_LEFT_ALT),
                                    grl_input_is_key_down (GRL_KEY_RIGHT_ALT)))
        self->modifiers |= LRG_INPUT_MODIFIER_ALT;
    if (grl_input_is_key_down (GRL_KEY_LEFT_SUPER) ||
        grl_input_is_key_down (GRL_KEY_RIGHT_SUPER))
        self->modifiers |= LRG_INPUT_MODIFIER_SUPER;

    /* Key presses, in order. Tab is queued too: the canvas decides
     * whether the focused widget takes it or focus moves. */
    for (key = grl_input_get_key_pressed ();
         key != GRL_KEY_NULL;
         key = grl_input_get_key_pressed ())
    {
        lrg_canvas_input_add_key (self, key);
    }

    /*
     * Auto-repeat and releases: graylib has no queue for either, so
     * scan the key range (cheap: a few hundred table lookups). Repeats
     * follow the operating system's delay and rate (GLFW_REPEAT);
     * modifiers are skipped so holding Shift does not flood the frame.
     */
    for (k = (gint) GRL_KEY_SPACE; k <= (gint) GRL_KEY_KB_MENU; k++)
    {
        if (!is_modifier_key (k) && grl_input_is_key_pressed_repeat ((GrlKey) k))
            lrg_canvas_input_add_key_repeat (self, (GrlKey) k);
        if (grl_input_is_key_released ((GrlKey) k))
            lrg_canvas_input_add_key_release (self, (GrlKey) k);
    }

    /* Composed characters (layout, Shift and dead keys applied); through
     * the platform so Android's keyboards reach text fields too */
    for (ch = (gint) lrg_platform_get_char_pressed ();
         ch > 0;
         ch = (gint) lrg_platform_get_char_pressed ())
    {
        lrg_canvas_input_add_char (self, (gunichar) ch);
    }

    /* Gamepad: D-pad and stick navigate, A activates, B cancels */
    if (grl_input_is_gamepad_available (0))
    {
        if (grl_input_is_gamepad_button_pressed (0, GRL_GAMEPAD_BUTTON_LEFT_FACE_UP))
            self->nav = LRG_NAV_DIRECTION_UP;
        else if (grl_input_is_gamepad_button_pressed (0, GRL_GAMEPAD_BUTTON_LEFT_FACE_DOWN))
            self->nav = LRG_NAV_DIRECTION_DOWN;
        else if (grl_input_is_gamepad_button_pressed (0, GRL_GAMEPAD_BUTTON_LEFT_FACE_LEFT))
            self->nav = LRG_NAV_DIRECTION_LEFT;
        else if (grl_input_is_gamepad_button_pressed (0, GRL_GAMEPAD_BUTTON_LEFT_FACE_RIGHT))
            self->nav = LRG_NAV_DIRECTION_RIGHT;

        if (grl_input_is_gamepad_button_pressed (0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN))
            self->activate = TRUE;
        if (grl_input_is_gamepad_button_pressed (0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_RIGHT))
            self->cancel = TRUE;
    }

    if (self->nav == LRG_NAV_DIRECTION_NONE)
        self->nav = poll_nav_stick ();

    /* What raylib's per-frame state cannot say: the order of the events,
     * edges and chords shorter than a frame, the whole of the wheel */
    if (latch_enabled && latch_window != NULL)
        apply_latch (self, TRUE);
}
