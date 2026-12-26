# Plan: recheck the port before the release

Open work. Two bounded checks, no further open-ended search for gaps. Delete this file when both are done; findings go into the notes of their topic.

## Why

On 2026-12-24/25 five searches compared the port with the title update (TU), mostly by reading, and closed about 25 gaps (`remaining_gaps.md`). One of them broke
something: the motion of the timed traps was ported, two small functions that restart the same clock were not, and moving blobs disappeared from the walls (section A
there). Both functions were in our list of new TU functions. The change was marked "Done" after its formula had been seen in the log at two other traps.

So for each change two questions were not asked: **what else in the TU touches the same data?** and **does the thing still work in play, everywhere it is used?**

## Rules for every session

* Read `AGENTS.md`, `testing.md` and the section of `remaining_gaps.md` for the change first. Do not trust the word "Done": look for what was really seen.
* First the comparison, then code. A fault found is reproduced (picture or log) before it is fixed, and the same run is repeated after the fix.
* If parts of a TU change cannot be ported, prefer PC's own complete behaviour to half of the TU's, and write it into `differences.md`.
* Status words: **seen in play**, **seen in the log**, **read only**. "Done" needs one of the first two for the thing the player notices.
* Test on GOG; the game folder must be clean. The Steam copy may be used too, but its saved games must be kept (pass `--docs`). Test both exes when a new address is involved.
* One branch per part, one commit per fix. Tick the table below in the same commit.

## Part 1: the changes of 23 to 25 December

For each row:
1. List the fields, objects and events that the change reads or writes (offsets in the TU, not only on PC).
2. Find all TU functions that touch them: `x360xref.py`, `x360refs.py`, `x360vt.py`, and the text of the recompiled code (`research/recomp/generated/default`, instructions as
   comments). Pay attention to functions of kind `new` or `modified` in `out/x360/fdiff.json`, and to state machine tables: such functions have no direct caller.
3. For each of them: ported, the same on PC, or missing?
4. Find out who else uses the changed PC function (other object types, the main game, a loaded save, a second visit, a restart after a fall).
5. Test it, with the 360 beside it where a number can be compared.

Order: replaced engine behaviour first, values last.

| # | Change (gap) | Code | What to look at in particular | Status |
|---|---|---|---|---|
| 1 | Timed traps (A) | `traps.cpp` | blobs fixed 2026-12-25; second chain, other groups, pause, loaded save | done 2026-12-26: seen in the log, all groups; one fault fixed (blobs a round late after loading a save); the 7 s are chance (frame rate); a loaded save on the 360 not run |
| 2 | Attack on a hurt Prince (B), attack chain goes on (4), stunned enemy (T) | `duelevents.cpp`, `clash.cpp` | the three together: can the Prince be hit again and again without a way out? | done 2026-12-25, seen in the log |
| 3 | King's weak state (D) | `duelevents.cpp` | all four levels, arena 1's flag f5 | done 2026-12-25, seen in the log at level 1; levels 0, 2-4 only by a call by hand, f5 read only |
| 4 | Hunter's distance (E), life bar (O), next enemy (P, S), entrance and smoke (1) | `shapeshift.cpp`, `duel.cpp`, `effects.cpp` | several changes in a row, a change while someone falls or is stunned | done 2026-12-25, seen in the log; one fault fixed (change against stun) |
| 5 | Lost clash hurts nobody (K), blocked charge (L), room at the contact (M, V), wall scan (R) | `clash.cpp`, `walls.cpp`, `duelevents.cpp` | the refusal (L) was never seen; R once came with two lost ledge struggles, cause not settled; W is not ported | done 2026-12-25: K, L, M, V seen in the log; R read only; W still not ported |
| 6 | Deflect prompt (5), state timer waits, Elika on foot | `duelevents.cpp` | successful and failed deflect | done 2026-12-25: deflect seen in play, both ways; Elika on foot seen in the log; timer read only |
| 7 | Rules switched on again (3), line queue (H) | `graphs.cpp` | lines that never come or repeat; a second visit and a loaded save | done 2026-12-25: rules, second visit and loaded save seen in the log; one fault fixed (rule books back 5 frames late after a reset); scripted lines seen in the log; the area conversations were not played again |
| 8 | Elika's six animations (J), duel packs | `actions.cpp` | given back when the main game is selected | done 2026-12-26: Elika's animations seen in play; packs and giving back seen in the log; one fault fixed (nothing the loader held was ever unloaded); no main game fight played after a visit |
| 9 | Settings and difficulty (C, 6) | `settings.cpp` | switching games back and forth, a save loaded in between | done 2026-12-26: values and switching seen in the log; one fault fixed (fights won in the Epilogue raised the level of a new main game); no main game fight played |
| 10 | Credits (2), loading picture (I), outfits (N) | `credits.cpp`, `bonus.cpp` | credits after the real ending; Extras and the main game afterwards | done 2026-12-26: credits after the ending, the way back to the menu and the loading picture seen in play; no fault found; outfits: seen with an empty profile |
| 11 | Converter: mesh blobs (G, S), roll-off curves (Q), voice level (F), added sounds (7) | `convert_handlers.py`, `audio.py` | listen to the sounds; compare each changed object with its base-game twin | done 2026-12-26: two faults fixed (vertex range of 11 meshes, seen in the game; kind of 9 sounds, effect not known); added sounds found in recordings of the game; roll-off curves and voice level compared in the data only |

Rows 2 to 5 share the fight code: one session, or at least one after the other. The others are independent.

## Part 2: account for every new function of the TU

`out/x360/fdiff.json` has 1,652 functions of kind `new` (345 KB) and 802 `modified`. Only 114 of the new ones are named in our notes or source, so nobody can say what became
of the rest. Kind `changed` (22,599) is mostly noise from moved addresses and fields, but not only: 0x82821E20 of the blobs has this kind.

1. A tool, `tools/tu_account.py`, writes a table `data/tu_functions.tsv`: address, kind, size, class or table it belongs to, callers, verdict, reason. Verdicts: `ported` (where),
   `same` (PC has it; address), `not needed` (Xbox, achievements, store, compiler helper, constructor of a class we do not need), `unknown`.
2. Fill it by rules as far as they are safe: callers all `not needed`, classes left out in `remaining_gaps.md` section 9, serialisers covered by the converter, thunks.
3. Read the rest by hand, grouped by class or table, largest and best connected first. **A function without a direct caller is not dead**: look for its address in tables.
4. For `changed`: find a filter first that ignores moved addresses and field offsets, then see what is left.
5. Finished when no `unknown` is left among `new` and `modified`, or each one left has a line that says what is known. Missing pieces go to Part 1 as new rows.

Write only verdicts and addresses into the table, no code of the game.

## Comparing with the 360

The recompiled game (`recomp.md`) starts the Epilogue without a controller (`UNSEALED_TEST_PAD`). A hook in `research/recomp/src/recomp_hooks.cpp` that logs a few fields, and the
same log line in the loader, give two lists to compare; the movers of the traps are the example (`UNSEALED_TRACE_MOVERS`). About 60 s of play fit into a run. To reach a later
place one would need a 360 save or a teleport in the recompiled game: neither exists yet. The teleport is worth making first if rows 2 to 5 need it.

## Afterwards

The full play-through (GOG, installed with the installer) comes last, after both parts.
