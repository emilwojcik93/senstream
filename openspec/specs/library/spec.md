# library Specification

## Purpose

Filters, sort order, letters, home rows, favourites and the skip of intros.

## Requirements

### Requirement: Filter, sort and letters
A library page SHALL offer the filters All, Not played, Played, Favourites and Can be resumed, a choice of genre, and a letter bar. It SHALL sort by name, date added, release date, rating, length or at random.

#### Scenario: Letter
- **WHEN** the person touches K
- **THEN** the grid starts at names with K

**Test:** planned (server test in `tests/jelly_test.py`).

### Requirement: Home row for libraries
The home page SHALL have a row "My Media" with all libraries.

#### Scenario: Open a library
- **WHEN** the person touches a library tile
- **THEN** its grid opens

**Test:** planned.

### Requirement: Favourite, similar, play all
A film page SHALL offer a favourite button and similar items. An album or a playlist page SHALL offer shuffle.

#### Scenario: Favourite
- **WHEN** the person touches the favourite button
- **THEN** the server stores it and the button shows the state

**Test:** planned.

### Requirement: Skip intro and credits
If the server has media segments, the player SHALL show a skip button in an intro or credits.

#### Scenario: No segments
- **WHEN** the server gives an empty list
- **THEN** no button shows

**Test:** planned.

### Requirement: Page that cannot be requested
If the app has too many requests that wait, it SHALL show an error and a retry button on the page that it does not request. It SHALL NOT show the loading mark without end.

#### Scenario: Server does not answer
- **WHEN** sixteen requests wait and the person opens one more page
- **THEN** that page shows an error

**Test:** `tests/jelly_test.py`.
