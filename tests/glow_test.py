#!/usr/bin/env python3
"""Checks core/glow.c on a PC: the colours of the cells, the bars that are part of a film, and the way from one colour to the next. Needs numpy and
a C compiler.

  python tests/glow_test.py"""
import ctypes as C
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
tmp = tempfile.mkdtemp()
stub = os.path.join(tmp, "stub.c")
open(stub, "w").write("""#include "%s/../core/os.h"
#include <stdio.h>
void os_lock(int l) { (void)l; } void os_unlock(int l) { (void)l; }
void os_log(const char *f, ...) { char t[500]; va_list a; va_start(a, f); fmt_v(t, sizeof t, f, a); va_end(a); printf("      %%s\\n", t); fflush(stdout); }
""" % HERE)
path = os.path.join(tmp, "glow.so")
subprocess.check_call([os.environ.get("CC", "cc"), "-O1", "-g", "-Wall", "-Wextra", "-fsanitize=undefined", "-fno-sanitize-recover=undefined", "-shared", "-fPIC", "-o", path, stub, os.path.join(HERE, "..", "core", "glow.c"), os.path.join(HERE, "..", "core", "util.c")])
lib = C.CDLL(path)
W, H, N = 16, 9, 144


class Source(C.Structure): _fields_ = [("y", C.c_void_p), ("u", C.c_void_p), ("v", C.c_void_p)] + [(n, C.c_int) for n in "y_row uv_row step w h".split()]
class Cells(C.Structure): _fields_ = [("y", C.c_ubyte * N), ("u", C.c_ubyte * N), ("v", C.c_ubyte * N)]


failed = 0


def check(name, good, what=""):
    global failed
    failed += not good
    print("%-5s %s%s" % ("ok" if good else "FAIL", name, "" if good else ": %s" % (what,)))


def yuv(rgb):
    r, g, b = [float(x) for x in rgb]
    return 16 + .257 * r + .504 * g + .098 * b, 128 - .148 * r - .291 * g + .439 * b, 128 + .439 * r - .368 * g - .071 * b


