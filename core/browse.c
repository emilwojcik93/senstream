/* browse.c - see browse.h.
 *
 * A frame is put together from nothing each time, and whatever can be pressed says so while it is drawn (hot). A touch is looked up in
 * what the last frame has left. LOCK_UI is held throughout, as Qt draws on another thread than it takes touches on. */
#include "browse_in.h"
#include "art.h"
#include "update.h"
#include "back.h"

item ui_queue[QUEUE_MOST];
int ui_count, ui_at;
u32 ui_from;
int ui_pick_sound, ui_pick_subs, ui_pick_light;
int (*ui_clock)(void);

float px, py, pw, ph;
int tile;
volatile int moving = 1;
u32 now;                                               /* this frame's time ... */
static u32 gone;                                       /* ... and ms since the last one */
ui_player pl;
static int player_open, settings_open, users_open, typing_login, other_server, on_search;      /* on_search: the page on top is a search */
u32 touched;                                           /* the controls over a film stay for a while after a touch */
static int update_seen, update_drawn;                  /* seen: Later was pressed, not again until the next start */

static const char UNOFFICIAL[] = "Changed for the IHU 3.0. Unofficial: not by its authors or the Jellyfin team.";

/* ---- what can be pressed ---- */
static spot spots[320];
static int spot_count;
static spot pressed;
static float press;                                    /* 0 to 1 */
static rect view;                                      /* what is clipped to */
int on_page;                                           /* what is drawn now lies on a page that scrolls */

void clip_to(float x, float y, float w, float h) { rect r = { x, y, w, h }; view = r; d_clip(r); }
float hot(int id, int a, int b, float x, float y, float w, float h)
{
  if (y < view.y) { h -= view.y - y; y = view.y; }
  if (y + h > view.y + view.h) h = view.y + view.h - y;
  if (h > 8 && spot_count < (int)(sizeof spots / sizeof *spots)) { spot s = { (short)id, a, b, x, y, w, h, on_page }; spots[spot_count++] = s; }
  return pressed.id == id && pressed.a == a && pressed.b == b ? press : 0;
}
float to(float a, float b, float ms)            /* on its way from a to b */
{
  float k = (float)gone / ms, d = b - a;
  if (k >= 1 || (d < 0.004f && d > -0.004f)) return b;
  moving = 1;
  return a + d * k;
}

/* ---- the finger, and what it moves ---- */
static struct { float y0, y1; row *r; float most; } bands[ROWS + 2];
static int band_count;
static float page_most;                                /* how far the page can go */
static float set_y, set_v;                             /* the settings' */
static float *scroll_y = &set_y, *scroll_v = &set_v;
static struct { int on, drag; float x, y, lx, ly; u32 t; row *r; float most; } finger;      /* drag 1: the page, 2: a row, 3: the bar, 4: a key, 5: the letters, 6: the film itself, 7: nothing, 8: a round button that is held, 9: nothing, its press is done */
static float letters_y, letters_h;                     /* where the letters at a library's right edge are */
static int letter_at = -1, letter_slid;                /* which one the finger is on: 0 is '#' */
static float bar_x, bar_w, bar_at = -1;                /* bar_at: where it is being pulled to, 0 to 1 */

void scroll_with(float *at, float *v) { scroll_y = at; scroll_v = v; band_count = 0; }

/* ---- the pages one has gone through ---- */
#define DEEP 12
static page *stack[DEEP], *home_next, *search_next, *trash[8];      /* _next: on its way, to take the other's place */
static int depth;
static u32 page_since;

static void throw_away(page *p)
{
  if (!p) return;
  memset(&finger, 0, sizeof finger);                   /* nothing may go on pointing into it */
  options_list_close();
  band_count = 0; scroll_y = &set_y; scroll_v = &set_v;
  p->dropped = 1;
  if (!p->busy) { page_free(p); return; }
  for (int i = 0; i < 8; i++) if (!trash[i]) { trash[i] = p; return; }      /* with none free it is never given back: small, and rare */
}
static page *new_page(int fill, const item *about, const libview *v)
{
  page *p = os_alloc(sizeof *p);
  if (!p) return 0;
  p->fill = fill;
  if (about) p->about = *about;
  if (v) p->v = *v;
  jelly_fill(p);
  return p;
}
static void open_view(int fill, const item *about, const libview *v)
{
  page *p = depth < DEEP ? new_page(fill, about, v) : 0;
  if (p) { stack[depth++] = p; page_since = now; }
}
static void open_page(int fill, const item *about) { open_view(fill, about, 0); }
static void replace_top(const libview *v)              /* the same page, looked at in another way */
{
  if (!depth) return;
  libview copy = *v;                                   /* v may lie in the page that goes */
  page *p = new_page(stack[depth - 1]->fill, &stack[depth - 1]->about, &copy);
  if (!p) return;
  throw_away(stack[depth - 1]); stack[depth - 1] = p; page_since = now;
}
static void close_pages(void) { while (depth) throw_away(stack[--depth]); throw_away(home_next); throw_away(search_next); home_next = search_next = 0; }

/* ---- how each library was looked at, while the app runs ---- */
#define VIEWS_KEPT 12
static struct { char id[36]; libview v; } views[VIEWS_KEPT];
static int view_count, view_next;
static void open_library(const item *lib)
{
  libview v;
  memset(&v, 0, sizeof v);
  v.kind = lib->number; v.sort = g_set.lib_sort; v.desc = g_set.lib_desc;
  for (int i = 0; i < view_count; i++) if (str_eq(views[i].id, lib->id)) v = views[i].v;
  open_view(FILL_LIBRARY, lib, &v);
}
static void keep_view(const item *lib, const libview *v)
{
  int k = 0;
  while (k < view_count && !str_eq(views[k].id, lib->id)) k++;
  if (k == view_count) { if (view_count < VIEWS_KEPT) view_count++; else k = view_next++ % VIEWS_KEPT; }
  str_copy(views[k].id, sizeof views[k].id, lib->id);
  views[k].v = *v; views[k].v.letter = 0;
  if (g_set.lib_sort != v->sort || g_set.lib_desc != v->desc) { g_set.lib_sort = v->sort; g_set.lib_desc = v->desc; settings_save(); }
}

/* ---- what was searched for ---- */
#define RECENT 8
static char recent[RECENT][100];
static int recent_count;
static u32 typed_at;                                   /* when the last key of a search was pressed; 0: nothing new to ask */
static void recent_save(void)
{
  static char t[RECENT * 100 + RECENT];
  int n = 0;
  for (int i = 0; i < recent_count; i++) n += fmt(t + n, (int)sizeof t - n, "%s\n", recent[i]);
  os_save("searches.txt", t, (u32)n);
}
static void recent_load(void)
{
  u32 n = 0;
  char *t = (char *)os_load("searches.txt", &n);
  recent_count = 0;
  for (u32 i = 0, k = 0; t && i < n && recent_count < RECENT; i++) {
    if (t[i] == '\n') { if (k) recent[recent_count++][k] = 0; k = 0; }
    else if (k < sizeof recent[0] - 1) recent[recent_count][k++] = t[i];
  }
  os_free(t);
}
static void remember(const char *s)                    /* the newest first, each once */
{
  int at = 0;
  if (!s[0]) return;
  while (at < recent_count && !str_eq(recent[at], s)) at++;
  if (at == recent_count && recent_count < RECENT) recent_count++;
  if (at == RECENT) at--;
  memmove(recent[1], recent[0], (size_t)at * sizeof recent[0]);
  str_copy(recent[0], sizeof recent[0], s);
  recent_save();
}
static void forget_all(void) { recent_count = 0; view_count = 0; recent_save(); }      /* they were someone's */

/* ---- typing ---- */
static char address[160], user[48], password[96];
char words[100];
int field, shift, signs;                               /* field 0: address, 1: user, 2: password, 3: what to search for, 4: none */
static char *field_text(int *cap)
{
  *cap = field == 0 ? (int)sizeof address : field == 1 ? (int)sizeof user : field == 2 ? (int)sizeof password : (int)sizeof words;
  return field == 0 ? address : field == 1 ? user : field == 2 ? password : words;
}
static const char *const KEYS[3][4] = {
  { "1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm.-/" },
  { "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM.-/" },
  { "1234567890", "!\"#$%&/()=?", "@+*'^~<>|\\:", "_-;,.{}[]" } };
enum { K_SHIFT = 1000, K_SIGNS, K_DELETE, K_SPACE };
static const struct { char key; u16 alt[8]; } ACCENTS[] = {      /* a letter held down gives these, as on a phone */
  { 'a', { 0xE0, 0xE1, 0xE2, 0xE4, 0xE5, 0xE6, 0xE3, 0x105 } }, { 'c', { 0xE7, 0x107 } }, { 'e', { 0xE9, 0xE8, 0xEA, 0xEB, 0x119 } }, { 'i', { 0xED, 0xEC, 0xEE, 0xEF } }, { 'l', { 0x142 } }, { 'n', { 0xF1, 0x144 } },
  { 'o', { 0xF6, 0xF8, 0xF3, 0xF2, 0xF4, 0xF5 } }, { 's', { 0xDF, 0x15B } }, { 'u', { 0xFC, 0xFA, 0xF9, 0xFB } }, { 'y', { 0xFD, 0xFF } }, { 'z', { 0x17A, 0x17C } } };
static struct { int key, typed, n, at, open; u32 t; float x, y, w, h; int alt[8]; } held;      /* the key held down; open: its accents are drawn from x, y, each w x h */

static void type(int key)
{
  int cap, n;
  char *t = field_text(&cap);
  n = (int)strlen(t);
  if (field > 3) return;
  if (key == K_SHIFT) { shift = !shift; return; }
  if (key == K_SIGNS) { signs = !signs; return; }
  if (field == 3) typed_at = now ? now : 1;
  if (key == K_DELETE) { while (n && ((u8)t[n - 1] & 0xC0) == 0x80) n--; if (n) n--; t[n] = 0; return; }
  if (n + 3 >= cap) return;
  if (key == K_SPACE) key = ' ';
  if (key >= 0x80) { t[n++] = (char)(0xC0 | key >> 6); t[n++] = (char)(0x80 | (key & 63)); } else t[n++] = (char)key;
  t[n] = 0;
  shift = 0;
}

/* ---- the pages' own lists (options.c draws them): a library's filter, sort, genre and view ---- */
enum { C_FILTER, C_SORT, C_GENRE, C_VIEW };
static const char *const FILTER_NAMES[FILTER_COUNT] = { "All", "Not played", "Played", "Favourites", "Can be resumed" };
static const char *const SORT_NAMES[SORT_COUNT] = { "Name", "Date added", "Release date", "Rating", "Length", "Random" };
static const char *const TURNED[SORT_COUNT][2] = { { "A\xE2\x80\x93Z", "Z\xE2\x80\x93""A" }, { "oldest first", "newest first" }, { "oldest first", "newest first" }, { "lowest first", "highest first" }, { "shortest first", "longest first" }, { "", "" } };
static int mode_count(int kind) { return kind == LIB_MOVIES ? 2 : kind == LIB_TV ? 3 : kind == LIB_MUSIC ? 5 : 0; }
static const char *mode_name(int kind, int mode)
{
  static const char *const FILMS[] = { "Movies", "Collections" }, *const SHOWS[] = { "Shows", "Episodes", "Next up" }, *const MUSIC[] = { "Albums", "Artists", "Playlists", "Songs", "Genres" };
  return kind == LIB_MOVIES ? FILMS[mode] : kind == LIB_TV ? SHOWS[mode] : MUSIC[mode];
}
static page *library(void) { return depth && stack[depth - 1]->fill == FILL_LIBRARY ? stack[depth - 1] : 0; }
list_about page_list(int which)
{
  list_about a = { "", 0, 0 };
  const page *p = library();
  if (!p) return a;
  switch (which - L_PAGE) {
  case C_FILTER: a.title = "Show"; a.count = FILTER_COUNT; a.at = p->v.filter; break;
  case C_SORT: a.title = "Sort by (press again to turn round)"; a.count = SORT_COUNT; a.at = p->v.sort; break;
  case C_GENRE:
    a.title = "Genre"; a.count = p->list_count + 1;
    for (int i = 0; i < p->list_count; i++) if (str_eq(p->list[i].id, p->v.genre)) a.at = i + 1;
    break;
  case C_VIEW: a.title = "View"; a.count = mode_count(p->v.kind); a.at = p->v.mode; break;
  }
  return a;
}
const char *page_list_name(int which, int i, char *room, int cap)
{
  const page *p = library();
  room[0] = 0;
  if (!p) return room;
  switch (which - L_PAGE) {
  case C_FILTER: return FILTER_NAMES[i];
  case C_SORT:
    if (i != p->v.sort || i == SORT_RANDOM) return SORT_NAMES[i];
    fmt(room, cap, "%s, %s", SORT_NAMES[i], TURNED[i][p->v.desc]);
    return room;
  case C_GENRE: return !i ? "All genres" : i <= p->list_count ? p->list[i - 1].name : room;
  case C_VIEW: return mode_name(p->v.kind, i);
  }
  return room;
}
int page_list_pick(int which, int i)
{
  page *p = library();
  if (!p) return UI_NOTHING;
  libview v = p->v;
  v.letter = 0;
  switch (which - L_PAGE) {
  case C_FILTER: v.filter = i; break;
  case C_SORT:
    if (i == v.sort) v.desc = i == SORT_RANDOM ? 0 : !v.desc;
    else { v.sort = i; v.desc = i != SORT_NAME && i != SORT_RANDOM; }      /* newest, highest, longest first */
    break;
  case C_GENRE:
    v.genre[0] = v.genre_name[0] = 0;
    if (i && i <= p->list_count) { str_copy(v.genre, sizeof v.genre, p->list[i - 1].id); str_copy(v.genre_name, sizeof v.genre_name, p->list[i - 1].name); }
    break;
  case C_VIEW: v.mode = i; v.genre[0] = v.genre_name[0] = 0; v.filter = FILTER_ALL; break;
  }
  os_log("[ui] library: kind %d, view %d, filter %d, sort %d, turned %d, a genre %d", v.kind, v.mode, v.filter, v.sort, v.desc, v.genre[0] != 0);
  keep_view(&p->about, &v);
  replace_top(&v);
  return UI_NOTHING;
}
static void pick_letter(int at, int slid)              /* 0: what comes before A */
{
  page *p = library();
  if (!p || at < 0) return;
  libview v = p->v;
  char c = at ? (char)('A' + at - 1) : '#';
  if (v.letter == c) { if (slid) return; v.letter = 0; }      /* the same once more: all of them */
  else v.letter = c;
  replace_top(&v);
}

