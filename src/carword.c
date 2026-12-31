/* carword.c - hears that the reversing camera is about to come, half a second before the display changes, so that the picture is away in time.
 *
 * From Android Auto+ (aaayd), src/wheel.c, without the steering wheel's button. What was found out there: the car's HMIManager calls
 * notifyApplicationScreenStatus(status) of the car's own AndroidAuto.exe, with 0 or 1 when something is about to cover the screen. The calls to a program lie in a named memory that
 * keeps the last one until the next. It is only read: no waiting on the events, no locks, no writing.
 *
 * Both memories begin with their size, 4 bytes; the places below count from behind it.
 * UI_FUNCDB_SHAREDINFO_MEMORY: +0x80 number of programs, +0x88 + 128 * i the name of number i, "ANDROIDAUTO"
 * UI_FUNCDB_QUEUE_FUNCTION_ii: room, bytes written, bytes read, state, then from +0x10 on the function and its arguments, 4 bytes each */
#include "unit.h"
#include "graph30.h"
#define PROGRAMS 40
#define SCREEN_CALL 0x00210000u
#define NO_WORD 0xFFFFFFFFu

static const volatile u32 *shared(const wchar_t *name, HANDLE *h, u32 min_size)      /* 0 if nobody has made it yet */
{
  SetLastError(0);
  *h = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, 0x100, name);
  if (!*h) return 0;
  const volatile u32 *p = GetLastError() == 183 /* ERROR_ALREADY_EXISTS */ ? MapViewOfFile(*h, 4 /* FILE_MAP_READ */, 0, 0, 0) : 0;
  if (p && p[0] < min_size) { UnmapViewOfFile((void *)p); p = 0; }
  if (!p) { CloseHandle(*h); *h = 0; }
  return p ? p + 1 : 0;                                /* behind the size */
}
static int number(const volatile u32 *info)            /* of the car's own Android Auto; the last one, should it have been started again */
{
  static const char name[] = "ANDROIDAUTO";
  int n = (int)info[0x80 / 4], cap = info[-1] <= 0x88 ? 0 : (int)((info[-1] - 0x88) / 128);
  if (cap > PROGRAMS) cap = PROGRAMS;
  for (int i = (n < 0 || n > cap ? cap : n) - 1; i >= 0; i--) {
    const volatile WORD *w = (const volatile WORD *)info + (0x88 + 128 * i) / 2;
    u32 k = 0;
    while (k < sizeof name && w[k] == (WORD)name[k]) k++;
    if (k == sizeof name) return i;
  }
  return -1;
}

static DWORD listen(void *unused)
{
  const volatile u32 *info = 0, *call = 0;
  HANDLE hi = 0, hc = 0;
  int id = -1, told = 0, words = 0, awake = 0;
  u32 word = NO_WORD, before = NO_WORD, checked = 0;
  (void)unused;
  for (;;) {
    if (!video_on_plane()) { awake = 0; Sleep(20); continue; }                 /* from the start of a film on the plane, before the filters are joined */
    if (!awake || !call || GetTickCount() - checked >= 2000) {
      checked = GetTickCount();
      if (!info) info = shared(L"UI_FUNCDB_SHAREDINFO_MEMORY", &hi, 0x84);
      int now = info ? number(info) : -1;
      if (now != id || !call) {
        wchar_t name[48];
        if (call) { UnmapViewOfFile((void *)(call - 1)); CloseHandle(hc); call = 0; }
        id = now;
        wsprintfW(name, L"UI_FUNCDB_QUEUE_FUNCTION_%02d", id);
        if (id >= 0) call = shared(name, &hc, 0x1C);
        if (call) LOG("[car] the car's word about the screen can be heard");
        awake = 0;
      }
      if (!call) {
        if (!told++) LOG("[car] the car's word about the screen cannot be heard: the picture steps aside only when the display changes");
        Sleep(200); continue;
      }
      if (!awake) { awake = 1; word = before = call[4] == SCREEN_CALL ? call[5] : NO_WORD; }      /* an old one: not meant for this picture */
    }
    u32 w = call[4] == SCREEN_CALL ? call[5] : NO_WORD;
    if (w == before && w != word) {                    /* read twice the same: a call is written word by word over the one before it */
      word = w;
      if (w != NO_WORD) { graph30_car_says((int)w); if (words++ < 100) LOG("[car] a word about the screen: %u", w); }
    }
    before = w;
    Sleep(2);                                          /* the next call can follow within milliseconds, and nothing keeps the one before it */
  }
  return 0;
}
void carword_start(void) { thread_start("word", listen, 0, 0, 120); }
