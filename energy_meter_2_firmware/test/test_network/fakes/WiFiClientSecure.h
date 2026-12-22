#pragma once
#include "Arduino.h"
struct WiFiClientSecure {
    void setCACert(const char* s) { fake::caSet = s && *s; }
    void setCertificate(const char* s) { fake::certSet = s && *s; }
    void setPrivateKey(const char* s) { fake::keySet = s && *s; }
    void setHandshakeTimeout(unsigned long) {}
    void setTimeout(uint32_t) {}
    void stop() { fake::wifiMqtt = false; }
};