/* ---- what a press does ---- */
static int start_one(const item *i, u32 from) { ui_queue[0] = *i; ui_count = 1; ui_at = 0; ui_from = from; player_open = 1; touched = now; return UI_START; }
static int start_picked(const page *p, u32 from)       /* a film's page: with the tracks picked on it */
{
  item i = p->about;
  if (p->t.sound_count) i.pick_sound = p->t.sounds[p->t.sound_at].index + 1;
  if (p->t.sub_count) i.pick_subs = p->t.sub_at < 0 ? -1 : p->t.subs[p->t.sub_at].index + 1;
  return start_one(&i, from);
}
static int open_item(const item *i, const row *r, int index)
{
  if (i->type == T_SONG && r && r->shape == SHAPE_LIST) {      /* the songs of the list from here on; a playlist may have films in it too */
    ui_count = 0; ui_at = 0;
    int from = index > 20 ? index - 20 : 0;            /* a library's songs can be more than fit: the queue begins near the one pressed */
    if (from > r->count - QUEUE_MOST) from = r->count > QUEUE_MOST ? r->count - QUEUE_MOST : 0;
    for (int k = from; k < r->count && ui_count < QUEUE_MOST; k++) {
      if (r->items[k].type != T_SONG) continue;
      if (k == index) ui_at = ui_count;
      ui_queue[ui_count++] = r->items[k];
    }
    ui_from = 0; player_open = 1; touched = now;
    return UI_START;
  }
  page *here = library();
  if (i->type == T_LIBRARY) open_library(i);
  else if (i->type == T_GENRE && here) {              /* one of a music library's genres: its albums */
    libview v = here->v;
    v.mode = MUSIC_ALBUMS; str_copy(v.genre, sizeof v.genre, i->id); str_copy(v.genre_name, sizeof v.genre_name, i->name);
    replace_top(&v);
  } else if (i->type == T_SERIES) open_page(FILL_SERIES, i);
  else if (i->type == T_SEASON && i->series[0]) { item s = *i; str_copy(s.id, sizeof s.id, i->series); s.type = T_SERIES; open_page(FILL_SERIES, &s); }
  else if (i->type == T_ALBUM || i->type == T_PLAYLIST) open_page(FILL_ALBUM, i);
  else if (i->type == T_MOVIE || i->playable == 1) open_page(FILL_MOVIE, i);      /* what it is about, and where to begin: nothing plays by itself */
  else if (i->playable) return start_one(i, i->at);
  else open_page(FILL_GRID, i);
  return UI_NOTHING;
}
static const char *const PRESSED[H_NOTHING + 1] = { [H_FULL] = "full screen", [H_BACK] = "back", [H_SETTINGS] = "settings", [H_CARD] = "a card", [H_ALL] = "see all", [H_AGAIN] = "try again",
  [H_PLAY] = "play", [H_PLAY_START] = "from the start", [H_CHECK] = "validate certificate", [H_CONNECT] = "connect", [H_LOGIN] = "log in",
  [H_USE_PASSWORD] = "use a password", [H_USE_CODE] = "use a code", [H_OTHER] = "other server", [H_SET] = "a setting", [H_LESS] = "a setting, less", [H_MORE] = "a setting, more", [H_LOGOUT] = "log out",
  [H_CLIP] = "test clip", [H_QUIT] = "close the app", [H_TOGGLE] = "play or pause", [H_LATER] = "+30 s", [H_EARLIER] = "-10 s", [H_NEXT] = "next", [H_OPEN_PLAYER] = "open the player", [H_STOP] = "stop",
  [H_SEARCH] = "search", [H_FIND] = "search for it", [H_USERS] = "users", [H_USER] = "another user", [H_ADD_USER] = "add user", [H_CANCEL_ADD] = "cancel adding", [H_TRACK] = "a track", [H_PLAYED] = "played", [H_SHUFFLE] = "shuffle", [H_MENU] = "the film's options", [H_PICK] = "one in a list", [H_PICK_CLOSE] = "close the list",
  [H_CHIP] = "a library's choice", [H_LETTER] = "a letter", [H_FAV] = "favourite", [H_CHAPTER] = "a chapter", [H_SEASON] = "a season", [H_UPNEXT] = "play the next one", [H_SKIP] = "skip", [H_RECENT] = "an earlier search", [H_FORGET] = "clear the searches", [H_GENRE] = "a genre",
  [H_UPDATE_OK] = "update: later", [H_UPDATE_SKIP] = "update: skip this version" };
static int act(const spot *s)
{
  if (s->id > 0 && s->id <= H_NOTHING && PRESSED[s->id]) os_log("[ui] pressed: %s (%d, %d), %d pages deep%s", PRESSED[s->id], s->a, s->b, depth, player_open ? ", in the player" : settings_open ? ", in the settings" : users_open ? ", in the users" : "");
  page *p = depth ? stack[depth - 1] : 0;
  int done = options_act(s);
  if (done >= 0) return done;
  switch (s->id) {
  case H_FULL: return UI_FULL;
  case H_SETTINGS: settings_open = 1; options_settings_open(); page_since = now; break;
  case H_BACK:
    page_since = now;
    if (player_open) { player_open = 0; options_menu(0); options_list_close(); return pl.show != SHOW_NOTHING && !pl.sound_only ? UI_STOP : UI_NOTHING; }
    if (settings_open) settings_open = 0;
    else if (users_open) users_open = 0;
    else if (depth > 1) {
      throw_away(stack[--depth]);
      if (stack[depth - 1]->fill == FILL_SEARCH) { str_copy(words, sizeof words, stack[depth - 1]->about.name); field = 4; }      /* its own words again, after a search further in */
    }
    break;
  case H_CARD:
    if (p && (p->fill == FILL_HOME || p->fill == FILL_LIBRARY || !(p->busy && !p->loaded)) && s->a < p->rows && s->b < p->r[s->a].count) {
      if (p->fill == FILL_SEARCH) remember(p->about.name);
      return open_item(&p->r[s->a].items[s->b], &p->r[s->a], s->b);
    }
    break;
  case H_ALL:                                          /* a row of what is new leads to its library, whose card says what kind it is */
    if (p && s->a < p->rows && p->rows) for (int k = 0; k < p->r[0].count; k++)
      if (p->r[0].items[k].type == T_LIBRARY && str_eq(p->r[0].items[k].id, p->r[s->a].parent)) { open_library(&p->r[0].items[k]); break; }
    break;
  case H_AGAIN: if (p && !p->busy) replace_top(&p->v); break;
  case H_CHIP: if (p && p->fill == FILL_LIBRARY) options_list(L_PAGE + s->a, 0); break;
  case H_LETTER: break;                                /* when the finger lifts: see touch */
  case H_SEASON: if (p && p->fill == FILL_SERIES && s->a < p->list_count) { libview v = p->v; v.season = s->a + 1; replace_top(&v); } break;
  case H_UPNEXT: if (p && p->up.id[0]) return start_one(&p->up, p->up.at); break;
  case H_CHAPTER: if (p && s->a < p->list_count) return start_picked(p, p->list[s->a].ms); break;
  case H_FAV:                                          /* shown at once */
    if (p && p->loaded) {
      p->about.fav = !p->about.fav; jelly_favourite(&p->about);
      for (int d = 0; d < depth - 1; d++) for (int k = 0; k < stack[d]->rows; k++) for (int i = 0; i < stack[d]->r[k].count; i++)
        if (str_eq(stack[d]->r[k].items[i].id, p->about.id)) stack[d]->r[k].items[i].fav = p->about.fav;
      if (!home_next && login_state == LOGIN_IN) home_next = new_page(FILL_HOME, 0, 0);
    }
    break;
  case H_SKIP:
    if (s->a < g_segments.count) {
      u32 end = g_segments.s[s->a].till;
      touched = now;
      if (pl.length && end + 3000 >= pl.length) { if (pl.next) return UI_NEXT; end = pl.length - 1000; }      /* credits to the end: what comes next, or the last moment */
      ui_from = end;
      return UI_SEEK;
    }
    break;
  case H_RECENT:
    if (p && p->fill == FILL_SEARCH && s->a < recent_count) {
      item a; memset(&a, 0, sizeof a);
      str_copy(a.name, sizeof a.name, recent[s->a]); str_copy(words, sizeof words, recent[s->a]);
      remember(words); throw_away(p); depth--; open_page(FILL_SEARCH, &a); field = 4; typed_at = 0;
    }
    break;
  case H_FORGET: recent_count = 0; recent_save(); break;
  case H_GENRE:
    if (p && s->a < p->list_count) {
      item g; memset(&g, 0, sizeof g);
      g.type = T_GENRE; str_copy(g.id, sizeof g.id, p->list[s->a].id); str_copy(g.name, sizeof g.name, p->list[s->a].name);
      open_page(FILL_GRID, &g);
    }
    break;
  case H_PLAY: if (p) return start_picked(p, p->about.at); break;
  case H_PLAY_START: if (p) return start_picked(p, 0); break;
  case H_TRACK: if (p && p->loaded) options_list(s->a ? L_TRACK_SUB : L_TRACK_SOUND, &p->t); break;
  case H_PLAYED:                                       /* shown at once; the server forgets where it was seen to, either way */
    if (p && p->loaded) {
      p->about.played = !p->about.played; p->about.at = 0; jelly_played(&p->about);
      for (int d = 0; d < depth - 1; d++)               /* its card on the pages under it, too */
        for (int k = 0; k < stack[d]->rows; k++)
          for (int i = 0; i < stack[d]->r[k].count; i++)
            if (str_eq(stack[d]->r[k].items[i].id, p->about.id)) { stack[d]->r[k].items[i].played = p->about.played; stack[d]->r[k].items[i].at = 0; }
      if (!home_next && login_state == LOGIN_IN) home_next = new_page(FILL_HOME, 0, 0);   /* Continue Watching and Next Up change */
    }
    break;
  case H_UPDATE_OK: update_seen = 1; break;
  case H_UPDATE_SKIP: str_copy(g_set.skip_update, sizeof g_set.skip_update, update_version); settings_save(); break;
  case H_SHUFFLE:                                      /* the songs of the list, mixed */
    if (p && p->loaded && p->rows) {
      u32 r[1];
      ui_count = 0;
      for (int k = 0; k < p->r[0].count && ui_count < QUEUE_MOST; k++) if (p->r[0].items[k].type == T_SONG) ui_queue[ui_count++] = p->r[0].items[k];
      if (!ui_count) break;
      for (int k = ui_count - 1; k > 0; k--) { unlike((u8 *)r, sizeof r); int o = (int)(r[0] % (u32)(k + 1)); item t = ui_queue[k]; ui_queue[k] = ui_queue[o]; ui_queue[o] = t; }
      ui_at = 0; ui_from = 0; player_open = 1; touched = now;
      return UI_START;
    }
    break;
  case H_KEY: type(s->a); break;
  case H_FIELD: field = s->a; if (field == 3) shift = signs = 0; break;
  case H_CHECK: g_set.check = !g_set.check; break;
  case H_CONNECT: str_copy(g_set.address, sizeof g_set.address, address); other_server = 0; typing_login = 0; jelly_connect(); break;
  case H_USE_PASSWORD: jelly_cancel(); typing_login = 1; field = 1; shift = signs = 0; break;
  case H_USE_CODE: typing_login = 0; jelly_connect(); break;
  case H_OTHER: jelly_cancel(); other_server = 1; typing_login = 0; field = 0; break;
  case H_LOGIN: if (user[0]) { jelly_password(user, password); memset(password, 0, sizeof password); } break;
  case H_LOGOUT: options_list_close(); settings_open = 0; player_open = 0; close_pages(); forget_all(); art_forget(); jelly_logout(); return UI_STOP;
  case H_CLIP: player_open = 1; touched = now; return UI_CLIP;
  case H_QUIT: return UI_QUIT;
  case H_TOGGLE: touched = now; return UI_TOGGLE;
  case H_LATER: case H_EARLIER: {
    int t = (int)pl.at + (s->id == H_LATER ? 30000 : -10000);
    touched = now;
    ui_from = t < 0 ? 0 : (u32)t;
    return pl.length && ui_from >= pl.length ? UI_NOTHING : UI_SEEK;
  }
  case H_NEXT: touched = now; return UI_NEXT;
  case H_OPEN_PLAYER: player_open = 1; touched = now; break;
  case H_STOP: player_open = 0; return UI_STOP;
  case H_USERS: users_open = 1; page_since = now; break;
  case H_USER: case H_ADD_USER: case H_CANCEL_ADD:     /* the pages and pictures were someone else's */
    users_open = settings_open = player_open = 0; close_pages(); forget_all(); art_forget();
    spot_count = 0;                                    /* and what is still on the screen cannot be pressed any more */
    if (s->id == H_ADD_USER) { typing_login = other_server = 0; str_copy(address, sizeof address, g_set.address); jelly_add(); }
    else jelly_switch(s->id == H_USER ? s->a : g_other_count - 1);
    return UI_STOP;
  case H_SEARCH: users_open = 0; words[0] = 0; typed_at = 0; field = 3; shift = signs = 0; open_page(FILL_SEARCH, 0); break;
  case H_FIND:
    if (p && p->fill == FILL_SEARCH && words[0]) {
      typed_at = 0;
      remember(words);
      if (!str_eq(p->about.name, words)) { item a; memset(&a, 0, sizeof a); str_copy(a.name, sizeof a.name, words); throw_away(p); depth--; open_page(FILL_SEARCH, &a); }
      field = 4;
    }
    break;
  default: break;
  }
  return UI_NOTHING;
}

