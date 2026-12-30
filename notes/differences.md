# Deliberate differences from the Xbox 360 game

The port follows the title update (TU). This file lists places where we knowingly chose something else, so that they can be checked again.
Only for the Epilogue and what the TU changes for it: other additions and settings (menu, window, extras) belong in `config.md`.

## Skins

The TU unlocks the two prototype skins (`aa308000`, `ae5a8004`) for everybody who has the Epilogue installed, and writes that into the profile. Here nothing is unlocked by itself, because
it would change the main game. `Extras.UnlockSkins=1` unlocks all skins instead, without touching the profile. Code: `src/ui/bonus.cpp`, `InstallSkins`.

## Additions to the credits

* Main game: the TU's "Additional Writing: Rhianna Pratchett" is shown too, before "Additional Cast" (`82681020`). The TU adds it each time the page opens, so as read it would appear once more after every visit;
  here it is there once. Without the Epilogue's files (improvements only) the list stays PC's.
* Epilogue: our own entry for the PC port, after "Tested by". Set `Credits.PCPort=0` in `unsealed.ini` to leave it out. The setting is left out of the
  template and the README on purpose. Code: `src/ui/credits.cpp`.

## Name of the Epilogue in Dutch

The 360 package has no Dutch name for itself, so the 360 presumably shows "Epilogue" there. Here it is "Epiloog". Code: `src/ui/loc.cpp`, `EpilogueWord`.
