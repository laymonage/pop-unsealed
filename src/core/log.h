#pragma once
#include <cstdint>

// Line log in the game folder: unsealed\logs\unsealed.log (flushed per line, thread-safe). The previous sessions' logs are
// kept beside it (unsealed.1.log = last session ... .9.log), and so are crash dumps (diag.cpp).
void LogOpen();
const char* LogDir();  // "<game dir>\unsealed\logs", created on demand
void Log(const char* fmt, ...);
