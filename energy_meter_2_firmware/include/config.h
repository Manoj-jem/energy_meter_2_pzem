


#pragma once
// ================================================================
// config.h 
// ================================================================

// ── Device identity ──────────────────────────────────────────────
// One name everywhere: AWS IoT thing, MQTT client ID, topic prefix and the
// backend's device_id are all the same string. Both macros stay string
// literals (tools/iot_selftest.py reads them straight out of this file).
//
// The value below is the default (energy-meter-002). Other meters are built
// from their own PlatformIO environment, which overrides AWS_THING_NAME with
// a -D flag -- see platformio.ini:
//     pio run -e energy-meter-002 -t upload
//     pio run -e energy-meter-3   -t upload
//     pio run -e energy-meter-4   -t upload
//     pio run -e energy-meter-5   -t upload
//     pio run -e energy-meter-16  -t upload   (also the default: pio run -t upload)
// energy-meter-3, energy-meter-4, energy-meter-5 and energy-meter-16 are
// further AWS things with the SAME certificate as energy-meter-002
// (attached non-exclusively). That is safe only because the
// client IDs differ: two connections with one client ID knock each other off
// the broker in a loop.
//
//   AWS_THING_NAME / MQTT_CLIENT_ID: the IoT policy scopes this device's own
//   topics (/cmd) with ${iot:Connection.Thing.ThingName}, which AWS fills in
//   only when the client ID equals the thing attached to the certificate.
//
//   DEVICE_ID: the backend (energy_meter_iot_avaronn, mqtt_worker.py)
//   subscribes to "+/data" and takes device_id from the topic prefix, then
//   picks the decoder from public.device.payload_profile. The row for this
//   meter is "energy-meter-002" (payload_profile energywise_pzem_v1). Do NOT
//   use "energy_meter_002": that is a different row, registered as an MFM384
//   meter, and the MFM384 decoder turns a PZEM frame into all-null readings
//   without any error.
//
//   energy-meter-3, energy-meter-4, energy-meter-5 and energy-meter-16 each
//   need their own row with the same name (payload_profile
//   energywise_pzem_v1). Without one the backend quarantines its frames to
//   S3 unmapped/. The existing "energy_meter_003" row is another MFM384
//   placeholder, not this meter.
#ifndef AWS_THING_NAME
#define AWS_THING_NAME      "energy-meter-16"
#endif
#define DEVICE_ID           AWS_THING_NAME
// Bump with EVERY firmware change: a meter refuses an OTA image whose version
// equals the one it runs (see ota.h). 2.0.0 = first OTA-capable meter firmware.
#define FIRMWARE_VERSION    "2.2.0"

// Payload schema. 2 = fw 1.0.x (installed meters, never updated), 3 = fw 2.x.
// The backend dispatches on this field; v3 only ADDS fields to v2.
#define PAYLOAD_SCHEMA_VERSION 3

#define PZEM_BAUD           9600
#define PZEM1_RX_PIN        16
#define PZEM1_TX_PIN        17
#define PZEM2_RX_PIN        4
#define PZEM2_TX_PIN        5
#define PZEM3_RX_PIN        18
#define PZEM3_TX_PIN        19
// Each PZEM has its OWN RX/TX pin pair (UART2 is re-pointed per read), so
// every bus carries exactly one unit and they need no distinct Modbus
// addresses. Query them on the PZEM-004T v3.0 general address 0xF8, which a
// unit answers whatever address it is configured with. New units ship as
// 0x01: the old 0x01/0x02/0x03 scheme only worked if channels 2 and 3 had
// been re-programmed, and otherwise timed out ("received 0/25 bytes").
#define PZEM_GENERAL_ADDR   0xF8
#define PZEM1_ADDR          PZEM_GENERAL_ADDR
#define PZEM2_ADDR          PZEM_GENERAL_ADDR
#define PZEM3_ADDR          PZEM_GENERAL_ADDR
#define PZEM_TIMEOUT_MS     500

// Phase 1 production storage and power-state signals.
#define FLASH_SCK_PIN       22
#define FLASH_MISO_PIN      21
#define FLASH_MOSI_PIN      23
#define FLASH_CS_PIN        25
#define FLASH_SIZE_BYTES    (8UL * 1024UL * 1024UL)
#define PWR_FAIL_PIN        34  // Active high, externally biased.
#define BACKUP_LOW_PIN      35  // Active high, externally biased.

// The meter board has NO battery / supercap and nothing on GPIO34/35: both
// inputs float (GPIO34-39 have no internal pull), which produced thousands of
// false BACKUP_LOW events. With 0 the inputs are ignored and power cuts are
// proven after the fact instead (reset reason + alive journal, see diag.h).
// Set to 1 only on hardware that really drives these pins.
#ifndef HAS_POWER_SENSE
#define HAS_POWER_SENSE     0
#endif

