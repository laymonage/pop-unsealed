#pragma once
void InstallButtonIcons();
void UpdateButtonPrompts();  // every frame, after UpdateLastDevice: the pictures follow the device
// The picture of the whole controller in the folder of ButtonIcons: controller.png (places of the labels as on the Xbox), controller_ps.png (as on the PS3).
// With both, controller.png counts. kNone: no file, or it cannot be read. Loads the file, so not before the game loads its own.
enum class ControllerPicture { kNone, kXbox, kPlayStation };
ControllerPicture PackController();
