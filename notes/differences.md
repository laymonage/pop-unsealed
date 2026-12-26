# Deliberate differences from the Xbox 360 game

The port follows the title update (TU). This file lists places where we knowingly chose something else, so that they can be checked again.

## Credits in the main menu

As read, the TU shows the Epilogue's credits on every credits page once the DLC is loaded, so also in Extras > Credits. Nobody has watched the 360 do it. Here they
play only after the Epilogue's ending, and Extras > Credits always shows the main game's (the user's wish, 2026-12-24). Code: `src/credits.cpp`.

## Outfits

The TU unlocks the two prototype outfits (aa308000, ae5a8004) for everybody who has the Epilogue installed, and writes that into the profile. Here nothing is unlocked by itself, because
it would change the main game. `[Extras] UnlockOutfits=1` unlocks all outfits instead, without touching the profile. Code: `src/bonus.cpp`, InstallOutfits.

## Main game's credits

The TU adds a line to the main game's credits, "Additional Writing: Rhianna Pratchett" (82681020, at place 0x53 of the list). Read only. PC's exe and the base forges searched do not have
it; left out, it belongs to the main game.

## Resolved: the new enemy of a shape-shift skipped his entrance (2026-12-23 to 2026-12-24)

In areas 5 and 10 the level lets the new enemy play his fight entrance (actor +0x25b, TU +0x360), so the Hunter comes about 3.7 s after the Warrior has gone.
We had switched that off, because the entrance could be seen without any smoke. The real fault was the smoke: the engine ended it as soon as there was no enemy
to hang on, and the TU's exception for this effect was missing on PC. `src/effects.cpp` adds it; the smoke now covers the entrance and the skip is gone.
Still only read, not seen: that the 360 waits just as long. Details: section 1 of `remaining_gaps.md`.

Test: area 10, `UNSEALED_TEST_SHIFT=-6`, `UNSEALED_TEST_TELEPORT="5:@9a8e4720"`, `pctest.py --shoton "shift: loading"`; `UNSEALED_TEST_SMOKEOFF=1` = without the fix.
