/* hush.c - our sound is silent while Android Auto+ speaks a direction. Its log is read four times a second, and only while we play and the
 * setting is on: opened, the new bytes, closed again, since Android Auto+ moves its files on at its start. sound.c does the silence, on a ramp.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "unit.h"
#include "../core/directions.h"
#include "../core/jelly.h"

static directions d;
static u32 at;
static int known;                                      /* 0: what is in the file already is old */

static int look(u32 now)                               /* 1: a direction is spoken now */
{
  static char b[16384];
  HANDLE h = CreateFileW(L"\\HDD3\\homebrew\\logs\\AAProdigy\\view.log", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (h != INVALID_HANDLE_VALUE) {
    DWORD size = GetFileSize(h, 0), got = 0;
    if (!known) { at = size; known = 1; }
    if (size < at) at = 0;                             /* a new file */
    if (size - at > sizeof b) at = size - sizeof b;
    if (size > at && SetFilePointer(h, (LONG)at, 0, FILE_BEGIN) == at && ReadFile(h, b, size - at, &got, 0)) { directions_feed(&d, b, (int)got, now); at += got; }
    CloseHandle(h);
  }
  return directions_now(&d, now);
}

static DWORD watch(void *unused)
{
  u32 before = 0;
  (void)unused;
  for (;;) {
    Sleep(250);
    int on = 0;
    if (g_set.hush && sound_state == SOUND_ON) {
      u32 now = GetTickCount();
      on = look(now);
      /* after a time without a look, a direction that has ended meanwhile is over: without this it would be counted from now */
      if (now - before > 1000 && !d.speaks) on = d.ever = 0;
      before = now;
    }
    if (on != sound_hush) LOG(on ? "[sound] silent: the navigation speaks" : "[sound] not silent any more");
    sound_hush = on;
  }
  return 0;
}
void hush_start(void) { thread_start("hush", watch, 0, 0, 251); }
