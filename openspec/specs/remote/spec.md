# remote Specification

## Purpose

The car as a playback target of other Jellyfin clients, and text from the phone.

## Requirements

### Requirement: The car as a target
While the setting "Control from a phone" (default off) is on and a person is signed in, the app SHALL keep a WebSocket to the server and announce that it can be controlled.

#### Scenario: Phone
- **WHEN** the person opens "Play on" in a Jellyfin app on the phone
- **THEN** the car is in the list

**Test:** planned with a test server; firewall: test in the car.

### Requirement: Commands
The app SHALL obey play, pause, stop, seek, next, previous and track selection from the server. Parked-only rules SHALL apply to them.

#### Scenario: Play while the car moves
- **WHEN** the phone starts a film while the car moves
- **THEN** no picture shows

**Test:** planned.

### Requirement: Text from the phone
The app SHALL put text from `SendString` into the open text field. This is the way to voice search, because the car microphone is not proven on this unit.

#### Scenario: Voice typing
- **WHEN** the person speaks into the phone keyboard and sends the text
- **THEN** the search field of the car gets the text and searches

**Test:** planned; test in the car.
