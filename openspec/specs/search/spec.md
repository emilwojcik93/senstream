# search Specification

## Purpose

Search in the media library, with recent searches and accented letters.

## Requirements

### Requirement: Search while typing
The app SHALL search 600 ms after the last key.

#### Scenario: Pause in typing
- **WHEN** the person types two letters and waits 600 ms
- **THEN** results show without a button

**Test:** planned.

### Requirement: Recent searches, playlists and people
The empty search page SHALL show recent searches. Results SHALL include playlists and people.

#### Scenario: Playlist
- **WHEN** the word is in the name of a playlist
- **THEN** the playlist is in the results

**Test:** planned.

### Requirement: Accented letters
The keyboard SHALL offer the accented letters.

#### Scenario: Type a title with accented letters
- **WHEN** the person types a title with accented letters
- **THEN** the field shows them

**Test:** planned.
