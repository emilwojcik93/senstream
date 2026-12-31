/* remote.c - see remote.h. Jellyfin 12.4: any path takes the upgrade (the web client uses /socket), the usual Authorization header says who,
 * and messages are {"MessageType":...,"Data":...}. All that comes is untrusted. Nothing of it goes into the log. */
#include "remote.h"
#include "jelly.h"
#include "bearssl.h"

#define MESSAGE_MOST (256u * 1024)                     /* a larger one is passed over */
#define FRAME_MOST (16u << 20)                         /* a longer frame is not believed */
#define QUEUE 8
#define SLICE 500                                      /* ms: how soon a change of login or setting is seen */

volatile int remote_on;
volatile int remote_state;
static volatile int stop;                              /* for http: give up what it is waiting for */
static volatile int current;                           /* jelly_who of the connection that is being made or held */
static volatile int upgraded;                          /* the socket is open: it is read in slices, and `stop` would only cost the goodbye */

/* ---- the queue. os.h has no lock to spare; this one is held for a copy ---- */
static int busy;
static void lock(void) { while (__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) os_sleep(1); }
static void unlock(void) { __atomic_store_n(&busy, 0, __ATOMIC_RELEASE); }
static struct { remote_command c; int who; } queue[QUEUE];
static u32 first, waiting;

static void put(const remote_command *c)
{
  lock();
  if (waiting == QUEUE) first = (first + 1) % QUEUE, waiting--;       /* what was asked last counts */
  u32 at = (first + waiting++) % QUEUE;
  queue[at].c = *c;
  queue[at].who = current;
  unlock();
  os_log("[remote] command %d", c->what);
}

int remote_next(remote_command *c)
{
  int who = jelly_who(), got = 0;
  if ((who != current || !remote_on) && !upgraded) stop = 1;
  lock();
  while (waiting && !got) {
    if (queue[first].who == who && remote_on) { *c = queue[first].c; got = 1; }
    first = (first + 1) % QUEUE; waiting--;
  }
  unlock();
  return got;
}

/* ---- what a message says ---- */
/* 32 hex digits, with or without "-": it goes into the path of a request. 0: it is none */
static int id_of(jv v, char *to)
{
  char t[40];
  int n = 0;
  json_str(v, t, sizeof t);
  for (const char *p = t; *p; p++) {
    char c = *p;
    if (c == '-') continue;
    if (!((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'f')) || n >= 32) return 0;
    to[n++] = c;
  }
  to[n] = 0;
  return n == 32;
}
static void words(jv v, char *to, int cap)
{
  json_str(v, to, cap);
  for (; *to; to++) if ((u8)*to < 0x20 || *to == 0x7F) *to = ' ';
}
/* Arguments are texts: {"Index":"2"} */
static int number(jv v, int otherwise)
{
  char t[16];
  if (v.p && *v.p == '"') return str_int(json_str(v, t, sizeof t), otherwise);
  return json_int(v, otherwise);
}

/* m: the message, with a 0 after it. Gives the seconds of a ForceKeepAlive, else 0 */
static int message(const u8 *m, u32 n)
{
  static remote_command c;                             /* only the remote thread */
  jv all = json((const char *)m, n), data = json_key(all, "Data");
  char type[24], name[32];
  json_str(json_key(all, "MessageType"), type, sizeof type);
  if (str_eq(type, "ForceKeepAlive")) { int s = number(data, 60); return s < 2 ? 2 : s > 600 ? 600 : s; }
  memset(&c, 0, sizeof c);
  c.sound = c.subs = REMOTE_NOT_GIVEN;
  if (str_eq(type, "Play")) {
    jv ids = json_key(data, "ItemIds"), it = { 0, 0 };
    json_str(json_key(data, "PlayCommand"), name, sizeof name);
    if (!str_eq(name, "PlayNow")) return 0;            /* PlayNext and PlayLast would need a list that grows; the server turns mixes into PlayNow */
    int skip = json_int(json_key(data, "StartIndex"), 0);
    while (c.count < REMOTE_IDS && json_next(ids, &it)) {
      if (skip > 0) { skip--; continue; }
      if (id_of(it, c.ids[c.count])) c.count++;
    }
    if (!c.count) return 0;
    c.what = REMOTE_PLAY;
    c.ms = json_ticks(json_key(data, "StartPositionTicks"));
    c.sound = json_int(json_key(data, "AudioStreamIndex"), REMOTE_NOT_GIVEN);
    c.subs = json_int(json_key(data, "SubtitleStreamIndex"), REMOTE_NOT_GIVEN);
  } else if (str_eq(type, "Playstate")) {
    static const struct { const char *name; int what; } STATES[] = {
      { "Stop", REMOTE_STOP }, { "Pause", REMOTE_PAUSE }, { "Unpause", REMOTE_UNPAUSE }, { "PlayPause", REMOTE_TOGGLE }, { "Seek", REMOTE_SEEK },
      { "NextTrack", REMOTE_NEXT }, { "PreviousTrack", REMOTE_PREVIOUS }
    };
    json_str(json_key(data, "Command"), name, sizeof name);
    for (u32 i = 0; i < sizeof STATES / sizeof *STATES; i++) if (str_eq(name, STATES[i].name)) c.what = STATES[i].what;
    if (c.what == REMOTE_SEEK) {
      jv at = json_key(data, "SeekPositionTicks");
      if (!at.p || *at.p < '0' || *at.p > '9') return 0;
      c.ms = json_ticks(at);
    }
  } else if (str_eq(type, "GeneralCommand")) {
    jv a = json_key(data, "Arguments");
    json_str(json_key(data, "Name"), name, sizeof name);
    if (str_eq(name, "SetAudioStreamIndex") || str_eq(name, "SetSubtitleStreamIndex")) {
      c.index = number(json_key(a, "Index"), REMOTE_NOT_GIVEN);
      if (c.index < (name[3] == 'A' ? 0 : -1)) return 0;
      c.what = name[3] == 'A' ? REMOTE_SOUND_TRACK : REMOTE_SUB_TRACK;
    } else if (str_eq(name, "SendString")) {
      words(json_key(a, "String"), c.text, sizeof c.text);
      c.what = REMOTE_TEXT;                            /* an empty one too: the field has been cleared */
      if (!json_key(a, "String").p) return 0;
    } else if (str_eq(name, "DisplayMessage")) {
      words(json_key(a, "Text"), c.text, sizeof c.text);
      if (!c.text[0]) words(json_key(a, "Header"), c.text, sizeof c.text);
      if (c.text[0]) c.what = REMOTE_MESSAGE;
    }
  }
  if (c.what) put(&c);
  return 0;
}

