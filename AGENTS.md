# Working in this repo

gh and git commands are blocked. Trial and error is forbidden. Only work grounded in evidence or investigation is allowed.

| Open | When |
|---|---|
| [README.adoc](README.adoc) | First. |
| [docs/requirements.adoc](docs/requirements.adoc) | Before you design or change behaviour. Unsettled items are under "Open points". |
| [docs/definition-of-done.adoc](docs/definition-of-done.adoc) | Before you call work done. |
| [docs/way-of-working.adoc](docs/way-of-working.adoc) | Before you plan or delegate. It names the roles and the stages. Before you change external code: it says how patches are kept. |
| [docs/agents/team-brief.md](docs/agents/team-brief.md) | Before you write a brief for the Team, and when a brief names it. |
| [docs/logicanalyzer.md](docs/logicanalyzer.md) | Before you diagnose or prove anything time-critical on the Device: clocks, gaps, clicks, latency, the order of events. It has the fixed wiring. |
| [GLOSSARY.md](GLOSSARY.md) | When a term is unclear. |

## Rules and what enforces them

When the owner corrects you, fix the mistake and add the rule here with its check.
A rule that nothing enforces and that gets broken again moves up: architecture first, then a failing check, then a test, a written rule last.

| Rule | Enforced by |
|---|---|
| Every pin and download address lives in `firmware/cmake/dependencies.json`. | Host check lint.pins |
| No Gate, test or recipe compares an image, a recording or other binary test output with a stored hash or a stored copy. Checksums of downloads and supplied media stay. See [ADR 0008](docs/adr/0008-proofs-assert-claims-not-hashes.md). | Host check lint.hashes |
| A proof states its claim, what must be visible or audible, and asserts that claim only. Measured values may miss by 5% unless the claim gives its own limit. Text, video mode, sample rate and channel count hold exactly. | Review |
| A Gate script calls presets, targets and the front end. It holds no inline program, hash, address or path into the owner's media. | Host check lint.gates |
| Upstream code changes only through a patch file in `firmware/patches`, numbered per component, in mail format, with one `Gate:` trailer. | Host check lint.patches |
| One function applies patches in order, exactly, with no fuzz and no offset. A later patch may build on an earlier one. | Host check lint.patches, and the configure fails |
| Each patch names the Gate that verifies what the patch gives. | Host check lint.patches |
| A check verifies working behaviour. No build leaves a patch out to watch a Gate fail. | Review and the slow-guest playback cases in `check-sound.sh` |
| The firmware and the native Mac build compile the same tiny386 sources and features. | One list, `firmware/cmake/tiny386.cmake` |
| Every Python and shell file of ours is linted. | Host checks lint.ruff and lint.shellcheck, by glob |
| A build installs nothing. | Presets check-deps and build-deps |
| The firmware compiles with GCC, the ESP-IDF default. clang-tidy and clang-format stay as checks. See [ADR 0007](docs/adr/0007-firmware-compiles-with-gcc.md). | `firmware/CMakeLists.txt` stops the configure for any other compiler |
| Settings live in the `sdkconfig` defaults files. The `sdkconfig` in a build folder is output, and `menuconfig` changes are lost. | `firmware/CMakeLists.txt` regenerates it from the defaults at every configure |
| A Gate that captures frames leaves a proof sheet and prints its path. A result is reported with that path. | `firmware/tools/gate-proof.py`, called by each Gate |
| A Gate asserts the output itself: screen text, what a picture shows, what a recording sounds like. "It started" or "the device opened" proves nothing. | Review |
| A Gate script gets no new step at a fixed time. It waits on what the Guest shows. | Host check lint.gates, by count |
| A fix shows its check failing on the base and passing with the fix. | Review, from the builder's report |
| Before a fix, write "Root cause: X because Y" from evidence, with file and line. A workaround that hides the problem does not count. | Review |
| Status is reported against the stage table in `docs/way-of-working.adoc`, in the owner's stages. | Nothing yet |
| No explanatory comments in our code. | Nothing automatic. The last comment pass found none |
| A check you repeat while working rebuilds only what its changed inputs affect. A full rebuild runs once, before the work is called done. | Review |

## Agent skills

### Issue tracker

Issues are local markdown files, one file per issue. See `docs/agents/issue-tracker.md`.

Open BART issues are in `x86bart/docs/issues/`.

### Triage labels

The five default labels, recorded on the `Labels:` line of an issue. See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: `GLOSSARY.md` at the root and decisions as ADRs. See `docs/agents/domain.md`.
