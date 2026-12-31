#!/usr/bin/env python3
"""core/directions.c on this computer (directions_test.c): when a direction of the navigation is spoken, by the lines of Android Auto+'s log.

    python3 tests/directions_test.py"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = tempfile.mkdtemp(prefix="directions_test_")
cc = os.environ.get("CC", "cc").split()
if not shutil.which(cc[0]): cc = [sys.executable, "-m", "ziglang", "cc"]
r = subprocess.run(cc + ["-g", "-Wall", "-o", T + "/t", HERE + "/tests/directions_test.c", HERE + "/core/directions.c"]).returncode
if not r: r = subprocess.run([T + "/t"]).returncode
shutil.rmtree(T)
sys.exit(1 if r else 0)
