#include "network.h"
#include "config.h"
#include "MQTT.h"
#include "WiFi.h"
#include "netlog.h"
#include <iostream>

bool gsm_modem_init() { ++fake::gsmInits; return fake::gsmInitOk; }
bool at_mqtt_connect() { assert(!fake::wifiMqtt); fake::gsm = true; return true; }
bool at_mqtt_subscribe() { return fake::gsmSubscribeOk; }
bool at_mqtt_subscribe_topic(const char*) { return true; }
bool at_mqtt_unsubscribe_topic(const char*) { return true; }
bool at_mqtt_publish_to(const char*, const char*) { return fake::gsm; }
void at_mqtt_poll() {}
bool at_mqtt_is_connected() { return fake::gsm; }
void at_mqtt_disconnect() { ++fake::gsmDisconnects; fake::gsm = false; }
void at_mqtt_set_callback(at_mqtt_message_cb) {}

void configure() {
    char error[128];
    assert(network_configure_wifi("site", "password", false, error, sizeof(error)));
    network_poll();
}

int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string scenario = argv[1];
    network_init();
    network_begin();
    bool modem = false;
    if (scenario == "gsm_only") {
        assert(network_connect(modem));
        assert(fake::gsmInits == 1 && fake::wifiConnects == 0);
        assert(std::string(network_transport_name()) == "gsm");
    } else if (scenario == "wifi_preferred") {
        configure();
        assert(network_connect(modem));
        assert(fake::gsmInits == 0 && network_using_wifi());
        assert(network_publish("reading"));
        assert(fake::publishQos == 1 && fake::lastTopic == MQTT_TOPIC_PUB);
        fake::publishOk = false;
        assert(!network_publish("unacknowledged"));
        assert(network_wifi_status().associated);
    } else if (scenario == "missing_ap") {
        fake::ap = false;
        configure();
        assert(network_connect(modem));
        assert(fake::now >= WIFI_ASSOC_TIMEOUT_MS);
        assert(!network_using_wifi() && fake::wifiConnects == 0);
    } else if (scenario == "mqtt_failure_and_failback") {
        configure();
        fake::wifiConnectOk = false;
        assert(network_connect(modem));
        assert(!network_using_wifi() && fake::gsm);
        assert(!network_prefer_wifi_now());
        fake::now += WIFI_RETRY_MS;
        fake::wifiConnectOk = true;
        assert(network_prefer_wifi_now());
        network_disconnect();
        assert(network_connect(modem));
        assert(network_using_wifi() && !fake::gsm);
    } else if (scenario == "wifi_subscription_failure") {
        configure();
        fake::wifiSubscribeOk = false;
        assert(network_connect(modem));
        assert(fake::gsm && !fake::wifiMqtt && !network_using_wifi());
    } else if (scenario == "gsm_subscription_failure") {
        fake::gsmSubscribeOk = false;
        assert(!network_connect(modem));
        network_poll();
        assert(!network_is_connected() && !fake::gsm);
    } else if (scenario == "wifi_loss") {
        configure();
        assert(network_connect(modem));
        fake::ap = false;
        network_poll();
        assert(!network_is_connected());
        assert(network_connect(modem));
        assert(fake::gsm && !fake::wifiMqtt);
    } else if (scenario == "clear_and_save_failure") {
        configure();
        assert(network_connect(modem));
        char error[128];
        fake::saveOk = false;
        assert(!network_configure_wifi("new", "newpassword", false, error, sizeof(error)));
        network_poll();
        assert(fake::lastSsid == "site");
        fake::saveOk = true;
        assert(network_configure_wifi("", "", true, error, sizeof(error)));
        network_poll();
        assert(!network_wifi_status().configured);
        assert(network_connect(modem) && !network_using_wifi());
    } else if (scenario == "wifi_auth_diagnostics") {
        fake::ap = false;
        fake::disconnectReason = 202;
        configure();
        assert(network_connect(modem));
        const auto diag = network_wifi_status();
        assert(diag.disconnectReason == 202 && !diag.apConnected && !diag.associated);
        assert(diag.attempts == 1);
        assert(std::string(diag.error).find("AUTH_FAIL") != std::string::npos);
        bool logged = false;
        for (const auto& line : fake::logs) {
            if (line.find("wifi down r=202 AUTH_FAIL") != std::string::npos) logged = true;
            assert(line.find("password") == std::string::npos);
        }
        assert(logged);
    } else if (scenario == "wifi_dhcp_diagnostics") {
        fake::dhcp = false;
        configure();
        assert(network_connect(modem));
        const auto diag = network_wifi_status();
        assert(diag.apConnected && !diag.associated && !diag.ip[0]);
        assert(diag.lastEvent == WIFI_DIAG_AP_CONNECTED && diag.channel == 6);
        assert(std::string(diag.error).find("IP/DHCP timeout") != std::string::npos);
        assert(!network_using_wifi());
        fake::emitWifi(ARDUINO_EVENT_WIFI_STA_GOT_IP);
        network_poll();
        assert(network_wifi_status().associated && !network_wifi_status().error[0]);
        assert(network_wifi_status().lastEvent == WIFI_DIAG_GOT_IP);
        fake::emitWifi(ARDUINO_EVENT_WIFI_STA_LOST_IP);
        network_poll();
        assert(!network_wifi_status().associated && network_wifi_status().apConnected);
        assert(network_wifi_status().lastEvent == WIFI_DIAG_LOST_IP);
    } else if (scenario == "wifi_diagnostic_rate_limit") {
        configure();
        fake::emitWifi(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, 201);
        const auto before = network_wifi_status().disconnectCount;
        const size_t logged = fake::logs.size();
        for (int i = 0; i < 20; ++i) fake::emitWifi(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, 201);
        assert(network_wifi_status().disconnectCount == before + 20);
        assert(fake::logs.size() == logged);
        fake::now += 30000;
        fake::emitWifi(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, 201);
        assert(fake::logs.size() == logged + 1);
        fake::emitWifi(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, 254);
        assert(fake::logs.size() == logged + 2);
        assert(network_wifi_status().disconnectReason == 254);
        assert(std::string(network_wifi_status().error).find("254 UNKNOWN") != std::string::npos);
        fake::emitWifi(ARDUINO_EVENT_WIFI_STA_CONNECTED);
        fake::emitWifi(ARDUINO_EVENT_WIFI_STA_GOT_IP);
        network_poll();
        const auto recovered = network_wifi_status();
        assert(recovered.associated && !recovered.error[0]);
        // Preserve the previous failure as history, even after reconnect/poll.
        assert(recovered.disconnectReason == 254 && recovered.disconnectCount == before + 22);
    } else if (scenario == "callback_bounds") {
        configure();
        assert(network_connect(modem));
        network_set_callback(+[](const char* topic, const char* payload) {
            fake::lastTopic = topic; fake::lastPayload = payload;
        });
        char topic[] = "energy-meter-16/cmd";
        char payload[] = {'o', 'k'}; // Deliberately lacks a terminating NUL.
        fake::received(nullptr, topic, payload, 2);
        assert(fake::lastPayload == "ok");
        fake::received(nullptr, topic, payload, MQTT_RX_PAYLOAD_MAX + 1);
        assert(fake::lastPayload == "ok");
    } else {
        assert(false && "Unknown scenario");
    }
    std::cout << scenario << ": PASS\n";
}
