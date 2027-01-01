# Changelog

## 0.4.0-ihu30.2

- The button "Close Senstream" is gone from the settings. In a car the display stopped after it. Only the car closes the app now.
- When another app has the sound, the player says how to get it back: open another app, then open Senstream again. Homebrew and Android Auto+ do not count.
- Not tried in a car.

## 0.4.0-ihu30.1

First release of this modified version of [Senstream](https://github.com/mackattack3k/senstream) 0.4.0, for the IHU 3.0.

- Films on the video plane with the hardware decoder of the IHU 3.0, and the processor if that fails.
- Sound: same loudness, night mode, clearer voices, less hiss, no whistles, late sound at its time.
- Subtitles that the app draws, and settings for them.
- Library filters, sort orders, letter bar, people, recent searches, skip of intros.
- "Play on" from a phone.
- While the car moves the sound goes on. The picture comes back after 10 s of standing.
- Silent while the navigation of Android Auto+ speaks.
- Light in the colours of the film beside it, and other backgrounds.
- Eight colour themes.
- Logs: a first line for each run, a "Detailed log" switch in Settings, Developer, and a symbols file with the release.
- A random id of 4 characters for each install. The Jellyfin server shows the app as "Senstream car XXXX".
