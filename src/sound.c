/* sound.c - plays the film's sound, and is the clock that the pictures follow.
 * The dealings with the car and with waveOut are from Android Auto+ (aaayd), where they run in cars.
 *
 * The car gives its sound to one app at a time. We ask for it when the user presses play, and stop at once when the car takes it back. */
#include "unit.h"

typedef struct { WORD tag, channels; DWORD rate, bytes_per_second; WORD block, bits, extra; } wave_format;
typedef struct wave_header { char *data; DWORD length, recorded, user, flags, loops; struct wave_header *next; DWORD reserved; } wave_header;
#define DONE 1
#define FRAMES 480
#define BUFFERS 10                                     /* 100 ms in all */
#define FULL 65536                                     /* of the volume, see sound_hush */
#define SOFT 48                                        /* frames, 1 ms: sound that begins or breaks off at full height is heard as a click */
static short samples[BUFFERS][FRAMES * 2];
static wave_header header[BUFFERS];
volatile int sound_state;
volatile int sound_hush;

/* ---- what is to be played: pairs of samples, and at which of them which time begins ---- */
#define RING 131072u                                   /* 2.7 s; a power of two */
#define MARKS 16
static short ring[RING][2];
static u32 in, out, rate = 48000;                      /* counted in pairs, and never set back within a stream */
static struct { u32 at, ms; } mark[MARKS];
static u32 marks;
static lock lk;
static HANDLE wake;
static volatile int wanted, ours;

static u32 span(u32 pairs) { return pairs / rate * 1000 + pairs % rate * 1000 / rate; }
static u32 time_of(u32 at)                             /* with the lock */
{
  if (!marks) return 0;
  for (u32 i = marks; i > 0 && i + MARKS > marks; i--) if ((int)(at - mark[(i - 1) % MARKS].at) >= 0) return mark[(i - 1) % MARKS].ms + span(at - mark[(i - 1) % MARKS].at);
  return mark[marks > MARKS ? marks % MARKS : 0].ms;
}

/* ---- the clock: the time that began to be heard at a certain tick, moved on by the ticks since, but not past what was handed over ---- */
static volatile u32 clock_ms, clock_tick, clock_most;
u32 sound_ms(void)
{
  lock_in(&lk);
  u32 gone = clock_most ? GetTickCount() - clock_tick : 0, r = clock_ms + (gone < clock_most ? gone : clock_most);
  lock_out(&lk);
  return r;
}
static void set_clock(u32 ms, u32 most) { lock_in(&lk); clock_ms = ms; clock_tick = GetTickCount(); clock_most = most; lock_out(&lk); }

void sound_flush(void) { lock_in(&lk); in = out = marks = 0; clock_ms = clock_most = 0; lock_out(&lk); }

int sound_put(const short *s, int frames, int channels, int hz, u32 ms)
{
  int fits;
  lock_in(&lk);
  fits = in - out + (u32)frames <= RING - 2 * BUFFERS * FRAMES;      /* what was handed over last stays, see play */
  if (fits) {
    if (!marks) clock_ms = ms;
    if (marks && (u32)hz != rate) { mark[marks % MARKS].at = in; mark[marks % MARKS].ms = time_of(in); marks++; }      /* another rate after the silence that player.c laid */
    rate = (u32)hz;
    int off = marks ? (int)(ms - time_of(in)) : 0;
    if (!marks || off > 20 || off < -20) { mark[marks % MARKS].at = in; mark[marks % MARKS].ms = ms; marks++; }
    for (int i = 0; i < frames; i++, in++) { ring[in % RING][0] = s[i * channels]; ring[in % RING][1] = s[i * channels + channels - 1]; }
  }
  lock_out(&lk);
  return fits;
}
u32 sound_waiting(void) { lock_in(&lk); u32 r = span(in - out); lock_out(&lk); return r; }

