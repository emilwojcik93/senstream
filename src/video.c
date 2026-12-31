/* video.c - the unit's own H.264 decoder (Renesas OpenMAX IL, libomxr_core.dll), and the pictures it makes.
 * The dealings with the decoder are from Android Auto+ (aaayd), where they run in cars. There the newest picture is shown at once;
 * here each has a time, and they wait in a short row until it comes:
 *
 *   player -> queue -> [decoder thread] -> OMX -> [picture thread]: copy -> row of pictures -> the drawing thread
 *
 * When the row is full everything before it waits. The parameter numbers and structures were read out of the unit's DLLs.
 * Structures are arrays of 32-bit words here.
 *
 * An IHU 3.0 has no such decoder. There the app's own (own.c, FFmpeg's) does it on the processor, on the decoder thread:
 *
 *   player -> queue -> [decoder thread]: own.c, copy -> row of pictures, put in order -> the drawing thread
 *
 * A 3.0 has the unit's own filters as well (graph30.c), which put the picture on the video plane behind the window. They are used first:
 *
 *   player -> queue -> [decoder thread]: waits until it is due -> graph30.c -> the plane
 *
 * That renderer shows a picture as soon as it has it, so here each is given when it is due by the sound, less what the decoder takes.
 * A decoder that has to put pictures in order holds `hold` of them back: then the picture that goes in is a later one than the one that
 * comes out, and it goes when the one that comes out is due. Should the filters fail, the film goes on with the app's own decoder. */
#include "unit.h"
#include "own.h"
#include "graph30.h"
#include "../core/jelly.h"
#include "../core/media.h"

/* ---- what is asked for ---- */
static struct { int w, h; } want, now;                 /* now: what the open decoder was opened for */
static volatile int asked, wanted;                     /* asked: counts video_start and video_stop; wanted: 1 after a start */
static lock lk;
static HANDLE work, room, state_event, filled_event;
volatile int video_state;

/* ---- the queue from the player ---- */
#define SLOTS 64                                       /* 2.5 s at 25 pictures a second */
static struct { u8 *p; u32 n, cap, ms; int key; } slot[SLOTS];
static u32 slot_in, slot_out;

/* ---- the row of pictures: `seen` is on the screen, those after it up to `made` wait ---- */
#define PICTURES 6
static struct { u8 *p; u32 ms; } row_of[PICTURES];
static u32 row_room, made, seen, any_seen, decoded, skipped, drawn;
static int pic_w, pic_h;
static volatile int picture_mode, taking;              /* taking: the picture thread has a buffer of the decoder in its hands */
#define waiting() (made - seen - 1)
static int row_full(void) { return made - seen >= PICTURES; }

/* the times of the pictures that are inside the decoder. They go in in the order of the stream and come out in the order they are shown, so
 * the next one out has the smallest */
#define INSIDE 64
static u32 inside[INSIDE];
static int insides;
static void time_in(u32 ms) { lock_in(&lk); if (insides < INSIDE) inside[insides++] = ms; lock_out(&lk); }
static u32 time_out(u32 told)                          /* told: what the decoder says, if it passes times on. Smaller ones were left out by it */
{
  int least = -1;
  u32 r = told;
  lock_in(&lk);
  for (int i = 0; i < insides; i++) if (inside[i] == told) least = i;
  if (least < 0) for (int i = 0; i < insides; i++) if (least < 0 || inside[i] < inside[least]) least = i;
  if (least >= 0) {
    int k = 0;
    r = inside[least];
    for (int i = 0; i < insides; i++) if (inside[i] > r) inside[k++] = inside[i];
    insides = k;
  }
  lock_out(&lk);
  return r;
}

/* ---- the unit's filters ---- */
static volatile int plane, on_plane;                   /* plane: they are open, the window may place the picture. on_plane: also while they are opened */
static int plane_w, plane_h, room_w = 748, room_h = 856;
static int put_x, put_y, put_w, put_h;                 /* where it was put last */
static lock place_lk;
static u32 opened, shown_then;                         /* when the filters were joined, and the pictures they had shown by then */
static volatile int marked;
#define HELD_MOST 8
static struct {
  u32 ms[HELD_MOST + 1], sample[8], given, samples, last_give, last_drawn, joins;
  int n, hold, lead8;                                  /* ms: of the pictures that are held back. lead8: eight times the decoder's ms */
} pace;
static struct { u32 ms, tick; } gave[64];
static u32 late_most, gives;

/* The film since its last whole picture. When the plane has been away (a list over the film, the small place, the reversing camera) its decoder needs all
 * of it again, and the next whole picture of the stream can be ten seconds away: so what is here goes through the decoder once more, as fast as it
 * can, and the picture is back in a second, also while the film stands. chase: how far that has come, -1: nothing to be caught up with */
#define KEPT_BYTES (12u << 20)
#define KEPT_MOST 1500
static struct { u8 *p; u32 used, n; int good; struct { u32 at, n, ms; } of[KEPT_MOST]; } kept;
static int chase = -1, was_up, open_room_w, open_room_h;
static u32 chase_at;

static void mark(int on);

int video_push(const u8 *p, u32 n, u32 ms, int key)
{
  int ok = 0;
  lock_in(&lk);
  if (!wanted) ok = 1;                                 /* nobody will see it */
  else if (slot_in - slot_out < SLOTS) {
    u32 i = slot_in % SLOTS;
    ok = 1;
    if (slot[i].cap < n) {
      u32 cap = (n + 16384) & ~16383u;
      if (slot[i].p) ihu_free(slot[i].p);
      slot[i].p = ihu_alloc(cap);
      slot[i].cap = slot[i].p ? cap : 0;
    }
    if (slot[i].cap >= n) { copy_fast(slot[i].p, p, n); slot[i].n = n; slot[i].ms = ms; slot[i].key = key; slot_in++; }
    else LOGE("[video] no memory for a picture of %u bytes", n);
  }
  lock_out(&lk);
  SetEvent(work);
  return ok;
}

