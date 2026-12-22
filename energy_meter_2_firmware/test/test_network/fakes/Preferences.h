#pragma once
#include "Arduino.h"
struct Preferences {
    bool begin(const char*, bool) { return true; }
    size_t getBytesLength(const char*) { return fake::saved.size(); }
    size_t getBytes(const char*, void* p, size_t n) {
        assert(n == fake::saved.size()); memcpy(p, fake::saved.data(), n); return n;
    }
    size_t putBytes(const char*, const void* p, size_t n) {
        if (!fake::saveOk) return 0;
        const auto* bytes = static_cast<const uint8_t*>(p);
        fake::saved.assign(bytes, bytes + n); return n;
    }
    void end() {}
};
