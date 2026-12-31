/* options.c - the settings, the lists that something is picked from, and the player's menu. See browse_in.h.
 *
 * A list lies over everything else and is drawn last, so what it puts down is found first by a touch; behind its rows lies one large
 * place that closes it. */
#include "browse_in.h"
#include "tone.h"
#include "update.h"

static const char UNOFFICIAL[] = "Unofficial Jellyfin client. Not made or endorsed by the Jellyfin team.";
static const char MODIFIED[] = "Modified version for the IHU 3.0, not made or supported by the authors of Senstream. "
                               "The original: github.com/mackattack3k/senstream. Report bugs of this version at github.com/emilwojcik93/senstream.";

/* ink, dim, faint, card, lift, back, accent, on the accent, red */
const theme THEMES[THEME_COUNT] = {
  { "Dark", 0xF2F4F8, 0x98A2B3, 0x5B6474, 0x1A1F29, 0x262D3A, 0x0B0D12, 0x00A4DC, 0xFFFFFF, 0xF07178 },
  { "Black", 0xF4F4F4, 0x9A9A9A, 0x606060, 0x141414, 0x232323, 0x000000, 0x00A4DC, 0xFFFFFF, 0xF07178 },
  { "Light", 0x1B1F27, 0x566070, 0x8B93A1, 0xE3E7EE, 0xD0D6E0, 0xF4F6FA, 0x0078A8, 0xFFFFFF, 0xC0303C },
  { "Purple", 0xF5F1FA, 0xB0A3C2, 0x75688A, 0x261B38, 0x38294F, 0x140C20, 0xAA5CC3, 0xFFFFFF, 0xF58A9B },
  { "Ocean", 0xEAF6FA, 0x8FB3C2, 0x55788A, 0x0D2B3A, 0x15404F, 0x041A24, 0x1FC7B6, 0x04201D, 0xF58A7A },
  { "Amber night", 0xF3E6D2, 0xAE977A, 0x74634E, 0x1F1810, 0x322719, 0x0C0905, 0xE08A2C, 0x1A0F02, 0xE06A50 },
  { "Volvo blue", 0xF0F4FA, 0x9DB0CC, 0x62779A, 0x12233F, 0x1D3559, 0x081428, 0x4C8BF5, 0xFFFFFF, 0xF07178 },
  { "High contrast", 0xFFFFFF, 0xE0E0E0, 0xB0B0B0, 0x1C1C1C, 0x3A3A3A, 0x000000, 0xFFD400, 0x000000, 0xFF6060 },
};
theme ui_look;

static float set_y, set_v, menu_y, menu_v, list_y, list_v;
static int menu, list, typed;
static float menu_in, list_in;                         /* 0 to 1: how far they have come up */
static tracks *of = &g_tracks;                         /* whose tracks the list shows */

/* the switches; from S_LIST on: a row that opens that list */
enum { S_CHECK, S_AUTOPLAY, S_HARD, S_LEVEL, S_NIGHT, S_HISS, S_WHISTLE, S_BURN, S_REMOTE, S_DELAY, S_SUB_DELAY, S_BACKGROUND, S_SMALL, S_UPDATE, S_DRIVE, S_DISPLAY, S_LIGHT, S_DETAIL, S_COUNT, S_LIST = 50 };
static int *switch_of(int which)
{
  switch (which) {
  case S_CHECK: return &g_set.check;
  case S_AUTOPLAY: return &g_set.autoplay;
  case S_HARD: return &g_set.hardware;
  case S_LEVEL: return &g_set.level;
  case S_NIGHT: return &g_set.night;
  case S_HISS: return &g_set.hiss;
  case S_WHISTLE: return &g_set.whistle;
  case S_REMOTE: return &g_set.remote;
  case S_BACKGROUND: return &g_set.background;
  case S_SMALL: return &g_set.small_film;
  case S_UPDATE: return &g_set.update_check;
  case S_DRIVE: return &g_set.drive_video;
  case S_DISPLAY: return &g_set.display;
  case S_DETAIL: return &g_set.detail;
  default: return &g_set.sub_burn;
  }
}

