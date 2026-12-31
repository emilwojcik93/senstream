/* subs.c - see subs.h. The text comes from the network: every read of it is bounded by its end. */
#include "subs.h"
#include "os.h"

#define TEXT_MOST (16u << 20)                          /* of a file */
#define CUES_MOST 20000
#define CUE_TEXT 600                                   /* bytes of one cue's words */
#define ON_MOST 4                                      /* cues seen at once */
#define LINES_MOST 4                                   /* of one cue */
#define ROWS_MOST 8                                    /* of all that are seen at once */
#define QUADS_MOST 866                                 /* a third of draw.c's 6 * 2600 corners */
#define NO_COLOUR 0xFFFFFFFFu
#define NBSP 1                                         /* in the kept text: a space that no line is broken at */
#define NEVER 0xFFFFFFFFu
#define EDGE_SPACE 12.0f

const sub_colour SUB_COLOURS[SUB_COLOUR_COUNT] = {
  { "White", 0xFFFFFF }, { "Light grey", 0xC8C8C8 }, { "Yellow", 0xFFFF00 }, { "Soft yellow", 0xF5E08C }, { "Green", 0x40E040 },
  { "Cyan", 0x40E8F0 }, { "Blue", 0x5090FF }, { "Magenta", 0xF060E0 }, { "Red", 0xFF4040 }, { "Orange", 0xFFA030 }
};

typedef struct { u32 from, to, reach, at, rgb, top; } cue;     /* reach: the latest end of this one and all before it */
typedef struct { cue *cues; char *text; int n; } set;          /* one block: this, the cues, the text */

/* ---- the lock ----
 * os.h has none to spare. It is held for a swap of a pointer or for one frame's drawing, so waiting by sleeping will do. */
static int busy;
static void lock(void) { while (__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) os_sleep(1); }
static void unlock(void) { __atomic_store_n(&busy, 0, __ATOMIC_RELEASE); }

/* all of these under the lock */
static set *now;
static u32 loads;                                      /* a new number for each set, so that what was drawn of the old one does not count */
typedef struct { u32 loads; int n, on[ON_MOST]; } seen;
static seen found;
static u32 since, until;                               /* found holds for since <= t < until */
static seen drawn;
static sub_look drawn_look;

/* ---- letters in ---- */
static const u16 CP1250[128] = {
  0x20AC, 0, 0x201A, 0, 0x201E, 0x2026, 0x2020, 0x2021, 0, 0x2030, 0x160, 0x2039, 0x15A, 0x164, 0x17D, 0x179,
  0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0, 0x2122, 0x161, 0x203A, 0x15B, 0x165, 0x17E, 0x17A,
  0xA0, 0x2C7, 0x2D8, 0x141, 0xA4, 0x104, 0xA6, 0xA7, 0xA8, 0xA9, 0x15E, 0xAB, 0xAC, 0xAD, 0xAE, 0x17B,
  0xB0, 0xB1, 0x2DB, 0x142, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0x105, 0x15F, 0xBB, 0x13D, 0x2DD, 0x13E, 0x17C,
  0x154, 0xC1, 0xC2, 0x102, 0xC4, 0x139, 0x106, 0xC7, 0x10C, 0xC9, 0x118, 0xCB, 0x11A, 0xCD, 0xCE, 0x10E,
  0x110, 0x143, 0x147, 0xD3, 0xD4, 0x150, 0xD6, 0xD7, 0x158, 0x16E, 0xDA, 0x170, 0xDC, 0xDD, 0x162, 0xDF,
  0x155, 0xE1, 0xE2, 0x103, 0xE4, 0x13A, 0x107, 0xE7, 0x10D, 0xE9, 0x119, 0xEB, 0x11B, 0xED, 0xEE, 0x10F,
  0x111, 0x144, 0x148, 0xF3, 0xF4, 0x151, 0xF6, 0xF7, 0x159, 0x16F, 0xFA, 0x171, 0xFC, 0xFD, 0x163, 0x2D9
};

