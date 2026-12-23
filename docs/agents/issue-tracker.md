# Issue tracker

Follow [the factory workflow](../factory.md) for all active work. When a skill asks
an agent to publish an issue, return the title, type, area labels and
`status: waiting-for-triage` to RossumWorks. Only RossumWorks writes to the board
on behalf of agents. Read a ticket with `backlog task view TASK-0042 --json`.
Use [the triage mapping](triage-labels.md) for skill labels.

## Historical Markdown format

The conventions below describe old files in `issues/` and `x86bart/docs/issues/`.
Use them only to interpret existing references. Do not create, claim or update tasks there.

### Conventions

- One file per issue: `issues/<NNNN>-<slug>.md`, four digits, numbered from `0001`. Never a single combined file.
- A spec is an issue file too. Its tickets are separate issue files that name it on a `Spec: NNNN` line.
- The file starts with a `# Title`, then these lines:
  - `Status:` the state in a few words, such as `open`, `claimed`, `implemented`, `resolved`
  - `Created:` the date as `YYYY-MM-DD`
  - `Labels:` the triage label (see `triage-labels.md`)
- Comments and conversation history append to the bottom of the file under a `## Comments` heading.

### Historical wayfinding operations

Used by `/wayfinder`. The **map** is an issue file with one **child** issue file per ticket.

- **Map**: `issues/<NNNN>-<effort>-map.md`, holding the Notes / Decisions-so-far / Fog body.
- **Child ticket**: an issue file with a `Map: NNNN` line and the question in the body. A `Type:` line records the ticket type (`research`/`prototype`/`grilling`/`task`). The `Status:` line records `claimed`/`resolved`.
- **Blocking**: a `Blocked by: NNNN, NNNN` line near the top. A ticket is unblocked when every file it lists is `resolved`.
- **Frontier**: scan `issues/` for children of the map that are open, unblocked, and unclaimed. First by number wins.
- **Claim**: set `Status: claimed` and save before any work.
- **Resolve**: append the answer under an `## Answer` heading, set `Status: resolved`, then append a context pointer (gist + link) to the map's Decisions-so-far.
