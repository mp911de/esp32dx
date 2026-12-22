---
type: Groma Flow
title: Collect a Gate proof
groma:
  id: collect-a-gate-proof
---

A frame Gate such as firmware/tools/check-dos.sh invokes the proof helper on exit. This describes the recipe only.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Developer](../actors/developer.md "developer") | [Gate runner](../systems/esp386dx/containers/host-checks/components/gate-runner.md "gate-runner") | Select a scenario through the test configuration. |
| [Gate runner](../systems/esp386dx/containers/host-checks/components/gate-runner.md "gate-runner") | [Guest scenarios](../systems/esp386dx/containers/host-checks/components/guest-scenarios.md "guest-scenarios") | Run the check in its process group. |
| [Guest scenarios](../systems/esp386dx/containers/host-checks/components/guest-scenarios.md "guest-scenarios") | [Proof collection](../systems/esp386dx/containers/host-checks/components/proof-tools.md "proof-tools") | Collect captured frames into a proof sheet. |
