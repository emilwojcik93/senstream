/* jelly.c - see jelly.h. Tried against Jellyfin 12.4; what it asks for has been there since 10.9. */
#include "jelly.h"

/* ---- settings ---- */
settings g_set = { .check = 1, .quality = QUALITY_AUTO, .rate = 8000, .sound_rate = 2, .autoplay = 1, .hardware = 1, .sub_size = 1, .sub_edge = 1, .background = 1, .film_light = 60, .update_check = 1, .small_film = 1, .hush = 1, .display = 1, .backing = BACKING_VIDEO };
const quality QUALITIES[QUALITY_COUNT] = { { 700, 480 }, { 1500, 736 }, { 3000, 736 }, { 4000, 1280 }, { 6000, 1280 }, { 8000, 1280 }, { 10000, 1280 }, { 12000, 1280 }, { 15000, 1280 }, { 0, 0 } };
const int SOUND_RATES[SOUND_RATE_COUNT] = { 128, 192, 256, 320 };
quality quality_now(int lower)
{
  if (g_set.quality == QUALITY_AUTO) return QUALITIES[!lower];
  int hard = jelly_plane && !jelly_refused && g_set.hardware;
  quality q = QUALITIES[!hard && g_set.quality > 2 && g_set.quality < QUALITY_COUNT - 1 ? 2 : g_set.quality];      /* the processor cannot do the higher ones: as the list shows it */
  if (!q.kbit) { q.kbit = !hard && g_set.rate > 4000 ? 4000 : g_set.rate; q.width = q.kbit < 1000 ? 480 : q.kbit < 3500 || !hard ? 736 : 1280; }
  return q;
}
tracks g_tracks;
int jelly_plane;
volatile int jelly_refused;
const language LANGS[LANG_COUNT] = { { "", "", "" }, { "Swedish", "swe", "sv" }, { "English", "eng", "en" }, { "Norwegian", "nor", "nob" }, { "Danish", "dan", "da" },
  { "Finnish", "fin", "fi" }, { "German", "ger", "deu" }, { "French", "fre", "fra" }, { "Spanish", "spa", "es" }, { "Italian", "ita", "it" },
  /* new ones only at the end: the settings keep the place in this list */
  { "Polish", "pol", "pl" }, { "Czech", "cze", "ces" }, { "Slovak", "slo", "slk" }, { "Ukrainian", "ukr", "uk" }, { "Russian", "rus", "ru" }, { "Hungarian", "hun", "hu" }, { "Romanian", "rum", "ron" },
  { "Dutch", "dut", "nld" }, { "Portuguese", "por", "pt" }, { "Greek", "gre", "ell" }, { "Turkish", "tur", "tr" }, { "Japanese", "jpn", "ja" }, { "Korean", "kor", "ko" }, { "Chinese", "chi", "zho" } };
static const struct { const char *name; char *to; int cap; } texts[] = { { "address", g_set.address, sizeof g_set.address }, { "token", g_set.token, sizeof g_set.token },
  { "user", g_set.user, sizeof g_set.user }, { "name", g_set.name, sizeof g_set.name }, { "device", g_set.device, sizeof g_set.device },
  { "skip_update", g_set.skip_update, sizeof g_set.skip_update } };
static const struct { const char *name; int *to, from, most; } numbers[] = { { "check_certificate", &g_set.check, 0, 1 },
  { "quality", &g_set.quality, 0, QUALITY_AUTO }, { "rate", &g_set.rate, RATE_LEAST, RATE_MOST }, { "sound_rate", &g_set.sound_rate, 0, SOUND_RATE_COUNT - 1 }, { "sound_language", &g_set.sound_lang, 0, LANG_COUNT - 1 }, { "subtitles", &g_set.sub_lang, 0, LANG_COUNT - 1 },
  { "autoplay", &g_set.autoplay, 0, 1 }, { "sound_delay", &g_set.delay, -300, 500 }, { "hardware_decoder", &g_set.hardware, 0, 1 },
  { "same_loudness", &g_set.level, 0, 1 }, { "night", &g_set.night, 0, 1 }, { "voices", &g_set.speech, 0, 2 }, { "less_hiss", &g_set.hiss, 0, 1 }, { "less_whistle", &g_set.whistle, 0, 1 },
  { "subtitle_size", &g_set.sub_size, 0, 3 }, { "subtitle_colour", &g_set.sub_colour, 0, 9 }, { "subtitle_edge", &g_set.sub_edge, 0, 2 }, { "subtitle_back", &g_set.sub_back, 0, 2 }, { "subtitle_place", &g_set.sub_place, 0, 2 },
  { "subtitle_delay", &g_set.sub_delay, -10000, 10000 }, { "subtitle_burn", &g_set.sub_burn, 0, 1 }, { "theme", &g_set.theme, 0, 7 },
  { "library_sort", &g_set.lib_sort, 0, SORT_COUNT - 1 }, { "library_order", &g_set.lib_desc, 0, 1 }, { "remote", &g_set.remote, 0, 1 }, { "small_picture", &g_set.small_film, 0, 1 }, { "film_background", &g_set.film_back, 0, BACK_COUNT - 1 }, { "film_background_light", &g_set.film_light, 0, 100 }, { "play_in_background", &g_set.background, 0, 1 },
  { "update_check", &g_set.update_check, 0, 1 }, { "while_driving", &g_set.drive_video, 0, 1 }, { "navigation_prompts", &g_set.hush, 0, 1 },
  { "display", &g_set.display, 0, 1 }, { "detailed_log", &g_set.detail, 0, 1 }, { "pause_when_backing", &g_set.backing, BACKING_NONE, BACKING_ALL } };
#define COUNT(a) (int)(sizeof(a) / sizeof *(a))
login g_others[OTHERS];
int g_other_count;