int g_gain;                                            /* of the song that plays: see player.c */
/* what the server has measured over a whole song is better than what can be heard of it so far */
void options_tone(void) { tone_set t = { g_set.level && !g_gain, g_set.night, g_set.speech, g_set.hiss, g_set.whistle, g_set.level ? g_gain : 0 }; tone_choose(&t); }
sub_look options_subs(void) { sub_look l = { g_set.sub_size, g_set.sub_colour, g_set.sub_edge, g_set.sub_back, g_set.sub_place, g_set.sub_delay }; return l; }
void options_start(void) { ui_look = THEMES[g_set.theme]; options_tone(); }
static void changed(void) { settings_save(); settings_tell(); options_start(); moving = 1; }
static int film_open(void) { return pl.show != SHOW_NOTHING && !pl.sound_only && pl.length; }
static int again(void) { if (!film_open()) return UI_NOTHING; ui_pick_sound = ui_pick_subs = UI_PICK_SAME; ui_pick_light = 0; ui_from = pl.at; return UI_PICK; }      /* the server has to begin a new stream for it */

/* ---- what the lists hold ---- */
static const char *const VOICES[] = { "As recorded", "Clearer", "Much clearer" }, *const SIZES[] = { "Small", "Normal", "Large", "Very large" }, *const EDGES[] = { "None", "Outline", "Shadow" },
  *const BACKS[] = { "None", "See-through box", "Dark box" }, *const PLACES[] = { "On the picture", "Under the picture", "At the top" },
  *const PROMPTS[] = { "Mute this app", "No change" }, *const WAITS[] = { "Nothing", "Films", "Films and music" };
static const char *const AROUND[BACK_COUNT][2] = { { "Black", "" }, { "Ambient light", "follows the colours at the edges of the film" }, { "Blurred film", "the film itself, large and out of focus" }, { "Blurred poster", "" }, { "Theme colour", "" }, { "The car's background", "" } };
static int plane(void) { return jelly_plane && g_set.hardware; }
static int quality_at(int i) { return !i ? QUALITY_AUTO : !plane() && i == 4 ? QUALITY_COUNT - 1 : i - 1; }      /* without the unit's decoder: automatic, the first three, and the typed one */

