#include "network_core.h"
#include <string.h>

bool wifi_retry_due(bool configured, bool attempted, uint32_t lastAttempt,
                    uint32_t now, uint32_t retryMs) {
    return configured && (!attempted || uint32_t(now - lastAttempt) >= retryMs);
}

bool wifi_credentials_valid(const char* ssid, const char* password) {
    if (!ssid || !password) return false;
    const size_t s = strlen(ssid), p = strlen(password);
    // Personal WPA/WPA2 passphrase or explicitly configured open network.
    return s > 0 && s <= 32 && (p == 0 || (p >= 8 && p <= 63));
}