/* one UTF-8 letter; 0: these bytes are none */
static int utf8(const u8 *p, const u8 *end, u32 *code)
{
  u32 c = *p, least;
  int more;
  if (c < 0x80) { *code = c; return 1; }
  if (c >= 0xC2 && c <= 0xDF) more = 1, least = 0x80, c &= 0x1F;
  else if (c >= 0xE0 && c <= 0xEF) more = 2, least = 0x800, c &= 0x0F;
  else if (c >= 0xF0 && c <= 0xF4) more = 3, least = 0x10000, c &= 0x07;
  else return 0;
  if (end - p <= more) return 0;
  for (int i = 1; i <= more; i++) {
    if ((p[i] & 0xC0) != 0x80) return 0;
    c = c << 6 | (p[i] & 0x3F);
  }
  if (c < least || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return 0;
  *code = c;
  return more + 1;
}
/* two letters of a Windows-1250 file can look like one of UTF-8 ("O" with acute, "l" with stroke), so the file is judged as a whole */
static int is_1250(const u8 *p, const u8 *end)
{
  u32 good = 0, bad = 0, c;
  if (end - p >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) return 0;
  while (p < end) {
    int k = utf8(p, end, &c);
    if (!k) bad++, p++;
    else { if (k > 1) good++; p += k; }
  }
  return bad > good;
}

/* the words of the cue that is being read */
typedef struct { int n, space, full; u32 rgb, top; char s[CUE_TEXT + 1]; } words;

static void put(words *w, u32 c)
{
  u8 b[4];
  int k, lead;
  if (c == ' ' || c == '\t') { w->space = 1; return; }
  if (c == '\n') { if (w->n && w->s[w->n - 1] != '\n' && !w->full && w->n < CUE_TEXT) w->s[w->n++] = '\n'; w->space = 0; return; }
  if (c == 0xA0) c = NBSP;                             /* the font has no glyph for it */
  else if (c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0xAD || (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x2069)
           || c == 0xFEFF || (c >= 0xD800 && c < 0xE000) || c > 0x10FFFF) return;
  else if (c == 0x266A || c == 0x266B) c = '#';        /* notes are not in the font either */
  if (c < 0x80) b[0] = (u8)c, k = 1;
  else if (c < 0x800) b[0] = (u8)(0xC0 | c >> 6), b[1] = (u8)(0x80 | (c & 63)), k = 2;
  else if (c < 0x10000) b[0] = (u8)(0xE0 | c >> 12), b[1] = (u8)(0x80 | (c >> 6 & 63)), b[2] = (u8)(0x80 | (c & 63)), k = 3;
  else b[0] = (u8)(0xF0 | c >> 18), b[1] = (u8)(0x80 | (c >> 12 & 63)), b[2] = (u8)(0x80 | (c >> 6 & 63)), b[3] = (u8)(0x80 | (c & 63)), k = 4;
  lead = w->space && w->n && w->s[w->n - 1] != '\n';
  w->space = 0;
  if (w->full || w->n + lead + k > CUE_TEXT) { w->full = 1; return; }
  if (lead) w->s[w->n++] = ' ';
  for (int i = 0; i < k; i++) w->s[w->n++] = (char)b[i];
}

static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
/* does p..e begin with `what` (in small letters)? */
static int begins(const u8 *p, const u8 *e, const char *what)
{
  for (; *what; what++, p++) if (p >= e || low(*p) != *what) return 0;
  return 1;
}
static int hex(int c) { c = low(c); return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

static u32 colour_of(const u8 *p, const u8 *e)
{
  static const struct { const char *name; u32 rgb; } NAMED[] = {
    { "white", 0xFFFFFF }, { "yellow", 0xFFFF00 }, { "red", 0xFF0000 }, { "lime", 0x00FF00 }, { "green", 0x00C000 }, { "cyan", 0x00FFFF },
    { "aqua", 0x00FFFF }, { "blue", 0x4080FF }, { "magenta", 0xFF00FF }, { "fuchsia", 0xFF00FF }, { "orange", 0xFFA500 }, { "gray", 0x808080 }, { "grey", 0x808080 }
  };
  u32 v = 0;
  int i = 0;
  if (p < e && *p == '#') p++;
  else for (u32 k = 0; k < sizeof NAMED / sizeof *NAMED; k++) if (begins(p, e, NAMED[k].name)) return NAMED[k].rgb;
  while (p < e && i < 7 && hex(*p) >= 0) v = v << 4 | (u32)hex(*p++), i++;
  return i == 6 ? v : NO_COLOUR;
}

/* "<...>" at p: how long it is; 0: it is just a "<" */
static int tag(words *w, const u8 *p, const u8 *e)
{
  const u8 *q = p + 1;
  if (q >= e || !(*q == '/' || (low(*q) >= 'a' && low(*q) <= 'z') || (*q >= '0' && *q <= '9'))) return 0;
  while (q < e && *q != '>' && *q != '<') q++;
  if (q >= e || *q != '>') return 0;
  if (begins(p, q, "<br")) put(w, '\n');
  else if (begins(p, q, "<font") && w->rgb == NO_COLOUR)
    for (const u8 *c = p + 5; c < q; c++) {
      if (!begins(c, q, "color")) continue;
      for (c += 5; c < q && (*c == ' ' || *c == '=' || *c == '"' || *c == '\''); c++) {}
      w->rgb = colour_of(c, q);
      break;
    }
  return (int)(q - p) + 1;
}
/* "{\...}" at p: how long it is; 0: it is none */
static int code(words *w, const u8 *p, const u8 *e)
{
  const u8 *q = p + 2;
  if (p + 1 >= e || p[1] != '\\') return 0;
  while (q < e && *q != '}') q++;
  if (q >= e) return 0;
  for (const u8 *c = p + 1; c + 2 < q; c++) {          /* \an7 to \an9, and the old \a5 to \a7 */
    if (c[0] != '\\' || c[1] != 'a') continue;
    if (c[2] == 'n') { if (c + 3 < q && c[3] >= '7' && c[3] <= '9') w->top = 1; }
    else if (c[2] >= '5' && c[2] <= '7') w->top = 1;
  }
  return (int)(q - p) + 1;
}
/* "&...;" at p */
static int entity(words *w, const u8 *p, const u8 *e)
{
  static const struct { const char *name; u32 code; } NAMED[] = {
    { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&quot;", '"' }, { "&apos;", '\'' }, { "&nbsp;", 0xA0 }, { "&lrm;", 0x200E }, { "&rlm;", 0x200F }
  };
  for (u32 k = 0; k < sizeof NAMED / sizeof *NAMED; k++)
    if (begins(p, e, NAMED[k].name)) { put(w, NAMED[k].code); return (int)strlen(NAMED[k].name); }
  if (p + 2 < e && p[1] == '#') {
    const u8 *q = p + 2;
    u32 base = 10, v = 0;
    int any = 0;
    if (low(*q) == 'x') base = 16, q++;
    for (; q < e && hex(*q) >= 0 && (u32)hex(*q) < base; q++, any = 1) if (v <= 0x10FFFF) v = v * base + (u32)hex(*q);
    if (any && q < e && *q == ';') { put(w, v); return (int)(q - p) + 1; }
  }
  return 0;
}

/* a line of a cue's text */
static void line(words *w, const u8 *p, const u8 *e, int old)
{
  put(w, '\n');
  while (p < e) {
    u32 c;
    int k = *p == '<' ? tag(w, p, e) : *p == '{' ? code(w, p, e) : *p == '&' ? entity(w, p, e) : 0;
    if (k) { p += k; continue; }
    if (*p == '\\' && p + 1 < e && (p[1] == 'N' || p[1] == 'n' || p[1] == 'h')) { put(w, p[1] == 'h' ? 0xA0 : '\n'); p += 2; continue; }
    if (*p < 0x80) c = *p++;
    else if (!old && (k = utf8(p, e, &c))) p += k;
    else c = CP1250[*p++ - 0x80];
    put(w, c);
  }
}

/* ---- times ---- */
static const u8 *blanks(const u8 *p, const u8 *e) { while (p < e && (*p == ' ' || *p == '\t')) p++; return p; }
/* [h:]mm:ss[.,]mmm; 0: there is none here */
static const u8 *when(const u8 *p, const u8 *e, u32 *ms)
{
  u32 v[3] = { 0, 0, 0 }, part = 0;
  int parts = 0;
  for (;;) {
    int digits = 0;
    for (v[parts] = 0; p < e && *p >= '0' && *p <= '9'; p++, digits++) if (v[parts] < 100000) v[parts] = v[parts] * 10 + (u32)(*p - '0');
    if (!digits) return 0;
    if (++parts == 3 || p >= e || *p != ':') break;
    p++;
  }
  if (parts < 2) return 0;
  if (p < e && (*p == ',' || *p == '.')) {
    u32 unit = 100;
    for (p++; p < e && *p >= '0' && *p <= '9'; p++, unit /= 10) part += (u32)(*p - '0') * unit;
  }
  u32 h = parts == 3 ? v[0] : 0, m = v[parts - 2], s = v[parts - 1];
  if (h > 999 || m > 999 || s > 999) return 0;
  *ms = h * 3600000u + m * 60000u + s * 1000u + part;
  return p;
}
/* WebVTT's "line:5%" or "line:0": near the top */
static int at_top(const u8 *p, const u8 *e)
{
  for (; p < e; p++) {
    if (!begins(p, e, "line:")) continue;
    u32 v = 0;
    int digits = 0;
    for (p += 5; p < e && *p >= '0' && *p <= '9'; p++, digits++) if (v < 1000) v = v * 10 + (u32)(*p - '0');
    while (p < e && ((*p >= '0' && *p <= '9') || *p == '.')) p++;
    return digits && (p < e && *p == '%' ? v <= 20 : v <= 3);
  }
  return 0;
}
/* 0: not a line with times. *good 0: the cue is not to be kept */
static int times(const u8 *p, const u8 *e, u32 *from, u32 *to, u32 *top, int *good)
{
  p = when(blanks(p, e), e, from);
  if (!p) return 0;
  p = blanks(p, e);
  if (!begins(p, e, "-->")) return 0;
  p = when(blanks(p + 3, e), e, to);
  *good = p && *to > *from;
  *top = p ? (u32)at_top(p, e) : 0;
  return 1;
}

/* ---- the file ---- */
/* the line at p, without its end: gives where the next one begins */
static const u8 *next_line(const u8 *p, const u8 *end, const u8 **e)
{
  while (p < end && *p != '\n' && *p != '\r') p++;
  *e = p;
  if (p < end && *p == '\r') p++;
  if (p < end && *p == '\n' && (p == *e || p[-1] == '\r')) p++;
  return p;
}
static int number_only(const u8 *p, const u8 *e)
{
  p = blanks(p, e);
  if (p >= e) return 0;
  while (p < e && *p >= '0' && *p <= '9') p++;
  return blanks(p, e) == e;
}

typedef struct { cue *cues; char *text; int n; u32 bytes; } out;        /* cues 0: only counting */
static void keep(out *o, words *w, u32 from, u32 to)
{
  while (w->n && (w->s[w->n - 1] == '\n' || w->s[w->n - 1] == ' ')) w->n--;
  if (!w->n || o->n >= CUES_MOST) return;
  if (o->cues) {
    cue *c = &o->cues[o->n];
    c->from = from; c->to = to; c->at = o->bytes; c->rgb = w->rgb; c->top = w->top;
    memcpy(o->text + o->bytes, w->s, (size_t)w->n);
    o->text[o->bytes + (u32)w->n] = 0;
  }
  o->n++;
  o->bytes += (u32)w->n + 1;
}

static void parse(const u8 *p, const u8 *end, out *o)
{
  int old = is_1250(p, end), vtt, block_start = 1, skipping = 0, in_cue = 0, good = 0;
  u32 from = 0, to = 0;
  words w = { 0, 0, 0, NO_COLOUR, 0, { 0 } };
  if (end - p >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) p += 3;
  vtt = begins(p, end, "webvtt");
  while (p < end) {
    const u8 *e, *s = p;
    u32 f, t, top;
    int g;
    p = next_line(p, end, &e);
    if (blanks(s, e) == e) {
      if (in_cue && good) keep(o, &w, from, to);
      in_cue = skipping = 0; block_start = 1;
      continue;
    }
    if (skipping) continue;
    if (vtt && block_start && (begins(s, e, "note") || begins(s, e, "style") || begins(s, e, "region"))) {
      const u8 *a = s + (low(*s) == 'n' ? 4 : low(*s) == 's' ? 5 : 6);
      if (a >= e || *a == ' ' || *a == '\t') { skipping = 1; continue; }
    }
    block_start = 0;
    if (times(s, e, &f, &t, &top, &g)) {
      if (in_cue && good) keep(o, &w, from, to);       /* no empty line before this one */
      from = f; to = t; good = g; in_cue = 1;
      w.n = 0; w.space = 0; w.full = 0; w.rgb = NO_COLOUR; w.top = top;
      continue;
    }
    if (!in_cue) continue;
    if (number_only(s, e) && p < end) {                /* the next cue's number, if times follow */
      const u8 *e2;
      next_line(p, end, &e2);
      if (times(p, e2, &f, &t, &top, &g)) continue;
    }
    line(&w, s, e, old);
  }
  if (in_cue && good) keep(o, &w, from, to);
}

/* by start, and by place in the file; a heap sort, which needs no room */
static int after(const cue *a, const cue *b) { return a->from != b->from ? a->from > b->from : a->at > b->at; }
static void sink(cue *c, int i, int n)
{
  cue x = c[i];
  for (int k; (k = 2 * i + 1) < n; i = k) {
    if (k + 1 < n && after(&c[k + 1], &c[k])) k++;
    if (!after(&c[k], &x)) break;
    c[i] = c[k];
  }
  c[i] = x;
}
static void sort(cue *c, int n)
{
  for (int i = n / 2 - 1; i >= 0; i--) sink(c, i, n);
  for (int i = n - 1; i > 0; i--) {
    cue x = c[0]; c[0] = c[i]; c[i] = x;
    sink(c, 0, i);
  }
  for (int i = 0; i < n; i++) c[i].reach = i && c[i - 1].reach > c[i].to ? c[i - 1].reach : c[i].to;
}

static void replace(set *s)
{
  lock();
  set *old = now;
  now = s;
  loads++;
  unlock();
  if (old) os_free(old);                               /* no one holds it: it is only read under the lock */
}
void subs_clear(void) { replace(0); }
int subs_there(void) { return now != 0; }

int subs_load(const char *text, u32 n)
{
  const u8 *p = (const u8 *)text;
  out o = { 0, 0, 0, 0 };
  set *s = 0;
  if (p && n && n <= TEXT_MOST) parse(p, p + n, &o);   /* once to count, once to keep */
  if (o.n) s = os_alloc(sizeof *s + (size_t)o.n * sizeof(cue) + o.bytes);
  if (s) {
    s->cues = (cue *)(void *)(s + 1);
    s->text = (char *)(s->cues + o.n);
    s->n = o.n;
    out k = { s->cues, s->text, 0, 0 };
    parse(p, p + n, &k);
    sort(s->cues, s->n);
  }
  int count = s ? s->n : 0;
  replace(s);
  return count;
}

/* ---- what is to be seen ---- */
/* under the lock: fills `found` for the film's time ms */
static void look_up(u32 ms, int delay)
{
  u32 t = ms;
  int early = delay > 0 && (u32)delay > ms;
  if (delay > 0) t = ms - (u32)delay;
  else t = ms + (0u - (u32)delay);
  if (!now || early) { found.loads = loads; found.n = 0; since = until = 0; return; }
  if (found.loads == loads && t >= since && t < until) return;
  int a = 0, b = now->n;
  while (a < b) { int m = (a + b) / 2; if (now->cues[m].from <= t) a = m + 1; else b = m; }
  since = t;
  until = a < now->n ? now->cues[a].from : NEVER;
  found.loads = loads;
  found.n = 0;
  for (int i = a - 1; i >= 0 && now->cues[i].reach > t; i--) {
    if (now->cues[i].to <= t) continue;
    if (now->cues[i].to < until) until = now->cues[i].to;
    if (found.n < ON_MOST) found.on[found.n++] = i;    /* the latest ones, if there are more */
  }
  for (int i = 0, k = found.n - 1; i < k; i++, k--) { int x = found.on[i]; found.on[i] = found.on[k]; found.on[k] = x; }
}

int subs_change(u32 ms, const sub_look *look)
{
  int differs;
  lock();
  look_up(ms, look->delay);
  differs = found.n != drawn.n || (found.n && found.loads != drawn.loads);
  for (int i = 0; !differs && i < found.n; i++) differs = found.on[i] != drawn.on[i];
  if (!differs && found.n)
    differs = look->size != drawn_look.size || look->colour != drawn_look.colour || look->edge != drawn_look.edge || look->back != drawn_look.back
              || look->place != drawn_look.place;
  unlock();
  return differs;
}

/* ---- drawing. All that follows is the drawing thread's alone, under the lock ---- */
static int font;                                       /* SMALL, NORMAL or BIG */
static float px;                                       /* the letters' height */

static float width(const char *s)
{
#ifdef D_TEXT_SCALED
  if (px == 32 || px == 48) return d_width(font, s) * px / 40;
#endif
  return d_width(font, s);
}
static void text(float x, float y, const char *s, u32 rgb)
{
#ifdef D_TEXT_SCALED
  float d_text_scaled(float, float, float, const char *, u32, float);
  if (px == 32 || px == 48) { d_text_scaled(px, x, y, s, rgb, 1); return; }
#endif
  d_text(font, x, y, s, 100000, rgb, 1);
}

/* a word, or a piece of one that is wider than the place */
typedef struct { u16 at, n; float w; int space; } piece;       /* space: there is one before it */
static piece pieces[CUE_TEXT];
static int piece_count;
static char flat[CUE_TEXT + 1];                        /* the cue's text with plain spaces */
static const char *kept;                               /* the same as it was loaded, which tells the spaces that must not be broken */
static float space_wide;

static float measure(int at, int n)
{
  char t[CUE_TEXT + 1];
  memcpy(t, flat + at, (size_t)n);
  t[n] = 0;
  return width(t);
}
static int letter_length(const char *s) { int n = 1; while (((u8)s[n] & 0xC0) == 0x80) n++; return n; }

/* the pieces from `at` to `end` of the text; most: the widest a line can be */
static void cut(int at, int end, float most)
{
  int space = 0;
  while (at < end) {
    if (kept[at] == ' ' || kept[at] == '\n') { space = 1; at++; continue; }
    int e = at;
    while (e < end && kept[e] != ' ' && kept[e] != '\n') e++;
    while (at < e && piece_count < CUE_TEXT) {
      int n = e - at;
      float w = measure(at, n);
      if (w > most) {                                  /* as many letters as fit, one at least */
        n = 0; w = 0;
        while (at + n < e) {
          int k = letter_length(flat + at + n);
          float one = measure(at + n, k);
          if (n && w + one > most) break;
          n += k; w += one;
        }
      }
      piece *p = &pieces[piece_count++];
      p->at = (u16)at; p->n = (u16)n; p->w = w; p->space = space;
      space = 0; at += n;
    }
    at = e;
  }
}
/* lines of at most `most` out of pieces[a..b): gives how many; ends: where each stops */
static int fill(int a, int b, float most, int *ends)
{
  int n = 0;
  float at = 0;
  for (int i = a; i < b; i++) {
    float w = pieces[i].w + (i > a && pieces[i].space ? space_wide : 0);
    if (i > a && at + w > most) {
      if (ends && n < LINES_MOST) ends[n] = i;
      n++; at = pieces[i].w;
    } else at += w;
  }
  if (b > a) { if (ends && n < LINES_MOST) ends[n] = b; n++; }
  return n;
}
static void join(char *to, int a, int b)
{
  int o = 0;
  for (int i = a; i < b; i++) {
    if (i > a && pieces[i].space) to[o++] = ' ';
    memcpy(to + o, flat + pieces[i].at, pieces[i].n);
    o += pieces[i].n;
  }
  to[o] = 0;
}

typedef struct { char s[CUE_TEXT + 8]; float w; u32 rgb; float x, y; } row;    /* y: its upper edge */
static row rows[ROWS_MOST + LINES_MOST];        /* the last cue is laid out before it is known to fit */

/* pieces[a..b) as lines that are about equally long, into rows[r..]; gives how many, or LINES_MOST + 1 if there would be too many */
static int balance(int a, int b, float most, int r, int room)
{
  int n = fill(a, b, most, 0), ends[LINES_MOST];
  if (n > room) return LINES_MOST + 1;
  float lowest = 0;
  for (int i = a; i < b; i++) if (pieces[i].w > lowest) lowest = pieces[i].w;
  for (int i = 0; i < 16 && most - lowest > 0.5f; i++) {       /* the narrowest width that still makes n lines */
    float m = (lowest + most) / 2;
    if (fill(a, b, m, 0) <= n) most = m; else lowest = m;
  }
  n = fill(a, b, most, ends);
  for (int i = 0, from = a; i < n; from = ends[i++]) join(rows[r + i].s, from, ends[i]);
  return n;
}

/* one cue into rows[r..]: gives how many */
static int lay_out(const char *s, float most, int r)
{
  int len = (int)strlen(s), n = 0;
  kept = s;
  for (int i = 0; i <= len; i++) flat[i] = s[i] == NBSP || s[i] == '\n' ? ' ' : s[i];
  space_wide = width(" ");
  for (int at = 0; at < len; ) {                       /* the file's own lines, each balanced by itself */
    int e = at;
    while (e < len && s[e] != '\n') e++;
    piece_count = 0;
    cut(at, e, most);
    int k = n < LINES_MOST ? balance(0, piece_count, most, r + n, LINES_MOST - n) : LINES_MOST + 1;
    if (k > LINES_MOST) { n = LINES_MOST + 1; break; }
    n += k;
    at = e + 1;
  }
  if (n <= LINES_MOST) return n;
  piece_count = 0;                                     /* too many: all of it as one run of words */
  cut(0, len, most);
  int ends[LINES_MOST];
  n = fill(0, piece_count, most, ends);
  if (n <= LINES_MOST) return balance(0, piece_count, most, r, LINES_MOST);
  for (int i = 0, from = 0; i < LINES_MOST; from = ends[i++]) join(rows[r + i].s, from, ends[i]);
  char *last = rows[r + LINES_MOST - 1].s;             /* more than can be shown: "..." says so */
  int o = (int)strlen(last);
  for (;;) {
    memcpy(last + o, "\xE2\x80\xA6", 4);
    if (!o || width(last) <= most) break;
    do o--; while (o && ((u8)last[o] & 0xC0) == 0x80);
    while (o && last[o - 1] == ' ') o--;
  }
  return LINES_MOST;
}

static int letters(const char *s) { int n = 0; for (; *s; s++) if (*s != ' ' && ((u8)*s & 0xC0) != 0x80) n++; return n; }
static float whole(float v) { int i = (int)v; return (float)(v < (float)i ? i - 1 : i); }

void subs_draw(u32 ms, const sub_look *look, rect film, rect room, float lift)
{
  static const float HIGH[4] = { 20, 26, 40, 40 };
  static const signed char AROUND[8][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 }, { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
  lock();
  look_up(ms, look->delay);
  drawn = found;
  drawn_look = *look;
  if (!found.n) { unlock(); return; }

  int size = look->size < 0 ? 0 : look->size > 3 ? 3 : look->size;
  font = size == 0 ? SMALL : size == 1 ? NORMAL : BIG;
  px = HIGH[size];
#ifdef D_TEXT_SCALED
  if (size == 2) px = 32; else if (size == 3) px = 48;
#endif
  if (film.w <= 0 || film.h <= 0) film = room;
  float step = whole(px * 1.3f), pad = whole(px / 4), most = film.w - 2 * (EDGE_SPACE + pad);
  if (most < px) most = px;

  /* first all rows: those at the foot from 0 on, then those at the head, each in the order they stand on the screen */
  int n = 0, head = 0;
  for (int pass = 0; pass < 2; pass++) {
    if (pass) head = n;
    for (int i = 0; i < found.n; i++) {
      /* at the foot the earliest cue is the lowest, so that it stays where it is when another comes */
      const cue *c = &now->cues[found.on[pass ? i : found.n - 1 - i]];
      if ((c->top || look->place == 2) != pass || n >= ROWS_MOST) continue;
      int k = lay_out(now->text + c->at, most, n);
      if (n + k > ROWS_MOST) continue;
      u32 rgb = look->colour > 0 && look->colour < SUB_COLOUR_COUNT ? SUB_COLOURS[look->colour].rgb : c->rgb != NO_COLOUR ? c->rgb : SUB_COLOURS[0].rgb;
      for (int j = 0; j < k; j++) rows[n + j].rgb = rgb;
      n += k;
    }
  }

  float floor = room.y + room.h - (lift > EDGE_SPACE ? lift : EDGE_SPACE);     /* nothing goes below this */
  float height = (float)head * step, under = film.y + film.h, top = under - EDGE_SPACE - height;
  if (top + height > floor) top = floor - height;
  if (look->place == 1 && under + height + EDGE_SPACE <= floor) top = under + EDGE_SPACE / 2;
  if (top < room.y) top = room.y;
  for (int i = 0; i < n; i++) rows[i].y = whole(i < head ? top + (float)i * step : film.y + EDGE_SPACE + (float)(i - head) * step);

  /* the letters of each pass count against the frame's corners: a thinner outline, then none, and at the last fewer rows */
  int count = 0, shown = 0, boxes = look->back == 1 || look->back == 2;
  for (int i = 0, sum = 0; i < n; i++) {
    rows[i].w = width(rows[i].s);
    rows[i].x = whole(film.x + (film.w - rows[i].w) / 2);
    int k = letters(rows[i].s);
    sum += k + boxes;
    if (sum > QUADS_MOST) break;
    count += k; shown = i + 1;
  }
  int spare = count ? (QUADS_MOST - boxes * shown) / count - 1 : 0;
  int edges = look->edge == 1 ? spare >= 8 ? 8 : spare >= 4 ? 4 : spare >= 1 ? 1 : 0 : look->edge == 2 && spare >= 1 ? 1 : 0;
  float o = whole((px + 8) / 16);

  rect old = d_clip(room);
  for (int i = 0; boxes && i < shown; i++)
    d_box(rows[i].x - pad, rows[i].y, rows[i].w + 2 * pad, step, 0, 0, look->back == 1 ? 0.45f : 0.8f);
  for (int i = 0; i < shown; i++)                      /* all edges before all letters, so that no edge lies on a letter */
    for (int k = 0; k < edges; k++) {
      float dx = edges == 1 ? o : (float)AROUND[k][0] * o, dy = edges == 1 ? o : (float)AROUND[k][1] * o;
      text(rows[i].x + dx, rows[i].y + px + dy, rows[i].s, 0);
    }
  for (int i = 0; i < shown; i++) text(rows[i].x, rows[i].y + px, rows[i].s, rows[i].rgb);
  d_clip(old);
  unlock();
}
