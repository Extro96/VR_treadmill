---
name: design-test-strategy
description: Independently verify acceptance criteria and embedded limits.
---

# Design Test Strategy

Use predeclared thresholds. Verify RAM peaks and flash layout, CPU by core, min stack headroom, worst-case latency and jitter, and electrical states under applicable load, startup, reset, brownout, peripheral fault and endurance scenarios. Identify board revision, firmware/ELF, instrumentation, calibration and scenario for each observation. Separate host, simulator and physical bench evidence. Report pass, fail or blocked with raw evidence references. Do not repair production code under independent review.
