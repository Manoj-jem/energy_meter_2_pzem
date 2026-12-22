#pragma once
#include "Arduino.h"
#include <stdarg.h>
namespace fake { inline std::vector<std::string> logs; }
inline void netlog_add(const char* fmt, ...) {
    char line[54]; // Match the real RTC log's text capacity.
    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    fake::logs.emplace_back(line);
}