/* ---- fingers on the film itself, beside every button ----
 * A tap brings the controls, and another one takes them away. Two taps near the left or right edge go 10 s back or on, and each further one 10 s
 * more. A finger that stays there winds, faster the longer it stays, and the film goes on where it is let go. */
enum { TWICE = 320, STAYS = 450, SETTLE = 650, JUMP = 10000 };
static struct {
  int put_away;                                        /* the controls were sent away: also those of a film that stands */
  int waits; u32 tap_at; float tap_x;                  /* a tap near an edge: is it the first of two? */
  int by; u32 by_at, from;                             /* ms to go back or on, when that was asked for last, and from where */
  int winds, last; u32 wind_at;                        /* -1 back, 1 on: while the finger stays. by has how far */
  int keyed; u32 since;                                /* -1, 1: a button is held, the car's or one on the screen; since: from when on */
  char id[36];                                         /* the film that `from` is of */
} film_tap;
static void no_jump(void) { film_tap.by = film_tap.winds = film_tap.waits = film_tap.keyed = 0; }
static void jump_begins(void) { film_tap.from = pl.at; str_copy(film_tap.id, sizeof film_tap.id, pl.now.id); }
static int film_there(void) { return player_open && !pl.sound_only && pl.show != SHOW_NOTHING; }
static int controls_stay(u32 t)
{
  if (!film_there() || bar_at >= 0 || options_menu_open() || options_list_open()) return 1;
  if (film_tap.put_away && !(pl.text && pl.text[0])) return 0;
  return pl.show != SHOW_PAUSE || t - touched < 3000;
}
static void tapped(u32 t)
{
  if (controls_stay(t)) film_tap.put_away = 1; else { film_tap.put_away = 0; touched = t; }
  moving = 1;
}
static int edge_of(float x) { return !pl.length ? 0 : x < px + pw * 0.36f ? -1 : x > px + pw * 0.64f ? 1 : 0; }
static u32 jump_to(void)
{
  int t = (int)film_tap.from + film_tap.by, end = (int)pl.length - 3000;
  if (t > end) t = end;
  return t < 0 ? 0 : (u32)t;
}
static void film_tapped(float x, u32 t)
{
  int side = edge_of(x);
  if (side && ((film_tap.waits && t - film_tap.tap_at < TWICE && edge_of(film_tap.tap_x) == side) || (film_tap.by && (film_tap.by > 0) == (side > 0)))) {
    if (!film_tap.by) jump_begins();
    film_tap.by += side * JUMP; film_tap.by_at = t; film_tap.waits = 0;
    if (!controls_stay(t)) film_tap.put_away = 1;      /* they do not come up while the film is fetched from there */
    moving = 1;
    return;
  }
  if (film_tap.waits) { film_tap.waits = 0; tapped(t); }      /* the one before was a tap of its own */
  if (side) { film_tap.waits = 1; film_tap.tap_at = t; film_tap.tap_x = x; } else tapped(t);
}
static void wind(u32 t)                                /* 8 s of the film in a second, then 30, then 90 */
{
  u32 stays = t - film_tap.since, gone_by = t - film_tap.wind_at;
  int side = film_tap.keyed ? film_tap.keyed : finger.lx < px + pw / 2 ? -1 : 1, speed = stays < 2000 ? 8 : stays < 4500 ? 30 : 90;
  if (gone_by > 200) gone_by = 200;
  film_tap.wind_at = t; film_tap.winds = film_tap.last = side;
  int to_ = (int)film_tap.from + film_tap.by + side * speed * (int)gone_by;
  if (to_ < 0) to_ = 0;
  if (to_ > (int)pl.length - 3000) to_ = (int)pl.length - 3000;
  film_tap.by = to_ - (int)film_tap.from;
}
static void wind_ends(u32 t, int taken)                /* the film goes there at once. taken: the unit took the finger away, so it stays where it is */
{
  film_tap.winds = film_tap.keyed = 0; film_tap.by_at = t - SETTLE; moving = 1;
  if (taken) film_tap.by = 0;
}
/* the car's buttons: by ms, several presses add up; and side -1 or 1 as long as one is held, then 0. 0: there is no film on the page */
int ui_jump(int by, u32 ticks)
{
  os_lock(LOCK_UI);
  int ok = film_there() && pl.length;
  if (ok) { if (!film_tap.by) jump_begins(); film_tap.by += by; film_tap.by_at = ticks; moving = 1; }
  os_unlock(LOCK_UI);
  return ok;
}
int ui_wind(int side, u32 ticks)
{
  os_lock(LOCK_UI);
  int ok = film_there() && pl.length;
  if (ok && side) { film_tap.keyed = side; moving = 1; } else if (film_tap.keyed) wind_ends(ticks, 0);
  os_unlock(LOCK_UI);
  return ok;
}
/* the window is gone: whatever a finger was doing is over */
void ui_gone(void) { os_lock(LOCK_UI); memset(&finger, 0, sizeof finger); pressed.id = H_NONE; bar_at = -1; if (!film_tap.keyed) film_tap.winds = film_tap.by = film_tap.waits = 0; os_unlock(LOCK_UI); }
/* fifty times a second, the window's thread: what only becomes known by waiting. As ui_touch */
int ui_later(u32 ticks)
{
  int r = UI_NOTHING;
  os_lock(LOCK_UI);
  if ((film_tap.by || film_tap.winds) && !str_eq(film_tap.id, pl.now.id)) { no_jump(); if (finger.drag == 6 || finger.drag == 8) finger.drag = 7; }      /* another film has begun: it was not meant */
  if (!film_there() || !pl.length) { no_jump(); if (!film_there()) film_tap.put_away = 0; }
  else if (film_tap.keyed || (finger.on && finger.drag == 6 && (film_tap.winds || (ticks - finger.t >= STAYS && edge_of(finger.x))))) {
    if (!film_tap.winds) { film_tap.wind_at = ticks; film_tap.since = ticks - STAYS; film_tap.waits = 0; if (!film_tap.by) jump_begins(); }
    wind(ticks); moving = 1;
  }
  else if (finger.on && !finger.drag && (pressed.id == H_EARLIER || pressed.id == H_LATER) && ticks - finger.t >= STAYS) {      /* held: it winds as well */
    film_tap.keyed = pressed.id == H_LATER ? 1 : -1; finger.drag = 8; pressed.id = H_NONE;
  }
  else if (film_tap.waits && ticks - film_tap.tap_at >= TWICE) { film_tap.waits = 0; tapped(ticks); }
  else if (film_tap.by && !finger.on && ticks - film_tap.by_at >= SETTLE) { ui_from = jump_to(); film_tap.by = 0; moving = 1; os_log("[ui] a jump in the film by touch"); r = UI_SEEK; }
  os_unlock(LOCK_UI);
  return r;
}

static int touch(int kind, float x, float y, u32 ticks)
{
  now = ticks;
  if (kind == 0) {
    int over_film = film_there() && !controls_stay(ticks), was = touched;
    int flying = *scroll_v > 60 || *scroll_v < -60;
    memset(&finger, 0, sizeof finger);
    finger.on = 1; finger.x = finger.lx = x; finger.y = finger.ly = y; finger.t = ticks;
    for (int i = 0; i < band_count; i++) if (y >= bands[i].y0 && y < bands[i].y1) { finger.r = bands[i].r; finger.most = bands[i].most; if (finger.r->v > 60 || finger.r->v < -60) flying = 1; finger.r->v = 0; }
    *scroll_v = 0;
    pressed.id = H_NONE; press = 0;
    touched = ticks;
    int hit = spot_count - 1;
    while (hit >= 0 && !(x >= spots[hit].x && x < spots[hit].x + spots[hit].w && y >= spots[hit].y && y < spots[hit].y + spots[hit].h)) hit--;
    if (film_there() && !options_menu_open() && !options_list_open() && (over_film ? !(hit >= 0 && spots[hit].id == H_SKIP) : hit < 0)) {      /* Skip is there without the controls */
      finger.drag = 6; touched = (u32)was;
      return UI_NOTHING;
    }
    if (flying) return UI_NOTHING;                     /* it only stops what flies */
    if (hit >= 0) pressed = spots[hit];
    if (pressed.id == H_BAR) finger.drag = 3;
    if (pressed.id == H_LETTER) { finger.drag = 5; letter_slid = 0; letter_at = -1; }
    if (pressed.id == H_KEY) {                         /* a key types when pressed: a finger that slides or lifts beside it still counts */
      int cap, n = (int)strlen(field_text(&cap)), r;
      finger.drag = 4; r = act(&pressed);
      memset(&held, 0, sizeof held); held.key = pressed.a; held.t = ticks; held.at = -1; held.typed = (int)strlen(field_text(&cap)) > n;
      return r;
    }
    /* letters and the two round buttons are held as well, and H_NOTHING is a sheet that can be pulled */
    int waits = pressed.id == H_NONE || pressed.id == H_NOTHING || pressed.id == H_BAR || pressed.id == H_LETTER || pressed.id == H_EARLIER || pressed.id == H_LATER;
    if (!waits && !pressed.scrolls) {      /* so does a button that stays in place. On a page that scrolls it waits for the lift: a scroll may begin on it */
      int r = act(&pressed);
      finger.on = 1; finger.drag = 9;                  /* after act, which may forget the finger with a page: what comes next is under it, and is not touched until it lands again */
      return r;
    }
  }
  if (finger.drag == 4 && kind && held.open) held.at = y >= held.y - 60 && y < held.y + held.h && x >= held.x && x < held.x + held.w * (float)held.n ? (int)((x - held.x) / held.w) : -1;
  if (finger.drag == 4 && kind == 1) { if (held.open && held.at >= 0 && held.typed) { type(K_DELETE); type(held.alt[held.at]); } memset(&held, 0, sizeof held); }      /* the accent in place of the letter */
  if ((finger.drag == 4 || finger.drag == 8 || finger.drag == 9) && kind != 1) return UI_NOTHING;
  if (finger.drag == 6 && kind != 1) {
    float dx = x - finger.x, dy = y - finger.y;
    if (!film_tap.winds && dx * dx + dy * dy > 40 * 40) finger.drag = 7;      /* neither a tap nor a stay */
    finger.lx = x; finger.ly = y;
    return UI_NOTHING;
  }
  if (!finger.on) return UI_NOTHING;
  if (finger.drag == 5 && kind != 1 && letters_h > 0) {
    int k = (int)((y - letters_y) * 27 / letters_h);
    k = k < 0 ? 0 : k > 26 ? 26 : k;
    if (letter_at >= 0 && k != letter_at) letter_slid = 1;
    letter_at = k;
    return UI_NOTHING;
  }
  if (finger.drag == 3 && kind != 1 && bar_w > 0) { float k = (x - bar_x) / bar_w; bar_at = k < 0 ? 0 : k > 0.995f ? 0.995f : k; touched = ticks; return UI_NOTHING; }
  if (kind == 2) {
    float dx = x - finger.x, dy = y - finger.y, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (!finger.drag && (ax > 14 || ay > 14)) { finger.drag = finger.r && ax > ay ? 2 : 1; finger.lx = x; finger.ly = y; pressed.id = H_NONE; }
    if (!finger.drag) return UI_NOTHING;
    float d = finger.drag == 2 ? finger.lx - x : finger.ly - y, t = (float)(ticks - finger.t), *at = finger.drag == 2 ? &finger.r->x : scroll_y, *v = finger.drag == 2 ? &finger.r->v : scroll_v;
    *at += d;
    if (t > 0) { *v = *v * 0.4f + d / t * 1000 * 0.6f; finger.t = ticks; }
    finger.lx = x; finger.ly = y;
  }
  if (kind == 1) {
    int drag = finger.drag;
    spot s = pressed;
    finger.on = 0; finger.drag = 0; pressed.id = H_NONE;
    if (drag == 6) {
      if (film_tap.winds) wind_ends(ticks, x < -500);
      else if (x > -500) film_tapped(x, ticks);
      return UI_NOTHING;
    }
    if (drag == 8) { if (film_tap.keyed) wind_ends(ticks, x < -500); return UI_NOTHING; }
    if (drag == 5) { int k = letter_at; letter_at = -1; if (x > -500) pick_letter(k, letter_slid); return UI_NOTHING; }
    if (drag == 3) { float k = bar_at; bar_at = -1; if (k < 0 || x < -500 || !pl.length) return UI_NOTHING; ui_from = (u32)(k * (float)pl.length); return UI_SEEK; }
    if (drag) { if (ticks - finger.t > 90) { *scroll_v = 0; if (finger.r) finger.r->v = 0; } return UI_NOTHING; }      /* held still before it was lifted */
    if (s.id != H_NONE && x >= s.x - 12 && x < s.x + s.w + 12 && y >= s.y - 12 && y < s.y + s.h + 12) return act(&s);
  }
  return UI_NOTHING;
}
int ui_touch(int kind, int x, int y, u32 ticks)
{
  os_lock(LOCK_UI);
  int r = touch(kind, (float)x, (float)y, ticks);
  moving = 1;
  os_unlock(LOCK_UI);
  return r;
}

