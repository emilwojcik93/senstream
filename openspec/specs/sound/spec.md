# sound Specification

## Purpose

Decoding and processing of the sound of a film, from the limiter to the buffer.

## Requirements

### Requirement: Floating-point decoding
The app SHALL decode MP3 to floating point and keep samples above full scale until the limiter.

#### Scenario: Loud scene
- **WHEN** the decoded sound goes above full scale
- **THEN** the output is not cut at 16 bits before the limiter

**Test:** `tests/tone_test.py`, story `loud`.

### Requirement: Limiter always on
The app SHALL limit all output to -1 dB. No setting SHALL turn the limiter off.

#### Scenario: All options off
- **WHEN** a sound has peaks above full scale
- **THEN** no output sample is larger than 0.892 of full scale

**Test:** `tests/tone_test.py`, story `loud`.

### Requirement: Same loudness
With the setting on, the app SHALL bring films to a target of -19 with a tolerance of 3.5 dB, and SHALL use `NormalizationGain` of the server for songs.

#### Scenario: Quiet and loud films
- **WHEN** the same material comes in at different levels
- **THEN** the output is within 3.5 dB of -19

**Test:** `tests/tone_test.py`, story `level`; song gain: planned.

### Requirement: Night mode
Night mode SHALL make loud scenes quieter, quiet scenes louder, and lower the bass.

#### Scenario: Loud then quiet
- **WHEN** a loud scene follows a quiet one
- **THEN** the difference between them is at least 8 dB smaller

**Test:** `tests/tone_test.py`, story `night`.

### Requirement: Voices
The app SHALL offer three levels for voices (0, 1, 2).

#### Scenario: Level 2
- **WHEN** level 2 is selected
- **THEN** voices are further in front of the rest than at level 1

**Test:** `tests/tone_test.py`, story `speech`.

### Requirement: Less hiss and no whistles
Two settings (default off) SHALL lower hiss when nothing else sounds in that range, and SHALL remove steady whistle tones without a change to voice or melody.

#### Scenario: Whistle
- **WHEN** a steady narrow tone lasts some seconds
- **THEN** it is much quieter and the voice stays

**Test:** `tests/tone_test.py`, stories `hiss`, `whistle`; by ear: test in the car.

### Requirement: Buffer
The app SHALL read up to 14 MB of the stream ahead.

#### Scenario: Short loss of network
- **WHEN** the network stops for a time that the buffer covers
- **THEN** the sound continues without a gap

**Test:** planned; test in the car.

### Requirement: No hard cut
The app SHALL fade the sound at start, pause, seek, stop and track change.

#### Scenario: Pause
- **WHEN** the person pauses
- **THEN** the output goes to zero with a ramp, not in one step

**Test:** start and setting changes: `tests/tone_test.py`, story `change`; pause, seek, stop: planned.

### Requirement: Sound that comes late
The sound of a film SHALL be heard at its time, also when it begins after the picture, has a gap, or ends before the picture. The app SHALL fill the time without sound with silence.

#### Scenario: Sound begins after the picture
- **WHEN** the stream names a sound track, and its first sound is 3 seconds after the first picture
- **THEN** the film starts with silence, and the sound joins at its time

#### Scenario: No sound track
- **WHEN** the stream names no sound track
- **THEN** the film plays by the clock of the unit and does not ask the car for the sound

**Test:** stories `late`, `hw_late`, `silent`.

### Requirement: Silence while the navigation speaks
The app SHALL have the setting "Navigation prompts" with "Mute this app" (default) and "No change". With "Mute this app", the app SHALL give only zeros to the unit while the log of Android Auto+ tells that a direction is spoken, with a ramp of about 100 ms down and up. The film or the song SHALL continue. The app SHALL read that log every 250 ms, only while its sound plays, and not in the thread that feeds the sound.

#### Scenario: A direction
- **WHEN** Android Auto+ writes "[sound] directions starts" while a film plays
- **THEN** the sound goes down to zero, the pictures continue, and the log tells it

#### Scenario: The end
- **WHEN** Android Auto+ writes "[sound] directions stops"
- **THEN** the sound comes back at the position of the film, and the log tells it

#### Scenario: Setting off
- **WHEN** the setting is "No change"
- **THEN** the sound does not change and the app does not read the file

**Test:** stories `hush`, `hush_off`; `tests/directions_test.py`.

### Requirement: A hidden app stays
The app SHALL NOT end itself while its window is hidden, also when the car refuses Android Auto+ the sound. Only the person or the unit ends it.

Reason: in a car the display stood still, black, for 30 s to 60 s, four times of four, when a hidden app had ended itself and Android Auto+ then went from the full screen to the window. Android Auto+ did not get the sound by it.

#### Scenario: Music in Android Auto+ after a film
- **WHEN** the window is hidden and Android Auto+ is refused the sound for its music
- **THEN** the app runs on, and a film that plays keeps its sound

**Test:** story `stays`.
