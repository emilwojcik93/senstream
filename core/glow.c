/* glow.c - see glow.h */
#include "glow.h"
#include "os.h"

volatile int glow_wanted;
static glow_cells next;                                /* LOCK_GLOW, as the bars and the two numbers */
static u32 given, taken;                               /* how often colours were given; the last of them that glow_step has seen */
static float is[GLOW_CELLS][3];                        /* the drawing thread's: what is drawn now */
static volatile u32 step_at; static volatile int on_way;
static char film[36];

/* ---- the film's own bars ----
 * A film wider than 16:9 often comes with black rows above and below, and an old one with black columns. They are taken for bars if they are
 * black, as wide on one side as on the other, leave a shape that films have, and stay so for some seconds. A picture with anything in them ends that at once. */
enum { WAIT_MS = 3000, SEEN_LEAST = 8, BLACK = 22 };   /* 16 is black; the coder adds a little */
static struct { int cut, maybe, count; u32 since; } bar[2];      /* 0: sides, 1: top. In 65536ths of the width or height */
static const short WIDE[] = { 1850, 1896, 2000, 2100, 2200, 2350, 2370, 2390, 2400, 2550, 2660, 2760 }, NARROW[] = { 1333, 1375, 1430, 1500, 1660 };

static int black_line(const glow_source *s, int top, int at)
{
  int most = top ? s->w : s->h;
  for (int i = 0; i < 48; i++) {
    int k = (most * (2 * i + 1)) / 96;
    if ((top ? s->y[at * s->y_row + k] : s->y[k * s->y_row + at]) > BLACK) return 0;
  }
  return 1;
}
static int shape_known(const glow_source *s, int top, int lines)
{
  int w = top ? s->w : s->w - 2 * lines, h = top ? s->h - 2 * lines : s->h, shape = w * 1000 / h;
  const short *k = top ? WIDE : NARROW;
  for (int i = 0; i < (top ? (int)(sizeof WIDE / sizeof *WIDE) : (int)(sizeof NARROW / sizeof *NARROW)); i++) { int d = shape - k[i]; if (d < 0) d = -d; if (d * 100 <= k[i] * 2) return 1; }
  return 0;
}
static void look_for(const glow_source *s, int top, u32 ticks)
{
  int n = top ? s->h : s->w, limit = n / 5, a = 0, b = 0;
  while (a < limit && black_line(s, top, a)) a += 2;
  while (b < limit && black_line(s, top, n - 1 - b)) b += 2;
  if (a >= limit && b >= limit) return;                /* a dark picture says nothing */
  int least = a < b ? a : b, apart = a < b ? b - a : a - b, cut = bar[top].cut;
  if (least * 100 < n) least = 0;                      /* a row or two are the coder's */
  if (((least + 2) << 16) / n < cut) { bar[top].cut = 0; bar[top].count = 0; cut = 0; }      /* there is something in them */
  if (!least || apart > (n / 100 > 4 ? n / 100 : 4) || !shape_known(s, top, least)) { bar[top].count = 0; return; }
  if (cut) return;
  int d = least - bar[top].maybe;
  if (!bar[top].count || d > 2 || d < -2) { bar[top].maybe = least; bar[top].count = 1; bar[top].since = ticks; return; }
  if (least < bar[top].maybe) bar[top].maybe = least;
  if (++bar[top].count >= SEEN_LEAST && ticks - bar[top].since >= WAIT_MS) {
    bar[top].cut = (bar[top].maybe << 16) / n;
    os_log("[glow] the film has bars of its own: %d of %d %s on each side", bar[top].maybe, n, top ? "rows" : "columns");
  }
}
void glow_bars(const glow_source *s, u32 ticks)
{
  if (s->w < 160 || s->h < 90) return;
  os_lock(LOCK_GLOW);
  look_for(s, 1, ticks); look_for(s, 0, ticks);
  os_unlock(LOCK_GLOW);
}
void glow_cut(float *side, float *top)
{
  os_lock(LOCK_GLOW);
  *side = (float)bar[0].cut / 65536; *top = (float)bar[1].cut / 65536;
  os_unlock(LOCK_GLOW);
}
void glow_new(const char *id)
{
  os_lock(LOCK_GLOW);
  if (!id[0] || !str_eq(id, film)) { memset(bar, 0, sizeof bar); str_copy(film, sizeof film, id); memset(next.y, 16, sizeof next.y); memset(next.u, 128, sizeof next.u); memset(next.v, 128, sizeof next.v); given++; }
  else bar[0].count = bar[1].count = 0;
  os_unlock(LOCK_GLOW);
}