void settings_tell(void)
{
  server s;
  int ok = g_set.address[0] && server_parse(&s, g_set.address);
  os_log("[settings] server: %s, port %d, logged in %d, certificate check %d", !ok ? "none" : s.tls ? "https" : "http", ok ? s.port : 0, g_set.token[0] != 0, g_set.check);
  os_log("[settings] detailed log %d", g_set.detail);
  quality q = quality_now(0);
  os_log("[settings] sound: %d kbit/s, same loudness %d, night %d, voices %d, less hiss %d, less whistle %d; subtitles: size %d, colour %d, edge %d, back %d, place %d, %d ms later, drawn by the server %d; theme %d, around the film %d", SOUND_RATES[g_set.sound_rate],
         g_set.level, g_set.night, g_set.speech, g_set.hiss, g_set.whistle, g_set.sub_size, g_set.sub_colour, g_set.sub_edge, g_set.sub_back, g_set.sub_place, g_set.sub_delay, g_set.sub_burn, g_set.theme, g_set.film_back);
  os_log("[settings] quality %d (10: automatic): %d kbit/s, at most %d wide, sound language %s, subtitles %s, next episode by itself %d, picture held back %d ms, hardware decoder %s", g_set.quality, q.kbit, q.width,
         g_set.sound_lang ? LANGS[g_set.sound_lang].code : "as it is", g_set.sub_lang ? LANGS[g_set.sub_lang].code : "none", g_set.autoplay, g_set.delay, !jelly_plane ? "not in this unit" : g_set.hardware ? "on" : "off");
}
void settings_save(void)
{
  static char t[2400];
  int n = 0;
  for (int i = 0; i < COUNT(texts); i++) n += fmt(t + n, (int)sizeof t - n, "%s=%s\r\n", texts[i].name, texts[i].to);
  for (int i = 0; i < COUNT(numbers); i++) n += fmt(t + n, (int)sizeof t - n, "%s=%d\r\n", numbers[i].name, *numbers[i].to);
  for (int i = 0; i < g_other_count; i++) { login *o = &g_others[i]; n += fmt(t + n, (int)sizeof t - n, "other=%s\t%s\t%s\t%s\t%s\t%d\r\n", o->address, o->token, o->user, o->name, o->device, o->check); }
  if (!os_save("settings.txt", t, (u32)n)) os_log("[settings] cannot be saved");
}
void unlike(u8 *p, u32 n)
{
  static u32 more;
  u32 days, secs;
  if (os_random(p, n)) return;
  os_date(&days, &secs);
  more += secs * 2654435761u ^ days;
  for (u32 i = 0; i < n; i++) { more = more * 1103515245u + os_ticks() + 12345; p[i] = (u8)(more >> 16); }
}
const char *ident(void)
{
  static const char HEXES[] = "0123456789ABCDEF";
  static char id[5];
  if (id[0]) return id;
  u32 n = 0;
  u8 *t = os_load("id.txt", &n), r[4];
  int ok = t && n == 4;
  for (int i = 0; i < 4 && ok; i++) ok = (t[i] >= '0' && t[i] <= '9') || (t[i] >= 'A' && t[i] <= 'F');
  if (!ok) unlike(r, sizeof r);
  for (int i = 0; i < 4; i++) id[i] = ok ? (char)t[i] : HEXES[r[i] & 15];
  if (t) os_free(t);
  if (!ok) os_save("id.txt", id, 4);
  return id;
}
/* Each login has a DeviceId of its own: a new login with the same one ends the old. It names the install; a login that is there keeps the one it has */
static void new_device(char *d)
{
  u8 r[12];
  unlike(r, sizeof r);
  int n = fmt(d, 40, "senstream-%s-", ident());
  for (int i = 0; i < 12; i++) fmt(d + n + 2 * i, 3, "%02x", (u32)r[i]);
}
static void read_other(login *o, char *v)              /* address, token, user, name, device and check, a tab between them */
{
  char *part[6] = { 0 };
  int n = 0;
  for (part[n++] = v; *v && n < 6; v++) if (*v == '\t') { *v = 0; part[n++] = v + 1; }
  memset(o, 0, sizeof *o);
  if (n < 6) return;
  str_copy(o->address, sizeof o->address, part[0]); str_copy(o->token, sizeof o->token, part[1]); str_copy(o->user, sizeof o->user, part[2]);
  str_copy(o->name, sizeof o->name, part[3]); str_copy(o->device, sizeof o->device, part[4]); o->check = str_int(part[5], 1) != 0;
}
void settings_load(void)
{
  u32 n = 0;
  char *t = (char *)os_load("settings.txt", &n), *p = t;
  int ours = 0;                                        /* the original writes no sound_rate */
  while (p && *p) {
    char *v = p, *e;
    while (*v && *v != '=' && *v != '\n') v++;
    for (e = v; *e && *e != '\r' && *e != '\n'; ) e++;
    char end = *e;
    *e = 0;
    if (*v == '=') {
      *v++ = 0;
      for (int i = 0; i < COUNT(texts); i++) if (str_eq(p, texts[i].name)) str_copy(texts[i].to, texts[i].cap, v);
      for (int i = 0; i < COUNT(numbers); i++) if (str_eq(p, numbers[i].name)) { int k = str_int(v, *numbers[i].to); if (k >= numbers[i].from && k <= numbers[i].most) *numbers[i].to = k; }
      ours |= str_eq(p, "sound_rate");
      if (str_eq(p, "while_driving")) g_set.drive_video = str_eq(v, "1");      /* only the written 1 allows: anything else is blocked */
      if (str_eq(p, "other") && g_other_count < OTHERS) read_other(&g_others[g_other_count++], v);
    }
    if (!end) break;
    for (p = e + 1; *p == '\n' || *p == '\r'; ) p++;
  }
  os_free(t);
  if (!ours && g_set.quality == 3) g_set.quality = QUALITY_AUTO;      /* the original's Automatic; 3 is 4 Mbit/s here */
  if (!g_set.device[0]) new_device(g_set.device);
}

/* ---- asking ---- */
volatile int login_state;
char login_code[12], login_text[200], login_server[64];
static void login_fail(const char *why) { os_log("[login] failed: %s", why); str_copy(login_text, sizeof login_text, why); login_state = LOGIN_FAILED; }

int jelly_server(server *s) { int ok = server_parse(s, g_set.address); s->check = g_set.check; return ok; }
static const char *jelly_auth(char *out, int cap)
{
  int n = fmt(out, cap, "Authorization: MediaBrowser Client=\"Senstream\", Device=\"Senstream car %s\", DeviceId=\"%s\", Version=\"" APP_VERSION "\"", ident(), g_set.device);
  if (g_set.token[0]) n += fmt(out + n, cap - n, ", Token=\"%s\"", g_set.token);
  fmt(out + n, cap - n, "\r\n");
  return out;
}
int jelly_login(server *s, char *auth, int cap)
{
  os_lock(LOCK_LOGIN);
  int ok = jelly_server(s);
  jelly_auth(auth, cap);
  os_unlock(LOCK_LOGIN);
  return ok;
}
static u8 *ask(http *h, const char *method, const char *path, const char *body, int *status)
{
  char auth[400];
  server s;
  u32 n;
  if (status) *status = -1;
  int known = g_set.token[0];
  if (!jelly_login(&s, auth, sizeof auth)) return 0;
  int code = -1;
  u8 *r = http_all(h, &s, method, path, auth, body, 4u << 20, &n, &code);
  if (status) *status = code;
  if (code == 401 && known && login_state == LOGIN_IN) login_fail("Your session has expired. Please sign in again.");
  return r;
}

/* ---- reading an item ---- */
static int json_tenths(jv v)                           /* -7.26 is -72; 0 also when there is none */
{
  const char *p = v.p;
  int n = 0, minus = 0, point = 0;
  if (!p) return 0;
  if (p < v.end && *p == '-') { minus = 1; p++; }
  for (; p < v.end && n < 100000 && point < 2; p++) {
    if (*p == '.' && !point) point = 1;
    else if (*p >= '0' && *p <= '9') { n = n * 10 + *p - '0'; if (point) point = 2; }
    else break;
  }
  if (point < 2) n *= 10;
  return minus ? -n : n;
}
static void read_item(item *i, jv o)
{
  char t[40];
  static const struct { const char *name; int type; } types[] = { { "Movie", T_MOVIE }, { "Series", T_SERIES }, { "Season", T_SEASON }, { "Episode", T_EPISODE },
    { "MusicAlbum", T_ALBUM }, { "MusicArtist", T_ARTIST }, { "Audio", T_SONG }, { "Folder", T_FOLDER }, { "CollectionFolder", T_FOLDER }, { "BoxSet", T_BOXSET }, { "Playlist", T_PLAYLIST }, { "Person", T_PERSON }, { "Genre", T_GENRE }, { "MusicGenre", T_GENRE } };
  memset(i, 0, sizeof *i);
  json_str(json_key(o, "Id"), i->id, sizeof i->id);
  json_str(json_key(o, "Name"), i->name, sizeof i->name);
  json_str(json_key(o, "SeriesId"), i->series, sizeof i->series);
  json_str(json_key(o, "Type"), t, sizeof t);
  i->type = json_true(json_key(o, "IsFolder")) ? T_FOLDER : T_OTHER;
  for (int k = 0; k < COUNT(types); k++) if (str_eq(t, types[k].name)) i->type = types[k].type;
  json_str(json_key(o, "MediaType"), t, sizeof t);
  i->playable = str_eq(t, "Video") ? 1 : str_eq(t, "Audio") ? 2 : 0;
  i->number = json_int(json_key(o, "IndexNumber"), 0);
  i->season = json_int(json_key(o, "ParentIndexNumber"), 0);
  i->length = json_ticks(json_key(o, "RunTimeTicks"));
  jv u = json_key(o, "UserData");
  i->at = json_ticks(json_key(u, "PlaybackPositionTicks"));
  i->played = json_true(json_key(u, "Played"));
  i->fav = json_true(json_key(u, "IsFavorite"));
  i->unplayed = json_int(json_key(u, "UnplayedItemCount"), 0);
  json_str(json_key(json_key(o, "ImageTags"), "Primary"), i->tag, sizeof i->tag);
  if (i->tag[0]) str_copy(i->art, sizeof i->art, i->id);
  else {                                               /* a song has the picture of its album, an episode that of its series */
    json_str(json_key(o, "AlbumPrimaryImageTag"), i->tag, sizeof i->tag);
    if (i->tag[0]) json_str(json_key(o, "AlbumId"), i->art, sizeof i->art);
    else { json_str(json_key(o, "SeriesPrimaryImageTag"), i->tag, sizeof i->tag); if (i->tag[0]) str_copy(i->art, sizeof i->art, i->series); }
  }
  if (i->type == T_SONG) { i->gain = json_tenths(json_key(o, "NormalizationGain")); if (i->gain < -200 || i->gain > 120) i->gain = 0; }
  jv back = { 0, 0 };
  if (i->type == T_MOVIE && json_next(json_key(o, "BackdropImageTags"), &back)) json_str(back, i->wide, sizeof i->wide);
  int year = json_int(json_key(o, "ProductionYear"), 0);
  if (i->type == T_EPISODE) {
    char series[60];
    json_str(json_key(o, "SeriesName"), series, sizeof series);
    json_str(json_key(o, "SeriesName"), i->of, sizeof i->of);
    fmt(i->sub, sizeof i->sub, "S%d E%d  %s", i->season, i->number, series);
  } else if (i->type == T_SONG || i->type == T_ALBUM) {
    jv a = { 0, 0 };
    if (i->type == T_ALBUM) json_str(json_key(o, "AlbumArtist"), i->sub, sizeof i->sub);
    if (!i->sub[0] && json_next(json_key(o, "Artists"), &a)) json_str(a, i->sub, sizeof i->sub);
    if (!i->sub[0]) json_str(json_key(o, "AlbumArtist"), i->sub, sizeof i->sub);
    json_str(json_key(o, "Album"), i->of, sizeof i->of);
  } else if (year) fmt(i->sub, sizeof i->sub, "%d", year);
}

