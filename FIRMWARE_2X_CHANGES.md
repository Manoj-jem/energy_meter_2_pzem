# Energy-meter firmware 2.x: change list and porting guide

Reference code: branch **Firmware-6, fw 2.1.4** (Firmware-14 is the same code at 2.1.3).
All paths are under `energy_meter_2_firmware/`. Base for comparison: Firmware-25 (1.0.0).

Gateway status column = what **gateway_firmware Gateway-007 (1.1.20)** already has:
**Have** = already there, **Partly** = some of it, **Missing** = needs porting.
The gateway runs on the same board (A7670C on UART1 26/27, SPI NOR on 21/22/23/25,
no modem PWRKEY/RESET line), so almost everything ports directly. Only the metering side differs
(Modbus RS485 instead of PZEM).

---

## 1. Remote update and commands (2.0.0)

| # | Change | Where | Gateway |
|---|---|---|---|
| 1.1 | OTA over AWS IoT file stream on the existing MQTT session, SHA-256 + identity marker check, trial boot with automatic rollback (15 min / 3 boots) | `src/ota.cpp`, `include/ota.h`, `tools/ota_release.py` | **Have** (meter copied it from the gateway) |
| 1.2 | OTA is held back while the flash backlog is over `OTA_MAX_BACKLOG` (1000) records, so the backlog is sent first | `main.cpp` `otaBlocked()` | **Missing** |
| 1.3 | Commands on `<thing>/cmd`, replies on `<thing>/cmd/ack`: `status`, `diag`, `log` (paged, `clear`), `reboot`, `ota` | `src/commands.cpp` | **Partly**: has status/diag/net/log/read; add the new fields from sections 2, 5, 6 |
| 1.4 | Byte-counted MQTT receive (1152 B), modem RX buffer 8 KB | `at_mqtt.cpp` | **Have** |

## 2. Restart and outage diagnostics (2.0.0)

| # | Change | Where | Gateway |
|---|---|---|---|
| 2.1 | Reset reason every boot from `esp_reset_reason()`: power_on, brownout, panic, int_wdt, task_wdt, software, external | `src/diag.cpp`, `src/diag_core.cpp` | **Partly**: read in `main.cpp`/`netlog.cpp`, not reported per reading |
| 2.2 | `diag_restart(cause)` is the only restart path. It writes cause + uptime + offline time to `RTC_NOINIT_ATTR` memory (survives software/WDT/panic resets, no flash wear), flushes storage, then restarts. Causes: net_loss, ota_apply, ota_trial_fail, ota_rollback, cmd_reboot, queue_alloc | `diag.cpp` | **Missing**: replace every `ESP.restart()` |
| 2.3 | NVS counters, written once per boot: boot_count, power_ons, brownouts, crashes, net_restarts, fast_boots | `diag.cpp` | **Missing** |
| 2.4 | Boot-loop safe mode: 5 boots in a row that don't reach 5 min uptime. Skips TLS diagnosis and cert re-upload; metering + MQTT + OTA only, so a bad build can still be replaced remotely | `diag.cpp`, `at_mqtt_set_safe_mode()` | **Missing** |
| 2.5 | Alive journal: one entry per 60 s in two reserved NOR sectors (NVS every 10 min if the NOR is dead). After a power-on/brownout boot, emit `POWER_OUTAGE` with start (last alive, ±60 s), end and duration, and the last voltages | `storage.cpp` (alive area), `main.cpp` | **Missing** |
| 2.6 | `SELF_RESTART` event after a net_loss restart, with offline time: proof the device was powered but had no network | `main.cpp` | **Missing** |
| 2.7 | `HAS_POWER_SENSE 0`: removes the PWR_FAIL/BACKUP_LOW (GPIO34/35) interrupt and events. On the meter board these pins are not connected and float, which gave a false BACKUP_LOW storm | `config.h`, `main.cpp` | **Check**: the gateway's `config.h` still uses GPIO34/35. Verify on the gateway hardware |
| 2.8 | Event rate limit: max 6 per event code per hour; extra ones are only counted (`events_suppressed`) | `main.cpp` | **Missing** |
| 2.9 | Payload schema 3: every reading carries `diag{uptime_s, boot_count, reset_reason, restart_cause, fast_boots, offline_s, ladder_step, safe_mode, min_free_heap, events_suppressed}`; `record_id` = `device:boot_id:seq` | `payload.cpp`, `telemetry.h` | **Missing**: backend must accept the gateway's old and new schema |

