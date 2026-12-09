# Issue tracker: Local Markdown

Issues and specs for this repo live as markdown files in `issues/`.

## Conventions

- One file per issue: `issues/<NNNN>-<slug>.md`, four digits, numbered from `0001`. Never a single combined file.
- A spec is an issue file too. Its tickets are separate issue files that name it on a `Spec: NNNN` line.
- The file starts with a `# Title`, then these lines:
  - `Status:` the state in a few words, such as `open`, `claimed`, `implemented`, `resolved`
  - `Created:` the date as `YYYY-MM-DD`
  - `Labels:` the triage label (see `triage-labels.md`)
- Comments and conversation history append to the bottom of the file under a `## Comments` heading.

## When a skill says "publish to the issue tracker"

Create a new file in `issues/` with the next free number, creating the directory if needed.

## When a skill says "fetch the relevant ticket"

Read the file at the referenced path. The user will normally pass the path or the issue number directly.

## Wayfinding operations

Used by `/wayfinder`. The **map** is an issue file with one **child** issue file per ticket.

- **Map**: `issues/<NNNN>-<effort>-map.md`, holding the Notes / Decisions-so-far / Fog body.
- **Child ticket**: an issue file with a `Map: NNNN` line and the question in the body. A `Type:` line records the ticket type (`research`/`prototype`/`grilling`/`task`). The `Status:` line records `claimed`/`resolved`.
- **Blocking**: a `Blocked by: NNNN, NNNN` line near the top. A ticket is unblocked when every file it lists is `resolved`.
- **Frontier**: scan `issues/` for children of the map that are open, unblocked, and unclaimed. First by number wins.
- **Claim**: set `Status: claimed` and save before any work.
- **Resolve**: append the answer under an `## Answer` heading, set `Status: resolved`, then append a context pointer (gist + link) to the map's Decisions-so-far.
