/* ui_test.c - the screens without a screen: time is made up, touches go in as in the car, and what can be pressed is looked up in
 * browse.c. OpenGL is a stand-in that takes everything. Run by ui_test.py, against a Jellyfin made for testing.
 *   ui_test story            what a user does, step by step
 *   ui_test monkey <seed>    touches anywhere, for memory errors */
#include "../core/browse.c"
#include "../core/glow.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void host_folders(const char *project, const char *data);
static int fails, texts;
static char seen_text[60000];
static void check(const char *what, int ok) { printf("%s %s\n", ok ? "ok   " : "FAIL ", what); fails += !ok; }

/* ---- the stand-in for OpenGL ---- */
static int gl_any(void) { return 0; }
static int gl_one(void) { return 1; }
static void gl_status(unsigned a, unsigned b, int *v) { (void)a; (void)b; *v = 1; }
static void gl_get(unsigned a, int *v) { (void)a; *v = 0; }
static void *find(const char *n)
{
  if (!strcmp(n, "glGetShaderiv") || !strcmp(n, "glGetProgramiv") || !strcmp(n, "glGetVertexAttribiv")) return (void *)gl_status;
  if (!strcmp(n, "glGetIntegerv")) return (void *)gl_get;
  if (!strcmp(n, "glCreateShader") || !strcmp(n, "glCreateProgram")) return (void *)gl_one;
  return (void *)gl_any;
}

/* ---- the real thing, for pictures of the screens: OpenGL ES without a window (Mesa) ---- */
static const char *shots;                              /* the folder they go to */
static void *gles;
static void *(*egl_proc)(const char *);
static void (*gl_clear_colour)(float, float, float, float), (*gl_clear)(unsigned), (*gl_read)(int, int, int, int, unsigned, unsigned, void *);
static void *real_gl(const char *n) { void *f = dlsym(gles, n); return f ? f : egl_proc(n); }
static int real_open(void)
{
  void *egl = dlopen("libEGL.so.1", RTLD_NOW);
  gles = dlopen("libGLESv2.so.2", RTLD_NOW);
  if (!egl || !gles) return 0;
  egl_proc = (void *(*)(const char *))dlsym(egl, "eglGetProcAddress");
  void *(*display)(unsigned, void *, const int *) = (void *(*)(unsigned, void *, const int *))egl_proc("eglGetPlatformDisplayEXT");
  int (*init)(void *, int *, int *) = (int (*)(void *, int *, int *))dlsym(egl, "eglInitialize");
  int (*choose)(void *, const int *, void **, int, int *) = (int (*)(void *, const int *, void **, int, int *))dlsym(egl, "eglChooseConfig");
  void *(*surface)(void *, void *, const int *) = (void *(*)(void *, void *, const int *))dlsym(egl, "eglCreatePbufferSurface");
  void *(*context)(void *, void *, void *, const int *) = (void *(*)(void *, void *, void *, const int *))dlsym(egl, "eglCreateContext");
  int (*current)(void *, void *, void *, void *) = (int (*)(void *, void *, void *, void *))dlsym(egl, "eglMakeCurrent");
  static const int want[] = { 0x3033, 1, 0x3040, 4, 0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8, 0x3038 }, size[] = { 0x3057, 768, 0x3056, 1024, 0x3038 }, two[] = { 0x3098, 2, 0x3038 };
  int a, b, n = 0;
  void *d = display(0x31DD, 0, 0), *config = 0;        /* EGL_PLATFORM_SURFACELESS_MESA */
  if (!d || !init(d, &a, &b) || !choose(d, want, &config, 1, &n) || !n) return 0;
  void *s_ = surface(d, config, size), *c = context(d, config, 0, two);
  if (!s_ || !c || !current(d, s_, s_, c)) return 0;
  gl_clear_colour = (void (*)(float, float, float, float))real_gl("glClearColor"); gl_clear = (void (*)(unsigned))real_gl("glClear");
  gl_read = (void (*)(int, int, int, int, unsigned, unsigned, void *))real_gl("glReadPixels");
  void (*viewport)(int, int, int, int) = (void (*)(int, int, int, int))real_gl("glViewport");
  viewport(0, 0, 768, 1024);
  return 1;
}

static u32 t0;
static ui_player fake;
static int started, frames, staying;                   /* staying: the monkey may not log out, nor mark films played: other tests use them */
static int does(int what);
static void frame(void) { u32 r = os_ticks(); if (!shots && (int)(r - t0) > 0) t0 = r;      /* pictures take so long to draw that a tap would become a stay */
  ui_playing(&fake); does(ui_later(t0));
  if (ui_moving()) { rect film; if (shots) ui_frame(t0, &film); else draw_all(0, 0, 0, 0, 0, t0); frames++; } }      /* drawing for real takes long: only for a picture */
