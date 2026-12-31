/* mp3.c - see media.h. The decoding is minimp3's; this feeds it whole frames and keeps track of the time. */
#include "media.h"
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#define MINIMP3_ONLY_MP3
#define MINIMP3_FLOAT_OUTPUT                          /* what is above full scale is kept, for the limiter in tone.c */
#include "../third_party/minimp3/minimp3.h"

#define SURE 2900u                                     /* two frames of the largest kind: it looks at the start of the next one */
#define MARKS 32
static mp3dec_t dec;
static u8 in[TS_AUDIO_MOST + 2 * SURE];
static u32 have, base_ms, since;                       /* samples since base_ms */
static struct { u32 at, ms; } mark[MARKS];             /* a time belongs to the frame that begins at this byte of `in` */
static int marks;
static mp3_got give;
static void *give_ctx;

void mp3_start(mp3_got got, void *ctx) { mp3dec_init(&dec); have = since = 0; marks = 0; give = got; give_ctx = ctx; }

static void decode(u32 leave)
{
  static float pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
  u32 at = 0;
  while (have - at > leave) {
    mp3dec_frame_info_t f;
    int n = mp3dec_decode_frame(&dec, in + at, (int)(have - at), pcm, &f);
    if (!f.frame_bytes) break;
    while (marks && mark[0].at <= at + (u32)f.frame_offset) {
      base_ms = mark[0].ms; since = 0;
      marks--;
      memmove(mark, mark + 1, (u32)marks * sizeof *mark);
    }
    at += (u32)f.frame_bytes;
    if (!n) continue;
    give(give_ctx, pcm, n, f.channels, f.hz, base_ms + since * 1000u / (u32)f.hz);
    since += (u32)n;
  }
  have -= at;
  memmove(in, in + at, have);
  for (int i = 0; i < marks; i++) mark[i].at = mark[i].at > at ? mark[i].at - at : 0;
}

void mp3_push(const u8 *p, u32 n, u32 ms)
{
  if (have + n > sizeof in) return;
  if (marks < MARKS) { mark[marks].at = have; mark[marks++].ms = ms; }
  mp3_more(p, n);
}
void mp3_more(const u8 *p, u32 n)
{
  if (have + n > sizeof in) return;
  memcpy(in + have, p, n);
  have += n;
  decode(SURE);
}

void mp3_end(void) { decode(0); }
