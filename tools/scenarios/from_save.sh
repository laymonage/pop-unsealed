#!/bin/bash
# Loads the newest saved game of the Epilogue and optionally jumps somewhere or starts a scene. Presses keys: leave the computer alone.
# SAVES = folder with .PoPSavedGame files (not in the repo, make them by playing), TELE = "@object id" or "x,y,z" to go to, SCENE = seconds:id,
# SKIP = ms after which cutscenes are skipped, INI = ",Section.Key=1", PRESS = ",seconds:key code"; other UNSEALED_TEST_* variables pass through.
# Example, the shape-shift fight: SAVES=out/fight_saves_before/a3 TELE=@83fe8004 UNSEALED_TEST_SPEED=5 bash from_save.sh
. "$(dirname "$0")/common.sh"
ls "$SAVES"/*.PoPSavedGame > /dev/null 2>&1 || { echo "SAVES must be the folder with the .PoPSavedGame files"; exit 1; }
export UNSEALED_TEST_DUELLOG=1 UNSEALED_MANUAL_MENU=1
[ -n "$TELE" ] && export UNSEALED_TEST_TELEPORT="5:$TELE"
[ -n "$SCENE" ] && export UNSEALED_TEST_SCENE=$SCENE
docs "$SAVES"; run "${SECS:-80}" --noini --ini "Menu.EpilogueSaves=1$INI" --press "13:0x0D,19:0x0D$PRESS" "$@"
grep -E "cutscene|test: (scene|telep)|DuelArenaEvent|shift|duel: (spawner|Get|Stop|Enemy)|clash|struggle|AV at" "$LOG" | cut -c1-200 | tail -"${N:-30}"
