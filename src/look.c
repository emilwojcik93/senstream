/* look.c - the colours of the film for core/glow.c.
 *
 * With the app's own decoder, or an IHU 3.2's, the pictures are in the app's memory: look_drawn reads some places of them.
 *
 * On an IHU 3.0's video plane they are not: the unit's decoder hands the renderer an address (graph30.c). Whether that is memory which this
 * program can read, and where the colours lie in it, nobody has found out yet. So it is tried, with care: the memory is asked for first
 * (VirtualQuery, ReadProcessMemory), and what is read is compared with the same picture made by the app's own decoder. Only if both are the same is it
 * believed. That decoder needs a whole picture to begin with (a key picture, every few seconds), so:
 *
 *   READ_ALL    light and colours are read from the unit's pictures, ten times a second
 *   READ_LIGHT  only the light is; the colours are those of the last key picture
 *   READ_NOT    neither is, as in the one car with a 3.0 that was looked at. Then the whole pictures are decoded once more, by the app's
 *               own decoder on a thread that waits for all others. Each other picture needs all before it: that is every picture, which
 *               took 54 to 268 ms each in the car, where the navigation map then lost pictures. After a picture that took t ms the decoder
 *               rests 6 t, so it has at most a seventh of one core. A whole picture is taken from video.c's queue some seconds before it is
 *               shown. Its colours are kept with its time in the film, and the light moves to them so that they are there with it */
#include "unit.h"
#include "own.h"
#include "graph30.h"
#include "../core/glow.h"
#include "../core/media.h"

enum { READ_TRYING, READ_ALL, READ_LIGHT, READ_NOT };
enum { ROW = 2048, EVERY = 100, KEY_MOST = 1 << 20, RESTS = 6, TELL_MS = 10000, AHEAD = 4, MOVE_MS = 800, PLACES = 7, TRIES = 5 };
static volatile int reads, running, used;              /* used: the thread has the app's own decoder */
static int pic_w, pic_h;
static volatile u32 key_ms;                            /* the whole picture that both decoders are compared by */
static HANDLE wake, thread;
static int rows_to[PLACES], place, turned;             /* rows from the light to the colours; which of them it is; turned: v comes before u */
static struct { glow_cells c; u8 u[PLACES][GLOW_CELLS], v[PLACES][GLOW_CELLS]; int has[PLACES]; } sample; static volatile int sampled;      /* 0 no, 1 wanted, 2 there, -1: it cannot be read */
static glow_cells last_key, now_c, from_c;             /* now_c: the colours at this time of the film */
static int tries;

static volatile u32 looked, spent;                    /* pictures looked at, and ms of the second decoder, since the last line about it */
static void tell(void)
{
  static u32 told;
  u32 t = GetTickCount(), gone = t - told;
  if (gone < TELL_MS) return;
  if (looked && told) LOG("[look] last %u s: %u pictures looked at, their decoding took %u %% of one core", gone / 1000, looked, spent * 100 / gone);
  told = t; looked = spent = 0;
}

/* ---- pictures in the app's own memory: the drawing thread ---- */
void look_drawn(const u8 *y, const u8 *uv, int w, int h)
{
  static u32 at;
  static glow_cells c;
  u32 t = GetTickCount();
  if (!glow_wanted || t - at < EVERY) return;
  at = t;
  looked++; tell();
  glow_source s = { y, uv, uv + 1, w, w, 2, w, h };
  glow_bars(&s, t); glow_measure(&s, &c); glow_give(&c);
}