/* ---- WebSocket ---- */
enum { CONTINUED = 0, TEXT = 1, BINARY = 2, CLOSE = 8, PING = 9, PONG = 10 };
typedef struct {
  http *h;
  u8 head[10];
  u32 head_n, left;                                    /* left: of the frame's payload */
  int in_frame, op, fin, kind, over;                   /* kind: of the message that is in pieces, 0: none */
  u8 control[125];
  u32 control_n;
  u8 *m;                                               /* MESSAGE_MOST + 1 */
  u32 n;
  u32 every, silent, sent;                             /* ms: KeepAlive is sent this often; so long without anything is a loss */
} wsock;

/* what a client sends is masked. All of it is short */
static int send_frame(wsock *w, int op, const u8 *p, u32 n)
{
  u8 f[2 + 4 + 125];
  if (n > 125) n = 125;
  f[0] = (u8)(0x80 | op); f[1] = (u8)(0x80 | n);
  if (!os_random(f + 2, 4)) return -1;
  for (u32 i = 0; i < n; i++) f[6 + i] = p[i] ^ f[2 + (i & 3)];
  return http_send(w->h, f, 6 + n);
}
static int keep_alive(wsock *w)
{
  static const char T[] = "{\"MessageType\":\"KeepAlive\"}";
  w->sent = os_ticks();
  return send_frame(w, TEXT, (const u8 *)T, sizeof T - 1);
}

/* a frame is complete. 0: the connection is to be ended */
static int frame_end(wsock *w)
{
  w->in_frame = 0; w->head_n = 0;
  if (w->op >= CLOSE) {
    if (w->op == PING) return !send_frame(w, PONG, w->control, w->control_n);
    if (w->op == CLOSE) { send_frame(w, CLOSE, w->control, w->control_n < 2 ? 0 : 2); return 0; }
    return 1;
  }
  if (!w->fin) return 1;
  int text = w->kind == TEXT && !w->over;
  w->kind = 0;
  if (!text) return 1;
  w->m[w->n] = 0;                                      /* json.c may look one past a text that is cut off */
  int s = message(w->m, w->n);
  if (!s) return 1;
  w->every = (u32)s * 500; w->silent = (u32)s * 1000 + 15000;
  return !keep_alive(w);
}
static int frame_start(wsock *w)
{
  u32 len = w->head[1] & 127;
  w->fin = w->head[0] >> 7;
  w->op = w->head[0] & 15;
  if (w->head[0] & 0x70 || w->head[1] & 0x80) return 0;         /* no extension was agreed on; a server does not mask */
  if (len == 126) len = (u32)w->head[2] << 8 | w->head[3];
  else if (len == 127) {
    if (w->head[2] | w->head[3] | w->head[4] | w->head[5] | (w->head[6] & 0x80)) return 0;
    len = (u32)w->head[6] << 24 | (u32)w->head[7] << 16 | (u32)w->head[8] << 8 | w->head[9];
  }
  if (len > FRAME_MOST) return 0;
  if (w->op >= CLOSE) {
    if (w->op > PONG || !w->fin || len > sizeof w->control) return 0;
    w->control_n = 0;
  } else if (w->op == CONTINUED) {
    if (!w->kind) return 0;
  } else {
    if (w->op > BINARY || w->kind) return 0;
    w->kind = w->op; w->n = 0; w->over = 0;
  }
  w->left = len; w->in_frame = 1;
  return len ? 1 : frame_end(w);
}
/* bytes as they come, in pieces of any size. 0: the connection is to be ended */
static int feed(wsock *w, const u8 *p, u32 n)
{
  while (n) {
    if (!w->in_frame) {
      w->head[w->head_n++] = *p++; n--;
      if (w->head_n < 2) continue;
      u32 len = w->head[1] & 127, need = len == 126 ? 4 : len == 127 ? 10 : 2;
      if (w->head_n == need && !frame_start(w)) return 0;
      continue;
    }
    u32 k = n < w->left ? n : w->left;
    if (w->op >= CLOSE) { memcpy(w->control + w->control_n, p, k); w->control_n += k; }
    else if (!w->over) {
      if (k > MESSAGE_MOST - w->n) w->over = 1;
      else { memcpy(w->m + w->n, p, k); w->n += k; }
    }
    p += k; n -= k;
    if (!(w->left -= k) && !frame_end(w)) return 0;
  }
  return 1;
}

