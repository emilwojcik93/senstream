#!/usr/bin/env python3
"""Checks core/tone.c on a PC. Needs numpy, scipy and a C compiler.

  python tests/tone_test.py [name ...]"""
import ctypes
import os
import subprocess
import sys
import tempfile

import numpy as np
from scipy import signal

HERE = os.path.dirname(os.path.abspath(__file__))
R = 48000


class Set(ctypes.Structure):
    _fields_ = [(n, ctypes.c_int) for n in ("level", "night", "speech", "hiss", "whistle", "gain")]


class Now(ctypes.Structure):
    _fields_ = [("loudness", ctypes.c_int), ("gain", ctypes.c_int), ("limit", ctypes.c_int), ("notches", ctypes.c_int), ("notch", ctypes.c_int * 3), ("over", ctypes.c_uint)]


tmp = tempfile.mkdtemp()
lib_path = os.path.join(tmp, "tone.so")
subprocess.check_call([os.environ.get("CC", "cc"), "-O2", "-Wall", "-Wextra", "-shared", "-fPIC", "-o", lib_path, os.path.join(HERE, "..", "core", "tone.c")])
lib = ctypes.CDLL(lib_path)
failed = 0


def check(name, good, what):
    global failed
    failed += not good
    print("  %-4s %s: %s" % ("ok" if good else "FAIL", name, what))


def run(x, change=None, piece=1152, **chosen):
    """x: (n, 2) floats. change: {second: settings} for choices made while it plays"""
    x = np.ascontiguousarray(x, np.float32)
    lib.tone_choose(ctypes.byref(Set(**chosen)))
    lib.tone_start(R, 0)
    out, done = np.zeros((len(x) + 96, 2), np.int16), 0
    change = dict(change or {})
    for at in range(0, len(x), piece):
        for s in [s for s in change if at >= s * R]: lib.tone_choose(ctypes.byref(Set(**change.pop(s))))
        n = min(piece, len(x) - at)
        done += lib.tone_run(x[at:].ctypes.data_as(ctypes.c_void_p), n, 2, out[done:].ctypes.data_as(ctypes.c_void_p))
    now = Now()
    lib.tone_tell(ctypes.byref(now))
    return out[:done].astype(float) / 32767, now


def db(p): return 10 * np.log10(p + 1e-20)
def power(x, a=0, b=None): return db((x[int(a * R):None if b is None else int(b * R)] ** 2).mean())
def tone(hz, s, amp=1.0): return amp * np.sin(2 * np.pi * hz * np.arange(int(s * R)) / R)
def both(x): return np.stack([x, x], 1)


