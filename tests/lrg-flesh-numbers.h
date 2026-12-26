/* lrg-flesh-numbers.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is measured of the soft parts of people, and how far off the engine may be.
 * Written down and committed before there was any code to measure.  A number that misses
 * is marked with physics_off(), and its bound stays.  Sources: docs/modules/soft/flesh-research.org.
 */

#pragma once

/* the front of the thigh after a tap: 12.59 +- 0.99 Hz relaxed, 16.37 +- 1.60 tensed
 * (Gavronski et al. 2007, as told by Frontiers Bioeng 2025, 1496739) */
#define FLESH_THIGH_RELAXED         (12.59)
#define FLESH_THIGH_RELAXED_ALLOWED (3.0)
#define FLESH_THIGH_TENSED          (16.37)
#define FLESH_THIGH_TENSED_ALLOWED  (4.0)
/* the calf after the heel strikes: 10.5 +- 2.7 Hz, its power dies away with 60.7 +- 21.7 1/s
 * (Behling et al. 2021, PMC8370632) */
#define FLESH_CALF                  (10.5)
#define FLESH_CALF_ALLOWED          (3.0)
#define FLESH_CALF_DIES             (60.7)
#define FLESH_CALF_DIES_ALLOWED     (22.0)
/* the buttock below the sit bone, share of its thickness that is gone: 47 +- 7 % under
 * 21 kg, 64.2 +- 9.1 % sitting upright (Mogale et al. 2023) */
#define FLESH_SEAT_21               (47.0)
#define FLESH_SEAT_21_ALLOWED       (10.5)
#define FLESH_SEAT_SITS             (64.2)
#define FLESH_SEAT_SITS_ALLOWED     (13.7)
/* the side of the hip that is let fall by 5 cm: 1004 +- 115 N at 26.3 mm (Pubmed 20398905) */
#define FLESH_HIP                   (1004.0)
#define FLESH_HIP_ALLOWED           (251.0)
#define FLESH_HIP_DEEP              (0.0263)
/* standing people on a shaking plate: the main resonance is at 4 to 6 Hz (Matsumoto 1999) */
#define FLESH_BELLY                 (5.0)
#define FLESH_BELLY_ALLOWED         (1.0)
/* how far the bowels go up and down in a jump: 87 +- 21 mm (Cazzola et al.) */
#define FLESH_BOWELS                (87.0)
#define FLESH_BOWELS_ALLOWED        (21.0)
/* landings, as in test-living.c, with the same bounds: 26.4 and 34.1 N/kg (Hou et al. 2005) */
#define FLESH_LAND_30               (26.4)
#define FLESH_LAND_60               (34.1)
/* 9.1 times the weight from 1.28 m (McNitt-Gray, as told by Niu et al. 2014) */
#define FLESH_LAND_128              (89.27)