enum { STATE_LOADED = 1, STATE_IDLE = 2, STATE_RUN = 3, CMD_STATE = 0 };
enum { P_VIDEO_INIT = 0x01000004, P_PORT = 0x02000001, P_FORMAT = 0x06000001, P_STORE_UNIT = 0x7F005000 };
enum { FLAG_EOS = 1, FLAG_END_OF_FRAME = 0x10, NV12 = 0x15, TRY_LATER = (int)0x80001011 };

typedef struct {                                       /* OMX_BUFFERHEADERTYPE */
  u32 size, version; u8 *data; u32 room, filled, offset; void *app, *platform, *in_private, *out_private, *mark, *mark_data;
  u32 ticks, pad, time_lo, time_hi, flags, out_port, in_port;
} omx_buffer;
typedef char buffer_check[__builtin_offsetof(omx_buffer, flags) == 0x40 && __builtin_offsetof(omx_buffer, ticks) == 0x30 ? 1 : -1];
typedef struct omx {                                   /* OMX_COMPONENTTYPE */
  u32 size, version; void *component, *app; void *get_version;
  int (*command)(struct omx *, u32, u32, void *);
  int (*get)(struct omx *, u32, void *); int (*set)(struct omx *, u32, void *);
  void *get_config, *set_config, *extension; int (*state)(struct omx *, u32 *); void *tunnel, *use;
  int (*allocate)(struct omx *, omx_buffer **, u32, void *, u32); int (*release)(struct omx *, u32, omx_buffer *);
  int (*empty)(struct omx *, omx_buffer *); int (*fill)(struct omx *, omx_buffer *);
} omx;
typedef char omx_check[__builtin_offsetof(omx, command) == 0x14 && __builtin_offsetof(omx, allocate) == 0x38 && __builtin_offsetof(omx, empty) == 0x40 ? 1 : -1];

/* ---- the decoder ---- */
static struct {
  HANDLE dll; int (*init)(void), (*deinit)(void), (*get)(omx **, const char *, void *, void *), (*release)(omx *), (*log_mode)(u32);
} lib;
static omx *dec;
static volatile u32 at_state;
static volatile int broken;                            /* errors since the last picture */
#define PORT_WORDS 24
static u32 port[2][PORT_WORDS];
static u32 first_port;
#define MOST 32
static omx_buffer *in_all[MOST], *out_all[MOST];
static omx_buffer *in_free[MOST], *out_full[64];
static volatile u32 in_put, in_got, out_put, out_got;
static u32 fed, fed_bytes, ready_told;

static int on_omx_event(omx *h, void *app, u32 event, u32 a, u32 b, void *p)
{
  (void)h; (void)app; (void)p;
  if (event == 0) { LOGD("[video] done: command %u, %u", a, b); if (a == CMD_STATE) { at_state = b; SetEvent(state_event); } }
  else if (event == 1) { LOGE("[video] the decoder reports error %x (%u)", a, b); if (a != 0x80001005u) broken++; }
  else if (event == 3) LOG("[video] the decoder has new settings for port %u (%x)", a, b);
  else LOGD("[video] decoder event %u: %x %x", event, a, b);
  return 0;
}
static int on_emptied(omx *h, void *app, omx_buffer *b) { (void)h; (void)app; lock_in(&lk); in_free[in_put++ % MOST] = b; lock_out(&lk); SetEvent(room); return 0; }
static int on_filled(omx *h, void *app, omx_buffer *b) { (void)h; (void)app; lock_in(&lk); out_full[out_put++ % 64] = b; lock_out(&lk); SetEvent(filled_event); return 0; }
static void *const callbacks[3] = { (void *)on_omx_event, (void *)on_emptied, (void *)on_filled };

static int go_to(u32 state, const char *name)
{
  ResetEvent(state_event);
  int e = dec->command(dec, CMD_STATE, state, 0);
  LOGD("[video] to state %s: %x", name, e);
  return e;
}
static int reached(u32 state, const char *name)
{
  for (u32 t = GetTickCount(); GetTickCount() - t < 2000; ) { if (at_state == state) return 1; WaitForSingleObject(state_event, 50); }
  LOGE("[video] the decoder does not reach the state %s", name);
  return 0;
}

static void show_port(const char *when, const u32 *p)
{
  LOG("[video] port %u, %s: %u buffers (at least %u) of %u bytes, %ux%u, row %d, rows %u, coding %x, colour %x", p[2], when, p[4], p[5], p[6], p[12], p[13], (int)p[14], p[15], p[19], p[20]);
}

static int shut(void)
{
  if (!dec) return 0;
  LOG("[video] closing the decoder, %u pictures were given to it, %u kB", fed, fed_bytes >> 10);
  if (at_state == STATE_RUN && !go_to(STATE_IDLE, "idle")) reached(STATE_IDLE, "idle");
  if (at_state == STATE_IDLE) go_to(STATE_LOADED, "loaded");
  lock_in(&lk); picture_mode = 0; lock_out(&lk);
  for (u32 t = GetTickCount(); taking; Sleep(1)) if (GetTickCount() - t > 1000) { LOGE("[video] the picture thread does not let go of a buffer"); break; }
  for (int i = 0; i < MOST; i++) {
    if (in_all[i]) dec->release(dec, first_port, in_all[i]);
    if (out_all[i]) dec->release(dec, first_port + 1, out_all[i]);
    in_all[i] = out_all[i] = 0;
  }
  reached(STATE_LOADED, "loaded");
  int e = lib.release(dec), f = lib.deinit ? lib.deinit() : 0;
  LOGD("[video] released: %x %x", e, f);
  dec = 0;
  return 0;
}