## 3. Network self-recovery (2.0.0 - 2.1.1)

| # | Change | Where | Gateway |
|---|---|---|---|
| 3.1 | Recovery ladder, counted from the last *acknowledged* publish (3 failed publishes in a row also count as offline): **10 min** radio off/on (`AT+CFUN=0/1`), **20 min** modem reset (`AT+CRESET`), **30 min** ESP restart (net_loss). After a net_loss restart the next one waits 60 min. Suspended during OTA. `-D NET_LADDER_FAST` = 1/2/3 min for bench tests | `diag_core.cpp` `ladder_next()`, `main.cpp`, `at_modem_radio_cycle()`, `at_modem_reset()` | **Missing**. This is the fix for "offline for days until someone power-cycles it" |
| 3.2 | Don't drop the MQTT session on one failed publish: check with the modem first (`kept_after_fail`); wait for the modem's own PUBACK verdict (20 s + 5 s) | `at_mqtt.cpp` | **Have** (1.1.20, MQTT_SESSION_DROPS.md) |
| 3.3 | Connection log in RAM (`netlog`), 40 lines, readable with `{"cmd":"log","page":N}` | `src/netlog.cpp` | **Have** |
| 3.4 | Stale data bearer (2.0.2): `+NETOPEN: 1` is not trusted without an IP address. `+CIPEVENT`, `+PDP: DEACT` or CONNLOST cause 1 mark the bearer suspect, and the next connect does NETCLOSE → NETOPEN and waits for `+NETOPEN: 0` | `at_mqtt.cpp` `_bearer_has_ip()`, `_bearer_close()`, `_bring_up_pdp()` | **Missing** |
| 3.5 | Connect wait raised to 60 s (`AT_MQTT_CONNECT_WAIT_MS`), and a late `+CMQTTCONNECT: 0,0` after the timeout is accepted | `at_mqtt.cpp` `_cmqtt_reports_connected()` | **Missing** |
| 3.6 | Network probe after a failed connect (at most every 10 min): `ip<0/1> dns<0/1> http<status> <cell>`, using plain HTTP to `connectivitycheck.gstatic.com/generate_204`. 204 = internet OK (so the AWS side is the problem); 200/30x = operator portal / data plan; 7xx = no TCP at all. Shown as `mqtt.last_probe` in diag | `at_mqtt.cpp` `at_net_probe()`, `_http_check()` | **Missing** |
| 3.7 | **Stuck modem MQTT service** (2.1.1): when CMQTTSTOP, CMQTTSTART and CMQTTACCQ all return ERROR on 2 attempts in a row, run `AT+CRESET` (at most every 10 min). Only a modem reset or power cut clears this state; 1.0.0 never reset the modem, which kept meter 14 offline for days | `at_mqtt.cpp` `at_mqtt_connect()`, `CMQTT_STUCK_RESET_*` | **Missing**. Most important single fix |
| 3.8 | `at_modem_reset()` waits for the A7670C boot sequence (`*ATREADY` / `RDY`, then `PB DONE` or `+CGEV: EPS PDN ACT`), logs `creset: modem back in Ns`, then 2 s more | `at_mqtt.cpp` | **Missing** |
| 3.9 | Compact failure line in the log: `fail <stage> e<err> <secs>s at<0/1> q<csq> r<creg>/<cereg>` | `main.cpp` | **Partly**: gateway has `{"cmd":"net"}` |

### 3a. GSM modem restart: every path in full

The board has **no PWRKEY / RESET / power line** to the modem, so every modem restart is
done with AT commands, and the last resort is an ESP restart. There are four triggers.