#define ART "&enableImageTypes=Primary,Backdrop&imageTypeLimit=1"
/* the items of an answer go to the end of a row. How many, -1: it did not work */
static int into_row(http *h, row *r, const char *path, const char *key)
{
  int added = 0;
  u8 *t = ask(h, "GET", path, 0, 0);
  if (!t) return -1;
  jv all = json((char *)t, (u32)strlen((char *)t)), list = *key ? json_key(all, key) : all, it = { 0, 0 };
  int count = 0;
  while (json_next(list, &it)) count++;
  if (r->count + count > r->cap) {
    int cap = r->total > r->count + count ? r->total : r->count + count;
    if (cap > 2000) cap = r->count + count > 2000 ? r->count + count : 2000;
    item *n = os_alloc((size_t)cap * sizeof *n), *old = r->items;
    if (!n) { os_free(t); return -1; }
    if (r->count) memcpy(n, old, (size_t)r->count * sizeof *n);
    os_lock(LOCK_UI); r->items = n; r->cap = cap; os_unlock(LOCK_UI);
    os_free(old);
  }
  it.p = 0;
  while (json_next(list, &it)) read_item(&r->items[r->count + added++], it);
  int total = json_int(json_key(all, "TotalRecordCount"), r->count + added);
  os_lock(LOCK_UI); r->count += added; r->total = total > r->count && added ? total : r->count; os_unlock(LOCK_UI);
  os_free(t);
  return added;
}
static row *new_row(page *p, const char *title, int shape)
{
  row *r = &p->r[p->rows < ROWS ? p->rows : ROWS - 1];
  memset(r, 0, sizeof *r);
  str_copy(r->title, sizeof r->title, title);
  r->shape = shape;
  return r;
}
static void keep_row(page *p, row *r)                 /* what is in p->rows is the window's to draw: a row is whole before it counts */
{
  if (r->count && p->rows < ROWS) { os_lock(LOCK_UI); p->rows++; os_unlock(LOCK_UI); }
  else { os_free(r->items); r->items = 0; r->count = 0; }
}
static void publish(page *p) { os_lock(LOCK_UI); p->loaded = 1; os_unlock(LOCK_UI); }      /* what there is may be seen; more comes */

/* names and ids of an answer's list, as choices; most: how many at most. A page gets its list once */
static void take_list(page *p, jv list, const char *name, const char *number, int most)
{
  jv it = { 0, 0 };
  int n = 0, k = 0;
  while (n < most && json_next(list, &it)) n++;
  if (!n || p->list) return;
  choice *c = os_alloc((size_t)n * sizeof *c);
  if (!c) return;
  for (it.p = 0; k < n && json_next(list, &it); k++) {
    json_str(json_key(it, "Id"), c[k].id, sizeof c[k].id);
    json_str(json_key(it, name), c[k].name, sizeof c[k].name);
    if (number) c[k].ms = str_eq(number, "StartPositionTicks") ? json_ticks(json_key(it, number)) : (u32)json_int(json_key(it, number), 0);
  }
  os_lock(LOCK_UI); p->list = c; p->list_count = n; os_unlock(LOCK_UI);
}
#define GENRES 80
static int fetch_list(http *h, page *p, const char *path)      /* 0: the server does not answer */
{
  u8 *t = ask(h, "GET", path, 0, 0);
  if (!t) return 0;
  take_list(p, json_key(json((char *)t, (u32)strlen((char *)t)), "Items"), "Name", 0, GENRES);
  os_free(t);
  return 1;
}

static const struct { const char *name; int kind; } VIEWS[] = { { "movies", LIB_MOVIES }, { "tvshows", LIB_TV }, { "music", LIB_MUSIC }, { "homevideos", LIB_HOMEVIDEOS }, { "musicvideos", LIB_MUSICVIDEOS },
  { "boxsets", LIB_BOXSETS }, { "playlists", LIB_PLAYLISTS }, { "", LIB_MIXED } };
static int view_kind(jv o)                             /* -1: nothing that can be shown, as live TV and books */
{
  char t[24];
  json_str(json_key(o, "CollectionType"), t, sizeof t);
  for (int k = 0; k < COUNT(VIEWS); k++) if (str_eq(t, VIEWS[k].name)) return VIEWS[k].kind;
  return -1;
}
/* the libraries themselves, as cards. From the answer that the rows of what is new need anyway */
static void media_row(page *p, jv views)
{
  jv it = { 0, 0 };
  int n = 0, k = 0;
  while (json_next(views, &it)) n += view_kind(it) >= 0;
  row *r = new_row(p, "My Media", SHAPE_WIDE);
  if (!n || !(r->items = os_alloc((size_t)n * sizeof *r->items))) return;
  for (it.p = 0; k < n && json_next(views, &it); ) {
    int kind = view_kind(it);
    if (kind < 0) continue;
    item *i = &r->items[k++];
    read_item(i, it);
    i->type = T_LIBRARY; i->number = kind; i->playable = 0; i->sub[0] = 0; i->at = 0; i->played = 0;
  }
  r->count = r->total = r->cap = k;
  keep_row(p, r);
}
static int fill_home(http *h, page *p)
{
  char path[300];
  u8 *t = ask(h, "GET", "/UserViews", 0, 0);
  if (!t) return 0;
  jv it = { 0, 0 }, views = json_key(json((char *)t, (u32)strlen((char *)t)), "Items");
  media_row(p, views);
  row *r = new_row(p, "Continue Watching", SHAPE_WIDE);
  if (into_row(h, r, "/UserItems/Resume?limit=12&mediaTypes=Video&enableTotalRecordCount=false" ART, "Items") < 0) { os_free(t); return 0; }
  keep_row(p, r);
  r = new_row(p, "Next Up", SHAPE_WIDE);
  into_row(h, r, "/Shows/NextUp?limit=12&enableResumable=false&enableTotalRecordCount=false" ART, "Items");
  keep_row(p, r);
  /* films, series, music, then whatever else there is */
  for (int turn = 0; turn < 4; turn++) for (it.p = 0; !p->dropped && json_next(views, &it); ) {
    char id[36], name[64];
    int kind = view_kind(it), group = kind == LIB_MOVIES ? 0 : kind == LIB_TV ? 1 : kind == LIB_MUSIC ? 2 : 3;
    if (kind < 0 || group != turn || p->rows >= ROWS) continue;      /* full: new_row would take the last row's place */
    json_str(json_key(it, "Id"), id, sizeof id); json_str(json_key(it, "Name"), name, sizeof name);
    r = new_row(p, name, kind == LIB_MUSIC || kind == LIB_PLAYLISTS ? SHAPE_SQUARE : SHAPE_TALL);
    str_copy(r->parent, sizeof r->parent, id);
    fmt(path, sizeof path, "/Items/Latest?limit=16&parentId=%s" ART, id);
    into_row(h, r, path, "");
    if (!r->count) { fmt(path, sizeof path, "/Items?limit=16&parentId=%s&sortBy=SortName" ART, id); into_row(h, r, path, "Items"); r->total = r->count; }
    keep_row(p, r);
  }
  os_free(t);
  if (p->rows < ROWS && !p->dropped) {                 /* starred in Jellyfin: last, so the libraries stay on the first screen. Only where there is room: */
    r = new_row(p, "Favorites", SHAPE_TALL);           /* new_row on a full page would take the last row's place */
    into_row(h, r, "/Items?filters=IsFavorite&recursive=true&includeItemTypes=Movie,Series&sortBy=SortName&limit=16&enableTotalRecordCount=false" ART, "Items");
    keep_row(p, r);
  }
  if (p->rows < ROWS && !p->dropped) {
    r = new_row(p, "Favorite Music", SHAPE_SQUARE);
    into_row(h, r, "/Items?filters=IsFavorite&recursive=true&includeItemTypes=MusicAlbum,MusicArtist,Playlist&sortBy=SortName&limit=16&enableTotalRecordCount=false" ART, "Items");
    keep_row(p, r);
  }
  return 1;
}
#define PART 60
static int fill_grid(http *h, page *p)
{
  char path[360];
  if (!p->rows) {
    int square = p->about.type == T_ARTIST || p->about.number == SHAPE_SQUARE;
    new_row(p, "", square ? SHAPE_SQUARE : SHAPE_TALL);
    os_lock(LOCK_UI); p->rows = 1; os_unlock(LOCK_UI);
  }
  int at = p->r[0].count;
  if (p->about.type == T_ARTIST) fmt(path, sizeof path, "/Items?albumArtistIds=%s&recursive=true&includeItemTypes=MusicAlbum&sortBy=ProductionYear,SortName&startIndex=%d&limit=%d" ART, p->about.id, at, PART);
  else if (p->about.type == T_PERSON || p->about.type == T_GENRE) fmt(path, sizeof path, "/Items?%s=%s&recursive=true&includeItemTypes=Movie,Series&sortBy=SortName&startIndex=%d&limit=%d" ART, p->about.type == T_PERSON ? "personIds" : "genreIds", p->about.id, at, PART);
  else fmt(path, sizeof path, "/Items?parentId=%s&sortBy=IsFolder,SortName&startIndex=%d&limit=%d" ART, p->about.id, at, PART);
  return into_row(h, &p->r[0], path, "Items") >= 0;
}