#define TRY(what, call) do { int e_ = (call); LOGD("[video] " what ": %x", e_); if (e_) { LOGE("[video] " what " failed: %x", e_); return 0; } } while (0)

static int open_decoder(int w, int h)
{
  u32 init[4] = { 16, 0 }, unit[4] = { 16, 0 };
  if (!lib.dll) {
    if (!(lib.dll = dll_load("libomxr_core.dll"))) return 0;      /* an IHU 3.0 has another decoder, see README.md */
    lib.init = dll_function(lib.dll, "OMX_Init"); lib.deinit = dll_function(lib.dll, "OMX_Deinit");
    lib.get = dll_function(lib.dll, "OMX_GetHandle"); lib.release = dll_function(lib.dll, "OMX_FreeHandle"); lib.log_mode = dll_function(lib.dll, "OMXR_SetLogMode");
    if (!lib.init || !lib.get || !lib.release) { lib.dll = 0; return 0; }
  }
  if (lib.log_mode) lib.log_mode(0);
  broken = 0; at_state = STATE_LOADED;
  in_put = in_got = out_put = out_got = 0; fed = fed_bytes = ready_told = 0;
  TRY("OMX_Init", lib.init());
  TRY("OMX_GetHandle", lib.get(&dec, "OMX.RENESAS.VIDEO.DECODER.H264", 0, (void *)callbacks));
  if (!dec) return 0;
  TRY("video ports", dec->get(dec, P_VIDEO_INIT, init));
  first_port = init[3];
  LOGD("[video] %u ports from %u", init[2], init[3]);
  for (u32 i = 0; i < 2; i++) {
    u32 *p = port[i];
    memset(p, 0, sizeof port[i]);
    p[0] = 0x60; p[2] = first_port + i;
    TRY("port settings", dec->get(dec, P_PORT, p));
    show_port("as it was", p);
    p[12] = (u32)w; p[13] = (u32)h;
    if (i) { p[14] = (u32)((w + 31) & ~31); p[15] = (u32)((h + 31) & ~31); p[20] = NV12; }
    TRY("port settings wanted", dec->set(dec, P_PORT, p));
  }
  u32 f[7] = { 0x1C, 0, first_port + 1, 0, 0, NV12, 0 };
  int e = dec->set(dec, P_FORMAT, f);
  LOGD("[video] output colour NV12: %x", e);
  unit[2] = first_port;
  e = dec->get(dec, P_STORE_UNIT, unit);
  if (!e) { unit[3] = 0; e = dec->set(dec, P_STORE_UNIT, unit); }
  LOGD("[video] whole pictures at a time: %x", e);
  for (u32 i = 0; i < 2; i++) { port[i][0] = 0x60; port[i][2] = first_port + i; TRY("port settings read back", dec->get(dec, P_PORT, port[i])); show_port("now", port[i]); }
  if (port[0][4] > MOST || port[1][4] > MOST || !port[0][4] || !port[1][4]) { LOGE("[video] a number of buffers that cannot be"); return 0; }

  if (go_to(STATE_IDLE, "idle")) return 0;
  for (u32 k = 0; k < 2; k++) for (u32 i = 0; i < port[k][4]; i++) {
    omx_buffer *b = 0;
    int r = dec->allocate(dec, &b, first_port + k, 0, port[k][6]);
    if (r || !b) { LOGE("[video] buffer %u of port %u: %x", i, first_port + k, r); return 0; }
    if (!i) LOGD("[video] buffers of port %u: header size %x version %x, %u bytes at %x", first_port + k, b->size, b->version, b->room, (u32)b->data);
    (k ? out_all : in_all)[i] = b;
    if (!k) { lock_in(&lk); in_free[in_put++ % MOST] = b; lock_out(&lk); }
  }
  if (!reached(STATE_IDLE, "idle")) return 0;
  if (go_to(STATE_RUN, "running") || !reached(STATE_RUN, "running")) return 0;
  lock_in(&lk); picture_mode = 1; lock_out(&lk);
  for (u32 i = 0; i < port[1][4]; i++) {
    int r = dec->fill(dec, out_all[i]);
    if (r) { LOGE("[video] giving output buffer %u: %x", i, r); return 0; }
  }
  LOG("[video] the decoder runs");
  return 1;
}

static omx_buffer *free_input(int turn)
{
  for (u32 t = GetTickCount(); GetTickCount() - t < 1000 && turn == asked; ) {
    omx_buffer *b = 0;
    lock_in(&lk); if (in_got != in_put) b = in_free[in_got++ % MOST]; if (row_full()) t = GetTickCount(); lock_out(&lk);
    if (b) return b;
    WaitForSingleObject(room, 50);
  }
  if (turn == asked) LOGE("[video] the decoder has not taken a picture for a second");
  return 0;
}

/* one picture, in pieces if it is larger than a buffer */
static int give(const u8 *p, u32 all, u32 ms, int turn)
{
  u32 at = 0;
  u64 us = (u64)ms * 1000u;
  time_in(ms);
  while (at < all) {
    omx_buffer *q = free_input(turn);
    if (!q) return 0;
    u32 n = all - at < q->room ? all - at : q->room;
    copy_fast(q->data, p + at, n);
    at += n;
    q->filled = n; q->offset = 0; q->ticks = 0;
    q->time_lo = (u32)us; q->time_hi = (u32)(us >> 32);
    q->flags = at == all ? FLAG_END_OF_FRAME : 0;
    int e;
    for (int i = 0; (e = dec->empty(dec, q)) == TRY_LATER && i < 100; i++) Sleep(5);
    if (e) {
      LOGE("[video] the decoder does not take %u bytes: %x", n, e);
      lock_in(&lk); in_free[in_put++ % MOST] = q; lock_out(&lk);
      return 0;
    }
  }
  fed++; fed_bytes += all;
  return 1;
}

