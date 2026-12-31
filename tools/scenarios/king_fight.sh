#!/bin/bash
# New game of the Epilogue up to the King's first fight. Needs no saved game and no key presses, so the game may stay in the background.
# The fight stops at the sprint hint, which waits for a key. CLASH = UNSEALED_TEST_CLASH (letters: notes/clash.md), INI = ",Section.Key=1",
# SKIP = ms after which cutscenes are skipped. Example: CLASH=eep SECS=60 bash king_fight.sh
# The opening is skipped, the Prince is put on the slide into the arena and the scene DLC_01_SCE_MK_Fight_Intro is started: its trigger at the end
# of the slide only works after Elika's pursuit (DLC_01_SCE_ElikaPursuit, _ElikaPursuit02), which is left out. The fight starts after about 10 s.
SKIP=${SKIP:-0}
. "$(dirname "$0")/common.sh"
export UNSEALED_TEST_CLASH=${CLASH:-eep} UNSEALED_TEST_SPEED=5 UNSEALED_TEST_DUELLOG=1
export UNSEALED_TEST_TELEPORT="+0.1:-66,-286,15.5;+0.3:!d38e856a"
docs; run "${SECS:-30}" --ini "Menu.FastTransitions=2$INI" "$@"
grep -E "duel: (spawner|GetArena|Stop)|DuelArenaEvent|clash|AV at" "$LOG" | cut -c1-200 | tail -"${N:-30}"
