#pragma once
#include <cstdint>

// Line log next to the game exe: unsealed.log (flushed per line, thread-safe). The previous sessions' logs are
// kept in unsealed_logs\ (unsealed.1.log = last session ... .9.log), which also holds crash dumps (diag.cpp).
void LogOpen();
const char* LogDir();  // "<game dir>\unsealed_logs", created on demand
void Log(const char* fmt, ...);