class Picture:
    """w x h with `row` bytes a line, pairs of u and v (v first with `turned`), filled by a function of place that gives a colour"""
    def __init__(self, w, h, colour, row=0, turned=0, planes=0, top=0, side=0, noise=0):
        row = row or w
        self.y = np.zeros((h, row), np.uint8) + 99; uv = np.zeros((h // 2, row), np.uint8) + 99
        for j in range(9):
            for i in range(16):
                a, b = side + (w - 2 * side) * i // 16, side + (w - 2 * side) * (i + 1) // 16
                c, d = top + (h - 2 * top) * j // 9, top + (h - 2 * top) * (j + 1) // 9
                Y, U, V = yuv(colour(i, j)); self.y[c:d, a:b] = round(Y)
                uv[c // 2:d // 2, a // 2 * 2:b // 2 * 2:2] = round(V if turned else U); uv[c // 2:d // 2, a // 2 * 2 + 1:b // 2 * 2:2] = round(U if turned else V)
        for k in (slice(0, top), slice(h - top, h)): self.y[k] = 16; uv[slice(k.start // 2, k.stop // 2)] = 128
        if side: self.y[:, :side] = self.y[:, w - side:w] = 16; uv[:, :side // 2 * 2] = uv[:, (w - side) // 2 * 2:w] = 128
        if noise: self.y = np.clip(self.y.astype(int) + np.random.default_rng(1).integers(0, noise + 1, self.y.shape), 0, 255).astype(np.uint8)
        self.uv = uv; self.planes = (uv[:, ::2].copy(), uv[:, 1::2].copy())
        p = lambda a: a.ctypes.data
        self.s = Source(p(self.y), p(self.planes[0]), p(self.planes[1]), row, row // 2, 1, w, h) if planes else Source(p(self.y), p(uv) + turned, p(uv) + (not turned), row, row, 2, w, h)


def cells(p): c = Cells(); lib.glow_measure(C.byref(p.s), C.byref(c)); return c
def at(u, v): f = (C.c_float * 3)(); lib.glow_at(C.c_float(u), C.c_float(v), f); return list(f)
def cut(): a, b = C.c_float(), C.c_float(); lib.glow_cut(C.byref(a), C.byref(b)); return a.value, b.value
def settle(t=[100000]): t[0] += 5000; lib.glow_step(t[0]); return t[0]


def mosaic(i, j): return (i * 16, j * 28, 255 - i * 14)


for name, kw in (("pairs", {}), ("a longer row, as the unit's decoder has it", {"row": 2048}), ("v before u", {"turned": 1}), ("planes of their own", {"planes": 1})):
    lib.glow_new(b"")
    p = Picture(1280, 720, mosaic, **kw); c = cells(p); lib.glow_give(C.byref(c)); settle()
    off = max(abs(a - b) for i in range(1, 15) for j in range(1, 8) for a, b in zip(at((i + .5) / 16, (j + .5) / 9), mosaic(i, j)))
    check("%s: each cell has its colour, at most %.1f off" % (name, off), off < 6, off)

check("outside of the film: the colour of its edge", at(-1, .5) == at(.5 / 16, .5) and at(2, 3) == at(15.5 / 16, 8.5 / 9))

print("---- from one colour to the next")
lib.glow_new(b"x"); white = cells(Picture(640, 360, lambda i, j: (255, 255, 255))); dark = cells(Picture(640, 360, lambda i, j: (0, 0, 0)))
lib.glow_give(C.byref(dark)); t = settle(); lib.glow_give(C.byref(white)); way = []
for k in range(60): t += 16; m = lib.glow_step(t); way.append(at(.5, .5)[0])
check("it takes a while and does not jump: %d after 0.1 s, %d after 0.3 s, %d after 1 s" % (way[5], way[18], way[59]), 40 < way[5] < 130 and 130 < way[18] < 200 and way[59] > 235, way[::6])
check("never more than a step of 20 in a frame", max(b - a for a, b in zip(way, way[1:])) < 20)
for k in range(80): t += 16; m = lib.glow_step(t)
check("and then it stands", m == 0 and at(.5, .5)[0] > 253, (m, at(.5, .5)))
C.c_int.in_dll(lib, "glow_wanted").value = 1
check("nothing to draw then", not lib.glow_due(t + 500)); lib.glow_give(C.byref(dark)); check("new colours: draw, but not at once", not lib.glow_due(t + 30) and lib.glow_due(t + 70))
C.c_int.in_dll(lib, "glow_wanted").value = 0; check("nor when nobody wants them", not lib.glow_due(t + 70))

print("---- bars of the film's own")


def watch(pictures, ms=200, start=[10 ** 6]):
    for p in pictures: start[0] += ms; lib.glow_bars(C.byref(p.s), start[0])
    return cut()


day = lambda i, j: (90 + i * 10, 120, 60 + j * 10)
night = lambda i, j: (0, 0, 0)
for w, h, top, side, name in ((1280, 720, 92, 0, "2.39:1 in 1280x720"), (736, 414, 53, 0, "2.39:1 in 736x414"), (1280, 720, 14, 0, "1.85:1"), (1280, 720, 0, 160, "4:3 in 1280x720"), (1920, 1080, 138, 0, "2.39:1 in 1920x1080")):
    lib.glow_new(b""); film = Picture(w, h, day, top=top, side=side, noise=4)
    early = watch([film] * 10); late = watch([film] * 10); want = (side / w, top / h)
    check("%s: seen, but only after some seconds" % name, early == (0, 0) and all(abs(a - b) < .004 for a, b in zip(late, want)), (early, late, want))
lib.glow_new(b"film"); film = Picture(1280, 720, day, top=92, noise=4); watch([film] * 20)
c = cells(film); check("then the cells are those of the film without them", min(c.y) > 80, min(c.y))
check("a dark scene changes nothing", watch([Picture(1280, 720, night)] * 40)[1] > .12)
lib.glow_new(b"film"); check("the same film goes on elsewhere: still known", cut()[1] > .12)
check("a picture that fills them, as in IMAX scenes: gone at once", watch([Picture(1280, 720, day)]) == (0, 0))
watch([film] * 20); lib.glow_new(b"other"); check("another film: nothing is known", cut() == (0, 0))
check("a dark film without bars, a light in the middle: none", watch([Picture(1280, 720, lambda i, j: (200, 180, 90) if 6 < i < 9 and 3 < j < 6 else (0, 0, 0))] * 40) == (0, 0), cut())
check("dark above only: none", watch([Picture(1280, 720, lambda i, j: (0, 0, 0) if j < 1 else (120, 120, 120))] * 40) == (0, 0), cut())
lib.glow_new(b"y"); check("bars of a shape that no film has: none", watch([Picture(1280, 720, day, top=80)] * 40) == (0, 0), cut())
sys.exit("%d FAILED" % failed if failed else 0)