/* ---- pieces ---- */
void centred(int size, float cx, float y, const char *s, float most, u32 rgb, float a) { float w = d_width(size, s); if (w > most) w = most; d_text(size, cx - w / 2, y, s, most, rgb, a); }
void button(int id, int a, float x, float y, float w, float h, const char *s, int strong)
{
  float p = hot(id, a, 0, x, y, w, h);
  d_box(x + p * 2, y + p * 2, w - p * 4, h - p * 4, h / 2, strong ? BLUE : LIFT, 1 - 0.3f * p);
  centred(NORMAL, x + w / 2, y + h / 2 + 9, s, w - 30, strong ? ON : INK, 1);
}
static void full_sign(float cx, float cy, float s, float a)      /* four corners */
{
  for (int i = 0; i < 4; i++) {
    float sx = i & 1 ? s : -s, sy = i & 2 ? s : -s, x = cx + sx * 14, y = cy + sy * 14;
    d_box(x - (sx > 0 ? 10 : 0), y - 1.7f, 10, 3.4f, 1.6f, INK, a);
    d_box(x - 1.7f, y - (sy > 0 ? 10 : 0), 3.4f, 10, 1.6f, INK, a);
  }
}
static void round_button(int id, float cx, float cy, float r, float a)
{
  float p = hot(id, 0, 0, cx - r - 6, cy - r - 6, 2 * r + 12, 2 * r + 12), k = r * (1 - 0.08f * p);
  d_box(cx - k, cy - k, 2 * k, 2 * k, k, p > 0 ? 0x3A4356 : LIFT, 0.8f * a);
}
#define BACK_W 160.0f                                  /* wide, to be hit with the arm stretched out; it reaches over the title, which cannot be pressed */
#define TITLE_X (EDGE + 60)                            /* where a title begins beside it */
static void back_button(float h, float cy, float a) { float p = hot(H_BACK, 0, 0, px, py, BACK_W, h); d_back(px + EDGE + 4, cy, 19, 7, p > 0 ? BLUE : INK, a); }
void dots(float cx, float cy, float a)
{
  int t = (int)(now / 250 % 3);
  for (int i = 0; i < 3; i++) d_box(cx + (float)(i - 1) * 20 - 5.5f, cy - 5.5f, 11, 11, 5.5f, INK, (i == t ? 1.0f : 0.35f) * a);
  moving = 1;
}
static void clock_text(char *to_, int cap, u32 ms) { u32 s = ms / 1000; if (s >= 3600) fmt(to_, cap, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60); else fmt(to_, cap, "%d:%02d", s / 60, s % 60); }

/* moves on by itself after the finger has gone, and stops at the ends */
void roll(float *at, float *v, float most)
{
  if (!finger.on || !finger.drag) {
    if (*v > 5 || *v < -5) { float t = (float)gone; *at += *v * t / 1000; *v -= *v * (t > 200 ? 0.6f : t / 330); moving = 1; } else *v = 0;
  }
  if (most < 0) most = 0;
  if (*at < 0) { *at = 0; *v = 0; }
  if (*at > most) { *at = most; *v = 0; }
}

static float header(const char *title, int back)       /* gives where the page begins */
{
  float h = tile ? 60 : 76, x = px + EDGE, cy = py + h / 2, right = px + pw - EDGE;
  clip_to(px, py, pw, ph);
  d_box(px, py, pw, h, 0, BACK, 1);
  if (back) { back_button(h, cy, 1); x = px + TITLE_X; }
  if (tile) { hot(H_FULL, 0, 0, right - 44, py, 44 + EDGE, h); full_sign(right - 20, cy, pressed.id == H_FULL ? 0.9f : 1, 1); right -= 72; }
  if (!settings_open) {                                /* three sliders */
    float p = hot(H_SETTINGS, 0, 0, right - 50, py, 62, h);
    static const float KNOB[3] = { 20, 8, 15 };
    for (int i = 0; i < 3; i++) { float y = cy + (float)(i - 1) * 10; d_box(right - 38, y - 1.5f, 32, 3, 1.5f, p > 0 ? BLUE : INK, 0.9f); d_box(right - 38 + KNOB[i], y - 4.5f, 9, 9, 4.5f, p > 0 ? BLUE : INK, 1); }
    right -= 64;
  }
  if (!settings_open && !on_search && !tile) {         /* a ring with a handle; not in the small place, which has no room for the keyboard */
    float p = hot(H_SEARCH, 0, 0, right - 50, py, 58, h);
    u32 ink = p > 0 ? BLUE : INK;
    d_box(right - 38, cy - 15, 24, 24, 12, ink, 1); d_box(right - 34.5f, cy - 11.5f, 17, 17, 8.5f, BACK, 1);
    for (int i = 0; i < 4; i++) d_box(right - 18 + (float)i * 2.5f, cy + 5 + (float)i * 2.5f, 5, 5, 2.5f, ink, 1);
    right -= 60;
  }
  if (!back && g_set.name[0]) {                        /* the home page says who is signed in, and leads to the others */
    float w = d_width(SMALL, g_set.name);
    if (w > 220) w = 220;
    float p = hot(H_USERS, 0, 0, right - w - 12, py, w + 24, h);
    d_text(SMALL, right - w, cy + 7, g_set.name, 220, p > 0 ? BLUE : DIM, 1); right -= w + 16;
  }
  d_text(back ? NORMAL : BIG, x, cy + (back ? 9 : 14), title, right - x - 10, INK, 1);
  return py + h;
}

static const float CARD_W[3] = { 160, 160, 288 }, CARD_H[3] = { 240, 160, 162 };
static void picture(const item *i, int shape, float x, float y, float w, float h, float a)
{
  u32 since;
  float aspect = 1;
  int s = y + h > view.y - 100 && y < view.y + view.h + 200 && x < px + pw + 170 && x + w > px - 100 ? art_get(i, shape, now, &since, &aspect) : -1;      /* a little ahead of being seen */
  float in = s < 0 ? 0 : now - since < 220 ? (float)(now - since) / 220 : 1;
  if (in < 1) d_box(x, y, w, h, 8, CARD, a);
  if (s >= 0) d_art(s, aspect, x, y, w, h, 8, in * a);
  if (s >= 0 && in < 1) moving = 1;
}
static void card(const item *i, int shape, int r, int k, float x, float y)
{
  float w = CARD_W[shape], h = CARD_H[shape];
  if (x > px + pw + 170 || x + w < px - 100 || y > view.y + view.h + 200 || y + h + 60 < view.y - 100) return;
  float p = hot(H_CARD, r, k, x, y, w, h + 54), in = 5 * p;
  picture(i, shape, x + in, y + in, w - 2 * in, h - 2 * in, 1 - 0.25f * p);
  if (!i->art[0]) d_lines(SMALL, x + 14, y + 34, i->name, w - 28, 26, 4, DIM, 1, 1);
  if (i->at && i->length) {                            /* how far it has been seen */
    float k_ = (float)i->at / (float)i->length;
    d_box(x + 10, y + h - 14, w - 20, 5, 2.5f, 0, 0.6f); d_box(x + 10, y + h - 14, (w - 20) * (k_ > 1 ? 1 : k_), 5, 2.5f, BLUE, 1);
  } else if (i->played) { d_box(x + w - 32, y + 8, 24, 24, 12, BLUE, 1); d_box(x + w - 25, y + 15, 10, 10, 5, ON, 1); }
  d_text(SMALL, x, y + h + 24, i->name, w, INK, 1);
  d_text(SMALL, x, y + h + 48, i->sub, w, DIM, 1);
}

