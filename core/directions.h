/* directions.h - does Android Auto+ speak a direction of the navigation app now? It says so in its log, which every app may read (ihu/applog.h):
 * "[sound] directions starts" and "[sound] directions stops". Only these two are looked for, nothing of the log is kept.
 * No calls of the unit here: src/hush.c reads the file. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

enum { DIRECTIONS_LONGEST = 20000,                     /* ms: a start without an end (Android Auto+ was closed) counts no longer than this */
       DIRECTIONS_AFTER = 700 };                       /* ms: so that two sentences in a row do not let the film in between them */

typedef struct { char line[96]; int n, speaks, ever; unsigned at; } directions;      /* begins as zeros. at: when it began or ended */

void directions_feed(directions *d, const char *p, int n, unsigned ms);      /* the next bytes of the log, cut anywhere */
int directions_now(const directions *d, unsigned ms);