/* ---- care: this decoder is shared with the car's own programs, and a unit has restarted before while an app was at it ----
 * A small file is written before it is opened, straight to the disk, and taken away when it has run for a while. Is it still there at
 * the next start, then the decoder is left alone until the user wants it all the same: no unit restarts again and again. */
static volatile int hold;
static void marker(wchar_t *w) { wsprintfW(w, L"%sdecoder.try", g_data); }
static void mark(int on)
{
  wchar_t w[320];
  DWORD put;
  if (on == marked) return;
  marked = on;
  marker(w);
  if (!on) { DeleteFileW(w); return; }
  log_flush();
  HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | 0x80000000u, 0);     /* FILE_FLAG_WRITE_THROUGH */
  if (h == INVALID_HANDLE_VALUE) return;
  WriteFile(h, "1", 1, &put, 0);
  FlushFileBuffers(h);
  CloseHandle(h);
}
void video_check(void)
{
  wchar_t w[320];
  lock_init(&place_lk);
  graph30_check();                                     /* a run that died with its picture up left the display in its mode */
  marker(w);
  if (!ihu_file_exists(w)) return;
  hold = marked = 1;
  video_state = VIDEO_HELD;
  LOGE("[video] the last run ended while the decoder was starting: it is left alone until play is pressed once more");
}
void video_dare(void) { LOG("[video] the user wants the decoder all the same"); hold = 0; video_state = VIDEO_FINE; }

/* ---- the app's own decoder ---- */
static int row_ready(u32 need);
static u32 own_n, own_sum, own_top;                    /* pictures decoded; ms for them, and the most for one */

static int units_decoder(void)                         /* 0: this unit has none, as an IHU 3.0 */
{
  static int there, told;                              /* asked again as long as it is not: it may have failed for another reason */
  if (!there) {
    HANDLE h = LoadLibraryW(L"libomxr_core.dll");
    there = h != 0;
    if (there || !told) LOG("[video] %s", there ? "the unit's decoder is used" : "this unit has no decoder that can be used: the app's own is");
    told = 1;
  }
  return there;
}

int video_can_plane(void)
{
  return !units_decoder() && ihu_file_exists(L"\\Windows\\DecoderFilterH264.dll");
}
int video_on_plane(void) { return on_plane; }
void video_plane_size(int *w, int *h) { *w = plane ? plane_w : 0; *h = plane ? plane_h : 0; }
void video_place(int x, int y, int w, int h, int aw, int ah)
{
  lock_in(&place_lk);
  if (aw >= 16 && ah >= 16) { room_w = aw; room_h = ah; }
  if (w <= 0 || h <= 0) x = y = w = h = 0;
  if (plane && (x != put_x || y != put_y || w != put_w || h != put_h)) {
    put_x = x; put_y = y; put_w = w; put_h = h;
    graph30_place(x, y, w, h);
  }
  lock_out(&place_lk);
}
int video_showing(void) { return plane && put_w && graph30_state() == G30_PICTURE; }
void video_end(void) { graph30_end(); }

void video_mark(void)                                  /* the graph's thread: the filters are about to be made anew */
{
  marked = 0; mark(1);
  opened = GetTickCount(); shown_then = graph30_shown();
}

static void shut_plane(void)
{
  look_stop();
  lock_in(&place_lk);
  plane = 0;
  graph30_place(0, 0, 0, 0);
  lock_out(&place_lk);
  if (graph30_held()) {                                /* the camera, say, has the display: the filters stay until it is given back */
    u32 t = GetTickCount();
    LOG("[video] the car has the screen: the filters are let go when it gives it back");
    while (graph30_held() && GetTickCount() - t < 60000) Sleep(50);
    LOG("[video] %s after %u ms", graph30_held() ? "it has not" : "it has", GetTickCount() - t);
  }
  LOG("[video] letting the unit's filters go: %u pictures given, %u shown, %d held back, %d ms for the decoder, at most %u ms late",
      pace.given, graph30_shown(), pace.hold, pace.lead8 / 8, late_most);
  if (!graph30_close()) LOGE("[video] one of the unit's filters does not let go");
  on_plane = 0;
}

/* The queue holds the film some seconds ahead: look.c gets its next whole picture from there, before it is shown */
static u32 looked_to;                                  /* searched up to here */
static void look_ahead(void)
{
  lock_in(&lk); u32 in = slot_in; lock_out(&lk);
  if (player_state == PLAYER_PAUSED || looked_to - slot_out > in - slot_out) looked_to = slot_out;
  for (; looked_to != in; looked_to++) { u32 i = looked_to % SLOTS; if (slot[i].key && !look_give(slot[i].p, slot[i].n, slot[i].ms)) break; }
}

