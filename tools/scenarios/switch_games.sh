#!/bin/bash
# Epilogue -> main menu -> main game's Load page -> Bonus content -> Epilogue again. About 2 minutes.
# SAVES = folder with .PoPSavedGame files of the Epilogue (a main game save may be there too), TELE = "@object id" or "x,y,z" to go to after
# each of the two loads, INI = ",Section.Key=1"; other UNSEALED_TEST_* variables pass through. SECS=77 stops on the main game's Load page.
# NEW=1: New game of the main game instead of its Load page, ends in its opening (95 s); SHOTS=71,78,93 shows it.
# Example, a fight in each visit: SAVES=out/fight_saves_before/a3 TELE=@83fe8004 UNSEALED_TEST_SPEED=5 bash switch_games.sh
# The times are for a start with [Menu] EpilogueSaves=1. In the pop-up only a click on its line chooses Load game (Enter: New game).
. "$(dirname "$0")/common.sh"
ls "$SAVES"/*.PoPSavedGame > /dev/null 2>&1 || { echo "SAVES must be the folder with the .PoPSavedGame files"; exit 1; }
export UNSEALED_TEST_DUELLOG=1 UNSEALED_MANUAL_MENU=1
SECS=${SECS:-131}
# seconds after the Prince first exists (about 27 s after the start); the second visit has three tries
[ -n "$TELE" ] && export UNSEALED_TEST_TELEPORT="5:$TELE;89:$TELE;93:$TELE;97:$TELE"
if [ -n "$NEW" ]; then  # load; pause menu, quit, confirm; Back to Bonus content; Back; New game (main game)
  docs "$SAVES"; run 95 --noini --ini "Menu.EpilogueSaves=1$INI" --press "13:0x0D,19:0x0D,37:0x1B,60:0x1B,65:0x1B,76:0x0D,80:0x0D,84:0x0D" \
    --clicks "40:0.5,0.71;43:0.43,0.575;72:0.5,0.485" "$@"
  grep -E "select: |test: settings|AV at" "$LOG" | cut -c1-190; exit
fi
# load; pause menu, quit, confirm; Back to Bonus content; Back; Load game (main game); Back; Bonus content; Epilogue; Load game in the pop-up; load
docs "$SAVES"; run "$SECS" --noini --ini "Menu.EpilogueSaves=1$INI" --press "13:0x0D,19:0x0D,37:0x1B,60:0x1B,65:0x1B,73:0x1B,87:0x0D,103:0x0D" \
  --clicks "40:0.5,0.71;43:0.43,0.575;69:0.5,0.553;76:0.5,0.69;96:0.458,0.644" "$@"
grep -E "select: (Epilogue|base game)|test: settings|addons removed|pop-up answered|test: telep|DuelArenaEvent|actions: .*(pairs|pack)|shift: (start|over)|AV at" "$LOG" | cut -c1-160 | tail -"${N:-40}"
[ "$(grep -c "select: base game" "$LOG")" -ge 1 ] || echo "FAILED: the main game was not selected"
[ "$SECS" -lt 131 ] || grep -q "pop-up answered 2" "$LOG" || echo "FAILED: Load game was not chosen in the pop-up"
