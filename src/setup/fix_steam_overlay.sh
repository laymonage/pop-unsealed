#!/bin/sh
# Steam Deck and Linux: lets Steam run its overlay in the Steam version of the game. Start it outside of Steam, see tools/steam_overlay_linux.py.
cd "$(dirname "$0")" || exit 1
if ! command -v python3 >/dev/null; then
  text="python3 is needed for this and was not found."
  echo "$text"
  kdialog --error "$text" 2>/dev/null || zenity --error --text "$text" 2>/dev/null
  exit 1
fi
exec python3 tools/steam_overlay_linux.py "$@"
