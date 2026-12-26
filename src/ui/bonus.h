#pragma once
// "Bonus content" in the main menu: starts the Epilogue from the base game (see bonus.cpp).
void InstallBonusMenu();
// Shortcut to the Epilogue's list of saves (unsealed.ini [Menu] EpilogueSaves; for development, not in the template on purpose).
void MenuShortcutTick();              // every frame
void MenuShortcutArm(bool epilogue);  // a game was entered: back in the menu, open the list again if it was the Epilogue
void InstallOutfits();                // unsealed.ini [Extras] UnlockOutfits
void InstallArtworks();               // unsealed.ini [Extras] UnlockArtworks