static list_about about(int which)
{
  list_about a = { "", 0, 0 };
  if (which >= L_PAGE) return page_list(which);
  switch (which) {
  case L_QUALITY: a.title = "Video quality"; a.count = plane() ? QUALITY_COUNT + 1 : 5; for (int i = 0; i < a.count; i++) if (quality_at(i) == g_set.quality) a.at = i; if (!plane() && g_set.quality > 2 && g_set.quality < QUALITY_COUNT - 1) a.at = 3; break;
  case L_SOUND_RATE: a.title = "Audio quality"; a.count = SOUND_RATE_COUNT; a.at = g_set.sound_rate; break;
  case L_SOUND_LANG: a.title = "Preferred audio language"; a.count = LANG_COUNT; a.at = g_set.sound_lang; break;
  case L_SUB_LANG: a.title = "Preferred subtitle language"; a.count = LANG_COUNT; a.at = g_set.sub_lang; break;
  case L_VOICES: a.title = "Voices"; a.count = 3; a.at = g_set.speech; break;
  case L_SUB_SIZE: a.title = "Subtitle size"; a.count = 4; a.at = g_set.sub_size; break;
  case L_SUB_COLOUR: a.title = "Subtitle colour"; a.count = 10; a.at = g_set.sub_colour; break;
  case L_SUB_EDGE: a.title = "Subtitle edge"; a.count = 3; a.at = g_set.sub_edge; break;
  case L_SUB_BACK: a.title = "Subtitle background"; a.count = 3; a.at = g_set.sub_back; break;
  case L_SUB_PLACE: a.title = "Subtitle position"; a.count = 3; a.at = g_set.sub_place; break;
  case L_THEME: a.title = "Colours"; a.count = THEME_COUNT; a.at = g_set.theme; break;
  case L_FILM_BACK: a.title = "Around the film"; a.count = BACK_COUNT; a.at = g_set.film_back; break;
  case L_TRACK_SOUND: a.title = "Audio"; a.count = of->sound_count; a.at = of->sound_at; break;
  case L_TRACK_SUB: a.title = "Subtitles"; a.count = of->sub_count + 1; a.at = of->sub_at + 1; break;
  case L_DRIVE_ASK: a.count = 1; break;                  /* a question, not a list: drive_ask. Its one pick is "Turn on" */
  case L_NAV: a.title = "Navigation prompts"; a.count = 2; a.at = !g_set.hush; break;
  case L_BACKING: a.title = "Pause while backing"; a.count = 3; a.at = g_set.backing; break;
  default: break;
  }
  return a;
}
static void rate_text(char *to_, int cap, int kbit) { if (kbit % 1000) fmt(to_, cap, "%d.%d Mbps", kbit / 1000, kbit % 1000 / 100); else fmt(to_, cap, "%d Mbps", kbit / 1000); if (kbit < 1000) fmt(to_, cap, "%d kbps", kbit); }
static void hourly(char *to_, int cap, int kbit) { int t = kbit * 45 / 10000; fmt(to_, cap, "about %d.%d GB an hour", t / 10, t % 10); }      /* 3600 s, 8 bits */
/* the name of one, and in `more` a line under it ("" for none) */
static const char *name_of(int which, int i, char *room, int cap, char *more, int more_cap)
{
  char t[32], g[40];
  more[0] = 0;
  if (which >= L_PAGE) return page_list_name(which, i, room, cap);
  switch (which) {
  case L_QUALITY: {
    int q = quality_at(i);
    if (q == QUALITY_AUTO) { str_copy(more, more_cap, "1.5 Mbps, and 700 kbps where that does not come fast enough"); return "Automatic"; }
    int kbit = QUALITIES[q].kbit, own = !kbit;
    if (own) kbit = g_set.rate;
    rate_text(t, sizeof t, kbit); hourly(g, sizeof g, kbit);
    fmt(room, cap, own ? "Own value: %s" : "%s", t);
    fmt(more, more_cap, own ? "type it in, %s" : QUALITIES[q].width > 736 ? "720p, %s" : "%s", g);
    return room;
  }
  case L_SOUND_RATE: fmt(room, cap, "%d kbps", SOUND_RATES[i]); return room;
  case L_SOUND_LANG: return i ? LANGS[i].name : "Any language";
  case L_SUB_LANG: return i ? LANGS[i].name : "Off";
  case L_VOICES: return VOICES[i];
  case L_SUB_SIZE: return SIZES[i];
  case L_SUB_COLOUR: return SUB_COLOURS[i].name;
  case L_SUB_EDGE: return EDGES[i];
  case L_SUB_BACK: return BACKS[i];
  case L_SUB_PLACE: return PLACES[i];
  case L_NAV: return PROMPTS[i];
  case L_BACKING: return WAITS[i];
  case L_THEME: return THEMES[i].name;
  case L_FILM_BACK: str_copy(more, more_cap, AROUND[i][1]); return AROUND[i][0];
  case L_TRACK_SOUND: str_copy(more, more_cap, of->sounds[i].about); return of->sounds[i].name[0] ? of->sounds[i].name : "Unnamed";
  case L_TRACK_SUB: if (!i) return "Off"; str_copy(more, more_cap, of->subs[i - 1].about); return of->subs[i - 1].name[0] ? of->subs[i - 1].name : "Unnamed";
  default: return "";
  }
}
static void driving(int on) { g_set.drive_video = on; changed(); os_log("[settings] video while driving is turned %s", on ? "on" : "off"); }
static int pick(int which, int i)
{
  if (which >= L_PAGE) return page_list_pick(which, i);
  switch (which) {
  case L_QUALITY: {
    int q = quality_at(i), same = q == g_set.quality;
    if (q == QUALITY_COUNT - 1) { typed = 0; list = L_RATE; list_y = list_v = 0; return UI_NOTHING; }
    g_set.quality = q; changed();
    return same ? UI_NOTHING : again();
  }
  case L_SOUND_RATE: if (g_set.sound_rate == i) return UI_NOTHING; g_set.sound_rate = i; changed(); return again();
  case L_SOUND_LANG: g_set.sound_lang = i; break;
  case L_SUB_LANG: g_set.sub_lang = i; break;
  case L_VOICES: g_set.speech = i; break;
  case L_SUB_SIZE: g_set.sub_size = i; break;
  case L_SUB_COLOUR: g_set.sub_colour = i; break;
  case L_SUB_EDGE: g_set.sub_edge = i; break;
  case L_SUB_BACK: g_set.sub_back = i; break;
  case L_SUB_PLACE: g_set.sub_place = i; break;
  case L_THEME: g_set.theme = i; break;
  case L_DRIVE_ASK: driving(1); return UI_NOTHING;
  case L_NAV: g_set.hush = !i; break;
  case L_BACKING: g_set.backing = i; break;
  case L_FILM_BACK: g_set.film_back = i; break;
  case L_TRACK_SOUND: case L_TRACK_SUB: {
    int *at = which == L_TRACK_SOUND ? &of->sound_at : &of->sub_at, want = which == L_TRACK_SOUND ? i : i - 1, same = *at == want, was = *at;
    *at = want;
    if (of != &g_tracks || same) return UI_NOTHING;
    ui_pick_sound = g_tracks.sound_count ? g_tracks.sounds[g_tracks.sound_at].index + 1 : 0;
    ui_pick_subs = g_tracks.sub_at < 0 ? -1 : g_tracks.subs[g_tracks.sub_at].index + 1;
    ui_pick_light = which == L_TRACK_SUB && !g_set.sub_burn && (was < 0 || of->subs[was].text) && (want < 0 || of->subs[want].text);
    ui_from = pl.at;
    return UI_PICK;
  }
  default: return UI_NOTHING;
  }
  changed();
  return UI_NOTHING;
}

