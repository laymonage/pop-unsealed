#pragma once
// Diagnostics: logs unknown class ids at CreateObject, keeps a ring of recently created
// objects, and logs access violations with that ring (first-chance, limited count).
void InstallDiag();
