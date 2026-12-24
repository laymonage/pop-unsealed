# Deliberate differences from the Xbox 360 game

The port follows the title update (TU). This file lists places where we knowingly chose something else, so that they can be checked again.

## Shape-shifting: the new enemy skips his entrance (2026-12-23; cause found 2026-12-24, not fixed yet)

**Cause (2026-12-24, from reading the code, not tested in game): the lost smoke is the real fault.** The smoke hangs on the duel's current enemy, and the engine
ends an effect whose target is gone. The TU added an exception, a flag set for this very effect; the PC exe does not have it, and we drop the flag when reading.
The change below only hides that. Plan: keep the smoke alive (PC 0x977ED0), then take `a[0x25b] = 0` out. Details: section 1 of `remaining_gaps.md`.
Still open: whether the original really waits about 3.7 s.

**What we do.** When the Warrior changes into the Hunter (or back), the new enemy never plays his fight entrance. He is there 0.1-0.2 s after the old one
has gone, in all areas. Code: `src_pc/shapeshift.cpp`, `RemoveOld`: `a[0x25b] = 0;`; `GiveBackFlags` restores the level's value afterwards.

**What the original probably does.** In areas 5 and 10 the new enemy first plays his entrance while hidden, so the Hunter comes about 3.7 s after the
Warrior has gone. The port did this too until the user reported it after the hand test ("it took a few seconds for the Hunter to spawn in after the
black smoke"). Areas 3 and 8 never had the wait.

**Why we changed it.** The entrance cannot be seen, only its black effects on the ground, and the smoke is gone by then.

**Known, from reading the TU code:**
* Actor +0x360 (PC +0x25b): 1 = plays his entrance in state 0, 0 = does not. It comes from the level's DuelArenaEvent +0x38 (82730F88; PC 0x816C92).
* Clearing the enemy slot for a change (82704C08 -> 826CCBB0) does not touch the flag, so the second enemy gets the level's value as well.
* State 0 (enter 8271FD18, set up in 82748170) has no handler for interactions; it is left only when the entrance ends (826D1478). The change waits until the
  new enemy accepts interaction 0x20 (827E3350), so it has to wait for the entrance. The PC code is the same.
* While it waits, the Prince's loop action is repeated (827E67A0), and the DLC has cameras for that loop.

**Not known:**
* Whether the original really waits. The 360 version has not been seen doing it; all of the above is static reading.
* Whether its smoke covers the wait. FXRule e3258b4e "ShapeShafter_Start" starts the FX eab670e7 "FX_DLC_ShapeShifter_Loop"; e3258b4f "ShapeShafter_Stop" ends
  it only at game state {0x96, 0x13d, 0x142}, when the new enemy is there. On PC the smoke was gone right after the Warrior was removed, perhaps because it hangs on
  his entity. If it lasts on the 360, **the lost smoke is the real fault**, and the right fix is to keep it and take our change out.
  *(Answered 2026-12-24: the 360 code does keep it, see the top of this section.)*

**How to investigate:**
1. Watch the original: a video of the DLC's fights in areas 5 and 10 (Warrior pushed off a ledge), or the recompiled 360 build with hooks on 827F4388 (load
   state entered), 827F45F0 (left) and 8271FD18 (state 0 entered; flag at actor +0x360). About 0.1 s or about 3.7 s between the first two settles the wait.
2. If it waits: find what FX_DLC_ShapeShifter_Loop is attached to, and why it ends early on PC (states set by `States` in `shapeshift.cpp`, FX rule, entity removed).
3. To see the old behaviour, remove the line `a[0x25b] = 0;` and build. Test in area 10 (GOG): `REPOP_TEST_SHIFT=-6`, `REPOP_TEST_TELEPORT="5:@9a8e4720"`, with
   `pctest.py --burst "shift: loading"` for screenshots; compare the times of "shift: loading" and "shift: Hunter is there" in the log.
   By hand: `tools/test_fights.bat`, area 5 or 10.