/* ---- for a phone ---- */
static char said[120];
static u32 said_at;
void options_say(const char *text)
{
  os_lock(LOCK_UI);
  str_copy(said, sizeof said, text);
  said_at = os_ticks(); moving = 1;
  os_unlock(LOCK_UI);
}
static void draw_said(void)
{
  if (!said[0]) return;
  if (os_ticks() - said_at > 7000) { said[0] = 0; return; }
  moving = 1;
  clip_to(px, py, pw, ph);
  int n = d_lines(NORMAL, 0, 0, said, pw - 120, 34, 3, INK, 1, 0);
  d_box(px + 30, py + 100, pw - 60, (float)n * 34 + 30, 16, 0x101418, 0.92f);
  d_lines(NORMAL, px + 60, py + 142, said, pw - 120, 34, 3, 0xF2F4F8, 1, 1);
}
int options_track(int subs, int index)
{
  int what = UI_NOTHING;
  os_lock(LOCK_UI);
  if (film_open() && g_tracks.id[0] && str_eq(g_tracks.id, pl.now.id)) {
    int i = subs && index < 0 ? 0 : -1;
    for (int k = 0; i < 0 && k < (subs ? g_tracks.sub_count : g_tracks.sound_count); k++) if ((subs ? g_tracks.subs[k].index : g_tracks.sounds[k].index) == index) i = k + (subs ? 1 : 0);
    of = &g_tracks;
    if (i >= 0) what = pick(subs ? L_TRACK_SUB : L_TRACK_SOUND, i);
  }
  os_unlock(LOCK_UI);
  return what;
}

/* ---- a row ---- */
static float heading(float y, const char *name) { d_text(SMALL, px + EDGE, y + 44, name, pw - 2 * EDGE, BLUE, 1); return y + 58; }
static float row_line(float y) { d_box(px + EDGE, y + 75, pw - 2 * EDGE, 1, 0, LIFT, 0.7f); return y + 76; }
static float row_back(int id, int a, float y)
{
  float q = hot(id, a, 0, px + EDGE, y, pw - 2 * EDGE, 76);
  if (q > 0) d_box(px + EDGE - 8, y + 2, pw - 2 * EDGE + 16, 72, 10, LIFT, 0.8f * q);
  return q;
}
static float row_switch(int which, float y, const char *name)
{
  static float k[S_COUNT];
  float r = px + pw - EDGE;
  int on = *switch_of(which);
  row_back(H_SET, which, y);
  d_text(NORMAL, px + EDGE, y + 47, name, pw - 2 * EDGE - 90, INK, 1);
  k[which] = to(k[which], (float)on, 60);
  d_box(r - 64, y + 21, 64, 34, 17, on ? BLUE : LIFT, 1); d_box(r - 60 + 30 * k[which], y + 25, 26, 26, 13, on ? ON : INK, 1);
  return row_line(y);
}
static float row_pick(int which, float y, const char *name)      /* opens a list; says what is picked in it */
{
  char room[100], more[80];
  list_about a = about(which);
  float r = px + pw - EDGE, w;
  row_back(H_SET, S_LIST + which, y);
  const char *v = a.count ? name_of(which, a.at, room, sizeof room, more, sizeof more) : "None";
  d_text(NORMAL, px + EDGE, y + 47, name, 330, INK, 1);
  w = d_width(NORMAL, v);
  if (w > pw - 2 * EDGE - 370) w = pw - 2 * EDGE - 370;
  d_text(NORMAL, r - 24 - w, y + 47, v, w + 1, BLUE, 1);
  d_text(NORMAL, r - 12, y + 46, "\xE2\x80\xBA", 20, DIM, 1);
  return row_line(y);
}
static float row_number(int which, float y, const char *name, const char *value)
{
  float r = px + pw - EDGE;
  d_text(NORMAL, px + EDGE, y + 47, name, pw - 2 * EDGE - 300, INK, 1);
  button(H_LESS, which, r - 270, y + 10, 70, 56, "\xE2\x88\x92", 0); button(H_MORE, which, r - 70, y + 10, 70, 56, "+", 0);
  centred(NORMAL, r - 135, y + 47, value, 124, INK, 1);
  return row_line(y);
}
static float note(float y, const char *s, u32 rgb) { int n = d_lines(SMALL, px + EDGE, y + 34, s, pw - 2 * EDGE, 28, 5, rgb, 1, 1); return y + 18 + 28 * (float)n; }

