/* player.c - plays what the pages ask for: a film or a song from Jellyfin, or a test clip from a USB stick, \UH*\Senstream\*.ts.
 *
 *   [fetch thread]: server or file -> 14 MB, which a car needs: there are tunnels
 *   [reader thread]: -> ts.c -> video.c
 *                         `--> mp3.c -> sound.c, whose clock tells which picture is due */
#include "unit.h"
#include "../core/browse.h"
#include "../core/glow.h"
#include "../core/media.h"
#include "../core/subs.h"
#include "../core/tone.h"

volatile int player_state;
static HANDLE wake;
static volatile int begin, halt;
static const char *volatile text = "";
static char trouble[200];
static volatile int silent;                            /* no sound to go by: the unit's ticks are the clock */
static volatile u32 base_ms, base_tick, last_ms;
static volatile int have_video, have_audio, whole;     /* whole: all of the stream has been read. have_audio: something was handed over to be heard, silence of ours too: see lay */
static int heard, laid;                                /* the reader's. heard: sound has come. laid: what was handed over last is silence that was made here */
static ts demux;
static volatile u32 loading, wanted_sound;             /* ms of sound to have before it begins, or goes on */

/* what is to be played. LOCK_PLAY */
static item list[QUEUE_MOST];
static int list_count, list_at;
static u32 list_from;
static int clip_mode, clip_number;
/* what is being played */
static item cur;
static volatile u32 cur_from, origin;                  /* the film's time at which the stream begins, and the stream's own time there */
static char session[36];
static int who;                                        /* the login it began under: jelly_who */
static volatile int started;
static volatile int blind;                             /* a film goes on without its picture: 1 the app is not on the screen, 2 the car drives */
static volatile int video_gone;                        /* the window's thread has stopped the decoder: the reader begins with it anew */
static int video_on;                                   /* the reader's: the decoder has been given this stream */
static volatile int stay;                              /* it was paused when another track was picked: it stands again when that is there */
static volatile u32 since;                             /* the tick when it began to play, after a start, a seek or a pause */

/* ---- the time ---- */
static u32 sound_next; static int sound_rate;          /* when the sound ends that has come, for its last bit */
static u32 stream_ms(void)
{
  if (!silent) return have_audio ? sound_ms() : base_ms;
  return player_state == PLAYER_PLAYING ? base_ms + (GetTickCount() - base_tick) : base_ms;
}
u32 player_ms(void) { return stream_ms() - (silent ? 0 : (u32)g_set.delay); }
static u32 film_ms(void)
{
  int d = started ? (int)(stream_ms() - origin) : 0;
  return cur_from + (d > 0 ? (u32)d : 0);
}
static void to_silence(const char *why)
{
  if (silent) return;
  u32 at = stream_ms();
  LOG("[player] %s", why);
  base_ms = at; base_tick = GetTickCount(); silent = 1;
}

/* ---- fetching ---- */
#define PIPE (14u << 20)                               /* over a minute at 1.5 Mbps */
static u8 *pipe;
static u32 pipe_size;                                  /* PIPE, or less where the unit does not give that much */
static volatile u32 pipe_in, pipe_out;                 /* counted in bytes, round past 4 GB in a long film */
static u32 in_at, out_at;                              /* where in the pipe that is */
static volatile int fetching, quit;
static volatile int pipe_end;                          /* 1: that was all, 2: broken off */
static wchar_t path[420];

static void pour(const u8 *p, u32 k)
{
  while (k && !quit) {
    u32 room = pipe_size - (pipe_in - pipe_out), m = k < room ? k : room;
    if (!m) { Sleep(20); continue; }
    if (m > pipe_size - in_at) m = pipe_size - in_at;
    copy_fast(pipe + in_at, p, m);
    in_at = (in_at + m) % pipe_size;
    __atomic_store_n(&pipe_in, pipe_in + m, __ATOMIC_RELEASE);
    p += m; k -= m;
  }
}
static const char NO_TEXT[] = "The subtitles could not be loaded.";
static volatile u32 no_subs_at;                        /* when it was said: it goes after a while, it is over the film */
/* ---- subtitles as text: one file for the whole film, on a connection and a thread of their own, so the film does not wait for it ---- */
static volatile int subs_wanted = -1, subs_turn, subs_stop;      /* the stream's index; goes up with every wish */
static char subs_of[36];                               /* the film, with LOCK_PLAY */
static int subs_have = -1; static char subs_have_of[36];      /* what subs.c holds */
static void want_subs(int index)                       /* -1: none */
{
  os_lock(LOCK_PLAY);
  if (index != subs_wanted || !str_eq(subs_of, cur.id)) { subs_wanted = index; str_copy(subs_of, sizeof subs_of, cur.id); subs_stop = 1; subs_turn++; }
  os_unlock(LOCK_PLAY);
}
static void subs_thread(void *unused)
{
  http *h = http_new(&subs_stop);
  int done = 0;
  (void)unused;
  while (h) {
    static item of;                                    /* only its id */
    char where[160], auth[400];
    server s;
    os_lock(LOCK_PLAY);
    int turn = subs_turn, index = subs_wanted;
    str_copy(of.id, sizeof of.id, subs_of); subs_stop = 0;
    os_unlock(LOCK_PLAY);
    if (turn == done) { Sleep(50); continue; }
    if (index == subs_have && str_eq(of.id, subs_have_of)) { done = turn; continue; }      /* off and on again */
    subs_clear(); subs_have = -1;
    if (index < 0 || !of.id[0]) { done = turn; continue; }
    u32 n = 0, t = GetTickCount();
    int status = -1, tries = 0, cues = 0;
    u8 *file = 0;
    while (turn == subs_turn && tries++ < 4) {         /* the server may have to take them out of the film first: that can last */
      if (!jelly_login(&s, auth, sizeof auth)) break;
      jelly_subs(where, sizeof where, &of, index);
      file = http_all(h, &s, "GET", where, auth, 0, 4u << 20, &n, &status);
      if (file || status == 404) break;
      for (int i = 0; i < 20 * tries && turn == subs_turn; i++) Sleep(100);
    }
    http_close(h);
    if (file && turn == subs_turn) { cues = subs_load((const char *)file, n); subs_have = index; str_copy(subs_have_of, sizeof subs_have_of, of.id); }
    os_free(file);
    if (turn != subs_turn) continue;
    done = turn;
    LOG("[player] subtitles %d: %u bytes, %d lines, after %u ms (%d)", index, n, cues, GetTickCount() - t, status);
    os_lock(LOCK_PLAY);                                /* not over what is said for another reason, nor when the film is gone */
    if (!cues && player_state != PLAYER_IDLE && !halt && !text[0] && str_eq(of.id, cur.id)) { no_subs_at = GetTickCount(); text = NO_TEXT; }
    os_unlock(LOCK_PLAY);
  }
}

