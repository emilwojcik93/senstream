/* media.h - from the bytes of an MPEG transport stream to H.264 pictures and sound samples.
 * Plain C with nothing of the unit in it, so tests/core_test.py runs the same files on a Mac. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif

/* ---- ts.c ---- */
#define TS_VIDEO_MOST (1024u * 1024)                   /* the largest picture, in bytes */
#define TS_AUDIO_MOST 65536u
typedef void (*ts_got)(void *ctx, const u8 *p, u32 n, u32 ms);      /* ms: when it is to be seen or heard */
typedef struct { u8 *p; u32 n, room, ms; int pid, open, bad; } ts_part;
typedef struct {
  u8 packet[188];
  int have, pmt;
  ts_part video, audio;
  ts_got got_video, got_audio;
  void *ctx;
  u32 lost;                                            /* bytes that were not part of a packet, and pictures too large */
} ts;
/* room for TS_VIDEO_MOST and TS_AUDIO_MOST bytes comes from the caller */
void ts_start(ts *t, u8 *video, u8 *audio, ts_got got_video, ts_got got_audio, void *ctx);
void ts_push(ts *t, const u8 *p, u32 n);
void ts_end(ts *t);                                    /* hands out what is left */

/* the size in the first sequence parameter set (SPS) of a picture; 0: there is none. A picture with one can be started at */
int h264_size(const u8 *p, u32 n, int *w, int *h);
/* by the same SPS: how many pictures a decoder may hold back to put them in the order they are shown */
int h264_reorder(const u8 *p, u32 n);

/* ---- mp3.c ---- */
typedef void (*mp3_got)(void *ctx, const float *s, int frames, int channels, int rate, u32 ms);      /* 1.0 is full scale, and it can be more */
void mp3_start(mp3_got got, void *ctx);                /* one stream at a time */
void mp3_push(const u8 *p, u32 n, u32 ms);             /* needs 32 kB of stack */
void mp3_more(const u8 *p, u32 n);                    /* the same, for bytes whose time is not told: it goes on from those before */
void mp3_end(void);
#ifdef __cplusplus
}
#endif
