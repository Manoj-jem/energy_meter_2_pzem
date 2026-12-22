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

const char* wifi_event_name(WifiDiagEvent event) {
    switch (event) {
        case WIFI_DIAG_NONE: return "none";
        case WIFI_DIAG_CONNECTING: return "connecting";
        case WIFI_DIAG_STARTED: return "sta_started";
        case WIFI_DIAG_AP_CONNECTED: return "ap_connected_waiting_ip";
        case WIFI_DIAG_GOT_IP: return "got_ip";
        case WIFI_DIAG_DISCONNECTED: return "disconnected";
        case WIFI_DIAG_LOST_IP: return "lost_ip";
        case WIFI_DIAG_STOPPED: return "sta_stopped";
        default: return "unknown";
    }
}

const char* wifi_disconnect_reason_name(uint16_t reason) {
    // ESP-IDF 4.4 wifi_err_reason_t. Preserve unknown numeric codes in status;
    // a reason describes the driver event, not a definitive root cause.
    switch (reason) {
        case 0: return "NONE";
        case 1: return "UNSPECIFIED";
        case 2: return "AUTH_EXPIRE";
        case 3: return "AUTH_LEAVE";
        case 4: return "ASSOC_EXPIRE";
        case 5: return "ASSOC_TOOMANY";
        case 6: return "NOT_AUTHED";
        case 7: return "NOT_ASSOCED";
        case 8: return "ASSOC_LEAVE";
        case 9: return "ASSOC_NOT_AUTHED";
        case 10: return "DISASSOC_PWRCAP_BAD";
        case 11: return "DISASSOC_SUPCHAN_BAD";
        case 12: return "BSS_TRANSITION_DISASSOC";
        case 13: return "IE_INVALID";
        case 14: return "MIC_FAILURE";
        case 15: return "4WAY_HANDSHAKE_TIMEOUT";
        case 16: return "GROUP_KEY_UPDATE_TIMEOUT";
        case 17: return "IE_IN_4WAY_DIFFERS";
        case 18: return "GROUP_CIPHER_INVALID";
        case 19: return "PAIRWISE_CIPHER_INVALID";
        case 20: return "AKMP_INVALID";
        case 21: return "UNSUPP_RSN_IE_VERSION";
        case 22: return "INVALID_RSN_IE_CAP";
        case 23: return "802_1X_AUTH_FAILED";
        case 24: return "CIPHER_SUITE_REJECTED";
        case 200: return "BEACON_TIMEOUT";
        case 201: return "NO_AP_FOUND";
        case 202: return "AUTH_FAIL";
        case 203: return "ASSOC_FAIL";
        case 204: return "HANDSHAKE_TIMEOUT";
        case 205: return "CONNECTION_FAIL";
        case 206: return "AP_TSF_RESET";
        case 207: return "ROAMING";
        case 208: return "ASSOC_COMEBACK_TIME_TOO_LONG";
        case 209: return "SA_QUERY_TIMEOUT";
        default: return "UNKNOWN";
    }
}
