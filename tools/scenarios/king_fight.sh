#!/bin/bash
# New game of the Epilogue up to the King's first fight. Needs no saved game and no key presses, so the game may stay in the background.
# The fight stops at the sprint hint, which waits for a key. CLASH = UNSEALED_TEST_CLASH (letters: notes/clash.md), INI = ",Section.Key=1",
# SKIP = ms after which cutscenes are skipped. Example: CLASH=eep SECS=60 bash king_fight.sh
# The opening is skipped, the Prince is put on the slide into the arena and the scene DLC_01_SCE_MK_Fight_Intro is started: its trigger at the end
# of the slide only works after Elika's pursuit (DLC_01_SCE_ElikaPursuit, _ElikaPursuit02), which is left out. The fight starts after about 10 s.
# ROUTE=1: nothing is started by hand. The Prince stops at the triggers of the pursuit, and the slide and the intro start by themselves (fight after
# about 17 s). For changes of scenes, triggers, or teleports, and before a release.
SKIP=${SKIP:-0}
. "$(dirname "$0")/common.sh"
export UNSEALED_TEST_CLASH=${CLASH:-eep} UNSEALED_TEST_SPEED=5 UNSEALED_TEST_DUELLOG=1
export UNSEALED_TEST_TELEPORT="+0.1:-66,-286,15.5;+0.3:!d38e856a"
[ -n "$ROUTE" ] && export UNSEALED_TEST_TELEPORT="+0.1:-113.5,-419.4,20;+1:-113.5,-382.5,20;+2:-73.3,-353.7,16.5;+0.5:-77.4,-356.8,16.5;+0.5:-70,-350,16;+0.5:-65.63,-344.95,15.3;+3:-66,-286,15.5"
docs; run "${SECS:-30}" --ini "Menu.FastTransitions=2$INI" "$@"
grep -E "duel: (spawner|GetArena|Stop)|DuelArenaEvent|clash|AV at" "$LOG" | cut -c1-200 | tail -"${N:-30}"
