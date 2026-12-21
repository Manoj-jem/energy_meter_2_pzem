#pragma once
#include <stdint.h>

// Wi-Fi attempts have a cooldown even when the AP is reachable but AWS is not.
// This prevents a bad AP from repeatedly interrupting a working GSM session.
bool wifi_retry_due(bool configured, bool attempted, uint32_t lastAttempt,
                    uint32_t now, uint32_t retryMs);
bool wifi_credentials_valid(const char* ssid, const char* password);
