/* back.c - see back.h. The window lies over the unit's video plane and is see-through where the picture is, so all of this is drawn only beside it,
 * and over the black bars that some films bring along. */
#include "back.h"
#include "glow.h"
#include "jelly.h"
#include "os.h"

static rect all, pic;                                  /* the room, and the picture in it */
static int mode;
static float power;                                    /* 1: as bright as it looks best in the dark, at a setting of 60 */

static float held(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static u32 lit(const float c[3], float by) { u32 r = 0; for (int i = 0; i < 3; i++) r = r << 8 | (u32)held(c[i] * by, 0, 255); return r; }

/* the light that the picture throws around itself: the colours of its nearest edge, softer and darker the further away */
static u32 light(float x, float y)
{
  float cx = held(x, pic.x, pic.x + pic.w), cy = held(y, pic.y, pic.y + pic.h), dx = x > cx ? x - cx : cx - x, dy = y > cy ? y - cy : cy - y;
  float far = held((dx > dy ? dx + 0.4f * dy : dy + 0.4f * dx) / (0.36f * all.h), 0, 1), k = 1 - far;
  float u = (cx - pic.x) / pic.w, v = held((cy - pic.y) / pic.h, 0.07f, 0.93f), wide = 0.03f + 0.16f * far, sum[3] = { 0, 0, 0 };
  for (int i = -2; i <= 2; i++) {
    float c[3], along = (float)i * wide;
    if (dy >= dx) glow_at(held(u + along, 0, 1), v, c); else glow_at(held(u, 0.05f, 0.95f), held(v + along, 0, 1), c);
    for (int n = 0; n < 3; n++) sum[n] += c[n] * (i ? 0.175f : 0.3f);
  }
  return lit(sum, (0.05f + 0.65f * k * k) * power);
}
/* the film once more, blurred, as large as the whole room, and darker */
static u32 blurred(float x, float y)
{
  float shape = pic.w / pic.h, room = all.w / all.h, u = (x - all.x) / all.w, v = (y - all.y) / all.h, c[3];
  if (shape > room) u = 0.5f + (u - 0.5f) * room / shape; else v = 0.5f + (v - 0.5f) * shape / room;
  glow_at(u, v, c);
  return lit(c, 0.42f * power);
}
static u32 colour(float x, float y) { return mode == BACK_GLOW ? light(x, y) : blurred(x, y); }

static void solid(float x, float y, float w, float h, u32 rgb) { u32 all4[4] = { rgb, rgb, rgb, rgb }; if (w > 0 && h > 0) d_shade(x, y, w, h, all4); }      /* d_box has soft edges: what is behind would shine through beside the film */
static void part(float x, float y, float w, float h, int nx, int ny)
{
  u32 line[2][25];
  if (w <= 0 || h <= 0) return;
  for (int j = 0; j <= ny; j++) {
    float y1 = y + h * (float)j / (float)ny, y0 = y + h * (float)(j - 1) / (float)ny;
    for (int i = 0; i <= nx; i++) line[j & 1][i] = colour(x + w * (float)i / (float)nx, y1);
    if (j) for (int i = 0; i < nx; i++) {
      float x0 = x + w * (float)i / (float)nx, x1 = x + w * (float)(i + 1) / (float)nx;
      u32 at[4] = { line[~j & 1][i], line[~j & 1][i + 1], line[j & 1][i], line[j & 1][i + 1] };
      d_shade(x0, y0, x1 - x0, y1 - y0, at);
    }
  }
}

rect back_draw(int kind, rect room, rect film, int art, float aspect, u32 rgb, int light, u32 ticks)
{
  static float side_is, top_is; static u32 before;
  float side = 0, top = 0;
  int none = film.w <= 0 || film.h <= 0, live = kind == BACK_GLOW || kind == BACK_BLUR;
  glow_wanted = kind == BACK_BLACK || kind == BACK_CAR || !light ? 0 : live ? 2 : 1;      /* a light that is off costs nothing */
  static int kind_was = -1, light_was = -1;
  static const char *const KINDS[BACK_COUNT] = { "black", "light", "blurred film", "blurred poster", "theme colour", "the car's" };
  if (!none && (kind != kind_was || light != light_was)) { kind_was = kind; light_was = light; os_log("[glow] around the film: %s, brightness %d", KINDS[kind], light); }
  if (none) { solid(room.x, room.y, room.w, room.h, 0); side_is = top_is = 0; return film; }      /* nothing of the car's is to be seen while a film is fetched */
  if (kind == BACK_CAR) return film;
  if (glow_wanted) glow_cut(&side, &top);
  float k = held((float)(ticks - before) / 250, 0, 1);      /* the bars are covered gently, and uncovered at once */
  before = ticks;
  side_is = side < side_is ? side : side_is + (side - side_is) * k; top_is = top < top_is ? top : top_is + (top - top_is) * k;
  if (side_is > 0 || top_is > 0) { film.x += film.w * side_is; film.w *= 1 - 2 * side_is; film.y += film.h * top_is; film.h *= 1 - 2 * top_is; }
  if (live) glow_step(ticks);
  all = room; pic = film; mode = kind; power = (float)light / 60;
  float theme[3] = { (float)(rgb >> 16 & 255), (float)(rgb >> 8 & 255), (float)(rgb & 255) };
  float right = room.x + room.w, low = room.y + room.h, fr = film.x + film.w, fl = film.y + film.h;
  float strip[4][4] = { { room.x, room.y, room.w, film.y - room.y }, { room.x, fl, room.w, low - fl }, { room.x, film.y, film.x - room.x, film.h }, { fr, film.y, right - fr, film.h } };
  for (int i = 0; i < 4; i++) {
    float *s = strip[i];
    if (s[2] <= 0 || s[3] <= 0) continue;
    if (live) { if (i < 2) part(s[0], s[1], s[2], s[3], 16, 7); else part(s[0], s[1], s[2], s[3], 5, 12); continue; }
    solid(s[0], s[1], s[2], s[3], kind == BACK_THEME ? lit(theme, power) : 0);
    if (kind == BACK_ART && art >= 0) { rect strip_of = { s[0], s[1], s[2], s[3] }, was = d_clip(strip_of); d_art(art, aspect, room.x, room.y, room.w, room.h, 0, 0.45f * power); d_clip(was); }
  }
  return film;
}
