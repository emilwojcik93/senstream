# Senstream: context for an agent

## Goal

A Jellyfin client for Volvo Sensus head units (Windows CE 7, ARM, Qt 5.1, 768x1024 portrait).
This repository is a modified version of [mackattack3k/senstream](https://github.com/mackattack3k/senstream) for the IHU 3.0. The IHU 3.2
paths of the code stay, but they are not tried here.

## Map

- `core/`: plain C that also runs on a PC. Screens and touches (`browse.c`, `options.c`), server (`jelly.c`), HTTP and TLS (`http.c`), sound and subtitles.
- `src/`: all that deals with the unit. Player, decoders, video plane (`graph30.c`), sound, firewall, buttons.
- `ihu/`, `h264/`: toolchain, startup code and the port of the FFmpeg decoder.
- `third_party/`: unmodified foreign code. Do not change it.
- `tests/`: `run.py` runs all. `emulate.py` runs the ARM program. `certs.py` makes test certificates. `server.py` is a test Jellyfin. `graph30/` is the video plane bench.
- `ci/index.py`: writes the Homebrew list. `tools/`: VBF packer, clips, font, preview.

## Build and test

    python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
    .venv/bin/python build.py package && .venv/bin/python build.py package --fake-plane
    .venv/bin/python tests/server.py .venv/bin/python tests/run.py && .venv/bin/python tests/graph30/run.py

## Changes and releases

- Titles of commits are conventional commits.
- `.github/workflows/original.yml` opens an issue when the original has a release newer than `ci/original.txt`.
- `.github/workflows/build.yml` builds and tests each push and pull request.
- A release is a tag `v` plus `VersionName` of `app.conf`. Raise `Version` and `VersionName` together and add a part to `CHANGELOG.md`.
  `release.yml` publishes the VBF and writes `spappstore.json`.

## Facts that the code does not show

- The unit hands out stack page by page. `touch_stack` and `-Wframe-larger-than=3900` exist for this.
- The video plane is above the window in a car. Put nothing in the place of the picture.
- The unit's renderer takes no time stamps for B-pictures. So the app asks for H.264 Baseline.
- The car gives the sound to the app that started last. `Category = 1` got the sound back in a car. Category 3 did not. The app is
  Category 3 all the same, to run beside Android Auto+. `sound.c` asks in other ways.
- Keep the PackageID in `app.conf`. The login is in the folder of this ID and would be lost.
- The video decoder is shared with the programs of the car. A unit restarted before while an app used it. Keep the mark `decoder.try`.
- A server whose transcoder stops can close the stream cleanly. `player.c` compares the received time with the length.
- The emulator and the graph30 stand-ins are written from the files of the unit. A pass does not prove behaviour in a car.
- Three checks of the graph30 bench fail under wine only.
- A job that does not fit in the queue of `jelly.c` is dropped. A page then shows an error. A login job has no such message.

## Rules

- Never write the registry of the unit, start at boot, install a driver or change the firewall in a new way.
- Films are for a parked car unless the person turned on the setting that allows video while driving. Only the exact value 1 allows.
- The reversing camera has priority with every setting. Never weaken these checks.
- Never put a title, server, user, password or token in a log.
- Keep each attribution in `THIRD-PARTY.md` and in the file headers.

## Method

- Make small steps, with one check for each. Write the test first where possible, see it fail, then see it pass.
- Think first and state each assumption. Write the least code. Change only what is necessary.
- For large work, give the parts to agents with roles (search, build, break, review). Two agents never write to the same files.
- An agent that did not write the code reviews it.
- Write all text in English in the style of ASD-STE100: short sentences, active voice, one term for one thing.
- Use skills and MCP servers where they help.