static float around_rows(float y)
{
  char t[16];
  y = row_pick(L_FILM_BACK, y, "Around the film");
  if (g_set.film_back == BACK_BLACK || g_set.film_back == BACK_CAR) return y;
  fmt(t, sizeof t, "%d %%", g_set.film_light);
  return row_number(S_LIGHT, y, "Its brightness", t);
}
static float sound_rows(float y)
{
  y = row_switch(S_LEVEL, y, "Same loudness for everything");
  y = row_switch(S_NIGHT, y, "Night mode");
  y = row_pick(L_VOICES, y, "Voices");
  y = row_switch(S_HISS, y, "Less hiss");
  return row_switch(S_WHISTLE, y, "Remove whistling tones");
}
static float subtitle_rows(float y)
{
  char t[24];
  y = row_pick(L_SUB_SIZE, y, "Size"); y = row_pick(L_SUB_COLOUR, y, "Colour"); y = row_pick(L_SUB_EDGE, y, "Edge"); y = row_pick(L_SUB_BACK, y, "Background"); y = row_pick(L_SUB_PLACE, y, "Position");
  int d = g_set.sub_delay, a = d < 0 ? -d : d;
  fmt(t, sizeof t, "%s%d.%02d s", d < 0 ? "\xE2\x88\x92" : d ? "+" : "", a / 1000, a % 1000 / 10);
  y = row_number(S_SUB_DELAY, y, "Timing", t);
  return plane() ? note(y - 14, "The unit shows the film over this app, so subtitles stand under or above the picture, never on it.", DIM) : y;
}

