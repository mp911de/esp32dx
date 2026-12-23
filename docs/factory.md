# The factory

Backlog.md is the sole board for ESP386DX and BART. Use it for scope, dependencies,
questions and handoffs. Keep findings, replies and review decisions in Crit.
RossumWorks owns all automated updates to Backlog.md and Crit. Agents return
questions, findings, decisions and evidence to RossumWorks. They never edit the
board, post comments or manage review sessions.

## Pick up a task

RossumWorks checks the task, dependencies and assignee in the checkout that owns
[the board](../backlog/config.yml). It claims the task and removes the routing
label, preserving unrelated labels and references. Resumed work keeps its lane.
Agents work in the assigned worktree and follow the [project rules](../AGENTS.md)
for clearance, delegation and verification.

## Route the next action

RossumWorks sets one routing label at handoff and removes it when taking the work.
An open task alone does not authorize dispatch.

| Lane | Routing label | Who acts next |
|---|---|---|
| `open` | `status: ready-for-agent` | RossumWorks claims the task and moves it to `in-progress`. |
| `in-progress` | `status: ready-for-agent` | The builder resumes from the ticket or fixes accepted findings. |
| `review` | `status: needs-review` | RossumWorks starts parallel reviews of the same revision. |
| `review` | `status: ready-for-agent` | An independent judge validates the findings after all reviewers finish. |
| `review` | `status: ready-for-human` | Mark reviews the finished change. |
| Any active lane | `status: waiting-for-feedback` | RossumWorks pauses and records the question and where to resume on the ticket. |

After an answer, RossumWorks replaces `status: waiting-for-feedback` with
`status: ready-for-agent` and keeps the lane.

## Review a change

1. After verification, RossumWorks opens one Crit session for the task and
   worktree. Reviewers independently assess the same revision and return
   severity, location, evidence and impact for each finding.
2. RossumWorks publishes the findings in Crit. Once all reviewers finish,
   the judge checks each claim. RossumWorks records decisions and evidence
   in the corresponding threads. Threads stay out of Backlog.md.
3. Confirmed blocker, high or medium findings require fixes. RossumWorks
   sends the task back to the builder, verifies the fixes and starts a new
   review on the updated revision.
4. RossumWorks marks the task ready for [human review](agents/crit.md).
   Requested changes stay in the same worktree and branch.

Mark approves the review in Crit and finishes it. Then he hands the ticket back with the label
`status: ready-for-agent`. RossumWorks merges only when the Crit review is approved and finished, and sets
`resolved` itself. Closing Crit does not approve or merge anything. If the proposed changes or base move, review again.
RossumWorks closes the task after merge or an explicit decision to decline it.