**A. Failed connect attempt** (any time, `main.cpp` network task)
- After a failed attempt: take a net snapshot (`AT`, `CPIN?`, `CREG?`, `CEREG?`, `CSQ`, last CMQTTCONNECT error), run the network probe (3.6, at most every 10 min), and emit `NETWORK_DETACHED` or `SIM_NOT_READY` (rate-limited, 2.8).
- `modemInitialised = false`: the next attempt runs the **full `gsm_modem_init()`** again (AT, SIM, registration, PDP/bearer, SIM info), not just the MQTT connect.
- Retry backoff: 5 s, doubling, up to **5 min**, plus 0-1 s random jitter.

**B. Stuck modem MQTT service** (`at_mqtt_connect()`, 2.1.1)
- Detection: CMQTTSTOP, then CMQTTSTART and CMQTTACCQ all return plain `ERROR` (log: `cmqtt stuck: start+accq ERROR xN`).
- After **2 attempts in a row**: `AT+CRESET` (log: `cmqtt stuck: modem reset (CRESET)`). At most once per **10 min** (`CMQTT_STUCK_RESET_GAP_MS`). The counter is cleared by any connect that gets past this point.
- This runs independently of the ladder below, so a stuck modem is reset after about 2 attempts, instead of waiting 20 min.

**C. Recovery ladder** (`diag_core.cpp` `ladder_next()`, called from the network task)
- Offline clock = time since the last *acknowledged* publish. 3 failed publishes in a row while "connected" also count as offline (half-open link).

| Step | When offline for | Action (`at_mqtt.cpp`) |
|---|---|---|
| L1 | 10 min | `at_modem_radio_cycle()`: MQTT teardown (CMQTTDISC / REL / STOP), mark bearer suspect, `AT+CFUN=0` (15 s timeout), wait 3 s, `AT+CFUN=1` (15 s), wait 5 s to let it search |
| L2 | 20 min | `at_modem_reset()`: mark bearer suspect, `AT+CRESET` (5 s to accept). Then wait up to **30 s** for the A7670C boot lines: `*ATREADY` / `RDY` = booted, `+CGEV: EPS PDN ACT` or `PB DONE` = ready; then wait 2 s more. Log `creset: modem back in Ns`, or `creset: booted, no PDN after 30s` / `no boot message after 30s`. If CRESET isn't accepted, the modem isn't answering AT, and the ladder goes on to L3 |
| L3 | 30 min | `diag_restart(RC_NET_LOSS, offline_s)`: cause + offline time into RTC memory, flush storage, `ESP.restart()`. The flash queue survives |
| L3 again | 60 min | After a net_loss restart, the next L3 waits `NET_L3_REPEAT_MS` (60 min), so a device on a dead network restarts at most once an hour. The streak is kept in RTC memory and cleared by a successful publish |

- After L1 or L2: `modemInitialised = false`, backoff reset to 0, so the next attempt is immediate with a full modem init.
- Each step is written ahead to flash as a `NET_RECOVERY_STEP` event (`a` = step, `b` = offline seconds, text = last net snapshot), plus a log line `ladder step N after Ns offline`.
- The ladder is **suspended while OTA runs**; the OTA trial's own 15 min rule takes priority.
- `-D NET_LADDER_FAST`: 1 / 2 / 3 min, with 6 min repeat, for bench tests.

**D. First successful publish after an outage** (`delivered()` in `main.cpp`)
- Emits `NET_RECOVERED`: `a` = offline seconds, `b` = highest ladder step used, text = last net snapshot. After boot it is only sent if the first connect took over 5 min.
- Resets the ladder step to 0, the publish-fail streak and the net_loss streak (`diag_note_connected()`).
- After a net_loss restart, the next boot emits `SELF_RESTART` with the offline time (2.6), and `diag.previous_boot` shows `restart_cause: net_loss`, `uptime_s`, `offline_s`.

