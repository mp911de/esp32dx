# Working in this repo

gh and git commands are blocked. Random tries are forbidden. Only work grounded in evidence or investigation is allowed. A systematic search counts when it follows the Finishing rules in `~/.claude/skills/investigate/SKILL.md`.

Stay strictly with your given scope, do not invent new scope, tasks. Do not overengineer.

| Open | When |
|---|---|
| [README.adoc](README.adoc) | First. |
| [docs/factory.md](docs/factory.md) | Before creating, claiming, reviewing or handing off a Backlog.md task. |
| [docs/requirements.adoc](docs/requirements.adoc) | Before you design or change behaviour. Unsettled items are under "Open points". |
| [docs/definition-of-done.adoc](docs/definition-of-done.adoc) | Before you call work done. |
| [docs/way-of-working.adoc](docs/way-of-working.adoc) | Before you plan or delegate. It names the roles and the stages. Before you change external code: it says how patches are kept. |
| [docs/agents/team-brief.md](docs/agents/team-brief.md) | Before you write a brief for the Team, and when a brief names it. |
| [docs/logicanalyzer.md](docs/logicanalyzer.md) | Before you diagnose or prove anything time-critical on the Device: clocks, gaps, clicks, latency, the order of events. It has the fixed wiring. |
| [x86bart/SUITE.md, Baseline ratio Gates](x86bart/SUITE.md#baseline-ratio-gates) | Before you measure or quote the size or speed of a Translation. The figures are there. |
| [GLOSSARY.md](GLOSSARY.md) | When a term is unclear. |

## Rules and what enforces them

When the owner corrects you, fix the mistake and add the rule here with its check.
A rule that nothing enforces and that gets broken again moves up: architecture first, then a failing check, then a test, a written rule last.

| Rule | Enforced by |
|---|---|
| A proof states its claim, what must be visible or audible, and asserts that claim only. Measured values may miss by 5% unless the claim gives its own limit. Text, video mode, sample rate and channel count hold exactly. | Review |
| A check verifies working behaviour. No build leaves a patch out to watch a Gate fail. | Review |
| A Gate that captures frames leaves a proof sheet and prints its path. A result is reported with that path. | Review |
| A Gate asserts the output itself: screen text, what a picture shows, what a recording sounds like. "It started" or "the device opened" proves nothing. | Review |
| A fix shows its check failing on the base and passing with the fix. | Review, from the builder's report |
| Before a fix, write "Root cause: X because Y" from evidence, with file and line. A workaround that hides the problem does not count. | Review |
| A goal ends with its result, or with a stop request that Mark accepts. See Finishing in `~/.claude/skills/investigate/SKILL.md`. | Claude and Codex Stop hooks run `tools/hook-stop.py`, which rejects a stop request without a valid ledger. Host check hook-stop.unit. Giving up without the marker is a judgment call |
| Status is reported against the stage table in `docs/way-of-working.adoc`, in the owner's stages. | Mark |
| Launch agent background jobs with `tools/guard.py start COMMAND ...`. After five minutes only manual `tools/guard.py ping ID` renewals keep them alive. Check progress before each ping, less than 60 seconds apart. | Claude and Codex PreToolUse hooks reject direct background launches. The guard owns the process group and deadline. Host check guard.unit |
| The baseline Translation needs at most 8 RISC-V instructions per x86 instruction, run and in the module. With Tiers at most 4. | `x86bart/tests/ratio/check.py limit`, red until every program is within the limit. It prints QEMU's operations from each module's IR for reference. The ratio Gate in focused holds today's figures as ceilings. See [SUITE.md](x86bart/SUITE.md#baseline-ratio-gates) |
| Call a trial Variant 3 only when all five programs use in-place RAM access and the translated-byte lookup. Measure oversized candidates on the Mac and report slot overflow separately. | Check the linked RAM loads and stores, map and absence of shared access calls before interpreting `check.py limit`. |
| Size and speed of a Translation are measured by the ratio Gate only. Nobody builds another comparison. The question whether QEMU or our pipeline causes the growth is closed: QGen adds no operation, our runtime adds the rest. Wrong: a new study folder under `firmware/build` that counts instructions its own way. | Review. The figures and the one command are in `x86bart/SUITE.md` |
| Agents share one 2 GiB scratch budget for x86bart optimization experiments. Reuse the Mac build and original inputs. Keep only a compact decision record. Never accumulate trial recordings, disk copies or build trees. Ask Mark before removing existing artifacts. | Check peak and retained bytes after every run, including failures. Stop before exceeding the budget. No disk images for enforcing the budget. |
| `baseline.img` on the card changes only when Mark approves that change. | Mark |
| A change to the emulator, the display or an image is measured on the board before and after, with the same work. A slower result is not delivered. | Review. Mark wants no speed check files |
| A cause is stated as fact only with the file, log or measurement that shows it. Look through your own earlier evidence first. Anything else is called a guess. | Review. No check can tell a true claim from a false one |
| No explanatory comments in our code. | Nothing automatic. The last comment pass found none |
| The agent shell is zsh. A command with a loop over a variable, `set -- $x`, or an unquoted `*` in an argument goes into `bash <<'B' ... B`. | Mark|
| Never change the title or description of an existing ticket. No `--title`, `--description` or `--desc` on `backlog task edit`, and no edit of the task file. Add a comment or notes instead. | Mark |
| An agent creates a task only when Mark asks for one. Before any work, search the whole board for the task that owns it, with `backlog search`, and work there. | Mark |
| A check you repeat while working rebuilds only what its changed inputs affect. A full rebuild runs once, before the work is called done. | Review |
| All build and verification scripts finish within 3 seconds on an incremental build. | Review |
| No diaries. A document says what exists. Dated runs, what was tried and old plans stay out of the repo. | Review |
| No new or changed Python in `x86bart/tools` or `x86bart/modules`. `clets`, `qgen`, `lisa` and `frinc` do that work. Deleting is fine. | `tools/hook-pre-commit` rejects the commit. Install it once with `cp tools/hook-pre-commit "$(git rev-parse --git-common-dir)/hooks/pre-commit"` |
| Don't back up board firmware before flashing. Rebuild from main afterwards. | Mark|

## Agent skills

### Issue tracker

Use Backlog.md for ESP386DX and BART. See [the tracker guide](docs/agents/issue-tracker.md).

### Triage labels

Map skill labels with [the triage guide](docs/agents/triage-labels.md).

### Domain docs

Single-context: `GLOSSARY.md` at the root and decisions as ADRs. See `docs/agents/domain.md`.