/* 1: they are joined. p: a picture with the stream's settings */
static int open_plane(const u8 *p, u32 n, int turn)
{
  int r = -1;
  chase = 0; was_up = 0;                               /* catch_up gives the first pictures too, once the window has made room for them */
  if (!h264_size(p, n, &plane_w, &plane_h)) return 0;
  on_plane = 1;
  marked = 0; mark(1);
  for (u32 t = GetTickCount(); r < 0 && turn == asked && GetTickCount() - t < 5000; ) {
    lock_in(&place_lk); open_room_w = room_w; open_room_h = room_h; lock_out(&place_lk);
    if ((r = graph30_open(plane_w, plane_h, 0, plane_w, open_room_w, open_room_h)) < 0) Sleep(250);
  }
  if (r != 1) {
    if (turn == asked) LOGE("[video] the unit's filters cannot be used: %s", r < 0 ? "the car has the decoder" : graph30_error());
    if (turn == asked && r < 0) jelly_refused = 1;     /* player.c asks for a stream that the processor can do */
    graph30_close();
    mark(0); on_plane = 0;
    return 0;
  }
  memset(&pace, 0, sizeof pace);
  pace.hold = h264_reorder(p, n); if (pace.hold > HELD_MOST) pace.hold = HELD_MOST;
  pace.lead8 = 16 * 8;
  late_most = gives = 0;
  opened = GetTickCount(); shown_then = 0;
  look_start(plane_w, plane_h);
  looked_to = slot_out;
  lock_in(&place_lk); plane = 1; put_x = put_y = put_w = put_h = 0; lock_out(&place_lk);
  LOG("[video] the unit's filters and its video plane, %dx%d, %d pictures held back to put them in order", plane_w, plane_h, pace.hold);
  return 1;
}

/* how many ms the picture for `ms` has to wait before it is given */
static int plane_wait(u32 ms)
{
  u32 out = ms;
  if ((int)pace.given <= pace.hold || pace.n < pace.hold) return 0;      /* nothing can come out yet */
  for (int i = 0; i < pace.n; i++) if ((int)(pace.ms[i] - out) < 0) out = pace.ms[i];
  return (int)(out - player_ms()) - pace.lead8 / 8;
}

static void keep_film(const u8 *p, u32 n, u32 ms, int key)
{
  if (key) {
    if (!kept.p) kept.p = ihu_alloc(KEPT_BYTES);
    kept.used = kept.n = 0; kept.good = kept.p != 0;
    if (chase > 0) chase = 0;                          /* what came before it is needed no more */
  }
  if (!kept.good) return;
  if (kept.n == KEPT_MOST || kept.used + n > KEPT_BYTES) { kept.good = 0; LOG("[video] too much film since the last whole picture to keep it"); return; }
  copy_fast(kept.p + kept.used, p, n);
  kept.of[kept.n].at = kept.used; kept.of[kept.n].n = n; kept.of[kept.n++].ms = ms;
  kept.used += (n + 15) & ~15u;
}
static void forget_film(void) { if (kept.p) ihu_free(kept.p); kept.p = 0; kept.used = kept.n = 0; kept.good = 0; chase = -1; was_up = 0; }
/* the feeding thread, before each picture. 1: more of the old ones are to go in now */
static int catch_up(void)
{
  int up = graph30_state() == G30_PICTURE, there, inside = graph30_inside();
  u32 t = GetTickCount();
  lock_in(&place_lk); there = put_w > 0; lock_out(&place_lk);
  if (up) was_up = 1;
  if (!there || (was_up && !up)) {                     /* it has no place, or was taken away: from the beginning, once it can be seen */
    if (chase < 0) LOG("[video] the picture is away, the film is kept from its last whole picture on");
    was_up = 0; chase = 0; chase_at = t;
    if (!there) return 0;
  }
  if (chase < 0 || !kept.good) return 0;
  if (up || inside || !chase) chase_at = t;
  else if (t - chase_at > 300) { chase = 0; chase_at = t; }      /* none is in there and none has come out: they were thrown away, as by a second word of the car's */
  for (; chase < (int)kept.n && inside < 24; chase++, inside++) {
    graph30_tag = kept.of[chase].ms;
    graph30_give(kept.p + kept.of[chase].at, kept.of[chase].n);
  }
  if (chase == (int)kept.n && up) { chase = -1; pace.samples = 0; pace.last_give = t; if (kept.n > 30) LOG("[video] the picture is there, %u pictures were given at once", kept.n); return 0; }
  return 1;
}

static void plane_give(const u8 *p, u32 n, u32 ms, int only_kept)
{
  u32 t = GetTickCount(), tag, tick, drawn;
  if (graph30_state() == G30_PICTURE && !only_kept) {
    /* what the unit's decoder really does is measured: the pictures that are still inside when the next one goes in, */
    if (t - pace.last_give >= 25) {
      pace.sample[pace.samples++ & 7] = (u32)graph30_inside();
      if (pace.samples >= 8) {
        u32 least = HELD_MOST;
        for (int i = 0; i < 8; i++) if (pace.sample[i] < least) least = pace.sample[i];
        if ((int)least != pace.hold) { LOG("[video] the decoder holds %u pictures back, not %d", least, pace.hold); pace.hold = (int)least; }
      }
    }
    /* and, when it holds none back, the time from giving one to the renderer's having it */
    drawn = graph30_last(&tag, &tick);
    if (drawn != pace.last_drawn && !pace.hold) for (int i = 0; i < 64; i++) if (gave[i].ms == tag) {
      int d = (int)(tick - gave[i].tick);
      if (d >= 0 && d < 100) pace.lead8 += (d < 5 ? 5 : d > 60 ? 60 : d) - pace.lead8 / 8;
      break;
    }
    pace.last_drawn = drawn;
    if (player_state == PLAYER_PLAYING) { int late = (int)(player_ms() - ms); if (late > (int)late_most && !pace.hold) late_most = (u32)late; }
  }
  if (pace.n <= HELD_MOST) pace.ms[pace.n++] = ms;
  while (pace.n > pace.hold) {                         /* the earliest of them comes out now */
    int least = 0;
    for (int i = 1; i < pace.n; i++) if ((int)(pace.ms[i] - pace.ms[least]) < 0) least = i;
    pace.ms[least] = pace.ms[--pace.n];
  }
  gave[gives & 63].ms = ms; gave[gives++ & 63].tick = t;
  pace.given++; pace.last_give = t;
  if (only_kept) return;                               /* catch_up gives it, after those before it */
  graph30_tag = ms;
  graph30_give(p, n);
}

