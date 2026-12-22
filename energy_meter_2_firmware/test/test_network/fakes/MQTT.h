#pragma once
#include "WiFiClientSecure.h"
class MQTTClient;
namespace fake {
inline void (*received)(MQTTClient*, char*, char*, int) = nullptr;
}
struct MQTTClient {
    MQTTClient(int, int) {}
    void begin(const char*, int, WiFiClientSecure&) {}
    void setOptions(int, bool, int) {}
    void onMessageAdvanced(void (*cb)(MQTTClient*, char*, char*, int)) { fake::received = cb; }
    bool connect(const char*) {
        assert(!fake::gsm); // A transport switch must close the old MQTT session.
        assert(fake::caSet && fake::certSet && fake::keySet);
        ++fake::wifiConnects;
        fake::wifiMqtt = fake::wifiConnectOk;
        return fake::wifiMqtt;
    }
    bool subscribe(const char*, int) { return fake::wifiSubscribeOk; }
    bool unsubscribe(const char*) { return true; }
    bool disconnect() { fake::wifiMqtt = false; return true; }
    bool connected() { return fake::wifiMqtt; }
    bool loop() { return fake::wifiMqtt; }
    int lastError() { return -1; }
    bool publish(const char* topic, const char* payload, bool retained, int qos) {
        assert(!retained);
        fake::lastTopic = topic; fake::lastPayload = payload; fake::publishQos = qos;
        return fake::publishOk;
    }
};
