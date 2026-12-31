/* browse.h - all that is seen and touched: setting up, browsing, settings, and the controls over a film. Plain C, drawn through draw.h. */
#pragma once
#include "draw.h"
#include "jelly.h"
#ifdef __cplusplus
extern "C" {
#endif

/* ---- the window's thread ---- */
void ui_start(void);                                   /* after settings_load */
/* minutes since midnight, local time, for when a film ends. 0 (as it starts): not known, and nothing is said */
extern int (*ui_clock)(void);
void ui_place(int x, int y, int w, int h, int tile);   /* where the app may draw; tile: the small place, with a button for the full screen */
/* kind 0: down, 1: up, 2: moved. Gives what the rest of the app has to do */
enum { UI_NOTHING, UI_TOGGLE, UI_FULL, UI_START, UI_STOP, UI_SEEK, UI_NEXT, UI_CLIP, UI_PICK, UI_QUIT };
int ui_touch(int kind, int x, int y, u32 ticks);
/* the car's buttons, for the film on the page. Both give 0 when there is none; what they lead to comes from ui_later */
int ui_jump(int by, u32 ticks);                        /* ms to go on or back; several add up */
int ui_wind(int side, u32 ticks);                      /* 1 or -1: a button is held, 0: it is not any more */
void ui_gone(void);                                    /* the window has left the screen, and the finger with it */
int ui_later(u32 ticks);                               /* the same, for what a touch turns out to mean only after a while. Fifty times a second */
/* for UI_START: what to play, one after the other, from ui_at on, and that one from ui_from ms. For UI_SEEK: ui_from */
#define QUEUE_MOST 300
extern item ui_queue[QUEUE_MOST];
extern int ui_count, ui_at;
extern u32 ui_from;
extern int ui_pick_sound, ui_pick_subs, ui_pick_light; /* for UI_PICK: as an item has them; and ui_from. light 1: only text subtitles are other ones */
#define UI_PICK_SAME (-100)                            /* the tracks stay: the quality is another one */
void options_tone(void);                               /* tone.c works by the settings, and by g_gain */
extern int g_gain;                                     /* tenths of a dB, of the song that plays */
int ui_moving(void);                                   /* 1: something has changed or is on its way, draw again */
/* both on the window's thread, and they take LOCK_UI themselves. The player, as after a press on a film: lists and settings closed, controls there */
void ui_show_player(void);
void ui_search(const char *text);                      /* the search page with this text, searched at once. Not while a film plays */

enum { SHOW_NOTHING, SHOW_PLAY, SHOW_PAUSE, SHOW_BUSY };
/* film_w x film_h: the stream's size while its pictures go to the unit's video plane, which hides what is drawn there; else 0 */
typedef struct { int show, sound_only, next; u32 at, length; item now; const char *text; int film_w, film_h; int active; } ui_player;      /* active: loading, playing or paused, not only a text */
void ui_playing(const ui_player *p);                   /* what the player does, told all the time. SHOW_NOTHING: there is nothing in it */
/* where the plane's picture belongs: r = x, y, w, h, w 0 for nowhere; aw x ah: the room for a film, 0 x 0: none here */
void ui_plane(int r[4], int *aw, int *ah);

/* for a phone (src/hand.c), on the window's thread */
int options_track(int subs, int index);                /* another track by the stream's index, -1: no subtitles. Gives UI_PICK or UI_NOTHING */
void options_say(const char *text);                    /* a line over everything, for some seconds */

/* ---- the drawing thread, from draw_all ---- */
int ui_frame(u32 ticks, rect *film);                   /* film: where its picture goes, w 0 for nowhere. 0: there is no place to draw */
#ifdef __cplusplus
}
#endif
