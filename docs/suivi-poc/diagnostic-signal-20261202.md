# Bounded Wi-Fi A/B, 2026-12-02

Independent G6 result: **fail** for valid real acquisition; state `tested`.
The single authorized A/B completed and restoration passed. No production source
or profile was changed. No acceptance criterion was changed.

The existing credentialed `network_real` image was compared with a fresh build
of existing `bench_real`. Both use ESP-IDF 6.1.1, CPU 160 MHz, tick 1000 Hz,
two cores, UART 115200, and identical acquisition source/parameters. Scout
confirmed GPIO 21/22, I2C 400 kHz, SDK timeout 1 ms and the same task placement,
priorities, preparation delay and measurement clock. The network branch is the
intended profile difference. An 8-second UART capture followed each profile's
boot; rates below use complete records with matching boot identity and monotonic
publication timestamps within each capture.

| Profile | Complete records | Valid RAW / STATUS | Read duration | Bus errors/s | Missed/s |
| --- | ---: | --- | --- | ---: | ---: |
| Network before, existing 6-second capture | 6 | 0/6 / 0/6 | 20,051–22,024 us | 31.02 | 68.99 |
| Bench without Wi-Fi, 8-second capture | 7 | 0/7 / 0/7 | 18,914–20,516 us | 31.34 | 68.65 |
| Restored network, 8-second capture | 7 | 0/7 / 0/7 | 18,555–21,198 us | 31.22 | 68.75 |

Every reported read has `rc=6`, `e=-3`; diagnostic errors remain `1` with zero
delta in each measured window. The comparable post-boot windows are 6.030694 s
without Wi-Fi (bus errors +189, missed +414) and 6.021523 s with Wi-Fi
(bus errors +188, missed +414). No captured panic/brownout marker was found.
The Wi-Fi-only explanation is unsupported: disabling Wi-Fi did not restore
acquisition. This test does not isolate an electrical fault from a common
driver/sensor interaction, nor establish a small timing contribution. Stop
variants and return to G1/G2 before a production fix. No endurance, physical
signal or logic-analyzer validation was performed.

Before writing, read-only guards confirmed ESP32-D0WD-V3 revision 3.1, 4 MB
flash, FLASH_CRYPT_CNT=0 and ABS_DONE_0/ABS_DONE_1/UART_DOWNLOAD_DIS=false.
The generic esptool security-info command is unsupported on this classic chip;
read-only espefuse summary supplied the security evidence instead.

The current credentialed network APP was freshly backed up as a full 1 MiB
region at 0x10000. Its first 836016 bytes matched expected network image SHA256
`07DC68F1E9FB7E65D26D40D306F320BB72DA66299724D9EBA7EB8D60794D4DBF`.
Bench APP (175280 bytes) matched exact flash readback SHA256
`C18CA40896748906EC4ABF393DE895A990ECE987762A36E420AEF7E49A4468C3`.
The original current full network region was restored and read back byte-exact:
backup and restored SHA256 both
`073D0E533E94786803EAC298DC0294F902F6464C5BECA015A4630B101C9828AA`.
Bootloader and partition table matched the known hashes before and after;
candidate padded artifacts matched those hashes before any flash. Only APP
writes were issued. No erase-flash, NVS, OTP or eFuse writes were issued.

Restored boot advertised `http://192.168.1.22/`; a bounded GET returned HTTP 200.
The credentialed network profile remains installed. Private firmware backups
contain credentials and must remain local and ignored.

Evidence under `work/signal-20261202/`: `ab-receipt.json`, `ab-summary.json`,
`baseline-network-uart.bin`, `bench-boot-uart.bin`,
`restored-network-boot-uart.bin`, `ab-guard.ps1`, `summarize-ab.py`,
`build.private.log` and the private read/write logs and binary readbacks.

## Accepted private direct diagnostic

After the A/B failed, G2 recommended a minimal SDK-only diagnostic and the
master accepted G3/G4 for that bounded lot. Independent source/configuration
review passed before the APP-only campaign. The frozen source hash is
`0EA8CE671045754BB8AB3C1202B1EE01478DDEBE9B12FEAB8C9E7805E6A0360A`;
APP 161392 bytes, SHA256
`94D7F07E55BC4F18ABD45D912C6B025D3639CA7F0CB79578528F3CA78C59FA14`.
Build and clang-format 18 checks passed, with zero final compiler warnings.
The initial SDK empty-struct pedantic failure is preserved in the private
build history; only that external SDK include was classified SYSTEM, while
the diagnostic retained strict C11 and warning-as-error flags.

The child static task owns bus/device creation, measurement and cleanup on
core 1, priority 10. Parameters match the accepted controller 0, GPIO21/22,
400 kHz, filter 7, no internal pull-up, ACK checking, stretch wait 0 and SDK
timeout 1 ms. The accepted quiet preparation delay is 1000 ms before bus
initialization. Passive delays use two ticks to guarantee at least 1 ms;
read delays use eleven ticks to guarantee at least 10 ms without catchup.
This changes startup/composition relative to the application, so a direct
success could not alone isolate which omitted behavior mattered.

Captured outcome: **fail** for sensor response, state `tested`.
The independently parsed trace contains exactly 33 records and one END:
16 passive samples, one probe, eight RAW and eight STATUS reads in the accepted
order. All operation records report core 1. Lifecycle creation/add/remove/delete
codes are all `ESP_OK`. Native probe result is `263` (`ESP_ERR_TIMEOUT`),
duration 16193 us. All eight RAW and eight STATUS reads return native `264`
(`ESP_ERR_INVALID_RESPONSE`), with no emitted data bytes. RAW durations are
19500–20315 us; STATUS durations 19616–20427 us. Minimum measured read start
spacing is 30992 us; minimum passive spacing is 2000 us. No captured panic
or brownout marker was found.

All 16 passive observations and all before/after operation observations read
**SDA=0, SCL=1**. This is a persistent low SDA observation outside transfers;
it does not identify which device or electrical condition holds it low.
The removed application layers are not necessary for the captured failure.
The accepted stop condition is reached: return to G1/G2 and seek physical
observation rather than another firmware/core/timeout/frequency matrix.

Execution caveat, retained without weakening the criterion: the flash guard
used esptool's default hard reset after the APP write and another reset after
readback. Only the latter boot was captured. The readback process began
124 ms after the flash process's final log write; the 1000 ms preparation
delay may have prevented SDK measurements on the earlier transient boot,
but that is not proven by a captured trace. Thus one APP flash and one
bounded captured campaign are proven; exactly one physical SDK campaign
across both startups is not independently proven. No repeat was performed.
The captured diagnostic content passes its trace contract; full single-start
execution compliance remains a validation gap, not a retroactive success.

The current full 1 MiB network region was freshly read and matched the known
backup before the probe write. The probe APP matched exact readback. Following
the 10-second capture, the exact full network APP was restored and read back
with SHA256 `073D0E533E94786803EAC298DC0294F902F6464C5BECA015A4630B101C9828AA`.
Bootloader/table hashes remain unchanged. Restored boot reports 192.168.1.22;
HTTP GET returns 200. No bootloader/table, NVS or eFuse writes were issued.

Additional private evidence: `work/signal-direct-private/{freeze.json,handoff.txt,
build.log,main/direct_probe.c}` and
`work/signal-20261202/direct-evidence/{direct-uart.bin,summary.json,receipt.json}`;
tester infrastructure `direct-guard.ps1` and `parse-direct.py` remains local.