static void shot(const char *name)                     /* what is on the screen now, once the posters have come */
{
  static u8 px_[768 * 1024 * 4];
  static int n;
  char path[600];
  if (!shots) return;
  for (int i = 0; i < 90; i++) { t0 += 16; ui_playing(&fake); gl_clear_colour(11 / 255.f, 13 / 255.f, 18 / 255.f, 1); gl_clear(0x4000); draw_all(0, 0, 0, 0, 0, t0); os_sleep(12); }      /* 0B0D12: the QML's own rectangle */
  gl_read(0, 0, 768, 1024, 0x1908, 0x1401, px_);
  snprintf(path, sizeof path, "%s/%02d-%s.ppm", shots, ++n, name);
  FILE *f = fopen(path, "wb");
  fprintf(f, "P6\n768 1024\n255\n");
  for (int y = 1023; y >= 0; y--) for (int x = 0; x < 768; x++) fwrite(px_ + (y * 768 + x) * 4, 1, 3, f);
  fclose(f);
}
static void run_ms(int ms);
static void plane_shots(void)                          /* the player as the car shows it: the plane's picture is painted last, over all that is drawn */
{
  static u8 px_[768 * 1024 * 4];
  static const struct { const char *name; int x, y, w, h, tile, fw, fh, controls, jump, at; const char *text; } S[] = {
    { "controls", 10, 56, 748, 856, 0, 736, 416, 1, 0, 0, 0 }, { "alone", 10, 56, 748, 856, 0, 736, 416, 0, 0, 0, 0 }, { "winding", 10, 56, 748, 856, 0, 736, 308, 0, 1, 0, 0 },
    { "4x3", 10, 56, 748, 856, 0, 640, 480, 1, 0, 0, 0 }, { "says", 10, 56, 748, 856, 0, 736, 416, 1, 0, 0, "No sound. The car is not allowing audio right now." }, { "small", 8, 339, 748, 476, 1, 736, 416, 1, 0, 0, 0 },
    { "small-low", 8, 499, 748, 397, 1, 736, 308, 1, 0, 0, 0 }, { "small-says", 8, 339, 748, 476, 1, 736, 416, 1, 0, 0, "No sound. The car is not allowing audio right now." }, { "small-winding", 8, 339, 748, 476, 1, 736, 416, 0, -1, 0, 0 } };
  int was = jelly_plane, r[4], aw, ah;
  ui_player keep_it = fake;
  if (!shots) return;
  jelly_plane = 1;
  for (unsigned k = 0; k < sizeof S / sizeof *S; k++) {
    ui_place(S[k].x, S[k].y, S[k].w, S[k].h, S[k].tile); fake.show = SHOW_PAUSE; fake.sound_only = 0; fake.length = 2501000; fake.at = 700000; fake.film_w = S[k].fw; fake.film_h = S[k].fh; fake.text = S[k].text; ui_playing(&fake);
    film_tap.put_away = !S[k].controls; if (S[k].jump) ui_wind(S[k].jump, t0);
    for (int i = 0; i < 90; i++) { t0 += 16; touched = S[k].controls ? t0 : t0 - 9000; ui_playing(&fake); does(ui_later(t0)); gl_clear_colour(11 / 255.f, 13 / 255.f, 18 / 255.f, 1); gl_clear(0x4000); draw_all(0, 0, 0, 0, 0, t0); os_sleep(3); }
    gl_read(0, 0, 768, 1024, 0x1908, 0x1401, px_);
    ui_plane(r, &aw, &ah);
    for (int y = r[1]; y < r[1] + r[3]; y++) for (int x = r[0]; x < r[0] + r[2]; x++) { u8 *p = px_ + ((1023 - y) * 768 + x) * 4; p[0] = (u8)(60 + (x - r[0]) * 120 / r[2]); p[1] = (u8)(110 + (y - r[1]) * 90 / r[3]); p[2] = 150; }
    char path[600]; snprintf(path, sizeof path, "%s/80-plane-%s.ppm", shots, S[k].name);
    FILE *f = fopen(path, "wb"); fprintf(f, "P6\n768 1024\n255\n");
    for (int y = 1023; y >= 0; y--) for (int x = 0; x < 768; x++) fwrite(px_ + (y * 768 + x) * 4, 1, 3, f);
    fclose(f);
    if (S[k].jump) { ui_wind(0, t0); no_jump(); }
  }
  ui_place(10, 56, 748, 856, 0); jelly_plane = was; fake = keep_it; film_tap.put_away = 0; run_ms(100);
}
static void film_shots(void)                           /* $FILM: one picture of 1280 x 720, NV12: with each of the grounds around it */
{
  static const char *const names[BACK_COUNT] = { "film-black", "film-light", "film-blurred", "film-poster", "film-theme", "film-car" };
  static u8 pic[1280 * 720 * 3 / 2], px_[768 * 1024 * 4];
  FILE *f = getenv("FILM") ? fopen(getenv("FILM"), "rb") : 0;
  if (!shots || !f || fread(pic, 1, sizeof pic, f) != sizeof pic) return;
  fclose(f);
  glow_source s = { pic, pic + 1280 * 720, pic + 1280 * 720 + 1, 1280, 1280, 2, 1280, 720 };
  glow_cells c;
  int show = fake.show;
  fake.show = SHOW_PAUSE; touched = t0 - 9000;
  for (int k = 0; k < BACK_COUNT; k++) {
    g_set.film_back = k; glow_new("film");
    for (int i = 0; i < 80; i++) {
      t0 += 60; ui_playing(&fake); if (i % 2) { glow_bars(&s, t0); glow_measure(&s, &c); glow_give(&c); }
      gl_clear_colour(38 / 255.f, 52 / 255.f, 96 / 255.f, 1); gl_clear(0x4000); draw_all(pic, pic + 1280 * 720, 1280, 720, i == 0, t0); os_sleep(6);
    }
    gl_read(0, 0, 768, 1024, 0x1908, 0x1401, px_);
    char path[600]; snprintf(path, sizeof path, "%s/90-%s.ppm", shots, names[k]);
    f = fopen(path, "wb"); fprintf(f, "P6\n768 1024\n255\n");
    for (int y = 1023; y >= 0; y--) for (int x = 0; x < 768; x++) fwrite(px_ + (y * 768 + x) * 4, 1, 3, f);
    fclose(f);
  }
  g_set.film_back = 0; fake.show = show;
}
static void run_ms(int ms) { for (int i = 0; i < ms; i += 16) { t0 += 16; frame(); } }
static void begin(void) { memset(&fake, 0, sizeof fake); fake.now = ui_queue[ui_at]; fake.show = SHOW_PAUSE; fake.at = ui_from; fake.length = fake.now.length; fake.sound_only = fake.now.playable == 2; fake.next = ui_at + 1 < ui_count; started++; }
static int does(int what)
{
  if (what == UI_START) begin();
  if (what == UI_STOP) fake.show = SHOW_NOTHING;
  if (what == UI_FULL) ui_place(10, 56, 748, 856, 0);
  if (what == UI_TOGGLE) fake.show = fake.show == SHOW_PAUSE ? SHOW_PLAY : SHOW_PAUSE;
  if (what == UI_SEEK) fake.at = ui_from;
  if (what == UI_NEXT && ui_at + 1 < ui_count) { ui_at++; ui_from = 0; begin(); }
  if (what == UI_CLIP) { memset(&fake, 0, sizeof fake); fake.show = SHOW_PAUSE; }
  return what;
}
static spot *find_spot(int id, int a, int b) { for (int i = 0; i < spot_count; i++) if (spots[i].id == id && (a < 0 || spots[i].a == a) && (b < 0 || spots[i].b == b)) return &spots[i]; return 0; }
static int tap_at(float x, float y)                    /* gives what it did, as the finger landed or as it was lifted */
{
  int d = does(ui_touch(0, (int)x, (int)y, t0)); run_ms(60);
  if (staying && (pressed.id == H_LOGOUT || pressed.id == H_PLAYED || pressed.id == H_FAV)) pressed.id = H_NONE;
  int u = does(ui_touch(1, (int)x, (int)y, t0)); run_ms(40);
  if (d && u) { printf("      one press did two things: %d, %d\n", d, u); fails++; }
  return d ? d : u;
}
static int tap(int id, int a, int b)
{
  spot *s = find_spot(id, a, b);
  if (!s) { printf("      cannot be pressed: %d %d %d\n", id, a, b); fails++; return -1; }
  return tap_at(s->x + s->w / 2, s->y + s->h / 2);
}
static void swipe(float x0, float y0, float x1, float y1) { does(ui_touch(0, (int)x0, (int)y0, t0)); for (int i = 1; i <= 8; i++) { run_ms(16); does(ui_touch(2, (int)(x0 + (x1 - x0) * i / 8), (int)(y0 + (y1 - y0) * i / 8), t0)); } does(ui_touch(1, (int)x1, (int)y1, t0)); }
static int press_at(float x, float y) { int r = does(ui_touch(0, (int)x, (int)y, t0)); run_ms(50); r |= does(ui_touch(1, (int)x, (int)y, t0)); run_ms(60); return r; }
static int hidden(void) { return !find_spot(H_TOGGLE, -1, -1); }
/* fingers on the film itself. It is at 100 s and stands still there, as nothing plays it here */
static void on_the_film(void)
{
  enum { L = 90, M = 384, R = 680, Y = 300 };
  u32 long_ = fake.length;
  if (fake.length < 400000) fake.length = 400000;
  fake.show = SHOW_PAUSE; fake.at = 100000; press_at(M, Y); run_ms(700); if (!hidden()) { press_at(M, Y); run_ms(700); }
  check("a tap on an empty place takes the controls away", hidden());
  press_at(M, Y); run_ms(700); check("and brings them", !hidden()); press_at(M, Y); run_ms(700); check("and takes them away again", hidden());
  press_at(R, Y); check("one near the edge waits for a second one", hidden()); run_ms(900); check("and is a tap then", !hidden()); press_at(R, Y); run_ms(1200); check("both ways", hidden() && fake.at == 100000);
  press_at(R, Y); press_at(R, Y); check("two on the right: nothing yet, there can be more", fake.at == 100000); run_ms(900); check("then 10 s on, without the controls", fake.at == 110000 && hidden());
  press_at(L, Y); press_at(L, Y); press_at(L, Y); run_ms(900); check("three on the left: 20 s back", fake.at == 90000 && hidden());
  press_at(L, Y); press_at(R, Y); run_ms(900); check("one left and one right are two taps", fake.at == 90000);
  if (!hidden()) { press_at(M, Y); run_ms(700); }
  fake.at = 4000; press_at(L, Y); press_at(L, Y); run_ms(900); check("not before the beginning", fake.at == 0);
  fake.at = fake.length - 6000; press_at(R, Y); press_at(R, Y); run_ms(900); check("nor past the end", fake.at == fake.length - 3000);
  fake.at = 100000; does(ui_touch(0, R, Y, t0)); run_ms(300); check("a finger that stays: nothing at first", fake.at == 100000); run_ms(1200); check("the film goes on meanwhile", fake.at == 100000); does(ui_touch(1, R, Y, t0)); run_ms(100);
  check("let go after 1.5 s: about 8 s on", fake.at > 106000 && fake.at < 111000); printf("      %u ms\n", fake.at - 100000);
  fake.at = 100000; does(ui_touch(0, L, Y, t0)); run_ms(4000); does(ui_touch(1, L, Y, t0)); run_ms(100); check("4 s on the left: faster, more than a minute back", fake.at < 40000); printf("      %d ms\n", (int)fake.at - 100000);
  fake.at = 100000; does(ui_touch(0, R, Y, t0)); run_ms(1500); does(ui_touch(1, -1000, -1000, t0)); run_ms(1000); check("the unit takes the finger away: it stays where it was", fake.at == 100000);
  does(ui_touch(0, M, Y, t0)); run_ms(1500); does(ui_touch(1, M, Y, t0)); run_ms(900); check("a stay in the middle winds nothing", fake.at == 100000);
  swipe(R, Y, R - 200, Y + 60); run_ms(900); check("nor does a swipe", fake.at == 100000);
  char was_id[36]; memcpy(was_id, fake.now.id, 36);
  press_at(R, Y); press_at(R, Y); fake.now.id[0] ^= 1; fake.at = 5000; run_ms(900); check("another film begins before the jump is sent: it stays where it is", fake.at == 5000);
  fake.at = 100000; does(ui_touch(0, R, Y, t0)); run_ms(900); ui_show_player(); run_ms(600); does(ui_touch(1, R, Y, t0)); run_ms(900); check("a phone starts something while the finger winds: no jump, nothing left of it", fake.at == 100000 && !film_tap.winds && !film_tap.by);
  memcpy(fake.now.id, was_id, 36); run_ms(3500);
  if (hidden()) { press_at(M, Y); run_ms(700); }
  for (int k = 0; k < 2; k++) {                        /* the round buttons, held */
    if (hidden()) { press_at(M, Y); run_ms(700); }
    spot *s = find_spot(k ? H_LATER : H_EARLIER, -1, -1); int x = (int)(s->x + s->w / 2), y = (int)(s->y + s->h / 2);
    fake.at = 100000; does(ui_touch(0, x, y, t0)); run_ms(1500); check(k ? "+30 s held winds" : "-10 s held winds", film_tap.winds == (k ? 1 : -1) && fake.at == 100000 && !find_spot(H_LATER, -1, -1)); does(ui_touch(1, x, y, t0)); run_ms(100);
    check("and the film goes there when it is let go", k ? fake.at > 106000 && fake.at < 112000 : fake.at < 94000 && fake.at > 88000);
  }
  fake.at = 100000; run_ms(50); ui_jump(30000, t0); ui_jump(30000, t0); run_ms(300); check("the car's button twice: shown, not done yet", film_tap.by == 60000 && fake.at == 100000); run_ms(700); check("then a minute on", fake.at == 160000);
  fake.at = 100000; run_ms(50); ui_wind(1, t0); run_ms(1500); check("held, the car's button winds", film_tap.winds == 1 && fake.at == 100000); ui_wind(0, t0); run_ms(100); check("let go: there it is", fake.at > 106000 && fake.at < 115000);
  fake.at = 100000; run_ms(50); ui_wind(-1, t0); run_ms(700); ui_gone(); run_ms(300); check("the app leaves the screen meanwhile: the button is still held", film_tap.winds == -1); ui_wind(0, t0); run_ms(100); check("and it ends as well", fake.at < 99000 && !film_tap.winds);
  run_ms(3500); if (hidden()) { press_at(M, Y); run_ms(700); }
  fake.show = SHOW_PLAY; run_ms(100); press_at(M, Y); run_ms(700); check("a film that stands: they can be sent away too", hidden()); fake.text = "Something"; run_ms(700); check("but not when there is something to say", !hidden()); fake.text = 0; run_ms(700);
  press_at(M, Y); run_ms(700); check("and back", !hidden()); fake.show = SHOW_PAUSE; fake.length = long_; fake.at = 0; touched = t0; run_ms(50);
}
/* the picture on the unit's plane hides what is drawn there: any film, in both places, has to leave the title, the buttons and the bar alone */
static int covers(const int r[4], const spot *s) { return s->x < (float)(r[0] + r[2]) && s->x + s->w > (float)r[0] && s->y < (float)(r[1] + r[3]) && s->y + s->h > (float)r[1]; }
static void the_plane(void)
{
  static const int sizes[][2] = { { 736, 416 }, { 736, 308 }, { 736, 368 }, { 640, 480 }, { 1280, 720 }, { 480, 480 }, { 416, 736 }, { 1920, 800 }, { 720, 576 } };
  static const int places[][5] = { { 10, 56, 748, 856, 0 }, { 8, 339, 748, 476, 1 }, { 8, 499, 748, 397, 1 }, { 8, 160, 748, 655, 1 } };
  int bad = 0, small = 0, r[4], aw, ah, was = jelly_plane, on_it = 0;
  ui_player keep_it = fake;
  jelly_plane = 1; fake.show = SHOW_PAUSE; fake.sound_only = 0; if (!fake.length) fake.length = 2000000; fake.at = 100000; fake.next = 1; fake.text = 0;
  for (int p = 0; p < 4; p++) for (int k = 0; k < 9; k++) {
    ui_place(places[p][0], places[p][1], places[p][2], places[p][3], places[p][4]); fake.film_w = sizes[k][0]; fake.film_h = sizes[k][1]; film_tap.put_away = 0; touched = t0; ui_playing(&fake); run_ms(200); touched = t0; run_ms(32);
    ui_plane(r, &aw, &ah);
    if (r[2] < 60 || r[3] < 60 || r[2] > aw || r[3] > ah || r[0] < places[p][0] || r[1] < places[p][1] || r[1] + r[3] > places[p][1] + places[p][3] || (r[2] != (aw & ~3) && r[3] != (ah & ~3))) { small++; printf("      %dx%d in place %d: %d,%d %dx%d of %dx%d\n", sizes[k][0], sizes[k][1], p, r[0], r[1], r[2], r[3], aw, ah); }
    for (int i = 0; i < spot_count; i++) if (covers(r, &spots[i])) { bad++; printf("      %dx%d in place %d: %d,%d %dx%d hides button %d at %.0f,%.0f %.0fx%.0f\n", sizes[k][0], sizes[k][1], p, r[0], r[1], r[2], r[3], spots[i].id, spots[i].x, spots[i].y, spots[i].w, spots[i].h); }
    on_it += find_spot(H_TOGGLE, -1, -1) && find_spot(H_LATER, -1, -1) && find_spot(H_BAR, -1, -1) && find_spot(H_BACK, -1, -1);
  }
  check("any film is as large as fits between title and buttons, in the full and in the small place", !small); check("it hides none of them", !bad); check("they are all there", on_it == 36);
  ui_place(10, 56, 748, 856, 0); options_menu(1); run_ms(100); ui_plane(r, &aw, &ah); check("a list over the film: the picture is taken away, its room stays", !r[2] && aw == 748 && ah == 576); options_menu(0); run_ms(50); ui_plane(r, &aw, &ah); check("and comes back", r[2] >= 640);
  ui_place(8, 339, 748, 476, 1); g_set.small_film = 0; run_ms(50); ui_plane(r, &aw, &ah); check("switched off for the small place", !r[2] && !aw); g_set.small_film = 1;
  ui_place(10, 56, 748, 856, 0); jelly_plane = was; fake = keep_it; run_ms(100);
}
static float fx, fy;                                   /* where the finger is */
static int land(int id, int a, int b) { spot *s = find_spot(id, a, b); if (!s) { printf("      cannot be pressed: %d %d %d\n", id, a, b); fails++; return -1; } fx = s->x + s->w / 2; fy = s->y + s->h / 2; return does(ui_touch(0, (int)fx, (int)fy, t0)); }
static int slide(float dx, float dy) { int r = 0; for (int i = 0; i < 8; i++) { run_ms(16); fx += dx / 8; fy += dy / 8; r |= does(ui_touch(2, (int)fx, (int)fy, t0)); } return r; }
static int lift(void) { int r = does(ui_touch(1, (int)fx, (int)fy, t0)); run_ms(40); return r; }
static int until(int (*f)(void), int ms) { for (int i = 0; i < ms / 10; i++) { frame(); if (f()) return 1; os_sleep(10); } return f(); }
static int is_in(void) { return login_state == LOGIN_IN; }
static int refused(void) { return login_state == LOGIN_FAILED; }
static int has_code(void) { return login_state == LOGIN_CODE; }
static int filled(void) { return depth && !stack[depth - 1]->busy && !home_next && !search_next && !typed_at; }
static int settled(void) { return !login_switching && (login_state == LOGIN_IN || login_state == LOGIN_NONE); }
static page *top(void) { return stack[depth - 1]; }
/* down the page, then up, until this can be pressed clear of the edges */
static int reach(int id, int a, int b)
{
  for (int i = 0; i < 60; i++) {
    spot *s = find_spot(id, a, b);
    if (s && s->h > 40) return 1;
    float y = i < 30 ? -170 : 170;
    swipe(400, 550, 400, 550 + y); run_ms(2500);
  }
  return 0;
}
static void ui_dirty_(void) { moving = 1; run_ms(100); }
static int row_named(const char *t) { for (int i = 0; depth && i < top()->rows; i++) if (str_eq(top()->r[i].title, t)) return i; return -1; }
static int card_named(int row_, const char *t) { for (int i = 0; row_ >= 0 && i < top()->r[row_].count; i++) if (str_find(top()->r[row_].items[i].name, t) >= 0) return i; return -1; }
static void up(void) { for (int i = 0; i < 4; i++) swipe(400, 300, 400, 900); if (depth) top()->y = 0; run_ms(600); }
static void home_again(void)
{
  int n = 0;
  if (player_open) { tap_at(384, 300); run_ms(200); tap(H_BACK, -1, -1); }      /* the first touch brings the controls */
  while ((player_open || depth > 1 || settings_open) && n++ < 14) { run_ms(100); tap(H_BACK, -1, -1); run_ms(250); }
  if (player_open || depth > 1) { printf("FAIL  the way home: player %d, %d pages, %d things to press, the first %d\n", player_open, depth, spot_count, spot_count ? spots[0].id : -1); printf("FAILED\n"); fflush(stdout); _Exit(1); }
  until(filled, 20000); up();
}
static void open_card(int row_, int k) { reach(H_CARD, row_, k); tap(H_CARD, row_, k); until(filled, 30000); run_ms(250); }
static void choose(int chip_, int k)                   /* one of a library's buttons, and from its list */
{
  tap(H_CHIP, chip_, -1); run_ms(200);
  if (!find_spot(H_PICK, L_PAGE + chip_, k)) { for (int i = 0; i < 6 && !find_spot(H_PICK, L_PAGE + chip_, k); i++) { swipe(400, 800, 400, 400); run_ms(900); } }
  tap(H_PICK, L_PAGE + chip_, k); until(filled, 30000); run_ms(300);
}
static void open_library_named(const char *name)
{
  home_again();
  int k = card_named(0, name);
  if (k >= 0) { top()->r[0].x = (float)k * (CARD_W[SHAPE_WIDE] + 16); ui_dirty_(); }      /* the row of libraries, pushed along to it */
  open_card(0, k);
}
static void kill_words(void) { tap(H_FIELD, 3, -1); while (words[0]) tap(H_KEY, K_DELETE, -1); }
static int all_begin(char c) { for (int i = 0; i < top()->r[0].count; i++) if (top()->r[0].items[i].name[0] != c) return 0; return top()->r[0].count > 0; }
static int eight(void) { return 20 * 60; }             /* the clock of the pictures: 20:00 */
static int big_back(float w, float h)                  /* at least that big, and over nothing else that can be pressed */
{
  spot *b = find_spot(H_BACK, -1, -1);
  if (!b || b->w < w || b->h < h) { printf("      %d x %d\n", b ? (int)b->w : 0, b ? (int)b->h : 0); return 0; }
  for (spot *s = spots; s < spots + spot_count; s++) if (s != b && s->x < b->x + b->w && b->x < s->x + s->w && s->y < b->y + b->h && b->y < s->y + s->h) { printf("      over %d\n", s->id); return 0; }
  return 1;
}
static void word(const char *s) { for (; *s; s++) { int upper = *s >= 'A' && *s <= 'Z', sign = !strchr("abcdefghijklmnopqrstuvwxyz1234567890.-/", *s | (upper ? 32 : 0)); if (upper) tap(H_KEY, K_SHIFT, -1); if (sign) tap(H_KEY, K_SIGNS, -1); if (*s == '-' || *s == '.' || *s == '/' || !sign || 1) tap(H_KEY, *s, -1); if (sign) tap(H_KEY, K_SIGNS, -1); } }