static volatile u32 silent_most;                       /* ms: the longest wait for the link, since the last line about it */
static const char NO_SUBS[] = "The server could not add the subtitles, so they are off.";
static int fetch_film(http *h)                         /* gives pipe_end */
{
  static u8 piece[16384];
  static char where[1300];
  char auth[400];
  server s;
  if (!jelly_login(&s, auth, sizeof auth)) return 2;
  int beside;
  if (!jelly_stream(h, &cur, cur_from, session, where, sizeof where, &beside)) { str_copy(trouble, sizeof trouble, http_error(h)); return 2; }
  want_subs(beside);
  int status = http_ask(h, &s, "GET", where, auth, 0), r = 0;
  if (status == 500 && cur.pick_subs >= 0 && str_find(where, "subtitleStreamIndex=") >= 0) {      /* its ffmpeg may not draw subtitles (no libass): without them, then */
    LOG("[player] the server cannot give it with subtitles drawn in; without them");
    http_close(h);
    cur.pick_subs = -1;
    os_lock(LOCK_PLAY); if (str_eq(list[list_at].id, cur.id)) list[list_at].pick_subs = -1; os_unlock(LOCK_PLAY);      /* a seek or a new try does not ask again */
    no_subs_at = GetTickCount(); text = NO_SUBS;
    return fetch_film(h);
  }
  if (status != 200) {
    if (status < 0) str_copy(trouble, sizeof trouble, http_error(h)); else fmt(trouble, sizeof trouble, "The server returned an error (%d).", status);
    LOG("[player] the stream does not come: %d", status);
    http_close(h);
    return 2;
  }
  /* a connection that is silent (-2) is given up after 25 s, but not while there is still something to play: it may come back */
  for (u32 heard = GetTickCount(); !quit; ) {
    r = http_read(h, piece, sizeof piece, 1000);
    if (r > 0) { if (GetTickCount() - heard > silent_most) silent_most = GetTickCount() - heard; pour(piece, (u32)r); heard = GetTickCount(); }
    else if (r != -2 || (GetTickCount() - heard >= 25000 && pipe_in == __atomic_load_n(&pipe_out, __ATOMIC_ACQUIRE))) break;
  }
  http_close(h);                                       /* what has not been read is not wanted any more */
  if (r < 0 && !quit) { LOG("[player] the connection is lost: %d", r); str_copy(trouble, sizeof trouble, "The connection to the server was lost."); }
  return r ? 2 : 1;
}
static int fetch_clip(void)
{
  static u8 piece[32768];
  DWORD k = 0;
  HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (f == INVALID_HANDLE_VALUE) return 2;
  while (!quit && ReadFile(f, piece, sizeof piece, &k, 0) && k) pour(piece, k);
  CloseHandle(f);
  return 1;
}
static void fetcher(void *unused)
{
  http *h = http_new(&quit);
  (void)unused;
  for (;;) {
    if (!fetching) { Sleep(20); continue; }
    if (path[0]) want_subs(-1);                        /* a clip has none, and those of the film before are not for it */
    pipe_end = h ? path[0] ? fetch_clip() : fetch_film(h) : 2;
    __atomic_store_n(&fetching, 0, __ATOMIC_RELEASE);
  }
}

