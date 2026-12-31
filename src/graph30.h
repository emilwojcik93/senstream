/* graph30.h - the picture on an IHU 3.0, on the unit's own video plane: see graph30.c */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

enum { G30_NONE, G30_OPENING, G30_READY, G30_PICTURE, G30_FAILED, G30_HUNG };     /* READY: joined, nothing started, the display untouched */

/* The stream is w x h; of each row the columns from `from`, `wide` of them, are shown, as large as fits a place of pw x ph.
 * 1: the filters are joined, 0: they are not, see graph30_error, -1: the car itself has a picture up. Waits for it, ten seconds at most. */
int graph30_open(int w, int h, int from, int wide, int pw, int ph);
void graph30_give(const unsigned char *p, unsigned n);  /* the stream's settings, or a picture, with start codes. Copies; never waits for the filters */
int graph30_close(void);                               /* the picture away, the display as it was, the filters let go. 0: one of them hangs */
int graph30_state(void);
const char *graph30_error(void);                       /* "": none */
unsigned graph30_shown(void);                          /* pictures the renderer has taken */
int graph30_inside(void);                              /* pictures that have been given and have not come out of the decoder */
int graph30_wants_key(void);                           /* 1, now and then: it could show, and waits for a whole picture */
unsigned graph30_joins(void);                          /* how often the filters were made anew after the car had the screen; video_mark (video.c) is called before each */
int graph30_idle(void);                                /* 1: the filters have run, and nothing is asked of them now */

/* Where on the screen the picture may be; w 0: nowhere, and it is away when this comes back. Any thread.
 * It comes up by itself when a whole picture is there, and steps aside for anything else that takes the display. */
void graph30_place(int x, int y, int w, int h);
void graph30_car_says(int status);                     /* what the car tells its own Android Auto about the screen, see wheel.c. Any thread */
int graph30_rows(void);                                /* how many rows of the place the picture fills, from its top; 0: none is open */
void graph30_check(void);                              /* at the start: a run that died with its picture up left the display in its mode */
/* The number in graph30_tag goes with the pictures given from then on; graph30_last: how many the renderer has taken, the number of
 * the last one and when. held: something else, the camera for one, has the display while our surface is still under it; the graph's thread takes
 * it away when the display is back, so it must not be ended before that. */
/* 0, or: is told of every picture between decoder and renderer, on the filter's thread. at: what the decoder says is the picture's address */
extern void (*volatile graph30_look)(unsigned at, unsigned tag);
extern volatile unsigned graph30_tag;
unsigned graph30_last(unsigned *tag, unsigned *tick);
int graph30_held(void);
int graph30_camera(void);                              /* 1: the display is in the mode of the reversing camera, 0: in another one, or it cannot be read. Any thread, also with nothing open */
void graph30_end(void);                                /* the program ends */

void video_mark(void);                                 /* video.c: written to the disk before the filters are made */

#ifdef __cplusplus
}
#endif
