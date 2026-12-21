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
    snprintf(status.error, sizeof(status.error), "%s", message);
    portEXIT_CRITICAL(&mux);
}

void refreshStatus() {
    WifiStatus next{};
    next.configured = config.ssid[0];
    next.associated = WiFi.status() == WL_CONNECTED;
    snprintf(next.ssid, sizeof(next.ssid), "%s", config.ssid);
    if (next.associated) {
        next.rssi = WiFi.RSSI();
        snprintf(next.ip, sizeof(next.ip), "%s", WiFi.localIP().toString().c_str());
    }
    portENTER_CRITICAL(&mux);
    memcpy(next.error, status.error, sizeof(next.error));
    status = next;
    portEXIT_CRITICAL(&mux);
}

void associate() {
    lastAssociation = millis();
    if (!config.ssid[0]) { WiFi.mode(WIFI_OFF); return; }
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.begin(config.ssid, config.password);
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
        setError("Wi-Fi association failed; using GSM");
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
