#pragma once
#include <stdint.h>

// Wi-Fi attempts have a cooldown even when the AP is reachable but AWS is not.
// This prevents a bad AP from repeatedly interrupting a working GSM session.
bool wifi_retry_due(bool configured, bool attempted, uint32_t lastAttempt,
                    uint32_t now, uint32_t retryMs);
bool wifi_credentials_valid(const char* ssid, const char* password);

enum WifiDiagEvent : uint8_t {
    WIFI_DIAG_NONE, WIFI_DIAG_CONNECTING, WIFI_DIAG_STARTED, WIFI_DIAG_AP_CONNECTED,
    WIFI_DIAG_GOT_IP, WIFI_DIAG_DISCONNECTED, WIFI_DIAG_LOST_IP, WIFI_DIAG_STOPPED,
};
const char* wifi_event_name(WifiDiagEvent event);
const char* wifi_disconnect_reason_name(uint16_t reason);