/* ---- the pages ---- */
static float flow_x, flow_y, flow_left, flow_under;    /* buttons side by side, and on to the next line; below flow_under they begin at the edge */
static void flow(int id, int a, const char *s, int strong)
{
  float w = d_width(NORMAL, s) + 40;
  if (w > pw - 2 * EDGE) w = pw - 2 * EDGE;
  if (flow_x + w > px + pw - EDGE) {
    flow_y += 72;
    if (flow_y >= flow_under || flow_left + w > px + pw - EDGE) flow_left = px + EDGE;
    flow_x = flow_left;
  }
  button(id, a, flow_x, flow_y, w, 60, s, strong);
  flow_x += w + 12;
}
static float about(page *p, float y)                   /* what is at the top of a page of one thing */
{
  const item *i = &p->about;
  int film = p->fill == FILL_MOVIE, series = p->fill == FILL_SERIES;
  int wide = film && i->type != T_MOVIE, shape = p->fill == FILL_ALBUM ? SHAPE_SQUARE : wide ? SHAPE_WIDE : SHAPE_TALL;      /* an episode's picture is one out of it */
  float h = CARD_H[shape], x = px + EDGE, tx = x + CARD_W[shape] + 24, w = px + pw - EDGE - tx;
  picture(i, shape, x, y, CARD_W[shape], h, 1);
  int n = d_lines(BIG, tx, y + 36, i->name, w, 44, wide ? 2 : 3, INK, 1, 1);
  float ty = y + 36 + (float)n * 44 - 8;
  char t[220], l[40];
  if (i->length && !series) { clock_text(l, sizeof l, i->length); fmt(t, sizeof t, i->sub[0] ? "%s   %s" : "%s%s", i->sub, l); }
  else if (series && i->unplayed) fmt(t, sizeof t, i->sub[0] ? "%s   %d not played" : "%s%d not played", i->sub, i->unplayed);
  else str_copy(t, sizeof t, i->sub);
  d_text(SMALL, tx, ty, t, w, DIM, 1);
  if ((film || series) && p->facts[0]) { ty += 28; d_text(SMALL, tx, ty, p->facts, w, DIM, 1); }
  if (film && ui_clock && i->length > i->at && p->loaded) {
    int m = ui_clock();
    if (m >= 0) { m = (m + (int)((i->length - i->at + 59999) / 60000)) % 1440; fmt(t, sizeof t, "Ends at %d:%02d", m / 60, m % 60); ty += 28; d_text(SMALL, tx, ty, t, w, DIM, 1); }
  }
  if (p->fill == FILL_ALBUM && p->loaded && p->rows && p->r[0].count > 1) button(H_SHUFFLE, 0, tx, y + h - 60 < ty + 20 ? ty + 20 : y + h - 60, 200, 60, "Shuffle", 0);
  if (!film && !series) return y + h + 28;
  float by = y + h - 60;
  if (by < ty + 18) by = ty + 18;
  if (wide) { by = y + h + 28; tx = x; }               /* under the picture: there is no room beside it */
  flow_x = flow_left = tx; flow_y = by; flow_under = y + h;
  if (film) {
    if (i->at) {
      clock_text(l, sizeof l, i->at); fmt(t, sizeof t, "Resume from %s", l);
      flow(H_PLAY, 0, t, 1); flow(H_PLAY_START, 0, "Play from beginning", 0);
    } else flow(H_PLAY, 0, "  Play  ", 1);
  } else if (p->up.id[0]) { fmt(t, sizeof t, p->up.at ? "Resume S%d E%d" : "Play S%d E%d", p->up.season, p->up.number); flow(H_UPNEXT, 0, t, 1); }
  if (p->loaded) {
    if (film) flow(H_PLAYED, 0, i->played ? "Played" : "Mark played", i->played);
    flow(H_FAV, 0, "Favourite", i->fav);
  }
  y = flow_y + 60 + 30;
  if (wide && y < by) y = by;
  if (film && p->loaded && (p->t.video[0] || p->t.sound_count)) {      /* what the file is */
    fmt(t, sizeof t, "%s%s%s", p->t.video, p->t.video[0] && p->t.sound_count ? "   \xC2\xB7   " : "", p->t.sound_count ? p->t.sounds[p->t.sound_at].about : "");
    d_text(SMALL, x, y - 2, t, pw - 2 * EDGE, DIM, 1);
    y += 24;
  }
  if (film && p->loaded && (p->t.sound_count > 1 || p->t.sub_count)) {      /* only when there is something to pick */
    static const char *const NAME[2] = { "Audio", "Subtitles" };
    for (int k = 0; k < 2; k++) {
      if (k == 0 ? p->t.sound_count < 2 : !p->t.sub_count) continue;      /* each only when it has something to pick */
      const char *v = k == 0 ? (p->t.sound_count ? p->t.sounds[p->t.sound_at].name : "") : p->t.sub_at < 0 ? "Off" : p->t.subs[p->t.sub_at].name;
      float q = hot(H_TRACK, k, 0, x, y, pw - 2 * EDGE, 64);
      if (q > 0) d_box(x - 8, y + 2, pw - 2 * EDGE + 16, 60, 10, CARD, q);
      d_text(NORMAL, x, y + 42, NAME[k], 220, INK, 1);
      d_text(NORMAL, x + 220, y + 42, v[0] ? v : "Default", pw - 2 * EDGE - 220, BLUE, 1);
      d_box(x, y + 63, pw - 2 * EDGE, 1, 0, LIFT, 0.7f);
      y += 64;
    }
    y += 30;                                           /* the description's first line rises above where it is written */
  }
  y += 14;
  n = d_lines(SMALL, x, y, p->text, pw - 2 * EDGE, 30, series ? 4 : 40, DIM, 1, 1);
  return y + (float)n * 30;
}
/* a row of things to tap that goes sideways: the seasons of a series, the chapters of a film */
static float strip(page *p, float y, int id, int at, float w, float h)
{
  float most = (float)p->list_count * (w + 12) - 12 - (pw - 2 * EDGE);
  if (band_count < ROWS + 2) { bands[band_count].y0 = y < view.y ? view.y : y; bands[band_count].y1 = y + h; bands[band_count].r = &p->strip; bands[band_count++].most = most; }
  roll(&p->strip.x, &p->strip.v, most);
  for (int i = 0; i < p->list_count; i++) {
    float x = px + EDGE + (float)i * (w + 12) - p->strip.x;
    if (x > px + pw || x + w < px) continue;
    float q = hot(id, i, 0, x, y, w, h);
    d_box(x, y, w, h, 12, i == at || q > 0 ? BLUE : LIFT, 1);
    if (id == H_CHAPTER) {
      char t[24];
      clock_text(t, sizeof t, p->list[i].ms);
      d_text(SMALL, x + 14, y + 30, p->list[i].name, w - 28, q > 0 ? ON : INK, 1);
      d_text(SMALL, x + 14, y + 58, t, w - 28, q > 0 ? ON : DIM, 1);
    } else centred(NORMAL, x + w / 2, y + h / 2 + 9, p->list[i].name, w - 20, i == at || q > 0 ? ON : INK, 1);
  }
  return y + h;
}
/* words to tap, side by side and on to the next line */
static float chips(float y, int id, int count, const char *(*name)(const page *, int), const page *p)
{
  float x = px + EDGE, right = px + pw - EDGE;
  for (int i = 0; i < count; i++) {
    const char *s = name(p, i);
    float w = d_width(NORMAL, s) + 36;
    if (w > 340) w = 340;
    if (x + w > right && x > px + EDGE) { x = px + EDGE; y += 72; }
    button(id, i, x, y, w, 60, s, 0);
    x += w + 10;
  }
  return count ? y + 72 : y;
}
static const char *recent_name(const page *p, int i) { (void)p; return recent[i]; }
static const char *genre_name(const page *p, int i) { return p->list[i].name; }
static float search_front(const page *p, float y)      /* with nothing typed: what was searched for, and the genres */
{
  float x = px + EDGE;
  if (recent_count) {
    d_text(SMALL, x, y + 28, "RECENT SEARCHES", 300, BLUE, 1);
    button(H_FORGET, 0, px + pw - EDGE - 130, y - 6, 130, 50, "Clear", 0);
    y = chips(y + 50, H_RECENT, recent_count, recent_name, p);
  }
  if (p->list_count) { d_text(SMALL, x, y + 28, "GENRES", 300, BLUE, 1); y = chips(y + 44, H_GENRE, p->list_count, genre_name, p); }
  return y;
}
static float right_room;                               /* the letters at the right edge take this much */
static float list_row(page *p, int k, float y)
{
  const row *r = &p->r[0];
  const item *i = &r->items[k];
  float x = px + EDGE, w = pw - 2 * EDGE - right_room;
  int mixed = p->about.type == T_PLAYLIST || p->fill == FILL_LIBRARY;      /* songs of many albums */
  if (y > view.y + view.h || y + 68 < view.y) return y + 68;
  int on = pl.show != SHOW_NOTHING && str_eq(pl.now.id, i->id);
  float q = hot(H_CARD, 0, k, x, y, w, 68);
  char t[20];
  if (q > 0) d_box(x - 8, y + 2, w + 16, 64, 10, CARD, q);
  fmt(t, sizeof t, "%d", i->number && !mixed ? i->number : k + 1);
  d_text(SMALL, x + 4, y + 42, t, 40, FAINT, 1);
  if (mixed && i->sub[0]) {      /* songs of many: who it is by, too */
    d_text(NORMAL, x + 52, y + 32, i->name, w - 150, on ? BLUE : INK, 1);
    d_text(SMALL, x + 52, y + 57, i->sub, w - 150, DIM, 1);
  } else d_text(NORMAL, x + 52, y + 43, i->name, w - 150, on ? BLUE : INK, 1);
  clock_text(t, sizeof t, i->length);
  d_text(SMALL, x + w - 4 - d_width(SMALL, t), y + 42, t, 90, DIM, 1);
  d_box(x, y + 67, w, 1, 0, LIFT, 0.7f);
  return y + 68;
}
static float update_note(float y)                     /* a newer version is out, at the top of the home page */
{
  if (tile || !g_set.update_check || !update_ready || update_seen || str_eq(update_version, g_set.skip_update)) return y;      /* the tile has no room for it */
  char t[120];
  fmt(t, sizeof t, "Senstream %s is available. Update it in Homebrew or with a USB stick.", update_version);
  float x = px + EDGE, w = pw - 2 * EDGE;
  int n = d_lines(NORMAL, x + 24, y + 44, t, w - 48, 36, 3, INK, 1, 0);
  float h = 44 + (float)n * 36 + 80;
  d_box(x, y + 4, w, h, 18, CARD, 1);
  d_lines(NORMAL, x + 24, y + 44, t, w - 48, 36, 3, INK, 1, 1);
  button(H_UPDATE_OK, 0, x + 24, y + h - 76, 160, 60, "Later", 1);
  button(H_UPDATE_SKIP, 0, x + 200, y + h - 76, 300, 60, "Skip this version", 0);
  return y + h + 24;
}
/* cards over several lines, as many side by side as fit */
static float cards(row *r, int k, float y)
{
  float w = CARD_W[r->shape], h = CARD_H[r->shape], room = pw - 2 * EDGE - right_room;
  int across = (int)((room + 6) / (w + 6));
  if (across < 1) across = 1;
  float gap = across > 1 ? (room - w * (float)across) / (float)(across - 1) : 0, left = px + EDGE;
  if (gap > 28) { gap = 28; left += (room - w * (float)across - gap * (float)(across - 1)) / 2; }
  for (int i = 0; i < r->count; i++) card(&r->items[i], r->shape, k, i, left + (float)(i % across) * (w + gap), y + (float)(i / across) * (h + 74));
  return y + (float)((r->count + across - 1) / across) * (h + 74);
}
static void show_page(page *p, float top, float bottom)
{
  float in = now - page_since < 180 ? (float)(now - page_since) / 180 : 1;
  int grid = p->fill == FILL_GRID || p->fill == FILL_LIBRARY, usable = p->loaded || (grid && !p->busy) || (p->fill == FILL_HOME && p->rows);
  if (in < 1) moving = 1;
  clip_to(px, top, pw, bottom - top);
  on_page = 1;
  scroll_y = &p->y; scroll_v = &p->vy;
  static const page *most_of;                          /* page_most is of the page that was drawn last: another one is not held to it */
  if (most_of != p) { most_of = p; page_most = 1e9f; }
  roll(&p->y, &p->vy, page_most);
  float y = top - (float)(int)p->y + (1 - in) * 30 + 6, start = y;
  if (!grid && p->fill != FILL_HOME && p->fill != FILL_SEARCH) y = about(p, y + 8);
  if (p->fill == FILL_HOME) y = update_note(y);
  if (p->fill == FILL_SERIES && p->loaded && p->list_count > 1) y = strip(p, y + 12, H_SEASON, p->season, 190, 62) + 24;
  else if (p->fill == FILL_SERIES) y += 12;
  if (p->fill == FILL_MOVIE && p->loaded && p->list_count > 1) {
    d_text(NORMAL, px + EDGE, y + 44, "Chapters", pw - 2 * EDGE, INK, 1);
    y = strip(p, y + 62, H_CHAPTER, -1, 210, 74) + 16;
  }
  if (p->fill == FILL_SEARCH && !p->about.name[0] && p->loaded) y = search_front(p, y);
  if (p->error[0] && !p->busy) {
    int n = d_lines(NORMAL, px + 60, y + 60, p->error, pw - 120, 36, 4, INK, 1, 1);
    button(H_AGAIN, 0, px + pw / 2 - 100, y + 50 + (float)n * 36, 200, 60, "Retry", 0);
  } else if (!usable) dots(px + pw / 2, p->fill == FILL_MOVIE || p->fill == FILL_SERIES ? y + 60 : (y + bottom) / 2, 1);
  else if (!p->rows || (grid && !p->r[0].count && !p->busy)) {
    char t[160];
    if (p->fill == FILL_SEARCH && p->about.name[0]) { fmt(t, sizeof t, "Sorry! No results found for \"%s\"", p->about.name); d_lines(NORMAL, px + 60, y + 80, t, pw - 120, 36, 3, DIM, 1, 1); }
    else if (p->fill != FILL_MOVIE && p->fill != FILL_SEARCH) centred(NORMAL, px + pw / 2, y + 80, "Nothing here.", pw - 80, DIM, 1);
  }
  if (usable || (grid && p->rows)) for (int k = 0; k < p->rows; k++) {
    row *r = &p->r[k];
    int list = r->shape == SHAPE_LIST;
    if (list || grid || (p->fill == FILL_SERIES && !k)) {
      if (list) for (int i = 0; i < r->count; i++) y = list_row(p, i, y);
      else y = cards(r, k, y);
      if (grid && r->count < r->total) {
        if (!p->busy && !p->error[0] && y < bottom + 900) jelly_fill(p);
        dots(px + pw / 2, y + 20, 1); y += 60;
      }
      continue;
    }
    float w = CARD_W[r->shape], h = CARD_H[r->shape];
    char title[90];
    fmt(title, sizeof title, p->fill == FILL_HOME && r->parent[0] ? "Recently Added in %s" : "%s", r->title);
    d_text(NORMAL, px + EDGE, y + 32, title, pw - 240, INK, 1);
    if (r->parent[0]) { float q = hot(H_ALL, k, 0, px + pw - 170, y - 8, 170, 60); d_text(SMALL, px + pw - EDGE - d_width(SMALL, "See all \xE2\x80\xBA"), y + 31, "See all \xE2\x80\xBA", 140, q > 0 ? INK : BLUE, 1); }
    y += p->fill == FILL_SEARCH ? 40 : 50;            /* a row has to fit above the keyboard */
    float most = (float)r->count * (w + 16) - 16 - (pw - 2 * EDGE);
    if (band_count < ROWS + 2) { bands[band_count].y0 = y < view.y ? view.y : y; bands[band_count].y1 = y + h + 54; bands[band_count].r = r; bands[band_count++].most = most; }
    roll(&r->x, &r->v, most);
    for (int i = 0; i < r->count; i++) card(&r->items[i], r->shape, k, i, px + EDGE + (float)i * (w + 16) - r->x, y);
    y += h + 54 + 26;
  }
  if (p->fill == FILL_HOME && p->busy && p->rows) { dots(px + pw / 2, y + 20, 1); y += 50; }      /* more rows come */
  page_most = y + 20 - start - (bottom - top);
  on_page = 0;
}

