/* remote.h - the app as a player that a phone can drive: the official Jellyfin app or web page searches (by voice too) and picks
 * "Play on: Senstream". Jellyfin's WebSocket, on a thread of its own with a connection of its own. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { REMOTE_NONE, REMOTE_PLAY, REMOTE_PAUSE, REMOTE_UNPAUSE, REMOTE_TOGGLE, REMOTE_STOP, REMOTE_SEEK, REMOTE_NEXT, REMOTE_PREVIOUS,
       REMOTE_SOUND_TRACK, REMOTE_SUB_TRACK, REMOTE_TEXT, REMOTE_MESSAGE };
#define REMOTE_IDS 20
#define REMOTE_NOT_GIVEN (-2)
typedef struct {
  int what;
  int index;                                           /* SOUND_TRACK, SUB_TRACK: the stream's Index; -1: no subtitles */
  int count;                                           /* PLAY: how many ids */
  int sound, subs;                                     /* PLAY: the streams' Index, REMOTE_NOT_GIVEN; subs -1: none */
  u32 ms;                                              /* PLAY: where to begin. SEEK: where to */
  char ids[REMOTE_IDS][36];                            /* PLAY: in order, the first to be played first; 32 hex digits each */
  char text[200];                                      /* TEXT: what was typed. MESSAGE: what to show */
} remote_command;

void remote_start(void);                               /* once, after jelly_start */
int remote_next(remote_command *c);                    /* the oldest one, 0: none. Never waits long. Call it often: it also ends an old login's wait */
extern volatile int remote_on;                         /* the setting */
extern volatile int remote_state;                      /* 0 off, 1 trying, 2 connected */

#ifdef __cplusplus
}
#endif
