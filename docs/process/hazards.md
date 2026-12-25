# ki hazards

Failures this library can cause, and what controls them. A library does not know how it will be used, so it records no
harm, severity or probability: each product that uses it judges those in its own risk register.

| ID | Hazard | Cause | Controls |
|----|--------|-------|----------|
| HAZ-KISERVE-001 | A response is matched to the wrong request; behind a proxy that shares connections among users, that can be another user's data | With persistent connections: requests of one connection answered out of order or at once; leftover bytes of one request read as the next; ki and a proxy disagreeing on where a request ends | REQ-KISERVE-002, REQ-KISERVE-007, REQ-KISERVE-008, REQ-KISERVE-009, REQ-KISERVE-030. Labeling: turning on persistent connections brings this hazard back to the other controls alone |
| HAZ-KISERVE-002 | Incomplete data taken for complete | A handler fails, a file changes or cannot be read, or the connection is lost while a response is sent | REQ-KISERVE-004, REQ-KISERVE-006, REQ-KISERVE-028. Labeling: a client must check that a response ended as its length or chunks say |
| HAZ-KISERVE-003 | Files sent that were not meant to be | A request names a file outside the served folder | REQ-KISERVE-025. Labeling: every file in a served folder is sent, hidden ones included, and the folder must not be one that untrusted users can change |
| HAZ-KISERVE-004 | The server stops or stops answering | Input that crashes it; clients that send too much, stall, or leave; a handler that throws; blocking work on the server's threads | REQ-KISERVE-006, REQ-KISERVE-010 to REQ-KISERVE-018, REQ-KISERVE-021, REQ-KISERVE-029. Labeling: limits on how many connections or requests a client may make belong to the proxy or the application |
| HAZ-KISERVE-005 | An operation is left half done | A handler is cancelled because its client left or stalled, its time ran out or the server is stopping | REQ-KISERVE-016, REQ-KISERVE-019 to REQ-KISERVE-023. Labeling: a handler must leave its data consistent when what it awaits is cancelled |
| HAZ-KISERVE-006 | Data is read or changed in transit | ki serves plain HTTP | Labeling: serve only on one machine, or behind a proxy that terminates TLS (ADR 0003) |

- Hazards are found in hazard reviews. Each is controlled by requirements, existing or new, or by labeling.
- Only this table links a hazard to its controls; a requirement does not name the hazard.
- These cover serving. The hazards of the router, HTTP types and logging are still to be reviewed.
