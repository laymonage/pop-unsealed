#pragma once
// Diagnostics: logs unknown class ids at CreateObject, keeps a ring of recently created
// objects, and logs access violations with that ring (first-chance, limited count).
void InstallDiag();
// Free address space of the process (the exe is not large-address-aware: 2 GB), in MB: total free and the largest free block.
void LogAddressSpace(const char* tag);
