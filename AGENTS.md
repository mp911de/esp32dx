# Working in this repo

| Open | When |
|---|---|
| [README.adoc](README.adoc) | First. |
| [docs/requirements.adoc](docs/requirements.adoc) | Before you design or change behaviour. Unsettled items are under "Open points". |
| [docs/definition-of-done.adoc](docs/definition-of-done.adoc) | Before you call work done. |
| [docs/way-of-working.adoc](docs/way-of-working.adoc) | Before you plan or delegate. It names the roles and the stages. Before you change external code: it says how patches are kept. |
| [GLOSSARY.md](GLOSSARY.md) | When a term is unclear. |

## Rules and what enforces them

When the owner corrects you, fix the mistake and add the rule here with its check.
A rule that nothing enforces and that gets broken again moves up: architecture first, then a failing check, then a test, a written rule last.

| Rule | Enforced by |
|---|---|
| Every pin and download address lives in `firmware/cmake/dependencies.json`. Expected hashes of frames and outputs live in a `.sha256` file beside their recipe. | Host check lint.pins |
| A Gate script calls presets, targets and the front end. It holds no inline program, hash, address or path into the owner's media. | Host check lint.gates |
| Upstream code changes only through a patch file in `firmware/patches`, numbered per component, in mail format, with one `Gate:` trailer. | Host check lint.patches |
| One function applies patches, exactly, with no fuzz and no offset. | Host check lint.patches, and the configure fails |
| Each patch has a Gate that fails without it. | `firmware/tools/check-patches.sh --each`, for CI. Without `--each` it leaves out all patches in one build, which is the quick local check |
| The firmware and the native Mac build compile the same tiny386 sources and features. | One list, `firmware/cmake/tiny386.cmake` |
| Every Python and shell file of ours is linted. | Host checks lint.ruff and lint.shellcheck, by glob |
| A build installs nothing. | Presets check-deps and build-deps |
| A Gate that captures frames leaves a proof sheet and prints its path. A result is reported with that path. | `firmware/tools/gate-proof.py`, called by each Gate |
| A Gate asserts the output itself: text, pinned frames, pinned sound. "It started" or "the device opened" proves nothing. | Review. `check-patches.sh` covers it for patches |
| Before a fix, write "Root cause: X because Y" from evidence, with file and line. A workaround that hides the problem does not count. | Review |
| Status is reported against the stage table in `docs/way-of-working.adoc`, in the owner's stages. | Nothing yet |
| No explanatory comments in our code. | Nothing automatic. The last comment pass found none |

## Agent skills

### Issue tracker

Issues are local markdown files, one file per issue. See `docs/agents/issue-tracker.md`.

### Triage labels

The five default labels, recorded on the `Labels:` line of an issue. See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: `GLOSSARY.md` at the root and decisions as ADRs. See `docs/agents/domain.md`.
