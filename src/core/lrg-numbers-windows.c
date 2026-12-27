/* lrg-numbers-windows.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The same last digits in every thread, on Windows.
 *
 * pow(), exp() and others of MinGW's C library work on the x87 unit, whose precision is a
 * setting of each thread.  The C library gives the first thread 64 bits of it and Windows
 * gives every other one 53, so that a worker comes to other last digits than the main
 * thread does: another world from the same seed.  It cannot be set as a thread begins, for
 * Windows puts a new thread's own settings in after the loader has called everybody.
 *
 * So the linker sends the calls of the library here (--wrap, LRG_NUMBERS_WRAPPED in
 * config.mk; the two lists are the same).  Each looks what the thread has and, where that
 * is not what the first one has, sets it for as long as the function takes.
 */
#include "config.h"
#include <glib.h>

#define FIRST_THREAD_HAS (0x037f)

static inline guint16
begin (void)
{
	const guint16 wants = FIRST_THREAD_HAS;
	guint16       had;

	__asm__ volatile ("fnstcw %0" : "=m" (had));
	if (had != wants)
		__asm__ volatile ("fldcw %0" : : "m" (wants));
	return had;
}

static inline void
end (guint16 had)
{
	if (had != FIRST_THREAD_HAS)
		__asm__ volatile ("fldcw %0" : : "m" (had));
}

#define OF_ONE(type, name) \
	type __real_##name (type x); \
	type __wrap_##name (type x); \
	type __wrap_##name (type x) \
	{ \
		const guint16 had = begin (); \
		volatile type y = __real_##name (x); \
		end (had); \
		return y; \
	}

#define OF_TWO(type, name) \
	type __real_##name (type a, type b); \
	type __wrap_##name (type a, type b); \
	type __wrap_##name (type a, type b) \
	{ \
		const guint16 had = begin (); \
		volatile type y = __real_##name (a, b); \
		end (had); \
		return y; \
	}

#define OF_BOTH(type, name) \
	void __real_##name (type x, type *s, type *c); \
	void __wrap_##name (type x, type *s, type *c); \
	void __wrap_##name (type x, type *s, type *c) \
	{ \
		const guint16 had = begin (); \
		__real_##name (x, s, c); \
		end (had); \
	}

OF_ONE (gdouble, acos)
OF_ONE (gdouble, asin)
OF_ONE (gdouble, atan)
OF_ONE (gdouble, atanh)
OF_ONE (gdouble, cbrt)
OF_ONE (gdouble, cos)
OF_ONE (gdouble, cosh)
OF_ONE (gdouble, exp)
OF_ONE (gdouble, exp2)
OF_ONE (gdouble, expm1)
OF_ONE (gdouble, log)
OF_ONE (gdouble, log10)
OF_ONE (gdouble, log1p)
OF_ONE (gdouble, log2)
OF_ONE (gdouble, sin)
OF_ONE (gdouble, sinh)
OF_ONE (gdouble, tan)
OF_ONE (gdouble, tanh)
OF_ONE (gdouble, erfc)
OF_ONE (gfloat, acosf)
OF_ONE (gfloat, asinf)
OF_ONE (gfloat, atanf)
OF_ONE (gfloat, cbrtf)
OF_ONE (gfloat, cosf)
OF_ONE (gfloat, coshf)
OF_ONE (gfloat, expf)
OF_ONE (gfloat, exp2f)
OF_ONE (gfloat, expm1f)
OF_ONE (gfloat, logf)
OF_ONE (gfloat, log10f)
OF_ONE (gfloat, log1pf)
OF_ONE (gfloat, log2f)
OF_ONE (gfloat, sinf)
OF_ONE (gfloat, sinhf)
OF_ONE (gfloat, tanf)
OF_ONE (gfloat, tanhf)
OF_TWO (gdouble, atan2)
OF_TWO (gdouble, hypot)
OF_TWO (gdouble, pow)
OF_TWO (gfloat, atan2f)
OF_TWO (gfloat, hypotf)
OF_TWO (gfloat, powf)
OF_BOTH (gdouble, sincos)
OF_BOTH (gfloat, sincosf)
