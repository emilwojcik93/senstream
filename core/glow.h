/* glow.h - the film's colours, coarse, for what is drawn around its picture (back.c), and the black bars that are part of a film.
 * Plain C with nothing of the unit in it, so tests/glow_test.py runs the same file on a PC. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
#define GLOW_W 16
#define GLOW_H 9
#define GLOW_CELLS (GLOW_W * GLOW_H)

/* a picture in memory. step: from one u to the next (1: planes of their own, 2: pairs) */
typedef struct { const u8 *y, *u, *v; int y_row, uv_row, step, w, h; } glow_source;
typedef struct { u8 y[GLOW_CELLS], u[GLOW_CELLS], v[GLOW_CELLS]; } glow_cells;

void glow_new(const char *id);                         /* the film that comes; what is known of its bars stays if it is the same one. Any thread */
/* what is in the cells of the picture, without the film's own bars. One thread at a time */
void glow_measure(const glow_source *s, glow_cells *out);
void glow_measure_y(const glow_source *s, u8 *y);      /* only how bright; u and v may be 0 */
void glow_measure_uv(const glow_source *s, u8 *u, u8 *v);
void glow_bars(const glow_source *s, u32 ticks);       /* looks for bars, now and then. The same thread */
void glow_give(const glow_cells *c);                   /* these are the colours from now on. Any thread */

/* ---- the drawing thread ---- */
int glow_step(u32 ticks);                              /* on their way to what was given last; 1: not there yet */
void glow_at(float u, float v, float rgb[3]);          /* 0 to 255 each, u and v from 0 to 1 over the film without its bars */
void glow_cut(float *side, float *top);                /* how much of the picture is bar: on the left and as much on the right, at the top and as much below */
/* the window's thread: 1: they have changed enough since the last glow_step, and that was some time ago */
int glow_due(u32 ticks);
extern volatile int glow_wanted;                       /* 0: nobody draws them, so nobody has to measure; 1: only the bars are of use; 2: the colours too */
#ifdef __cplusplus
}
#endif