/* ---- libraries, a film's and a series' page, skipping, search: needs the larger library of ui_test_server.py ---- */
static void lists_and_search(void)
{
  if (card_named(0, "Archive") < 0) { printf("      without tests/ui_test_server.py: the large library is not tried\n"); return; }
  ui_clock = eight;
  shot("home");
  up(); swipe(400, 800, 400, 250); run_ms(1800); shot("home-rows"); up();
  open_library_named("Archive");
  check("a card of My Media opens its library, all counted", top()->fill == FILL_LIBRARY && top()->r[0].total >= 200 && find_spot(H_CHIP, C_VIEW, -1) && find_spot(H_CHIP, C_FILTER, -1) && find_spot(H_CHIP, C_SORT, -1) && find_spot(H_CHIP, C_GENRE, -1) && find_spot(H_LETTER, -1, -1));
  { int tall = 1; for (int i = 0; i < spot_count; i++) if (spots[i].id == H_CHIP) tall &= spots[i].h >= 60; check("its buttons are 60 high or more", tall); }
  shot("library");
  int all = top()->r[0].total;
  for (int i = 0; i < 8 && top()->r[0].count <= 60; i++) { swipe(400, 900, 400, 100); run_ms(1500); until(filled, 20000); }
  check("more comes as it is scrolled", top()->r[0].count >= 120);
  tap(H_CHIP, C_SORT, -1); run_ms(300); shot("sort-list"); tap_at(384, 90); run_ms(200);
  choose(C_SORT, SORT_RATING); check("sorted by rating, the highest first", top()->v.sort == SORT_RATING && top()->v.desc && !find_spot(H_LETTER, -1, -1) && g_set.lib_sort == SORT_RATING);
  choose(C_SORT, SORT_RATING); check("a second press turns it round", top()->v.sort == SORT_RATING && !top()->v.desc);
  choose(C_SORT, SORT_NAME);
  choose(C_FILTER, FILTER_FAVOURITE); check("favourites", top()->r[0].total > 0 && top()->r[0].total < 20); shot("favourites");
  choose(C_FILTER, FILTER_PLAYED); check("played", top()->r[0].total == 1);
  choose(C_FILTER, FILTER_ALL);
  tap(H_CHIP, C_GENRE, -1); run_ms(300); check("the genres come from the server", top()->list_count == 6); shot("genre-list"); tap_at(384, 90);
  choose(C_GENRE, 1); check("one genre", top()->r[0].total > 0 && top()->r[0].total < all && top()->v.genre[0]); choose(C_GENRE, 0);
  { spot *s = find_spot(H_LETTER, -1, -1); float x = s->x + s->w / 2, each = letters_h / 27, y = letters_y;
    tap_at(x, y + each * 8.5f); until(filled, 20000); run_ms(300); check("one tap on a letter goes there", top()->v.letter == 'H' && all_begin('H')); shot("letter");
    does(ui_touch(0, (int)x, (int)(y + each * 2), t0)); run_ms(30); does(ui_touch(2, (int)x, (int)(y + each * 19.5f), t0)); run_ms(60); shot("letter-slide"); does(ui_touch(1, (int)x, (int)(y + each * 19.5f), t0)); until(filled, 20000); run_ms(300);
    check("a slide goes to where it ends", top()->v.letter == 'S' && all_begin('S'));
    tap_at(x, y + each * 19.5f); until(filled, 20000); run_ms(300); check("the same letter once more: all again", !top()->v.letter && top()->r[0].total == all); }
  choose(C_FILTER, FILTER_FAVOURITE); open_library_named("Archive"); check("the filter is remembered while the app runs", top()->v.filter == FILTER_FAVOURITE); choose(C_FILTER, FILTER_ALL);
  choose(C_VIEW, 1); check("collections", top()->r[0].count == 1 && str_eq(top()->r[0].items[0].name, "Northern Lights")); shot("collections");
  open_card(0, 0); check("a collection opens with its films", top()->fill == FILL_GRID && top()->r[0].count == 4);
  open_library_named("Archive"); choose(C_VIEW, 0);
  /* a film's page */
  { spot *s = find_spot(H_LETTER, -1, -1); tap_at(s->x + s->w / 2, letters_y + letters_h / 27 * 1.5f); until(filled, 20000); run_ms(300); }
  open_card(0, card_named(0, "Aurora"));
  check("a film's page: facts, favourite, chapters, cast, more like it", top()->fill == FILL_MOVIE && top()->facts[0] && find_spot(H_FAV, -1, -1) && top()->list_count == 5 && row_named("Cast and crew") >= 0 && row_named("More like this") >= 0);
  shot("film");
  int was = top()->about.fav; tap(H_FAV, -1, -1); check("the favourite button turns at once", top()->about.fav == !was); run_ms(600); tap(H_FAV, -1, -1); run_ms(600); until(filled, 20000); check("and back", top()->about.fav == was);
  reach(H_CHAPTER, 1, -1); shot("film-chapters"); int s0 = started; tap(H_CHAPTER, 1, -1); check("a chapter starts the film there", started == s0 + 1 && ui_from == 18000); tap(H_BACK, -1, -1); until(filled, 20000); run_ms(300);
  int cast = row_named("Cast and crew"); reach(H_CARD, cast, 1); shot("film-cast"); tap(H_CARD, cast, 1); until(filled, 20000); run_ms(300);
  check("a person opens all with them", top()->fill == FILL_GRID && top()->r[0].count == 1 && str_find(top()->about.name, "Piotr") == 0); shot("person");
  tap(H_BACK, -1, -1); run_ms(300);
  /* skipping: the server of the tests has no segments, so they are put there */
  up(); reach(H_PLAY, -1, -1); tap(H_PLAY, -1, -1); run_ms(300);
  os_sleep(1000);                                      /* the server's own answer, none, has come by now */
  memset(&g_segments, 0, sizeof g_segments); str_copy(g_segments.id, sizeof g_segments.id, fake.now.id);
  g_segments.count = 2; g_segments.s[0].from = 5000; g_segments.s[0].till = 30000; g_segments.s[1].from = 70000; g_segments.s[1].till = fake.length; g_segments.s[1].credits = 1;
  fake.show = SHOW_PAUSE; fake.at = 1000; run_ms(200); check("nothing to skip outside a segment", !find_spot(H_SKIP, -1, -1));
  fake.at = 6000; run_ms(200); check("in an intro there is Skip intro", find_spot(H_SKIP, 0, -1) != 0); shot("skip");
  run_ms(4200); check("also when the other controls have gone", find_spot(H_SKIP, 0, -1) && !find_spot(H_BAR, -1, -1));
  check("it seeks to the segment's end", tap(H_SKIP, 0, -1) == UI_SEEK && ui_from == 30000 && fake.at == 30000);
  fake.at = 71000; run_ms(200); check("credits to the end: just before it", tap(H_SKIP, 1, -1) == UI_SEEK && ui_from == fake.length - 1000);
  g_segments.count = 0; tap(H_BACK, -1, -1); run_ms(300);
  /* series */
  open_library_named("More Shows"); choose(C_VIEW, 2); check("next up", !find_spot(H_CHIP, C_SORT, -1)); choose(C_VIEW, 1); check("episodes", top()->r[0].total == 6); shot("episodes"); choose(C_VIEW, 0);
  open_card(0, 0);
  check("a series' page: seasons to pick, one season's episodes, what is next", top()->fill == FILL_SERIES && top()->list_count == 2 && top()->rows == 1 && top()->r[0].count == 3 && find_spot(H_UPNEXT, -1, -1) && find_spot(H_FAV, -1, -1) && top()->about.unplayed == 6);
  shot("series");
  reach(H_SEASON, 1, -1); tap(H_SEASON, 1, -1); until(filled, 20000); run_ms(300); check("the other season", top()->season == 1 && top()->r[0].items[0].season == 2 && depth == 3);
  up(); s0 = started; tap(H_UPNEXT, -1, -1); check("play the next one", started == s0 + 1 && ui_queue[0].type == T_EPISODE && ui_queue[0].season == 1 && ui_queue[0].number == 1); tap(H_BACK, -1, -1); run_ms(300); until(filled, 20000);
  /* music */
  open_library_named("Music"); shot("music"); choose(C_VIEW, MUSIC_ARTISTS); check("artists", top()->r[0].count == 2);
  choose(C_VIEW, MUSIC_PLAYLISTS); check("playlists", top()->r[0].count == 1); choose(C_VIEW, MUSIC_SONGS); check("songs, as a list", top()->r[0].count == 6 && top()->r[0].shape == SHAPE_LIST); shot("songs");
  s0 = started; tap(H_CARD, 0, 2); check("a song plays from the list", started == s0 + 1 && ui_at == 2 && ui_count == 6); tap(H_STOP, -1, -1); run_ms(300);
  choose(C_VIEW, MUSIC_GENRES); check("music genres", top()->loaded && !top()->error[0]);
  home_again(); open_library_named("Home Videos"); check("home videos", top()->r[0].count == 2); shot("home-videos");
  /* search */
  home_again(); tap(H_SEARCH, -1, -1); run_ms(100); until(filled, 20000); run_ms(200);
  check("with nothing typed, the genres are there to tap", top()->fill == FILL_SEARCH && top()->list_count == 6 && find_spot(H_GENRE, 0, -1));
  word("auro"); run_ms(900); until(filled, 20000); run_ms(300);
  check("results come while typing, the keyboard stays", top()->rows && str_eq(top()->about.name, "auro") && find_spot(H_KEY, 'q', -1) && depth == 2); shot("search-typing");
  kill_words();                                       /* the accented letters are under a, c, e, l, n, o, s and z */
  { static const struct { char key; int alt[2]; } LOW[] = { { 'a', { 0x105 } }, { 'c', { 0x107 } }, { 'e', { 0x119 } }, { 'l', { 0x142 } }, { 'n', { 0x144 } }, { 'o', { 0xF3 } }, { 's', { 0x15B } }, { 'z', { 0x17A, 0x17C } } };
    int got = 1;
    for (int i = 0; i < 8; i++) for (int j = 0; j < 2 && LOW[i].alt[j]; j++) {
      spot k = *find_spot(H_KEY, LOW[i].key, -1); does(ui_touch(0, (int)(k.x + k.w / 2), (int)(k.y + k.h / 2), t0)); run_ms(500);
      int at = 0; while (at < held.n && held.alt[at] != LOW[i].alt[j]) at++;
      got &= at < held.n;
      if (at == 0) shot("keyboard-letters");
      int hx = (int)(held.x + held.w * ((float)at + 0.5f)), hy = (int)(held.y + held.h / 2); does(ui_touch(2, hx, hy, t0)); run_ms(30); does(ui_touch(1, hx, hy, t0)); run_ms(30);
    }
    check("one set of accented letters by holding keys", got && str_eq(words, "\xC4\x85\xC4\x87\xC4\x99\xC5\x82\xC5\x84\xC3\xB3\xC5\x9B\xC5\xBA\xC5\xBC"));
    kill_words(); tap(H_KEY, K_SHIFT, -1); { spot k = *find_spot(H_KEY, 'L', -1); does(ui_touch(0, (int)(k.x + k.w / 2), (int)(k.y + k.h / 2), t0)); run_ms(500); int hx = (int)(held.x + held.w / 2), hy = (int)(held.y + held.h / 2); does(ui_touch(2, hx, hy, t0)); run_ms(30); does(ui_touch(1, hx, hy, t0)); run_ms(30); }
    check("and as a capital", str_eq(words, "\xC5\x81")); }
  kill_words(); word("aurora"); tap(H_FIND, -1, -1); until(filled, 20000); run_ms(300); shot("search-results");
  kill_words(); run_ms(900); until(filled, 20000); run_ms(300);
  check("the earlier searches are offered, the newest first", find_spot(H_RECENT, 0, -1) && str_eq(recent[0], "aurora") && find_spot(H_FORGET, -1, -1)); shot("search-empty");
  tap(H_RECENT, 0, -1); until(filled, 20000); run_ms(300); check("one of them searches again", str_eq(words, "aurora") && top()->rows);
  kill_words(); run_ms(900); until(filled, 20000); run_ms(300); tap(H_FORGET, -1, -1); run_ms(100); check("and they can be cleared", !recent_count && !find_spot(H_RECENT, -1, -1));
  reach(H_GENRE, 0, -1); tap(H_GENRE, 0, -1); until(filled, 20000); run_ms(300); check("a genre opens what is in it", top()->fill == FILL_GRID && top()->r[0].count > 0); shot("genre");
  for (int t = 2; t <= 7; t += 5) {                    /* Light and High contrast */
    g_set.theme = t; home_again(); shot(t == 2 ? "light-home" : "contrast-home");
    open_library_named("Archive"); shot(t == 2 ? "light-library" : "contrast-library");
    tap(H_CHIP, C_FILTER, -1); run_ms(300); shot(t == 2 ? "light-list" : "contrast-list"); tap_at(384, 90);
    open_card(0, 0); shot(t == 2 ? "light-film" : "contrast-film");
    home_again(); tap(H_SEARCH, -1, -1); until(filled, 20000); shot(t == 2 ? "light-search" : "contrast-search");
  }
  g_set.theme = 0;
  ui_place(8, 499, 748, 397, 1); run_ms(100); home_again(); shot("tile-home"); open_library_named("Archive"); shot("tile-library"); ui_place(10, 56, 748, 856, 0); run_ms(100);
}

