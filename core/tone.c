/* tone.c - see tone.h. All of it runs on the thread that decodes, about 60 operations for each frame. */
#include "tone.h"

typedef struct { float b0, b1, b2, a1, a2; } bend;     /* a filter of the second order ... */
typedef struct { float x1, x2, y1, y2; } past;         /* ... and what one channel of it remembers */

/* ---- the little mathematics that is needed ---- */
#define PI 3.14159265f
#define TINY 1e-12f
static float sine(float x)                             /* 0 to pi */
{
  if (x > PI / 2) x = PI - x;
  float s = x * x;
  return x * (1 - s / 6 * (1 - s / 20 * (1 - s / 42 * (1 - s / 72 * (1 - s / 110)))));
}
static float cosine(float x) { return x > PI / 2 ? -sine(x - PI / 2) : sine(PI / 2 - x); }
static float root(float x)
{
  if (x <= 0) return 0;
  union { float f; unsigned u; } v = { x };
  v.u = (v.u >> 1) + 0x1FBD1DF5u;
  for (int i = 0; i < 3; i++) v.f = .5f * (v.f + x / v.f);
  return v.f;
}
static float log2_of(float x)
{
  union { float f; unsigned u; } v = { x < TINY ? TINY : x };
  int e = (int)(v.u >> 23) - 127;
  v.u = (v.u & 0x7FFFFFu) | 0x3F800000u;
  float t = (v.f - 1) / (v.f + 1), s = t * t;
  return (float)e + 2.88539008f * t * (1 + s * (1 / 3.f + s * (1 / 5.f + s * (1 / 7.f + s / 9))));
}
static float exp2_of(float x)
{
  if (x < -100) return 0;
  int i = (int)x;
  if ((float)i > x) i--;
  float f = (x - (float)i) * .69314718f;
  union { unsigned u; float f; } v = { (unsigned)(i + 127) << 23 };
  return v.f * (1 + f * (1 + f / 2 * (1 + f / 3 * (1 + f / 4 * (1 + f / 5 * (1 + f / 6))))));
}
static float db_of_power(float p) { return 3.01029996f * log2_of(p); }
static float gain_of_db(float db) { return exp2_of(db * .16609640f); }
static float bounded(float x, float low, float high) { return x < low ? low : x > high ? high : x; }

