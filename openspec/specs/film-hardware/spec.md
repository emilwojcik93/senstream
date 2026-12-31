# film-hardware Specification

## Purpose

Decoding of films with the hardware of the unit, the fall back to the processor, and the safety checks.

## Requirements

### Requirement: Hardware decoder with a setting
Where the unit has the filters, the app SHALL decode films with them, and the setting "Hardware decoder" (default on) SHALL turn this off.

#### Scenario: Setting off
- **WHEN** the setting is off and a film starts
- **THEN** the processor decodes and the video plane is not opened

**Test:** stories `hw`, `hw_plain`, `hw_off`; real filters: test in the car.

### Requirement: Fall back to the processor
If the filters are absent, do not connect, fail or are in use by the car, the app SHALL continue the film on the processor from the next whole picture.

#### Scenario: Failure in a film
- **WHEN** the filters fail in the middle of a film
- **THEN** the film continues with sound and picture, and the log gives the reason

**Test:** stories `hw_refuses`, `hw_fails`, `hw_taken`.

#### Scenario: The car has the decoder
- **WHEN** the filters are refused because a program of the car has the decoder
- **THEN** the app asks the server again for a stream in the limits of the processor, tells the person, and tries the decoder again at the next film

**Test:** story `hw_busy` (needs a server).

### Requirement: Stream that the renderer can show
With the hardware decoder, the app SHALL ask the server for H.264 baseline. Without it, the app SHALL ask for a width of 736 or less and 4 Mbit/s or less.

#### Scenario: High quality without the decoder
- **WHEN** 15 Mbit/s is selected and the hardware decoder is off
- **THEN** the request has at most 4000 kbit/s and a width of 736

**Test:** planned (request string); stories `hw_server`, `own_server` need a server.

### Requirement: Order and time of pictures
The app SHALL show each picture when its sound is due, also when the pictures do not come in the order of display, and after pause and seek.

#### Scenario: B-pictures
- **WHEN** a clip with B-pictures plays
- **THEN** the pictures come out in order, near their time

**Test:** stories `hw_bframes`, `hw_holds`, `hw`, `hw_size`; test in the car.

### Requirement: Screen taken by the car
The app SHALL remove the picture when the camera or the parking sensors take the screen, and SHALL show it again with the next whole picture.

#### Scenario: Reverse gear
- **WHEN** the car shows the reversing camera during a film
- **THEN** the filters are held until the display comes back, then the film comes back

**Test:** story `hw_camera`; test in the car.

### Requirement: Small view
In the small view the app SHALL show the picture and play the sound. A setting SHALL turn the picture off there (default on).

#### Scenario: Setting off
- **WHEN** the setting is off and the app is in the small view during a film
- **THEN** the sound continues and the app says that the picture is in full screen

**Test:** stories `hw_small`, `hw_small_off`; not yet in the car.

### Requirement: Size of the picture
While the controls over a film are not there, the app SHALL show the picture as large as fits in the whole part of the place that the app may use. While they are there, the picture SHALL keep clear of them. A shown track of subtitles SHALL keep a strip for them. A change of size SHALL NOT start a new stream. If the size does not change, the picture SHALL NOT move when the controls come or go.

#### Scenario: 2.39:1 in the small view
- **WHEN** the controls go, in the small view
- **THEN** the picture takes the full width, and it becomes smaller again when a tap brings the controls

**Test:** stories `hw_room`, `hw_room_wide`, `hw_room_full`, `hw_room_subs`; test in the car: how long the picture is away at each change.

### Requirement: Parked only
The app SHALL remove the picture while the car moves, unless the setting that allows video while driving is on.

#### Scenario: The car moves
- **WHEN** the car moves during a film
- **THEN** the picture goes and the sound continues

**Test:** story `hw_drives`; test in the car.

#### Scenario: Short stop
- **WHEN** the picture of a film is gone because the car moves, and the car stands for less than 10 s
- **THEN** the picture stays away, and the sound and the stream do not start again. The picture comes back after 10 s without movement

**Test:** story `hw_stops`; test in the car.

### Requirement: No repeated crash in the decoder
The app SHALL put a mark on the disk while it opens the filters. After a restart in that step it SHALL NOT use the decoder before the person presses play again.

#### Scenario: Restart while the filters open
- **WHEN** the app starts and finds the mark
- **THEN** it leaves the decoder alone until a new press on play

**Test:** planned.

### Requirement: Memory of pictures
When the processor decodes films with larger pictures than before, the app SHALL keep only the newest and the previous set of picture buffers. If one buffer of a new set has no memory, the app SHALL release the whole new set.

#### Scenario: Films that grow
- **WHEN** three films play, each larger than the one before
- **THEN** the buffers of the first film are released

**Test:** story `own_sizes`.