#define GSM_RX_PIN          26
#define GSM_TX_PIN          27
#define GSM_UART_BAUD       115200
// The 7-pin modem module has no PWRKEY / RESET / power-enable line wired to the
// ESP32, so the recovery ladder can only use AT commands (CFUN, CRESET) and an
// ESP restart. A PWRKEY or power-MOSFET line on the next PCB revision would make
// the modem-reset step a true hard reset.
#define GSM_PWRKEY_PIN      -1
#define GSM_RESET_PIN       -1

// Wi-Fi is preferred when configured via the USB serial wifi command.
#define WIFI_ASSOC_TIMEOUT_MS  15000UL
#define WIFI_CLOCK_TIMEOUT_MS  10000UL
#define WIFI_ASSOC_RETRY_MS    30000UL
#define WIFI_RETRY_MS          (5UL * 60UL * 1000UL)
#define WIFI_MQTT_TIMEOUT_MS   15000

#define APN                 "airtelgprs.com"
#define APN_USER            ""
#define APN_PASS            ""

// AWS account 481665103941, ap-south-1 — the account that ISSUED the
// certificate in ../certs/energy-meter-002/. This is not a free choice: a
// client certificate from one AWS account presented to a different account's
// broker can never authenticate, and the modem reports that only as
// CMQTTCONNECT err=32, indistinguishable from a missing cert file.
//
// The previous value was a1d3i8d08oi632-ats — account 571751567031, where
// energy_meter_001 lives. That mismatch, not the certificate files, is why
// this device never connected.
//
// The ingest backend for this account is energy_meter_iot_avaronn
// (AWS_IOT_ENDPOINT=a3nyhs5ft5gkz6-ats). energy_meter_001 stays on the other
// account and is ingested separately. See ../CERTIFICATES.md.
//
// NOT the default a3nyhs5ft5gkz6-ats endpoint: the A7670C (fw V11.0.01)
// cannot receive AWS's default 4,996-byte server certificate chain and fails
// every handshake with err 32. iot.energywise.tech is an AWS IoT domain
// configuration in the same account that presents our own ~0.9 KB server
// certificate (CA: certs/<device>/server_ca.pem, made by
// tools/make_iot_server_cert.sh). DNS: CNAME iot.energywise.tech ->
// a3nyhs5ft5gkz6-ats.iot.ap-south-1.amazonaws.com. The modem must send SNI
// (enableSNI 1): AWS picks the domain configuration by server name.
#define MQTT_BROKER_HOST    "iot.energywise.tech"
#define MQTT_BROKER_PORT    8883
#define MQTT_USERNAME       ""
#define MQTT_PASSWORD       ""
#define MQTT_CLIENT_ID      AWS_THING_NAME
// meter-energy-002-policy allows publish on */data (the backend's "+/data"
// subscription receives it) and publish/subscribe/receive on
// ${iot:Connection.Thing.ThingName}/*, which is where /cmd lives. AWS drops
// the whole connection on an unauthorised SUBSCRIBE or PUBLISH, so a topic
// outside those two patterns shows up as a reconnect loop, not an error.
#define MQTT_TOPIC_PUB      DEVICE_ID "/data"
#define MQTT_TOPIC_SUB      DEVICE_ID "/cmd"
#define MQTT_TOPIC_ACK      DEVICE_ID "/cmd/ack"   // command + OTA replies (covered by ThingName/*)
#define MQTT_QOS            1
#define MQTT_KEEPALIVE_S    60

// Modem-side name for whichever server CA the build trusts (Amazon Root CA 1,
// or the custom-domain CA -- see CERT_CA_SOURCE in certs_generated.h).
#define CERT_FILENAME_CA    "em002_ca.pem"
#define CERT_FILENAME_CERT  "em002_cert.pem"
#define CERT_FILENAME_KEY   "em002_key.pem"

#define AT_DEFAULT_TIMEOUT_MS   5000
#define AT_CONNECT_TIMEOUT_MS   20000
// fw 2.0.2: the real CMQTTCONNECT waits this long. With 20 s the modem was
// often still inside its TCP+TLS handshake when we gave up; it then connected
// anyway and our next teardown closed it (AWS: CLIENT_INITIATED_DISCONNECT).
// The one-shot TLS diagnosis keeps AT_CONNECT_TIMEOUT_MS.
#define AT_MQTT_CONNECT_WAIT_MS 60000
// fw 2.0.2: after a failed connect, test the layers below MQTT (IP, DNS, plain
// HTTP, serving cell) at most this often; the first failure of an outage always.
#define NET_PROBE_EVERY_MS      (10UL * 60UL * 1000UL)
// fw 2.1.1: modem MQTT service stuck (CMQTTSTART and CMQTTACCQ both ERROR):
// reset the modem after this many such attempts in a row, at most once per gap.
#define CMQTT_STUCK_RESET_AFTER 2
#define CMQTT_STUCK_RESET_GAP_MS (10UL * 60UL * 1000UL)
#define AT_PUB_TIMEOUT_MS       10000   // cert writes, HTTP reads

