# subtitles Specification

## Purpose

Subtitles that the app draws, their look, and formats that are part of the picture.

## Requirements

### Requirement: Text drawn by the app
The app SHALL fetch a text track and draw it, and SHALL NOT ask the server to draw it unless the person selected that.

#### Scenario: SRT track
- **WHEN** a film plays with a text track
- **THEN** the stream request has no `subtitleStreamIndex` and the text shows at its time

**Test:** `tests/subs_test.py` (timing); request: planned; over the video plane: test in the car.

### Requirement: Look
The app SHALL offer size (4), colour (10), edge (none, outline, shadow), background (3), position (on the picture, under it, top) and timing (±10 s, step 0.25 s), and SHALL keep them.

#### Scenario: Change during a film
- **WHEN** the person changes the size during a film
- **THEN** the next frame uses it without a new stream

**Test:** `tests/subs_test.py`; menu: planned.

### Requirement: Picture formats in the picture
For a track without text, or when "Let the server draw them" is on, the app SHALL ask the server to draw it into the picture.

#### Scenario: PGS track
- **WHEN** the person selects a PGS track
- **THEN** the request has `subtitleMethod=Encode`

**Test:** planned.

### Requirement: Track without success
If the app cannot get or show a subtitle track, it SHALL play the film without it and say so.

#### Scenario: Server cannot give the text
- **WHEN** the request for the text fails four times
- **THEN** the film plays and a message shows for a short time

**Test:** planned.
