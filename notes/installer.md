# Installer and release

| Part | Role |
|---|---|
| `src/setup/setup.cpp` -> `Setup.exe` | the window; starts `tools/setup.py` and shows its lines |
| `tools/setup.py` | find the game, unpack, convert, install, repair, uninstall; usable from a checkout |
| `tools/stfs.py`, `tools/xiso.py` | read the Xbox 360 package of the DLC and an image of the 360 disc |
| `tools/ffmpeg/build.sh` | small ffmpeg.exe (2.7 MB): XMA, PCM and Vorbis only, plain C |
| `tools/build_release.py` | packs everything with a cut-down Python: `out/release/pop-unsealed-V.zip`, 11 MB |

Build a release: `tools\build_pc.bat`, `tools/ffmpeg/build.sh WORK out/build/ffmpeg` (Linux or WSL, about a minute), `python tools/shaders.py build` once (makes fxhost.exe),
`python tools/build_release.py --version V`.

## How it behaves

* The player gives the package file, or any folder that has it or its 11 files somewhere inside. They are checked by SHA-256 (`dlc_files` in `data/tables.json`).
* Everything temporary is in `<game>\unsealed_tmp` and goes away, also after a failure. 4 GB are asked for (5 with the disc). After a stop by force the next run removes it.
* The game folder changes only at the end, by renaming, the loader last. `unsealed_files.json` lists what was installed. Files of other mods are never replaced or removed.
* Installing again renews only the DLLs, unless converted files are damaged or the converter (scripts, `data/`, ffmpeg) is another one: then the package is needed again.
* `unsealed.ini` is replaced or removed only if the player never changed it.

## Facts about the converter's result (2026-12-25)

* Same files from the Steam and the GOG game, and in repeated runs from nothing. Two threads could once collide in the sound cache and lose a sound: fixed, and any
  problem ends the conversion now.
* `data/expected.json` has the SHA-256 of the result, with and without disc. Setup only prints a note when they differ. **Update it when the converter changes:**
  `python tools/build_release.py expected PLAIN_DIR DISC_DIR`, converted with `UNSEALED_FFMPEG` set to our ffmpeg.
* Another ffmpeg gives other bytes. Against the full build of 9.0.2: samples differ by 1 at most (60 files), Ogg quality by 0.02 dB at most (39 files), same lengths.
* About 2 minutes and 2.2 GB of memory with 16 threads.

## Checked

The packed release, unpacked into a folder with spaces and an accent, with only Windows in the PATH, through the window, into a copy of the game folder: with package and
disc image, all hashes as expected. Refusals: other mod's DLL, wrong package, wrong folder, game running. Repair, uninstall with and without changed settings, Setup ended by
force. The result starts the Epilogue on GOG.

**Not checked:** a computer without Visual Studio, Python or the DirectX of the game (`d3dx9_39.dll`, 32-bit, is needed for the shaders; the game needs it as well); another
processor; a game folder that needs administrator rights; Windows 10; installing over a mod folder from `install_pc.py`.
