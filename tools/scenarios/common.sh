# Shared by the scenarios. Settings: NAME (of the run), GAME (--gog, or empty for Steam), DATA (converted forges)
cd "$(dirname "${BASH_SOURCE[0]}")/../.." || exit 1
export NAME=${NAME:-$(basename "$0" .sh)}; GAME=${GAME---gog}; DATA=${DATA:-out/pc}
DOCS=out/pctest/docs_$NAME; LOG=out/pctest/$NAME.log
[ "$GAME" = --gog ] && RAWLOG=out/pctest/gog_dlc.log || RAWLOG=out/pctest/steam_dlc.log
[ -n "$SKIP" ] && export UNSEALED_TEST_SKIP=$SKIP

# docs [SAVES]: a fresh documents folder for the run, with the saved games of the folder SAVES
docs() { rm -rf "$DOCS"; mkdir -p "$DOCS/Prince of Persia/Save"; [ -z "$1" ] || cp "$1"/* "$DOCS/Prince of Persia/Save/"; }

# run SECONDS [pctest arguments]: result, log and pictures go to out/pctest/NAME*
run() {
  local secs=$1; shift; rm -f "$RAWLOG"
  for s in ${SHOTS//,/ }; do rm -f "out/pctest/shot_$s.png" "out/pctest/${NAME}_$s.png"; done  # a run without the focus takes none: no old ones then
  # The limit leaves room for the window that asks before the run (up to 300 s): a run that is cut off leaves its files in the game folder.
  timeout $((secs + 420)) python tools/pctest.py $GAME dlc "$secs" --src "$DATA" --docs "$DOCS" --quit --until "${UNTIL:-AV at}" ${SHOTS:+--shots "$SHOTS"} "$@" > "out/pctest/$NAME.txt" 2>&1
  cp "$RAWLOG" "$LOG"; for s in ${SHOTS//,/ }; do cp "out/pctest/shot_$s.png" "out/pctest/${NAME}_$s.png" 2>/dev/null; done
  grep -E "QUIT|FOCUS|NOT RUN|no screenshot|Error|assert" "out/pctest/$NAME.txt" | head -5
}