/* ---- the reader thread ---- */
static void tell_server(int what)
{
  static u32 told;
  if (!cur.id[0] || (what == REPORT_PROGRESS && GetTickCount() - told < 10000)) return;
  told = GetTickCount();
  jelly_report(what, &cur, session, film_ms(), player_state == PLAYER_PAUSED, who);
}
/* The sound of a film may begin seconds after its picture, have gaps, or end before it. When there is no room for more pictures and no sound has
 * come, silence is laid in its place. So the sound stays the clock, and what comes later is heard at its time. */
static u32 put_to;                                     /* the time at the end of what was handed over */
static int lay_one(int ms, int rate)                   /* 0: no room now */
{
  static const short still[2 * 48 * 20];
  if (!sound_put(still, rate * ms / 1000, 2, rate, put_to)) return 0;
  put_to += (u32)ms; have_audio = laid = 1;
  return 1;
}
static void lay(void)
{
  enum { AHEAD = 500 };
  if (silent || cur.playable == 2 || demux.audio.pid < 0) return;      /* a stream that tells of no sound: see to_silence */
  if (have_audio && ((!laid && sound_waiting() > 60) || (int)(last_ms + 60 - put_to) < 20)) return;
  if (!laid) LOG(heard ? "[player] no sound comes for now: silence until it goes on" : "[player] the sound has not begun: silence until it does");
  if (!have_audio) put_to = origin;
  while (!halt && (int)(last_ms + 60 - put_to) >= 20 && sound_waiting() < AHEAD && lay_one(20, sound_rate)) ;
}
/* called whenever the reader waits or has read something: is there enough to begin, or to go on? stuck 1: there is no room for more
 * pictures, so sound that has not come by now is not coming soon; 2: none for more sound */
static void detail(void);
static void ready_yet(int stuck)
{
  detail();
  if (started) tell_server(REPORT_PROGRESS);
  if (stuck == 1 && have_video) lay();
  if (player_state != PLAYER_LOADING || halt || !(have_video || have_audio)) return;
  u32 t = GetTickCount() - loading;
  int pictures = blind || video_ready() >= 4 || video_state != VIDEO_FINE || !have_video, sound = have_audio ? sound_waiting() >= (laid ? 300 : wanted_sound) : stuck;
  if (!(pictures && sound) && !whole && !(stuck && t >= 8000)) return;
  LOG("[player] begins after %u ms: %d pictures and %u ms of sound are ready, %u kB behind them", t, video_ready(), sound_waiting(), (pipe_in - pipe_out) >> 10);
  int stand = stay;
  if (!have_audio) to_silence("there is no sound in it"); else if (!silent && !stand) sound_play(1);
  if (text != NO_SUBS && text != NO_TEXT) text = "";                      /* that one stays its while */
  base_tick = GetTickCount();
  if (!started) since = base_tick;
  player_state = stand ? PLAYER_PAUSED : PLAYER_PLAYING;
  stay = 0;                                            /* after the state: backing() reads both */
  if (!started) { started = 1; tell_server(REPORT_START); }
}

static u32 came;                                       /* pictures of the stream, for the detailed log */
static void on_video(void *ctx, const u8 *p, u32 k, u32 ms)
{
  int w, h, key = h264_size(p, k, &w, &h);
  (void)ctx;
  if (halt || (!have_video && !key)) return;
  came++;
  if (!have_video) { if (!have_audio) origin = base_ms = ms; have_video = 1; video_on = 0; }
  if ((int)(ms - last_ms) > 0) last_ms = ms;
  if (video_gone) { video_gone = 0; video_on = 0; }
  if (blind) { video_on = 0; ready_yet(0); return; }   /* only its sound is wanted */
  if (!video_on) {
    if (!key) return;
    video_start(w, h); video_on = 1;
    if (blind) { video_stop(); video_on = 0; return; }      /* meanwhile */
  }
  while (!halt && !blind && !video_push(p, k, ms, key)) { ready_yet(1); Sleep(10); }
}
static void on_sound(void *ctx, const float *s, int frames, int channels, int rate, u32 ms)
{
  static short made[(1152 + TONE_BLOCK) * 2];
  static char last[36];                                /* the film or song whose loudness tone.c knows */
  (void)ctx;
  if (!heard) {
    LOG("[player] sound: %d Hz, %d channels", rate, channels);
    if (!have_video) origin = ms;
    heard = 1;
    g_gain = cur.playable == 2 ? cur.gain : 0; options_tone();
    tone_start(rate, cur.id[0] && str_eq(cur.id, last)); str_copy(last, sizeof last, cur.id);
  }
  sound_next = ms + (u32)frames * 1000u / (u32)rate; sound_rate = rate;
  frames = tone_run(s, frames, channels, made);
  ms -= (u32)(TONE_DELAY - TONE_BLOCK) * 1000u / (u32)rate;      /* what comes out went in a little before */
  if (!frames) return;
  u32 end = ms + (u32)frames * 1000u / (u32)rate;
  /* it begins after the picture does: silence from the start of the film, or the first pictures would be late for its clock */
  if (!have_audio && have_video && (int)(ms - origin) > 40) { put_to = origin; have_audio = laid = 1; }
  if (laid || (have_audio && (int)(ms - put_to) > 40)) {      /* it goes on where the silence ends, and what the silence has covered is over */
    if (laid && (int)(end - put_to) <= 0) return;
    for (int gap; !halt && !silent && (gap = (int)(ms - put_to)) > 0 && gap < 60000; ) if (!lay_one(gap < 20 ? gap : 20, rate)) { ready_yet(2); Sleep(10); }
    LOG("[player] the sound goes on at %u ms, the film is at %u ms", ms, stream_ms());
  }
  while (!halt && !silent && !sound_put(made, frames, 2, rate, ms)) { ready_yet(2); Sleep(10); }
  have_audio = 1; laid = 0; put_to = end;
}
static void on_audio(void *ctx, const u8 *p, u32 k, u32 ms) { (void)ctx; if (!halt) mp3_push(p, k, ms); }

