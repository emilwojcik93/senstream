# logs Specification

## Purpose

The log of each run, the detailed log, and the id of an install.

## Requirements

### Requirement: Id of an install
At its first start the app SHALL make a random id of 4 characters (0-9, A-F) and keep it. The id SHALL NOT come from a number of the unit. The settings SHALL show it.

#### Scenario: Second start
- **WHEN** the app starts again
- **THEN** it uses the same id

**Test:** story `logs`.

### Requirement: Name at the server
The app SHALL tell a Jellyfin server `Client="Senstream"`, `Device="Senstream car XXXX"` with the id, and its version. The DeviceId of a new sign-in SHALL contain the id. A login that exists SHALL keep its DeviceId.

#### Scenario: Update of an app with a login
- **WHEN** a person who is signed in installs this version
- **THEN** the person stays signed in

**Test:** story `dry`.

### Requirement: First line of a run
The first line of each log SHALL give the app, the version, the short commit of the build, the run number and the id.

#### Scenario: Start
- **WHEN** the app starts
- **THEN** its own log and the shared log have this line

**Test:** story `logs`.

### Requirement: Log files
The app SHALL write its log in its data folder and in `\HDD3\homebrew\logs\Senstream\view.log`. A line SHALL be on the disk within a second. In each of the two folders the app SHALL keep this run and the runs before it: 12 in the data folder, 9 in the shared folder. A shared file SHALL go on in a new file at 512 kB.

#### Scenario: Old runs
- **WHEN** the fourteenth run starts
- **THEN** the log of the first run is removed

**Test:** story `logs`.

### Requirement: Nothing private
No line of a log SHALL have a token, an address, an account, the title of a film or typed text.

#### Scenario: Sign-in and play
- **WHEN** a person signs in and plays a film
- **THEN** the log has none of these

**Test:** story `server`.

### Requirement: Detailed log
Settings > Developer SHALL have the switch "Detailed log", off at first. When it is on, the app SHALL write one line each second during play: pictures that came, were decoded, drawn and left out, the queue, the sound buffer, the data ahead and the longest silence of the link.

#### Scenario: Switch off
- **WHEN** the switch is off
- **THEN** the log has no such line

**Test:** story `detail`.

### Requirement: Symbols with each release
Each release SHALL have `Senstream-<version>-symbols.zip` with the map file of the program.

#### Scenario: Address of a crash
- **WHEN** a log shows a crash address
- **THEN** the map file of that version gives the function

**Test:** `build.py car` writes the file.