static void urgency(int priority)                      /* of this thread. Work on the processor must not hold up the window: as urgent as that, no more */
{
  static int (*set)(HANDLE, int);
  if (!set) set = dll_function(dll_load("coredll.dll"), "CeSetThreadPriority");
  if (set) set((HANDLE)(size_t)65, priority);          /* 65: GetCurrentThread() */
}

static void join(u8 *to, const u8 *u, const u8 *v, u32 n)      /* n pairs */
{
  for (; n >= 4 && !(((size_t)to | (size_t)u | (size_t)v) & 3); n -= 4, to += 8, u += 4, v += 4) {
    u32 a = *(const u32 *)u, b = *(const u32 *)v;
    ((u32 *)to)[0] = (a & 0xFF) | (b & 0xFF) << 8 | (a & 0xFF00) << 8 | (b & 0xFF00) << 16;
    ((u32 *)to)[1] = (a >> 16 & 0xFF) | (b >> 8 & 0xFF00) | (a >> 8 & 0xFF0000) | (b & 0xFF000000u);
  }
  while (n--) { *to++ = *u++; *to++ = *v++; }
}

static void left_out(void) { lock_in(&lk); decoded++; skipped++; lock_out(&lk); }

enum { OWN_LATE = 1000 };                              /* ms behind at which pictures are left out up to the next whole one: before the queue (SLOTS) is full and the sound waits for it */

/* 1: done, or not needed; 0: broken, on from a picture that needs no other; 2: too far behind, on from a picture that needs no other */
static int own_give(const u8 *p, u32 n, u32 ms, int turn)
{
  static int cost;                                     /* ms that a picture has taken lately */
  own_picture o;
  int behind = player_state == PLAYER_PLAYING ? (int)(player_ms() - ms) : 0, r;
  u32 t = GetTickCount(), w, h;
  if (player_state == PLAYER_PLAYING) {
    if (behind + cost > 0 && own_spare(p, n)) { left_out(); return 1; }      /* it would come too late, and no other picture needs it */
    if (behind > OWN_LATE && !own_whole(p, n)) { left_out(); return 2; }     /* leaving those out was not enough */
    own_quick(behind + 2 * cost > 0);
  } else own_quick(0);
  r = own_decode(p, n, &o);
  t = GetTickCount() - t;
  cost = (cost * 7 + (int)t) / 8;
  own_sum += t; if (t > own_top) own_top = t;
  if (++own_n == 300) { LOG("[video] own decoder: %u ms for a picture on average, %u at most", own_sum / 300, own_top); own_n = own_sum = own_top = 0; }
  if (r <= 0) return r + 1;
  w = (u32)o.w & ~1u; h = (u32)o.h & ~1u;
  if (!row_ready(w * h * 3 / 2)) return 1;
  for (;;) {                                           /* until there is a place in the row */
    lock_in(&lk); int full = row_full(); lock_out(&lk);
    if (!full) break;
    if (turn != asked) return 1;
    Sleep(4);
  }
  u8 *to = row_of[made % PICTURES].p;
  for (u32 i = 0; i < h; i++, to += w) copy_fast(to, o.y + (int)i * o.y_row, w);
  for (u32 i = 0; i < h / 2; i++, to += w) join(to, o.u + (int)i * o.uv_row, o.v + (int)i * o.uv_row, w / 2);
  lock_in(&lk);
  if (turn == asked) {
    decoded++;
    if (any_seen && (int)(ms - row_of[seen % PICTURES].ms) <= 0) skipped++;      /* a later one is on the screen already */
    else {
      u32 i = made++;
      pic_w = (int)w; pic_h = (int)h; row_of[i % PICTURES].ms = ms;
      for (; i - 1 != seen && (int)(row_of[(i - 1) % PICTURES].ms - ms) > 0; i--) {      /* they come in the order of the stream: into its place among those that wait */
        u8 *q = row_of[i % PICTURES].p;
        row_of[i % PICTURES] = row_of[(i - 1) % PICTURES];
        row_of[(i - 1) % PICTURES].p = q; row_of[(i - 1) % PICTURES].ms = ms;
      }
    }
  }
  lock_out(&lk);
  return 1;
}

