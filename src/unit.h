/* unit.h - what the files that talk to the unit share. Everything here is C; only the window is C++ (shell.cpp). */
#pragma once
#include <ihu/ihu.h>
#include "../core/util.h"
#ifdef __cplusplus
extern "C" {
#endif

#define APP_FOLDER L"Senstream"                      /* on a USB stick, and in the log folder all apps share */

/* ---- log.c ---- */
enum { LOG_ERROR, LOG_INFO, LOG_DETAIL };
void log_start(const wchar_t *program);
void log_run(void);                                    /* the thread that writes it, and copies all logs to a USB stick */
void log_flush(void);                                  /* what has been logged so far is on the disk when this comes back; waits half a second at most */
void log_line(int level, const char *f, ...);          /* from any thread, never waits for the disk */
#define LOGE(...) log_line(LOG_ERROR, __VA_ARGS__)
#define LOG(...) log_line(LOG_INFO, __VA_ARGS__)
#define LOGD(...) log_line(LOG_DETAIL, __VA_ARGS__)
extern const wchar_t *g_data;                          /* "...\0x000000F4\data\" */

typedef struct { int cs[8]; } lock;                    /* CRITICAL_SECTION */
#define lock_init(l) InitializeCriticalSection(l)
#define lock_in(l) EnterCriticalSection(l)
#define lock_out(l) LeaveCriticalSection(l)
HANDLE thread_start(const char *name, DWORD (*fn)(void *), void *arg, DWORD stack, int priority);     /* 251: normal; smaller is more urgent */
void *dll_function(HANDLE dll, const char *name);      /* with a line in the log if it is not there */
HANDLE dll_load(const char *name);
extern void *(*copy_fast)(void *, const void *, size_t);    /* the unit's own memcpy */
void touch_stack(int pages);                           /* before a function with large frames runs on a thread: the unit hands out a stack page by page */

/* ---- car.c ---- */
void car_start(void);
extern volatile int car_moving;                        /* 1: the car restricts the driver. 0 also before the car has said anything */
void *qvi(const char *name);                           /* a function of QtVictoriaIF.dll */

/* ---- camera.c ---- */
void camera_start(void);
extern volatile int car_covered;                       /* the car has something of its own on the screen, the reversing camera for one: another number each time, 0: nothing */

/* ---- video.c: H.264 in, pictures out. A stream begins with video_start and ends with video_stop ---- */
void video_check(void);                                /* at the start: did the last run end while the decoder was being opened? Then it is left alone */
void video_dare(void);                                 /* until the user wants it all the same */
void video_start(int w, int h);
int video_push(const u8 *p, u32 n, u32 ms, int key);   /* 0: full, try again. key: the stream can be started at this picture */
void video_stop(void);
int video_ready(void);                                 /* pictures that wait to be shown */
int video_due(u32 ms);                                 /* 1: there is a new one for this time */
enum { VIDEO_FINE, VIDEO_BROKEN, VIDEO_HELD };         /* HELD: see video_check */
extern volatile int video_state;
/* the picture for this time: a plane of w x h bytes and one of w/2 x h/2 pairs; 0: none. Drawing thread only; it stays valid until the next call. */
const u8 *video_take(u32 ms, const u8 **uv, int *w, int *h, int *fresh);
void video_counts(u32 *shown, u32 *skipped);
u32 video_drawn(void);                                 /* pictures that have reached the screen, for the detailed log */

/* ---- an IHU 3.0: the unit's own H.264 filters, and its video plane behind the window (graph30.c). Driven by video.c ---- */
#define LEFT_OPEN L"\\Temp\\AAProdigy-decoder.open"     /* there while a program has the 3.0's decoder open. The name is Android Auto+'s on purpose: each app sees that the other one died with it */
int video_can_plane(void);                             /* 1: this unit has no decoder of the 3.2's kind, and has the filter's file */
void video_plane_size(int *w, int *h);                 /* the stream's size while its pictures go to the plane; 0 x 0: they do not */
/* the window's thread. Where the picture goes, as large as it is there, w 0: nowhere. aw x ah: all the room there is for a film */
void video_place(int x, int y, int w, int h, int aw, int ah);
int video_showing(void);                               /* 1: there is a picture on the plane, so the window is to be see-through there */
int video_on_plane(void);                              /* 1: the filters are being joined or are joined. Any thread */
void video_end(void);                                  /* the app ends */
void carword_start(void);                              /* carword.c: hears that the reversing camera is about to come */

/* ---- sound.c: samples in, and the clock everything goes by ---- */
void sound_start(void);
void sound_flush(void);                                /* a new stream */
int sound_put(const short *s, int frames, int channels, int rate, u32 ms);      /* 0: full, try again */
void sound_play(int on);
u32 sound_waiting(void);                               /* ms */
u32 sound_ms(void);                                    /* the time in the stream that is heard now */
enum { SOUND_IDLE, SOUND_ASKING, SOUND_ON, SOUND_REFUSED, SOUND_TAKEN };
extern volatile int sound_state;
int sound_ours(void);                                  /* 1: the car's sound is this app's, also while it is paused */
extern volatile int sound_other_place;                 /* 1: the unit has this app among the others, not among the media apps */

/* ---- dim.c: what plays, on the driver display ---- */
void dim_start(void);

/* ---- hush.c: silent while the navigation of Android Auto+ speaks ---- */
void hush_start(void);
extern volatile int sound_hush;                        /* sound.c: 1: what is handed to the unit goes down to zero, and the stream goes on */

/* ---- look.c: the colours of the film for core/glow.c ---- */
void look_drawn(const u8 *y, const u8 *uv, int w, int h);      /* the drawing thread: a new picture that it has */
void look_start(int w, int h);                         /* the unit's filters are joined; these three on video.c's decoder thread */
int look_give(const u8 *p, u32 n, u32 ms);            /* a whole one, before it is shown. 0: ask again */
void look_stop(void);
int look_free(void);                                   /* 1: own.c is free: look.c uses it too */

/* ---- os.c, firewall.c, permit.cpp: the way to the internet ---- */
void os_start(void);
void net_start(void);
int firewall_permit(int protocol, int port);           /* outgoing, 6 TCP or 17 UDP, to this port; 0: the rule is in force */
int permit_ask(const char *url);                       /* "https://host:port/"; "" gives it back. Never on the window's thread */

/* ---- hand.c: what a phone asks for ---- */
void hand_start(void);                                 /* after jelly_start */
void hand_beat(int shown);                             /* fifty times a second, the window's thread */
/* next (side 1) or previous (-1) held down winds a film. 0: not for it, 1: taken, 2: let go after a short press, to be carried out */
int hand_key(int side, int down);

/* ---- player.c. The functions are for the window's thread ---- */
enum { PLAYER_IDLE, PLAYER_LOADING, PLAYER_PLAYING, PLAYER_PAUSED };
extern volatile int player_state;
void player_start(void);
void player_clip(void);                                /* the next test clip on the USB stick */
void player_toggle(void);
void player_seek(u32 ms);
void player_next(void);
void player_prev(void);                                /* the beginning again, or the one before when it has only just begun */
void player_pick(int sound, int subs, u32 ms, int light);      /* other tracks for what plays, as an item has them. light: only text subtitles are other ones */
void player_stop(void);
int player_stopping(void);                             /* 1: player_stop was called, and the reader has not ended it yet */
void player_hidden(void);                              /* the app has left the screen */
void player_shown(void);                               /* and is back */
void player_beat(void);                                /* fifty times a second */
u32 player_ms(void);                                   /* the time in the stream whose picture is due */
#ifdef __cplusplus
}
#endif
