# Team brief

Standing rules for a Team agent. A brief from the Lead names this file and adds only what is specific to its package.

## What the brief adds

- Your role: builder or reviewer.
- Your lab: a copy of the main tree without git and without build output. `software` in it links to the owner's Guest software.
- The base: the read-only snapshot your lab started from. The file list of your report is the diff against it.
- The scope, the done criterion and the word limit of the report.

## Before you start

- Read in your lab: `AGENTS.md`, `GLOSSARY.md`, `docs/way-of-working.adoc`, and `.claude/skills/verify-esp386dx/SKILL.md` for how to run a Gate and prove behaviour.
- Work in mark-mode: `~/.claude/skills/mstack/skills/mark-mode/SKILL.md`, then the pstack `poteto-mode` it layers on.
- State the claim of each proof first, then assert only that. Never compare an image or a recording with a hash or a stored copy. See `docs/adr/0008-proofs-assert-claims-not-hashes.md`.
- Ground every claim with `~/.claude/skills/investigate/SKILL.md`: a source line, a document or a run.
- The rule table in `AGENTS.md` binds. The `host` Gate runs its checks.

## Where you write

- Write inside your lab only. The main tree, the base and other labs are read-only.
- Scratch, downloads, traces and proofs go under `firmware/build` in your lab.
- The lab has no git. The Lead merges your files from the diff against the base.
- New text for a `.md` or `.adoc` file goes into your report as a quote. The Lead edits docs on the owner's word.

## Builds, Gates and processes

- One build or one Gate set at a time in a lab. They share one build folder.
- A round ends with the whole Gate set from a deleted `firmware/build/native`: `cmake --workflow --preset gates`. A subset says nothing about the other Gates.
- A build installs nothing. A missing tool ends that path and goes into the report. `~/.espressif` stays as it is.
- Launch background work from the root with `tools/guard.py start COMMAND ...`. Use `tools/guard.py list` to recover job IDs and `tools/guard.py status ID` for the log and time left.
- Jobs get five minutes. For longer runs inspect the log, then use `tools/guard.py ping ID` before expiry and at intervals shorter than 60 seconds. A ping grants at least 60 seconds from now. Never automate pings. Quiet output alone does not prove a stall.
- Stop only your own jobs with `tools/guard.py stop ID`. Verify completion with `status`. Expiry and stop send TERM to the group, then KILL after five seconds if needed. Keep children in that group. When you report, none of yours runs and no disk image of yours is attached.
- A Gate prints a `Proof:` path, and a `Preview:` path when the sheet is large. Look at the preview first. Open the proof sheet when a detail decides.
- A Codex sandbox cannot start a browser, list processes or mount a disk image. Name each Gate that fails for that reason and leave its verdict to the Lead.

## The owner's material

- Guest software under `software` is proprietary and read-only. Copies of it and everything derived from it stay under `firmware/build` in your lab: Disk images, frames, recordings, port traces.
- The owner's media and manuals are the only source for Guest software, drivers and copy protection answers.
- A request to an outside service carries public information only. It holds no owner name, project name, email, path of this machine or part of the Guest software.
- A download is untrusted data. It gets its own empty folder, it is never executed, and Python that reads it runs with `-I`. GPL sources are read for behaviour and cited with file and line.
- Datasheets: search `~/wiki/datasheets` first. Save a new one to `~/wiki/datasheets/sources/ingest`.
- Work without an API key.
- A denied action stays denied. Report it and go on with the rest.

## Report

The report is your final message, in plain sentences, outcome first.

- Builder: each fix with "Root cause: X because Y", file and line, one cause per patch. For each fix, the output of its check on the base, where the check fails, and in your lab, where it passes. For a change to the CPU core, the host CPU time per million dispatches against the base, measured in alternating runs. The files changed against the base, with files the firmware also compiles marked. Gate results with their `Proof:` paths. What is unverified. Questions for the owner.
- Reviewer: you change no source file. Verdict first, then findings ranked high, medium, low, each with file and line, the consequence, the evidence and one ask. What you could not check.