/* ---- the thread that feeds the decoder ---- */
static DWORD decoder(void *unused)
{
  int turn = 0, open = 0, bad = 0, again = 0, own = 0, gate = 0;      /* open: 1 it runs, 2 the app's own does, 3 the unit's filters do, -1 it does not work. gate: 1 on from a picture that needs no other */
  int no_plane = 0;                                    /* the filters have failed for this film */
  u32 before = 0;
  (void)unused;
  touch_stack(OWN_STACK_PAGES);
  for (;;) {
    WaitForSingleObject(work, 250);
    if (turn != asked) {
      turn = asked;
      if (open == 3) shut_plane();
      forget_film();
      shut();
      no_plane = 0;
      if (own) { LOG("[video] own decoder closed, it had %u kB at most", own_most() >> 10); own_close(); own = 0; }
      if (!hold) mark(0);
      open = bad = again = 0;
    }
    if (open == 1 && marked && decoded - before >= 30 && GetTickCount() - opened > 5000) mark(0);
    if (open == 1 && fed >= 10 && decoded == before && GetTickCount() - opened > 6000) {
      LOGE("[video] %u pictures went in and none has come out", fed);
      open = -1; video_state = VIDEO_BROKEN; shut(); mark(0);
    }
    while (wanted && turn == asked) {
      u32 i, have;
      int busy = open == 3 && graph30_state() != G30_FAILED && graph30_state() != G30_HUNG && catch_up();
      if (open == 3) {                                 /* another size of the picture: the renderer's is fixed, so the filters are joined anew */
        lock_in(&place_lk); int other = put_w > 0 && (room_w != open_room_w || room_h != open_room_h); lock_out(&place_lk);
        if (other) {
          LOG("[video] the picture gets another size");
          shut_plane();
          if (!kept.good) { mark(0); open = 0; }       /* from the next whole picture on */
          else if (!open_plane(kept.p + kept.of[0].at, kept.of[0].n, turn)) { no_plane = 1; open = 0; }
          continue;
        }
      }
      lock_in(&lk); have = slot_in - slot_out; i = slot_out % SLOTS; lock_out(&lk);
      if (!have) { if (!busy) break; Sleep(5); continue; }
      /* the slot is ours until slot_out moves on */
      if (!open && slot[i].key && !hold && !no_plane && !jelly_refused && g_set.hardware && video_can_plane()) {
        if (open_plane(slot[i].p, slot[i].n, turn)) open = 3; else no_plane = 1;
        continue;
      }
      if (open == 3) {
        int s = graph30_state(), w, h;
        if (s == G30_FAILED || s == G30_HUNG) {
          LOGE("[video] the unit's filters: %s. The app's own decoder goes on from the next whole picture", graph30_error());
          shut_plane(); mark(0); no_plane = 1; open = 0;
          continue;
        }
        if (slot[i].key && h264_size(slot[i].p, slot[i].n, &w, &h) && (w != plane_w || h != plane_h)) {
          LOG("[video] the stream is %dx%d from here on", w, h);
          shut_plane(); open = 0;
          continue;
        }
        if (marked && GetTickCount() - opened > 5000 && (graph30_shown() - shown_then >= 30 || graph30_idle())) mark(0);
        look_ahead();
        int wait = plane_wait(slot[i].ms);
        if (wait > 0) { Sleep(busy && wait > 5 ? 5 : wait < 10 ? (u32)wait : 10); continue; }
        keep_film(slot[i].p, slot[i].n, slot[i].ms, slot[i].key);
        plane_give(slot[i].p, slot[i].n, slot[i].ms, chase >= 0 && kept.good);
        lock_in(&lk); if (turn == asked) slot_out++; lock_out(&lk);
        continue;
      }
      if (!open && slot[i].key && !units_decoder()) {
        if (!look_free()) { Sleep(10); continue; }
        urgency(251);
        own = own_open(); open = own ? 2 : -1; gate = 1;
        if (own) LOG("[video] own decoder"); else { LOGE("[video] no memory for the app's own decoder"); own_close(); video_state = VIDEO_BROKEN; }
      }
      if (open == 2) {
        if (gate && own_whole(slot[i].p, slot[i].n)) gate = 0;
        int r = 1;
        if (gate) left_out();
        else if ((r = own_give(slot[i].p, slot[i].n, slot[i].ms, turn)) == 2) { LOG("[video] too far behind: on from the next whole picture"); gate = 1; }
        else if (r) bad = 0;
        else {
          LOG("[video] a picture that cannot be decoded: on from the next whole one");
          left_out(); gate = 1;
          if (++bad > 5) { LOGE("[video] the app's own decoder fails again and again"); own_close(); own = 0; open = -1; video_state = VIDEO_BROKEN; }
        }
        lock_in(&lk); if (turn == asked) slot_out++; lock_out(&lk);
        continue;
      }
      if (!open && slot[i].key && !hold) {
        lock_in(&lk); now = want; insides = 0; lock_out(&lk);
        marked = 0; mark(1);
        opened = GetTickCount(); before = decoded;
        open = open_decoder(now.w, now.h) ? 1 : -1;
        if (open < 0) { LOGE("[video] there will be no picture"); video_state = VIDEO_BROKEN; shut(); mark(0); }
      }
      if (open > 0) {
        if (fed < 3) { char h[80]; LOGD("[video] picture %u, %u bytes, time %u: %s", fed, slot[i].n, slot[i].ms, hex_text(h, sizeof h, slot[i].p, slot[i].n, 16)); }
        if (give(slot[i].p, slot[i].n, slot[i].ms, turn)) bad = 0; else if (turn == asked) bad++;
        if (bad > 3 || broken > 20) {
          shut(); bad = 0;
          if (++again > 5) { LOGE("[video] the decoder fails again and again"); open = -1; video_state = VIDEO_BROKEN; mark(0); }
          else { LOGE("[video] the decoder is started anew, at the next picture that allows it"); open = 0; }
        }
      }
      lock_in(&lk); if (turn == asked) slot_out++; lock_out(&lk);
      if (open > 0 && marked && decoded - before >= 30 && GetTickCount() - opened > 5000) mark(0);
    }
  }
  return 0;
}

/* ---- the thread that takes the pictures ---- */
static int row_ready(u32 need)
{
  static u8 *old[PICTURES];                            /* the row before this one: one of its pictures may be on its way to the screen */
  u8 *p[PICTURES];
  int i;
  if (row_room >= need) return 1;
  for (i = 0; i < PICTURES; i++) { ihu_free(old[i]); old[i] = 0; }      /* the one before that is not */
  for (i = 0; i < PICTURES; i++) if (!(p[i] = ihu_alloc(need))) break;
  if (i < PICTURES) {
    while (i) ihu_free(p[--i]);
    LOGE("[video] no memory for pictures");
    return 0;
  }
  lock_in(&lk);
  any_seen = 0; seen = made - 1; row_room = need;
  for (i = 0; i < PICTURES; i++) { old[i] = row_of[i].p; row_of[i].p = p[i]; }
  lock_out(&lk);
  return 1;
}

