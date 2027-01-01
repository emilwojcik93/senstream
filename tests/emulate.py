#!/usr/bin/env python3
"""Runs build/pkg/Senstream.exe, the very file for the unit, in an ARM emulator, with real clips on a made-up USB stick.

  .venv/bin/python tests/emulate.py <film|plain|silent|taken|handover|broken|leave|dry|backing|covered|own|own_slow|own_sizes|server|server_short|own_server|tls|display>     one of the stories below; tests/run.py runs them all
  own, own_slow and own_server: a unit without libomxr_core.dll, as an IHU 3.0 is
  server, server_short, own_server, tls and display need JELLY, JELLY_USER and JELLY_PASSWORD in the environment: a Jellyfin made for testing, see README
  on the processor of an IHU 3.2; with CPU=A9 in the environment on that of a 3.0
  needs: pip install unicorn pillow; ffmpeg

From Android Auto+ (aaayd), tests/emulate.py. Windows CE, Qt, OpenGL ES, the decoder and the car are stand-ins written from what was read
out of the unit's files. So this shows that the program does what it should with them, not that the unit behaves like them. Time is made
up: work takes none, so nothing here says whether the unit is fast enough."""
import array
import certs
import collections
import tempfile
import ctypes
import http.client
import http.server
import io
import importlib.util
import os
import json
import re
import select
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import threading
import time
import urllib.request
import zlib

from PIL import Image
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB
from unicorn.arm_const import *

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STORY = sys.argv[1] if len(sys.argv) > 1 else "film"
HW = STORY.startswith("hw")                              # a 3.0 with the unit's filters; the plane is a stand-in: build.py package --fake-plane
PKG, ID, NAME = os.path.join(HERE, "build-fake" if HW else "build", "pkg"), "000000f4", "Senstream"
CPU = os.environ.get("CPU", "A15")
OUT = os.path.join(HERE, "build", "emulate", CPU + "-" + STORY)
UNIT = os.path.join(OUT, "unit")
APP = "\\HDD3\\Qt\\0x%s\\app\\" % ID
DATA = os.path.join(UNIT, "HDD3", "Qt", "0x" + ID, "data")
STICK = os.path.join(UNIT, "UH1", NAME)
STUBS, HEAP, HEAP_SIZE, STACKS, STACK, BACK = 0x70000000, 0x20000000, 0x08000000, 0x60000000, 0x100000, 0x700FFF00
R = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
NEVER = float("inf")
SECONDS = {"behind": 32, "stays": 30, "taken": 30, "hw_drives": 30, "hw_stops": 40, "driving": 30, "hush": 30, "hush_off": 20, "hw_small": 20, "hw_glow_bright": 20, "hw_glow_keys": 24, "hw_glow_lag": 22, "hw_glow_again": 20, "hw_glow_cuts": 24, "own_sizes": 2}.get(STORY, 8)      # those in which a film goes on without its picture

shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(DATA)
shutil.copytree(PKG, os.path.join(UNIT, "HDD3", "Qt", "0x" + ID, "app"))
spec = importlib.util.spec_from_file_location("make_clip", os.path.join(HERE, "tools", "make-clip.py"))
make_clip = importlib.util.module_from_spec(spec); spec.loader.exec_module(make_clip)