/* the n-th clip by name on the first stick that has any; 0: there is none */
static int find_clip(int which)
{
  static wchar_t names[32][64];
  WIN32_FIND_DATAW s, f;
  wchar_t w[340];
  int count = 0;
  HANDLE h = FindFirstFileW(L"\\UH*", &s);
  if (h == INVALID_HANDLE_VALUE) { LOG("[player] no USB stick"); return 0; }
  do {
    wsprintfW(w, L"\\%s\\" APP_FOLDER L"\\*.ts", s.cFileName);
    HANDLE k = FindFirstFileW(w, &f);
    if (k == INVALID_HANDLE_VALUE) continue;
    do {
      if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || f.cFileName[0] == '.' || ihu_wcslen(f.cFileName) > 63 || count == 32) continue;      /* "._name" is what a Mac adds */
      int at = count++;
      for (; at > 0; at--) {                           /* into its place in the alphabet */
        const wchar_t *a = names[at - 1], *b = f.cFileName;
        while (*a && *a == *b) a++, b++;
        if (*a <= *b) break;
        memcpy(names[at], names[at - 1], sizeof names[at]);
      }
      memcpy(names[at], f.cFileName, (ihu_wcslen(f.cFileName) + 1) * 2);
    } while (FindNextFileW(k, &f));
    FindClose(k);
    if (count) break;
  } while (FindNextFileW(h, &s));
  FindClose(h);
  if (!count) { LOG("[player] no clip on the stick"); return 0; }
  LOG("[player] clip %d of %d", which % count + 1, count);  /* not its name: others can read the log */
  wsprintfW(path, L"\\%s\\" APP_FOLDER L"\\%s", s.cFileName, names[which % count]);
  return 1;
}

static u32 tell_at, tell_got;                          /* the last time, for the speed */
static void tell(void)
{
  u32 shown, skipped, now = GetTickCount(), in = pipe_in;
  video_counts(&shown, &skipped);
  LOG("[player] at %u ms: %u pictures decoded in time, %u left out as too late, %d waiting, %u ms of sound waiting, %u kB fetched ahead, %u kB/s came", stream_ms(), shown, skipped, video_ready(), sound_waiting(), (pipe_in - pipe_out) >> 10,
      (in - tell_got) / (now - tell_at ? now - tell_at : 1));
  tell_at = now; tell_got = in;
  tone_now t;
  tone_tell(&t);                                       /* tenths of a dB */
  LOG("[tone] loudness %d, gain %d, the limiter took up to %d; %u samples came above full scale; %d whistles taken out (%d, %d, %d Hz)", t.loudness, t.gain, t.limit, t.over, t.notches, t.notch[0], t.notch[1], t.notch[2]);
}

/* "Detailed log": once a second, what has happened to the pictures since the last such line, and what is waiting */
static void detail(void)
{
  static u32 at, was_came, was_decoded, was_drawn, was_out;
  u32 now = GetTickCount(), decoded, out, drawn = video_drawn();
  if (!g_set.detail || now - at < 1000) return;
  at = now;
  video_counts(&decoded, &out);
  /* a count that has begun anew (another stream) counts from 0 */
  LOG("[detail] pictures: %u came, %u decoded, %u drawn, %u left out; %d waiting, %u ms of sound waiting, %u kB ahead; the link was silent for %u ms at most", came - was_came,
      decoded >= was_decoded ? decoded - was_decoded : decoded, drawn >= was_drawn ? drawn - was_drawn : drawn, out >= was_out ? out - was_out : out, video_ready(), sound_waiting(), (pipe_in - pipe_out) >> 10, silent_most);
  was_came = came; was_decoded = decoded; was_drawn = drawn; was_out = out; silent_most = 0;
}