/* fills one buffer; gives the time at its first sample, and in *real how much of it is not silence, in ms */
static int quiet = 1;                                  /* the buffer before ended in silence */
static void soften(short *s, int n, int up) { if (n > SOFT) { s += up ? 0 : 2 * (n - SOFT); n = SOFT; } for (int i = 0; i < 2 * n; i++) s[i] = (short)(s[i] * (up ? i / 2 : n - 1 - i / 2) / n); }
static u32 fill(short *to, u32 hz, u32 *real, u32 *from)
{
  static u32 part;                                     /* of a sample, in 1/65536 */
  u32 step = (rate << 16) / hz, ms;
  int i = 0;
  lock_in(&lk);
  ms = time_of(out);
  *from = out;
  for (; i < FRAMES && in - out > 1; i++) {
    const short *a = ring[out % RING], *b = ring[(out + 1) % RING];
    int f = (int)(part >> 8);
    to[2 * i] = (short)(a[0] + ((b[0] - a[0]) * f >> 8));
    to[2 * i + 1] = (short)(a[1] + ((b[1] - a[1]) * f >> 8));
    part += step;
    u32 whole = part >> 16;
    part &= 0xFFFF;
    out += whole < in - out ? whole : in - out;
  }
  if (in - out == 1) out = in;                         /* the very last one */
  lock_out(&lk);
  *real = (u32)i * 1000u / hz;
  static int volume = FULL;                            /* down and up over 100 ms, so that it is not heard as a click */
  int want = sound_hush ? 0 : FULL, by = (int)(FULL * 10u / hz) + 1;
  for (int k = 0; k < i; k++) {
    volume = volume < want ? volume + by < want ? volume + by : want : volume - by > want ? volume - by : want;
    if (volume < FULL) { to[2 * k] = (short)(to[2 * k] * volume >> 16); to[2 * k + 1] = (short)(to[2 * k + 1] * volume >> 16); }
  }
  if (quiet && i) soften(to, i, 1);
  if (i && i < FRAMES) soften(to, i, 0);
  quiet = i < FRAMES;
  for (; i < FRAMES; i++) to[2 * i] = to[2 * i + 1] = 0;
  return ms;
}

/* ---- whose the sound is ---- */
typedef unsigned char (*member)(void *);               /* a bool member function: only the low byte counts */
static void *resources, *media;
static member ask, stopped;
static unsigned char (*device_id)(void *, int, DWORD *), (*mute)(void *, int);

volatile int sound_other_place;
/* AbstractQVICIFResourceStatCallBack: a destructor and 13 calls, each with one answer. They may come on any thread; the answer
 * to a question comes on ours, before the question returns. */
static void call_other(void *self, int a) { (void)self; (void)a; }
static void call_answer(void *self, int a) { (void)self; ours = a & 0xFF; }
static void call_back(void *self, int a) { (void)self; (void)a; ours = 0; }
static void call_changed(void *self, int a) { (void)self; ours = a & 0xFF; LOG("[sound] the car: its sound is %s", ours ? "ours" : "another's"); SetEvent(wake); }
static void *const calls[14] = { (void *)call_other, (void *)call_other, (void *)call_other, (void *)call_other, (void *)call_answer, (void *)call_back, (void *)call_changed,
                                 (void *)call_other, (void *)call_other, (void *)call_other, (void *)call_other, (void *)call_other, (void *)call_other, (void *)call_other };
static const void *const listener[1] = { calls };

static int find_owner(void)
{
  void *(*stat)(void) = qvi("?GetInstance@QVICIFResourceStat@@SAPAV1@XZ");
  void *(*med)(void) = qvi("?GetInstance@QVICIFMedia@@SAPAV1@XZ");
  unsigned char (*listen)(void *, const void *) = qvi("?SetOnEventCallback@QVICIFResourceStat@@QAA_NPAVAbstractQVICIFResourceStatCallBack@@@Z");
  int (*priority)(void *) = qvi("?GetAudioPriority@QVICIFResourceStat@@QBA?AW4QVICIF_AUDIO_PRIORITY@QtVictoriaIF_Common@@XZ");
  ask = qvi("?RequestAudioOutputEntertainment@QVICIFResourceStat@@QBA_NXZ");
  stopped = qvi("?ReportStoppedOutEntertainment@QVICIFResourceStat@@QBA_NXZ");
  device_id = qvi("?GetWaveDeviceId@QVICIFMedia@@QBA_NW4QVICIF_SOUND_WAVE_DEVICE_TYPE@1@PAK@Z");
  mute = qvi("?RequestSetMuteStatus@QVICIFMedia@@QAA_N_N@Z");
  if (!stat || !med || !listen || !ask || !stopped || !device_id || !mute) return 0;
  if (!(resources = stat()) || !(media = med())) return 0;
  int heard = listen(resources, listener) & 0xFF;
  LOG("[sound] audio priority %d (0 is media), the car's answers are heard: %d", priority ? priority(resources) : -1, heard);
  return heard;
}

