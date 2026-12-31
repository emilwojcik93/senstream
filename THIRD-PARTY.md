# Whose work this is

Senstream as a whole is under GPL-3.0 (`LICENSE`), as it contains parts of Android Auto+.

## This is a modified version

This is [Senstream](https://github.com/mackattack3k/senstream) 0.4.0 by mackattack3k, gltshhh and its other contributors, changed in 2026 for
the IHU 3.0. The authors of the original did not make this version and do not support it. Report its bugs at
[emilwojcik93/senstream](https://github.com/emilwojcik93/senstream/issues).

The changes: the video plane of the IHU 3.0, sound processing, subtitles, settings, library pages, control from a phone, rules for
driving, the light beside a film, tests and build. The git history lists each one.

## Modified works

| Work | Version | Licence | Change |
|---|---|---|---|
| [Senstream](https://github.com/mackattack3k/senstream) | 0.4.0, commit [dd2380b](https://github.com/mackattack3k/senstream/commit/dd2380b7b3ddf39798b71520dcf3be8d8c879c0a) | GPL-3.0 | modified in 2026 by emilwojcik93 |
| [Android Auto+](https://github.com/aaayd/SensusAndroidAutoPlus): `src/graph30.*`, `src/carword.c`, `tests/graph30/` | commit 2e3ef7c | GPL-3.0 | modified in 2026 by emilwojcik93 |

The other parts from Android Auto+, aaayd's Plex app and OpenIHU came with Senstream. Changes to them here are part of the first row.

## Parts and licences

| Part | By | Licence |
|---|---|---|
| `src/video.c`, `src/sound.c`, `src/log.c`, `src/car.c`, `src/args.h`, `src/firewall.c`, `src/permit*`, `src/qt_min.h`, `src/qt.imports`, `core/util.*`, the picture in `core/draw.c`, `ihu/` but `ihu/openihu/`, `tests/emulate.py`, `tools/deploy-vbf.py`, `tools/lzss.c` | Android Auto+ (aaayd), changed and trimmed | GPL-3.0 |
| `ask_otherwise` in `src/sound.c` | written in 2026 by emilwojcik93 after the calls that klusekP's [SensusCarPlay](https://github.com/klusekP/SensusCarPlay-Source) tries (`src/voice.h`) | GPL-3.0 or later |
| `src/graph30.*`, `src/carword.c` (from `src/wheel.c`) | Android Auto+ (aaayd), commit 2e3ef7c, by way of the NordProbe, changed: see their first comments | GPL-3.0 |
| `tests/graph30/` | Android Auto+ (aaayd), with more checks, by way of the NordProbe | GPL-3.0 |
| `src/shell.cpp`, `src/main.cpp` | after the same parts of Android Auto+ and aaayd's other apps; the HMI sequence follows sls13n's [sensus-sdk](https://github.com/sls13n/sensus-sdk) | here GPL-3.0 |
| `src/camera.c` | after `src/wheel.c` and `src/graph30.c` of Android Auto+ (aaayd) | GPL-3.0 |
| `src/dim.c`, the driver display calls | after `view/dim.c` of aaayd's [Plex app](https://github.com/aaayd/SPAppstore-Repo/blob/f98e7adcba/sources/Plex-1.0.0.zip) 1.0.0, which has it from Android Auto+ | GPL-3.0 |
| `ihu/openihu/` | [OpenIHU](https://github.com/x119/OpenIHU) (X119) | MIT, see `ihu/openihu/LICENSE`. Commit 86e343f, but `crt/ihulib.c` and `include/ihu/ihu.h` differ from it (changed in 2026, as the original Senstream has them since 2026-12-26) |
| `src/own.*`, `h264/`, `ihu/thread.*`, parts of `src/video.c` | aaayd's Plex app for the Sensus, which has them from Android Auto+ | GPL-3.0 |
| `third_party/ffmpeg/` | the H.264 decoder of [FFmpeg](https://ffmpeg.org) 7.1.6, unmodified files | LGPL 2.1 or later, see `third_party/ffmpeg/COPYING.LGPLv2.1` |
| `third_party/minimp3/` | [minimp3](https://github.com/lieff/minimp3) (lieff), unmodified | CC0 1.0 |
| `third_party/bearssl/` | [BearSSL](https://www.bearssl.org/) (Thomas Pornin), as Android Auto+ has it | MIT, see `third_party/bearssl/LICENSE.txt` |
| `third_party/stb/` | [stb_image](https://github.com/nothings/stb) (Sean Barrett), unmodified | public domain or MIT |
| `content/font.bin` | drawn from [Inter](https://github.com/rsms/inter) (The Inter Project Authors) | SIL Open Font License 1.1, see `content/font-license.txt` |
| `content/cacert.pem` | Mozilla's list of certificate authorities, as [certifi](https://github.com/certifi/python-certifi) has it | MPL 2.0, `licenses/MPL-2.0.txt` |

The package carries these licences: `LICENSE`, `COPYING.LGPLv2.1` and the folder `licenses/`.

No Volvo file or key is in it. "Jellyfin" is the name of the Jellyfin project. This app is unofficial: the Jellyfin team has not
made, supported or endorsed it, and its icon is its own.
