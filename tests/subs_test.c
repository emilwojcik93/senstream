/* subs_test.c - core/subs.c on a PC: stand-ins for draw.c and os.c that write down what happens. Driven by subs_test.py:
 * commands on stdin, answers on stdout. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../core/subs.h"
#include "../core/os.h"

static int live, quiet, quads;
void *os_alloc(size_t n) { __atomic_add_fetch(&live, 1, __ATOMIC_SEQ_CST); return calloc(1, n); }
void os_free(void *p) { if (p) __atomic_add_fetch(&live, -1, __ATOMIC_SEQ_CST); free(p); }
void os_sleep(u32 ms) { struct timespec t = { 0, (long)ms * 100000 }; nanosleep(&t, 0); }

static int code_points(const char *s) { int n = 0; for (; *s; s++) if (((unsigned char)*s & 0xC0) != 0x80) n++; return n; }
static void count(const char *s) { for (; *s; s++) if (*s != ' ' && ((unsigned char)*s & 0xC0) != 0x80) quads++; }
/* every letter is half as wide as it is high */
float d_width(int size, const char *s) { static const float W[3] = { 10, 13, 20 }; return (float)code_points(s) * W[size]; }
rect d_clip(rect r) { static rect limit; rect old = limit; limit = r; return old; }
void d_box(float x, float y, float w, float h, float round, u32 rgb, float alpha)
{
  quads++; (void)round;
  if (!quiet) printf("box %g %g %g %g %06x %d\n", x, y, w, h, rgb, (int)(alpha * 100 + 0.5f));
}
float d_text(int size, float x, float y, const char *s, float most, u32 rgb, float alpha)
{
  (void)most; (void)alpha;
  count(s);
  if (!quiet) printf("text %d %g %g %06x %s\n", size == SMALL ? 20 : size == NORMAL ? 26 : 40, x, y, rgb, s);
  return d_width(size, s);
}
#ifdef D_TEXT_SCALED
float d_text_scaled(float px, float x, float y, const char *s, u32 rgb, float alpha)
{
  (void)alpha;
  count(s);
  if (!quiet) printf("text %g %g %g %06x %s\n", px, x, y, rgb, s);
  return (float)code_points(s) * px / 2;
}
#endif

static volatile int stop;
static sub_look look;
static const rect ROOM = { 0, 0, 768, 1024 }, FILM = { 0, 296, 768, 432 };
static void *drawer(void *a)
{
  (void)a;
  for (u32 ms = 0; !stop; ms = (ms + 37) % 3000) { subs_change(ms, &look); subs_draw(ms, &look, FILM, ROOM, 0); }
  return 0;
}

int main(void)
{
  char cmd[32];
  u32 ms;
  while (scanf("%31s", cmd) == 1) {
    if (!strcmp(cmd, "load")) {
      unsigned n;
      if (scanf("%u", &n) != 1 || getchar() != '\n') return 2;
      char *p = malloc(n ? n : 1);                     /* exactly n, so that reading past the end is seen */
      if (fread(p, 1, n, stdin) != n) return 2;
      printf("load %d\n", subs_load(p, n));
      free(p);
    } else if (!strcmp(cmd, "clear")) subs_clear();
    else if (!strcmp(cmd, "look")) {
      if (scanf("%d %d %d %d %d %d", &look.size, &look.colour, &look.edge, &look.back, &look.place, &look.delay) != 6) return 2;
    } else if (!strcmp(cmd, "change")) {
      if (scanf("%u", &ms) != 1) return 2;
      printf("change %d\n", subs_change(ms, &look));
    } else if (!strcmp(cmd, "draw")) {
      rect f, r;
      float lift;
      if (scanf("%u %f %f %f %f %f %f %f %f %f", &ms, &f.x, &f.y, &f.w, &f.h, &r.x, &r.y, &r.w, &r.h, &lift) != 10) return 2;
      subs_draw(ms, &look, f, r, lift);
      puts("end");
    } else if (!strcmp(cmd, "quiet")) { if (scanf("%d", &quiet) != 1) return 2; }
    else if (!strcmp(cmd, "quads")) { printf("quads %d\n", quads); quads = 0; }
    else if (!strcmp(cmd, "threads")) {                /* one thread draws while this one loads and clears */
      static const char A[] = "1\n00:00:00,000 --> 00:00:03,000\nfirst words of the cue\n";
      pthread_t t;
      stop = 0; quiet = 1;
      pthread_create(&t, 0, drawer, 0);
      for (int i = 0; i < 3000; i++) { subs_load(A, sizeof A - 1); if (i & 1) subs_clear(); }
      stop = 1;
      pthread_join(t, 0);
      subs_clear(); quiet = 0;
      puts("threads done");
    }
  }
  subs_clear();
  printf("live %d\n", live);
  return 0;
}