/* An app that is not in the place for media (Category 3, see app.conf) got the sound once in a car with an IHU 3.0 and was refused it after another source had had it.
 * What a CarPlay app tries then (klusekP's src/voice.h); which of these helps is not known, so the log says each. how: 1 to 3 */
static void ask_otherwise(int how)
{
  if (how == 1) LOG("[sound] way 1, we say that we have stopped: %d", stopped(resources) & 0xFF);
  if (how == 2) { member give_back = qvi("?ReleaseAudioOutputEntertainment@QVICIFResourceStat@@QBA_NXZ"); if (give_back) LOG("[sound] way 2, given back: %d", give_back(resources) & 0xFF); }
  if (how == 3) {
    unsigned char (*listen)(void *, const void *) = qvi("?SetOnEventCallback@QVICIFResourceStat@@QAA_NPAVAbstractQVICIFResourceStatCallBack@@@Z");
    if (listen) LOG("[sound] way 3, listening anew: %d", listen(resources, listener) & 0xFF);
  }
  Sleep(200);
}

/* ---- playing ---- */
static int (*w_open)(HANDLE *, UINT, const wave_format *, DWORD, DWORD, DWORD);
static int (*w_prepare)(HANDLE, wave_header *, UINT), (*w_unprepare)(HANDLE, wave_header *, UINT), (*w_write)(HANDLE, wave_header *, UINT);
static int (*w_reset)(HANDLE), (*w_close)(HANDLE);

/* until nobody wants it any more or the output is not ours; 0: it does not work */
static int play(void)
{
  const DWORD tries[3] = { rate, 48000, 44100 };
  static u32 starts[BUFFERS], real[BUFFERS], from[BUFFERS];      /* the time at the start of each buffer, how many ms of it are sound, and its place in the ring */
  HANDLE to = 0;
  DWORD device = 0xFFFFFFFFu;
  int e = 0, result = 1, k, heard = 0;
  u32 written = 0, dry = 0, asked = GetTickCount();
  if (!(device_id(media, 4, &device) & 0xFF)) device = 0xFFFFFFFFu;
  for (k = 0; k < 3; k++) {
    wave_format f = { 1, 2, tries[k], tries[k] * 4, 4, 16, 0 };
    e = w_open(&to, device, &f, 0, 0, 0);
    LOG("[sound] waveOutOpen, device %d, %u Hz: %d (0 is good)", (int)device, tries[k], e);
    if (!e) break;
  }
  if (e) return 0;
  for (int i = 0; i < BUFFERS; i++) {
    memset(&header[i], 0, sizeof header[i]);
    header[i].data = (char *)samples[i];
    header[i].length = FRAMES * 4;
    if ((e = w_prepare(to, &header[i], sizeof header[i]))) { LOGE("[sound] waveOutPrepareHeader: %d", e); w_close(to); return 0; }
    header[i].flags |= DONE;
  }
  LOG("[sound] mute off: %d", mute(media, 0) & 0xFF);
  quiet = 1;
  for (int i = 0; ; i = (i + 1) % BUFFERS) {
    volatile DWORD *flags = &header[i].flags;
    for (u32 t = GetTickCount(); !(*flags & DONE) && wanted && ours; Sleep(3))
      if (GetTickCount() - t > 3000) { LOGE("[sound] the output has stopped taking anything"); result = 0; goto done; }
    if (!wanted || !ours) break;
    sound_state = SOUND_ON;                            /* again: pause and play may have followed too quickly to be seen here */
    if (GetTickCount() - asked > 1000) { ask(resources); asked = GetTickCount(); if (!ours) break; }
    /* this buffer has just been played to its end, so the next one begins to be heard now */
    if (written >= BUFFERS) {
      int next = (i + 1) % BUFFERS;
      int left = 0;                                    /* the unit gives two back at a time, so only when none is left was there silence */
      for (int k_ = 0; k_ < BUFFERS; k_++) left += !(header[k_].flags & DONE);
      if (!left) dry++;
      set_clock(starts[next], real[next]);
      heard = next;
    }
    starts[i] = fill(samples[i], tries[k], &real[i], &from[i]);
    if (!written) set_clock(starts[i], real[i]);
    header[i].flags &= ~(DWORD)DONE;
    if ((e = w_write(to, &header[i], sizeof header[i]))) { LOGE("[sound] waveOutWrite: %d", e); result = 0; break; }
    if (++written % 3000 == 0) LOGD("[sound] 30 s played; the output ran dry %u times; %u ms waiting", dry, sound_waiting());
  }
  if (!wanted && ours && written >= BUFFERS) {         /* a pause: the buffer that comes next dies away, and those after it are silent. Then it can be cut off without a click */
    int next = (heard + 1) % BUFFERS;
    for (int i = 0; i < 2 * FRAMES; i++) samples[next][i] = (short)(samples[next][i] * (FRAMES - 1 - i / 2) / FRAMES);
    for (int i = 2; i < BUFFERS; i++) memset(samples[(heard + i) % BUFFERS], 0, sizeof samples[0]);
    Sleep(20);
  }
done:
  set_clock(sound_ms(), 0);                            /* it stands */
  if (written) { lock_in(&lk); out = from[heard]; lock_out(&lk); }      /* what was handed over and not heard comes again after a pause */
  if (w_reset) w_reset(to);
  if (w_unprepare) for (int i = 0; i < BUFFERS; i++) w_unprepare(to, &header[i], sizeof header[i]);
  LOG("[sound] waveOutClose: %d, %u ms were played, the output ran dry %u times", w_close(to), written * 10, dry);
  return result;
}