/* ---- filters, after Robert Bristow-Johnson's cookbook ---- */
static float rate = 48000;
static float turn(float hz) { float w = 2 * PI * hz / rate; return w < 3.0f ? w : 3.0f; }
static bend scaled(float b0, float b1, float b2, float a0, float a1, float a2) { bend r = { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 }; return r; }
static bend above(float hz, float q) { float w = turn(hz), c = cosine(w), a = sine(w) / (2 * q); return scaled((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + a, -2 * c, 1 - a); }
static bend below(float hz, float q) { float w = turn(hz), c = cosine(w), a = sine(w) / (2 * q); return scaled((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + a, -2 * c, 1 - a); }
static bend notch(float hz, float q) { float w = turn(hz), c = cosine(w), a = sine(w) / (2 * q); return scaled(1, -2 * c, 1, 1 + a, -2 * c, 1 - a); }
static bend hill(float hz, float q, float db) { float w = turn(hz), c = cosine(w), a = sine(w) / (2 * q), g = gain_of_db(db / 2); return scaled(1 + a * g, -2 * c, 1 - a * g, 1 + a / g, -2 * c, 1 - a / g); }
static bend shelf(float hz, float db, int high)
{
  float w = turn(hz), g = gain_of_db(db / 2), c = high ? -cosine(w) : cosine(w), k = 2 * root(g) * sine(w) / 2 * 1.41421356f, s = high ? -1.f : 1.f;
  return scaled(g * (g + 1 - (g - 1) * c + k), s * 2 * g * (g - 1 - (g + 1) * c), g * (g + 1 - (g - 1) * c - k), g + 1 + (g - 1) * c + k, s * -2 * (g - 1 + (g + 1) * c), g + 1 + (g - 1) * c - k);
}
static inline float through(const bend *f, past *p, float x)
{
  float y = f->b0 * x + f->b1 * p->x1 + f->b2 * p->x2 - f->a1 * p->y1 - f->a2 * p->y2;
  p->x2 = p->x1; p->x1 = x; p->y2 = p->y1; p->y1 = y;
  return y;
}
/* a value too small to be heard is slow to count with on some processors, and never quite dies away in a filter */
static void settle(past *p, int n) { for (; n--; p++) { if (p->y1 < 1e-15f && p->y1 > -1e-15f) p->y1 = 0; if (p->y2 < 1e-15f && p->y2 > -1e-15f) p->y2 = 0; } }

/* ---- what is remembered from block to block ---- */
#define AHEAD 4                                        /* blocks that the limiter sees before it plays them */
#define CEILING .891f                                  /* -1 dB */
#define FFT 1024
#define TONES 3
#define SPOTS 12
static tone_set chosen, now;
static volatile unsigned asked;                        /* counts choices */
static unsigned taken;
static struct {
  bend rumble, bass, voice, split, weight1, weight2, out[TONES];
  past p_rumble[2], p_bass[2], p_voice, p_split[2], p_weight1[2], p_weight2[2], p_out[TONES][2];
  /* loudness */
  float sum, slow; int blocks, known; float gain_db;
  /* night */
  float env_db, night_db;
  /* hiss */
  float up, floor_, lowest, hiss_gain; int since;
  /* whistles */
  float heard[FFT]; int filled, wait;
  struct { float hz; int seen, missed; } spot[SPOTS];
  struct { float hz, depth; int spot, on; } cut[TONES];
  /* limiter */
  float held[AHEAD + 1][TONE_BLOCK][2], need[AHEAD + 1], last; int at;
  float before;                                        /* the gain at the end of the block before, so that it never jumps */
  float half[TONE_BLOCK][2]; int have;
  tone_now tell;
} z;

static void shape(void)                                /* the filters for what is chosen */
{
  z.rumble = above(22, .70710678f);
  z.bass = shelf(140, now.night ? -8.f : 0.f, 0);
  z.voice = hill(2200, .6f, now.speech > 1 ? 8.f : now.speech ? 4.5f : 0.f);
  z.split = below(5000, .7f);
  z.weight1 = shelf(1500, 4, 1);                       /* loudness is measured as ITU-R BS.1770 does, nearly */
  z.weight2 = above(38, .5f);
}

void tone_start(int hz, int same)
{
  char *p = (char *)&z;
  float slow = z.slow, gain_db = z.gain_db;
  int known = z.known;
  for (unsigned i = 0; i < sizeof z; i++) p[i] = 0;
  if (same) { z.slow = slow; z.known = known; z.gain_db = gain_db; }
  z.before = 0;                                        /* begins softly, within one block */
  rate = (float)(hz > 7000 ? hz : 48000);
  for (int i = 0; i <= AHEAD; i++) z.need[i] = 1;
  z.last = z.hiss_gain = 1;
  z.lowest = 1;
  z.env_db = -60;                                      /* 0 would be a scene at full height, and the beginning far too quiet */
  z.floor_ = 1e-3f;
  now = chosen; taken = asked;
  shape();
}
void tone_choose(const tone_set *s) { chosen = *s; __atomic_add_fetch(&asked, 1, __ATOMIC_RELEASE); }
void tone_tell(tone_now *t) { *t = z.tell; for (int i = t->notches; i < TONES; i++) t->notch[i] = 0; z.tell.limit = 0; z.tell.over = 0; }

/* ---- whistles: a narrow peak that stays at one place for two seconds is no voice and hardly ever music ---- */
static void look(void)
{
  static float re[FFT], im[FFT], power[FFT / 2];
  static float table[FFT / 4 + 1];
  if (table[FFT / 4] == 0) for (int i = 0; i <= FFT / 4; i++) table[i] = sine(2 * PI * (float)i / FFT);
#define SIN(i) ((i) <= FFT / 4 ? table[i] : table[FFT / 2 - (i)])
#define COS(i) ((i) <= FFT / 4 ? table[FFT / 4 - (i)] : -table[(i) - FFT / 4])
  for (int i = 0; i < FFT; i++) {
    int r = 0;
    for (int b = 0, v = i; b < 10; b++, v >>= 1) r = r << 1 | (v & 1);
    int h = i < FFT / 2 ? i : FFT - i;                 /* Hann */
    float c = h <= FFT / 4 ? table[FFT / 4 - h] : -table[h - FFT / 4];
    re[r] = z.heard[i] * (.5f - .5f * c); im[r] = 0;
  }
  for (int n = 2; n <= FFT; n *= 2) for (int k = 0; k < n / 2; k++) {
    float c = COS(k * (FFT / n)), s = -SIN(k * (FFT / n));
    for (int i = k; i < FFT; i += n) {
      int j = i + n / 2;
      float a = re[j] * c - im[j] * s, b = re[j] * s + im[j] * c;
      re[j] = re[i] - a; im[j] = im[i] - b; re[i] += a; im[i] += b;
    }
  }
  for (int i = 0; i < FFT / 2; i++) power[i] = re[i] * re[i] + im[i] * im[i];
  for (int i = 0; i < SPOTS; i++) z.spot[i].missed++;
  int from = (int)(2500 * FFT / rate), to = (int)(17000 * FFT / rate);
  if (to > FFT / 2 - 14) to = FFT / 2 - 14;
  for (int i = from; i < to; i++) {
    if (power[i] < power[i - 1] || power[i] < power[i + 1] || power[i] < 1e-4f) continue;
    float around = 0;
    for (int d = 4; d < 14; d++) around += power[i - d] + power[i + d];
    if (power[i] < around / 20 * 25) continue;         /* 14 dB above what is beside it */
    float a = log2_of(power[i - 1]), b = log2_of(power[i]), c = log2_of(power[i + 1]), off = a - 2 * b + c;
    float hz = ((float)i + (off < -1e-3f ? .5f * (a - c) / off : 0)) * rate / FFT;
    int k, free_ = -1;
    for (k = 0; k < SPOTS; k++) {
      float d = z.spot[k].hz - hz;
      if (z.spot[k].seen && d < 30 && d > -30) break;
      if (!z.spot[k].seen) free_ = k;
    }
    if (k == SPOTS) { if (free_ < 0) continue; k = free_; z.spot[k].hz = hz; }
    z.spot[k].hz += .1f * (hz - z.spot[k].hz);
    z.spot[k].seen++;
    z.spot[k].missed = 0;
  }
  int pause = (int)(4 * rate / FFT);                   /* looks in four seconds: one look for each FFT frames */
  for (int k = 0; k < SPOTS; k++) {
    if (!z.spot[k].seen) continue;
    int used = -1, free_ = -1;
    for (int i = 0; i < TONES; i++) { if (z.cut[i].on && z.cut[i].spot == k) used = i; if (!z.cut[i].on && z.cut[i].depth <= 0) free_ = i; }
    if (z.spot[k].missed > (used < 0 ? 3 : pause)) { z.spot[k].seen = 0; if (used >= 0) z.cut[used].on = 0; continue; }
    if (used >= 0 || free_ < 0 || z.spot[k].seen < pause / 2) continue;
    z.cut[free_].hz = z.spot[k].hz; z.cut[free_].spot = k; z.cut[free_].on = 1;
    z.out[free_] = notch(z.spot[k].hz, 25);
    for (int c = 0; c < 2; c++) { past none = { 0, 0, 0, 0 }; z.p_out[free_][c] = none; }
  }
}

/* ---- one block ---- */
static void block(float (*s)[2], short *to)
{
  float up = 0, weighted = 0, level = 0;
  if (taken != __atomic_load_n(&asked, __ATOMIC_ACQUIRE)) { taken = asked; now = chosen; shape(); }

  if (now.whistle) {
    for (int i = 0; i < TONE_BLOCK && z.filled < FFT; i++) z.heard[z.filled++] = .5f * (s[i][0] + s[i][1]);
    if (z.filled == FFT) { look(); z.filled = 0; }
  }
  for (int i = 0; i < TONE_BLOCK; i++) for (int c = 0; c < 2; c++) s[i][c] = through(&z.rumble, &z.p_rumble[c], s[i][c]);
  z.tell.notches = 0;
  for (int k = 0; k < TONES; k++) {
    float want = now.whistle && z.cut[k].on ? 1.f : 0.f;
    if (z.cut[k].depth == 0 && want == 0) continue;
    for (int i = 0; i < TONE_BLOCK; i++) for (int c = 0; c < 2; c++) s[i][c] += z.cut[k].depth * (through(&z.out[k], &z.p_out[k][c], s[i][c]) - s[i][c]);
    settle(z.p_out[k], 2);
    z.cut[k].depth = bounded(z.cut[k].depth + (want > 0 ? .01f : -.01f), 0, 1);
    if (want > 0) z.tell.notch[z.tell.notches++] = (int)z.cut[k].hz;
  }

  if (now.hiss) {
    float high[TONE_BLOCK][2];
    for (int i = 0; i < TONE_BLOCK; i++) for (int c = 0; c < 2; c++) { high[i][c] = s[i][c] - through(&z.split, &z.p_split[c], s[i][c]); up += high[i][c] * high[i][c]; }
    up /= 2 * TONE_BLOCK;
    z.up += (up > z.up ? .5f : .02f) * (up - z.up);
    if (z.up < z.lowest) z.lowest = z.up;
    if (++z.since >= (int)(rate / TONE_BLOCK)) { z.since = 0; z.floor_ += .5f * (z.lowest - z.floor_); z.lowest = z.up; }      /* the quietest of the last second */
    float base = bounded(z.floor_, 1e-9f, 3e-5f), over = z.up / base, want = bounded((over - 1.5f) / 6, .2f, 1);
    float from = z.hiss_gain;
    z.hiss_gain += (want > from ? .5f : .02f) * (want - from);
    for (int i = 0; i < TONE_BLOCK; i++) for (int c = 0; c < 2; c++) s[i][c] -= (1 - from - (z.hiss_gain - from) * (float)i / TONE_BLOCK) * high[i][c];
    settle(z.p_split, 2);
  }

  if (now.speech) {
    float wide = now.speech > 1 ? .5f : .75f;
    for (int i = 0; i < TONE_BLOCK; i++) {
      float m = through(&z.voice, &z.p_voice, .5f * (s[i][0] + s[i][1])), d = .5f * wide * (s[i][0] - s[i][1]);
      s[i][0] = m + d; s[i][1] = m - d;
    }
    settle(&z.p_voice, 1);
  }
  if (now.night) {
    for (int i = 0; i < TONE_BLOCK; i++) for (int c = 0; c < 2; c++) s[i][c] = through(&z.bass, &z.p_bass[c], s[i][c]);
    settle(z.p_bass, 2);
  }

  float gain_db = (float)now.gain / 10;
  for (int i = 0; i < TONE_BLOCK; i++) for (int c = 0; c < 2; c++) {
    float w = through(&z.weight2, &z.p_weight2[c], through(&z.weight1, &z.p_weight1[c], s[i][c]));
    weighted += w * w;
    level += s[i][c] * s[i][c];
  }
  settle(z.p_rumble, 2); settle(z.p_weight1, 2); settle(z.p_weight2, 2);
  z.sum += weighted / TONE_BLOCK;
  if (++z.blocks == (int)(.4f * rate / TONE_BLOCK)) {  /* 400 ms */
    float p = z.sum / (float)z.blocks, d = db_of_power(p) - .7f;
    z.sum = 0; z.blocks = 0;
    if (d > -50 && (!z.known || d > db_of_power(z.slow) - .7f - 12)) {      /* silence and quiet moments do not count */
      z.known++;
      float k = z.known < 25 ? 1 / (float)z.known : .04f;      /* the mean at first, later the last ten seconds */
      z.slow += k * (p - z.slow);
    }
    z.tell.loudness = z.known ? (int)(10 * (db_of_power(z.slow) - .7f)) : -700;
  }
  if (now.level) {
    float want = z.known > 2 ? bounded(-19 - (db_of_power(z.slow) - .7f), -20, 14) : 0;
    float step = 3 * TONE_BLOCK / rate;                /* 3 dB in a second up, more down */
    z.gain_db += bounded(want - z.gain_db, -3 * step, step);
  } else z.gain_db -= bounded(z.gain_db, -6 * TONE_BLOCK / rate, 6 * TONE_BLOCK / rate);
  gain_db += z.gain_db;
  if (now.night) {
    float d = db_of_power(level / TONE_BLOCK / 2) + gain_db;
    z.env_db += (d > z.env_db ? .08f : .0025f) * (d - z.env_db);      /* 12 ms, 400 ms */
    float want = z.env_db > -30 ? -.7f * (z.env_db + 30) + 8 : 8;
    if (z.env_db < -55) want = 0;                      /* noise stays where it is */
    z.night_db += .1f * (want - z.night_db);
  } else { z.night_db *= .99f; z.env_db = -60; }
  gain_db += z.night_db;
  z.tell.gain = (int)(10 * gain_db);

  /* the limiter: the gain runs straight from one block's edge to the next, and at both edges it is low enough for the block between */
  float g = gain_of_db(gain_db), slope = (g - z.before) / TONE_BLOCK, most = 0;
  int in = z.at, play = (z.at + 1) % (AHEAD + 1);
  for (int i = 0; i < TONE_BLOCK; i++) for (int c = 0; c < 2; c++) {
    float v = s[i][c] * (z.before + slope * (float)(i + 1)), m = v < 0 ? -v : v;
    z.held[in][i][c] = v;
    if (m > most) most = m;
    if (m > 1) z.tell.over++;
  }
  z.before = g;
  z.need[in] = most > CEILING ? CEILING / most : 1;
  float end = z.last + .004f * (1 - z.last);           /* back up in about a quarter of a second */
  for (int j = 0; j < AHEAD; j++) {                    /* the block that is played now, and those after it */
    float n = z.need[(play + j) % (AHEAD + 1)];
    if (j > 1) n += (float)(j - 1) * .15f;
    if (n < end) end = n;
  }
  float start = z.last, rise = (end - start) / TONE_BLOCK;
  for (int i = 0; i < TONE_BLOCK; i++) for (int c = 0; c < 2; c++) {
    float v = 32767 * bounded(z.held[play][i][c] * (start + rise * (float)i), -1, 1);
    to[2 * i + c] = (short)(v < 0 ? v - .5f : v + .5f);
  }
  z.last = end;
  z.at = play;
  int took = (int)(-10 * 2 * db_of_power(end) );
  if (took > z.tell.limit) z.tell.limit = took;
}

int tone_run(const float *from, int frames, int channels, short *to)
{
  int given = 0;
  for (int i = 0; i < frames; i++) {
    float l = from[i * channels], r = from[i * channels + channels - 1];
    if (!(l > -8 && l < 8)) l = 0;                     /* also what is not a number */
    if (!(r > -8 && r < 8)) r = 0;
    z.half[z.have][0] = l; z.half[z.have][1] = r;
    if (++z.have < TONE_BLOCK) continue;
    z.have = 0;
    block(z.half, to + 2 * given);
    given += TONE_BLOCK;
  }
  return given;
}