/* ---- the unit's pictures ---- */
static struct { u32 at, bytes; } good[32]; static int goods;                 /* addresses that can be read, of the filters that are joined now */
typedef struct { u32 base, whole, whole_protect, bytes, state, protect, type; } region;
static int readable(u32 at, u32 bytes)                 /* asked only for places that are new */
{
  static u32 (*ask)(const void *, region *, u32);
  static int (*copy)(HANDLE, const void *, void *, u32, u32 *);
  static int looked, told;
  int known = -1;
  for (int i = 0; i < goods; i++) if (good[i].at == at) { if (good[i].bytes >= bytes) return 1; known = i; }      /* as far as it was looked at, no further */
  if (!looked) { HANDLE d = dll_load("coredll.dll"); looked = 1; ask = dll_function(d, "VirtualQuery"); copy = dll_function(d, "ReadProcessMemory"); }
  region r = { 0 };
  u32 got = 0, probe[4];
  int ok = ask && copy && at >= 0x10000 && at < 0x7FF00000 && ask((const void *)(size_t)at, &r, sizeof r) >= sizeof r;
  int fits = ok && r.state == 0x1000 && (r.protect & 0x66) && !(r.protect & 0x101) && r.base + r.bytes >= at + bytes && r.base + r.bytes > r.base;
  if (fits) for (u32 k = 0; k < 9 && fits; k++) fits = copy((HANDLE)(size_t)66 /* GetCurrentProcess() */, (const void *)(size_t)(at + (bytes - 16) / 8 * k), probe, 16, &got) && got == 16;
  if (told++ < 4 || !fits) LOG("[look] a picture of the unit's decoder is at %x: %s; memory from %x, %u bytes, state %x, protection %x, type %x", at, fits ? "it can be read" : ok ? "it cannot be read" : "no memory of this program", r.base, r.bytes, r.state, r.protect, r.type);
  if (fits && known >= 0) good[known].bytes = bytes; else if (fits && goods < 32) { good[goods].at = at; good[goods++].bytes = bytes; }
  return fits;
}
static glow_source unit_picture(u32 at, int rows)
{
  const u8 *y = (const u8 *)(size_t)at, *c = y + (u32)rows * ROW;
  glow_source s = { y, c + turned, c + !turned, ROW, ROW, 2, pic_w, pic_h };
  return s;
}
/* on the filter's thread, between decoder and renderer: short, and it never waits */
static void on_picture(u32 at, unsigned tag)
{
  static u32 before;
  static glow_cells c;
  static unsigned joins;
  u32 t = GetTickCount();
  if (joins != graph30_joins()) { joins = graph30_joins(); goods = 0; }      /* the filters were made anew: their memory may be elsewhere, and the old one gone */
  if (!running || !glow_wanted || reads == READ_NOT) return;
  if (sampled == 1 && tag == key_ms) {                 /* this is the one that is decoded here as well */
    if (!readable(at, (u32)pic_h * ROW)) { sampled = -1; return; }
    turned = 0;
    glow_source s = unit_picture(at, 0);
    glow_measure_y(&s, sample.c.y);
    for (int i = 0; i < PLACES; i++) {
      sample.has[i] = readable(at, (u32)(rows_to[i] + pic_h / 2) * ROW);
      if (sample.has[i]) { s = unit_picture(at, rows_to[i]); glow_measure_uv(&s, sample.u[i], sample.v[i]); }
    }
    __atomic_store_n(&sampled, 2, __ATOMIC_RELEASE);
    return;
  }
  if ((reads != READ_ALL && reads != READ_LIGHT) || t - before < EVERY) return;
  before = t;
  if (!readable(at, (u32)(reads == READ_ALL ? rows_to[place] + pic_h / 2 : pic_h) * ROW)) return;
  glow_source s = unit_picture(at, rows_to[place]);
  looked++;
  glow_bars(&s, t);
  glow_measure_y(&s, c.y);
  if (reads == READ_ALL) glow_measure_uv(&s, c.u, c.v);
  else {                                               /* another scene than that of the key picture: its colours would be wrong */
    int apart = 0;
    for (int i = 0; i < GLOW_CELLS; i++) apart += c.y[i] > now_c.y[i] ? c.y[i] - now_c.y[i] : now_c.y[i] - c.y[i];
    int far = apart > 25 * GLOW_CELLS;
    for (int i = 0; i < GLOW_CELLS; i++) { int u = now_c.u[i] - 128, v = now_c.v[i] - 128; c.u[i] = (u8)(128 + (far ? u / 3 : u)); c.v[i] = (u8)(128 + (far ? v / 3 : v)); }
  }
  glow_give(&c);
}

