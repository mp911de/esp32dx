---
type: C4 Component
title: Proof collection
status: stable
groma:
  id: proof-tools
  parent: host-checks
  code:
    - scanner: python
      file: firmware/tools/browser.py
    - scanner: python
      file: firmware/tools/gate-proof.py
    - scanner: python
      file: firmware/tools/sound-capture.py
    - scanner: python
      file: firmware/tools/net-check-pcap.py
description: Produces frame sheets and inspects audio, browser and packet evidence.
---
