/* remote_test.c - core/remote.c on a PC, driven by remote_test.py. Two builds:
 * plain: with the real http.c, jelly.c and tools/host_os.c, against a server (stand-in or Jellyfin). Commands on stdin, one a line.
 * -DFUZZ: remote.c with stand-ins for all around it; each input is what "the server" sends after the upgrade. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef FUZZ
#include <poll.h>
#include <unistd.h>
#include "../core/jelly.h"
#include "../core/remote.h"
#else
#include "../core/remote.c"
#endif

static void show(const remote_command *c)
{
  printf("cmd %d %d %d %d %d %u ", c->what, c->index, c->count, c->sound, c->subs, c->ms);
  for (int i = 0; i < c->count; i++) printf("%s%s", i ? "," : "", c->ids[i]);
  printf("|%s\n", c->text);
}

#ifndef FUZZ
void host_folders(const char *project, const char *d);

int main(int argc, char **argv)
{
  char line[600], a[5][200];
  int state = -1, n = 0;
  if (argc < 3) return 2;
  setvbuf(stdout, 0, _IOLBF, 0);
  host_folders(argv[1], argv[2]);
  settings_load();
  jelly_start();
  remote_start();
  for (;;) {
    struct pollfd f = { 0, POLLIN, 0 };
    remote_command c;
    if (remote_state != state) printf("state %d\n", state = remote_state);
    while (remote_next(&c)) show(&c);
    if (poll(&f, 1, 20) <= 0) continue;
    char k;
    while (n < (int)sizeof line - 1) { if (read(0, &k, 1) != 1) return 0; if (k == '\n') break; line[n++] = k; }
    line[n] = 0; n = 0;
    int got = sscanf(line, "%199s %199s %199s %199s", a[0], a[1], a[2], a[3]);
    if (got < 1) continue;
    if (!strcmp(a[0], "login") && got == 4) {          /* login address user password */
      str_copy(g_set.address, sizeof g_set.address, a[1]);
      jelly_password(a[2], a[3]);
      for (int i = 0; i < 500 && login_state != LOGIN_IN; i++) usleep(20000);
      printf("login %d\n", login_state == LOGIN_IN);
    } else if (!strcmp(a[0], "check")) g_set.check = atoi(a[1]);
    else if (!strcmp(a[0], "on")) remote_on = atoi(a[1]);
    else if (!strcmp(a[0], "logout")) jelly_logout();
    else if (!strcmp(a[0], "quit")) return 0;
  }
}
#else
/* ---- stand-ins ---- */
static const u8 *script;
static u32 script_n, script_at, chunk, ticks;
static char sent_key[32];
static int live;
volatile int login_state = LOGIN_IN;
volatile int login_switching;
int jelly_who(void) { return 1; }
int jelly_login(server *s, char *auth, int cap) { memset(s, 0, sizeof *s); str_copy(auth, cap, "Authorization: x\r\n"); return 1; }
u32 os_ticks(void) { return ticks += 3; }
void os_sleep(u32 ms) { ticks += ms; }
void *os_alloc(size_t n) { live++; return calloc(1, n); }
void os_free(void *p) { if (p) live--; free(p); }
void os_log(const char *f, ...) { (void)f; }
void os_thread(const char *name, void (*fn)(void *), void *arg) { (void)name; (void)fn; (void)arg; }
int os_random(u8 *p, u32 n) { for (u32 i = 0; i < n; i++) p[i] = (u8)(i * 37 + 11); return 1; }
void os_lock(int l) { (void)l; }
void os_unlock(int l) { (void)l; }
http *http_new(const volatile int *s) { (void)s; return (http *)1; }
void http_close(http *h) { (void)h; }
u8 *http_all(http *h, const server *s, const char *method, const char *path, const char *headers, const char *body, u32 most, u32 *n, int *status)
{ (void)h; (void)s; (void)method; (void)path; (void)headers; (void)body; (void)most; *n = 0; *status = 204; return os_alloc(1); }
int http_ask(http *h, const server *s, const char *method, const char *path, const char *headers, const char *body)
{
  (void)h; (void)s; (void)method; (void)path; (void)body;
  const char *k = strstr(headers, "Sec-WebSocket-Key: ");
  memcpy(sent_key, k + 19, 24); sent_key[24] = 0;
  return 101;
}
const char *http_accept(http *h) { static char a[32]; (void)h; accept_of(a, sent_key); return a; }
int http_read(http *h, u8 *p, u32 n, u32 ms)
{
  (void)h; (void)ms;
  if (script_at == script_n) return 0;
  chunk = chunk * 1103515245u + 12345;
  u32 k = 1 + (chunk >> 16) % ((chunk >> 8 & 3) ? 1024 : 7);
  if (k > n) k = n;
  if (k > script_n - script_at) k = script_n - script_at;
  u8 *t = malloc(k);                                   /* of exactly this size, so that reading past it is seen */
  memcpy(t, script + script_at, k);
  memcpy(p, t, k);
  free(t);
  script_at += k;
  return (int)k;
}
int http_send(http *h, const u8 *p, u32 n)
{
  (void)h;
  if (n < 6 || !(p[1] & 0x80) || (p[1] & 127) != n - 6) { printf("BADFRAME\n"); return -1; }
  printf("sent %d ", p[0]);
  for (u32 i = 6; i < n; i++) printf("%02x", p[i] ^ p[2 + ((i - 6) & 3)]);
  puts("");
  return 0;
}

int main(void)
{
  unsigned n, seed;
  remote_on = 1; current = 1;
  while (scanf("feed %u %u", &n, &seed) == 2 && getchar() == '\n') {
    u8 *p = malloc(n ? n : 1);
    if (fread(p, 1, n, stdin) != n) return 2;
    script = p; script_n = n; script_at = 0; chunk = seed;
    hold((http *)1, 1);
    printf("used %u\n", script_at);
    remote_command c;
    while (remote_next(&c)) show(&c);
    puts("end");
    free(p);
  }
  printf("live %d\n", live);
  return 0;
}
#endif
