/* hand.c - does what a phone asks for through core/remote.c: "Play on: Senstream" in the Jellyfin app, and its buttons.
 *
 * All of it goes the same way as a finger on the screen, so the rules for a moving car and for the reversing camera are the same: player.c
 * has them. A film begins only while the app is on the screen.
 *
 * The car's buttons are in shell.cpp. Here is what a film adds to them: next and previous held down wind it for as long, faster and faster, as a
 * finger on it does. */
#include "unit.h"
#include "../core/browse.h"
#include "../core/remote.h"

void player_play(const item *items, int count, int at, u32 from);      /* player.c */
void player_tell(ui_player *p);

static remote_command play;                            /* the last PLAY: the window's thread writes it while `loading` is 0, then the loader has it */
static item found[REMOTE_IDS];
static int found_count;
static volatile int loading, loaded, given_up;
static HANDLE wake;

static DWORD loader(void *unused)                      /* what the ids are: the player needs names, lengths and kinds */
{
  http *h = http_new(&given_up);
  (void)unused;
  for (;;) {
    WaitForSingleObject(wake, INFINITE);
    if (!__atomic_load_n(&loading, __ATOMIC_ACQUIRE)) continue;
    int n = !h ? -1 : jelly_items(h, (const char (*)[36])play.ids, play.count, found), k = 0;
    if (h) http_close(h);
    for (int i = 0; i < n; i++) if (found[i].playable) { if (k != i) found[k] = found[i]; k++; }
    found_count = k;
    LOG("[hand] %d asked for, %d can be played", play.count, k);
    __atomic_store_n(&loaded, 1, __ATOMIC_RELEASE);
  }
  return 0;
}
static int minutes(void) { WORD t[8] = { 0 }; GetLocalTime(t); return t[4] * 60 + t[5]; }      /* for "Ends at 21:40" */
void hand_start(void)
{
  ui_clock = minutes;
  wake = CreateEventW(0, 0, 0, 0);
  thread_start("hand", loader, 0, 0, 251);
  remote_start();
}

static void begin(int shown)
{
  loaded = 0;
  int film = found_count && found[0].playable == 1;
  if (!found_count) options_say("This cannot be played here.");
  else if (film && !shown) LOG("[hand] a film only begins while the app is on the screen");
  else {
    for (int i = 0; i < found_count; i++) ui_queue[i] = found[i];
    if (play.sound != REMOTE_NOT_GIVEN && play.sound >= 0) ui_queue[0].pick_sound = play.sound + 1;
    if (play.subs != REMOTE_NOT_GIVEN) ui_queue[0].pick_subs = play.subs < 0 ? -1 : play.subs + 1;
    ui_count = found_count; ui_at = 0; ui_from = play.ms;
    ui_show_player();
    player_play(ui_queue, ui_count, ui_at, ui_from);
  }
  __atomic_store_n(&loading, 0, __ATOMIC_RELEASE);
}

/* ---- the buttons ---- */
#define HELD_MS 500
#define LOST_MS 20000                                  /* a release that has not come by now will not */
static int held, winding;                              /* 1 or -1: next or previous is down over a film */
static u32 held_at;

int hand_key(int side, int down)
{
  static ui_player p;
  if (!side) return 0;
  if (down) {
    player_tell(&p);
    if (p.show == SHOW_NOTHING || p.sound_only || player_stopping()) return 0;
    held = side; winding = 0; held_at = GetTickCount();
    return 1;
  }
  if (held != side) return 0;
  held = 0;
  if (!winding) return 2;
  ui_wind(0, GetTickCount());
  return 1;
}

static void buttons(void)
{
  u32 t = GetTickCount();
  if (held && !winding && t - held_at >= HELD_MS) { winding = ui_wind(held, t); if (winding) LOG("[hand] held: the film is wound"); }
  if (held && t - held_at >= LOST_MS) { LOG("[hand] no release came"); if (winding) ui_wind(0, t); held = 0; }
}

void hand_beat(int shown)                              /* the window's thread, fifty times a second */
{
  static remote_command c;                             /* large */
  remote_on = g_set.remote && login_state == LOGIN_IN;
  if (__atomic_load_n(&loaded, __ATOMIC_ACQUIRE)) begin(shown);
  buttons();
  if (!remote_next(&c)) return;
  int s = player_state;
  switch (c.what) {
  case REMOTE_PLAY:
    if (loading || !c.count) { LOG("[hand] the one before is still being looked up"); break; }
    play = c;
    __atomic_store_n(&loading, 1, __ATOMIC_RELEASE);
    SetEvent(wake);
    break;
  case REMOTE_PAUSE: if (s == PLAYER_PLAYING) player_toggle(); break;
  case REMOTE_UNPAUSE: if (s == PLAYER_PAUSED) player_toggle(); break;
  case REMOTE_TOGGLE: if (s == PLAYER_PLAYING || s == PLAYER_PAUSED) player_toggle(); break;
  case REMOTE_STOP: player_stop(); break;
  case REMOTE_SEEK: if (s != PLAYER_IDLE) player_seek(c.ms); break;
  case REMOTE_NEXT: player_next(); break;
  case REMOTE_PREVIOUS: if (s != PLAYER_IDLE) player_seek(0); break;
  case REMOTE_SOUND_TRACK: case REMOTE_SUB_TRACK:
    if (options_track(c.what == REMOTE_SUB_TRACK, c.index) == UI_PICK) player_pick(ui_pick_sound, ui_pick_subs, ui_from, ui_pick_light);
    break;
  case REMOTE_TEXT: if (shown && s == PLAYER_IDLE) ui_search(c.text); break;
  case REMOTE_MESSAGE: options_say(c.text); break;
  default: break;
  }
}