static void keep(const omx_buffer *b)
{
  const u32 *p = port[1];
  u32 line = p[14], lines = p[15] ? p[15] : p[13], w = (u32)now.w, h = (u32)now.h, need = w * h * 3 / 2, t = GetTickCount();
  static u32 most, sum, count;
  if (!line) line = (w + 31) & ~31u;
  if (b->room && line * lines + line * h / 2 > b->room) { LOGE("[video] a picture smaller than it should be: %u bytes, row %u, rows %u", b->room, line, lines); return; }
  if (!row_ready(need)) return;
  for (;;) {                                           /* until there is a place in the row */
    lock_in(&lk); int full = row_full(); lock_out(&lk);
    if (!full) break;
    if (!picture_mode) return;
    Sleep(4);
  }
  const u8 *y = b->data + b->offset, *uv = y + line * lines;
  u8 *o = row_of[made % PICTURES].p;
  t = GetTickCount();
  for (u32 i = 0; i < h; i++, y += line, o += w) copy_fast(o, y, w);
  for (u32 i = 0; i < h / 2; i++, uv += line, o += w) copy_fast(o, uv, w);
  t = GetTickCount() - t;
  u32 ms = time_out((u32)(((u64)b->time_hi << 32 | b->time_lo) >> 3) / 125u);
  lock_in(&lk);
  if (picture_mode) { pic_w = (int)w; pic_h = (int)h; row_of[made % PICTURES].ms = ms; made++; decoded++; }
  lock_out(&lk);
  if (t > most) most = t;
  sum += t;
  if (++count == 300) { LOGD("[video] taking a picture over: %u ms on average, %u at most", sum / 300, most); count = sum = most = 0; }
}

static DWORD taker(void *unused)
{
  (void)unused;
  touch_stack(8);
  for (;;) {
    WaitForSingleObject(filled_event, 250);
    for (;;) {
      omx_buffer *b = 0;
      int run;
      lock_in(&lk); run = picture_mode; if (out_got != out_put) b = out_full[out_got++ % 64]; taking = b && run; lock_out(&lk);
      if (!b) break;
      if (!run) continue;
      if (b->filled) {
        if (!ready_told) { ready_told = 1; LOG("[video] the first picture has come out: %u bytes, flags %x, time %u %u us", b->filled, b->flags, b->time_hi, b->time_lo); }
        broken = 0;                                    /* it copes */
        keep(b);
      } else LOGD("[video] an empty buffer has come out, flags %x", b->flags);
      b->filled = 0; b->offset = 0; b->flags = 0;
      int e = picture_mode ? dec->fill(dec, b) : 0;
      if (e && picture_mode) LOGE("[video] giving an output buffer back: %x", e);
      taking = 0;
    }
  }
  return 0;
}

/* ---- for the drawing thread and the player ---- */
int video_ready(void)
{
  int r = 0;
  if (!work) return 0;
  lock_in(&lk); r = (int)waiting(); lock_out(&lk);
  if (plane) { lock_in(&lk); r = graph30_shown() || GetTickCount() - opened > 1500 ? (int)(slot_in - slot_out) : 0; lock_out(&lk); }      /* begins with the first picture up, if it comes up */
  return r;
}
int video_due(u32 ms)
{
  int r = 0;
  if (!work) return 0;
  lock_in(&lk); r = waiting() && (!any_seen || (int)(row_of[(seen + 1) % PICTURES].ms - ms) <= 0); lock_out(&lk);
  return r;
}

const u8 *video_take(u32 ms, const u8 **uv, int *w, int *h, int *fresh)
{
  const u8 *r = 0;
  *fresh = 0;
  if (!work || !wanted) return 0;                      /* also a picture that was still on its way when it ended */
  lock_in(&lk);
  for (int steps = 0; waiting() && (!any_seen || (int)(row_of[(seen + 1) % PICTURES].ms - ms) <= 0); steps++) { seen++; any_seen = 1; *fresh = 1; if (steps) skipped++; }
  drawn += (u32)*fresh;
  if (any_seen) { r = row_of[seen % PICTURES].p; *w = pic_w; *h = pic_h; *uv = r + pic_w * pic_h; }
  lock_out(&lk);
  return r;
}
u32 video_drawn(void) { return plane ? graph30_shown() : drawn; }
void video_counts(u32 *shown, u32 *left_out)
{
  *shown = plane ? graph30_shown() : decoded - skipped;
  *left_out = plane ? 0 : skipped;
}

void video_start(int w, int h)
{
  if (!work) {
    lock_init(&lk);
    made = 1;
    room = CreateEventW(0, 0, 0, 0); state_event = CreateEventW(0, 0, 0, 0); filled_event = CreateEventW(0, 0, 0, 0); work = CreateEventW(0, 0, 0, 0);
    thread_start("decoder", decoder, 0, 256 * 1024, 246);
    thread_start("pictures", taker, 0, 128 * 1024, 246);
  }
  LOG("[video] a stream of %dx%d", w, h);
  lock_in(&lk);
  want.w = w; want.h = h;
  slot_out = slot_in; seen = made - 1; any_seen = 0; decoded = skipped = 0; wanted = 1; asked++;
  lock_out(&lk);
  if (!hold) video_state = VIDEO_FINE;
  SetEvent(work);
}

void video_stop(void)
{
  if (!work || !wanted) return;
  lock_in(&lk); wanted = 0; asked++; slot_out = slot_in; seen = made - 1; any_seen = 0; lock_out(&lk);
  SetEvent(work);
}