enum { WENT_STOPPED, WENT_ENDED, WENT_BROKEN, WENT_NOTHING };
static int play(void)
{
  static u8 video[TS_VIDEO_MOST], audio[TS_AUDIO_MOST], piece[188 * 170];
  u32 told = GetTickCount(), total = 0;
  int song = cur.playable == 2, first = 1;
  u8 r[16];
  text = ""; trouble[0] = 0;
  loading = GetTickCount(); wanted_sound = 300;
  have_video = have_audio = heard = laid = whole = silent = started = 0; base_ms = last_ms = origin = sound_next = 0; sound_rate = 48000;
  for (u32 t = GetTickCount(); sound_state != SOUND_IDLE && GetTickCount() - t < 1000; ) Sleep(10);      /* the last one's end */
  sound_flush();
  if (!pipe) {
    for (pipe_size = PIPE; !(pipe = ihu_alloc(pipe_size)) && pipe_size > 4u << 20; ) pipe_size /= 2;
    if (!pipe) { text = "Not enough memory to play this."; return WENT_NOTHING; }
    if (pipe_size < PIPE) LOG("[player] the unit gives only %u kB to fetch ahead into, not %u", pipe_size >> 10, PIPE >> 10);
  }
  unlike(r, sizeof r);
  for (int i = 0; i < 16; i++) fmt(session + 2 * i, 3, "%02x", (u32)r[i]);
  who = jelly_who();
  glow_new(cur.id);
  pipe_in = pipe_out = in_at = out_at = 0; pipe_end = 0; quit = 0;
  tell_at = GetTickCount(); tell_got = 0;
  __atomic_store_n(&fetching, 1, __ATOMIC_RELEASE);
  ts_start(&demux, video, audio, on_video, on_audio, 0);
  mp3_start(on_sound, 0);
  while (!halt) {
    int end = pipe_end;                                /* before looking whether there is more */
    u32 k = __atomic_load_n(&pipe_in, __ATOMIC_ACQUIRE) - pipe_out;
    if (!k) { if (end) break; ready_yet(0); Sleep(10); continue; }
    if (k > sizeof piece) k = sizeof piece;
    if (k > pipe_size - out_at) k = pipe_size - out_at;
    copy_fast(piece, pipe + out_at, k);
    out_at = (out_at + k) % pipe_size;
    __atomic_store_n(&pipe_out, pipe_out + k, __ATOMIC_RELEASE);
    total += k;
    if (!song) ts_push(&demux, piece, k); else if (first) mp3_push(piece, k, 0); else mp3_more(piece, k);
    first = 0;
    ready_yet(0);
    if (GetTickCount() - told > 10000) { told = GetTickCount(); tell(); }
  }
  if (!halt) { ts_end(&demux); mp3_end(); if (heard) { static const float still[2 * TONE_DELAY]; on_sound(0, still, TONE_DELAY, 2, sound_rate, sound_next); } }      /* what tone.c still holds */
  whole = 1;
  LOG("[player] %u kB read%s", total >> 10, halt ? ", stopped" : pipe_end == 2 ? ", broken off" : ", to the end");
  int went = halt ? WENT_STOPPED : pipe_end == 2 ? WENT_BROKEN : WENT_ENDED;
  /* A server whose transcoder stops closes the stream as if that were all of it. What has come tells: less than the film's length, with
   * a margin of a tenth and at most 90 s for a length that is a little off, is a stream broken off, and nothing was watched to its end */
  if (went == WENT_ENDED && cur.id[0] && cur.length && (have_video || have_audio || !total)) {
    u32 last = have_video && (!have_audio || (int)(last_ms - sound_next) > 0) ? last_ms : sound_next;
    u32 got = cur_from + ((have_video || have_audio) && (int)(last - origin) > 0 ? last - origin : 0), margin = cur.length / 10 < 90000 ? cur.length / 10 : 90000;
    if (got + margin < cur.length) {
      LOG("[player] the server ended the stream early: at %u ms of %u", got, cur.length);
      str_copy(trouble, sizeof trouble, "The server ended the stream early.");
      went = WENT_BROKEN;
    }
  }
  if (!have_video && !have_audio && went == WENT_ENDED) { text = "Playback failed because the media is not supported."; LOGE("[player] neither H.264 nor MP3 in it, %u bytes unusable", demux.lost); went = WENT_NOTHING; }
  while (!halt && (have_video || have_audio)) {        /* what is still on its way */
    ready_yet(1);
    if (player_state == PLAYER_PLAYING && (silent ? (int)(stream_ms() - last_ms) > 200 : !sound_waiting())) { Sleep(300); break; }
    Sleep(20);
  }
  if (halt) went = WENT_STOPPED;
  tell();
  u32 at = film_ms();
  if (started) { if (went == WENT_ENDED && cur.length) at = cur.length; jelly_report(REPORT_STOP, &cur, session, at, 0, who); }
  quit = 1;
  sound_play(0);
  video_stop();
  while (__atomic_load_n(&fetching, __ATOMIC_ACQUIRE)) Sleep(10);
  if (started && went != WENT_ENDED) { cur_from = at; started = 0; }      /* to go on from there. The stream's own time is in it now, and counts no more */
  return went;
}

static int next_one(void)                              /* what comes by itself: the album's next song, the series' next episode */
{
  static http *h;
  static item n;
  int found = 0;
  os_lock(LOCK_PLAY);
  if (!begin && list_at + 1 < list_count) { list_at++; list_from = 0; found = 1; }
  os_unlock(LOCK_PLAY);
  if (found || !g_set.autoplay || cur.type != T_EPISODE) return found;
  if (!h) h = http_new(&halt);
  found = h && jelly_next(h, &cur, &n);
  if (h) http_close(h);
  os_lock(LOCK_PLAY);
  if (found && !begin && !halt) { list[0] = n; list_count = 1; list_at = 0; list_from = 0; } else found = 0;
  os_unlock(LOCK_PLAY);
  LOG("[player] another episode: %d", found);
  return found;
}

