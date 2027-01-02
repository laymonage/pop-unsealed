#pragma once
#include <cstdint>
void InstallControllerView();         // [Controller] ControllerView
void ShowControllerView(void* page);  // the page Controls > Xbox 360 Controller has been opened
// For the hook of NameMapFind: the text found for the key {domain, id}, or, with the picture of the PlayStation controller, "PlayStation Controller"
// in the place of "Xbox 360 Controller"
void* ControllerMenuText(const uint32_t* key, void* entry);
