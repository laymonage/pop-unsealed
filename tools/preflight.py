"""Checks before a release: is everything there, and are the checksums in data/expected.json those of this converter?

Usage: python tools/preflight.py        exit code 1 if something is wrong. Needs out/build/ffmpeg and out/build/sfx-gaps.zip and buttons.zip,
no game files.

The checksums themselves come from an installation that was tried in the game (build_release.py expected GAME_DIR). They carry the id of the
converter that made them; when a script, data/, ffmpeg or sfx-gaps.zip change, the id is another one and this check fails.
It does not see changes of tools/native (fxhost, lzo2a) and does not convert anything.
"""
import json
import os
import sys

import buttons
import portdata
import setup
import sfx_gaps


def problems():
    if not os.path.exists(setup.FFMPEG):
        yield f"{setup.FFMPEG} is missing (tools/ffmpeg/build.sh)"
    if not sfx_gaps.URL:
        yield "sfx-gaps.zip has no download address (URL in tools/sfx_gaps.py), GitHub cannot pack it"
    if not os.path.exists(portdata.SFX_GAPS):
        yield f"{portdata.SFX_GAPS} is missing (tools/sfx_gaps.py)"
    elif setup.sha256(portdata.SFX_GAPS) != sfx_gaps.SHA256:
        yield f"{portdata.SFX_GAPS} is not the file that tools/sfx_gaps.py expects"
    if not os.path.exists(buttons.ZIP) or not os.path.isdir(buttons.DIR):
        yield f"{buttons.ZIP} is missing or not unpacked (tools/buttons.py)"
    elif setup.sha256(buttons.ZIP) != buttons.SHA256:
        yield f"{buttons.ZIP} is not the file that tools/buttons.py expects"
    with open(setup.EXPECTED, encoding="utf-8") as fh:
        want = json.load(fh)
    for platform, key in setup.EXPECTED_KEYS.items():
        if set(want.get(key, {})) != set(setup.CONVERTED):
            yield f"data/expected.json does not list the converted files of the Epilogue for {platform}"
    if want.get("converter") != setup.converter_id():
        yield (f"data/expected.json is from converter {want.get('converter')}, this is {setup.converter_id()}: install with tools/setup.py, "
               "try it in the game, then run tools/build_release.py expected GAME_DIR")


if __name__ == "__main__":
    found = list(problems())
    for p in found:
        print(("::error::" if os.environ.get("GITHUB_ACTIONS") else "error: ") + p)
    if found:
        sys.exit(1)
    print("Ready for a release: checksums, ffmpeg, sfx-gaps.zip, and button icons are up to date.")