static DWORD reader(void *unused)
{
  int tries = 0, again = 0;
  (void)unused;
  touch_stack(20);                                     /* minimp3 wants 16 kB at once */
  for (;;) {
    if (!again) { WaitForSingleObject(wake, 250); tries = 0; }
    os_lock(LOCK_PLAY);
    int wanted = begin || again;
    if (!wanted && player_state == PLAYER_LOADING) player_state = PLAYER_IDLE;      /* stopped before it had begun */
    os_unlock(LOCK_PLAY);
    if (!wanted) continue;
    again = 0;
    os_lock(LOCK_PLAY);
    begin = 0; halt = 0;
    player_state = PLAYER_LOADING;
    if (clip_mode) { memset(&cur, 0, sizeof cur); str_copy(cur.name, sizeof cur.name, "Test clip"); cur.playable = 1; cur_from = 0; }
    else { cur = list[list_at]; cur_from = list_from; }
    os_unlock(LOCK_PLAY);
    static char last[36];
    if (!str_eq(cur.id, last)) { jelly_refused = 0; str_copy(last, sizeof last, cur.id); }      /* another film: the decoder may be free by now */
    path[0] = 0;
    if (clip_mode && !find_clip(clip_number)) { text = "No test clip found. Put .ts files in a folder called Senstream on a USB stick, then press play."; player_state = PLAYER_IDLE; continue; }
    u32 from = cur_from;
    static const char *const TYPES[T_OTHER + 1] = { "film", "series", "season", "episode", "album", "artist", "song", "folder", "playlist", "other" };
    LOG("[player] play: %s, from %u ms of %u, number %d of %d, try %d", clip_mode ? "test clip" : TYPES[cur.type], cur_from, cur.length, clip_mode ? 1 : list_at + 1, clip_mode ? 1 : list_count, tries + 1);
    if (clip_mode || cur.playable != 2) LOG("[player] a film starts, the car %s; video while driving is %s", car_moving ? "moves" : "does not move", g_set.drive_video ? "allowed" : "blocked");      /* also the next episode by itself */
    int went = play();
    if (begin) { again = 1; tries = 0; continue; }     /* something else is wanted already */
    if (went == WENT_ENDED && clip_mode) clip_number++;
    if (went == WENT_ENDED && !clip_mode && next_one()) { player_state = PLAYER_LOADING; again = 1; tries = 0; continue; }
    if (went == WENT_BROKEN && !clip_mode && !begin) {
      if (cur_from - from > 20000) tries = 0;
      if (++tries <= 6) {
        LOG("[player] try %d to go on", tries);
        os_lock(LOCK_PLAY); if (!begin) list_from = cur_from; os_unlock(LOCK_PLAY);
        player_state = PLAYER_LOADING;
        if (tries > 1) text = trouble;
        for (int i = 0; i < 30 * tries && !halt; i++) Sleep(100);
        if (!halt || begin) { again = 1; continue; }
      } else text = trouble;
    }
    os_lock(LOCK_PLAY); if (!begin) list_from = went == WENT_ENDED ? 0 : cur_from; os_unlock(LOCK_PLAY);
    if (!begin) player_state = PLAYER_IDLE;
  }
  return 0;
}

/* ---- the window's thread ---- */
static const char NO_PICTURE[] = "The picture is off while driving. The sound goes on.";
static const char BUSY[] = "The hardware video decoder is busy. This film plays with a lower quality.";
enum { STILL_MS = 10000 };                             /* so long without a break the car stands before a hidden picture comes back */
static const char PARKED[] = "Video is only available while parked.", HELD[] = "The app closed unexpectedly the last time a video started. Press play to try again.";
static int film(void) { return clip_mode || list[list_at].playable != 2; }
static int held_back(void) { return film() && car_moving && !g_set.drive_video; }      /* only while parked, unless the setting says otherwise */
static void go(int fresh)                              /* with LOCK_PLAY. fresh 0: what plays already, from another place or with other tracks */
{
  if (held_back() && (fresh || player_state == PLAYER_IDLE)) { text = PARKED; if (player_state != PLAYER_IDLE) halt = 1; return; }
  if (film() && video_state == VIDEO_HELD) { text = HELD; if (player_state != PLAYER_IDLE) halt = 1; return; }
  text = "";
  stay = 0;
  if (fresh) jelly_refused = 0;                        /* the same film picked again: try the video plane again */
  begin = 1; halt = 1;                                 /* ends what is playing; the reader takes halt back when it begins */
  player_state = PLAYER_LOADING;
  SetEvent(wake);
}
void player_play(const item *items, int count, int at, u32 from)
{
  os_lock(LOCK_PLAY);
  memcpy(list, items, (size_t)count * sizeof *list);
  list_count = count; list_at = at; list_from = from; clip_mode = 0;
  go(1);
  os_unlock(LOCK_PLAY);
}
void player_clip(void) { os_lock(LOCK_PLAY); clip_mode = 1; go(1); os_unlock(LOCK_PLAY); }
void player_seek(u32 ms) { os_lock(LOCK_PLAY); if (!clip_mode && list_count) { list_from = ms; go(0); } os_unlock(LOCK_PLAY); }
void player_pick(int sound, int subs, u32 ms, int light)
{
  os_lock(LOCK_PLAY);
  int here = !clip_mode && list_count, same = here && light && started && !begin && str_eq(cur.id, list[list_at].id);
  if (here && sound != UI_PICK_SAME) { list[list_at].pick_sound = sound; list[list_at].pick_subs = subs; }
  if (same) { cur.pick_sound = sound; cur.pick_subs = subs; }
  else if (here) { int paused = player_state == PLAYER_PAUSED || (player_state == PLAYER_LOADING && stay); list_from = ms; go(0); stay = paused && begin; }      /* also while what was paused is being fetched */
  os_unlock(LOCK_PLAY);
  if (same) want_subs(subs > 0 ? subs - 1 : -1);       /* the film goes on */
}
void player_next(void) { os_lock(LOCK_PLAY); if (!clip_mode && list_at + 1 < list_count) { list_at++; list_from = 0; go(0); } os_unlock(LOCK_PLAY); }
void player_prev(void)
{
  os_lock(LOCK_PLAY);
  if (!clip_mode && list_count) {
    u32 at = started && !begin && str_eq(cur.id, list[list_at].id) ? film_ms() : list_from;
    if (at <= 5000 && list_at) list_at--;
    list_from = 0; go(0);
  }
  os_unlock(LOCK_PLAY);
}