// Publish (fw 2.0.1). The modem is told to give up on a QoS 1 PUBACK after
// MQTT_PUB_ACK_TIMEOUT_S and we wait a little longer, so we always read the
// modem's own verdict ("+CMQTTPUB: 0,<err>") instead of abandoning it mid-
// publish and talking over it. 2.0.0 asked the modem for 60 s but stopped
// listening after 10 s.
#define MQTT_PUB_ACK_TIMEOUT_S  20
#define AT_PUB_WAIT_MS          ((MQTT_PUB_ACK_TIMEOUT_S + 5) * 1000UL)
// A publish slower than this is written to the connection log.
#define PUB_SLOW_LOG_MS         5000

#define SEND_INTERVAL_MS        2000
// While offline, one telemetry record per this interval goes to flash (events
// always do). 30 s gives ~11 days of buffer; every 2 s would be only ~18 h.
// Energy counters are cumulative, so no kWh is lost by thinning.
#define OFFLINE_STORE_INTERVAL_MS 30000UL
#define TASK_WATCHDOG_TIMEOUT_S 240

// ── Network self-recovery ladder (time offline = since the last publish ack) ──
//   L1: MQTT teardown + radio off/on (AT+CFUN=0/1), forces re-registration
//   L2: modem reset (AT+CRESET)
//   L3: ESP restart, cause NET_LOSS (the flash queue survives)
// After a NET_LOSS restart the next L3 waits NET_L3_REPEAT_MS, never sooner.
// -D NET_LADDER_FAST shrinks the timings to minutes for bench tests.
#ifdef NET_LADDER_FAST
#define NET_L1_MS               (1UL * 60UL * 1000UL)
#define NET_L2_MS               (2UL * 60UL * 1000UL)
#define NET_L3_MS               (3UL * 60UL * 1000UL)
#define NET_L3_REPEAT_MS        (6UL * 60UL * 1000UL)
#else
#define NET_L1_MS               (10UL * 60UL * 1000UL)
#define NET_L2_MS               (20UL * 60UL * 1000UL)
#define NET_L3_MS               (30UL * 60UL * 1000UL)
#define NET_L3_REPEAT_MS        (60UL * 60UL * 1000UL)
#endif
#define PUBLISH_FAILS_OFFLINE   3       // consecutive failed publishes = link is dead

// ── Diagnostics ──
#define ALIVE_INTERVAL_MS       60000UL  // "last alive" journal entry (outage start ±1 min)
#define STABLE_UPTIME_MS        300000UL // up this long = not a boot loop
#define SAFE_MODE_FAST_BOOTS    5        // this many short boots in a row = safe mode
#define EVENT_RATE_MAX_PER_HOUR 6        // per event code; extra ones are only counted

// ── Remote firmware update (same mechanism as gateway_firmware, see ota.h) ──
#define MQTT_RX_PAYLOAD_MAX     1152    // one inbound message (/cmd or a 512-byte stream block)
#define OTA_CHUNK_BYTES         32768UL
#define OTA_CHUNK_RETRIES       3
#define OTA_HTTP_TIMEOUT_MS     60000UL
#define OTA_TRIAL_MAX_BOOTS     3
#define OTA_TRIAL_CONNECT_MS    900000UL
// An update waits while the flash backlog is larger than this: data first.
#define OTA_MAX_BACKLOG         1000
#define RSSI_SAMPLE_INTERVAL_MS 30000UL
#define RSSI_LOW_RAW            10
#define RSSI_RECOVER_RAW        14
#define RSSI_CONSECUTIVE_COUNT  3

#define CT_PRIMARY_A            300.0f
#define CT_SECONDARY_MA         100.0f
#define PZEM_REFERENCE_PRIMARY_A 100.0f
#define CT_NOMINAL_MULTIPLIER   (CT_PRIMARY_A / PZEM_REFERENCE_PRIMARY_A)
#define CT_PHASE1_GAIN          1.0f
#define CT_PHASE2_GAIN          1.0f
#define CT_PHASE3_GAIN          1.0f

#define MQTT_PAYLOAD_BUF_SIZE   2048   // schema 3 telemetry is ~1.4 KB, events ~1.6 KB

#ifndef DEBUG_DISABLED
#define DEBUG_ENABLED
#endif
#ifdef DEBUG_ENABLED
  #define DBG(x)    Serial.print(x)
  #define DBGLN(x)  Serial.println(x)
  #define DBGF(...) Serial.printf(__VA_ARGS__)
#else
  #define DBG(x)
  #define DBGLN(x)
  #define DBGF(...)
#endif
