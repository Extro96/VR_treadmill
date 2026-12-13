---
name: engineer-delivery
description: Operate build, flash, evidence collection, and release tools.
---

# Engineer Delivery

Reuse the existing build and measurements when provenance matches. Use the project's deterministic runner, explicit target and port, reviewed partition layout, and scoped app-only development flash. Keep NVS, bootloader, partition table, and other persistent regions outside the write set. Inspect resident firmware only for targeted diagnostics, uncertain partition compatibility, or recovery. Separate tool success from hardware acceptance and preserve build/ELF identity.
