/* fake_plane.c - stands in for graph30.c in a build made with --fake-plane, for the emulator only. It takes the pictures and "shows" them in the
 * order of their numbers (the time of each), 20 ms after the one that lets them out has been given: a decoder that holds \UH1\hold pictures back.
 * \UH1\memory: decoded pictures for graph30_look, one for every 25th of the film, each beginning at a multiple of 16: how many, the bytes of one, then they.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "../src/unit.h"
#include "../src/graph30.h"
#include <ihu/ihu.h>
#define MOST 64
volatile unsigned graph30_tag;
void (*volatile graph30_look)(unsigned at, unsigned tag);
static const unsigned *memory; static unsigned first_tag;
static void look(unsigned tag)
{
  if (!graph30_look || !memory) return;
  unsigned i = (tag - first_tag) / 1000;
  graph30_look((unsigned)(size_t)memory + 16 + (i < memory[0] ? i : memory[0] - 1) * memory[1], tag);
}
static int state, placed, lit, need_key, covered, keep, dropped, fed;
static unsigned held[MOST], out_tag[MOST], out_due[MOST], shown, last_tag, last_tick;
static int n, outs;
static int there(const wchar_t *name) { return ihu_file_exists(name); }
static void step(void)
{
  while (state && placed && !covered && outs && (int)(GetTickCount() - out_due[0]) >= 0) {
    last_tag = out_tag[0]; last_tick = out_due[0]; if (!shown++) first_tag = last_tag; lit = 1;
    look(last_tag);
    if (state == G30_READY) state = G30_PICTURE;
    LOG("[fake] shows %u at %u", last_tag, last_tick);
    outs--;
    for (int i = 0; i < outs; i++) { out_tag[i] = out_tag[i + 1]; out_due[i] = out_due[i + 1]; }
  }
}
int graph30_open(int w, int h, int from, int wide, int pw, int ph)
{
  wchar_t at[320];
  wsprintfW(at, L"%sdecoder.try", g_data);
  LOG("[fake] open %dx%d %d %d for %dx%d, marker %d", w, h, from, wide, pw, ph, there(at));
  if (there(L"\\UH1\\car")) return -1;
  if (there(L"\\UH1\\refuse")) return 0;
  keep = 0;
  DWORD size = 0;
  if (!memory && there(L"\\UH1\\memory")) memory = (const unsigned *)ihu_read_file(L"\\UH1\\memory", &size);
  char *t = there(L"\\UH1\\hold") ? ihu_read_file(L"\\UH1\\hold", &size) : 0;
  if (t) { if (size) keep = t[0] - '0'; ihu_free(t); }
  n = outs = fed = dropped = lit = 0; shown = 0; need_key = 1; state = G30_READY;
  return 1;
}
void graph30_give(const u8 *p, u32 len)
{
  int pic = 0, idr = 0;
  for (u32 i = 0; i + 3 < len; i++) if (!p[i] && !p[i + 1] && p[i + 2] == 1) { int t = p[i + 3] & 31; if (t == 1 || t == 5) pic = 1; if (t == 5) idr = 1; }
  if (!pic || !state) return;
  step();
  if (need_key && !idr) { dropped++; return; }
  need_key = 0; fed++;
  if (n < MOST) held[n++] = graph30_tag;
  while (n > keep) {
    int least = 0;
    for (int i = 1; i < n; i++) if ((int)(held[i] - held[least]) < 0) least = i;
    if (outs < MOST) { out_tag[outs] = held[least]; out_due[outs] = GetTickCount() + 20; outs++; }
    held[least] = held[--n];
  }
}
static void hidden(void) { if (lit) { need_key = 1; n = outs = 0; } if (state == G30_PICTURE) state = G30_READY; }
int graph30_close(void) { step(); if (state) LOG("[fake] close: %d given, %u shown, %d dropped", fed, shown, dropped); state = G30_NONE; placed = 0; return 1; }
int graph30_state(void) { step(); if (there(L"\\UH1\\fail") && fed > 40) state = G30_FAILED; return state; }
const char *graph30_error(void) { return "made to fail"; }
unsigned graph30_shown(void) { step(); return shown; }
int graph30_inside(void) { step(); return n + outs; }
int graph30_wants_key(void) { return 0; }
unsigned graph30_last(unsigned *tag, unsigned *tick) { step(); *tag = last_tag; *tick = last_tick; return shown; }
int graph30_held(void) { return covered || there(L"\\UH1\\held"); }
int graph30_camera(void) { return there(L"\\UH1\\camera"); }
unsigned graph30_joins(void) { return 0; }
int graph30_idle(void) { return 0; }
void graph30_place(int x, int y, int w, int h)
{
  int on = w > 0 && h > 0;
  if (on) LOG("[fake] place %d,%d %dx%d", x, y, w, h); else if (placed) { LOG("[fake] away"); hidden(); }
  placed = on;
}
void graph30_car_says(int s)
{
  LOG("[fake] the car says %d", s);
  if (s == 0 || s == 1) { covered = 1; hidden(); } else covered = 0;
}
int graph30_rows(void) { return 0; }
void graph30_check(void) {}
void graph30_end(void) { LOG("[fake] end"); graph30_close(); }
