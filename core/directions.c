/* directions.c - see directions.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "directions.h"

static int has(const char *line, const char *what)
{
  for (; *line; line++) { int i = 0; while (what[i] && line[i] == what[i]) i++; if (!what[i]) return 1; }
  return 0;
}

void directions_feed(directions *d, const char *p, int n, unsigned ms)
{
  for (int i = 0; i < n; i++) {
    if (p[i] != '\n') { if (d->n < (int)sizeof d->line - 1) d->line[d->n++] = p[i]; continue; }      /* the rest of a long line does not matter */
    d->line[d->n] = 0; d->n = 0;
    int starts = has(d->line, "[sound] directions starts");
    if (!starts && !has(d->line, "[sound] directions stops") && !(d->line[0] == '=' && d->line[1] == '=')) continue;      /* "====": a new run */
    if (starts || d->speaks) { d->speaks = starts; d->at = ms; d->ever = 1; }
  }
}

int directions_now(const directions *d, unsigned ms)
{
  return d->ever && ms - d->at < (unsigned)(d->speaks ? DIRECTIONS_LONGEST : DIRECTIONS_AFTER);
}