/* ---- the settings ---- */
void options_settings_open(void) { set_y = set_v = 0; }
void options_settings(float top, float bottom)
{
  static float most;
  char t[40], who[260];
  clip_to(px, top, pw, bottom - top);
  on_page = 1;
  scroll_with(&set_y, &set_v);
  roll(&set_y, &set_v, most);
  float y = top - (float)(int)set_y, start = y;
  fmt(who, sizeof who, "Signed in as %s", g_set.name);
  d_text(NORMAL, px + EDGE, y + 38, who, pw - 2 * EDGE, INK, 1); d_text(SMALL, px + EDGE, y + 68, g_set.address, pw - 2 * EDGE, DIM, 1);
  y = heading(y + 78, "PLAYBACK");
  y = row_pick(L_QUALITY, y, "Video quality");
  y = row_pick(L_SOUND_RATE, y, "Audio quality");
  if (jelly_plane) y = row_switch(S_HARD, y, "Hardware decoder");
  y = row_switch(S_AUTOPLAY, y, "Play next episode automatically");
  if (plane()) y = row_switch(S_SMALL, y, "Picture in the small view too");
  y = row_switch(S_BACKGROUND, y, "Keep the sound of a film in the background");
  y = row_pick(L_BACKING, y, "Pause while backing");
  y = row_switch(S_DISPLAY, y, "Show on the driver display");
  fmt(t, sizeof t, "%d ms", g_set.delay);
  y = row_number(S_DELAY, y, "Video delay", t);
  y = heading(y, "SOUND");
  y = row_pick(L_SOUND_LANG, y, "Preferred language");
  y = sound_rows(y);
  y = row_pick(L_NAV, y, "Navigation prompts");
  y = heading(y, "SUBTITLES");
  y = row_pick(L_SUB_LANG, y, "Preferred language");
  y = subtitle_rows(y);
  y = row_switch(S_BURN, y, "Let the server draw them");
  y = heading(y, "APPEARANCE");
  y = row_pick(L_THEME, y, "Colours");
  y = around_rows(y);
  y = heading(y, "PHONE");
  y = row_switch(S_REMOTE, y, "Control from a phone");
  y = note(y, "In the Jellyfin app on the phone choose \"Play on\" and then Senstream. Search there, also by voice, or send the text to the search page here. Keeps a connection to the server open.", DIM);
  y = heading(y, "CONNECTION AND SAFETY");
  y = row_switch(S_CHECK, y, "Validate certificate");
  if (str_find(g_set.address, "http://") == 0) y = note(y, "This connection is not secure. Others on the network may be able to read your password.", RED);
  if (UPDATE_LIST[0]) y = row_switch(S_UPDATE, y, "Check for updates");      /* a fork without a list has nothing to look at */
  y = row_switch(S_DRIVE, y, "Allow video while driving (dangerous)");
  y = note(y, "Watching video while driving is dangerous, and against the law in many countries. You are responsible for using this. To allow it is for a passenger.", RED);
  y = heading(y, "DEVELOPER");
  y = row_switch(S_DETAIL, y, "Detailed log");
  y = note(y, "Writes a line about the playing each second. For finding faults.", DIM);
  y += 24;
  button(H_LOGOUT, 0, px + EDGE, y, 220, 60, "Sign Out", 0); button(H_CLIP, 0, px + EDGE + 240, y, 300, 60, "Test clip from USB", 0);
  y += 90;
  button(H_QUIT, 0, px + EDGE, y, 300, 60, "Close Senstream", 0); y += 60;
  y = note(y, "No sound? The car gives it to the app that was opened last, and does not take it back. Close Senstream here, then open it again.", DIM);
  y += 24;
  char about[64];
  fmt(about, sizeof about, "Senstream " APP_VERSION ", build " APP_BUILD ", id %s", ident());
  d_text(SMALL, px + EDGE, y + 10, about, pw - 2 * EDGE, FAINT, 1);
  d_text(SMALL, px + EDGE, y + 38, UNOFFICIAL, pw - 2 * EDGE, FAINT, 1);
  d_lines(SMALL, px + EDGE, y + 70, MODIFIED, pw - 2 * EDGE, 28, 6, FAINT, 1, 1);
  most = y + 250 - start - (bottom - top);
  on_page = 0;
}

/* ---- a sheet that comes up from below ---- */
static float sheet(float h, float in, int close, const char *title, u32 behind)      /* gives where its content begins */
{
  float y = py + ph - h * in;
  clip_to(px, py, pw, ph);
  hot(close, 0, 0, px, py, pw, ph);
  d_box(px, py, pw, ph, 0, 0, 0.55f * in);
  hot(H_NOTHING, 0, 0, px, y, pw, h);                  /* between its rows nothing happens */
  d_box(px, y, pw, h + 30, 22, behind, 1);
  d_box(px + pw / 2 - 28, y + 10, 56, 5, 2.5f, FAINT, 1);
  d_text(NORMAL, px + EDGE, y + 56, title, pw - 160, INK, 1);
  float p = hot(close, 0, 0, px + pw - 110, y, 110, 78);
  d_text(SMALL, px + pw - EDGE - d_width(SMALL, "Close"), y + 54, "Close", 100, p > 0 ? INK : BLUE, 1);
  return y + 78;
}

/* ---- the list ---- */
#define TALL 76.0f
void options_list(int which, tracks *tr) { list = which; of = tr ? tr : &g_tracks; list_in = 0; list_v = 0; moving = 1;
  float most = (float)about(which).count * TALL - (ph - 80 - 78), at = (float)(about(which).at - 3) * TALL;      /* the picked one is in sight */
  list_y = at < 0 || most < 0 ? 0 : at > most ? most : at; }
