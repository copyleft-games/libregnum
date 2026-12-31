/* lrg-cartridge-mesh.c - what a cartridge looks like
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>

#include "../modelling/lrg-mesh-profile.h"
#include "lrg-cartridge.h"

GType
lrg_cartridge_piece_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CARTRIDGE_PIECE_CASE, "LRG_CARTRIDGE_PIECE_CASE", "case" },
			{ LRG_CARTRIDGE_PIECE_HULL, "LRG_CARTRIDGE_PIECE_HULL", "hull" },
			{ LRG_CARTRIDGE_PIECE_OPEN, "LRG_CARTRIDGE_PIECE_OPEN", "open" },
			{ LRG_CARTRIDGE_PIECE_BULLET, "LRG_CARTRIDGE_PIECE_BULLET", "bullet" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgCartridgePiece", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* a point of the outline by radius and height, in metres */
static void
add (LrgMeshProfile *profile,
     gdouble         radius,
     gdouble         height,
     gboolean        smooth)
{
	lrg_mesh_profile_add_point (profile, (gfloat) MAX (radius, 0.0), (gfloat) height, smooth);
}

/* Outside from the head up, over the mouth, and down inside: what is empty is seen to be. */
static void
draw_case (LrgMeshProfile         *profile,
           const LrgCartridgeSpec *spec)
{
	const gdouble body = 0.5 * spec->case_width;
	const gdouble mouth = 0.5 * spec->bore + 0.25e-3;
	const gdouble rim = spec->rim == LRG_CARTRIDGE_RIM_WIDE ? 1.14 * body : body;
	const gdouble thick = 0.045 * spec->case_width + 0.1e-3;
	const gdouble high = spec->case_length;
	const gdouble lip = 0.12 * spec->case_width;
	/* a neck, when the body is much wider than the bullet */
	const gboolean neck = body > 1.12 * mouth;
	const gdouble shoulder = high - 1.35 * spec->bore;

	add (profile, 0.0, 0.0, FALSE);
	add (profile, 0.23 * spec->case_width, 0.0, FALSE);
	/* the primer, a little below the face */
	add (profile, 0.23 * spec->case_width, 0.15e-3, FALSE);
	add (profile, 0.25 * spec->case_width, 0.0, FALSE);
	add (profile, rim - 0.2e-3, 0.0, FALSE);
	add (profile, rim, 0.25e-3, FALSE);
	add (profile, rim, lip, FALSE);
	if (spec->rim == LRG_CARTRIDGE_RIM_NONE)
	{
		/* the groove that the extractor holds */
		add (profile, 0.84 * body, 1.3 * lip, FALSE);
		add (profile, 0.84 * body, 1.9 * lip, FALSE);
		add (profile, body, 2.6 * lip, FALSE);
	}
	else
		add (profile, body, lip + 0.05e-3, FALSE);
	if (neck)
	{
		add (profile, 0.96 * body, shoulder - 0.35 * spec->case_width, FALSE);
		add (profile, mouth, shoulder, FALSE);
	}
	add (profile, neck ? mouth : MIN (mouth, body), high, FALSE);
	add (profile, (neck ? mouth : MIN (mouth, body)) - thick, high, FALSE);
	if (neck)
	{
		add (profile, mouth - thick, shoulder, FALSE);
		add (profile, 0.96 * body - thick, shoulder - 0.35 * spec->case_width, FALSE);
	}
	add (profile, body - 1.5 * thick, 3.2 * lip, FALSE);
	add (profile, 0.0, 3.0 * lip, FALSE);
}

static void
draw_shell_head (LrgMeshProfile         *profile,
                 const LrgCartridgeSpec *spec)
{
	const gdouble body = 0.5 * spec->case_width;

	add (profile, 0.0, 0.0, FALSE);
	add (profile, 0.14 * spec->case_width, 0.0, FALSE);
	add (profile, 0.14 * spec->case_width, 0.2e-3, FALSE);
	add (profile, 0.16 * spec->case_width, 0.0, FALSE);
	add (profile, 1.1 * body, 0.0, FALSE);
	add (profile, 1.1 * body, 1.6e-3, FALSE);
	add (profile, 1.005 * body, 1.8e-3, FALSE);
	add (profile, 1.005 * body, 0.2 * spec->case_length, FALSE);
	add (profile, 0.94 * body, 0.2 * spec->case_length, FALSE);
}

