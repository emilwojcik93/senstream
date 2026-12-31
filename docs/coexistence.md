# Senstream beside Android Auto+

These facts were measured in one car with an IHU 3.0, from logs and tests.

| Fact | State |
|---|---|
| The unit closes a media app (`Category = 1`) when a second media app starts. The new app does not cause this with its code. | seen in logs |
| Android Auto+ is a media app. An earlier version of this app of Category 1 and Android Auto+ ended each other. | seen in logs |
| The app that was started last gets the sound. | seen |
| Android Auto+ stays alive beside a Category 3 app and keeps its map. | seen in logs |
| The app that was opened last gets the sound. While it runs, also hidden and paused, Android Auto+ is refused the sound. | seen in logs, 55 times of 60 |
| While no other app runs, Android Auto+ gets the sound. | seen in logs, 19 times of 21 |
| An Android Auto+ that runs already gets the sound after the other app has ended. | no: it was refused after that too, seen in logs |
| A hidden app ends itself, and Android Auto+ then goes from the full screen to the window: the display stands still for 30 s to 60 s. | seen in logs, 4 times of 4; without such an end not once in about 40 runs |
| A Category 3 app was refused the sound after another media app had it. More requests did not help. | reported |
| A Category 3 app gets the sound if you open it after you pause the music of the phone. | not tried |
| The voice of Android Auto+ is audible while a Category 3 app has the sound. | not known |

Senstream is of Category 3, so that Android Auto+ can stay.
If the unit refuses the sound, it asks in three other ways. The log names each one (`[sound] way 1` to `3`).

To test the sound, do these steps with the car parked:

1. Restart the unit.
2. Start Android Auto+ with the map.
3. Pause the music of the phone.
4. Open "Senstream" for the first time.

## Music after a film

The app that was opened last gets the sound and keeps it while it runs, also when it is hidden. For music in Android Auto+ after a film, close Android Auto+ and open it again.
A hidden Senstream does not end itself, because the display of the unit can stand still after that.

## Navigation prompts

Android Auto+ writes `[sound] directions starts` and `[sound] directions stops` to `\HDD3\homebrew\logs\AAProdigy\view.log`.
`src/hush.c` reads the new lines and `src/sound.c` puts the volume of this app to zero between them.
A start without a stop counts for 20 seconds at most.
