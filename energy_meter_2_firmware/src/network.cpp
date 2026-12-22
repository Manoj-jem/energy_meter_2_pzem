#include "network.h"
#include "network_core.h"
#include "config.h"
#include "certs_generated.h"
#include "netlog.h"
#include "time_service.h"
#include <MQTT.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <atomic>
#include <esp_task_wdt.h>
#include <time.h>

namespace {
enum class Link : uint8_t { NONE, WIFI, GSM };
std::atomic<Link> activeLink{Link::NONE};
std::atomic<bool> connected{false};
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
struct WifiConfig { char ssid[33]; char password[64]; } config{}, pendingConfig{};
bool configPending = false;
WifiStatus status{};
WiFiClientSecure tls;
// QoS 1 publishes return only after PUBACK; flash records are then removable.
MQTTClient mqtt(MQTT_RX_PAYLOAD_MAX + 256, MQTT_PAYLOAD_BUF_SIZE + 256);
at_mqtt_message_cb callback = nullptr;
bool wifiAttempted = false;
uint32_t lastWifiAttempt = 0, lastAssociation = 0;
bool started = false;

void setError(const char* message) {
    portENTER_CRITICAL(&mux);
    const bool changed = strcmp(status.error, message) != 0;
    snprintf(status.error, sizeof(status.error), "%s", message);
    portEXIT_CRITICAL(&mux);
    if (changed && message[0]) netlog_add("wifi: %s", message);
}

void onWifiEvent(arduino_event_id_t event, arduino_event_info_t info) {
    WifiDiagEvent kind;
    switch (event) {
        case ARDUINO_EVENT_WIFI_STA_START: kind = WIFI_DIAG_STARTED; break;
        case ARDUINO_EVENT_WIFI_STA_CONNECTED: kind = WIFI_DIAG_AP_CONNECTED; break;
        case ARDUINO_EVENT_WIFI_STA_GOT_IP: kind = WIFI_DIAG_GOT_IP; break;
        case ARDUINO_EVENT_WIFI_STA_DISCONNECTED: kind = WIFI_DIAG_DISCONNECTED; break;
        case ARDUINO_EVENT_WIFI_STA_LOST_IP: kind = WIFI_DIAG_LOST_IP; break;
        case ARDUINO_EVENT_WIFI_STA_STOP: kind = WIFI_DIAG_STOPPED; break;
        default: return;
    }
    const uint32_t now = millis();
    char ip[16] = "";
    if (kind == WIFI_DIAG_GOT_IP)
        snprintf(ip, sizeof(ip), "%s", IPAddress(info.got_ip.ip_info.ip.addr).toString().c_str());
    // The Arduino event task only records diagnostics. No socket, reconnect,
    // NVS or credential operations run here. netlog_add is thread-safe.
    portENTER_CRITICAL(&mux);
    status.lastEvent = kind;
    status.lastEventMs = now;
    if (kind == WIFI_DIAG_AP_CONNECTED) {
        status.apConnected = true;
        status.channel = info.wifi_sta_connected.channel;
        status.associated = false;
        status.ip[0] = '\0';
        status.error[0] = '\0';
    } else if (kind == WIFI_DIAG_GOT_IP) {
        status.apConnected = true;
        status.associated = true;
        snprintf(status.ip, sizeof(status.ip), "%s", ip);
        status.error[0] = '\0';
    } else if (kind == WIFI_DIAG_DISCONNECTED) {
        status.apConnected = false;
        status.associated = false;
        status.ip[0] = '\0';
        status.disconnectReason = info.wifi_sta_disconnected.reason;
        status.disconnectAtMs = now;
        ++status.disconnectCount;
        snprintf(status.error, sizeof(status.error), "Wi-Fi disconnected: %u %s",
                 (unsigned)status.disconnectReason, wifi_disconnect_reason_name(status.disconnectReason));
    } else if (kind == WIFI_DIAG_LOST_IP || kind == WIFI_DIAG_STOPPED) {
        status.associated = false;
        status.ip[0] = '\0';
        if (kind == WIFI_DIAG_STOPPED) status.apConnected = false;
        if (kind == WIFI_DIAG_LOST_IP)
            snprintf(status.error, sizeof(status.error), "Wi-Fi lost IP address");
    }
    const uint32_t count = status.disconnectCount;
    portEXIT_CRITICAL(&mux);

    if (kind == WIFI_DIAG_DISCONNECTED) {
        // Preserve counts/latest reason on EVERY event; coalesce repeated
        // identical failures so the 40-entry RTC log retains useful history.
        static bool logged = false;
        static uint16_t previousReason = 0;
        static uint32_t loggedAt = 0;
        const uint16_t reason = info.wifi_sta_disconnected.reason;
        if (!logged || reason != previousReason || now - loggedAt >= 30000UL) {
            netlog_add("wifi down r=%u %s n=%lu", (unsigned)reason,
                       wifi_disconnect_reason_name(reason), (unsigned long)count);
            logged = true;
            previousReason = reason;
            loggedAt = now;
        }
    } else if (kind == WIFI_DIAG_AP_CONNECTED) {
        netlog_add("wifi AP connected ch=%u; waiting IP", (unsigned)info.wifi_sta_connected.channel);
    } else if (kind == WIFI_DIAG_GOT_IP) {
        netlog_add("wifi got IP %s", ip);
    } else {
        netlog_add("wifi %s", wifi_event_name(kind));
    }
}

void refreshStatus() {
    const int driverStatus = WiFi.status();
    const bool hasIp = driverStatus == WL_CONNECTED;
    const int rssi = hasIp ? WiFi.RSSI() : 0;
    char ip[16] = "";
    if (hasIp) snprintf(ip, sizeof(ip), "%s", WiFi.localIP().toString().c_str());
    portENTER_CRITICAL(&mux);
    status.configured = config.ssid[0];
    status.associated = hasIp;
    status.driverStatus = driverStatus;
    status.rssi = rssi;
    snprintf(status.ssid, sizeof(status.ssid), "%s", config.ssid);
    snprintf(status.ip, sizeof(status.ip), "%s", ip);
    // Event history is updated by the event task, not overwritten by polling.
    portEXIT_CRITICAL(&mux);
}

void associate() {
    lastAssociation = millis();
    if (!config.ssid[0]) { WiFi.mode(WIFI_OFF); return; }
    portENTER_CRITICAL(&mux);
    const uint32_t attempt = ++status.attempts;
    status.lastEvent = WIFI_DIAG_CONNECTING;
    status.lastEventMs = lastAssociation;
    portEXIT_CRITICAL(&mux);
    netlog_add("wifi join attempt %lu", (unsigned long)attempt);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    const int result = WiFi.begin(config.ssid, config.password);
    netlog_add("wifi begin status=%d", result);
}

bool wifiDue() {
    return wifi_retry_due(config.ssid[0], wifiAttempted, lastWifiAttempt,
                          millis(), WIFI_RETRY_MS);
}

bool connectWifi() {
    wifiAttempted = true;
    lastWifiAttempt = millis();
    const uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_ASSOC_TIMEOUT_MS) {
        esp_task_wdt_reset();
        delay(50);
    }
    if (WiFi.status() != WL_CONNECTED) {
        const WifiStatus diag = network_wifi_status();
        if (diag.apConnected) {
            setError("IP/DHCP timeout after AP connection; using GSM");
        } else if (!diag.disconnectCount ||
                   uint32_t(diag.disconnectAtMs - lastAssociation) > uint32_t(millis() - lastAssociation)) {
            setError("Wi-Fi connection timeout; using GSM");
        }
        // Keep a recent driver's reason in `error`, rather than replacing it
        // with the generic connection timeout.
        netlog_add("wifi timeout AP=%d status=%d; GSM fallback",
                   diag.apConnected ? 1 : 0, (int)WiFi.status());
        return false;
    }
    // Full certificate and hostname verification needs a real clock. Never
    // disable verification when NTP is unavailable: fall back to GSM instead.
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    const uint32_t clockStart = millis();
    while (time(nullptr) < 1704067200 && millis() - clockStart < WIFI_CLOCK_TIMEOUT_MS) {
        esp_task_wdt_reset();
        delay(50);
    }
    if (time(nullptr) < 1704067200) {
        setError("Clock unavailable for Wi-Fi TLS; using GSM");
        return false;
    }
    tls.setCACert(ROOT_CA_PEM);
    tls.setCertificate(CLIENT_CERT_PEM);
    tls.setPrivateKey(CLIENT_KEY_PEM);
    tls.setHandshakeTimeout(15);
    tls.setTimeout(15); // WiFiClientSecure takes seconds.
    esp_task_wdt_reset();
    if (!mqtt.connect(MQTT_CLIENT_ID)) {
        tls.stop();
        setError("Wi-Fi AWS MQTT/TLS connection failed; using GSM");
        netlog_add("wifi mqtt connect failed: %d", (int)mqtt.lastError());
        return false;
    }
    if (!mqtt.subscribe(MQTT_TOPIC_SUB, MQTT_QOS)) {
        mqtt.disconnect();
        tls.stop();
        setError("Wi-Fi command subscription failed; using GSM");
        return false;
    }
    activeLink.store(Link::WIFI);
    connected.store(true);
    setError("");
    netlog_add("wifi mqtt connected");
    return true;
}
} // namespace