/* the same picture, made here and read there */
static int apart10(const u8 *a, const u8 *b) { int d = 0; for (int i = 0; i < GLOW_CELLS; i++) d += a[i] > b[i] ? a[i] - b[i] : b[i] - a[i]; return d * 10 / GLOW_CELLS; }
static int spread(const u8 *a) { int least = 255, most = 0; for (int i = 0; i < GLOW_CELLS; i++) { if (a[i] < least) least = a[i]; if (a[i] > most) most = a[i]; } return most - least; }
static void compare(void)
{
  enum { SAME = 30 };                                  /* tenths: a cell may be off by 3 of 255 */
  if (reads != READ_TRYING && reads != READ_LIGHT) return;
  int s = __atomic_load_n(&sampled, __ATOMIC_ACQUIRE);
  if (!running || s == 1) return;
  if (s < 0) { reads = READ_NOT; LOG("[look] its whole pictures are decoded here once more, for the colours"); return; }
  if (spread(last_key.y) < 40) return;                 /* a picture of one shade fits everything */
  int light = apart10(last_key.y, sample.c.y), best = -1, best_by = 9999, best_turned = 0;
  if (light > SAME) {
    LOG("[look] what is there is not the picture: %d tenths apart", light);
    if (++tries >= TRIES) { reads = READ_NOT; LOG("[look] its whole pictures are decoded here once more, for the colours"); }
    return;
  }
  for (int i = 0; i < PLACES; i++) for (int o = 0; o < 2; o++) {
    if (!sample.has[i]) continue;
    int by = apart10(last_key.u, o ? sample.v[i] : sample.u[i]) + apart10(last_key.v, o ? sample.u[i] : sample.v[i]);
    if (by < best_by) { best_by = by; best = i; best_turned = o; }
  }
  int colourful = spread(last_key.u) + spread(last_key.v) >= 24;
  LOG("[look] the unit's picture can be read: light %d tenths apart, colours at best %d, %d rows on, order %s", light, best_by, best < 0 ? 0 : rows_to[best], best_turned ? "vu" : "uv");
  if (best >= 0 && best_by <= SAME && colourful) { place = best; turned = best_turned; __atomic_store_n(&reads, READ_ALL, __ATOMIC_RELEASE); LOG("[look] the colours follow the film"); }
  else { reads = READ_LIGHT; if (colourful && ++tries >= TRIES) LOG("[look] where its colours are is not known: only the light follows the film"); }
}

/* the whole picture on its way to the second decoder. The feeding thread fills the bag while `waits` is 0, this file's own empties it */
static u8 *bag;
static volatile u32 waits;                             /* its bytes; 0: none */
static u32 waits_ms;
static volatile u32 rest_till;                         /* the second decoder takes nothing before this tick */
/* the colours of the whole pictures that are still to come, in the film's order */
static struct { glow_cells c; u32 ms; } next[AHEAD];
static volatile int nexts, comparing;                  /* comparing: last_key waits for the unit to decode that picture too */
static int moving, fresh;                              /* fresh: nothing of this stream has been given yet */
static u32 begun;
static volatile int anew;                              /* a new stream: what is ready is for the look thread to drop, it may be using it */
static void drop_next(void) { nexts = 0; moving = comparing = 0; }
/* by the film's clock: the colours of a picture are reached when it is shown, on an even way that begins MOVE_MS before */
static void move(void)
{
  if (!nexts) return;
  u32 t = player_ms();
  if (!moving) {
    if ((int)(t + MOVE_MS - next[0].ms) < 0) return;
    from_c = fresh ? next[0].c : now_c; begun = t; moving = 1;
  }
  int span = (int)(next[0].ms - begun), gone = (int)(t - begun);
  if (span < 300) span = 300;                          /* it was ready too late: a short way, no jump */
  int k = gone >= span ? 256 : gone <= 0 ? 0 : gone * 256 / span;
  const u8 *a = (const u8 *)&from_c, *b = (const u8 *)&next[0].c;
  for (u32 i = 0; i < sizeof now_c; i++) ((u8 *)&now_c)[i] = (u8)(a[i] + (b[i] - a[i]) * k / 256);
  if (reads != READ_LIGHT) glow_give(&now_c);
  if (k < 256) return;
  moving = fresh = 0;
  for (int i = 1; i < nexts; i++) next[i - 1] = next[i];
  nexts--;
}