/* ---- a library: the buttons above it, and the letters at its right edge ---- */
static void chip(int which, float x, float y, float w, const char *label, const char *value, int on)
{
  float q = hot(H_CHIP, which, 0, x, y, w, 62);
  d_box(x, y, w, 62, 12, q > 0 ? BLUE : LIFT, 1);
  if (on) d_box(x + 14, y + 56, w - 28, 3, 1.5f, BLUE, 1);      /* something is narrowed down */
  d_text(SMALL, x + 14, y + 23, label, w - 28, q > 0 ? ON : DIM, 1);
  d_text(NORMAL, x + 14, y + 51, value, w - 24, q > 0 ? ON : INK, 1);
}
static void show_library(page *p, float top, float bottom)
{
  const libview *v = &p->v;
  int modes = mode_count(v->kind), special = (v->kind == LIB_TV && v->mode == MODE_THIRD) || (v->kind == LIB_MUSIC && v->mode == MUSIC_GENRES);
  int genres = !special && (v->kind == LIB_MOVIES ? !v->mode : v->kind == LIB_TV ? !v->mode : v->kind == LIB_MUSIC && (v->mode == MUSIC_ALBUMS || v->mode == MUSIC_SONGS));
  int letters = !special && v->sort == SORT_NAME && !tile;
  float head = tile ? 70 : 104;
  right_room = letters ? 32 : 0;
  show_page(p, top + head, bottom);
  right_room = 0;
  clip_to(px, top, pw, bottom - top);
  d_box(px, top, pw, head, 0, BACK, 1);
  int n = (modes > 0) + (special ? 0 : 2 + genres), k = 0;
  float w = n ? (pw - 2 * EDGE - 10 * (float)(n - 1)) / (float)n : 0;
  if (w > 232) w = 232;
#define NEXT_X (px + EDGE + (float)k++ * (w + 10))
  if (modes) chip(C_VIEW, NEXT_X, top + 2, w, "View", mode_name(v->kind, v->mode), 0);
  if (!special) {
    chip(C_FILTER, NEXT_X, top + 2, w, "Show", FILTER_NAMES[v->filter], v->filter != FILTER_ALL);
    chip(C_SORT, NEXT_X, top + 2, w, v->sort == SORT_RANDOM ? "Sort" : TURNED[v->sort][v->desc], SORT_NAMES[v->sort], 0);
  }
  if (genres) chip(C_GENRE, NEXT_X, top + 2, w, "Genre", v->genre[0] ? v->genre_name : "All", v->genre[0] != 0);
  if (tile) return;
  if (p->rows && (p->loaded || !p->busy)) {
    static const char *const WHAT[] = { "items", "films", "shows", "albums", "videos", "videos", "collections", "playlists" };
    const char *what = modes && v->mode ? mode_name(v->kind, v->mode) : WHAT[v->kind];
    char t[120], l[20];
    str_copy(l, sizeof l, what);
    for (char *c = l; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
    if (p->r[0].total == 1 && l[0]) l[strlen(l) - 1] = 0;      /* one film, not one films */
    fmt(t, sizeof t, v->letter ? "%d %s, beginning with %c" : "%d %s", p->r[0].total, special && v->kind == LIB_TV ? "to watch next" : l, v->letter);
    d_text(SMALL, px + EDGE, top + 92, t, pw - 2 * EDGE, DIM, 1);
  }
  if (!letters) return;
  letters_y = top + head; letters_h = bottom - letters_y - 4;
  if (letters_h < 270) { letters_h = 0; return; }
  float each = letters_h / 27, x = px + pw - 34;
  hot(H_LETTER, 0, 0, px + pw - 48, letters_y, 48, letters_h);
  for (int i = 0; i < 27; i++) {
    char c[2] = { i ? (char)('A' + i - 1) : '#', 0 };
    float y = letters_y + each * (float)i;
    int on = v->letter == c[0] || letter_at == i;
    if (on) d_box(x - 2, y, 28, each, each / 2 < 12 ? each / 2 : 12, BLUE, 1);
    centred(SMALL, x + 12, y + each / 2 + 7, c, 28, on ? ON : DIM, 1);
  }
  if (letter_at >= 0) {                                /* large, beside the finger */
    char c[2] = { letter_at ? (char)('A' + letter_at - 1) : '#', 0 };
    d_box(px + pw - 180, letters_y + letters_h / 2 - 50, 100, 100, 18, CARD, 0.95f);
    centred(BIG, px + pw - 130, letters_y + letters_h / 2 + 14, c, 90, INK, 1);
    moving = 1;
  }
}

/* ---- who uses it ---- */
static void show_users(float top, float bottom)
{
  float x = px + EDGE, w = pw - 2 * EDGE, y = top + 12;
  clip_to(px, top, pw, bottom - top);
  for (int i = -1; i < g_other_count; i++) {           /* -1: the one using it now */
    const char *name = i < 0 ? g_set.name : g_others[i].name, *at = i < 0 ? g_set.address : g_others[i].address;
    float q = i < 0 ? 0 : hot(H_USER, i, 0, x, y, w, 88);
    if (q > 0) d_box(x - 8, y + 2, w + 16, 84, 10, CARD, q);
    d_box(x, y + 14, 60, 60, 30, i < 0 ? BLUE : LIFT, 1);
    char first[8] = { name[0], 0 };
    for (int k = 1; k < 4 && ((u8)name[k] & 0xC0) == 0x80; k++) first[k] = name[k];      /* the first letter, also when it is two bytes or more */
    centred(NORMAL, x + 30, y + 54, first, 50, INK, 1);
    d_text(NORMAL, x + 80, y + 40, name, w - 260, INK, 1); d_text(SMALL, x + 80, y + 70, at, w - 260, DIM, 1);
    if (i < 0) d_text(SMALL, x + w - d_width(SMALL, "Signed in"), y + 52, "Signed in", 200, BLUE, 1);
    d_box(x, y + 87, w, 1, 0, LIFT, 0.7f);
    y += 88;
  }
  if (g_other_count < OTHERS) button(H_ADD_USER, 0, x, y + 28, 240, 60, "Add User", 0);
}

/* ---- setting up ---- */
void keyboard(float bottom)
{
  float kh = 66, y = bottom - 5 * kh - 8, w = (pw - 16) / (signs ? 11 : 10);      /* as many as the longest row has */
  for (int r = 0; r < 4; r++, y += kh) {
    const char *k = KEYS[signs ? 2 : shift][r];
    int n = 0;
    for (const char *s = k; *s; s++) if (((u8)*s & 0xC0) != 0x80) n++;
    float x = px + (pw - (float)n * w) / 2;
    for (int i = 0; i < n; i++, x += w) {
      char t[3] = { *k++, 0, 0 };
      int code = (u8)t[0];
      if (code >= 0x80) { t[1] = *k++; code = (code & 31) << 6 | (t[1] & 63); }
      float p = hot(H_KEY, code, r, x, y, w, kh);
      if (finger.drag == 4 && pressed.id == H_KEY && r == pressed.b && (code | 32) == (pressed.a | 32)) { pressed.x = x; pressed.y = y; pressed.w = w; }      /* the keys can move under the finger: the accents follow */
      d_box(x + 3, y + 3, w - 6, kh - 6, 9, p > 0 ? BLUE : LIFT, 1);
      centred(NORMAL, x + w / 2, y + kh / 2 + 9, t, w, INK, 1);
    }
  }
  static const struct { int code; float w; const char *text; } LAST[4] = { { K_SHIFT, 2, "Shift" }, { K_SIGNS, 2, "#+=" }, { K_SPACE, 4.5f, "Space" }, { K_DELETE, 2.5f, "Delete" } };
  float x = px + 8, letter = w;
  w = (pw - 16) / 11;                                  /* the last row stays as it is with the signs */
  for (int i = 0; i < 4; x += LAST[i++].w * w) {
    float p = hot(H_KEY, LAST[i].code, 9, x, y, LAST[i].w * w, kh);
    int on = (LAST[i].code == K_SHIFT && shift) || (LAST[i].code == K_SIGNS && signs);
    d_box(x + 3, y + 3, LAST[i].w * w - 6, kh - 6, 9, p > 0 || on ? BLUE : CARD, 1);
    centred(SMALL, x + LAST[i].w * w / 2, y + kh / 2 + 7, LAST[i].text, 200, INK, 1);
  }
  w = letter;
  held.open = held.n = 0;
  if (!finger.on || finger.drag != 4 || pressed.id != H_KEY) return;
  for (int i = 0; i < (int)(sizeof ACCENTS / sizeof *ACCENTS); i++)      /* a letter held down: its accents over it, capitals for a capital */
    if (ACCENTS[i].key == (held.key | 32)) for (int k = 0; k < 8 && ACCENTS[i].alt[k]; k++) { int c = ACCENTS[i].alt[k]; held.alt[held.n++] = held.key & 32 || c == 0xDF ? c : c == 0xFF ? 0x178 : c > 0xFF ? c - 1 : c - 32; }
  if (!held.n) return;
  if (now - held.t < 450) { moving = 1; return; }      /* drawn again when it is time */
  held.open = 1; held.w = w; held.h = kh; held.y = pressed.y - kh - 6; held.x = pressed.x + pressed.w / 2 - w * (float)held.n / 2;
  if (held.x < px + 8) held.x = px + 8;
  if (held.x + w * (float)held.n > px + pw - 8) held.x = px + pw - 8 - w * (float)held.n;
  d_box(held.x - 6, held.y - 6, w * (float)held.n + 12, kh + 12, 14, BACK, 1);
  for (int i = 0; i < held.n; i++) {
    char t[3] = { (char)(0xC0 | held.alt[i] >> 6), (char)(0x80 | (held.alt[i] & 63)), 0 };
    float x = held.x + (float)i * w;
    d_box(x + 3, held.y + 3, w - 6, kh - 6, 9, i == held.at ? BLUE : LIFT, 1);
    centred(NORMAL, x + w / 2, held.y + kh / 2 + 9, t, w, INK, 1);
  }
}
void text_field(int which, float y, const char *name, const char *text, const char *example)
{
  float x = px + EDGE, w = pw - 2 * EDGE - (which == 3 ? 216 : 0);
  char s[100];
  hot(H_FIELD, which, 0, x, y, w, 96);
  d_text(SMALL, x, y + 20, name, w, DIM, 1);
  d_box(x, y + 32, w, 60, 10, field == which ? BLUE : LIFT, 1); d_box(x + 2, y + 34, w - 4, 56, 8, CARD, 1);
  if (which == 2) { int n = 0; for (const char *c = text; *c && n < 40; c++) if (((u8)*c & 0xC0) != 0x80) s[n++] = '*'; s[n] = 0; text = s; }
  while (d_width(NORMAL, text) > w - 50) { text++; while (((u8)*text & 0xC0) == 0x80) text++; }      /* its end is what is being typed */
  if (*text) d_text(NORMAL, x + 16, y + 71, text, w, INK, 1); else d_text(NORMAL, x + 16, y + 71, example, w - 30, FAINT, 1);
  if (field == which) { if (now / 500 % 2) d_box(x + 18 + d_width(NORMAL, text), y + 44, 2.5f, 36, 1, INK, 1); moving = 1; }
}
static void set_up(void)
{
  float bottom = py + ph, cx = px + pw / 2, w = pw - 2 * EDGE, y;
  int state = login_state;
  clip_to(px, py, pw, ph);
  if (!tile && g_other_count && !g_set.token[0]) button(H_CANCEL_ADD, 0, px + pw - EDGE - 160, py + 12, 160, 56, "Cancel", 0);      /* another one is signed in */
  if (tile) {
    centred(BIG, cx, py + 120, "Senstream", w, INK, 1);
    centred(NORMAL, cx, py + 170, "Open in full screen to set up.", w, DIM, 1);
    button(H_FULL, 0, cx - 130, py + 215, 260, 64, "Full screen", 1);
    return;
  }
  if (state == LOGIN_CODE) {
    char t[24];
    int n = 0;
    centred(NORMAL, cx, py + 130, login_server[0] ? login_server : "Jellyfin", w, DIM, 1);
    centred(BIG, cx, py + 185, "Quick Connect code", w, INK, 1);
    d_box(cx - 200, py + 235, 400, 110, 18, CARD, 1);
    for (int i = 0; login_code[i] && n < 20; i++) { if (i == 3) t[n++] = ' '; t[n++] = login_code[i]; t[n++] = ' '; }
    t[n ? n - 1 : 0] = 0;
    centred(BIG, cx, py + 304, t, 390, INK, 1);
    d_lines(NORMAL, px + 80, py + 410, "To sign in, open Jellyfin on a device where you are already signed in, select Quick Connect in the user menu and enter this code.", pw - 160, 38, 5, DIM, 1, 1);
    dots(cx, py + 580, 0.6f);
    button(H_USE_PASSWORD, 0, cx - 170, bottom - 180, 340, 60, "Manual Login", 0); button(H_OTHER, 0, cx - 170, bottom - 100, 340, 60, "Change Server", 0);
    return;
  }
  if (!other_server && (typing_login || state == LOGIN_NO_CODES)) {
    if (field == 0) field = 1;
    d_text(BIG, px + EDGE, py + 58, "Please sign in", w, INK, 1);
    text_field(1, py + 84, "Username", user, ""); text_field(2, py + 190, "Password", password, "");
    y = py + 312;
    if (state == LOGIN_WORKING) dots(px + EDGE + 100, y + 30, 1); else button(H_LOGIN, 0, px + EDGE, y, 200, 60, "Sign In", 1);
    button(H_USE_CODE, 0, px + EDGE + 216, y, 250, 60, "Quick Connect", 0); button(H_OTHER, 0, px + EDGE + 482, y, 218, 60, "Change Server", 0);
    if (state == LOGIN_FAILED || state == LOGIN_NO_CODES) d_lines(SMALL, px + EDGE, y + 94, login_text, w, 28, 3, state == LOGIN_FAILED ? RED : DIM, 1, 1);
    keyboard(bottom);
    return;
  }
  field = 0;
  d_text(BIG, px + EDGE, py + 58, "Connect to Server", w, INK, 1);
  text_field(0, py + 84, "Host", address, "https://jellyfin.example.com");
  float q = hot(H_CHECK, 0, 0, px + EDGE, py + 190, w, 70);
  static float knob = 1;
  knob = to(knob, (float)g_set.check, 60);
  d_box(px + EDGE, py + 208, 64, 34, 17, g_set.check ? BLUE : LIFT, 1 - 0.3f * q); d_box(px + EDGE + 4 + 30 * knob, py + 212, 26, 26, 13, INK, 1);
  d_text(NORMAL, px + EDGE + 82, py + 234, "Validate certificate", 300, INK, 1);
  if (state == LOGIN_WORKING) dots(px + pw - EDGE - 100, py + 226, 1); else button(H_CONNECT, 0, px + pw - EDGE - 200, py + 194, 200, 62, "Connect", 1);
  const char *say = state == LOGIN_FAILED ? login_text : !str_find(address, "http://") ? "This connection is not secure. Others on the network may be able to read your password."
                  : !g_set.check ? "The server's certificate is not checked. Only use this with your own server." : "Video uses about 300 MB to 1.4 GB of data per hour.";
  d_lines(SMALL, px + EDGE, py + 296, say, w, 28, 4, state == LOGIN_FAILED ? RED : DIM, 1, 1);
  d_lines(SMALL, px + EDGE, py + 436, UNOFFICIAL, w - 330, 28, 2, FAINT, 1, 1);
  button(H_CLIP, 0, px + pw - EDGE - 300, py + 414, 300, 60, "Test clip from USB", 0);
  keyboard(bottom);
}

/* ---- search ---- */
static void show_search(page *p, float top, float bottom)      /* the field stays where it is; the keyboard is there while it is typed in */
{
  int keys = field == 3 && !tile;
  float end = keys ? bottom - 5 * 66 - 8 : bottom;
  show_page(p, top + 98, end);
  clip_to(px, top, pw, bottom - top);
  text_field(3, top, "", words, "Search");
  button(H_FIND, 0, px + pw - EDGE - 200, top + 32, 200, 60, "Search", 1);
  if (keys) keyboard(bottom);
}

/* ---- the player ---- */
/* In a car the unit's video plane lies ABOVE this window: each button, letter and list inside the picture was hidden by it, still took
 * touches, and what was beside the picture was seen. So nothing may lie in the picture's place: while the controls are there it keeps clear of the
 * title above it and of the controls below it, which have their place at the foot with any film, and without them it has the whole place but for a
 * strip for subtitles; what there is to say goes beside it, and a list takes it away. */
static float head(void) { return tile ? 64 : 84; }
static float foot(void) { return tile ? 136 : 196; }
static float row_at(void) { return py + ph - (tile ? 90 : 132); }     /* the middle of the round buttons */
static float seen;                                     /* how much the controls over a film are there, 0 to 1 */
static int jumping(void) { return film_tap.by || film_tap.winds; }
static int skip_now(void)                              /* the part of the film that Skip is offered for, -1: none */
{
  if (str_eq(g_segments.id, pl.now.id)) for (int k = 0; k < g_segments.count; k++) if (pl.at >= g_segments.s[k].from && pl.at + 1000 < g_segments.s[k].till) return k;
  return -1;
}
/* the picture on the plane, as large as it fits there, and as near to the middle as it can be. As graph30.c reckons: multiples of 4. 0: no room */
static int room_for(void) { int h = ((int)ph - (int)head() - (int)foot()) & ~3; return h >= 96 ? h : 0; }
static int subs_strip(void) { return !subs_there() ? 0 : tile ? 64 : options_subs().size >= 2 ? 100 : 80; }
static void fit(int w, int h, int ah, int *dw, int *dh)
{
  *dw = (int)pw & ~3; *dh = (*dw * h / w) & ~3;
  if (*dh > ah) { *dh = ah; *dw = (*dh * w / h) & ~3; }
}
/* The room's height for a film of w x h. The filters are joined anew for another room (video.c), so it changes only if the picture's size does */
static int room_of(int w, int h)
{
  int with = room_for(), all = ((int)ph - subs_strip()) & ~3, a, b, c, d;
  if (!with || w <= 0 || h <= 0 || controls_stay(now) || seen > 0 || jumping() || (!tile && skip_now() >= 0)) return with;
  fit(w, h, with, &a, &b); fit(w, h, all, &c, &d);
  return a == c && b == d ? with : all;
}
static int plane_rect(int r[4])
{
  int w = pl.film_w, h = pl.film_h, dw, dh, y, ah;
  r[0] = r[1] = r[2] = r[3] = 0;
  if (!player_open || w <= 0 || h <= 0 || !room_for() || pl.sound_only || pl.show == SHOW_NOTHING || (tile && !g_set.small_film) || options_menu_open() || options_list_open()) return 0;
  ah = room_of(w, h);
  fit(w, h, ah, &dw, &dh);
  y = ((int)ph - dh) / 2;
  if (ah == room_for()) {
    if (y > (int)ph - (int)foot() - dh) y = (int)ph - (int)foot() - dh;
    if (y < (int)head()) y = (int)head();
  } else if (options_subs().place == 2) { if (y < subs_strip()) y = subs_strip(); }      /* the subtitles at the top, or under the picture */
  else if (y > (int)ph - subs_strip() - dh) y = (int)ph - subs_strip() - dh;
  r[0] = (int)px + ((int)pw - dw) / 2; r[1] = (int)py + y; r[2] = dw; r[3] = dh;
  return 1;
}
void ui_plane(int r[4], int *aw, int *ah)
{
  static int w, h;                                     /* of the last film: the plane is away for a moment while its filters are joined anew */
  os_lock(LOCK_UI);
  if (pl.film_w > 0) { w = pl.film_w; h = pl.film_h; }
  int none = !room_for() || (tile && !g_set.small_film);
  *aw = none ? 0 : (int)pw; *ah = none ? 0 : room_of(w, h);
  plane_rect(r);
  os_unlock(LOCK_UI);
}
static rect picture_at;                                /* where the film is to be seen, w 0: nowhere. Without its own black bars, where they are covered */
static int above_us;                                   /* it is on the plane: nothing drawn there is seen */
/* So that it does not matter which of the two lies above, the window is see-through where the plane's picture is. The car's own background would be seen
 * beside any picture: all of the place is covered but the picture */
static void around_picture(void)
{
  rect room = { px, py, pw, ph }, film = { px, py, 0, 0 };
  int w = pl.film_w, h = pl.film_h, on_plane = w > 0, r[4], art = -1;
  float aspect = 1;
  u32 since;
  above_us = 0;
  if (on_plane && !plane_rect(r)) {                    /* no picture now */
    d_box(px, py, pw, ph, 0, 0, 1);
    if (tile) centred(SMALL, px + pw / 2, py + head() + (ph - head() - foot()) / 2, "The picture is shown in full screen.", pw - 80, DIM, 1);
    picture_at = film;
    return;
  }
  if (on_plane) { above_us = 1; film.x = (float)r[0]; film.y = (float)r[1]; film.w = (float)r[2]; film.h = (float)r[3]; }
  else { draw_film(&w, &h); if (w > 0 && h > 0) film = d_fit(room, w, h); }
  if (g_set.film_back == BACK_ART) art = art_get(&pl.now, ART_BLUR, now, &since, &aspect);
  picture_at = back_draw(g_set.film_back, room, film, art, aspect, THEMES[g_set.theme].back, g_set.film_light, now);
  if (on_plane) picture_at = film;                     /* its own black bars are there: they cannot be covered */
}
static void player_look(void)                          /* over a film: light letters on dark, whatever the pages look like */
{
  u32 accent = ui_look.accent, on = ui_look.on;
  if (g_set.theme != 2 || !(!pl.sound_only && pl.show != SHOW_NOTHING)) return;
  ui_look = THEMES[0]; ui_look.accent = accent; ui_look.on = on;
}
static u32 seen_at(void) { int t = (int)pl.at - g_set.delay; return t > 0 ? (u32)t : 0; }      /* the film's time in the picture: it is held back by that much */
static void show_subtitles(float controls)
{
  rect room = { px, py, pw, ph };
  sub_look look = options_subs();
  if (picture_at.w <= 0 || options_menu_open()) return;
  if (tile) look.size = 0;
  if (above_us) {                                      /* under the picture, close to it; while the controls are there, or if one likes it so, over it */
    float low = picture_at.y + picture_at.h, top = py + (controls > 0 ? head() : 0), end = py + ph - (controls > 0 ? foot() : 0), least = look.size >= 2 ? 76 : tile ? 40 : 56;
    rect under = { px, low, pw, end - low }, over = { px, top, pw, picture_at.y - top };
    int up = look.place == 2 ? over.h >= least : under.h < least;
    if ((up ? over.h : under.h) < least) return;       /* for a moment, until the controls have gone */
    look.place = up ? 0 : 2;                           /* at that place's foot, or at its head */
    subs_draw(seen_at(), &look, up ? over : under, up ? over : under, 0);
    return;
  }
  subs_draw(seen_at(), &look, picture_at, room, controls > 0 ? (foot() + 4) * controls : 0);
}
static void show_jump(void)                            /* how far, and where that is: in the place of the round buttons */
{
  char t[40], c[24];
  if (!jumping()) return;
  int ms = (int)jump_to() - (int)film_tap.from, s = (ms < 0 ? -ms : ms) / 1000, side = film_tap.winds ? film_tap.winds : film_tap.by < 0 ? -1 : 1;
  if (!film_tap.winds) s = (film_tap.by < 0 ? -film_tap.by : film_tap.by) / 1000;
  float cx = px + pw / 2, cy = row_at(), r = tile ? 34 : 44;
  moving = 1;
  d_box(cx - 200, cy - r, 400, 2 * r, r, 0, 0.62f);
  for (int i = 0; i < 3; i++) d_triangle(cx + (float)(side * (118 + i * 26)), cy, side * 12.0f, 0xF2F4F8, now / 160 % 3 == (u32)i ? 1 : 0.45f);
  if (s < 60) fmt(t, sizeof t, "%s%d s", ms < 0 || film_tap.by < 0 ? "\xE2\x88\x92" : "+", s); else fmt(t, sizeof t, "%s%d:%02d", ms < 0 ? "\xE2\x88\x92" : "+", s / 60, s % 60);
  centred(NORMAL, cx, cy - 2, t, 190, 0xF2F4F8, 1);
  clock_text(c, sizeof c, jump_to()); centred(SMALL, cx, cy + 24, c, 190, 0xB8C0CC, 1);
}
static void draw_player(rect *film)
{
  int film_on = !pl.sound_only && pl.show != SHOW_NOTHING, stay = controls_stay(now);
  float cx = px + pw / 2, cy = film_on ? row_at() : py + ph / 2, a, big = film_on && tile ? 36 : 52, small = film_on && tile ? 30 : 40;
  clip_to(px, py, pw, ph);
  seen = to(seen, stay ? 1 : 0, 90);
  if (film_on && pl.show == SHOW_PAUSE && stay) moving = 1;      /* until they go */
  a = seen;
  if (film_on) {
    if (pl.film_w <= 0) { film->x = px; film->y = py; film->w = pw; film->h = ph; }
    around_picture(); show_subtitles(jumping() ? 1 : a);
  }
  /* where the round buttons are, or over the picture while they are there, if there is room for it */
  float skip_y = stay ? py + head() + 8 : cy - 32;
  int part = skip_now();
  if (film_on && !tile && !jumping() && !options_menu_open() && part >= 0 && (!stay || !above_us || skip_y + 68 <= picture_at.y))
    button(H_SKIP, part, px + pw - EDGE - 230, skip_y, 230, 64, g_segments.s[part].credits ? "Skip credits" : "Skip intro", 1);
  if (film_on && a < 0.5f && pl.show == SHOW_BUSY && !jumping()) { d_box(cx - big, cy - big, 2 * big, 2 * big, big, 0, 0.6f); dots(cx, cy, 1); }
  if (film_on && jumping()) a = 1;                     /* the bar shows where it goes */
  if (a <= 0) return;
  if (pl.sound_only) {
    float s = tile ? 150 : 300, y = tile ? py + 66 : py + 110;
    u32 since;
    float aspect;
    int art = art_get(&pl.now, SHAPE_SQUARE, now, &since, &aspect);
    if (tile) { if (art >= 0) d_art(art, aspect, px + EDGE, y, s, s, 12, 1); else d_box(px + EDGE, y, s, s, 12, CARD, 1);
      d_text(NORMAL, px + EDGE + s + 24, y + 40, pl.now.name, pw - s - 250, INK, 1); d_text(SMALL, px + EDGE + s + 24, y + 72, pl.now.sub, pw - s - 250, DIM, 1); }
    else { if (art >= 0) d_art(art, aspect, cx - s / 2, y, s, s, 14, 1); else d_box(cx - s / 2, y, s, s, 14, CARD, 1);
      centred(BIG, cx, y + s + 60, pl.now.name, pw - 80, INK, 1); centred(NORMAL, cx, y + s + 98, pl.now.sub, pw - 80, DIM, 1); }
    cy = tile ? py + ph - 130 : py + ph - 220;
  } else { d_box(px, py, pw, head(), 0, 0, 0.55f * a); d_box(px, py + ph - foot(), pw, foot(), 0, 0, 0.55f * a); }

  float up = film_on && tile ? 10 : 0;                 /* the small place has a lower title */
  back_button(film_on && jelly_plane ? head() : 110, py + 46 - up, a);      /* the picture on the plane begins right under the title */
  if (!tile && pl.show != SHOW_NOTHING) {              /* the options: three sliders, as for the settings */
    float p = hot(H_MENU, 0, 0, px + pw - 100, py, 100, 84), x = px + pw - EDGE - 38;
    static const float KNOB[3] = { 22, 8, 16 };
    for (int i = 0; i < 3; i++) { float y = py + 42 + (float)(i - 1) * 12; d_box(x, y - 1.5f, 38, 3, 1.5f, p > 0 ? BLUE : INK, a); d_box(x + KNOB[i], y - 5, 10, 10, 5, p > 0 ? BLUE : INK, a); }
  }
  /* what there is to say about a film: over the picture, if there is room for it, else instead of the second line of the title */
  int says = pl.text && pl.text[0], lines = says ? d_lines(NORMAL, 0, 0, pl.text, pw - 120, 34, 3, INK, 1, 0) : 0;
  float box_h = (float)lines * 34 + 20, box_y = !film_on ? (pl.sound_only ? cy - 70 - box_h : cy + 70) : above_us ? (py + head() + picture_at.y - box_h) / 2 : py + (ph - box_h) / 2;
  int in_title = says && film_on && above_us && box_h + 8 > picture_at.y - py - head();
  if (!pl.sound_only) { d_text(NORMAL, px + TITLE_X, py + 42 - up, pl.now.name, pw - TITLE_X - 110, INK, a); d_text(SMALL, px + TITLE_X, py + 72 - 1.4f * up, in_title ? pl.text : pl.now.sub, pw - TITLE_X - 110, in_title ? INK : DIM, a); }
  if (tile) { hot(H_FULL, 0, 0, px + pw - 100, py, 100, film_on ? head() : 84); full_sign(px + pw - EDGE - 20, py + 42 - up, 1, a); }
  int ends = pl.length > 0;                            /* a test clip has no length: no going back and forth */
  if (film_on && jumping()) goto bar;                  /* show_jump has the place of the round buttons */
  if (ends && pl.show != SHOW_NOTHING) {
    round_button(H_EARLIER, cx - 130, cy, small, a); centred(SMALL, cx - 130, cy + 7, "\xE2\x88\x92""10 s", 80, INK, a);
    round_button(H_LATER, cx + 130, cy, small, a); centred(SMALL, cx + 130, cy + 7, "+30 s", 80, INK, a);
  }
  if (pl.next) { round_button(H_NEXT, cx + 240, cy, small, a); d_triangle(cx + 236, cy, 13, INK, a); d_box(cx + 250, cy - 13, 4, 26, 1.5f, INK, a); }
  if (pl.sound_only) { round_button(H_STOP, cx - 240, cy, 40, a); d_box(cx - 251, cy - 11, 22, 22, 3, INK, a); }
  if (pl.show == SHOW_BUSY) { d_box(cx - big, cy - big, 2 * big, 2 * big, big, LIFT, 0.8f * a); dots(cx, cy, a); }
  else {
    round_button(H_TOGGLE, cx, cy, big, a);
    if (pl.show == SHOW_PAUSE) { d_box(cx - 16, cy - 21, 10, 42, 2.5f, INK, a); d_box(cx + 6, cy - 21, 10, 42, 2.5f, INK, a); } else d_triangle(cx, cy, 23, INK, a);
  }
  if (says && !in_title) {
    d_box(px + 40, box_y, pw - 80, box_h, 14, 0, 0.7f);
    d_lines(NORMAL, px + 60, box_y + 36, pl.text, pw - 120, 34, 3, INK, 1, 1);
  }
bar:
  if (film_on) show_jump();
  if (!ends) return;
  char t[24];
  u32 at = bar_at >= 0 ? (u32)(bar_at * (float)pl.length) : film_tap.by ? jump_to() : pl.at;
  float k = (float)at / (float)pl.length, y = py + ph - (film_on && tile ? 28 : 44), high = film_on && tile ? 25 : 30;
  bar_x = px + 110; bar_w = pw - 220;
  hot(H_BAR, 0, 0, bar_x - 20, y - high, bar_w + 40, 2 * high);
  if (k > 1) k = 1;
  d_box(bar_x, y - 3, bar_w, 6, 3, INK, 0.25f * a); d_box(bar_x, y - 3, bar_w * k, 6, 3, BLUE, a);
  float kr = bar_at >= 0 ? 14 : 9;
  d_box(bar_x + bar_w * k - kr, y - kr, 2 * kr, 2 * kr, kr, INK, a);
  clock_text(t, sizeof t, at); d_text(SMALL, bar_x - 18 - d_width(SMALL, t), y + 7, t, 100, INK, a);
  clock_text(t, sizeof t, pl.length); d_text(SMALL, bar_x + bar_w + 18, y + 7, t, 100, DIM, a);
}
static void show_player(rect *film)
{
  player_look();
  draw_player(film);
  if (!tile && pl.show != SHOW_NOTHING) options_menu_draw(); else options_menu(0);
}
static float small_player(void)                        /* music goes on under the pages; gives where they end */
{
  float h = tile ? 66 : 84, y = py + ph - h, cy = y + h / 2;
  clip_to(px, py, pw, ph);
  hot(H_OPEN_PLAYER, 0, 0, px, y, pw, h);
  d_box(px, y, pw, h, 0, CARD, 1);
  if (pl.length) d_box(px, y, pw * ((float)pl.at / (float)pl.length), 3, 0, BLUE, 1);
  u32 since;
  float aspect;
  int art = art_get(&pl.now, SHAPE_SQUARE, now, &since, &aspect);
  if (art >= 0) d_art(art, aspect, px + 12, y + 10, h - 20, h - 20, 6, 1);
  d_text(NORMAL, px + h + 8, cy - (tile ? -2 : 2), pl.now.name, pw - h - 130, INK, 1);
  d_text(SMALL, px + h + 8, cy + (tile ? 24 : 26), pl.now.sub, pw - h - 130, DIM, 1);
  float cx = px + pw - 56;
  hot(H_TOGGLE, 0, 0, cx - 50, y, 106, h);
  if (pl.show == SHOW_BUSY) dots(cx, cy, 1);
  else if (pl.show == SHOW_PAUSE) { d_box(cx - 13, cy - 16, 8, 32, 2, INK, 1); d_box(cx + 5, cy - 16, 8, 32, 2, INK, 1); }
  else d_triangle(cx, cy, 17, INK, 1);
  return y;
}

/* ---- a frame ---- */
static int drawn_login = -1;
int ui_frame(u32 ticks, rect *film)
{
  memset(film, 0, sizeof *film);
  os_lock(LOCK_UI);
  gone = ticks - now;
  if (gone > 100) gone = 16;                           /* nothing was drawn for a while: begin gently */
  now = ticks;
  moving = 0; art_news = 0;                            /* before anything is read: a change from now on sets it again */
  spot_count = band_count = 0;
  for (int i = 0; i < 8; i++) if (trash[i] && !trash[i]->busy) { page_free(trash[i]); trash[i] = 0; }
  if (pw <= 0 || ph <= 0) { os_unlock(LOCK_UI); return 0; }
  ui_look = THEMES[g_set.theme];
  if (!player_open || pl.sound_only) { clip_to(px, py, pw, ph); d_box(px, py, pw, ph, 0, BACK, 1); }      /* the pages' own ground, in the theme's colour */
  press = pressed.id ? to(press, 1, 40) : 0;
  int state = drawn_login = login_state, in = state == LOGIN_IN;
  update_drawn = update_ready;
  if (player_open) show_player(film);
  else if (login_switching) { clip_to(px, py, pw, ph); dots(px + pw / 2, py + ph / 2, 1); }      /* before the setup: Connect would sign out the one who is coming back */
  else if (!in) { if (depth && state != LOGIN_WORKING) { close_pages(); settings_open = 0; } users_open = 0; set_up(); }
  else {
    if (!depth) { typing_login = other_server = 0; open_page(FILL_HOME, 0); }
    if (search_next && !search_next->busy && !finger.on) {      /* what was found takes the place of what was there, if it is still what was typed */
      page *top = depth ? stack[depth - 1] : 0;
      if (top && top->fill == FILL_SEARCH && str_eq(search_next->about.name, words)) { throw_away(top); stack[depth - 1] = search_next; }
      else throw_away(search_next);
      search_next = 0;
    }
    if (home_next && !home_next->busy && !finger.on) {      /* a newer home page takes the place of the old one, where that was */
      if (home_next->loaded && depth) { home_next->y = stack[0]->y; throw_away(stack[0]); stack[0] = home_next; } else throw_away(home_next);
      home_next = 0;
    }
    float bottom = pl.show != SHOW_NOTHING && pl.sound_only ? small_player() : py + ph;
    page *p = depth ? stack[depth - 1] : 0;
    if (p && p->busy) moving = 1;                        /* what comes has to be drawn, also when nothing else moves by then */
    on_search = p && p->fill == FILL_SEARCH;
    if (settings_open) options_settings(py + (tile ? 60 : 76), bottom);
    else if (users_open) show_users(py + (tile ? 60 : 76), bottom);
    else if (on_search) show_search(p, py + (tile ? 60 : 76), bottom);
    else if (p && p->fill == FILL_LIBRARY) show_library(p, py + (tile ? 60 : 76), bottom);
    else if (p) show_page(p, py + (tile ? 60 : 76), bottom);
    header(settings_open ? "Settings" : users_open ? "Users" : on_search ? "Search" : p && depth > 1 && (p->fill == FILL_GRID || p->fill == FILL_LIBRARY) ? p->about.name : depth > 1 ? "" : "Senstream", settings_open || users_open || depth > 1);
  }
  if (tile && options_list_open()) options_list_close();
  options_list_draw();
  os_unlock(LOCK_UI);
  return 1;
}
int ui_moving(void)
{
  int fresh = 0;
  if (moving || art_news || login_state != drawn_login || update_ready != update_drawn) return 1;
  os_lock(LOCK_UI);
  if (((home_next && !home_next->busy) || (search_next && !search_next->busy)) && !finger.on) fresh = 1;
  os_unlock(LOCK_UI);
  return fresh;
}

void ui_show_player(void)
{
  os_lock(LOCK_UI);
  options_list_close(); options_menu(0);
  settings_open = users_open = 0;
  memset(&finger, 0, sizeof finger); no_jump(); pressed.id = H_NONE;
  player_open = 1; touched = now; moving = 1;
  os_unlock(LOCK_UI);
}
void ui_search(const char *text)
{
  os_lock(LOCK_UI);
  if (login_state == LOGIN_IN && !(player_open && !pl.sound_only && pl.show != SHOW_NOTHING)) {
    item a;
    memset(&a, 0, sizeof a);
    str_copy(a.name, sizeof a.name, text);
    options_list_close(); options_menu(0);
    player_open = settings_open = users_open = 0;
    memset(&finger, 0, sizeof finger); no_jump(); pressed.id = H_NONE;
    if (!depth) open_page(FILL_HOME, 0);
    if (depth && (stack[depth - 1]->fill == FILL_SEARCH || depth == DEEP)) throw_away(stack[--depth]);
    throw_away(search_next); search_next = 0;
    str_copy(words, sizeof words, a.name);
    field = 4; typed_at = 0;
    open_page(FILL_SEARCH, &a);
    moving = 1;
  }
  os_unlock(LOCK_UI);
}

void ui_place(int x, int y, int w, int h, int small) { os_lock(LOCK_UI); px = (float)x; py = (float)y; pw = (float)w; ph = (float)h; tile = small; touched = now; moving = 1; os_unlock(LOCK_UI); }

void ui_playing(const ui_player *p)
{
  os_lock(LOCK_UI);
  int was = pl.show;
  if (p->show != pl.show || p->text != pl.text || p->at / 500 != pl.at / 500 || !str_eq(p->now.id, pl.now.id) || p->film_w != pl.film_w || p->film_h != pl.film_h) moving = 1;
  if (p->show != pl.show && p->show == SHOW_PAUSE) touched = now;
  pl = *p;
  update_wait = pl.active;
  static char skips_of[36];                            /* the film whose parts to skip were asked for */
  if (pl.show == SHOW_NOTHING) skips_of[0] = 0;
  else if (!pl.sound_only && pl.length && pl.now.id[0] && !str_eq(skips_of, pl.now.id) && login_state == LOGIN_IN) { str_copy(skips_of, sizeof skips_of, pl.now.id); jelly_segments(skips_of); }
  /* search as one types: a moment after the last key, one question at a time */
  page *searching = depth && !player_open ? stack[depth - 1] : 0;
  if (searching && searching->fill != FILL_SEARCH) typed_at = 0;      /* left before the moment was over */
  if (typed_at && searching && searching->fill == FILL_SEARCH && !search_next && now - typed_at >= 600) {
    typed_at = 0;
    if (!str_eq(words, searching->about.name)) { item a; memset(&a, 0, sizeof a); str_copy(a.name, sizeof a.name, words); search_next = new_page(FILL_SEARCH, &a, 0); moving = 1; }
  }
  if (pl.show != SHOW_NOTHING && !pl.sound_only && !options_menu_open()) { sub_look look = options_subs(); if (subs_change(seen_at(), &look)) moving = 1; }
  if (was != SHOW_NOTHING && pl.show == SHOW_NOTHING) {      /* over: what was seen is under Continue watching now, or no longer */
    if (!(p->text && p->text[0])) player_open = 0;
    if (depth && !home_next && login_state == LOGIN_IN) home_next = new_page(FILL_HOME, 0, 0);
    page *top = depth ? stack[depth - 1] : 0;
    if (top && top->fill == FILL_MOVIE && top->loaded && !top->busy && login_state == LOGIN_IN) jelly_fill(top);      /* how far it has been seen now */
    if (top && top->fill == FILL_SERIES && login_state == LOGIN_IN) replace_top(&top->v);                             /* and which is next */
  }
  os_unlock(LOCK_UI);
}
void ui_start(void) { options_start(); recent_load(); str_copy(address, sizeof address, g_set.address[0] ? g_set.address : "https://"); str_copy(user, sizeof user, g_set.name); }