static void
draw_hull (LrgMeshProfile         *profile,
           const LrgCartridgeSpec *spec,
           gboolean                open)
{
	const gdouble body = 0.49 * spec->case_width;
	const gdouble low = 0.19 * spec->case_length;
	/* the folded front is a fifth shorter */
	const gdouble high = (open ? 1.0 : 0.82) * spec->case_length;

	add (profile, body, low, FALSE);
	if (open)
	{
		add (profile, body, 0.85 * high, FALSE);
		add (profile, 1.04 * body, high, FALSE);
		add (profile, 1.04 * body - 0.7e-3, high, FALSE);
		add (profile, body - 0.7e-3, 0.85 * high, FALSE);
		add (profile, body - 0.7e-3, low + 4e-3, FALSE);
		add (profile, 0.0, low + 4e-3, FALSE);
		return;
	}
	add (profile, body, high - 1.5e-3, FALSE);
	add (profile, body - 1.5e-3, high, FALSE);
	add (profile, 0.35 * body, high - 1.5e-3, FALSE);
	add (profile, 0.0, high - 2.2e-3, FALSE);
}

static void
draw_bullet (LrgMeshProfile         *profile,
             const LrgCartridgeSpec *spec,
             const LrgProjectilePart *hollow)
{
	const gdouble wide = 0.5 * spec->bore;
	const gdouble base = spec->case_length - 0.3e-3;
	/* as long as lead of its weight is, with a nose: slender ones are drawn out */
	const gdouble all = 1.35 * spec->bullet_mass / (10500.0 * G_PI * wide * wide);
	const gdouble out = MAX (all - spec->seated, 0.6 * spec->bore);
	const gboolean slender = out > 1.6 * spec->bore;
	guint          i;

	add (profile, wide, base, FALSE);
	for (i = 1; i <= 8u; i++)
	{
		/* a nose with a hole ends in a rim around that */
		const gdouble mouth = hollow != NULL ? 0.5 * hollow->width : 0.0;
		const gdouble by = i / 8.0;
		const gdouble radius = slender ? wide * (1.0 - 0.9 * by * by) : wide * sqrt (1.0 - 0.96 * by * by * by);

		if (radius <= mouth + 0.3e-3)
			break;
		add (profile, radius, base + out * (slender ? 0.25 + 0.75 * by : 0.2 + 0.8 * by), FALSE);
	}
	if (hollow != NULL)
	{
		const gdouble mouth = 0.5 * hollow->width;
		const gdouble deep = MIN (hollow->length, 0.8 * out);

		add (profile, mouth + 0.3e-3, base + out, FALSE);
		add (profile, mouth, base + out, FALSE);
		add (profile, 0.7 * mouth, base + out - 0.8 * deep, FALSE);
		add (profile, 0.0, base + out - deep, FALSE);
		return;
	}
	add (profile, 0.0, base + out, FALSE);
}

LrgMeshData *
lrg_cartridge_make_mesh (LrgCartridge      *self,
                         LrgCartridgePiece  piece)
{
	g_autoptr(LrgMeshProfile) profile = NULL;
	g_autoptr(GError)         error = NULL;
	LrgCartridgeSpec          spec;
	LrgMeshData              *mesh;
	/* what goes up goes forward */
	static const gfloat       forward[16] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
	gboolean                  shell;

	g_return_val_if_fail (LRG_IS_CARTRIDGE (self), NULL);

	lrg_cartridge_get_spec (self, &spec);
	shell = spec.n_pellets > 1u;
	if (shell ? piece == LRG_CARTRIDGE_PIECE_BULLET : piece == LRG_CARTRIDGE_PIECE_HULL || piece == LRG_CARTRIDGE_PIECE_OPEN)
		return NULL;
	profile = lrg_mesh_profile_new (FALSE);
	if (piece == LRG_CARTRIDGE_PIECE_BULLET)
	{
		LrgProjectile    *projectile = lrg_cartridge_get_projectile (self);
		LrgProjectilePart part;
		gboolean          found = FALSE;
		guint             i;

		for (i = 0; !found && projectile != NULL && lrg_projectile_get_part (projectile, i, &part); i++)
			found = part.piece == LRG_PROJECTILE_PIECE_HOLLOW;
		draw_bullet (profile, &spec, found ? &part : NULL);
	}
	else if (piece != LRG_CARTRIDGE_PIECE_CASE)
		draw_hull (profile, &spec, piece == LRG_CARTRIDGE_PIECE_OPEN);
	else if (shell)
		draw_shell_head (profile, &spec);
	else
		draw_case (profile, &spec);
	mesh = lrg_mesh_data_new_lathe (profile, 28, 0.0f, (gfloat) (2.0 * G_PI), FALSE, &error);
	if (mesh == NULL)
	{
		g_warning ("a cartridge has no shape: %s", error->message);
		return NULL;
	}
	lrg_mesh_data_transform (mesh, forward);
	return mesh;
}
