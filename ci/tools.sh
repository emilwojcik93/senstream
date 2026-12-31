#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Gets the Python tools (zig, unicorn, pillow) into a folder that stays between the runs, and prints PYTHON=<path>.
# The same requirements.txt gives the same folder. IHU_TOOLS: another place for it.
set -eu
cd "$(dirname "$0")/.."
cache=${IHU_TOOLS:-$HOME/.cache/ihu-build}
venv=$cache/py-$(sha256sum requirements.txt | cut -c1-12)
mkdir -p "$cache"
exec 9> "$venv.lock"
flock 9
if [ ! -e "$venv/ready" ]; then
    rm -rf "$venv"
    python3 -m venv "$venv" >&2
    "$venv/bin/python" -m pip install --quiet --disable-pip-version-check --no-cache-dir -r requirements.txt >&2
    touch "$venv/ready"
fi
echo "PYTHON=$venv/bin/python"
