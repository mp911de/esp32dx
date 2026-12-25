# The factory

Backlog.md is the sole board for ESP386DX and BART. Use it for scope, dependencies,
questions and handoffs. Keep findings, replies and review decisions in Crit.

| Lane | Routing label |
|---|---|
| `open` | `status: ready-for-agent` |
| `in-progress` | `status: ready-for-agent` |
| `review` | `status: needs-review` |
| `review` | `status: ready-for-agent` |
| `review` | `status: ready-for-human` |
| Any active lane | `status: waiting-for-feedback` |

Mark approves the review in Crit and finishes it. Then he hands the ticket back with the label
`status: ready-for-agent`. Closing Crit does not approve or merge anything. If the proposed changes or base move, review again.