int options_list_open(void) { return list != L_NONE; }
void options_list_close(void) { list = L_NONE; }
static void rate_pad(void)
{
  static const char *const KEY[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "Delete", "0", "OK" };
  char t[60], g[40];
  float h = 640, y = sheet(h, list_in, H_PICK_CLOSE, "Own video bit rate, kbps", CARD), w = (pw - 2 * EDGE - 24) / 3;
  int v = typed ? typed : g_set.rate, fine = v >= RATE_LEAST && v <= RATE_MOST;
  fmt(t, sizeof t, "%d kbps", v);
  centred(BIG, px + pw / 2, y + 44, t, pw - 60, typed ? INK : DIM, 1);
  hourly(g, sizeof g, v);
  if (fine) fmt(t, sizeof t, !plane() && v > 4000 ? "without the hardware decoder at most 4000 are used" : "%s", g); else fmt(t, sizeof t, "from %d to %d", RATE_LEAST, RATE_MOST);
  centred(SMALL, px + pw / 2, y + 78, t, pw - 60, fine ? DIM : RED, 1);
  y += 104;
  for (int i = 0; i < 12; i++) button(H_DIGIT, i < 9 ? i + 1 : i == 9 ? 10 : i == 10 ? 0 : 11, px + EDGE + (float)(i % 3) * (w + 12), y + (float)(i / 3) * 106, w, 94, KEY[i], i == 11 && fine);
}
static void drive_ask(void)
{
  float h = 420, y = sheet(h, list_in, H_PICK_CLOSE, "Video while driving", CARD), w = (pw - 2 * EDGE - 12) / 2;
  d_lines(NORMAL, px + EDGE, y + 40, "The picture while you drive is for a passenger only. The driver must not watch it or operate it. Check the law of your country.", pw - 2 * EDGE, 36, 6, INK, 1, 1);
  button(H_PICK, L_DRIVE_ASK, px + EDGE, y + 230, w, 76, "Turn on", 0); button(H_PICK_CLOSE, 0, px + EDGE + w + 12, y + 230, w, 76, "Cancel", 1);
}
static void draw_list(void)
{
  if (!list) return;
  list_in = to(list_in, 1, 60);
  if (list == L_RATE) { rate_pad(); return; }
  if (list == L_DRIVE_ASK) { drive_ask(); return; }
  list_about a = about(list);
  float h = 78 + (float)a.count * TALL + 16, room = ph - 40;
  if (h > room) h = room;
  float y = sheet(h, list_in, H_PICK_CLOSE, a.title, CARD), most = (float)a.count * TALL + 16 - (h - 78);
  scroll_with(&list_y, &list_v);
  roll(&list_y, &list_v, most);
  clip_to(px, y, pw, py + ph - y);
  on_page = 1;
  float at = y - (float)(int)list_y;
  for (int i = 0; i < a.count; i++, at += TALL) {
    char name[100], more[80];
    if (at > py + ph || at + TALL < y) continue;
    float q = hot(H_PICK, list, i, px, at, pw, TALL), x = px + EDGE;
    if (q > 0) d_box(px + 8, at + 2, pw - 16, TALL - 4, 10, LIFT, q);
    d_box(x, at + 24, 28, 28, 14, i == a.at ? BLUE : FAINT, 1);
    d_box(x + 3, at + 27, 22, 22, 11, CARD, 1);
    if (i == a.at) d_box(x + 7, at + 31, 14, 14, 7, BLUE, 1);
    x += 48;
    if (list == L_SUB_COLOUR || list == L_THEME) {     /* what it looks like */
      if (list == L_THEME) { d_box(x, at + 18, 64, 40, 8, FAINT, 1); d_box(x + 1, at + 19, 62, 38, 7, THEMES[i].back, 1); d_box(x + 34, at + 26, 22, 24, 5, THEMES[i].accent, 1); d_box(x + 8, at + 26, 22, 24, 5, THEMES[i].card, 1); }
      else { d_box(x, at + 18, 64, 40, 8, 0, 1); d_box(x + 12, at + 26, 40, 24, 5, SUB_COLOURS[i].rgb, 1); }
      x += 84;
    }
    const char *s = name_of(list, i, name, sizeof name, more, sizeof more);
    d_text(NORMAL, x, at + (more[0] ? 35 : 47), s, px + pw - EDGE - x, i == a.at ? BLUE : INK, 1);
    if (more[0]) d_text(SMALL, x, at + 62, more, px + pw - EDGE - x, DIM, 1);
  }
  on_page = 0;
}

void options_list_draw(void) { draw_list(); draw_said(); }