static DWORD keys(void *unused)
{
  static own_picture o;
  static u32 took, count;
  (void)unused;
  touch_stack(OWN_STACK_PAGES);
  for (;;) {
    if (!__atomic_load_n(&waits, __ATOMIC_ACQUIRE)) WaitForSingleObject(wake, nexts ? 66 : 250);
    if (used && (!running || reads == READ_ALL)) {
      own_close(); LOG("[look] the second decoder is closed, %u pictures at %u ms", count, count ? took / count : 0);
      count = took = 0; drop_next(); __atomic_store_n(&used, 0, __ATOMIC_RELEASE);
    }
    u32 n = __atomic_load_n(&waits, __ATOMIC_ACQUIRE);    /* before `anew`: a picture of the new stream comes after it */
    if (__atomic_exchange_n(&anew, 0, __ATOMIC_ACQ_REL)) { drop_next(); fresh = 1; }
    if (running) {
      tell();
      if (player_state == PLAYER_PAUSED) drop_next();  /* video.c gives them again when it goes on */
      if (comparing && sampled != 1) { compare(); comparing = 0; }
      else if (comparing && (int)(player_ms() - key_ms) > 1000) comparing = sampled = 0;      /* the unit's one did not come by */
      move();
    }
    if (!n) continue;
    if (running && reads != READ_ALL) {
      used = 1;
      if (!running) continue;                          /* look_stop has come between: the next turn lets go */
      u32 t = GetTickCount();
      if (!count) own_open();
      own_quick(reads == READ_TRYING ? 0 : 2);         /* without the loop filter where nothing is compared with it: the cells are means */
      int r = own_decode(bag, n, &o);
      u32 now = GetTickCount();
      took += now - t; spent += now - t; looked++; count++;
      rest_till = now + RESTS * (now - t);
      if (r > 0 && nexts < AHEAD) {
        glow_source s = { o.y, o.u, o.v, o.y_row, o.uv_row, 1, o.w, o.h };
        if (reads != READ_LIGHT) glow_bars(&s, now);
        glow_measure(&s, &last_key);
        next[nexts].c = last_key; next[nexts].ms = waits_ms; nexts++;
        comparing = waits_ms == key_ms && sampled;
      }
    }
    __atomic_store_n(&waits, 0, __ATOMIC_RELEASE);
  }
  return 0;
}

/* ---- video.c, on its decoder thread ---- */
void look_start(int w, int h)
{
  static const short MORE[PLACES] = { 0, 16, 32, 0, 0, 0, 0 };
  if (!wake) {
    wake = CreateEventW(0, 0, 0, 0);
    rest_till = GetTickCount();
    thread = thread_start("look", keys, 0, 256 * 1024, 255);      /* the lowest: only when nothing else has to be done */
  }
  goods = 0;
  __atomic_store_n(&anew, 1, __ATOMIC_RELEASE);
  memset(&now_c, 128, sizeof now_c);
  pic_w = w; pic_h = h; reads = READ_TRYING; tries = 0; sampled = 0; place = 0;
  for (int i = 0; i < 3; i++) { int a = MORE[i] ? MORE[i] : 1; rows_to[i] = (h + a - 1) / a * a; }
  rows_to[3] = 1088; rows_to[4] = 1080; rows_to[5] = 1024; rows_to[6] = 1152;
  running = 1;
  graph30_look = on_picture;
}
/* a whole picture that is still to be shown. 1: done with it; 0: not now, ask again */
int look_give(const u8 *p, u32 n, u32 ms)
{
  if (!running || glow_wanted < 2 || reads == READ_ALL || n > KEY_MOST) return 1;      /* the bars alone are not worth it: nothing is drawn over the plane */
  if (player_state == PLAYER_PAUSED || comparing || nexts >= AHEAD || __atomic_load_n(&waits, __ATOMIC_ACQUIRE) || (int)(GetTickCount() - rest_till) < 0) return 0;
  if (!bag && !(bag = ihu_alloc(KEY_MOST))) return 1;
  copy_fast(bag, p, n);
  if (reads != READ_NOT) { key_ms = ms; sampled = 1; }
  waits_ms = ms;
  __atomic_store_n(&waits, n, __ATOMIC_RELEASE);
  SetEvent(wake);
  return 1;
}
int look_free(void) { return !__atomic_load_n(&used, __ATOMIC_ACQUIRE) && !__atomic_load_n(&waits, __ATOMIC_ACQUIRE); }      /* 1: the app's own decoder can be used by another */
void look_stop(void)                                   /* the unit's filters are let go */
{
  static int (*set)(HANDLE, int);
  if (!running) return;
  graph30_look = 0; running = 0;
  if (!set) set = dll_function(dll_load("coredll.dll"), "CeSetThreadPriority");
  if (set) set(thread, 246);                           /* it has to end what it does, and now others wait for it */
  for (u32 t = GetTickCount(); !look_free() && GetTickCount() - t < 3000; ) { SetEvent(wake); Sleep(5); }
  if (set) set(thread, 255);
  if (!look_free()) LOGE("[look] the second decoder is still at work: the app's own waits for it");
}