void network_init() {
    Preferences prefs;
    if (prefs.begin("wifi", true)) {
        if (prefs.getBytesLength("config") == sizeof(config))
            prefs.getBytes("config", &config, sizeof(config));
        prefs.end();
    }
    config.ssid[32] = '\0';
    config.password[63] = '\0';
    if (!wifi_credentials_valid(config.ssid, config.password)) config = WifiConfig{};
    status.configured = config.ssid[0];
    snprintf(status.ssid, sizeof(status.ssid), "%s", config.ssid);
}

void network_begin() {
    WiFi.onEvent(onWifiEvent);
    WiFi.persistent(false); // Credentials are stored once in our own NVS blob.
    WiFi.setAutoReconnect(true);
    mqtt.begin(MQTT_BROKER_HOST, MQTT_BROKER_PORT, tls);
    mqtt.setOptions(MQTT_KEEPALIVE_S, true, WIFI_MQTT_TIMEOUT_MS);
    mqtt.onMessageAdvanced(+[](MQTTClient*, char* topic, char* bytes, int length) {
        if (!callback || length < 0 || length > MQTT_RX_PAYLOAD_MAX) return;
        // Library buffers are not guaranteed to end in a NUL. Callbacks only
        // enqueue commands / collect OTA blocks, never re-enter the client.
        char payload[MQTT_RX_PAYLOAD_MAX + 1];
        memcpy(payload, bytes, length);
        payload[length] = '\0';
        callback(topic, payload);
    });
    started = true;
    associate();
    refreshStatus();
}

