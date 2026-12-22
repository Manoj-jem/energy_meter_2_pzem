# Firmware-16: Wi-Fi and GSM (2.2.0)

This branch uses the Firmware-34 v2.1.4 source as its baseline, with identity
`energy-meter-16` and firmware version `2.2.0`. It includes remote commands,
AWS IoT stream OTA, diagnostics, flash queue recovery and GSM self-recovery.

## First installation

An installed v1.0.0 meter has no OTA receiver. Flash this upgrade through USB:

```powershell
cd energy_meter_2_firmware
pio run -e energy-meter-16 -t upload
pio device monitor -b 115200
```

Use the full PlatformIO USB upload, including the partition table. This build
uses `min_spiffs.csv` on a 4 MB ESP32: two 1.875 MiB application slots for Wi-Fi,
TLS and subsequent OTA updates. Do not install only `firmware.bin` over the
old partition layout. The external SPI NOR remains the telemetry queue.

## Configure Wi-Fi through USB serial

Send one JSON line followed by Enter at 115200 baud:

```json
{"cmd":"wifi","ssid":"YOUR_2_4_GHZ_SSID","password":"YOUR_WIFI_PASSWORD"}
```

Use a normal 2.4 GHz personal Wi-Fi network with Internet access; enterprise
authentication and captive portal login are not implemented. The SSID can be
1-32 bytes and the passphrase 8-63 bytes. An explicit empty password supports
an open network. JSON-escape quotes and backslashes in credentials.

The settings persist in ESP32 NVS across restarts and normal OTA updates.
They are not hardcoded in source or printed in replies. This is standard NVS
storage, not encrypted credential storage. Changing/clearing settings is
accepted only through USB serial, never through MQTT.

Read Wi-Fi status or erase its saved settings:

```json
{"cmd":"wifi"}
{"cmd":"wifi","clear":true}
```

The save reply means the settings were stored; the network task applies them
after its current operation. Query `wifi` again to check association, IP,
signal and any connection error.

## Connection behavior

- Without saved Wi-Fi credentials the meter uses GSM.
- With credentials, Wi-Fi gets the first attempt. Association waits up to
  15 seconds; if the clock is unset, NTP gets up to 10 seconds before TLS.
  AWS MQTT uses certificate/hostname verification and the existing client
  certificate. A failed association, clock sync, TLS connection or command
  subscription falls back to GSM.
- A failed Wi-Fi AWS attempt starts a five-minute cooldown. The station keeps
  trying to associate (every 30 seconds); once associated and the cooldown
  expires, a GSM connection can switch back to Wi-Fi. An ongoing blocking
  modem operation can delay this check. A previously working Wi-Fi link gets
  one immediate reconnect attempt when its loss is detected by polling.
- Only one transport maintains the meter's MQTT connection. The old session
  is closed before switching, using the same identity and topics on both.
- If both paths are unavailable, the flash queue and the existing 10/20/30
  minute recovery ladder remain active. GSM recovery does not interrupt a
  healthy Wi-Fi connection. This cannot physically power-cycle a frozen modem.
- Live and replay telemetry use QoS 1. A flash record is acknowledged locally
  only after the active MQTT publish succeeds. Retries may deliver duplicates,
  as is normal with QoS 1; device/boot/sequence fields remain unchanged.

The AP must allow DNS, NTP when the clock is unset, and outbound MQTT/TLS to
`iot.energywise.tech:8883`. An AP connection alone does not mean AWS is reachable.

## Remote commands and updates

Publish commands one at a time to `energy-meter-16/cmd`; replies arrive on
`energy-meter-16/cmd/ack`. `status` includes `transport` (`wifi`, `gsm`, `offline`)
and a `wifi` object with association state, SSID, IP, RSSI and the last Wi-Fi
error. Existing `signal`, `sim`, modem state and driver counters describe GSM;
they may be unknown/stale while Wi-Fi is in use. `diag`'s overall publish and
reconnect counters cover both transports; its `mqtt` driver counters are GSM-only.

```json
{"cmd":"status"}
{"cmd":"wifi"}
{"cmd":"diag"}
{"cmd":"log","page":0}
```

AWS IoT **stream OTA** works through either connection and can reconnect over
the other transport during a stream download. Trial confirmation accepts an
AWS connection over either path. Use the existing `tools/ota_release.py`
workflow with `--env energy-meter-16`; bump `FIRMWARE_VERSION` for each release.
Legacy URL OTA remains GSM-only: a URL request on Wi-Fi is rejected with an
instruction to use an IoT stream. No firmware is uploaded/sent merely by building.

## Verification

```powershell
python energy_meter_2_firmware/tools/run_host_tests.py
pio run -d energy_meter_2_firmware -e energy-meter-16
```

Host tests cover recovery timing, credential boundaries, Wi-Fi preference,
failed AP cooldown, GSM fallback, Wi-Fi restoration, subscription failures,
credential clearing/save failure, QoS 1 selection and bounded message callbacks.
Hardware/network operations are simulated in these tests.

Before deployment, bench-test the installed board: cold boot on Wi-Fi without
a SIM, reboot with saved credentials, remove/restore the AP, leave the AP up
but block Internet, check GSM fallback, then run a stream OTA on each link.
Confirm received telemetry, queue replay, commands and trial confirmation in
AWS. A successful compile/host test does not establish live radio or OTA success.
