# Settings

The app keeps the settings in `settings.txt` in its data folder, one `name=value` a line. The login (address, token, user, name, device) is there too.
Bold marks the default.

| Name | Values |
|---|---|
| `check_certificate` | 0, **1** |
| `quality` | 0 to 9: 0.7, 1.5, 3, 4, 6, 8, 10, 12, 15 Mbit/s, 9 is the typed value. Without the hardware decoder at most 4 Mbit/s. **10** is automatic: 1.5 Mbit/s, and 0.7 for a film that ran dry twice in three minutes |
| `rate` | 300 to 20000 kbit/s, **8000**: the typed value |
| `sound_rate` | 0 to 3: 128, 192, **256** (2), 320 kbit/s |
| `sound_language`, `subtitles` | 0 to 23, place in the list of languages, **0** is no preference |
| `autoplay` | 0, **1** |
| `sound_delay` | -300 to 500 ms, **0** ("Video delay") |
| `hardware_decoder` | 0, **1** |
| `same_loudness`, `night`, `less_hiss`, `less_whistle` | **0**, 1 |
| `voices` | **0** as recorded, 1 clearer, 2 much clearer |
| `subtitle_size` | 0 small, **1** normal, 2 large, 3 very large |
| `subtitle_colour` | **0** to 9 |
| `subtitle_edge` | 0 none, **1** outline, 2 shadow |
| `subtitle_back` | **0** none, 1 see-through box, 2 dark box |
| `subtitle_place` | **0** on the picture, 1 under it, 2 at the top. With the video plane never on the picture |
| `subtitle_delay` | -10000 to 10000 ms, **0** |
| `subtitle_burn` | **0**, 1: the server draws the subtitles |
| `theme` | **0** to 7 |
| `library_sort` | **0** name, 1 added, 2 released, 3 rating, 4 length, 5 random |
| `library_order` | **0**, 1 reversed |
| `remote` | **0**, 1: control from a phone |
| `small_picture` | 0, **1**: picture in the small view |
| `film_background` | **0** black, 1 ambient light, 2 blurred film, 3 blurred poster, 4 theme colour, 5 background of the car |
| `film_background_light` | 0 to 100, **60**: how bright the light, the blurred film, the poster or the colour is |
| `play_in_background` | 0, **1** |
| `while_driving` | **0** blocked, 1 allowed (for a passenger). Only the exact value `1` allows. All other values block |
| `navigation_prompts` | 0 no change, **1** mute this app |
| `pause_when_backing` | what waits while the reversing camera is up: 0 nothing, **1** films, 2 films and music |
| `display` | 0, **1**: what plays is told to the driver display |
| `detailed_log` | **0**, 1: a line about the playing each second (Settings, Developer) |
| `update_check` | 0, **1**: ask at start whether a newer version is out. No effect in this version: it has no update list |
| `skip_update` | the version that "Skip this version" was pressed for |