static int for_camera;                                 /* the pause is from backing(), and nobody has pressed anything since */
void player_toggle(void)
{
  for_camera = 0;
  if (player_state == PLAYER_PLAYING) {
    base_ms = stream_ms();
    player_state = PLAYER_PAUSED;
    sound_play(0);
    LOG("[player] paused");
  } else if (player_state == PLAYER_PAUSED) {
    LOG("[player] goes on");
    text = "";
    base_tick = since = GetTickCount();
    if (!silent) sound_play(1);
    player_state = PLAYER_PLAYING;
  } else if (held_back()) text = PARKED;
  else if (player_state == PLAYER_IDLE) {
    os_lock(LOCK_PLAY);
    if (video_state == VIDEO_HELD) video_dare();
    if (clip_mode || list_count) go(1);
    os_unlock(LOCK_PLAY);
  }
}

void player_stop(void)
{
  os_lock(LOCK_PLAY);
  if (player_state != PLAYER_IDLE) LOG("[player] stopped");
  begin = 0; halt = 1;                                 /* the reader sees it, also when it has not begun yet, and ends everything */
  text = "";
  os_unlock(LOCK_PLAY);
}
int player_stopping(void) { return halt && !begin && player_state != PLAYER_IDLE; }
/* A film whose picture nobody may or can see goes on as sound, and the decoder, which is the car's too, is given back. When the picture is wanted
 * again the film is fetched anew from that moment: the next whole picture of the stream can be ten seconds away */
static void set_blind(int why, int on)
{
  int was = blind, is = on ? was | why : was & ~why;
  if (is == was) return;
  blind = is;
  int plays = film() && player_state != PLAYER_IDLE && !halt;
  if (!was && film()) { video_stop(); video_gone = 1; }      /* also while it is being ended or begun: no picture of it may be left */
  if (!was && plays) LOG("[player] the film goes on without its picture (%d)", is);
  if (is || !plays) return;
  LOG("[player] the picture is wanted again");
  if (!clip_mode && !begin) player_pick(UI_PICK_SAME, UI_PICK_SAME, started ? film_ms() : list_from, 0);
}
void player_hidden(void) { if (film() && !g_set.background) player_stop(); set_blind(1, 1); }      /* music goes on in any case */
void player_shown(void) { set_blind(1, 0); }

/* it has run dry. With the quality on Automatic a film that does so twice within three minutes goes on from there at the lower step; 1: it does.
 * What runs out within ten seconds of a start, a seek or a pause does not count: little was ready then */
static int step_down(void)
{
  int down = 0;
  u32 t = GetTickCount();
  os_lock(LOCK_PLAY);
  item *i = &list[list_at];
  if (g_set.quality == QUALITY_AUTO && !clip_mode && film() && !i->lower && !halt && str_eq(i->id, cur.id) && t - since >= 10000) {
    down = i->dry && t - i->dry <= 180000;
    if (down) { LOG("[player] ran dry twice within %u s: automatic quality goes down to 700 kbps", (t - i->dry) / 1000); i->lower = 1; list_from = film_ms(); go(0); }
    i->dry = t | 1;
  }
  os_unlock(LOCK_PLAY);
  return down;
}