static void story(const char *server_, const char *name, const char *pass)
{
  int cap;
  ui_place(8, 499, 748, 397, 1); run_ms(50);
  check("in the small place there is only the way to the full screen", find_spot(H_FULL, -1, -1) && spot_count == 1);
  check("full screen is asked for as the finger lands", land(H_FULL, -1, -1) == UI_FULL); run_ms(300);
  check("and lifting it presses nothing on the setup that is there now", lift() == UI_NOTHING && login_state == LOGIN_NONE && g_set.check && !fake.show); run_ms(50);
  check("then it asks for the server", find_spot(H_CONNECT, -1, -1) != 0);
  while (field_text(&cap)[0]) tap(H_KEY, K_DELETE, -1);
  { spot *k = find_spot(H_KEY, 'q', -1); float x = k->x + k->w / 2, y = k->y + k->h / 2;      /* a finger that lands on a key and slides off it */
    float was = *scroll_y;
    swipe(x, y, x + 3 * k->w, y + 2 * k->h); check("a key types as it is pressed, even if the finger slides off", str_eq(field_text(&cap), "q")); tap(H_KEY, K_DELETE, -1);
    swipe(x, y, x, y - 300); check("a finger that slides up from a key does not move the page", *scroll_y == was); tap(H_KEY, K_DELETE, -1);
    spot a = *find_spot(H_KEY, 'a', -1), s = *find_spot(H_KEY, 's', -1);      /* a copy: the spots are drawn again */
    does(ui_touch(0, (int)(a.x + a.w / 2), (int)(a.y + a.h / 2), t0)); run_ms(30); does(ui_touch(1, (int)(s.x + s.w / 2), (int)(s.y + s.h / 2), t0)); run_ms(30);
    check("a finger lifted on the next key types only the key it pressed", str_eq(field_text(&cap), "a")); tap(H_KEY, K_DELETE, -1);
    does(ui_touch(0, (int)(a.x + a.w / 2), (int)(a.y + a.h / 2), t0)); run_ms(30); does(ui_touch(1, -1000, -1000, t0)); run_ms(30);
    check("a press the screen cancels still types", str_eq(field_text(&cap), "a")); tap(H_KEY, K_DELETE, -1);
    spot sl = *find_spot(H_KEY, '/', -1);
    for (int i = 0; i < 2; i++) { does(ui_touch(0, (int)(sl.x + sl.w / 2), (int)(sl.y + sl.h / 2), t0)); run_ms(16); does(ui_touch(1, (int)(sl.x + sl.w / 2), (int)(sl.y + sl.h / 2), t0)); run_ms(16); }
    check("two quick presses on / give //", str_eq(field_text(&cap), "//")); while (field_text(&cap)[0]) tap(H_KEY, K_DELETE, -1);
    spot e = *find_spot(H_KEY, 'e', -1); int ex = (int)(e.x + e.w / 2), ey = (int)(e.y + e.h / 2);      /* held down: its accents */
    does(ui_touch(0, ex, ey, t0)); run_ms(60); check("a short tap shows no accents", !held.open); does(ui_touch(1, ex, ey, t0)); run_ms(30);
    check("and types only the letter", str_eq(field_text(&cap), "e")); tap(H_KEY, K_DELETE, -1);
    does(ui_touch(0, ex, ey, t0)); run_ms(500); check("a letter held down shows its accents over it", held.open && held.n == 5 && held.alt[1] == 0xE8 && held.y < e.y);
    does(ui_touch(2, (int)(held.x + held.w * 1.5f), (int)(held.y + held.h / 2), t0)); run_ms(30); does(ui_touch(1, (int)(held.x + held.w * 1.5f), (int)(held.y + held.h / 2), t0)); run_ms(30);
    check("sliding to one and lifting types it, in place of the letter", str_eq(field_text(&cap), "\xC3\xA8")); tap(H_KEY, K_DELETE, -1);
    does(ui_touch(0, ex, ey, t0)); run_ms(500); does(ui_touch(1, ex, ey, t0)); run_ms(30); check("lifted on the key itself, it is only the letter", str_eq(field_text(&cap), "e")); tap(H_KEY, K_DELETE, -1);
    for (int i = 0; i < 3; i++) {                      /* where it is lifted counts, not where it moved last */
      does(ui_touch(0, ex, ey, t0)); run_ms(500); int ax = (int)(held.x + held.w * 1.5f), ay = (int)(held.y + held.h / 2);
      if (i < 2) { does(ui_touch(2, ax, ay, t0)); run_ms(30); }
      does(i == 0 ? ui_touch(1, -1000, -1000, t0) : i == 1 ? ui_touch(1, ex, ey, t0) : ui_touch(1, ax, ay, t0)); run_ms(30);
      check(i == 0 ? "a touch the screen cancels on an accent leaves the letter" : i == 1 ? "so does one that is lifted back on the key" : "one lifted on an accent types it, also without a move before", str_eq(field_text(&cap), i < 2 ? "e" : "\xC3\xA8"));
      tap(H_KEY, K_DELETE, -1); }
    does(ui_touch(0, ex, ey, t0)); run_ms(500); float was_y = held.y; ui_place(10, 56, 748, 700, 0); run_ms(50); e = *find_spot(H_KEY, 'e', -1);
    check("the accents follow their key when the page changes its size", held.open && held.y != was_y && held.y == e.y - held.h - 6);
    does(ui_touch(1, -1000, -1000, t0)); ui_place(10, 56, 748, 856, 0); run_ms(50); tap(H_KEY, K_DELETE, -1);
    tap(H_KEY, K_SHIFT, -1); e = *find_spot(H_KEY, 'E', -1); does(ui_touch(0, (int)(e.x + e.w / 2), (int)(e.y + e.h / 2), t0)); run_ms(500);
    does(ui_touch(2, (int)(held.x + held.w / 2), (int)(held.y + held.h / 2), t0)); run_ms(30); does(ui_touch(1, (int)(held.x + held.w / 2), (int)(held.y + held.h / 2), t0)); run_ms(30);
    check("with Shift, the accents are capitals", str_eq(field_text(&cap), "\xC3\x89") && !shift); while (field_text(&cap)[0]) tap(H_KEY, K_DELETE, -1); }
  word(server_); check("the address as it was typed", str_eq(address, server_)); if (!str_eq(address, server_)) printf("      %s\n", address);
  tap(H_CHECK, -1, -1); check("the certificate's check can be turned off", !g_set.check); tap(H_CHECK, -1, -1);
  land(H_CHECK, -1, -1); check("a button of the setup acts as the finger lands", !g_set.check); slide(0, 60); lift(); check("once, also when the finger slides off", !g_set.check); tap(H_CHECK, -1, -1);
  tap(H_CONNECT, -1, -1); check("a code is shown", until(has_code, 20000)); run_ms(50);
  tap(H_USE_PASSWORD, -1, -1); run_ms(50); check("the password can be typed instead", find_spot(H_LOGIN, -1, -1) != 0);
  word(name); tap(H_FIELD, 2, -1); word("wrong"); tap(H_LOGIN, -1, -1); until(refused, 20000); run_ms(100); check("a wrong password does not get in", login_state == LOGIN_FAILED && !password[0]);
  word(pass); tap(H_LOGIN, -1, -1); check("the right one does", until(is_in, 20000)); frame(); check("the home page comes", until(filled, 20000)); run_ms(300);
  page *home = top();
  int films = row_named("Movies");
  check("home begins with My Media, and has a row of films", row_named("My Media") == 0 && films > 0 && home->r[films].count >= 4);
  /* a newer version: the note on the home page */
  { static const char LIST[] = "{\"apps\": [{\"id\": \"0x00000001\", \"version\": \"9.0.0\"}, {\"id\": \"0x000000E8\", \"name\": \"Senstream\", \"version\": \"0.10.0\"}]}";
    char v[16];
    check("the list gives the version of this app's ID", update_read(LIST, sizeof LIST - 1, "0x000000E8", v, sizeof v) && str_eq(v, "0.10.0"));
    { static const char BAD[] = "{\"apps\": [{\"id\": \"0xE8\", \"version\": \"9.0.0\\r\\naddress=x\"}]}";
      check("a version with more than digits and dots is none", !update_read(BAD, sizeof BAD - 1, "0xE8", v, sizeof v) && !v[0]); }
    check("an ID that is not in the list gives none", !update_read(LIST, sizeof LIST - 1, "0x000000E9", v, sizeof v));
    check("the ID is a number, however it is written", update_read(LIST, sizeof LIST - 1, "0xe8", v, sizeof v) && update_read(LIST, sizeof LIST - 1, "232", v, sizeof v));
    check("versions are compared part by part", version_newer("0.10.0", "0.9.9") && version_newer("1.0.0", "0.99.0") && !version_newer("0.3.0", "0.3.0") && !version_newer("0.2.9", "0.3.0"));
    check("what is not a version is not newer", !version_newer("preview", "0.3.0") && !version_newer("0.4.0", "test"));
    { static const char LONG[] = "{\"apps\": [{\"id\": \"0xE8\", \"version\": \"1.0.0000000000000-beta\"}]}";
      check("nor one that is cut off", !update_read(LONG, sizeof LONG - 1, "0xE8", v, sizeof v) && !v[0]); }
    check("a number that does not fit is no version", !version_newer("0.4294967299.0", "0.1.0") && !version_newer("99999999999.0.0", "0.1.0"));
    fake.show = SHOW_PLAY; fake.text = "a text"; frame(); check("a text of the player does not hold the check back", !update_wait);
    fake.active = 1; frame(); check("something that is paused does", update_wait); memset(&fake, 0, sizeof fake); run_ms(50);
    check("no note while nothing newer is known", !find_spot(H_UPDATE_OK, -1, -1));
    str_copy(update_version, sizeof update_version, "99.0.0"); update_ready = 1; run_ms(50);
    check("a newer version brings the note", find_spot(H_UPDATE_OK, -1, -1) && find_spot(H_UPDATE_SKIP, -1, -1));
    tap(H_UPDATE_OK, -1, -1); check("Later takes it away", !find_spot(H_UPDATE_OK, -1, -1) && !g_set.skip_update[0]);
    update_seen = 0; moving = 1; run_ms(50);
    tap(H_UPDATE_SKIP, -1, -1); check("Skip this version takes it away and keeps that version", !find_spot(H_UPDATE_OK, -1, -1) && str_eq(g_set.skip_update, "99.0.0"));
    str_copy(update_version, sizeof update_version, "99.1.0"); moving = 1; run_ms(50);
    check("a newer one than that asks again", find_spot(H_UPDATE_OK, -1, -1) != 0);
    tap(H_SETTINGS, -1, -1); run_ms(300); reach(H_SET, 13, -1); tap(H_SET, 13, -1); u32 sn = 0; char *saved = (char *)os_load("settings.txt", &sn);
    check("the setting turns it off, and is kept", !g_set.update_check && saved && str_find(saved, "update_check=0") >= 0); os_free(saved);
    tap(H_BACK, -1, -1); run_ms(300); check("then there is no note", !find_spot(H_UPDATE_OK, -1, -1));
    tap(H_SETTINGS, -1, -1); run_ms(300); reach(H_SET, 13, -1); tap(H_SET, 13, -1); tap(H_BACK, -1, -1); run_ms(300); check("on again, the note is back", g_set.update_check && find_spot(H_UPDATE_OK, -1, -1));
    update_ready = 0; update_version[0] = g_set.skip_update[0] = 0; settings_save(); run_ms(50); }
  for (int i = 0; i < 20 && !find_spot(H_ALL, films, -1); i++) { swipe(400, 700, 400, 550); run_ms(1200); }
  home = top();                                        /* the server may have changed meanwhile, and the home page been made anew */
  reach(H_CARD, films, 0); float kept = home->y;
  /* moving about */
  float row_y = 0; for (int i = 0; i < band_count; i++) if (bands[i].r == &home->r[films]) row_y = (bands[i].y0 + bands[i].y1) / 2;
  swipe(600, row_y, 300, row_y); float at = home->r[films].x; run_ms(1500); check("a row goes sideways and on by itself", at > 200 && home->r[films].x > at && home->y == kept);
  for (int i = 0; i < 6; i++) swipe(650, row_y, 100, row_y); run_ms(2500); float w = (float)home->r[films].count * 176 - 16 - 700; check("and stops at its end", home->r[films].x > w - 2 && home->r[films].x < w + 2);
  for (int i = 0; i < 6; i++) swipe(100, row_y, 700, row_y); run_ms(2500); check("and at its beginning", home->r[films].x == 0);
  int before = depth, s0 = started; up(); swipe(400, 800, 400, 500); check("a swipe presses nothing", depth == before && started == s0); run_ms(2000); check("the page went down", home->y > 250);
  for (int i = 0; i < 4; i++) swipe(400, 300, 400, 900); run_ms(2500); check("and up again", home->y == 0);
  reach(H_CARD, films, 0); int y0 = (int)top()->y; land(H_CARD, films, 0); run_ms(60); check("a film is not opened as the finger lands", depth == 1 && pressed.id == H_CARD); slide(0, -200); lift(); check("nor by a scroll that begins on it", depth == 1 && top()->y > y0 + 100);
  run_ms(2500); up(); home = top();
  swipe(400, 800, 400, 400); run_ms(32); tap_at(300, 700); check("a touch stops what flies, and presses nothing", depth == before && started == s0); at = home->y; run_ms(300); check("and it stands", home->y == at);
  up(); reach(H_ALL, films, -1);
  for (int n = 0; n < 10; n++) { tap(H_ALL, films, 0); if (depth != 2) { check("See all opens, every time", 0); break; } until(filled, 20000); run_ms(250); tap(H_BACK, -1, -1); if (depth != 1) { check("back, every time", 0); break; } run_ms(250); if (n == 9) check("See all and back, ten times", 1); }
  for (int i = 0; i < 4; i++) swipe(400, 300, 400, 900); int d0 = depth; run_ms(1500); reach(H_ALL, films, -1); tap(H_ALL, films, 0); check("also after a swipe against the end", depth == d0 + 1); until(filled, 20000); run_ms(250);
  check("See all leads to the library", top()->fill == FILL_LIBRARY && top()->r[0].count == 8 && top()->r[0].total == 8);
  check("the button to go back is big on a page", big_back(160, 76));
  ui_place(8, 499, 748, 397, 1); run_ms(50); check("and in the small place", big_back(160, 60)); ui_place(10, 56, 748, 856, 0); run_ms(50);
  /* played: on a film the other tests do not use; the first one has a place to resume from */
  int other = -1; for (int i = 0; i < top()->r[0].count; i++) if (str_find(top()->r[0].items[i].name, "A Very Long Film") >= 0) other = i;
  tap(H_CARD, 0, other); until(filled, 20000); run_ms(250);
  int was = top()->about.played; check("a film's page has Mark played", find_spot(H_PLAYED, -1, -1) != 0);
  tap(H_PLAYED, -1, -1); check("a press marks it played", top()->about.played == !was && top()->about.at == 0 && stack[depth - 2]->r[0].items[other].played == !was && home_next); run_ms(800);
  tap(H_PLAYED, -1, -1); check("and again not", top()->about.played == was); run_ms(800);
  tap(H_BACK, -1, -1); run_ms(250);
  /* a button that stays in place acts at once, and then the finger is done */
  tap(H_CARD, 0, 0); until(filled, 20000); run_ms(250); land(H_BACK, -1, -1); check("back acts as the finger lands", depth == 2); run_ms(300);
  lift(); check("and lifting it on the next page's button does not go back again", depth == 2 && pressed.id == H_NONE);
  tap(H_CARD, 0, 0); until(filled, 20000); run_ms(250); land(H_BACK, -1, -1); run_ms(300); slide(0, 200); lift(); run_ms(300);
  check("nor does lifting it on a film there open that", depth == 2);
  tap(H_CARD, 0, 0); check("a film's page", depth == 3 && top()->fill == FILL_MOVIE); until(filled, 20000); run_ms(250);
  /* a film */
  tap(find_spot(H_PLAY_START, -1, -1) ? H_PLAY_START : H_PLAY, -1, -1); check("play begins the film from the start", started == s0 + 1 && ui_count == 1 && ui_from == 0 && player_open);
  run_ms(200); check("the button to go back is big over a film", big_back(160, 110));
  ui_place(8, 499, 748, 397, 1); run_ms(50); check("and over a film in the small place", big_back(160, 110)); ui_place(10, 56, 748, 856, 0); run_ms(50);
  run_ms(4200); check("the controls go by themselves", !ui_moving()); s0 = fake.show; tap_at(384, 484); check("the first touch only brings them back", fake.show == s0); tap(H_TOGGLE, -1, -1); check("then the button pauses", fake.show == SHOW_PLAY); tap(H_TOGGLE, -1, -1);
  on_the_film(); the_plane(); plane_shots(); film_shots(); touched = t0; moving = 1; run_ms(100);
  run_ms(4200); int t1 = press_at(384, 484); run_ms(700); check("with the controls hidden, the button that comes under the finger is not pressed", t1 == UI_NOTHING && find_spot(H_TOGGLE, -1, -1) && fake.show == SHOW_PAUSE);
  check("then it pauses as the finger lands", land(H_TOGGLE, -1, -1) == UI_TOGGLE && fake.show == SHOW_PLAY); run_ms(100); check("and lifting does not go on again", lift() == UI_NOTHING && fake.show == SHOW_PLAY);
  tap(H_TOGGLE, -1, -1);
  tap(H_LATER, -1, -1); check("+30 s", fake.at == 30000); tap(H_EARLIER, -1, -1); tap(H_EARLIER, -1, -1); tap(H_EARLIER, -1, -1); tap(H_EARLIER, -1, -1); check("not before the beginning", fake.at == 0);
  fake.at = fake.length - 5000; run_ms(30); u32 end = fake.at; tap(H_LATER, -1, -1); check("not past the end", fake.at == end);
  spot *bar = find_spot(H_BAR, -1, -1); float bx = bar_x + bar_w / 2, by = bar->y + 30; swipe(bar_x + 10, by, bx, by); check("the bar is pulled to the middle", fake.at > fake.length / 2 - 1500 && fake.at < fake.length / 2 + 1500);
  u32 was_at = fake.at; int early = land(H_BAR, -1, -1); early |= slide(100, 0); check("the bar does nothing until it is let go", early == UI_NOTHING && fake.at == was_at && lift() == UI_SEEK && fake.at > was_at);
  check("back stops the film as the finger lands", land(H_BACK, -1, -1) == UI_STOP && !player_open && depth == 3); run_ms(200); check("and lifting it stays on the film's page", lift() == UI_NOTHING && depth == 3); run_ms(200); tap(H_BACK, -1, -1); run_ms(200); tap(H_BACK, -1, -1); until(filled, 20000); run_ms(300);
  /* music */
  up(); home = top(); int album = -1; for (int i = 0; i < home->rows; i++) if (str_eq(home->r[i].title, "Music")) album = i;
  int tv = -1; for (int i = 0; i < home->rows; i++) if (str_eq(home->r[i].title, "TV Shows")) tv = i;
  for (int i = 0; i < 12 && !(home->y > 100 && find_spot(H_CARD, tv, 0)); i++) { swipe(400, 700, 400, 550); run_ms(1500); }      /* down, until the shows are in sight */
  s0 = started; float down = home->y; tap(H_CARD, tv, 0); until(filled, 20000); run_ms(250); tap(H_CARD, 0, 0); until(filled, 20000); run_ms(250);
  check("an episode has a page too, and does not play by itself", depth == 3 && top()->fill == FILL_MOVIE && top()->about.type == T_EPISODE && started == s0 && !player_open && find_spot(H_PLAY, -1, -1));
  tap(H_PLAY, -1, -1); check("play plays it", started == s0 + 1 && ui_queue[0].type == T_EPISODE); tap(H_BACK, -1, -1); check("back leads to its page", !player_open && depth == 3); run_ms(400); tap(H_BACK, -1, -1); run_ms(250);
  land(H_BACK, -1, -1); run_ms(300); slide(0, 300); slide(0, -200); check("a finger that went back does not scroll the next page", depth == 1 && top()->y == down); lift(); until(filled, 20000); run_ms(600); home = top(); check("home is where it was left", down > 100 && home->y == down);
  reach(H_CARD, album, 0); tap(H_CARD, album, 0); until(filled, 20000); run_ms(250); tap(H_CARD, 0, 1);
  check("a song brings the whole album", ui_count == 3 && ui_at == 1 && fake.sound_only); tap(H_NEXT, -1, -1); check("the next one, then no more", ui_at == 2 && !fake.next); run_ms(50); check("no button for more", !find_spot(H_NEXT, -1, -1));
  tap(H_BACK, -1, -1); check("music goes on under the pages", fake.show == SHOW_PAUSE && !player_open); run_ms(50); tap(H_TOGGLE, -1, -1); check("and is paused there", fake.show == SHOW_PLAY); land(H_OPEN_PLAYER, -1, -1); check("and opened again", player_open); run_ms(300);
  spot *under = find_spot(H_BAR, -1, -1); was_at = fake.at; check("the finger that opened it is on the time bar now, and does not move it", under && fy > under->y && fy < under->y + under->h && slide(100, 0) == UI_NOTHING && bar_at < 0 && lift() == UI_NOTHING && fake.at == was_at); tap(H_STOP, -1, -1); check("and stopped", fake.show == SHOW_NOTHING); run_ms(300);
  /* a playlist */
  while (depth > 1) { tap(H_BACK, -1, -1); run_ms(250); } until(filled, 20000); run_ms(300);
  home = top(); int lists = -1; for (int i = 0; i < home->rows; i++) if (str_eq(home->r[i].title, "Playlists")) lists = i;
  for (int i = 0; i < 16 && !find_spot(H_CARD, lists, 0); i++) { swipe(400, 700, 400, 550); run_ms(1500); }
  tap(H_CARD, lists, 0); until(filled, 20000); run_ms(250);
  check("a playlist opens as a list", depth == 2 && top()->fill == FILL_ALBUM && top()->about.type == T_PLAYLIST && top()->r[0].count == 3 && top()->r[0].shape == SHAPE_LIST);
  s0 = started; tap(H_CARD, 0, 1); check("a song in it brings the whole list, in its order", started == s0 + 1 && ui_count == 3 && ui_at == 1 && str_eq(ui_queue[0].id, top()->r[0].items[0].id) && str_eq(ui_queue[2].id, top()->r[0].items[2].id));
  tap(H_STOP, -1, -1); check("and stops", fake.show == SHOW_NOTHING); run_ms(300);
  s0 = started; tap(H_SHUFFLE, -1, -1);
  int each = ui_count == 3; for (int k = 0; k < 3; k++) { int seen = 0; for (int q = 0; q < ui_count; q++) seen += str_eq(ui_queue[q].id, top()->r[0].items[k].id); each &= seen == 1; }
  check("Shuffle plays every song once, from the first of the mix", started == s0 + 1 && each && ui_at == 0);
  tap(H_STOP, -1, -1); run_ms(300);
  /* starred */
  while (depth > 1) { tap(H_BACK, -1, -1); run_ms(250); } until(filled, 20000); run_ms(300);
  home = top(); int fav = -1; for (int i = 0; i < home->rows; i++) if (str_eq(home->r[i].title, "Favorite Music")) fav = i;
  for (int i = 0; i < 16 && !find_spot(H_CARD, fav, 0); i++) { swipe(400, 700, 400, 550); run_ms(1500); }
  check("Favorites are the last rows of home", fav == home->rows - 1 && str_eq(home->r[fav - 1].title, "Favorites"));
  tap(H_CARD, fav, 0); until(filled, 20000); run_ms(250); check("a starred album opens", depth == 2 && top()->fill == FILL_ALBUM && top()->r[0].count == 3);
  /* settings, from wherever the home page has been scrolled to */
  while (depth > 1) { tap(H_BACK, -1, -1); run_ms(250); } until(filled, 20000); run_ms(300);
  int opened = 0;
  for (int n = 0; n < 40; n++) {
    float to = 300 + (float)(n * 37 % 400); swipe(400, 750, 400, to); if (n % 3 == 0) swipe(600, 300, 200, 300); run_ms(2500);
    tap(H_SETTINGS, -1, -1); opened += settings_open; if (settings_open) tap(H_BACK, -1, -1); run_ms(200);
    if (n % 4 == 3) { swipe(400, 300, 400, 900); swipe(400, 300, 400, 900); run_ms(2500); }
  }
  check("the settings open every time, 40 times", opened == 40); printf("      %d of 40\n", opened);
  tap(H_SETTINGS, -1, -1); run_ms(100); check("video quality is Automatic at first", g_set.quality == QUALITY_AUTO);      /* options.c's switches: 1 next episode by itself, 9 the delay; 50 + a list */
  reach(H_SET, 50 + L_QUALITY, -1); tap(H_SET, 50 + L_QUALITY, -1); run_ms(200); tap(H_PICK, L_QUALITY, 1); run_ms(100); check("then the lowest", g_set.quality == 0); tap(H_SET, 50 + L_QUALITY, -1); run_ms(200); tap(H_PICK, L_QUALITY, 3); run_ms(100);
  reach(H_SET, 1, -1); tap(H_SET, 1, -1); reach(H_MORE, 9, -1); tap(H_MORE, 9, -1); check("settings change", g_set.quality == 2 && g_set.delay == 25 && !g_set.autoplay);
  u32 n; char *file = (char *)os_load("settings.txt", &n); check("and are kept", strstr(file, "quality=2") && strstr(file, "sound_delay=25") && strstr(file, "autoplay=0")); os_free(file);
  for (int i = 0; i < 40; i++) tap(H_MORE, 9, -1); check("up to 500 ms", g_set.delay == 500);
  check("while driving: blocked at first", !g_set.drive_video);
  reach(H_SET, 14, -1); tap(H_SET, 14, -1); run_ms(200);
  check("to allow it asks first", !g_set.drive_video && find_spot(H_PICK, L_DRIVE_ASK, 0)); shot("while-driving");
  { spot *yes = find_spot(H_PICK, L_DRIVE_ASK, 0); if (yes) tap_at(yes->x + yes->w * 1.5f + 12, yes->y + yes->h / 2); run_ms(100); }      /* the button beside "Turn on" */
  check("Cancel: still blocked", !g_set.drive_video && !options_list_open());
  tap(H_SET, 14, -1); run_ms(200); tap(H_PICK, L_DRIVE_ASK, 0); run_ms(100);
  file = (char *)os_load("settings.txt", &n); check("Turn on: allowed, and kept", g_set.drive_video == 1 && file && strstr(file, "while_driving=1\r\n")); os_free(file); shot("while-driving-allowed");
  tap(H_SET, 14, -1); run_ms(100);
  file = (char *)os_load("settings.txt", &n); check("off again needs no question", !g_set.drive_video && !options_list_open() && strstr(file, "while_driving=0\r\n")); os_free(file);
  { static const char *const BAD[] = { "while_driving=", "while_driving=2", "while_driving=11", "while_driving=yes", "while_driving=1x", "while_driving=-1", "while_driving= 1", "while_driving=01" }; int blocked = 1;
    for (unsigned i = 0; i < sizeof BAD / sizeof *BAD; i++) { g_set.drive_video = 0; os_save("settings.txt", BAD[i], (u32)strlen(BAD[i])); settings_load(); blocked &= !g_set.drive_video; }
    check("a damaged or unknown value means blocked", blocked);
    os_save("settings.txt", "while_driving=1\r\n", 17); settings_load(); check("and the written 1 is read back", g_set.drive_video == 1); g_set.drive_video = 0; }
  check("navigation prompts: muted at first", g_set.hush); reach(H_SET, 50 + L_NAV, -1); tap(H_SET, 50 + L_NAV, -1); run_ms(200); tap(H_PICK, L_NAV, 1); run_ms(100);
  file = (char *)os_load("settings.txt", &n); check("No change is kept", !g_set.hush && file && strstr(file, "navigation_prompts=0")); os_free(file);
  tap(H_SET, 50 + L_NAV, -1); run_ms(200); tap(H_PICK, L_NAV, 0); run_ms(100); up();
  check("the driver display is told what plays, unless it is turned off", g_set.display == 1); reach(H_SET, 15, -1); tap(H_SET, 15, -1);
  file = (char *)os_load("settings.txt", &n); check("which is kept", !g_set.display && file && strstr(file, "\ndisplay=0"));
  g_set.display = 1; settings_load(); check("and read at a new start", !g_set.display);
  char *line = file ? strstr(file, "\ndisplay=0") : 0; if (line) *line = 0; g_set.display = 1; os_save("settings.txt", file, (u32)strlen(file)); settings_load(); os_free(file);
  check("settings of an older version, without it, leave it on", line && g_set.display == 1); settings_save();
  check("only films wait for the reversing camera at first", g_set.backing == BACKING_VIDEO);
  for (int i = 0; i < 3; i++) {
    static const int TURN[3] = { BACKING_ALL, BACKING_NONE, BACKING_VIDEO };
    reach(H_SET, 50 + L_BACKING, -1); tap(H_SET, 50 + L_BACKING, -1); run_ms(200); tap(H_PICK, L_BACKING, TURN[i]); run_ms(100);
    g_set.backing = -1; settings_load(); check(i ? i == 1 ? "or nothing" : "and films again" : "or music too, and it is kept", g_set.backing == TURN[i]);
  }
  reach(H_SET, 50 + L_QUALITY, -1); tap(H_SET, 50 + L_QUALITY, -1); run_ms(200); tap(H_PICK, L_QUALITY, 0); run_ms(100);
  file = (char *)os_load("settings.txt", &n); check("Automatic again, and it is kept", g_set.quality == QUALITY_AUTO && file && strstr(file, "quality=10")); os_free(file);
  tap(H_BACK, -1, -1);
  /* search */
  while (depth > 1) { tap(H_BACK, -1, -1); run_ms(250); } until(filled, 20000); run_ms(300);
  tap(H_SEARCH, -1, -1); run_ms(100); check("search opens, ready to type", depth == 2 && top()->fill == FILL_SEARCH && !top()->rows && find_spot(H_KEY, 'k', -1));
  word("kustvakten"); tap(H_FIND, -1, -1); until(filled, 20000); run_ms(250);
  int shows = -1, episodes = -1; for (int i = 0; i < top()->rows; i++) { if (str_eq(top()->r[i].title, "Shows")) shows = i; if (str_eq(top()->r[i].title, "Episodes")) episodes = i; }
  check("it finds the series and its episodes, by kind", shows == 0 && episodes == 1 && top()->r[0].count == 1 && top()->r[1].count == 4 && top()->rows == 2);
  check("and the keyboard goes away", !find_spot(H_KEY, -1, -1));
  tap(H_CARD, shows, 0); until(filled, 20000); run_ms(250); check("a series found opens its page", depth == 3 && top()->fill == FILL_SERIES);
  tap(H_SEARCH, -1, -1); run_ms(100); word("paper"); tap(H_FIND, -1, -1); until(filled, 20000); run_ms(250); check("a search from there", depth == 4 && top()->rows > 0);
  tap(H_BACK, -1, -1); run_ms(250); tap(H_BACK, -1, -1); run_ms(250);
  check("back leads to what was found, with its own words", depth == 2 && top()->rows == 2 && str_eq(words, "kustvakten") && !find_spot(H_KEY, -1, -1));
  tap(H_FIELD, 3, -1); while (words[0]) tap(H_KEY, K_DELETE, -1); word("f");
  check("letters with accents have no keys of their own", !find_spot(H_KEY, 0xE5, -1) && !find_spot(H_KEY, 0xE4, -1) && !find_spot(H_KEY, 0xF6, -1));
  { spot o = *find_spot(H_KEY, 'o', -1); does(ui_touch(0, (int)(o.x + o.w / 2), (int)(o.y + o.h / 2), t0)); run_ms(500); int hx = (int)(held.x + held.w / 2), hy = (int)(held.y + held.h / 2); does(ui_touch(2, hx, hy, t0)); run_ms(30); does(ui_touch(1, hx, hy, t0)); run_ms(30); }
  word("rsta"); tap(H_FIND, -1, -1); until(filled, 20000); run_ms(250);
  check("letters like \xC3\xB6 find too", str_eq(words, "f\xC3\xB6rsta") && top()->rows == 1 && str_eq(top()->r[0].title, "Albums") && top()->r[0].count == 1);
  tap(H_FIELD, 3, -1); while (words[0]) tap(H_KEY, K_DELETE, -1); word("zzzq"); tap(H_FIND, -1, -1); until(filled, 20000); run_ms(250);
  check("nothing found is said", top()->loaded && !top()->rows && !top()->error[0]);
  tap(H_FIELD, 3, -1); while (words[0]) tap(H_KEY, K_DELETE, -1); until(filled, 20000); run_ms(200); check("an empty search has no results, and no error", top()->rows == 0 && !top()->error[0] && !words[0]);
  tap(H_BACK, -1, -1); run_ms(250); check("back leads home", depth == 1);
  /* two people */
  char device[40]; str_copy(device, sizeof device, g_set.device);
  tap(H_USERS, -1, -1); run_ms(100); check("the name at the top leads to the users", users_open && find_spot(H_ADD_USER, -1, -1) && !find_spot(H_USER, -1, -1));
  tap(H_ADD_USER, -1, -1); until(settled, 5000); run_ms(100);
  check("Add User leads to the setup, with a way back", login_state == LOGIN_NONE && g_other_count == 1 && !g_set.token[0] && find_spot(H_CONNECT, -1, -1) && find_spot(H_CANCEL_ADD, -1, -1));
  login_switching = 1; run_ms(50); check("nothing of the setup can be pressed while the users change", !find_spot(H_CONNECT, -1, -1) && !find_spot(H_CANCEL_ADD, -1, -1)); login_switching = 0; run_ms(50);
  spot off = *find_spot(H_CANCEL_ADD, -1, -1), con = *find_spot(H_CONNECT, -1, -1);      /* Connect at once, before a new picture is drawn */
  does(ui_touch(0, (int)off.x + 20, (int)off.y + 20, t0)); does(ui_touch(1, (int)off.x + 20, (int)off.y + 20, t0));      /* no time in between: Cancel acts as the finger lands */
  does(ui_touch(0, (int)con.x + 20, (int)con.y + 20, t0)); run_ms(60); does(ui_touch(1, (int)con.x + 20, (int)con.y + 20, t0)); run_ms(300);
  until(settled, 5000); until(filled, 20000); run_ms(250);
  check("Cancel leads back to the one before", login_state == LOGIN_IN && str_eq(g_set.name, name) && str_eq(g_set.device, device) && !g_other_count && top()->fill == FILL_HOME && !top()->error[0]);
  tap(H_USERS, -1, -1); run_ms(100); tap(H_ADD_USER, -1, -1); until(settled, 5000); run_ms(100);
  tap(H_CONNECT, -1, -1); until(has_code, 20000); run_ms(50); tap(H_USE_PASSWORD, -1, -1); run_ms(50);
  while (field_text(&cap)[0]) tap(H_KEY, K_DELETE, -1);
  word("passenger"); tap(H_FIELD, 2, -1); word("also-made-up"); tap(H_LOGIN, -1, -1); until(is_in, 20000); until(filled, 20000); run_ms(250);
  check("another one signs in, with a device of their own", str_eq(g_set.name, "passenger") && g_other_count == 1 && str_eq(g_others[0].name, name) && !str_eq(g_set.device, device) && top()->rows > 0);
  tap(H_USERS, -1, -1); run_ms(100); check("both are there", find_spot(H_USER, 0, -1) && find_spot(H_ADD_USER, -1, -1));
  tap(H_USER, 0, -1); until(settled, 5000); until(filled, 20000); run_ms(250);
  check("the first one again, still signed in", login_state == LOGIN_IN && str_eq(g_set.name, name) && str_eq(g_set.device, device) && top()->rows > 0 && !top()->error[0] && str_eq(g_others[0].name, "passenger"));
  file = (char *)os_load("settings.txt", &n); check("both are kept", file && strstr(file, "\nother=") && strstr(file, "\tpassenger\t")); os_free(file);
  tap(H_USERS, -1, -1); run_ms(100); tap(H_USER, 0, -1); until(settled, 5000); until(filled, 20000); run_ms(250);
  tap(H_SETTINGS, -1, -1); run_ms(100);
  reach(H_LOGOUT, -1, -1);      /* down to it, should the settings grow */
  tap(H_LOGOUT, -1, -1); until(settled, 20000); until(filled, 20000); run_ms(250);
  check("signing out leads to the one still signed in", login_state == LOGIN_IN && str_eq(g_set.name, name) && !g_other_count && top()->rows > 0 && !top()->error[0]);
  file = (char *)os_load("settings.txt", &n); check("and the other is gone from the settings", file && !strstr(file, "passenger")); os_free(file);
  /* a film's tracks */
  home_again();
  int mv = row_named("Movies");
  reach(H_ALL, mv, -1); tap(H_ALL, mv, 0); until(filled, 20000); run_ms(250);
  int eagle = card_named(0, "rnens Dal"); open_card(0, eagle);
  reach(H_TRACK, 1, -1);
  check("a film with two languages shows Audio and Subtitles", top()->fill == FILL_MOVIE && find_spot(H_TRACK, 0, -1) && find_spot(H_TRACK, 1, -1) && top()->t.sound_count == 2 && top()->t.sub_count == 2);
  check("the file's default sound is picked at first, and no subtitles", top()->t.sound_at == 1 && top()->t.sub_at == -1);
  tap(H_TRACK, 0, -1); run_ms(200); tap(H_PICK, L_TRACK_SOUND, 0); run_ms(100); tap(H_TRACK, 1, -1); run_ms(200); tap(H_PICK, L_TRACK_SUB, 2); run_ms(100);
  check("they are picked from a list", top()->t.sound_at == 0 && top()->t.sub_at == 1);
  int s1 = started; up(); reach(H_PLAY, -1, -1); tap(H_PLAY, -1, -1);
  check("play takes them along", started == s1 + 1 && ui_queue[0].pick_sound == top()->t.sounds[0].index + 1 && ui_queue[0].pick_subs == top()->t.subs[1].index + 1);
  tap(H_BACK, -1, -1); run_ms(300); until(filled, 20000); run_ms(300); check("and they stay picked after playing", top()->t.sound_at == 0 && top()->t.sub_at == 1);
  tap(H_BACK, -1, -1); run_ms(250); open_card(0, eagle == 0 ? 1 : 0);
  check("a film with one sound and no subtitles shows neither", top()->fill == FILL_MOVIE && !find_spot(H_TRACK, -1, -1));
  home_again();
  lists_and_search();
  home_again();
  /* the login ends on the server */
  str_copy(g_set.token, sizeof g_set.token, "0123456789abcdef0123456789abcdef"); int f = row_named("Movies"); reach(H_ALL, f, -1); tap(H_ALL, f, 0); until(refused, 20000); run_ms(200); check("a login that the server has ended leads back to the setup, in words", login_state == LOGIN_FAILED && !depth && find_spot(H_CONNECT, -1, -1) && str_find(login_text, "sign in again") >= 0);
}

