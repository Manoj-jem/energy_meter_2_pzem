#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include <cassert>

using String = std::string;
using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))

namespace fake {
inline uint32_t now = 0;
inline bool ap = true, wifi = false, wifiMqtt = false, gsm = false;
inline bool dhcp = true;
inline uint16_t disconnectReason = 201;
inline bool wifiConnectOk = true, wifiSubscribeOk = true, publishOk = true;
inline bool gsmInitOk = true, gsmSubscribeOk = true, saveOk = true;
inline bool caSet = false, certSet = false, keySet = false;
inline int gsmInits = 0, wifiConnects = 0, gsmDisconnects = 0, publishQos = -1;
inline std::string lastSsid, lastPassword, lastTopic, lastPayload;
inline std::vector<uint8_t> saved;
}
inline uint32_t millis() { return fake::now; }
inline void delay(uint32_t ms) { fake::now += ms; }
inline void configTime(long, int, const char*, const char*) {}
