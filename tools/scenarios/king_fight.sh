#!/bin/bash
# New game of the Epilogue up to the King's first fight. Needs no saved game and no key presses, so the game may stay in the background.
# The fight stops at the sprint hint, which waits for a key. CLASH = UNSEALED_TEST_CLASH (letters: notes/clash.md). Example: CLASH=eep SECS=130 bash king_fight.sh
. "$(dirname "$0")/common.sh"
export UNSEALED_TEST_CLASH=${CLASH:-eep} UNSEALED_TEST_SPEED=5 UNSEALED_TEST_DUELLOG=1
export UNSEALED_TEST_TELEPORT="33:-113.5,-419.4,20;36:-113.5,-382.5,20;41:-73.3,-353.7,16.5;42:-77.4,-356.8,16.5;43:-70,-350,16;44:-65.63,-344.95,15.3;52:-66,-286,15.5"
docs; run "${SECS:-130}" "$@"
grep -E "duel: (spawner|GetArena|Stop)|DuelArenaEvent|clash|AV at" "$LOG" | cut -c1-200 | tail -"${N:-30}"
