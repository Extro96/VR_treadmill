<!-- BEGIN SPECIALIZED_AGENT_TEAM -->
<!-- agent-team-policy-version: 3.0.1 -->

Follow the [orchestration policy](.agents/skills/orchestrate-team/references/governance.md). For standard production work, launch the matching specialist. For critical work, launch a separate validator. If an attempted fix fails, pause and follow the investigation rule before another fix. In a required delegation, use a real subagent and report any runtime blocker.
<!-- END SPECIALIZED_AGENT_TEAM -->

## Hardware contracts

Use the [board registry](docs/hardware/README.md) to select the versioned
hardware contract before ESP32 design, validation, or delivery. Record board
evidence there and keep unverified values open.

## Project memory policy

The complete C11 development rules supplied for this project are archived in
`docs/regles-developpement-c.md`. They apply to every C creation, modification,
or review. D-09 below remains the current exception policy for internal SDK
allocations; it does not authorize application-owned dynamic allocation.

The current project policy is defined by REQ003 and decision D-09 in
`docs/decisions.md`, explicitly accepted by the user in U07.

- Keep application-owned contexts, data, buffers and task stacks/objects static.
  Do not directly allocate/free application data with malloc/calloc/realloc/free,
  heap_caps allocator variants, or equivalent pools. Read-only heap metrics are allowed.
- Internal allocations of the required, inventoried standard ESP-IDF components
  (startup, RTOS/system tasks, drivers including I2C, required SDK services,
  Wi-Fi/lwIP and HTTP) are permitted at boot and during runtime. Calling SDK object
  creation/destruction APIs is allowed; our own application tasks remain static.
- Pin SDK version/configuration and resource limits. Qualify memory budgets by
  region/capability, peaks, minimum free heap, largest free block, fragmentation,
  reconnection/client-load cycles and allocation failures. Configuration alone does
  not guarantee hard per-component byte quotas. Preserve acquisition independence
  from HTTP saturation and document fatal SDK paths that cannot be recovered.
- This is not a blanket exception for third-party libraries or our own allocators.
  The former whole-system zero-allocation policy remains historical; do not restore
  it as the current requirement or reinterpret old validation results as new tests.
