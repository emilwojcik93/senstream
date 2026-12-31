# player Specification

## Purpose

The film page: touch, background, buttons of the car, and closing the app.

## Requirements

### Requirement: Background of the film
The app SHALL offer six backgrounds: black, ambient light, blurred film, blurred poster, theme colour and the background of the car. Black SHALL be the default.
A setting SHALL change the brightness of the light, the blurred film, the blurred poster and the theme colour, from 0 % to 100 % in steps of 10. The default SHALL be 60 %.
A second decoding for the light SHALL use at most 15 % of one processor core on average, on the thread with the lowest priority.

#### Scenario: Ambient light
- **WHEN** a film plays with ambient light
- **THEN** the area near the film shows the colours of the film edge, and the area far from the film is almost black

#### Scenario: Colours on the video plane
- **WHEN** the app cannot read the pictures of the hardware decoder
- **THEN** the app decodes the key pictures again before they are shown, and the light has their colours within 0.5 s of them

#### Scenario: Pause, seek, new stream
- **WHEN** the film pauses, or the stream starts again
- **THEN** the app drops the colours that it has ready

#### Scenario: Slow unit
- **WHEN** a key picture takes t ms to decode
- **THEN** the app decodes no other for 6 t ms

#### Scenario: Brightness 0 %
- **WHEN** the person sets the brightness to 0 %
- **THEN** the area around the film is black, and the app decodes nothing a second time

#### Scenario: Black bars in the film
- **WHEN** the processor decodes without the video plane, the film has black bars for more than 3 seconds and the background is not black and not the background of the car
- **THEN** the background covers the bars, and it uncovers them immediately when a picture fills them

#### Scenario: Black bars with the hardware decoder
- **WHEN** the video plane shows the film
- **THEN** the bars that are part of the film stay, because nothing can be drawn over the plane

**Test:** `tests/glow_test.py`, stories `glow`, `hw_glow`, `hw_glow_light`, `hw_glow_follow`, `hw_glow_keys`, `hw_glow_lag`, `hw_glow_cuts`, `hw_glow_bright`, `hw_glow_fails`. In the car: whether the key pictures are decoded in time (`[look]` in the log).

### Requirement: Touch on the film
A tap on an empty area SHALL show the controls, and the next tap SHALL hide them. Two taps near an edge SHALL move the film 10 seconds, and each more tap 10 seconds more. A finger that stays near an edge SHALL wind the film.

#### Scenario: Three taps on the left
- **WHEN** the person taps three times near the left edge
- **THEN** the film goes back 20 seconds, with one request to the server, and the controls stay hidden

#### Scenario: The unit takes the finger away
- **WHEN** the unit cancels the touch while the film winds
- **THEN** the film stays where it was

**Test:** `tests/ui_test.c`, `on_the_film`.

### Requirement: Film in the background
When the app leaves the screen, the sound of a film SHALL continue and the app SHALL release the decoder. When the app is back, the picture SHALL be back. A setting SHALL turn this off.

#### Scenario: The car drives
- **WHEN** "Allow video while driving (dangerous)" is off and the car starts to drive during a film
- **THEN** the picture goes, the sound continues, and the screen tells why

#### Scenario: The car stops
- **WHEN** the picture is gone because the car moves, and the car then stands for 10 s without a break
- **THEN** the picture comes back. After a shorter stop it stays away

#### Scenario: New film
- **WHEN** "Allow video while driving (dangerous)" is off, the car drives and the person starts a film
- **THEN** the film does not start

**Test:** stories `behind`, `taken`, `hw_drives`, `hw_small`, `leave`.

### Requirement: Use while driving
The app SHALL have the switch "Allow video while driving (dangerous)", off at first, and SHALL keep it with the other settings. Only the written value 1 SHALL mean on. A missing, damaged or unknown value SHALL mean off. Before it turns on, the app SHALL ask once with "Turn on" and "Cancel". When a film starts while the car drives, the log SHALL tell it.

#### Scenario: Allowed
- **WHEN** the value is allowed and the car drives
- **THEN** a film starts and plays, and the app asks and warns nothing

#### Scenario: Damaged value
- **WHEN** the file holds `while_driving=11` and the car drives
- **THEN** no film starts

#### Scenario: Cancel
- **WHEN** the person turns the switch on and then selects "Cancel"
- **THEN** the switch stays off

#### Scenario: Camera
- **WHEN** the value is allowed and the reversing camera comes
- **THEN** the picture leaves the screen as with the setting off

**Test:** stories `driving`, `damaged`, `hw_allowed`, `taken`, `hw_drives`; `tests/ui_test.c`.

### Requirement: Buttons of the car
The app SHALL use play, next and previous of the car. Next SHALL play the next item. Previous SHALL go back to the beginning, or to the item before within five seconds. In a film, next or previous held down SHALL wind the film.

#### Scenario: Short press on next
- **WHEN** the person presses next and lets go within half a second
- **THEN** the next item plays

#### Scenario: Held button
- **WHEN** the person holds next, previous, -10 s or +30 s during a film and then lets go
- **THEN** the film winds while it is held and goes on where it is let go

**Test:** stories `film`, `server` of `tests/emulate.py`, `tests/ui_test.c`. In the car: play/pause and next reach a media app; the hold is not tried.

### Requirement: Nothing over the picture
With the video plane, the app SHALL put buttons, subtitles and messages beside the picture.

#### Scenario: Controls during a film
- **WHEN** the controls show during a film
- **THEN** they are under the picture and the person sees all of them

**Test:** emulator stories `hw`, `hw_size`; not yet in the car.

### Requirement: Pause for the reversing camera
A film SHALL pause while the reversing camera is on the screen, and SHALL continue after it. A setting SHALL offer nothing, films, and films and music. Films SHALL be the default.

#### Scenario: Camera on a unit with a video plane
- **WHEN** the display goes to the mode of the camera
- **THEN** the film pauses, and it continues half a second after the display left this mode

#### Scenario: Other pictures on the display
- **WHEN** a film is on the video plane, or Android Auto+ shows its picture
- **THEN** the film does not pause, although the mode of the display is different

#### Scenario: Paused by the person
- **WHEN** the person paused the film before the camera or during it
- **THEN** the film stays paused

**Test:** stories `backing`, `covered`, `hw_backing`. In the car: not tried on an IHU 3.0.

### Requirement: Close the app
The settings SHALL have the button "Close Senstream", which ends the app, so that a new start gets the sound.

#### Scenario: No sound
- **WHEN** the person presses "Close Senstream" and opens the app again
- **THEN** the app starts again as the app that was started last

**Test:** planned; not yet in the car.

### Requirement: Work beside Android Auto+
There SHALL be one package, of Category 3, so that the unit does not close Android Auto+ for it. It SHALL keep the package ID `0x000000E8`, so that an update keeps the login.

#### Scenario: The unit refuses the sound
- **WHEN** the unit refuses the sound
- **THEN** the app asks again in other ways and writes each way to the log

**Test:** story `refused`. In the car: Android Auto+ stays, and the sound comes back after another source.

### Requirement: Stream that ends early
If a film or a song stream closes before its length, with a margin of a tenth and at most 90 seconds, the app SHALL treat it as broken off. It SHALL NOT report the item as watched to the end.

#### Scenario: The transcoder of the server stops
- **WHEN** the server closes the stream cleanly after 15 seconds of 150 seconds
- **THEN** the app requests it again from that position, at most six times, then says that the server ended it early

**Test:** story `server_short`.
