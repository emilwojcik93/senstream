/* subs.h - text subtitles (SRT, WebVTT): reads them, finds what is to be seen at a time, and draws it over the film.
 * Plain C with nothing of the unit in it, so tests/subs_test.py runs it on a PC. */
#pragma once
#include "draw.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  int size;        /* 0 small, 1 normal, 2 large, 3 very large */
  int colour;      /* index in SUB_COLOURS; with 0 (white) a <font color> of the file is used */
  int edge;        /* 0 none, 1 outline, 2 shadow */
  int back;        /* what is behind the letters: 0 nothing, 1 a see-through box, 2 a dark box */
  int place;       /* 0 in the film's lower edge, 1 under the film where there is room (black bars), 2 at the top */
  int delay;       /* ms, below 0: earlier */
} sub_look;
typedef struct { const char *name; u32 rgb; } sub_colour;
#define SUB_COLOUR_COUNT 10
extern const sub_colour SUB_COLOURS[SUB_COLOUR_COUNT];

/* SRT or WebVTT, UTF-8 (also with a byte order mark; bytes that are not UTF-8 are taken as Windows-1250). How many cues; 0: none.
 * What was loaded before is gone either way. Any thread */
int subs_load(const char *text, u32 n);
void subs_clear(void);                                 /* any thread */
int subs_there(void);                                  /* 1: there are cues, at whatever time. Any thread */
/* 1: what is to be seen at this time is not what was drawn last: draw a frame. Cheap */
int subs_change(u32 ms, const sub_look *look);
/* on the drawing thread. film: where the picture is (w 0: none); room: the whole place; lift: how far from room's lower edge it must stay */
void subs_draw(u32 ms, const sub_look *look, rect film, rect room, float lift);

/* Letters of 32 and 48 need this in draw.c, and in draw.h its declaration and "#define D_TEXT_SCALED"; without it large and very large are
 * both BIG. px: the height, as 20, 26, 40 are those of HIGH. The letters are those of BIG if px > 26, else of NORMAL, stretched.
 *   float d_text_scaled(float px, float x, float y, const char *s, u32 rgb, float alpha);                     */
#ifdef __cplusplus
}
#endif