bool network_configure_wifi(const char* ssid, const char* password, bool clear,
                            char* error, size_t errorLen) {
    if (!clear && !wifi_credentials_valid(ssid, password)) {
        snprintf(error, errorLen, "SSID: 1-32 bytes; password: 8-63 bytes or empty for open Wi-Fi");
        return false;
    }
    WifiConfig next{};
    if (!clear) {
        snprintf(next.ssid, sizeof(next.ssid), "%s", ssid);
        snprintf(next.password, sizeof(next.password), "%s", password);
    }
    Preferences prefs;
    if (!prefs.begin("wifi", false)) {
        snprintf(error, errorLen, "Cannot open Wi-Fi settings");
        return false;
    }
    // One blob keeps SSID/password together across an interrupted write.
    const bool saved = prefs.putBytes("config", &next, sizeof(next)) == sizeof(next);
    prefs.end();
    if (!saved) { snprintf(error, errorLen, "Cannot save Wi-Fi settings"); return false; }
    portENTER_CRITICAL(&mux);
    pendingConfig = next;
    configPending = true;
    portEXIT_CRITICAL(&mux);
    return true;
}

WifiStatus network_wifi_status() {
    portENTER_CRITICAL(&mux);
    const WifiStatus copy = status;
    portEXIT_CRITICAL(&mux);
    return copy;
}
const char* network_transport_name() {
    if (!connected.load()) return "offline";
    return network_using_wifi() ? "wifi" : "gsm";
}
bool network_using_wifi() { return activeLink.load() == Link::WIFI; }
bool network_is_connected() { return connected.load(); }
void network_set_callback(at_mqtt_message_cb cb) {
    callback = cb;
    at_mqtt_set_callback(cb);
}

