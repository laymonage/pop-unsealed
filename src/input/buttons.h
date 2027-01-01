#pragma once
void InstallButtonIcons();
// The picture of the whole controller in the folder of ButtonIcons: controller.png (places of the labels as on the Xbox), controller_ps.png (as on the PS3)
enum class ControllerPicture { kNone, kXbox, kPlayStation };
ControllerPicture PackController();