**What is visible remotely:** `ladder_step` and `offline_s` in every reading; `counters.net_restarts`, `previous_boot`, `net{}` snapshot and `mqtt.last_probe` in `diag`; the full step-by-step history in `{"cmd":"log"}`.

**Gateway porting note:** Gateway-007 already has A's full re-init and the 5 s - 5 min backoff, but not the net snapshot detail or the probe. It has none of B, C or D: no `AT+CFUN`, no `AT+CRESET` and no network restart anywhere in its code. Port `at_modem_radio_cycle()`, `at_modem_reset()`, the stuck-CMQTT block, `ladder_next()` with its host tests, and `diag_restart()` together: L3 needs the RTC restart cause to report itself.

## 4. Signal strength and SIM identity (2.1.0 - 2.1.3)

| # | Change | Where | Gateway |
|---|---|---|---|
| 4.1 | Serving cell from `AT+CPSI?` every RSSI sample (30 s): RAT, band, RSRP, RSRQ, SINR | `at_mqtt.cpp` `at_cell_signal()`, `at_last_cell_signal()` | **Missing** |
| 4.2 | **A7670C reports 3GPP indices, not dB** (2.1.2): RSRP = index − 141 dBm, RSRQ = −20 + index/2 dB. Decode when 0 ≤ RSRP index ≤ 97 | `at_cell_signal()` | **Missing**. Copy the decoding exactly |
| 4.3 | Quality label (2.1.3): on LTE the *worse* of RSRP (≥ −90 excellent / −105 good / −115 fair / else poor) and SINR (≥ 13 / 5 / 0); CSQ when not on LTE | `signal_quality()` | **Missing** |
| 4.4 | Every reading carries `health.signal {quality, csq, rssi_dbm, rat, band, rsrp_dbm, rsrq_db, sinr_db}` (null when unknown) | `payload.cpp`, `HealthSnapshot` in `telemetry.h` | **Missing** |
| 4.5 | SIM identity read at every modem init: ICCID (`AT+CICCID`, fallback `AT+CCID`), IMSI (`AT+CIMI`), MSISDN (`AT+CNUM`, often empty), operator (`AT+COPS=3,0` + `AT+COPS?`). In `status`, and as `sim{}` on every event | `at_mqtt.cpp` `_read_sim_info()`, `at_sim_info()` | **Missing** |
| 4.6 | `status` adds `signal` and `sim`; `diag` starts with `fw`, `uptime_s`, `reset_reason` and has `mqtt.last_probe` and stack/heap figures | `commands.cpp` | **Missing** |

## 5. Flash storage (2.0.0, 2.1.0, 2.1.4)

| # | Change | Where | Gateway |
|---|---|---|---|
| 5.1 | `storage_init()` retries 3 times; size from the JEDEC capacity byte (2 - 16 MB) instead of a fixed 8 MB | `storage.cpp` | **Missing** (gateway has `FLASH_SIZE_BYTES` 8 MB fixed) |
| 5.2 | `STORAGE_UNAVAILABLE` carries the JEDEC bytes and the failed step, re-sent every hour; `diag.flash {ready, jedec, chip_kb, corrupt_slots, init_attempts, fail}` | `storage.cpp`, `main.cpp`, `commands.cpp` | **Missing** |
| 5.3 | Wake/reset the chip before each JEDEC read (2.1.4): `FF FF` (exit continuous read), `AB` (release deep power-down) + 50 µs, `66` `99` (reset) + 1 ms. An ESP reset doesn't reset the flash chip | `storage.cpp` `flashWake()` | **Missing** |
| 5.4 | MISO pull-up test before SPI starts (2.1.4); failure text `jedec XX XX XX miso-ok / miso-low` tells a dead/missing chip from a shorted line or unpowered chip | `storage_init()` | **Missing** |
| 5.5 | Offline: store one reading per 30 s (≈ 11 days of buffer in 8 MB). Events always stored. Live rate stays 2 s | `main.cpp` `OFFLINE_STORE_INTERVAL_MS` | **Missing** |
| 5.6 | Write-ahead events are marked delivered after the live publish succeeds, so they no longer arrive twice (live + replay) | `main.cpp`, `storage_mark_delivered()` | **Missing** |
| 5.7 | Record format version 4 (2.1.0, signal fields added). Older records are discarded on first boot and counted as `corrupt_slots`. **After this, format changes must stay backward compatible, because OTA keeps the flash contents** | `storage.cpp` `FORMAT_VERSION` | Gateway uses its own format: bump it if its record changes |

