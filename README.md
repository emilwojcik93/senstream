# Senstream for the IHU 3.0, a modified Jellyfin client

Senstream plays films, shows and music from your own Jellyfin server on the screen of a Volvo.
This version is for owners of a car with an IHU 3.0.

> [!IMPORTANT]
> **This is a modified version of [Senstream](https://github.com/mackattack3k/senstream) by its authors.** The authors of the
> original did not make it and do not support it. Report its bugs [here](https://github.com/emilwojcik93/senstream/issues), not to them.

> [!CAUTION]
> **This is an experiment. Unofficial software can permanently damage the head unit of your car.** There is no warranty. You use it
> at your own risk.
>
> - It is not from Volvo or the Jellyfin project. Do not ask them for help with it. It contains no Volvo file or firmware.
> - **The driver must not use it while the car moves.**
> - Apps have full access to the head unit. Only install apps from people you trust.

## How to install

You need a car with a Sensus IHU 3.0, [Homebrew](https://github.com/aaayd/SPAppstore) 0.1.16 or later on it, and a Jellyfin server that the
car can reach over the internet. An IHU 3.2 is not tried with this version.

**Turn off the original first.** Its entry in Homebrew has the same name and ID as this one, and it is marked for the IHU 3.2. In Homebrew,
open **Repositories** and turn off the switch beside `mackattack3k/senstream`.

**Through Homebrew:** open **Repositories**, **Add repository**, and type `emilwojcik93/senstream`. Then tap **Install** on the **Apps** tab.
If you have the original installed, Homebrew does not offer this version as an update. Install it again from this repository.
Updates of this version come only from this repository. Keep the switch beside `mackattack3k/senstream` off.

**From a USB stick:** download the `.vbf` of the newest [release](https://github.com/emilwojcik93/senstream/releases). Copy it into a folder
of a FAT32 stick, for example `apps`. Do not put it into the root of the stick: the software download of the head unit reads `.vbf` files
there. In Homebrew, open **Repositories**, **Install from USB**, and select Senstream.

Then park the car, open Senstream in full screen, type the address of your server and press **Connect**.
Log in with Quick Connect or a password.

**To remove it:** sign out in the settings of Senstream, then in Homebrew press **Apps**, **Manage**, **Remove**. The logs stay in
`\HDD3\homebrew\logs\Senstream`. Files on your USB stick stay. Your Jellyfin server keeps the device in its list until you delete it there.
To go back to the original, remove this version first, because its version number is higher.

**If the screen or the sound hangs:** restart the head unit. Hold the home button below the screen for about 20 seconds, until the screen
starts again.

## What it does

As the original:

- Home rows, libraries, search, film and episode pages, "Mark played", Quick Connect or password login, up to four accounts.
- Play with -10 s, +30 s, a bar, and the next episode. Albums and playlists play on when you leave the app or drive.
- The buttons of the car play, pause and change the song. A film pauses while the reversing camera is on the screen.
- The driver display shows what plays.

In this version also:

- **Picture:** the hardware decoder and video plane of the IHU 3.0. If they are absent, busy or fail, the processor decodes.
- **Sound:** the same loudness for every film, night mode, clearer voices, less hiss, no whistles. A limiter is always on.
- **Sound that comes late** starts at its time. A stream that the server ends early does not count as watched.
- **Subtitles** that the app draws, with size, colour, edge, place and timing.
- **Library:** filters, sort orders, genres, a letter bar, people, favourites, recent searches, skip of intros and credits.
- **Phone:** "Play on" from a Jellyfin app, when "Control from a phone" is on.
- **While you drive:** the picture goes and the sound goes on. It comes back after the car has stood for 10 s.
- **Beside Android Auto+:** the app is silent while its navigation speaks.
- **Around a film:** black, light in its colours, a blurred picture, a colour or the background of the car.
- Eight colour themes, accented letters on the keyboard when you hold a key.

All settings: [docs/settings.md](docs/settings.md).

## Limits

- Most functions are tested only in the emulator. In one car with an IHU 3.0, parked, films played with picture and sound. With an earlier
  build, the reversing camera took the screen and the film came back, and the parking sensors were heard during a film.
- Not proven in a car: a whole long film, a phone call during a film, "Play on" from a phone, the buttons of the car, the driver display,
  cars with other software.
- The video plane lies above the window of the app. Buttons and subtitles stand above or under the picture, never on it.
- With the hardware decoder the server is asked for H.264 Baseline, at most 1280x720 at 30 pictures a second. Without it, at most 736 wide
  and 4 Mbit/s.
- Live TV and books are left out. There is no update check: this version has no update list.
- If the car gives the sound to another app, open another app, then open Senstream again.
  Homebrew and Android Auto+ do not count.
  See [docs/coexistence.md](docs/coexistence.md).

## Safety

A film plays only in a parked car. The setting **Allow video while driving** is off at first and asks once. It is for a passenger only:
a driver who watches is a danger to everybody, and in many countries it is against the law. The person who turns it on is responsible.
The reversing camera always has priority.

## Logs

The app writes a log of each run to its data folder and to `\HDD3\homebrew\logs\Senstream`, which other apps can read. A folder
`Senstream` on a USB stick gets a copy. No server, user, password, token or title is in a log. The first line has the version and the id
of your install: 4 random characters, which the settings show and your Jellyfin server sees in the device name `Senstream car XXXX`.
For a fault, turn on **Settings**, **Developer**, **Detailed log**. Each release has a symbols file with the map of the program.

## Internet and privacy

When you press Connect, the app adds a firewall rule for names and for the port of your server. The rules go when the app ends.
HTTPS on port 443 is known to work from apps in a car. Other ports and plain HTTP are not proven.
Turn "Validate certificate" off only for a server with its own certificate.
The login is in `settings.txt` in the data folder of the app. Other apps on the unit can read it. Log out before you give the car away.

## Build and test

You need Linux or a Mac with Apple silicon, Python 3.12 or later, a C compiler, ffmpeg and OpenSSL 3.

    python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
    .venv/bin/python build.py car
    .venv/bin/python build.py package && .venv/bin/python build.py package --fake-plane
    .venv/bin/python tests/server.py .venv/bin/python tests/run.py
    .venv/bin/python tests/graph30/run.py

`build.py car` writes the `.vbf` to `build/car`. `tests/server.py` downloads a Jellyfin, fills it with made-up films and deletes it
afterwards. `tests/graph30/run.py` needs wine. The emulator runs the real ARM program against a stand-in unit: it cannot show the speed of
the unit or the behaviour of its decoder.

## Credits

- [Senstream](https://github.com/mackattack3k/senstream) by mackattack3k, gltshhh and the other contributors: the app that this version is made from
- [Android Auto+](https://github.com/aaayd/SensusAndroidAutoPlus) and [Homebrew](https://github.com/aaayd/SPAppstore) by aaayd
- [OpenIHU](https://github.com/x119/OpenIHU) by X119 and [sensus-sdk](https://github.com/sls13n/sensus-sdk) by sls13n
- [FFmpeg](https://ffmpeg.org), [BearSSL](https://www.bearssl.org/), [minimp3](https://github.com/lieff/minimp3),
  [stb_image](https://github.com/nothings/stb), the [Inter](https://github.com/rsms/inter) font and [Jellyfin](https://jellyfin.org)

Licences: [THIRD-PARTY.md](THIRD-PARTY.md). Senstream as a whole is under [GPL-3.0](LICENSE).
