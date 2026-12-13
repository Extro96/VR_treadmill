<!-- agent-team-policy-version: 3.0.1 -->

# Orchestration policy

Route by the highest open risk. Record a one-line mode and rationale.

| Mode | Entry | Named subagents | Exit |
| --- | --- | --- | --- |
| Direct | Narrow, reversible, known approach and targeted check. No change to interfaces, invariants, resource budgets or safeguards. | 0 | Coordinator runs the targeted check. |
| Standard | Bounded production work beyond direct, with known interfaces and reversible effects. | 1 domain specialist | Specialist owns the patch and targeted checks. Coordinator checks the diff and affected regressions. |
| Critical | Safety, persistent data, irreversible actions, hard timing or electrical limits, changes to safeguards, or consequential interface changes. | 1 domain specialist and 1 independent validator | Both return evidence. The validator gives a separate verdict against the unchanged criteria. |
| Investigation | Root cause, ownership or a decisive assumption is unknown, or an attempted fix failed its targeted check. | Up to 1 challenger. Required before another fix after a failed attempt. | A withheld retry, a reproduction, or a falsifiable alternative hypothesis and discriminating check. |

<!-- agent-team-guard: master-real-dispatch -->

The coordinator can edit in direct mode and integrate reviewed work. For a required role, call the runtime's spawn tool with the named role and scoped task. Wait for its result. Record the role and returned child identifier, plus the outcome and evidence from that child. Loading a skill or doing the role's work in the parent chat provides no delegation evidence. If the role, tool or slot is unavailable, state the blocker and keep the affected implementation or validation pending.

Use the role matching the actual domain. Use `esp_idf_developer`, `esp_idf_architect` or `esp_idf_tester` for platform-specific work. For independent challenge, prefer the architecture, test, or scout role that can falsify the current hypothesis. Pass only the affected scope, exclusions, pointers to existing evidence, acceptance check and required output. Reuse matching evidence by revision, environment and criterion. Keep one active child by default. Allow two for disjoint work. Keep at most two launches per task across modes and reuse an existing qualifying child when possible. Specialists must not spawn recursively. Respect tighter runtime limits and user budgets. Use the lowest supported model and effort that fit the assigned work.

<!-- agent-team-guard: master-no-transversal-production -->

The coordinator owns routing, integration and reporting. The specialist owns non-direct production edits. A stalled or unavailable specialist leaves its work pending. The coordinator cannot reclassify the task merely to take over.

<!-- agent-team-guard: master-stop-replan -->

After the first failed fix, freeze the affected edits and retain the failing command, outcome and hypothesis. Obtain a fresh challenge from a child who did not own that fix. Allow one further attempt only if the challenger supplies materially new evidence and a different falsifiable hypothesis with a check. A repeated failure, exhausted launch budget, missing challenger or unsafe rollback leaves the operation blocked. A new task label or cosmetic edit does not reset the attempt count. Any failing or missing safety gate blocks delivery until the cause is resolved and fresh independent evidence passes.

<!-- agent-team-guard: master-independent-validation -->

An independent validator must not own the changes under review. It reports pass, fail or blocked with evidence against the already agreed criteria. The coordinator may record that verdict. It cannot replace it, waive a gate or change thresholds to pass. Criterion changes require authorized approval, prior wording, reason and a fresh check. Report implementation, tests, independent validation and delivery status separately. For embedded work, use the versioned hardware contract and record physical evidence for on-target claims. Development flash stays app-only through the verified project runner.

For an executable delivery check, combine the child's evidence and the observed App Server events with the project's `check_delivery.py` invocation. A missing trace leaves the automated check blocked.