/* ---- the player's menu ---- */
void options_menu(int open) { menu = open; menu_in = 0; menu_y = menu_v = 0; moving = 1; }
int options_menu_open(void) { return menu; }
void options_menu_draw(void)
{
  static float most;
  char t[200], r[24];
  if (!menu) return;
  menu_in = to(menu_in, 1, 60);
  float h = ph * 0.74f, y = sheet(h, menu_in, H_MENU, pl.sound_only ? "Sound" : "Options", BACK), start;
  scroll_with(&menu_y, &menu_v);
  roll(&menu_y, &menu_v, most);
  clip_to(px, y, pw, py + ph - y);
  start = y; y -= (float)(int)menu_y;
  on_page = 1;
  float first = y;
  if (!pl.sound_only) {
    int known = g_tracks.id[0] && str_eq(g_tracks.id, pl.now.id);
    of = &g_tracks;
    if (known && g_tracks.sound_count) y = row_pick(L_TRACK_SOUND, y, "Audio");
    if (known && g_tracks.sub_count) y = row_pick(L_TRACK_SUB, y, "Subtitles");
    y = around_rows(y);
    y = row_pick(L_QUALITY, y, "Video quality");
    y = row_pick(L_SOUND_RATE, y, "Audio quality");
  }
  y = heading(y, "SOUND"); y = sound_rows(y);
  if (!pl.sound_only) {
    if (g_tracks.sub_count) { y = heading(y, "SUBTITLES"); y = subtitle_rows(y); if (g_set.sub_burn) y = note(y, "The server draws the subtitles now: these change nothing. See Settings.", DIM); }
    y = heading(y, "WHAT IS PLAYED");
    if (g_tracks.video[0]) { fmt(t, sizeof t, "The file: %s; %s", g_tracks.video, g_tracks.sound_count ? g_tracks.sounds[g_tracks.sound_at].about : "no sound"); y = note(y - 14, t, DIM); }
    rate_text(r, sizeof r, quality_now(pl.now.lower).kbit);
    if (pl.film_w > 0) fmt(t, sizeof t, "Sent to the car: H.264 %dx%d, up to %s; MP3 stereo, %d kbps. The unit's decoder shows it.", pl.film_w, pl.film_h, r, SOUND_RATES[g_set.sound_rate]);
    else fmt(t, sizeof t, "Sent to the car: H.264, up to %s; MP3 stereo, %d kbps.", r, SOUND_RATES[g_set.sound_rate]);
    y = note(y - 14, t, DIM);
  }
  most = y + 24 - first - (py + ph - start);
  on_page = 0;
}

/* ---- what a press does ---- */
int options_act(const spot *s)
{
  touched = now;
  switch (s->id) {
  case H_NOTHING: return UI_NOTHING;
  case H_MENU: options_menu(!menu); return UI_NOTHING;
  case H_PICK_CLOSE: list = L_NONE; return UI_NOTHING;
  case H_PICK: { int l = s->a; list = L_NONE; if (s->b >= about(l).count) return UI_NOTHING; return pick(l, s->b); }
  case H_DIGIT:
    if (s->a == 10) typed /= 10;
    else if (s->a < 10) { if (typed < 10000) typed = typed * 10 + s->a; }
    else {
      int v = typed ? typed : g_set.rate;
      if (v < RATE_LEAST || v > RATE_MOST) return UI_NOTHING;
      int same = g_set.quality == QUALITY_COUNT - 1 && g_set.rate == v;
      g_set.rate = v; g_set.quality = QUALITY_COUNT - 1; list = L_NONE; changed();
      return same ? UI_NOTHING : again();
    }
    return UI_NOTHING;
  case H_SET:
    if (s->a >= S_LIST) { options_list(s->a - S_LIST, 0); return UI_NOTHING; }
    if (s->a == S_DRIVE && !g_set.drive_video) { options_list(L_DRIVE_ASK, 0); return UI_NOTHING; }      /* to allow it asks once; to block it does not */
    { int *v = switch_of(s->a); *v = !*v; }
    if (s->a == S_DRIVE) os_log("[settings] video while driving is turned %s", g_set.drive_video ? "on" : "off");
    if (s->a == S_UPDATE) { os_log("[settings] check for updates is turned %s", g_set.update_check ? "on" : "off"); update_start(); }
    changed();
    return UI_NOTHING;
  case H_LESS: case H_MORE: {
    static const struct { int which, *v, step, least, most; } NUMBERS[] = { { S_DELAY, &g_set.delay, 25, -300, 500 }, { S_SUB_DELAY, &g_set.sub_delay, 250, -10000, 10000 }, { S_LIGHT, &g_set.film_light, 10, 0, 100 } };
    for (int i = 0; i < 3; i++) if (NUMBERS[i].which == s->a) {
      int to_ = *NUMBERS[i].v + (s->id == H_MORE ? NUMBERS[i].step : -NUMBERS[i].step);
      if (to_ >= NUMBERS[i].least && to_ <= NUMBERS[i].most) { *NUMBERS[i].v = to_; changed(); }
    }
    return UI_NOTHING;
  }
  default: return -1;
  }
}
