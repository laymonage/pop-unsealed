# Guide for agents and rules for everyone

This project brings the Epilogue DLC of Prince of Persia (2008) from the Xbox 360 to the PC version.

**Read `CONTRIBUTING.md` before you change or look for anything:** it says where things are, which note covers which topic, and how to build and try the mod.

## Rules

They apply to people and agents alike. "TU" is the title update of the Xbox 360 game, which contains the code that the Epilogue needs.

* **Match the 360 game.** Look up what the TU does and port that, no values tuned by feel. Write deliberate differences into `notes/differences.md`. Our own additions get a
  setting in `src/unsealed.ini`.
* Never change the game's texts to work around a problem (a missing glyph is fixed in the font).
* The main game must stay as it is while the Epilogue is not running, and the game's files are never modified.
* Say what was seen in the game, what was only read in code and what is a guess. A finding without a check is marked as such in the notes.
* Never commit game files or anything extracted from them. The two whispers and the PlayStation button icons in the release are downloaded when it is built
  (`tools/whispers.py`, `tools/buttons.py`).
* Addresses in the loader come from patterns that match exactly once in the Steam and the GOG exe: add them to `tools/pcsig.py` or `pcsig_helpers.json` and run `pcsig.py --update NAME`. Do not
  edit files marked GENERATED.
* After a change of the converter `data/expected.json` is out of date; `python tools/preflight.py` tells, `notes/installer.md` says how to renew it.
* Test as `notes/testing.md` describes. Tests run in a window.
* Record findings in the note of their topic, not in a new diary.
* C++ is formatted by clang-format when you commit (set up once, see `CONTRIBUTING.md`). `tools/format.py` does it by hand. Do not format after every edit.
* Commits: one topic each, the subject says what changes for the player or the developer.
