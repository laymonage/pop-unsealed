#pragma once
#include <cstdint>

// Line log next to the game exe: repop_dlc.log (flushed per line, thread-safe).
void LogOpen();
void Log(const char* fmt, ...);
