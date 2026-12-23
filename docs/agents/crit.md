# Human review

RossumWorks manages Crit sessions and ticket references. Agents return feedback
to RossumWorks without running the commands below.

For manual recovery only, run [the review utility](../../tools/review.py) from the Backlog board root. Pass the ticket and the
worktree with its task branch checked out. Crit compares the branch with local `main`.

```sh
tools/review.py open TASK-0042 ../display-worktree
tools/review.py resume TASK-0042
tools/review.py close TASK-0042
```

`create` is an alias for `open`. The launcher runs in the foreground. Click the loopback link in
the ticket's References. The other reference, `crit resume <id>`, identifies the native session.
Use the utility to resume so the ticket gets a fresh link. The worktree path stays local under
`$XDG_STATE_HOME/esp386dx/reviews` or `~/.local/state/esp386dx/reviews`.

Finish in Crit or run `close` in another terminal. Only the live link is removed. Keep the worktree
and branch for later rounds. The task worktree needs [.crit.config.json](../../.crit.config.json)
to retain the discussion on approval.

RossumWorks reads open threads and posts replies with the builder's evidence.
Feedback stays in Crit.
Mark approves in Crit, finishes the review, and hands the ticket back:
`backlog task edit TASK-0042 --remove-label "status: ready-for-human" --add-label "status: ready-for-agent"`.
RossumWorks then merges and sets `resolved`.