def clip(name, kind, size="736x416"):
    """noise for sound: any few samples of it tell where in the clip they are"""
    os.makedirs(STICK, exist_ok=True)
    make_clip.run(["-f", "lavfi", "-i", "testsrc2=s=%s:r=25:d=%d" % (size, SECONDS), "-f", "lavfi", "-i", "anoisesrc=r=48000:a=0.3:seed=5:d=%d" % SECONDS]
                  + make_clip.video(kind) + make_clip.SOUND, os.path.join(STICK, name))
    ask = lambda s: [int(l.strip(",")) // 2 // 45 for l in subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", s, "-show_entries", "packet=pts", "-of", "csv=p=0", os.path.join(STICK, name)], text=True).split()]
    pcm = toned(subprocess.check_output(["ffmpeg", "-v", "error", "-flags2", "+skip_manual", "-i", os.path.join(STICK, name), "-map", "0:a:0", "-f", "f32le", "-"]))
    return sorted(ask("v:0")), ask("a:0")[0], pcm


def toned(raw):
    """the clip's sound as the app makes it: through core/tone.c, compiled for this computer, and without its delay"""
    so = os.path.join(tempfile.mkdtemp(), "tone.so")
    subprocess.check_call(["cc", "-O2", "-shared", "-fPIC", "-o", so, os.path.join(HERE, "core", "tone.c")])
    lib, n = ctypes.CDLL(so), len(raw) // 8
    out = (ctypes.c_short * (2 * n + 200))()
    lib.tone_choose((ctypes.c_int * 6)()); lib.tone_start(48000, 0)
    n = lib.tone_run(raw, n, 2, out)
    return array.array("h", out[2 * 192:2 * n])


uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
uc.ctl_set_cpu_model({"A9": UC_CPU_ARM_CORTEX_A9, "A15": UC_CPU_ARM_CORTEX_A15}[CPU])
uc.reg_write(UC_ARM_REG_C1_C0_2, uc.reg_read(UC_ARM_REG_C1_C0_2) | (0xF << 20))
uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
u32 = lambda a: struct.unpack("<I", uc.mem_read(a, 4))[0]
i32 = lambda a: struct.unpack("<i", uc.mem_read(a, 4))[0]
s32 = lambda v: v - (1 << 32) if v >> 31 else v
w32 = lambda a, *v: uc.mem_write(a, struct.pack("<%dI" % len(v), *[x & 0xFFFFFFFF for x in v]))


def cstr(a):
    b = b""
    while b"\0" not in b: b += bytes(uc.mem_read(a + len(b), 16))
    return b[:b.index(b"\0")].decode("latin-1")


def wstr(a, n=None):
    out = ""
    while n is None or len(out) < n:
        c = struct.unpack("<H", uc.mem_read(a + 2 * len(out), 2))[0]
        if n is None and not c: break
        out += chr(c)
    return out


wput = lambda a, t: uc.mem_write(a, t.encode("utf-16le") + b"\0\0")

# ---- memory ----
uc.mem_map(HEAP, HEAP_SIZE)
uc.mem_map(STUBS, 0x100000)
uc.mem_map(STACKS, 96 * STACK)
heap_at, sizes, spare = HEAP, {}, {}


def alloc(n):
    global heap_at
    n = max(8, (n + 7) & ~7)
    if spare.get(n):
        a = spare[n].pop(); uc.mem_write(a, b"\0" * n)
    else:
        a, heap_at = heap_at, heap_at + n + 16
        assert heap_at < HEAP + HEAP_SIZE, "out of memory"
        uc.mem_write(a + n, b"\xA5" * 16)                # a fence behind each block
    sizes[a] = n
    return a


def fences():
    return [hex(a) for a, n in sizes.items() if bytes(uc.mem_read(a + n, 16)) != b"\xA5" * 16]


# ---- the program ----
exe = open(os.path.join(PKG, NAME + ".exe"), "rb").read()
pe = struct.unpack_from("<I", exe, 0x3C)[0]
opt = pe + 24
entry, base = struct.unpack_from("<I", exe, opt + 16)[0], struct.unpack_from("<I", exe, opt + 28)[0]
size = (struct.unpack_from("<I", exe, opt + 56)[0] + 0xFFF) & ~0xFFF
uc.mem_map(base, size)
for i in range(struct.unpack_from("<H", exe, pe + 6)[0]):
    vs, va, rs, ro = struct.unpack_from("<4I", exe, opt + struct.unpack_from("<H", exe, pe + 20)[0] + 40 * i + 8)
    uc.mem_write(base + va, exe[ro:ro + min(rs, vs)])
names, by_name = [], {}


def stub(name):
    if name not in by_name:
        by_name[name] = STUBS + 4 * len(names)
        uc.mem_write(by_name[name], b"\x70\x47\x00\xbf")      # bx lr
        names.append(name)
    return by_name[name] | 1


o = base + struct.unpack_from("<I", exe, opt + 104)[0]
while u32(o + 12):
    ilt, iat, k = base + (u32(o) or u32(o + 16)), base + u32(o + 16), 0
    while u32(ilt + 4 * k):
        n = cstr(base + u32(ilt + 4 * k) + 2)
        w32(iat + 4 * k, alloc(32) if n.startswith("?staticMetaObject") else stub(n))
        k += 1
    o += 20

# ---- threads: one runs until it waits ----
now, stop = 1000.0, None
threads, current, stacks = [], None, list(range(96))


class Thread:
    def __init__(self, fn, args, name, reserved=0):
        self.name, self.wake, self.on, self.then, self.reserved = name, now, None, None, reserved or 0x100000
        self.place = stacks.pop(0)
        self.low = STACKS + STACK * self.place
        self.top = self.low + STACK - 64
        uc.mem_write(self.low, b"\xCD" * (STACK - 64))
        for r in R: uc.reg_write(r, 0)
        for r, a in zip(R, args): uc.reg_write(r, a & 0xFFFFFFFF)
        sp = self.top
        for i, a in enumerate(args[4:]): w32(sp + 4 * i, a)
        uc.reg_write(UC_ARM_REG_SP, sp)
        uc.reg_write(UC_ARM_REG_LR, BACK | 1)
        uc.reg_write(UC_ARM_REG_PC, fn)
        self.ctx, self.pc = uc.context_save(), fn

    def used(self):
        b = bytes(uc.mem_read(self.low, STACK - 64))
        return len(b) - (len(b) - len(b.lstrip(b"\xCD")))


def run(t, result=None):
    global current, stop
    current, stop = t, None
    uc.context_restore(t.ctx)
    if result is not None: uc.reg_write(R[0], result & 0xFFFFFFFF)
    try: uc.emu_start(t.pc, BACK)
    except UcError as e:
        print("CRASH in", t.name, e, "pc %x lr %x sp %x" % tuple(uc.reg_read(r) for r in (UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_SP)))
        raise
    if stop is None:
        t.wake = NEVER
        if t in threads: threads.remove(t); stacks.append(t.place)
        return "ended"
    t.pc = uc.reg_read(UC_ARM_REG_LR)
    t.ctx = uc.context_save()
    return stop


def pause(why, until, on=None, then=None):
    """on: a condition that ends the wait early; then: called at its end, gives what the function returns"""
    global stop
    assert not in_call, "the GUI thread waits in " + why
    stop = why
    current.wake, current.on, current.then = until, on, then
    uc.emu_stop()


in_call = 0


def call(fn, *args):
    """calls a function of the program on the GUI thread, which waits in exec()"""
    global in_call, current
    before, current = current, gui
    uc.context_restore(gui.ctx)
    for r, v in zip(R, args): uc.reg_write(r, v & 0xFFFFFFFF)
    uc.reg_write(UC_ARM_REG_LR, BACK | 1)
    in_call = 1
    uc.emu_start(fn, BACK)
    in_call = 0; current = before
    return uc.reg_read(R[0])


# ---- the stand-ins ----
files, events, next_handle, locks, last_error = {}, {}, 100, {}, 0
props, links, timers, full_asked, updates, tiles, next_frame = {}, {}, {}, [], 0, [], 0
layout = (0, 0, 0, 0, 0, 0, 0)
born, pending, wave_done, mutexes, missing = [], [], [], {}, {"libomxr_core.dll"} if STORY.startswith(("own", "hw")) else set()


Told = collections.namedtuple("Told", "at lines name size picture")      # what the driver display was told


# Another app of this family runs beside us: the sublayer that they shared before is in its session
THEIR_SUBLAYER = struct.pack("<IHH8B", 0x5d0b7c46, 0x93e1, 0x4a58, 0xb7, 0x21, 0x4a, 0x45, 0x4c, 0x4c, 0x59, 0xe8)


class Car: sound_free, listener, hu, log, opened, writes, end, told, asked, looks, lookers, feeders, display = True, 0, 0, [], 0, [], 0, 0, 0, 0, set(), set(), []      # sound_free: True, False, or a number: only when it has been asked so often
Car.mode, Car.asked_mode, shared, maps = 1, 0, {}, {}                      # the display's mode; the unit's named memories
Car.memory = NEVER                                     # the largest piece that the unit gives
class Gl: calls, bound, unit, blend, tex, shown, shapes, mix, first, size, quads, base, textures, film_drawn = {}, {}, 0, False, {}, [], 0, None, None, None, [], 0, 10, 0


class Own:
    """the app's own decoder really runs here. Its pictures tell no time: they are compared with those that ffmpeg makes of the clip, bit for bit"""
    made = None

    @classmethod
    def learn(cls, clip, times):
        raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", clip, "-map", "0:v", "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "nv12", "-"])
        n = 736 * 416 * 3 // 2; assert len(raw) == n * len(times)
        cls.made = {zlib.crc32(raw[n * i:n * i + n]): ms for i, ms in enumerate(times)}; assert len(cls.made) == len(times)

    @classmethod
    def which(cls, y, uv, w, h):
        k = zlib.crc32(bytes(uc.mem_read(uv, w * h // 2)), zlib.crc32(bytes(uc.mem_read(y, w * h))))
        return k if cls.made is None else cls.made.get(k, -1 - k)      # below 0: a picture that ffmpeg does not make


class Own:
    """the app's own decoder really runs here. Its pictures tell no time: they are compared with those that ffmpeg makes of the clip, bit for bit"""
    made = None

    @classmethod
    def learn(cls, clip, times):
        raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", clip, "-map", "0:v", "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "nv12", "-"])
        n = 736 * 416 * 3 // 2; assert len(raw) == n * len(times)
        cls.made = {zlib.crc32(raw[n * i:n * i + n]): ms for i, ms in enumerate(times)}; assert len(cls.made) == len(times)

    @classmethod
    def which(cls, y, uv, w, h):
        k = zlib.crc32(bytes(uc.mem_read(uv, w * h // 2)), zlib.crc32(bytes(uc.mem_read(y, w * h))))
        return k if cls.made is None else cls.made.get(k, -1 - k)      # below 0: a picture that ffmpeg does not make


class Decoder:
    comp, cb, state, ports, buffers, inputs, free_out, log, broken, held, slow = 0, 0, 1, {}, {0: [], 1: []}, [], [], [], 0, [], 0


def real(path): return os.path.join(UNIT, *[p for p in path.split("\\") if p])
def arg(i): return uc.reg_read(R[i]) if i < 4 else u32(uc.reg_read(UC_ARM_REG_SP) + 4 * (i - 4))


def handle(v):
    global next_handle
    next_handle += 4
    files[next_handle] = v
    return next_handle


def variant(a):
    kind, v = u32(a), u32(a + 4)
    return s32(v) if kind == 1 else wstr(u32(v))


def later(fn, *args): pending.append((fn, args))           # on a thread of its own, made when nothing else runs


def find_data(a, path, name):
    st = os.stat(os.path.join(path, name))
    d = os.path.isdir(os.path.join(path, name))
    uc.mem_write(a, b"\0" * 560)
    w32(a, 0x10 if d else 0x80); w32(a + 28, 0, st.st_size)
    wput(a + FIND_NAME, name)


thread_handles = {}                                    # by the thread's ID: CreateThread's, until CloseHandle
class NoRoom: size = 0                                 # blocks of this size: the fourth finds no memory
FIND_NAME = 40                                         # Windows CE has dwOID in front of the name


class Net: socks, permits, engine, calls, cb, error, https, cut, waits = {}, set(), 0, [], 0, 0, 0, False, False
Net.who = []
Net.film, Net.left = None, NEVER                       # the connection that a film or a song comes over, and how many bytes of it may still come


def net_ready(s, write):
    """real time passes here, while the unit's stands: the server is a real one"""
    if s not in Net.socks: return True
    if Net.cut or (s == Net.film and Net.left < 1 and not write): return False
    if write: return True
    Net.waits = True
    return bool(select.select([Net.socks[s]], [], [], .001)[0])


# ---- what is on the screen: the letters themselves, by their places in the font's picture ----
font = open(os.path.join(HERE, "content", "font.bin"), "rb").read()
FW, FH, FN = struct.unpack_from("<3H", font, 4)
letter_at = {(g[2], g[3]): (chr(g[0]), g[1]) for g in (struct.unpack_from("<6H2hH", font, 12 + 18 * i) for i in range(FN)) if g[4]}


def letters():
    out, b = [], b"".join(Gl.quads)
    for i in range(0, len(b) - 263, 44):
        v = struct.unpack_from("<4f4B4f2f", b, i)
        if v[11] != 1: continue
        g = letter_at.get((round(v[12] * FW), round(v[13] * FH)))
        if g and v[7] > 100: e = struct.unpack_from("<2f", b, i + 5 * 44); out.append((g[0], g[1], (v[0] + e[0]) / 2, (v[1] + e[1]) / 2))
    return out[::1]


def corners():
    """(x, y, (r, g, b)) of every solid corner that is drawn, letters and pictures left out"""
    b = b"".join(Gl.quads)
    return [(v[0], v[1], v[4:7]) for v in (struct.unpack_from("<4f4B4f2f", b, i) for i in range(0, len(b) - 43, 44)) if v[11] == 0 and v[7] == 255]


def shades(): return [c for _, _, c in corners()]
def screen(): return "".join(c for c, *_ in letters())
def sees(s): return s.replace(" ", "") in screen()
def where(s, last=False):
    l, s = letters(), s.replace(" ", ""); t = "".join(c for c, *_ in l); i = t.rfind(s) if last else t.find(s)
    if i < 0: open(os.path.join(OUT, "view.log"), "w").write(the_log()); raise SystemExit("FAIL  %r is not on the screen: %s" % (s, t[:600]))
    part = l[i:i + len(s)]; return sum(x[2] for x in part) / len(part), sum(x[3] for x in part) / len(part)


def omx_state(new):
    Decoder.state = new
    Decoder.log.append(("state", new))
    later(u32(Decoder.cb), Decoder.comp, 0, 0, 0, new, 0)


def decode():
    """a whole picture goes in; pictures come out in the order of their times, two later, as with B-pictures"""
    while Decoder.inputs and Decoder.free_out:
        end = next((i for i, d in enumerate(Decoder.inputs) if d[2] & 0x10), None)
        if end is None: return
        done, Decoder.inputs = Decoder.inputs[:end + 1], Decoder.inputs[end + 1:]
        for *_, b in done: later(u32(Decoder.cb + 4), Decoder.comp, 0, b)
        assert done[0][0][:4] == b"\0\0\0\1" or done[0][0][:3] == b"\0\0\1"
        Decoder.held.append(done[0][1] // 1000); Decoder.held.sort()
        if len(Decoder.held) <= 2: continue
        ms, b, p = Decoder.held.pop(0), Decoder.free_out.pop(0), Decoder.ports[1]
        line, lines = p[14], p[15]
        y = bytearray(bytes([ms // 40 & 255]) * (line * lines)); y[:4] = struct.pack("<I", ms)
        for i in range(p[13], lines): y[i * line:(i + 1) * line] = b"\xEE" * line       # below the picture: never to be seen
        uv = bytes((i & 1) * 100 + 50 for i in range(line)) * (lines // 2)
        uc.mem_write(u32(b + 8), bytes(y) + uv); w32(b + 0x10, len(y) + len(uv)); w32(b + 0x40, 0x10)
        w32(b + 0x38, ms * 1000 & 0xFFFFFFFF, ms * 1000 >> 32) if STORY != "plain" else w32(b + 0x38, 0, 0)      # and one that tells no times
        Decoder.log.append(("picture", ms))
        later(u32(Decoder.cb + 8), Decoder.comp, 0, b)


def on_call(_uc, at, _size, _):
    global updates, last_error
    n = names[(at - STUBS) // 4]
    r = 0
    if n == "EnterCriticalSection":
        o = locks.get(arg(0))
        if o and o[0] is not current:                    # held by a thread that sleeps (os.c holds one while it asks for the network): wait, but never the window's thread
            a, t = arg(0), current
            return pause("a lock", NEVER, lambda: not locks.get(a), lambda: locks.__setitem__(a, (t, 1)))
        locks[arg(0)] = (current, (o[1] if o else 0) + 1); return
    if n == "LeaveCriticalSection":
        o = locks[arg(0)]; assert o[0] is current
        locks[arg(0)] = (current, o[1] - 1) if o[1] > 1 else None; return
    if n == "GetTickCount": r = int(now)
    elif n == "LocalAlloc": r = 0 if arg(1) > Car.memory or arg(1) == NoRoom.size and list(sizes.values()).count(arg(1)) >= 3 else alloc(arg(1))
    elif n == "VirtualQuery":
        a = arg(0); there = [(b, b + n - 1) for b, n in sizes.items() if b <= a < b + n] if not os.path.exists(os.path.join(UNIT, "UH1", "unreadable")) else []
        w32(arg(1), a & ~4095, *((there[0][0] & ~4095, 4, there[0][1] + 1 - (a & ~4095), 0x1000, 4, 0x20000) if there else (0, 0, 4096, 0x10000, 1, 0))); r = 28
    elif n == "ReadProcessMemory": uc.mem_write(arg(2), bytes(uc.mem_read(arg(1), arg(3)))); w32(u32(uc.reg_read(UC_ARM_REG_SP)), arg(3)); r = 1
    elif n == "LocalFree": spare.setdefault(sizes.pop(arg(0)), []).append(arg(0))
    elif n == "memcpy": uc.mem_write(arg(0), bytes(uc.mem_read(arg(1), arg(2)))); return
    elif n == "Sleep": return pause("Sleep", now + max(1, arg(0)))
    elif n == "CreateEventW": r = handle(None); events[r] = bool(arg(2))
    elif n == "EventModify": events[arg(0)] = arg(1) == 3; r = 1
    elif n == "WaitForSingleObject":
        e, ms = arg(0), arg(1)
        if e in mutexes: assert mutexes[e] is None; mutexes[e] = current; uc.reg_write(R[0], 0); return

        def end():
            if events[e]: events[e] = False; return 0
            return 258
        return pause("Wait", now + ms, lambda: events[e], end)
    elif n == "InitializeCriticalSection": pass
    elif n in ("GetSystemTime", "GetLocalTime"): uc.mem_write(arg(0), struct.pack("<8H", 2026, 12, 6, 26, 9, 5, 7, 0))
    elif n == "CreateMutexW": r = handle("mutex"); mutexes[r] = None
    elif n == "ReleaseMutex": mutexes[arg(0)] = None; r = 1
    elif n == "MoveFileW":
        a, b = real(wstr(arg(0))), real(wstr(arg(1)))
        if os.path.exists(a) and not os.path.exists(b): os.rename(a, b); r = 1
    elif n == "GetLastError": r = last_error
    elif n == "CreateFileMappingW":                      # only what the unit has made may be opened; nothing new may stay
        assert arg(0) == 0xFFFFFFFF and arg(2) == 4
        r = handle(None); maps[r] = shared.get(wstr(arg(5))); last_error = 183 if maps[r] else 0
    elif n == "MapViewOfFile": assert arg(1) == 4, "only for reading"; r = maps[arg(0)]
    elif n == "UnmapViewOfFile": assert arg(0) in shared.values(); r = 1
    elif n.startswith("?GetMonitorMode"): assert current is not gui; r = Car.mode; Car.asked_mode += 1
    elif n == "GetModuleFileNameW": wput(arg(1), APP + NAME + ".exe"); r = len(APP) + len(NAME) + 4
    # files
    elif n == "CreateFileW":
        p, w, how = real(wstr(arg(0))), arg(1) & 0x40000000, arg(4)
        if "AAProdigy" in p and p.endswith("view.log"): Car.looks += 1; Car.lookers.add(current.name)
        try: r = handle(open(p, "rb" if not w else "r+b" if how == 3 or how == 4 and os.path.exists(p) else "w+b"))      # 3: OPEN_EXISTING keeps what is there
        except OSError: r, last_error = 0xFFFFFFFF, 2
    elif n == "ReadFile": d = files[arg(0)].read(arg(2)); uc.mem_write(arg(1), d); w32(arg(3), len(d)); r = 1
    elif n == "WriteFile": files[arg(0)].write(bytes(uc.mem_read(arg(1), arg(2)))); w32(arg(3), arg(2)); r = 1
    elif n == "SetFilePointer": files[arg(0)].seek(s32(arg(1)), arg(3)); r = files[arg(0)].tell()
    elif n == "GetFileSize": files[arg(0)].flush() if files[arg(0)].writable() else 0; r = os.fstat(files[arg(0)].fileno()).st_size
    elif n == "FlushFileBuffers": files[arg(0)].flush(); r = 1
    elif n == "CloseHandle":
        f = files.pop(arg(0), None); r = 1
        if hasattr(f, "close"): f.close()
    elif n == "DeleteFileW":
        try: os.remove(real(wstr(arg(0)))); r = 1
        except OSError: pass
    elif n == "CreateDirectoryW":
        try: os.mkdir(real(wstr(arg(0)))); r = 1
        except OSError: pass
    elif n == "GetFileAttributesW": p = real(wstr(arg(0))); r = 0xFFFFFFFF if not os.path.exists(p) else 0x10 if os.path.isdir(p) else 0x80
    elif n == "FindFirstFileW":
        d, _, pat = wstr(arg(0)).rpartition("\\")
        d, (a, _, z) = real(d), pat.lower().partition("*")
        got = sorted((f for f in os.listdir(d) if f.lower().startswith(a) and f.lower().endswith(z)), reverse=True) if os.path.isdir(d) else []      # a stick has no order
        if not got: r = 0xFFFFFFFF
        else: find_data(arg(1), d, got[0]); r = handle([d, got[1:]])
    elif n == "FindNextFileW":
        d, rest = files[arg(0)]
        if rest: find_data(arg(1), d, rest.pop(0)); r = 1
    elif n == "FindClose": files.pop(arg(0)); r = 1
    elif n == "wsprintfW":
        f, k, out, i = wstr(arg(1)), 2, "", 0
        while i < len(f):
            if f[i] != "%": out += f[i]; i += 1; continue
            j = i + 1
            while f[j] in "0123456789": j += 1
            out += wstr(arg(k)) if f[j] == "s" else ("%" + f[i + 1:j + 1]) % arg(k); k += 1; i = j + 1
        wput(arg(0), out); r = len(out)
    elif n == "CreateThread": born.append((arg(2), arg(3), arg(1))); w32(arg(5), 0x500 + len(all_threads) + len(born)); r = thread_handles[0x500 + len(all_threads) + len(born)] = handle(None)
    elif n == "GlobalMemoryStatus": w32(arg(0), 32, 40, 512 << 20, 300 << 20, 0, 0, 1024 << 20, 900 << 20)
    elif n == "CeGenRandom": uc.mem_write(arg(1), os.urandom(arg(0))); r = 1
    # the firewall, and the network: real sockets, but only to where the program has asked leave for
    elif n == "FwpmEngineOpen0": w32(arg(4), 0x99)
    elif n == "FwpmSubLayerAdd0": r = 0x80320009 if bytes(uc.mem_read(arg(1), 16)) == THEIR_SUBLAYER else 0
    elif n == "FwpmFilterAdd0":
        c = u32(arg(1) + 84); assert u32(arg(1) + 80) == 2 and u32(arg(1) + 24) & 8
        if bytes(uc.mem_read(arg(1) + 56, 16)) == THEIR_SUBLAYER: r = 0x8032000C      # FWP_E_WRONG_SESSION
        else: Net.permits.add((u32(c + 24), u32(c + 28 + 24)))
    elif n == "WSAStartup": pass
    elif n == "WSAGetLastError": r = Net.error
    elif n == "gethostbyname":
        name = cstr(arg(0)); Net.calls.append(("name", name)); assert (17, 53) in Net.permits
        if name == "jelly.test" and not Net.cut: a = alloc(40); w32(a, 0, 0, 2 | 4 << 16, a + 16, a + 24, 0, 0x0100007F); r = a
        else: Net.error = 11001
    elif n == "socket": r = 0x700 + 4 * len(Net.calls); Net.calls.append(("socket",)); Net.socks[r] = socket.socket()
    elif n == "ioctlsocket": pass
    elif n == "connect":
        port = int.from_bytes(bytes(uc.mem_read(arg(1) + 2, 2)), "big"); Net.calls.append(("connect", port)); r = 0xFFFFFFFF
        if (6, port) not in Net.permits: Net.error = 10013
        else:
            try: Net.socks[arg(0)].connect(("127.0.0.1", Net.https if port == 443 else port)); Net.error = 10035
            except OSError: Net.error = 10061
    elif n == "select":
        rd, wr, bad, tv = arg(1), arg(2), arg(3), arg(4); a = rd or wr; s = u32(a + 4); ms = u32(tv) * 1000 + u32(tv + 4) // 1000

        def ready():
            if net_ready(s, bool(wr)): w32(a, 1); w32(bad, 0); return 1
            return 0
        return pause("select", now + max(1, ms), lambda: net_ready(s, bool(wr)), ready)
    elif n == "recv":
        try: d = Net.socks[arg(0)].recv(min(arg(2), Net.left) if arg(0) == Net.film else arg(2)); Net.left -= len(d) if arg(0) == Net.film else 0; uc.mem_write(arg(1), d); r = len(d)
        except OSError: r = 0xFFFFFFFF
    elif n == "send":
        d = bytes(uc.mem_read(arg(1), arg(2)))
        if d.startswith((b"GET /Videos/", b"GET /Audio/")): Net.film = arg(0)
        try: Net.socks[arg(0)].sendall(d); r = arg(2)
        except OSError: r = 0xFFFFFFFF
    elif n == "closesocket": Net.socks.pop(arg(0)).close()
    elif n in ("CeSetThreadPriority", "AddVectoredExceptionHandler"): r = 1
    elif n == "LoadLibraryW": name = wstr(arg(0)); r = 0 if name in missing else handle(name); last_error = 126 if not r else 0
    elif n == "?quit@QCoreApplication@@SAXXZ": props["quit"] = 1
    elif n == "GetProcAddressW": name = wstr(arg(1)); r = 0 if name in missing else stub(name)
    # the decoder
    elif n in ("OMX_Init", "OMX_Deinit", "OMXR_SetLogMode"): pass
    elif n == "OMX_FreeHandle": Decoder.log.append(("freed", Decoder.state, sum(len(b) for b in Decoder.buffers.values())))
    elif n == "OMX_GetHandle":
        assert cstr(arg(1)) == "OMX.RENESAS.VIDEO.DECODER.H264"
        assert os.path.exists(os.path.join(DATA, "decoder.try")), "opened without the marker"
        c = Decoder.comp = alloc(0x80); Decoder.cb = arg(3); Decoder.state = 1; Decoder.inputs, Decoder.free_out, Decoder.held, Decoder.buffers = [], [], [], {0: [], 1: []}
        Decoder.ports = {0: [0x60, 0, 0, 0, 4, 2, 0x4000] + [0] * 17, 1: [0x60, 0, 1, 1, 6, 4, 1 << 20] + [0] * 17}      # small ones: pictures come in pieces
        for off, f in ((0x14, "omx.command"), (0x18, "omx.get"), (0x1C, "omx.set"), (0x38, "omx.allocate"), (0x3C, "omx.free"), (0x40, "omx.empty"), (0x44, "omx.fill")): w32(c + off, stub(f))
        w32(arg(0), c); Decoder.log.append(("opened",))
        if Decoder.broken: r = 0x80001000
    elif n == "omx.command": assert arg(1) == 0; omx_state(arg(2)) if arg(2) != 2 or Decoder.state == 3 else setattr(Decoder, "want_idle", True)
    elif n in ("omx.get", "omx.set"):
        what, a = arg(1), arg(2)
        if what == 0x01000004: w32(a + 8, 2, 0)
        elif what == 0x02000001:
            p = Decoder.ports[u32(a + 8)]
            if n == "omx.get": w32(a, *p)
            else:
                p[:] = struct.unpack("<24I", uc.mem_read(a, 96))
                if p[2]: p[6] = p[14] * p[15] * 3 // 2
    elif n == "omx.allocate":
        port, room = arg(2), arg(4)
        b = alloc(0x4C); data = alloc(room); w32(b, 0x4C, 0, data, room); w32(arg(1), b); Decoder.buffers[port].append(b)
        if sum(len(x) for x in Decoder.buffers.values()) == 10 and getattr(Decoder, "want_idle", False): Decoder.want_idle = False; omx_state(2)
    elif n == "omx.free":
        assert Decoder.state == 1, "buffers freed in state %d" % Decoder.state
        b = arg(2); Decoder.buffers[arg(1)].remove(b)
        spare.setdefault(sizes.pop(u32(b + 8)), []).append(u32(b + 8)); spare.setdefault(sizes.pop(b), []).append(b)
    elif n == "omx.fill": assert u32(arg(1) + 0x10) == 0; Decoder.free_out.append(arg(1)); decode()
    elif n == "omx.empty":
        b = arg(1); assert Decoder.state == 3
        Decoder.inputs.append((bytes(uc.mem_read(u32(b + 8), u32(b + 0x10))), u32(b + 0x38) | u32(b + 0x3C) << 32, u32(b + 0x40), b)); decode()
    # Qt
    elif n == "?fromWCharArray@QString@@SA?AV1@PBGH@Z": t = wstr(arg(1), arg(2)); a = alloc(2 * len(t) + 2); wput(a, t); w32(arg(0), a); r = arg(0)
    elif n.startswith("?utf16@"): r = u32(arg(0))
    elif n.startswith("?fromLocalFile"): w32(arg(0), u32(arg(1))); r = arg(0)
    elif n.startswith("?setSource"): props["source"] = wstr(u32(arg(1)))
    elif n == "??0QVariant@@QAA@H@Z": w32(arg(0), 1, arg(1)); r = arg(0)
    elif n == "??0QVariant@@QAA@ABVQString@@@Z": s = alloc(4); w32(s, u32(arg(1))); w32(arg(0), 2, s); r = arg(0)
    elif n.startswith("?setProperty"): props[cstr(arg(1))] = variant(arg(2)); r = 1
    elif n.startswith("?rootObject"): r = 0x7000F000
    elif n.startswith("?connect@"): links[cstr(arg(2))[1:]] = (arg(3), cstr(arg(4))[1:], arg(5)); w32(arg(0), 1); r = arg(0)
    elif n.startswith("?startTimer"): timers[len(timers) + 1] = [arg(1), now + arg(1), arg(0)]; r = len(timers)
    elif n.startswith("?killTimer"): timers[arg(1)][1] = NEVER
    elif n.startswith("?timerId"): r = u32(arg(0))
    elif n.startswith("?installEventFilter@QObject"): links["events"] = arg(1)
    elif n.startswith("?type@QEvent"): r = u32(arg(0))
    elif n.startswith("?key@QKeyEvent"): r = u32(arg(0) + 4)
    elif n.startswith("?isAutoRepeat@QKeyEvent"): r = u32(arg(0) + 8)
    elif n == "?Initialize@QVICIFBuiltInDIM@@QAAXXZ": pass
    elif n.startswith("?update@"): updates += 1
    elif n.startswith("?exec@"): return pause("exec", NEVER)
    elif n == "?getWidgetAttribute@QIVIBuiltInSystemUI@@QBA?AUSystemUI_LayoutInfo@@XZ": w32(arg(1), *layout); r = arg(1)
    elif n.startswith("?requestFullScreenView"): full_asked.append(now)
    elif n.startswith("?requestGetStartUp"): w32(arg(1), 0, 3, 1, 0); r = arg(1)
    elif n.startswith("?registerApp"): tiles.append(wstr(u32(arg(1))))
    # OpenGL ES
    elif n.startswith("gl"):
        Gl.calls[n] = Gl.calls.get(n, 0) + 1
        if n in ("glGetShaderiv", "glGetProgramiv"): w32(arg(2), 1)
        elif n == "glGetIntegerv": w32(arg(1), 7)
        elif n == "glGetVertexAttribiv": w32(arg(2), 0)
        elif n in ("glCreateShader", "glCreateProgram"): r = Gl.calls[n]
        elif n == "glGetUniformLocation": r = {"y": 1, "c": 2, "s": 3}[cstr(arg(1))]
        elif n in ("glEnable", "glDisable") and arg(0) == 0x0BE2: Gl.blend = n == "glEnable"
        elif n == "glBlendFuncSeparate": Gl.mix = tuple(arg(i) for i in range(4))
        elif n == "glGenTextures": w32(arg(1), *range(Gl.textures + 1, Gl.textures + 1 + arg(0))); Gl.textures += arg(0)
        elif n == "glActiveTexture": Gl.unit = arg(0) - 0x84C0
        elif n == "glBindTexture": Gl.bound[Gl.unit] = arg(1)
        elif n in ("glTexImage2D", "glTexSubImage2D"):
            w, h = (arg(3), arg(4)) if n == "glTexImage2D" else (arg(4), arg(5)); Gl.tex[Gl.bound[Gl.unit]] = (w, h, arg(6), arg(8))
        elif n == "glVertexAttribPointer" and arg(0) == 0: Gl.corners = arg(5)
        elif n == "glDrawArrays" and arg(0) == 5:
            Gl.film_drawn = now
            w, h, _k, a = Gl.tex[11]; ms = Own.which(a, Gl.tex[12][3], w, h) if missing else u32(a); Gl.size = struct.unpack("<16f", uc.mem_read(Gl.corners, 64))
            if not Gl.shown or Gl.shown[-1][1] != ms:
                Gl.shown.append((now, ms))
                if len(Gl.shown) % 40 == 1 and not missing:                 # all of it: the picture and nothing from beside it
                    y, uv = bytes(uc.mem_read(a, w * h)), bytes(uc.mem_read(Gl.tex[12][3], w * h // 2))
                    assert w == 736 and set(y[4:]) == {ms // 40 & 255} and uv == bytes((i & 1) * 100 + 50 for i in range(w)) * (h // 2), "a damaged picture"
        elif n == "glDrawArrays": Gl.shapes += arg(2); Gl.quads.append(bytes(uc.mem_read(Gl.corners + 44 * arg(1), 44 * arg(2))))
    # sound: played at the speed of the clock
    elif n == "waveOutOpen": w32(arg(0), 77); f = struct.unpack("<HHI", uc.mem_read(arg(2), 8)); Car.opened, Car.end = f[2], now; Car.log.append(("open", arg(1), f[2]))
    elif n in ("waveOutPrepareHeader", "waveOutUnprepareHeader"): pass
    elif n == "waveOutReset": wave_done.clear(); Car.end = now
    elif n == "waveOutWrite":
        a, length = u32(arg(1)), u32(arg(1) + 4); begin = max(Car.end, now); Car.end = begin + length / 4 / Car.opened * 1000
        Car.writes.append((begin, bytes(uc.mem_read(a, length)))); Car.feeders.add(current.name); wave_done.append((Car.end, arg(1)))
    elif n == "waveOutClose": Car.log.append(("close", now))
    # QtVictoriaIF
    elif n.startswith("?GetInstance@QVICIF"): r = 0x7000F100
    elif "@QVICIFStreamCore@@" in n and not n.startswith("?GetInstance"):
        assert current is gui, "the network framework is called on another thread than the window's"
        if n.startswith("?SetOn"): assert not Net.cb; Net.cb = arg(1); r = 1
        elif n.startswith("?SetOff"): Net.cb = 0; r = 1
        elif n.startswith("?RequestStreamConnection"): Net.calls.append(("register", bytes(uc.mem_read(u32(arg(1)), u32(arg(1) + 4))).decode())); r = 1
        else:
            Net.calls.append(("control", arg(1))); r = 1
            if arg(1) == 0: later(u32(u32(Net.cb) + 8), Net.cb, 0, 0, 0)
    elif n.startswith("?SetOnEventCallback"): Car.listener = arg(1); r = 1
    elif n.startswith("?RequestSetNowPlayingInfo@QVICIFBuiltInDIM"):
        assert current is not gui and not [1 for o in locks.values() if o and o[0] is current], "the driver display is called on the window's thread, or with a lock"
        said = []
        for i in range(1, 6):
            p, k = u32(arg(i)), u32(arg(i) + 4); b = bytes(uc.mem_read(p, k)) if k else b""
            assert not k or (k > 1 and b.find(0) == k - 1), "a length that does not count the 0 at the end: %r" % b
            said.append(b[:-1].decode())
        d = open(real(said[4]), "rb").read() if said[4] else None      # the car reads it now
        assert d is None or 8 <= len(d) <= 153599
        Car.display.append(Told(now, said[:4], said[4].rpartition("\\")[2], Image.open(io.BytesIO(d)).size if d else None, d)); r = 1
    elif n.startswith("?AddEventCallback@QVICIFHUInfo"): Car.hu = arg(1); r = 1
    elif n.startswith("?RequestAudioOutputE"):               # it asks the listener, on the same thread, before it returns
        Car.asked += 1; uc.reg_write(R[0], Car.listener); uc.reg_write(R[1], int(Car.sound_free is True or Car.sound_free is not False and Car.asked >= Car.sound_free)); uc.reg_write(UC_ARM_REG_PC, u32(u32(Car.listener) + 16)); return
    elif n.startswith("?GetWaveDeviceId"): w32(arg(2), 5); r = 1
    elif n.startswith("?ReportStoppedOut"): Car.told += 1; r = 1
    elif n.startswith(("?RequestSetMuteStatus", "?SetOff")): r = 1
    elif n.startswith("??0"): r = arg(0)
    uc.reg_write(R[0], r & 0xFFFFFFFF)


uc.hook_add(UC_HOOK_CODE, on_call, begin=STUBS, end=STUBS + 0xEFFF)


# ---- Qt's side of the signals: the slot is found by name in the program's hand-written meta-object, as Qt does it ----
def slot_id(receiver, name):
    meta = call(u32(u32(receiver)), receiver)
    strings, data = u32(meta + 4), u32(meta + 8)
    text = lambda i: bytes(uc.mem_read(strings + 16 * i + i32(strings + 16 * i + 12), i32(strings + 16 * i + 4))).decode()
    count, at = u32(data + 16), u32(data + 20)
    for i in range(count):
        if text(u32(data + 4 * (at + 5 * i))) + "()" == name: return i, u32(meta + 12)
    raise SystemExit("no slot " + name)


ids = {}


def emit(signal, *values):
    receiver, slot, _how = links[signal]
    if signal not in ids: ids[signal] = slot_id(receiver, slot)
    a = SCRATCH
    w32(a, 0, *[a + 64 + 4 * i for i in range(len(values))])
    if values: w32(a + 64, *values)
    call(ids[signal][1], receiver, 0, ids[signal][0], a)


def advance(ms):
    """lets the unit run for this long; the screen takes a frame 60 times a second"""
    global now, updates, next_frame
    end = now + ms
    while True:
        while pending: threads.append(Thread(*pending.pop(0), "callback"))
        while born:
            fn, a, reserve = born.pop(0)
            t = Thread(fn, (a,), "thread %d" % len(all_threads), reserve); threads.append(t); all_threads.append(t)
        for x in [x for x in wave_done if x[0] <= now]: wave_done.remove(x); w32(x[1] + 16, u32(x[1] + 16) | 1)
        ran = False
        for t in list(threads):
            if t.wake <= now or (t.on and t.on()):
                then, t.on, t.then = t.then, None, None
                run(t, then() if then else None); ran = True
        for i, t in list(timers.items()):
            if t[1] <= now: t[1] = now + t[0]; w32(SCRATCH + 128, i); call(u32(u32(t[2]) + 4 * TIMER_EVENT), t[2], SCRATCH + 128)
        if updates and now >= next_frame: updates = 0; next_frame = now + 1000 / 60; Gl.shapes = 0; Gl.quads = []; emit("afterRendering()"); emit("frameSwapped()")
        if ran and any(t.wake <= now or (t.on and t.on()) for t in threads) or born or pending: continue
        if now >= end: return
        soon = [end] + [t.wake for t in threads if t.wake > now] + [t[1] for t in timers.values() if t[1] > now] + [x[0] for x in wave_done] + ([next_frame] if updates else [])
        now = max(now + .01, min(soon) if not Net.waits else min(min(soon), now + 2)); Net.waits = False


def until(what, ms=20000):
    end = now + ms
    while now < end:
        if what(): return True
        advance(50)
    return bool(what())


def place(state):
    global layout
    layout = {2: (0, 0, 0, 0, 0, 0, 2), 3: (8, 320, 748, 576, 8, 499, 3), 4: (10, 56, 748, 856, 10, 56, 4)}[state]
    emit("notifyWillSetWidgetState()"); advance(100); emit("notifyDidSetWidgetState()"); advance(100)


def controls():
    """the buttons over a film, there for three seconds from now: a tap on an empty place takes them away, or brings them"""
    there = lambda: any(y < layout[5] + 90 for _, _, _, y in letters())      # the title
    if there(): tap(384, 250); advance(600)
    if not there(): tap(384, 250); advance(250)          # else they were just going, and the tap has brought them back


def under_plane():
    """letters that would be seen, but lie where the picture is on the unit's plane, which hides them: in a car it is above the window"""
    at = re.findall(r"\[fake\] (?:place (\d+),(\d+) (\d+)x(\d+)|(away|close))", the_log())
    if not at or at[-1][4] or props.get("hole") != 1: return ""
    x, y, w, h = map(int, at[-1][:4]); return "".join(c[0] for c in letters() if x - 6 < c[2] < x + w + 6 and y - 6 < c[3] < y + h + 6)


def tap_on(s, last=False): tap(*map(int, where(s, last)))
def tap(x, y): emit("finger(int,int,int)", 0, x, y); advance(80); emit("finger(int,int,int)", 1, x, y); advance(40)
def car_button(code, kinds=(6, 7), repeated=0, wait=40):
    """a button of the car, as the unit's Qt gives it to the window: 6 down, 7 up. What the app answers: 1, it was for us"""
    shell, r = links["events"], 0
    for kind in kinds: w32(SCRATCH + 192, kind, code, repeated); r = call(u32(u32(shell) + 4 * EVENT_FILTER), shell, 0, SCRATCH + 192) & 0xFF
    advance(wait); return r


PLAY, PREV, NEXT = 0x01000086, 0x01000082, 0x01000083


def tell_car(who, slot, *a): call(u32(u32(who) + 4 * slot), who, *a)


def unit_memory(name, n):
    """as the unit makes it: its size first, then what a program gets to see. Returns the address of that"""
    a = shared[name] = alloc(n + 4); w32(a, n); return a + 4


def car_can_speak():
    info = unit_memory("UI_FUNCDB_SHAREDINFO_MEMORY", 0x43C4); wput(info + 0x88, "ANDROIDAUTO"); w32(info + 0x80, 1); unit_memory("UI_FUNCDB_QUEUE_FUNCTION_00", 0x2010)


def car_says(word, slow=0):
    """HMIManager calls a function of the car's own Android Auto: written word by word over the call before; the memory keeps it"""
    a = shared["UI_FUNCDB_QUEUE_FUNCTION_00"] + 4
    for i, v in enumerate((0x210000, word)): w32(a + 16 + 4 * i, v); advance(slow)


def the_log():
    d = os.path.join(DATA, "logs")
    return "".join(open(os.path.join(d, f), encoding="latin-1", newline="").read() for f in sorted(os.listdir(d)) if f.endswith(".log"))


EVENT_FILTER, TIMER_EVENT, SCRATCH, all_threads, fails = 5, 6, alloc(256), [], []


def check(what, ok, detail=""):
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "  -> %s" % (detail,)))
    if not ok: fails.append(what)


def start(state=3):
    global layout, gui
    layout = {3: (8, 320, 748, 576, 8, 499, 3), 4: (10, 56, 748, 856, 10, 56, 4)}[state]
    cmd = alloc(256); wput(cmd, '0x00000004 0x%s "" "" 0:3:1:0:0x0a:2' % ID)
    gui = Thread(base + entry, (1, 0, cmd), "GUI"); all_threads.append(gui)
    check("start-up reaches the event loop", run(gui) == "exec" and props["source"].endswith("\\app\\qml\\main.qml"))
    advance(2500)


# ---- the measurement: which moment of the clip is heard at a time, found by the samples themselves ----
def heard(first_ms, pcm):
    """[(from, to, the clip's time minus the clock)] for each stretch of sound"""
    out, at = [], None
    for begin, d in Car.writes:
        s = array.array("h", d)
        near = lambda k: 0 <= k and 2 * k + 960 <= len(pcm) and all(abs(s[i] - pcm[2 * k + i]) <= 6 for i in range(0, 960, 7))
        if at is None or not near(at):
            if not any(s): at = None; continue               # silence at the end
            at = next((k for k in range(0, len(pcm) // 2 - 480) if abs(s[0] - pcm[2 * k]) <= 6 and abs(s[1] - pcm[2 * k + 1]) <= 6 and near(k)), None)
            if at is None: continue
        out.append((begin, begin + 10, first_ms + at / 48 - begin)); at += 480
    return out


def sync(first_ms, pcm, since=0, shown=None):
    """how much later than its sound each picture has come, in ms"""
    parts, late = heard(first_ms, pcm), []
    for t, ms in (Gl.shown if shown is None else shown)[since:]:
        d = next((d for a, b, d in parts if a <= t < b), None)
        if d is not None: late.append(t + d - ms)
    return late


MIDDLE3, MIDDLE4 = (8 + 374, 499 + 397 - 90), (10 + 374, 56 + 856 - 132)      # play and pause over a film
CLIP = "Test clip from USB"


def play_whole(times, first_ms, pcm):
    n, w0 = len(Gl.shown), len(Car.writes)
    tap_on(CLIP)
    check("play: it begins", until(lambda: "[player] begins" in the_log()[-4000:] and Car.writes[w0:], 9000), the_log()[-1500:])
    end = until(lambda: "to the end" in the_log() and not Car.writes[-1][0] > now - 400, 20000); advance(1500)
    got = [ms for _, ms in Gl.shown[n:]]
    check("every picture but the decoder's last two is shown, once and in order: %d of %d" % (len(got), len(times)), end and got == times[:len(got)] and len(got) >= len(times) - 3, (len(got), got[:6], times[:6]))
    late = sync(first_ms, pcm, n + 1)                     # but the first, which is shown as a still until the sound begins
    check("each with its sound: %.0f to %.0f ms after it" % (min(late), max(late)), len(late) > len(got) - 12 and min(late) > -5 and max(late) < 35, late[:20])
    check("the decoder is given back", Decoder.log[-1] == ("freed", 1, 0) if not missing else not Decoder.log and "own decoder closed" in the_log(), Decoder.log[-1:])


def story_own():
    """an IHU 3.0: no decoder of the unit, so the app's own makes the pictures, which come in another order than they are shown"""
    times, first, pcm = clip("a.ts", make_clip.FILM); Own.learn(os.path.join(STICK, "a.ts"), times)
    start(4); play_whole(times, first, pcm)
    check("a unit without the filter's file: the processor, and nothing of the plane", "DecoderFilter" not in the_log() and "unit's filters" not in the_log())
    check("no marker is left for a decoder that is not shared", not os.path.exists(os.path.join(DATA, "decoder.try")))
    n = len(Gl.shown); tap_on(CLIP); check("once more", until(lambda: len(Gl.shown) > n + 30, 9000), the_log()[-1500:])
    place(2); advance(1500); n = len(Gl.shown); advance(400); check("left in the middle: it ends", len(Gl.shown) == n and the_log().count("own decoder closed") == 2, the_log()[-900:])


def story_own_slow():
    """a processor that is too slow for it: 55 ms for a picture that is on the screen for 40"""
    at = int(re.search(r"\sown_quick\s+([0-9a-f]{8,16})\s", open(os.path.join(HERE, "build", "ihu", "Senstream.map")).read())[1], 16) & ~1
    uc.hook_add(UC_HOOK_CODE, lambda *_: pause("decoding", now + 55), begin=at, end=at)      # called before each picture
    times, first, pcm = clip("a.ts", make_clip.FILM); Own.learn(os.path.join(STICK, "a.ts"), times)
    start(4); tap_on(CLIP); check("it begins", until(lambda: len(Gl.shown) > 5, 9000), the_log()[-1500:]); until(lambda: "own decoder closed" in the_log(), 25000)
    whole = [ms for _, ms in Gl.shown if ms >= 0]      # the others were left unsmoothed to save time: ffmpeg has none like them
    check("the pictures stay in their order", len(whole) > 20 and whole == sorted(set(whole)), whole)
    check("more than half of them are shown: %d of %d" % (len(Gl.shown), len(times)), len(Gl.shown) > len(times) / 2)
    check("the film goes on to its end", whole[-1] >= times[-1] - 1000 or Gl.shown[-1][0] - Gl.shown[0][0] > 7000, (whole[-3:], times[-1]))
    w = [t for t, _ in Car.writes]; check("the sound has no gap", max(b - a for a, b in zip(w, w[1:])) < 30, max(b - a for a, b in zip(w, w[1:])))
    late = sync(first, pcm, 1); check("the pictures are at most %.0f ms late" % max(late), max(late) < 250, late)


UPDATE_LIST = re.search(r"(?m)^UpdateList\s*=\s*([^\s;]*)", open(os.path.join(HERE, "app.conf"), encoding="utf-8").read())      # empty or gone: the app does not ask
UPDATE_HOST = UPDATE_LIST and UPDATE_LIST[1] and UPDATE_LIST[1].split("//")[1].split("/")[0]


def update_checked():
    """at every start the app reads the update list once, signed in or not. Then what comes after is looked at without it"""
    if not UPDATE_HOST: advance(10000); check("without a list nothing goes online at start", not Net.calls and not Net.permits, Net.calls); return
    done = until(lambda: "[update]" in the_log(), 20000)
    advance(10000)                                      # the network is given back after a quiet while
    only = all(c[1] in ("https://%s:443/" % UPDATE_HOST, UPDATE_HOST) for c in Net.calls if c[0] in ("register", "name")) and Net.permits <= {(17, 53), (6, 443)}
    check("at start the app goes online only for the update list", done and only, (Net.calls, Net.permits, the_log()[-600:]))
    Net.calls.clear(); Net.permits.clear()
def story_own_sizes():
    """films one after another, each with larger pictures than the one before: the rows of the small ones are given back"""
    films = [(320, 180), (448, 256), (640, 360), (736, 416)]
    for name, (w, h) in zip("abcd", films): clip(name + ".ts", make_clip.PLAIN, "%dx%d" % (w, h))
    pictures = [w * h * 3 // 2 for w, h in films]; held = lambda: [list(sizes.values()).count(p) for p in pictures]

    def play():
        n = the_log().count("own decoder closed"); tap_on(CLIP)
        check("the next clip plays to its end", until(lambda: the_log().count("own decoder closed") > n, 15000), the_log()[-1500:]); advance(500)
    start(4)
    for _ in films[:3]: play()
    check("only the row before the newest is kept: %s" % held(), held() == [0, 6, 6, 0], held())
    NoRoom.size = pictures[3]; play()
    check("no memory for a larger row: said, and none of it is kept: %s" % held(), "no memory for pictures" in the_log() and held()[3] == 0 and held()[2] == 6, held())
    NoRoom.size = 0; n = len(Gl.shown)
    for _ in films: play()
    check("and the next time it has room: %s" % held(), held() == [0, 0, 6, 6] and len(Gl.shown) > n + 100, (held(), len(Gl.shown) - n))


def story_film():
    """clips as Jellyfin makes them; both places, pause"""
    times, first, pcm = clip("b.ts", make_clip.FILM); clip("a.ts", make_clip.PLAIN); open(os.path.join(STICK, "._a.ts"), "w").close()
    start(3)
    check("the page knows its place, and what the banner covers", [props[k] for k in ("safeX", "safeY", "safeWidth", "safeHeight", "freeY")] == [8, 320, 748, 576, 499], props)
    check("it asks for the full screen, and leaves OpenGL as it was", sees("Open in full screen") and not Gl.blend and Gl.mix == (7, 7, 7, 7), screen())
    tap(100, 600); check("a touch beside the button does nothing", not full_asked and not Decoder.log)
    x, y = map(int, where("Full screen", True)); emit("finger(int,int,int)", 0, x, y); check("the button for the full screen asks the unit for it as the finger lands", len(full_asked) == 1)
    place(4); emit("finger(int,int,int)", 1, x, y); advance(100); check("the finger is lifted after the change: the window stayed, and nothing is pressed", "[view] window hidden" not in the_log() and len(full_asked) == 1 and not Decoder.log, the_log()[-900:])
    update_checked(); check("nothing else goes online before the user connects", sees("Connect to Server") and not Net.calls and not Net.permits, Net.calls)
    tap_on(CLIP); check("play: the first clip by name", until(lambda: len(Gl.shown) > 20, 9000) and "clip 1 of 2" in the_log(), the_log()[-1500:])
    l, t, _, _, r_, _, _, _, _, b = Gl.size[:10]
    check("the driver display has the clip, without the name of its file", Car.display and {(*x.lines, x.name) for x in Car.display} == {("Senstream", "", "", "Test clip", "")}, Car.display)
    check("the picture fills the width, in the middle", (round(l), round(r_)) == (10, 758) and abs((t + b) / 2 - 484) < 1 and abs((r_ - l) / (b - t) - 736 / 416) < .01, Gl.size)
    advance(3600); check("the buttons have gone, black is around the film", Gl.shapes == 12 and set(shades()) == {(0, 0, 0)}, (Gl.shapes, set(shades()))); n = Gl.calls["glDrawArrays"]; k = len(Gl.shown); advance(1000)
    check("only the picture is drawn then, at the pace of the screen: %d times, %d pictures" % (Gl.calls["glDrawArrays"] - n, len(Gl.shown) - k), 110 <= Gl.calls["glDrawArrays"] - n <= 124 and 24 <= len(Gl.shown) - k <= 26)
    tap(*MIDDLE4); advance(200); check("the first touch only brings them back", ("close",) not in [x[:1] for x in Car.log] and sees("Test clip"), Gl.shapes)
    tap(*MIDDLE4); advance(300); n, w = len(Gl.shown), len(Car.writes); advance(2000)
    check("the second one pauses: picture and sound stand", Car.log[-1][0] == "close" and len(Gl.shown) <= n and len(Car.writes) == w, (Car.log, len(Gl.shown) - n))
    tap(*MIDDLE4); advance(600); check("and goes on", len(Gl.shown) > n + 8, len(Gl.shown) - n)
    check("the car's play button is for the app, and pauses", car_button(PLAY) == 1); advance(300); n = len(Gl.shown); advance(1000); check("the picture stands", len(Gl.shown) == n, len(Gl.shown) - n)
    car_button(PLAY, (6,), 1); advance(600); check("a button that is held does not count again", len(Gl.shown) == n, len(Gl.shown) - n)
    car_button(PLAY, (7,)); advance(600); check("a press of which only the end is told counts, and it goes on", len(Gl.shown) > n + 8, len(Gl.shown) - n)
    check("another key is not for the app", car_button(0x01000013) == 0)
    place(3); check("made small it goes on", Gl.size[0] > 8 and round(Gl.size[1]) == 499 and round(Gl.size[13]) == 896, Gl.size)
    n = len(full_asked); tap(8 + 748 - 44, 499 + 42); tap(8 + 748 - 44, 499 + 42); check("there is a button for the full screen over the film too", len(full_asked) > n)
    until(lambda: "to the end" in the_log() and Decoder.log[-1][0] == "freed", 15000); advance(1500)
    check("at the end the decoder is given back", Decoder.log[-1] == ("freed", 1, 0), Decoder.log[-1])
    check("its marker is gone", not os.path.exists(os.path.join(DATA, "decoder.try")))
    check("no picture was left out", " 0 left out" in the_log().rpartition("[player] at")[2], the_log().rpartition("[player] at")[2])
    print("---- the second clip"); place(4); play_whole(times, first, pcm)
    check("nor by the pause: what was not heard came again", " 0 left out" in the_log().rpartition("[player] at")[2])
    check("it was the other one", "clip 2 of 2" in the_log())
    advance(6000); check("the logs are on the stick", [f for f in os.listdir(STICK) if f.startswith("view-")] == ["view-0001.log"], os.listdir(STICK))


def story_plain():
    """no B-pictures, from a decoder that does not pass the times on"""
    times, first, pcm = clip("a.ts", make_clip.PLAIN)
    start(4); play_whole(times, first, pcm)


def late_clip(begin=3000):
    """its sound begins 3 s after the picture, has a gap, and ends before the picture does"""
    times, first, pcm = clip("a.ts", make_clip.PLAIN); f = os.path.join(STICK, "a.ts"); d = open(f, "rb").read(); out, gone = [], False
    for k in range(0, len(d), 188):
        p = d[k:k + 188]
        if (p[1] & 31) << 8 | p[2] == 0x101:
            if p[1] & 0x40:
                h = p[4 + (1 + p[4] if p[3] & 0x20 else 0):]; pts = (h[9] >> 1 & 7) << 30 | h[10] << 22 | (h[11] >> 1) << 15 | h[12] << 7 | h[13] >> 1; at = pts // 90 - first
                gone = at < begin or 4200 <= at < 5400 or at >= SECONDS * 1000 - 800
            if gone: continue
        out.append(p)
    open(f, "wb").write(b"".join(out)); return times, first, pcm


def late_checks(times, first, pcm, shows, kept=0):
    got = [ms for _, ms in shows]; check("every picture is shown, in order, from the start without its sound to the end without it: %d of %d" % (len(got), len(times)), got == times[:len(got)] and len(got) >= len(times) - 3 - kept, (len(got), got[:4], got[-4:], times[-1]))
    apart = [t - ms for t, ms in shows[4 + kept:]]; check("at an even pace, also where the sound begins, stops and goes on: %.0f to %.0f ms" % (min(apart), max(apart)), max(apart) - min(apart) < 90, apart[::10])
    late = sync(first, pcm, 2, shows)[2:]; check("%d pictures have sound, and it is theirs: %.0f to %.0f ms" % (len(late), min(late or [99]), max(late or [99])), len(late) > (SECONDS - 5) * 25 - 14 and min(late) > -40 and max(late) < 45, late[:20])
    check("the log says so", "the sound has not begun" in the_log() and the_log().count("the sound goes on at") >= 2 and "there is no sound in it" not in the_log(), the_log()[-1500:])


def story_late():
    """a film whose sound comes late: seen in a car, it stayed silent to its end"""
    times, first, pcm = late_clip(); start(4); tap_on(CLIP)
    check("it ends", until(lambda: "to the end" in the_log() and (Decoder.log[-1:] or [("",)])[0][0] == "freed", 25000), the_log()[-1500:]); late_checks(times, first, pcm, Gl.shown)


def story_late_short():
    """the sound begins 1.5 s after the picture: before the queue of pictures is full"""
    times, first, pcm = late_clip(1500); start(4); tap_on(CLIP)
    check("it ends", until(lambda: "to the end" in the_log() and (Decoder.log[-1:] or [("",)])[0][0] == "freed", 25000), the_log()[-1500:])
    got = [ms for _, ms in Gl.shown]; check("every picture is shown, in order: %d of %d" % (len(got), len(times)), got == times[:len(got)] and len(got) >= len(times) - 3, (len(got), got[:6]))
    late = sync(first, pcm, 2)[2:]; check("and the sound is theirs: %.0f to %.0f ms" % (min(late or [99]), max(late or [99])), len(late) > 60 and min(late) > -40 and max(late) < 45, late[:20])


def story_hw_late():
    """the same on the unit's plane"""
    filter_file(); times, first, pcm = late_clip(); start(4); tap_on(CLIP)
    check("it ends", until(lambda: "to the end" in the_log() and closed() == 1, 25000), the_log()[-1500:]); late_checks(times, first, pcm, plane_shows())


def story_silent():
    """the car does not give its sound"""
    times, _, _ = clip("a.ts", make_clip.FILM); Car.sound_free = False
    start(4); tap_on(CLIP)
    check("the message says how the sound comes back", until(lambda: sees("No sound. Open another app, then Senstream again. Homebrew and Android Auto+ do not count."), 9000), screen())
    until(lambda: Decoder.log and Decoder.log[-1][0] == "freed", 25000)
    got = Gl.shown
    check("the pictures come all the same: %d of %d" % (len(got), len(times)), [ms for _, ms in got] == times[:len(got)] and len(got) >= len(times) - 3, len(got))
    d = [t - ms for t, ms in got[20:]]; check("evenly, by the ticks (within %.0f ms)" % (max(d) - min(d)), max(d) - min(d) < 25)
    check("nothing is played, and the page says why", not Car.writes and "No sound" in the_log() or "no sound" in the_log())


def story_taken():
    """another source takes the sound; the car drives off"""
    times, first, pcm = clip("a.ts", make_clip.FILM)
    start(4); tap_on(CLIP); until(lambda: len(Gl.shown) > 40, 9000)
    Car.sound_free = False; tell_car(Car.listener, 6, 0); t = now; advance(300)
    check("silent at once, and the car is told", Car.log[-1][0] == "close" and Car.log[-1][1] - t < 30 and Car.told == 1, (Car.log, Car.told, t))
    n = len(Gl.shown); advance(1000); check("the film waits, and says so", len(Gl.shown) == n and sees("another source"), screen())
    Car.sound_free = True; tap(*MIDDLE4); k = len(Gl.shown); advance(1500); late = sync(first, pcm, k)
    check("play takes it back, still with its sound: %.0f to %.0f ms after it" % (min(late or [99]), max(late or [99])), len(late) > 25 and min(late) > -5 and max(late) < 35, late[:9])
    tell_car(Car.hu, 2, 3, 1); advance(1200); n, w = len(Gl.shown), len(Car.writes); advance(500)
    check("driving: the picture is gone and the decoder given back, the sound goes on", len(Gl.shown) == n and Decoder.log[-1] == ("freed", 1, 0) and len(Car.writes) > w + 30 and sees("off while driving"), (Decoder.log[-1], len(Car.writes) - w, screen()))
    check("and nothing of the film is on the screen", not any(q for q in [Gl.film_drawn] if q > now - 400), (Gl.film_drawn, now))
    o = Decoder.log.count(("opened",)); tell_car(Car.hu, 2, 0, 0); check("standing: the picture is back", until(lambda: Decoder.log.count(("opened",)) == o + 1 and len(Gl.shown) > n + 20, 19000), the_log()[-900:])
    late = sync(first, pcm, n + 2); check("with its sound: %.0f to %.0f ms after it" % (min(late or [99]), max(late or [99])), len(late) > 10 and min(late) > -5 and max(late) < 45, late[:9])
    tell_car(Car.hu, 2, 3, 1); until(lambda: "to the end" in the_log(), 25000); advance(3000); o = Decoder.log.count(("opened",)); tap_on(CLIP); advance(1500)
    check("driving: none can be started", Decoder.log.count(("opened",)) == o and sees("parked"), screen())
    tell_car(Car.hu, 2, 0, 0); advance(200); tap(*MIDDLE4); check("standing it can", until(lambda: Decoder.log.count(("opened",)) == o + 1, 5000), screen())


def story_refused():
    """the unit has this app among the others (Category 3): refused at first, it asks in other ways."""
    clip("a.ts", make_clip.PLAIN); start(4); check("it is not among the media apps", "category=3" in the_log(), re.findall("start-up info.*", the_log()))
    Car.asked, Car.sound_free = 0, 3; tap_on(CLIP); check("the third question has an answer, and the film plays with its sound", until(lambda: len(Gl.shown) > 40 and len(Car.writes) > 60, 9000), the_log()[-1500:])
    check("the log says what was tried", re.findall(r"\[sound\] way (\d)", the_log()) == ["1", "2"], re.findall(r"\[sound\].*", the_log()))
    logs = os.path.join(UNIT, "HDD3", "homebrew", "logs"); check("its logs are in the folder of the app", os.listdir(logs) == ["Senstream"], os.listdir(logs))


# ---- logs and the id of this install ----
def lines(path): return open(path, encoding="latin-1", newline="").read().splitlines()


SHARED_LOGS = os.path.join(UNIT, "HDD3", "homebrew", "logs", "Senstream")


def story_logs():
    """each run has a first line that says what runs and which install; the files rotate and keep their limits"""
    d = os.path.join(DATA, "logs"); os.makedirs(d); os.makedirs(SHARED_LOGS)
    for i in range(1, 14): open(os.path.join(d, "view-%04d.log" % i), "w").write("old %d\n" % i)
    open(os.path.join(SHARED_LOGS, "view.log"), "w").write("==== the run before\n")
    start(4)
    first = lines(os.path.join(d, "view-0014.log"))[0]
    m = re.search(r"\[log\] Senstream (\S+), build ([0-9a-f]{7}|unknown), run 14, id=([0-9A-F]{4})", first)
    check("the first line: app, version, build, run, id", m, first)
    check("the id is kept", m and open(os.path.join(DATA, "id.txt")).read() == m[3])
    there = lines(os.path.join(SHARED_LOGS, "view.log"))
    check("the shared file is there at once, with the same line", len(there) > 1 and there[0].startswith("==== Senstream view") and there[1] == first, there[:2])
    check("the run before has moved one back", lines(os.path.join(SHARED_LOGS, "view.1.log")) == ["==== the run before"])
    check("this run and the twelve before it are kept", not os.path.exists(os.path.join(d, "view-0001.log")) and os.path.exists(os.path.join(d, "view-0002.log")))
    at = int(re.search(r"\slog_line\s+([0-9a-f]{8,16})\s", open(os.path.join(HERE, "build", "ihu", "Senstream.map")).read())[1], 16) | 1
    text = b"x" * 1000 + b"\0"; p = alloc(1100); uc.mem_write(p, text)
    for i in range(700):
        call(at, 1, p)
        if i % 50 == 49: advance(400)
    last = alloc(32); uc.mem_write(last, b"the last line\0"); call(at, 1, last); advance(400)
    check("a line is on the disk at once, also the last one", "the last line" in the_log()[-200:] and "the last line" in open(os.path.join(SHARED_LOGS, "view.log"), encoding="latin-1").read())
    sizes_ = [os.path.getsize(os.path.join(SHARED_LOGS, n)) for n in os.listdir(SHARED_LOGS)]
    check("a shared file goes on in a new one at 512 kB", len(sizes_) == 3 and max(sizes_) <= 512 * 1024 + 16384, sizes_)


def story_detail():
    """"Detailed log" writes one line about the playing each second; without it there is none"""
    on = os.environ["CPU"] == "A9"
    clip("a.ts", make_clip.PLAIN); settings("detailed_log=1\r\n" if on else ""); start(4)
    tap_on(CLIP); check("it plays", until(lambda: len(Gl.shown) > 90, 9000), the_log()[-1500:]); advance(3000)
    got = re.findall(r"\[detail\] pictures: (\d+) came, (\d+) decoded, (\d+) drawn, (\d+) left out; (\d+) waiting, (\d+) ms of sound waiting, (\d+) kB ahead; the link was silent for (\d+) ms at most", the_log())
    if on: check("a line each second, with pictures in it", len(got) >= 4 and any(int(g[0]) and int(g[2]) for g in got), got)
    else: check("no such line", not got and "[detail]" not in the_log(), got)


# ---- use while driving ----
def settings(text): open(os.path.join(DATA, "settings.txt"), "w").write(text)


def story_driving():
    """allowed by the setting: films start and play while the car moves, and nothing is asked or said"""
    times, first, pcm = clip("a.ts", make_clip.FILM); settings("while_driving=1\r\n"); start(4)
    tell_car(Car.hu, 2, 3, 1); advance(300); tap_on(CLIP)
    check("driving: a film starts", until(lambda: len(Gl.shown) > 40, 9000), screen())
    check("nothing is asked, warned or refused", not sees("parked") and not sees("driving") and not sees("passenger"), screen())
    check("the log says that it is allowed", "[player] a film starts, the car moves; video while driving is allowed" in the_log(), the_log()[-1500:])
    tell_car(Car.hu, 2, 0, 0); advance(500); tell_car(Car.hu, 2, 3, 1); n, o = len(Gl.shown), Decoder.log.count(("opened",)); advance(1500)
    check("the car starts to drive: the picture stays", len(Gl.shown) > n + 25 and Decoder.log.count(("opened",)) == o and not sees("off while driving"), (len(Gl.shown) - n, screen()))
    late = sync(first, pcm, n); check("with its sound", late and min(late) > -5 and max(late) < 45, late[:9])


def story_damaged():
    """a value that is not the written 1 means blocked"""
    clip("a.ts", make_clip.PLAIN); settings("while_driving=11\r\n"); start(4)
    tell_car(Car.hu, 2, 3, 1); advance(300); tap_on(CLIP); advance(1500)
    check("driving: no film", not Gl.shown and not Decoder.log and sees("parked"), screen())
    tell_car(Car.hu, 2, 0, 0); advance(200); tap(*MIDDLE4)
    check("standing it plays", until(lambda: len(Gl.shown) > 40, 9000), screen())
    check("and the log says that it was blocked, and the car stood", "[player] a film starts, the car does not move; video while driving is blocked" in the_log() and "the car moves; video" not in the_log(), the_log()[-1500:])


# ---- silence while the navigation of Android Auto+ speaks ----
AA_LOG = os.path.join(UNIT, "HDD3", "homebrew", "logs", "AAProdigy")


def aa_says(what):
    os.makedirs(AA_LOG, exist_ok=True)
    open(os.path.join(AA_LOG, "view.log"), "ab").write(b"  12.000       [sound] directions %s\r\n" % what.encode())


def silent(w): return not any(w[1])


def loudness(first_ms, pcm, shift, w):
    """how loud a buffer is against the same moment of the clip; shift: the clip's time minus the clock, as before the silence"""
    s, k = array.array("h", w[1]), int((w[0] + shift - first_ms) * 48)
    return sum(map(abs, s)) / max(1, sum(map(abs, pcm[2 * k:2 * k + len(s)])))


def spoken(first, pcm):
    aa_says("starts"); aa_says("stops"); aa_says("starts")      # old lines: they were there before anything played
    open(os.path.join(AA_LOG, "view.log"), "ab").write(b"==== AAProdigy view\r\n")
    start(4); tap_on(CLIP); check("a film plays", until(lambda: len(Gl.shown) > 40, 9000), the_log()[-1500:]); advance(1500)
    check("old lines are nothing: it is heard", not any(map(silent, Car.writes[-100:])), None)
    shift = heard(first, pcm)[-1][2]
    n = len(Car.writes); aa_says("starts"); advance(2000)
    return n, shift


def story_hush():
    times, first, pcm = clip("a.ts", make_clip.FILM)
    n, shift = spoken(first, pcm)
    mid = Car.writes[n + 60:]; shows = len(Gl.shown)
    check("a direction is spoken: nothing but zeros reaches the device", len(mid) > 100 and all(map(silent, mid)), [i for i, w in enumerate(Car.writes[n:]) if not silent(w)][-5:])
    down = [loudness(first, pcm, shift, w) for w in Car.writes[n:n + 60]]
    part = [v for v in down if .1 < v < .9]
    check("it goes down over about 100 ms, not at once", 6 <= len(part) <= 12 and part == sorted(part, reverse=True), [round(v, 2) for v in down])
    check("the log says so", "[sound] silent: the navigation speaks" in the_log(), the_log()[-1500:])
    advance(500); check("the film goes on", len(Gl.shown) > shows + 8, len(Gl.shown) - shows)
    n = len(Car.writes); aa_says("stops"); advance(2500)
    up = [loudness(first, pcm, shift, w) for w in Car.writes[n:]]
    check("it has ended: the sound is back, where the film is by now", all(.95 < v < 1.05 for v in up[-100:]), [round(v, 2) for v in up[-100::10]])
    part = [v for v in up if .1 < v < .9]
    check("it comes up over about 100 ms", 6 <= len(part) <= 12 and part == sorted(part), [round(v, 2) for v in part])
    check("the log says that too", "[sound] not silent any more" in the_log(), the_log()[-1500:])
    check("the file is not read by the thread that feeds the sound", Car.lookers and Car.feeders and not Car.lookers & Car.feeders, (Car.lookers, Car.feeders))
    n = Car.looks; tap(*MIDDLE4); tap(*MIDDLE4); advance(500); n = Car.looks; advance(2000)
    check("paused: the file is left alone", "[player] paused" in the_log() and Car.looks == n, (Car.looks, n))


def story_hush_off():
    times, first, pcm = clip("a.ts", make_clip.FILM); settings("navigation_prompts=0\r\n")
    n, shift = spoken(first, pcm)
    loud = [loudness(first, pcm, shift, w) for w in Car.writes[n:]]
    check("the setting is off: the sound is as before", len(loud) > 100 and all(.95 < v < 1.05 for v in loud), (min(loud), max(loud)))
    check("and the file is not read", not Car.looks and "navigation speaks" not in the_log(), Car.looks)


def story_handover():
    """another source takes the sound while nothing plays here, and the car does not give it back at the first question"""
    clip("a.ts", make_clip.FILM)
    start(4); tap_on(CLIP); until(lambda: len(Gl.shown) > 40, 9000); tap(*MIDDLE4); advance(500)
    check("paused: the sound is still ours", Car.log[-1][0] == "close" and Car.told == 0, (Car.log, Car.told))
    Car.sound_free = False; tell_car(Car.listener, 6, 0); advance(300)
    check("taken while nothing plays: the car is told, once", Car.told == 1, Car.told)
    n = len(Car.writes); tap(*MIDDLE4); advance(700)
    check("the first question is refused: no sound yet", len(Car.writes) == n)
    Car.sound_free = True
    check("it is asked again, and the film has its sound", until(lambda: len(Car.writes) > n + 50, 3000) and "No sound" not in the_log(), the_log()[-500:])


def story_backing():
    """the reversing camera comes up while a film plays: it waits, and goes on when the camera is gone"""
    info = unit_memory("UI_FUNCDB_SHAREDINFO_MEMORY", 0x43C4); wput(info + 0x88, "ANDROIDAUTO"); w32(info + 0x80, 1)
    q = unit_memory("UI_FUNCDB_QUEUE_FUNCTION_00", 0x2010); w32(q, 0x2000); w32(q + 16, 0x210000, 0)
    Car.mode = 6; clip("a.ts", make_clip.PLAIN); start(4); advance(2500); tap_on(CLIP); check("a word from before the app was there is no news", until(lambda: len(Gl.shown) > 40, 9000), screen())
    still = lambda: (advance(300), len(Gl.shown), advance(1000), len(Gl.shown))
    waits = lambda: (lambda x: x[1] == x[3])(still())
    goes = lambda: until(lambda k=len(Gl.shown): len(Gl.shown) > k + 20, 3000)
    Car.mode = 1; advance(1000); car_says(4); check("the camera was up when the very first film began: that is not taken for the normal picture", until(lambda k=len(Gl.shown): len(Gl.shown) > k + 60, 9000), screen())
    w32(q + 16, 0x210004, 0); advance(50); w32(q + 16, 0x210000); advance(1); w32(q + 20, 4); advance(100); check("a call that is still being written is not taken for a 0", goes())
    car_says(0); t = now; a = len(Car.log); advance(100); check("R is chosen: the film waits before the camera is there, and says why", waits() and sees("Paused while backing") and Car.log[a][0] == "close", (screen(), Car.log[a:]))
    Car.mode = 6; advance(9000); check("as long as the camera is up", waits())
    Car.mode = 1; advance(4000); check("the display's mode is back, but the camera is still there until the car says so: seen in a car", waits())
    car_says(4); check("and goes on by itself", goes() and not sees("while backing"), screen())
    Car.mode = 6; check("R once more, without a word: the display's mode tells", waits()); Car.mode = 1; check("on again", goes())
    car_says(1); check("no mode, but words", waits()); car_says(4); check("on again after a word too", goes())
    controls(); tap(40, 100); advance(1500); tap_on(CLIP); check("the clip from the start, before it is at its end", goes())
    car_says(0); advance(500); Car.mode = 6; advance(1000); Car.mode = 1; advance(20000); check("the word that it is over does not come", waits()); check("after half a minute it goes on without", until(lambda k=len(Gl.shown): len(Gl.shown) > k + 20, 15000)); car_says(4)
    controls(); tap(*MIDDLE4); check("paused by hand", waits()); Car.mode = 6; advance(1500); Car.mode = 1; check("it stays paused after the camera", waits()); tap(*MIDDLE4); check("until play is pressed", goes())
    controls(); tap(40, 100); advance(1500); tap_on(CLIP); check("and once more", goes())
    Car.mode = 6; advance(1000); car_button(PLAY, wait=0); car_button(PLAY); advance(500); Car.mode = 1; check("play and pause pressed at once meanwhile: the pause is the driver's now", waits()); tap(*MIDDLE4); check("and play goes on", goes())
    Car.mode = 6; advance(1000); Car.sound_free = False; tell_car(Car.listener, 6, 0); advance(300); Car.mode = 1; check("another source took the sound meanwhile: it stays paused", waits()); Car.sound_free = True; tap(*MIDDLE4); goes()
    controls(); tap(40, 100); advance(1500); tap_on(CLIP); check("the clip from the start", goes())      # it may be at its end by now
    tell_car(Car.hu, 2, 3, 1); advance(1000); check("driving still takes the picture away", sees("off while driving"), screen()); tell_car(Car.hu, 2, 0, 0)
    advance(11000); controls(); tap(40, 100); advance(500); car_says(0); advance(500); tap_on(CLIP); check("a word while nothing played does not hold up the next film", until(lambda k=len(Gl.shown): len(Gl.shown) > k + 60, 9000), screen()); controls(); tap(40, 100); advance(500)
    car_says(4); advance(500); car_says(0); Car.mode = 6; advance(500); tap_on(CLIP); advance(3000); check("a film that is started under the camera waits", waits(), screen()); Car.mode = 1; advance(2000); check("until the car says that it is over", waits()); car_says(4); check("then it plays", goes())
    q1 = unit_memory("UI_FUNCDB_QUEUE_FUNCTION_01", 0x2010); w32(q1, 0x2000); w32(q1 + 16, 0x210000, 0); wput(info + 0x88 + 128, "ANDROIDAUTO"); w32(info + 0x80, 2); advance(2500); check("a 0 that is found late is no news by itself", goes())
    Car.mode = 6; advance(1500); Car.mode = 1; advance(3000); check("but with the camera it is: the word that it is over is waited for", waits()); w32(q1 + 20, 4); check("and heard", goes()); controls(); tap(40, 100); advance(500)
    check("nothing of it stays on the disk", not os.path.exists(os.path.join(DATA, "mode.try")))


def story_covered():
    """films that start while the reversing camera is up already, and the car's last word is an old one: its picture must not stay the normal one"""
    info = unit_memory("UI_FUNCDB_SHAREDINFO_MEMORY", 0x43C4); wput(info + 0x88, "ANDROIDAUTO"); w32(info + 0x80, 1)
    q = unit_memory("UI_FUNCDB_QUEUE_FUNCTION_00", 0x2010); w32(q, 0x2000); w32(q + 16, 0x210000, 4)
    plays = lambda ms=5000: until(lambda k=len(Gl.shown): len(Gl.shown) > k + 20, ms)
    waits = lambda: (advance(300), len(Gl.shown), advance(1000), len(Gl.shown))[1::2]
    stands = lambda: (lambda x: x[0] == x[1])(waits())
    again = lambda: (controls(), tap(40, 100), advance(1000), tap_on(CLIP))
    Car.mode = 6; clip("a.ts", make_clip.PLAIN); start(4); advance(2500); tap_on(CLIP); check("a film starts under the camera, the last word is an old 4", plays(9000), screen())
    Car.mode = 1; advance(1000); car_says(3); check("the next word that nothing covers makes it go on", plays(), screen())
    Car.mode = 6; again(); advance(2000); Car.mode = 1; advance(1000); car_says(4); check("the same for the next film", plays(), screen())
    Car.mode = 6; again(); advance(2000); car_says(3); advance(1500); Car.mode = 1; check("a word from before the display changed ends nothing: which picture is the camera's is not known, so it waits", stands()); tap(*MIDDLE4); check("until play is pressed", plays(), screen())
    Car.mode = 1; again(); advance(2000); car_says(4); advance(1500); Car.mode = 6; advance(4000); check("nor does it let a film play behind the camera", stands()); Car.mode = 1; check("which goes on after it", plays(), screen())
    car_says(0); advance(300); Car.mode = 6; advance(1500); check("a whole time in reverse: it waits", stands()); Car.mode = 1; advance(1500); check("until the word", stands()); car_says(4); check("and goes on", plays())
    Car.mode = 6; again(); advance(2000); check("now the normal picture is known: a film under the camera waits", stands(), screen()); Car.mode = 1; check("and goes on after it", plays(), screen())


def story_broken():
    """no stick; the closed unexpectedly in the decoder; it does not open; then it does"""
    open(os.path.join(DATA, "decoder.try"), "w").write("1"); missing.add("?GetInstance@QVICIFBuiltInDIM@@SAPAV1@XZ"); open(os.path.join(DATA, "mode.try"), "w").write("1")
    start(4); tap_on(CLIP); advance(300); check("after a run that ended there play only warns", sees("closed unexpectedly") and not Decoder.log, screen())
    tap(*MIDDLE4); advance(500); check("without a stick it says what is needed", sees("USB stick") and not Decoder.log, screen())
    clip("a.ts", make_clip.PLAIN); Car.memory = 3 << 20; tap(*MIDDLE4); advance(500); check("without memory for the smallest buffer it says so", sees("Not enough memory") and not Decoder.log, screen())
    Decoder.broken, Car.memory = 1, 8 << 20
    tap(*MIDDLE4); check("a decoder that does not open: the page says so, the sound goes on", until(lambda: sees("error decoding"), 9000) and until(lambda: len(Car.writes) > 100, 3000), screen())
    check("with half of the memory it plays, and the log says so", "gives only 7168 kB to fetch ahead into, not 14336" in the_log(), the_log()[-900:])
    check("the display is not asked for its mode when the app ended there before", "its mode: it is left alone" in the_log() and not Car.asked_mode, Car.asked_mode)
    check("no marker stays behind", not os.path.exists(os.path.join(DATA, "decoder.try")))
    until(lambda: "to the end" in the_log(), 15000); advance(4000); Decoder.broken = 0; n = len(Gl.shown)
    if sees(CLIP): tap_on(CLIP)
    else: tap(*MIDDLE4)
    check("the next time it works", until(lambda: len(Gl.shown) > n + 20, 9000), screen())
    check("a unit without the driver display is left alone, and that is said once", not Car.display and the_log().count("[dim]") == 1 and "cannot be reached" in the_log(), the_log()[-900:])


def story_leave():
    """the app leaves the screen at every bad moment: with the sound going on, and without"""
    clip("a.ts", make_clip.FILM); open(os.path.join(DATA, "settings.txt"), "w").write("play_in_background=0\r\n"); start(4)
    for ms in (0, 30, 150, 400, 900, 2500):
        tap_on(CLIP); advance(ms); place(2); advance(1500); o = Decoder.log.count(("opened",)); f = sum(x[0] == "freed" for x in Decoder.log); w = len(Car.writes); advance(400)
        check("left %4d ms after play: decoder given back, silent" % ms, o == f and len(Car.writes) == w and not os.path.exists(os.path.join(DATA, "decoder.try")), (o, f, Decoder.log[-4:]))
        place(4); advance(200)
    n = len(Gl.shown); tap_on(CLIP); check("it still plays afterwards", until(lambda: len(Gl.shown) > n + 20, 9000), the_log()[-1500:])


def story_behind():
    """the app leaves the screen while a film plays: its sound goes on, and the picture is there again when it is back"""
    times, first, pcm = clip("a.ts", make_clip.PLAIN); start(4)
    for ms in (30, 400, 1500):
        tap_on(CLIP) if sees(CLIP) else None; advance(ms); place(2); advance(1200); w, n = len(Car.writes), len(Gl.shown); advance(600)
        check("left %d ms after play: the sound goes on, the decoder is given back" % ms, len(Car.writes) > w + 30 and len(Gl.shown) == n and Decoder.log[-1:] in ([("freed", 1, 0)], []), (len(Car.writes) - w, Decoder.log[-2:]))
        place(4); check("back: the picture is there", until(lambda: len(Gl.shown) > n + 15, 9000), the_log()[-900:]); late = sync(first, pcm, n + 2)
        check("with its sound: %.0f to %.0f ms after it" % (min(late or [99]), max(late or [99])), len(late) > 8 and min(late) > -5 and max(late) < 45, late[:9])
    place(2); check("it ends by itself", until(lambda: "to the end" in the_log(), 20000)); advance(3000); w = len(Car.writes); advance(500); check("and is silent then", len(Car.writes) == w)


def story_stays():
    """hidden, and Android Auto+ is refused the sound for its music: the app stays and its sound goes on. In a car the display stood still after a hidden app had ended itself"""
    os.makedirs(AA_LOG, exist_ok=True); clip("a.ts", make_clip.FILM); start(4); tap_on(CLIP); until(lambda: len(Gl.shown) > 40, 9000); place(2); advance(1000)
    for _ in range(3): open(os.path.join(AA_LOG, "view.log"), "ab").write(b"  13.000       [sound] asked the car for its sound: 1, it is another's\r\n"); advance(1000)
    w, n = len(Car.writes), len(Gl.shown); advance(600); check("the sound goes on", len(Car.writes) > w + 30, (len(Car.writes) - w, the_log()[-500:]))
    place(4); check("back: the picture is there", until(lambda: len(Gl.shown) > n + 15, 9000), the_log()[-700:])


# ---- what is around the film ----
def around(which): open(os.path.join(DATA, "settings.txt"), "w").write("film_background=%d\r\n" % which)


def decoded(path, w=736, h=416):
    raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", path, "-map", "0:v", "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "nv12", "-"]); n = w * h * 3 // 2
    return [raw[i:i + n] for i in range(0, len(raw), n)]


def rgb_of(pic, x, y, w=736, h=416):                      # the mean of what is around there: the light is softer than the picture
    Y = U = V = k = 0
    for b in range(max(0, y - 20), min(h, y + 20), 4):
        for a in range(max(0, x - 55), min(w, x + 55), 4): c = w * h + b // 2 * w + a // 2 * 2; Y += pic[b * w + a]; U += pic[c]; V += pic[c + 1]; k += 1
    Y, U, V = (Y / k - 16) * 1.1644, U / k - 128, V / k - 128
    return [max(0, min(255, v)) for v in (Y + 1.596 * V, Y - .3918 * U - .813 * V, Y + 2.0172 * U)]


def light_fits(pic, off=45, by=.7):
    """the light above and below the film against its own top and bottom edge, at five places"""
    c, bad = corners(), []
    for edge, row in ((274, 20), (694, 396)):
        for x in (100, 240, 384, 520, 660):
            got = min((p for p in c if abs(p[1] - edge) < 2), key=lambda p: abs(p[0] - x), default=None)
            if not got: return ["nothing is drawn there"]
            want = [min(255, by * v) for v in rgb_of(pic, int((got[0] - 10) / 748 * 736), row)]
            if max(abs(a - b) for a, b in zip(got[2], want)) > off: bad.append((edge, x, got[2], [round(v) for v in want]))
    return bad


def test_picture(ms, times): return pictures[min(range(len(times)), key=lambda i: abs(times[i] - ms))]


def story_glow():
    """light around the film, on the processor's way: the app has the pictures itself"""
    global pictures
    filter_file(); os.remove(os.path.join(UNIT, "Windows", "DecoderFilterH264.dll")); missing.add("libomxr_core.dll")
    times, _, _ = clip("a.ts", make_clip.PLAIN); pictures = decoded(os.path.join(STICK, "a.ts")); Own.learn(os.path.join(STICK, "a.ts"), times); around(1)
    start(4); tap_on(CLIP); check("it plays", until(lambda: len(Gl.shown) > 90, 9000), the_log()[-1500:])
    bad = light_fits(test_picture(Gl.shown[-10][1], times)); check("the light has the colours of the film's edges", len(bad) <= 2, bad)
    far = [c for _, y, c in corners() if y < 60]; check("far from it there is almost none", far and max(max(c) for c in far) < 30, far[:5])
    check("a tap in the middle brings the controls", True); tap(*MIDDLE4); advance(200); check("they are there", sees("Test clip"), screen())
    tap(384, 200); advance(500); check("a tap on an empty place takes them away, and the film goes on", not sees("Test clip") and "[player] paused" not in the_log(), screen())
    tap(384, 200); advance(300); check("and one more brings them", sees("Test clip"), screen()); tap(*MIDDLE4); advance(300)
    check("the button pauses", "[player] paused" in the_log()); tap(384, 200); advance(500); check("the controls of a film that stands can be sent away as well", not sees("Test clip"), screen())
    tap(384, 200); advance(300); tap(*MIDDLE4); n = len(Gl.shown); check("it goes on", until(lambda: len(Gl.shown) > n + 10, 3000))


# ---- an IHU 3.0 with the unit's filters: tests/fake_plane.c stands in for graph30.c ----
def memory(kind, colours=416, turned=0):
    """what the unit's decoder leaves in memory: rows of 2048, the colours `colours` rows after the light"""
    global pictures
    times, _, _ = clip("a.ts", kind); pictures = decoded(os.path.join(STICK, "a.ts")); size = 2048 * (colours + 208); some = pictures[::25]; out = [struct.pack("<4I", len(some), size, 0, 0)]
    for p in some:
        b = bytearray(b"\x55" * size)
        for j in range(416): b[2048 * j:2048 * j + 736] = p[736 * j:736 * j + 736]
        for j in range(208):
            r = p[736 * (416 + j):736 * (417 + j)]
            if turned: r = bytes(x for i in range(0, 736, 2) for x in (r[i + 1], r[i]))
            b[2048 * (colours + j):2048 * (colours + j) + 736] = r
        out.append(bytes(b))
    open(os.path.join(UNIT, "UH1", "memory"), "wb").write(b"".join(out)); return times


def story_hw_glow():
    """the unit's pictures can be read: the light follows them"""
    around(1); os.makedirs(os.path.join(UNIT, "UH1"), exist_ok=True); times = memory(make_clip.PLAIN, 1088, 1); film_on_plane(make_clip.PLAIN)
    check("the place of the colours is found by a picture that is decoded twice", until(lambda: "the colours follow the film" in the_log(), 9000) and "1088 rows on, order vu" in the_log(), the_log()[-1500:])
    advance(700); check("the second decoder is closed then", "[look] the second decoder is closed" in the_log())
    for _ in range(3):
        advance(1000); ms = plane_shows()[-8][1]; bad = light_fits(pictures[(ms - times[0]) // 1000 * 25]); check("the light has the colours of the film's edges at %d ms" % ms, len(bad) <= 2, bad)
    check("the film is not held up", until(lambda: "to the end" in the_log() and closed() == 1, 20000)); got = [m for _, m in plane_shows()]; check("each picture once, in order", got == times[:len(got)] and len(got) >= len(times) - 1, (len(got), len(times)))


def story_hw_glow_light():
    """only the light of the unit's pictures can be read"""
    around(2); os.makedirs(os.path.join(UNIT, "UH1"), exist_ok=True); times = memory(make_clip.PLAIN, 777); film_on_plane(make_clip.PLAIN)
    check("it says so", until(lambda: "the unit's picture can be read: light 0 tenths apart" in the_log(), 9000) and "colours follow the film" not in the_log(), the_log()[-1500:])
    check("the film goes on to its end", until(lambda: "to the end" in the_log() and closed() == 1, 20000)); check("and the second decoder is closed", the_log().count("[look] the second decoder is closed") == 1)


def decodes(long=0):
    """when the second decoder began each picture (own_quick is called before each one); long: so many ms it takes"""
    at = int(re.search(r"\sown_quick\s+([0-9a-f]{8,16})\s", open(os.path.join(HERE, "build-fake", "ihu", "Senstream.map")).read())[1], 16) & ~1
    began = []

    def one(*_):
        began.append(now)
        if long: pause("decoding", now + long)
    uc.hook_add(UC_HOOK_CODE, one, begin=at, end=at)
    return began


def story_hw_glow_follow():
    """nothing of them can be read, as in a car: the whole pictures are decoded once more"""
    began = decodes(); around(1); os.makedirs(os.path.join(UNIT, "UH1"), exist_ok=True); times = memory(make_clip.PLAIN); stick("unreadable"); first, pcm = film_on_plane(make_clip.PLAIN)[1:]
    check("it says so", until(lambda: "whole pictures are decoded here once more" in the_log(), 9000), the_log()[-1500:])
    until(lambda: plane_shows() and plane_shows()[-1][1] >= times[115], 9000); bad = light_fits(pictures[100]); check("the light has the colours of the last whole picture", len(bad) <= 2, bad)
    whole_film(times, first, pcm); check("the second decoder is closed", "the second decoder is closed" in the_log())
    check("only the whole pictures were decoded: %d of %d" % (len(began), len(times)), 2 <= len(began) <= (len(times) + 49) // 50, len(began))
    check("the log says what is around the film", the_log().count("[glow] around the film: light, brightness 60") == 1, the_log()[-900:])


def story_hw_glow_keys():
    """a picture takes 600 ms: after it the second decoder does nothing for six times as long, so it keeps to a seventh of one core"""
    began = decodes(600); around(1); os.makedirs(os.path.join(UNIT, "UH1"), exist_ok=True); times = memory(make_clip.PLAIN); stick("unreadable"); first, pcm = film_on_plane(make_clip.PLAIN)[1:]
    whole_film(times, first, pcm)
    gaps = [b - a for a, b in zip(began, began[1:])]; share = 600 * len(gaps) / max(1, began[-1] - began[0])
    check("%d pictures, at least %.0f ms from one to the next" % (len(began), min(gaps or [0])), len(began) >= 3 and min(gaps) >= 7 * 600 - 20, gaps[:12])
    check("%.0f %% of one core" % (100 * share), share <= .15, share)
    said = [int(v) for v in re.findall(r"\[look\] last \d+ s: \d+ pictures looked at, their decoding took (\d+) % of one core", the_log())]
    check("the log says it each 10 s: %s" % said, said and max(said) <= 15, the_log()[-900:])


def light_lag(keys, changes):
    """a film that is red and blue by turns, 4 s each. When the light's colour turns, against the time of the key picture that shows the turn first"""
    around(1); os.makedirs(os.path.join(UNIT, "UH1"), exist_ok=True); memory(make_clip.PLAIN); stick("unreadable"); filter_file()
    make_clip.run(["-f", "lavfi", "-i", "color=c=red:s=736x416:r=25:d=%d,drawbox=c=blue:t=fill:enable='gte(mod(t,8),4)'" % SECONDS, "-f", "lavfi", "-i", "anoisesrc=r=48000:a=0.3:seed=5:d=%d" % SECONDS]
                  + make_clip.video(make_clip.PLAIN) + keys + make_clip.SOUND, os.path.join(STICK, "a.ts"))
    start(4); tap_on(CLIP); check("it plays", until(lambda: len(plane_shows()) > 5, 9000), the_log()[-1500:])
    first, turns, blue = plane_shows()[0][1], [], False
    while plane_shows()[-1][1] - first < (SECONDS - 1) * 1000:
        advance(100)
        near = [c for _, y, c in corners() if abs(y - 274) < 2 or abs(y - 694) < 2]
        if near and max(max(c) for c in near) > 30 and (sum(c[2] - c[0] for c in near) > 0) != blue: blue = not blue; turns.append(plane_shows()[-1][1] - first)
    lag = [t - k for t, k in zip(turns, changes)]
    check("the light turns at most 0.5 s from each key picture with a new colour: %s ms" % lag, len(turns) == len(changes) and max(map(abs, lag)) <= 500, (turns, changes))


def story_hw_glow_lag(): light_lag(["-g", "125", "-keyint_min", "125", "-sc_threshold", "0"], [5000, 10000, 15000])      # a key picture each 5 s, as Jellyfin makes them
def story_hw_glow_cuts(): light_lag(["-g", "250", "-sc_threshold", "0", "-force_key_frames", "expr:gte(t,n_forced*4)"], [4000, 8000, 12000, 16000, 20000])


def story_hw_glow_again():
    """the filters are joined anew while the look thread is in the middle of a step to its last value: what is ready must stay in order"""
    at = lambda name, of="look": int(re.search(r"\s%s\s+([0-9a-f]{8,16})\s+%s\.o" % (name, of), open(os.path.join(HERE, "build-fake", "ihu", "Senstream.map")).read())[1], 16) & ~1
    counter, ready, now_c, give = at("nexts"), at("next"), at("now_c"), at("glow_give", "glow"); from_c = at("from_c"); held = []

    def one(*_):
        if held or uc.reg_read(R[0]) != now_c or not shown() >= 3000 or s32_at(counter) <= 0 or bytes(uc.mem_read(now_c, 432)) != bytes(uc.mem_read(ready, 432)) or bytes(uc.mem_read(from_c, 432)) == bytes(uc.mem_read(ready, 432)): return      # equal to the next and not so before: the last step
        held.append(now); pause("glow_give", now + 5000)
    shown = lambda: plane_shows()[-1][1] - plane_shows()[0][1] if plane_shows() else 0
    s32_at = lambda a: s32(u32(a))
    uc.hook_add(UC_HOOK_CODE, one, begin=give, end=give)
    around(1); os.makedirs(os.path.join(UNIT, "UH1"), exist_ok=True); memory(make_clip.PLAIN); stick("unreadable"); film_on_plane(make_clip.PLAIN)
    check("the look thread is held in its last step", until(lambda: held, 12000), the_log()[-900:])
    place(3); least = []
    for _ in range(160): advance(50); least.append(s32_at(counter))
    check("the filters were joined anew meanwhile", the_log().count("[fake] open") >= 2, the_log()[-900:])
    check("what is ready is counted in order: %d to %d" % (min(least), max(least)), min(least) >= 0 and max(least) <= 4, sorted(set(least)))
    place(4); advance(6000)
    counted = [int(n) for n in re.findall(r"second decoder is closed, (\d+) pictures", the_log())]; check("and nothing beside it is written over: %s pictures counted" % counted, counted and max(counted) < 100, counted)


def story_hw_backing_pick():
    """the camera is up while the film is fetched anew, and the car refuses the video plane: the film is asked for again, and still waits"""
    film = "f" * 32
    make_clip.run(["-f", "lavfi", "-i", "testsrc2=s=736x416:r=25:d=70", "-f", "lavfi", "-i", "anoisesrc=r=48000:a=0.3:seed=5:d=70"] + make_clip.video(make_clip.PLAIN) + make_clip.SOUND, os.path.join(OUT, "film.ts"))
    car_can_speak(); Car.mode = 1; filter_file(); os.makedirs(os.path.join(UNIT, "UH1"), exist_ok=True); asked = []
    made_server({"/Videos/": open(os.path.join(OUT, "film.ts"), "rb").read()}, {film: {"Id": film, "Name": "Slow Film", "Type": "Movie", "MediaType": "Video", "RunTimeTicks": 70 * 10 ** 7}}, asked, [])
    start(4); check("the home page", until(lambda: sees("Slow Film"), 9000), screen()); tap_on("Slow Film"); check("a film's page", until(lambda: sees("Play"), 9000), screen()); advance(400)
    Net.left = NEVER; tap_on("Play"); check("it plays", until(lambda: len(plane_shows()) > 60, 9000), the_log()[-1500:])
    tell_car(Car.hu, 2, 3, 1); advance(1500); stick("camera"); car_says(0); advance(1000); w = len(Car.writes); advance(1000); check("driving took the picture, then the camera came: it waits", len(Car.writes) == w, len(Car.writes) - w)
    stick("car"); Net.left = 40000; n = len(asked); tell_car(Car.hu, 2, 0, 0)      # a slow connection: it is still being fetched when the car says no
    check("the car refuses the plane, and the film is asked for again", until(lambda: len(asked) >= n + 2, 40000), (len(asked) - n, the_log()[-1500:]))
    os.remove(os.path.join(UNIT, "UH1", "car")); w = len(Car.writes); Net.left = NEVER; advance(8000); check("under the camera it stays silent", len(Car.writes) == w, (len(Car.writes) - w, the_log()[-1500:]))
    os.remove(os.path.join(UNIT, "UH1", "camera")); car_says(3); check("and goes on after it", until(lambda: len(Car.writes) > w + 30, 9000), the_log()[-1500:])


def story_hw_glow_bright():
    """how bright it is, by the setting"""
    began = decodes(); around(1); open(os.path.join(DATA, "settings.txt"), "a").write("film_background_light=100\r\n"); os.makedirs(os.path.join(UNIT, "UH1"), exist_ok=True); times = memory(make_clip.PLAIN); stick("unreadable"); film_on_plane(make_clip.PLAIN)
    until(lambda: plane_shows() and plane_shows()[-1][1] >= times[70], 9000); bad = light_fits(pictures[50], 60, .7 * 100 / 60); check("100: brighter than at first", len(bad) <= 2, bad)
    controls(); menu_button(); check("the player's options have it", sees("Its brightness") and sees("100 %"), screen())
    x, y = map(int, where("Its brightness")); y = [l[3] for l in letters() if abs(l[2] - x) < 200 and abs(l[3] - y) < 14][0]
    for k in range(10): tap(489, int(y)); advance(60)
    check("down to 0", sees("0 %") and not sees("10 %"), screen()); tap(384, 90); advance(1500); until(lambda: props["hole"] == 1, 3000); advance(3600)
    check("then there is only black", set(shades()) == {(0, 0, 0)}, sorted(set(shades()))[-3:]); check("and it is kept", "film_background_light=0" in open(os.path.join(DATA, "settings.txt")).read())
    n = len(began); advance(6000); check("with the light off nothing is decoded for it", len(began) == n and plane_shows()[-1][1] > times[250], (len(began) - n, plane_shows()[-1]))


def story_hw_glow_fails():
    """the filters fail while the second decoder is at work: the film goes on with it"""
    filter_file(); around(1); os.makedirs(os.path.join(UNIT, "UH1"), exist_ok=True); stick("unreadable"); times = memory(make_clip.PLAIN); Own.learn(os.path.join(STICK, "a.ts"), times); stick("fail")
    start(4); tap_on(CLIP); processor_goes_on("the unit's filters: made to fail")
    check("from the next whole picture", Gl.shown[0][1] in times[50::50], (Gl.shown[0], times[50::50]))


def plane_shows(): return [(int(t), int(ms)) for ms, t in re.findall(r"\[fake\] shows (\d+) at (\d+)", the_log())]


def stick(name, text=""): open(os.path.join(UNIT, "UH1", name), "w").write(text)


def filter_file():
    os.makedirs(os.path.join(UNIT, "Windows"), exist_ok=True); open(os.path.join(UNIT, "Windows", "DecoderFilterH264.dll"), "w").close()


def marker(): return os.path.exists(os.path.join(DATA, "decoder.try"))


def closed(): return the_log().count("[fake] close")


def film_on_plane(kind, hold=None, source="testsrc2=s=736x416"):
    filter_file()
    times, first, pcm = clip("a.ts", kind)
    if hold is not None: stick("hold", str(hold))
    start(4); tap_on(CLIP)
    return times, first, pcm


def whole_film(times, first, pcm, kept=0):
    """to the end: each picture handed over once, in order, and each with its sound"""
    check("it ends", until(lambda: "to the end" in the_log() and closed() == 1, SECONDS * 1000 + 12000), the_log()[-1500:])
    got = [ms for _, ms in plane_shows()]
    check("each picture handed over once, in order: %d of %d" % (len(got), len(times)), got == times[:len(got)] and len(got) >= len(times) - 1 - kept, (len(got), got[:8], times[:8], got[-4:]))
    late = sync(first, pcm, 2 + kept, plane_shows())     # but the first ones, up before the sound begins
    check("each with its sound: %.0f to %.0f ms after it" % (min(late), max(late)), len(late) > len(got) - 14 and min(late) > -40 and max(late) < 40, late[:30])
    check("no marker is left", not marker())


def story_hw():
    """no B-pictures: the whole film, the window, pause"""
    times, first, pcm = film_on_plane(make_clip.PLAIN)
    check("it opens the unit's filters, the marker on the disk first", until(lambda: "[fake] open 736x416 0 736 for 748x576, marker 1" in the_log(), 9000), the_log()[-1500:])
    check("the window is see-through where the picture is", until(lambda: props.get("hole") == 1, 9000), props)
    check("the picture as large as fits, in the middle", "[fake] place 10,274 748x420" in the_log(), the_log()[-1500:])
    advance(1000); check("no picture is drawn in the window, only what covers around the plane", not Gl.shown and Gl.shapes > 0, (len(Gl.shown), Gl.shapes))
    check("the controls are there, and none of them under the picture", sees("+30 s".replace(" ", "")) is False and sees("Test clip") and not under_plane(), under_plane())
    advance(2500); check("the controls have gone, the black around it stays", Gl.shapes == 12 and set(shades()) == {(0, 0, 0)}, (Gl.shapes, set(shades())))
    tap(*MIDDLE4); tap(*MIDDLE4); advance(300); n, w = len(plane_shows()), len(Car.writes); advance(2000)
    check("paused: picture and sound stand", len(plane_shows()) <= n + 1 and len(Car.writes) == w and props["hole"] == 1, (len(plane_shows()) - n, len(Car.writes) - w))
    tap(*MIDDLE4); advance(600); check("and goes on", len(plane_shows()) > n + 8, len(plane_shows()) - n)
    check("to the end", until(lambda: "to the end" in the_log() and closed() == 1, 20000), the_log()[-1500:])
    got = [ms for _, ms in plane_shows()]; check("each once, in order: %d of %d" % (len(got), len(times)), got == times[:len(got)] and len(got) >= len(times) - 1, (len(got), len(times)))
    late = sync(first, pcm, 2, plane_shows()); check("with its sound, pause and all: %.0f to %.0f ms" % (min(late), max(late)), min(late) > -40 and max(late) < 40, late[:30])
    check("the window is whole again, and the plane given back", props["hole"] == 0 and not marker() and not Decoder.log)


def story_hw_plain():
    times, first, pcm = film_on_plane(make_clip.PLAIN); whole_film(times, first, pcm)


def story_hw_bframes():
    """pictures that do not come in the order they are shown, and a decoder that puts them in order"""
    times, first, pcm = film_on_plane(make_clip.FILM, hold=2); whole_film(times, first, pcm, kept=2)


def story_hw_holds():
    """a decoder that holds more back than the stream says: it is measured"""
    times, first, pcm = film_on_plane(make_clip.PLAIN, hold=3)
    check("it ends", until(lambda: "to the end" in the_log() and closed() == 1, SECONDS * 1000 + 12000), the_log()[-1500:])
    got = [ms for _, ms in plane_shows()]; check("in order: %d of %d" % (len(got), len(times)), got == times[:len(got)] and len(got) >= len(times) - 4, (len(got), got[:8]))
    check("it is found out", "holds 3 pictures back, not 0" in the_log(), the_log()[-900:])
    late = sync(first, pcm, 40, plane_shows()); check("and then with the sound: %.0f to %.0f ms" % (min(late), max(late)), min(late) > -40 and max(late) < 40, late[:30])


def processor_goes_on(why, when=30):
    check("the log says why", until(lambda: why in the_log(), 20000), the_log()[-1500:])
    check("the app's own decoder goes on", until(lambda: len(Gl.shown) > when, 20000), the_log()[-1500:])
    ms = [m for _, m in Gl.shown if m >= 0]; check("with whole pictures of the film, in order", ms == sorted(set(ms)), ms[:20])
    check("in the window, which is whole", props.get("hole", 0) == 0 and not marker(), (props.get("hole"), marker()))


def story_hw_refuses():
    times, first, pcm = None, None, None
    filter_file(); times, first, pcm = clip("a.ts", make_clip.FILM); Own.learn(os.path.join(STICK, "a.ts"), times); stick("refuse")
    start(4); tap_on(CLIP); processor_goes_on("the unit's filters cannot be used: made to fail")
    until(lambda: "own decoder closed" in the_log(), 20000); check("from the first picture", [m for _, m in Gl.shown][:5] == times[:5], Gl.shown[:5])


def story_hw_fails():
    """they fail in the middle of the film"""
    filter_file(); times, first, pcm = clip("a.ts", make_clip.PLAIN); Own.learn(os.path.join(STICK, "a.ts"), times); stick("fail")
    start(4); tap_on(CLIP); processor_goes_on("the unit's filters: made to fail")
    check("from the next whole picture", Gl.shown[0][1] in times[50::50], (Gl.shown[0], times[50::50]))
    late = sync(first, pcm, 3); check("with its sound: %.0f to %.0f ms" % (min(late), max(late)), min(late) > -5 and max(late) < 40, late[:20])


def story_hw_taken():
    """the car has the decoder"""
    filter_file(); times, _, _ = clip("a.ts", make_clip.PLAIN); Own.learn(os.path.join(STICK, "a.ts"), times); stick("car")
    start(4); tap_on(CLIP); processor_goes_on("the car has the decoder")


def story_hw_off():
    """the setting"""
    filter_file(); times, _, _ = clip("a.ts", make_clip.PLAIN); Own.learn(os.path.join(STICK, "a.ts"), times)
    open(os.path.join(DATA, "settings.txt"), "w").write("hardware_decoder=0\r\n")
    start(4); tap_on(CLIP); check("the app's own decoder", until(lambda: len(Gl.shown) > 30, 9000) and "[fake] open" not in the_log(), the_log()[-900:])


def placed(): return re.findall(r"\[fake\] place (\d+),(\d+) (\d+)x(\d+)", the_log())[-1]


def story_hw_small():
    """the small view: the picture is there too, between the title and the buttons"""
    film_on_plane(make_clip.PLAIN); check("it plays", until(lambda: len(plane_shows()) > 30, 9000), the_log()[-1500:])
    place(3); n, w = len(plane_shows()), len(Car.writes); check("small: the picture comes at once, from what was kept", until(lambda: len(plane_shows()) > n + 20 and props["hole"] == 1, 1500), the_log()[-1500:])
    x, y, a, b = map(int, placed()); check("in its place: %d,%d %dx%d" % (x, y, a, b), "for 748x196" in the_log() and b <= 196 and y >= 499 + 64 and y + b <= 499 + 397 - 136 and abs(x + a / 2 - 382) <= 2, placed())
    controls(); check("title and buttons beside it", sees("Test clip") and not under_plane(), (screen(), under_plane())); advance(1500); check("the sound goes on", len(Car.writes) > w + 130, len(Car.writes) - w)
    n = len(plane_shows()); place(4); check("full again: as large as before, at once", until(lambda: len(plane_shows()) > n + 20 and props["hole"] == 1, 1500) and placed()[2:] == ("748", "420"), (placed(), the_log()[-900:]))
    k = closed(); place(2); advance(1000); w = len(Car.writes); advance(500); check("left: the filters are let go, the sound goes on", closed() == k + 1 and props["hole"] == 0 and not marker() and len(Car.writes) > w + 30, the_log()[-900:])
    n = len(plane_shows()); place(4); check("back in the app: the picture as well", until(lambda: len(plane_shows()) > n + 20 and props["hole"] == 1, 9000), the_log()[-900:])


def room(source, state, with_controls, without):
    """the film's place on the plane with the controls and without them, ten times each way in one stream. Paused, so that a tap says which"""
    filter_file(); os.makedirs(STICK, exist_ok=True)
    make_clip.run(["-f", "lavfi", "-i", "testsrc2=s=%s:r=25:d=%d" % (source, SECONDS), "-f", "lavfi", "-i", "sine=r=48000:d=%d" % SECONDS] + make_clip.video(make_clip.PLAIN) + make_clip.SOUND, os.path.join(STICK, "a.ts"))
    start(4); tap_on(CLIP); check("it plays", until(lambda: len(plane_shows()) > 30 and props["hole"] == 1, 9000), the_log()[-1500:])
    if state == 3: place(3)
    middle = MIDDLE3 if state == 3 else MIDDLE4
    advance(600); tap(*middle); advance(600)          # paused: the controls stay until a tap takes them away
    at = lambda: "%s,%s %sx%s" % placed()
    check("with the controls: %s" % at(), at() == with_controls and sees("Test clip") and not under_plane(), (at(), with_controls, under_plane()))
    shown, opened = [], closed()
    for _ in range(10):
        tap(384, 450); advance(900); shown.append((at(), props["hole"], sees("Test clip")))
        tap(384, 450); advance(900); shown.append((at(), props["hole"], sees("Test clip") and not under_plane()))
    check("without them %s, with them %s again, ten times" % (without, with_controls), shown == [(without, 1, False), (with_controls, 1, True)] * 10, shown[:4])
    check("one stream", the_log().count("[player] begins") == 1, the_log().count("[player] begins"))
    check("new filters only where the picture changes its size: %d" % (closed() - opened), closed() - opened == (20 if with_controls.split()[1] != without.split()[1] else 0), closed() - opened)


def story_hw_room():
    """2.39:1 in the small view: the whole width without the controls"""
    room("736x306", 3, "148,564 468x196", "8,543 748x308")


def story_hw_room_wide():
    """16:9 in the small view"""
    room("736x416", 3, "210,564 344x196", "32,499 700x396")


def story_hw_room_full():
    """the full screen has room for both: nothing moves"""
    room("736x306", 4, "10,330 748x308", "10,330 748x308")


def story_hw_room_subs():
    """with subtitles a strip stays for them under the picture, and at the top if that is their place"""
    open(os.path.join(DATA, "settings.txt"), "w").write("subtitle_place=2\r\n" if os.environ.get("TOP") else "")
    film_on_plane(make_clip.PLAIN); check("it plays", until(lambda: len(plane_shows()) > 30, 9000), the_log()[-1500:])
    place(3); advance(4000); check("without subtitles the whole place: %s" % (placed(),), placed() == ("32", "499", "700", "396"), placed())
    at = int(re.search(r"\ssubs_load\s+([0-9a-f]{8,16})\s", open(os.path.join(HERE, "build", "ihu", "Senstream.map")).read())[1], 16) | 1
    text = b"1\n00:00:00,000 --> 00:10:00,000\nHello there\n"; p = alloc(256); uc.mem_write(p, text); call(at, p, len(text)); advance(1500)
    x, y, a, b = map(int, placed()); top, low = y - 499, 896 - y - b
    check("a strip for them: %d above, %d below, %dx%d" % (top, low, a, b), low >= 64 and b > 196 if not os.environ.get("TOP") else top >= 64 and b > 196, placed())
    check("and they are in it", sees("Hellothere") and not under_plane(), (screen(), under_plane()))


def story_hw_small_off():
    """the setting: no picture in the small view"""
    open(os.path.join(DATA, "settings.txt"), "w").write("small_picture=0\r\n")
    film_on_plane(make_clip.PLAIN); check("it plays", until(lambda: len(plane_shows()) > 30, 9000), the_log()[-1500:])
    place(3); advance(800); n, w = len(plane_shows()), len(Car.writes); advance(1500)
    check("small: no picture on the plane, the window whole, the sound goes on", props["hole"] == 0 and len(plane_shows()) == n and len(Car.writes) > w + 130, (props["hole"], len(plane_shows()) - n, len(Car.writes) - w))
    controls(); check("and says why", sees("The picture is shown in full screen."), screen())
    place(4); check("full again: the picture is back at once, from what was kept", until(lambda: len(plane_shows()) > n + 20 and props["hole"] == 1, 1500) and closed() == 0, the_log()[-900:])


def story_hw_list():
    """a list over the film: the picture makes room for it, and is back at once, also while the film stands"""
    film_on_plane(make_clip.PLAIN); check("it plays", until(lambda: len(plane_shows()) > 60, 9000), the_log()[-1500:])
    controls(); menu_button(); advance(400); n, w = len(plane_shows()), len(Car.writes); advance(600)
    check("the list is there, the picture is not, the sound goes on", sees("Around the film") and props["hole"] == 0 and len(plane_shows()) == n and len(Car.writes) > w + 40, (screen(), props["hole"], len(plane_shows()) - n))
    tap(384, 90); check("closed: the picture is back within a second, where the film is by now", until(lambda: props["hole"] == 1 and plane_shows()[-1][1] - plane_shows()[n - 1][1] > 800, 1000), (props["hole"], plane_shows()[-3:]))
    late = [t - ms for t, ms in plane_shows()[-5:]]; advance(1000); now = [t - ms for t, ms in plane_shows()[-5:]]; check("and in time with the sound again", max(now) - min(now) < 60, (late, now))
    controls(); tap(*MIDDLE4); advance(400); last = plane_shows()[-1][1]; menu_button(); advance(400); check("while it stands: the list", props["hole"] == 0 and sees("Around the film"), props["hole"])
    tap(384, 90); check("and the same picture again", until(lambda: props["hole"] == 1 and plane_shows()[-1][1] >= last, 2500) and abs(plane_shows()[-1][1] - last) <= 80, (last, plane_shows()[-3:]))


def story_hw_camera():
    """the reversing camera: its word, and the filters held until the display is back"""
    car_can_speak()
    film_on_plane(make_clip.PLAIN); check("it plays", until(lambda: len(plane_shows()) > 40, 9000) and "word about the screen can be heard" in the_log(), the_log()[-1500:])
    advance(200); car_says(0); advance(200)
    check("R: its word takes the picture away", "[fake] the car says 0" in the_log() and props["hole"] == 1 - 1, props["hole"])
    controls(); tap(40, 100); advance(2000)
    check("ended meanwhile: the filters are not let go while the car has the screen", closed() == 0 and "the car has the screen" in the_log(), the_log()[-900:])
    car_says(2); advance(1500); check("then they are", closed() == 1 and "it has after" in the_log() and not marker(), the_log()[-900:])


def story_hw_backing():
    """the pause for the reversing camera on the plane: only the camera's mode of the display counts, not a word, nor the mode of a picture of ours"""
    car_can_speak(); film_on_plane(make_clip.PLAIN); check("it plays, and the display's other mode with it pauses nothing", until(lambda: len(plane_shows()) > 60, 9000) and sees("Paused") == 0, the_log()[-1500:])
    car_says(0); w = len(Car.writes); advance(1500); check("a word alone, as for the parking sensors: the picture steps aside, the sound goes on", props["hole"] == 0 and len(Car.writes) > w + 100, (props["hole"], len(Car.writes) - w)); car_says(3)
    check("the picture is back", until(lambda: props["hole"] == 1, 9000), props); car_says(0); advance(500); stick("camera"); advance(500); w = len(Car.writes); advance(5000)
    check("the camera: the film waits, and says why", len(Car.writes) == w and sees("Paused while backing"), (len(Car.writes) - w, screen()))
    n = len(plane_shows()); os.remove(os.path.join(UNIT, "UH1", "camera")); car_says(3); check("the display is back in its mode: it goes on by itself", until(lambda: len(plane_shows()) > n + 20 and props["hole"] == 1, 4000), the_log()[-1200:])
    controls(); tap(*MIDDLE4); advance(300); stick("camera"); advance(1500); os.remove(os.path.join(UNIT, "UH1", "camera")); w = len(Car.writes); advance(2000); check("paused by hand it stays paused", len(Car.writes) == w)
    check("the display is not asked by a second way", not Car.asked_mode, Car.asked_mode)


def story_hw_drives():
    film_on_plane(make_clip.PLAIN); check("it plays", until(lambda: len(plane_shows()) > 30, 9000), the_log()[-1500:])
    tell_car(Car.hu, 2, 3, 1); advance(100); check("driving: the picture is away at once", props["hole"] == 0, props)
    advance(700); n, w = len(plane_shows()), len(Car.writes); advance(500); check("the filters are let go, the sound goes on", closed() == 1 and sees("off while driving") and len(plane_shows()) == n and len(Car.writes) > w + 30, screen())
    tell_car(Car.hu, 2, 0, 0); check("standing: the picture is back", until(lambda: len(plane_shows()) > n + 20 and props["hole"] == 1, 19000), the_log()[-900:])


def story_hw_stops():
    """short stops: the picture goes at once when the car moves, and comes back only after 10 s of standing without a break"""
    film_on_plane(make_clip.PLAIN); check("it plays", until(lambda: len(plane_shows()) > 30, 9000), the_log()[-1500:])
    starts = lambda: the_log().count("[fake] open") + the_log().count("the picture is wanted again")
    tell_car(Car.hu, 2, 3, 1); advance(1500); o, w = starts(), len(Car.writes)
    for _ in range(3):
        tell_car(Car.hu, 2, 0, 0); advance(3000); tell_car(Car.hu, 2, 3, 1); advance(500)
    check("three short stops: no picture, and no new start", starts() == o and props["hole"] == 0, (starts() - o, props["hole"]))
    check("and the sound goes on", len(Car.writes) > w + 900, len(Car.writes) - w)
    tell_car(Car.hu, 2, 0, 0); advance(9000); check("9 s of standing: not yet", starts() == o and props["hole"] == 0, (starts() - o, props["hole"]))
    n = len(plane_shows()); check("after 10 s the picture is back", until(lambda: len(plane_shows()) > n + 20 and props["hole"] == 1, 9000), the_log()[-900:])
    tell_car(Car.hu, 2, 3, 1); advance(100); check("the car moves: away at once", props["hole"] == 0, props)


def story_hw_allowed():
    """allowed by the setting: the picture plays while the car moves, and the reversing camera still takes the screen"""
    car_can_speak()
    open(os.path.join(DATA, "settings.txt"), "w").write("while_driving=1\r\n"); filter_file(); clip("a.ts", make_clip.PLAIN); start(4)
    tell_car(Car.hu, 2, 3, 1); advance(300); tap_on(CLIP)
    check("driving: it plays on the plane", until(lambda: len(plane_shows()) > 40 and props["hole"] == 1, 9000), the_log()[-1500:])
    advance(200); car_says(0); advance(200)
    check("R: the picture is away", "[fake] the car says 0" in the_log() and props["hole"] == 0, props["hole"])


def story_hw_size():
    """a stream that changes its size, and one that is not 16:9"""
    filter_file(); os.makedirs(STICK, exist_ok=True)
    for i, size in enumerate(("640x480", "736x416")):
        make_clip.run(["-f", "lavfi", "-i", "testsrc2=s=%s:r=25:d=3" % size, "-f", "lavfi", "-i", "sine=r=48000:d=3"] + make_clip.video(make_clip.PLAIN) + make_clip.SOUND + ["-output_ts_offset", str(3 * i)], os.path.join(UNIT, "%d.ts" % i))
    open(os.path.join(STICK, "a.ts"), "wb").write(open(os.path.join(UNIT, "0.ts"), "rb").read() + open(os.path.join(UNIT, "1.ts"), "rb").read())
    start(4); tap_on(CLIP)
    check("4:3 fills the width of the room", until(lambda: "[fake] place 10,156 748x560" in the_log(), 9000), the_log()[-1500:])
    check("the new size: new filters, and the picture where it belongs", until(lambda: "[fake] open 736x416" in the_log() and ("x420" in the_log().rpartition("[fake] open 736x416")[2]), 9000), the_log()[-1500:])
    check("it ends", until(lambda: closed() == 2 and "to the end" in the_log(), 15000) and not marker(), the_log()[-900:])
    got = [ms for _, ms in plane_shows()]; check("pictures of both, in order: %d" % len(got), got == sorted(set(got)) and len(got) > 130, len(got))


def made_server(data, items, asked, told):
    """a server of our own that hands out one film and one song, and notes what it is asked and told; the app is signed in to it"""
    class Made(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        def log_message(self, *a): pass
        def answer(self, d): self.send_response(200); self.send_header("Content-Length", str(len(d))); self.end_headers(); self.wfile.write(d)
        def do_GET(self):
            p = self.path.partition("?")[0]
            if p[:8] == "/Videos/" or p[:7] == "/Audio/":
                asked.append(self.path)
                try: self.answer(data["/Videos/" if p[1] == "V" else "/Audio/"])
                except OSError: self.close_connection = True      # it was not wanted to its end
            else: self.answer(json.dumps({"Items": list(items.values())} if p == "/UserItems/Resume" else items.get(p.rpartition("/")[2], {"Items": []})).encode())
        def do_POST(self): Net.who.append(self.headers.get("Authorization", "")); told.append((self.path, json.loads(self.rfile.read(int(self.headers["Content-Length"])) or "{}"))); self.answer(b"")
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Made); threading.Thread(target=srv.serve_forever, daemon=True).start()
    open(os.path.join(DATA, "settings.txt"), "w").write("address=http://127.0.0.1:%d\ntoken=made-up\nuser=u\nname=tester\ndevice=d\nupdate_check=0\n" % srv.server_address[1])


def story_backing_server():
    """the same with a film from a server, which is fetched anew when its picture is wanted again. The car drives, the camera comes up, the car stands"""
    film = "f" * 32
    make_clip.run(["-f", "lavfi", "-i", "testsrc2=s=736x416:r=25:d=70", "-f", "lavfi", "-i", "anoisesrc=r=48000:a=0.3:seed=5:d=70"] + make_clip.video(make_clip.FILM) + make_clip.SOUND, os.path.join(OUT, "film.ts"))
    car_can_speak(); Car.mode = 1
    made_server({"/Videos/": open(os.path.join(OUT, "film.ts"), "rb").read()}, {film: {"Id": film, "Name": "Slow Film", "Type": "Movie", "MediaType": "Video", "RunTimeTicks": 70 * 10 ** 7}}, [], [])
    start(4); check("the home page", until(lambda: sees("Slow Film"), 9000), screen()); tap_on("Slow Film"); check("a film's page", until(lambda: sees("Play"), 9000), screen()); advance(400)
    Net.left = NEVER; tap_on("Play"); check("it plays", until(lambda: len(Gl.shown) > 60, 9000), the_log()[-1500:])
    tell_car(Car.hu, 2, 3, 1); advance(1500); car_says(0); Car.mode = 6; advance(1000); n = len(Gl.shown); check("driving took the picture, then the camera came: it waits", sees("while backing"), screen())
    tell_car(Car.hu, 2, 0, 0); advance(11000); w = len(Car.writes); advance(1000); check("the car stands, the camera is still up: it waits", len(Car.writes) == w and len(Gl.shown) < n + 5, (len(Car.writes) - w, len(Gl.shown) - n))
    Car.mode = 1; car_says(4); check("and goes on by itself after the camera", until(lambda k=len(Gl.shown): len(Gl.shown) > k + 20, 9000) and len(Car.writes) > w + 30, the_log()[-1500:])


def story_dry():
    """a connection that is too slow, and Automatic quality. The server is a made-up one, and the bytes come by the unit's clock: how fast this computer is does not matter"""
    asked, told, film, song = [], [], "f" * 32, "5" * 32
    make_clip.run(["-f", "lavfi", "-i", "testsrc2=s=736x416:r=25:d=70", "-f", "lavfi", "-i", "anoisesrc=r=48000:a=0.3:seed=5:d=70"] + make_clip.video(make_clip.FILM) + make_clip.SOUND, os.path.join(OUT, "film.ts"))
    subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-i", os.path.join(OUT, "film.ts"), "-map", "0:a", "-b:a", "192k", os.path.join(OUT, "song.mp3")])
    data = {"/Videos/": open(os.path.join(OUT, "film.ts"), "rb").read(), "/Audio/": open(os.path.join(OUT, "song.mp3"), "rb").read()}
    items = {film: {"Id": film, "Name": "Slow Film", "Type": "Movie", "MediaType": "Video", "RunTimeTicks": 6000 * 10 ** 7,
                    "MediaStreams": [{"Index": k, "Type": t, "DisplayTitle": n} for k, t, n in ((1, "Audio", "One"), (2, "Audio", "Two"), (3, "Subtitle", "Three"))]},
             song: {"Id": song, "Name": "Slow Song", "Type": "Audio", "MediaType": "Audio", "RunTimeTicks": 70 * 10 ** 7}}

    made_server(data, items, asked, told)

    of = lambda name, n=-1: re.search(name + r"=([^&]*)", asked[n]).group(1)
    dry = lambda: the_log().count("nothing left to play")
    def feed(seconds, kind="/Videos/"): Net.left += int(len(data[kind]) * seconds / 70)
    def run_dry(seconds, kind="/Videos/"):
        n = dry(); feed(seconds, kind); ok = until(lambda: dry() > n, seconds * 1000 + 20000); advance(1500)
        if not ok: check("it runs dry", False, the_log()[-1500:])
    def play(what="Play"):
        Net.left = 2000; n = len(asked); tap_on(what); check("it is asked for", until(lambda: len(asked) > n, 9000), the_log()[-900:])
    def back(): controls(); tap(40, 100); advance(2000)

    start(4); check("the home page", until(lambda: sees("Slow Film"), 9000), screen()); tap_on("Slow Film"); check("a film's page", until(lambda: sees("Subtitles"), 9000), screen()); advance(400)
    tap_on("Audio"); advance(400); tap_on("Two"); advance(400); tap_on("Subtitles"); advance(400); tap_on("Three"); advance(400)
    play(); check("without a setting it is Automatic, and begins at 1.5 Mbps", of("videoBitRate") == "1500000", asked)
    run_dry(5); run_dry(8); check("what runs dry within ten seconds of the start does not count, and once is not enough", len(asked) == 1 and dry() == 2, (len(asked), dry()))
    n = len(Gl.shown); run_dry(8); check("the second time it goes down to 700 kbps", until(lambda: len(asked) == 2, 5000) and of("videoBitRate") == "700000", (asked, the_log()[-900:]))
    seen, at = Gl.shown[-1][1] - Gl.shown[0][1], int(of("startTimeTicks")) / 10000
    check("from the same place: %.1f s, the last picture was at %.1f s" % (at / 1000, seen / 1000), len(Gl.shown) > n and abs(at - seen) < 500)
    check("with the same sound and subtitles", (of("audioStreamIndex"), of("subtitleStreamIndex")) == ("2", "3") == (of("audioStreamIndex", 0), of("subtitleStreamIndex", 0)), asked)
    check("the log says so, and why", re.search(r"ran dry twice within \d+ s: automatic quality goes down to 700 kbps", the_log()), the_log()[-900:])
    feed(8); check("it plays on", until(lambda: len([p for p, _ in told if p == "/Sessions/Playing"]) == 2, 9000), told)
    ends = [(p, b["PlaySessionId"], b["PositionTicks"] / 10000) for p, b in told if not p.endswith("Progress")]
    check("the server is told of the end of the one and the start of the other, at that place", [p for p, *_ in ends] == ["/Sessions/Playing", "/Sessions/Playing/Stopped", "/Sessions/Playing"]
          and [s for _, s, _ in ends] == [of("playSessionId", k) for k in (0, 0, 1)] and all(abs(ms - at) < 500 for _, _, ms in ends[1:]), (ends, at))
    run_dry(6); run_dry(6); run_dry(6); check("there it stays, however often it runs dry", len(asked) == 2, asked)
    feed(8); advance(3000); controls(); tap_on("+30 s"); check("also after +30 s", until(lambda: len(asked) == 3, 5000) and of("videoBitRate") == "700000" and int(of("startTimeTicks")) / 10000 > at + 30000, asked)
    feed(5); advance(3000); back()

    play(); check("played anew it begins at 1.5 Mbps again", of("videoBitRate") == "1500000", asked); n = len(asked)
    run_dry(12); feed(5); advance(1000); car_button(PLAY); advance(1000); check("paused", sees("Slow Film") and "[player] paused" in the_log()[-600:], the_log()[-600:]); car_button(PLAY); run_dry(0)
    check("what runs dry within ten seconds of a pause does not count", len(asked) == n, asked)
    feed(13); advance(1000); car_button(PLAY)
    advance(180000); check("a connection that is silent for three minutes of pause is not given up", "connection is lost" not in the_log(), the_log()[-900:])
    car_button(PLAY); run_dry(.05); check("nor do two that are more than three minutes apart", len(asked) == n, (asked, the_log()[-900:]))
    run_dry(8); check("but the next one soon after does", until(lambda: len(asked) == n + 1, 5000) and of("videoBitRate") == "700000", asked); feed(5); advance(3000); back()

    tap(40, 100); advance(600); tap(710, 94); check("the settings show Automatic", until(lambda: sees("Automatic"), 3000), screen())
    tap_on("Video quality"); advance(400); check("and the fixed ones", sees("700 kbps") and sees("3 Mbps"), screen()); tap_on("1.5 Mbps", True); advance(400); tap(40, 100); advance(600)
    tap_on("Slow Film"); until(lambda: sees("Subtitles"), 9000); advance(400); play(); n = len(asked)
    who = open(os.path.join(DATA, "id.txt")).read()
    check("a login that is there keeps its DeviceId, and is told as this install", Net.who and all('Device="Senstream car %s", DeviceId="d"' % who in a and 'Client="Senstream"' in a for a in Net.who), Net.who[-1:])
    run_dry(12); run_dry(8); run_dry(8); check("a fixed choice stays", len(asked) == n and of("videoBitRate") == "1500000", asked); feed(5); advance(3000); back()
    play(); feed(66); n, k, a = dry(), len(Gl.shown), len(asked); advance(50000); Net.left = NEVER; end = until(lambda: "to the end" in the_log() and Decoder.log[-1][0] == "freed", 90000)
    ahead = max(map(int, re.findall(r"(\d+) kB fetched ahead", the_log()))); check("a good connection fills the buffer: %d kB ahead" % ahead, ahead > 10000)
    times = sorted(int(l.strip(",")) // 90 for l in subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "packet=pts", "-of", "csv=p=0", os.path.join(OUT, "film.ts")], text=True).split())
    check("a gap of 45 s that is shorter than that is not noticed", dry() == n and len(asked) == a and "connection is lost" not in the_log(), (dry() - n, asked[a:]))
    got = [ms for _, ms in Gl.shown[k:]]; check("and round its end nothing is lost: %d of %d pictures" % (len(got), len(times)), end and dry() == n and got == times[:len(got)] and len(got) >= len(times) - 3, (end, len(got), got[:3], times[:3])); advance(5000); back()
    play(); feed(40); n, a, t = dry(), len(asked), now; check("a dead connection: a new one when the buffer has been played", until(lambda: len(asked) > a, 60000) and dry() == n and 38000 < now - t < 48000, (now - t, dry() - n))
    feed(5); a, t = len(asked), now; check("and with little ahead after 25 s without anything", until(lambda: len(asked) > a, 60000) and dry() == n + 1 and 25000 < now - t < 33000, (now - t, dry() - n)); feed(5); advance(3000); back()
    tap(40, 100); advance(600); tap(710, 94); advance(400); tap_on("Video quality"); advance(400); tap_on("Automatic"); advance(400); check("back to Automatic", sees("Automatic"), screen()); tap(40, 100); advance(600)
    play("Slow Song"); n = len(asked)
    run_dry(12, "/Audio/"); run_dry(8, "/Audio/"); run_dry(8, "/Audio/"); check("a song has no steps", len(asked) == n and "/Audio/" in asked[-1], asked)


# ---- against a real Jellyfin ----
def api(method, path, body=None, token=""):
    q = urllib.request.Request(os.environ["JELLY"] + path, method=method, data=json.dumps(body).encode() if body is not None else (b"" if method == "POST" else None), headers={"Content-Type": "application/json",
        "Authorization": 'MediaBrowser Client="Test", Device="Phone", DeviceId="emulator-%s-%s", Version="1"' % (CPU, STORY) + (', Token="%s"' % token if token else "")})
    d = urllib.request.urlopen(q, timeout=20).read(); return json.loads(d) if d else None


def key(ch):
    l = [x for x in letters() if x[0] == ch and x[1] == 1 and x[3] > 560]
    tap(int(l[-1][2]), int(l[-1][3]))


def type_address(text):
    for _ in range(8): tap_on("Delete")
    for ch in text:
        if ch == ":": tap_on("#+="); key(ch); tap_on("#+=")
        else: key(ch)
    advance(600); check("the address is typed on the screen's keys", sees(text), screen()[:200])


def log_in(who=None):
    a = api("POST", "/Users/AuthenticateByName", who or {"Username": os.environ["JELLY_USER"], "Pw": os.environ["JELLY_PASSWORD"]})
    tap_on("Connect", True); check("a code to log in with", until(lambda: sees("enter this code"), 20000), screen()[:300] + the_log()[-900:])
    code = re.search(r"QuickConnectcode(\d{6})", screen()).group(1); api("POST", "/QuickConnect/Authorize?code=" + code, token=a["AccessToken"])
    check("accepted on the phone: the libraries come", until(lambda: sees("Movies") and (sees("TV Shows") or sees("My Media")), 20000), screen()[:300])
    return a["AccessToken"]


def scroll_to(s, times=8):
    """down a page until it is in sight"""
    for _ in range(times):
        if until(lambda: sees(s), 1500): break
        emit("finger(int,int,int)", 0, 300, 700); [(advance(16), emit("finger(int,int,int)", 2, 300, 700 - 30 * i)) for i in range(1, 11)]; advance(200); emit("finger(int,int,int)", 1, 300, 400); advance(500)
    advance(400)
    return sees(s)


def story_beside():
    """another app of the family runs, with its firewall rules: we get our own all the same"""
    start(4); type_address("http://127.0.0.1:1"); tap_on("Connect", True)
    check("leave for the server's port, beside the other app", until(lambda: (6, 1) in Net.permits, 9000), (Net.permits, the_log()[-900:]))
    check("and the connection is tried", until(lambda: ("connect", 1) in Net.calls, 9000) and "8032000c" not in the_log(), the_log()[-900:])


def story_server():
    """from the first start to a film, over plain http; tunnels; the login is kept"""
    port = int(os.environ["JELLY"].rpartition(":")[2]); start(4); update_checked(); type_address("http://127.0.0.1:%d" % port)
    check("typing alone goes nowhere", not Net.calls and not Net.permits)
    token = log_in()
    check("leave was asked for names and this port only", Net.permits - {(17, 53)} == {(6, port)}, Net.permits)      # names: the update check may have asked already
    check("and the server registered with the unit's network framework before the first connection", [c[0] for c in Net.calls][:4] == ["register", "control", "socket", "connect"] and Net.calls[0][1] == "http://127.0.0.1:%d/" % port, Net.calls[:4])
    advance(3000); check("posters have come: %d" % (len(Gl.tex) - 1), len(Gl.tex) > 6)
    items = api("GET", "/Items?recursive=true&includeItemTypes=Movie&sortBy=SortName", token=token)["Items"]; film = items[CPU == "A9"]        # each its own: they run at the same time
    scroll_to("See all"); tap_on("Seeall"); check("all films", until(lambda: sees("Midnight") and sees("Nordljus"), 9000), screen()); advance(400)
    scroll_to(film["Name"][:5]); tap_on(film["Name"][:5]); check("a film's page", until(lambda: sees("Play") or sees("Resume"), 9000), screen()); advance(400)
    tap_on("Playfrombeginning") if sees("Playfrombeginning") else tap_on("Play")
    check("it plays", until(lambda: len(Gl.shown) > 50, 30000), the_log()[-1500:]); a = Gl.shown[0][1]
    check("at the speed it should: %.2f" % ((Gl.shown[-1][1] - Gl.shown[10][1]) / (Gl.shown[-1][0] - Gl.shown[10][0])), abs((Gl.shown[-1][1] - Gl.shown[10][1]) / (Gl.shown[-1][0] - Gl.shown[10][0]) - 1) < .05)
    advance(4000); Net.cut = True; n = len(Gl.shown); advance(6000); check("a tunnel of six seconds is not noticed", len(Gl.shown) > n + 100, len(Gl.shown) - n); Net.cut = False
    controls(); tap(int(10 + 374 + 130), MIDDLE4[1]); n = len(Gl.shown); check("+30 s: it plays on from there", until(lambda: len(Gl.shown) > n + 40, 30000), the_log()[-900:])
    advance(1500); controls(); at = re.search(r"0:(\d\d)", screen()); check("the clock on the screen agrees", at and 38 <= int(at.group(1)) <= 55, screen())
    tap(40, 100); advance(2500); check("back: the decoder is given back", Decoder.log[-1] == ("freed", 1, 0), Decoder.log[-1])
    seen = api("GET", "/Items/" + film["Id"], token=token)["UserData"]["PlaybackPositionTicks"] / 1e7; check("the server knows how far it was seen: %.0f s" % seen, 35 < seen < 58, seen)
    check("the film's page offers to go on", until(lambda: re.search(r"Resumefrom0:(3[5-9]|[45]\d)", screen()), 9000), screen())
    lost = " 0 left out" in the_log().rpartition("[player] at")[2]; check("no picture was left out", lost, the_log().rpartition("[player] at")[2])
    if CPU == "A15":                                     # one of the two: a film with subtitles, drawn in, or without them where the server's ffmpeg cannot
        tap(40, 100); advance(1500); tap_on("Örnen"); check("a film with subtitles to pick", until(lambda: sees("Subtitles"), 9000), screen()); advance(400)
        tap_on("Subtitles"); advance(300); tap_on("SUBRIP"); advance(300); tap_on("Play"); n = len(Gl.shown); check("it plays with subtitles asked for", until(lambda: len(Gl.shown) > n + 50, 30000), the_log()[-1500:])
        check("they come as text, and the app draws them", until(lambda: sees(SUBTITLE), 9000) and "as text" in the_log(), screen())
        controls(); tap(40, 100); advance(2500)      # the first touch brings the controls back
    advance(30000); check("with nothing to fetch the registration is given back", [c for c in Net.calls if c[0] == "control"][-1] == ("control", 1), Net.calls[-3:])
    kept = open(os.path.join(DATA, "settings.txt")).read(); mine = kept.split("token=")[1].split()[0]; check("the login is kept for the next start", len(mine) > 20)
    said = the_log(); check("the log tells the requests, the presses, the film, the speed and the health", all(w in said for w in ("[http] POST /Users/AuthenticateWithQuickConnect: 200", "[http] GET /Videos/#/stream.ts: 200", "[ui] pressed: connect", "[player] play: film, from 0 ms", "kB/s came", "[health] memory 40%", "[settings] server: http, port %d" % port)), said[-3000:])
    check("and is not in the log, nor the server or the user", not [w for w in (mine, "127.0.0.1", os.environ["JELLY_USER"], film["Name"], film["Id"]) if w in the_log()])
    tell_car(Car.hu, 2, 3, 1); advance(300); o = Decoder.log.count(("opened",)); tap_on("Resumefrom"); advance(1500)
    check("driving, a film does not start", Decoder.log.count(("opened",)) == o and sees("parked"), screen()); tap(40, 100); advance(500)
    tap(710, 94); check("the settings have video while driving", scroll_to("Allowvideo", 12), screen()); tap_on("Allowvideo"); advance(300); check("it asks first", sees("fora passengeronly"), screen()); tap_on("Turnon"); advance(300); tap(40, 100); advance(500)
    n = len(Gl.shown); tap_on("Resumefrom"); check("with it on, it does", until(lambda: len(Gl.shown) > n + 40, 30000), the_log()[-900:])
    check("next held down is for the app", car_button(NEXT, (6,)) == 1); advance(1500); car_button(NEXT, (7,)); advance(1500)
    check("and winds the film, which does not go to the next one", "[hand] held: the film is wound" in the_log(), the_log()[-900:])
    check("and the log says so: the setting", "[settings] video while driving is turned on" in the_log(), the_log()[-900:])
    check("and the film that starts", "video while driving is allowed" in the_log(), the_log()[-900:])
    controls()                                           # the controls go after three seconds, and then the first touch only brings them back
    n = the_log().count("[player] play:"); emit("finger(int,int,int)", 0, 40, 100); emit("finger(int,int,int)", 1, 40, 100); car_button(PREV); advance(2500)
    check("nor does one that comes while it is being closed", the_log().count("[player] play:") == n and Decoder.log[-1][0] == "freed", the_log()[-600:]); tell_car(Car.hu, 2, 0, 0)
    n = the_log().count("[player] play:"); car_button(PLAY); advance(1500); check("a button does not bring back a film that was closed", the_log().count("[player] play:") == n, the_log()[-600:])
    advance(500)
    tap(710, 94); check("the settings say how the sound comes back", scroll_to("donotcount.", 14) and sees("No sound? The car gives it to the app that was opened last. Open another app, then open Senstream again. Homebrew and Android Auto+ do not count."), screen())
    check("and have no button that closes the app", not sees("Close Senstream"), screen()); tap_on("donotcount."); advance(300); check("and Qt is never told to end", not props.get("quit"))


def story_own_server():
    """a real Jellyfin, on a unit without a decoder"""
    start(4); type_address("http://127.0.0.1:" + os.environ["JELLY"].rpartition(":")[2]); token = log_in(); advance(3000)
    film = next(i for i in api("GET", "/Items?recursive=true&includeItemTypes=Movie", token=token)["Items"] if i["Name"].startswith("Nordljus"))      # not one of those that story_server plays
    scroll_to("See all"); tap_on("Seeall"); check("all films", until(lambda: sees("Nordljus"), 9000), screen()); advance(400)
    tap_on(film["Name"][:8]); check("its page", until(lambda: sees("Play"), 9000), screen()); advance(400); tap_on("Play")
    check("it plays", until(lambda: len(Gl.shown) > 50, 30000), the_log()[-1500:])
    n = len(Gl.shown); advance(4000); check("24 pictures a second: %d in 4 s" % (len(Gl.shown) - n), 92 <= len(Gl.shown) - n <= 100)
    controls(); tap(int(10 + 374 + 130), MIDDLE4[1]); n = len(Gl.shown); check("+30 s: it plays on from there", until(lambda: len(Gl.shown) > n + 40, 30000), the_log()[-900:])
    check("none left out", " 0 left out" in the_log().rpartition("[player] at")[2] and not Decoder.log, the_log().rpartition("[player] at")[2])


def story_hw_server():
    """a real Jellyfin and the unit's filters: the highest level, +30 s, back"""
    filter_file(); open(os.path.join(DATA, "settings.txt"), "w").write("quality=3\r\nsound_rate=2\r\n")
    start(4); type_address("http://127.0.0.1:" + os.environ["JELLY"].rpartition(":")[2]); log_in(); advance(3000)
    scroll_to("See all"); tap_on("Seeall"); until(lambda: sees("Nordljus"), 9000); check("all films", scroll_to("Sista"), screen())
    tap_on("Sista"); check("its page", until(lambda: sees("Play"), 9000), screen()); advance(400); tap_on("Play")
    check("a stream of 1280x720 to the plane", until(lambda: len(plane_shows()) > 50, 30000) and "[fake] open 1280x720 0 1280" in the_log(), the_log()[-1500:])
    n = len(plane_shows()); advance(4000); check("24 pictures a second: %d in 4 s" % (len(plane_shows()) - n), 92 <= len(plane_shows()) - n <= 100)
    got = [ms for _, ms in plane_shows()]; check("in order, none twice", got == sorted(set(got)))
    check("no B-pictures: none held back", " 0 pictures held back" in the_log(), the_log()[-900:])
    controls(); check("controls, none of them under the picture", sees("+30s") and not under_plane(), (under_plane(), screen())); tap(int(10 + 374 + 130), MIDDLE4[1]); advance(300); check("how far it goes can be seen", not under_plane() and sees("+30s"), screen()); n = len(plane_shows()); check("+30 s: new filters, and it plays on from there", until(lambda: len(plane_shows()) > n + 60, 30000) and the_log().count("[fake] open") == 2 and closed() == 1, the_log()[-900:])
    advance(1500); controls(); at = re.search(r"0:(\d\d)", screen()); check("the clock on the screen agrees", at and 36 <= int(at.group(1)) <= 55, screen())
    tap(40, 100); advance(2500); check("back: the filters are let go, the window whole, no marker", closed() == 2 and props["hole"] == 0 and not marker() and not Decoder.log, the_log()[-900:])


def story_hw_busy():
    """the car has the video plane and a high quality is set: the server is asked anew for what the processor can do; the next time for the plane again"""
    filter_file(); os.makedirs(os.path.join(UNIT, "UH1"), exist_ok=True); settings("quality=3\r\nsound_rate=2\r\n"); stick("car")
    start(4); type_address("http://127.0.0.1:" + os.environ["JELLY"].rpartition(":")[2]); log_in(); advance(3000)
    scroll_to("See all"); tap_on("Seeall"); until(lambda: sees("Nordljus"), 9000); check("all films", scroll_to("Sista"), screen())
    tap_on("Sista"); check("its page", until(lambda: sees("Play"), 9000), screen()); advance(400); tap_on("Play")
    asked = lambda: re.findall(r"\[jelly\] streams: .*; (\d+) kbit/s, at most (\d+) wide", the_log())
    check("first the stream for the unit's decoder", until(lambda: asked(), 30000) and asked()[0] == ("4000", "1280"), asked())
    check("refused: the stream is asked for anew, for the processor", until(lambda: asked()[1:] == [("3000", "736")], 30000), (asked(), the_log()[-900:]))
    check("and the screen says why", until(lambda: sees("decoderisbusy"), 3000), screen())
    o = the_log().count("[fake] open"); check("the processor plays it", until(lambda: len(Gl.shown) > 50, 30000), the_log()[-1500:])
    check("the plane is not tried again in this film", the_log().count("[fake] open") == o and len(asked()) == 2, (the_log().count("[fake] open") - o, asked()))
    os.remove(os.path.join(UNIT, "UH1", "car")); controls(); tap(40, 100); advance(2500)
    tap_on("Resume" if sees("Resume") else "Play")
    check("free again: the next time the plane and the high quality", until(lambda: len(plane_shows()) > 50, 30000) and asked()[-1] == ("4000", "1280"), (asked(), the_log()[-900:]))


class Short:
    """between the app and the server: the first film stream stops after its first part, and the ones after it have nothing. Each is closed
    as a whole one is, which is what a server does whose transcoder has stopped"""
    streams, stopped = 0, []

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        def log_message(self, *a): pass

        def do_GET(self):
            body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
            if self.path == "/Sessions/Playing/Stopped": Short.stopped.append(json.loads(body))
            film = "/stream.ts?" in self.path
            if film: Short.streams += 1
            up = http.client.HTTPConnection("127.0.0.1", int(os.environ["JELLY"].rpartition(":")[2]), timeout=60)
            try:
                if not film or Short.streams == 1:
                    up.request(self.command, self.path, body or None, {k: v for k, v in self.headers.items() if k.lower() not in ("host", "content-length", "connection")})
                    r = up.getresponse()
                if film:
                    self.send_response(200); self.send_header("Content-Type", "video/mp2t"); self.send_header("Transfer-Encoding", "chunked"); self.end_headers()
                    left = 1500000 if Short.streams == 1 else 0
                    while left > 0:
                        piece = r.read1(min(left, 65536))
                        if not piece: break
                        self.wfile.write(b"%x\r\n" % len(piece) + piece + b"\r\n"); left -= len(piece)
                    self.wfile.write(b"0\r\n\r\n")
                    return
                d = r.read(); self.send_response(r.status); self.send_header("Content-Type", r.headers.get("Content-Type") or "text/plain"); self.send_header("Content-Length", str(len(d))); self.end_headers(); self.wfile.write(d)
            except OSError: self.close_connection = True
            finally: up.close()
        do_POST = do_DELETE = do_GET


def story_server_short():
    """a stream that stops early and is closed cleanly is not a film that was watched to its end"""
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Short.Handler); srv.handle_error = lambda *a: None
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    who = {"Username": "passenger", "Pw": "also-made-up"}      # tests/server.py's second user: what the others have seen is theirs
    start(4); type_address("http://127.0.0.1:%d" % srv.server_address[1]); log_in(who); advance(3000)
    token = api("POST", "/Users/AuthenticateByName", who)["AccessToken"]
    film = next(i for i in api("GET", "/Items?recursive=true&includeItemTypes=Movie", token=token)["Items"] if i["Name"].startswith("Nordljus"))      # 150 s
    scroll_to("See all"); tap_on("Seeall"); check("all films", until(lambda: sees("Nordljus"), 9000), screen()); advance(400)
    tap_on("Nordljus"); check("its page", until(lambda: sees("Play"), 9000), screen()); advance(400); tap_on("Play")
    check("it plays", until(lambda: len(Gl.shown) > 20, 30000), the_log()[-1500:])
    check("the stream ends: it is known to be early", until(lambda: "ended the stream early" in the_log(), 60000), the_log()[-1500:])
    check("it is asked for again, from where it was", until(lambda: Short.streams == 7 and sees("endedthestreamearly"), 150000), (Short.streams, screen(), the_log()[-1500:]))
    advance(3000)
    at = [s["PositionTicks"] / 1e7 for s in Short.stopped]; check("the server is told how far it came, not the end: %s s" % at, at and max(at) < 120, at)
    check("and the film is not marked as played", not api("GET", "/Items/" + film["Id"], token=token)["UserData"]["Played"])


SUBTITLE = "Hej"                                          # set below, as the test server writes them
def settings_file(): return dict(l.split("=", 1) for l in open(os.path.join(DATA, "settings.txt")).read().splitlines() if "=" in l)
def menu_button(): tap(708, 98); advance(500)
def close_sheet(): tap(700, 150 if sees("Audioquality") else 230); advance(400)
def slide(y0, y1, x=300):
    emit("finger(int,int,int)", 0, x, y0); [(advance(16), emit("finger(int,int,int)", 2, x, y0 + (y1 - y0) * i // 10)) for i in range(1, 11)]; advance(200); emit("finger(int,int,int)", 1, x, y1); advance(300)


def story_options():
    """the player's menu over a film, the lists, a bit rate typed by hand; the film goes on all the time"""
    times, first, pcm = clip("a.ts", make_clip.FILM); start(4); tap_on(CLIP); check("a film plays", until(lambda: len(Gl.shown) > 20, 9000), the_log()[-1500:])
    w = len(Car.writes); controls(); menu_button()
    check("the menu opens over it", sees("Options") and sees("Videoquality") and sees("Audioquality") and sees("Nightmode"), screen())
    tap_on("Videoquality"); advance(300); check("the bit rates to pick from, with what they take in an hour", sees("700kbps") and sees("1.5Mbps") and sees("3Mbps") and sees("anhour"), screen())
    check("more than that only for the unit's own decoder", not sees("15Mbps"), screen())
    tap_on("Ownvalue"); advance(300); check("a pad for numbers", sees("Ownvideobitrate") and sees("OK"), screen())
    for d in "99": tap_on(d, True); advance(100)
    tap_on("OK"); advance(200); check("99 is refused, and it says what can be", sees("from300to20000"), screen())
    for _ in "99": tap_on("Delete"); advance(100)
    for d in "2750": tap_on(d, True); advance(100)
    tap_on("OK"); advance(400); k = settings_file(); check("2750 is kept", k["quality"] == "9" and k["rate"] == "2750", k)
    check("and the menu says it", sees("2.7Mbps"), screen())
    tap_on("Nightmode"); advance(300); check("night mode is kept", settings_file()["night"] == "1")
    tap_on("Voices"); advance(300); check("a list", sees("Muchclearer"), screen()); tap_on("Muchclearer"); advance(300); check("the one picked", settings_file()["voices"] == "2" and sees("Muchclearer") and not sees("Asrecorded"), screen())
    t = [x for x, _ in Car.writes[w:]]; check("the sound went on without a gap", len(t) > 200 and max(b - a for a, b in zip(t, t[1:])) < 30, (len(t), max(b - a for a, b in zip(t, t[1:]))))
    slide(850, 400); check("it can be pushed up: what is played", sees("H.264"), screen())
    tap(300, 100); advance(500); check("a touch beside it closes it", not sees("Nightmode"), screen())
    until(lambda: "[tone] loudness" in the_log(), 20000); check("the film plays to its end", "to the end" in the_log())
    check("the log tells what was done to the sound", "[tone] loudness" in the_log() and "night 1, voices 2" in the_log(), the_log()[-1500:])


def story_subs_server():
    """a real Jellyfin: subtitles as text, drawn by the app; other tracks and another bit rate while it plays"""
    start(4); type_address("http://127.0.0.1:" + os.environ["JELLY"].rpartition(":")[2]); token = log_in(); advance(3000)
    scroll_to("See all"); tap_on("Seeall"); check("all films", until(lambda: sees("Örnen"), 9000), screen()); advance(400)
    tap_on("Örnen"); check("its page", until(lambda: sees("Play") and sees("Subtitles"), 9000), screen()); advance(400)
    tap_on("Subtitles"); advance(300); check("a list of its subtitles", sees("Off") and sees("SUBRIP"), screen())
    tap_on("SUBRIP"); advance(300); tap_on("Play"); check("it plays", until(lambda: len(Gl.shown) > 50, 30000), the_log()[-1500:])
    check("the subtitles came as text: the server draws nothing", "as text" in the_log() and re.search(r"subtitles \d+: \d+ bytes, [1-9]\d* lines", the_log()), the_log()[-1500:])
    check("and are on the screen", until(lambda: sees(SUBTITLE), 9000), screen())
    n = the_log().count("/stream.ts"); k = len(Gl.shown); controls(); menu_button(); check("the menu has the tracks", sees("Subtitles") and sees("Audio"), screen())
    tap_on("Subtitles"); advance(300); tap_on("Off"); advance(600); tap(300, 100); advance(800)
    check("off at once, without a new stream", not sees(SUBTITLE) and the_log().count("/stream.ts") == n and len(Gl.shown) > k + 20, screen())
    controls(); menu_button(); tap_on("Videoquality"); advance(300); tap_on("3Mbps"); k = len(Gl.shown); check("another bit rate: a new stream from there", until(lambda: len(Gl.shown) > k + 60, 30000) and "; 3000 kbit/s, at most 736 wide" in the_log(), the_log()[-1500:])
    tap(300, 100); advance(500); controls(); at = re.search(r"0:(\d\d)", screen()); check("where it was", at and int(at.group(1)) >= 5, screen())
    tap(*MIDDLE4); advance(400); check("paused", "[player] paused" in the_log()); menu_button(); tap_on("Videoquality"); advance(300); n = the_log().count("[player] begins"); tap_on("1.5Mbps"); check("another bit rate while it is paused", until(lambda: the_log().count("[player] begins") > n, 20000), the_log()[-900:])
    advance(500); k, w = len(Gl.shown), len(Car.writes); advance(2000); check("it still stands, silent", len(Gl.shown) <= k + 1 and len(Car.writes) == w, (len(Gl.shown) - k, len(Car.writes) - w))
    tap(300, 100); advance(500); tap(*MIDDLE4); check("and goes on with play", until(lambda: len(Gl.shown) > k + 30, 6000), the_log()[-600:]); controls()
    tap(40, 100); advance(2500); check("back: the decoder is given back", Decoder.log[-1] == ("freed", 1, 0), Decoder.log[-1])


def story_remote_server():
    """a phone drives the app through a real Jellyfin: play, pause, seek, tracks, text for the search, a message; not while driving"""
    open(os.path.join(DATA, "settings.txt"), "w").write("remote=1\r\n")
    start(4); type_address("http://127.0.0.1:" + os.environ["JELLY"].rpartition(":")[2]); token = log_in(); advance(3000)
    def session(): return next((x for x in api("GET", "/Sessions", token=token) if x["Client"] == "Senstream" and x.get("SupportsRemoteControl")), None)
    check("the phone sees it under Play on", until(lambda: session(), 20000), the_log()[-900:]); sid = "/Sessions/" + session()["Id"]
    film = next(i for i in api("GET", "/Items?recursive=true&includeItemTypes=Movie", token=token)["Items"] if i["Name"].startswith("Örnen"))
    api("POST", sid + "/Playing?playCommand=PlayNow&itemIds=" + film["Id"] + "&startPositionTicks=60000000", token=token)
    check("the film picked on the phone plays", until(lambda: len(Gl.shown) > 40, 30000), the_log()[-1500:])
    controls(); at = re.search(r"0:(\d\d)", screen()); check("from where the phone said", at and 6 <= int(at.group(1)) <= 14, screen())
    api("POST", sid + "/Playing/Pause", token=token); until(lambda: "[player] paused" in the_log(), 5000); n = len(Gl.shown); advance(1500); check("pause", len(Gl.shown) - n < 3 and "[player] paused" in the_log(), len(Gl.shown) - n)
    api("POST", sid + "/Playing/Unpause", token=token); check("and on", until(lambda: len(Gl.shown) > n + 30, 8000))
    api("POST", sid + "/Playing/Seek?seekPositionTicks=300000000", token=token); n = len(Gl.shown); check("to 30 s", until(lambda: the_log().count("/stream.ts") >= 2 and len(Gl.shown) > n + 40, 20000), the_log()[-900:])
    api("POST", sid + "/Message", {"Text": "Lunch", "TimeoutMs": 5000}, token=token); check("a message is shown over it", until(lambda: sees("Lunch"), 5000), screen()); advance(8000); check("for a while", not sees("Lunch"))
    api("POST", sid + "/Playing/Stop", token=token); check("stop: the decoder is given back", until(lambda: Decoder.log[-1] == ("freed", 1, 0), 8000), Decoder.log[-1]); advance(1500)
    api("POST", sid + "/Command", {"Name": "SendString", "Arguments": {"String": "midnight"}}, token=token); check("text from the phone searches", until(lambda: sees("MidnightHarb") and sees("midnight"), 12000), screen())
    tell_car(Car.hu, 2, 3, 1); advance(300); o = Decoder.log.count(("opened",)); api("POST", sid + "/Playing?playCommand=PlayNow&itemIds=" + film["Id"], token=token); until(lambda: "[hand] 1 asked for" in the_log()[-900:], 6000); advance(2500)
    check("driving, the phone cannot start a film", Decoder.log.count(("opened",)) == o and sees("parked"), screen()); tell_car(Car.hu, 2, 0, 0); advance(300)
    check("the log does not say what it was", film["Id"] not in the_log() and "midnight" not in the_log().lower() and "Lunch" not in the_log())


def pump(a, b):
    try:
        while True:
            x = a.recv(65536)
            if not x: break
            b.sendall(x)
    except OSError: pass
    for s in (a, b):
        try: s.shutdown(socket.SHUT_RDWR)
        except OSError: pass


def tls_front(names):
    """https in front of the test server, with certificates of an authority of our own; which one is used can be changed"""
    d = os.path.join(OUT, "certificates"); os.makedirs(d); sh = lambda *a: subprocess.run(["openssl", *a], cwd=d, check=True, capture_output=True)
    dates = ("20260101000000Z", "20330101000000Z")
    sh("req", "-newkey", "rsa:2048", "-nodes", "-keyout", "ca.key", "-out", "ca.csr", "-subj", "/CN=Test"); certs.sign(d, "ca", False, *dates, certs.CA_EXT)
    for n, ca in names.items():
        sh("req", "-newkey", "rsa:2048", "-nodes", "-keyout", n + ".key", "-out", n + ".csr", "-subj", "/CN=jelly.test")
        certs.sign(d, n, ca, *dates, "subjectAltName=DNS:jelly.test")
    shutil.copy(d + "/ca.crt", os.path.join(UNIT, "HDD3", "Qt", "0x" + ID, "app", "content", "cacert.pem"))
    listen = socket.socket(); listen.bind(("127.0.0.1", 0)); listen.listen(20); use = [next(iter(names))]; host, port = os.environ["JELLY"].split("//")[1].split(":")

    def one(c):
        try:
            x = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); x.load_cert_chain("%s/%s.crt" % (d, use[0]), "%s/%s.key" % (d, use[0])); c = x.wrap_socket(c, server_side=True); s = socket.create_connection((host, int(port)))
        except OSError: return
        threading.Thread(target=pump, args=(c, s), daemon=True).start(); pump(s, c)

    def accept():
        while True: threading.Thread(target=one, args=(listen.accept()[0],), daemon=True).start()
    threading.Thread(target=accept, daemon=True).start(); Net.https = listen.getsockname()[1]
    return use


def story_tls():
    """https by name, with and without a certificate that is known; music goes on when the app is left and the car drives"""
    use = tls_front({"own": 0, "good": 1}); start(4); type_address("https://jelly.test"); tap_on("Connect", True)
    check("a certificate of nobody known is refused, in words", until(lambda: sees("not trusted"), 20000), screen()[:400] + the_log()[-600:])
    tap_on("Validate"); advance(200); tap_on("Connect", True); check("without the check it is taken", until(lambda: sees("enter this code"), 20000), screen()[:300])
    tap_on("Change Server"); advance(300); tap_on("Validate"); use[0] = "good"; advance(9000); log_in()
    check("port 443 as the unit knows it", ("register", "https://jelly.test:443/") in Net.calls and (6, 443) in Net.permits and "certificate checked" in the_log(), Net.calls[:5])
    print("       the handshake took", re.findall(r"after (\d+) ms, certificate", the_log())[:3], "ms of made-up time")
    scroll_to("Första"); tap_on("Första"); check("an album", until(lambda: sees("Track Ö 2"), 9000), screen()); advance(400); tap_on("Track Ö 2"); w = len(Car.writes)
    check("a song plays, without the video decoder", until(lambda: len(Car.writes) > w + 100, 20000) and not Decoder.log, the_log()[-900:])
    at = lambda: re.findall(r"play: song, from (\d+) ms of \d+, number (\d) of 3", the_log())
    car_button(NEXT); check("the car's next button: the next song", until(lambda: at()[-1] == ("0", "3"), 5000), at()); advance(1500)
    n = len(at()); car_button(NEXT); advance(1000); check("there is none after the last one", len(at()) == n, at())
    car_button(PREV); check("previous, when a song has just begun: the one before", until(lambda: at()[-1] == ("0", "2"), 5000), at()); advance(9000)
    n = len(at()); car_button(PREV); check("and later: the same one from its beginning", until(lambda: len(at()) > n, 5000) and at()[-1] == ("0", "2"), at()); advance(1500)
    sounds = the_log().count("[player] sound:"); w = len(Car.writes); car_button(PLAY); advance(300); w = len(Car.writes); advance(500); a = len(Car.writes) == w; car_button(PLAY); check("play and pause", a and until(lambda: len(Car.writes) > w + 20, 5000), len(Car.writes) - w)
    place(2); w = len(Car.writes); advance(3000); check("the app is left: it goes on", len(Car.writes) > w + 280, len(Car.writes) - w)
    tell_car(Car.hu, 2, 3, 1); w = len(Car.writes); advance(3000); check("the car drives: it goes on", len(Car.writes) > w + 280, len(Car.writes) - w)
    check("the next song comes by itself", until(lambda: the_log().count("[player] sound:") > sounds, 60000), the_log()[-600:]); place(4); advance(300); check("and is on the screen", sees("Track Ö 3"), screen())
    Car.sound_free = False; tell_car(Car.listener, 6, 0); advance(300); w = len(Car.writes); advance(500); check("another source takes the sound: silent", len(Car.writes) == w and sees("another source"), screen())


class Front: port, held, broken, asked = 0, False, False, []         # asked: the requests for the driver display's pictures


def cover_front():
    """in front of the test server: it can hold back or refuse the pictures for the driver display"""
    listen = socket.socket(); listen.bind(("127.0.0.1", 0)); listen.listen(20); Front.port = listen.getsockname()[1]; host, port = os.environ["JELLY"].split("//")[1].split(":")

    def one(c):
        try:
            head = b""
            while b"\r\n\r\n" not in head:
                x = c.recv(65536)
                if not x: c.close(); return
                head += x
            if b"format=Png" in head: Front.asked.append(head.decode())
            while b"format=Png" in head and Front.held: time.sleep(.01)
            if b"format=Png" in head and Front.broken: c.close(); return
            s = socket.create_connection((host, int(port))); s.sendall(head)
        except OSError: return
        threading.Thread(target=pump, args=(c, s), daemon=True).start(); pump(s, c)

    def accept():
        while True: threading.Thread(target=one, args=(listen.accept()[0],), daemon=True).start()
    threading.Thread(target=accept, daemon=True).start()


def story_display():
    """what plays, on the driver display: songs, a film, an episode; a slow server; another source; the setting; the end"""
    cover_front(); start(4); update_checked(); type_address("http://127.0.0.1:%d" % Front.port); token = log_in(); told = Car.display; NOTHING = ["", "", "", ""]
    ids = {i["Name"]: i["Id"] for i in api("GET", "/Items?recursive=true&includeItemTypes=MusicAlbum,Series,Movie", token=token)["Items"]}
    for i in ids.values():                               # the server makes them now: under load that takes longer than the made-up time of this unit
        try: urllib.request.urlopen(os.environ["JELLY"] + "/Items/%s/Images/Primary?maxWidth=200&maxHeight=200&format=Png" % i, timeout=60).read()
        except OSError: pass
    song = lambda letter, n: ["Senstream", *(("Fjordband", "Första Snön") if letter == "Ö" else ("The Test Tones", "Sine of the Times")), "Track %s %d" % (letter, n)]
    since = lambda k, lines, picture=None: [x for x in told[k:] if x.lines == lines and (picture is None or bool(x.picture) == picture)]
    brief = lambda k=0: [x[:4] for x in told[k:]]
    check("nothing is told before something plays", not told and "[dim]" not in the_log(), brief())
    scroll_to("Första"); tap_on("Första"); until(lambda: sees("Track Ö 2"), 9000); advance(400); tap_on("Track Ö 1")
    check("a song: artist, album, title and cover", until(lambda: since(0, song("Ö", 1), True), 30000) and told[-1].size == (200, 200), brief()); advance(9000)
    x = since(0, song("Ö", 1), True); check("it goes twice, three seconds apart, and no more", len(x) == 2 and 2900 < x[1].at - x[0].at < 3500 and {tuple(y.lines) for y in told} == {tuple(song("Ö", 1))}, brief())
    check("the cover is asked for once, with the login", len(Front.asked) == 1 and "/Items/%s/Images/Primary?" % ids["Första Snön"] in Front.asked[0] and "Token=" in Front.asked[0].partition("\r\n")[2] and "Token" not in Front.asked[0].partition("\r\n")[0], len(Front.asked))
    k = len(told); car_button(NEXT); check("the next song", until(lambda: len(told) > k, 5000) and told[k].lines == song("Ö", 2) and told[k].picture == x[0].picture, brief(k))
    Car.sound_free = False; tell_car(Car.listener, 6, 0); k = len(told); advance(9000)
    check("another source has the sound: not even the second time is sent", len(told) == k, brief(k))
    Car.sound_free = True; car_button(PLAY); advance(9000); check("the sound is back: told again, twice", [y.lines for y in told[k:]] == [song("Ö", 2)] * 2 and len(Front.asked) == 1, (brief(k), len(Front.asked)))
    k = len(told); car_button(PLAY); advance(6000); check("a pause changes nothing", len(told) == k, brief(k)); car_button(PLAY); advance(500)

    quiet = lambda: Car.log[-1][0] == "close"
    Car.mode = 6; advance(1500); check("music plays on while the reversing camera is up", not quiet(), Car.log[-1]); Car.mode = 1; advance(1500)
    print("---- the setting"); tap(40, 100); advance(500); tap(40, 100); advance(1200)
    tap(710, 94); scroll_to("Show on the driver display"); k = len(told); tap_on("Show on the driver display"); advance(9000)
    check("turned off: cleared, twice", [(y.lines, y.picture) for y in told[k:]] == [(NOTHING, None)] * 2, brief(k))
    k = len(told); tap_on("Show on the driver display"); check("turned on: there again, with the cover it already has", until(lambda: len(told) > k, 5000) and told[k].lines[1] == "Fjordband" and told[k].picture == x[0].picture and len(Front.asked) == 1, brief(k))
    tap_on("Pause while backing"); advance(400); tap_on("Films and music"); advance(400); Car.mode = 6; advance(1500); check("with All, music waits for the camera too", quiet(), Car.log[-1]); Car.mode = 1; advance(1500); check("and goes on", not quiet(), Car.log[-1]); tap(40, 100); advance(800)

    print("---- a slow server"); scroll_to("Road Trip"); tap_on("Road Trip"); until(lambda: sees("Track Å 1"), 9000); advance(400); k = len(told); tap_on("Track Ö 3"); until(lambda: since(k, song("Ö", 3)), 9000)
    Front.held = True; k = len(told); car_button(NEXT); check("the text does not wait for the cover for long", until(lambda: since(k, song("Å", 1)), 9000) and len(Front.asked) == 2 and not since(k, song("Å", 1), True), (brief(k), len(Front.asked)))
    k = len(told); car_button(NEXT); check("nor does the next song", until(lambda: since(k, song("Ö", 2)), 3000) and told[-1].picture == x[0].picture, brief(k))
    Front.held = False; time.sleep(1); advance(4000); check("a cover that comes too late is not shown", all(y.picture == x[0].picture for y in since(k, song("Ö", 2))) and not since(k, song("Å", 1)), brief(k))
    k = len(told); car_button(PREV)
    if not until(lambda: since(k, song("Å", 1)), 3000): car_button(PREV)      # the song was past its beginning
    check("asked for again it comes: another picture, under another name", until(lambda: since(k, song("Å", 1), True), 30000) and told[-1].picture != x[0].picture and told[-1].name != x[0].name, brief(k))
    check("the pictures do not pile up", [f for f in sorted(os.listdir(DATA)) if f.startswith("cover")] == ["cover0.png", "cover1.png"], os.listdir(DATA))

    print("---- a film, an episode"); tap(40, 100); advance(800); tap(40, 100); advance(1200)
    def to_top():
        for _ in range(8): emit("finger(int,int,int)", 0, 400, 400); [(advance(16), emit("finger(int,int,int)", 2, 400, 400 + 40 * i)) for i in range(1, 9)]; emit("finger(int,int,int)", 1, 400, 720); advance(600)
    to_top(); scroll_to("Första"); tap_on("Första"); until(lambda: sees("Track Ö 2"), 9000); advance(400); Front.broken = True; k, n = len(told), len(Front.asked); tap_on("Track Ö 1")
    check("a cover that does not come: the text alone, and it is asked for once", until(lambda: since(k, song("Ö", 1)), 30000) and not advance(9000) and not since(k, song("Ö", 1), True) and len(Front.asked) == n + 1, (brief(k), len(Front.asked) - n))
    Front.held = True; k, n = len(told), len(Front.asked); car_button(NEXT); until(lambda: len(Front.asked) > n, 9000); car_button(NEXT); until(lambda: since(k, song("Ö", 3)), 9000)
    Front.held = False; time.sleep(1); advance(9000); check("one that fails after the next song began is asked for once more, for that song", len(Front.asked) == n + 2 and since(k, song("Ö", 3)), (brief(k), len(Front.asked) - n))
    Front.broken = False; k = len(told); car_button(PREV)
    if not until(lambda: since(k, song("Ö", 2)), 3000): car_button(PREV)
    check("the next song of the album gets it", until(lambda: since(k, song("Ö", 2), True), 9000), brief(k))
    tap(40, 100); advance(800); tap(40, 100); advance(1200); to_top()
    scroll_to("See all"); tap_on("Seeall"); until(lambda: sees("Sista"), 9000); advance(400); tap_on("Sista"); until(lambda: sees("Play"), 9000); advance(400); k = len(told); tap_on("Play")
    film = ["Senstream", "", "", "Sista Färjan (2019)"]; check("a film: its title and poster", until(lambda: since(k, film, True), 30000) and told[-1].size == (133, 200) and ids[film[3]] in Front.asked[-1], brief(k))
    controls(); k = len(told); tap(40, 100); advance(6000); check("closed: cleared, twice", [(y.lines, y.picture) for y in told[k:]][-2:] == [(NOTHING, None)] * 2 and len(since(k, NOTHING)) == 2, brief(k))
    tap(40, 100); advance(800); tap(40, 100); advance(1200); scroll_to("Paper"); tap_on("Paper"); advance(3000)
    if not sees("Play"): tap(150, 520); until(lambda: sees("Play"), 9000); advance(400)
    k = len(told); tap_on("Play"); check("an episode: the series, its own title, and the poster of the series", until(lambda: told[k:] and told[-1].picture, 30000) and told[-1].lines[:3] == ["Senstream", "Paper Planets", ""] and told[-1].lines[3].startswith("Paper Planets S01E0") and told[-1].size == (133, 200) and ids["Paper Planets"] in Front.asked[-1], brief(k))
    said = the_log(); check("no title, server or token in the log", not [w for w in ("Paper", "Sista", "Track", "127.0.0.1", "Token", open(os.path.join(DATA, "settings.txt")).read().split("token=")[1].split()[0]) if w in said])
    print("---- the app closes"); advance(1000); k = len(told); car_button(NEXT); check("another one begins just before", until(lambda: len(told) > k, 9000)); k = len(told); run(gui, 0); advance(590); check("it is cleared before the app is gone", since(k, NOTHING), brief(k))      # main() waits 600 ms


globals()["story_" + STORY]()
place(2); advance(800)
named = [int(i, 16) for i in re.findall(r"\[thread\] name: ([0-9a-f]+)", the_log())]      # one for each connection to a host name
check("no handle of a thread that looks a name up is left open: %d threads" % len(named), not [i for i in named if thread_handles[i] in files], named)
check("nothing was written past the end of a block", not fences(), fences())
low = [(t.name, t.used(), t.reserved) for t in all_threads]
check("stacks: at most %d of %d kB in use on a thread" % max((u // 1024, r // 1024) for _, u, r in low[1:]), all(u < r * .8 for _, u, r in low), low)
log = the_log(); private = [w for w in ("a.ts", "b.ts") if w in log]
check("no name of a film in the log", not private, private)
errors = [l for l in log.splitlines() if "ERROR" in l]
check("no errors in the log but those meant", not errors if STORY in ("options", "subs_server", "remote_server", "film", "plain", "silent", "taken", "handover", "refused", "driving", "damaged", "hush", "hush_off", "late", "hw_late", "hw_glow_follow", "hw_glow_bright", "dry", "backing", "covered", "hw_backing", "display", "hw_allowed", "leave", "behind", "own", "own_slow", "server", "own_server", "hw", "hw_plain", "hw_bframes", "hw_holds", "hw_off", "hw_small", "hw_room", "hw_room_wide", "hw_room_full", "hw_room_subs", "hw_camera", "hw_drives", "hw_stops", "hw_size", "hw_server", "glow", "hw_glow", "hw_glow_light", "hw_glow_keys") else True, errors[:5])
open(os.path.join(OUT, "view.log"), "w").write(log)
sys.exit("%s: %d FAILED" % (STORY, len(fails)) if fails else 0)
