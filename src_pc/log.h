#pragma once
#include <cstdint>

// Line log next to the game exe: repop_dlc.log (flushed per line, thread-safe). The previous sessions' logs are
// kept in repop_logs\ (repop_dlc.1.log = last session ... .9.log), which also holds crash dumps (diag.cpp).
void LogOpen();
const char* LogDir();  // "<game dir>\repop_logs", created on demand
void Log(const char* fmt, ...);