void network_poll() {
    WifiConfig next{};
    portENTER_CRITICAL(&mux);
    const bool changed = configPending;
    if (changed) { next = pendingConfig; configPending = false; }
    portEXIT_CRITICAL(&mux);
    if (changed) {
        if (network_using_wifi()) network_disconnect();
        WiFi.disconnect(false, true);
        config = next;
        wifiAttempted = false;
        setError("");
        associate();
    }
    if (started && config.ssid[0] && WiFi.status() != WL_CONNECTED &&
        millis() - lastAssociation >= WIFI_ASSOC_RETRY_MS) associate();
    if (network_using_wifi()) {
        if (WiFi.status() == WL_CONNECTED) mqtt.loop();
        const bool up = WiFi.status() == WL_CONNECTED && mqtt.connected();
        if (connected.load() && !up) {
            tls.stop();
            netlog_add("wifi mqtt disconnected");
            // A previously working session gets one immediate reconnect try.
            wifiAttempted = false;
        }
        connected.store(up);
    } else {
        at_mqtt_poll();
        connected.store(at_mqtt_is_connected());
    }
    refreshStatus();
}

bool network_prefer_wifi_now() {
    return !network_using_wifi() && WiFi.status() == WL_CONNECTED && wifiDue();
}

bool network_connect(bool& modemInitialised) {
    if (network_is_connected()) return true;
    if (wifiDue()) {
        // Both transports use the SAME AWS identity. Close the old modem
        // session before Wi-Fi connects; never run both MQTT sessions together.
        if (modemInitialised) at_mqtt_disconnect();
        if (connectWifi()) { refreshStatus(); return true; }
    }
    activeLink.store(Link::GSM);
    bool ready = modemInitialised || gsm_modem_init();
    modemInitialised = ready;
    if (ready) ready = at_mqtt_connect() && at_mqtt_subscribe();
    connected.store(ready);
    if (!ready) {
        if (at_mqtt_is_connected()) at_mqtt_disconnect();
        modemInitialised = false;
    }
    refreshStatus();
    return ready;
}

void network_disconnect() {
    connected.store(false);
    if (network_using_wifi()) { mqtt.disconnect(); tls.stop(); }
    else at_mqtt_disconnect();
}
bool network_publish(const char* payload) { return network_publish_to(MQTT_TOPIC_PUB, payload); }
bool network_publish_to(const char* topic, const char* payload) {
    if (!connected.load()) return false;
    const bool ok = network_using_wifi() ? mqtt.publish(topic, payload, false, MQTT_QOS)
                                         : at_mqtt_publish_to(topic, payload);
    connected.store(network_using_wifi() ? mqtt.connected() && WiFi.status() == WL_CONNECTED
                                         : at_mqtt_is_connected());
    return ok;
}
bool network_subscribe() { return network_subscribe_topic(MQTT_TOPIC_SUB); }
bool network_subscribe_topic(const char* topic) {
    return network_using_wifi() ? mqtt.subscribe(topic, MQTT_QOS) : at_mqtt_subscribe_topic(topic);
}
bool network_unsubscribe_topic(const char* topic) {
    return network_using_wifi() ? mqtt.unsubscribe(topic) : at_mqtt_unsubscribe_topic(topic);
}
bool network_sync_time() {
    return network_using_wifi() ? time_service_sync_from_system() : time_service_sync_from_modem();
}
