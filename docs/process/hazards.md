<!-- Generated from hazards.toml. Do not edit: change that file, then run
     python tools/requirements.py (make genreq). -->

# ki hazards

Failures this library can cause, and what controls them. A library does not know how it will be used, so it records no
harm, severity or probability: each product that uses it judges those in its own risk register.

| ID | Hazard | Cause | Controls |
|----|--------|-------|----------|
| HAZ-KISERVE-001 | Incomplete data taken for complete | A handler fails, a file changes or cannot be read, or the connection is lost while a response is sent | REQ-KISERVE-004, REQ-KISERVE-006, REQ-KISERVE-028, REQ-KISERVE-032. Labeling: a client must check that a response ended as its length or chunks say, and the application that the data is whole, by reading it or with a checksum |
| HAZ-KISERVE-002 | An operation is left half done | A handler is cancelled because its client left or stalled, its time ran out or the server is stopping | REQ-KISERVE-016, REQ-KISERVE-019, REQ-KISERVE-020, REQ-KISERVE-021, REQ-KISERVE-022, REQ-KISERVE-023. Labeling: a handler must leave its data consistent when what it awaits is cancelled |
| HAZ-KISERVE-003 | Data exposure through a served folder | A file not meant to be published is in the folder, or a request names or links to a file outside it | REQ-KISERVE-025, REQ-KISERVE-038. Labeling: every file whose name does not start with a dot is sent, so secrets must be kept elsewhere; a folder in which someone not trusted can create links must not be served |

- Hazards are found in hazard reviews. Each is controlled by requirements, existing or new, or by labeling.
- Only this table links a hazard to its controls; a requirement does not name the hazard.
- These cover serving. The hazards of the router, HTTP types and logging are still to be reviewed.