/* ---- the cells ---- */
typedef struct { int x, y, w, h; } inner;
static inner without_bars(const glow_source *s)
{
  int side = (int)(((u32)bar[0].cut * (u32)s->w) >> 16), top = (int)(((u32)bar[1].cut * (u32)s->h) >> 16);
  inner r = { side, top, s->w - 2 * side, s->h - 2 * top };
  return r;
}
/* the mean of 4 x 4 places of each cell: 2304 bytes are read of a picture */
static void mean_of(const u8 *p, int row, int step, inner r, u8 *out)
{
  for (int j = 0; j < GLOW_H; j++) for (int i = 0; i < GLOW_W; i++) {
    int sum = 0;
    for (int b = 0; b < 4; b++) {
      const u8 *line = p + (r.y + (r.h * (8 * j + 2 * b + 1)) / (8 * GLOW_H)) * row;
      for (int a = 0; a < 4; a++) sum += line[(r.x + (r.w * (8 * i + 2 * a + 1)) / (8 * GLOW_W)) * step];
    }
    out[j * GLOW_W + i] = (u8)((sum + 8) >> 4);
  }
}
void glow_measure_y(const glow_source *s, u8 *y) { mean_of(s->y, s->y_row, 1, without_bars(s), y); }
void glow_measure_uv(const glow_source *s, u8 *u, u8 *v)
{
  inner r = without_bars(s);
  r.x /= 2; r.y /= 2; r.w /= 2; r.h /= 2;
  mean_of(s->u, s->uv_row, s->step, r, u); mean_of(s->v, s->uv_row, s->step, r, v);
}
void glow_measure(const glow_source *s, glow_cells *out) { glow_measure_y(s, out->y); glow_measure_uv(s, out->u, out->v); }
void glow_give(const glow_cells *c) { os_lock(LOCK_GLOW); next = *c; given++; os_unlock(LOCK_GLOW); }

/* ---- drawing ---- */
static float within(float v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
int glow_step(u32 ticks)
{
  static glow_cells aim;
  u32 gone = ticks - step_at;
  float k = gone > 600 ? 1 : (float)gone / (300 + (float)gone), far = 0;      /* a third of a second behind the film */
  os_lock(LOCK_GLOW);
  aim = next; taken = given;
  os_unlock(LOCK_GLOW);
  step_at = ticks;
  for (int i = 0; i < GLOW_CELLS; i++) {
    float l = ((float)aim.y[i] - 16) * 1.1644f, u = (float)aim.u[i] - 128, v = (float)aim.v[i] - 128;      /* BT.601, as draw.c has it */
    float rgb[3] = { within(l + 1.596f * v), within(l - 0.3918f * u - 0.813f * v), within(l + 2.0172f * u) };
    for (int c = 0; c < 3; c++) { float d = rgb[c] - is[i][c]; is[i][c] += d * k; d *= 1 - k; if (d < 0) d = -d; if (d > far) far = d; }
  }
  on_way = far > 1.5f;
  return on_way;
}
int glow_due(u32 ticks) { return glow_wanted && (on_way || taken != given) && ticks - step_at >= 66; }

void glow_at(float u, float v, float rgb[3])
{
  float x = u * GLOW_W - 0.5f, y = v * GLOW_H - 0.5f;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x > GLOW_W - 1) x = GLOW_W - 1;
  if (y > GLOW_H - 1) y = GLOW_H - 1;
  int i = (int)x, j = (int)y, i2 = i < GLOW_W - 1 ? i + 1 : i, j2 = j < GLOW_H - 1 ? j + 1 : j;
  float fx = x - (float)i, fy = y - (float)j;
  for (int c = 0; c < 3; c++) {
    float a = is[j * GLOW_W + i][c] * (1 - fx) + is[j * GLOW_W + i2][c] * fx, b = is[j2 * GLOW_W + i][c] * (1 - fx) + is[j2 * GLOW_W + i2][c] * fx;
    rgb[c] = a * (1 - fy) + b * fy;
  }
}
