# Deliberate differences from the Xbox 360 game

The port follows the title update (TU). This file lists places where we knowingly chose something else, so that they can be checked again.

## Credits in the main menu

As read, the TU shows the Epilogue's credits on every credits page once the DLC is loaded, so also in Extras > Credits. Nobody has watched the 360 do it. Here they
play only after the Epilogue's ending, and Extras > Credits always shows the main game's (the user's wish, 2026-12-24). Code: `src/ui/credits.cpp`.

## Outfits

The TU unlocks the two prototype outfits (aa308000, ae5a8004) for everybody who has the Epilogue installed, and writes that into the profile. Here nothing is unlocked by itself, because
it would change the main game. `[Extras] UnlockOutfits=1` unlocks all outfits instead, without touching the profile. Code: `src/ui/bonus.cpp`, InstallOutfits.

## Artworks

`[Extras] UnlockArtworks=1` opens all parts of the art gallery without playing the main game for them, without touching the profile. Off by default; the TU has nothing like it.
Code: `src/ui/bonus.cpp`, InstallArtworks.

## Main menu

`[Menu] FastTransitions=1` leaves out the closing animations of the main menu's pages, 2 the opening ones as well, in the main game too. Off by default. Code: `src/extras/menuspeed.cpp`.

## Window and engine settings

`[Display]` and `[Engine]` (`src/extras/display.cpp`, `enginecfg.cpp`) concern only PC. Borderless is on by default, the settings of `[Engine]` are empty: the launcher's count.

`[Display] KeepUIShape` (`pageshape.cpp`, on by default) shows menus, HUD and subtitles in the middle at their own ratio when the picture is not 16:9, in the main game too; the game stretches them.

## Additions to the credits

* Main game: the TU's "Additional Writing: Rhianna Pratchett" is shown too, before "Additional Cast" (82681020). The TU adds it each time the page opens, so as read it would appear once more after every visit;
  here it is there once. Without the Epilogue's files (tweaks only) the list stays PC's.
* Epilogue: our own entry "PC Port: laymonage" after "Tested by" (the user's wish, 2026-12-26). `[Credits] PCPort=0` in `unsealed.ini` leaves it out; the setting is left out of the
  template and the README on purpose. Code: `src/ui/credits.cpp`.

## Resolved: the new enemy of a shape-shift skipped his entrance (2026-12-23 to 2026-12-24)

In areas 5 and 10 the level lets the new enemy play his fight entrance (actor +0x25b, TU +0x360), so the Hunter comes about 3.7 s after the Warrior has gone.
We had switched that off, because the entrance could be seen without any smoke. The real fault was the smoke: the engine ended it as soon as there was no enemy
to hang on, and the TU's exception for this effect was missing on PC. `src/world/effects.cpp` adds it; the smoke now covers the entrance and the skip is gone.
Still only read, not seen: that the 360 waits just as long. Details: section 1 of `remaining_gaps.md`.

Test: area 10, `UNSEALED_TEST_SHIFT=-6`, `UNSEALED_TEST_TELEPORT="5:@9a8e4720"`, `pctest.py --shoton "shift: loading"`; `UNSEALED_TEST_SMOKEOFF=1` = without the fix.
