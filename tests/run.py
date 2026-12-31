#!/usr/bin/env python3
"""All tests, several at a time: core/ against ffmpeg, and the program for the unit in the emulator on both processors. With JELLY,
JELLY_USER and JELLY_PASSWORD in the environment (a server made for testing) also everything that needs a Jellyfin.

    .venv/bin/python build.py package && .venv/bin/python build.py package --fake-plane && .venv/bin/python tests/run.py"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
jobs = [("core", None), ("tone", None), ("subs", None), ("glow", None), ("directions", None), ("remote", None), ("assets", None)] + ([("jelly", None), ("ui", None)] if "JELLY" in os.environ else []) + [(s, c) for s in ("film", "plain", "silent", "late", "late_short", "taken", "driving", "damaged", "hush", "hush_off", "handover", "refused", "behind", "stays", "broken", "leave", "dry", "backing", "backing_server", "covered", "beside", "detail") + (("server", "tls", "display") if "JELLY" in os.environ else ()) for c in ("A15", "A9")]
jobs += [(s, "A9") for s in ("own", "own_slow", "own_sizes", "glow", "options", "logs") + (("server_short", "own_server", "subs_server", "remote_server") if "JELLY" in os.environ else ())]
jobs += [(s, "A9") for s in ("hw", "hw_plain", "hw_bframes", "hw_holds", "hw_refuses", "hw_fails", "hw_taken", "hw_off", "hw_small", "hw_small_off", "hw_room", "hw_room_wide", "hw_room_full", "hw_room_subs", "hw_list", "hw_camera", "hw_backing", "hw_drives", "hw_stops", "hw_allowed", "hw_size", "hw_glow", "hw_glow_light", "hw_glow_follow", "hw_glow_keys", "hw_glow_lag", "hw_glow_cuts", "hw_glow_again", "hw_backing_pick", "hw_glow_bright", "hw_late", "hw_glow_fails") + (("hw_server", "hw_busy") if "JELLY" in os.environ else ())]


def one(j):
    cmd = [sys.executable, os.path.join(HERE, j[0] + "_test.py")] if j[1] is None else [sys.executable, os.path.join(HERE, "emulate.py"), j[0]]
    return subprocess.run(cmd, env=dict(os.environ, CPU=j[1] or ""), capture_output=True, text=True)


early = {j: one(j) for j in jobs if j[0] == "jelly"}      # it marks films as played, which the stories play: so it is over before they begin
with ThreadPoolExecutor(int(os.environ.get("JOBS") or max(2, (os.cpu_count() or 4) // 2))) as pool: results = list(pool.map(lambda j: early.get(j) or one(j), jobs))
bad = 0
for (name, cpu), r in zip(jobs, results):
    ok = r.stdout.count("ok    ")
    print("%-10s %-4s %s, %d checks passed" % (name, cpu or "", "FAILED" if r.returncode else "ok", ok))
    if r.returncode: bad += 1; print("\n".join(l for l in r.stdout.splitlines() if not l.startswith("ok")) + "\n" + r.stderr[-1500:])
sys.exit("%d FAILED" % bad if bad else 0)
