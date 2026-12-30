#pragma once
#include <cstdint>

// Line log in the game folder: unsealed\logs\unsealed.log (flushed per line, thread-safe). The previous sessions' logs are
// kept beside it (unsealed.1.log = last session ... .9.log), and so are crash dumps (diag.cpp).
// unsealed.ini [Troubleshooting] Log=0 leaves only the first line, a note that logging is off, and crashes.
void LogOpen();
const char* LogDir();  // "<game dir>\unsealed\logs", created on demand
void Log(const char* fmt, ...);
void LogCrash(bool begin);  // between begin and end everything is written, also with Log=0