/* a library: filtered and sorted as p->v says, a part at a time */
static void library_path(const page *p, char *path, int cap, int from)
{
  const libview *v = &p->v;
  const char *id = p->about.id, *type = 0;
  int n, folders = 0;
  if (v->kind == LIB_TV && v->mode == MODE_THIRD) { fmt(path, cap, "/Shows/NextUp?parentId=%s&enableResumable=false&limit=100" ART, id); return; }
  if (v->kind == LIB_MUSIC && v->mode == MUSIC_GENRES) { fmt(path, cap, "/Genres?parentId=%s&sortBy=SortName&startIndex=%d&limit=%d" ART, id, from, PART); return; }
  if (v->kind == LIB_MUSIC && v->mode == MUSIC_ARTISTS) n = fmt(path, cap, "/Artists/AlbumArtists?parentId=%s", id);
  else {
    if (v->kind == LIB_MOVIES) type = v->mode ? "BoxSet" : "Movie";
    else if (v->kind == LIB_TV) type = v->mode ? "Episode" : "Series";
    else if (v->kind == LIB_MUSIC) type = v->mode == MUSIC_PLAYLISTS ? "Playlist" : v->mode == MUSIC_SONGS ? "Audio" : "MusicAlbum";
    else if (v->kind == LIB_MUSICVIDEOS) type = "MusicVideo";
    else if (v->kind == LIB_BOXSETS) type = "BoxSet";
    else folders = 1;
    /* collections and playlists are not inside the library they are listed with */
    int anywhere = (v->kind == LIB_MOVIES && v->mode) || (v->kind == LIB_MUSIC && v->mode == MUSIC_PLAYLISTS);
    n = fmt(path, cap, anywhere ? "/Items?recursive=true" : "/Items?parentId=%s", id);
    if (type) n += fmt(path + n, cap - n, "%s&includeItemTypes=%s", anywhere ? "" : "&recursive=true", type);
  }
  static const char *const FILTERS[FILTER_COUNT] = { "", "IsUnplayed", "IsPlayed", "IsFavorite", "IsResumable" };
  static const char *const SORTS[SORT_COUNT] = { "SortName", "DateCreated", "PremiereDate", "CommunityRating", "Runtime", "Random" };
  if (v->filter) n += fmt(path + n, cap - n, "&filters=%s", FILTERS[v->filter]);
  if (v->genre[0]) n += fmt(path + n, cap - n, "&genreIds=%s", v->genre);
  if (v->letter == '#') n += fmt(path + n, cap - n, "&nameLessThan=A");
  else if (v->letter) n += fmt(path + n, cap - n, "&nameStartsWith=%c", v->letter);
  /* random: all in one go, as each question would mix them anew */
  fmt(path + n, cap - n, "&sortBy=%s%s%s&sortOrder=%s&startIndex=%d&limit=%d" ART, folders ? "IsFolder," : "", SORTS[v->sort], v->sort == SORT_NAME ? "" : ",SortName",
      v->desc ? "Descending" : "Ascending", from, v->sort == SORT_RANDOM ? 300 : PART);
}
static int fill_library(http *h, page *p)
{
  static char path[520];                               /* the worker's */
  const libview *v = &p->v;
  int songs = v->kind == LIB_MUSIC && v->mode == MUSIC_SONGS, first = !p->rows;
  if (first) {
    new_row(p, "", songs ? SHAPE_LIST : v->kind == LIB_MUSIC || v->kind == LIB_PLAYLISTS ? SHAPE_SQUARE : v->kind == LIB_TV && v->mode ? SHAPE_WIDE : SHAPE_TALL);
    os_lock(LOCK_UI); p->rows = 1; os_unlock(LOCK_UI);
  }
  library_path(p, path, sizeof path, p->r[0].count);
  if (into_row(h, &p->r[0], path, "Items") < 0) return 0;
  if (v->sort == SORT_RANDOM || (v->kind == LIB_TV && v->mode == MODE_THIRD)) { os_lock(LOCK_UI); p->r[0].total = p->r[0].count; os_unlock(LOCK_UI); }
  if (!first || p->list) return 1;
  publish(p);                                          /* the genres are only for their button */
  const char *type = v->kind == LIB_MOVIES ? "Movie" : v->kind == LIB_TV ? "Series" : v->kind == LIB_MUSIC ? "MusicAlbum" : 0;
  if (type) { fmt(path, sizeof path, "/Genres?parentId=%s&includeItemTypes=%s&sortBy=SortName&enableTotalRecordCount=false", p->about.id, type); fetch_list(h, p, path); }
  return 1;
}

static void read_facts(char *out, int cap, jv o)       /* "7.5/10   PG-13   Drama, Thriller" */
{
  int n = 0, rating = json_tenths(json_key(o, "CommunityRating")), k = 0;
  char t[48];
  jv it = { 0, 0 }, genres = json_key(o, "Genres");
  out[0] = 0;
  if (rating > 0) n += fmt(out, cap, "%d.%d/10   ", rating / 10, rating % 10);
  json_str(json_key(o, "OfficialRating"), t, sizeof t);
  if (t[0]) n += fmt(out + n, cap - n, "%s   ", t);
  while (k < 3 && json_next(genres, &it)) { json_str(it, t, sizeof t); if (t[0]) n += fmt(out + n, cap - n, k++ ? ", %s" : "%s", t); }
}

