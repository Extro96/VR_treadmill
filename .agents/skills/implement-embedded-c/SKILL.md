---
name: implement-embedded-c
description: Implement scoped embedded C changes within proven physical limits.
---

# Implement Embedded C

Follow the project's C conventions and run its compiler and tests. Trace affected RAM, flash, CPU, stacks, timings and electrical behavior to the versioned hardware contract. Review peak RAM by memory capability, stack at maximum nesting, interrupt and DMA constraints, concurrency, resets and safe peripheral states as applicable. Attach build/map evidence and identify runtime quantities requiring measurement. Keep unknown values explicit. Stop before hardware operations whose prerequisites are missing.