static void monkey(unsigned seed)
{
  srand(seed); staying = 1;
  u32 end = os_ticks() + 25000; int touches = 0, opened = 0, played = 0;
  ui_place(10, 56, 748, 856, 0);
  while ((int)(end - os_ticks()) > 0) {
    int x = rand() % 768, y = rand() % 1024, k = rand() % 100;
    if (k < 55) { spot *s = spot_count ? &spots[rand() % spot_count] : 0; if (s && s->id != H_LOGOUT && s->id != H_PLAYED && s->id != H_USE_PASSWORD && s->id != H_OTHER && s->id != H_ADD_USER) tap_at(s->x + s->w / 2, s->y + s->h / 2); }
    else if (k < 60) tap_at((float)x, (float)y);
    else if (k < 88) swipe((float)x, (float)y, (float)(rand() % 768), (float)(rand() % 1024));
    else if (k < 91) { ui_place(8, 499, 748, 397, 1); run_ms(50); }
    else if (k < 94) { ui_place(10, 56, 748, 856, 0); run_ms(50); }
    else if (k < 96) fake.show = rand() % 4;
    else if (k < 97) does(ui_touch(rand() % 3, -1000, 5000, t0));
    else if (k < 98) os_sleep(60);                     /* lets the pages come */
    else run_ms(rand() % 400);
    touches++; if (depth > opened) opened = depth; played = started;
  }
  printf("      %d touches, %d frames, up to %d pages deep, %d times something played\n", touches, frames, opened, played);
  check("nothing broke", 1); check("it got about", opened > 2 && played > 3);
}

int main(int argc, char **argv)
{
  u32 n;
  (void)texts; (void)seen_text; (void)argc;
  setvbuf(stdout, 0, _IONBF, 0);                       /* what was said is there also when it breaks */
  host_folders(getenv("PROJECT"), getenv("DATA"));
  u8 *font = os_load("content/font.bin", &n);
  check("the font", draw_font(font, n)); check("a font that is cut off is none", !draw_font(font, n - 1));
  shots = getenv("SHOTS");
  if (shots && !real_open()) { printf("FAIL  no OpenGL ES without a window here\n"); shots = 0; fails++; }
  draw_load(shots ? real_gl : find);
  settings_load(); jelly_start(); art_start(); ui_start(); t0 = os_ticks();
  if (!strcmp(argv[1], "story")) story(getenv("JELLY"), getenv("JELLY_USER"), getenv("JELLY_PASSWORD")); else monkey((unsigned)atoi(argv[2]));
  printf("%s\n", fails ? "FAILED" : "all ok"); fflush(stdout); _Exit(fails != 0);
}
