/* art.h - posters and covers: fetched and decoded on a thread of its own, kept as long as there is room */
#pragma once
#include "jelly.h"
#ifdef __cplusplus
extern "C" {
#endif
#define ART_SLOTS 40
#define ART_BLUR 4                                     /* a shape for art_get: the poster in 24 x 28, which is blurred when it is drawn large */
void art_start(void);
/* the slot of this item's picture, or -1: it is on its way, or there is none. aspect: its width by its height. shape: SHAPE_TALL 160x240, SHAPE_SQUARE 160x160, SHAPE_WIDE 288x162. since: when it came */
int art_get(const item *i, int shape, u32 ticks, u32 *since, float *aspect);
void art_forget(void);                                 /* another server or user */
extern volatile int art_news;                          /* one has come: draw again */
/* for the drawing thread: a picture for OpenGL, then art_taken */
u8 *art_ready(int *slot, int *w, int *h);
void art_taken(int slot);
#ifdef __cplusplus
}
#endif