/* ---- the connection ---- */
static void base64(char *to, const u8 *p, u32 n)
{
  static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  for (u32 i = 0; i < n; i += 3) {
    u32 v = (u32)p[i] << 16 | (i + 1 < n ? (u32)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
    *to++ = A[v >> 18]; *to++ = A[v >> 12 & 63];
    *to++ = i + 1 < n ? A[v >> 6 & 63] : '='; *to++ = i + 2 < n ? A[v & 63] : '=';
  }
  *to = 0;
}
static void accept_of(char *to, const char *key)
{
  br_sha1_context c;
  u8 sum[20];
  br_sha1_init(&c);
  br_sha1_update(&c, key, strlen(key));
  br_sha1_update(&c, "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", 36);
  br_sha1_out(&c, sum);
  base64(to, sum, sizeof sum);
}

static int wanted(int who) { return remote_on && login_state == LOGIN_IN && !login_switching && jelly_who() == who; }

/* one connection, from the capabilities until it is lost or no longer wanted. 1: it was open */
static int hold(http *h, int who)
{
  static const char CAPABILITIES[] =
    "{\"PlayableMediaTypes\":[\"Video\",\"Audio\"],\"SupportsMediaControl\":true,"
    "\"SupportedCommands\":[\"SendString\",\"DisplayMessage\",\"SetAudioStreamIndex\",\"SetSubtitleStreamIndex\"]}";
  server s;
  char auth[400], headers[600], key[28], accept[32];
  u8 nonce[16], in[1024];
  u32 n;
  int status = -1;
  if (!jelly_login(&s, auth, sizeof auth) || !wanted(who)) return 0;
  u8 *r = http_all(h, &s, "POST", "/Sessions/Capabilities/Full", auth, CAPABILITIES, 65536, &n, &status);
  if (!r) return 0;
  os_free(r);
  if (!os_random(nonce, sizeof nonce)) return 0;
  base64(key, nonce, sizeof nonce);
  accept_of(accept, key);
  fmt(headers, sizeof headers, "%sUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: %s\r\n", auth, key);
  if (!wanted(who) || http_ask(h, &s, "GET", "/socket", headers, 0) != 101) return 0;
  if (!str_eq(http_accept(h), accept)) { os_log("[remote] the answer is not a WebSocket's"); return 0; }
  wsock *w = os_alloc(sizeof *w);
  if (w) w->m = os_alloc(MESSAGE_MOST + 1);
  if (!w || !w->m) { os_free(w); return 0; }
  w->h = h; w->every = 30000; w->silent = 75000; w->sent = os_ticks();
  upgraded = 1;
  stop = 0;
  remote_state = 2;
  os_log("[remote] connected");
  for (u32 heard = os_ticks(); wanted(who); ) {
    if (os_ticks() - w->sent >= w->every && keep_alive(w)) break;
    int got = http_read(h, in, sizeof in, SLICE);
    if (got == -2) { if (os_ticks() - heard >= w->silent) break; continue; }
    if (got <= 0) break;
    heard = os_ticks();
    if (!feed(w, in, (u32)got)) break;
  }
  upgraded = 0;
  if (!wanted(who)) { send_frame(w, CLOSE, (const u8 *)"\x03\xE8", 2); }      /* 1000: goodbye */
  os_log("[remote] the connection has ended");
  os_free(w->m);
  os_free(w);
  return 1;
}

static void run(void *unused)
{
  static const u32 PAUSE[] = { 2000, 5000, 10000, 30000, 60000 };
  http *h = http_new(&stop);
  u32 tries = 0;
  int last = 0;
  (void)unused;
  while (h) {
    int who = jelly_who();
    if (!wanted(who)) { remote_state = 0; tries = 0; os_sleep(200); continue; }
    if (who != last) { last = who; tries = 0; }
    current = who;
    stop = 0;
    remote_state = 1;
    u32 began = os_ticks();
    int open = hold(h, who);
    http_close(h);
    if (!wanted(who)) continue;
    remote_state = 1;
    if (open && os_ticks() - began >= 60000) tries = 0;          /* it had been working: try again soon */
    u32 wait = PAUSE[tries < 4 ? tries : 4];
    tries++;
    for (u32 t = os_ticks(); os_ticks() - t < wait && wanted(who); ) os_sleep(200);
  }
}

void remote_start(void) { os_thread("remote", run, 0); }
