# Dashboard component checks

Run from the repository root with the existing Node.js installation (tested on 16.13.1):

```powershell
node testbench/as5600_onboard/tests/web/dashboard.test.cjs
node --check testbench/as5600_onboard/tests/web/dashboard.test.cjs
```

No package installation is required. The test extracts the page's inline script into a Node VM. Its CommonJS hook exports `validate`, `createPoller`, and `PHASES`; normal browsers execute the DOM path instead.

Checks cover contract 1, all phase codes, required fields and ranges, validity/null relations, uint64 strings including values above the Number precision limit, saturating age, stale invalid snapshots, server timestamp order, transport/body timeout, one pending request, independent snapshot expiry, connection errors, a 300-point history and clock reset. A minimal DOM simulation checks rendering and clearing after invalid or expired responses.

The accepted local display expiration is one second after the last successful response. It uses browser elapsed time; sample age remains the server's `age_us`, without comparing PC and ESP32 clocks. The page labels its history as server snapshots at 5 Hz.

These are component checks. Firmware build, C-to-page fixtures, actual HTTP timing, hardware behavior, browser layout and responsiveness require independent verification. There is no JavaScript package manifest or configured formatter, linter, type checker or standalone web build in this repository; the embedded owner integrates the self-contained HTML flash asset.

Rollback: remove `main/web/index.html` and this `tests/web/` directory together with the corresponding embedded integration reversal coordinated by the lot owner.
