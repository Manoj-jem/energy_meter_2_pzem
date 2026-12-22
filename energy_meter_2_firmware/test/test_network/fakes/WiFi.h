#pragma once
#include "Arduino.h"
constexpr int WL_CONNECTED = 3, WIFI_OFF = 0, WIFI_STA = 1;
enum arduino_event_id_t {
    ARDUINO_EVENT_WIFI_STA_START, ARDUINO_EVENT_WIFI_STA_CONNECTED,
    ARDUINO_EVENT_WIFI_STA_GOT_IP, ARDUINO_EVENT_WIFI_STA_DISCONNECTED,
    ARDUINO_EVENT_WIFI_STA_LOST_IP, ARDUINO_EVENT_WIFI_STA_STOP,
};
struct arduino_event_info_t {
    struct { uint8_t channel; } wifi_sta_connected{};
    struct { uint16_t reason; } wifi_sta_disconnected{};
    struct { struct { struct { uint32_t addr; } ip; } ip_info; } got_ip{};
};
namespace fake {
inline void (*wifiCallback)(arduino_event_id_t, arduino_event_info_t) = nullptr;
inline void emitWifi(arduino_event_id_t event, uint16_t reason = 0) {
    arduino_event_info_t info{};
    info.wifi_sta_connected.channel = 6;
    info.wifi_sta_disconnected.reason = reason;
    if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) wifi = true;
    if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED || event == ARDUINO_EVENT_WIFI_STA_LOST_IP ||
        event == ARDUINO_EVENT_WIFI_STA_STOP || event == ARDUINO_EVENT_WIFI_STA_CONNECTED) wifi = false;
    if (wifiCallback) wifiCallback(event, info);
}
}
struct IPAddress {
    explicit IPAddress(uint32_t) {}
    String toString() const { return "192.0.2.16"; }
};
struct FakeIP { String toString() const { return "192.0.2.16"; } };
struct FakeWiFi {
    void onEvent(void (*cb)(arduino_event_id_t, arduino_event_info_t)) { fake::wifiCallback = cb; }
    void persistent(bool) {}
    void setAutoReconnect(bool) {}
    void setSleep(bool) {}
    void mode(int m) {
        if (m == WIFI_OFF) fake::emitWifi(ARDUINO_EVENT_WIFI_STA_STOP);
        else fake::emitWifi(ARDUINO_EVENT_WIFI_STA_START);
    }
    int begin(const char* s, const char* p) {
        fake::lastSsid = s; fake::lastPassword = p;
        if (fake::ap) {
            fake::emitWifi(ARDUINO_EVENT_WIFI_STA_CONNECTED);
            if (fake::dhcp) fake::emitWifi(ARDUINO_EVENT_WIFI_STA_GOT_IP);
        } else fake::emitWifi(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, fake::disconnectReason);
        return status();
    }
    int status() { return fake::wifi && fake::ap ? WL_CONNECTED : 0; }
    int RSSI() { return -55; }
    FakeIP localIP() { return {}; }
    void disconnect(bool, bool) { fake::emitWifi(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, 8); }
};
inline FakeWiFi WiFi;