## 6. Build and tools

| # | Change | Gateway |
|---|---|---|
| 6.1 | `default_envs` = the device's own env, so a plain `pio run -t upload` can't flash another device's client ID (that causes a DUPLICATE_CLIENTID loop that takes both devices offline) | **Have** (one branch per gateway) |
| 6.2 | Host unit tests `test/test_core` (payload, reset-reason mapping, ladder, rate limiter, outage calculation, storage ring) run with `tools/run_host_tests.py` | **Have** for the gateway's own modules; add tests for the ported diag/ladder code |
| 6.3 | `iot_selftest.py` uses the device's client ID: **run it only when the device is offline**, or it kicks the live device off AWS | Same rule |

---

## 7. Open issue: replay doesn't drain on a slow link (not fixed yet)

Found on meter 14 on 2026-11-26. The gateway has the same loop (`main.cpp` around line 680).

- A reading is made every 2 s and goes to the live queue (24 places). Stored records are only replayed when the live queue is **empty**.
- When a publish takes longer than 2 s (meter 14: 3.6 s typical, 20 s worst), the live queue never empties, so replay never runs: no `QUEUE_REPLAY_STARTED`, no replay messages.
- When the live queue is full, every 2 s reading goes to flash, so the backlog grows even while connected (`pending` 265 after 15 min online).

Proposed fix for both meter and gateway: when the live queue is full, thin to one reading per 30 s (as when offline), keep the newest readings live, and replay one stored record after every 5 live publishes.

Also proposed: send the connection log automatically on every reconnect, because a device on a weak link may only stay online for 2 minutes.

## 8. Porting order for Gateway-007 (suggested)

1. **3.7 stuck CMQTT → CRESET, 3.8, 3.4 bearer, 3.5**: these fix the "offline until power-cycled" cases. Release as one version, OTA.
2. **3.1 ladder + 2.2 / 2.3 restart forensics + 2.6**: the device recovers on its own and reports why it restarted.
3. **Section 4 (signal + SIM) + 3.6 probe**: tells a site signal problem from an AWS or data-plan problem.
4. **Section 5 (flash) + 2.5 outage journal**: needs a flash format bump. Check the backlog drains (section 7) before relying on it.
5. **2.9 schema 3**: coordinate with the backend first.

Each step: bump `FIRMWARE_VERSION`, run the host tests and `pio run -e Gateway-NNN`, then OTA. Check the result with `status` / `diag` / `log`.

## 9. Lessons from the field

| Symptom | Cause | Fixed by |
|---|---|---|
| Offline for days, back after a power cut | Modem MQTT service stuck: CMQTTDISC → 11, CMQTTREL → 20, STOP/START/ACCQ → ERROR | 3.7 |
| Connects, but every TLS/MQTT attempt fails after a network blip | Stale data bearer (`+NETOPEN: 1` with no IP) | 3.4 |
| Drops every few minutes, IP changes on each reconnect, `dns0 http714` in the probe | Weak signal (RSRP −120 to −141 dBm, SINR −9): **antenna**, not firmware | 4.x shows it; fix on site |
| Signal "fair" while the link fails | Quality was taken from RSRP only, and CPSI was misread as dB | 4.2, 4.3 |
| `storage_ready false`, `jedec 00 00 00` | Flash chip not answering | 5.3 / 5.4 identify it; usually hardware |
| Hundreds of BACKUP_LOW events | Floating GPIO34/35 | 2.7, 2.8 |
| Many unexplained `power_on` resets | USB flashing and EN button also report power_on | Not a fault |
