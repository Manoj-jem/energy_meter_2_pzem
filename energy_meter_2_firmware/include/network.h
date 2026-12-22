#pragma once
#include "at_mqtt.h"
#include "network_core.h"

struct WifiStatus {
    bool configured;
    bool associated; // Compatibility: true means an IP address is available.
    bool apConnected; // Separate L2 association from DHCP/IP readiness.
    int rssi;
    int driverStatus;
    uint8_t channel;
    WifiDiagEvent lastEvent;
    uint32_t lastEventMs;
    uint32_t attempts;
    uint32_t disconnectCount;
    uint16_t disconnectReason;
    uint32_t disconnectAtMs;
    char ssid[33];
    char ip[16];
    char error[64];
};

// init/config/status may be called from setup or the metering task. All
// sockets, WiFi APIs and modem operations belong exclusively to networkTask.
void network_init();
void network_begin();
bool network_configure_wifi(const char* ssid, const char* password, bool clear,
                            char* error, size_t errorLen);
WifiStatus network_wifi_status();
const char* network_transport_name();
bool network_using_wifi();
bool network_is_connected();
void network_set_callback(at_mqtt_message_cb cb);
void network_poll();
bool network_prefer_wifi_now();
bool network_connect(bool& modemInitialised);
void network_disconnect();
bool network_publish(const char* payload);
bool network_publish_to(const char* topic, const char* payload);
bool network_subscribe();
bool network_subscribe_topic(const char* topic);
bool network_unsubscribe_topic(const char* topic);
bool network_sync_time();