/* the reversing camera is up: what plays behind it waits, and goes on by itself, unless play or pause was pressed meanwhile */
static void backing(void)
{
  static int seen;                                     /* the car_covered that was dealt with */
  int c = car_covered;
  if (player_state != PLAYER_PAUSED && player_state != PLAYER_LOADING) for_camera = 0;      /* fetched anew under the camera, after it went on without its picture */
  if (c && c != seen && player_state == PLAYER_PLAYING) {
    seen = c;
    if (g_set.backing != BACKING_ALL && (g_set.backing == BACKING_NONE || !film())) return;
    player_toggle();
    text = "Paused while backing.";
    for_camera = 1;
  }
  if (!c && for_camera) {
    if (player_state == PLAYER_LOADING) { if (stay) LOG("[player] the camera is gone: what is being fetched plays"); stay = 0; }      /* not paused yet */
    else { for_camera = 0; if (silent || sound_ours()) { LOG("[player] the camera is gone"); player_toggle(); } }      /* another source may have taken the sound */
  }
}

void player_beat(void)
{
  static const char *said = "";
  if ((text == NO_SUBS || text == NO_TEXT) && GetTickCount() - no_subs_at > 8000) text = "";
  if (text != said) { said = text; if (said[0]) LOG("[player] the screen says: %s", said); }
  static u32 dry;
  if (held_back() && player_state != PLAYER_IDLE && !halt && silent) { player_stop(); text = PARKED; }      /* a film without sound: nothing would be left of it */
  /* the picture goes at once and comes back only after a real stop: at each short one the sound would break and the stream begin again */
  static u32 still_at;                                 /* since when the car stands; 0: it moves */
  u32 t = GetTickCount();
  still_at = car_moving ? 0 : still_at ? still_at : t | 1;
  int hide = held_back() || ((blind & 2) && player_state != PLAYER_IDLE && film() && !g_set.drive_video && (int)(t - still_at) < STILL_MS);
  set_blind(2, hide);
  /* the car has the video plane: the stream that was asked for may be too large for the processor, so ask again (quality_now) */
  if (jelly_refused == 1 && !clip_mode && player_state != PLAYER_IDLE && !begin && !halt) {
    jelly_refused = 2;
    options_say(BUSY);
    player_pick(UI_PICK_SAME, UI_PICK_SAME, started && str_eq(cur.id, list[list_at].id) ? film_ms() : list_from, 0);
  }
  backing();
  if (player_state != PLAYER_PLAYING) { dry = 0; return; }
  if (sound_state == SOUND_REFUSED && !silent) {
    if (film()) { to_silence("no sound: the ticks are the clock now"); sound_play(0); text = "No sound: the car has given it to another app. The app opened last gets it. Settings, Close Senstream, then open it again."; }
    else { player_toggle(); text = "The car is not allowing audio right now."; }
  }
  if (sound_state == SOUND_TAKEN) { player_toggle(); text = "Paused because another source is playing."; }
  if (video_state == VIDEO_BROKEN && have_video) text = "Playback failed due to an error decoding the media.";
  /* the stream does not keep up: wait until there is more of it */
  if (silent || whole || !have_audio || sound_state != SOUND_ON || sound_waiting()) { dry = 0; return; }
  if (!dry) dry = GetTickCount() | 1;
  if ((int)(GetTickCount() - dry) < 250) return;       /* signed: with its | 1 it may be a ms ahead */
  LOG("[player] nothing left to play, waiting for more");
  dry = 0;
  if (step_down()) return;
  loading = GetTickCount(); wanted_sound = 2000;
  player_state = PLAYER_LOADING;
  sound_play(0);
}

void player_tell(ui_player *p)                         /* for the screen */
{
  static u32 shown_at;
  int s = player_state;
  os_lock(LOCK_PLAY);
  p->text = text[0] || !(blind & 2) || s == PLAYER_IDLE ? text : NO_PICTURE;
  p->show = s == PLAYER_PLAYING ? SHOW_PAUSE : s == PLAYER_PAUSED ? SHOW_PLAY : s == PLAYER_LOADING && !(halt && !begin) ? SHOW_BUSY : text[0] ? SHOW_PLAY : SHOW_NOTHING;
  p->active = s != PLAYER_IDLE;
  if (begin || !clip_mode) p->now = list[list_at];
  if (clip_mode) { memset(&p->now, 0, sizeof p->now); str_copy(p->now.name, sizeof p->now.name, "Test clip"); p->now.playable = 1; }
  p->sound_only = p->now.playable == 2;
  p->length = p->now.length;
  p->next = !clip_mode && list_at + 1 < list_count;
  if (started && !begin && s != PLAYER_IDLE && str_eq(cur.id, p->now.id)) shown_at = film_ms(); else shown_at = clip_mode ? 0 : list_from;
  p->at = shown_at;
  os_unlock(LOCK_PLAY);
}

int player_item(item *i)                               /* what is loading, playing or paused, for the driver display, from any thread. 0: nothing, or it is being stopped */
{
  os_lock(LOCK_PLAY);
  int any = player_state != PLAYER_IDLE && (begin || !halt);
  if (any && !clip_mode) *i = list[list_at];
  if (any && clip_mode) { memset(i, 0, sizeof *i); str_copy(i->name, sizeof i->name, "Test clip"); i->type = T_OTHER; }
  os_unlock(LOCK_PLAY);
  return any;
}

void player_start(void)
{
  wake = CreateEventW(0, 0, 0, 0);
  thread_start("player", reader, 0, 256 * 1024, 249);
  os_thread("fetch", fetcher, 0);
  os_thread("subtitles", subs_thread, 0);
}