static DWORD sound_thread(void *unused)
{
  (void)unused;
  Sleep(1200);
  HANDLE dll = dll_load("coredll.dll");
  w_open = dll_function(dll, "waveOutOpen"); w_close = dll_function(dll, "waveOutClose");
  w_prepare = dll_function(dll, "waveOutPrepareHeader"); w_unprepare = dll_function(dll, "waveOutUnprepareHeader");
  w_write = dll_function(dll, "waveOutWrite"); w_reset = dll_function(dll, "waveOutReset");
  int ready = find_owner() && w_open && w_close && w_prepare && w_write;
  if (!ready) LOGE("[sound] the car's sound cannot be used: there will be none");
  for (int had = 0, refused = 0; ; ) {
    WaitForSingleObject(wake, 100);
    if (ours) had = 1;
    else if (had) { had = 0; LOG("[sound] another source has the sound, the car is told: %d", stopped(resources) & 0xFF); }      /* also when nothing plays */
    if (!wanted) { sound_state = SOUND_IDLE; refused = 0; continue; }
    if (sound_state == SOUND_REFUSED || sound_state == SOUND_TAKEN) continue;       /* until the player has noticed */
    if (ready && !ours) {
      if (sound_other_place && refused) ask_otherwise(refused);
      int r = ask(resources) & 0xFF;
      for (int i = 0; i < 20 && !ours; i++) Sleep(25);
      LOG("[sound] asked the car for its sound: %d, it is %s", r, ours ? "ours" : "another's");
    }
    if (ready && !ours && ++refused < (sound_other_place ? 4 : 3)) { SetEvent(wake); continue; }      /* the source before may not have let go of it yet */
    refused = 0;
    if (!ready || !ours) { sound_state = SOUND_REFUSED; continue; }
    had = 1;
    int fine = play();
    if (!ours) { had = 0; LOG("[sound] stopped, the car is told: %d", stopped(resources) & 0xFF); sound_state = SOUND_TAKEN; }
    else if (!fine) sound_state = SOUND_REFUSED;
  }
  return 0;
}

int sound_ours(void) { return ours; }
void sound_play(int on) { if (on) sound_state = SOUND_ASKING; wanted = on; SetEvent(wake); }
void sound_start(void)
{
  lock_init(&lk);
  wake = CreateEventW(0, 0, 0, 0);
  thread_start("sound", sound_thread, 0, 0, 235);
}
