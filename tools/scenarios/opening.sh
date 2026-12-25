#!/bin/bash
# The opening of a new game of the Epilogue; MAIN=1: of the main game (presses keys through its menu). SKIP = ms after which cutscenes are skipped.
. "$(dirname "$0")/common.sh"
docs
if [ -n "$MAIN" ]; then export UNSEALED_TEST_CLIPS=1; run "${SECS:-90}" --noini --press "${PRESS:-13:0x0D,18:0x0D,23:0x0D,28:0x0D}" "$@"; else run "${SECS:-60}" "$@"; fi
grep -E "logo|cutscene|test: (scene|tele)|DuelArenaEvent|AV at" "$LOG" | cut -c1-200 | tail -"${N:-30}"