def speech(s, amp=.2, seed=3):
    g, t = np.random.default_rng(seed), np.arange(int(s * R)) / R
    f0 = 130 + 25 * np.sin(2 * np.pi * .7 * t) + 9 * np.sin(2 * np.pi * 5 * t)
    v = sum(np.sin(k * 2 * np.pi * np.cumsum(f0) / R) / k ** 1.1 for k in range(1, 28))
    words = signal.sosfilt(signal.butter(2, 8, fs=R, output="sos"), (g.random(len(t) // 9600 + 1) > .3).repeat(9600)[:len(t)].astype(float))
    v = v * words
    return amp * v / abs(v).max()


def band(x, a, b):
    f, p = signal.welch(x[:, 0], R, nperseg=8192)
    return db(p[(f >= a) & (f < b)].mean())


def story_same():
    x = np.stack([speech(4, .5), speech(4, .4, 5)], 1)
    y, now = run(x)
    d = 240 - 48                                         # what the header says, less the block that is being filled
    ref = signal.sosfilt(signal.butter(2, 22, "high", fs=R, output="sos"), x, axis=0)
    e = y[d + R:R * 3 + d] - ref[R:R * 3]
    check("nothing chosen", power(e) - power(x) < -60 and not now.over, "the sound comes out unchanged %d frames later, error %.0f dB" % (d, power(e) - power(x)))


def story_loud():
    """the server's stereo mix of a loud scene: twice too loud"""
    t = np.arange(8 * R) / R
    x = np.stack([1.2 * np.sin(2 * np.pi * 110 * t) + .7 * np.sin(2 * np.pi * 1000 * t) * (np.sin(2 * np.pi * .8 * t) > 0), 1.3 * np.sin(2 * np.pi * 131 * t) + .6 * np.sin(2 * np.pi * 900 * t)], 1)
    y, now = run(x)
    cut = np.clip(x, -1, 1)
    f, p = signal.welch(y[R:, 1], R, nperseg=R)
    _, q = signal.welch(cut[R:, 1], R, nperseg=R)
    near = np.zeros(len(f), bool)
    for hz in (131, 900): near |= abs(f - hz) < 12
    clean, dirty = db(p[~near & (f > 60)].sum() / p.sum()), db(q[~near & (f > 60)].sum() / q.sum())
    check("no cutting", abs(y).max() <= .8925, "the largest sample is %.3f" % abs(y).max())
    check("clean", clean < -32 and clean < dirty - 12, "distortion %.1f dB; %.1f dB when it is cut off at 16 bits" % (clean, dirty))
    check("told", now.over > 1000 and now.limit > 40, "%d samples above full scale, the limiter took %.1f dB" % (now.over, now.limit / 10))
    g = np.random.default_rng(1)
    hard = np.zeros((R * 2, 2)); at = g.integers(0, 2 * R, 60); hard[at] = g.choice([-7, 7, 3, -2], (60, 2)); hard += .1 * g.standard_normal(hard.shape)
    y, _ = run(hard, level=1, night=1, speech=2)
    check("single peaks", abs(y).max() <= .8925, "the largest sample is %.3f" % abs(y).max())


def story_level():
    for amp in (.03, .1, .5, 1.6):
        y, now = run(both(speech(30, amp)), level=1)
        # measured with the same weighting as BS.1770 without gates, on the spoken seconds
        k = signal.sosfilt(signal.butter(2, 60, "high", fs=R, output="sos"), y[15 * R:, 0])
        w = np.array([(k[i:i + R // 5] ** 2).mean() for i in range(0, len(k) - R // 5, R // 5)])
        level = db(w[w > w.max() / 30].mean()) + 3 + 1.2      # both channels, and speech gains about this much by the weighting
        check("film at %.2f" % amp, abs(level + 19) < 3.5, "comes out at %.1f, asked -19; gain %.1f dB" % (level, now.gain / 10))
    x = np.concatenate([both(speech(12, .1)), np.random.default_rng(2).standard_normal((20 * R, 2)) * 3e-4, both(speech(6, .1, 9))])
    y, _ = run(x, level=1)
    quiet = power(y, 28, 31) - power(x, 28, 31)
    check("silence is not lifted more", quiet < power(y, 8, 12) - power(x, 8, 12) + 1.5, "%.1f dB in the silence, %.1f dB in the speech before" % (quiet, power(y, 8, 12) - power(x, 8, 12)))


def story_night():
    x = np.concatenate([both(speech(8, .06)), both(speech(8, .8) + tone(50, 8, .5)), both(speech(8, .06, 4))])
    y, _ = run(x, night=1)
    was, is_ = power(x, 10, 15) - power(x, 2, 7), power(y, 10, 15) - power(y, 2, 7)
    check("night", is_ < was - 8, "loud and quiet were %.1f dB apart, now %.1f dB" % (was, is_))
    check("bass", band(y[10 * R:15 * R], 40, 60) - band(y[10 * R:15 * R], 300, 3000) < band(x[10 * R:15 * R], 40, 60) - band(x[10 * R:15 * R], 300, 3000) - 5, "less of it")
    check("quiet scene after it", power(y, 18, 23) > power(x, 18, 23) + 3, "lifted by %.1f dB" % (power(y, 18, 23) - power(x, 18, 23)))


def story_begins():
    """each stream begins at its level: a seek is a new stream"""
    for chosen in ({}, dict(night=1), dict(level=1, night=1, speech=2)):
        y, _ = run(both(tone(700, 6, .045)), **chosen)
        early, late = power(y, .15, .35), power(y, 1.5, 2.5)
        check("from the first moment, %s" % (chosen or "nothing chosen"), abs(early - late) < 4, "%.1f dB, later %.1f dB" % (early, late))


def story_speech():
    g = np.random.default_rng(5)
    side = signal.sosfilt(signal.butter(2, [200, 6000], "band", fs=R, output="sos"), g.standard_normal(6 * R)) * .1
    v = speech(6, .2)
    x = np.stack([v + side, v - side], 1)
    for n, least in ((1, 5), (2, 9)):
        y, _ = run(x, speech=n)
        m, d, m0, d0 = both((y[:, 0] + y[:, 1]) / 2), both((y[:, 0] - y[:, 1]) / 2), both(v), both(side)
        gain = (band(m, 1000, 4000) - band(d, 1000, 4000)) - (band(m0, 1000, 4000) - band(d0, 1000, 4000))
        check("voices %d" % n, gain > least, "%.1f dB further in front of the rest" % gain)


def story_whistle():
    v, g = speech(14, .25), np.random.default_rng(6)
    x = both(v + tone(14200, 14, .01) + tone(7710, 14, .012) + 4e-4 * g.standard_normal(14 * R))
    y, now = run(x, whistle=1)
    z, _ = run(x)
    f, p = signal.welch(y[8 * R:, 0], R, nperseg=8192); _, q = signal.welch(z[8 * R:, 0], R, nperseg=8192)
    for hz in (7710, 14200):
        i = abs(f - hz) < 30
        check("whistle at %d Hz" % hz, db(q[i].sum()) - db(p[i].sum()) > 15, "%.0f dB quieter; taken out: %s" % (db(q[i].sum()) - db(p[i].sum()), list(now.notch)[:now.notches]))
    i = (f > 200) & (f < 6000)
    check("the voice stays", abs(db(q[i].sum()) - db(p[i].sum())) < .5, "%.2f dB" % (db(q[i].sum()) - db(p[i].sum())))
    notes = np.concatenate([tone(hz, .4, .2) * np.hanning(int(.4 * R)) for hz in (2637, 3136, 3520, 2794, 4186, 3951, 3520, 2637) * 4])
    y, now = run(both(notes), whistle=1); z, _ = run(both(notes))
    check("a melody is none", now.notches == 0 and abs(power(y) - power(z)) < .1, "%d taken out" % now.notches)


def story_hiss():
    g = np.random.default_rng(7)
    noise = .002 * g.standard_normal((20 * R, 2))
    x = noise.copy(); x[6 * R:12 * R] += both(speech(6, .3)); loud = .05 * g.standard_normal((3 * R, 2)); x[15 * R:18 * R] += loud
    y, _ = run(x, hiss=1); z, _ = run(x)
    a, b = band(y[4 * R:6 * R], 6000, 15000), band(z[4 * R:6 * R], 6000, 15000)
    check("hiss alone", a < b - 9, "%.1f dB quieter" % (b - a))
    a, b = band(y[int(15.2 * R):18 * R], 6000, 15000), band(z[int(15.2 * R):18 * R], 6000, 15000)
    check("a loud sound passes", abs(a - b) < 1, "%.2f dB" % (a - b))
    a, b = band(y[7 * R:12 * R], 200, 4000), band(z[7 * R:12 * R], 200, 4000)
    check("the voice stays", abs(a - b) < .3, "%.2f dB" % (a - b))


def story_change():
    """no click when something is chosen while it plays"""
    x = both(tone(300, 8, .25))
    y, _ = run(x, change={1: dict(level=1), 3: dict(level=1, night=1), 4: dict(speech=2), 5: dict(hiss=1, whistle=1), 6: dict()})
    high = signal.sosfilt(signal.butter(6, 6000, "high", fs=R, output="sos"), y[:, 0])
    e = np.sqrt(np.convolve(high ** 2, np.ones(48) / 48, "same"))[R // 2:]
    check("choices", e.max() < .012, "the loudest click is %.0f dB below the tone" % -(20 * np.log10(e.max() / .177 + 1e-9)))
    bad = np.full((R, 2), np.nan); bad[::2] = 1e30
    y, _ = run(np.concatenate([bad, both(tone(400, 2, .3))]), level=1, night=1, speech=1, hiss=1, whistle=1)
    check("nonsense does no lasting harm", np.isfinite(y).all() and power(y, 2, 2.9) > -25, "%.0f dB after it" % power(y, 2, 2.9))
    x = both(speech(3, .3))
    a, _ = run(x, piece=1152, level=1); b, _ = run(x, piece=577, level=1); n = min(len(a), len(b))
    check("pieces of any size", abs(a[:n] - b[:n]).max() == 0, "the same sound")


stories = {k[6:]: v for k, v in list(globals().items()) if k.startswith("story_")}
for name in sys.argv[1:] or stories:
    print(name)
    stories[name]()
print("%d failed" % failed if failed else "all passed")
sys.exit(failed > 0)
