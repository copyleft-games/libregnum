/* lrg-graphics-settings-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal parts of lrg-graphics-settings.c that the tests check without
 * a window.
 */

#pragma once

#include <glib.h>
#include "../lrg-enums.h"

G_BEGIN_DECLS

/*
 * LrgDisplayModeSteps:
 * @LRG_DISPLAY_STEP_LEAVE_FULLSCREEN: toggle exclusive fullscreen off
 * @LRG_DISPLAY_STEP_LEAVE_BORDERLESS: toggle borderless windowed off
 * @LRG_DISPLAY_STEP_ENTER_BORDERLESS: toggle borderless windowed on
 * @LRG_DISPLAY_STEP_ENTER_FULLSCREEN: toggle exclusive fullscreen on
 *
 * The window toggles that take a window to a #LrgFullscreenMode, run in
 * the order listed (leave the current mode before entering the new one).
 */
typedef enum
{
	LRG_DISPLAY_STEP_NONE             = 0,
	LRG_DISPLAY_STEP_LEAVE_FULLSCREEN = 1 << 0,
	LRG_DISPLAY_STEP_LEAVE_BORDERLESS = 1 << 1,
	LRG_DISPLAY_STEP_ENTER_BORDERLESS = 1 << 2,
	LRG_DISPLAY_STEP_ENTER_FULLSCREEN = 1 << 3
} LrgDisplayModeSteps;

/*
 * lrg_graphics_settings_display_steps:
 * @mode: the wanted #LrgFullscreenMode
 * @is_fullscreen: the window is in exclusive fullscreen now
 * @is_borderless: the window is borderless windowed now
 *
 * graylib (raylib) only toggles the two modes, so the steps depend on the
 * window's current state: none when it is already in @mode, which makes
 * applying the same settings twice a no-op.  Each mode leaves the other
 * first, so windowed leaves borderless too.
 *
 * Returns: the #LrgDisplayModeSteps to run, in flag order
 */
static inline LrgDisplayModeSteps
lrg_graphics_settings_display_steps (LrgFullscreenMode mode,
                                     gboolean          is_fullscreen,
                                     gboolean          is_borderless)
{
	guint steps = LRG_DISPLAY_STEP_NONE;

	switch (mode)
	{
	case LRG_FULLSCREEN_FULLSCREEN:
		/* borderless off first; then fullscreen on unless it is */
		if (is_borderless)
			steps |= LRG_DISPLAY_STEP_LEAVE_BORDERLESS;
		if (!is_fullscreen)
			steps |= LRG_DISPLAY_STEP_ENTER_FULLSCREEN;
		break;

	case LRG_FULLSCREEN_BORDERLESS:
		/* exclusive fullscreen off first; then borderless on unless it is */
		if (is_fullscreen)
			steps |= LRG_DISPLAY_STEP_LEAVE_FULLSCREEN;
		if (!is_borderless)
			steps |= LRG_DISPLAY_STEP_ENTER_BORDERLESS;
		break;

	case LRG_FULLSCREEN_WINDOWED:
	default:
		/* both off */
		if (is_fullscreen)
			steps |= LRG_DISPLAY_STEP_LEAVE_FULLSCREEN;
		if (is_borderless)
			steps |= LRG_DISPLAY_STEP_LEAVE_BORDERLESS;
		break;
	}

	return (LrgDisplayModeSteps) steps;
}

G_END_DECLS
