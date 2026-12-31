# options Specification

## Purpose

The settings lists, the video quality and the menu of the player.

## Requirements

### Requirement: Lists, not next value
A setting with more than two values SHALL open a list that shows all values and marks the current one.

#### Scenario: Subtitle colour
- **WHEN** the person touches Colour
- **THEN** a list with 10 colours and samples opens

**Test:** planned.

### Requirement: Video quality
The app SHALL offer 0.7, 1.5, 3, 4, 6, 8, 10, 12 and 15 Mbit/s and a typed value of 300 to 20000 kbit/s. Without the hardware decoder it SHALL use at most 4000 kbit/s.

#### Scenario: Typed value out of range
- **WHEN** the person types 100
- **THEN** OK does nothing and the range shows

**Test:** planned.

### Requirement: Menu of the player
During a film the app SHALL offer sound track, subtitle track, video quality, audio quality, sound settings and subtitle look.

#### Scenario: Change of quality
- **WHEN** the person selects another quality
- **THEN** the film continues at the same position with a new stream

**Test:** planned.

### Requirement: What is played
The menu SHALL show the codec of the file and what the server sends to the car.

#### Scenario: H.265 source
- **WHEN** an H.265 film plays
- **THEN** the menu shows the source and "H.264" with "MP3 stereo" for the car

**Test:** planned.