static int fill_series(http *h, page *p)
{
  static char path[300], text[900];                    /* the worker's */
  static item now;
  fmt(path, sizeof path, "/Items/%s", p->about.id);
  u8 *t = ask(h, "GET", path, 0, 0);
  if (!t) return 0;
  jv o = json((char *)t, (u32)strlen((char *)t));
  json_str(json_key(o, "Overview"), text, sizeof text);
  read_item(&now, o);
  os_lock(LOCK_UI);
  memcpy(p->text, text, sizeof text); read_facts(p->facts, sizeof p->facts, o); p->about = now;
  os_unlock(LOCK_UI);
  os_free(t);
  fmt(path, sizeof path, "/Shows/%s/Seasons?enableUserData=false", p->about.id);
  if (!(t = ask(h, "GET", path, 0, 0))) return 0;
  take_list(p, json_key(json((char *)t, (u32)strlen((char *)t)), "Items"), "Name", "IndexNumber", 60);
  os_free(t);
  fmt(path, sizeof path, "/Shows/NextUp?seriesId=%s&limit=1" ART, p->about.id);
  if ((t = ask(h, "GET", path, 0, 0))) {
    jv it = { 0, 0 }, list = json_key(json((char *)t, (u32)strlen((char *)t)), "Items");
    if (json_next(list, &it)) { read_item(&now, it); os_lock(LOCK_UI); p->up = now; os_unlock(LOCK_UI); }
    os_free(t);
  }
  if (!p->list_count) return 1;
  int at = p->v.season - 1;
  if (at < 0 || at >= p->list_count) {                 /* the season of what is next; else the first that is not the specials */
    at = -1;
    for (int k = 0; k < p->list_count; k++) if (p->up.id[0] && p->list[k].ms == (u32)p->up.season) at = k;
    for (int k = 0; at < 0 && k < p->list_count; k++) if (p->list[k].ms) at = k;
    if (at < 0) at = 0;
  }
  p->season = at;
  row *r = new_row(p, p->list[at].name, SHAPE_WIDE);
  fmt(path, sizeof path, "/Shows/%s/Episodes?seasonId=%s&isMissing=false" ART, p->about.id, p->list[at].id);
  if (into_row(h, r, path, "Items") < 0) return 0;
  r->total = r->count;
  keep_row(p, r);
  return 1;
}
static int fill_album(http *h, page *p)
{
  char path[300];
  row *r = new_row(p, "", SHAPE_LIST);
  if (p->about.type == T_PLAYLIST) fmt(path, sizeof path, "/Items?parentId=%s&limit=300" ART, p->about.id);      /* in its own order */
  else fmt(path, sizeof path, "/Items?parentId=%s&recursive=true&mediaTypes=Audio&sortBy=ParentIndexNumber,IndexNumber,SortName&limit=300" ART, p->about.id);
  if (into_row(h, r, path, "Items") < 0) return 0;
  r->total = r->count;
  keep_row(p, r);
  return 1;
}
static int find_stream(jv streams, const char *type, int lang);
static void read_track(track *t, jv o, int index, int sound)
{
  char codec[16], by[24];
  int n = json_int(json_key(o, "Channels"), 0), rate = json_int(json_key(o, "BitRate"), 0) / 1000;
  t->index = index;
  t->text = json_true(json_key(o, "IsTextSubtitleStream"));
  json_str(json_key(o, "DisplayTitle"), t->name, sizeof t->name);
  json_str(json_key(o, "Language"), t->lang, sizeof t->lang);
  json_str(json_key(o, "Codec"), codec, sizeof codec);
  json_str(json_key(o, "Profile"), by, sizeof by);
  for (char *c = codec; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
  if (sound) {
    int k = fmt(t->about, sizeof t->about, "%s", str_find(by, "Atmos") >= 0 ? "Dolby Atmos" : str_find(by, "DTS") >= 0 ? by : codec);
    if (n) k += fmt(t->about + k, (int)sizeof t->about - k, n > 5 ? ", %d.1" : n == 2 ? ", stereo" : ", %d channels", n > 5 ? n - 1 : n);
    if (rate) fmt(t->about + k, (int)sizeof t->about - k, ", %d kbps", rate);
  } else fmt(t->about, sizeof t->about, "%s%s%s", codec, json_true(json_key(o, "IsForced")) ? ", forced" : "", json_true(json_key(o, "IsExternal")) ? ", own file" : !t->text ? ", a picture" : "");
}
/* o: an item with its MediaStreams. What the settings ask for is picked, as playing without a pick would */
static void read_tracks(tracks *t, jv o)
{
  jv streams = json_key(o, "MediaStreams"), it = { 0, 0 }, source = { 0, 0 };
  int sound_lang = g_set.sound_lang ? find_stream(streams, "Audio", g_set.sound_lang) : -1, sub_lang = g_set.sub_lang ? find_stream(streams, "Subtitle", g_set.sub_lang) : -1;
  if (sound_lang < 0 && json_next(json_key(o, "MediaSources"), &source)) sound_lang = json_int(json_key(source, "DefaultAudioStreamIndex"), -1);      /* the one the server plays when none is asked for */
  memset(t, 0, sizeof *t);
  t->sub_at = -1;
  json_str(json_key(o, "Id"), t->id, sizeof t->id);
  while (json_next(streams, &it)) {
    char k[16];
    int index = json_int(json_key(it, "Index"), -1), sound;
    json_str(json_key(it, "Type"), k, sizeof k);
    if (str_eq(k, "Video") && !t->video[0]) json_str(json_key(it, "DisplayTitle"), t->video, sizeof t->video);
    if (index < 0 || !((sound = str_eq(k, "Audio")) || str_eq(k, "Subtitle"))) continue;
    int *count = sound ? &t->sound_count : &t->sub_count, want = sound ? sound_lang : sub_lang;
    int slot = *count < TRACKS ? (*count)++ : index == want ? TRACKS - 1 : -1;      /* full: the wanted one still gets the last place */
    if (slot < 0) continue;
    read_track(sound ? &t->sounds[slot] : &t->subs[slot], it, index, sound);
    if (index == want) *(sound ? &t->sound_at : &t->sub_at) = slot;
  }
}
#define PEOPLE 20
static void people_row(page *p, jv list)               /* who is in it: actors first, as the server has them */
{
  jv it = { 0, 0 };
  int n = 0, k = 0;
  while (n < PEOPLE && json_next(list, &it)) n++;
  row *r = new_row(p, "Cast and crew", SHAPE_TALL);
  if (!n || !(r->items = os_alloc((size_t)n * sizeof *r->items))) return;
  for (it.p = 0; k < n && json_next(list, &it); k++) {
    item *i = &r->items[k];
    json_str(json_key(it, "Id"), i->id, sizeof i->id);
    json_str(json_key(it, "Name"), i->name, sizeof i->name);
    json_str(json_key(it, "Role"), i->sub, sizeof i->sub);
    if (!i->sub[0]) json_str(json_key(it, "Type"), i->sub, sizeof i->sub);
    json_str(json_key(it, "PrimaryImageTag"), i->tag, sizeof i->tag);
    if (i->tag[0]) str_copy(i->art, sizeof i->art, i->id);
    i->type = T_PERSON;
  }
  r->count = r->total = r->cap = k;
  keep_row(p, r);
}
static int fill_movie(http *h, page *p)
{
  char path[200];
  fmt(path, sizeof path, "/Items/%s", p->about.id);
  u8 *t = ask(h, "GET", path, 0, 0);
  if (!t) return 0;
  jv o = json((char *)t, (u32)strlen((char *)t));
  static char text[900];                               /* the worker's */
  static tracks tr;
  static item now;
  json_str(json_key(o, "Overview"), text, sizeof text);
  read_item(&now, o);
  read_tracks(&tr, o);
  take_list(p, json_key(o, "Chapters"), "Name", "StartPositionTicks", 100);
  os_lock(LOCK_UI);
  memcpy(p->text, text, sizeof text); read_facts(p->facts, sizeof p->facts, o); p->about = now;
  if (p->loaded) {                                     /* filled again after playing: what was picked stays, each where it still is */
    int was_sound = p->t.sound_count ? p->t.sounds[p->t.sound_at].index : -1, was_sub = p->t.sub_at < 0 ? -1 : p->t.subs[p->t.sub_at].index;
    for (int k = 0; k < tr.sound_count; k++) if (tr.sounds[k].index == was_sound) tr.sound_at = k;
    if (p->t.sub_count && was_sub < 0) tr.sub_at = -1;      /* Off stays off */
    for (int k = 0; k < tr.sub_count; k++) if (tr.subs[k].index == was_sub) tr.sub_at = k;
  }
  p->t = tr;
  os_unlock(LOCK_UI);
  int fresh = !p->loaded && !p->rows;                  /* filled again: the rows under it stay as they are */
  if (fresh) people_row(p, json_key(o, "People"));
  os_free(t);
  if (!fresh) return 1;
  publish(p);
  row *r = new_row(p, "More like this", SHAPE_TALL);
  fmt(path, sizeof path, "/Items/%s/Similar?limit=12" ART, p->about.id);
  if (p->rows < ROWS) { into_row(h, r, path, "Items"); r->total = r->count; keep_row(p, r); }
  return 1;
}

static void url_text(char *out, int cap, const char *s)      /* s in a URL's query: all but letters and digits as %XX */
{
  int n = 0;
  for (; *s && n + 4 < cap; s++) {
    u8 c = (u8)*s;
    if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z')) out[n++] = (char)c;
    else n += fmt(out + n, cap - n, "%%%02x", c);
  }
  out[n] = 0;
}
static int fill_search(http *h, page *p)               /* one question, then a row for each kind, in the order Jellyfin's own search has */
{
  static const struct { int type, shape; const char *title; } KINDS[] = { { T_MOVIE, SHAPE_TALL, "Movies" }, { T_SERIES, SHAPE_TALL, "Shows" },
    { T_EPISODE, SHAPE_WIDE, "Episodes" }, { T_ALBUM, SHAPE_SQUARE, "Albums" }, { T_ARTIST, SHAPE_SQUARE, "Artists" }, { T_SONG, SHAPE_SQUARE, "Songs" },
    { T_BOXSET, SHAPE_TALL, "Collections" }, { T_PLAYLIST, SHAPE_SQUARE, "Playlists" } };
  static char path[520], words[310];                   /* 99 bytes typed are at most 297 written as %XX, and the rest of the path is under 210 */
  if (!p->about.name[0]) {                             /* nothing typed: the genres, to tap */
    return fetch_list(h, p, "/Genres?includeItemTypes=Movie,Series&sortBy=SortName&enableTotalRecordCount=false");
  }
  url_text(words, sizeof words, p->about.name);
  fmt(path, sizeof path, "/Items?searchTerm=%s&recursive=true&includeItemTypes=Movie,Series,Episode,MusicAlbum,MusicArtist,Audio,BoxSet,Playlist&limit=100" ART, words);
  u8 *t = ask(h, "GET", path, 0, 0);
  if (!t) return 0;
  jv list = json_key(json((char *)t, (u32)strlen((char *)t)), "Items"), it = { 0, 0 };
  static item one;                                     /* the worker's */
  for (int k = 0; k < COUNT(KINDS); k++) {
    int count = 0;
    for (it.p = 0; json_next(list, &it); ) { read_item(&one, it); count += one.type == KINDS[k].type; }
    if (!count) continue;
    row *r = new_row(p, KINDS[k].title, KINDS[k].shape);
    if (!(r->items = os_alloc((size_t)count * sizeof *r->items))) { os_free(t); return 0; }      /* the error and Retry, not "nothing found" */
    r->cap = count;
    for (it.p = 0; json_next(list, &it); ) { read_item(&one, it); if (one.type == KINDS[k].type) r->items[r->count++] = one; }
    r->total = r->count;
    keep_row(p, r);
  }
  os_free(t);
  row *r = new_row(p, "People", SHAPE_TALL);           /* they are not among the items */
  fmt(path, sizeof path, "/Persons?searchTerm=%s&limit=12" ART, words);
  if (p->rows < ROWS && !p->dropped) { into_row(h, r, path, "Items"); r->total = r->count; keep_row(p, r); }
  return 1;
}

void page_free(page *p) { for (int i = 0; i < ROWS; i++) os_free(p->r[i].items); os_free(p->list); os_free(p); }

/* ---- the login ---- */
volatile int login_switching;
static volatile int login_gen;                         /* goes up with each change of who uses it */
static void plain(char *s) { for (; *s; s++) if ((u8)*s < 0x20 || *s == 0x7F) *s = ' '; }      /* a name with a tab or a line in it would break settings.txt */
static void now_using(login *o)                        /* g_set and o change places; with LOCK_LOGIN */
{
  login was;
  str_copy(was.address, sizeof was.address, g_set.address); str_copy(was.token, sizeof was.token, g_set.token); str_copy(was.user, sizeof was.user, g_set.user);
  str_copy(was.name, sizeof was.name, g_set.name); str_copy(was.device, sizeof was.device, g_set.device); was.check = g_set.check;
  str_copy(g_set.address, sizeof g_set.address, o->address); str_copy(g_set.token, sizeof g_set.token, o->token); str_copy(g_set.user, sizeof g_set.user, o->user);
  str_copy(g_set.name, sizeof g_set.name, o->name); str_copy(g_set.device, sizeof g_set.device, o->device); g_set.check = o->check;
  *o = was;
  login_gen++;
}
static void drop_other(int i) { if (i < 0 || i >= g_other_count) return; memmove(&g_others[i], &g_others[i + 1], (size_t)(g_other_count - i - 1) * sizeof *g_others); g_other_count--; }
static void switch_work(int i)
{
  if (i >= 0 && i < g_other_count) {
    os_lock(LOCK_LOGIN); now_using(&g_others[i]); os_unlock(LOCK_LOGIN);
    if (!g_others[i].token[0]) drop_other(i);          /* nobody had signed in yet: an added one that was given up */
    settings_save(); settings_tell();
    os_log("[login] switched to another one, %d others", g_other_count);
    login_state = g_set.token[0] ? LOGIN_IN : LOGIN_NONE;
  }
  login_switching = 0;
}
static void add_work(void)
{
  if (g_set.token[0] && g_other_count < OTHERS) {
    memset(&g_others[g_other_count], 0, sizeof *g_others);
    os_lock(LOCK_LOGIN);
    now_using(&g_others[g_other_count++]);             /* with an empty one */
    str_copy(g_set.address, sizeof g_set.address, g_others[g_other_count - 1].address); g_set.check = g_others[g_other_count - 1].check;
    new_device(g_set.device);
    os_unlock(LOCK_LOGIN);
    settings_save();
    os_log("[login] another one can sign in now, %d others", g_other_count);
  }
  login_state = g_set.token[0] ? LOGIN_IN : LOGIN_NONE;
  login_switching = 0;
}
static volatile int turn;                              /* goes up with every new try and every cancel: an older one ends */

static int take_login(u8 *t)                           /* what the server says to a login that it accepts */
{
  jv o = json((char *)t, (u32)strlen((char *)t)), u = json_key(o, "User");
  os_lock(LOCK_LOGIN);
  json_str(json_key(o, "AccessToken"), g_set.token, sizeof g_set.token);
  json_str(json_key(u, "Id"), g_set.user, sizeof g_set.user);
  json_str(json_key(u, "Name"), g_set.name, sizeof g_set.name);
  plain(g_set.token); plain(g_set.user); plain(g_set.name);
  login_gen++;
  os_unlock(LOCK_LOGIN);
  if (!g_set.token[0]) return 0;
  for (int i = g_other_count - 1; i >= 0; i--) if (str_eq(g_others[i].user, g_set.user) && str_eq(g_others[i].address, g_set.address)) drop_other(i);
  settings_save();
  os_log("[login] done, and kept");
  settings_tell();
  login_state = LOGIN_IN;
  return 1;
}

static void connect_work(http *h, int mine)
{
  int status;
  char path[120], secret[80], body[120];
  server s;
  if (mine != turn) return;
  login_state = LOGIN_WORKING; login_code[0] = 0;
  if (!jelly_server(&s)) { login_fail("Please enter a valid address, for example https://jellyfin.example.com"); return; }
  g_set.token[0] = 0;
  if (str_find(g_set.device, "senstream-") != 0) { os_lock(LOCK_LOGIN); new_device(g_set.device); os_unlock(LOCK_LOGIN); }      /* a new sign-in: named as this install */
  u8 *t = ask(h, "GET", "/System/Info/Public", 0, &status);
  if (!t) { login_fail(http_error(h)); return; }
  jv o = json((char *)t, (u32)strlen((char *)t));
  json_str(json_key(o, "ServerName"), login_server, sizeof login_server);
  char version[24];
  json_str(json_key(o, "Version"), version, sizeof version);
  int right = json_key(o, "ProductName").p && version[0];
  os_free(t);
  if (!right) { login_fail("This address is not a Jellyfin server."); return; }
  os_log("[login] a Jellyfin server, version %s", version);
  settings_save();
  t = ask(h, "POST", "/QuickConnect/Initiate", 0, &status);
  if (!t) {
    if (status >= 400) { str_copy(login_text, sizeof login_text, "Quick Connect is not active on this server."); login_state = LOGIN_NO_CODES; }
    else login_fail(http_error(h));
    return;
  }
  o = json((char *)t, (u32)strlen((char *)t));
  json_str(json_key(o, "Code"), login_code, sizeof login_code);
  json_str(json_key(o, "Secret"), secret, sizeof secret);
  os_free(t);
  login_state = LOGIN_CODE;
  fmt(path, sizeof path, "/QuickConnect/Connect?secret=%s", secret);
  for (int missed = 0; ; ) {
    for (int i = 0; i < 20 && mine == turn; i++) os_sleep(100);
    if (mine != turn) return;
    t = ask(h, "GET", path, 0, &status);
    if (!t) { if (status == 404 || ++missed > 10) { login_fail("The Quick Connect code has expired. Please try again."); return; } continue; }
    missed = 0;
    int yes = json_true(json_key(json((char *)t, (u32)strlen((char *)t)), "Authenticated"));
    os_free(t);
    if (yes) break;
  }
  int n = fmt(body, sizeof body, "{\"Secret\":");
  n += json_quote(body + n, (int)sizeof body - n - 2, secret);
  fmt(body + n, (int)sizeof body - n, "}");
  t = ask(h, "POST", "/Users/AuthenticateWithQuickConnect", body, 0);
  if (!t || !take_login(t)) login_fail(http_error(h));
  os_free(t);
}

static void password_work(http *h, char *name, char *password)
{
  char body[420];
  int status, n = fmt(body, sizeof body, "{\"Username\":");
  login_state = LOGIN_WORKING;
  g_set.token[0] = 0;
  n += json_quote(body + n, 180, name);
  n += fmt(body + n, (int)sizeof body - n, ",\"Pw\":");
  n += json_quote(body + n, 200, password);
  fmt(body + n, (int)sizeof body - n, "}");
  u8 *t = ask(h, "POST", "/Users/AuthenticateByName", body, &status);
  memset(body, 0, sizeof body); memset(password, 0, strlen(password));
  if (!t || !take_login(t)) login_fail(status == 401 ? "Invalid username or password. Please try again." : http_error(h));
  os_free(t);
}

/* ---- the worker ---- */
enum { JOB_FILL, JOB_CONNECT, JOB_PASSWORD, JOB_LOGOUT, JOB_REPORT, JOB_SWITCH, JOB_ADD, JOB_PLAYED, JOB_SEGMENTS };
typedef struct { int what, gen; page *p; char text[640]; } job;      /* gen: login_gen when it was put */
#define JOBS 16
static job jobs[JOBS];
static u32 jobs_in, jobs_out;
static void put_as(int what, page *p, const char *a, const char *b, int gen)
{
  os_lock(LOCK_JOBS);
  if (jobs_in - jobs_out < JOBS) {
    job *j = &jobs[jobs_in++ % JOBS];
    j->what = what; j->p = p; j->gen = gen;
    str_copy(j->text, 256, a ? a : "");
    str_copy(j->text + 256, sizeof j->text - 256, b ? b : "");
  } else {
    os_log("[jelly] too much to do at once, job %d is dropped", what);
    if (p) { str_copy(p->error, sizeof p->error, "The server is slow to answer. Try again."); p->busy = 0; }      /* with Retry, not dots for ever */
  }
  os_unlock(LOCK_JOBS);
}
static void put(int what, page *p, const char *a, const char *b) { put_as(what, p, a, b, login_gen); }

segments g_segments;
static void segments_work(http *h, const char *id)
{
  char path[160];
  static segments got;                                 /* the worker's */
  memset(&got, 0, sizeof got);
  str_copy(got.id, sizeof got.id, id);
  fmt(path, sizeof path, "/MediaSegments/%s?includeSegmentTypes=Intro&includeSegmentTypes=Outro", id);
  u8 *t = ask(h, "GET", path, 0, 0);                   /* an older server has no such thing: then there is nothing to skip */
  if (t) {
    jv it = { 0, 0 }, list = json_key(json((char *)t, (u32)strlen((char *)t)), "Items");
    while (got.count < SEGMENTS && json_next(list, &it)) {
      char type[16];
      u32 from = json_ticks(json_key(it, "StartTicks")), to = json_ticks(json_key(it, "EndTicks"));
      json_str(json_key(it, "Type"), type, sizeof type);
      if (to <= from || (!str_eq(type, "Intro") && !str_eq(type, "Outro"))) continue;
      got.s[got.count].from = from; got.s[got.count].till = to; got.s[got.count++].credits = str_eq(type, "Outro");
    }
    os_free(t);
  }
  os_log("[jelly] %d parts to skip", got.count);
  os_lock(LOCK_UI); g_segments = got; os_unlock(LOCK_UI);
}

static void work(http *h, job *j)
{
  if (j->what == JOB_FILL) {
    page *p = j->p;
    static const char *const NAMES[] = { "home", "folder", "series", "album", "film", "search", "library" };
    int ok = 1, things = 0;
    u32 t = os_ticks();
    p->error[0] = 0;
    if (!p->dropped) {
      ok = p->fill == FILL_HOME ? fill_home(h, p) : p->fill == FILL_GRID ? fill_grid(h, p) : p->fill == FILL_SERIES ? fill_series(h, p) : p->fill == FILL_ALBUM ? fill_album(h, p) : p->fill == FILL_SEARCH ? fill_search(h, p) : p->fill == FILL_LIBRARY ? fill_library(h, p) : fill_movie(h, p);
      if (!ok) str_copy(p->error, sizeof p->error, http_error(h));
      for (int i = 0; i < p->rows; i++) things += p->r[i].count;
      os_log("[jelly] page %s: %s after %u ms, %d rows with %d things%s%s", NAMES[p->fill], ok ? "filled" : "failed", os_ticks() - t, p->rows, things, ok ? "" : ": ", ok ? "" : p->error);
    }
    os_lock(LOCK_UI); p->loaded = ok || p->loaded; p->more = 0; p->busy = 0; os_unlock(LOCK_UI);
  } else if (j->what == JOB_CONNECT) connect_work(h, str_int(j->text, 0));
  else if (j->what == JOB_PASSWORD) password_work(h, j->text, j->text + 256);
  else if (j->what == JOB_REPORT) { if (j->gen == login_gen)      /* login_gen only changes on this thread: it cannot change before ask() is done */
 os_free(ask(h, "POST", j->text, j->text + 256, 0)); else os_log("[jelly] a report of the one before is not sent"); }
  else if (j->what == JOB_SWITCH) switch_work(str_int(j->text, -1));
  else if (j->what == JOB_ADD) add_work();
  else if (j->what == JOB_PLAYED) os_free(ask(h, j->text + 256, j->text, 0, 0));
  else if (j->what == JOB_SEGMENTS) segments_work(h, j->text);
  else {
    os_free(ask(h, "POST", "/Sessions/Logout", 0, 0));
    os_lock(LOCK_LOGIN); g_set.token[0] = g_set.user[0] = g_set.name[0] = 0; login_gen++; os_unlock(LOCK_LOGIN);
    os_log("[login] logged out");
    if (g_other_count) { login_switching = 1; switch_work(0); return; }      /* the next one who is signed in */
    settings_save();
    login_state = LOGIN_NONE;
  }
}
static void worker(void *unused)
{
  static job now;
  u32 idle = 0;
  http *h = http_new(0);
  (void)unused;
  while (h) {
    int any;
    os_lock(LOCK_JOBS);
    if ((any = jobs_in != jobs_out)) { now = jobs[jobs_out % JOBS]; memset(&jobs[jobs_out++ % JOBS], 0, sizeof now); }
    os_unlock(LOCK_JOBS);
    if (any) { work(h, &now); idle = 0; }
    else { if (++idle == 330) http_close(h); os_sleep(30); }      /* ten seconds: the car's leave to be online is given back then */
  }
}
void jelly_start(void) { login_state = g_set.token[0] ? LOGIN_IN : LOGIN_NONE; os_thread("jellyfin", worker, 0); }
void jelly_fill(page *p) { p->busy = 1; put(JOB_FILL, p, 0, 0); }
void jelly_cancel(void) { turn++; login_state = LOGIN_NONE; }
void jelly_connect(void) { char t[12]; fmt(t, sizeof t, "%d", ++turn); login_state = LOGIN_WORKING; put(JOB_CONNECT, 0, t, 0); }
void jelly_password(const char *n, const char *p) { turn++; login_state = LOGIN_WORKING; put(JOB_PASSWORD, 0, n, p); }
void jelly_logout(void) { login_state = LOGIN_WORKING; put(JOB_LOGOUT, 0, 0, 0); }
void jelly_switch(int other) { char t[12]; fmt(t, sizeof t, "%d", other); turn++; login_switching = 1; put(JOB_SWITCH, 0, t, 0); }
void jelly_add(void) { turn++; login_switching = 1; put(JOB_ADD, 0, 0, 0); }

int jelly_who(void) { return login_gen; }
void jelly_report(int what, const item *i, const char *session, u32 at, int paused, int who)
{
  char body[384], ticks[16];
  if (!i->id[0]) return;
  fmt(ticks, sizeof ticks, at ? "%u0000" : "0", at);   /* 10000 to a ms */
  fmt(body, sizeof body, "{\"ItemId\":\"%s\",\"MediaSourceId\":\"%s\",\"PlaySessionId\":\"%s\",\"PositionTicks\":%s,\"IsPaused\":%s,\"CanSeek\":true,\"PlayMethod\":\"Transcode\"}",
      i->id, i->id, session, ticks, paused ? "true" : "false");
  put_as(JOB_REPORT, 0, what == REPORT_START ? "/Sessions/Playing" : what == REPORT_STOP ? "/Sessions/Playing/Stopped" : "/Sessions/Playing/Progress", body, who);
}

void jelly_played(const item *i)
{
  char path[80];
  if (!i->id[0]) return;
  fmt(path, sizeof path, "/UserPlayedItems/%s", i->id);
  put(JOB_PLAYED, 0, path, i->played ? "POST" : "DELETE");
}

void jelly_favourite(const item *i)
{
  char path[80];
  if (!i->id[0]) return;
  fmt(path, sizeof path, "/UserFavoriteItems/%s", i->id);
  put(JOB_PLAYED, 0, path, i->fav ? "POST" : "DELETE");
}
void jelly_segments(const char *id) { put(JOB_SEGMENTS, 0, id, 0); }

/* ---- streams ---- */
static int find_stream(jv streams, const char *type, int lang)
{
  jv it = { 0, 0 };
  while (json_next(streams, &it)) {
    char t[16], l[16];
    json_str(json_key(it, "Type"), t, sizeof t); json_str(json_key(it, "Language"), l, sizeof l);
    if (str_eq(t, type) && (str_eq(l, LANGS[lang].code) || str_eq(l, LANGS[lang].other))) return json_int(json_key(it, "Index"), -1);
  }
  return -1;
}
int jelly_stream(http *h, const item *i, u32 from, const char *session, char *path, int cap, int *subs)
{
  /* For the unit's video plane: baseline, so no B-pictures, which its renderer cannot be told the time of */
  int hard = jelly_plane && !jelly_refused && g_set.hardware, n;
  quality q = quality_now(i->lower);
  char ticks[16];
  static tracks tr;                                    /* the fetcher's */
  *subs = -1;
  fmt(ticks, sizeof ticks, from ? "%u0000" : "0", from);
  if (i->playable == 2) {
    fmt(path, cap, "/Audio/%s/stream.mp3?static=false&audioCodec=mp3&audioBitRate=%d&audioSampleRate=48000&maxAudioChannels=2&deviceId=%s&playSessionId=%s&startTimeTicks=%s", i->id, SOUND_RATES[g_set.sound_rate] * 1000, g_set.device, session, ticks);
    os_lock(LOCK_UI); g_tracks.id[0] = 0; g_tracks.sound_count = g_tracks.sub_count = 0; os_unlock(LOCK_UI);
    return 1;
  }
  /* what is in the film: for the languages of the settings, and for the player's lists. Asked once: a seek begins a new stream of the same one */
  static int asked_for = -1, first_sound, first_sub;
  int wanted = g_set.sound_lang * LANG_COUNT + g_set.sub_lang;
  if (!str_eq(tr.id, i->id) || asked_for != wanted) {
    char ask_for[100];
    fmt(ask_for, sizeof ask_for, "/Items/%s?fields=MediaStreams", i->id);
    u8 *t = ask(h, "GET", ask_for, 0, 0);
    if (!t) return 0;
    read_tracks(&tr, json((char *)t, (u32)strlen((char *)t)));
    os_free(t);
    asked_for = wanted; first_sound = tr.sound_at; first_sub = tr.sub_at;
  }
  tr.sound_at = first_sound; tr.sub_at = first_sub;
  int by_hand = i->pick_sound > 0 || g_set.sound_lang; /* else the server picks the sound */
  if (i->pick_sound > 0) for (int k = 0; k < tr.sound_count; k++) if (tr.sounds[k].index == i->pick_sound - 1) tr.sound_at = k;
  if (i->pick_subs) { tr.sub_at = -1; for (int k = 0; k < tr.sub_count; k++) if (tr.subs[k].index == i->pick_subs - 1) tr.sub_at = k; }
  /* what was picked by hand for one episode goes for the next ones of the series, by its language: the numbers of the tracks differ */
  static struct { char series[36], sound[8], subs[8]; int has_sound, has_subs; } hand;
  if (i->series[0] && (i->pick_sound > 0 || i->pick_subs)) {
    if (!str_eq(hand.series, i->series)) { memset(&hand, 0, sizeof hand); str_copy(hand.series, sizeof hand.series, i->series); }
    if (i->pick_sound > 0 && tr.sound_count) { hand.has_sound = 1; str_copy(hand.sound, sizeof hand.sound, tr.sounds[tr.sound_at].lang); }
    if (i->pick_subs) { hand.has_subs = 1; str_copy(hand.subs, sizeof hand.subs, tr.sub_at < 0 ? "" : tr.subs[tr.sub_at].lang); }
  } else if (i->series[0] && str_eq(hand.series, i->series)) {
    for (int k = 0; hand.has_sound && hand.sound[0] && k < tr.sound_count; k++) if (str_eq(tr.sounds[k].lang, hand.sound)) { tr.sound_at = k; by_hand = 1; break; }
    if (hand.has_subs) { tr.sub_at = -1; for (int k = 0; hand.subs[0] && k < tr.sub_count; k++) if (str_eq(tr.subs[k].lang, hand.subs)) { tr.sub_at = k; break; } }
  }
  const track *sub = tr.sub_at < 0 ? 0 : &tr.subs[tr.sub_at];
  int sound = by_hand && tr.sound_count ? tr.sounds[tr.sound_at].index : -1, burn = sub && (!sub->text || g_set.sub_burn);
  os_lock(LOCK_UI); g_tracks = tr; os_unlock(LOCK_UI);
  /* the level says how much a decoder must be ready for: 3.1 goes to 14 Mbit/s */
  n = fmt(path, cap, "/Videos/%s/stream.ts?static=false&mediaSourceId=%s&deviceId=%s&playSessionId=%s&videoCodec=h264&audioCodec=mp3&maxWidth=%d&maxHeight=%d&videoBitRate=%d"
          "&audioBitRate=%d&audioSampleRate=48000&maxAudioChannels=2&transcodingMaxAudioChannels=2&profile=%s&level=%d&maxFramerate=30&startTimeTicks=%s"
          "&allowVideoStreamCopy=false&allowAudioStreamCopy=false&context=Streaming", i->id, i->id, g_set.device, session, q.width, q.width > 736 ? 720 : 832, q.kbit * 1000,
          SOUND_RATES[g_set.sound_rate] * 1000, hard ? "baseline" : "main", q.kbit > 13000 ? 40 : 31, ticks);
  os_log("[jelly] streams: sound %d, subtitles %d%s (picked: %d, %d); %d kbit/s, at most %d wide", sound, sub ? sub->index : -1, !sub ? "" : burn ? ", in the picture" : ", as text", i->pick_sound, i->pick_subs, q.kbit, q.width);
  if (sound >= 0) n += fmt(path + n, cap - n, "&audioStreamIndex=%d", sound);
  if (burn) n += fmt(path + n, cap - n, "&subtitleStreamIndex=%d&subtitleMethod=Encode", sub->index);
  else if (sub) *subs = sub->index;
  return 1;
}
int jelly_subs(char *path, int cap, const item *i, int index) { return fmt(path, cap, "/Videos/%s/%s/Subtitles/%d/0/Stream.srt", i->id, i->id, index); }
int jelly_next(http *h, const item *after, item *next)
{
  char path[200];
  int found = 0;
  if (after->type != T_EPISODE || !after->series[0]) return 0;
  fmt(path, sizeof path, "/Shows/%s/Episodes?startItemId=%s&limit=2&isMissing=false", after->series, after->id);
  u8 *t = ask(h, "GET", path, 0, 0);
  if (!t) return 0;
  jv it = { 0, 0 }, list = json_key(json((char *)t, (u32)strlen((char *)t)), "Items");
  while (json_next(list, &it)) { read_item(next, it); if (!str_eq(next->id, after->id)) { found = 1; break; } }
  os_free(t);
  return found;
}
static int same_id(const char *a, const char *b)       /* with or without dashes, in either case */
{
  for (;; a++, b++) {
    while (*a == '-') a++;
    while (*b == '-') b++;
    if (!*a || !*b) return !*a && !*b;
    if ((*a | 32) != (*b | 32)) return 0;
  }
}
int jelly_items(http *h, const char (*ids)[36], int count, item *out)
{
  char path[900];
  if (count > 20) count = 20;
  if (count <= 0) return 0;
  int n = fmt(path, sizeof path, "/Items?ids=");
  for (int k = 0; k < count; k++) n += fmt(path + n, (int)sizeof path - n, k ? ",%s" : "%s", ids[k]);
  fmt(path + n, (int)sizeof path - n, ART);
  u8 *t = ask(h, "GET", path, 0, 0);
  if (!t) return -1;
  jv list = json_key(json((char *)t, (u32)strlen((char *)t)), "Items");
  int found = 0;
  item one;
  for (int k = 0; k < count; k++) {
    jv it = { 0, 0 };
    while (json_next(list, &it)) {
      char id[40];
      json_str(json_key(it, "Id"), id, sizeof id);
      if (!same_id(id, ids[k])) continue;
      read_item(&one, it);
      out[found++] = one;
      break;
    }
  }
  os_free(t);
  return found;
}
