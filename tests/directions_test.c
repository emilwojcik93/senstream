/* directions_test.c - core/directions.c. Run by directions_test.py. SPDX-License-Identifier: GPL-3.0-or-later */
#include "../core/directions.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
int fails; static void ok(const char *w, int c) { printf("%s %s\n", c ? "ok   " : "FAIL ", w); fails += !c; }
int main(int argc, char **argv)
{
  directions d = { 0 }; const char *a = "  1.0 [sound] directions starts\r\n", *z = "  2.0 [sound] directions stops\r\n";
  ok("quiet at the start", !directions_now(&d, 5));
  for (const char *p = a; *p; p++) directions_feed(&d, p, 1, 1000);
  ok("a start in single bytes", directions_now(&d, 1500)); ok("not for ever", !directions_now(&d, 1000 + DIRECTIONS_LONGEST));
  directions_feed(&d, z, (int)strlen(z), 3000); ok("a little after the end", directions_now(&d, 3500)); ok("then not", !directions_now(&d, 3700));
  directions_feed(&d, z, (int)strlen(z), 9000); ok("an end without a start is nothing", !directions_now(&d, 9001));
  directions_feed(&d, a, (int)strlen(a), 10000); directions_feed(&d, "==== run\r\n", 10, 11000); ok("a new run ends it", !directions_now(&d, 12000));
  char lng[400]; memset(lng, 'x', 399); lng[399] = '\n'; directions_feed(&d, lng, 400, 20000); directions_feed(&d, a, (int)strlen(a), 20001); ok("after a long line", directions_now(&d, 20002));
  d = (directions){ 0 }; directions_feed(&d, a, (int)strlen(a), 0xFFFFFFF0u); ok("the clock runs over", directions_now(&d, 100));
  if (argc > 1) { FILE *f = fopen(argv[1], "rb"); char l[4096]; d = (directions){ 0 }; int was = 0, n = 0; while (fgets(l, sizeof l, f)) { unsigned ms = (unsigned)(atof(l) * 1000); directions_feed(&d, l, (int)strlen(l), ms); int is = directions_now(&d, ms); n += is && !was; was = is; } printf("real log: silent %d times\n", n); }
  return fails != 0;
}
